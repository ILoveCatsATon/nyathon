#ifndef STUB_SYS_RANDOM_H
#define STUB_SYS_RANDOM_H
#include <sys/types.h>
#define GRND_NONBLOCK 1
ssize_t getrandom(void *, size_t, unsigned int);
int getentropy(void *, size_t);
#endif
