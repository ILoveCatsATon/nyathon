/* AST construction, arena allocator and the AST dumper.
 *
 * ast_dump format (pinned by golden tests; change only deliberately):
 *   - One node per line, two spaces of indentation per depth.
 *   - A line is the kind name (enum name without N_, CamelCase: ExprStmt,
 *     OptAttr) followed by scalar fields separated by single spaces:
 *       Int 3 | Float 1.5 | Bool awake|asleep | Name x | Attr x | OptAttr x
 *       String "text" (escapes \n \t \r \\ \" \xHH) | Binary + | Unary -
 *       template parts: Binary f ({x}, {x:spec}) | Binary f= (debug {x=})
 *       AugAssign += | Compare < <= (one operator per link) | Kwarg k
 *       Decl fixed | If unless | While until | Range exclusive
 *       Match [expr] | Case [=>] | PatCapture x | PatStar rest (or `_`) | PatAs x | PatWild | PatValue
 *       | PatOr | PatSeq | PatRange | PatDict (key, pattern pairs inline) | PatClass (class expr inline)
 *       Func greet [method] [static|property|setter] | Param x [*|**] | Param * (bare) | Catch e
 *       labels print as ` label=name` (While/Repeat/For/Scratch/Leap).
 *     Kinds without scalars print just the name.
 *   - Children follow in struct order. NULL children are skipped.
 *   - A list whose node has no other children (Program, Block, List, Tuple,
 *     Set, Dict, DictPatternTarget, Template, Compare operands, Pride, Outer,
 *     Shoo) prints its elements inline at the child level.
 *   - Any node with a list plus other children, and any node with several
 *     optional single children, prints each such group under a label line
 *     `name:` at the child level with the contents one level deeper:
 *       Call args:   Decl targets:/type:/value:   Assign targets:
 *       For targets: Func params:/returns:        Try catches:
 *       Decorated decorators:                     CompFor targets:/conds:
 *       comprehension fors:   Param type:/default:
 *       Match cases:   Case guard: (pattern inline first, then body)   PatClass args:/kw:
 *       Slice lo:/hi:/step:   Range start:/end:/step:
 *     Empty or NULL groups print no label at all.
 *   - With prints one `item:` label per with-item (no `items:` group), holding
 *     the item's expression and, when it has one, an `as:` label with the
 *     target; so `with a as b, c` and `with a, b as c` dump differently:
 *       With                With
 *         item:               item:
 *           Name a              Name a
 *           as:               item:
 *             Name b            Name b
 *         item:                 as:
 *           Name c                Name c
 *         Block ...           Block ...
 *   - Other single children (callee, cond, body, ...) are printed inline in
 *     struct order without a label.
 */
#include "ast.h"

#include <stdalign.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "common.h"

/* ---- Arena ---- */

#define ARENA_CHUNK 65536

typedef union ChunkHeader {
    struct { union ChunkHeader *next; size_t cap, used; } h;
    max_align_t align;
} ChunkHeader;

struct Arena {
    ChunkHeader *head; /* chunk currently being bump-allocated from */
};

static ChunkHeader *chunk_new(size_t cap) {
    ChunkHeader *c = calloc(1, size_add(sizeof(ChunkHeader), cap));
    if (!c) buf_oom();
    c->h.cap = cap;
    return c;
}

Arena *arena_new(void) {
    Arena *a = calloc(1, sizeof *a);
    if (!a) buf_oom();
    a->head = chunk_new(ARENA_CHUNK);
    return a;
}

void *arena_alloc(Arena *a, size_t n) {
    size_t al = alignof(max_align_t);
    if (n == 0) n = 1;
    n = size_mul(size_add(n, al - 1) / al, al);
    if (n > ARENA_CHUNK) {
        /* Oversized: own chunk, linked behind head so head keeps its space. */
        ChunkHeader *c = chunk_new(n);
        c->h.used = n;
        c->h.next = a->head->h.next;
        a->head->h.next = c;
        return (char *)(c + 1);
    }
    if (a->head->h.cap - a->head->h.used < n) {
        ChunkHeader *c = chunk_new(ARENA_CHUNK);
        c->h.next = a->head;
        a->head = c;
    }
    void *p = (char *)(a->head + 1) + a->head->h.used;
    a->head->h.used += n;
    return p; /* chunks are calloc'd and never reused, so already zero */
}

