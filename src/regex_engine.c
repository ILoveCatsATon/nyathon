/* Backtracking regex engine. See regex_engine.h.
 *
 * Pipeline: decode the pattern to code points -> parse to a small AST ->
 * emit an instruction array ({n,m} repeats are expanded) -> run it on a
 * backtracking VM whose choice points live on a malloc'd stack (no C
 * recursion while matching). Only malloc/free are used. */
#include "regex_engine.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define UNSET ((size_t)-1)
#define CP_MAX 0x7FFFFFFFu /* upper bound of "any code point" in ranges */
#define GEN_WORK_LIMIT 1000000L
#define RX_MAX_GROUPS 10000          /* capturing groups; keeps the duplicate-name scan cheap */
#define RX_MAX_PATTERN (4 * RX_MAX_PROGRAM) /* code points / AST nodes, checked before codegen */

/* ---------- UTF-8 ---------- */

static int cont(unsigned char c) { return (c & 0xC0) == 0x80; }

/* Decode the code point at s[pos]; returns its byte length (>= 1). An
 * invalid byte is one code point of its own (value 0x110000 + byte). */
static int dec(const char *s, size_t len, size_t pos, uint32_t *cp) {
    unsigned char c = (unsigned char)s[pos];
    size_t left = len - pos;
    if (c < 0x80) { *cp = c; return 1; }
    if (c >= 0xC2 && c <= 0xDF && left >= 2 && cont((unsigned char)s[pos + 1])) {
        *cp = (uint32_t)(c & 0x1F) << 6 | ((unsigned char)s[pos + 1] & 0x3F);
        return 2;
    }
    if (c >= 0xE0 && c <= 0xEF && left >= 3) {
        unsigned char b1 = (unsigned char)s[pos + 1], b2 = (unsigned char)s[pos + 2];
        if (cont(b1) && cont(b2) && !(c == 0xE0 && b1 < 0xA0) && !(c == 0xED && b1 >= 0xA0)) {
            *cp = (uint32_t)(c & 0x0F) << 12 | (uint32_t)(b1 & 0x3F) << 6 | (b2 & 0x3F);
            return 3;
        }
    }
    if (c >= 0xF0 && c <= 0xF4 && left >= 4) {
        unsigned char b1 = (unsigned char)s[pos + 1], b2 = (unsigned char)s[pos + 2],
                      b3 = (unsigned char)s[pos + 3];
        if (cont(b1) && cont(b2) && cont(b3) && !(c == 0xF0 && b1 < 0x90) &&
            !(c == 0xF4 && b1 >= 0x90)) {
            *cp = (uint32_t)(c & 0x07) << 18 | (uint32_t)(b1 & 0x3F) << 12 |
                  (uint32_t)(b2 & 0x3F) << 6 | (b3 & 0x3F);
            return 4;
        }
    }
    *cp = 0x110000u + c;
    return 1;
}

static int enc(uint32_t cp, char *out) {
    if (cp >= 0x110000u) { out[0] = '?'; return 1; }
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | cp >> 6);
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | cp >> 12);
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | cp >> 18);
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* ---------- program ---------- */

enum { OP_CHAR, OP_ANY, OP_CLASS, OP_SPLIT, OP_JMP, OP_SAVE, OP_BOL, OP_EOL, OP_WORDB,
       OP_NWORDB, OP_MARK, OP_PROGRESS, OP_MATCH };

typedef struct { int op, x, y; } Inst;
typedef struct { int off, n, neg, icase; } Class;
typedef struct { uint32_t lo, hi; } Range;

struct Regex {
    Inst *prog;
    int nprog, capprog;
    Class *classes;
    int nclasses, capclasses;
    Range *ranges;
    int nranges, capranges;
    int ngroups;
    int nregs;
    char **names; /* index 0..ngroups, NULL = unnamed */
    int capnames;
    int flags;
    int first; /* first byte every match starts with, -1 = unknown */
};

/* ---------- AST ---------- */

enum { N_EMPTY, N_CHAR, N_ANY, N_CLASS, N_BOL, N_EOL, N_WORDB, N_NWORDB, N_GROUP, N_CAT, N_ALT, N_REPEAT };

typedef struct {
    int type;
    uint32_t cp;      /* N_CHAR */
    int a, b;         /* N_CLASS: class index; N_GROUP: capture index or -1; N_REPEAT: min, max (-1 = inf) */
    int lazy;
    int child;        /* N_GROUP, N_REPEAT */
    int *kids;        /* N_CAT, N_ALT */
    int nkids, capkids;
    int nullable;     /* -1 unknown */
} Node;

typedef struct {
    const uint32_t *p;
    int n, i;
    Regex *re;
    Node *nodes;
    int nn, capn;
    int failed;
    char *err;
    size_t errlen;
    int *err_pos;
    int icase, multiline, dotall;
    long work;
} Ctx;


