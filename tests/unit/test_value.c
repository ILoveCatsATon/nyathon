#include "unit.h"
#include "value.h"

static void run_tests(void) {
    CHECK_INT(sizeof(Value), 16);
    Value v = V_VOID;
    CHECK(IS_VOID(v) && !IS_OBJ(v) && !IS_UNDEF(v));
    v = V_UNDEF;
    CHECK(IS_UNDEF(v) && !IS_VOID(v));
    v = V_INT(-42);
    CHECK(IS_INT(v) && v.as.i == -42 && !IS_FLOAT(v));
    v = V_FLOAT(2.5);
    CHECK(IS_FLOAT(v) && v.as.f == 2.5 && !IS_INT(v));
    v = V_BOOL(true);
    CHECK(IS_BOOL(v) && v.as.b);
    v = V_BOOL(false);
    CHECK(IS_BOOL(v) && !v.as.b);

    ObjStr s;
    s.obj.type = OBJ_STR;
    v = V_OBJ((Obj *)&s);
    CHECK(IS_OBJ(v) && IS_STR(v) && !IS_LIST(v) && IS_OBJ_TYPE(v, OBJ_STR));
    CHECK(AS_STR(v) == &s);
    CHECK(!IS_STR(V_INT(1)));

    ObjList l;
    l.obj.type = OBJ_LIST;
    v = V_OBJ((Obj *)&l);
    CHECK(IS_LIST(v) && !IS_STR(v) && AS_LIST(v) == &l);
}

UNIT_MAIN()
