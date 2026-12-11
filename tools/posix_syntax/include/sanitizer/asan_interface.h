/* Stub for the forced POSIX syntax pass (sanitizer-build pass only): ASan poisoning calls. */
#ifndef STUB_SANITIZER_ASAN_INTERFACE_H
#define STUB_SANITIZER_ASAN_INTERFACE_H
#include <sanitizer/common_interface_defs.h>
void __asan_poison_memory_region(void const volatile *addr, size_t size);
void __asan_unpoison_memory_region(void const volatile *addr, size_t size);
#endif
