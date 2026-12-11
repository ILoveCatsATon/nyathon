#ifndef STUB_PTHREAD_H
#define STUB_PTHREAD_H
#include <stddef.h>
typedef unsigned long long pthread_t;
typedef struct { char s[56]; } pthread_attr_t;
int pthread_create(pthread_t *restrict, const pthread_attr_t *restrict, void *(*)(void *), void *restrict);
int pthread_join(pthread_t, void **);
int pthread_attr_init(pthread_attr_t *);
int pthread_attr_destroy(pthread_attr_t *);
int pthread_attr_setstacksize(pthread_attr_t *, size_t);
#endif
