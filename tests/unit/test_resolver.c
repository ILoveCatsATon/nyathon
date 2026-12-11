#include "unit.h"
#include "ast.h"
#include "lexer.h"
#include "parser.h"
#include "resolver.h"

#include <stdlib.h>

static Arena *arena;

/* Lex, parse and resolve src; returns the program (NULL on failure, *err set). */
static Node *resolved(const char *src, Diag *err) {
    TokenList toks;
    if (!lex_source(src, strlen(src), "t.nya", &toks, err)) return NULL;
    Node *p = parse_program(&toks, src, strlen(src), "t.nya", arena, err);
    tokens_free(&toks);
    if (!p) return NULL;
    return resolve_program(p, "t.nya", err, arena) ? p : NULL;
}

static Node *stmt(Node *p, int i) { return p->as.block.stmts.items[i]; }

static void test_slots_and_depth(void) {
    Diag err;
    Node *p = resolved("cat g = 1\n"
                       "think f(a, b: int):\n"
                       "    cat c = a\n"
                       "    think inner():\n"
                       "        bring_back a + c + g\n"
                       "    bring_back inner\n", &err);
    CHECK(p != NULL);
    if (!p) return;
    Node *decl = stmt(p, 0);
    CHECK_INT(decl->as.decl.targets.items[0]->as.name.depth, -1); /* module level: global */
    Node *f = stmt(p, 1);
    CHECK_INT(f->as.func.slot, -1);
    CHECK_INT(f->as.func.local_count, 4); /* a b c inner */
    CHECK_INT(f->as.func.params.items[0]->as.param.slot, 0);
    CHECK_INT(f->as.func.params.items[1]->as.param.slot, 1);
    CHECK(f->as.func.slot_types[0] == NULL);
    CHECK(f->as.func.slot_types[1] != NULL && f->as.func.slot_types[1]->kind == N_NAME);
    CHECK_STR(f->as.func.slot_types[1]->as.name.name, "int");
    Node *body = f->as.func.body;
    Node *cdecl = body->as.block.stmts.items[0];
    CHECK_INT(cdecl->as.decl.targets.items[0]->as.name.depth, 0);
    CHECK_INT(cdecl->as.decl.targets.items[0]->as.name.slot, 2);
    Node *inner = body->as.block.stmts.items[1];
    CHECK_INT(inner->as.func.slot, 3);
    CHECK_INT(inner->as.func.local_count, 0);
    CHECK(inner->as.func.slot_types == NULL);
    Node *ret = inner->as.func.body->as.block.stmts.items[0];
    Node *sum = ret->as.ret.value; /* (a + c) + g */
    Node *g = sum->as.bin.b, *ac = sum->as.bin.a;
    CHECK_INT(g->as.name.depth, -1);
    CHECK_INT(ac->as.bin.a->as.name.depth, 1); /* a: one function up, slot 0 */
    CHECK_INT(ac->as.bin.a->as.name.slot, 0);
    CHECK_INT(ac->as.bin.b->as.name.depth, 1); /* c: slot 2 */
    CHECK_INT(ac->as.bin.b->as.name.slot, 2);
    arena_free(arena);
    arena = arena_new();
}

static void test_comprehension_scope(void) {
    Diag err;
    Node *p = resolved("think h(xs):\n"
                       "    bring_back [x * k for x in xs for k in [1]]\n", &err);
    CHECK(p != NULL);
    if (!p) return;
    Node *h = stmt(p, 0);
    Node *comp = h->as.func.body->as.block.stmts.items[0]->as.ret.value;
    CHECK_INT(comp->kind, N_LISTCOMP);
    CHECK_INT(comp->as.comp.local_count, 2);
    Node *first = comp->as.comp.fors.items[0];
    CHECK_INT(first->as.compfor.iter->as.name.depth, 0); /* xs: resolved in h, not the comp */
    CHECK_INT(first->as.compfor.iter->as.name.slot, 0);
    CHECK_INT(first->as.compfor.targets.items[0]->as.name.slot, 0);
    Node *mul = comp->as.comp.elt;
    CHECK_INT(mul->as.bin.a->as.name.depth, 0);
    CHECK_INT(mul->as.bin.a->as.name.slot, 0);
    CHECK_INT(mul->as.bin.b->as.name.slot, 1);
    arena_free(arena);
    arena = arena_new();
}

