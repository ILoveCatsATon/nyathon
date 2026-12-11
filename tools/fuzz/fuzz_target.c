/* libFuzzer entry point. Built three times by build.sh with -DFUZZ_MODE=0 (fuzz_parse),
 * 1 (fuzz_check) or 2 (fuzz_run); the work is fuzz_run_source in fuzz_core.c. Built only with -DNYA_FUZZ. */
#include <stddef.h>
#include <stdint.h>

#include "fuzz_core.h"

#ifndef FUZZ_MODE
#error "build with -DFUZZ_MODE=0 (parse), 1 (check) or 2 (run); tools/fuzz/build.sh does it"
#endif

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    /* A negative result means the big-stack thread could not start: a harness problem, not a finding. */
    if (fuzz_run_source((const char *)data, size, FUZZ_MODE) < 0) __builtin_trap();
    return 0;
}
