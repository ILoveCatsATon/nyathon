/* Software rasterizer for the gui module.
 * All arithmetic that can grow with caller-supplied coordinates is int64_t,
 * and every loop runs over the part of the shape that lies inside the buffer. */
#include "gui_raster.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef long long i64;

#define COORD_LIMIT 1000000000LL   /* line endpoints are clamped to +-1e9 so 2*dy*i fits in int64 */

static i64 clamp64(i64 v, i64 lo, i64 hi) { return v < lo ? lo : (v > hi ? hi : v); }
static i64 min64(i64 a, i64 b) { return a < b ? a : b; }
static i64 max64(i64 a, i64 b) { return a > b ? a : b; }

bool canvas_init(Canvas *c, int w, int h, uint32_t fill) {
    c->w = 0;
    c->h = 0;
    c->px = NULL;
    if (w <= 0 || h <= 0) return false;
    size_t n = (size_t)w * (size_t)h;
    if (n / (size_t)w != (size_t)h || n > ((size_t)-1) / sizeof(uint32_t)) return false;
    uint32_t *px = malloc(n * sizeof(uint32_t));
    if (!px) return false;
    c->w = w;
    c->h = h;
    c->px = px;
    canvas_clear(c, fill);
    return true;
}

void canvas_free(Canvas *c) {
    free(c->px);
    c->px = NULL;
    c->w = 0;
    c->h = 0;
}

void canvas_clear(Canvas *c, uint32_t col) {
    size_t n = (size_t)c->w * (size_t)c->h;
    for (size_t i = 0; i < n; i++) c->px[i] = col;
}

uint32_t canvas_get(const Canvas *c, int x, int y) { return c->px[(size_t)y * (size_t)c->w + (size_t)x]; }

/* Fill the inclusive span [x0, x1] of row y, clipped to the buffer. */
static void hspan(Canvas *c, i64 y, i64 x0, i64 x1, uint32_t col) {
    if (y < 0 || y >= c->h) return;
    x0 = max64(x0, 0);
    x1 = min64(x1, (i64)c->w - 1);
    if (x0 > x1) return;
    uint32_t *row = c->px + (size_t)y * (size_t)c->w;
    for (i64 x = x0; x <= x1; x++) row[x] = col;
}

/* Fill the inclusive box [x0, x1] x [y0, y1], clipped to the buffer. */
static void box(Canvas *c, i64 x0, i64 y0, i64 x1, i64 y1, uint32_t col) {
    y0 = max64(y0, 0);
    y1 = min64(y1, (i64)c->h - 1);
    for (i64 y = y0; y <= y1; y++) hspan(c, y, x0, x1, col);
}

void canvas_rect(Canvas *c, int x, int y, int w, int h, uint32_t col, bool fill) {
    if (w <= 0 || h <= 0) return;
    i64 x1 = (i64)x + w - 1, y1 = (i64)y + h - 1;
    if (fill || w <= 2 || h <= 2) {
        box(c, x, y, x1, y1, col);
        return;
    }
    hspan(c, y, x, x1, col);
    hspan(c, y1, x, x1, col);
    box(c, x, (i64)y + 1, x, y1 - 1, col);
    box(c, x1, (i64)y + 1, x1, y1 - 1, col);
}

/* Largest s >= 0 with s*s <= v (v >= 0). */
static i64 isqrt64(i64 v) {
    i64 s = (i64)sqrt((double)v);
    while (s > 0 && s * s > v) s--;
    while ((s + 1) * (s + 1) <= v) s++;
    return s;
}

void canvas_circle(Canvas *c, int cx, int cy, int r, uint32_t col, bool fill) {
    if (r < 0) return;
    if (r == 0) {
        box(c, cx, cy, cx, cy, col);
        return;
    }
    i64 r2 = (i64)r * r;
    i64 ri2 = fill ? -1 : ((i64)r - 1) * ((i64)r - 1);
    i64 ya = max64((i64)cy - r, 0), yb = min64((i64)cy + r, (i64)c->h - 1);
    for (i64 y = ya; y <= yb; y++) {
        i64 dy = y - cy;
        i64 ho = isqrt64(r2 - dy * dy);
        if (fill || dy * dy > ri2) {
            hspan(c, y, (i64)cx - ho, (i64)cx + ho, col);
        } else {
            i64 hi = isqrt64(ri2 - dy * dy);
            hspan(c, y, (i64)cx - ho, (i64)cx - hi - 1, col);
            hspan(c, y, (i64)cx + hi + 1, (i64)cx + ho, col);
        }
    }
}

