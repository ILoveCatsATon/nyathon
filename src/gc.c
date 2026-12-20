/* Precise mark-sweep GC with an explicit gray stack (no C recursion). */
#include "gc.h"
#include "fuzz_sandbox.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "common.h"
#include "coroutine.h"
#include "modules.h"
#include "handle.h"
#include "table.h"
#include "zoom.h"
#include "code.h"
#include "vm.h"

/* ---- allocation ---- */

#ifdef NYA_FUZZ
/* NYA_FUZZ byte budget: a request that would pass the limit collects first; if live bytes are still over,
 * the budget is spent and the next safe point (fuzz_step) raises. The allocation itself still succeeds. */
static void fuzz_bytes_check(Interp *I, size_t extra) {
    /* every KB allocated also costs one step, so a native that copies a big list over and over is bounded in time */
    if (I->fuzz_steps_left > 0 && !I->fuzz_over) {
        size_t cost = extra / 1024;
        if (cost >= (size_t)I->fuzz_steps_left) I->fuzz_over = true;
        else I->fuzz_steps_left -= (int64_t)cost;
    }
    if (!I->fuzz_bytes_left || I->fuzz_over || I->in_gc || I->bytes + extra <= I->fuzz_bytes_left) return;
    gc_collect(I);
    if (I->bytes + extra > I->fuzz_bytes_left) I->fuzz_over = true;
}
#endif

/* Small objects (<= SMALL_CLASSES*16 bytes) come from per-class free lists of earlier dead objects
 * instead of calloc/free, which are the biggest cost of string/list churn on Windows. Every small
 * block is allocated at its full class size, so any block in a list fits any object of that class.
 * Only string/list/tuple/dict/set objects are recycled (their free size always equals their alloc
 * size); everything else is freed normally. Off under ASan (so it still sees use-after-free); under
 * --gc-stress it stays on with poison checks (small_check_poison). Accounting (I->bytes) still counts the exact object size. */
/* Each class parks at most SMALL_CLASS_BYTES of dead blocks (about one GC_MIN_THRESHOLD cycle of churn); a fixed
 * 2048 blocks per class lost about half of a cycle's dead small objects to free(). */
#define SMALL_CLASS_BYTES ((size_t)1024 * 1024)

/* True when every byte after the link word of the parked class-c block b is still the 0xDD fill
 * (exported for tests/unit/test_gc.c). */
bool gc_small_poison_intact(const void *b, size_t c) {
    const unsigned char *p = (const unsigned char *)b;
    for (size_t i = sizeof(void *); i < (c << 4); i++)
        if (p[i] != 0xDD) return false;
    return true;
}

#ifdef NYA_SMALL_POOL_ON
/* --gc-stress keeps the pool on: a parked block's bytes after the link word are filled with 0xDD and
 * checked on reuse, so a use-after-free write into a recycled block aborts with a message. */
static void small_check_poison(const void *b, size_t c) {
    if (!gc_small_poison_intact(b, c)) {
        fprintf(stderr, "nyathon: GC bug: a freed small object was written to (class %zu)\n", c);
        abort();
    }
}
#endif

static Obj *small_alloc(Interp *I, size_t size) {
#ifdef NYA_SMALL_POOL_ON
    if (size <= SMALL_CLASSES * 16) {
        size_t c = (size + 15) >> 4;
        void *b = I->small_free[c];
        if (b) {
            I->small_free[c] = *(void **)b;
            I->small_free_n[c]--;
            if (I->gc_stress) small_check_poison(b, c); /* a write after free landed in the block */
            memset(b, 0, size);
            return (Obj *)b;
        }
        size = c << 4;
    }
#else
    (void)I;
#endif
    Obj *o = calloc(1, size);
    if (!o) buf_oom();
    return o;
}

/* Parks the dead object's block on a free list when it is recyclable (true); else false and the caller
 * frees it. Must run before the caller poisons the object: it reads o->type. */