static void fail(Ctx *c, int pos, const char *fmt, ...) {
    if (c->failed) return;
    c->failed = 1;
    if (c->err_pos) *c->err_pos = pos;
    if (c->err && c->errlen) {
        size_t cap = c->errlen < 201 ? c->errlen : 201;
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(c->err, cap, fmt, ap);
        va_end(ap);
    }
}


static int new_node(Ctx *c, int type) {
    if (c->nn >= RX_MAX_PATTERN) { fail(c, 0, "The pattern is too big"); return -1; }
    if (c->nn == c->capn) {
        int nc = c->capn ? c->capn * 2 : 32;
        Node *nn = realloc(c->nodes, (size_t)nc * sizeof(Node));
        if (!nn) { fail(c, 0, "Out of memory"); return -1; }
        c->nodes = nn;
        c->capn = nc;
    }
    Node *n = &c->nodes[c->nn];
    memset(n, 0, sizeof *n);
    n->type = type;
    n->nullable = -1;
    n->child = -1;
    n->a = -1;
    return c->nn++;
}

static void add_kid(Ctx *c, int parent, int kid) {
    Node *n = &c->nodes[parent];
    if (n->nkids == n->capkids) {
        int nc = n->capkids ? n->capkids * 2 : 4;
        int *k = realloc(n->kids, (size_t)nc * sizeof(int));
        if (!k) { fail(c, 0, "Out of memory"); return; }
        n->kids = k;
        n->capkids = nc;
    }
    n->kids[n->nkids++] = kid;
}

static int add_range(Ctx *c, uint32_t lo, uint32_t hi) {
    Regex *re = c->re;
    if (re->nranges == re->capranges) {
        int nc = re->capranges ? re->capranges * 2 : 32;
        Range *r = realloc(re->ranges, (size_t)nc * sizeof(Range));
        if (!r) { fail(c, 0, "Out of memory"); return 0; }
        re->ranges = r;
        re->capranges = nc;
    }
    re->ranges[re->nranges].lo = lo;
    re->ranges[re->nranges].hi = hi;
    re->nranges++;
    return 1;
}

static int add_class(Ctx *c, int off, int neg) {
    Regex *re = c->re;
    if (re->nclasses == re->capclasses) {
        int nc = re->capclasses ? re->capclasses * 2 : 8;
        Class *k = realloc(re->classes, (size_t)nc * sizeof(Class));
        if (!k) { fail(c, 0, "Out of memory"); return -1; }
        re->classes = k;
        re->capclasses = nc;
    }
    Class *k = &re->classes[re->nclasses];
    k->off = off;
    k->n = re->nranges - off;
    k->neg = neg;
    k->icase = c->icase;
    return re->nclasses++;
}

/* Predefined sets, sorted. */
static const Range SET_D[] = {{'0', '9'}};
static const Range SET_W[] = {{'0', '9'}, {'A', 'Z'}, {'_', '_'}, {'a', 'z'}};
static const Range SET_S[] = {{'\t', '\r'}, {' ', ' '}};

/* Add set `ch` (d w s) or its complement (D W S) to the range list. */
static void add_set(Ctx *c, uint32_t ch) {
    const Range *s;
    int n;
    switch (ch | 0x20) {
    case 'd': s = SET_D; n = 1; break;
    case 'w': s = SET_W; n = 4; break;
    default: s = SET_S; n = 2; break;
    }
    if (ch >= 'a') {
        for (int i = 0; i < n; i++) add_range(c, s[i].lo, s[i].hi);
    } else {
        uint32_t next = 0;
        for (int i = 0; i < n; i++) {
            if (s[i].lo > next) add_range(c, next, s[i].lo - 1);
            next = s[i].hi + 1;
        }
        add_range(c, next, CP_MAX);
    }
}

static int is_alnum_cp(uint32_t ch) {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z');
}

static void unknown_escape(Ctx *c, int pos, uint32_t ch) {
    char b[8];
    int k = enc(ch, b);
    b[k] = 0;
    fail(c, pos, "Unknown escape '\\%s'", b);
}

/* Parse the character after a backslash (c->i is at the backslash). Fills
 * *cp for a single character, or sets *is_set (d w s D W S) with ch in
 * *cp. Returns 0 on error. in_class selects \b = backspace. */
