#include "unit.h"
#include "ast.h"
#include "diag.h"
#include "lexer.h"
#include "parser.h"

#include <stdlib.h>

static Node *parse_ex(Arena *a, const char *src, bool module_doc) {
    TokenList toks;
    Diag err;
    memset(&err, 0, sizeof err);
    if (!lex_source(src, strlen(src), "t.nya", &toks, &err)) return NULL;
    Node *prog = parse_program_ex(&toks, src, strlen(src), "t.nya", a, &err, module_doc);
    tokens_free(&toks); /* the tree does not point into the tokens (interp.c frees them the same way) */
    return prog;
}

static void check_clean(const char *in, const char *want) {
    Arena *a = arena_new();
    CHECK_STR(doc_clean(a, in, strlen(in)), want);
    arena_free(a);
}

static void test_clean(void) {
    check_clean("  Hi.\n    more\n      deeper\n  ", "Hi.\nmore\n  deeper");
    check_clean("\n\n  x\n\n", "x");
    check_clean("", "");
    check_clean("   \n  \n", "");
    check_clean("one\n\n  two", "one\n\ntwo");
}

static void test_func(void) {
    Arena *a = arena_new();
    Node *p = parse_ex(a, "think f():\n    \"\"\"Greets {name}.\"\"\"\n    bring_back 1\n", true);
    CHECK(p != NULL);
    if (p) {
        CHECK_INT(p->as.block.stmts.count, 1);
        CHECK(p->as.block.doc == NULL);
        Node *f = p->as.block.stmts.items[0];
        CHECK_STR(f->as.func.doc, "Greets {name}.");
        CHECK_INT(f->as.func.body->as.block.stmts.count, 1);
    }
    arena_free(a);

    a = arena_new();
    p = parse_ex(a, "think g(): bring_back \"x\"\nthink h():\n    purr(1)\n    \"late\"\n"
                    "think e():\n    \"only\"\n", true);
    CHECK(p != NULL);
    if (p) {
        CHECK(p->as.block.stmts.items[0]->as.func.doc == NULL);
        CHECK(p->as.block.stmts.items[1]->as.func.doc == NULL);
        CHECK_INT(p->as.block.stmts.items[1]->as.func.body->as.block.stmts.count, 2);
        Node *e = p->as.block.stmts.items[2];
        CHECK_STR(e->as.func.doc, "only");
        CHECK_INT(e->as.func.body->as.block.stmts.count, 0);
    }
    arena_free(a);
}

static void test_clan(void) {
    Arena *a = arena_new();
    Node *p = parse_ex(a, "clan C:\n    \"note\"\n    cat x = 1\n", true);
    CHECK(p != NULL);
    if (p) {
        Node *c = p->as.block.stmts.items[0];
        CHECK_STR(c->as.clan.doc, "note");
        CHECK_INT(c->as.clan.members.count, 1);
    }
    arena_free(a);
}

static void test_module(void) {
    Arena *a = arena_new();
    Node *p = parse_ex(a, "\"top\"\npurr(1)\n", true);
    CHECK(p != NULL);
    if (p) {
        CHECK_STR(p->as.block.doc, "top");
        CHECK_INT(p->as.block.stmts.count, 1);
    }
    arena_free(a);
    a = arena_new();
    p = parse_ex(a, "\"top\"\npurr(1)\n", false);
    CHECK(p != NULL);
    if (p) {
        CHECK(p->as.block.doc == NULL);
        CHECK_INT(p->as.block.stmts.count, 2);
    }
    arena_free(a);
}

static void test_text(void) {
    Arena *a = arena_new();
    Node *p = parse_ex(a, "think f():\n    r\"\"\"a\nb\"\"\"\n    nap\n"
                          "think g():\n    \"\"\"tab\tx\"\"\"\n    nap\n", true);
    CHECK(p != NULL);
    if (p) {
        CHECK_STR(p->as.block.stmts.items[0]->as.func.doc, "a\nb");
        CHECK_STR(p->as.block.stmts.items[1]->as.func.doc, "tab\tx");
    }
    arena_free(a);
}

static void run_tests(void) {
    test_clean();
    test_func();
    test_clan();
    test_module();
    test_text();
}

UNIT_MAIN()