static bool small_park(Interp *I, Obj *o, size_t size) {
#ifdef NYA_SMALL_POOL_ON
    if (size <= SMALL_CLASSES * 16) {
        switch (o->type) {
        case OBJ_STR: case OBJ_LIST: case OBJ_TUPLE: case OBJ_DICT: case OBJ_SET: {
            size_t c = (size + 15) >> 4;
            NYA_ASSERT(c >= 1 && c <= SMALL_CLASSES); /* pooled types: free size == alloc size, so same class */
            if ((size_t)I->small_free_n[c] * (c << 4) < SMALL_CLASS_BYTES) {
                if (I->gc_stress) memset((char *)o + sizeof(void *), 0xDD, (c << 4) - sizeof(void *));
                *(void **)o = I->small_free[c];
                I->small_free[c] = o;
                I->small_free_n[c]++;
                return true;
            }
            break;
        }
        default: break;
        }
    }
#else
    (void)I; (void)o; (void)size;
#endif
    return false;
}

static void small_drain(Interp *I) {
    for (int c = 0; c <= SMALL_CLASSES; c++) {
        while (I->small_free[c]) {
            void *b = I->small_free[c];
            I->small_free[c] = *(void **)b;
            free(b);
        }
        I->small_free_n[c] = 0;
    }
}

Obj *gc_alloc_obj(Interp *I, size_t size, ObjType t) {
    NYA_ASSERT(size >= sizeof(Obj));
#ifdef NYA_FUZZ
    fuzz_bytes_check(I, size);
#endif
    if (!I->in_gc && (I->gc_stress || I->bytes + size > I->next_gc))
        gc_collect(I);
    Obj *o = small_alloc(I, size);
    o->type = t;
    o->marked = false;
    o->next = I->objects;
    I->objects = o;
    I->bytes += size;
    I->total_allocs++;
    return o;
}

void *gc_realloc(Interp *I, void *p, size_t old_size, size_t new_size) {
    if (new_size == 0) {
        if (p) {
            NYA_ASSERT(I->bytes >= old_size);
            I->bytes -= old_size;
            free(p);
        }
        return NULL;
    }
#ifdef NYA_FUZZ
    if (new_size > old_size) fuzz_bytes_check(I, new_size - old_size);
#endif
    if (new_size > old_size && !I->in_gc &&
        (I->gc_stress || I->bytes + (new_size - old_size) > I->next_gc))
        gc_collect(I);
    void *q = realloc(p, new_size);
    if (!q) buf_oom();
    I->bytes = I->bytes - old_size + new_size;
    return q;
}

/* ---- roots ---- */

void gc_roots_grow(Interp *I) {
    int ncap = I->roots_cap ? I->roots_cap * 2 : 64;
    if (ncap < I->roots_cap) buf_oom();
    Value *r = realloc(I->roots, size_mul((size_t)ncap, sizeof(Value)));
    if (!r) buf_oom();
    I->roots = r;
    I->roots_cap = ncap;
}

/* ---- marking ---- */

void gc_mark_obj(Interp *I, Obj *o) {
    if (!o || o->marked) return;
    o->marked = true;
    if (I->ngray == I->gray_cap) {
        size_t ncap = I->gray_cap ? size_mul(I->gray_cap, 2) : 256;
        Obj **g = realloc(I->gray, size_mul(ncap, sizeof(Obj *)));
        if (!g) buf_oom();
        I->gray = g;
        I->gray_cap = ncap;
    }
    I->gray[I->ngray++] = o;
}

void gc_mark_value(Interp *I, Value v) {
    if (IS_OBJ(v)) gc_mark_obj(I, v.as.obj);
}

