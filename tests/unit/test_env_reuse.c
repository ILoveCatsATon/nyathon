/* Recycled call envs (Speed 1): the resolver's func.env_escapes flag, and the
 * env_acquire/env_release free list with its GC handling. */
#include "unit.h"
#include "ast.h"
#include "gc.h"
#include "lexer.h"
#include "object.h"
#include "parser.h"
#include "resolver.h"

#include <stdlib.h>

static Arena *arena;

/* Lex, parse and resolve src; returns the program (NULL on failure). */
static Node *resolved(const char *src) {
    Diag err;
    TokenList toks;
    if (!lex_source(src, strlen(src), "t.nya", &toks, &err)) return NULL;
    Node *p = parse_program(&toks, src, strlen(src), "t.nya", arena, &err);
    tokens_free(&toks);
    if (!p) return NULL;
    return resolve_program(p, "t.nya", &err, arena) ? p : NULL;
}

/* env_escapes of the program's first statement (a think, or the think a decorator wraps); -1 on failure. */
static int escapes_of(const char *src) {
    Node *p = resolved(src);
    if (!p || p->as.block.stmts.count == 0) return -1;
    Node *f = p->as.block.stmts.items[0];
    if (f->kind != N_FUNC) return -1;
    return f->as.func.env_escapes ? 1 : 0;
}

static void test_flag(void) {
    /* false: only locals and arithmetic; calls to other functions; a method; a breed-free match */
    CHECK_INT(escapes_of("think f(a, b):\n    cat s = a + b\n    s *= 2\n    bring_back s - a\n"), 0);
    CHECK_INT(escapes_of("think f(n):\n    bring_back g(n) + h(n - 1)\n"
                         "think g(n) => n\nthink h(n) => n\n"), 0);
    CHECK_INT(escapes_of("think f(n):\n    investigate:\n        bring_back 1 // n\n"
                         "    catch ZeroDivisionError as e:\n        bring_back 0\n"), 0);
    CHECK_INT(escapes_of("think f() => 1\n"), 0);
    /* true: each construct that can keep the env past the call */
    CHECK_INT(escapes_of("think f():\n    think g() => 1\n    bring_back g()\n"), 1);
    CHECK_INT(escapes_of("think f(x):\n    bring_back kitten(y): x + y\n"), 1);
    CHECK_INT(escapes_of("think f(xs):\n    bring_back [x for x in xs]\n"), 1);
    CHECK_INT(escapes_of("think f(xs):\n    bring_back list(x for x in xs)\n"), 1);
    CHECK_INT(escapes_of("think f():\n    defer purr(1)\n    bring_back 2\n"), 1);
    CHECK_INT(escapes_of("think f():\n    drop 1\n"), 1);
    CHECK_INT(escapes_of("zoom think f():\n    bring_back 1\n"), 1);
    CHECK_INT(escapes_of("think f():\n    clan C:\n        cat v = 1\n    bring_back C\n"), 1);
    CHECK_INT(escapes_of("think f(a = kitten(): 1):\n    bring_back a()\n"), 1); /* default runs in the call env */
    /* outer: the nested think that writes it is flagged, and so is its enclosing think */
    Node *p = resolved("think f():\n    cat n = 0\n    think g():\n        outer n\n        n += 1\n"
                       "    g()\n    bring_back n\n");
    CHECK(p != NULL);
    if (p) {
        Node *f = p->as.block.stmts.items[0];
        Node *g = f->as.func.body->as.block.stmts.items[1];
        CHECK(f->as.func.env_escapes);
        CHECK(g->kind == N_FUNC && g->as.func.env_escapes);
    }
    /* a nested think does not flag itself: only the enclosing one */
    p = resolved("think f():\n    think g(a):\n        bring_back a * 2\n    bring_back g(1)\n");
    CHECK(p != NULL);
    if (p) {
        Node *f = p->as.block.stmts.items[0];
        Node *g = f->as.func.body->as.block.stmts.items[0];
        CHECK(f->as.func.env_escapes);
        CHECK(g->kind == N_FUNC && !g->as.func.env_escapes);
    }
    /* a method's own flag; the clan statement's enclosing scope is the module */
    p = resolved("clan C:\n    think m(a):\n        bring_back a + 1\n    think k():\n        bring_back kitten(): 1\n");
    CHECK(p != NULL);
    if (p) {
        Node *c = p->as.block.stmts.items[0];
        CHECK(!c->as.clan.members.items[0]->as.func.env_escapes);
        CHECK(c->as.clan.members.items[1]->as.func.env_escapes);
    }
    /* a node that was never resolved keeps the safe default */
    Node *raw = ast_new(arena, N_FUNC, 1, 1, 1);
    CHECK(raw->as.func.env_escapes);
    raw = ast_new(arena, N_LAMBDA, 1, 1, 1);
    CHECK(raw->as.func.env_escapes);
    arena_free(arena);
    arena = arena_new();
}

