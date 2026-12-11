/* OS-independent platform helpers (built on plat_fopen). */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"

char *plat_read_file(const char *utf8_path, size_t *out_len) {
    FILE *f = plat_fopen(utf8_path, "rb");
    if (!f) return NULL;
    size_t cap = 4096, len = 0;
    char *data = malloc(cap);
    while (data) {
        size_t got = fread(data + len, 1, cap - len - 1, f);
        len += got;
        if (len < cap - 1) break; /* short read: EOF or error */
        if (cap > ((size_t)-1) / 2) { free(data); data = NULL; break; }
        cap *= 2;
        char *p = realloc(data, cap);
        if (!p) { free(data); data = NULL; }
        else data = p;
    }
    int bad = ferror(f);
    fclose(f);
    if (!data) return NULL;
    if (bad) { free(data); return NULL; }
    data[len] = '\0';
    if (out_len) *out_len = len;
    return data;
}

volatile sig_atomic_t g_nya_interrupt = 0;

char *plat_read_line(size_t *len, bool *eof) {
    bool interrupted = false;
    return plat_read_line_ex(len, eof, &interrupted);
}

char *plat_read_line_stdio(size_t *len, bool *eof) {
    bool interrupted = false;
    return plat_read_line_stdio_ex(len, eof, &interrupted);
}

void plat_sleep_interruptible(double seconds) {
    while (seconds > 0 && !g_nya_interrupt) {
        double slice = seconds > 0.05 ? 0.05 : seconds;
        plat_sleep(slice);
        seconds -= slice;
    }
}

char *plat_read_line_stdio_ex(size_t *len, bool *eof, bool *interrupted) {
    *interrupted = false;
    size_t cap = 128, n = 0;
    char *line = malloc(cap);
    if (!line) abort();
    int c;
    bool any = false;
    while ((c = fgetc(stdin)) != EOF) {
        any = true;
        if (c == '\n') break;
        if (n + 1 >= cap) {
            cap *= 2;
            char *p = realloc(line, cap);
            if (!p) abort();
            line = p;
        }
        line[n++] = (char)c;
    }
    if (c == EOF && errno == EINTR && ferror(stdin)) { /* a SIGINT cut the read short (POSIX, no SA_RESTART) */
        clearerr(stdin);
        free(line);
        g_nya_interrupt = 0;
        *interrupted = true;
        *eof = false;
        return NULL;
    }
    if (!any) {
        free(line);
        *eof = true;
        return NULL;
    }
    if (n > 0 && line[n - 1] == '\r') n--;
    line[n] = '\0';
    *len = n;
    *eof = false;
    return line;
}

const char *plat_err_text(int code, char buf[32]) {
    switch (code) {
    case PLAT_ENOENT: return "not found";
    case PLAT_EEXIST: return "already exists";
    case PLAT_EACCES: return "permission denied";
    case PLAT_ENOTDIR: return "not a folder";
    case PLAT_EISDIR: return "is a folder";
    case PLAT_ENOTEMPTY: return "not empty";
    case PLAT_EBUSY: return "in use";
    case PLAT_EXDEV: return "on another drive";
    default: break;
    }
    snprintf(buf, 32, "OS error %d", code);
    return buf;
}

/* `p` made absolute against `cwd` by text alone, '/' separators: empty and `.` components
 * dropped, `..` removes the component before it (never above the root), no trailing '/' (the
 * root is "/"). Nothing is resolved, so a symlink stays the link itself. malloc'd; NULL on OOM. */
char *plat_lexical_abs(const char *cwd, const char *p) {
    size_t cl = p[0] == '/' ? 0 : strlen(cwd), pl = strlen(p);
    char *in = malloc(cl + pl + 2);
    char *out = malloc(cl + pl + 2);
    if (!in || !out) {
        free(in);
        free(out);
        return NULL;
    }
    memcpy(in, cwd, cl);
    in[cl] = '/';
    memcpy(in + cl + 1, p, pl + 1);
    size_t k = 0; /* out holds "/c1/c2" (k = its length) */
    const char *s = in;
    while (*s) {
        while (*s == '/') s++;
        const char *e = s;
        while (*e && *e != '/') e++;
        size_t n = (size_t)(e - s);
        if (n == 0 || (n == 1 && s[0] == '.')) {
            /* nothing */
        } else if (n == 2 && s[0] == '.' && s[1] == '.') {
            while (k > 0 && out[k - 1] != '/') k--;
            if (k > 0) k--; /* drop the '/' too */
        } else {
            out[k++] = '/';
            memcpy(out + k, s, n);
            k += n;
        }
        s = e;
    }
    if (k == 0) out[k++] = '/';
    out[k] = '\0';
    free(in);
    return out;
}

#define PLAT_ERR_OPERATION_ABORTED 995UL /* Windows ERROR_OPERATION_ABORTED */

PlatReadClass plat_console_read_class(bool ok, unsigned long nread, unsigned long last_error, bool flag) {
    if (last_error == PLAT_ERR_OPERATION_ABORTED) return PLAT_READ_INTERRUPTED; /* success or failure */
    if (!ok || nread == 0) return flag ? PLAT_READ_INTERRUPTED : PLAT_READ_EOF;
    return PLAT_READ_DATA;
}
