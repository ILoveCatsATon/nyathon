#include "line_edit.h"

#include <stdlib.h>
#include <string.h>

#define IS_CONT(c) (((unsigned char)(c) & 0xC0) == 0x80)

static void ensure(LineEdit *e, size_t extra) {
    if (e->len + extra + 1 <= e->cap) return;
    size_t cap = e->cap ? e->cap : 64;
    while (cap < e->len + extra + 1) cap *= 2;
    char *p = realloc(e->buf, cap);
    if (!p) abort();
    e->buf = p;
    e->cap = cap;
}

void le_init(LineEdit *e, char **hist, int hist_count) {
    memset(e, 0, sizeof *e);
    e->hist = hist;
    e->hist_count = hist_count;
    e->hist_pos = hist_count;
    ensure(e, 0);
    e->buf[0] = 0;
}

void le_free(LineEdit *e) {
    free(e->buf);
    free(e->saved);
    e->buf = NULL;
    e->saved = NULL;
    e->len = e->cap = e->cursor = 0;
}

static void erase(LineEdit *e, size_t from, size_t to) {
    memmove(e->buf + from, e->buf + to, e->len - to + 1);
    e->len -= to - from;
    if (e->cursor > to) e->cursor -= to - from;
    else if (e->cursor > from) e->cursor = from;
}

static size_t prev_pos(const LineEdit *e, size_t p) {
    if (p == 0) return 0;
    p--;
    while (p > 0 && IS_CONT(e->buf[p])) p--;
    return p;
}

static size_t next_pos(const LineEdit *e, size_t p) {
    if (p >= e->len) return e->len;
    p++;
    while (p < e->len && IS_CONT(e->buf[p])) p++;
    return p;
}

static void set_text(LineEdit *e, const char *s) {
    size_t n = strlen(s);
    e->len = 0;
    ensure(e, n);
    memcpy(e->buf, s, n + 1);
    e->len = e->cursor = n;
}

LeResult le_feed(LineEdit *e, LeKey k, const char *utf8, size_t n) {
    switch (k) {
    case LE_KEY_CHAR:
        if (!utf8 || n == 0) break;
        ensure(e, n);
        memmove(e->buf + e->cursor + n, e->buf + e->cursor, e->len - e->cursor + 1);
        memcpy(e->buf + e->cursor, utf8, n);
        e->len += n;
        e->cursor += n;
        break;
    case LE_LEFT: e->cursor = prev_pos(e, e->cursor); break;
    case LE_RIGHT: e->cursor = next_pos(e, e->cursor); break;
    case LE_HOME: e->cursor = 0; break;
    case LE_END: e->cursor = e->len; break;
    case LE_BACKSPACE:
        if (e->cursor > 0) erase(e, prev_pos(e, e->cursor), e->cursor);
        break;
    case LE_DELETE:
        if (e->cursor < e->len) erase(e, e->cursor, next_pos(e, e->cursor));
        break;
    case LE_UP:
        if (e->hist_pos > 0) {
            if (e->hist_pos == e->hist_count) {
                free(e->saved);
                e->saved = malloc(e->len + 1);
                if (!e->saved) abort();
                memcpy(e->saved, e->buf, e->len + 1);
            }
            e->hist_pos--;
            set_text(e, e->hist[e->hist_pos]);
        }
        break;
    case LE_DOWN:
        if (e->hist_pos < e->hist_count) {
            e->hist_pos++;
            set_text(e, e->hist_pos == e->hist_count ? (e->saved ? e->saved : "") : e->hist[e->hist_pos]);
        }
        break;
    case LE_KILL_LINE: erase(e, 0, e->cursor); break;
    case LE_KILL_END: erase(e, e->cursor, e->len); break;
    case LE_KILL_WORD: {
        size_t p = e->cursor;
        while (p > 0 && e->buf[p - 1] == ' ') p--;
        while (p > 0 && e->buf[p - 1] != ' ') p--;
        erase(e, p, e->cursor);
        break;
    }
    case LE_ENTER: return LE_DONE;
    case LE_EOF:
        if (e->len == 0) return LE_END_OF_INPUT;
        if (e->cursor < e->len) erase(e, e->cursor, next_pos(e, e->cursor));
        break;
    case LE_CANCEL: return LE_CANCELLED;
    case LE_IGNORE: break;
    }
    return LE_CONTINUE;
}

