#include "buf.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Noreturn void buf_oom(void) {
    fputs("Nyathon internal error: out of memory\n", stderr);
    abort();
}

size_t size_add(size_t a, size_t b) {
    if (a > (size_t)-1 - b) buf_oom();
    return a + b;
}

size_t size_mul(size_t a, size_t b) {
    if (b != 0 && a > (size_t)-1 / b) buf_oom();
    return a * b;
}

void buf_init(Buf *b) {
    b->data = NULL;
    b->len = b->cap = 0;
}

/* Ensure room for `extra` more bytes plus a trailing NUL. */
static void buf_reserve(Buf *b, size_t extra) {
    size_t need = size_add(size_add(b->len, extra), 1);
    if (need <= b->cap) return;
    size_t cap = b->cap ? b->cap : 16;
    while (cap < need) cap = size_mul(cap, 2);
    char *p = realloc(b->data, cap);
    if (!p) buf_oom();
    b->data = p;
    b->cap = cap;
}

void buf_append(Buf *b, const char *s, size_t n) {
    buf_reserve(b, n);
    if (n) memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
}

void buf_appendf(Buf *b, const char *fmt, ...) {
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) buf_oom();
    buf_reserve(b, (size_t)n);
    vsnprintf(b->data + b->len, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    b->len += (size_t)n;
}

void buf_free(Buf *b) {
    free(b->data);
    buf_init(b);
}
