/* AST -> ObjCode (the format is described in code.h).
 *
 * One pass over a function or module body. Expressions compile into a destination register;
 * operands that are constants or register locals are used in place (RK operands), anything else
 * goes through a temporary. Temporaries are allocated like a stack above the locals.
 *
 * Register locals and evaluation order: a local used in place is read when the instruction runs,
 * not when the tree-walker would have read it. That differs only if something between the two
 * writes the local, and in compiled code only a walrus can (no closure can reach a register local).
 * So a function with a walrus on one of its locals copies every local operand into a temporary.
 *
 * "Has a value yet": a register local starts undef, and reading it then is a NameError. The
 * compiler tracks which locals surely hold a value at each point (parameters, then every
 * assignment, merged over if/else paths; a loop body starts from the state before the loop minus
 * any `cat x` without a value in it) and emits CHKDEF only for the others.
 *
 * Every node kind of a valid program compiles: one that does not is an internal error (finish).
 * Running out of C stack while compiling is not: finish returns NULL and the caller raises the
 * RecursionError the call would have. */
#include "code.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "buf.h"
#include "call.h"
#include "collections.h"
#include "common.h"
#include "gc.h"
#include "interp.h"
#include "object.h"

/* ---- code object lifetime ---- */

ObjCode *code_new(Interp *I, Node *decl) {
    ObjCode *c = (ObjCode *)gc_alloc_obj(I, sizeof(ObjCode), OBJ_CODE);
    c->decl = decl;
    return c;
}

void code_free_arrays(Interp *I, ObjCode *c) {
    gc_realloc(I, c->ins, (size_t)c->nins * sizeof *c->ins, 0);
    gc_realloc(I, c->nodes, (size_t)c->nins * sizeof *c->nodes, 0);
    gc_realloc(I, c->k, (size_t)c->nk * sizeof *c->k, 0);
    gc_realloc(I, c->gcache, (size_t)c->ngcache * sizeof *c->gcache, 0);
    gc_realloc(I, c->handlers, (size_t)c->nhandlers * sizeof *c->handlers, 0);
}

void code_mark(Interp *I, ObjCode *c) {
    for (int i = 0; i < c->nk; i++) gc_mark_value(I, c->k[i]);
}

void code_position(const ObjCode *c, int ip, int *line, int *col) {
    const Node *n = NULL;
    for (int i = ip; i >= 0 && !n; i--) n = c->nodes[i]; /* an operand word or a quiet op: the last position before it */
    *line = n ? n->line : 0;
    *col = n ? n->col : 0;
}

/* ---- compiler state ---- */

const uint8_t code_op_words[OP_COUNT] = {
#define X(n, w) w,
    NYA_OPCODES(X)
#undef X
};

typedef struct Patch { /* operand words to fill with a jump target */
    int *at;
    int n, cap;
} Patch;

/* The scopes a statement sits in, innermost first (Comp.loop). Loops are the targets of scratch and
 * leap; the others are cleaned up by every jump or bring_back that leaves them (unwind_scopes). */
enum { SK_TRY = 0x1000, SK_CATCH, SK_ALWAYS, SK_WITH }; /* besides N_WHILE, N_REPEAT, N_FOR */

typedef struct Loop {
    const char *label;
    int kind;      /* N_WHILE, N_REPEAT, N_FOR, or SK_* */
    int slot;      /* N_FOR, SK_CATCH, SK_ALWAYS: its scope slot (the iterator, the parked error); SK_WITH: the register of its leave() */
    int cont;      /* where `leap` goes */
    Patch brk;     /* `scratch` jumps, to the loop's end */
    struct Loop *up;
    /* SK_*: the try statement; its handler region (rstart < 0: cut for now, see region_cut), the
     * slots open below the region, and the table entries whose target is not known yet */
    Node *try_;
    bool region;
    int rstart, depth;
    Patch ents;
} Loop;

typedef struct Comp {
    Interp *I;
    Node *fn;      /* the N_FUNC/N_LAMBDA being compiled, NULL for a module */
    bool regs;     /* locals live in registers 0..nlocals-1 */
    int nlocals;
    int top, maxreg;
    uint32_t *ins;
    Node **nodes;
    int nins, capins;
    Value *k;
    int nk, capk;
    GlobalCache *gc;
    int ngc, capgc;
    HandlerEntry *hs; /* the handler table (see region_cut) */
    int nhs, caphs;
    uint8_t *defd; /* regs: defd[slot] = the local surely has a value here */
    bool walrus;   /* regs: some walrus assigns a local, so local operands are copied */
    bool track;    /* the next expr() must leave I->cur_node as the tree-walker would (see tw_last) */
    int fordepth, maxfor;
    Loop *loop;
    int last_op, last_at;
    Node *fail;
    bool deep; /* the C stack ran out while compiling: finish returns NULL (a RecursionError), not an internal error */
    int nroot; /* nested comprehension code objects, rooted until this one is finished */
} Comp;

static void grow(void **p, int *cap, int need, size_t elt) {
    if (need <= *cap) return;
    int nc = *cap ? *cap : 16;
    while (nc < need) nc *= 2;
    void *np = realloc(*p, size_mul((size_t)nc, elt));
    if (!np) buf_oom();
    *p = np;
    *cap = nc;
}

static void fail(Comp *C, Node *n) {
    if (!C->fail) C->fail = n;
}

static void put(Comp *C, uint32_t word, Node *at) {
    if (C->nins + 1 > C->capins) {
        int cap = C->capins;
        grow((void **)&C->ins, &cap, C->nins + 1, sizeof *C->ins);
        grow((void **)&C->nodes, &C->capins, C->nins + 1, sizeof *C->nodes);
    }
    C->ins[C->nins] = word;
    C->nodes[C->nins++] = at;
}

/* Starts an instruction; its operand words follow through w(). */
static void emit(Comp *C, int op, int a, Node *at) {
    NYA_ASSERT(C->nins == C->last_at + code_op_words[C->last_op]); /* the previous one is complete */
    if (a < 0 || a >= (1 << 24)) {
        fail(C, at ? at : C->fn);
        a = 0;
    }
    C->last_op = op;
    C->last_at = C->nins;
    put(C, (uint32_t)op | (uint32_t)a << 8, at);
}

static void w(Comp *C, uint32_t x) { put(C, x, NULL); }

static int tmp(Comp *C) {
    int r = C->top++;
    if (C->top > C->maxreg) C->maxreg = C->top;
    return r;
}

static int tmps(Comp *C, int n) {
    int r = C->top;
    C->top += n;
    if (C->top > C->maxreg) C->maxreg = C->top;
    return r;
}

static uint32_t kadd(Comp *C, Value v) {
    grow((void **)&C->k, &C->capk, C->nk + 1, sizeof *C->k);
    C->k[C->nk] = v;
    return VM_KBIT | (uint32_t)C->nk++;
}

static uint32_t kptr(Comp *C, Node *n) { /* a node pointer as a constant (decoded by vm.c) */
    return kadd(C, V_INT((int64_t)(intptr_t)n)) & ~VM_KBIT;
}

static uint32_t kvoid(Comp *C) { return kadd(C, V_VOID); }

static bool is_kundef(Comp *C, uint32_t rk) {
    return (rk & VM_KBIT) && IS_UNDEF(C->k[rk & ~VM_KBIT]);
}

static uint32_t gcache(Comp *C, Node *name) {
    grow((void **)&C->gc, &C->capgc, C->ngc + 1, sizeof *C->gc);
    GlobalCache *g = &C->gc[C->ngc];
    memset(g, 0, sizeof *g);
    g->name = name->as.name.name;
    g->len = strlen(g->name);
    g->hash = str_hash_bytes(g->name, g->len);
    return (uint32_t)C->ngc++;
}

/* ---- jumps ---- */

static int jump(Comp *C, int op, int reg) { /* returns the target word to fill */
    emit(C, op, reg, NULL);
    w(C, 0);
    return C->nins - 1;
}

static void land(Comp *C, int at) { C->ins[at] = (uint32_t)C->nins; }

static void patch_add(Patch *p, int at) {
    grow((void **)&p->at, &p->cap, p->n + 1, sizeof *p->at);
    p->at[p->n++] = at;
}

static void patch_here(Comp *C, Patch *p) {
    for (int i = 0; i < p->n; i++) land(C, p->at[i]);
    free(p->at);
    p->at = NULL;
    p->n = p->cap = 0;
}

/* ---- the "surely has a value" state of register locals ---- */

static uint8_t *defd_save(Comp *C) {
    if (!C->regs || !C->nlocals) return NULL;
    uint8_t *s = malloc((size_t)C->nlocals);
    if (!s) buf_oom();
    memcpy(s, C->defd, (size_t)C->nlocals);
    return s;
}

static void defd_restore(Comp *C, uint8_t *s) { /* and frees s */
    if (!s) return;
    memcpy(C->defd, s, (size_t)C->nlocals);
    free(s);
}

static void defd_meet(Comp *C, uint8_t **acc) { /* *acc = *acc and the current state */
    if (!C->regs || !C->nlocals) return;
    if (!*acc) {
        *acc = defd_save(C);
        return;
    }
    for (int i = 0; i < C->nlocals; i++) (*acc)[i] &= C->defd[i];
}

static void check_def(Comp *C, int slot, Node *at) {
    if (C->defd[slot]) return;
    emit(C, OP_CHKDEF, slot, at);
    C->defd[slot] = 1;
}

/* `cat x` without a value anywhere in a loop body: x may be undef at the top of every pass. */
static void clear_undef_decls(Comp *C, Node *n) {
    if (!n || !C->defd) return;
    switch (n->kind) {
    case N_BLOCK:
        for (int i = 0; i < n->as.block.stmts.count; i++) clear_undef_decls(C, n->as.block.stmts.items[i]);
        break;
    case N_IF:
        clear_undef_decls(C, n->as.cond.then);
        clear_undef_decls(C, n->as.cond.els);
        break;
    case N_WHILE:
    case N_REPEAT: clear_undef_decls(C, n->as.loop.body); break;
    case N_FOR: clear_undef_decls(C, n->as.forl.body); break;
    case N_WITH: clear_undef_decls(C, n->as.with.body); break;
    case N_TRY:
        clear_undef_decls(C, n->as.try_.body);
        for (int i = 0; i < n->as.try_.catches.count; i++)
            clear_undef_decls(C, n->as.try_.catches.items[i]->as.catch_.body);
        clear_undef_decls(C, n->as.try_.always);
        break;
    case N_MATCH:
        for (int i = 0; i < n->as.match.cases.count; i++) clear_undef_decls(C, n->as.match.cases.items[i]->as.case_.body);
        break;
    case N_SHOO:
        for (int i = 0; i < n->as.names.names.count; i++) {
            Node *t = n->as.names.names.items[i];
            if (t->kind == N_NAME && t->as.name.depth == 0) C->defd[t->as.name.slot] = 0;
        }
        break;
    case N_DECL:
        if (n->as.decl.value) break;
        for (int i = 0; i < n->as.decl.targets.count; i++) {
            Node *t = n->as.decl.targets.items[i];
            if (t->kind == N_NAME && t->as.name.depth == 0) C->defd[t->as.name.slot] = 0;
        }
        break;
    default: break;
    }
}

