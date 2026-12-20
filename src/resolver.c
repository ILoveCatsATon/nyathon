/* Resolver: static pass over the AST.
 *
 * Scopes: the module (everything global, found by name at runtime), every
 * function/lambda (one env each), and every comprehension (one env each).
 * Each function and comprehension scope is pre-scanned for its declarations
 * before its body is walked, so a read before the declaration (or from a
 * nested function) still resolves to the local slot. The annotations written
 * into the AST are documented in codebase-map.md.
 *
 * The first error wins. Habit-word reads (print, True, return ...) are
 * collected and checked at the end, once every declaration in the module is
 * known, so a hard error elsewhere is reported in preference to them.
 */
#include "resolver.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "buf.h"
#include "common.h"

/* ---- name maps: dense entries (index = slot) + open-addressing index ---- */

typedef struct Ent {
    const char *name;
    Node *type; /* annotation of a declaration (first one wins) */
    Node *at;   /* pride/outer statement name node, for error positions */
    bool fixed;
} Ent;

typedef struct NameMap {
    Ent *ents;
    int n, cap;
    int *index; /* entry index + 1, 0 = empty */
    int icap;   /* 0 or a power of two */
} NameMap;

static uint32_t name_hash(const char *s) {
    uint32_t h = 2166136261u;
    for (; *s; s++) h = (h ^ (unsigned char)*s) * 16777619u;
    return h;
}

static int nm_find(const NameMap *m, const char *name) {
    if (m->icap == 0) return -1;
    uint32_t mask = (uint32_t)m->icap - 1;
    for (uint32_t i = name_hash(name) & mask;; i = (i + 1) & mask) {
        int k = m->index[i];
        if (k == 0) return -1;
        if (strcmp(m->ents[k - 1].name, name) == 0) return k - 1;
    }
}

static void nm_reindex(Arena *a, NameMap *m, int icap) {
    m->index = arena_alloc(a, size_mul((size_t)icap, sizeof(int)));
    m->icap = icap;
    uint32_t mask = (uint32_t)icap - 1;
    for (int e = 0; e < m->n; e++) {
        uint32_t i = name_hash(m->ents[e].name) & mask;
        while (m->index[i]) i = (i + 1) & mask;
        m->index[i] = e + 1;
    }
}

/* Index of `name`, adding it when absent (*is_new tells which). */
static int nm_add(Arena *a, NameMap *m, const char *name, bool *is_new) {
    int found = nm_find(m, name);
    if (found >= 0) {
        if (is_new) *is_new = false;
        return found;
    }
    if (m->n == m->cap) {
        int ncap = m->cap ? m->cap * 2 : 8;
        Ent *ne = arena_alloc(a, size_mul((size_t)ncap, sizeof(Ent)));
        if (m->n) memcpy(ne, m->ents, (size_t)m->n * sizeof(Ent));
        m->ents = ne;
        m->cap = ncap;
    }
    m->ents[m->n].name = name;
    m->n++;
    if ((size_t)m->n * 2 > (size_t)m->icap) nm_reindex(a, m, m->icap ? m->icap * 2 : 16);
    else {
        uint32_t mask = (uint32_t)m->icap - 1;
        uint32_t i = name_hash(name) & mask;
        while (m->index[i]) i = (i + 1) & mask;
        m->index[i] = m->n;
    }
    if (is_new) *is_new = true;
    return m->n - 1;
}

/* ---- scopes and resolver state ---- */

typedef enum { SC_MODULE, SC_FUNC, SC_COMP } ScopeKind;

typedef struct LoopCtx {
    const char *label;
    struct LoopCtx *up;
} LoopCtx;

typedef struct Scope {
    struct Scope *parent;
    ScopeKind kind;
    NameMap vars, prides, outers;
    const Node **walrus; /* walrus target names seen by the pre-scan */
    int nwalrus, capwalrus;
    LoopCtx *loops;
    int in_catch; /* >0 while walking a catch block of this scope's own code */
    bool is_gen;  /* function scope whose own body contains `drop` (pre-scan) */
    const Node *drop_at; /* first `drop` of that body, for the born error */
    bool is_method;      /* a clan method scope: `myself` lives at myself_slot */
    int myself_slot;
    bool is_static;      /* a @static method scope: no `myself`, no `elder` */
    bool in_zoom;        /* inside a zoom think body (comprehensions inherit it; genexps, thinks, kittens don't) */
    bool escapes;        /* function scope: its own code has a construct that can keep the call env past the call (mark_escape) */
} Scope;

typedef struct Res {
    Arena *a;
    const char *file;
    Diag *err;
    Scope *mod, *cur, *ps; /* ps: scope being pre-scanned */
    NameMap all;           /* every name declared anywhere */
    Node **pend;           /* habit-word reads that resolved to unknown globals */
    int npend, cappend;
    TopThink *tops;
    int ntops, captops;
    DiagList *diags;       /* collect mode (resolve_program_all): one error per failed statement; NULL = first-error mode */
} Res;

