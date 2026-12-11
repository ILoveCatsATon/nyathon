#ifndef STUB_STDLIB_H
#define STUB_STDLIB_H
#include <stddef.h>
#include "_feat.h"
#define EXIT_SUCCESS 0
#define EXIT_FAILURE 1
#define RAND_MAX 2147483647
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);
_Noreturn void abort(void);
_Noreturn void exit(int);
_Noreturn void _Exit(int);
int atexit(void (*)(void));
char *getenv(const char *);
int system(const char *);
long strtol(const char *restrict, char **restrict, int);
long long strtoll(const char *restrict, char **restrict, int);
unsigned long strtoul(const char *restrict, char **restrict, int);
unsigned long long strtoull(const char *restrict, char **restrict, int);
double strtod(const char *restrict, char **restrict);
float strtof(const char *restrict, char **restrict);
int atoi(const char *);
long atol(const char *);
long long atoll(const char *);
double atof(const char *);
int abs(int);
long labs(long);
long long llabs(long long);
void qsort(void *, size_t, size_t, int (*)(const void *, const void *));
void *bsearch(const void *, const void *, size_t, size_t, int (*)(const void *, const void *));
int rand(void);
void srand(unsigned);
void *aligned_alloc(size_t, size_t);
#if S_USE_POSIX
int setenv(const char *, const char *, int);
int unsetenv(const char *);
char *mkdtemp(char *);
int mkstemp(char *);
#endif
/* glibc declares realpath only under _DEFAULT_SOURCE or _XOPEN_SOURCE >= 500 (not plain _POSIX_C_SOURCE). */
#if S_USE_MISC || (defined(_XOPEN_SOURCE) && _XOPEN_SOURCE >= 500)
char *realpath(const char *restrict, char *restrict);
#endif
#endif
