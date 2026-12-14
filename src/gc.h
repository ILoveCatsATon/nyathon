/* Precise mark-sweep garbage collector.
 *
 * Rooting rule: a Value held only in a C local across any call that can
 * allocate (gc_alloc_obj, gc_realloc, any constructor) must be ROOTed.
 * Collection runs only inside gc_alloc_obj / gc_realloc (growth) / gc_collect.
 */
#ifndef NYA_GC_H
#define NYA_GC_H

#include "common.h"
#include "interp.h"

#define GC_MIN_THRESHOLD ((size_t)1024 * 1024)

/* The small-object pool (gc.c) is on unless NYA_NO_SMALL_POOL is defined or the build is ASan (which then
 * sees every free). gc.c and tests/unit/test_gc.c both test this one macro. */
#if !defined(NYA_NO_SMALL_POOL) && !defined(__SANITIZE_ADDRESS__)
#if defined(__has_feature)
#if !__has_feature(address_sanitizer)
#define NYA_SMALL_POOL_ON 1
#endif
#else
#define NYA_SMALL_POOL_ON 1
#endif
#endif

/* Zero-filled object of `size` bytes with header set and linked into
 * I->objects. May collect first. */
Obj *gc_alloc_obj(Interp *I, size_t size, ObjType t);
/* Resize an internal array (p may be NULL / old_size 0; new_size 0 frees).
 * Counts bytes; may collect first when growing. Aborts on out of memory. */
void *gc_realloc(Interp *I, void *p, size_t old_size, size_t new_size);
void gc_collect(Interp *I);
/* Small-object pool poison check (see gc.c): true if the parked class-c block is intact. */
bool gc_small_poison_intact(const void *b, size_t c);

/* Out of line: grows I->roots (overflow-checked). Only the push fast path is inline. */
void gc_roots_grow(Interp *I);
static inline void gc_push_root(Interp *I, Value v) {
    if (I->nroots == I->roots_cap) gc_roots_grow(I);
    I->roots[I->nroots++] = v;
}
static inline void gc_pop_roots(Interp *I, int n) {
    NYA_ASSERT(n >= 0 && n <= I->nroots);
    I->nroots -= n;
}
#define ROOT(I, v) gc_push_root((I), (v))
#define UNROOT(I, n) gc_pop_roots((I), (n))

void gc_mark_value(Interp *I, Value v);
void gc_mark_obj(Interp *I, Obj *o);

/* Frees every object and the interpreter's tables (leak canary: afterwards
 * total_allocs == total_frees and bytes == 0). */
void gc_free_all(Interp *I);

#endif
