#include "unit.h"

#include "errors.h"
#include "gc.h"
#include "object.h"
#include "table.h"

static void test_ints(void) {
    Interp I;
    interp_init(&I);
    I.gc_stress = false;
    Table t;
    table_init(&t);
    for (int i = 0; i < 10000; i++) CHECK(table_set(&I, &t, V_INT(i), V_INT(i * 2)));
    CHECK_INT(t.live, 10000);
    bool all = true;
    for (int i = 0; i < 10000; i++) {
        Value v;
        bool f;
        if (!table_get(&I, &t, V_INT(i), &v, &f) || !f || v.as.i != i * 2) all = false;
    }
    CHECK(all);
    for (int i = 0; i < 10000; i += 2) {
        bool f;
        if (!table_delete(&I, &t, V_INT(i), &f) || !f) all = false;
    }
    CHECK(all);
    CHECK_INT(t.live, 5000);
    int expect = 1, seen = 0;
    bool ordered = true;
    for (int i = 0; i < t.count; i++) {
        if (t.entries[i].deleted) continue;
        if (t.entries[i].key.as.i != expect) ordered = false;
        expect += 2;
        seen++;
    }
    CHECK(ordered && seen == 5000);
    Value v;
    bool f;
    CHECK(table_get(&I, &t, V_INT(4), &v, &f) && !f);
    /* delete again reports not found; reinsertion goes to the end */
    CHECK(table_delete(&I, &t, V_INT(4), &f) && !f);
    CHECK(table_set(&I, &t, V_INT(4), V_INT(1)));
    CHECK(t.entries[t.count - 1].key.as.i == 4);
    /* churn: compaction keeps the table bounded */
    for (int r = 0; r < 100000; r++) {
        table_set(&I, &t, V_INT(100000 + r), V_VOID);
        table_delete(&I, &t, V_INT(100000 + r), &f);
    }
    CHECK_INT(t.live, 5001);
    CHECK(t.count < 20000);
    table_free(&I, &t);
    CHECK(I.bytes == 0);
    interp_free(&I);
}

