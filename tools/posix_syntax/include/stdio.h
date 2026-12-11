#ifndef STUB_STDIO_H
#define STUB_STDIO_H
#include <stddef.h>
#include <stdarg.h>
#include "_feat.h"
typedef struct _IO_FILE FILE;
typedef struct { long long pos; } fpos_t;
extern FILE *stdin, *stdout, *stderr;
#define EOF (-1)
#define BUFSIZ 8192
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2
#define FILENAME_MAX 4096
FILE *fopen(const char *restrict, const char *restrict);
FILE *freopen(const char *restrict, const char *restrict, FILE *restrict);
int fclose(FILE *);
int fflush(FILE *);
int fgetc(FILE *);
int getc(FILE *);
int getchar(void);
int fputc(int, FILE *);
int putc(int, FILE *);
int putchar(int);
int ungetc(int, FILE *);
char *fgets(char *restrict, int, FILE *restrict);
int fputs(const char *restrict, FILE *restrict);
int puts(const char *);
size_t fread(void *restrict, size_t, size_t, FILE *restrict);
size_t fwrite(const void *restrict, size_t, size_t, FILE *restrict);
int fseek(FILE *, long, int);
long ftell(FILE *);
void rewind(FILE *);
int feof(FILE *);
int ferror(FILE *);
void clearerr(FILE *);
int printf(const char *restrict, ...) __attribute__((format(gnu_printf, 1, 2)));
int fprintf(FILE *restrict, const char *restrict, ...) __attribute__((format(gnu_printf, 2, 3)));
int sprintf(char *restrict, const char *restrict, ...) __attribute__((format(gnu_printf, 2, 3)));
int snprintf(char *restrict, size_t, const char *restrict, ...) __attribute__((format(gnu_printf, 3, 4)));
int vprintf(const char *restrict, va_list) __attribute__((format(gnu_printf, 1, 0)));
int vfprintf(FILE *restrict, const char *restrict, va_list) __attribute__((format(gnu_printf, 2, 0)));
int vsnprintf(char *restrict, size_t, const char *restrict, va_list) __attribute__((format(gnu_printf, 3, 0)));
int vsprintf(char *restrict, const char *restrict, va_list) __attribute__((format(gnu_printf, 2, 0)));
int sscanf(const char *restrict, const char *restrict, ...) __attribute__((format(gnu_scanf, 2, 3)));
int setvbuf(FILE *restrict, char *restrict, int, size_t);
int remove(const char *);
int rename(const char *, const char *);
void perror(const char *);
FILE *tmpfile(void);
#if S_USE_POSIX
int fileno(FILE *);
FILE *fdopen(int, const char *);
long long getline(char **restrict, size_t *restrict, FILE *restrict);
FILE *popen(const char *, const char *);
int pclose(FILE *);
int fseeko(FILE *, long long, int);
long long ftello(FILE *);
#endif
#endif
