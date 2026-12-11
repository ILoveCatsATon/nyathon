#include "diag.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "common.h"

void diag_set(Diag *d, const char *kind, const char *file, int line, int col,
              int span, const char *fmt, ...) {
    memset(d, 0, sizeof *d);
    snprintf(d->kind, sizeof d->kind, "%s", kind);
    d->file = file;
    d->line = line;
    d->col = col;
    d->span = span < 1 ? 1 : span;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(d->message, sizeof d->message, fmt, ap);
    va_end(ap);
}

void diag_hint(Diag *d, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(d->hint, sizeof d->hint, fmt, ap);
    va_end(ap);
}

static int is_cont(unsigned char c) { return (c & 0xC0) == 0x80; }

/* Finds the 1-based line; returns false if absent. Strips a trailing '\r'. */
static bool find_line(const char *src, size_t len, int line, const char **start,
                      size_t *n) {
    if (line < 1 || !src) return false;
    size_t i = 0;
    for (int cur = 1; cur < line; cur++) {
        while (i < len && src[i] != '\n') i++;
        if (i >= len) return false;
        i++;
    }
    if (i >= len && line > 1) return false;
    size_t e = i;
    while (e < len && src[e] != '\n') e++;
    if (e > i && src[e - 1] == '\r') e--;
    *start = src + i;
    *n = e - i;
    return true;
}

void diag_print(const Diag *d, const char *source, size_t source_len, FILE *out,
                int format) {
    const char *file = d->file ? d->file : "<unknown>";
    if (format == ERRFMT_JSON) {
        static const char *const stages[] = {"lex", "parse", "resolve", "run", "check"};
        int st = (int)d->stage;
        if (st < 0 || st > DIAG_CHECK) st = 0;
        fputs("{\"file\":", out);
        diag_json_string(out, file);
        fprintf(out, ",\"line\":%d,\"col\":%d,\"span\":%d,\"severity\":\"error\",\"kind\":", d->line,
                d->col, d->span);
        diag_json_string(out, d->kind);
        fputs(",\"message\":", out);
        diag_json_string(out, d->message);
        fputs(",\"hint\":", out);
        diag_json_string(out, d->hint);
        fprintf(out, ",\"stage\":\"%s\"}\n", stages[st]);
        return;
    }
    if (format == ERRFMT_MACHINE) {
        fprintf(out, "%s:%d:%d: error: %s: %s\n", file, d->line, d->col, d->kind,
                d->message);
        if (d->hint[0])
            fprintf(out, "%s:%d:%d: note: %s\n", file, d->line, d->col, d->hint);
        return;
    }
    fprintf(out, "HISS! %s: %s\n", d->kind, d->message);
    if (d->hint[0]) fprintf(out, "  %s\n", d->hint);
    fprintf(out, "\n  File: %s\n  Line: %d\n  Column: %d\n", file, d->line, d->col);

    const char *ls;
    size_t ln;
    if (!find_line(source, source_len, d->line, &ls, &ln)) return;

    Buf text;
    buf_init(&text);
    long caret_off = 0, disp = 0; /* disp = display columns so far */
    int cp = 0;
    for (size_t i = 0; i < ln; i++) {
        unsigned char c = (unsigned char)ls[i];
        if (!is_cont(c)) {
            cp++;
            if (cp == d->col) caret_off = disp;
            disp += c == '\t' ? 4 : 1;
        }
        if (c == '\t') buf_append(&text, "    ", 4);
        else buf_append(&text, &ls[i], 1);
    }
    if (cp < d->col) caret_off = disp + (d->col - cp - 1);
    if (d->col < 1) caret_off = 0;

    char num[32];
    int w = snprintf(num, sizeof num, "%d", d->line);
    fprintf(out, "\n    %s | %s\n", num, text.data ? text.data : "");
    fprintf(out, "    %*s | %*s", w, "", (int)caret_off, "");
    for (int i = 0; i < d->span; i++) fputc('^', out);
    fputc('\n', out);
    buf_free(&text);
}

void diag_json_string(FILE *out, const char *s) {
    fputc('"', out);
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        unsigned char c = *p;
        switch (c) {
        case '"': fputs("\\\"", out); break;
        case '\\': fputs("\\\\", out); break;
        case '\n': fputs("\\n", out); break;
        case '\t': fputs("\\t", out); break;
        case '\r': fputs("\\r", out); break;
        case '\b': fputs("\\b", out); break;
        case '\f': fputs("\\f", out); break;
        default:
            if (c < 0x20) fprintf(out, "\\u%04X", c);
            else fputc(c, out);
        }
    }
    fputc('"', out);
}

