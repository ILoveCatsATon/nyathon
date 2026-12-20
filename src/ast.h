/* AST node definitions, arena allocator and AST dumper.
 *
 * Shared contract between the parser (builds nodes) and the resolver and
 * interpreter (read them). All nodes and their strings live in an Arena and
 * are freed together; nothing in the AST is individually freed.
 *
 * Operators (bin.op, cmp.ops[i]) hold a TokenType from token.h, or one of the
 * OP_* extras below for operators that are not a single token.
 */
#ifndef NYA_AST_H
#define NYA_AST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "token.h"

/* ---- Arena: chunked bump allocator (64 KB chunks) ---- */
typedef struct Arena Arena;
Arena *arena_new(void);
void *arena_alloc(Arena *, size_t); /* zero-filled, max_align_t-aligned */
void arena_free(Arena *);
char *arena_strdup(Arena *, const char *s, size_t len); /* NUL-terminated copy */

/* ---- Operators that are not a single TokenType ---- */
enum {
    /* Not the char 'f': that value collides with a TokenType. */
    OP_FORMAT = 0x100, /* N_BINARY inside N_TEMPLATE: a = expr, b = spec or NULL */
    OP_NOT_IN, /* `not in` in N_COMPARE */
    OP_IS_NOT,         /* `is not` in N_COMPARE */
    OP_OPTIONAL,       /* N_UNARY: optional type `T?`, a = the type */
    OP_FORMAT_DEBUG    /* like OP_FORMAT, for a debug-form `{x=}` part */
};

/* Type expressions (decl.type, param.type, func.ret_type, catch_.type, slot
 * types) are ordinary expression nodes:
 *   str, int, ...   N_NAME
 *   mod.Type        N_ATTR
 *   list[int]       N_INDEX (obj = generic, index = argument;
 *                   dict[str, int]: index = N_TUPLE of the arguments)
 *   void            N_VOID
 *   A | B           N_BINARY, op TOK_PIPE (union)
 *   T?              N_UNARY, op OP_OPTIONAL, a = T (optional)
 */

typedef enum NodeKind {
    /* expressions */
    N_INT, N_FLOAT, N_STRING, N_TEMPLATE, N_BOOL, N_VOID, N_NAME, N_MYSELF,
    N_UNARY, N_BINARY, N_COMPARE /* chained */, N_AND, N_OR, N_NOT, N_COALESCE,
    N_TERNARY, N_RANGE, N_CALL, N_INDEX, N_SLICE, N_ATTR, N_OPT_ATTR,
    N_OPT_INDEX, N_LIST, N_TUPLE, N_DICT, N_SET, N_LISTCOMP, N_DICTCOMP,
    N_SETCOMP, N_GENEXP, N_LAMBDA, N_WALRUS, N_STARRED, N_DOUBLESTARRED, N_KWARG,
    N_DICT_PATTERN_TARGET,
    N_COMP_FOR, /* one `for targets in iter [if cond]*` clause of a comprehension */
    N_PARAM,    /* one function/lambda parameter */
    N_CATCH,    /* one catch clause of N_TRY */
    /* statements */
    N_PROGRAM, N_BLOCK, N_EXPR_STMT, N_DECL, N_ASSIGN, N_AUG_ASSIGN, N_IF,
    N_WHILE, N_FOR, N_REPEAT, N_SCRATCH, N_LEAP, N_NAP, N_RETURN, N_FUNC,
    N_TRY, N_HISS, N_INSIST, N_PRIDE, N_OUTER, N_SHOO, N_DEFER, N_WITH,
    N_DECORATED, N_DROP, /* N_DROP: `drop value` (ret.value), generator bodies only */
    N_DROP_FROM, /* `drop from iterable` (ret.value), generator bodies only */
    N_CLAN,      /* `clan Name:` (clan.name, clan.parent, clan.members) */
    N_BREED,     /* `breed Name:` (breed.name, breed.variants of N_VARIANT, breed.slot) */
    N_VARIANT,   /* one breed variant: variant.name, variant.fields (payload names), variant.value or NULL */
    N_ELDER,     /* `elder.NAME` (name.name = NAME; depth/slot = the method's `myself`, like N_MYSELF) */
    N_MATCH,     /* `match` statement or expression (match.subject, match.cases of N_CASE, match.is_expr) */
    N_CASE,      /* one `case` arm (case_.pattern, case_.guard or NULL, case_.body, case_.arrow) */
    /* patterns (inside N_CASE only) */
    N_PAT_VALUE, /* a literal or dotted name compared with == (ret.value) */
    N_PAT_CAPTURE, /* binds the subject to a name (name.name, depth, slot) */
    N_PAT_WILD,  /* `_` */
    N_PAT_STAR,  /* `*rest` or `*_` in a sequence pattern (name.name NULL for `_`) */
    N_PAT_OR,    /* `a | b` (list.items) */
    N_PAT_SEQ,   /* `[..]` or `(..)` (list.items, at most one N_PAT_STAR) */
    N_PAT_RANGE, /* `1..9` (ret.value = the N_RANGE node, bounds are literals or dotted names) */
    N_PAT_DICT,  /* `{key: pattern, ...}` (list.items: key, pattern, key, pattern...) */
    N_PAT_CLASS, /* `Name(p, k: p)` (patcls.cls, patcls.args, patcls.kwargs of N_KWARG holding a pattern) */
    N_PAT_AS,    /* `pattern as name` (pas.pattern, pas.name, depth, slot) */
    /* modules */
    N_ADOPT,       /* `adopt a.b [as x]` or `from a.b adopt names / *` (adopt.*; module-level statement) */
    N_IMPORT_NAME, /* one `name [as alias]` of a from-adopt (adopt.module = name, adopt.alias) */
    N_WAIT_FOR,    /* `wait_for X` (ret.value = X; only inside a zoom think) */
    N_KIND_COUNT
} NodeKind;

