/* File objects. The FILE* is always opened in binary mode;
 * "\r\n" -> "\n" happens when reading. gc.c closes files that are collected
 * (it skips closed ones), and close() clears fp, so nothing closes twice. */
#include "file.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "errors.h"
#include "gc.h"
#include "methods.h"
#include "object.h"
#include "platform.h"
#include "types.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

bool file_open(Interp *I, ObjStr *path, ObjStr *mode, Value *out) {
    const char *m = mode->chars;
    if (strchr(m, 'b'))
        return nya_raise(I, ERR_VALUE, "Binary mode isn't supported yet.");
    const char *cm;
    if (strcmp(m, "r") == 0) cm = "rb";
    else if (strcmp(m, "w") == 0) cm = "wb";
    else if (strcmp(m, "a") == 0) cm = "ab";
    else return nya_raise(I, ERR_VALUE, "Unknown file mode \"%s\". Use \"r\", \"w\" or \"a\".", m);
    FILE *fp = plat_fopen(path->chars, cm);
    if (!fp && errno == EMFILE) { /* out of handles: forgotten files may be waiting for the collector */
        ROOT(I, V_OBJ(path));
        gc_collect(I);
        UNROOT(I, 1);
        fp = plat_fopen(path->chars, cm);
    }
    if (!fp)
        return nya_raise(I, ERR_FILE, "Can't open '%s' (%s).", path->chars,
                         errno ? strerror(errno) : "unknown error");
    ROOT(I, V_OBJ(path));
    ObjFile *f = (ObjFile *)gc_alloc_obj(I, sizeof(ObjFile), OBJ_FILE); /* fp stays NULL until set */
    UNROOT(I, 1);
    f->path = path;
    f->readable = m[0] == 'r';
    f->writable = m[0] != 'r';
    f->closed = false;
    f->fp = fp;
    *out = V_OBJ(f);
    return true;
}

static bool check_open(Interp *I, ObjFile *f, bool want_read, bool want_write) {
    if (f->closed || !f->fp) return nya_raise(I, ERR_VALUE, "The file is closed.");
    if (want_read && !f->readable)
        return nya_raise(I, ERR_VALUE, "The file isn't open for reading.");
    if (want_write && !f->writable)
        return nya_raise(I, ERR_VALUE, "The file isn't open for writing.");
    return true;
}

/* Reads one line into b (without the newline, "\r\n" counts as one). false at EOF. */
static bool read_raw_line(ObjFile *f, Buf *b) {
    int c;
    bool any = false;
    while ((c = fgetc(f->fp)) != EOF) {
        any = true;
        if (c == '\n') break;
        char ch = (char)c;
        buf_append(b, &ch, 1);
    }
    if (any && b->len > 0 && b->data[b->len - 1] == '\r' && c == '\n') b->len--;
    return any;
}

int file_next_line(Interp *I, ObjFile *f, Value *out) {
    if (!check_open(I, f, true, false)) return -1;
    Buf b;
    buf_init(&b);
    if (!read_raw_line(f, &b)) {
        buf_free(&b);
        return 0;
    }
    *out = V_OBJ(str_new(I, b.data ? b.data : "", b.len));
    buf_free(&b);
    return 1;
}

FN(f_read) {
    BIND0("read");
    ObjFile *f = AS_FILE(self);
    if (!check_open(I, f, true, false)) return false;
    Buf raw;
    buf_init(&raw);
    char chunk[4096];
    size_t n;
    while ((n = fread(chunk, 1, sizeof chunk, f->fp)) > 0) buf_append(&raw, chunk, n);
    Buf b;
    buf_init(&b);
    for (size_t i = 0; i < raw.len; i++) {
        if (raw.data[i] == '\r' && i + 1 < raw.len && raw.data[i + 1] == '\n') continue;
        buf_append(&b, &raw.data[i], 1);
    }
    buf_free(&raw);
    *out = V_OBJ(str_new(I, b.data ? b.data : "", b.len));
    buf_free(&b);
    return true;
}

FN(f_read_line) {
    BIND0("read_line");
    int r = file_next_line(I, AS_FILE(self), out);
    if (r < 0) return false;
    if (r == 0) *out = V_VOID;
    return true;
}

FN(f_lines) {
    BIND0("lines");
    ObjFile *f = AS_FILE(self);
    if (!check_open(I, f, true, false)) return false;
    ObjList *l = list_new(I, 0);
    ROOT(I, V_OBJ(l));
    Value line;
    int r;
    while ((r = file_next_line(I, f, &line)) == 1) list_push(I, l, line);
    UNROOT(I, 1);
    if (r < 0) return false;
    *out = V_OBJ(l);
    return true;
}

FN(f_write) {
    BIND("write", 1, "text");
    ObjStr *s;
    if (!arg_str(I, "write", "text", a[0], &s)) return false;
    ObjFile *f = AS_FILE(self);
    if (!check_open(I, f, false, true)) return false;
    if (s->len > 0 && fwrite(s->chars, 1, s->len, f->fp) != s->len)
        return nya_raise(I, ERR_FILE, "Can't write to '%s' (%s).", f->path->chars,
                         errno ? strerror(errno) : "unknown error");
    *out = V_VOID;
    return true;
}

static bool close_file(Interp *I, ObjFile *f) {
    if (f->closed || !f->fp) return true;
    FILE *fp = f->fp;
    f->fp = NULL;
    f->closed = true;
    if (fclose(fp) != 0)
        return nya_raise(I, ERR_FILE, "Can't finish writing '%s' (%s).", f->path->chars,
                         errno ? strerror(errno) : "unknown error");
    return true;
}

FN(f_close) {
    BIND0("close");
    *out = V_VOID;
    return close_file(I, AS_FILE(self));
}

FN(f_enter) {
    BIND0("enter");
    if (!check_open(I, AS_FILE(self), false, false)) return false;
    *out = self;
    return true;
}

FN(f_leave) {
    BIND("leave", 0, "error");
    *out = V_VOID;
    return close_file(I, AS_FILE(self));
}

void file_methods_init(Interp *I) {
    static const struct {
        const char *name;
        NativeFn fn;
    } m[] = {{"read", f_read}, {"read_line", f_read_line}, {"lines", f_lines},
             {"write", f_write}, {"close", f_close}, {"enter", f_enter}, {"leave", f_leave}};
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++) method_add(I, TY_FILE, m[i].name, m[i].fn);
}
