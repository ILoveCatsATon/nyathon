/* help(): lookup in the C tables, rendering and the example checker.
 *
 * Layout of every page: first line = signature or title, blank line, text. Lists (methods, module
 * contents) follow after a blank line and a heading, one `  name(sig)  first sentence` line per item,
 * sorted, `_` names skipped. help() runs no Nyathon code and allocates no Nyathon objects, so nothing
 * here needs rooting. */
#include "help.h"

#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "buf.h"
#include "diag.h"
#include "gui_backend.h"
#include "handle.h"
#include "lexer.h"
#include "methods.h"
#include "modules.h"
#include "object.h"
#include "platform.h"
#include "repl.h"
#include "table.h"
#include "types.h"

/* ---- lookup ---- */

const HelpEntry *help_find(const char *key) {
    const HelpEntry *const tabs[] = {help_core, help_methods, help_topics, help_mods1, help_mods2};
    for (size_t t = 0; t < sizeof tabs / sizeof tabs[0]; t++)
        for (const HelpEntry *e = tabs[t]; e->key; e++)
            if (strcmp(e->key, key) == 0) return e;
    return NULL;
}

/* Words that count as topics even before their text exists (a gap prints `(No help text yet ...)`):
 * the keywords, the soft keywords, the Python habit words and the extra topics. The coverage test in
 * tests/unit/test_help.c requires an entry for each. */
static const char *const TOPIC_WORDS[] = {
    "cat", "fixed", "think", "kitten", "bring_back", "if", "elif", "else", "unless", "while", "until",
    "for", "in", "repeat", "scratch", "leap", "nap", "clan", "breed", "myself", "elder", "adopt",
    "from", "as", "investigate", "catch", "always", "hiss", "insist", "pride", "outer", "shoo", "with",
    "defer", "drop", "zoom", "wait_for", "and", "or", "not", "is", "awake", "asleep", "void",
    "match", "case", "by", "named", "operator",
    "def", "class", "import", "try", "except", "pass", "break", "continue", "finally", "lambda",
    "print", "input", "True", "False", "None", "self", "return", "raise", "del", "yield", "global",
    "nonlocal", "assert",
    "operators", "strings", "templates", "comments", "help", "keywords", "modules"};
#define NTOPIC_WORDS ((int)(sizeof TOPIC_WORDS / sizeof TOPIC_WORDS[0]))

static bool is_topic_word(const char *w) {
    for (int i = 0; i < NTOPIC_WORDS; i++)
        if (strcmp(TOPIC_WORDS[i], w) == 0) return true;
    char key[160];
    snprintf(key, sizeof key, "topic:%s", w);
    return help_find(key) != NULL;
}

/* ---- text helpers ---- */

static void put(Buf *o, const char *s) { buf_append(o, s, strlen(s)); }

/* Appends the first sentence of `t`: up to ". " (or a period at a line end), or the end of its
 * first paragraph, newlines turned into spaces; never an example line. */
static void first_sentence(const char *t, Buf *o) {
    for (const char *p = t; *p; p++) {
        if (*p == '\n') {
            if (p[1] == '\n' || p[1] == '\0' || strncmp(p + 1, "nya> ", 5) == 0) break;
            buf_append(o, " ", 1);
            continue;
        }
        buf_append(o, p, 1);
        if (*p == '.' && (p[1] == ' ' || p[1] == '\n' || p[1] == '\0')) break;
    }
}

static const char *NO_NOTE_FMT = "(No help note yet. Add a \"\"\"string\"\"\" as the first line of the %s.)";

/* The note, or the no-note line for `what` ("think" / "clan" / "file"). */
static void put_doc(Buf *o, const char *doc, const char *what) {
    if (doc && doc[0]) put(o, doc);
    else buf_appendf(o, NO_NOTE_FMT, what);
    put(o, "\n");
}

/* ---- sorted item lists ---- */

typedef struct {
    char *name, *line;
} Item;
typedef struct {
    Item *v;
    int n, cap;
} Items;

static char *dup_str(const char *s) {
    size_t n = strlen(s);
    char *p = malloc(size_add(n, 1));
    if (!p) buf_oom();
    memcpy(p, s, n + 1);
    return p;
}

/* `  display  first` (first may be NULL or empty). */
static void items_add(Items *l, const char *name, const char *display, const char *first) {
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 16;
        l->v = realloc(l->v, size_mul((size_t)l->cap, sizeof(Item)));
        if (!l->v) buf_oom();
    }
    Buf b;
    buf_init(&b);
    put(&b, "  ");
    put(&b, display);
    if (first && first[0]) {
        put(&b, "  ");
        put(&b, first);
    }
    l->v[l->n].name = dup_str(name);
    l->v[l->n].line = dup_str(b.data ? b.data : "");
    l->n++;
    buf_free(&b);
}

static int item_cmp(const void *a, const void *b) {
    return strcmp(((const Item *)a)->name, ((const Item *)b)->name);
}

/* Sorted, after a blank line and `heading:`; nothing at all when empty. Frees the list. */
static void items_emit(Items *l, Buf *o, const char *heading) {
    if (l->n > 0) {
        qsort(l->v, (size_t)l->n, sizeof(Item), item_cmp);
        buf_appendf(o, "\n%s:\n", heading);
        for (int i = 0; i < l->n; i++) {
            put(o, l->v[i].line);
            put(o, "\n");
        }
    }
    for (int i = 0; i < l->n; i++) {
        free(l->v[i].name);
        free(l->v[i].line);
    }
    free(l->v);
    l->v = NULL;
    l->n = l->cap = 0;
}

/* The signature of a table entry as shown in a list: the owner prefix of `key` dropped
 * (`math.sqrt(x)` under key `math.sqrt` is listed as `sqrt(x)`). NULL when the entry has no sig. */
static const char *short_sig(const HelpEntry *e, const char *key) {
    if (!e || !e->sig) return NULL;
    const char *dot = strrchr(key, '.');
    size_t ol = dot ? (size_t)(dot - key) : 0;
    if (ol > 0 && strncmp(e->sig, key, ol) == 0 && e->sig[ol] == '.') return e->sig + ol + 1;
    return e->sig;
}

/* A list line for table key `key`, shown under `name`. */
static void items_add_key(Items *l, const char *name, const char *key) {
    const HelpEntry *e = help_find(key);
    Buf first;
    buf_init(&first);
    if (e && e->text) first_sentence(e->text, &first);
    const char *ss = short_sig(e, key);
    if (ss && strncmp(ss, "clan ", 5) == 0) ss = NULL; /* an error clan is listed by its name */
    items_add(l, name, ss ? ss : name, first.data);
    buf_free(&first);
}