/* Does any walrus in n assign a local of this scope? (Patterns hold only literals and dotted names,
 * and a match capture is never inside a larger expression, so a match needs only its subject, guards
 * and arm bodies walked.) */
static bool walrus_in(Node *n);

static bool walrus_list(NodeList *l) {
    for (int i = 0; i < l->count; i++)
        if (walrus_in(l->items[i])) return true;
    return false;
}

static bool walrus_in(Node *n) {
    if (!n) return false;
    switch (n->kind) {
    case N_WALRUS: return n->as.bin.a->as.name.depth == 0 || walrus_in(n->as.bin.b);
    case N_UNARY: case N_NOT: case N_STARRED: case N_DOUBLESTARRED: return walrus_in(n->as.bin.a);
    case N_BINARY: case N_AND: case N_OR: case N_COALESCE: case N_AUG_ASSIGN:
        return walrus_in(n->as.bin.a) || walrus_in(n->as.bin.b);
    case N_COMPARE: return walrus_list(&n->as.cmp.operands);
    case N_TERNARY: case N_IF:
        return walrus_in(n->as.cond.cond) || walrus_in(n->as.cond.then) || walrus_in(n->as.cond.els);
    case N_RANGE:
        return walrus_in(n->as.range.start) || walrus_in(n->as.range.end) || walrus_in(n->as.range.step);
    case N_CALL: return walrus_in(n->as.call.callee) || walrus_list(&n->as.call.args);
    case N_KWARG: return walrus_in(n->as.kwarg.value);
    case N_INDEX: case N_OPT_INDEX: return walrus_in(n->as.index.obj) || walrus_in(n->as.index.index);
    case N_SLICE:
        return walrus_in(n->as.slice.obj) || walrus_in(n->as.slice.lo) || walrus_in(n->as.slice.hi) ||
               walrus_in(n->as.slice.step);
    case N_ATTR: case N_OPT_ATTR: return walrus_in(n->as.attr.obj);
    case N_LIST: case N_TUPLE: case N_SET: case N_DICT: return walrus_list(&n->as.list.items);
    case N_TEMPLATE: return walrus_list(&n->as.tmpl.parts);
    case N_PROGRAM: case N_BLOCK: return walrus_list(&n->as.block.stmts);
    case N_EXPR_STMT: case N_RETURN: return walrus_in(n->as.ret.value);
    case N_HISS: case N_DEFER: return walrus_in(n->as.ret.value);
    case N_INSIST: return walrus_in(n->as.insist.cond) || walrus_in(n->as.insist.msg);
    case N_TRY:
        for (int i = 0; i < n->as.try_.catches.count; i++)
            if (walrus_in(n->as.try_.catches.items[i]->as.catch_.body)) return true;
        return walrus_in(n->as.try_.body) || walrus_in(n->as.try_.always);
    case N_DECL: return walrus_list(&n->as.decl.targets) || walrus_in(n->as.decl.value);
    case N_ASSIGN: return walrus_list(&n->as.assign.targets) || walrus_in(n->as.assign.value);
    case N_WITH: return walrus_list(&n->as.with.items) || walrus_in(n->as.with.body);
    case N_WHILE: case N_REPEAT: return walrus_in(n->as.loop.cond) || walrus_in(n->as.loop.body);
    case N_FOR:
        return walrus_list(&n->as.forl.targets) || walrus_in(n->as.forl.iter) || walrus_in(n->as.forl.body);
    case N_MATCH:
        for (int i = 0; i < n->as.match.cases.count; i++) {
            Node *c = n->as.match.cases.items[i];
            if (walrus_in(c->as.case_.guard) || walrus_in(c->as.case_.body)) return true;
        }
        return walrus_in(n->as.match.subject);
    default: return false;
    }
}

/* Declared type of local `slot` of the function being compiled, as eval.c slot_type() finds it
 * at run time (env->fn is that function): *args / **kw slots type their elements, not the slot. */
static Node *static_slot_type(Comp *C, int slot) {
    Node *fn = C->fn;
    if (!fn || !fn->as.func.slot_types || !fn->as.func.slot_types[slot]) return NULL;
    NodeList *ps = &fn->as.func.params;
    for (int i = 0; i < ps->count; i++)
        if (ps->items[i]->as.param.slot == slot && ps->items[i]->as.param.kind != 0) return NULL;
    return fn->as.func.slot_types[slot];
}

/* ---- error positions ----
 *
 * The tree-walker sets I->cur_node to every node it evaluates, and some errors (an attribute that
 * isn't there, an unpack count, a bad repeat count) are reported wherever it was left. The VM does
 * not keep I->cur_node that way, so the instructions that raise such errors carry the node:
 * tw_last(e) is the node I->cur_node holds after eval_expr(e) succeeds. When that depends on which
 * way a branch went (and/or/??, ternary, `?.` chains, a `*spread` as the last item), it is NULL
 * and the expression is compiled in "track" mode instead: POS instructions on each path leave
 * I->cur_node exactly where the tree-walker's would be, and the instruction keeps it. */

static bool has_optional(const Node *n);

static Node *tw_last(Node *e) {
    switch (e->kind) {
    case N_NOT: return tw_last(e->as.bin.a);
    case N_WALRUS: return tw_last(e->as.bin.b);
    case N_AND: case N_OR: case N_COALESCE: case N_TERNARY: return NULL;
    case N_MATCH: /* the chosen arm's last node */
    case N_LISTCOMP: case N_SETCOMP: case N_DICTCOMP: case N_GENEXP: return NULL; /* COMP/GENEXP leave it as the tree-walker does */
    case N_TEMPLATE: { /* the last {part}: eval_template sets it before formatting */
        NodeList *ps = &e->as.tmpl.parts;
        for (int i = ps->count - 1; i >= 0; i--)
            if (ps->items[i]->kind != N_STRING) return ps->items[i];
        return e;
    }
    case N_LIST: case N_SET: case N_TUPLE: case N_DICT: {
        NodeList *it = &e->as.list.items;
        if (!it->count) return e;
        if (e->kind == N_DICT) { /* the last key (set before the store), or the `**m` operand */
            Node *kn = it->items[it->count - 2];
            return it->items[it->count - 1] ? kn : tw_last(kn->as.bin.a);
        }
        Node *last = it->items[it->count - 1];
        if (last->kind == N_STARRED) return NULL; /* the star node per item, the operand if none */
        bool spread = false;
        for (int i = 0; i < it->count; i++)
            if (it->items[i]->kind == N_STARRED) spread = true;
        return e->kind == N_TUPLE && !spread ? tw_last(last) : last; /* fill_items sets each item */
    }
    case N_ATTR: case N_OPT_ATTR: case N_INDEX: case N_OPT_INDEX: case N_CALL: case N_SLICE:
        if (has_optional(e)) return NULL;
        return e->kind == N_ATTR ? tw_last(e->as.attr.obj) : e; /* attr_get leaves it alone */
    default: return e; /* eval_expr's own `I->cur_node = n`, or reset to n before the operation */
    }
}

static void pos(Comp *C, Node *p) { emit(C, OP_POS, 0, p); }

static void expr(Comp *C, Node *n, int dst);
static uint32_t opnd(Comp *C, Node *n);

/* expr() / opnd() that, with tr, leave I->cur_node where the tree-walker's would be. */
static void expr_tr(Comp *C, Node *e, int dst, bool tr) {
    Node *p = tr ? tw_last(e) : NULL;
    C->track = tr && !p;
    expr(C, e, dst);
    C->track = false;
    if (p) pos(C, p);
}

static uint32_t opnd_tr(Comp *C, Node *e, bool tr) {
    Node *p = tr ? tw_last(e) : NULL;
    C->track = tr && !p;
    uint32_t r = opnd(C, e);
    C->track = false;
    if (p) pos(C, p);
    return r;
}

/* ---- expressions ---- */

static void stmt(Comp *C, Node *n);

static bool is_postfix(const Node *n) {
    switch (n->kind) {
    case N_ATTR: case N_OPT_ATTR: case N_INDEX: case N_OPT_INDEX: case N_CALL: case N_SLICE: return true;
    default: return false;
    }
}

static bool is_reg_local(Comp *C, const Node *n) {
    return n->kind == N_NAME && C->regs && n->as.name.depth == 0;
}

/* An RK operand for n: a constant, a register local in place, or a new temporary. */
static uint32_t opnd(Comp *C, Node *n) {
    switch (n->kind) {
    case N_INT: return kadd(C, V_INT(n->as.ival));
    case N_FLOAT: return kadd(C, V_FLOAT(n->as.fval));
    case N_BOOL: return kadd(C, V_BOOL(n->as.bval));
    case N_VOID: return kvoid(C);
    case N_STRING: /* the interned literal (the intern table keeps it alive) */
        return kadd(C, V_OBJ(str_intern(C->I, n->as.str.s, (size_t)n->as.str.len)));
    case N_NAME:
        if (is_reg_local(C, n) && !C->walrus) {
            check_def(C, n->as.name.slot, n);
            return (uint32_t)n->as.name.slot;
        }
        break;
    default: break;
    }
    int t = tmp(C);
    expr(C, n, t);
    return (uint32_t)t;
}

static int reg_of(Comp *C, uint32_t rk) {
    if (!(rk & VM_KBIT)) return (int)rk;
    int t = tmp(C);
    emit(C, OP_LOADK, t, NULL);
    w(C, rk & ~VM_KBIT);
    return t;
}

static void move(Comp *C, int dst, uint32_t src) {
    if (src == (uint32_t)dst) return;
    emit(C, (src & VM_KBIT) ? OP_LOADK : OP_MOVE, dst, NULL);
    w(C, src & ~VM_KBIT);
}

/* Kinds whose code writes dst only in its last instruction, so dst may be a local the
 * expression itself reads. */
static bool final_write(const Node *n) {
    switch (n->kind) {
    case N_INT: case N_FLOAT: case N_BOOL: case N_VOID: case N_STRING: case N_NAME: case N_TEMPLATE:
    case N_UNARY: case N_NOT: case N_BINARY: case N_RANGE: case N_LAMBDA: case N_TUPLE:
    case N_ATTR: case N_OPT_ATTR: case N_INDEX: case N_OPT_INDEX: case N_CALL: case N_SLICE:
    case N_MYSELF: case N_ELDER:
        return true;
    case N_COMPARE: return n->as.cmp.operands.count == 2;
    default: return false;
    }
}

static void expr_to(Comp *C, Node *n, int dst) {
    if (dst < C->nlocals && !final_write(n)) {
        int t = tmp(C);
        expr(C, n, t);
        move(C, dst, (uint32_t)t);
        C->top = t;
    } else {
        expr(C, n, dst);
    }
}

