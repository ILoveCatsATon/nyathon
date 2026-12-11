/* Growable byte buffer and overflow-checked size arithmetic. */
#ifndef NYA_BUF_H
#define NYA_BUF_H

#include <stddef.h>

typedef struct {
    char *data; /* NUL-terminated whenever len > 0 or after any append */
    size_t len, cap;
} Buf;

void buf_init(Buf *b);
void buf_append(Buf *b, const char *s, size_t n);
void buf_appendf(Buf *b, const char *fmt, ...);
void buf_free(Buf *b);

/* Print "out of memory" and abort. Shared by every allocator in the project. */
_Noreturn void buf_oom(void);

/* Abort with "out of memory" on overflow. */
size_t size_add(size_t a, size_t b);
size_t size_mul(size_t a, size_t b);

#endif