/* ---- reading a header from the source (spans: signatures "as written") ---- */

/* Byte offset of (line, col) in src (col counts code points); SIZE_MAX when out of range. */
static size_t src_offset(const char *src, size_t len, int line, int col) {
    size_t i = 0;
    for (int l = 1; l < line; l++) {
        while (i < len && src[i] != '\n') i++;
        if (i >= len) return (size_t)-1;
        i++;
    }
    for (int c = 1; c < col && i < len && src[i] != '\n'; c++) {
        i++;
        while (i < len && ((unsigned char)src[i] & 0xC0) == 0x80) i++;
    }
    return i;
}

enum { SCAN_PARAMS, SCAN_TYPE, SCAN_LINE };

/* Copies source text from src[*pos] into `o`, whitespace runs (and comments) collapsed to one space,
 * strings kept whole. SCAN_PARAMS stops after the `)` that closes the first `(`; SCAN_TYPE stops
 * before a depth-0 `:` or `=>`; SCAN_LINE stops at the end of the logical line. */
static void scan_copy(const char *s, size_t len, size_t *pos, Buf *o, int mode) {
    size_t i = *pos;
    int depth = 0;
    bool space = false;
    size_t start = o->len;
    while (i < len) {
        char c = s[i];
        if (mode == SCAN_PARAMS && depth == 0 && c != '(' && o->len == start) { /* before the `(` */
            if (c == '\n') break;
            i++;
            continue;
        }
        if (depth == 0 && o->len > start) {
            if (mode == SCAN_TYPE && (c == ':' || (c == '=' && i + 1 < len && s[i + 1] == '>'))) break;
            if (mode == SCAN_LINE && c == '\n') break;
        }
        if (c == '#') { /* comment to the end of the line */
            while (i < len && s[i] != '\n') i++;
            if (mode == SCAN_LINE) break;
            space = true;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            space = true;
            i++;
            continue;
        }
        if (space && o->len > start) {
            char last = o->data[o->len - 1];
            bool no_before = c == ')' || c == ']' || c == '}' || c == ',' || c == ':';
            if (last != '(' && last != '[' && last != '{' && !no_before) buf_append(o, " ", 1);
        }
        space = false;
        if (c == '"' || c == '\'') { /* a string, kept as written */
            bool triple = i + 2 < len && s[i + 1] == c && s[i + 2] == c;
            size_t q = triple ? 3 : 1;
            buf_append(o, s + i, q);
            i += q;
            while (i < len) {
                if (s[i] == '\\' && i + 1 < len) {
                    buf_append(o, s + i, 2);
                    i += 2;
                    continue;
                }
                if (s[i] == c && (!triple || (i + 2 < len && s[i + 1] == c && s[i + 2] == c))) {
                    buf_append(o, s + i, q);
                    i += q;
                    break;
                }
                if (!triple && s[i] == '\n') break; /* unterminated: give up on this string */
                buf_append(o, s + i, 1);
                i++;
            }
            continue;
        }
        if (c == '(' || c == '[' || c == '{') depth++;
        if (c == ')' || c == ']' || c == '}') depth--;
        buf_append(o, &c, 1);
        i++;
        if (mode == SCAN_PARAMS && depth == 0 && c == ')') break;
    }
    *pos = i;
}

/* `(a: int, b = 2) -> T` of function node `fn` from its source; NULL when the source is not there. */
static char *header_from_source(const Node *fn, const char *src, size_t len) {
    if (!src) return NULL;
    size_t i = src_offset(src, len, fn->line, fn->col);
    if (i == (size_t)-1 || i >= len) return NULL;
    Buf o;
    buf_init(&o);
    scan_copy(src, len, &i, &o, SCAN_PARAMS);
    if (o.len == 0) {
        buf_free(&o);
        return NULL;
    }
    while (i < len && (src[i] == ' ' || src[i] == '\t')) i++;
    if (i + 1 < len && src[i] == '-' && src[i + 1] == '>') {
        i += 2;
        Buf t;
        buf_init(&t);
        scan_copy(src, len, &i, &t, SCAN_TYPE);
        if (t.len > 0) {
            put(&o, " -> ");
            buf_append(&o, t.data, t.len);
        }
        buf_free(&t);
    }
    char *r = dup_str(o.data);
    buf_free(&o);
    return r;
}

/* `(x, *rest, **kw)`: parameter names only (lambdas, and functions whose source is gone). */
static char *header_from_ast(const Node *fn) {
    Buf o;
    buf_init(&o);
    put(&o, "(");
    const NodeList *ps = &fn->as.func.params;
    for (int i = 0; i < ps->count; i++) {
        const Node *p = ps->items[i];
        if (i > 0) put(&o, ", ");
        if (p->as.param.kind == 1) put(&o, "*");
        else if (p->as.param.kind == 2) put(&o, "**");
        else if (p->as.param.kind == 3) put(&o, "*");
        if (p->as.param.name) put(&o, p->as.param.name);
    }
    put(&o, ")");
    char *r = dup_str(o.data);
    buf_free(&o);
    return r;
}

static char *func_header(const ObjFunction *f) {
    const Node *d = f->decl;
    char *h = d->as.func.is_lambda ? NULL : header_from_source(d, f->src, f->src_len);
    return h ? h : header_from_ast(d);
}

static const char *func_name(const ObjFunction *f) {
    if (f->name) return f->name->chars;
    return f->decl->as.func.name ? f->decl->as.func.name : "kitten";
}

/* ---- renderers ---- */

static void render_function(const ObjFunction *f, Buf *o) {
    char *h = func_header(f);
    if (f->decl->as.func.is_lambda) {
        buf_appendf(o, "kitten%s\n", h);
    } else {
        buf_appendf(o, "%sthink %s%s\n\n", f->decl->as.func.is_zoom ? "zoom " : "", func_name(f), h);
        put_doc(o, f->decl->as.func.doc, "think");
    }
    free(h);
}

static void list_function(Items *l, const char *name, const ObjFunction *f) {
    char *h = func_header(f);
    char disp[512];
    snprintf(disp, sizeof disp, "%s%s", name, h);
    free(h);
    Buf first;
    buf_init(&first);
    const char *doc = f->decl->as.func.doc;
    if (doc && doc[0]) first_sentence(doc, &first);
    items_add(l, name, disp, first.data);
    buf_free(&first);
}

