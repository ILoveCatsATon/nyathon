/* Lexer: bytes -> tokens, including INDENT/DEDENT/NEWLINE layout (design section 4). */
#include "lexer.h"

#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "common.h"

#define N(t, s) [t] = s
static const char *const TYPE_NAMES[TOK__COUNT] = {
    N(TOK_EOF, "EOF"), N(TOK_NEWLINE, "NEWLINE"), N(TOK_INDENT, "INDENT"),
    N(TOK_DEDENT, "DEDENT"), N(TOK_NAME, "NAME"), N(TOK_INT, "INT"),
    N(TOK_FLOAT, "FLOAT"), N(TOK_STRING, "STRING"),
    N(TOK_CAT, "CAT"), N(TOK_FIXED, "FIXED"), N(TOK_THINK, "THINK"),
    N(TOK_KITTEN, "KITTEN"), N(TOK_BRING_BACK, "BRING_BACK"), N(TOK_IF, "IF"),
    N(TOK_ELIF, "ELIF"), N(TOK_ELSE, "ELSE"), N(TOK_UNLESS, "UNLESS"),
    N(TOK_WHILE, "WHILE"), N(TOK_UNTIL, "UNTIL"), N(TOK_FOR, "FOR"),
    N(TOK_IN, "IN"), N(TOK_REPEAT, "REPEAT"), N(TOK_SCRATCH, "SCRATCH"),
    N(TOK_LEAP, "LEAP"), N(TOK_NAP, "NAP"), N(TOK_CLAN, "CLAN"),
    N(TOK_BREED, "BREED"), N(TOK_MYSELF, "MYSELF"), N(TOK_ELDER, "ELDER"),
    N(TOK_ADOPT, "ADOPT"), N(TOK_FROM, "FROM"), N(TOK_AS, "AS"),
    N(TOK_INVESTIGATE, "INVESTIGATE"), N(TOK_CATCH, "CATCH"),
    N(TOK_ALWAYS, "ALWAYS"), N(TOK_HISS, "HISS"), N(TOK_INSIST, "INSIST"),
    N(TOK_PRIDE, "PRIDE"), N(TOK_OUTER, "OUTER"), N(TOK_SHOO, "SHOO"),
    N(TOK_WITH, "WITH"), N(TOK_DEFER, "DEFER"), N(TOK_DROP, "DROP"),
    N(TOK_ZOOM, "ZOOM"), N(TOK_WAIT_FOR, "WAIT_FOR"), N(TOK_AND, "AND"),
    N(TOK_OR, "OR"), N(TOK_NOT, "NOT"), N(TOK_IS, "IS"), N(TOK_AWAKE, "AWAKE"),
    N(TOK_ASLEEP, "ASLEEP"), N(TOK_VOID, "VOID"),
    N(TOK_LPAREN, "LPAREN"), N(TOK_RPAREN, "RPAREN"),
    N(TOK_LBRACKET, "LBRACKET"), N(TOK_RBRACKET, "RBRACKET"),
    N(TOK_LBRACE, "LBRACE"), N(TOK_RBRACE, "RBRACE"), N(TOK_COMMA, "COMMA"),
    N(TOK_COLON, "COLON"), N(TOK_SEMICOLON, "SEMICOLON"), N(TOK_DOT, "DOT"),
    N(TOK_AT, "AT"), N(TOK_DOTDOT, "DOTDOT"), N(TOK_DOTDOT_LESS, "DOTDOT_LESS"),
    N(TOK_QUESTION_DOT, "QUESTION_DOT"),
    N(TOK_QUESTION_BRACKET, "QUESTION_BRACKET"),
    N(TOK_QUESTION_QUESTION, "QUESTION_QUESTION"),
    N(TOK_QUESTION_QUESTION_EQUAL, "QUESTION_QUESTION_EQUAL"),
    N(TOK_PIPE_GREATER, "PIPE_GREATER"), N(TOK_FAT_ARROW, "FAT_ARROW"),
    N(TOK_ARROW, "ARROW"), N(TOK_COLON_EQUAL, "COLON_EQUAL"),
    N(TOK_QUESTION, "QUESTION"),
    N(TOK_EQUAL, "EQUAL"), N(TOK_EQUAL_EQUAL, "EQUAL_EQUAL"),
    N(TOK_BANG_EQUAL, "BANG_EQUAL"), N(TOK_LESS, "LESS"),
    N(TOK_GREATER, "GREATER"), N(TOK_LESS_EQUAL, "LESS_EQUAL"),
    N(TOK_GREATER_EQUAL, "GREATER_EQUAL"), N(TOK_PLUS, "PLUS"),
    N(TOK_MINUS, "MINUS"), N(TOK_STAR, "STAR"), N(TOK_SLASH, "SLASH"),
    N(TOK_SLASH_SLASH, "SLASH_SLASH"), N(TOK_PERCENT, "PERCENT"),
    N(TOK_STAR_STAR, "STAR_STAR"), N(TOK_TILDE, "TILDE"), N(TOK_AMP, "AMP"),
    N(TOK_PIPE, "PIPE"), N(TOK_CARET, "CARET"), N(TOK_LESS_LESS, "LESS_LESS"),
    N(TOK_GREATER_GREATER, "GREATER_GREATER"), N(TOK_PLUS_EQUAL, "PLUS_EQUAL"),
    N(TOK_MINUS_EQUAL, "MINUS_EQUAL"), N(TOK_STAR_EQUAL, "STAR_EQUAL"),
    N(TOK_SLASH_EQUAL, "SLASH_EQUAL"),
    N(TOK_SLASH_SLASH_EQUAL, "SLASH_SLASH_EQUAL"),
    N(TOK_PERCENT_EQUAL, "PERCENT_EQUAL"),
    N(TOK_STAR_STAR_EQUAL, "STAR_STAR_EQUAL"), N(TOK_AMP_EQUAL, "AMP_EQUAL"),
    N(TOK_PIPE_EQUAL, "PIPE_EQUAL"), N(TOK_CARET_EQUAL, "CARET_EQUAL"),
    N(TOK_LESS_LESS_EQUAL, "LESS_LESS_EQUAL"),
    N(TOK_GREATER_GREATER_EQUAL, "GREATER_GREATER_EQUAL"),
};
#undef N

