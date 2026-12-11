#include "ustr.h"

#include "errors.h"
#include "object.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Length of the valid UTF-8 sequence starting at s[0], or 0 if invalid. */
static size_t seq_len(const unsigned char *s, size_t avail) {
    unsigned char c = s[0];
    if (c < 0x80) return 1;
    if (c < 0xC2) return 0; /* continuation byte or overlong 2-byte lead */
    size_t n;
    uint32_t cp;
    if (c < 0xE0) { n = 2; cp = c & 0x1F; }
    else if (c < 0xF0) { n = 3; cp = c & 0x0F; }
    else if (c < 0xF5) { n = 4; cp = c & 0x07; }
    else return 0;
    if (avail < n) return 0;
    for (size_t i = 1; i < n; i++) {
        if ((s[i] & 0xC0) != 0x80) return 0;
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    if (n == 3 && cp < 0x800) return 0;
    if (n == 4 && (cp < 0x10000 || cp > 0x10FFFF)) return 0;
    if (cp >= 0xD800 && cp <= 0xDFFF) return 0;
    return n;
}

size_t utf8_count(const char *s, size_t len, bool *ascii) {
    const unsigned char *p = (const unsigned char *)s;
    bool all_ascii = true;
    size_t count = 0;
    for (size_t i = 0; i < len;) {
        if (p[i] < 0x80) { i++; count++; continue; }
        all_ascii = false;
        size_t n = seq_len(p + i, len - i);
        i += n ? n : 1;
        count++;
    }
    if (ascii) *ascii = all_ascii;
    return count;
}

size_t utf8_offset(const char *s, size_t len, bool ascii, size_t cp_index) {
    if (ascii) return cp_index < len ? cp_index : len;
    const unsigned char *p = (const unsigned char *)s;
    size_t i = 0;
    for (size_t k = 0; k < cp_index && i < len; k++) {
        size_t n = p[i] < 0x80 ? 1 : seq_len(p + i, len - i);
        i += n ? n : 1;
    }
    return i;
}

int utf8_encode(uint32_t cp, char out[4]) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp >= 0xD800 && cp <= 0xDFFF) return 0;
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    if (cp <= 0x10FFFF) {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        return 4;
    }
    return 0;
}

bool utf8_valid(const char *s, size_t len) {
    const unsigned char *p = (const unsigned char *)s;
    for (size_t i = 0; i < len;) {
        size_t n = seq_len(p + i, len - i);
        if (!n) return false;
        i += n;
    }
    return true;
}

void format_float_repr(double d, char *buf, size_t n) {
    if (n == 0) return;
    char tmp[40];
    if (isnan(d)) {
        snprintf(tmp, sizeof tmp, "nan");
    } else if (isinf(d)) {
        snprintf(tmp, sizeof tmp, "%s", d < 0 ? "-inf" : "inf");
    } else {
        /* Shortest of 15/16/17 significant digits that parses back to d.
         * Assumes the C locale: LC_NUMERIC is never changed (the X11 gui backend sets only LC_CTYPE,
         * and only for a moment while its input method opens, then puts it back). */
        for (int prec = 15; prec <= 17; prec++) {
            snprintf(tmp, sizeof tmp, "%.*g", prec, d);
            if (prec == 17 || strtod(tmp, NULL) == d) break;
        }
        if (!strpbrk(tmp, ".e")) strcat(tmp, ".0"); /* also "-0" -> "-0.0" */
    }
    snprintf(buf, n, "%s", tmp);
}

/* ---- format specs ---- */

#define FMT_MAX_WIDTH 10000000
#define FMT_MAX_PREC 1000

typedef struct {
    char fill[4];
    int fill_len;
    char align; /* 0 = default */
    char sign;  /* '+', '-', ' ' */
    bool zero, comma;
    int width, prec; /* prec -1 = none */
    char type;       /* 0 = none */
} Spec;