/* The key (`str.upper`, `math.sqrt`, `time.Stopwatch.lap`) of a native; falls back to its name. */
static void native_key(Interp *I, const ObjNative *n, char *key, size_t cap) {
    for (int t = 0; t < TY_COUNT; t++) {
        const Table *m = I->type_clans[t] ? &I->type_clans[t]->methods : NULL;
        if (!m) continue;
        for (int i = 0; i < m->count; i++)
            if (!m->entries[i].deleted && IS_NATIVE(m->entries[i].value) && AS_NATIVE(m->entries[i].value) == n &&
                IS_STR(m->entries[i].key)) {
                snprintf(key, cap, "%s.%s", type_id_name(t), AS_STR(m->entries[i].key)->chars);
                return;
            }
    }
    for (int c = 0; c < I->native_clans.count; c++) {
        const struct Entry *ce = &I->native_clans.entries[c];
        if (ce->deleted || !IS_STR(ce->key) || !IS_CLAN(ce->value)) continue;
        const Table *m = &AS_CLAN(ce->value)->methods;
        for (int i = 0; i < m->count; i++)
            if (!m->entries[i].deleted && IS_NATIVE(m->entries[i].value) && AS_NATIVE(m->entries[i].value) == n &&
                IS_STR(m->entries[i].key)) {
                snprintf(key, cap, "%s.%s", AS_STR(ce->key)->chars, AS_STR(m->entries[i].key)->chars);
                return;
            }
    }
    snprintf(key, cap, "%s", n->name);
}

/* A table page: title (the entry's sig, else `title`), blank line, text or the gap line. */
static void render_key(Buf *o, const char *key, const char *title) {
    const HelpEntry *e = help_find(key);
    put(o, e && e->sig ? e->sig : title);
    put(o, "\n\n");
    if (e && e->text) put(o, e->text);
    else buf_appendf(o, "(No help text yet for %s.)", key);
    put(o, "\n");
}

/* Adds every table entry named `prefix.X` (X has no dot) to `l` (name X). With `want`: 1 keeps only entries
 * whose sig has no '(' (attributes) or no sig (types), 2 keeps only methods (sig has '('), 3 only types (no sig). */
static void items_add_prefixed(Items *l, const char *prefix, int want) {
    const HelpEntry *const tabs[] = {help_core, help_methods, help_topics, help_mods1, help_mods2};
    size_t pl = strlen(prefix);
    for (size_t t = 0; t < sizeof tabs / sizeof tabs[0]; t++)
        for (const HelpEntry *e = tabs[t]; e->key; e++) {
            if (strncmp(e->key, prefix, pl) != 0 || e->key[pl] != '.' || strchr(e->key + pl + 1, '.')) continue;
            bool method = e->sig && strchr(e->sig, '(');
            if (want == 1 && (method || !e->sig)) continue;
            if (want == 2 && !method) continue;
            if (want == 3 && e->sig) continue;
            bool dup = false; /* a type that is also a module member is already listed */
            for (int i = 0; i < l->n; i++)
                if (strcmp(l->v[i].name, e->key + pl + 1) == 0) dup = true;
            if (!dup) items_add_key(l, e->key + pl + 1, e->key);
        }
}

/* help("time.Stopwatch"): a dotted table key shown from the tables alone (no value needed). A type entry
 * (no sig) gets its attributes and methods from the keys under it. */
static bool render_table_key(Buf *o, const char *key) {
    const HelpEntry *e = help_find(key);
    if (!e || !strchr(key, '.') || strncmp(key, "topic:", 6) == 0) return false;
    char title[200];
    snprintf(title, sizeof title, "type %s", key);
    render_key(o, key, title);
    if (!e->sig) {
        Items attrs = {0}, methods = {0};
        items_add_prefixed(&attrs, key, 1);
        items_add_prefixed(&methods, key, 2);
        items_emit(&attrs, o, "Attributes");
        items_emit(&methods, o, "Methods");
    }
    return true;
}

/* help("len"), help("math"): an undotted table key (a builtin or a module) shown from the tables alone. */
static bool render_plain_key(Buf *o, const char *key) {
    const HelpEntry *e = help_find(key);
    if (!e || strchr(key, '.') || strncmp(key, "topic:", 6) == 0) return false;
    render_key(o, key, key);
    if (!e->sig) { /* a module: list what is inside */
        Items l = {0};
        items_add_prefixed(&l, key, 0);
        items_emit(&l, o, "Contents");
    }
    return true;
}

/* The key of a native-made clan (handle or record type), `time.Stopwatch`; NULL when unknown. */
static const char *native_clan_key(Interp *I, const ObjClan *c) {
    for (int i = 0; i < I->native_clans.count; i++) {
        const struct Entry *e = &I->native_clans.entries[i];
        if (!e->deleted && IS_STR(e->key) && IS_CLAN(e->value) && AS_CLAN(e->value) == c)
            return AS_STR(e->key)->chars;
    }
    return NULL;
}

static void methods_of(Interp *I, const char *prefix, const Table *t, Items *l) {
    (void)I;
    char key[200];
    for (int i = 0; i < t->count; i++) {
        const struct Entry *e = &t->entries[i];
        if (e->deleted || !IS_STR(e->key)) continue;
        const char *nm = AS_STR(e->key)->chars;
        if (nm[0] == '_') continue;
        snprintf(key, sizeof key, "%s.%s", prefix, nm);
        items_add_key(l, nm, key);
    }
}

/* A built-in type, an error clan, or a handle/record type. */
static void render_native_type(Interp *I, const ObjClan *c, Buf *o) {
    char title[200];
    const char *key;
    Items methods = {0}, attrs = {0};
    if (c->builtin_type >= 0) {
        key = type_id_name(c->builtin_type);
        snprintf(title, sizeof title, "type %s", key);
        methods_of(I, key, &c->methods, &methods);
    } else if (c->handle_type || c->is_record) {
        key = native_clan_key(I, c);
        if (!key) key = c->name->chars;
        snprintf(title, sizeof title, "type %s", key);
        if (c->handle_type) {
            methods_of(I, key, &c->methods, &methods);
            if (c->handle_type->attrs)
                for (const char *const *a = c->handle_type->attrs; *a; a++) {
                    char k2[200];
                    snprintf(k2, sizeof k2, "%s.%s", key, *a);
                    items_add_key(&attrs, *a, k2);
                }
        } else {
            for (int i = 0; i < c->nfields; i++) {
                char k2[200];
                snprintf(k2, sizeof k2, "%s.%s", key, c->fields[i].name->chars);
                items_add_key(&attrs, c->fields[i].name->chars, k2);
            }
        }
    } else { /* an error clan */
        key = c->name->chars;
        if (c->parent) snprintf(title, sizeof title, "clan %s(%s)", key, c->parent->name->chars);
        else snprintf(title, sizeof title, "clan %s", key);
    }
    render_key(o, key, title);
    items_emit(&attrs, o, "Attributes");
    items_emit(&methods, o, "Methods");
}

