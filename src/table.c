/* Insertion-ordered hash table; see table.h for the layout. */
#include "table.h"

#include <string.h>

#include "buf.h"
#include "common.h"
#include "gc.h"
#include "errors.h"
#include "object.h"

#define TABLE_MIN_INDEX 8
#define TABLE_MAX_INDEX (1 << 30)

static int entries_cap(const Table *t) {
    return (int)((int64_t)t->index_cap * 2 / 3);
}

/* Every version ever handed out comes from here, so (table address, version) never repeats, even
 * when a table is freed and a new one lands on the same address (no ABA). The counter would have
 * to wrap past 2^64 structural changes first (never). Single-threaded interpreter, plain counter. */
static uint64_t table_epoch;

static void table_touch(Table *t) {
    t->version = ++table_epoch;
}

void table_init(Table *t) {
    table_touch(t);
    t->entries = NULL;
    t->count = 0;
    t->live = 0;
    t->index = NULL;
    t->index_cap = 0;
}

void table_free(Interp *I, Table *t) {
    gc_realloc(I, t->entries, (size_t)entries_cap(t) * sizeof(struct Entry), 0);
    gc_realloc(I, t->index, (size_t)t->index_cap * sizeof(int32_t), 0);
    table_init(t);
}

/* Key equality for lookups; fast paths avoid value_equal for common keys. */
static bool key_equal(Interp *I, Value a, Value b, bool *eq) {
    if (a.type == VAL_INT && b.type == VAL_INT) {
        *eq = a.as.i == b.as.i;
        return true;
    }
    if (IS_STR(a) && IS_STR(b)) {
        ObjStr *x = AS_STR(a), *y = AS_STR(b);
        *eq = x == y || (x->hash == y->hash && x->len == y->len &&
                         memcmp(x->chars, y->chars, x->len) == 0);
        return true;
    }
    return value_equal(I, a, b, eq);
}

/* Returns the entry number, -1 if absent, -2 if an error was raised. A user `==` may change
 * the table while a probe runs (entries/count/index_cap): restart the probe once, a second
 * change is a ValueError. */
static int find(Interp *I, Table *t, Value key, Value extra, uint64_t h) {
    bool restarted = false;
restart:
    if (t->index_cap == 0) return -1;
    uint32_t mask = (uint32_t)t->index_cap - 1;
    uint32_t i = (uint32_t)h & mask;
    for (;;) {
        int32_t e = t->index[i];
        if (e < 0) return -1;
        struct Entry *en = &t->entries[e];
        if (!en->deleted && en->hash == h) {
            bool eq;
            struct Entry *entries0 = t->entries;
            int count0 = t->count, cap0 = t->index_cap, live0 = t->live;
            Value ek = en->key;
            ROOT(I, ek);
            ROOT(I, key);
            ROOT(I, extra);
            bool ok = key_equal(I, ek, key, &eq);
            UNROOT(I, 3);
            if (!ok) return -2;
            if (t->entries != entries0 || t->count != count0 || t->index_cap != cap0 || t->live != live0 ||
                t->entries[e].deleted) {
                if (restarted) {
                    nya_raise(I, ERR_VALUE, "The dict or set changed while a key was being compared.");
                    return -2;
                }
                restarted = true;
                goto restart;
            }
            if (eq) return e;
        }
        i = (i + 1) & mask;
    }
}

/* The key (and value) must survive the hash hook a user clan may define. */
static bool hash_key(Interp *I, Value key, Value value, uint64_t *h) {
    if (!IS_OBJ(key) || IS_STR(key)) return value_hash(I, key, h);
    ROOT(I, key);
    ROOT(I, value);
    bool ok = value_hash(I, key, h);
    UNROOT(I, 2);
    return ok;
}

bool table_get(Interp *I, Table *t, Value key, Value *out, bool *found) {
    uint64_t h;
    if (!hash_key(I, key, V_VOID, &h)) return false;
    int e = find(I, t, key, V_VOID, h);
    if (e == -2) return false;
    if (found) *found = e >= 0;
    if (e >= 0 && out) *out = t->entries[e].value;
    return true;
}

