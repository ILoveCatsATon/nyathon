/* run_one: runs Nyathon files through the NYA_FUZZ build without libFuzzer.
 * usage: run_one [--parse|--check] FILE...   The program's output goes to stdout (each file's, in order);
 * the exit code is the largest code any file returned. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fuzz_core.h"

static char *read_all(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    size_t cap = 4096, n = 0;
    char *b = malloc(cap);
    size_t got;
    while (b && (got = fread(b + n, 1, cap - n, f)) > 0) {
        n += got;
        if (n == cap) b = realloc(b, cap *= 2);
    }
    fclose(f);
    *len = n;
    return b;
}

int main(int argc, char **argv) {
    int mode = 2, worst = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--parse") == 0) { mode = 0; continue; }
        if (strcmp(argv[i], "--check") == 0) { mode = 1; continue; }
        size_t len;
        char *src = read_all(argv[i], &len);
        if (!src) {
            fprintf(stderr, "run_one: can't read %s\n", argv[i]);
            return 3;
        }
        Buf out;
        buf_init(&out);
        int code = fuzz_run_source_capture(src, len, mode, &out);
        if (out.len) fwrite(out.data, 1, out.len, stdout);
        buf_free(&out);
        free(src);
        if (code > worst) worst = code;
    }
    return worst;
}
