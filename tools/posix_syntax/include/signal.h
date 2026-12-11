#ifndef STUB_SIGNAL_H
#define STUB_SIGNAL_H
#include <_feat.h>
#include <sys/types.h>
typedef int sig_atomic_t;
#define SIGINT 2
#define SIGKILL 9
#define SIG_DFL ((void (*)(int))0)
#define SIG_IGN ((void (*)(int))1)
void (*signal(int, void (*)(int)))(int);
int raise(int);
#if S_USE_POSIX
int kill(pid_t, int);
#endif
#if S_USE_POSIX
typedef struct { unsigned long __val[16]; } sigset_t;
struct sigaction {
    void (*sa_handler)(int);
    sigset_t sa_mask;
    int sa_flags;
};
#define SA_RESTART 0x10000000
int sigaction(int, const struct sigaction *, struct sigaction *);
int sigemptyset(sigset_t *);
#endif
#endif
