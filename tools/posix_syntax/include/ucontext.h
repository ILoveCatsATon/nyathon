#ifndef STUB_UCONTEXT_H
#define STUB_UCONTEXT_H
#include <stddef.h>
typedef struct { void *ss_sp; int ss_flags; size_t ss_size; } stack_t;
typedef struct ucontext_t { unsigned long long uc_flags; struct ucontext_t *uc_link; stack_t uc_stack; char uc_mcontext[256]; char uc_sigmask[128]; } ucontext_t;
int getcontext(ucontext_t *);
int setcontext(const ucontext_t *);
void makecontext(ucontext_t *, void (*)(void), int, ...);
int swapcontext(ucontext_t *restrict, const ucontext_t *restrict);
#endif