/* `myself` (or the receiver `elder` works on): a register local of a register-mode method, else a slot of its env. */
static void load_myself(Comp *C, Node *n, int dst) {
    if (C->regs && n->as.name.depth == 0) {
        move(C, dst, (uint32_t)n->as.name.slot);
        return;
    }
    emit(C, OP_GETENV, dst, n);
    w(C, (uint32_t)n->as.name.depth);
    w(C, (uint32_t)n->as.name.slot);
}

static void load_name(Comp *C, Node *n, int dst) {
    int depth = n->as.name.depth;
    if (depth < 0) {
        uint32_t g = gcache(C, n);
        emit(C, OP_GETGLOBAL, dst, n);
        w(C, g);
    } else if (C->regs && depth == 0) {
        check_def(C, n->as.name.slot, n);
        move(C, dst, (uint32_t)n->as.name.slot);
    } else {
        emit(C, OP_GETENV, dst, n);
        w(C, (uint32_t)depth);
        w(C, (uint32_t)n->as.name.slot);
    }
}

/* dst = a op b (op a TokenType), positioned at `at`. */
static void arith(Comp *C, int op, int dst, uint32_t a, uint32_t b, Node *at) {
    int code;
    switch (op) {
    case TOK_PLUS: code = OP_ADD; break;
    case TOK_MINUS: code = OP_SUB; break;
    case TOK_STAR: code = OP_MUL; break;
    case TOK_SLASH_SLASH: code = OP_IDIV; break;
    case TOK_PERCENT: code = OP_MOD; break;
    default: code = OP_BINOP; break;
    }
    emit(C, code, dst, at);
    w(C, a);
    w(C, b);
    if (code == OP_BINOP) w(C, (uint32_t)op);
}

static void compare_link(Comp *C, int op, int dst, uint32_t a, uint32_t b, Node *at) {
    int code;
    switch (op) {
    case TOK_LESS: code = OP_LT; break;
    case TOK_LESS_EQUAL: code = OP_LE; break;
    case TOK_GREATER: code = OP_GT; break;
    case TOK_GREATER_EQUAL: code = OP_GE; break;
    case TOK_EQUAL_EQUAL: code = OP_EQ; break;
    case TOK_BANG_EQUAL: code = OP_NE; break;
    default: code = OP_CMP; break;
    }
    emit(C, code, dst, at);
    w(C, a);
    w(C, b);
    if (code == OP_CMP) w(C, (uint32_t)op);
}

static void compare(Comp *C, Node *n, int dst) {
    NodeList *ops = &n->as.cmp.operands;
    uint32_t left = opnd(C, ops->items[0]);
    Patch ends = {0};
    uint8_t *sv = NULL;
    for (int i = 1; i < ops->count; i++) {
        uint32_t right = opnd(C, ops->items[i]);
        compare_link(C, n->as.cmp.ops[i - 1], dst, left, right, n);
        if (i + 1 < ops->count) { /* a false link stops the chain: the rest runs conditionally */
            if (!sv) sv = defd_save(C);
            patch_add(&ends, jump(C, OP_JMPF, dst));
            left = right;
        }
    }
    patch_here(C, &ends);
    defd_restore(C, sv);
}

static void template(Comp *C, Node *n, int dst) {
    NodeList *parts = &n->as.tmpl.parts;
    int base = tmps(C, parts->count);
    for (int i = 0; i < parts->count; i++) {
        Node *p = parts->items[i];
        if (p->kind == N_STRING) {
            move(C, base + i, opnd(C, p));
            continue;
        }
        if (p->kind != N_BINARY || (p->as.bin.op != OP_FORMAT && p->as.bin.op != OP_FORMAT_DEBUG) ||
            (p->as.bin.b && p->as.bin.b->kind != N_STRING)) {
            fail(C, p);
            return;
        }
        int save = C->top;
        uint32_t v = opnd(C, p->as.bin.a);
        emit(C, OP_TOSTR, base + i, p);
        w(C, v);
        C->top = save;
    }
    emit(C, OP_CONCAT, dst, NULL);
    w(C, (uint32_t)base);
    w(C, (uint32_t)parts->count);
}

/* A list (or set) literal's items into the new collection in dst (tr: see tw_last). */
static void fill(Comp *C, NodeList *items, int dst, bool set, bool tr) {
    emit(C, set ? OP_SETNEW : OP_LISTNEW, dst, NULL);
    if (!set) w(C, (uint32_t)items->count);
    for (int i = 0; i < items->count; i++) {
        Node *it = items->items[i];
        int save = C->top;
        if (it->kind == N_STARRED) {
            uint32_t v = opnd_tr(C, it->as.bin.a, tr && i == items->count - 1);
            emit(C, OP_SPREAD, dst, it);
            w(C, v);
            w(C, set);
        } else {
            uint32_t v = opnd(C, it);
            if (set) emit(C, OP_SETADD, dst, it);
            else emit(C, OP_LISTADD, dst, NULL); /* cannot fail: no position */
            w(C, v);
        }
        C->top = save;
    }
}

static void collection(Comp *C, Node *n, int dst, bool tr) {
    NodeList *items = &n->as.list.items;
    switch (n->kind) {
    case N_LIST:
    case N_SET: fill(C, items, dst, n->kind == N_SET, tr); break;
    case N_TUPLE: {
        bool spread = false;
        for (int i = 0; i < items->count; i++)
            if (items->items[i]->kind == N_STARRED) spread = true;
        if (spread) { /* built as a list first, like eval_collection */
            int l = tmp(C);
            fill(C, items, l, false, tr);
            emit(C, OP_TOTUPLE, dst, NULL);
            w(C, (uint32_t)l);
        } else {
            int base = tmps(C, items->count);
            for (int i = 0; i < items->count; i++) expr_tr(C, items->items[i], base + i, tr && i == items->count - 1);
            emit(C, OP_TUPLE, dst, NULL);
            w(C, (uint32_t)base);
            w(C, (uint32_t)items->count);
        }
        break;
    }
    default: { /* N_DICT: key, value pairs; a `**m` entry is (N_DOUBLESTARRED, NULL) */
        emit(C, OP_DICTNEW, dst, NULL);
        for (int i = 0; i < items->count; i += 2) {
            Node *kn = items->items[i], *vn = items->items[i + 1];
            int save = C->top;
            if (!vn) {
                uint32_t m = opnd_tr(C, kn->as.bin.a, tr && i + 2 == items->count);
                emit(C, OP_DICTMERGE, dst, kn);
                w(C, m);
            } else {
                uint32_t k = opnd(C, kn);
                uint32_t v = opnd(C, vn);
                emit(C, OP_DICTSET, dst, kn);
                w(C, k);
                w(C, v);
            }
            C->top = save;
        }
        break;
    }
    }
}

/* ---- postfix chains (attribute, index, slice, call), with `?.`/`?[` short-circuits ---- */

static void link(Comp *C, Node *n, int dst, Patch *sc, bool tr);

/* The value a link works on: a postfix base continues the chain; an optional link jumps to the
 * chain's void ending when it is void. tr: I->cur_node must be the tree-walker's after the base
 * (every link instruction then keeps it so: see tw_last). */
static uint32_t chain_base(Comp *C, Node *base, Patch *sc, bool optional, bool tr) {
    uint32_t b;
    if (is_postfix(base)) {
        int t = tmp(C);
        link(C, base, t, sc, tr);
        b = (uint32_t)t;
    } else {
        b = opnd_tr(C, base, tr);
    }
    if (optional) {
        int r = reg_of(C, b);
        patch_add(sc, jump(C, OP_JMPV, r));
        b = (uint32_t)r;
    }
    return b;
}

static void call(Comp *C, Node *n, int dst, Patch *sc, bool tr) {
    NodeList *args = &n->as.call.args;
    Node *callee = n->as.call.callee;
    bool plain = true, any_pos = false, any_kw = false;
    for (int i = 0; i < args->count; i++) {
        NodeKind k = args->items[i]->kind;
        if (k == N_KWARG || k == N_DOUBLESTARRED) any_kw = true;
        else any_pos = true;
        if (k == N_KWARG || k == N_DOUBLESTARRED || k == N_STARRED) plain = false;
    }
    int base = plain ? tmps(C, 1 + args->count) : tmp(C);
    if (is_postfix(callee)) link(C, callee, base, sc, tr && has_optional(callee));
    else expr(C, callee, base);
    if (plain) {
        for (int i = 0; i < args->count; i++) expr(C, args->items[i], base + 1 + i);
        emit(C, OP_CALL, dst, n);
        w(C, (uint32_t)base);
        w(C, (uint32_t)args->count);
        return;
    }
    uint32_t list = VM_NONE, kw = VM_NONE;
    if (any_pos) {
        list = (uint32_t)tmp(C);
        emit(C, OP_LISTNEW, (int)list, NULL);
        w(C, 0);
    }
    if (any_kw) {
        kw = (uint32_t)tmp(C);
        emit(C, OP_DICTNEW, (int)kw, NULL);
    }
    for (int i = 0; i < args->count; i++) {
        Node *a = args->items[i];
        int save = C->top;
        if (a->kind == N_KWARG) {
            uint32_t v = opnd(C, a->as.kwarg.value);
            uint32_t key = kadd(C, V_OBJ(str_intern(C->I, a->as.kwarg.name, strlen(a->as.kwarg.name))));
            emit(C, OP_KWADD, (int)kw, a);
            w(C, key & ~VM_KBIT);
            w(C, v);
        } else if (a->kind == N_DOUBLESTARRED) {
            uint32_t d = opnd(C, a->as.bin.a);
            emit(C, OP_KWMERGE, (int)kw, a);
            w(C, d);
        } else if (a->kind == N_STARRED) {
            uint32_t s = opnd(C, a->as.bin.a);
            emit(C, OP_ARGSPREAD, (int)list, a);
            w(C, s);
        } else {
            uint32_t v = opnd(C, a);
            emit(C, OP_LISTADD, (int)list, NULL); /* cannot fail */
            w(C, v);
        }
        C->top = save;
    }
    emit(C, OP_CALLX, dst, n);
    w(C, (uint32_t)base);
    w(C, list);
    w(C, kw);
}

/* Every link leaves I->cur_node as the tree-walker does: INDEX, SLICE and CALL set their node,
 * GETATTR the base's tw_last (or keeps a tracked one). So with tr, only the `?.` jumps to the
 * chain's void ending need tracking: there I->cur_node must be the optional link's tw_last. */