static void test_outer_pride_top_thinks(void) {
    Diag err;
    Node *p = resolved("think a(): nap\n"
                       "cat z = 1\n"
                       "think make():\n"
                       "    cat n = 0\n"
                       "    think g():\n"
                       "        outer n\n"
                       "        pride z\n"
                       "        n = n + 1\n"
                       "        z = 2\n"
                       "think b(): nap\n", &err);
    CHECK(p != NULL);
    if (!p) return;
    CHECK_INT(p->as.block.top_think_count, 3);
    CHECK_STR(p->as.block.top_thinks[0].name, "a");
    CHECK_INT(p->as.block.top_thinks[0].line, 1);
    CHECK_STR(p->as.block.top_thinks[1].name, "make");
    CHECK_STR(p->as.block.top_thinks[2].name, "b");
    CHECK_INT(p->as.block.top_thinks[2].line, 10);
    Node *g = stmt(p, 2)->as.func.body->as.block.stmts.items[1];
    Node *body = g->as.func.body;
    CHECK_INT(g->as.func.local_count, 0);
    Node *asg = body->as.block.stmts.items[2];
    CHECK_INT(asg->as.assign.targets.items[0]->as.name.depth, 1);
    CHECK_INT(asg->as.assign.targets.items[0]->as.name.slot, 0);
    Node *asz = body->as.block.stmts.items[3];
    CHECK_INT(asz->as.assign.targets.items[0]->as.name.depth, -1);
    arena_free(arena);
    arena = arena_new();
}

static void test_errors(void) {
    Diag err;
    CHECK(resolved("cat x = 1\nx = 2\nfixed y = 1\ny = 2\n", &err) == NULL);
    CHECK_STR(err.kind, "TypeError");
    CHECK_INT(err.line, 4);
    CHECK(resolved("think f():\n    cat q = 1\n    qq = 2\n", &err) == NULL);
    CHECK_STR(err.message, "'qq' was never declared.");
    CHECK(strstr(err.hint, "Did you mean 'q'?") != NULL);
    CHECK(resolved("zzzzzzzz = 2\n", &err) == NULL);
    CHECK(strstr(err.hint, "Did you mean") == NULL);
    CHECK(strstr(err.hint, "cat zzzzzzzz = ...") != NULL);
    /* declared in a later statement: not a habit error */
    CHECK(resolved("think f(): bring_back print\ncat print = 1\n", &err) != NULL);
    CHECK(resolved("think f(): bring_back print\n", &err) == NULL);
    CHECK_STR(err.message, "Nyathon uses 'purr' instead of 'print'.");
    arena_free(arena);
    arena = arena_new();
}

static void test_zoom(void) {
    Diag err;
    CHECK(resolved("zoom think f(xs):\n    cat a = wait_for g()\n    cat b = [wait_for h(x) for x in xs]\n    bring_back a\n", &err) != NULL);
    CHECK(resolved("zoom think f(xs):\n    cat g = (x for x in wait_for h(xs))\n    bring_back g\n", &err) != NULL);
    CHECK(resolved("zoom think f(xs):\n    cat g = (wait_for h(x) for x in xs)\n", &err) == NULL);
    CHECK_STR(err.message, "'wait_for' only works inside a zoom think.");
    CHECK(resolved("think f():\n    bring_back wait_for g()\n", &err) == NULL);
    CHECK(resolved("zoom think f():\n    drop 1\n", &err) == NULL);
    CHECK_STR(err.message, "A zoom think can't use drop (async generators aren't supported).");
    arena_free(arena);
    arena = arena_new();
}

/* Long elif chains and long left-deep chains must not overflow the C stack. */
static void test_deep(void) {
    Diag err;
    enum { N = 9000 };
    size_t cap = (size_t)N * 40 + 64;
    char *src = malloc(cap), *w = src;
    w += sprintf(w, "cat x = 1\nif x == 0:\n    nap\n");
    for (int i = 1; i < N; i++) w += sprintf(w, "elif x == %d:\n    nap\n", i);
    w += sprintf(w, "else:\n    nap\n");
    CHECK(resolved(src, &err) != NULL);
    w = src;
    w += sprintf(w, "cat y = 1");
    for (int i = 0; i < 9990; i++) w += sprintf(w, " + 1");
    w += sprintf(w, "\n");
    CHECK(resolved(src, &err) != NULL);
    free(src);
    arena_free(arena);
    arena = arena_new();
}

static void run_tests(void) {
    arena = arena_new();
    test_slots_and_depth();
    test_comprehension_scope();
    test_outer_pride_top_thinks();
    test_errors();
    test_zoom();
    test_deep();
    arena_free(arena);
}

UNIT_MAIN()