/* A user clan: title, note, fields with their types, methods with the first sentence of each note. */
static void render_user_clan(Interp *I, const ObjClan *c, Buf *o) {
    (void)I;
    buf_appendf(o, "clan %s", c->name->chars);
    if (c->parent) buf_appendf(o, "(%s)", c->parent->name->chars);
    put(o, "\n\n");
    put_doc(o, c->decl ? c->decl->as.clan.doc : NULL, "clan");

    /* fields, parents first, as written in each clan's source */
    const ObjClan *chain[64];
    int nchain = 0;
    for (const ObjClan *k = c; k && nchain < 64; k = k->parent) chain[nchain++] = k;
    Buf fields;
    buf_init(&fields);
    for (int ci = nchain - 1; ci >= 0; ci--) {
        const ObjClan *k = chain[ci];
        if (!k->decl) continue;
        const NodeList *ms = &k->decl->as.clan.members;
        int nown = 0;
        for (int i = 0; i < ms->count; i++)
            if (ms->items[i]->kind == N_DECL && !ms->items[i]->as.decl.fixed && ms->items[i]->as.decl.type) nown++;
        int first = k->nfields - nown, idx = 0;
        for (int i = 0; i < ms->count; i++) {
            const Node *m = ms->items[i];
            if (!(m->kind == N_DECL && !m->as.decl.fixed && m->as.decl.type)) continue;
            const Node *nm = m->as.decl.targets.items[0];
            const ClanField *f = first >= 0 && first + idx < k->nfields ? &k->fields[first + idx] : NULL;
            idx++;
            Buf t;
            buf_init(&t);
            if (f && f->src) {
                size_t at = src_offset(f->src, f->src_len, nm->line, nm->col);
                if (at != (size_t)-1) scan_copy(f->src, f->src_len, &at, &t, SCAN_LINE);
            }
            if (t.len == 0) put(&t, nm->as.name.name);
            put(&fields, "  ");
            put(&fields, t.data);
            put(&fields, "\n");
            buf_free(&t);
        }
    }
    if (fields.len > 0) {
        put(o, "\nFields:\n");
        buf_append(o, fields.data, fields.len);
    }
    buf_free(&fields);

    Items methods = {0};
    const Table *mt = &c->methods;
    for (int i = 0; i < mt->count; i++) {
        const struct Entry *e = &mt->entries[i];
        if (e->deleted || !IS_STR(e->key)) continue;
        const char *nm = AS_STR(e->key)->chars;
        if (nm[0] == '_') continue;
        if (IS_FUNCTION(e->value)) {
            list_function(&methods, nm, AS_FUNCTION(e->value));
        } else if (IS_PROPERTY(e->value) && IS_FUNCTION(AS_PROPERTY(e->value)->getter)) {
            const ObjFunction *g = AS_FUNCTION(AS_PROPERTY(e->value)->getter);
            Buf first;
            buf_init(&first);
            if (g->decl->as.func.doc && g->decl->as.func.doc[0]) first_sentence(g->decl->as.func.doc, &first);
            items_add(&methods, nm, nm, first.data);
            buf_free(&first);
        } else {
            items_add(&methods, nm, nm, NULL);
        }
    }
    items_emit(&methods, o, "Methods");
}

static void render_clan(Interp *I, const ObjClan *c, Buf *o) {
    if (c->decl) render_user_clan(I, c, o);
    else render_native_type(I, c, o);
}

static void render_breed(const ObjBreed *b, Buf *o) {
    buf_appendf(o, "breed %s\n\nVariants:\n", b->name->chars);
    for (int i = 0; i < b->count; i++) {
        const BreedVariant *v = &b->variants[i];
        buf_appendf(o, "  %s", v->name->chars);
        if (v->nfields > 0) {
            put(o, "(");
            for (int k = 0; k < v->nfields; k++) buf_appendf(o, "%s%s", k ? ", " : "", v->field_names[k]->chars);
            put(o, ")");
        }
        put(o, "\n");
    }
}

static void render_module(Interp *I, const ObjModule *m, Buf *o) {
    const char *name = m->name->chars;
    buf_appendf(o, "module %s\n\n", name);
    if (m->is_builtin) {
        const HelpEntry *e = help_find(name);
        if (e && e->text) put(o, e->text);
        else buf_appendf(o, "(No help text yet for %s.)", name);
        put(o, "\n");
    } else {
        put_doc(o, m->program ? m->program->as.block.doc : NULL, "file");
    }
    Items l = {0};
    const Table *t = &m->globals;
    for (int i = 0; i < t->count; i++) {
        const struct Entry *e = &t->entries[i];
        if (e->deleted || !IS_STR(e->key)) continue;
        const char *nm = AS_STR(e->key)->chars;
        if (nm[0] == '_') continue;
        if (m->is_builtin) {
            char key[200];
            snprintf(key, sizeof key, "%s.%s", name, nm);
            items_add_key(&l, nm, key);
        } else if (IS_MODULE(e->value)) {
            continue; /* an adopted module is not part of this one's contents */
        } else if (IS_FUNCTION(e->value)) {
            list_function(&l, nm, AS_FUNCTION(e->value));
        } else if (IS_CLAN(e->value) && AS_CLAN(e->value)->decl) {
            const char *d = AS_CLAN(e->value)->decl->as.clan.doc;
            Buf first;
            buf_init(&first);
            if (d && d[0]) first_sentence(d, &first);
            items_add(&l, nm, nm, first.data);
            buf_free(&first);
        } else {
            items_add(&l, nm, nm, NULL);
        }
    }
    if (m->is_builtin) items_add_prefixed(&l, name, 3); /* handle and record types */
    items_emit(&l, o, "Contents");
    (void)I;
}

static void render_native(Interp *I, const ObjNative *n, Buf *o) {
    char key[200];
    native_key(I, n, key, sizeof key);
    render_key(o, key, key);
}