static void link(Comp *C, Node *n, int dst, Patch *sc, bool tr) {
    int save = C->top;
    switch (n->kind) {
    case N_CALL: call(C, n, dst, sc, tr); break;
    case N_ATTR:
    case N_OPT_ATTR: {
        Node *at = tw_last(n->as.attr.obj);
        uint32_t b = chain_base(C, n->as.attr.obj, sc, n->kind == N_OPT_ATTR, !at || (tr && has_optional(n)));
        emit(C, OP_GETATTR, dst, n);
        w(C, b);
        w(C, at ? kptr(C, at) : VM_NONE);
        break;
    }
    case N_INDEX:
    case N_OPT_INDEX: {
        uint32_t b = chain_base(C, n->as.index.obj, sc, n->kind == N_OPT_INDEX, tr && has_optional(n));
        uint32_t i = opnd(C, n->as.index.index);
        emit(C, OP_INDEX, dst, n);
        w(C, b);
        w(C, i);
        break;
    }
    default: { /* N_SLICE */
        uint32_t b = chain_base(C, n->as.slice.obj, sc, false, tr && has_optional(n));
        Node *parts[3] = {n->as.slice.lo, n->as.slice.hi, n->as.slice.step};
        uint32_t p[3];
        for (int i = 0; i < 3; i++) p[i] = parts[i] ? opnd(C, parts[i]) : kvoid(C);
        emit(C, OP_SLICE, dst, n);
        w(C, b);
        for (int i = 0; i < 3; i++) w(C, p[i]);
        break;
    }
    }
    C->top = save;
}

static bool has_optional(const Node *n) {
    for (;;) {
        switch (n->kind) {
        case N_OPT_ATTR: case N_OPT_INDEX: return true;
        case N_ATTR: n = n->as.attr.obj; break;
        case N_INDEX: n = n->as.index.obj; break;
        case N_SLICE: n = n->as.slice.obj; break;
        case N_CALL: n = n->as.call.callee; break;
        default: return false;
        }
    }
}

static void chain(Comp *C, Node *n, int dst, bool tr) {
    Patch sc = {0};
    uint8_t *sv = has_optional(n) ? defd_save(C) : NULL; /* after a `?.` the rest may not run */
    link(C, n, dst, &sc, tr);
    if (sc.n) { /* a void `?.` base: the whole chain is void */
        int over = jump(C, OP_JMP, 0);
        patch_here(C, &sc);
        emit(C, OP_LOADK, dst, NULL);
        w(C, kvoid(C) & ~VM_KBIT);
        land(C, over);
    }
    defd_restore(C, sv);
}

static void bind(Comp *C, Node *t, uint32_t src, int mode, Node *type, Node *at);
static void match_stmt(Comp *C, Node *n, int dst, bool tr);
static void comp_expr(Comp *C, Node *n, int dst);
static ObjCode *finish(Comp *C, Node *decl);
static void comp_init(Comp *C, Interp *I, Node *fn);

static void expr(Comp *C, Node *n, int dst) {
    bool tr = C->track; /* only the tail parts below (see tw_last) are tracked */
    C->track = false;
    if (C->fail) return;
    if (stack_low(C->I)) { /* too deep to compile: the caller raises the RecursionError */
        C->deep = true;
        fail(C, n);
        return;
    }
    switch (n->kind) {
    case N_INT: case N_FLOAT: case N_BOOL: case N_VOID: case N_STRING: move(C, dst, opnd(C, n)); return;
    case N_NAME: load_name(C, n, dst); return;
    case N_TEMPLATE: template(C, n, dst); return;
    case N_UNARY: {
        uint32_t a = opnd(C, n->as.bin.a);
        if (n->as.bin.op == TOK_MINUS) {
            emit(C, OP_NEG, dst, n);
            w(C, a);
        } else {
            emit(C, OP_UNOP, dst, n);
            w(C, a);
            w(C, (uint32_t)n->as.bin.op);
        }
        return;
    }
    case N_WAIT_FOR: {
        uint32_t a = opnd(C, n->as.ret.value);
        emit(C, OP_WAITFOR, dst, n);
        w(C, a);
        return;
    }
    case N_NOT: {
        uint32_t a = opnd_tr(C, n->as.bin.a, tr);
        emit(C, OP_NOT, dst, NULL);
        w(C, a);
        return;
    }
    case N_BINARY: {
        if (n->as.bin.op == OP_FORMAT || n->as.bin.op == OP_FORMAT_DEBUG) break;
        uint32_t a = opnd(C, n->as.bin.a);
        uint32_t b = opnd(C, n->as.bin.b);
        arith(C, n->as.bin.op, dst, a, b, n);
        return;
    }
    case N_COMPARE: compare(C, n, dst); return;
    case N_AND:
    case N_OR:
    case N_COALESCE: {
        expr_tr(C, n->as.bin.a, dst, tr);
        int op = n->kind == N_AND ? OP_JMPF : n->kind == N_OR ? OP_JMPT : OP_JMPNV;
        int at = jump(C, op, dst);
        uint8_t *sv = defd_save(C);
        expr_tr(C, n->as.bin.b, dst, tr);
        defd_restore(C, sv);
        land(C, at);
        return;
    }
    case N_TERNARY: {
        int save = C->top;
        int c = reg_of(C, opnd(C, n->as.cond.cond));
        int at = jump(C, n->as.cond.negate ? OP_JMPT : OP_JMPF, c);
        C->top = save;
        uint8_t *sv = defd_save(C);
        expr_tr(C, n->as.cond.then, dst, tr);
        int over = jump(C, OP_JMP, 0);
        land(C, at);
        defd_restore(C, sv);
        sv = defd_save(C);
        expr_tr(C, n->as.cond.els, dst, tr);
        defd_restore(C, sv);
        land(C, over);
        return;
    }
    case N_RANGE: {
        if (!n->as.range.start || !n->as.range.end) break; /* open-ended: not implemented anywhere */
        uint32_t a = opnd(C, n->as.range.start);
        uint32_t b = opnd(C, n->as.range.end);
        uint32_t s = n->as.range.step ? opnd(C, n->as.range.step) : kvoid(C);
        emit(C, OP_RANGE, dst, n);
        w(C, a);
        w(C, b);
        w(C, s);
        w(C, n->as.range.exclusive);
        return;
    }
    case N_LIST: case N_TUPLE: case N_SET: case N_DICT: collection(C, n, dst, tr); return;
    case N_WALRUS: /* binding a name leaves I->cur_node alone, in both engines */
        expr_tr(C, n->as.bin.b, dst, tr);
        bind(C, n->as.bin.a, (uint32_t)dst, BIND_CREATE, NULL, NULL);
        return;
    case N_LAMBDA: emit(C, OP_MKFUNC, dst, n); return;
    case N_MYSELF: load_myself(C, n, dst); return;
    case N_ELDER: {
        int t = -1;
        uint32_t self;
        if (C->regs && n->as.name.depth == 0) {
            self = (uint32_t)n->as.name.slot;
        } else {
            t = tmp(C);
            load_myself(C, n, t);
            self = (uint32_t)t;
        }
        emit(C, OP_ELDER, dst, n);
        w(C, self);
        w(C, (uint32_t)n->as.name.depth);
        return;
    }
    case N_MATCH: match_stmt(C, n, dst, tr); return;
    case N_LISTCOMP: case N_SETCOMP: case N_DICTCOMP: case N_GENEXP: comp_expr(C, n, dst); return;
    case N_ATTR: case N_OPT_ATTR: case N_INDEX: case N_OPT_INDEX: case N_CALL: case N_SLICE:
        chain(C, n, dst, tr);
        return;
    default: break;
    }
    fail(C, n);
}

/* ---- binding ---- */

static void unpack(Comp *C, NodeList *ts, uint32_t src, int mode, Node *at);

/* Can `t = value` compile the value straight into the local's register (nothing to check)? */
static bool direct_local(Comp *C, Node *t, int mode, Node *type) {
    if (!is_reg_local(C, t)) return false;
    return !((mode & BIND_DECL) ? type : static_slot_type(C, t->as.name.slot));
}

/* Could evaluating the type annotation t read a local of this function? Then TYPECHK first copies
 * the register locals into the env, where the tree-walker's type_matches reads them. */
static bool type_reads_locals(const Node *t) {
    if (!t) return false;
    switch (t->kind) {
    case N_NAME: return t->as.name.depth >= 0;
    case N_VOID: return false;
    case N_BINARY: return type_reads_locals(t->as.bin.a) || type_reads_locals(t->as.bin.b);
    case N_INDEX: return type_reads_locals(t->as.index.obj) || type_reads_locals(t->as.index.index);
    case N_ATTR: return type_reads_locals(t->as.attr.obj);
    default: return true;
    }
}

static void bind_name(Comp *C, Node *t, uint32_t src, int mode, Node *type) {
    int depth = t->as.name.depth, slot = t->as.name.slot;
    Node *ty = (mode & BIND_DECL) ? type : NULL;
    if (depth < 0) {
        uint32_t g = gcache(C, t);
        uint32_t kt = ty ? kptr(C, ty) : VM_NONE;
        emit(C, OP_SETGLOBAL, 0, t);
        w(C, src);
        w(C, g);
        w(C, (uint32_t)mode);
        w(C, kt);
        return;
    }
    if (depth == 0 && !(mode & BIND_DECL)) ty = static_slot_type(C, slot);
    if (C->regs && depth == 0) {
        bool undef = is_kundef(C, src);
        if (ty && !undef) {
            uint32_t kt = kptr(C, ty);
            emit(C, OP_TYPECHK, type_reads_locals(ty), t);
            w(C, src);
            w(C, kt);
        }
        move(C, slot, src);
        C->defd[slot] = !undef;
        return;
    }
    if (depth == 0 && !ty) {
        emit(C, OP_SETENV, 0, NULL);
        w(C, src);
        w(C, 0);
        w(C, (uint32_t)slot);
        return;
    }
    uint32_t kt = (mode & BIND_DECL) && type ? kptr(C, type) : VM_NONE;
    emit(C, OP_BINDNAME, 0, t);
    w(C, src);
    w(C, (uint32_t)mode);
    w(C, kt);
}

/* Binds RK src to the target t like bind_target with the BindCtx `mode`/`type`. A tuple/list
 * target unpacks with its errors at `at` (see unpack). */
