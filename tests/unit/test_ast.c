#include "unit.h"
#include "ast.h"

#include <stdint.h>
#include <stdlib.h>

static char *dump_str(const Node *n) {
    FILE *f = tmpfile();
    ast_dump(n, f);
    long len = ftell(f);
    rewind(f);
    char *s = malloc((size_t)len + 1);
    size_t got = fread(s, 1, (size_t)len, f);
    s[got] = 0;
    fclose(f);
    return s;
}

static Node *mk(Arena *a, NodeKind k) { return ast_new(a, k, 1, 1, 1); }

static Node *mk_int(Arena *a, int64_t v) {
    Node *n = mk(a, N_INT);
    n->as.ival = v;
    return n;
}

static Node *mk_name(Arena *a, const char *s) {
    Node *n = mk(a, N_NAME);
    n->as.name.name = arena_strdup(a, s, strlen(s));
    n->as.name.depth = -1;
    n->as.name.slot = -1;
    return n;
}

static void check_dump(const Node *n, const char *expected) {
    char *s = dump_str(n);
    CHECK_STR(s, expected);
    free(s);
}

static void test_arena(void) {
    Arena *a = arena_new();
    for (int i = 0; i < 1000000; i++) {
        unsigned char *p = arena_alloc(a, 16);
        CHECK(((uintptr_t)p & 7) == 0);
        if (i % 100000 == 0)
            for (int j = 0; j < 16; j++) CHECK(p[j] == 0);
        memset(p, 0xAB, 16);
    }
    /* oversized allocation gets its own chunk; later small ones still work */
    unsigned char *big = arena_alloc(a, 200000);
    CHECK(big[0] == 0 && big[199999] == 0);
    memset(big, 1, 200000);
    unsigned char *small = arena_alloc(a, 8);
    CHECK(small[0] == 0);
    char *s = arena_strdup(a, "meow!", 4);
    CHECK_STR(s, "meow");
    CHECK(arena_alloc(a, 0) != NULL);
    arena_free(a);
    arena_free(NULL);
}