/* ---- topics ---- */

/* A habit-word topic's text is `@see <nyathon word>`: copies the word into `out`. NULL if not a see. */
static const char *see_word(const char *text, char *out, size_t cap) {
    if (!text || strncmp(text, "@see ", 5) != 0) return NULL;
    size_t n = strcspn(text + 5, " \n");
    if (n == 0 || n >= cap) return NULL;
    memcpy(out, text + 5, n);
    out[n] = '\0';
    return out;
}

static void render_topic_list(Buf *o, bool modules) {
    Items l = {0};
    if (modules) {
        put(o, "Modules\n\nLoad one with adopt, for example adopt math. Then help(math) shows\nwhat is inside.\n");
        for (const BuiltinModule *b = module_builtin_list(); b->name; b++) items_add_key(&l, b->name, b->name);
        items_emit(&l, o, "Standard modules");
        return;
    }
    put(o, "Keywords and topics\n\nAsk about one with help(\"word\"), for example help(\"for\").\n");
    const HelpEntry *const tabs[] = {help_core, help_methods, help_topics, help_mods1, help_mods2};
    for (size_t t = 0; t < sizeof tabs / sizeof tabs[0]; t++)
        for (const HelpEntry *e = tabs[t]; e->key; e++) {
            if (strncmp(e->key, "topic:", 6) != 0) continue;
            const char *w = e->key + 6;
            if (strcmp(w, "help") == 0) continue;
            Buf first;
            buf_init(&first);
            char sw[64];
            if (see_word(e->text, sw, sizeof sw)) buf_appendf(&first, "Nyathon uses '%s' instead of '%s'.", sw, w);
            else if (e->text) first_sentence(e->text, &first);
            items_add(&l, w, w, first.data);
            buf_free(&first);
        }
    items_emit(&l, o, "Words");
}

static void render_topic_depth(const char *w, Buf *o, int depth);

static void render_topic(const char *w, Buf *o) { render_topic_depth(w, o, 0); }

static void render_topic_depth(const char *w, Buf *o, int depth) {
    if (strcmp(w, "keywords") == 0 || strcmp(w, "modules") == 0) {
        render_topic_list(o, w[0] == 'm');
        return;
    }
    char key[200];
    snprintf(key, sizeof key, "topic:%s", w);
    const HelpEntry *e = help_find(key);
    char sw[64];
    if (e && see_word(e->text, sw, sizeof sw) && depth < 3) {
        buf_appendf(o, "Nyathon uses '%s' instead of '%s'.\n\n", sw, w);
        char tk[200];
        snprintf(tk, sizeof tk, "topic:%s", sw);
        if (!help_find(tk) && help_find(sw)) render_key(o, sw, sw); /* print -> purr: a builtin page */
        else render_topic_depth(sw, o, depth + 1);
    } else if (e && e->text) {
        put(o, e->text);
        put(o, "\n");
    } else if (is_topic_word(w)) {
        buf_appendf(o, "(No help text yet for %s.)\n", w);
    } else {
        const char *cands[400];
        int n = 0;
        for (int i = 0; i < NTOPIC_WORDS && n < 400; i++) cands[n++] = TOPIC_WORDS[i];
        const HelpEntry *const tabs[] = {help_core, help_methods, help_topics, help_mods1, help_mods2};
        for (size_t t = 0; t < sizeof tabs / sizeof tabs[0]; t++)
            for (const HelpEntry *f = tabs[t]; f->key && n < 400; f++)
                if (strncmp(f->key, "topic:", 6) == 0) cands[n++] = f->key + 6;
        const char *best = closest_name(w, cands, n);
        if (best) buf_appendf(o, "No help for '%s'. Did you mean '%s'?\n", w, best);
        else buf_appendf(o, "No help for '%s'. Try help(\"keywords\").\n", w);
    }
}

/* ---- the builtin ---- */

static void render_value(Interp *I, Value v, Buf *o) {
    if (IS_STR(v)) {
        char tk[200];
        snprintf(tk, sizeof tk, "topic:%s", AS_STR(v)->chars);
        if (!help_find(tk) && (render_table_key(o, AS_STR(v)->chars) || render_plain_key(o, AS_STR(v)->chars))) return;
        render_topic(AS_STR(v)->chars, o);
        return;
    }
    if (IS_FUNCTION(v)) {
        render_function(AS_FUNCTION(v), o);
        return;
    }
    if (IS_NATIVE(v)) {
        render_native(I, AS_NATIVE(v), o);
        return;
    }
    if (IS_BOUND(v)) {
        Value m = AS_BOUND(v)->method;
        if (IS_FUNCTION(m)) {
            render_function(AS_FUNCTION(m), o);
            return;
        }
        if (IS_NATIVE(m)) {
            render_native(I, AS_NATIVE(m), o);
            return;
        }
    }
    if (IS_CLAN(v)) {
        render_clan(I, AS_CLAN(v), o);
        return;
    }
    if (IS_INSTANCE(v)) {
        render_clan(I, AS_INSTANCE(v)->clan, o);
        return;
    }
    if (IS_HANDLE(v)) {
        render_clan(I, ((const ObjHandle *)v.as.obj)->clan, o);
        return;
    }
    if (IS_MODULE(v)) {
        render_module(I, AS_MODULE(v), o);
        return;
    }
    if (IS_BREED(v)) {
        render_breed(AS_BREED(v), o);
        return;
    }
    if (IS_VARIANT(v)) {
        render_breed(AS_VARIANT(v)->breed, o);
        return;
    }
    int t = value_type_id(v);
    if (t >= 0 && I->type_clans[t]) {
        render_clan(I, I->type_clans[t], o);
        return;
    }
    put(o, "(No help for this kind of value.)\n");
}

bool help_native(Interp *I, int argc, Value *argv, ObjDict *kwargs, Value *out) {
    BIND("help", 0, "x");
    Buf o;
    buf_init(&o);
    if (IS_UNDEF(a[0])) {
        const HelpEntry *e = help_find("topic:help");
        put(&o, e && e->text ? e->text : "Welcome to Nyathon's help!");
        put(&o, "\n");
    } else {
        render_value(I, a[0], &o);
    }
    if (o.len > 0) interp_write(I, o.data, o.len);
    buf_free(&o);
    *out = V_VOID;
    return true;
}

/* ---- example checker (--help-examples) ---- */

