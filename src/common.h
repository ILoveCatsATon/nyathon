/* Shared definitions: version, platform macros, assertions. */
#ifndef NYA_COMMON_H
#define NYA_COMMON_H

#include <stdio.h>
#include <stdlib.h>

#define NYA_VERSION "1.0.0"

/* Both are always defined (1 or 0), so they work in C expressions too, not only in #if. */
#if defined(_WIN32)
#define NYA_WINDOWS 1
#define NYA_POSIX 0
#else
#define NYA_WINDOWS 0
#define NYA_POSIX 1
#endif

/* Internal invariant check: prints where it failed, then aborts. */
#define NYA_ASSERT(cond)                                                     \
    do {                                                                     \
        if (!(cond)) {                                                       \
            fprintf(stderr, "Nyathon internal error: assertion failed: %s "  \
                            "(%s:%d)\n", #cond, __FILE__, __LINE__);         \
            abort();                                                         \
        }                                                                    \
    } while (0)

#endif