typedef struct Node Node;

/* One module-level `think`, in source order (filled by the resolver on the
 * N_PROGRAM node). The interpreter uses it for "defined later (line N)". */
typedef struct TopThink {
    const char *name;
    int line;
} TopThink;

typedef struct NodeList {
    Node **items;
    int count, cap;
} NodeList;

struct Node {
    NodeKind kind;
    int line, col, span;
    struct ObjCode *vmexpr; /* vm.c vm_eval: this expression compiled (rooted in Interp.vm_codes); NULL = not yet */
    union {
        int64_t ival;                                    /* N_INT */
        double fval;                                     /* N_FLOAT */
        bool bval;                                       /* N_BOOL (awake = true) */
        struct { const char *s; int len; struct ObjStr *obj; } str; /* N_STRING, decoded, NUL-terminated;
                                                         * obj: its interned value, set on first eval;
                                                         * an AST is evaluated by one Interp only (obj belongs to its heap) */
        /* N_TEMPLATE: literal parts are N_STRING; expression parts are
         * N_BINARY with op OP_FORMAT, a = expr, b = format-spec N_STRING or NULL.
         * Debug-style `{x=}` parts use op OP_FORMAT_DEBUG instead (the
         * evaluator uses repr when there is no spec), and the parser puts the
         * expression's source text ("x=") as a literal part right before. */
        struct { NodeList parts; } tmpl;
        /* N_NAME: resolver fills depth/slot; depth -1 = global. The parser
         * initializes depth = -1 and slot = -1. */
        struct {
            const char *name;
            int depth, slot;
            /* Global lookup cache, used only for depth -1 and filled lazily by eval.c (all zero from
             * the arena). len/hash are of `name` (hashed says they are set). A hit is valid only
             * while `gtab` is the running module's globals table and its version is `gver`; a hit
             * in the builtins also needs the builtins' version `bver` (in_builtins). `slotp` is the
             * Value slot found. Never a GC root: tables never move values without a version bump. */
            size_t len;
            uint64_t hash;
            struct Table *gtab;
            struct Value *slotp;
            uint64_t gver, bver;
            bool hashed, in_builtins;
        } name;
        /* N_UNARY (a = operand, b NULL), N_BINARY, N_AUG_ASSIGN (op = the
         * augmented token, a = target, b = value), N_AND/N_OR/N_COALESCE
         * (a, b), N_NOT/N_STARRED/N_DOUBLESTARRED (a), N_WALRUS (a = N_NAME,
         * b = value). */
        struct { int op; Node *a, *b; } bin;
        /* N_COMPARE: operands.count == n, ops has n-1 entries (arena-allocated). */
        struct { NodeList operands; int *ops; } cmp;
        /* N_IF (negate = unless; then is an N_BLOCK; els is an N_BLOCK, an
         * N_IF for an elif, or NULL. A trailing modifier `stmt if c` is an
         * N_IF whose then block holds just that statement),
         * N_TERNARY (cond ? then : els). */
        struct { Node *cond, *then, *els; bool negate; } cond;
        struct { Node *start, *end, *step; bool exclusive; } range;
        /* args: plain exprs, N_STARRED, N_DOUBLESTARRED, N_KWARG */
        struct { Node *callee; NodeList args; } call;
        struct { Node *obj; Node *index; } index;     /* N_INDEX, N_OPT_INDEX */
        struct { Node *obj; Node *lo, *hi, *step; } slice;
        struct { Node *obj; const char *attr; } attr; /* N_ATTR, N_OPT_ATTR */
        /* N_LIST/N_TUPLE/N_SET items. N_DICT: always pairs, key at even and
         * value at odd index; a `**expr` entry is (N_DOUBLESTARRED, NULL).
         * N_DICT_PATTERN_TARGET: the dict-destructuring target items. */
        struct { NodeList items; } list;
        /* N_LISTCOMP/N_SETCOMP/N_GENEXP: elt. N_DICTCOMP: elt = key, val = value.
         * fors: N_COMP_FOR nodes, outermost first. */
        struct { Node *elt, *val; NodeList fors; int local_count; } comp; /* local_count: resolver */
        struct { NodeList targets; Node *iter; NodeList conds; } compfor;
        /* N_DECL / N_ASSIGN: one target binds the value; several (`a, b = ...`)
         * unpack it. Decl targets are names, *name, and tuple/list/dict
         * patterns of names; value NULL = no initializer (`cat x`). */
        struct { NodeList targets; Node *type; Node *value; bool fixed; } decl;
        struct { NodeList targets; Node *value; } assign;
        /* N_WHILE (until = `until` loop); N_REPEAT uses cond as the count
         * (NULL = forever). */
        struct { Node *cond, *body; bool until; const char *label; } loop;
        struct { NodeList targets; Node *iter, *body; const char *label; } forl;
        struct { const char *label; } jump;           /* N_SCRATCH, N_LEAP */
        /* N_RETURN, N_HISS (value NULL: bare bring_back / re-raise), N_DEFER,
         * N_EXPR_STMT. `bring_back a, b` and `x = 1, 2` values are N_TUPLE. */
        struct { Node *value; } ret;
        struct { Node *cond, *msg; } insist;
        /* N_FUNC / N_LAMBDA. name NULL for lambdas. params: N_PARAM nodes.
         * expr_body: body is an expression, not an N_BLOCK. */
        struct {
            const char *name; NodeList params; Node *ret_type; Node *body;
            bool expr_body; int local_count; bool is_lambda;
            bool is_generator; /* resolver: own body contains `drop` */
            bool is_zoom;      /* parser: `zoom think` */
            struct Node **slot_types;
            int slot; /* resolver: slot of `name` in the enclosing function scope; -1 = module global / lambda / method */
            bool is_method;  /* parser: a `think` inside a clan body (resolver clears it for @static: no `myself`) */
            bool is_static, is_property, is_setter; /* parser: @static / @property / @NAME.setter on a method */
            int myself_slot; /* resolver: hidden `myself` slot right after the params (methods only) */
            const char *doc; /* parser: cleaned help note, or NULL */
            /* resolver: false only when nothing in the function's own scope (body, parameter
             * defaults and types, return type; not nested functions) can keep its call env past
             * the call, so call_function may recycle the env (env_acquire/env_release, object.h).
             * ast_new sets it true; resolve_function computes it. */
            bool env_escapes;
            struct ObjCode *vmcode; /* vm.c: the compiled code, shared by every closure of this decl (rooted in Interp.vm_codes) */
        } func;
        /* kind: 0 normal, 1 *args, 2 **kw, 3 bare `*`. name NULL for bare `*`. */
        /* slot: resolver; the parameter's slot in the function's env, -1 for a bare `*`. */
        struct { const char *name; Node *type; Node *def; int kind; int slot; } param;
        struct { const char *name; Node *value; } kwarg;      /* N_KWARG */
        /* catches: N_CATCH nodes. */
        struct { Node *body; NodeList catches; Node *always; } try_;
        /* type: the (union) type expression, NULL for a bare catch;
         * name: the `as` name or NULL. */
        struct { Node *type; const char *name; Node *body; int slot; Node *nm; } catch_; /* slot: resolver, -1 = global; nm: the `as` name as an N_NAME node (the bytecode compiler binds it) */
        /* items: pairs (expr, target-or-NULL) at even/odd indexes; a NULL
         * entry means the item has no `as` target. */
        struct { NodeList items; Node *body; } with;
        /* N_PRIDE/N_OUTER: N_NAME nodes. N_SHOO: the targets (N_NAME,
         * N_ATTR, N_INDEX or N_SLICE). */
        struct { NodeList names; } names;
        struct { NodeList decorators; Node *target; } deco;
        /* N_CLAN: parent = the dotted-name expression of `clan A(B)` or NULL; members are N_DECL (a typed `cat` = instance field, an untyped
         * `cat` = clan attribute, `fixed` = constant attribute) and N_FUNC
         * methods (is_method). slot: resolver, the clan name's slot in the
         * enclosing function scope, -1 at module level. */
        struct { const char *name; Node *parent; NodeList members; int slot; const char *doc; } clan; /* doc: parser help note or NULL */
        /* N_BREED: slot as for N_CLAN. N_VARIANT: `NAME`, `NAME = v`, `NAME(f1, f2)`; fields has nfields arena strings. */
        struct { const char *name; NodeList variants; int slot; } breed;
        struct { const char *name; const char **fields; int nfields; Node *value; } variant;
        /* N_MATCH: is_expr = the `=>` expression form. N_CASE: body is an N_BLOCK, or (arrow) an expression. */
        struct { Node *subject; NodeList cases; bool is_expr; } match;
        struct { Node *pattern, *guard, *body; bool arrow; } case_;
        struct { Node *cls; NodeList args, kwargs; } patcls;
        struct { Node *pattern; const char *name; int depth, slot; } pas; /* N_PAT_AS */
        /* N_ADOPT: module = dotted name; alias = `as` name or NULL; is_from = `from m adopt ...`;
         * star = `from m adopt *`; names = the N_IMPORT_NAME list (is_from, not star). */
        struct { const char *module; const char *alias; bool is_from, star; NodeList names; } adopt;
        /* N_PROGRAM, N_BLOCK. top_thinks/top_think_count: N_PROGRAM only, resolver. */
        struct { NodeList stmts; TopThink *top_thinks; int top_think_count; const char *doc; } block; /* doc: N_PROGRAM help note or NULL */
    } as;
};

Node *ast_new(Arena *a, NodeKind k, int line, int col, int span); /* zeroed */
void nodelist_push(Arena *a, NodeList *l, Node *n);

/* Text of an operator (TokenType or OP_*), e.g. "+", "not in". "?" if unknown. */
const char *ast_op_text(int op);
/* CamelCase kind name without the N_ prefix, e.g. "ExprStmt". */
const char *ast_kind_name(NodeKind k);

void ast_dump(const Node *n, FILE *out);

#endif