void arena_free(Arena *a) {
    if (!a) return;
    ChunkHeader *c = a->head;
    while (c) {
        ChunkHeader *next = c->h.next;
        free(c);
        c = next;
    }
    free(a);
}

char *arena_strdup(Arena *a, const char *s, size_t len) {
    char *p = arena_alloc(a, size_add(len, 1));
    memcpy(p, s, len);
    p[len] = 0;
    return p;
}

/* ---- Construction ---- */

Node *ast_new(Arena *a, NodeKind k, int line, int col, int span) {
    Node *n = arena_alloc(a, sizeof *n);
    n->kind = k;
    n->line = line;
    n->col = col;
    n->span = span;
    if (k == N_FUNC || k == N_LAMBDA) n->as.func.env_escapes = true; /* until the resolver proves otherwise */
    return n;
}

void nodelist_push(Arena *a, NodeList *l, Node *n) {
    if (l->count == l->cap) {
        int ncap = l->cap ? l->cap * 2 : 4;
        Node **items = arena_alloc(a, size_mul((size_t)ncap, sizeof(Node *)));
        if (l->count) memcpy(items, l->items, (size_t)l->count * sizeof(Node *));
        l->items = items; /* old storage stays in the arena until arena_free */
        l->cap = ncap;
    }
    l->items[l->count++] = n;
}

/* ---- Names ---- */

static const char *const kind_names[N_KIND_COUNT] = {
    [N_INT] = "Int", [N_FLOAT] = "Float", [N_STRING] = "String",
    [N_TEMPLATE] = "Template", [N_BOOL] = "Bool", [N_VOID] = "Void",
    [N_NAME] = "Name", [N_MYSELF] = "Myself", [N_UNARY] = "Unary",
    [N_BINARY] = "Binary", [N_COMPARE] = "Compare", [N_AND] = "And",
    [N_OR] = "Or", [N_NOT] = "Not", [N_COALESCE] = "Coalesce",
    [N_TERNARY] = "Ternary", [N_RANGE] = "Range", [N_CALL] = "Call",
    [N_INDEX] = "Index", [N_SLICE] = "Slice", [N_ATTR] = "Attr",
    [N_OPT_ATTR] = "OptAttr", [N_OPT_INDEX] = "OptIndex", [N_LIST] = "List",
    [N_TUPLE] = "Tuple", [N_DICT] = "Dict", [N_SET] = "Set",
    [N_LISTCOMP] = "ListComp", [N_DICTCOMP] = "DictComp",
    [N_SETCOMP] = "SetComp", [N_GENEXP] = "GenExp", [N_LAMBDA] = "Lambda", [N_WALRUS] = "Walrus",
    [N_STARRED] = "Starred", [N_DOUBLESTARRED] = "DoubleStarred",
    [N_KWARG] = "Kwarg", [N_DICT_PATTERN_TARGET] = "DictPatternTarget",
    [N_COMP_FOR] = "CompFor", [N_PARAM] = "Param", [N_CATCH] = "Catch",
    [N_PROGRAM] = "Program", [N_BLOCK] = "Block", [N_EXPR_STMT] = "ExprStmt",
    [N_DECL] = "Decl", [N_ASSIGN] = "Assign", [N_AUG_ASSIGN] = "AugAssign",
    [N_IF] = "If", [N_WHILE] = "While", [N_FOR] = "For", [N_REPEAT] = "Repeat",
    [N_SCRATCH] = "Scratch", [N_LEAP] = "Leap", [N_NAP] = "Nap",
    [N_RETURN] = "Return", [N_FUNC] = "Func", [N_TRY] = "Try",
    [N_HISS] = "Hiss", [N_INSIST] = "Insist", [N_PRIDE] = "Pride",
    [N_OUTER] = "Outer", [N_SHOO] = "Shoo", [N_DEFER] = "Defer", [N_DROP] = "Drop", [N_DROP_FROM] = "Drop from", [N_CLAN] = "Clan", [N_BREED] = "Breed", [N_VARIANT] = "Variant", [N_ELDER] = "Elder",
    [N_MATCH] = "Match", [N_CASE] = "Case", [N_PAT_VALUE] = "PatValue", [N_PAT_CAPTURE] = "PatCapture",
    [N_PAT_WILD] = "PatWild", [N_PAT_STAR] = "PatStar", [N_PAT_OR] = "PatOr", [N_PAT_SEQ] = "PatSeq",
    [N_PAT_RANGE] = "PatRange", [N_PAT_DICT] = "PatDict", [N_PAT_CLASS] = "PatClass", [N_PAT_AS] = "PatAs",
    [N_WITH] = "With", [N_DECORATED] = "Decorated", [N_ADOPT] = "Adopt", [N_IMPORT_NAME] = "ImportName", [N_WAIT_FOR] = "WaitFor",
};