static void bind(Comp *C, Node *t, uint32_t src, int mode, Node *type, Node *at) {
    int save = C->top;
    switch (t->kind) {
    case N_NAME: bind_name(C, t, src, mode, type); break;
    case N_TUPLE:
    case N_LIST: unpack(C, &t->as.list.items, src, mode, at); break;
    case N_DICT_PATTERN_TARGET: { /* `{a, b} = d`: each name takes the value of its string key */
        NodeList *names = &t->as.list.items;
        for (int i = 0; i < names->count; i++) {
            Node *nm = names->items[i];
            int sv = C->top;
            int r = tmp(C);
            if (i == 0 && at) pos(C, at); /* the not-a-dict error is reported there */
            uint32_t key = kadd(C, V_OBJ(str_intern(C->I, nm->as.name.name, strlen(nm->as.name.name))));
            emit(C, OP_DKEY, r, nm);
            w(C, src);
            w(C, key & ~VM_KBIT);
            bind(C, nm, (uint32_t)r, mode, NULL, NULL);
            C->top = sv;
        }
        break;
    }
    case N_INDEX: {
        uint32_t o = opnd(C, t->as.index.obj);
        uint32_t i = opnd(C, t->as.index.index);
        emit(C, OP_SETINDEX, 0, t);
        w(C, o);
        w(C, i);
        w(C, src);
        break;
    }
    case N_SLICE: {
        uint32_t o = opnd(C, t->as.slice.obj);
        Node *parts[3] = {t->as.slice.lo, t->as.slice.hi, t->as.slice.step};
        uint32_t p[3];
        for (int i = 0; i < 3; i++) p[i] = parts[i] ? opnd(C, parts[i]) : kvoid(C);
        emit(C, OP_SETSLICE, 0, t);
        w(C, o);
        for (int i = 0; i < 3; i++) w(C, p[i]);
        w(C, src);
        break;
    }
    case N_ATTR: {
        uint32_t o = opnd(C, t->as.attr.obj);
        emit(C, OP_SETATTR, 0, t);
        w(C, o);
        w(C, src);
        break;
    }
    default: fail(C, t); break;
    }
    C->top = save;
}

/* Unpack errors are reported wherever the tree-walker's I->cur_node is: `at`, or with at NULL,
 * where I->cur_node already is (the caller made it exact). After UNPACK it is exact either way,
 * and the binds below keep it so (a name bind leaves it alone, or moves it in a type check exactly
 * as eval_bind_name does; a postfix target sets its node), so nested targets pass NULL. */
static void unpack(Comp *C, NodeList *ts, uint32_t src, int mode, Node *at) {
    int nt = ts->count, star = -1;
    for (int i = 0; i < nt && star < 0; i++)
        if (ts->items[i]->kind == N_STARRED) star = i;
    int first = tmps(C, nt);
    emit(C, OP_UNPACK, 0, at);
    w(C, src);
    w(C, (uint32_t)first);
    w(C, (uint32_t)nt);
    w(C, star < 0 ? VM_NONE : (uint32_t)star);
    for (int i = 0; i < nt; i++) {
        Node *t = ts->items[i];
        bind(C, t->kind == N_STARRED ? t->as.bin.a : t, (uint32_t)(first + i), mode, NULL, NULL);
    }
    C->top = first;
}

/* ---- comprehensions ----
 *
 * A list/set/dict comprehension is its own code object, run like a call without a CallFrame: COMP
 * makes a fresh env (parent: the running env, local_count slots: the loop variables and any walrus
 * target of the comprehension's scope, exactly as eval.c's eval_comp) and runs the code in it
 * with the first iterable, which is evaluated in the enclosing scope, in register 0. Names read the
 * env (no register locals), so the enclosing function keeps an env that outlives the call
 * (the resolver's mark_escape), and a lambda made inside gets the comprehension's env as its closure.
 * The code object is a constant of the code that contains the comprehension. */

/* One for clause (and, below it, the next clause or the element) of comprehension n into res. */
static void comp_level(Comp *D, Node *n, int level, int res) {
    NodeList *fors = &n->as.comp.fors;
    Node *cf = fors->items[level];
    int save = D->top;
    int src = 0; /* register 0 holds the first iterable */
    if (level > 0) {
        src = tmp(D);
        expr(D, cf->as.compfor.iter, src);
    }
    int slot = D->fordepth++;
    if (D->fordepth > D->maxfor) D->maxfor = D->fordepth;
    emit(D, OP_FORPREP, src, cf->as.compfor.iter);
    w(D, (uint32_t)slot);
    D->top = save;
    int cont = D->nins;
    int item = tmp(D);
    emit(D, OP_CFORNEXT, item, NULL); /* no position: comp_run leaves I->cur_node alone */
    w(D, (uint32_t)slot);
    w(D, 0);
    int out = D->nins - 1;
    emit(D, OP_POLL, 0, NULL);
    NodeList *ts = &cf->as.compfor.targets;
    if (ts->count == 1) bind(D, ts->items[0], (uint32_t)item, BIND_CREATE, NULL, NULL);
    else unpack(D, ts, (uint32_t)item, BIND_CREATE, NULL);
    Patch next = {0};
    for (int k = 0; k < cf->as.compfor.conds.count; k++) {
        int csave = D->top;
        int g = tmp(D);
        expr_tr(D, cf->as.compfor.conds.items[k], g, true);
        patch_add(&next, jump(D, OP_JMPF, g));
        D->top = csave;
    }
    if (level + 1 < fors->count) {
        comp_level(D, n, level + 1, res);
    } else {
        int esave = D->top;
        if (n->kind == N_DICTCOMP) {
            uint32_t k = opnd(D, n->as.comp.elt);
            uint32_t v = opnd(D, n->as.comp.val);
            emit(D, OP_DICTSET, res, n); /* positioned at the comprehension, as comp_run does */
            w(D, k);
            w(D, v);
        } else if (n->kind == N_GENEXP) { /* I->cur_node stays where the element left it */
            Node *at = tw_last(n->as.comp.elt);
            uint32_t v = opnd_tr(D, n->as.comp.elt, !at);
            emit(D, OP_DROP, 0, at);
            w(D, v);
        } else {
            uint32_t v = opnd(D, n->as.comp.elt);
            if (n->kind == N_LISTCOMP) {
                pos(D, n);
                emit(D, OP_LISTADD, res, NULL);
            } else {
                emit(D, OP_SETADD, res, n);
            }
            w(D, v);
        }
        D->top = esave;
    }
    patch_here(D, &next);
    emit(D, OP_JMP, 0, NULL);
    w(D, (uint32_t)cont);
    land(D, out);
    D->fordepth--;
    D->top = save;
}

/* A generator expression is the same code with DROP for the element and no result: GENEXP makes a
 * frame generator of it (coroutine.h) whose env is made then, and whose window holds the first
 * iterable in register 0. */
static void comp_expr(Comp *C, Node *n, int dst) {
    NYA_ASSERT(!C->regs); /* the comprehension makes the function's env escape */
    bool gen = n->kind == N_GENEXP;
    Comp D;
    comp_init(&D, C->I, NULL);
    D.top = D.maxreg = 1; /* register 0: the first iterable */
    int res = gen ? -1 : tmp(&D);
    if (n->kind == N_LISTCOMP) {
        emit(&D, OP_LISTNEW, res, NULL);
        w(&D, 0);
    } else if (!gen) {
        emit(&D, n->kind == N_SETCOMP ? OP_SETNEW : OP_DICTNEW, res, NULL);
    }
    comp_level(&D, n, 0, res);
    if (!gen) {
        emit(&D, OP_RET, 0, NULL);
        w(&D, (uint32_t)res);
    }
    ObjCode *code = finish(&D, n);
    if (!code) { /* the stack ran out inside */
        C->deep = true;
        fail(C, n);
        return;
    }
    ROOT(C->I, V_OBJ(code)); /* until the code that holds it as a constant is finished */
    C->nroot++;
    uint32_t kc = kadd(C, V_OBJ(code)) & ~VM_KBIT;
    int save = C->top;
    int first = tmp(C);
    Node *iter = n->as.comp.fors.items[0]->as.compfor.iter;
    expr_tr(C, iter, first, true);
    emit(C, gen ? OP_GENEXP : OP_COMP, dst, gen ? iter : NULL); /* GENEXP: where a bad iterable reports */
    w(C, (uint32_t)first);
    w(C, kc);
    C->top = save;
}

static bool is_unpack(const NodeList *ts) {
    return ts->count > 1 || ts->items[0]->kind == N_TUPLE || ts->items[0]->kind == N_LIST ||
           ts->items[0]->kind == N_DICT_PATTERN_TARGET;
}

/* `cat`/assignment of `value` to the targets (several targets unpack it). */
static void assign_value(Comp *C, NodeList *ts, Node *value, int mode, Node *type) {
    if (ts->count == 1 && direct_local(C, ts->items[0], mode, type)) {
        Node *t = ts->items[0];
        expr_to(C, value, t->as.name.slot);
        C->defd[t->as.name.slot] = 1;
        return;
    }
    Node *at = is_unpack(ts) ? tw_last(value) : NULL;
    uint32_t src = opnd_tr(C, value, is_unpack(ts) && !at); /* unpack errors: at the value's tw_last */
    if (ts->count == 1) bind(C, ts->items[0], src, mode, type, at);
    else unpack(C, ts, src, mode, at);
}

/* ---- statements ---- */

static int aug_base_op(int op) {
    switch (op) {
    case TOK_PLUS_EQUAL: return TOK_PLUS;
    case TOK_MINUS_EQUAL: return TOK_MINUS;
    case TOK_STAR_EQUAL: return TOK_STAR;
    case TOK_SLASH_EQUAL: return TOK_SLASH;
    case TOK_SLASH_SLASH_EQUAL: return TOK_SLASH_SLASH;
    case TOK_PERCENT_EQUAL: return TOK_PERCENT;
    case TOK_STAR_STAR_EQUAL: return TOK_STAR_STAR;
    case TOK_AMP_EQUAL: return TOK_AMP;
    case TOK_PIPE_EQUAL: return TOK_PIPE;
    case TOK_CARET_EQUAL: return TOK_CARET;
    case TOK_LESS_LESS_EQUAL: return TOK_LESS_LESS;
    case TOK_GREATER_GREATER_EQUAL: return TOK_GREATER_GREATER;
    default: return -1;
    }
}

/* `t OP= rhs` / `t ??= rhs`: the target's parts are evaluated once, as in eval.c. */
static void aug(Comp *C, Node *n) {
    Node *t = n->as.bin.a, *rhs = n->as.bin.b;
    bool qq = n->as.bin.op == TOK_QUESTION_QUESTION_EQUAL;
    int op = qq ? 0 : aug_base_op(n->as.bin.op);
    if (op < 0) {
        fail(C, n);
        return;
    }
    if (t->kind == N_NAME) {
        if (direct_local(C, t, 0, NULL) && !C->walrus) { /* in place: x += 1 */
            int s = t->as.name.slot;
            check_def(C, s, t);
            if (qq) {
                int at = jump(C, OP_JMPNV, s);
                uint8_t *sv = defd_save(C);
                expr_to(C, rhs, s);
                defd_restore(C, sv);
                land(C, at);
            } else {
                uint32_t r = opnd(C, rhs);
                arith(C, op, s, (uint32_t)s, r, n);
            }
            return;
        }
        int cur = tmp(C);
        load_name(C, t, cur);
        if (qq) {
            int at = jump(C, OP_JMPNV, cur);
            uint8_t *sv = defd_save(C);
            bind(C, t, opnd(C, rhs), 0, NULL, NULL);
            defd_restore(C, sv);
            land(C, at);
        } else {
            uint32_t r = opnd(C, rhs);
            arith(C, op, cur, (uint32_t)cur, r, n);
            bind(C, t, (uint32_t)cur, 0, NULL, NULL);
        }
        return;
    }
    if (t->kind != N_INDEX && t->kind != N_ATTR) {
        fail(C, t);
        return;
    }
    bool idx = t->kind == N_INDEX;
    uint32_t o = opnd(C, idx ? t->as.index.obj : t->as.attr.obj);
    uint32_t i = idx ? opnd(C, t->as.index.index) : 0;
    int cur = tmp(C);
    emit(C, idx ? OP_INDEX : OP_GETATTRQ, cur, t); /* both at the target, like exec_aug_* */
    w(C, o);
    w(C, idx ? i : (uint32_t)qq);
    int at = -1;
    uint32_t v;
    uint8_t *sv = NULL;
    if (qq) {
        at = jump(C, OP_JMPNV, cur);
        sv = defd_save(C);
        v = opnd(C, rhs);
    } else {
        uint32_t r = opnd(C, rhs);
        arith(C, op, cur, (uint32_t)cur, r, n);
        v = (uint32_t)cur;
    }
    emit(C, idx ? OP_SETINDEX : OP_SETATTR, 0, t);
    w(C, o);
    if (idx) w(C, i);
    w(C, v);
    if (qq) {
        defd_restore(C, sv);
        land(C, at);
    }
}