typedef struct {
    int total, failed, skipped; /* skipped: gui examples on a build without a gui backend */
    FILE *report;
    bool gc_stress;
    bool use_vm;
} ExState;

static void report_fail(FILE *report, int *failed, const char *key, const char *input, const char *want,
                        const char *got, const char *why) {
    (*failed)++;
    fprintf(report, "FAIL %s: nya> %s\n", key, input);
    if (why) fprintf(report, "  %s\n", why);
    fprintf(report, "  expected:\n%s%s  got:\n%s%s", want, want[0] ? "" : "  (nothing)\n", got,
            got[0] ? "" : "  (nothing)\n");
}

/* Indents each line of s by four spaces into a new malloc'd string (for the report). */
static char *indent4(const char *s) {
    Buf b;
    buf_init(&b);
    const char *p = s;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        buf_append(&b, "    ", 4);
        buf_append(&b, p, n);
        buf_append(&b, "\n", 1);
        p += n + (nl ? 1 : 0);
    }
    char *r = dup_str(b.data ? b.data : "");
    buf_free(&b);
    return r;
}

int help_check_repl_text(FILE *report, const char *name, const char *text, bool gc_stress, bool use_vm, int *total) {
    int failed = 0;
    Interp I;
    interp_init(&I);
    I.gc_stress = gc_stress;
    I.use_vm = use_vm;
    char marker;
    I.stack_base = PLAT_STACK_HERE(marker); /* runs on the 64 MB interpreter thread (main.c) */
    I.stack_limit = (size_t)56 * 1024 * 1024;
    Buf cap;
    buf_init(&cap);
    I.capture = &cap;

    const char *p = text;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t ll = nl ? (size_t)(nl - p) : strlen(p);
        if (!(ll >= 5 && strncmp(p, "nya> ", 5) == 0)) {
            p += ll + (nl ? 1 : 0);
            continue;
        }
        /* one input: the `nya> ` line plus its `... ` lines */
        Buf in;
        buf_init(&in);
        buf_append(&in, p + 5, ll - 5);
        buf_append(&in, "\n", 1);
        p += ll + (nl ? 1 : 0);
        for (;;) {
            nl = strchr(p, '\n');
            ll = nl ? (size_t)(nl - p) : strlen(p);
            if (ll >= 4 && strncmp(p, "... ", 4) == 0) buf_append(&in, p + 4, ll - 4);
            else if (ll == 3 && strncmp(p, "...", 3) == 0) { /* a blank continuation line */ }
            else break;
            buf_append(&in, "\n", 1);
            p += ll + (nl ? 1 : 0);
        }
        /* the expected output: lines up to a blank line, the next input, or the end */
        Buf want;
        buf_init(&want);
        while (*p) {
            nl = strchr(p, '\n');
            ll = nl ? (size_t)(nl - p) : strlen(p);
            if (ll == 0 || (ll >= 5 && strncmp(p, "nya> ", 5) == 0)) break;
            buf_append(&want, p, ll);
            buf_append(&want, "\n", 1);
            p += ll + (nl ? 1 : 0);
        }
        (*total)++;
        cap.len = 0;
        if (cap.data) cap.data[0] = '\0';
        int code = 0;
        ReplStatus rs = repl_eval(&I, in.data, in.len, &code);
        const char *got = cap.data ? cap.data : "";
        const char *wt = want.data ? want.data : "";
        /* the input's first line names it in the report */
        char first[200];
        size_t fl = strcspn(in.data, "\n");
        snprintf(first, sizeof first, "%.*s", (int)(fl < sizeof first - 1 ? fl : sizeof first - 1), in.data);
        if (rs != REPL_OK) {
            char *w = indent4(wt), *g = indent4(got);
            report_fail(report, &failed, name, first, w, g, "the example raised an error (see the message above)");
            free(w);
            free(g);
        } else if (strcmp(got, wt) != 0) {
            char *w = indent4(wt), *g = indent4(got);
            report_fail(report, &failed, name, first, w, g, NULL);
            free(w);
            free(g);
        }
        buf_free(&want);
        buf_free(&in);
    }
    repl_session_end();
    I.capture = NULL;
    buf_free(&cap);
    interp_free(&I);
    return failed;
}

static void run_entry_examples(ExState *st, const HelpEntry *e) {
    if (!e->text || !strstr(e->text, "nya> ")) return;
    if (!gui_backend_available() && strncmp(e->key, "gui", 3) == 0 && (e->key[3] == '\0' || e->key[3] == '.')) {
        /* a build without a gui backend (Linux without X11): adopt gui would fail; count, don't run */
        for (const char *p = e->text; p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL)
            if (strncmp(p, "nya> ", 5) == 0) st->skipped++;
        return;
    }
    st->failed += help_check_repl_text(st->report, e->key, e->text, st->gc_stress, st->use_vm, &st->total);
}

int help_run_examples_ex(FILE *report, bool gc_stress, bool use_vm) {
    ExState st = {0, 0, 0, report, gc_stress, use_vm};
    const HelpEntry *const tabs[] = {help_core, help_methods, help_topics, help_mods1, help_mods2};
    for (size_t t = 0; t < sizeof tabs / sizeof tabs[0]; t++)
        for (const HelpEntry *e = tabs[t]; e->key; e++) run_entry_examples(&st, e);
    if (st.skipped)
        fprintf(report, "%d examples, %d failed, %d skipped (no gui in this build)\n", st.total, st.failed,
                st.skipped);
    else
        fprintf(report, "%d examples, %d failed\n", st.total, st.failed);
    fflush(report);
    return st.failed;
}

int help_run_examples(FILE *report) { return help_run_examples_ex(report, false, false); }