static int lead_len(unsigned char c) {
    if (c < 0x80) return 1;
    if (c >= 0xF0) return 4;
    if (c >= 0xE0) return 3;
    if (c >= 0xC0) return 2;
    return 1;
}

static bool parse_spec(const char *s, int len, Spec *sp) {
    memset(sp, 0, sizeof *sp);
    sp->fill[0] = ' ';
    sp->fill_len = 1;
    sp->prec = -1;
    int i = 0;
    if (len >= 1) {
        int l = lead_len((unsigned char)s[0]);
        if (l < len && (s[l] == '<' || s[l] == '>' || s[l] == '^')) {
            memcpy(sp->fill, s, (size_t)l);
            sp->fill_len = l;
            sp->align = s[l];
            i = l + 1;
        } else if (s[0] == '<' || s[0] == '>' || s[0] == '^') {
            sp->align = s[0];
            i = 1;
        }
    }
    if (i < len && (s[i] == '+' || s[i] == '-' || s[i] == ' ')) sp->sign = s[i++];
    if (i < len && s[i] == '0') { sp->zero = true; i++; }
    if (i < len && s[i] >= '0' && s[i] <= '9') {
        long w = 0;
        while (i < len && s[i] >= '0' && s[i] <= '9') {
            w = w * 10 + (s[i++] - '0');
            if (w > FMT_MAX_WIDTH) return false;
        }
        sp->width = (int)w;
    }
    if (i < len && s[i] == ',') { sp->comma = true; i++; }
    if (i < len && s[i] == '.') {
        i++;
        if (i >= len || s[i] < '0' || s[i] > '9') return false;
        long p = 0;
        while (i < len && s[i] >= '0' && s[i] <= '9') {
            p = p * 10 + (s[i++] - '0');
            if (p > FMT_MAX_PREC) return false;
        }
        sp->prec = (int)p;
    }
    if (i < len && strchr("dfe%xbs", s[i])) sp->type = s[i++];
    return i == len;
}

/* Inserts a comma every three digits of the leading digit run of `digits`. */
static void append_grouped(Buf *b, const char *digits, size_t n) {
    size_t int_len = 0;
    while (int_len < n && digits[int_len] >= '0' && digits[int_len] <= '9') int_len++;
    for (size_t i = 0; i < int_len; i++) {
        if (i > 0 && (int_len - i) % 3 == 0) buf_append(b, ",", 1);
        buf_append(b, &digits[i], 1);
    }
    buf_append(b, digits + int_len, n - int_len);
}

/* Pads `body` to the width; for numbers the sign is kept apart so that a zero
 * flag can pad between the sign and the digits. */
static void emit_padded(Buf *out, const Spec *sp, const char *sign_txt, const char *body,
                        size_t body_len, bool numeric) {
    size_t sign_len = strlen(sign_txt);
    size_t cps = sign_len + utf8_count(body, body_len, NULL);
    size_t pad = (size_t)sp->width > cps ? (size_t)sp->width - cps : 0;
    char align = sp->align;
    if (numeric && sp->zero && !align) {
        buf_append(out, sign_txt, sign_len);
        for (size_t i = 0; i < pad; i++) buf_append(out, "0", 1);
        buf_append(out, body, body_len);
        return;
    }
    if (!align) align = numeric ? '>' : '<';
    size_t left = align == '>' ? pad : align == '^' ? pad / 2 : 0;
    size_t right = pad - left;
    for (size_t i = 0; i < left; i++) buf_append(out, sp->fill, (size_t)sp->fill_len);
    buf_append(out, sign_txt, sign_len);
    buf_append(out, body, body_len);
    for (size_t i = 0; i < right; i++) buf_append(out, sp->fill, (size_t)sp->fill_len);
}

