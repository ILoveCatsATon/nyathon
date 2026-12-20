/* The C stack running out on the main thread when a function is compiled for the first time at that
 * depth (a --max-depth far above what the stack holds): a RecursionError on both engines, never an
 * internal error. The stack limit is made small here so the depth stays cheap under gc_stress. */
#include "unit.h"

#include <string.h>

#include "gc.h"
#include "interp.h"
#include "modules.h"
#include "object.h"
#include "platform.h"
#include "repl.h"
#include "table.h"

static const char *global_str(Interp *I, const char *name) {
    Value *v = table_get_str(&interp_main_module(I)->globals, name, strlen(name), str_hash_bytes(name, strlen(name)));
    return v && IS_STR(*v) ? AS_STR(*v)->chars : "(none)";
}

static const char *src =
    "think helper(n):\n    cat s = \"helper ran\"\n    bring_back s\n"
    "think dive(n):\n    investigate:\n        bring_back dive(n + 1)\n    catch:\n        bring_back helper(n)\n"
    "cat used = asleep\n"
    "think endless(n):\n    cat m = n + 1\n    bring_back endless(m)\n"
    "think fresh_at_limit(n):\n    investigate:\n        bring_back fresh_at_limit(n + 1)\n    catch:\n"
    "        pride used\n        if used:\n            hiss\n        used = awake\n        bring_back endless(n)\n"
    "cat got = dive(0)\n"
    "cat msg = \"\"\n"
    "investigate:\n    fresh_at_limit(0)\ncatch RecursionError as e:\n    msg = e.message\n";

static void run(bool stress, bool vm) {
    Interp I;
    interp_init(&I);
    I.gc_stress = stress;
    I.use_vm = vm;
    interp_ensure_init(&I);
    char marker;
    I.stack_base = PLAT_STACK_HERE(marker);
    I.stack_limit = (size_t)1024 * 1024;
    I.max_depth = 1000000;
    int code = 0;
    CHECK_INT(repl_eval(&I, src, strlen(src), &code), REPL_OK);
    CHECK_STR(global_str(&I, "got"), "helper ran");
    const char *msg = global_str(&I, "msg");
    CHECK(strncmp(msg, "Too much recursion (more than ", 30) == 0);
    repl_session_end();
    interp_free(&I);
}

static void run_tests(void) {
    run(false, false);
    run(true, false);
    run(false, true);
    run(true, true);
}

UNIT_MAIN()