const char *token_type_name(TokenType t) {
    if ((unsigned)t >= TOK__COUNT || !TYPE_NAMES[t]) return "?";
    return TYPE_NAMES[t];
}

typedef struct { const char *text; TokenType type; } Spelling;

static const Spelling KEYWORDS[] = {
    {"cat", TOK_CAT}, {"fixed", TOK_FIXED}, {"think", TOK_THINK},
    {"kitten", TOK_KITTEN}, {"bring_back", TOK_BRING_BACK}, {"if", TOK_IF},
    {"elif", TOK_ELIF}, {"else", TOK_ELSE}, {"unless", TOK_UNLESS},
    {"while", TOK_WHILE}, {"until", TOK_UNTIL}, {"for", TOK_FOR},
    {"in", TOK_IN}, {"repeat", TOK_REPEAT}, {"scratch", TOK_SCRATCH},
    {"leap", TOK_LEAP}, {"nap", TOK_NAP}, {"clan", TOK_CLAN},
    {"breed", TOK_BREED}, {"myself", TOK_MYSELF}, {"elder", TOK_ELDER},
    {"adopt", TOK_ADOPT}, {"from", TOK_FROM}, {"as", TOK_AS},
    {"investigate", TOK_INVESTIGATE}, {"catch", TOK_CATCH},
    {"always", TOK_ALWAYS}, {"hiss", TOK_HISS}, {"insist", TOK_INSIST},
    {"pride", TOK_PRIDE}, {"outer", TOK_OUTER}, {"shoo", TOK_SHOO},
    {"with", TOK_WITH}, {"defer", TOK_DEFER}, {"drop", TOK_DROP},
    {"zoom", TOK_ZOOM}, {"wait_for", TOK_WAIT_FOR}, {"and", TOK_AND},
    {"or", TOK_OR}, {"not", TOK_NOT}, {"is", TOK_IS}, {"awake", TOK_AWAKE},
    {"asleep", TOK_ASLEEP}, {"void", TOK_VOID},
};

const char *lexer_keyword_at(size_t i) {
    return i < sizeof KEYWORDS / sizeof KEYWORDS[0] ? KEYWORDS[i].text : NULL;
}

/* Longest spellings first, so the first prefix match is the longest. */
static const Spelling OPERATORS[] = {
    {"?" "?=", TOK_QUESTION_QUESTION_EQUAL}, {"..<", TOK_DOTDOT_LESS},
    {"**=", TOK_STAR_STAR_EQUAL}, {"//=", TOK_SLASH_SLASH_EQUAL},
    {"<<=", TOK_LESS_LESS_EQUAL}, {">>=", TOK_GREATER_GREATER_EQUAL},
    {"..", TOK_DOTDOT}, {"?.", TOK_QUESTION_DOT}, {"?[", TOK_QUESTION_BRACKET},
    {"?" "?", TOK_QUESTION_QUESTION}, {"|>", TOK_PIPE_GREATER},
    {"=>", TOK_FAT_ARROW}, {"->", TOK_ARROW}, {":=", TOK_COLON_EQUAL},
    {"==", TOK_EQUAL_EQUAL}, {"!=", TOK_BANG_EQUAL}, {"<=", TOK_LESS_EQUAL},
    {">=", TOK_GREATER_EQUAL}, {"+=", TOK_PLUS_EQUAL}, {"-=", TOK_MINUS_EQUAL},
    {"*=", TOK_STAR_EQUAL}, {"/=", TOK_SLASH_EQUAL}, {"%=", TOK_PERCENT_EQUAL},
    {"&=", TOK_AMP_EQUAL}, {"|=", TOK_PIPE_EQUAL}, {"^=", TOK_CARET_EQUAL},
    {"**", TOK_STAR_STAR}, {"//", TOK_SLASH_SLASH}, {"<<", TOK_LESS_LESS},
    {">>", TOK_GREATER_GREATER},
    {"(", TOK_LPAREN}, {")", TOK_RPAREN}, {"[", TOK_LBRACKET},
    {"]", TOK_RBRACKET}, {"{", TOK_LBRACE}, {"}", TOK_RBRACE},
    {",", TOK_COMMA}, {":", TOK_COLON}, {";", TOK_SEMICOLON}, {".", TOK_DOT},
    {"@", TOK_AT}, {"=", TOK_EQUAL}, {"<", TOK_LESS}, {">", TOK_GREATER},
    {"+", TOK_PLUS}, {"-", TOK_MINUS}, {"*", TOK_STAR}, {"/", TOK_SLASH},
    {"%", TOK_PERCENT}, {"~", TOK_TILDE}, {"&", TOK_AMP}, {"|", TOK_PIPE},
    {"^", TOK_CARET}, {"?", TOK_QUESTION},
};