static void run_tests(void) {
    test_arena();

    Arena *a = arena_new();

    Node *bin = mk(a, N_BINARY);
    bin->as.bin.op = TOK_PLUS;
    bin->as.bin.a = mk_int(a, 1);
    bin->as.bin.b = mk_int(a, 2);
    check_dump(bin, "Binary +\n  Int 1\n  Int 2\n");

    Node *opt = mk(a, N_UNARY);
    opt->as.bin.op = OP_OPTIONAL;
    opt->as.bin.a = mk_name(a, "str");
    check_dump(opt, "Unary ?\n  Name str\n");

    /* Decl with labelled groups; NULL type skipped */
    Node *decl = mk(a, N_DECL);
    decl->as.decl.fixed = true;
    nodelist_push(a, &decl->as.decl.targets, mk_name(a, "x"));
    decl->as.decl.value = mk_int(a, 3);
    check_dump(decl, "Decl fixed\n  targets:\n    Name x\n  value:\n    Int 3\n");

    /* Program with inline statements, call with args, string escapes */
    Node *prog = mk(a, N_PROGRAM);
    Node *call = mk(a, N_CALL);
    call->as.call.callee = mk_name(a, "purr");
    Node *str = mk(a, N_STRING);
    str->as.str.s = arena_strdup(a, "hi\n\"x\"", 6);
    str->as.str.len = 6;
    nodelist_push(a, &call->as.call.args, str);
    Node *es = mk(a, N_EXPR_STMT);
    es->as.ret.value = call;
    nodelist_push(a, &prog->as.block.stmts, es);
    check_dump(prog, "Program\n  ExprStmt\n    Call\n      Name purr\n"
                     "      args:\n        String \"hi\\n\\\"x\\\"\"\n");

    /* chained compare, unless-If, exclusive Range, aug-assign, float, bool */
    Node *cmp = mk(a, N_COMPARE);
    nodelist_push(a, &cmp->as.cmp.operands, mk_int(a, 1));
    nodelist_push(a, &cmp->as.cmp.operands, mk_name(a, "y"));
    nodelist_push(a, &cmp->as.cmp.operands, mk_int(a, 9));
    cmp->as.cmp.ops = arena_alloc(a, 2 * sizeof(int));
    cmp->as.cmp.ops[0] = TOK_LESS;
    cmp->as.cmp.ops[1] = OP_NOT_IN;
    check_dump(cmp, "Compare < not in\n  Int 1\n  Name y\n  Int 9\n");

    Node *iff = mk(a, N_IF);
    iff->as.cond.negate = true;
    Node *b = mk(a, N_BOOL);
    b->as.bval = true;
    iff->as.cond.cond = b;
    iff->as.cond.then = mk(a, N_BLOCK);
    check_dump(iff, "If unless\n  Bool awake\n  Block\n");

    Node *rng = mk(a, N_RANGE);
    rng->as.range.exclusive = true;
    rng->as.range.start = mk_int(a, 0);
    rng->as.range.end = mk_int(a, 5);
    check_dump(rng, "Range exclusive\n  start:\n    Int 0\n  end:\n    Int 5\n");

    Node *aug = mk(a, N_AUG_ASSIGN);
    aug->as.bin.op = TOK_STAR_STAR_EQUAL;
    aug->as.bin.a = mk_name(a, "n");
    Node *fl = mk(a, N_FLOAT);
    fl->as.fval = 0.5;
    aug->as.bin.b = fl;
    check_dump(aug, "AugAssign **=\n  Name n\n  Float 0.5\n");

    /* Func with params, labelled loop, nodelist growth */
    Node *fn = mk(a, N_FUNC);
    fn->as.func.name = "greet";
    Node *p = mk(a, N_PARAM);
    p->as.param.name = "who";
    p->as.param.def = mk_int(a, 1);
    nodelist_push(a, &fn->as.func.params, p);
    Node *p2 = mk(a, N_PARAM);
    p2->as.param.name = "rest";
    p2->as.param.kind = 1;
    nodelist_push(a, &fn->as.func.params, p2);
    fn->as.func.body = mk(a, N_BLOCK);
    check_dump(fn, "Func greet\n  params:\n    Param who\n      default:\n"
                   "        Int 1\n    Param rest *\n  Block\n");

    Node *wl = mk(a, N_WHILE);
    wl->as.loop.until = true;
    wl->as.loop.label = "outer";
    wl->as.loop.cond = mk_name(a, "done");
    wl->as.loop.body = mk(a, N_BLOCK);
    check_dump(wl, "While until label=outer\n  Name done\n  Block\n");

    Node *list = mk(a, N_LIST);
    for (int i = 0; i < 100; i++) nodelist_push(a, &list->as.list.items, mk_int(a, i));
    CHECK_INT(list->as.list.items.count, 100);
    CHECK_INT(list->as.list.items.items[99]->as.ival, 99);

    Node *zf = mk(a, N_FUNC);
    zf->as.func.name = "z";
    zf->as.func.is_zoom = true;
    zf->as.func.body = mk(a, N_BLOCK);
    check_dump(zf, "Func z zoom\n  Block\n");
    Node *wf = mk(a, N_WAIT_FOR);
    wf->as.ret.value = mk_name(a, "g");
    check_dump(wf, "WaitFor\n  Name g\n");

    CHECK_STR(ast_kind_name(N_EXPR_STMT), "ExprStmt");
    CHECK_STR(ast_kind_name(N_OPT_ATTR), "OptAttr");
    for (int k = 0; k < N_KIND_COUNT; k++) CHECK(strcmp(ast_kind_name((NodeKind)k), "?") != 0);

    arena_free(a);
}

UNIT_MAIN()