static bool fail(Res *r, const char *kind, const Node *at, int span, const char *fmt, ...) {
    char msg[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    diag_set(r->err, kind, r->file, at->line, at->col, span > 0 ? span : 1, "%s", msg);
    return false;
}

static Scope *scope_new(Res *r, ScopeKind kind, Scope *parent) {
    Scope *s = arena_alloc(r->a, sizeof(Scope));
    s->kind = kind;
    s->parent = parent;
    return s;
}

/* Declares `name` in scope `s`; returns its slot (dense index). */
static int declare(Res *r, Scope *s, const char *name, Node *type, bool fixed, bool *is_new) {
    int i = nm_add(r->a, &s->vars, name, is_new);
    Ent *e = &s->vars.ents[i];
    if (type && !e->type) e->type = type;
    if (fixed) e->fixed = true;
    nm_add(r->a, &r->all, name, NULL);
    return i;
}

/* ---- python-habit hints ---- */

static const struct { const char *old, *neu; } HABITS[] = {
    { "True", "awake" },     { "False", "asleep" },    { "None", "void" },
    { "print", "purr" },     { "input", "meow" },      { "self", "myself" },
    { "return", "bring_back" }, { "raise", "hiss" },   { "del", "shoo" },
    { "yield", "drop" },     { "global", "pride" },    { "nonlocal", "outer" },
    { "assert", "insist" },
};

static const char *habit_for(const char *name) {
    for (size_t i = 0; i < sizeof HABITS / sizeof HABITS[0]; i++)
        if (strcmp(HABITS[i].old, name) == 0) return HABITS[i].neu;
    return NULL;
}

static bool fail_habit(Res *r, const Node *n, const char *neu) {
    return fail(r, "NameError", n, n->span, "Nyathon uses '%s' instead of '%s'.", neu,
                n->as.name.name);
}

/* ---- generic child walk ---- */

typedef bool (*ChildFn)(Res *, Node *);

#define CH(x)                                                                \
    do {                                                                     \
        Node *c_ = (x);                                                      \
        if (c_ && !f(r, c_)) return false;                                   \
    } while (0)
#define CHL(list)                                                            \
    do {                                                                     \
        for (int i_ = 0; i_ < (list).count; i_++) CH((list).items[i_]);      \
    } while (0)

/* Calls f on every child of n in source order (NULL children skipped). */
static bool each_child(Res *r, Node *n, ChildFn f) {
    switch (n->kind) {
    case N_INT: case N_FLOAT: case N_STRING: case N_BOOL: case N_VOID: case N_NAME:
    case N_MYSELF: case N_ELDER: case N_SCRATCH: case N_LEAP: case N_NAP: case N_KIND_COUNT:
        return true;
    case N_TEMPLATE: CHL(n->as.tmpl.parts); return true;
    case N_UNARY: case N_BINARY: case N_AUG_ASSIGN: case N_AND: case N_OR: case N_COALESCE:
    case N_NOT: case N_STARRED: case N_DOUBLESTARRED: case N_WALRUS:
        CH(n->as.bin.a); CH(n->as.bin.b); return true;
    case N_COMPARE: CHL(n->as.cmp.operands); return true;
    case N_TERNARY: case N_IF:
        CH(n->as.cond.cond); CH(n->as.cond.then); CH(n->as.cond.els); return true;
    case N_RANGE: CH(n->as.range.start); CH(n->as.range.end); CH(n->as.range.step); return true;
    case N_CALL: CH(n->as.call.callee); CHL(n->as.call.args); return true;
    case N_INDEX: case N_OPT_INDEX: CH(n->as.index.obj); CH(n->as.index.index); return true;
    case N_SLICE:
        CH(n->as.slice.obj); CH(n->as.slice.lo); CH(n->as.slice.hi); CH(n->as.slice.step);
        return true;
    case N_ATTR: case N_OPT_ATTR: CH(n->as.attr.obj); return true;
    case N_LIST: case N_TUPLE: case N_SET: case N_DICT: case N_DICT_PATTERN_TARGET:
        CHL(n->as.list.items); return true;
    case N_LISTCOMP: case N_DICTCOMP: case N_SETCOMP: case N_GENEXP:
        CH(n->as.comp.elt); CH(n->as.comp.val); CHL(n->as.comp.fors); return true;
    case N_COMP_FOR: CHL(n->as.compfor.targets); CH(n->as.compfor.iter); CHL(n->as.compfor.conds);
        return true;
    case N_KWARG: CH(n->as.kwarg.value); return true;
    case N_PARAM: CH(n->as.param.type); CH(n->as.param.def); return true;
    case N_CATCH: CH(n->as.catch_.type); CH(n->as.catch_.body); return true;
    case N_LAMBDA: case N_FUNC:
        CHL(n->as.func.params); CH(n->as.func.ret_type); CH(n->as.func.body); return true;
    case N_PROGRAM: case N_BLOCK: CHL(n->as.block.stmts); return true;
    case N_EXPR_STMT: case N_RETURN: case N_HISS: case N_DEFER: case N_DROP: case N_DROP_FROM:
    case N_WAIT_FOR:
        CH(n->as.ret.value); return true;
    case N_DECL: CHL(n->as.decl.targets); CH(n->as.decl.type); CH(n->as.decl.value); return true;
    case N_ASSIGN: CHL(n->as.assign.targets); CH(n->as.assign.value); return true;
    case N_WHILE: case N_REPEAT: CH(n->as.loop.cond); CH(n->as.loop.body); return true;
    case N_FOR: CHL(n->as.forl.targets); CH(n->as.forl.iter); CH(n->as.forl.body); return true;
    case N_TRY: CH(n->as.try_.body); CHL(n->as.try_.catches); CH(n->as.try_.always); return true;
    case N_INSIST: CH(n->as.insist.cond); CH(n->as.insist.msg); return true;
    case N_PRIDE: case N_OUTER: case N_SHOO: CHL(n->as.names.names); return true;
    case N_WITH: CHL(n->as.with.items); CH(n->as.with.body); return true;
    case N_DECORATED: CHL(n->as.deco.decorators); CH(n->as.deco.target); return true;
    case N_CLAN: CH(n->as.clan.parent); CHL(n->as.clan.members); return true;
    case N_BREED: CHL(n->as.breed.variants); return true;
    case N_VARIANT: CH(n->as.variant.value); return true;
    case N_MATCH: CH(n->as.match.subject); CHL(n->as.match.cases); return true;
    case N_CASE: CH(n->as.case_.pattern); CH(n->as.case_.guard); CH(n->as.case_.body); return true;
    case N_PAT_VALUE: case N_PAT_RANGE: CH(n->as.ret.value); return true;
    case N_PAT_CAPTURE: case N_PAT_WILD: case N_PAT_STAR: return true;
    case N_PAT_OR: case N_PAT_SEQ: case N_PAT_DICT: CHL(n->as.list.items); return true;
    case N_PAT_CLASS: CH(n->as.patcls.cls); CHL(n->as.patcls.args); CHL(n->as.patcls.kwargs); return true;
    case N_PAT_AS: CH(n->as.pas.pattern); return true;
    case N_ADOPT: case N_IMPORT_NAME: return true;
    }
    return true;
}

/* ---- pre-scan: declarations of one scope ---- */

static void push_top(Res *r, const char *name, int line) {
    if (r->ntops == r->captops) {
        int ncap = r->captops ? r->captops * 2 : 16;
        TopThink *nt = arena_alloc(r->a, size_mul((size_t)ncap, sizeof(TopThink)));
        if (r->ntops) memcpy(nt, r->tops, (size_t)r->ntops * sizeof(TopThink));
        r->tops = nt;
        r->captops = ncap;
    }
    r->tops[r->ntops].name = name;
    r->tops[r->ntops].line = line;
    r->ntops++;
}

/* Declares every name a target binds (names, *name, tuple/list/dict patterns).
   Attribute/index targets bind nothing. `type` goes to a lone plain name. */
static void declare_targets(Res *r, Scope *s, Node *t, Node *type, bool fixed) {
    switch (t->kind) {
    case N_NAME: declare(r, s, t->as.name.name, type, fixed, NULL); break;
    case N_STARRED: declare_targets(r, s, t->as.bin.a, NULL, fixed); break;
    case N_TUPLE: case N_LIST: case N_DICT_PATTERN_TARGET:
        for (int i = 0; i < t->as.list.items.count; i++)
            declare_targets(r, s, t->as.list.items.items[i], NULL, fixed);
        break;
    default: break;
    }
}

static void declare_top_name(Res *r, Scope *s, const char *name, int line) {
    bool is_new;
    declare(r, s, name, NULL, false, &is_new);
    if (is_new && s->kind == SC_MODULE) push_top(r, name, line);
}

static void declare_func_name(Res *r, Scope *s, const Node *f) {
    declare_top_name(r, s, f->as.func.name, f->line);
}

static void note_walrus(Res *r, Scope *s, const Node *name) {
    if (s->nwalrus == s->capwalrus) {
        int ncap = s->capwalrus ? s->capwalrus * 2 : 4;
        const Node **nw = arena_alloc(r->a, size_mul((size_t)ncap, sizeof(Node *)));
        if (s->nwalrus) memcpy(nw, s->walrus, (size_t)s->nwalrus * sizeof(Node *));
        s->walrus = nw;
        s->capwalrus = ncap;
    }
    s->walrus[s->nwalrus++] = name;
}

/* Walks statements and expressions of the scope r->ps without entering
   nested functions or lambdas (their own scopes). Cannot fail. */
static bool prescan(Res *r, Node *n) {
    Scope *s = r->ps;
    for (;;) {
        switch (n->kind) {
        case N_LAMBDA: return true;
        case N_FUNC: declare_func_name(r, s, n); return true;
        case N_DECORATED: /* decorators, then the think or clan they wrap */
            for (int i = 0; i < n->as.deco.decorators.count; i++)
                prescan(r, n->as.deco.decorators.items[i]);
            n = n->as.deco.target;
            continue;
        case N_DECL: {
            NodeList *ts = &n->as.decl.targets;
            Node *ty = ts->count == 1 && ts->items[0]->kind == N_NAME ? n->as.decl.type : NULL;
            for (int i = 0; i < ts->count; i++)
                declare_targets(r, s, ts->items[i], ty, n->as.decl.fixed);
            if (n->as.decl.value) prescan(r, n->as.decl.value);
            return true;
        }
        case N_FOR:
            for (int i = 0; i < n->as.forl.targets.count; i++)
                declare_targets(r, s, n->as.forl.targets.items[i], NULL, false);
            prescan(r, n->as.forl.iter);
            n = n->as.forl.body;
            continue;
        case N_TRY:
            prescan(r, n->as.try_.body);
            for (int i = 0; i < n->as.try_.catches.count; i++) {
                Node *c = n->as.try_.catches.items[i];
                if (c->as.catch_.name) declare(r, s, c->as.catch_.name, NULL, false, NULL);
                prescan(r, c->as.catch_.body);
            }
            if (!n->as.try_.always) return true;
            n = n->as.try_.always;
            continue;
        case N_WITH:
            for (int i = 0; i + 1 < n->as.with.items.count; i += 2) {
                prescan(r, n->as.with.items.items[i]);
                Node *t = n->as.with.items.items[i + 1];
                if (t) declare_targets(r, s, t, NULL, false);
            }
            n = n->as.with.body;
            continue;
        case N_PRIDE: case N_OUTER:
            if (s->kind == SC_MODULE) return true; /* resolved (or rejected) in the walk */
            for (int i = 0; i < n->as.names.names.count; i++) {
                Node *nm = n->as.names.names.items[i];
                NameMap *m = n->kind == N_PRIDE ? &s->prides : &s->outers;
                int k = nm_add(r->a, m, nm->as.name.name, NULL);
                if (!m->ents[k].at) m->ents[k].at = nm;
            }
            return true;
        case N_CLAN: /* the name joins this scope; method bodies are their own scopes */
            declare_top_name(r, s, n->as.clan.name, n->line);
            for (int i = 0; i < n->as.clan.members.count; i++) {
                Node *m = n->as.clan.members.items[i];
                if (m->kind == N_DECL && m->as.decl.value) prescan(r, m->as.decl.value);
                if (m->kind == N_DECORATED) /* member decorators run in this scope */
                    for (int j = 0; j < m->as.deco.decorators.count; j++)
                        prescan(r, m->as.deco.decorators.items[j]);
            }
            return true;
        case N_BREED: /* the name joins this scope; variant values are expressions of this scope */
            declare_top_name(r, s, n->as.breed.name, n->line);
            for (int i = 0; i < n->as.breed.variants.count; i++)
                if (n->as.breed.variants.items[i]->as.variant.value)
                    prescan(r, n->as.breed.variants.items[i]->as.variant.value);
            return true;
        case N_DROP:
        case N_DROP_FROM:
            if (s->kind == SC_FUNC) {
                if (!s->is_gen) s->drop_at = n;
                s->is_gen = true;
            }
            n = n->as.ret.value;
            continue;
        case N_PAT_CAPTURE: /* a capture is a local of the enclosing function (global at module level) */
            declare(r, s, n->as.name.name, NULL, false, NULL);
            return true;
        case N_PAT_STAR:
            if (n->as.name.name) declare(r, s, n->as.name.name, NULL, false, NULL);
            return true;
        case N_PAT_AS:
            declare(r, s, n->as.pas.name, NULL, false, NULL);
            n = n->as.pas.pattern;
            continue;
        case N_ADOPT: /* the bound names are module-level declarations; a function gets an error later */
            if (s->kind != SC_MODULE) return true;
            if (!n->as.adopt.is_from) {
                if (n->as.adopt.alias) declare(r, s, n->as.adopt.alias, NULL, false, NULL);
                else {
                    const char *dot = strchr(n->as.adopt.module, '.');
                    size_t len = dot ? (size_t)(dot - n->as.adopt.module) : strlen(n->as.adopt.module);
                    declare(r, s, arena_strdup(r->a, n->as.adopt.module, len), NULL, false, NULL);
                }
            }
            for (int i = 0; i < n->as.adopt.names.count; i++) {
                const Node *it = n->as.adopt.names.items[i];
                declare(r, s, it->as.adopt.alias ? it->as.adopt.alias : it->as.adopt.module, NULL,
                        false, NULL);
            }
            return true;
        case N_WALRUS:
            note_walrus(r, s, n->as.bin.a);
            n = n->as.bin.b;
            continue;
        case N_IF:
            prescan(r, n->as.cond.cond);
            prescan(r, n->as.cond.then);
            if (!n->as.cond.els) return true;
            n = n->as.cond.els; /* iterative: elif chains can be ~10k long */
            continue;
        default: return each_child(r, n, prescan);
        }
    }
}

/* After the pre-scan: declare walrus targets that are not pride/outer names,
   and reject names that are both declared and pride/outer. */
static bool finish_scope(Res *r, Scope *s) {
    for (int i = 0; i < s->nwalrus; i++) {
        const char *nm = s->walrus[i]->as.name.name;
        if (nm_find(&s->prides, nm) < 0 && nm_find(&s->outers, nm) < 0)
            declare(r, s, nm, NULL, false, NULL);
    }
    for (int pass = 0; pass < 2; pass++) {
        NameMap *m = pass == 0 ? &s->prides : &s->outers;
        for (int i = 0; i < m->n; i++)
            if (nm_find(&s->vars, m->ents[i].name) >= 0) {
                const Node *at = m->ents[i].at;
                return fail(r, "NameError", at, at->span,
                            "'%s' is declared in this function, so it can't also be '%s'.",
                            m->ents[i].name, pass == 0 ? "pride" : "outer");
            }
    }
    return true;
}

/* ---- name lookup ---- */

typedef struct Hit {
    Scope *sc;
    int idx;   /* entry index in sc->vars, -1 = not declared */
    int depth; /* scopes up from the start scope; -1 = module/global */
} Hit;

static Hit lookup(Res *r, Scope *s, const char *name) {
    int d = 0;
    for (Scope *c = s; c; c = c->parent, d++) {
        if (c->kind == SC_MODULE) return (Hit){ c, nm_find(&c->vars, name), -1 };
        if (c->kind == SC_FUNC && nm_find(&c->prides, name) >= 0)
            return (Hit){ r->mod, nm_find(&r->mod->vars, name), -1 };
        int i = nm_find(&c->vars, name);
        if (i >= 0) return (Hit){ c, i, d };
    }
    return (Hit){ r->mod, -1, -1 };
}

static void set_hit(Node *n, Hit h, int off) {
    n->as.name.depth = h.depth < 0 ? -1 : h.depth + off;
    n->as.name.slot = h.depth < 0 ? -1 : h.idx;
}

static bool res_node(Res *r, Node *n);

/* Collect mode: the resolver state a statement can push or pop without popping it again
   when it fails. A failed statement is recorded, then the walk goes on from this snapshot. */
typedef struct ResCtx {
    Scope *cur, *ps;
    LoopCtx *loops;
    int in_catch;
    bool in_zoom;
} ResCtx;

static ResCtx ctx_save(const Res *r) {
    return (ResCtx){ r->cur, r->ps, r->cur->loops, r->cur->in_catch, r->cur->in_zoom };
}

static void ctx_restore(Res *r, const ResCtx *c) {
    r->cur = c->cur;
    r->ps = c->ps;
    r->cur->loops = c->loops;
    r->cur->in_catch = c->in_catch;
    r->cur->in_zoom = c->in_zoom;
}

/* The statement just failed (r->err holds its first error): record it and restore the context. */
static void collect_failed(Res *r, const ResCtx *c) {
    diaglist_add(r->diags, r->err, DIAG_RESOLVE);
    ctx_restore(r, c);
}

/* Every statement of a list, in collect mode: a failure is recorded and the next one still runs. */
static void res_stmts_all(Res *r, NodeList *l) {
    for (int i = 0; i < l->count; i++) {
        ResCtx c = ctx_save(r);
        if (!res_node(r, l->items[i])) collect_failed(r, &c);
    }
}

static bool read_name(Res *r, Node *n) {
    Hit h = lookup(r, r->cur, n->as.name.name);
    set_hit(n, h, 0);
    if (h.depth < 0 && h.idx < 0 && habit_for(n->as.name.name)) {
        if (r->npend == r->cappend) {
            int ncap = r->cappend ? r->cappend * 2 : 8;
            Node **np = arena_alloc(r->a, size_mul((size_t)ncap, sizeof(Node *)));
            if (r->npend) memcpy(np, r->pend, (size_t)r->npend * sizeof(Node *));
            r->pend = np;
            r->cappend = ncap;
        }
        r->pend[r->npend++] = n;
    }
    return true;
}

static bool fail_fixed(Res *r, const Node *n) {
    return fail(r, "TypeError", n, n->span, "'%s' is fixed and can't be changed.",
                n->as.name.name);
}

static bool never_declared(Res *r, Scope *s, Node *n) {
    const char *name = n->as.name.name;
    const char *neu = habit_for(name);
    if (neu) return fail_habit(r, n, neu);
    int count = 0;
    for (Scope *c = s; c; c = c->parent) count += c->vars.n;
    const char **cands = arena_alloc(r->a, size_mul((size_t)count + 1, sizeof(char *)));
    int k = 0;
    for (Scope *c = s; c; c = c->parent)
        for (int i = 0; i < c->vars.n; i++) cands[k++] = c->vars.ents[i].name;
    const char *close = closest_name(name, cands, k);
    fail(r, "NameError", n, n->span, "'%s' was never declared.", name);
    if (close)
        diag_hint(r->err, "Did you mean '%s'? To create a new variable, write: cat %s = ...", close,
                  name);
    else diag_hint(r->err, "To create a new variable, write: cat %s = ...", name);
    return false;
}

/* Plain assignment (or walrus) to a name, resolved from scope `s`.
   `off` = comprehension scopes between the current scope and `s`. */
static bool assign_name(Res *r, Scope *s, Node *t, int off) {
    const char *nm = t->as.name.name;
    Hit h = lookup(r, s, nm);
    bool own_pride = s->kind == SC_FUNC && nm_find(&s->prides, nm) >= 0;
    bool own_outer = s->kind == SC_FUNC && nm_find(&s->outers, nm) >= 0;
    if (h.depth >= 0) {
        if (h.depth > 0 && !own_outer)
            return fail(r, "NameError", t, t->span,
                        "'%s' belongs to an outer function. Write 'outer %s' first.", nm, nm);
        if (h.sc->vars.ents[h.idx].fixed) return fail_fixed(r, t);
        set_hit(t, h, off);
        return true;
    }
    if (s->kind == SC_MODULE || own_pride) {
        if (h.idx < 0 && s->kind == SC_MODULE) return never_declared(r, s, t);
        if (h.idx >= 0 && h.sc->vars.ents[h.idx].fixed) return fail_fixed(r, t);
    } else if (h.idx >= 0) {
        return fail(r, "NameError", t, t->span,
                    "'%s' is a module variable. Write 'pride %s' first.", nm, nm);
    } else {
        return never_declared(r, s, t);
    }
    set_hit(t, h, off);
    return true;
}

/* A declaration/binding target (for, catch, with, cat): names get the slot
   the pre-scan gave them; attribute/index targets are ordinary reads. */
static bool bind_target(Res *r, Node *t, bool chk) {
    switch (t->kind) {
    case N_NAME: {
        if (chk) {
            Hit h = lookup(r, r->cur, t->as.name.name);
            if (h.idx >= 0 && h.sc->vars.ents[h.idx].fixed) return fail_fixed(r, t);
        }
        if (r->cur->kind == SC_MODULE) {
            t->as.name.depth = -1;
            t->as.name.slot = -1;
        } else {
            int i = nm_find(&r->cur->vars, t->as.name.name);
            NYA_ASSERT(i >= 0);
            t->as.name.depth = 0;
            t->as.name.slot = i;
        }
        return true;
    }
    case N_STARRED: return bind_target(r, t->as.bin.a, chk);
    case N_TUPLE: case N_LIST: case N_DICT_PATTERN_TARGET:
        for (int i = 0; i < t->as.list.items.count; i++)
            if (!bind_target(r, t->as.list.items.items[i], chk)) return false;
        return true;
    default: return res_node(r, t);
    }
}

/* A pattern capture (`x`, `*x`, `as x`): the slot the pre-scan gave the name; a `fixed` name
   can't be captured into. */
static bool bind_capture(Res *r, const Node *at, const char *name, int *depth, int *slot) {
    Hit h = lookup(r, r->cur, name);
    if (h.idx >= 0 && h.sc->vars.ents[h.idx].fixed)
        return fail(r, "TypeError", at, at->span, "'%s' is fixed and can't be changed.", name);
    if (r->cur->kind == SC_MODULE) {
        *depth = -1;
        *slot = -1;
    } else {
        int i = nm_find(&r->cur->vars, name);
        NYA_ASSERT(i >= 0);
        *depth = 0;
        *slot = i;
    }
    return true;
}

static bool assign_target(Res *r, Node *t) {
    switch (t->kind) {
    case N_NAME: return assign_name(r, r->cur, t, 0);
    case N_STARRED: return assign_target(r, t->as.bin.a);
    case N_TUPLE: case N_LIST: case N_DICT_PATTERN_TARGET:
        for (int i = 0; i < t->as.list.items.count; i++)
            if (!assign_target(r, t->as.list.items.items[i])) return false;
        return true;
    default: return res_node(r, t);
    }
}

/* ---- scopes: functions and comprehensions ---- */

/* The construct being resolved can keep the env of the running code alive after the call (a
 * nested think, kitten or clan captures it; a comprehension or generator expression makes an env
 * whose parent it is; defer stores it; outer is treated the same way, to stay on the safe side).
 * Marks the nearest function scope: its func.env_escapes stays true, so its call envs are never
 * recycled. A comprehension scope passes the mark up, because its env's parent is that function's. */
static void mark_escape(Res *r) {
    for (Scope *s = r->cur; s && s->kind != SC_MODULE; s = s->parent) {
        if (s->kind == SC_FUNC) {
            s->escapes = true;
            return;
        }
    }
}

static bool resolve_function(Res *r, Node *f) {
    Scope *s = scope_new(r, SC_FUNC, r->cur);
    NodeList *ps = &f->as.func.params;
    for (int i = 0; i < ps->count; i++) {
        Node *p = ps->items[i];
        if (p->as.param.kind == 3) { /* bare `*` */
            p->as.param.slot = -1;
            continue;
        }
        bool is_new;
        p->as.param.slot = declare(r, s, p->as.param.name, p->as.param.type, false, &is_new);
        if (!is_new)
            return fail(r, "SyntaxError", p, p->span, "Parameter '%s' appears twice.",
                        p->as.param.name);
    }
    if (f->as.func.is_method) {
        s->is_method = true;
        if (f->as.func.is_static) { /* no `myself`; from here on it is an ordinary function */
            s->is_static = true;
            f->as.func.myself_slot = -1;
            f->as.func.is_method = false;
        } else { /* hidden `myself` slot right after the parameters */
            s->myself_slot = declare(r, s, "myself", NULL, false, NULL);
            f->as.func.myself_slot = s->myself_slot;
        }
    }
    r->ps = s;
    for (int i = 0; i < ps->count; i++)
        if (ps->items[i]->as.param.def) prescan(r, ps->items[i]->as.param.def);
    prescan(r, f->as.func.body);
    f->as.func.is_generator = s->is_gen;
    if (s->is_gen && f->as.func.is_zoom)
        return fail(r, "SyntaxError", s->drop_at, s->drop_at->span,
                    "A zoom think can't use drop (async generators aren't supported).");
    if (s->is_gen && f->as.func.is_method && strcmp(f->as.func.name, "born") == 0)
        return fail(r, "SyntaxError", s->drop_at, s->drop_at->span,
                    "'born' can't use 'drop' (a constructor can't be a generator).");
    if (s->is_gen && f->as.func.ret_type)
        return fail(r, "SyntaxError", f->as.func.ret_type, f->as.func.ret_type->span,
                    "A generator function can't declare a '->' return type (it always brings back a generator).");
    if (!finish_scope(r, s)) return false;
    f->as.func.local_count = s->vars.n;
    f->as.func.slot_types = NULL;
    if (s->vars.n > 0) {
        f->as.func.slot_types = arena_alloc(r->a, size_mul((size_t)s->vars.n, sizeof(Node *)));
        for (int i = 0; i < s->vars.n; i++) f->as.func.slot_types[i] = s->vars.ents[i].type;
    }
    r->cur = s;
    for (int i = 0; i < ps->count; i++)
        if (!res_node(r, ps->items[i])) return false;
    if (f->as.func.ret_type && !res_node(r, f->as.func.ret_type)) return false;
    s->in_zoom = f->as.func.is_zoom; /* defaults and annotations above run at the call, not in the task */
    if (!res_node(r, f->as.func.body)) return false;
    /* drop (generator) and zoom keep the env in the generator / zoom call object */
    f->as.func.env_escapes = s->escapes || s->is_gen || f->as.func.is_zoom;
    r->cur = s->parent;
    return true;
}

static bool resolve_comp(Res *r, Node *c) {
    NodeList *fors = &c->as.comp.fors;
    mark_escape(r); /* the comprehension's env has the enclosing env as its parent (a genexp keeps it) */
    /* The first iterable is evaluated in the enclosing scope (like Python). */
    if (fors->count > 0 && !res_node(r, fors->items[0]->as.compfor.iter)) return false;
    Scope *s = scope_new(r, SC_COMP, r->cur);
    s->in_zoom = c->kind != N_GENEXP && r->cur->in_zoom;
    for (int i = 0; i < fors->count; i++) {
        NodeList *ts = &fors->items[i]->as.compfor.targets;
        for (int j = 0; j < ts->count; j++) declare_targets(r, s, ts->items[j], NULL, false);
    }
    c->as.comp.local_count = s->vars.n;
    r->cur = s;
    for (int i = 0; i < fors->count; i++) {
        Node *cf = fors->items[i];
        for (int j = 0; j < cf->as.compfor.targets.count; j++)
            if (!bind_target(r, cf->as.compfor.targets.items[j], false)) return false;
        if (i > 0 && !res_node(r, cf->as.compfor.iter)) return false;
        for (int j = 0; j < cf->as.compfor.conds.count; j++)
            if (!res_node(r, cf->as.compfor.conds.items[j])) return false;
    }
    if (c->as.comp.elt && !res_node(r, c->as.comp.elt)) return false;
    if (c->as.comp.val && !res_node(r, c->as.comp.val)) return false;
    r->cur = s->parent;
    return true;
}

/* ---- the walk ---- */

static bool res_children(Res *r, Node *n) { return each_child(r, n, res_node); }

static bool res_list(Res *r, NodeList *l) {
    for (int i = 0; i < l->count; i++)
        if (l->items[i] && !res_node(r, l->items[i])) return false;
    return true;
}

static bool res_outer_stmt(Res *r, Node *n) {
    for (int i = 0; i < n->as.names.names.count; i++) {
        Node *nm = n->as.names.names.items[i];
        const char *name = nm->as.name.name;
        Scope *c = r->cur->parent;
        int d = 1;
        for (; c && c->kind != SC_MODULE; c = c->parent, d++) {
            int k = nm_find(&c->vars, name);
            if (k >= 0) {
                nm->as.name.depth = d;
                nm->as.name.slot = k;
                break;
            }
        }
        if (!c || c->kind == SC_MODULE) {
            fail(r, "NameError", nm, nm->span, "No enclosing function has a variable named '%s'.",
                 name);
            if (nm_find(&r->mod->vars, name) >= 0)
                diag_hint(r->err, "To change a module variable, write 'pride %s' instead.", name);
            return false;
        }
    }
    return true;
}

static bool res_jump(Res *r, Node *n) {
    const char *word = n->kind == N_SCRATCH ? "scratch" : "leap";
    const char *label = n->as.jump.label;
    if (!r->cur->loops)
        return fail(r, "SyntaxError", n, n->span, "'%s' can only be used inside a loop.", word);
    if (label) {
        LoopCtx *l = r->cur->loops;
        while (l && (!l->label || strcmp(l->label, label) != 0)) l = l->up;
        if (!l) return fail(r, "SyntaxError", n, n->span, "No loop named '%s' here.", label);
    }
    return true;
}

static bool res_loop_body(Res *r, Node *body, const char *label) {
    LoopCtx lc = { label, r->cur->loops };
    r->cur->loops = &lc;
    bool ok = res_node(r, body);
    r->cur->loops = lc.up;
    return ok;
}

static bool res_node(Res *r, Node *n) {
    switch (n->kind) {
    case N_BLOCK:
        if (r->diags) {
            res_stmts_all(r, &n->as.block.stmts);
            return true;
        }
        return res_children(r, n);
    case N_NAME: return read_name(r, n);
    case N_MYSELF: { /* depth counts every env between here and the method's call env */
        int d = 0;
        for (Scope *c = r->cur; c && c->kind != SC_MODULE; c = c->parent, d++) {
            if (c->kind == SC_FUNC && c->is_method) {
                if (c->is_static)
                    return fail(r, "SyntaxError", n, n->span,
                                "'myself' isn't available in a @static method.");
                n->as.name.name = "myself";
                n->as.name.depth = d;
                n->as.name.slot = c->myself_slot;
                return true;
            }
        }
        return fail(r, "SyntaxError", n, n->span,
                    "'myself' can only be used inside a clan's methods.");
    }
    case N_ELDER: { /* like myself, but only directly inside a method (comprehensions are fine) */
        int d = 0;
        for (Scope *c = r->cur; c && c->kind != SC_MODULE; c = c->parent, d++) {
            if (c->kind == SC_FUNC && c->is_method) {
                if (c->is_static)
                    return fail(r, "SyntaxError", n, n->span,
                                "'elder' isn't available in a @static method.");
                n->as.name.depth = d;
                n->as.name.slot = c->myself_slot;
                return true;
            }
            if (c->kind == SC_FUNC) break; /* a function or lambda nested in a method */
        }
        return fail(r, "SyntaxError", n, n->span,
                    "'elder' can only be used directly inside a clan's methods.");
    }
    case N_CLAN:
        mark_escape(r); /* the clan keeps the env (closure, field envs) and its methods close over it */
        if (n->as.clan.parent && !res_node(r, n->as.clan.parent)) return false;
        n->as.clan.slot = r->cur->kind == SC_MODULE ? -1 : nm_find(&r->cur->vars, n->as.clan.name);
        for (int i = 0; i < n->as.clan.members.count; i++) {
            Node *m = n->as.clan.members.items[i];
            ResCtx cx = ctx_save(r);
            bool ok = true;
            if (m->kind == N_DECORATED) { /* decorators resolve in the enclosing scope */
                ok = res_list(r, &m->as.deco.decorators);
                m = m->as.deco.target;
            }
            if (ok && m->kind == N_FUNC) {
                m->as.func.slot = -1; /* methods are not locals of the enclosing scope */
                ok = resolve_function(r, m);
            } else if (ok) {
                ok = (!m->as.decl.type || res_node(r, m->as.decl.type)) &&
                     (!m->as.decl.value || res_node(r, m->as.decl.value));
            }
            if (!ok) {
                if (!r->diags) return false;
                collect_failed(r, &cx); /* one error per member; the next member still resolves */
            }
        }
        return true;
    case N_BREED:
        mark_escape(r); /* breed_define evaluates the variant values against the env, and binds the name in it */
        n->as.breed.slot = r->cur->kind == SC_MODULE ? -1 : nm_find(&r->cur->vars, n->as.breed.name);
        for (int i = 0; i < n->as.breed.variants.count; i++) {
            Node *v = n->as.breed.variants.items[i];
            if (v->as.variant.value && !res_node(r, v->as.variant.value)) return false;
        }
        return true;
    case N_IF:
        for (;;) { /* iterative over elif chains */
            if (!res_node(r, n->as.cond.cond) || !res_node(r, n->as.cond.then)) return false;
            Node *e = n->as.cond.els;
            if (!e) return true;
            if (e->kind != N_IF) return res_node(r, e);
            n = e;
        }
    case N_WHILE:
        if (n->as.loop.cond && !res_node(r, n->as.loop.cond)) return false;
        return res_loop_body(r, n->as.loop.body, n->as.loop.label);
    case N_REPEAT:
        if (n->as.loop.cond && !res_node(r, n->as.loop.cond)) return false;
        return res_loop_body(r, n->as.loop.body, n->as.loop.label);
    case N_FOR:
        if (!res_node(r, n->as.forl.iter)) return false;
        for (int i = 0; i < n->as.forl.targets.count; i++)
            if (!bind_target(r, n->as.forl.targets.items[i], true)) return false;
        return res_loop_body(r, n->as.forl.body, n->as.forl.label);
    case N_SCRATCH: case N_LEAP: return res_jump(r, n);
    case N_HISS:
        if (!n->as.ret.value && r->cur->in_catch == 0)
            return fail(r, "SyntaxError", n, n->span, "A bare 'hiss' only works inside 'catch'.");
        return res_children(r, n);
    case N_RETURN:
        if (r->cur->kind != SC_FUNC)
            return fail(r, "SyntaxError", n, n->span,
                        "'bring_back' can only be used inside a function.");
        if (n->as.ret.value && r->cur->is_gen)
            return fail(r, "SyntaxError", n, n->span,
                        "A generator can't bring back a value. Use 'drop' to give values, or a bare 'bring_back' to stop.");
        return res_children(r, n);
    case N_ADOPT:
        if (r->cur->kind != SC_MODULE)
            return fail(r, "SyntaxError", n, n->span,
                        "'adopt' only works at the top level of a file, not inside a function.");
        return true;
    case N_WAIT_FOR:
        if (!r->cur->in_zoom)
            return fail(r, "SyntaxError", n, n->span, "'wait_for' only works inside a zoom think.");
        return res_children(r, n);
    case N_DROP:
    case N_DROP_FROM:
        if (r->cur->kind != SC_FUNC)
            return fail(r, "SyntaxError", n, n->span,
                        "'drop' can only be used inside a function.");
        return res_children(r, n);
    case N_FUNC:
        mark_escape(r); /* the nested think closes over this env */
        n->as.func.slot =
            r->cur->kind == SC_MODULE ? -1 : nm_find(&r->cur->vars, n->as.func.name);
        return resolve_function(r, n);
    case N_LAMBDA:
        mark_escape(r); /* the kitten closes over this env */
        n->as.func.slot = -1;
        return resolve_function(r, n);
    case N_DEFER:
        mark_escape(r); /* the DeferEntry holds the env until the frame's defers run */
        return res_children(r, n);
    case N_LISTCOMP: case N_SETCOMP: case N_DICTCOMP: case N_GENEXP: return resolve_comp(r, n);
    case N_DECORATED:
        return res_list(r, &n->as.deco.decorators) && res_node(r, n->as.deco.target);
    case N_DECL:
        if (n->as.decl.type && !res_node(r, n->as.decl.type)) return false;
        if (n->as.decl.value && !res_node(r, n->as.decl.value)) return false;
        for (int i = 0; i < n->as.decl.targets.count; i++)
            if (!bind_target(r, n->as.decl.targets.items[i], false)) return false;
        return true;
    case N_ASSIGN:
        if (!res_node(r, n->as.assign.value)) return false;
        for (int i = 0; i < n->as.assign.targets.count; i++)
            if (!assign_target(r, n->as.assign.targets.items[i])) return false;
        return true;
    case N_AUG_ASSIGN:
        if (!res_node(r, n->as.bin.b)) return false;
        return assign_target(r, n->as.bin.a);
    case N_WALRUS: {
        if (!res_node(r, n->as.bin.b)) return false;
        Scope *ws = r->cur;
        int off = 0;
        while (ws->kind == SC_COMP) {
            ws = ws->parent;
            off++;
        }
        return assign_name(r, ws, n->as.bin.a, off);
    }
    case N_PAT_CAPTURE: return bind_capture(r, n, n->as.name.name, &n->as.name.depth, &n->as.name.slot);
    case N_PAT_STAR:
        return !n->as.name.name || bind_capture(r, n, n->as.name.name, &n->as.name.depth, &n->as.name.slot);
    case N_PAT_AS:
        return res_node(r, n->as.pas.pattern) &&
               bind_capture(r, n, n->as.pas.name, &n->as.pas.depth, &n->as.pas.slot);
    case N_PRIDE:
        for (int i = 0; i < n->as.names.names.count; i++) {
            n->as.names.names.items[i]->as.name.depth = -1;
            n->as.names.names.items[i]->as.name.slot = -1;
        }
        return true;
    case N_OUTER:
        if (r->cur->kind == SC_MODULE) {
            Node *nm = n->as.names.names.items[0];
            return fail(r, "NameError", nm, nm->span,
                        "No enclosing function has a variable named '%s'.", nm->as.name.name);
        }
        mark_escape(r);
        return res_outer_stmt(r, n);
    case N_TRY:
        if (!res_node(r, n->as.try_.body)) return false;
        for (int i = 0; i < n->as.try_.catches.count; i++) {
            Node *c = n->as.try_.catches.items[i];
            if (c->as.catch_.type && !res_node(r, c->as.catch_.type)) return false;
            if (c->as.catch_.name) {
                Hit h = lookup(r, r->cur, c->as.catch_.name);
                if (h.idx >= 0 && h.sc->vars.ents[h.idx].fixed)
                    return fail(r, "TypeError", c, c->span, "'%s' is fixed and can't be changed.",
                                c->as.catch_.name);
            }
            c->as.catch_.slot = !c->as.catch_.name || r->cur->kind == SC_MODULE
                                    ? -1
                                    : nm_find(&r->cur->vars, c->as.catch_.name);
            r->cur->in_catch++;
            bool body_ok = res_node(r, c->as.catch_.body);
            r->cur->in_catch--;
            if (!body_ok) return false;
        }
        return !n->as.try_.always || res_node(r, n->as.try_.always);
    case N_WITH:
        for (int i = 0; i + 1 < n->as.with.items.count; i += 2) {
            if (!res_node(r, n->as.with.items.items[i])) return false;
            Node *t = n->as.with.items.items[i + 1];
            if (t && !bind_target(r, t, true)) return false;
        }
        return res_node(r, n->as.with.body);
    default: return res_children(r, n);
    }
}

/* ---- entry point ---- */

static bool habit_unknown(Res *r, const Node *n) {
    return nm_find(&r->all, n->as.name.name) < 0;
}

static bool resolve_impl(Node *program, const char *file, Diag *err, Arena *a,
                         const char *const *known, int nknown, DiagList *all) {
    Res r = { 0 };
    r.a = a;
    r.file = file;
    r.err = err;
    r.diags = all;
    r.mod = scope_new(&r, SC_MODULE, NULL);
    r.cur = r.ps = r.mod;
    for (int i = 0; i < nknown; i++) declare(&r, r.mod, known[i], NULL, false, NULL); /* REPL: earlier inputs' globals */
    NodeList *stmts = &program->as.block.stmts;
    for (int i = 0; i < stmts->count; i++) prescan(&r, stmts->items[i]);
    if (!finish_scope(&r, r.mod)) {
        if (!all) return false;
        diaglist_add(all, err, DIAG_RESOLVE); /* collect mode: note it, the walk still runs */
    }
    program->as.block.top_thinks = r.tops;
    program->as.block.top_think_count = r.ntops;
    if (all) {
        res_stmts_all(&r, stmts);
    } else {
        for (int i = 0; i < stmts->count; i++)
            if (!res_node(&r, stmts->items[i])) return false;
    }
    /* Habit words that nothing in the module declares: report the first. */
    if (all) { /* collect mode: every unknown habit word, in source order */
        for (int i = 0; i < r.npend; i++) {
            const Node *n = r.pend[i];
            if (!habit_unknown(&r, n)) continue;
            fail_habit(&r, n, habit_for(n->as.name.name));
            diaglist_add(all, err, DIAG_RESOLVE);
        }
        diaglist_sort(all);
        return all->count == 0;
    }
    const Node *first = NULL;
    for (int i = 0; i < r.npend; i++) {
        const Node *n = r.pend[i];
        if (!habit_unknown(&r, n)) continue;
        if (!first || n->line < first->line || (n->line == first->line && n->col < first->col))
            first = n;
    }
    if (first) return fail_habit(&r, first, habit_for(first->as.name.name));
    return true;
}

bool resolve_program_known(Node *program, const char *file, Diag *err, Arena *a,
                           const char *const *known, int nknown) {
    return resolve_impl(program, file, err, a, known, nknown, NULL);
}

bool resolve_program(Node *program, const char *file, Diag *err, Arena *a) {
    return resolve_program_known(program, file, err, a, NULL, 0);
}

bool resolve_program_all(Node *program, const char *file, Arena *a, DiagList *out) {
    Diag scratch; /* the resolver's first-error slot; every error is copied into *out */
    resolve_impl(program, file, &scratch, a, NULL, 0, out);
    return out->count == 0;
}
