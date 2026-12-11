#include "unit.h"

#include "buf.h"
#include "errors.h"
#include "gc.h"
#include "object.h"
#include "table.h"

/* repr of v compared against expected. */
static bool repr_is(Interp *I, Value v, const char *want) {
    Buf b;
    buf_init(&b);
    bool ok = value_repr(I, v, &b);
    buf_append(&b, "", 1);
    bool same = ok && strcmp(b.data, want) == 0;
    if (!same) printf("  repr got \"%s\", want \"%s\"\n", ok ? b.data : "(error)", want);
    buf_free(&b);
    return same;
}

static ObjStr *S(Interp *I, const char *s) { return str_new(I, s, strlen(s)); }

static void test_repr(Interp *I) {
    ObjList *inner = list_new(I, 0);
    ROOT(I, V_OBJ(inner));
    list_push(I, inner, V_BOOL(true));
    ObjList *l = list_new(I, 0);
    ROOT(I, V_OBJ(l));
    list_push(I, l, V_INT(1));
    list_push(I, l, V_FLOAT(2.5));
    list_push(I, l, V_OBJ(S(I, "a\n")));
    list_push(I, l, V_VOID);
    list_push(I, l, V_OBJ(inner));
    CHECK(repr_is(I, V_OBJ(l), "[1, 2.5, \"a\\n\", void, [awake]]"));
    UNROOT(I, 2);

    Value s = V_OBJ(S(I, "q\"\\\t\r\x01 caf\xc3\xa9"));
    ROOT(I, s);
    CHECK(repr_is(I, s, "\"q\\\"\\\\\\t\\r\\x01 caf\xc3\xa9\""));
    Buf b;
    buf_init(&b);
    CHECK(value_str(I, V_OBJ(S(I, "hi")), &b));
    buf_append(&b, "", 1);
    CHECK_STR(b.data, "hi");
    buf_free(&b);
    UNROOT(I, 1);

    CHECK(repr_is(I, V_BOOL(false), "asleep"));
    CHECK(repr_is(I, V_INT(-7), "-7"));
    CHECK(repr_is(I, V_FLOAT(1.0), "1.0"));

    ObjTuple *t = tuple_new(I, 1);
    ROOT(I, V_OBJ(t));
    t->items[0] = V_INT(1);
    CHECK(repr_is(I, V_OBJ(t), "(1,)"));
    UNROOT(I, 1);

    ObjDict *d = dict_new(I);
    ROOT(I, V_OBJ(d));
    CHECK(repr_is(I, V_OBJ(d), "{}"));
    CHECK(table_set(I, &d->t, V_OBJ(S(I, "k")), V_INT(1)));
    CHECK(repr_is(I, V_OBJ(d), "{\"k\": 1}"));
    UNROOT(I, 1);

    ObjSet *st = set_new(I);
    ROOT(I, V_OBJ(st));
    CHECK(repr_is(I, V_OBJ(st), "set()"));
    CHECK(table_set(I, &st->t, V_INT(1), V_VOID));
    CHECK(table_set(I, &st->t, V_INT(2), V_VOID));
    CHECK(repr_is(I, V_OBJ(st), "{1, 2}"));
    UNROOT(I, 1);
}

static void test_cycles(Interp *I) {
    ObjList *l = list_new(I, 0);
    ROOT(I, V_OBJ(l));
    list_push(I, l, V_OBJ(l));
    CHECK(repr_is(I, V_OBJ(l), "[[...]]"));
    ObjDict *d = dict_new(I);
    ROOT(I, V_OBJ(d));
    CHECK(table_set(I, &d->t, V_INT(1), V_OBJ(d)));
    CHECK(repr_is(I, V_OBJ(d), "{1: {...}}"));
    UNROOT(I, 2);

    /* deep nesting raises instead of overflowing the C stack */
    ObjList *cur = list_new(I, 0);
    ROOT(I, V_OBJ(cur));
    ObjList *top = cur;
    ROOT(I, V_OBJ(top));
    for (int i = 0; i < 300; i++) {
        ObjList *n = list_new(I, 0);
        ROOT(I, V_OBJ(n));
        list_push(I, cur, V_OBJ(n));
        cur = n;
    }
    Buf b;
    buf_init(&b);
    I->has_error = false;
    CHECK(!value_repr(I, V_OBJ(top), &b));
    CHECK(I->has_error && I->error_kind == ERR_RECURSION);
    I->has_error = false;
    buf_free(&b);
    UNROOT(I, 302);
}