/* Along a line with major length n and minor length m (m <= n), the minor
 * offset at major step i is floor((2*m*i + n) / (2*n)): Bresenham's rule. */
static i64 minor_at(i64 m, i64 n, i64 i) { return n == 0 ? 0 : (2 * m * i + n) / (2 * n); }

typedef struct LineAxis {
    i64 m0, ms;        /* minor start and sign */
    i64 m, n;
} LineAxis;

/* Minor coordinate after step i. */
static i64 minor_coord(const LineAxis *a, i64 i) { return a->m0 + a->ms * minor_at(a->m, a->n, i); }

/* First i in [lo, hi] with minor_coord >= v (increasing) -- hi + 1 if none. */
static i64 first_minor_ge(const LineAxis *a, i64 lo, i64 hi, i64 v) {
    i64 l = lo, h = hi + 1;
    while (l < h) {
        i64 mid = l + (h - l) / 2;
        if (minor_coord(a, mid) >= v) h = mid;
        else l = mid + 1;
    }
    return l;
}

/* First i in [lo, hi] with minor_coord <= v (decreasing) -- hi + 1 if none. */
static i64 first_minor_le(const LineAxis *a, i64 lo, i64 hi, i64 v) {
    i64 l = lo, h = hi + 1;
    while (l < h) {
        i64 mid = l + (h - l) / 2;
        if (minor_coord(a, mid) <= v) h = mid;
        else l = mid + 1;
    }
    return l;
}

void canvas_line(Canvas *c, int x1, int y1, int x2, int y2, uint32_t col, int thick) {
    i64 t = clamp64(thick, 1, 100);
    i64 off = -((t - 1) / 2);
    i64 ax = clamp64(x1, -COORD_LIMIT, COORD_LIMIT), ay = clamp64(y1, -COORD_LIMIT, COORD_LIMIT);
    i64 bx = clamp64(x2, -COORD_LIMIT, COORD_LIMIT), by = clamp64(y2, -COORD_LIMIT, COORD_LIMIT);
    i64 dx = bx - ax, dy = by - ay;
    i64 adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    bool xmajor = adx >= ady;
    i64 n = xmajor ? adx : ady, m = xmajor ? ady : adx;

    /* A stamp at point p covers p+off .. p+off+t-1, so it touches the buffer
     * when p lies in [-(off+t-1), size-1-off]. */
    i64 xlo = -(off + t - 1), xhi = (i64)c->w - 1 - off;
    i64 ylo = -(off + t - 1), yhi = (i64)c->h - 1 - off;

    LineAxis a;
    i64 major0, majors, mlo, mhi, nlo, nhi;
    if (xmajor) {
        major0 = ax; majors = dx < 0 ? -1 : 1; mlo = xlo; mhi = xhi;
        a.m0 = ay; a.ms = dy < 0 ? -1 : 1; nlo = ylo; nhi = yhi;
    } else {
        major0 = ay; majors = dy < 0 ? -1 : 1; mlo = ylo; mhi = yhi;
        a.m0 = ax; a.ms = dx < 0 ? -1 : 1; nlo = xlo; nhi = xhi;
    }
    a.m = m;
    a.n = n;

    /* Steps i = 0..n; restrict to those whose major coordinate is visible... */
    i64 i0 = 0, i1 = n;
    if (n > 0) {
        i64 p0 = majors > 0 ? mlo - major0 : major0 - mhi;
        i64 p1 = majors > 0 ? mhi - major0 : major0 - mlo;
        i0 = max64(i0, p0);
        i1 = min64(i1, p1);
        if (i0 > i1) return;
        /* ...and whose minor coordinate is visible (monotonic: binary search). */
        i64 ia, ib;
        if (a.ms > 0) {
            ia = first_minor_ge(&a, i0, i1, nlo);
            ib = first_minor_ge(&a, i0, i1, nhi + 1) - 1;
        } else {
            ia = first_minor_le(&a, i0, i1, nhi);
            ib = first_minor_le(&a, i0, i1, nlo - 1) - 1;
        }
        i0 = ia;
        i1 = ib;
    } else if (ax < xlo || ax > xhi || ay < ylo || ay > yhi) {
        return;
    }
    for (i64 i = i0; i <= i1; i++) {
        i64 mj = major0 + majors * i, mn = minor_coord(&a, i);
        i64 px = xmajor ? mj : mn, py = xmajor ? mn : mj;
        box(c, px + off, py + off, px + off + t - 1, py + off + t - 1, col);
    }
}