static int parse_escape(Ctx *c, int in_class, uint32_t *cp, int *is_set, int *special) {
    int bs = c->i;
    *is_set = 0;
    *special = 0;
    if (bs + 1 >= c->n) { fail(c, bs, "A pattern can't end with a lone '\\'"); return 0; }
    uint32_t ch = c->p[bs + 1];
    c->i = bs + 2;
    switch (ch) {
    case 'd': case 'w': case 's': case 'D': case 'W': case 'S':
        *is_set = 1; *cp = ch; return 1;
    case 'n': *cp = '\n'; return 1;
    case 't': *cp = '\t'; return 1;
    case 'r': *cp = '\r'; return 1;
    case 'f': *cp = '\f'; return 1;
    case 'v': *cp = '\v'; return 1;
    case 'b':
        if (in_class) { *cp = 8; return 1; }
        *special = 1; *cp = 'b'; return 1;
    case 'B':
        if (!in_class) { *special = 1; *cp = 'B'; return 1; }
        break;
    default:
        break;
    }
    if (ch >= '1' && ch <= '9' && !in_class) {
        fail(c, bs, "Backreferences like \\1 aren't supported");
        return 0;
    }
    if (is_alnum_cp(ch)) { unknown_escape(c, bs, ch); return 0; }
    *cp = ch;
    return 1;
}

static int parse_class(Ctx *c) {
    int start = c->i;
    c->i++;
    int neg = 0;
    if (c->i < c->n && c->p[c->i] == '^') { neg = 1; c->i++; }
    int off = c->re->nranges;
    int first = 1;
    for (;;) {
        if (c->failed) return -1;
        if (c->i >= c->n) { fail(c, start, "Missing ']' to close the character class"); return -1; }
        uint32_t ch = c->p[c->i];
        if (ch == ']' && !first) { c->i++; break; }
        first = 0;
        int item = c->i;
        uint32_t lo;
        int is_set = 0, special = 0;
        if (ch == '\\') {
            if (c->i + 1 >= c->n) { fail(c, start, "Missing ']' to close the character class"); return -1; }
            if (!parse_escape(c, 1, &lo, &is_set, &special)) return -1;
            if (is_set) { add_set(c, lo); continue; }
        } else {
            lo = ch;
            c->i++;
        }
        if (c->i + 1 < c->n && c->p[c->i] == '-' && c->p[c->i + 1] != ']') {
            c->i++;
            uint32_t hi;
            if (c->p[c->i] == '\\') {
                if (c->i + 1 >= c->n) { fail(c, start, "Missing ']' to close the character class"); return -1; }
                int s2, sp2;
                int epos = c->i;
                if (!parse_escape(c, 1, &hi, &s2, &sp2)) return -1;
                if (s2) { fail(c, epos, "Bad character range"); return -1; }
            } else {
                hi = c->p[c->i++];
            }
            if (hi < lo) {
                char a[8], b[8];
                a[enc(lo, a)] = 0;
                b[enc(hi, b)] = 0;
                fail(c, item, "Bad character range '%s-%s'", a, b);
                return -1;
            }
            add_range(c, lo, hi);
        } else {
            add_range(c, lo, lo);
        }
    }
    int k = add_class(c, off, neg);
    if (k < 0) return -1;
    int nd = new_node(c, N_CLASS);
    if (nd < 0) return -1;
    c->nodes[nd].a = k;
    return nd;
}

/* At c->i == '{': try to read a quantifier. Returns 1 and fills min/max and
 * *end (index after '}'), 0 when it is not a quantifier (then '{' is a
 * literal), -1 on error. */
static int parse_braces(Ctx *c, int *min, int *max, int *end) {
    int i = c->i + 1;
    long a = 0, b = -1;
    int nd = 0;
    while (i < c->n && c->p[i] >= '0' && c->p[i] <= '9') {
        if (a < 100000000L) a = a * 10 + (long)(c->p[i] - '0');
        i++;
        nd++;
    }
    if (nd == 0) return 0;
    if (i < c->n && c->p[i] == '}') {
        b = a;
    } else if (i < c->n && c->p[i] == ',') {
        i++;
        int md = 0;
        long v = 0;
        while (i < c->n && c->p[i] >= '0' && c->p[i] <= '9') {
            if (v < 100000000L) v = v * 10 + (long)(c->p[i] - '0');
            i++;
            md++;
        }
        if (i >= c->n || c->p[i] != '}') return 0;
        b = md ? v : -1;
    } else {
        return 0;
    }
    *end = i + 1;
    if (a > RX_MAX_REPEAT || b > RX_MAX_REPEAT) {
        char txt[80];
        int len = 0;
        for (int k = c->i; k < *end && len < 70; k++) {
            char e[8];
            int m = enc(c->p[k], e);
            for (int q = 0; q < m && len < 70; q++) txt[len++] = e[q];
        }
        txt[len] = 0;
        fail(c, c->i, "Repeat count over %d in '%s'", RX_MAX_REPEAT, txt);
        return -1;
    }
    if (b >= 0 && b < a) {
        char txt[80];
        int len = 0;
        for (int k = c->i; k < *end && len < 70; k++) txt[len++] = (char)c->p[k];
        txt[len] = 0;
        fail(c, c->i, "Bad repeat range '%s'", txt);
        return -1;
    }
    *min = (int)a;
    *max = (int)b;
    return 1;
}