static long live(Interp *I) { return (long)(I->total_allocs - I->total_frees); }

static void test_pool(void) {
    Interp I;
    interp_init(&I);
    I.gc_stress = true;
    static Node fake; /* stands for the N_FUNC: env_release requires fn set (in use) */

    ObjEnv *parent = env_new(&I, NULL, 1);
    ROOT(&I, V_OBJ(parent));
    ObjEnv *e = env_acquire(&I, parent, 3); /* empty list: a fresh env */
    CHECK(e->parent == parent && e->count == 3 && IS_UNDEF(e->slots[2]));
    e->fn = &fake;
    ROOT(&I, V_OBJ(e));
    ObjStr *s = str_new(&I, "kept?", 5);
    e->slots[1] = V_OBJ(s);
    long before = live(&I);
    env_release(&I, e);
    UNROOT(&I, 1); /* only the free list holds it now */
    CHECK_INT(I.env_pool_n[3], 1);
    CHECK(e->parent == NULL && e->fn == NULL && e->owner == NULL);
    for (int i = 0; i < 3; i++) CHECK(IS_UNDEF(e->slots[i]));
    gc_collect(&I); /* listed env survives (a root); the string it held does not */
    CHECK_INT(live(&I), before - 1);
    CHECK(e->obj.type == OBJ_ENV && !e->obj.marked);
    size_t allocs = I.total_allocs;
    ObjEnv *e2 = env_acquire(&I, NULL, 3); /* reused: no allocation, so no collection */
    CHECK(e2 == e);
    CHECK_INT(I.total_allocs, allocs);
    CHECK_INT(I.env_pool_n[3], 0);
    CHECK(e2->parent == NULL && e2->count == 3);
    ROOT(&I, V_OBJ(e2));
    e2->fn = &fake;

    /* bounds: at most ENV_POOL_PER_COUNT per slot count, none above ENV_POOL_MAX_SLOTS */
    ObjEnv *big = env_acquire(&I, NULL, ENV_POOL_MAX_SLOTS + 1);
    big->fn = &fake;
    env_release(&I, big);
    CHECK_INT(I.env_pool_n[3], 0);
    ObjList *keep = list_new(&I, 0);
    ROOT(&I, V_OBJ(keep));
    for (int i = 0; i < ENV_POOL_PER_COUNT + 5; i++) {
        ObjEnv *x = env_new(&I, NULL, 0);
        ROOT(&I, V_OBJ(x));
        x->fn = &fake;
        list_push(&I, keep, V_VOID); /* allocations between releases collect (stress) */
        UNROOT(&I, 1);
        env_release(&I, x);
    }
    CHECK_INT(I.env_pool_n[0], ENV_POOL_PER_COUNT);
    gc_collect(&I);
    CHECK_INT(I.env_pool_n[0], ENV_POOL_PER_COUNT);
    for (int i = 0; i < ENV_POOL_PER_COUNT; i++) CHECK(I.env_pool[0][i]->obj.type == OBJ_ENV);
    UNROOT(&I, 3);
    interp_free(&I); /* frees the listed envs with everything else */
    CHECK_INT(live(&I), 0);
    CHECK(I.bytes == 0);
    CHECK_INT(I.env_pool_n[0], 0);
}

static void run_tests(void) {
    arena = arena_new();
    test_flag();
    test_pool();
    arena_free(arena);
}

UNIT_MAIN()
