/* Stub for the forced POSIX syntax pass (sanitizer-build pass only): the ASan fiber API. */
#ifndef STUB_SANITIZER_COMMON_INTERFACE_DEFS_H
#define STUB_SANITIZER_COMMON_INTERFACE_DEFS_H
#include <stddef.h>
void __sanitizer_start_switch_fiber(void **fake_stack_save, const void *bottom, size_t size);
void __sanitizer_finish_switch_fiber(void *fake_stack_save, const void **bottom_old, size_t *size_old);
#endif