static void if_stmt(Comp *C, Node *n) {
    Patch ends = {0};
    uint8_t *acc = NULL; /* the state every finished branch agrees on */
    for (;;) { /* an elif chain without recursion */
        int save = C->top;
        int c = reg_of(C, opnd(C, n->as.cond.cond));
        int at = jump(C, n->as.cond.negate ? OP_JMPT : OP_JMPF, c);
        C->top = save;
        uint8_t *after_cond = defd_save(C);
        stmt(C, n->as.cond.then);
        defd_meet(C, &acc);
        if (after_cond) memcpy(C->defd, after_cond, (size_t)C->nlocals);
        free(after_cond);
        Node *els = n->as.cond.els;
        if (!els) {
            land(C, at);
            defd_meet(C, &acc);
            break;
        }
        patch_add(&ends, jump(C, OP_JMP, 0));
        land(C, at);
        if (els->kind == N_IF) {
            n = els;
            continue;
        }
        stmt(C, els);
        defd_meet(C, &acc);
        break;
    }
    patch_here(C, &ends);
    defd_restore(C, acc);
}

static void loop_begin(Comp *C, Loop *L, const char *label, NodeKind kind, Node *body) {
    memset(L, 0, sizeof *L);
    L->label = label;
    L->kind = kind;
    L->up = C->loop;
    C->loop = L;
    clear_undef_decls(C, body);
}

static void loop_end(Comp *C, Loop *L) {
    patch_here(C, &L->brk);
    C->loop = L->up;
}

static void while_stmt(Comp *C, Node *n) {
    Loop L;
    loop_begin(C, &L, n->as.loop.label, N_WHILE, n->as.loop.body);
    uint8_t *sv = defd_save(C);
    L.cont = C->nins;
    int save = C->top;
    int c = reg_of(C, opnd(C, n->as.loop.cond));
    int out = jump(C, n->as.loop.until ? OP_JMPT : OP_JMPF, c);
    C->top = save;
    emit(C, OP_POLL, 0, NULL);
    stmt(C, n->as.loop.body);
    emit(C, OP_JMP, 0, NULL);
    w(C, (uint32_t)L.cont);
    land(C, out);
    loop_end(C, &L);
    defd_restore(C, sv);
}

static void repeat_stmt(Comp *C, Node *n) {
    int cnt = -1, ctr = -1;
    if (n->as.loop.cond) {
        cnt = tmp(C);
        Node *at = tw_last(n->as.loop.cond); /* where repeat_count_check reports */
        expr_tr(C, n->as.loop.cond, cnt, !at);
        emit(C, OP_REPPREP, cnt, at);
        ctr = tmp(C);
        move(C, ctr, kadd(C, V_INT(0)));
    }
    Loop L;
    loop_begin(C, &L, n->as.loop.label, N_REPEAT, n->as.loop.body);
    uint8_t *sv = defd_save(C);
    L.cont = C->nins;
    int out = -1;
    if (cnt >= 0) {
        emit(C, OP_REPNEXT, cnt, NULL);
        w(C, (uint32_t)ctr);
        w(C, 0);
        out = C->nins - 1;
    }
    emit(C, OP_POLL, 0, NULL);
    stmt(C, n->as.loop.body);
    emit(C, OP_JMP, 0, NULL);
    w(C, (uint32_t)L.cont);
    if (out >= 0) land(C, out);
    loop_end(C, &L);
    defd_restore(C, sv);
}

static void for_stmt(Comp *C, Node *n) {
    NodeList *ts = &n->as.forl.targets;
    int save = C->top;
    int src = tmp(C);
    expr(C, n->as.forl.iter, src);
    int slot = C->fordepth++;
    if (C->fordepth > C->maxfor) C->maxfor = C->fordepth;
    emit(C, OP_FORPREP, src, n->as.forl.iter);
    w(C, (uint32_t)slot);
    C->top = save; /* the Iter keeps its source rooted */
    Loop L;
    loop_begin(C, &L, n->as.forl.label, N_FOR, n->as.forl.body);
    L.slot = slot;
    uint8_t *sv = defd_save(C);
    L.cont = C->nins;
    bool direct = ts->count == 1 && direct_local(C, ts->items[0], BIND_CREATE, NULL);
    int item = direct ? ts->items[0]->as.name.slot : tmp(C);
    emit(C, OP_FORNEXT, item, n->as.forl.iter); /* as exec_for, before each iter_next */
    w(C, (uint32_t)slot);
    w(C, 0);
    int out = C->nins - 1;
    if (direct) C->defd[item] = 1;
    else if (ts->count == 1) bind(C, ts->items[0], (uint32_t)item, BIND_CREATE, NULL, NULL);
    else unpack(C, ts, (uint32_t)item, BIND_CREATE, NULL); /* FORNEXT left I->cur_node at the iterable */
    C->top = save;
    emit(C, OP_POLL, 0, NULL);
    stmt(C, n->as.forl.body);
    emit(C, OP_JMP, 0, NULL);
    w(C, (uint32_t)L.cont);
    land(C, out);
    loop_end(C, &L);
    C->fordepth--;
    defd_restore(C, sv);
}

/* ---- handler regions, and leaving scopes ----
 *
 * A try statement is [body][skip over the handlers][catches][always for an error][normal always].
 * An error raised in a region of the handler table goes to the region's target (vm.c `error`).
 * The always block is compiled once for each way out of the try: after a normal end of the body or
 * of a catch, before every bring_back, scratch or leap that leaves the try (unwind_scopes), and
 * as the handler of an error (PARK ... ALWAYSEND). Code inlined that way must not be covered by
 * the regions of the try it belongs to (nor of the tries inside it): an error in an always block
 * is not for this try's catches. So leaving a try cuts its regions (region_cut) and a region is
 * reopened after the jump. A region needs a table entry per piece, and its target is patched in
 * when the handler's position is known. */

static void region_open(Comp *C, Loop *L) {
    L->region = true;
    L->rstart = C->nins;
}

static void region_cut(Comp *C, Loop *L) {
    if (!L->region || L->rstart < 0) return;
    if (C->nins > L->rstart) {
        grow((void **)&C->hs, &C->caphs, C->nhs + 1, sizeof *C->hs);
        C->hs[C->nhs] = (HandlerEntry){L->rstart, C->nins, -1, L->depth};
        patch_add(&L->ents, C->nhs++);
    }
    L->rstart = -1;
}

static void region_target(Comp *C, Loop *L, int target) { /* and forgets L's entries */
    for (int i = 0; i < L->ents.n; i++) C->hs[L->ents.at[i]].target = target;
    free(L->ents.at);
    L->ents.at = NULL;
    L->ents.n = L->ents.cap = 0;
}

static void region_reopen(Comp *C, Loop *stop) { /* after a jump out: the code that follows is inside again */
    for (Loop *L = C->loop; L != stop; L = L->up)
        if (L->region && L->rstart < 0) L->rstart = C->nins;
}

/* shortcut: always blocks are inlined once per exit, code size grows with nested always; switch to a shared
 * finally block if code size shows up in profiles */
/* The always block of L's try, as code at this point (outside L, so in the scope above it). */
static void inline_always(Comp *C, Loop *L) {
    Loop *sv = C->loop;
    int sd = C->fordepth;
    C->loop = L->up;
    C->fordepth = L->depth;
    stmt(C, L->try_->as.try_.always);
    C->loop = sv;
    C->fordepth = sd;
}

/* What leaving every scope from C->loop up to `stop` (exclusive) takes, innermost first, as the
 * tree-walker does it: close for-loop iterators, forget a catch's error, run always blocks. `at` is
 * where closing an iterator reports. */
static void unwind_scopes(Comp *C, Loop *stop, Node *at) {
    for (Loop *L = C->loop; L != stop; L = L->up) {
        switch (L->kind) {
        case N_FOR:
            emit(C, OP_ITEREND, 0, at);
            w(C, (uint32_t)L->slot);
            break;
        case SK_TRY:
            region_cut(C, L);
            if (L->try_->as.try_.always) inline_always(C, L);
            break;
        case SK_CATCH:
            region_cut(C, L);
            emit(C, OP_PARKEND, L->slot, NULL);
            if (L->try_->as.try_.always) inline_always(C, L);
            break;
        case SK_ALWAYS:
            region_cut(C, L); /* PARKEXIT may raise the parked error: not into this region */
            emit(C, OP_PARKEXIT, L->slot, NULL);
            break;
        case SK_WITH: /* leave() raising is not for this item's own handler */
            region_cut(C, L);
            emit(C, OP_WITHLEAVE, L->slot, L->try_);
            break;
        default: break;
        }
    }
}

/* ---- match ---- */

/* Does the pattern read names (copy the register locals into the env first) or capture (copy them
 * back)? match.c evaluates pattern values and binds captures through I->env. */
static void pat_use(const Node *p, bool *reads, bool *caps) {
    if (!p) return;
    switch (p->kind) {
    case N_PAT_CAPTURE: *caps = true; break;
    case N_PAT_AS: *caps = true; pat_use(p->as.pas.pattern, reads, caps); break;
    case N_PAT_STAR: if (p->as.name.name) *caps = true; break;
    case N_PAT_VALUE: case N_PAT_RANGE: *reads = true; break;
    case N_PAT_OR: case N_PAT_SEQ:
        for (int i = 0; i < p->as.list.items.count; i++) pat_use(p->as.list.items.items[i], reads, caps);
        break;
    case N_PAT_DICT:
        *reads = true;
        for (int i = 1; i < p->as.list.items.count; i += 2) pat_use(p->as.list.items.items[i], reads, caps);
        break;
    case N_PAT_CLASS:
        *reads = true;
        for (int i = 0; i < p->as.patcls.args.count; i++) pat_use(p->as.patcls.args.items[i], reads, caps);
        for (int i = 0; i < p->as.patcls.kwargs.count; i++)
            pat_use(p->as.patcls.kwargs.items[i]->as.kwarg.value, reads, caps);
        break;
    default: break;
    }
}