bool format_spec(Interp *I, Value v, const char *spec, int len, Buf *out) {
    Spec sp;
    if (!parse_spec(spec, len, &sp)) goto bad;
    if (IS_INT(v) || IS_FLOAT(v)) {
        char type = sp.type;
        if (IS_FLOAT(v) && (type == 'd' || type == 'x' || type == 'b' || type == 's')) goto bad;
        if (IS_INT(v) && type == 's') goto bad;
        if ((type == 'd' || type == 'x' || type == 'b') && sp.prec >= 0) goto bad;
        if ((type == 'x' || type == 'b') && sp.comma) goto bad;
        Buf body;
        buf_init(&body);
        bool neg;
        if (IS_INT(v) && (type == 0 || type == 'd' || type == 'x' || type == 'b')) {
            int64_t x = v.as.i;
            neg = x < 0;
            uint64_t m = neg ? (uint64_t)0 - (uint64_t)x : (uint64_t)x;
            char tmp[80];
            if (type == 'x') {
                snprintf(tmp, sizeof tmp, "%llx", (unsigned long long)m);
            } else if (type == 'b') {
                int k = 0;
                char rev[70];
                do { rev[k++] = (char)('0' + (m & 1)); m >>= 1; } while (m);
                for (int j = 0; j < k; j++) tmp[j] = rev[k - 1 - j];
                tmp[k] = '\0';
            } else {
                snprintf(tmp, sizeof tmp, "%llu", (unsigned long long)m);
            }
            if (sp.comma) append_grouped(&body, tmp, strlen(tmp));
            else buf_append(&body, tmp, strlen(tmp));
        } else {
            double d = IS_INT(v) ? (double)v.as.i : v.as.f;
            neg = signbit(d) && !isnan(d);
            double a = fabs(d);
            if (isnan(d)) {
                buf_append(&body, "nan", 3);
            } else if (isinf(d)) {
                buf_append(&body, "inf", 3);
                if (type == '%') buf_append(&body, "%", 1);
            } else if (type == 0 && sp.prec < 0) {
                char tmp[40];
                format_float_repr(a, tmp, sizeof tmp);
                if (sp.comma) append_grouped(&body, tmp, strlen(tmp));
                else buf_append(&body, tmp, strlen(tmp));
            } else {
                char cfmt[8];
                int prec = sp.prec >= 0 ? sp.prec : 6;
                double val = type == '%' ? a * 100.0 : a;
                cfmt[0] = '%'; cfmt[1] = '.'; cfmt[2] = '*';
                cfmt[3] = type == 'e' ? 'e' : type == 0 ? 'g' : 'f';
                cfmt[4] = '\0';
                int n = snprintf(NULL, 0, cfmt, prec, val);
                if (n < 0) n = 0;
                char *tmp = malloc(size_add((size_t)n, 1));
                if (!tmp) buf_oom();
                snprintf(tmp, (size_t)n + 1, cfmt, prec, val);
                if (sp.comma && type != 'e') append_grouped(&body, tmp, (size_t)n);
                else buf_append(&body, tmp, (size_t)n);
                free(tmp);
                if (type == '%') buf_append(&body, "%", 1);
            }
        }
        const char *sign_txt = neg ? "-" : sp.sign == '+' ? "+" : sp.sign == ' ' ? " " : "";
        emit_padded(out, &sp, sign_txt, body.data ? body.data : "", body.len, true);
        buf_free(&body);
        return true;
    }
    /* str, bool, void and everything else: text formatting. */
    if (sp.type != 0 && sp.type != 's') goto bad;
    if (sp.sign || sp.comma || sp.zero) goto bad;
    {
        Buf text;
        buf_init(&text);
        if (!value_str(I, v, &text)) {
            buf_free(&text);
            return false;
        }
        const char *t = text.data ? text.data : "";
        size_t n = text.len;
        if (sp.prec >= 0) {
            bool ascii;
            utf8_count(t, text.len, &ascii);
            n = utf8_offset(t, text.len, ascii, (size_t)sp.prec);
        }
        emit_padded(out, &sp, "", t, n, false);
        buf_free(&text);
        return true;
    }
bad:
    return nya_raise(I, ERR_VALUE, "Bad format spec '%.*s' for %s.", len, spec,
                     value_type_name(v));
}