typedef struct Lexer {
    const char *src, *end, *p;
    const char *file;
    TokenList *out;
    Diag *err;
    int line;
    const char *line_start;
    const char *cc_pos; int cc_col;    /* cached column of cc_pos on this line */
    int depth;                         /* open ( [ { */
    int *indents; int n_indents, cap_indents;
    char indent_char;                  /* ' ' or '\t' once the file picked one */
    bool at_bol;                       /* next thing is the start of a line */
    bool line_has_tokens;              /* current logical line has a real token */
    bool have_nl;                      /* a NEWLINE is pending (deferred) */
    int nl_line, nl_col;
    int last_line, last_col;           /* just past the last real token */
    int str_line, str_col;             /* opening of the outermost string being lexed */
    bool str_interp;                   /* that string has an interpolation */
    bool str_triple;                   /* that string is triple-quoted */
    bool probe;                        /* lex_input_check: note "incomplete" instead of failing silently */
    bool incomplete;                   /* probe: end of text inside a triple-quoted string */
    TokenType last_type;               /* type of the last real token emitted */
    TokenType first_type;              /* type of the first real token of the text */
    bool have_first;
} Lexer;

static void oom(void) {
    fputs("Nyathon internal error: out of memory\n", stderr);
    abort();
}

static bool is_ident_start(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c >= 0x80;
}
static bool is_digit(unsigned char c) { return c >= '0' && c <= '9'; }
static bool is_ident_char(unsigned char c) { return is_ident_start(c) || is_digit(c); }
static bool is_hex(unsigned char c) {
    return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

/* Digit valid for the base (2, 8, 10 or 16). */
static bool is_base_digit(unsigned char c, int base) {
    if (base == 16) return is_hex(c);
    return c >= '0' && c < '0' + base;
}

static int cp_count(const char *a, const char *b) {
    int n = 0;
    for (; a < b; a++)
        if (((unsigned char)*a & 0xC0) != 0x80) n++;
    return n;
}

/* 1-based code-point column of p on the current line. */
static int col_at(Lexer *lx, const char *p) {
    if (p < lx->cc_pos) { lx->cc_pos = lx->line_start; lx->cc_col = 1; }
    lx->cc_col += cp_count(lx->cc_pos, p);
    lx->cc_pos = p;
    return lx->cc_col;
}

static bool at_newline(const Lexer *lx) {
    return lx->p < lx->end &&
           (*lx->p == '\n' || (*lx->p == '\r' && lx->p + 1 < lx->end && lx->p[1] == '\n'));
}

/* Consumes "\n" or "\r\n" at lx->p. */
static void eat_newline(Lexer *lx) {
    lx->p += (*lx->p == '\r') ? 2 : 1;
    lx->line++;
    lx->line_start = lx->p;
    lx->cc_pos = lx->p;
    lx->cc_col = 1;
}

/* Records a SyntaxError at p on the current line; always returns false. */
static bool fail(Lexer *lx, const char *p, int span, const char *fmt, ...) {
    char msg[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    diag_set(lx->err, "SyntaxError", lx->file, lx->line, col_at(lx, p), span < 1 ? 1 : span, "%s", msg);
    return false;
}

static void push_token(Lexer *lx, TokenType type, const char *start, int length,
                       int line, int col, Token **out_tok) {
    TokenList *l = lx->out;
    if (l->count == l->cap) {
        int ncap = l->cap ? l->cap * 2 : 64;
        Token *items = realloc(l->items, size_mul((size_t)ncap, sizeof(Token)));
        if (!items) oom();
        l->items = items;
        l->cap = ncap;
    }
    Token *t = &l->items[l->count++];
    memset(t, 0, sizeof *t);
    t->type = type; t->start = start; t->length = length; t->line = line; t->col = col;
    if (out_tok) *out_tok = t;
}

/* A token that comes from source text on the current line. */
static void emit_real(Lexer *lx, TokenType type, const char *start, int length, Token **out_tok) {
    int col = col_at(lx, start);
    push_token(lx, type, start, length, lx->line, col, out_tok);
    lx->last_line = lx->line;
    lx->last_col = col + cp_count(start, start + length);
    lx->line_has_tokens = true;
    lx->last_type = type;
    if (!lx->have_first) { lx->have_first = true; lx->first_type = type; }
}

/* Skips a nestable block comment starting at lx->p ("#="). */
static bool skip_block_comment(Lexer *lx) {
    int start_line = lx->line;
    int start_col = col_at(lx, lx->p);
    int level = 0;
    while (lx->p < lx->end) {
        if (lx->p[0] == '#' && lx->p + 1 < lx->end && lx->p[1] == '=') { level++; lx->p += 2; }
        else if (lx->p[0] == '=' && lx->p + 1 < lx->end && lx->p[1] == '#') {
            lx->p += 2;
            if (--level == 0) return true;
        } else if (at_newline(lx)) eat_newline(lx);
        else lx->p++;
    }
    if (lx->probe) lx->incomplete = true; /* ran out of text inside #= ... =#: keep typing */
    diag_set(lx->err, "SyntaxError", lx->file, start_line, start_col, 2, "Unclosed block comment.");
    return false;
}

/* Skips spaces, tabs, stray CRs and block comments. */
static bool skip_blanks(Lexer *lx) {
    for (;;) {
        if (lx->p >= lx->end) return true;
        char c = *lx->p;
        if (c == ' ' || c == '\t' || (c == '\r' && !at_newline(lx))) lx->p++;
        else if (c == '#' && lx->p + 1 < lx->end && lx->p[1] == '=') {
            if (!skip_block_comment(lx)) return false;
        } else return true;
    }
}

static void skip_line_comment(Lexer *lx) {
    while (lx->p < lx->end && !at_newline(lx)) lx->p++;
}

static void push_indent(Lexer *lx, int n) {
    if (lx->n_indents == lx->cap_indents) {
        int ncap = lx->cap_indents ? lx->cap_indents * 2 : 16;
        int *a = realloc(lx->indents, size_mul((size_t)ncap, sizeof(int)));
        if (!a) oom();
        lx->indents = a;
        lx->cap_indents = ncap;
    }
    lx->indents[lx->n_indents++] = n;
}

static void flush_newline(Lexer *lx) {
    if (lx->have_nl) {
        push_token(lx, TOK_NEWLINE, lx->src, 0, lx->nl_line, lx->nl_col, NULL);
        lx->have_nl = false;
    }
}

/* Handles the start of a line. Returns 1 = code follows at lx->p, 0 = consumed a
   blank/comment-only line (or hit EOF), -1 = error. */
static int begin_line(Lexer *lx) {
    const char *ls = lx->p;
    int spaces = 0, tabs = 0;
    const char *mix = NULL;
    while (lx->p < lx->end && (*lx->p == ' ' || *lx->p == '\t')) {
        if (*lx->p == ' ') spaces++; else tabs++;
        if (!mix && spaces && tabs) mix = lx->p;
        lx->p++;
    }
    int ind = spaces + tabs;
    if (!skip_blanks(lx)) return -1;
    if (lx->p < lx->end && *lx->p == '#') skip_line_comment(lx);
    if (lx->p >= lx->end) return 0;
    if (at_newline(lx)) { eat_newline(lx); return 0; }

    /* A real code line. */
    if (ind > 0) {
        char kind = spaces ? ' ' : '\t';
        if (mix || (lx->indent_char && lx->indent_char != kind)) {
            fail(lx, mix ? mix : ls, 1, "Mixed tabs and spaces in indentation.");
            return -1;
        }
        lx->indent_char = kind;
    }
    bool cont = (lx->p[0] == '|' && lx->p + 1 < lx->end && lx->p[1] == '>') ||
                (lx->p[0] == '.' && lx->p + 1 < lx->end && is_ident_start((unsigned char)lx->p[1]));
    if (cont) { lx->have_nl = false; return 1; }
    flush_newline(lx);
    int col = col_at(lx, lx->p);
    if (ind > lx->indents[lx->n_indents - 1]) {
        push_indent(lx, ind);
        push_token(lx, TOK_INDENT, lx->p, 0, lx->line, col, NULL);
    } else {
        while (ind < lx->indents[lx->n_indents - 1]) {
            lx->n_indents--;
            push_token(lx, TOK_DEDENT, lx->p, 0, lx->line, col, NULL);
        }
        if (ind != lx->indents[lx->n_indents - 1]) {
            fail(lx, lx->p, 1, "Indentation doesn't match any outer block.");
            return -1;
        }
    }
    return 1;
}

static bool lex_number(Lexer *lx) {
    const char *s = lx->p, *q = s;
    bool is_float = false;
    int base = 10;
    if (q[0] == '0' && q + 1 < lx->end) {
        char k = (char)(q[1] | 0x20);
        if (k == 'x' || k == 'o' || k == 'b') {
            base = k == 'x' ? 16 : k == 'o' ? 8 : 2;
            q += 2;
        }
    }
    const char *digits_start = q;
    for (;;) {
        if (q < lx->end && is_base_digit((unsigned char)*q, base)) q++;
        else if (q < lx->end && *q == '_' && q > digits_start && q + 1 < lx->end &&
                 is_base_digit((unsigned char)q[1], base)) q++;
        else break;
    }
    if (base == 10) {
        /* ".5" starts here with no integer part; "1.5" needs a digit after the dot. */
        if (q < lx->end && *q == '.' && q + 1 < lx->end && is_digit((unsigned char)q[1])) {
            is_float = true;
            q++;
            while (q < lx->end && (is_digit((unsigned char)*q) ||
                   (*q == '_' && q + 1 < lx->end && is_digit((unsigned char)q[1])))) q++;
        }
        if (q < lx->end && (*q == 'e' || *q == 'E')) {
            const char *e = q + 1;
            if (e < lx->end && (*e == '+' || *e == '-')) e++;
            if (e < lx->end && is_digit((unsigned char)*e)) {
                is_float = true;
                q = e;
                while (q < lx->end && is_digit((unsigned char)*q)) q++;
            }
        }
    }
    bool bad = (q == digits_start);
    const char *stop = q;
    if (q < lx->end && is_ident_char((unsigned char)*q)) {
        bad = true;
        while (stop < lx->end && is_ident_char((unsigned char)*stop)) stop++;
    }
    if (bad) return fail(lx, s, (int)(stop - s), "Invalid number: '%.*s'.", (int)(stop - s), s);

    int length = (int)(q - s);
    char tmp[128];
    char *clean = length < (int)sizeof tmp ? tmp : malloc((size_t)length + 1);
    if (!clean) oom();
    int n = 0;
    for (const char *c = digits_start; c < q; c++)
        if (*c != '_') clean[n++] = *c;
    clean[n] = '\0';

    Token *tok;
    bool ok = true;
    if (is_float) {
        errno = 0;
        double d = strtod(clean, NULL);
        if (errno == ERANGE && (d > 1.0 || d < -1.0)) {
            ok = fail(lx, s, length, "Number too big: '%.*s'.", length, s);
        } else {
            emit_real(lx, TOK_FLOAT, s, length, &tok);
            tok->float_value = d;
        }
    } else {
        uint64_t v = 0;
        for (int i = 0; i < n && ok; i++) {
            uint64_t d = is_digit((unsigned char)clean[i]) ? (uint64_t)(clean[i] - '0')
                                                           : (uint64_t)((clean[i] | 0x20) - 'a' + 10);
            if (v > ((uint64_t)INT64_MAX - d) / (uint64_t)base)
                ok = fail(lx, s, length,
                          "Number too big: '%.*s' (the largest int is 9223372036854775807).", length, s);
            else {
                NYA_ASSERT(d < (uint64_t)base);
                v = v * (uint64_t)base + d;
            }
        }
        if (ok) {
            emit_real(lx, TOK_INT, s, length, &tok);
            tok->int_value = (int64_t)v;
        }
    }
    if (clean != tmp) free(clean);
    lx->p = q;
    return ok;
}

/* ---- strings ---- */

enum { ESC_OK = 0, ESC_UNKNOWN, ESC_BAD_UNICODE, ESC_BAD_HEX };

static int hex_val(unsigned char c) {
    return is_digit(c) ? c - '0' : (c | 0x20) - 'a' + 10;
}

static void utf8_encode(uint32_t cp, Buf *out) {
    char b[4];
    int n;
    if (cp < 0x80) { b[0] = (char)cp; n = 1; }
    else if (cp < 0x800) { b[0] = (char)(0xC0 | (cp >> 6)); b[1] = (char)(0x80 | (cp & 0x3F)); n = 2; }
    else if (cp < 0x10000) {
        b[0] = (char)(0xE0 | (cp >> 12)); b[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        b[2] = (char)(0x80 | (cp & 0x3F)); n = 3;
    } else {
        b[0] = (char)(0xF0 | (cp >> 18)); b[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        b[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); b[3] = (char)(0x80 | (cp & 0x3F)); n = 4;
    }
    buf_append(out, b, (size_t)n);
}

/* Parses the escape whose backslash is at p[0] (p < end). On ESC_OK sets *cp and
   *used (bytes consumed, backslash included). Shared by the lexer (validation)
   and decode_string_segment. \xHH is a code point (U+0000..U+00FF), so decoded
   strings stay valid UTF-8. */
static int parse_escape(const char *p, const char *end, uint32_t *cp, int *used) {
    if (p + 1 >= end) return ESC_UNKNOWN;
    unsigned char e = (unsigned char)p[1];
    switch (e) {
    case 'n': *cp = '\n'; break;
    case 't': *cp = '\t'; break;
    case 'r': *cp = '\r'; break;
    case '0': *cp = 0; break;
    case '\\': case '"': case '\'': case '{': case '}': *cp = e; break;
    case 'x':
        if (p + 3 >= end || !is_hex((unsigned char)p[2]) || !is_hex((unsigned char)p[3])) return ESC_BAD_HEX;
        *cp = (uint32_t)(hex_val((unsigned char)p[2]) * 16 + hex_val((unsigned char)p[3]));
        *used = 4;
        return ESC_OK;
    case 'u': {
        const char *q = p + 2;
        if (q >= end || *q != '{') return ESC_BAD_UNICODE;
        q++;
        uint32_t v = 0;
        int digits = 0;
        while (q < end && is_hex((unsigned char)*q) && digits < 7) {
            v = v * 16 + (uint32_t)hex_val((unsigned char)*q);
            q++; digits++;
        }
        if (digits < 1 || digits > 6 || q >= end || *q != '}') return ESC_BAD_UNICODE;
        if (v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF)) return ESC_BAD_UNICODE;
        *cp = v;
        *used = (int)(q + 1 - p);
        return ESC_OK;
    }
    default: return ESC_UNKNOWN;
    }
    *used = 2;
    return ESC_OK;
}

bool decode_string_segment(const char *s, int len, bool raw, Buf *out, int *bad_offset) {
    const char *end = s + len;
    for (const char *p = s; p < end;) {
        if (*p == '\r' && p + 1 < end && p[1] == '\n') {
            p++;   /* CRLF in source text is a plain newline (raw or not) */
        } else if (raw) {
            buf_append(out, p, 1);
            p++;
        } else if (*p == '\\') {
            uint32_t cp = 0; int used = 0;
            if (parse_escape(p, end, &cp, &used) != ESC_OK) {
                if (bad_offset) *bad_offset = (int)(p - s);
                return false;
            }
            utf8_encode(cp, out);   /* cp 0 yields a NUL byte */
            p += used;
        } else if ((*p == '{' || *p == '}') && p + 1 < end && p[1] == *p) {
            buf_append(out, p, 1);
            p += 2;
        } else {
            buf_append(out, p, 1);
            p++;
        }
    }
    return true;
}

#define MAX_STRING_NEST 32
#define MAX_INTERP_BRACKETS 64

/* Reported at the opening quote of the outermost string being lexed. */
static bool unterminated(Lexer *lx) {
    /* Running out of text inside a triple-quoted string is "keep typing", not an error. */
    if (lx->probe && lx->str_triple && lx->p >= lx->end) lx->incomplete = true;
    diag_set(lx->err, "SyntaxError", lx->file, lx->str_line, lx->str_col, 1, "Unterminated string.");
    return false;
}

static bool scan_string_body(Lexer *lx, bool triple, bool raw, char quote, int nest);

/* lx->p is at the '{' that opens an interpolation. Skips to just past the matching
   '}', tracking (), [], {} nesting and nested string literals of either quote kind. */
static bool scan_interp(Lexer *lx, bool triple, int nest) {
    char stack[MAX_INTERP_BRACKETS];
    int sp = 0;
    stack[sp++] = '}';
    lx->p++;
    while (lx->p < lx->end) {
        char c = *lx->p;
        if (at_newline(lx)) {
            if (!triple) return unterminated(lx);
            eat_newline(lx);
        } else if (c == '\r' && !triple) {
            return unterminated(lx);
        } else if (c == '"' || c == '\'') {
            const char *s = lx->p;
            bool tri = s + 2 < lx->end && s[1] == c && s[2] == c;
            bool raw = s > lx->src && s[-1] == 'r' &&
                       (s - 1 == lx->src || !is_ident_char((unsigned char)s[-2]));
            if (nest >= MAX_STRING_NEST) return fail(lx, s, 1, "Strings are nested too deeply.");
            lx->p += tri ? 3 : 1;
            if (!scan_string_body(lx, tri, raw, c, nest + 1)) return false;
        } else if (c == '{' || c == '(' || c == '[') {
            if (sp == MAX_INTERP_BRACKETS) return fail(lx, lx->p, 1, "Interpolation is nested too deeply.");
            stack[sp++] = c == '{' ? '}' : c == '(' ? ')' : ']';
            lx->p++;
        } else if (c == '}' || c == ')' || c == ']') {
            lx->p++;
            if (stack[sp - 1] == c && --sp == 0) return true;
            /* A mismatched closer is ignored here; the parser reports it. */
        } else lx->p++;
    }
    return unterminated(lx);
}

/* lx->p is just past the opening quote(s). Leaves lx->p just past the closing ones.
   Escapes are validated here (non-raw). In a raw string a backslash has no escape
   meaning, but, as in Python, a backslash still keeps the next character (so r"\""
   holds both characters and that quote does not end the string). Raw strings have
   no interpolation: braces are plain text. */
static bool scan_string_body(Lexer *lx, bool triple, bool raw, char quote, int nest) {
    while (lx->p < lx->end) {
        char c = *lx->p;
        if (at_newline(lx)) {
            if (!triple) return unterminated(lx);
            eat_newline(lx);
        } else if (c == '\r' && !triple) {
            return unterminated(lx);
        } else if (c == quote &&
                   (!triple || (lx->p + 2 < lx->end && lx->p[1] == quote && lx->p[2] == quote))) {
            lx->p += triple ? 3 : 1;
            return true;
        } else if (c == '\\') {
            if (raw) {
                lx->p++;
                if (lx->p < lx->end && !at_newline(lx) && !(*lx->p == '\r' && !triple)) lx->p++;
            } else {
                uint32_t cp; int used = 0;
                int r = parse_escape(lx->p, lx->end, &cp, &used);
                if (r == ESC_OK) lx->p += used;
                else if (lx->p + 1 >= lx->end) {
                    lx->p = lx->end; /* a lone backslash at the very end: out of text */
                    return unterminated(lx);
                }
                else if (r == ESC_BAD_UNICODE) return fail(lx, lx->p, 2, "Bad unicode escape.");
                else if (r == ESC_BAD_HEX) return fail(lx, lx->p, 2, "Bad hex escape.");
                else if (lx->p[1] == '\n' || lx->p[1] == '\r') return fail(lx, lx->p, 1, "Unknown escape '\\'.");
                else {
                    int n = 1;   /* the whole UTF-8 character after the backslash */
                    while (lx->p + 1 + n < lx->end && ((unsigned char)lx->p[1 + n] & 0xC0) == 0x80) n++;
                    return fail(lx, lx->p, 2, "Unknown escape '\\%.*s'.", n, lx->p + 1);
                }
            }
        } else if (!raw && c == '{') {
            if (lx->p + 1 < lx->end && lx->p[1] == '{') lx->p += 2;
            else {
                lx->str_interp = true;
                if (!scan_interp(lx, triple, nest)) return false;
            }
        } else if (!raw && c == '}' && lx->p + 1 < lx->end && lx->p[1] == '}') {
            lx->p += 2;
        } else lx->p++;
    }
    return unterminated(lx);
}

/* Lexes "...", '...', """...""", '''...''' with an optional r prefix at lx->p.
   The token covers the whole literal including the prefix and quotes. */
static bool lex_string(Lexer *lx) {
    const char *s = lx->p;
    bool raw = *s == 'r';
    const char *q = raw ? s + 1 : s;
    char quote = *q;
    bool triple = q + 2 < lx->end && q[1] == quote && q[2] == quote;
    int line = lx->line, col = col_at(lx, s);
    lx->str_line = line;
    lx->str_col = col;
    lx->str_interp = false;
    lx->str_triple = triple;
    lx->p = q + (triple ? 3 : 1);
    if (!scan_string_body(lx, triple, raw, quote, 0)) return false;

    Token *tok;
    push_token(lx, TOK_STRING, s, (int)(lx->p - s), line, col, &tok);
    lx->last_type = TOK_STRING;
    tok->flags = (raw ? STR_RAW : 0u) | (triple ? STR_TRIPLE : 0u) | (lx->str_interp ? STR_HAS_INTERP : 0u);
    lx->last_line = lx->line;
    lx->last_col = col_at(lx, lx->p);
    lx->line_has_tokens = true;
    return true;
}

static bool lex_token(Lexer *lx) {
    const char *p = lx->p;
    unsigned char c = (unsigned char)*p;
    if (is_digit(c) || (c == '.' && p + 1 < lx->end && is_digit((unsigned char)p[1])))
        return lex_number(lx);
    if (c == 'r' && p + 1 < lx->end && (p[1] == '"' || p[1] == '\''))
        return lex_string(lx);   /* raw string; any other 'r' is a normal NAME */
    if (is_ident_start(c)) {
        const char *q = p + 1;
        while (q < lx->end && is_ident_char((unsigned char)*q)) q++;
        int len = (int)(q - p);
        TokenType type = TOK_NAME;
        for (size_t i = 0; i < sizeof KEYWORDS / sizeof KEYWORDS[0]; i++)
            if ((int)strlen(KEYWORDS[i].text) == len && memcmp(KEYWORDS[i].text, p, (size_t)len) == 0) {
                type = KEYWORDS[i].type;
                break;
            }
        emit_real(lx, type, p, len, NULL);
        lx->p = q;
        return true;
    }
    if (c == '"') return lex_string(lx);
    if (c == '\'') return lex_string(lx);
    for (size_t i = 0; i < sizeof OPERATORS / sizeof OPERATORS[0]; i++) {
        size_t n = strlen(OPERATORS[i].text);
        if ((size_t)(lx->end - p) >= n && memcmp(p, OPERATORS[i].text, n) == 0) {
            TokenType t = OPERATORS[i].type;
            if (t == TOK_LPAREN || t == TOK_LBRACKET || t == TOK_LBRACE || t == TOK_QUESTION_BRACKET) lx->depth++;
            else if ((t == TOK_RPAREN || t == TOK_RBRACKET || t == TOK_RBRACE) && lx->depth > 0) lx->depth--;
            emit_real(lx, t, p, (int)n, NULL);
            lx->p = p + n;
            return true;
        }
    }
    if (c < 0x20 || c == 0x7F) return fail(lx, p, 1, "Unexpected control character (code %d).", c);
    return fail(lx, p, 1, "Unexpected character '%c'.", c);
}

static bool lex_impl(const char *src, size_t len, const char *file, TokenList *out, Diag *err,
                     LexInput *probe) {
    Lexer lx;
    memset(&lx, 0, sizeof lx);
    lx.probe = probe != NULL;
    out->items = NULL;
    out->count = out->cap = 0;
    lx.src = src; lx.end = src + len; lx.p = src; lx.file = file;
    lx.out = out; lx.err = err; lx.line = 1; lx.line_start = src;
    lx.cc_pos = src; lx.cc_col = 1; lx.at_bol = true;
    push_indent(&lx, 0);
    bool ok = true;

    while (ok) {
        if (lx.at_bol) {
            lx.at_bol = false;
            int r = begin_line(&lx);
            if (r < 0) { ok = false; break; }
            if (r == 0) { lx.at_bol = true; if (lx.p >= lx.end) break; continue; }
        }
        if (!skip_blanks(&lx)) { ok = false; break; }
        if (lx.p >= lx.end) break;
        char c = *lx.p;
        if (c == '#') { skip_line_comment(&lx); continue; }
        if (at_newline(&lx)) {
            eat_newline(&lx);
            if (lx.depth == 0) {
                if (lx.line_has_tokens) {
                    lx.have_nl = true;
                    lx.nl_line = lx.last_line;
                    lx.nl_col = lx.last_col;
                    lx.line_has_tokens = false;
                }
                lx.at_bol = true;
            }
            continue;
        }
        if (c == '\\') {
            const char *q = lx.p + 1;
            if (q < lx.end && *q == '\r') q++;
            if (q < lx.end && *q == '\n') { /* line joiner */
                lx.p = q;
                eat_newline(&lx);
                continue;
            }
            ok = fail(&lx, lx.p, 1, "Unexpected character '\\'.");
            break;
        }
        ok = lex_token(&lx);
    }

    if (probe) {
        probe->incomplete = lx.incomplete || (ok && lx.depth > 0);
        probe->last_line_colon = ok && lx.depth == 0 && lx.last_type == TOK_COLON;
        probe->needs_block = false;
        if (ok && lx.have_first) {
            switch (lx.first_type) { /* every token that starts a block statement (parse_statement) */
            case TOK_AT: case TOK_IF: case TOK_UNLESS: case TOK_WHILE: case TOK_UNTIL: case TOK_FOR:
            case TOK_REPEAT: case TOK_INVESTIGATE: case TOK_WITH: case TOK_THINK: case TOK_CLAN:
            case TOK_BREED:
                probe->needs_block = true;
                break;
            default: break;
            }
        }
    }
    if (ok) {
        if (lx.line_has_tokens) {
            lx.have_nl = true;
            lx.nl_line = lx.last_line;
            lx.nl_col = lx.last_col;
        }
        flush_newline(&lx);
        int eof_line = lx.line;
        if (len > 0 && src[len - 1] != '\n') eof_line++;
        while (lx.n_indents > 1) {
            lx.n_indents--;
            push_token(&lx, TOK_DEDENT, lx.end, 0, eof_line, 1, NULL);
        }
        push_token(&lx, TOK_EOF, lx.end, 0, eof_line, 1, NULL);
    } else {
        tokens_free(out);
    }
    free(lx.indents);
    return ok;
}

bool lex_source(const char *src, size_t len, const char *file, TokenList *out, Diag *err) {
    return lex_impl(src, len, file, out, err, NULL);
}

LexInput lex_input_check(const char *src, size_t len) {
    LexInput r = {false, false, false};
    TokenList toks;
    Diag err;
    if (lex_impl(src, len, "<input>", &toks, &err, &r)) tokens_free(&toks);
    return r;
}

void tokens_free(TokenList *t) {
    free(t->items);
    t->items = NULL;
    t->count = t->cap = 0;
}

void tokens_dump(const TokenList *t, FILE *out) {
    for (int i = 0; i < t->count; i++) {
        const Token *k = &t->items[i];
        fprintf(out, "%d:%d %s", k->line, k->col, token_type_name(k->type));
        if (k->type != TOK_NEWLINE && k->type != TOK_INDENT && k->type != TOK_DEDENT && k->type != TOK_EOF) {
            fputs(" '", out);
            for (int j = 0; j < k->length; j++) {
                char ch = k->start[j];   /* keep each token on one output line */
                if (ch == '\n') fputs("\\n", out);
                else if (ch == '\r') fputs("\\r", out);
                else fputc(ch, out);
            }
            fputc('\'', out);
        }
        fputc('\n', out);
    }
}