/* A match statement (dst < 0) or expression: [subject][MATCH, guard, body, jump to the end]... */
static void match_stmt(Comp *C, Node *n, int dst, bool tr) {
    NodeList *cs = &n->as.match.cases;
    bool want = n->as.match.is_expr;
    int save = C->top;
    int subj = tmp(C); /* the subject stays rooted in its register */
    expr_tr(C, n->as.match.subject, subj, true);
    Patch ends = {0};
    uint8_t *acc = defd_save(C); /* the state if no case runs, met with every case's end */
    for (int i = 0; i < cs->count; i++) {
        Node *c = cs->items[i];
        int csave = C->top;
        bool reads = false, caps = false;
        pat_use(c->as.case_.pattern, &reads, &caps);
        bool regs = C->regs && C->nlocals;
        int m = tmp(C);
        emit(C, OP_MATCH, m, c->as.case_.pattern);
        w(C, (uint32_t)subj);
        w(C, regs ? (reads || caps ? 1u : 0u) | (caps ? 2u : 0u) : 0u); /* copying out needs the env current */
        Patch skip = {0};
        patch_add(&skip, jump(C, OP_JMPF, m));
        C->top = csave;
        uint8_t *sv = defd_save(C);
        if (c->as.case_.guard) {
            int g = reg_of(C, opnd(C, c->as.case_.guard));
            patch_add(&skip, jump(C, OP_JMPF, g));
            C->top = csave;
        }
        if (c->as.case_.arrow) {
            if (want) {
                expr_tr(C, c->as.case_.body, dst, tr);
            } else {
                int t = tmp(C);
                expr(C, c->as.case_.body, t);
            }
        } else {
            stmt(C, c->as.case_.body);
        }
        C->top = csave;
        if (acc) for (int k = 0; k < C->nlocals; k++) acc[k] &= C->defd[k];
        patch_add(&ends, jump(C, OP_JMP, 0));
        patch_here(C, &skip);
        defd_restore(C, sv);
    }
    if (want) {
        emit(C, OP_MATCHFAIL, 0, n);
        w(C, (uint32_t)subj);
    }
    patch_here(C, &ends);
    defd_restore(C, acc);
    C->top = save;
}

static void defd_set(Comp *C, const uint8_t *s) {
    if (s) memcpy(C->defd, s, (size_t)C->nlocals);
}

static void try_stmt(Comp *C, Node *n) {
    Node *body = n->as.try_.body, *always = n->as.try_.always;
    NodeList *cs = &n->as.try_.catches;
    int d = C->fordepth; /* the slot of the catch's or the always block's parked error */
    if (d + 1 > C->maxfor) C->maxfor = d + 1;
    /* what the handlers know: the state before the try, minus what the body may have undone */
    uint8_t *before = defd_save(C);
    clear_undef_decls(C, n);
    uint8_t *hs = defd_save(C);
    defd_restore(C, before);

    Loop LB, LC, LD;
    memset(&LB, 0, sizeof LB);
    memset(&LC, 0, sizeof LC);
    memset(&LD, 0, sizeof LD);
    LB.kind = SK_TRY;
    LB.try_ = n;
    LB.depth = d;
    LB.up = C->loop;
    C->loop = &LB;
    region_open(C, &LB);
    stmt(C, body);
    region_cut(C, &LB);
    C->loop = LB.up;
    uint8_t *acc = NULL; /* the state every normal way out of the try agrees on */
    defd_meet(C, &acc);
    Patch tonorm = {0};
    patch_add(&tonorm, jump(C, OP_JMP, 0));

    int hc = -1, ha = -1;
    if (cs->count) {
        hc = C->nins;
        LC.kind = SK_CATCH;
        LC.try_ = n;
        LC.depth = d;
        LC.slot = d;
        if (always) region_open(C, &LC); /* an error in a catch still runs the always block */
        LC.up = C->loop;
        C->loop = &LC;
        C->fordepth = d + 1;
        Patch nomatch = {0};
        emit(C, OP_CATCHENTER, d, NULL);
        w(C, 0);
        patch_add(&nomatch, C->nins - 1);
        for (int i = 0; i < cs->count; i++) {
            Node *c = cs->items[i];
            Node *ty = c->as.catch_.type;
            int save = C->top;
            Patch skip = {0};
            defd_set(C, hs);
            if (ty) {
                emit(C, OP_CATCHTEST, C->regs && C->nlocals && type_reads_locals(ty), NULL);
                w(C, (uint32_t)d);
                w(C, kptr(C, ty));
                w(C, 0);
                patch_add(&skip, C->nins - 1);
            }
            if (c->as.catch_.name) {
                Node *nm = c->as.catch_.nm;
                nm->as.name.slot = c->as.catch_.slot;
                nm->as.name.depth = c->as.catch_.slot >= 0 ? 0 : -1;
                int t = tmp(C);
                emit(C, OP_CATCHERR, t, NULL);
                w(C, (uint32_t)d);
                bind(C, nm, (uint32_t)t, BIND_CREATE, NULL, NULL);
                pos(C, c); /* as run_catches leaves I->cur_node */
            }
            emit(C, OP_HANDLING, d, NULL);
            stmt(C, c->as.catch_.body);
            emit(C, OP_PARKEND, d, NULL);
            defd_meet(C, &acc);
            patch_add(&tonorm, jump(C, OP_JMP, 0));
            patch_here(C, &skip);
            C->top = save;
        }
        patch_here(C, &nomatch);
        emit(C, OP_CATCHNOMATCH, d, NULL);
        region_cut(C, &LC);
        C->loop = LC.up;
        C->fordepth = d;
    }
    if (always) { /* an error: park it, run the block, and the error goes on (or the block's own replaces it) */
        defd_set(C, hs);
        ha = C->nins;
        LD.kind = SK_ALWAYS;
        LD.try_ = n;
        LD.depth = d + 1;
        LD.slot = d;
        C->fordepth = d + 1;
        emit(C, OP_PARK, d, NULL);
        region_open(C, &LD);
        LD.up = C->loop;
        C->loop = &LD;
        stmt(C, always);
        region_cut(C, &LD);
        C->loop = LD.up;
        emit(C, OP_ALWAYSEND, d, NULL);
        region_target(C, &LD, C->nins);
        emit(C, OP_ALWAYSFAIL, d, NULL);
        C->fordepth = d;
    }
    region_target(C, &LB, cs->count ? hc : ha);
    region_target(C, &LC, ha);

    patch_here(C, &tonorm);
    defd_set(C, acc);
    free(acc);
    free(hs);
    if (always) stmt(C, always); /* the way out of a body or catch that finished */
}


/* `with a as x, b as y: body`: every item enters, runs everything after it, and leaves (eval.c
 * with_item). [WITHENTER][bind the target][the rest][WITHLEAVE][jump over][WITHFAIL]: the region
 * of the item covers the target and the rest, and its handler (WITHFAIL) calls leave() with the
 * error and lets the error go on. Every way out of the rest (bring_back, scratch, leap) leaves
 * the item first (unwind_scopes); the item's leave() is not inside its own region. */
static void with_item(Comp *C, Node *n, int idx) {
    NodeList *items = &n->as.with.items;
    if (idx >= items->count) {
        stmt(C, n->as.with.body);
        return;
    }
    Node *e = items->items[idx], *target = items->items[idx + 1];
    int save = C->top;
    int rv = tmp(C), rl = tmp(C), re = tmp(C);
    expr_tr(C, e, rv, true); /* the lookups below report where eval_expr left I->cur_node */
    emit(C, OP_WITHENTER, rv, NULL);
    w(C, (uint32_t)rl);
    w(C, (uint32_t)re);
    w(C, kptr(C, e));
    Loop L;
    memset(&L, 0, sizeof L);
    L.kind = SK_WITH;
    L.try_ = e;
    L.slot = rl;
    L.depth = C->fordepth;
    L.up = C->loop;
    C->loop = &L;
    region_open(C, &L);
    if (target) bind(C, target, (uint32_t)re, BIND_CREATE, NULL, e);
    with_item(C, n, idx + 2);
    region_cut(C, &L);
    C->loop = L.up;
    emit(C, OP_WITHLEAVE, rl, e);
    Patch over = {0};
    patch_add(&over, jump(C, OP_JMP, 0));
    int h = C->nins;
    emit(C, OP_WITHFAIL, rl, e);
    region_target(C, &L, h);
    patch_here(C, &over);
    C->top = save;
}
/* scratch / leap [label]: leaves the scopes between here and the loop (see unwind_scopes). */
static void jump_stmt(Comp *C, Node *n) {
    const char *lab = n->as.jump.label;
    Loop *tgt = C->loop;
    while (tgt && (tgt->kind >= SK_TRY || (lab && !(tgt->label && strcmp(tgt->label, lab) == 0))))
        tgt = tgt->up;
    if (!tgt) {
        fail(C, n);
        return;
    }
    unwind_scopes(C, tgt, n); /* the tree-walker closes them at this statement */
    if (n->kind == N_LEAP) {
        emit(C, OP_JMP, 0, NULL);
        w(C, (uint32_t)tgt->cont);
    } else {
        if (tgt->kind == N_FOR) {
            emit(C, OP_ITEREND, 0, n);
            w(C, (uint32_t)tgt->slot);
        }
        patch_add(&tgt->brk, jump(C, OP_JMP, 0));
    }
    region_reopen(C, tgt);
}

static void return_stmt(Comp *C, Node *n) {
    if (!C->fn) {
        fail(C, n);
        return;
    }
    bool closes = false, runs = false; /* iterators to close, always blocks to run */
    for (Loop *L = C->loop; L; L = L->up) {
        closes |= L->kind == N_FOR;
        runs |= (L->kind == SK_TRY || L->kind == SK_CATCH) && L->try_->as.try_.always;
    }
    Node *at = n->as.ret.value ? tw_last(n->as.ret.value) : n; /* where loop_end closes them */
    uint32_t v = n->as.ret.value ? opnd_tr(C, n->as.ret.value, closes && !at) : kvoid(C);
    if (runs && !(v & VM_KBIT) && (int)v < C->nlocals) { /* an always block may assign the local */
        int t = tmp(C);
        move(C, t, v);
        v = (uint32_t)t;
    }
    unwind_scopes(C, NULL, at); /* the value first, then the scopes close, innermost first */
    emit(C, OP_RET, 0, NULL);
    w(C, v);
    region_reopen(C, NULL);
}

static void func_stmt(Comp *C, Node *n) {
    int slot = n->as.func.slot; /* a nested think makes its function's env escape: no register case */
    NYA_ASSERT(slot < 0 || !C->regs);
    int f = tmp(C);
    emit(C, OP_MKFUNC, f, n);
    if (slot < 0) {
        emit(C, OP_DEFGLOBAL, 0, n);
        w(C, (uint32_t)f);
    } else { /* a nested think: its name is a slot of this call's env */
        emit(C, OP_SETENV, 0, NULL);
        w(C, (uint32_t)f);
        w(C, 0);
        w(C, (uint32_t)slot);
    }
}

