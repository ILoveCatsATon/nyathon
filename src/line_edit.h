/* Pure line-editing logic for the Linux REPL. No terminal access here, so
 * it is compiled and unit-tested on every platform; the raw-mode glue lives in platform_posix.c. */
#ifndef NYA_LINE_EDIT_H
#define NYA_LINE_EDIT_H

#include <stddef.h>

typedef struct LineEdit {
    char *buf;               /* NUL-terminated text being edited */
    size_t len, cap, cursor; /* byte offsets; cursor is always on a code point boundary */
    char **hist;             /* borrowed: the caller owns the strings and the array */
    int hist_count, hist_pos; /* hist_pos == hist_count means "the line being typed" */
    char *saved;             /* the unsent line, kept while walking the history */
} LineEdit;

typedef enum {
    LE_KEY_CHAR, LE_LEFT, LE_RIGHT, LE_HOME, LE_END, LE_BACKSPACE, LE_DELETE,
    LE_UP, LE_DOWN, LE_KILL_LINE /* ^U */, LE_KILL_END /* ^K */, LE_KILL_WORD /* ^W */,
    LE_ENTER, LE_EOF /* ^D */, LE_CANCEL /* ^C */,
    LE_IGNORE /* an unknown key or escape sequence: consumed, does nothing */
} LeKey;

typedef enum { LE_CONTINUE, LE_DONE, LE_END_OF_INPUT, LE_CANCELLED } LeResult;

void le_init(LineEdit *e, char **hist, int hist_count);
/* utf8/n are used for LE_KEY_CHAR only. */
LeResult le_feed(LineEdit *e, LeKey k, const char *utf8, size_t n);
void le_free(LineEdit *e);
/* Decodes the first key of in[0..n). Returns 1 with *key and *used (bytes consumed; for LE_KEY_CHAR
 * the bytes in[0..used) are the character), or 0 when the bytes are an incomplete sequence (read more). */
int le_decode_keys(const unsigned char *in, size_t n, LeKey *key, size_t *used);


/* Feeds the bytes of in[0..n) key by key until a key ends the line (*res != LE_CONTINUE) or the rest is an
 * incomplete key. Returns the bytes consumed; the caller keeps in[used..n) as pending input (a pasted
 * block arrives in one chunk, so what follows the Enter belongs to the next line). *res is the last result. */
size_t le_feed_bytes(LineEdit *e, const unsigned char *in, size_t n, LeResult *res);
/* History file form of an entry: a newline is stored as backslash + n, a backslash as two backslashes.
 * Both return a malloc'd NUL-terminated string and set *out_n. */
char *le_hist_escape(const char *s, size_t n, size_t *out_n);
char *le_hist_unescape(const char *s, size_t n, size_t *out_n);

#endif