static void blacken(Interp *I, Obj *o) {
    switch (o->type) {
    case OBJ_STR:
    case OBJ_RANGE:
    case OBJ_NATIVE:
        break;
    case OBJ_LIST: {
        ObjList *l = (ObjList *)o;
        for (int i = 0; i < l->count; i++) gc_mark_value(I, l->items[i]);
        break;
    }
    case OBJ_TUPLE: {
        ObjTuple *t = (ObjTuple *)o;
        for (int i = 0; i < t->count; i++) gc_mark_value(I, t->items[i]);
        break;
    }
    case OBJ_DICT:
        table_mark(I, &((ObjDict *)o)->t);
        break;
    case OBJ_SET:
        table_mark(I, &((ObjSet *)o)->t);
        break;
    case OBJ_FUNCTION: {
        ObjFunction *f = (ObjFunction *)o;
        gc_mark_obj(I, (Obj *)f->closure);
        gc_mark_obj(I, (Obj *)f->name);
        gc_mark_obj(I, (Obj *)f->owner);
        gc_mark_obj(I, (Obj *)f->module);
        gc_mark_obj(I, (Obj *)f->code);
        break;
    }
    case OBJ_PROPERTY: {
        ObjProperty *pr = (ObjProperty *)o;
        gc_mark_obj(I, (Obj *)pr->name);
        gc_mark_value(I, pr->getter);
        gc_mark_value(I, pr->setter);
        break;
    }
    case OBJ_BREED: {
        ObjBreed *b = (ObjBreed *)o;
        gc_mark_obj(I, (Obj *)b->name);
        for (int i = 0; i < b->count; i++) {
            const BreedVariant *bv = &b->variants[i];
            gc_mark_obj(I, (Obj *)bv->name);
            gc_mark_value(I, bv->value);
            gc_mark_obj(I, (Obj *)bv->unit_or_ctor);
            for (int k = 0; k < bv->nfields; k++) gc_mark_obj(I, (Obj *)bv->field_names[k]);
        }
        table_mark(I, &b->by_name);
        break;
    }
    case OBJ_VARIANT: {
        ObjVariant *v = (ObjVariant *)o;
        gc_mark_obj(I, (Obj *)v->breed);
        for (int i = 0; i < v->nfields; i++) gc_mark_value(I, v->fields[i]);
        break;
    }
    case OBJ_BOUND: {
        ObjBound *b = (ObjBound *)o;
        gc_mark_value(I, b->self);
        gc_mark_value(I, b->method);
        break;
    }
    case OBJ_CLAN: {
        ObjClan *c = (ObjClan *)o;
        gc_mark_obj(I, (Obj *)c->name);
        gc_mark_obj(I, (Obj *)c->parent);
        table_mark(I, &c->methods);
        table_mark(I, &c->attrs);
        table_mark(I, &c->fixed);
        gc_mark_obj(I, (Obj *)c->closure);
        gc_mark_obj(I, (Obj *)c->module);
        for (int i = 0; i < c->nfields; i++) {
            gc_mark_obj(I, (Obj *)c->fields[i].name);
            gc_mark_obj(I, (Obj *)c->fields[i].env);
            gc_mark_obj(I, (Obj *)c->fields[i].module);
        }
        break;
    }
    case OBJ_INSTANCE: {
        ObjInstance *n = (ObjInstance *)o;
        gc_mark_obj(I, (Obj *)n->clan);
        table_mark(I, &n->fields);
        break;
    }
    case OBJ_ENV: {
        ObjEnv *e = (ObjEnv *)o;
        gc_mark_obj(I, (Obj *)e->parent);
        gc_mark_obj(I, (Obj *)e->owner);
        for (int i = 0; i < e->count; i++) gc_mark_value(I, e->slots[i]);
        break;
    }
    case OBJ_ITER:
        gc_mark_value(I, ((ObjIter *)o)->source);
        gc_mark_value(I, ((ObjIter *)o)->fn);
        gc_mark_obj(I, (Obj *)((ObjIter *)o)->srcs);
        break;
    case OBJ_FILE:
        gc_mark_obj(I, (Obj *)((ObjFile *)o)->path);
        break;
    case OBJ_GENERATOR: gen_mark(I, (ObjGenerator *)o); break;
    case OBJ_MODULE: module_mark(I, (ObjModule *)o); break;
    case OBJ_HANDLE: handle_mark(I, (ObjHandle *)o); break;
    case OBJ_ZOOM: zoom_mark(I, (ObjZoom *)o); break;
    case OBJ_CODE: code_mark(I, (ObjCode *)o); break;
    }
}