/* --help-json: the keyword list, the module names and every table entry, for the VS Code extension. */
void help_export_json(FILE *out) {
    const HelpEntry *const tabs[] = {help_core, help_methods, help_topics, help_mods1, help_mods2};
    fputs("{\"keywords\":[", out);
    bool first = true;
    /* The real keywords: the lexer table plus the soft keywords (contextual, so not in it). */
    static const char *const SOFT[] = {"match", "case", "by", "named", "operator", NULL};
    for (size_t i = 0; lexer_keyword_at(i); i++) {
        if (!first) fputc(',', out);
        first = false;
        diag_json_string(out, lexer_keyword_at(i));
    }
    for (size_t i = 0; SOFT[i]; i++) {
        fputc(',', out);
        diag_json_string(out, SOFT[i]);
    }
    fputs("],\"modules\":[", out);
    first = true;
    for (const BuiltinModule *m = module_builtin_list(); m->name; m++) {
        if (!first) fputc(',', out);
        first = false;
        diag_json_string(out, m->name);
    }
    fputs("],\"entries\":[", out);
    first = true;
    for (size_t t = 0; t < sizeof tabs / sizeof tabs[0]; t++)
        for (const HelpEntry *e = tabs[t]; e->key; e++) {
            if (!first) fputc(',', out);
            first = false;
            fputs("{\"key\":", out);
            diag_json_string(out, e->key);
            fputs(",\"sig\":", out);
            if (e->sig) diag_json_string(out, e->sig); else fputs("null", out);
            fputs(",\"text\":", out);
            if (e->text) diag_json_string(out, e->text); else fputs("null", out);
            fputc('}', out);
        }
    fputs("]}\n", out);
}

/* ---- --help-markdown DIR: the library reference ----
 * Pages: index.md, builtins.md, types.md, errors.md, modules/<name>.md. Deterministic (table order), LF only.
 * Never deletes anything: it only creates or overwrites the files it writes. */

#define MD_GENERATED "<!-- generated by nyathon --help-markdown; do not edit -->\n"

static bool md_is_exception(const HelpEntry *e) {
    size_t n = strlen(e->key);
    if (strchr(e->key, '.')) return false;
    if (n >= 5 && strcmp(e->key + n - 5, "Error") == 0) return true;
    return strcmp(e->key, "StopIteration") == 0 || strcmp(e->key, "KeyboardInterrupt") == 0;
}

static int md_dots(const char *k) {
    int n = 0;
    for (; *k; k++) n += *k == '.';
    return n;
}

/* One line of prose into `o`, Markdown-escaped: a backslash, `*`, `_`, `<` and `>` get a backslash in front. A pair of
 * backticks on the line is an inline code span, copied as is; a backtick with no partner on the line is escaped. */
static void md_escape_line(Buf *o, const char *p, size_t n) {
    for (size_t i = 0; i < n; i++) {
        char c = p[i];
        if (c == '`') {
            size_t j = i + 1;
            while (j < n && p[j] != '`') j++;
            if (j < n) { /* a code span: both backticks and the text between */
                buf_append(o, p + i, j - i + 1);
                i = j;
                continue;
            }
            buf_append(o, "\\", 1);
        } else if (c == '\\' || c == '*' || c == '_' || c == '<' || c == '>') {
            buf_append(o, "\\", 1);
        }
        buf_append(o, &c, 1);
    }
}

/* A paragraph of prose (several lines), each line escaped on its own. */
static void md_escape_text(Buf *o, const char *q, size_t n) {
    size_t i = 0;
    while (i < n) {
        const char *nl = memchr(q + i, '\n', n - i);
        size_t ll = nl ? (size_t)(nl - (q + i)) : n - i;
        md_escape_line(o, q + i, ll);
        i += ll;
        if (nl) {
            buf_append(o, "\n", 1);
            i++;
        }
    }
}

/* One entry: heading (level = `level`), the signature, the prose as paragraphs (escaped; an indented paragraph is a
 * text block and stays as written), then every example of the entry in ONE nya-repl block (blank-line separated,
 * exactly as the checker reads them). */
void help_md_entry(Buf *o, const HelpEntry *e, int level) {
    if (level < 1) level = 1;
    if (level > 6) level = 6;
    for (int i = 0; i < level; i++) put(o, "#");
    buf_appendf(o, " `%s`\n\n", e->key);
    if (e->sig) buf_appendf(o, "```text\n%s\n```\n\n", e->sig);
    Buf prose, ex;
    buf_init(&prose);
    buf_init(&ex);
    const char *p = e->text ? e->text : "";
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t ll = nl ? (size_t)(nl - p) : strlen(p);
        if (!(ll >= 5 && strncmp(p, "nya> ", 5) == 0)) {
            buf_append(&prose, p, ll);
            buf_append(&prose, "\n", 1);
            p += ll + (nl ? 1 : 0);
            continue;
        }
        if (ex.len) buf_append(&ex, "\n", 1); /* a blank line ends the previous expected output */
        for (bool first = true;; first = false) { /* the input: nya> line plus its ... lines */
            nl = strchr(p, '\n');
            ll = nl ? (size_t)(nl - p) : strlen(p);
            if (!first && !((ll >= 4 && strncmp(p, "... ", 4) == 0) || (ll == 3 && strncmp(p, "...", 3) == 0))) break;
            buf_append(&ex, p, ll);
            buf_append(&ex, "\n", 1);
            p += ll + (nl ? 1 : 0);
        }
        while (*p) { /* the expected output: up to a blank line or the next input */
            nl = strchr(p, '\n');
            ll = nl ? (size_t)(nl - p) : strlen(p);
            if (ll == 0 || (ll >= 5 && strncmp(p, "nya> ", 5) == 0)) break;
            buf_append(&ex, p, ll);
            buf_append(&ex, "\n", 1);
            p += ll + (nl ? 1 : 0);
        }
    }
    /* prose paragraphs: split at blank lines; a paragraph with an indented line is kept as a text block */
    const char *q = prose.data ? prose.data : "";
    while (*q) {
        while (*q == '\n') q++;
        if (!*q) break;
        const char *end = q;
        bool indented = false;
        for (;;) {
            if (*end == ' ') indented = true;
            const char *nl = strchr(end, '\n');
            if (!nl) { end += strlen(end); break; }
            end = nl + 1;
            if (*end == '\n' || *end == '\0') break;
        }
        size_t n = (size_t)(end - q);
        while (n && q[n - 1] == '\n') n--;
        if (indented) put(o, "```text\n");
        if (indented) buf_append(o, q, n);
        else md_escape_text(o, q, n);
        put(o, indented ? "\n```\n\n" : "\n\n");
        q = end;
    }
    if (ex.len) {
        put(o, "```nya-repl\n");
        buf_append(o, ex.data, ex.len);
        put(o, "```\n\n");
    }
    buf_free(&prose);
    buf_free(&ex);
}

static int md_write(const char *dir, const char *rel, const Buf *b) {
    size_t n = strlen(dir) + strlen(rel) + 2;
    char *path = malloc(n);
    if (!path) buf_oom();
    snprintf(path, n, "%s/%s", dir, rel);
    FILE *f = plat_fopen(path, "wb");
    int rc = 0;
    if (!f) {
        fprintf(stderr, "HISS! Can't write '%s'.\n", path);
        rc = 1;
    } else {
        if ((b->len && fwrite(b->data, 1, b->len, f) != b->len) || fclose(f) != 0) {
            fprintf(stderr, "HISS! Can't write '%s'.\n", path);
            rc = 1;
        }
    }
    free(path);
    return rc;
}