const char *ast_kind_name(NodeKind k) {
    if ((int)k < 0 || k >= N_KIND_COUNT || !kind_names[k]) return "?";
    return kind_names[k];
}

const char *ast_op_text(int op) {
    switch (op) {
    case OP_FORMAT: return "f";
    case OP_FORMAT_DEBUG: return "f=";
    case OP_NOT_IN: return "not in";
    case OP_IS_NOT: return "is not";
    case OP_OPTIONAL: return "?";
    case TOK_IN: return "in";
    case TOK_IS: return "is";
    case TOK_PLUS: return "+";
    case TOK_MINUS: return "-";
    case TOK_STAR: return "*";
    case TOK_SLASH: return "/";
    case TOK_SLASH_SLASH: return "//";
    case TOK_PERCENT: return "%";
    case TOK_STAR_STAR: return "**";
    case TOK_TILDE: return "~";
    case TOK_AMP: return "&";
    case TOK_PIPE: return "|";
    case TOK_CARET: return "^";
    case TOK_LESS_LESS: return "<<";
    case TOK_GREATER_GREATER: return ">>";
    case TOK_PIPE_GREATER: return "|>";
    case TOK_COLON_EQUAL: return ":=";
    case TOK_EQUAL: return "=";
    case TOK_EQUAL_EQUAL: return "==";
    case TOK_BANG_EQUAL: return "!=";
    case TOK_LESS: return "<";
    case TOK_GREATER: return ">";
    case TOK_LESS_EQUAL: return "<=";
    case TOK_GREATER_EQUAL: return ">=";
    case TOK_PLUS_EQUAL: return "+=";
    case TOK_MINUS_EQUAL: return "-=";
    case TOK_STAR_EQUAL: return "*=";
    case TOK_SLASH_EQUAL: return "/=";
    case TOK_SLASH_SLASH_EQUAL: return "//=";
    case TOK_PERCENT_EQUAL: return "%=";
    case TOK_STAR_STAR_EQUAL: return "**=";
    case TOK_AMP_EQUAL: return "&=";
    case TOK_PIPE_EQUAL: return "|=";
    case TOK_CARET_EQUAL: return "^=";
    case TOK_LESS_LESS_EQUAL: return "<<=";
    case TOK_GREATER_GREATER_EQUAL: return ">>=";
    case TOK_QUESTION_QUESTION_EQUAL: return "?" "?=";
    case TOK_QUESTION_QUESTION: return "??";
    default: return "?";
    }
}

/* ---- Dumper ---- */

static void dump(const Node *n, FILE *out, int depth);

static void indent(FILE *out, int depth) {
    for (int i = 0; i < depth; i++) fputs("  ", out);
}

static void put_label_field(FILE *out, const char *label) {
    if (label) fprintf(out, " label=%s", label);
}

static void put_string(FILE *out, const char *s, int len) {
    fputc('"', out);
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
        case '\n': fputs("\\n", out); break;
        case '\t': fputs("\\t", out); break;
        case '\r': fputs("\\r", out); break;
        case '\\': fputs("\\\\", out); break;
        case '"': fputs("\\\"", out); break;
        default:
            if (c < 0x20 || c == 0x7f) fprintf(out, "\\x%02X", c);
            else fputc(c, out);
        }
    }
    fputc('"', out);
}

static void dump_doc(const char *doc, FILE *out, int depth) {
    if (!doc) return;
    indent(out, depth);
    fputs("Doc ", out);
    put_string(out, doc, (int)strlen(doc));
    fputc('\n', out);
}