static void test_ranges(Interp *I) {
    Value r;
    CHECK(range_make(I, V_INT(1), V_INT(10), V_INT(3), false, &r));
    ROOT(I, r);
    CHECK_INT(range_len(AS_RANGE(r)), 4);
    CHECK_INT(range_at(AS_RANGE(r), 3), 10);
    CHECK(repr_is(I, r, "1..10 by 3"));
    UNROOT(I, 1);

    CHECK(range_make(I, V_INT(10), V_INT(0), V_INT(2), false, &r));
    CHECK_INT(range_len(AS_RANGE(r)), 0);
    CHECK(range_make(I, V_INT(0), V_INT(5), V_VOID, true, &r));
    ROOT(I, r);
    CHECK_INT(range_len(AS_RANGE(r)), 5);
    CHECK(repr_is(I, r, "0..<5"));
    UNROOT(I, 1);
    CHECK(range_make(I, V_INT(1), V_INT(5), V_VOID, false, &r));
    ROOT(I, r);
    CHECK(repr_is(I, r, "1..5"));
    CHECK_INT(range_len(AS_RANGE(r)), 5);
    UNROOT(I, 1);

    CHECK(range_make(I, V_INT(5), V_INT(1), V_VOID, false, &r)); /* counts down */
    CHECK_INT(range_len(AS_RANGE(r)), 5);
    CHECK_INT(range_at(AS_RANGE(r), 4), 1);
    CHECK(range_make(I, V_INT(5), V_INT(1), V_VOID, true, &r));
    CHECK_INT(range_len(AS_RANGE(r)), 4);
    CHECK(range_make(I, V_INT(3), V_INT(3), V_VOID, true, &r));
    CHECK_INT(range_len(AS_RANGE(r)), 0);
    CHECK(range_make(I, V_INT(3), V_INT(3), V_VOID, false, &r));
    CHECK_INT(range_len(AS_RANGE(r)), 1);
    CHECK(range_make(I, V_INT(1), V_INT(10), V_INT(-1), false, &r)); /* empty */
    CHECK_INT(range_len(AS_RANGE(r)), 0);
    CHECK(range_make(I, V_INT(10), V_INT(1), V_INT(-3), false, &r));
    CHECK_INT(range_len(AS_RANGE(r)), 4);
    CHECK_INT(range_at(AS_RANGE(r), 3), 1);

    /* extreme bounds */
    CHECK(range_make(I, V_INT(INT64_MIN), V_INT(INT64_MAX), V_INT(INT64_MAX), false, &r));
    CHECK_INT(range_len(AS_RANGE(r)), 3);
    CHECK(range_make(I, V_INT(INT64_MAX), V_INT(INT64_MIN), V_INT(INT64_MIN), false, &r));
    CHECK_INT(range_len(AS_RANGE(r)), 2);
    CHECK_INT(range_at(AS_RANGE(r), 1), -1);
    CHECK(range_make(I, V_INT(INT64_MIN), V_INT(INT64_MAX), V_INT(3), false, &r));
    CHECK(range_len(AS_RANGE(r)) == 6148914691236517206LL);
    I->has_error = false;
    CHECK(!range_make(I, V_INT(0), V_INT(INT64_MAX), V_VOID, false, &r)); /* INT64_MAX + 1 */
    CHECK(I->error_kind == ERR_OVERFLOW);
    CHECK(!range_make(I, V_INT(INT64_MIN), V_INT(INT64_MAX), V_INT(2), false, &r)); /* 2^63 */
    CHECK(I->error_kind == ERR_OVERFLOW);
    I->has_error = false;
    CHECK(range_make(I, V_INT(0), V_INT(INT64_MAX), V_VOID, true, &r));
    CHECK(range_len(AS_RANGE(r)) == INT64_MAX);

    I->has_error = false;
    CHECK(!range_make(I, V_INT(INT64_MIN), V_INT(INT64_MAX), V_VOID, false, &r));
    CHECK(I->has_error && I->error_kind == ERR_OVERFLOW);
    CHECK_STR(AS_STR(I->error)->chars, "Range is too big.");
    I->has_error = false;
    CHECK(!range_make(I, V_INT(INT64_MAX), V_INT(INT64_MIN), V_VOID, false, &r));
    CHECK(I->error_kind == ERR_OVERFLOW);
    I->has_error = false;

    CHECK(!range_make(I, V_INT(1), V_INT(5), V_INT(0), false, &r));
    CHECK(I->error_kind == ERR_VALUE);
    CHECK_STR(AS_STR(I->error)->chars, "A range step can't be 0.");
    I->has_error = false;
    CHECK(!range_make(I, V_FLOAT(1.5), V_INT(5), V_VOID, false, &r));
    CHECK(I->error_kind == ERR_TYPE);
    CHECK_STR(AS_STR(I->error)->chars, "Range bounds must be whole numbers, got float.");
    I->has_error = false;
    CHECK(!range_make(I, V_INT(1), V_BOOL(true), V_VOID, false, &r));
    CHECK_STR(AS_STR(I->error)->chars, "Range bounds must be whole numbers, got bool.");
    I->has_error = false;
}

static void test_type_names(Interp *I) {
    CHECK_STR(value_type_name(V_INT(1)), "int");
    CHECK_STR(value_type_name(V_FLOAT(1)), "float");
    CHECK_STR(value_type_name(V_BOOL(true)), "bool");
    CHECK_STR(value_type_name(V_VOID), "void");
    ObjList *l = list_new(I, 0);
    CHECK_STR(value_type_name(V_OBJ(l)), "list");
    ObjStr *name = S(I, "Cat");
    ROOT(I, V_OBJ(name));
    ObjClan *c = clan_new(I, name, NULL);
    ROOT(I, V_OBJ(c));
    CHECK(repr_is(I, V_OBJ(c), "<type Cat>"));
    ObjInstance *inst = instance_new(I, c);
    CHECK(repr_is(I, V_OBJ(inst), "<Cat instance>"));
    UNROOT(I, 2);
}

static void run_tests(void) {
    for (int stress = 0; stress < 2; stress++) {
        Interp I;
        interp_init(&I);
        I.gc_stress = stress;
        test_repr(&I);
        test_cycles(&I);
        test_ranges(&I);
        test_type_names(&I);
        interp_free(&I);
    }
}

UNIT_MAIN()
