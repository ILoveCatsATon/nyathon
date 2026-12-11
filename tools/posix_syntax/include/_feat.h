/* Stub feature gates modelled on glibc: -std=c11 sets __STRICT_ANSI__, which hides every POSIX
 * name unless the file asks for it. */
#ifndef STUB_FEAT_H
#define STUB_FEAT_H
#if !defined(__STRICT_ANSI__) || defined(_DEFAULT_SOURCE) || defined(_GNU_SOURCE) || defined(_BSD_SOURCE)
#define S_USE_MISC 1
#else
#define S_USE_MISC 0
#endif
#if S_USE_MISC || (defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE >= 200809L) || (defined(_XOPEN_SOURCE) && _XOPEN_SOURCE >= 700)
#define S_USE_POSIX 1
#else
#define S_USE_POSIX 0
#endif
#endif
#ifndef __GLIBC__
#define __GLIBC__ 2
#define __GLIBC_MINOR__ 39
#endif