int le_decode_keys(const unsigned char *in, size_t n, LeKey *key, size_t *used) {
    if (n == 0) return 0;
    unsigned char c = in[0];
    *used = 1;
    if (c == 0x1b) {
        if (n < 2) return 0;
        if (in[1] != '[' && in[1] != 'O') { /* Alt+key or a stray ESC: eat just the ESC */
            *key = LE_IGNORE;
            return 1;
        }
        size_t i = 2;
        int num = 0;
        while (i < n && in[i] >= 0x20 && in[i] <= 0x3f) { /* parameter and intermediate bytes */
            if (in[i] >= '0' && in[i] <= '9' && num < 1000) num = num * 10 + (in[i] - '0');
            i++;
        }
        if (i >= n) return 0;
        unsigned char f = in[i];
        *used = i + 1;
        *key = LE_IGNORE;
        switch (f) {
        case 'A': *key = LE_UP; break;
        case 'B': *key = LE_DOWN; break;
        case 'C': *key = LE_RIGHT; break;
        case 'D': *key = LE_LEFT; break;
        case 'H': *key = LE_HOME; break;
        case 'F': *key = LE_END; break;
        case '~':
            if (num == 1 || num == 7) *key = LE_HOME;
            else if (num == 4 || num == 8) *key = LE_END;
            else if (num == 3) *key = LE_DELETE;
            break;
        default: break;
        }
        return 1;
    }
    if (c >= 0x80) {
        size_t need = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 0;
        if (need == 0) { /* a stray continuation byte */
            *key = LE_IGNORE;
            return 1;
        }
        if (n < need) return 0;
        for (size_t i = 1; i < need; i++)
            if (!IS_CONT(in[i])) {
                *key = LE_IGNORE;
                return 1;
            }
        *key = LE_KEY_CHAR;
        *used = need;
        return 1;
    }
    switch (c) {
    case 0x01: *key = LE_HOME; break;
    case 0x02: *key = LE_LEFT; break;
    case 0x03: *key = LE_CANCEL; break;
    case 0x04: *key = LE_EOF; break;
    case 0x05: *key = LE_END; break;
    case 0x06: *key = LE_RIGHT; break;
    case 0x08: case 0x7f: *key = LE_BACKSPACE; break;
    case 0x09: *key = LE_KEY_CHAR; break; /* Tab inserts a tab: it is legal indentation */
    case '\r': case '\n': *key = LE_ENTER; break;
    case 0x0b: *key = LE_KILL_END; break;
    case 0x0e: *key = LE_DOWN; break;
    case 0x10: *key = LE_UP; break;
    case 0x15: *key = LE_KILL_LINE; break;
    case 0x17: *key = LE_KILL_WORD; break;
    default: *key = c < 0x20 ? LE_IGNORE : LE_KEY_CHAR; break;
    }
    return 1;
}

size_t le_feed_bytes(LineEdit *e, const unsigned char *in, size_t n, LeResult *res) {
    size_t pos = 0;
    *res = LE_CONTINUE;
    while (pos < n && *res == LE_CONTINUE) {
        LeKey k;
        size_t used;
        if (!le_decode_keys(in + pos, n - pos, &k, &used)) break;
        *res = le_feed(e, k, (const char *)in + pos, used);
        pos += used;
    }
    return pos;
}

char *le_hist_escape(const char *s, size_t n, size_t *out_n) {
    char *o = malloc(n * 2 + 1);
    if (!o) abort();
    size_t m = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\n') {
            o[m++] = '\x5c';
            o[m++] = 'n';
        } else if (s[i] == '\x5c') {
            o[m++] = '\x5c';
            o[m++] = '\x5c';
        } else {
            o[m++] = s[i];
        }
    }
    o[m] = 0;
    *out_n = m;
    return o;
}

char *le_hist_unescape(const char *s, size_t n, size_t *out_n) {
    char *o = malloc(n + 1);
    if (!o) abort();
    size_t m = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\x5c' && i + 1 < n && s[i + 1] == 'n') {
            o[m++] = '\n';
            i++;
        } else if (s[i] == '\x5c' && i + 1 < n && s[i + 1] == '\x5c') {
            o[m++] = '\x5c';
            i++;
        } else {
            o[m++] = s[i];
        }
    }
    o[m] = 0;
    *out_n = m;
    return o;
}