static void md_page_start(Buf *o, const char *title) {
    put(o, MD_GENERATED);
    buf_appendf(o, "\n# %s\n\n", title);
}

/* The module name of a mods-table key ("gui.Window.circle" -> "gui"), a new string sized to fit (caller frees). */
static char *md_module_of(const char *key) {
    size_t n = strcspn(key, ".");
    char *out = malloc(n + 1);
    if (!out) buf_oom();
    memcpy(out, key, n);
    out[n] = 0;
    return out;
}

int help_write_markdown(const char *dir) {
    PlatStat st;
    if (plat_stat(dir, &st) != 0 || st.kind != 2) {
        fprintf(stderr, "HISS! Can't write the reference: '%s' is not an existing folder.\n", dir);
        return 2;
    }
    size_t ml = strlen(dir) + 9;
    char *moddir = malloc(ml);
    if (!moddir) buf_oom();
    snprintf(moddir, ml, "%s/modules", dir);
    if (plat_stat(moddir, &st) != 0 || st.kind != 2) {
        if (plat_mkdir(moddir) != 0) {
            fprintf(stderr, "HISS! Can't create the folder '%s'.\n", moddir);
            free(moddir);
            return 1;
        }
    }
    free(moddir);

    int rc = 0;
    Buf b;

    /* builtins.md */
    buf_init(&b);
    md_page_start(&b, "Built-in functions");
    for (const HelpEntry *e = help_core; e->key; e++)
        if (e->sig && !strchr(e->key, '.') && strncmp(e->key, "topic:", 6) != 0) help_md_entry(&b, e, 2);
    rc |= md_write(dir, "builtins.md", &b);
    buf_free(&b);

    /* types.md: each type (a help_core entry that is not a builtin or an error) with its methods */
    buf_init(&b);
    md_page_start(&b, "Types and their methods");
    for (const HelpEntry *e = help_core; e->key; e++) {
        if (e->sig || strncmp(e->key, "topic:", 6) == 0 || md_is_exception(e)) continue;
        help_md_entry(&b, e, 2);
        size_t kl = strlen(e->key);
        for (const HelpEntry *m = help_methods; m->key; m++)
            if (strncmp(m->key, e->key, kl) == 0 && m->key[kl] == '.') help_md_entry(&b, m, 3);
    }
    for (const HelpEntry *m = help_methods; m->key; m++) { /* methods of a type with no entry of its own */
        char *ty = md_module_of(m->key);
        const HelpEntry *t = help_find(ty);
        free(ty);
        if (!t || t->sig || md_is_exception(t)) help_md_entry(&b, m, 3);
    }
    rc |= md_write(dir, "types.md", &b);
    buf_free(&b);

    /* errors.md */
    buf_init(&b);
    md_page_start(&b, "Errors");
    for (const HelpEntry *e = help_core; e->key; e++)
        if (!e->sig && md_is_exception(e)) help_md_entry(&b, e, 2);
    rc |= md_write(dir, "errors.md", &b);
    buf_free(&b);

    /* modules/<name>.md, in order of first appearance; index.md lines are collected on the way */
    const HelpEntry *const mtabs[] = {help_mods1, help_mods2};
    Buf idx;
    buf_init(&idx);
    char **seen = NULL; /* the module names so far, each its own allocation (no fixed sizes) */
    size_t nseen = 0, capseen = 0;
    for (int t = 0; t < 2; t++)
        for (const HelpEntry *e = mtabs[t]; e->key; e++) {
            if (strncmp(e->key, "topic:", 6) == 0) continue;
            char *mod = md_module_of(e->key);
            bool dup = false;
            for (size_t i = 0; i < nseen; i++) dup |= strcmp(seen[i], mod) == 0;
            if (dup) {
                free(mod);
                continue;
            }
            if (nseen == capseen) {
                capseen = capseen ? capseen * 2 : 64;
                seen = realloc(seen, capseen * sizeof *seen);
                if (!seen) buf_oom();
            }
            seen[nseen++] = mod; /* freed at the end */
            Buf pg;
            buf_init(&pg);
            put(&pg, MD_GENERATED);
            put(&pg, "\n");
            const HelpEntry *me = help_find(mod);
            bool have_top = false;
            for (int u = 0; u < 2 && me; u++)
                for (const HelpEntry *x = mtabs[u]; x->key; x++) if (x == me) have_top = true;
            if (have_top) help_md_entry(&pg, me, 1);
            else buf_appendf(&pg, "# `%s`\n\n", mod);
            size_t kl = strlen(mod);
            for (int u = 0; u < 2; u++)
                for (const HelpEntry *x = mtabs[u]; x->key; x++)
                    if (strncmp(x->key, mod, kl) == 0 && x->key[kl] == '.') help_md_entry(&pg, x, 1 + md_dots(x->key));
            size_t rl = strlen(mod) + 12;
            char *rel = malloc(rl);
            if (!rel) buf_oom();
            snprintf(rel, rl, "modules/%s.md", mod);
            rc |= md_write(dir, rel, &pg);
            buf_free(&pg);
            buf_appendf(&idx, "- [`%s`](%s)", mod, rel);
            free(rel);
            if (have_top && me->text && me->text[0]) {
                Buf fs;
                buf_init(&fs);
                first_sentence(me->text, &fs);
                put(&idx, " - ");
                md_escape_text(&idx, fs.data ? fs.data : "", fs.len);
                buf_free(&fs);
            }
            put(&idx, "\n");
        }
    for (size_t i = 0; i < nseen; i++) free(seen[i]);
    free(seen);

    /* index.md */
    buf_init(&b);
    md_page_start(&b, "Standard library reference");
    put(&b, "- [Built-in functions](builtins.md) - the functions that are always there.\n");
    put(&b, "- [Types and their methods](types.md) - str, list, dict, set and the other types.\n");
    put(&b, "- [Errors](errors.md) - the error clans.\n");
    put(&b, "\n## Modules\n\n");
    buf_append(&b, idx.data ? idx.data : "", idx.len);
    rc |= md_write(dir, "index.md", &b);
    buf_free(&b);
    buf_free(&idx);
    return rc;
}