/* shoo x, x[i], x[a:b], x.name: each target in turn, its parts evaluated like an assignment target. */
static void shoo_stmt(Comp *C, Node *n) {
    NodeList *ts = &n->as.names.names;
    for (int i = 0; i < ts->count; i++) {
        Node *t = ts->items[i];
        int save = C->top;
        switch (t->kind) {
        case N_NAME:
            emit(C, OP_SHOO, 0, t);
            w(C, is_reg_local(C, t) ? (uint32_t)t->as.name.slot : VM_NONE);
            if (is_reg_local(C, t)) C->defd[t->as.name.slot] = 0;
            break;
        case N_INDEX: {
            uint32_t o = opnd(C, t->as.index.obj);
            uint32_t x = opnd(C, t->as.index.index);
            emit(C, OP_DELINDEX, 0, t);
            w(C, o);
            w(C, x);
            break;
        }
        case N_SLICE: {
            uint32_t o = opnd(C, t->as.slice.obj);
            Node *parts[3] = {t->as.slice.lo, t->as.slice.hi, t->as.slice.step};
            uint32_t p[3];
            for (int k = 0; k < 3; k++) p[k] = parts[k] ? opnd(C, parts[k]) : kvoid(C);
            emit(C, OP_DELSLICE, 0, t);
            w(C, o);
            for (int k = 0; k < 3; k++) w(C, p[k]);
            break;
        }
        case N_ATTR: {
            uint32_t o = opnd(C, t->as.attr.obj);
            emit(C, OP_DELATTR, 0, t);
            w(C, o);
            break;
        }
        default: fail(C, t); break;
        }
        C->top = save;
    }
}

/* `drop from src`: a loop that drops every item (exec_drop_from: no POLL, the iterator in a scope
 * slot, I->cur_node left alone between items). An error (the close signal at a DROP) ends it early. */
static void drop_from(Comp *C, Node *n) {
    int save = C->top;
    int src = tmp(C);
    expr_tr(C, n->as.ret.value, src, true);
    int slot = C->fordepth++;
    if (C->fordepth > C->maxfor) C->maxfor = C->fordepth;
    emit(C, OP_FORPREP, src, n->as.ret.value);
    w(C, (uint32_t)slot);
    C->top = save; /* the Iter keeps its source rooted */
    int cont = C->nins;
    int item = tmp(C);
    emit(C, OP_CFORNEXT, item, NULL);
    w(C, (uint32_t)slot);
    w(C, 0);
    int out = C->nins - 1;
    emit(C, OP_DROP, 0, NULL);
    w(C, (uint32_t)item);
    emit(C, OP_JMP, 0, NULL);
    w(C, (uint32_t)cont);
    land(C, out);
    C->fordepth--;
    C->top = save;
}

static void stmt(Comp *C, Node *n) {
    if (C->fail) return;
    if (stack_low(C->I)) {
        C->deep = true;
        fail(C, n);
        return;
    }
    int save = C->top;
    switch (n->kind) {
    case N_PROGRAM:
    case N_BLOCK:
        for (int i = 0; i < n->as.block.stmts.count; i++) stmt(C, n->as.block.stmts.items[i]);
        break;
    case N_EXPR_STMT: {
        int t = tmp(C);
        expr(C, n->as.ret.value, t);
        emit(C, OP_EXPRSTMT, t, NULL);
        break;
    }
    case N_DECL: {
        NodeList *ts = &n->as.decl.targets;
        int mode = BIND_DECL | (n->as.decl.fixed ? BIND_FIXED : 0);
        Node *type = ts->count == 1 && ts->items[0]->kind == N_NAME ? n->as.decl.type : NULL;
        if (n->as.decl.value) {
            assign_value(C, ts, n->as.decl.value, mode, type);
        } else { /* `cat x`: declared, no value yet */
            uint32_t u = kadd(C, V_UNDEF);
            for (int i = 0; i < ts->count; i++) bind(C, ts->items[i], u, mode, type, n);
        }
        break;
    }
    case N_ASSIGN: assign_value(C, &n->as.assign.targets, n->as.assign.value, 0, NULL); break;
    case N_AUG_ASSIGN: aug(C, n); break;
    case N_IF: if_stmt(C, n); break;
    case N_WHILE: while_stmt(C, n); break;
    case N_REPEAT: repeat_stmt(C, n); break;
    case N_FOR: for_stmt(C, n); break;
    case N_SCRATCH:
    case N_LEAP: jump_stmt(C, n); break;
    case N_RETURN: return_stmt(C, n); break;
    case N_TRY: try_stmt(C, n); break;
    case N_WITH: with_item(C, n, 0); break;
    case N_HISS: {
        uint32_t v = n->as.ret.value ? opnd(C, n->as.ret.value) : VM_NONE;
        emit(C, OP_HISS, 0, n);
        w(C, v);
        break;
    }
    case N_INSIST: { /* the message is evaluated only when the condition fails */
        int c = reg_of(C, opnd(C, n->as.insist.cond));
        int ok = jump(C, OP_JMPT, c);
        uint32_t m = n->as.insist.msg ? opnd_tr(C, n->as.insist.msg, true) : VM_NONE;
        emit(C, OP_INSIST, 0, n);
        w(C, m);
        land(C, ok);
        break;
    }
    case N_DEFER: emit(C, OP_DEFER, 0, n); break;
    case N_DROP: { /* I->cur_node where the value left it, as gen_drop finds it */
        Node *at = tw_last(n->as.ret.value);
        uint32_t v = opnd_tr(C, n->as.ret.value, !at);
        emit(C, OP_DROP, 0, at);
        w(C, v);
        break;
    }
    case N_DROP_FROM: drop_from(C, n); break;
    case N_FUNC: func_stmt(C, n); break;
    case N_MATCH: match_stmt(C, n, -1, false); break;
    case N_CLAN: /* clan.c runs the statement; every expression in it runs as code compiled once per node (vm_eval) */
        emit(C, OP_CLAN, 0, n);
        break;
    case N_BREED: emit(C, OP_BREED, 0, n); break;
    case N_DECORATED:
        NYA_ASSERT(!C->regs); /* a nested think or clan makes its function's env escape */
        emit(C, OP_DECORATED, 0, n);
        break;
    case N_ADOPT: emit(C, OP_ADOPT, 0, n); break;
    case N_SHOO: shoo_stmt(C, n); break;
    case N_NAP:
    case N_PRIDE:
    case N_OUTER: break; /* the resolver already used pride/outer */
    default: fail(C, n); break;
    }
    C->top = save;
}

/* ---- entry points ---- */

static void comp_init(Comp *C, Interp *I, Node *fn) {
    memset(C, 0, sizeof *C);
    C->I = I;
    C->fn = fn;
    C->last_op = OP_HALT;
    C->last_at = -1;
}

static void comp_free(Comp *C) {
    free(C->ins);
    free(C->nodes);
    free(C->k);
    free(C->gc);
    free(C->hs);
    free(C->defd);
}

static void *copy_out(Interp *I, const void *p, size_t n) {
    if (!n) return NULL;
    void *q = gc_realloc(I, NULL, 0, n);
    memcpy(q, p, n);
    return q;
}

static ObjCode *finish(Comp *C, Node *decl) {
    Interp *I = C->I;
    if (!C->fail) {
        emit(C, OP_RETV, 0, NULL);
        NYA_ASSERT(C->nins == C->last_at + code_op_words[C->last_op]);
    }
    if (C->fail && C->deep) {
        UNROOT(I, C->nroot);
        comp_free(C);
        return NULL;
    }
    if (C->fail) {
        fflush(stdout);
        fprintf(stderr, "Nyathon internal error: cannot compile %s (line %d)\n", ast_kind_name(C->fail->kind), C->fail->line);
        abort();
    }
    ObjCode *c = code_new(I, decl);
    ROOT(I, V_OBJ(c));
    /* every array is allocated (each may collect; c is rooted and still empty) before any is set */
    uint32_t *ins = copy_out(I, C->ins, (size_t)C->nins * sizeof *C->ins);
    Node **nodes = copy_out(I, C->nodes, (size_t)C->nins * sizeof *C->nodes);
    Value *k = copy_out(I, C->k, (size_t)C->nk * sizeof *C->k);
    GlobalCache *gcs = copy_out(I, C->gc, (size_t)C->ngc * sizeof *C->gc);
    HandlerEntry *hands = copy_out(I, C->hs, (size_t)C->nhs * sizeof *C->hs);
    c->ins = ins;
    c->nodes = nodes;
    c->nins = C->nins;
    c->k = k;
    c->nk = C->nk;
    c->gcache = gcs;
    c->ngcache = C->ngc;
    c->handlers = hands;
    c->nhandlers = C->nhs;
    c->nregs = C->maxreg;
    c->nlocals = C->nlocals;
    c->nslots = C->maxfor;
    UNROOT(I, 1 + C->nroot);
    comp_free(C);
    return c;
}

ObjCode *compile_function(Interp *I, Node *decl) {
    Comp C;
    comp_init(&C, I, decl);
    C.regs = !decl->as.func.env_escapes && !decl->as.func.is_generator; /* a generator's arguments are bound in its env */
    C.nlocals = C.regs ? decl->as.func.local_count : 0;
    C.top = C.maxreg = C.nlocals;
    if (C.regs && C.nlocals) {
        C.defd = calloc((size_t)C.nlocals, 1);
        if (!C.defd) buf_oom();
        NodeList *ps = &decl->as.func.params;
        for (int i = 0; i < ps->count; i++) /* every parameter is bound before the body runs */
            if (ps->items[i]->as.param.slot >= 0) C.defd[ps->items[i]->as.param.slot] = 1;
        if (decl->as.func.is_method && decl->as.func.myself_slot >= 0) C.defd[decl->as.func.myself_slot] = 1;
        C.walrus = walrus_in(decl->as.func.body);
    }
    if (decl->as.func.expr_body) {
        uint32_t v = opnd(&C, decl->as.func.body);
        emit(&C, OP_RET, 0, NULL);
        w(&C, v);
    } else {
        stmt(&C, decl->as.func.body);
    }
    return finish(&C, decl);
}

ObjCode *compile_expr(Interp *I, Node *e) {
    Comp C;
    comp_init(&C, I, NULL);
    pos(&C, e); /* eval_expr's own `I->cur_node = n` */
    uint32_t v = opnd_tr(&C, e, true);
    emit(&C, OP_RET, 0, NULL);
    w(&C, v);
    return finish(&C, e);
}

ObjCode *compile_module(Interp *I, Node *prog) {
    Comp C;
    comp_init(&C, I, NULL);
    stmt(&C, prog);
    return finish(&C, prog);
}