static void index_insert(Table *t, uint64_t h, int32_t entry) {
    uint32_t mask = (uint32_t)t->index_cap - 1;
    uint32_t i = (uint32_t)h & mask;
    while (t->index[i] >= 0) i = (i + 1) & mask;
    t->index[i] = entry;
}

/* Make room for one more entry: compact in place of growth when more than
 * half the entries are deleted, otherwise double the index. Allocates the new
 * arrays before touching the table, so a collection inside is harmless. */
static void table_grow(Interp *I, Table *t, Value key, Value value) {
    int new_index_cap;
    if (t->index_cap == 0) {
        new_index_cap = TABLE_MIN_INDEX;
    } else if ((t->count - t->live) * 2 > t->count) {
        new_index_cap = t->index_cap;
    } else {
        if (t->index_cap >= TABLE_MAX_INDEX) buf_oom();
        new_index_cap = t->index_cap * 2;
    }
    int new_ecap = (int)((int64_t)new_index_cap * 2 / 3);

    ROOT(I, key);
    ROOT(I, value);
    struct Entry *ne = gc_realloc(I, NULL, 0, size_mul((size_t)new_ecap, sizeof *ne));
    int32_t *ni = gc_realloc(I, NULL, 0, size_mul((size_t)new_index_cap, sizeof *ni));
    UNROOT(I, 2);

    for (int i = 0; i < new_index_cap; i++) ni[i] = -1;
    int n = 0;
    struct Entry *old = t->entries;
    int old_count = t->count;
    int old_ecap = entries_cap(t);
    int32_t *old_index = t->index;
    int old_index_cap = t->index_cap;

    Table nt = {.entries = ne, .index = ni, .index_cap = new_index_cap};
    for (int i = 0; i < old_count; i++) {
        if (old[i].deleted) continue;
        ne[n] = old[i];
        index_insert(&nt, old[i].hash, n);
        n++;
    }
    gc_realloc(I, old, (size_t)old_ecap * sizeof *old, 0);
    gc_realloc(I, old_index, (size_t)old_index_cap * sizeof *old_index, 0);
    t->entries = ne;
    t->index = ni;
    t->index_cap = new_index_cap;
    t->count = n;
    t->live = n;
    table_touch(t); /* slots moved */
}

bool table_set(Interp *I, Table *t, Value key, Value value) {
    uint64_t h;
    if (!hash_key(I, key, value, &h)) return false;
    int e = find(I, t, key, value, h);
    if (e == -2) return false;
    if (e >= 0) {
        t->entries[e].value = value;
        return true;
    }
    if (t->count >= entries_cap(t)) table_grow(I, t, key, value);
    struct Entry *en = &t->entries[t->count];
    en->key = key;
    en->value = value;
    en->hash = h;
    en->deleted = false;
    index_insert(t, h, t->count);
    t->count++;
    t->live++;
    table_touch(t); /* a new key */
    return true;
}

bool table_delete(Interp *I, Table *t, Value key, bool *found) {
    uint64_t h;
    if (!hash_key(I, key, V_VOID, &h)) return false;
    int e = find(I, t, key, V_VOID, h);
    if (e == -2) return false;
    if (found) *found = e >= 0;
    if (e >= 0) {
        struct Entry *en = &t->entries[e];
        en->deleted = true;
        en->key = V_VOID;
        en->value = V_VOID;
        t->live--;
        table_touch(t); /* the slot is dead */
    }
    return true;
}

Value *table_get_str(Table *t, const char *s, size_t len, uint64_t hash) {
    if (t->index_cap == 0) return NULL;
    uint32_t mask = (uint32_t)t->index_cap - 1;
    uint32_t i = (uint32_t)hash & mask;
    for (;;) {
        int32_t e = t->index[i];
        if (e < 0) return NULL;
        struct Entry *en = &t->entries[e];
        if (!en->deleted && en->hash == hash && IS_STR(en->key)) {
            ObjStr *k = AS_STR(en->key);
            if (k->len == len && memcmp(k->chars, s, len) == 0) return &en->value;
        }
        i = (i + 1) & mask;
    }
}

void table_mark(Interp *I, Table *t) {
    for (int i = 0; i < t->count; i++) {
        if (t->entries[i].deleted) continue;
        gc_mark_value(I, t->entries[i].key);
        gc_mark_value(I, t->entries[i].value);
    }
}