static void test_keys(void) {
    Interp I;
    interp_init(&I);
    I.gc_stress = true;
    ObjDict *td = dict_new(&I);
    ROOT(&I, V_OBJ(td));
    Table *T = &td->t;

    Value v;
    bool f;

    CHECK(table_set(&I, T, V_INT(1), V_INT(10)));
    CHECK(table_get(&I, T, V_FLOAT(1.0), &v, &f) && f && v.as.i == 10);
    CHECK(table_set(&I, T, V_FLOAT(1.0), V_INT(11)));
    CHECK_INT(T->live, 1);
    CHECK(table_set(&I, T, V_FLOAT(1.5), V_INT(12)));
    CHECK(table_get(&I, T, V_FLOAT(1.5), &v, &f) && f && v.as.i == 12);
    CHECK(table_set(&I, T, V_FLOAT(-0.0), V_INT(0)));
    CHECK(table_get(&I, T, V_INT(0), &v, &f) && f);
    CHECK(table_get(&I, T, V_BOOL(true), &v, &f) && !f); /* bool is not int */

    /* string keys built twice from the same text */
    ObjStr *a = str_new(&I, "whiskers", 8);
    ROOT(&I, V_OBJ(a));
    CHECK(table_set(&I, T, V_OBJ(a), V_INT(99)));
    ObjStr *b = str_new(&I, "whiskers", 8);
    CHECK(a != b);
    CHECK(table_get(&I, T, V_OBJ(b), &v, &f) && f && v.as.i == 99);
    uint64_t h = str_hash_bytes("whiskers", 8);
    Value *p = table_get_str(T, "whiskers", 8, h);
    CHECK(p && p->as.i == 99);
    CHECK(table_get_str(T, "whiskerz", 8, str_hash_bytes("whiskerz", 8)) == NULL);
    UNROOT(&I, 1);

    /* unhashable list */
    ObjList *l = list_new(&I, 0);
    ROOT(&I, V_OBJ(l));
    uint64_t hh;
    I.has_error = false;
    CHECK(!value_hash(&I, V_OBJ(l), &hh));
    CHECK(I.has_error && I.error_kind == ERR_TYPE);
    CHECK_STR(AS_STR(I.error)->chars, "unhashable type: 'list'");
    I.has_error = false;
    CHECK(!table_set(&I, T, V_OBJ(l), V_VOID));
    CHECK(I.has_error);
    I.has_error = false;
    ObjDict *d = dict_new(&I);
    ROOT(&I, V_OBJ(d));
    CHECK(!value_hash(&I, V_OBJ(d), &hh));
    CHECK_STR(AS_STR(I.error)->chars, "unhashable type: 'dict'");
    ObjSet *s = set_new(&I);
    ROOT(&I, V_OBJ(s));
    CHECK(!value_hash(&I, V_OBJ(s), &hh));
    CHECK_STR(AS_STR(I.error)->chars, "unhashable type: 'set'");
    I.has_error = false;

    /* tuples */
    ObjStr *sa = str_new(&I, "a", 1);
    ROOT(&I, V_OBJ(sa));
    ObjTuple *t1 = tuple_new(&I, 2);
    t1->items[0] = V_INT(1);
    t1->items[1] = V_OBJ(sa);
    ROOT(&I, V_OBJ(t1));
    ObjStr *sb = str_new(&I, "a", 1);
    ROOT(&I, V_OBJ(sb));
    ObjTuple *t2 = tuple_new(&I, 2);
    t2->items[0] = V_FLOAT(1.0);
    t2->items[1] = V_OBJ(sb);
    ROOT(&I, V_OBJ(t2));
    uint64_t h1 = 0, h2 = 0;
    CHECK(value_hash(&I, V_OBJ(t1), &h1) && value_hash(&I, V_OBJ(t2), &h2));
    CHECK(h1 == h2);
    bool eq;
    CHECK(value_equal(&I, V_OBJ(t1), V_OBJ(t2), &eq) && eq);
    CHECK(table_set(&I, T, V_OBJ(t1), V_INT(7)));
    CHECK(table_get(&I, T, V_OBJ(t2), &v, &f) && f && v.as.i == 7);
    /* a tuple holding a list is unhashable */
    ObjTuple *t3 = tuple_new(&I, 1);
    t3->items[0] = V_OBJ(l);
    ROOT(&I, V_OBJ(t3));
    CHECK(!value_hash(&I, V_OBJ(t3), &hh));
    I.has_error = false;

    /* value_equal([1, 2], [1, 2.0]) */
    ObjList *l1 = list_new(&I, 0);
    ROOT(&I, V_OBJ(l1));
    ObjList *l2 = list_new(&I, 0);
    ROOT(&I, V_OBJ(l2));
    list_push(&I, l1, V_INT(1));
    list_push(&I, l1, V_INT(2));
    list_push(&I, l2, V_INT(1));
    list_push(&I, l2, V_FLOAT(2.0));
    CHECK(value_equal(&I, V_OBJ(l1), V_OBJ(l2), &eq) && eq);
    list_push(&I, l2, V_INT(3));
    CHECK(value_equal(&I, V_OBJ(l1), V_OBJ(l2), &eq) && !eq);
    /* self-containing list vs itself: identity short-circuit */
    list_push(&I, l1, V_OBJ(l1));
    CHECK(value_equal(&I, V_OBJ(l1), V_OBJ(l1), &eq) && eq);
    /* two distinct self-containing lists: depth guard raises, no crash */
    ObjList *c1 = list_new(&I, 0);
    ROOT(&I, V_OBJ(c1));
    ObjList *c2 = list_new(&I, 0);
    ROOT(&I, V_OBJ(c2));
    list_push(&I, c1, V_OBJ(c1));
    list_push(&I, c2, V_OBJ(c2));
    CHECK(!value_equal(&I, V_OBJ(c1), V_OBJ(c2), &eq));
    CHECK(I.has_error && I.error_kind == ERR_RECURSION);
    I.has_error = false;

    /* dict structural equality, order independent */
    ObjDict *d1 = dict_new(&I);
    ROOT(&I, V_OBJ(d1));
    ObjDict *d2 = dict_new(&I);
    ROOT(&I, V_OBJ(d2));
    CHECK(table_set(&I, &d1->t, V_INT(1), V_INT(10)));
    CHECK(table_set(&I, &d1->t, V_INT(2), V_INT(20)));
    CHECK(table_set(&I, &d2->t, V_INT(2), V_FLOAT(20.0)));
    CHECK(table_set(&I, &d2->t, V_FLOAT(1.0), V_INT(10)));
    CHECK(value_equal(&I, V_OBJ(d1), V_OBJ(d2), &eq) && eq);
    CHECK(table_set(&I, &d2->t, V_INT(3), V_INT(1)));
    CHECK(value_equal(&I, V_OBJ(d1), V_OBJ(d2), &eq) && !eq);

    CHECK(value_equal(&I, V_INT(1), V_FLOAT(1.0), &eq) && eq);
    CHECK(value_equal(&I, V_INT(1), V_FLOAT(1.5), &eq) && !eq);
    CHECK(value_equal(&I, V_INT(1), V_BOOL(true), &eq) && !eq);
    CHECK(value_equal(&I, V_VOID, V_VOID, &eq) && eq);
    CHECK(value_truthy(V_INT(2)) && !value_truthy(V_VOID) && !value_truthy(V_FLOAT(0.0)));
    CHECK(value_truthy(V_OBJ(l1)) && !value_truthy(V_OBJ(s)) && !value_truthy(V_OBJ(d)));
    CHECK(value_truthy(V_OBJ(d1)) && value_truthy(V_OBJ(sa)));

    UNROOT(&I, I.nroots);
    interp_free(&I);
    CHECK(I.bytes == 0);
    CHECK_INT(I.total_allocs - I.total_frees, 0);
}

static void test_growth_under_stress(void) {
    Interp I;
    interp_init(&I);
    I.gc_stress = true;
    ObjDict *d = dict_new(&I);
    ROOT(&I, V_OBJ(d));
    for (int i = 0; i < 300; i++) {
        char buf[16];
        int n = snprintf(buf, sizeof buf, "key%d", i);
        ObjStr *k = str_new(&I, buf, (size_t)n); /* only reachable via the table */
        CHECK(table_set(&I, &d->t, V_OBJ(k), V_INT(i)));
    }
    bool ok = true;
    for (int i = 0; i < 300; i++) {
        char buf[16];
        int n = snprintf(buf, sizeof buf, "key%d", i);
        Value *p = table_get_str(&d->t, buf, (size_t)n, str_hash_bytes(buf, (size_t)n));
        if (!p || p->as.i != i) ok = false;
    }
    CHECK(ok);
    UNROOT(&I, 1);
    interp_free(&I);
    CHECK(I.bytes == 0);
}

static void run_tests(void) {
    test_ints();
    test_keys();
    test_growth_under_stress();
}

UNIT_MAIN()