static void mark_roots(Interp *I) {
    for (int i = 0; i < I->nroots; i++) gc_mark_value(I, I->roots[i]);
    gc_mark_obj(I, (Obj *)I->module);
    gc_mark_obj(I, (Obj *)I->main_module);
    table_mark(I, &I->modules);
    table_mark(I, &I->native_clans);
    gc_mark_obj(I, (Obj *)I->module_graveyard);
    table_mark(I, &I->builtins);
    table_mark(I, &I->interned);
    gc_mark_obj(I, (Obj *)I->env);
    gc_mark_obj(I, (Obj *)I->running_gen); /* its chain of resumers carries the saved stacks */
    gc_mark_value(I, I->handling);
    for (int i = 0; i < I->ndefers; i++) {
        gc_mark_obj(I, (Obj *)I->defers[i].env);
        gc_mark_obj(I, (Obj *)I->defers[i].module);
    }
    gc_mark_value(I, I->error);
    /* recycled call envs waiting on the free lists (object.h env_release): kept alive while listed;
     * they are clean, so marking them keeps nothing else alive */
    for (int c = 0; c <= ENV_POOL_MAX_SLOTS; c++)
        for (int i = 0; i < I->env_pool_n[c]; i++) gc_mark_obj(I, (Obj *)I->env_pool[c][i]);
    vm_mark(I);
    zoom_loop_mark(I); /* every task of the running zoomies loop (its stacks' roots, results, errors) */
    for (int i = 0; i < 32; i++) {
        gc_mark_obj(I, (Obj *)I->type_clans[i]);
        gc_mark_obj(I, (Obj *)I->error_clans[i]);
    }
}

static void trace(Interp *I) {
    while (I->ngray > 0) blacken(I, I->gray[--I->ngray]);
}

/* ---- sweeping ---- */

static size_t obj_size(const Obj *o) {
    switch (o->type) {
    case OBJ_STR: return sizeof(ObjStr) + ((const ObjStr *)o)->len + 1;
    case OBJ_LIST: return sizeof(ObjList);
    case OBJ_TUPLE:
        return sizeof(ObjTuple) + (size_t)((const ObjTuple *)o)->count * sizeof(Value);
    case OBJ_DICT: return sizeof(ObjDict);
    case OBJ_SET: return sizeof(ObjSet);
    case OBJ_RANGE: return sizeof(ObjRange);
    case OBJ_FUNCTION: return sizeof(ObjFunction);
    case OBJ_NATIVE: return sizeof(ObjNative);
    case OBJ_BOUND: return sizeof(ObjBound);
    case OBJ_PROPERTY: return sizeof(ObjProperty);
    case OBJ_BREED: return sizeof(ObjBreed);
    case OBJ_VARIANT:
        return sizeof(ObjVariant) + (size_t)((const ObjVariant *)o)->nfields * sizeof(Value);
    case OBJ_CLAN: return sizeof(ObjClan);
    case OBJ_INSTANCE: return sizeof(ObjInstance);
    case OBJ_ENV:
        return sizeof(ObjEnv) + (size_t)((const ObjEnv *)o)->count * sizeof(Value);
    case OBJ_ITER: return sizeof(ObjIter);
    case OBJ_FILE: return sizeof(ObjFile);
    case OBJ_GENERATOR: return sizeof(ObjGenerator);
    case OBJ_MODULE: return sizeof(ObjModule);
    case OBJ_HANDLE: return sizeof(ObjHandle);
    case OBJ_ZOOM: return sizeof(ObjZoom);
    case OBJ_CODE: return sizeof(ObjCode);
    }
    NYA_ASSERT(0);
    return 0;
}