/* ---- text ---------------------------------------------------------------- */

static int text_scale(int size) {
    i64 s = ((i64)size + 4) / 8;
    return (int)clamp64(s, 1, 1000);
}

/* Decode one code point; an invalid byte is one code point (0xFFFD). */
static uint32_t next_cp(const unsigned char *s, size_t len, size_t *pos) {
    unsigned b = s[*pos];
    size_t need = 0;
    uint32_t cp = 0, min = 0;
    if (b < 0x80) { (*pos)++; return b; }
    if (b >= 0xC2 && b <= 0xDF) { need = 1; cp = b & 0x1F; min = 0x80; }
    else if (b >= 0xE0 && b <= 0xEF) { need = 2; cp = b & 0x0F; min = 0x800; }
    else if (b >= 0xF0 && b <= 0xF4) { need = 3; cp = b & 0x07; min = 0x10000; }
    else { (*pos)++; return 0xFFFD; }
    if (*pos + need >= len) { (*pos)++; return 0xFFFD; }
    for (size_t k = 1; k <= need; k++) {
        unsigned cb = s[*pos + k];
        if ((cb & 0xC0) != 0x80) { (*pos)++; return 0xFFFD; }
        cp = (cp << 6) | (cb & 0x3F);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) { (*pos)++; return 0xFFFD; }
    *pos += need + 1;
    return cp;
}

int canvas_text_width(const char *utf8, size_t len, int size) {
    const unsigned char *s = (const unsigned char *)utf8;
    i64 count = 0;
    for (size_t pos = 0; pos < len;) {
        next_cp(s, len, &pos);
        count++;
    }
    i64 w = count * 8 * text_scale(size);
    return w > 2147483647LL ? 2147483647 : (int)w;
}

void canvas_text(Canvas *c, int x, int y, const char *utf8, size_t len, uint32_t col, int size) {
    const unsigned char *s = (const unsigned char *)utf8;
    i64 scale = text_scale(size);
    i64 gx = x;
    for (size_t pos = 0; pos < len; gx += 8 * scale) {
        uint32_t cp = next_cp(s, len, &pos);
        if (gx >= c->w) break;
        if (gx + 8 * scale <= 0) continue;
        if ((i64)y >= c->h || (i64)y + 8 * scale <= 0) continue;
        const uint8_t *g = gui_font[(cp >= 32 && cp <= 126) ? cp - 32 : 95];
        for (int r = 0; r < 7; r++) {
            i64 y0 = (i64)y + r * scale;
            if (y0 >= c->h || y0 + scale <= 0) continue;
            for (int k = 0; k < 6; k++) {
                if (!(g[r] & (0x80 >> k))) continue;
                i64 x0 = gx + k * scale;
                box(c, x0, y0, x0 + scale - 1, y0 + scale - 1, col);
            }
        }
    }
}

/* ---- colours ------------------------------------------------------------- */

static const struct { const char *name; uint32_t rgb; } COLORS[] = {
    {"black", 0x000000}, {"white", 0xFFFFFF}, {"red", 0xFF0000},     {"green", 0x008000},
    {"lime", 0x00FF00},  {"blue", 0x0000FF},  {"yellow", 0xFFFF00},  {"orange", 0xFFA500},
    {"purple", 0x800080}, {"pink", 0xFFC0CB}, {"brown", 0xA52A2A},   {"gray", 0x808080},
    {"grey", 0x808080},  {"silver", 0xC0C0C0}, {"cyan", 0x00FFFF},   {"magenta", 0xFF00FF},
    {"navy", 0x000080},  {"teal", 0x008080},  {"maroon", 0x800000},  {"olive", 0x808000},
};
#define NCOLORS ((int)(sizeof COLORS / sizeof COLORS[0]))


bool color_by_name(const char *name, size_t len, uint32_t *out) {
    for (int i = 0; i < NCOLORS; i++) {
        const char *n = COLORS[i].name;
        if (strlen(n) != len) continue;
        size_t k = 0;
        for (; k < len; k++) {
            char ch = name[k];
            if (ch >= 'A' && ch <= 'Z') ch = (char)(ch - 'A' + 'a');
            if (ch != n[k]) break;
        }
        if (k == len) {
            *out = COLORS[i].rgb;
            return true;
        }
    }
    return false;
}

const char *const *color_names(int *count) {
    *count = NCOLORS;
    static const char *names[NCOLORS]; /* derived from COLORS: one table */
    for (int i = 0; i < NCOLORS; i++) names[i] = COLORS[i].name;
    return names;
}
