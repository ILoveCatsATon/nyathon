/* Generators: stacks, parked errors and root stacks are released (collection,
 * interp_free), nested/abandoned generators survive a collection on every allocation. */
#include "unit.h"

#include <stdio.h>
#include <string.h>

#include "builtins.h"
#include "coroutine.h"
#include "errors.h"
#include "gc.h"
#include "interp.h"
#include "modules.h"
#include "object.h"
#include "platform.h"
#include "types.h"

static int run_src(Interp *I, const char *src) {
    return interp_run_source(I, "t.nya", src, strlen(src));
}

static int64_t getg(Interp *I, const char *name) {
    Value *v = table_get_str(&interp_main_module(I)->globals, name, strlen(name), str_hash_bytes(name, strlen(name)));
    return v && IS_INT(*v) ? v->as.i : -1;
}

static void leaks_after_collect(bool stress) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    const char *src =
        "think naturals():\n    cat n = 0\n    repeat:\n        drop n\n        n += 1\n"
        "think held():\n    investigate:\n        hiss ValueError(\"x\")\n    catch ValueError:\n"
        "        drop 1\n        drop 2\n"
        "think chain(n):\n    for v in naturals():\n        drop v + n\n"
        "think main():\n    cat total = 0\n    for i in range(300):\n"
        "        cat a = naturals()\n        cat b = held()\n        cat c = chain(i)\n"
        "        total += next(a) + next(a) + next(b) + next(c) + next(c)\n"
        "    bring_back total\n"
        "cat result = main()\n";
    CHECK_INT(run_src(&I, src), 0);
    CHECK_INT(getg(&I, "result"), 90600);
    gc_collect(&I);
    CHECK_INT(I.gen_live, 0);
    CHECK_INT(I.parked_live, 0);
    CHECK_INT(plat_coro_live(), 0);
    CHECK(I.running_gen == NULL);
    interp_free(&I);
    CHECK(I.total_allocs == I.total_frees);
    CHECK_INT(I.bytes, 0);
}

static void free_all_kills(void) {
    Interp I;
    interp_init(&I);
    I.use_vm = false; /* fiber generators: the VM keeps its generators in registers, not parked fibers */
    const char *src =
        "think held():\n    investigate:\n        hiss ValueError(\"x\")\n    catch ValueError:\n"
        "        drop 1\n        drop 2\n"
        "cat g = held()\ncat h = held()\nnext(g)\nnext(h)\nnext(h)\n";
    CHECK_INT(run_src(&I, src), 0);
    CHECK_INT(I.gen_live, 2);
    CHECK_INT(I.parked_live, 2);
    interp_free(&I);
    CHECK_INT(I.gen_live, 0);
    CHECK_INT(I.parked_live, 0);
    CHECK_INT(plat_coro_live(), 0);
    CHECK(I.total_allocs == I.total_frees);
}

static void errors_leave_clean_state(void) {
    Interp I;
    interp_init(&I);
    const char *src =
        "think bad():\n    defer 1 + 1\n    drop 1\n    hiss ValueError(\"boom\")\n"
        "cat g = bad()\nnext(g)\nnext(g)\n";
    CHECK_INT(run_src(&I, src), 1);
    CHECK(strstr(nya_error_message(&I), "boom") != NULL);
    CHECK_INT(I.gen_live, 0);
    CHECK_INT(I.nframes, 0);
    CHECK_INT(I.ndefers, 0);
    CHECK(I.running_gen == NULL);
    CHECK_INT(plat_coro_live(), 0);
    interp_free(&I);
}

static void abandoned_leave_nothing(bool stress) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    const char *src =
        "think plain(n):\n    drop n\n    drop n + 1\n"
        "think held():\n    investigate:\n        hiss ValueError(\"x\")\n    catch ValueError:\n"
        "        drop 1\n        drop 2\n"
        "think filed():\n    with open(\"nya_test_tmp_gen.txt\", \"w\") as f:\n        drop 1\n        drop 2\n"
        "think leave():\n    cat a = plain(1)\n    cat b = held()\n    cat c = filed()\n"
        "    next(b)\n    next(c)\n    next(a)\n"
        "    repeat 1000:\n        cat g = plain(5)\n        next(g)\n"
        "leave()\n";
    CHECK_INT(run_src(&I, src), 0);
    gc_collect(&I);
    CHECK_INT(I.gen_live, 0);
    CHECK_INT(plat_coro_live(), 0);
    CHECK_INT(I.parked_live, 0);
    interp_free(&I);
    remove("nya_test_tmp_gen.txt");
    CHECK(I.total_allocs == I.total_frees);
}

static void run_tests(void) {
    abandoned_leave_nothing(false);
    abandoned_leave_nothing(true);
    leaks_after_collect(false);
    leaks_after_collect(true);
    free_all_kills();
    errors_leave_clean_state();
}

UNIT_MAIN()