/* Called through a volatile pointer so the poison fill before free() is not
 * optimised away as a dead store. */
static void *(*volatile poison_memset)(void *, int, size_t) = memset;

static void free_obj(Interp *I, Obj *o) {
    size_t size = obj_size(o);
    switch (o->type) {
    case OBJ_LIST: {
        ObjList *l = (ObjList *)o;
        gc_realloc(I, l->items, (size_t)l->cap * sizeof(Value), 0);
        break;
    }
    case OBJ_DICT: table_free(I, &((ObjDict *)o)->t); break;
    case OBJ_SET: table_free(I, &((ObjSet *)o)->t); break;
    case OBJ_CLAN:
        table_free(I, &((ObjClan *)o)->methods);
        table_free(I, &((ObjClan *)o)->attrs);
        table_free(I, &((ObjClan *)o)->fixed);
        free(((ObjClan *)o)->fields);
        break;
    case OBJ_INSTANCE: table_free(I, &((ObjInstance *)o)->fields); break;
    case OBJ_BREED: {
        ObjBreed *b = (ObjBreed *)o;
        for (int i = 0; i < b->count; i++) free(b->variants[i].field_names);
        free(b->variants);
        table_free(I, &b->by_name);
        break;
    }
    case OBJ_GENERATOR: gen_kill(I, (ObjGenerator *)o); break;
    case OBJ_MODULE: module_free(I, (ObjModule *)o); break;
    case OBJ_HANDLE: handle_free(I, (ObjHandle *)o); break;
    case OBJ_ZOOM: break;
    case OBJ_CODE: code_free_arrays(I, (ObjCode *)o); break;
    case OBJ_FILE: {
        ObjFile *f = (ObjFile *)o;
        if (f->fp && !f->closed && f->fp != stdin && f->fp != stdout &&
            f->fp != stderr)
            fclose(f->fp);
        break;
    }
    default: break;
    }
    NYA_ASSERT(I->bytes >= size);
    I->bytes -= size;
    I->total_frees++;
    if (small_park(I, o, size)) return; /* under --gc-stress the parked block is poisoned there */
    if (I->gc_stress) poison_memset(o, 0xDD, size);
    free(o);
}

static void sweep(Interp *I) {
    Obj **link = &I->objects;
    while (*link) {
        Obj *o = *link;
        if (o->marked) {
            o->marked = false;
            link = &o->next;
        } else {
            *link = o->next;
            free_obj(I, o);
        }
    }
}

void gc_collect(Interp *I) {
    if (I->in_gc) return;
    I->in_gc = true;
    I->ngray = 0;
    mark_roots(I);
    trace(I);
    sweep(I);
    size_t twice = I->bytes > SIZE_MAX / 2 ? SIZE_MAX : I->bytes * 2;
    I->next_gc = twice > GC_MIN_THRESHOLD ? twice : GC_MIN_THRESHOLD;
    I->collections++;
    I->in_gc = false;
}

void gc_free_all(Interp *I) {
    I->in_gc = true; /* frees never collect */
    memset(I->env_pool_n, 0, sizeof I->env_pool_n); /* the listed envs are freed below with the rest */
    while (I->objects) {
        Obj *o = I->objects;
        I->objects = o->next;
        free_obj(I, o);
    }
    small_drain(I);
    table_free(I, &I->modules);
    table_free(I, &I->native_clans);
    table_free(I, &I->builtins);
    table_free(I, &I->interned);
    I->nroots = 0;
    I->env = NULL;
    I->module = NULL;
    I->main_module = NULL;
    I->module_graveyard = NULL;
    free(I->import_stack);
    I->import_stack = NULL;
    I->nimport = I->import_cap = 0;
    I->has_error = false;
    I->error = V_VOID;
    I->in_gc = false;
}