void diaglist_init(DiagList *l) { memset(l, 0, sizeof *l); }

void diaglist_add(DiagList *l, const Diag *d, DiagStage stage) {
    if (l->count >= DIAG_CAP) {
        l->dropped++;
        return;
    }
    if (l->count == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 8;
        l->items = realloc(l->items, size_mul((size_t)l->cap, sizeof(Diag)));
        if (!l->items) buf_oom();
    }
    l->items[l->count] = *d;
    l->items[l->count].stage = stage;
    l->count++;
}

void diaglist_sort(DiagList *l) { /* stable insertion sort; the list holds at most DIAG_CAP */
    for (int i = 1; i < l->count; i++) {
        Diag x = l->items[i];
        int j = i - 1;
        while (j >= 0 && (l->items[j].line > x.line ||
                          (l->items[j].line == x.line && l->items[j].col > x.col))) {
            l->items[j + 1] = l->items[j];
            j--;
        }
        l->items[j + 1] = x;
    }
}

void diaglist_print(const DiagList *l, const char *src, size_t len, FILE *out, int format) {
    if (l->count == 0) return;
    static const char *const CAP_MSG = "Stopped after 100 problems. Fix these first.";
    for (int i = 0; i < l->count; i++) {
        if (i > 0 && format == ERRFMT_HUMAN) fputc('\n', out);
        diag_print(&l->items[i], src, len, out, format);
    }
    if (format == ERRFMT_HUMAN && l->count >= 2) fprintf(out, "\n%d problems found.\n", l->count);
    if (l->dropped > 0) {
        const Diag *last = &l->items[l->count - 1];
        const char *file = last->file ? last->file : "<unknown>";
        if (format == ERRFMT_HUMAN) {
            fprintf(out, "(%s)\n", CAP_MSG);
        } else if (format == ERRFMT_MACHINE) {
            fprintf(out, "%s:%d:%d: note: %s\n", file, last->line, last->col, CAP_MSG);
        } else {
            fputs("{\"file\":", out);
            diag_json_string(out, file);
            fprintf(out, ",\"line\":%d,\"col\":%d,\"span\":1,\"severity\":\"note\",\"kind\":\"Note\","
                         "\"message\":", last->line, last->col);
            diag_json_string(out, CAP_MSG);
            fputs(",\"hint\":\"\",\"stage\":\"check\"}\n", out);
        }
    }
}

void diaglist_free(DiagList *l) {
    free(l->items);
    memset(l, 0, sizeof *l);
}

int edit_distance(const char *a, const char *b) {
    /* Optimal string alignment: insert/delete/substitute and adjacent swap, each 1. */
    size_t la = strlen(a), lb = strlen(b);
    int *prev2 = malloc((lb + 1) * sizeof(int));
    int *prev = malloc((lb + 1) * sizeof(int));
    int *cur = malloc((lb + 1) * sizeof(int));
    if (!prev2 || !prev || !cur) {
        fprintf(stderr, "Nyathon: out of memory\n");
        exit(1);
    }
    for (size_t j = 0; j <= lb; j++) prev[j] = (int)j;
    for (size_t i = 1; i <= la; i++) {
        cur[0] = (int)i;
        for (size_t j = 1; j <= lb; j++) {
            int best = prev[j - 1] + (a[i - 1] != b[j - 1]);
            if (prev[j] + 1 < best) best = prev[j] + 1;
            if (cur[j - 1] + 1 < best) best = cur[j - 1] + 1;
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1] &&
                prev2[j - 2] + 1 < best)
                best = prev2[j - 2] + 1;
            cur[j] = best;
        }
        int *t = prev2;
        prev2 = prev;
        prev = cur;
        cur = t;
    }
    int r = prev[lb];
    free(prev2);
    free(prev);
    free(cur);
    return r;
}

const char *closest_name(const char *target, const char **candidates, int n) {
    int limit = (int)(strlen(target) / 3);
    if (limit < 1) limit = 1;
    const char *best = NULL;
    int best_d = 0;
    for (int i = 0; i < n; i++) {
        int dist = edit_distance(target, candidates[i]);
        if (!best || dist < best_d) {
            best = candidates[i];
            best_d = dist;
        }
    }
    return best && best_d <= limit ? best : NULL;
}
