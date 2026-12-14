#include "unit.h"

#include "errors.h"
#include "gc.h"
#include "modules.h"
#include "object.h"
#include "table.h"

static long live(Interp *I) { return (long)(I->total_allocs - I->total_frees); }

static void test_basic(void) {
    Interp I;
    interp_init(&I);
    I.gc_stress = true;
    long base = live(&I);
    size_t base_bytes = I.bytes;

    ObjList *l = list_new(&I, 0);
    ROOT(&I, V_OBJ(l));
    for (int i = 0; i < 1000; i++) {
        char buf[16];
        int n = snprintf(buf, sizeof buf, "s%d", i);
        ObjStr *s = str_new(&I, buf, (size_t)n);
        list_push(&I, l, V_OBJ(s));
    }
    gc_collect(&I);
    CHECK_INT(live(&I), base + 1001);
    CHECK_INT(l->count, 1000);
    CHECK_STR(AS_STR(l->items[999])->chars, "s999");
    UNROOT(&I, 1);
    gc_collect(&I);
    CHECK_INT(live(&I), base);
    CHECK(I.bytes == base_bytes);
    CHECK(I.collections > 1000);

    interp_free(&I);
    CHECK_INT(live(&I), 0);
    CHECK(I.bytes == 0);
}

static void test_containers_survive(void) {
    Interp I;
    interp_init(&I);
    I.gc_stress = true;

    /* dict reachable through a global; keys, values, nested tuple */
    ObjDict *d = dict_new(&I);
    ROOT(&I, V_OBJ(d));
    for (int i = 0; i < 200; i++) {
        char buf[16];
        int n = snprintf(buf, sizeof buf, "k%d", i);
        ObjStr *k = str_new(&I, buf, (size_t)n);
        ROOT(&I, V_OBJ(k));
        ObjTuple *t = tuple_new(&I, 2);
        t->items[0] = V_INT(i);
        t->items[1] = V_OBJ(k);
        ROOT(&I, V_OBJ(t));
        CHECK(table_set(&I, &d->t, V_OBJ(k), V_OBJ(t)));
        UNROOT(&I, 2);
    }
    ObjStr *name = str_intern(&I, "globalname", 10);
    ROOT(&I, V_OBJ(name));
    CHECK(table_set(&I, &interp_main_module(&I)->globals, V_OBJ(name), V_OBJ(d)));
    UNROOT(&I, 2); /* d now only reachable via globals */
    gc_collect(&I);
    ObjStr *probe = str_new(&I, "k150", 4);
    Value out;
    bool found = false;
    ROOT(&I, V_OBJ(probe));
    CHECK(table_get(&I, &d->t, V_OBJ(probe), &out, &found));
    UNROOT(&I, 1);
    CHECK(found && IS_TUPLE(out) && AS_TUPLE(out)->items[0].as.i == 150);
    CHECK(AS_STR(AS_TUPLE(out)->items[1])->chars[1] == '1');

    /* interned strings are strong and unique */
    ObjStr *a = str_intern(&I, "meow", 4);
    gc_collect(&I);
    ObjStr *b = str_intern(&I, "meow", 4);
    CHECK(a == b);

    /* error value is a root */
    CHECK(!nya_raise(&I, ERR_TYPE, "bad %d", 42));
    gc_collect(&I);
    CHECK(I.has_error && I.error_kind == ERR_TYPE);
    CHECK_STR(AS_STR(I.error)->chars, "bad 42");

    /* env chain is a root */
    ObjEnv *e1 = env_new(&I, NULL, 3);
    I.env = e1;
    ObjEnv *e2 = env_new(&I, e1, 2);
    I.env = e2;
    CHECK(IS_UNDEF(e2->slots[1]));
    ObjStr *s = str_new(&I, "slot", 4);
    e1->slots[2] = V_OBJ(s);
    gc_collect(&I);
    CHECK_STR(AS_STR(e1->slots[2])->chars, "slot");

    /* clan + instance */
    ObjStr *cn = str_new(&I, "Cat", 3);
    ROOT(&I, V_OBJ(cn));
    ObjClan *c = clan_new(&I, cn, NULL);
    ROOT(&I, V_OBJ(c));
    ObjInstance *in = instance_new(&I, c);
    ROOT(&I, V_OBJ(in));
    CHECK(c->builtin_type == -1);
    gc_collect(&I);
    CHECK(in->clan == c && c->name == cn);
    UNROOT(&I, 3);

    interp_free(&I);
    CHECK_INT(live(&I), 0);
    CHECK(I.bytes == 0);
}

static void test_deep_chain(void) {
    Interp I;
    interp_init(&I);
    I.gc_stress = false; /* stress would make this quadratic */
    ObjList *head = list_new(&I, 0);
    ROOT(&I, V_OBJ(head));
    int slot = I.nroots - 1;
    for (int i = 0; i < 200000; i++) {
        ObjList *n = list_new(&I, 0);
        ROOT(&I, V_OBJ(n));
        list_push(&I, n, I.roots[slot]);
        I.roots[slot] = V_OBJ(n);
        UNROOT(&I, 1);
    }
    gc_collect(&I);
    CHECK_INT(live(&I), 200001);
    I.roots[slot] = V_VOID;
    gc_collect(&I);
    CHECK_INT(live(&I), 0);
    UNROOT(&I, 1);
    interp_free(&I);
    CHECK_INT(live(&I), 0);
}

static void test_threshold(void) {
    Interp I;
    interp_init(&I);
    for (int i = 0; i < 100000; i++) str_new(&I, "garbage garbage garbage", 23);
    CHECK(I.collections > 0);
    CHECK(live(&I) < 100000);
    interp_free(&I);
    CHECK_INT(live(&I), 0);
}

/* Small-object pool under --gc-stress (gc.c): a dead string's block is parked poisoned, the next
 * same-class allocation gets that same block back, and a write into the parked block is detected. */
static void test_small_pool_stress(void) {
#ifdef NYA_SMALL_POOL_ON /* the ASan and NYA_NO_SMALL_POOL builds compile the pool out */
    Interp I;
    interp_init(&I);
    I.gc_stress = true;
    size_t c = (sizeof(ObjStr) + 2 + 15) >> 4; /* class of a one-char string */
    ObjStr *a = str_new(&I, "x", 1);
    void *ab = a;
    gc_collect(&I); /* a is unrooted: freed, parked */
    CHECK(I.small_free[c] == ab);
    CHECK(I.small_free_n[c] >= 1);
    CHECK(gc_small_poison_intact(ab, c));
    ObjStr *b = str_new(&I, "y", 1);
    CHECK((void *)b == ab); /* popped from the pool */
    CHECK_STR(b->chars, "y");
    CHECK_INT(b->len, 1);
    gc_collect(&I); /* parked again */
    CHECK(I.small_free[c] == ab);
    ((unsigned char *)ab)[sizeof(void *) + 3] = 0x41; /* a use-after-free write */
    CHECK(!gc_small_poison_intact(ab, c));
    ((unsigned char *)ab)[sizeof(void *) + 3] = 0xDD;
    CHECK(gc_small_poison_intact(ab, c));
    interp_free(&I);
#endif
}

static void run_tests(void) {
    test_basic();
    test_containers_survive();
    test_deep_chain();
    test_threshold();
    test_small_pool_stress();
}

UNIT_MAIN()