/* Is there a quantifier at c->i? Returns 1 + fills, 0 none, -1 error. */
static int peek_quant(Ctx *c, int *min, int *max, int *end) {
    if (c->i >= c->n) return 0;
    uint32_t ch = c->p[c->i];
    if (ch == '*') { *min = 0; *max = -1; *end = c->i + 1; return 1; }
    if (ch == '+') { *min = 1; *max = -1; *end = c->i + 1; return 1; }
    if (ch == '?') { *min = 0; *max = 1; *end = c->i + 1; return 1; }
    if (ch == '{') return parse_braces(c, min, max, end);
    return 0;
}

static int parse_alt(Ctx *c, int depth);

static char *parse_name(Ctx *c, int open) {
    /* c->i is just after '<'; reads NAME '>' into a malloc'd string */
    int s = c->i, k = 0;
    while (c->i < c->n && c->p[c->i] != '>') {
        uint32_t ch = c->p[c->i];
        int alpha = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_';
        int digit = ch >= '0' && ch <= '9';
        if (!(alpha || (digit && k > 0))) break;
        k++;
        c->i++;
    }
    if (c->i >= c->n || c->p[c->i] != '>' || k == 0) { fail(c, open, "Bad group name"); return NULL; }
    char *out = malloc((size_t)k + 1);
    if (!out) { fail(c, open, "Out of memory"); return NULL; }
    for (int j = 0; j < k; j++) out[j] = (char)c->p[s + j];
    out[k] = 0;
    c->i++; /* '>' */
    return out;
}

static int parse_group(Ctx *c, int depth) {
    int open = c->i;
    if (depth + 1 > RX_MAX_NEST) {
        fail(c, open, "The pattern is nested too deeply (more than %d groups inside each other)", RX_MAX_NEST);
        return -1;
    }
    c->i++;
    int capture = -1;
    char *name = NULL;
    int has_name = 0, plain_group = 0;
    if (c->i < c->n && c->p[c->i] == '?') {
        uint32_t a = c->i + 1 < c->n ? c->p[c->i + 1] : 0;
        uint32_t b = c->i + 2 < c->n ? c->p[c->i + 2] : 0;
        if (a == ':') {
            plain_group = 1;
            c->i += 2;
        } else if (a == '=' || a == '!' || (a == '<' && (b == '=' || b == '!'))) {
            fail(c, open, "Look-ahead and look-behind aren't supported");
            return -1;
        } else if (a == '<') {
            c->i += 2;
            if (!(name = parse_name(c, open))) return -1;
            has_name = 1;
        } else if (a == 'P' && b == '<') {
            c->i += 3;
            if (!(name = parse_name(c, open))) return -1;
            has_name = 1;
        } else if (a == 'P' && b == '=') {
            fail(c, open, "Backreferences like \\1 aren't supported");
            return -1;
        } else {
            fail(c, open, "Bad group syntax");
            return -1;
        }
    }
    if (!plain_group && c->re->ngroups >= RX_MAX_GROUPS) {
        free(name);
        fail(c, open, "The pattern is too big");
        return -1;
    }
    if (has_name) {
        for (int g = 1; g <= c->re->ngroups; g++)
            if (c->re->names[g] && strcmp(c->re->names[g], name) == 0) {
                fail(c, open, "Group name '%s' is used twice", name);
                free(name);
                return -1;
            }
    }
    if (!plain_group) {
        /* capturing group (plain or named) */
        capture = ++c->re->ngroups;
        if (capture >= c->re->capnames) {
            int nc = c->re->capnames ? c->re->capnames * 2 : 8;
            char **nm = realloc(c->re->names, (size_t)nc * sizeof(char *));
            if (!nm) { free(name); fail(c, open, "Out of memory"); return -1; }
            for (int k = c->re->capnames; k < nc; k++) nm[k] = NULL;
            c->re->names = nm;
            c->re->capnames = nc;
        }
        c->re->names[capture] = name; /* NULL when unnamed; the Regex owns it now */
    }
    int body = parse_alt(c, depth + 1);
    if (body < 0) return -1;
    if (c->i >= c->n || c->p[c->i] != ')') {
        fail(c, open, "Missing ')' to close the group");
        return -1;
    }
    c->i++;
    int g = new_node(c, N_GROUP);
    if (g < 0) return -1;
    c->nodes[g].a = capture;
    c->nodes[g].child = body;
    return g;
}

