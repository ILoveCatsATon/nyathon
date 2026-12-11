#ifndef STUB_STRING_H
#define STUB_STRING_H
#include <stddef.h>
#include "_feat.h"
void *memcpy(void *restrict, const void *restrict, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
void *memchr(const void *, int, size_t);
size_t strlen(const char *);
char *strcpy(char *restrict, const char *restrict);
char *strncpy(char *restrict, const char *restrict, size_t);
char *strcat(char *restrict, const char *restrict);
char *strncat(char *restrict, const char *restrict, size_t);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
char *strchr(const char *, int);
char *strrchr(const char *, int);
char *strstr(const char *, const char *);
size_t strspn(const char *, const char *);
size_t strcspn(const char *, const char *);
char *strpbrk(const char *, const char *);
char *strtok(char *restrict, const char *restrict);
char *strerror(int);
int strcoll(const char *, const char *);
#if S_USE_POSIX
char *strdup(const char *);
char *strndup(const char *, size_t);
size_t strnlen(const char *, size_t);
int strerror_r(int, char *, size_t);
char *strtok_r(char *restrict, const char *restrict, char **restrict);
#endif
#if S_USE_MISC
void *memrchr(const void *, int, size_t);
#endif
#endif
