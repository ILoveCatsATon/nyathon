#ifndef STUB_UNISTD_H
#define STUB_UNISTD_H
#include <stddef.h>
#include <sys/types.h>
#include "_feat.h"
#define _SC_PAGESIZE 30
#define _SC_NPROCESSORS_ONLN 84
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
#define F_OK 0
#define R_OK 4
#define W_OK 2
#define X_OK 1
int access(const char *, int);
int chdir(const char *);
char *getcwd(char *, size_t);
int rmdir(const char *);
int unlink(const char *);
pid_t getpid(void);
int setpgid(pid_t, pid_t);
int pipe(int[2]);
uid_t getuid(void);
long sysconf(int);
int close(int);
ssize_t read(int, void *, size_t);
ssize_t write(int, const void *, size_t);
int isatty(int);
pid_t fork(void);
int execv(const char *, char *const[]);
int execvp(const char *, char *const[]);
int dup(int);
int dup2(int, int);
_Noreturn void _exit(int);
unsigned sleep(unsigned);
#if S_USE_POSIX
ssize_t readlink(const char *restrict, char *restrict, size_t);
int gethostname(char *, size_t);
int symlink(const char *, const char *);
int link(const char *, const char *);
#endif
#if S_USE_MISC
int getentropy(void *, size_t);
#endif
#if defined(_GNU_SOURCE)
extern char **environ;
#endif
#endif