static int parse_atom(Ctx *c, int depth) {
    uint32_t ch = c->p[c->i];
    int nd;
    switch (ch) {
    case '(':
        return parse_group(c, depth);
    case '[':
        return parse_class(c);
    case '.':
        c->i++;
        return new_node(c, N_ANY);
    case '^':
        c->i++;
        return new_node(c, N_BOL);
    case '$':
        c->i++;
        return new_node(c, N_EOL);
    case '\\': {
        uint32_t cp;
        int is_set, special;
        if (!parse_escape(c, 0, &cp, &is_set, &special)) return -1;
        if (is_set) {
            int off = c->re->nranges;
            int neg = 0;
            if (cp < 'a') { cp = cp | 0x20; neg = 1; }
            add_set(c, cp);
            int k = add_class(c, off, neg);
            if (k < 0) return -1;
            nd = new_node(c, N_CLASS);
            if (nd >= 0) c->nodes[nd].a = k;
            return nd;
        }
        if (special) return new_node(c, cp == 'b' ? N_WORDB : N_NWORDB);
        nd = new_node(c, N_CHAR);
        if (nd >= 0) c->nodes[nd].cp = cp;
        return nd;
    }
    case '*': case '+': case '?': {
        char b[2] = {(char)ch, 0};
        fail(c, c->i, "Nothing to repeat before '%s'", b);
        return -1;
    }
    case '{': {
        int mn, mx, end;
        int q = parse_braces(c, &mn, &mx, &end);
        if (q < 0) return -1;
        if (q == 1) { fail(c, c->i, "Nothing to repeat before '{'"); return -1; }
        break;
    }
    default:
        break;
    }
    c->i++;
    nd = new_node(c, N_CHAR);
    if (nd >= 0) c->nodes[nd].cp = ch;
    return nd;
}

static int parse_cat(Ctx *c, int depth) {
    int cat = new_node(c, N_CAT);
    if (cat < 0) return -1;
    while (c->i < c->n && !c->failed) {
        uint32_t ch = c->p[c->i];
        if (ch == '|') break;
        if (ch == ')') {
            if (depth > 0) break;
            fail(c, c->i, "Unexpected ')'");
            return -1;
        }
        int atom = parse_atom(c, depth);
        if (atom < 0) return -1;
        int mn, mx, end;
        int q = peek_quant(c, &mn, &mx, &end);
        if (q < 0) return -1;
        if (q == 1) {
            c->i = end;
            int lazy = 0;
            if (c->i < c->n && c->p[c->i] == '?') { lazy = 1; c->i++; }
            int rep = new_node(c, N_REPEAT);
            if (rep < 0) return -1;
            c->nodes[rep].a = mn;
            c->nodes[rep].b = mx;
            c->nodes[rep].lazy = lazy;
            c->nodes[rep].child = atom;
            atom = rep;
            /* a second quantifier right after is an error */
            int q2 = peek_quant(c, &mn, &mx, &end);
            if (q2 < 0) return -1;
            if (q2 == 1) {
                char b[2] = {(char)c->p[c->i], 0};
                fail(c, c->i, "Nothing to repeat before '%s'", b);
                return -1;
            }
        }
        add_kid(c, cat, atom);
    }
    return cat;
}

static int parse_alt(Ctx *c, int depth) {
    int first = parse_cat(c, depth);
    if (first < 0) return -1;
    if (c->i >= c->n || c->p[c->i] != '|') return first;
    int alt = new_node(c, N_ALT);
    if (alt < 0) return -1;
    add_kid(c, alt, first);
    while (c->i < c->n && c->p[c->i] == '|' && !c->failed) {
        c->i++;
        int k = parse_cat(c, depth);
        if (k < 0) return -1;
        add_kid(c, alt, k);
    }
    return alt;
}

/* ---------- code generation ---------- */

static int nullable(Ctx *c, int n) {
    Node *nd = &c->nodes[n];
    if (nd->nullable >= 0) return nd->nullable;
    int r = 0;
    switch (nd->type) {
    case N_CHAR: case N_ANY: case N_CLASS: r = 0; break;
    case N_GROUP: r = nullable(c, nd->child); break;
    case N_CAT:
        r = 1;
        for (int i = 0; i < nd->nkids && r; i++) r = nullable(c, nd->kids[i]);
        break;
    case N_ALT:
        for (int i = 0; i < nd->nkids && !r; i++) r = nullable(c, nd->kids[i]);
        break;
    case N_REPEAT: r = nd->a == 0 || nullable(c, nd->child); break;
    default: r = 1; break; /* empty, assertions */
    }
    nd = &c->nodes[n];
    nd->nullable = r;
    return r;
}