static void dump_list(const NodeList *l, FILE *out, int depth) {
    for (int i = 0; i < l->count; i++) dump(l->items[i], out, depth);
}

static void dump_label_list(const char *label, const NodeList *l, FILE *out,
                            int depth) {
    if (l->count == 0) return;
    indent(out, depth);
    fprintf(out, "%s:\n", label);
    dump_list(l, out, depth + 1);
}

static void dump_label(const char *label, const Node *c, FILE *out, int depth) {
    if (!c) return;
    indent(out, depth);
    fprintf(out, "%s:\n", label);
    dump(c, out, depth + 1);
}

static void dump(const Node *n, FILE *out, int depth) {
    if (!n) return;
    indent(out, depth);
    fputs(n->kind == N_ADOPT && n->as.adopt.is_from ? "From" : ast_kind_name(n->kind), out);
    int d = depth + 1;
    switch (n->kind) {
    case N_INT: fprintf(out, " %lld\n", (long long)n->as.ival); break;
    case N_FLOAT: fprintf(out, " %.17g\n", n->as.fval); break;
    case N_BOOL: fprintf(out, " %s\n", n->as.bval ? "awake" : "asleep"); break;
    case N_STRING:
        fputc(' ', out);
        put_string(out, n->as.str.s, n->as.str.len);
        fputc('\n', out);
        break;
    case N_NAME: fprintf(out, " %s\n", n->as.name.name); break;
    case N_ATTR:
    case N_OPT_ATTR:
        fprintf(out, " %s\n", n->as.attr.attr);
        dump(n->as.attr.obj, out, d);
        break;
    case N_ELDER: fprintf(out, " %s\n", n->as.name.name); break;
    case N_VOID:
    case N_MYSELF:
    case N_NAP: fputc('\n', out); break;

    case N_TEMPLATE:
        fputc('\n', out);
        dump_list(&n->as.tmpl.parts, out, d);
        break;
    case N_UNARY:
    case N_BINARY:
    case N_AUG_ASSIGN:
        fprintf(out, " %s\n", ast_op_text(n->as.bin.op));
        dump(n->as.bin.a, out, d);
        dump(n->as.bin.b, out, d);
        break;
    case N_AND:
    case N_OR:
    case N_NOT:
    case N_COALESCE:
    case N_WALRUS:
    case N_STARRED:
    case N_DOUBLESTARRED:
        fputc('\n', out);
        dump(n->as.bin.a, out, d);
        dump(n->as.bin.b, out, d);
        break;
    case N_COMPARE:
        for (int i = 0; i + 1 < n->as.cmp.operands.count; i++)
            fprintf(out, " %s", ast_op_text(n->as.cmp.ops[i]));
        fputc('\n', out);
        dump_list(&n->as.cmp.operands, out, d);
        break;
    case N_TERNARY:
        fputc('\n', out);
        dump(n->as.cond.cond, out, d);
        dump(n->as.cond.then, out, d);
        dump(n->as.cond.els, out, d);
        break;
    case N_IF:
        fputs(n->as.cond.negate ? " unless\n" : "\n", out);
        dump(n->as.cond.cond, out, d);
        dump(n->as.cond.then, out, d);
        dump(n->as.cond.els, out, d);
        break;
    case N_RANGE:
        fputs(n->as.range.exclusive ? " exclusive\n" : "\n", out);
        dump_label("start", n->as.range.start, out, d);
        dump_label("end", n->as.range.end, out, d);
        dump_label("step", n->as.range.step, out, d);
        break;
    case N_CALL:
        fputc('\n', out);
        dump(n->as.call.callee, out, d);
        dump_label_list("args", &n->as.call.args, out, d);
        break;
    case N_INDEX:
    case N_OPT_INDEX:
        fputc('\n', out);
        dump(n->as.index.obj, out, d);
        dump(n->as.index.index, out, d);
        break;
    case N_SLICE:
        fputc('\n', out);
        dump(n->as.slice.obj, out, d);
        dump_label("lo", n->as.slice.lo, out, d);
        dump_label("hi", n->as.slice.hi, out, d);
        dump_label("step", n->as.slice.step, out, d);
        break;
    case N_LIST:
    case N_TUPLE:
    case N_DICT:
    case N_SET:
    case N_DICT_PATTERN_TARGET:
        fputc('\n', out);
        dump_list(&n->as.list.items, out, d);
        break;
    case N_LISTCOMP:
    case N_DICTCOMP:
    case N_SETCOMP:
    case N_GENEXP:
        fputc('\n', out);
        dump(n->as.comp.elt, out, d);
        dump(n->as.comp.val, out, d);
        dump_label_list("fors", &n->as.comp.fors, out, d);
        break;
    case N_COMP_FOR:
        fputc('\n', out);
        dump_label_list("targets", &n->as.compfor.targets, out, d);
        dump(n->as.compfor.iter, out, d);
        dump_label_list("conds", &n->as.compfor.conds, out, d);
        break;
    case N_KWARG:
        fprintf(out, " %s\n", n->as.kwarg.name);
        dump(n->as.kwarg.value, out, d);
        break;
    case N_LAMBDA:
    case N_FUNC:
        if (n->as.func.name) fprintf(out, " %s", n->as.func.name);
        if (n->as.func.is_zoom) fputs(" zoom", out);
        if (n->as.func.is_method) fputs(" method", out);
        if (n->as.func.is_static) fputs(" static", out);
        if (n->as.func.is_property) fputs(" property", out);
        if (n->as.func.is_setter) fputs(" setter", out);
        fputc('\n', out);
        dump_doc(n->as.func.doc, out, d);
        dump_label_list("params", &n->as.func.params, out, d);
        dump_label("returns", n->as.func.ret_type, out, d);
        dump(n->as.func.body, out, d);
        break;
    case N_PARAM:
        if (n->as.param.kind == 3) fputs(" *", out);
        else {
            fprintf(out, " %s", n->as.param.name ? n->as.param.name : "");
            if (n->as.param.kind == 1) fputs(" *", out);
            else if (n->as.param.kind == 2) fputs(" **", out);
        }
        fputc('\n', out);
        dump_label("type", n->as.param.type, out, d);
        dump_label("default", n->as.param.def, out, d);
        break;
    case N_CATCH:
        if (n->as.catch_.name) fprintf(out, " %s", n->as.catch_.name);
        fputc('\n', out);
        dump(n->as.catch_.type, out, d);
        dump(n->as.catch_.body, out, d);
        break;
    case N_TRY:
        fputc('\n', out);
        dump(n->as.try_.body, out, d);
        dump_label_list("catches", &n->as.try_.catches, out, d);
        dump(n->as.try_.always, out, d);
        break;
    case N_PROGRAM:
    case N_BLOCK:
        fputc('\n', out);
        if (n->kind == N_PROGRAM) dump_doc(n->as.block.doc, out, d);
        dump_list(&n->as.block.stmts, out, d);
        break;
    case N_EXPR_STMT:
    case N_RETURN:
    case N_HISS:
    case N_DEFER:
    case N_DROP:
    case N_DROP_FROM:
    case N_WAIT_FOR:
        fputc('\n', out);
        dump(n->as.ret.value, out, d);
        break;
    case N_INSIST:
        fputc('\n', out);
        dump(n->as.insist.cond, out, d);
        dump(n->as.insist.msg, out, d);
        break;
    case N_DECL:
        fputs(n->as.decl.fixed ? " fixed\n" : "\n", out);
        dump_label_list("targets", &n->as.decl.targets, out, d);
        dump_label("type", n->as.decl.type, out, d);
        dump_label("value", n->as.decl.value, out, d);
        break;
    case N_ASSIGN:
        fputc('\n', out);
        dump_label_list("targets", &n->as.assign.targets, out, d);
        dump(n->as.assign.value, out, d);
        break;
    case N_WHILE:
        if (n->as.loop.until) fputs(" until", out);
        put_label_field(out, n->as.loop.label);
        fputc('\n', out);
        dump(n->as.loop.cond, out, d);
        dump(n->as.loop.body, out, d);
        break;
    case N_REPEAT:
        put_label_field(out, n->as.loop.label);
        fputc('\n', out);
        dump(n->as.loop.cond, out, d);
        dump(n->as.loop.body, out, d);
        break;
    case N_FOR:
        put_label_field(out, n->as.forl.label);
        fputc('\n', out);
        dump_label_list("targets", &n->as.forl.targets, out, d);
        dump(n->as.forl.iter, out, d);
        dump(n->as.forl.body, out, d);
        break;
    case N_SCRATCH:
    case N_LEAP:
        put_label_field(out, n->as.jump.label);
        fputc('\n', out);
        break;
    case N_PRIDE:
    case N_OUTER:
    case N_SHOO:
        fputc('\n', out);
        dump_list(&n->as.names.names, out, d);
        break;
    case N_WITH:
        fputc('\n', out);
        for (int i = 0; i + 1 < n->as.with.items.count; i += 2) {
            indent(out, d);
            fputs("item:\n", out);
            dump(n->as.with.items.items[i], out, d + 1);
            dump_label("as", n->as.with.items.items[i + 1], out, d + 1);
        }
        dump(n->as.with.body, out, d);
        break;
    case N_DECORATED:
        fputc('\n', out);
        dump_label_list("decorators", &n->as.deco.decorators, out, d);
        dump(n->as.deco.target, out, d);
        break;
    case N_CLAN:
        fprintf(out, " %s\n", n->as.clan.name);
        dump_doc(n->as.clan.doc, out, d);
        dump_label("parent", n->as.clan.parent, out, d);
        dump_label_list("members", &n->as.clan.members, out, d);
        break;
    case N_BREED:
        fprintf(out, " %s\n", n->as.breed.name);
        dump_list(&n->as.breed.variants, out, d);
        break;
    case N_VARIANT:
        fprintf(out, " %s", n->as.variant.name);
        for (int i = 0; i < n->as.variant.nfields; i++) fprintf(out, " %s", n->as.variant.fields[i]);
        fputc('\n', out);
        dump(n->as.variant.value, out, d);
        break;
    case N_MATCH:
        fputs(n->as.match.is_expr ? " expr\n" : "\n", out);
        dump(n->as.match.subject, out, d);
        dump_label_list("cases", &n->as.match.cases, out, d);
        break;
    case N_CASE:
        fputs(n->as.case_.arrow ? " =>\n" : "\n", out);
        dump(n->as.case_.pattern, out, d);
        dump_label("guard", n->as.case_.guard, out, d);
        dump(n->as.case_.body, out, d);
        break;
    case N_PAT_VALUE:
    case N_PAT_RANGE:
        fputc('\n', out);
        dump(n->as.ret.value, out, d);
        break;
    case N_PAT_CAPTURE: fprintf(out, " %s\n", n->as.name.name); break;
    case N_PAT_STAR: fprintf(out, " %s\n", n->as.name.name ? n->as.name.name : "_"); break;
    case N_PAT_WILD: fputc('\n', out); break;
    case N_PAT_OR:
    case N_PAT_SEQ:
    case N_PAT_DICT:
        fputc('\n', out);
        dump_list(&n->as.list.items, out, d);
        break;
    case N_PAT_CLASS:
        fputc('\n', out);
        dump(n->as.patcls.cls, out, d);
        dump_label_list("args", &n->as.patcls.args, out, d);
        dump_label_list("kw", &n->as.patcls.kwargs, out, d);
        break;
    case N_PAT_AS:
        fprintf(out, " %s\n", n->as.pas.name);
        dump(n->as.pas.pattern, out, d);
        break;
    case N_ADOPT:
        if (n->as.adopt.is_from) {
            fprintf(out, " %s%s\n", n->as.adopt.module, n->as.adopt.star ? " *" : "");
            dump_list(&n->as.adopt.names, out, d);
        } else if (n->as.adopt.alias) {
            fprintf(out, " %s as %s\n", n->as.adopt.module, n->as.adopt.alias);
        } else {
            fprintf(out, " %s\n", n->as.adopt.module);
        }
        break;
    case N_IMPORT_NAME:
        if (n->as.adopt.alias) fprintf(out, " %s as %s\n", n->as.adopt.module, n->as.adopt.alias);
        else fprintf(out, " %s\n", n->as.adopt.module);
        break;
    case N_KIND_COUNT: fputc('\n', out); break;
    }
}

void ast_dump(const Node *n, FILE *out) { dump(n, out, 0); }