static int emit(Ctx *c, int op, int x, int y) {
    Regex *re = c->re;
    if (c->failed) return -1;
    if (re->nprog >= RX_MAX_PROGRAM) {
        fail(c, 0, "The pattern is too big");
        return -1;
    }
    if (re->nprog == re->capprog) {
        int nc = re->capprog ? re->capprog * 2 : 64;
        Inst *p = realloc(re->prog, (size_t)nc * sizeof(Inst));
        if (!p) { fail(c, 0, "Out of memory"); return -1; }
        re->prog = p;
        re->capprog = nc;
    }
    re->prog[re->nprog].op = op;
    re->prog[re->nprog].x = x;
    re->prog[re->nprog].y = y;
    return re->nprog++;
}

static void patch_x(Ctx *c, int at, int v) { if (at >= 0 && !c->failed) c->re->prog[at].x = v; }
static void patch_y(Ctx *c, int at, int v) { if (at >= 0 && !c->failed) c->re->prog[at].y = v; }

static void gen(Ctx *c, int n);

static void gen_repeat(Ctx *c, int n) {
    Node nd = c->nodes[n]; /* copy: c->nodes does not move during gen, but be safe */
    int mn = nd.a, mx = nd.b;
    for (int i = 0; i < mn && !c->failed; i++) gen(c, nd.child);
    if (c->failed) return;
    if (mx < 0) {
        int need_mark = nullable(c, nd.child);
        int reg = 0;
        if (need_mark) reg = 2 * (c->re->ngroups + 1) + c->re->nregs++;
        int l1 = emit(c, OP_SPLIT, 0, 0);
        int l2 = c->re->nprog;
        if (need_mark) emit(c, OP_MARK, reg, 0);
        gen(c, nd.child);
        int prog = -1;
        if (need_mark) prog = emit(c, OP_PROGRESS, reg, 0);
        emit(c, OP_JMP, l1, 0);
        int end = c->re->nprog;
        if (nd.lazy) { patch_x(c, l1, end); patch_y(c, l1, l2); }
        else { patch_x(c, l1, l2); patch_y(c, l1, end); }
        patch_y(c, prog, end);
    } else if (mx > mn) {
        int k = mx - mn;
        int *splits = malloc((size_t)k * sizeof(int));
        if (!splits) { fail(c, 0, "Out of memory"); return; }
        for (int i = 0; i < k && !c->failed; i++) {
            splits[i] = emit(c, OP_SPLIT, 0, 0);
            gen(c, nd.child);
        }
        int end = c->re->nprog;
        for (int i = 0; i < k && !c->failed; i++) {
            int next = splits[i] + 1;
            if (nd.lazy) { patch_x(c, splits[i], end); patch_y(c, splits[i], next); }
            else { patch_x(c, splits[i], next); patch_y(c, splits[i], end); }
        }
        free(splits);
    }
}

static void gen(Ctx *c, int n) {
    if (c->failed) return;
    if (++c->work > GEN_WORK_LIMIT) { fail(c, 0, "The pattern is too big"); return; }
    Node *nd = &c->nodes[n];
    switch (nd->type) {
    case N_EMPTY: break;
    case N_CHAR: {
        uint32_t cp = nd->cp;
        int fold = 0;
        if (c->icase && ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z'))) {
            cp |= 0x20;
            fold = 1;
        }
        emit(c, OP_CHAR, (int)cp, fold);
        break;
    }
    case N_ANY: emit(c, OP_ANY, c->dotall, 0); break;
    case N_CLASS: emit(c, OP_CLASS, nd->a, 0); break;
    case N_BOL: emit(c, OP_BOL, c->multiline, 0); break;
    case N_EOL: emit(c, OP_EOL, c->multiline, 0); break;
    case N_WORDB: emit(c, OP_WORDB, 0, 0); break;
    case N_NWORDB: emit(c, OP_NWORDB, 0, 0); break;
    case N_GROUP: {
        int child = nd->child, cap = nd->a;
        if (cap >= 0) emit(c, OP_SAVE, 2 * cap, 0);
        gen(c, child);
        if (cap >= 0) emit(c, OP_SAVE, 2 * cap + 1, 0);
        break;
    }
    case N_CAT: {
        int nk = nd->nkids;
        for (int i = 0; i < nk && !c->failed; i++) gen(c, c->nodes[n].kids[i]);
        break;
    }
    case N_ALT: {
        int nk = nd->nkids;
        int *jmps = malloc((size_t)nk * sizeof(int));
        if (!jmps) { fail(c, 0, "Out of memory"); return; }
        for (int i = 0; i < nk && !c->failed; i++) {
            int split = -1;
            if (i < nk - 1) split = emit(c, OP_SPLIT, 0, 0);
            if (split >= 0) patch_x(c, split, c->re->nprog);
            gen(c, c->nodes[n].kids[i]);
            if (i < nk - 1) {
                jmps[i] = emit(c, OP_JMP, 0, 0);
                patch_y(c, split, c->re->nprog);
            }
        }
        for (int i = 0; i < nk - 1 && !c->failed; i++) patch_x(c, jmps[i], c->re->nprog);
        free(jmps);
        break;
    }
    case N_REPEAT: gen_repeat(c, n); break;
    }
}

/* ---------- public: compile / free / groups ---------- */

void regex_free(Regex *re) {
    if (!re) return;
    if (re->names) {
        for (int i = 0; i < re->capnames; i++) free(re->names[i]);
        free(re->names);
    }
    free(re->prog);
    free(re->classes);
    free(re->ranges);
    free(re);
}

Regex *regex_compile(const char *pat, size_t len, int flags, char *err, size_t errlen, int *err_pos) {
    Ctx c;
    memset(&c, 0, sizeof c);
    c.err = err;
    c.errlen = errlen;
    c.err_pos = err_pos;
    if (err && errlen) err[0] = 0;
    if (err_pos) *err_pos = 0;
    c.icase = (flags & RX_IGNORE_CASE) != 0;
    c.multiline = (flags & RX_MULTILINE) != 0;
    c.dotall = (flags & RX_DOTALL) != 0;
    Regex *re = calloc(1, sizeof *re);
    if (!re) { fail(&c, 0, "Out of memory"); return NULL; }
    re->flags = flags;
    re->first = -1;
    c.re = re;

    if (len > RX_MAX_PATTERN) { fail(&c, 0, "The pattern is too big"); regex_free(re); return NULL; }
    uint32_t *cps = malloc((len + 1) * sizeof(uint32_t));
    if (!cps) { fail(&c, 0, "Out of memory"); regex_free(re); return NULL; }
    int ncp = 0;
    for (size_t i = 0; i < len;) {
        uint32_t cp;
        i += (size_t)dec(pat, len, i, &cp);
        cps[ncp++] = cp;
    }
    c.p = cps;
    c.n = ncp;

    int root = parse_alt(&c, 0);
    if (!c.failed && root >= 0) {
        gen(&c, root);
        emit(&c, OP_MATCH, 0, 0);
    }
    free(cps);
    for (int i = 0; i < c.nn; i++) free(c.nodes[i].kids);
    free(c.nodes);
    if (c.failed) {
        regex_free(re);
        return NULL;
    }
    /* first-byte prefilter: a program that starts (after group saves) with a
     * plain ASCII literal can only match where that byte is. */
    for (int i = 0; i < re->nprog; i++) {
        Inst *in = &re->prog[i];
        if (in->op == OP_SAVE) continue;
        if (in->op == OP_CHAR && !in->y && in->x < 0x80) re->first = in->x;
        break;
    }
    return re;
}

int regex_groups(const Regex *re) { return re->ngroups; }

const char *regex_group_name(const Regex *re, int i) {
    if (i < 1 || i > re->ngroups) return NULL;
    return re->names[i];
}

int regex_group_index(const Regex *re, const char *name) {
    for (int i = 1; i <= re->ngroups; i++)
        if (re->names[i] && strcmp(re->names[i], name) == 0) return i;
    return -1;
}

/* ---------- matcher ---------- */

typedef struct {
    int undo; /* 1 = restore reg[idx] = val; 0 = choice point (pc = idx, pos = val) */
    int idx;
    size_t val;
} Frame;

typedef struct {
    Frame *f;
    size_t n, cap;
} Stack;

static int push(Stack *s, int undo, int idx, size_t val) {
    if (s->n == s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 256;
        if (nc > SIZE_MAX / sizeof(Frame)) return 0;
        Frame *nf = realloc(s->f, nc * sizeof(Frame));
        if (!nf) return 0;
        s->f = nf;
        s->cap = nc;
    }
    s->f[s->n].undo = undo;
    s->f[s->n].idx = idx;
    s->f[s->n].val = val;
    s->n++;
    return 1;
}

static int is_word_byte(unsigned char b) {
    return (b >= '0' && b <= '9') || (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || b == '_';
}

static int in_class(const Regex *re, const Class *k, uint32_t cp) {
    int found = 0;
    const Range *r = re->ranges + k->off;
    for (int i = 0; i < k->n && !found; i++) found = cp >= r[i].lo && cp <= r[i].hi;
    if (!found && k->icase) {
        uint32_t alt = 0;
        if (cp >= 'a' && cp <= 'z') alt = cp - 32;
        else if (cp >= 'A' && cp <= 'Z') alt = cp + 32;
        if (alt)
            for (int i = 0; i < k->n && !found; i++) found = alt >= r[i].lo && alt <= r[i].hi;
    }
    return found != k->neg;
}

/* One attempt at `pos0`. regs has ncap + nregs entries. 1/0/-1. */
static int run(const Regex *re, const char *text, size_t len, size_t pos0, int full, size_t noempty_at, size_t *regs,
               int total, Stack *st, long *budget) {

    regs[0] = pos0; /* every other register is UNSET: a failed attempt undoes all its writes */
    st->n = 0;
    int pc = 0;
    size_t pos = pos0;
    long left = *budget;
    const Inst *prog = re->prog;
    for (;;) {
        if (left <= 0) { *budget = 0; return -1; }
        left--;
        const Inst *in = &prog[pc];
        int ok = 1;
        switch (in->op) {
        case OP_CHAR: {
            uint32_t cp;
            if (pos >= len) { ok = 0; break; }
            int n = dec(text, len, pos, &cp);
            if (in->y && cp < 0x80 && ((cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z'))) cp |= 0x20;
            if (cp != (uint32_t)in->x) { ok = 0; break; }
            pos += (size_t)n;
            pc++;
            break;
        }
        case OP_ANY: {
            uint32_t cp;
            if (pos >= len) { ok = 0; break; }
            int n = dec(text, len, pos, &cp);
            if (!in->x && cp == '\n') { ok = 0; break; }
            pos += (size_t)n;
            pc++;
            break;
        }
        case OP_CLASS: {
            uint32_t cp;
            if (pos >= len) { ok = 0; break; }
            int n = dec(text, len, pos, &cp);
            if (!in_class(re, &re->classes[in->x], cp)) { ok = 0; break; }
            pos += (size_t)n;
            pc++;
            break;
        }
        case OP_SPLIT:
            if (!push(st, 0, in->y, pos)) { *budget = left; return -1; }
            pc = in->x;
            break;
        case OP_JMP: pc = in->x; break;
        case OP_SAVE:
        case OP_MARK: {
            int slot = in->x;
            if (!push(st, 1, slot, regs[slot])) { *budget = left; return -1; }
            regs[slot] = pos;
            pc++;
            break;
        }
        case OP_PROGRESS:
            if (regs[in->x] == pos) pc = in->y;
            else pc++;
            break;
        case OP_BOL:
            if (pos == 0 || (in->x && text[pos - 1] == '\n')) pc++;
            else ok = 0;
            break;
        case OP_EOL:
            if (pos == len || (pos + 1 == len && text[pos] == '\n') || (in->x && text[pos] == '\n')) pc++;
            else ok = 0;
            break;
        case OP_WORDB:
        case OP_NWORDB: {
            int a = pos > 0 && is_word_byte((unsigned char)text[pos - 1]);
            int b = pos < len && is_word_byte((unsigned char)text[pos]);
            if ((a != b) == (in->op == OP_WORDB)) pc++;
            else ok = 0;
            break;
        }
        case OP_MATCH:
            if (full && pos != len) { ok = 0; break; }
            if (pos == pos0 && pos0 == noempty_at) { ok = 0; break; }
            regs[1] = pos;
            *budget = left;
            return 1;
        }
        if (!ok) {
            for (;;) {
                if (st->n == 0) { *budget = left; return 0; }
                Frame *f = &st->f[--st->n];
                if (f->undo) {
                    regs[f->idx] = f->val;
                } else {
                    pc = f->idx;
                    pos = f->val;
                    break;
                }
            }
        }
    }
}

int regex_exec(const Regex *re, const char *text, size_t len, size_t start, int mode, size_t *caps,
               long *steps) {
    int noempty = (mode & RX_NOEMPTY) != 0;
    mode &= ~RX_NOEMPTY;
    int ncap = 2 * (re->ngroups + 1);
    int total = ncap + re->nregs;
    size_t *regs = malloc((size_t)total * sizeof(size_t));
    if (!regs) return -1;
    Stack st = {NULL, 0, 0};
    for (int i = 0; i < total; i++) regs[i] = UNSET;
    long budget = *steps;
    int result = 0;
    size_t pos = start;
    if (pos > len) pos = len;
    size_t first = pos;
    for (;;) {
        if (mode == RX_SEARCH && re->first >= 0) {
            const char *hit = pos < len ? memchr(text + pos, re->first, len - pos) : NULL;
            if (!hit) break;
            pos = (size_t)(hit - text);
        }
        int r = run(re, text, len, pos, mode == RX_FULL, noempty ? first : UNSET, regs, total, &st, &budget);
        if (r != 0) { result = r; break; }
        if (mode != RX_SEARCH || pos >= len) break;
        uint32_t cp;
        pos += (size_t)dec(text, len, pos, &cp);
    }
    if (result == 1) memcpy(caps, regs, (size_t)ncap * sizeof(size_t));
    *steps = budget;
    free(st.f);
    free(regs);
    return result;
}
