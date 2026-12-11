/* Built-in module `gui`: windows, drawing, colours and `pixel`.
 * A window is a handle owning a Canvas (gui_raster.c, the only thing drawing touches) plus, for a
 * VISIBLE window, a native backend window (gui_backend.h) that only receives a copy of the Canvas
 * on show(). A hidden window (hidden=awake) never creates a native window: it is a Canvas plus
 * state, so it works with no display and goldens never touch Win32.
 * Coordinates and sizes accept int or float: a float is rounded with floor(v + 0.5) and the result
 * clamped to +-1,000,000 before it reaches the rasterizer. NaN and infinity are a ValueError
 * (`w.rect() argument 'x' must be a finite number, got inf.`). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "buf.h"
#include "call.h"
#include "platform.h"
#include "common.h"
#include "diag.h"
#include "errors.h"
#include "gc.h"
#include "gui_backend.h"
#include "gui_raster.h"
#include "handle.h"
#include "interp.h"
#include "fuzz_sandbox.h"
#include "methods.h"
#include "modules.h"
#include "modules/gui.h"
#include "object.h"
#include "ustr.h"

#define FN(name) \
    static bool name(Interp *I, Value self, int argc, Value *argv, ObjDict *kwargs, Value *out)

#define COORD_LIMIT 1000000
#define MAX_WINDOW 8192

static void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) buf_oom();
    return p;
}

/* ---- keys, kinds and the event queue --------------------------------------------- */

#define QUEUE_CAP 1024 /* events kept per window, oldest dropped */
#define SIM_CAP 1024   /* simulated raws waiting for the next pump, oldest dropped */

/* The key names. key_down() accepts exactly these (not "unknown"). */
static const char *const KEY_NAMES[] = {
    "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p", "q", "r", "s", "t",
    "u", "v", "w", "x", "y", "z", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "left", "right",
    "up", "down", "space", "enter", "escape", "backspace", "tab", "shift", "ctrl", "alt", "delete",
    "home", "end", "page_up", "page_down", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9", "f10",
    "f11", "f12",
};
#define NKEYS ((int)(sizeof KEY_NAMES / sizeof KEY_NAMES[0]))

static int key_index(const char *s, size_t len) {
    for (int i = 0; i < NKEYS; i++)
        if (strlen(KEY_NAMES[i]) == len && memcmp(KEY_NAMES[i], s, len) == 0) return i;
    return -1;
}

/* simulate() kinds: the six Event kinds (in GUI_* order) plus "text". */
static const char *const KIND_NAMES[] = {"key", "key_up", "mouse_down", "mouse_up", "mouse_move", "close", "text"};
/* GUI_KEY GUI_KEY_UP GUI_MOUSE_DOWN GUI_MOUSE_UP GUI_MOUSE_MOVE GUI_CLOSE GUI_TEXT are 0..6 */
static const char *const BUTTON_NAMES[] = {NULL, "left", "right", "middle"};

/* A FIFO ring of raws that allocates on first use and drops the oldest at its cap. */
typedef struct RawRing {
    GuiRaw *items;
    int head, count, cap;
} RawRing;

static void ring_push(RawRing *r, int cap, const GuiRaw *raw) {
    if (!r->items) {
        r->items = xmalloc(sizeof(GuiRaw) * (size_t)cap);
        r->cap = cap;
    }
    if (r->count == r->cap) { /* full: drop the oldest */
        r->head = (r->head + 1) % r->cap;
        r->count--;
    }
    r->items[(r->head + r->count) % r->cap] = *raw;
    r->count++;
}

static bool ring_pop(RawRing *r, GuiRaw *out) {
    if (r->count == 0) return false;
    *out = r->items[r->head];
    r->head = (r->head + 1) % r->cap;
    r->count--;
    return true;
}

static void ring_clear(RawRing *r) { r->head = r->count = 0; }

typedef struct Window {
    Canvas cv;
    GuiNative *nat; /* NULL for hidden windows and once closed */
    bool open;
    bool hidden;
    char *title; /* malloc'd, NUL-terminated copy (display) */
    size_t title_len;
    int w, h;
    RawRing queue; /* Events waiting for events()/_next_event(), cap QUEUE_CAP */
    RawRing sim;   /* simulate() raws waiting for the next pump, cap SIM_CAP */
    RawRing batch; /* sim raws taken for the running pump; what a failed pump leaves stays here */
    RawRing carry; /* backend raws already taken from the native ring but not yet processed (cap 128) */
    bool keys[NKEYS]; /* key state as of the last pump */
    int mx, my;       /* last mouse position */
    Interp *I;        /* for the GC byte accounting of the canvas (window_free has no Interp) */
    size_t acct;      /* canvas bytes counted in I->bytes (0 once freed) */
    ObjList *widgets; /* widget handles in creation order (marked by window_mark); NULL until the first;
                         emptied when the window closes */
    bool busy;        /* a pump is running (widget callbacks may run): no nested pump (RF5) */
} Window;

static const HandleType WINDOW_TYPE;

/* ---- colours (shared with later tasks) ---------------------------------------------------- */

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Appends s byte-for-byte (length-based) with control characters (a NUL too) as hex escapes, so a name
 * with a NUL in it shows in full and never cuts the message short. */
static void append_escaped(Buf *b, const char *s, size_t len) {
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c == 0x7f) buf_appendf(b, "\\x%02x", c);
        else buf_append(b, (const char *)&c, 1);
    }
}

/* Closest candidate to s, ignoring ASCII case (key_down("LEFT") suggests 'left'); NULL = none. */
static const char *best_match(const ObjStr *s, const char **cand, int n) {
    char low[64];
    size_t len = s->len < sizeof low - 1 ? s->len : sizeof low - 1;
    for (size_t i = 0; i < len; i++) {
        char c = s->chars[i];
        low[i] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
    }
    low[len] = 0;
    return closest_name(low, cand, n);
}

/* ValueError `Unknown <what> '<name>'. Did you mean '<best>'?` (no suggestion when best is NULL). */
static bool raise_unknown(Interp *I, const char *what, const ObjStr *s, const char *best) {
    Buf b;
    buf_init(&b);
    buf_appendf(&b, "Unknown %s '", what);
    append_escaped(&b, s->chars, s->len);
    buf_append(&b, "'.", 2);
    if (best) buf_appendf(&b, " Did you mean '%s'?", best);
    buf_append(&b, "", 1);
    bool r = nya_raise(I, ERR_VALUE, "%s", b.data);
    buf_free(&b);
    return r;
}

/* A colour argument: name, "#rgb"/"#rrggbb" or a tuple of three ints 0-255. */
bool gui_color_arg(Interp *I, const char *fname, Value v, uint32_t *out) {
    (void)fname;
    if (IS_STR(v)) {
        ObjStr *s = AS_STR(v);
        if (s->len > 0 && s->chars[0] == '#') {
            int d[6], n = 0;
            bool ok = s->len == 4 || s->len == 7;
            for (size_t i = 1; ok && i < s->len; i++) {
                d[n] = hexval(s->chars[i]);
                if (d[n] < 0) ok = false;
                n++;
            }
            if (!ok) {
                Buf eb;
                buf_init(&eb);
                append_escaped(&eb, s->chars, s->len);
                buf_append(&eb, "", 1);
                bool r = nya_raise(I, ERR_VALUE,
                                   "Bad color \"%s\"; use a name like \"orange\", \"#ff9900\" or (r, g, b).",
                                   eb.data);
                buf_free(&eb);
                return r;
            }
            uint32_t r, g, b;
            if (n == 3) {
                r = (uint32_t)d[0] * 17; g = (uint32_t)d[1] * 17; b = (uint32_t)d[2] * 17;
            } else {
                r = (uint32_t)(d[0] * 16 + d[1]); g = (uint32_t)(d[2] * 16 + d[3]);
                b = (uint32_t)(d[4] * 16 + d[5]);
            }
            *out = (r << 16) | (g << 8) | b;
            return true;
        }
        if (color_by_name(s->chars, s->len, out)) return true;
        int cnt;
        const char *const *names = color_names(&cnt);
        return raise_unknown(I, "color", s, best_match(s, (const char **)names, cnt));
    }
    if (IS_TUPLE(v)) {
        ObjTuple *t = AS_TUPLE(v);
        if (t->count != 3)
            return nya_raise(I, ERR_VALUE, "A color tuple needs 3 parts (r, g, b), got %d.", t->count);
        uint32_t c = 0;
        for (int i = 0; i < 3; i++) {
            Value p = t->items[i];
            if (!IS_INT(p) || p.as.i < 0 || p.as.i > 255) {
                Buf b;
                buf_init(&b);
                value_repr(I, p, &b);
                buf_append(&b, "", 1);
                bool r = nya_raise(I, ERR_VALUE, "Color parts must be whole numbers from 0 to 255, got %s.",
                                   b.data);
                buf_free(&b);
                return r;
            }
            c = (c << 8) | (uint32_t)p.as.i;
        }
        *out = c;
        return true;
    }
    return nya_raise(I, ERR_TYPE,
                     "A color must be a name, \"#rrggbb\" or an (r, g, b) tuple, got %s.",
                     value_type_name(v));
}

/* ---- argument helpers -------------------------------------------------------------------- */

/* Shows the caller's own number (not the rounded/clamped one) in range messages. */
static void show_num(Value v, char *s, size_t n) {
    if (IS_INT(v)) snprintf(s, n, "%lld", (long long)v.as.i);
    else format_float_repr(v.as.f, s, n);
}

/* int or float -> rounded int clamped to +-COORD_LIMIT; NaN/inf are a ValueError. `shown` (>= 48
 * bytes, may be NULL) gets the number as the caller wrote it, for messages. */
static bool arg_coord_s(Interp *I, const char *fname, const char *pname, Value v, int *out, char *shown) {
    double d;
    if (!arg_num(I, fname, pname, v, &d)) return false;
    if (isnan(d) || isinf(d))
        return nya_raise(I, ERR_VALUE, "%s() argument '%s' must be a finite number, got %s.", fname,
                         pname, isnan(d) ? "nan" : (d < 0 ? "-inf" : "inf"));
    if (shown) show_num(v, shown, 48);
    d = floor(d + 0.5);
    if (d > COORD_LIMIT) d = COORD_LIMIT;
    if (d < -COORD_LIMIT) d = -COORD_LIMIT;
    *out = (int)d;
    return true;
}

static bool arg_coord(Interp *I, const char *fname, const char *pname, Value v, int *out) {
    return arg_coord_s(I, fname, pname, v, out, NULL);
}

/* ---- window state ------------------------------------------------------------------------ */

/* Frees the canvas and takes its bytes out of the GC's count (I->bytes); a closed window keeps
 * only w/h (attributes, repr) and raises "The window is closed." from every drawing method. */
static void canvas_release(Window *w) {
    canvas_free(&w->cv);
    if (w->acct) {
        NYA_ASSERT(w->I->bytes >= w->acct);
        w->I->bytes -= w->acct;
        w->acct = 0;
    }
}

static void win_close(Window *w) {
    if (w->nat) gui_backend_close(w->nat);
    w->nat = NULL;
    w->open = false;
    canvas_release(w);
}

/* A closing window lets go of its widgets (they stay readable through their own handles). Not called
 * from window_free: the list may already be swept then. Dispatch loops re-read the count. */
static void ring_release(RawRing *r) {
    free(r->items);
    memset(r, 0, sizeof *r);
}

static void win_close_all(Window *w) {
    win_close(w);
    ring_release(&w->batch);
    ring_release(&w->carry);
    if (w->widgets) w->widgets->count = 0;
}

/* Applies one raw input to the window's state and queues its Event: key state (key_up clears,
 * KILLFOCUS key-ups come from the backend), mouse position, the queue (the six Event kinds only;
 * GUI_TEXT is never an Event, textboxes consume it), and a close raw closes the
 * window right here, after its "close" Event is queued. No widget dispatch (see gui_pump). */
static void raw_apply_final(Window *w, const GuiRaw *r) {
    if (r->kind == GUI_KEY || r->kind == GUI_KEY_UP) {
        int k = key_index(r->key, strlen(r->key));
        if (k >= 0) w->keys[k] = r->kind == GUI_KEY;
    } else if (r->kind == GUI_MOUSE_DOWN || r->kind == GUI_MOUSE_UP || r->kind == GUI_MOUSE_MOVE) {
        w->mx = r->x;
        w->my = r->y;
    }
    if (r->kind == GUI_TEXT) return;
    ring_push(&w->queue, QUEUE_CAP, r);
    if (r->kind == GUI_CLOSE) {
        win_close_all(w);
        ring_clear(&w->sim);
    }
}

/* A backend whose window died (close button) before any pump: its last raws, including the close
 * raw, still become Events, so is_open can be asleep at once without losing the "close" Event. */
static void win_backend_died(Window *w) {
    GuiRaw raw[64];
    int n;
    while (w->nat && (n = gui_backend_poll(w->nat, raw, 64)) > 0)
        for (int i = 0; i < n && w->open; i++) raw_apply_final(w, &raw[i]);
    if (w->open) { /* died without a close raw: still close it, and say so */
        GuiRaw c;
        memset(&c, 0, sizeof c);
        c.kind = GUI_CLOSE;
        raw_apply_final(w, &c);
    }
}

static bool win_open_now(Window *w) {
    if (w->open && w->nat && !gui_backend_is_open(w->nat)) win_backend_died(w);
    return w->open;
}

/* ---- widgets ------------------------------------------------------------------- */

enum { WK_BUTTON, WK_LABEL, WK_TEXTBOX };
static const char *const WIDGET_NAMES[] = {"Button", "Label", "TextBox"};
#define WIDGET_H 32   /* button and textbox height */
#define TEXT_SIZE 16  /* every widget draws size-16 text: 16 px per character */

typedef struct Widget {
    int kind;
    Value win;       /* the owning window's handle (marked: a widget keeps its window alive) */
    ObjStr *text;    /* never NULL */
    Value on_click;  /* buttons only (marked) */
    int x, y;
    int width;       /* textbox only */
    uint32_t color;  /* label only */
    bool pressed;    /* button: a left mouse_down landed inside, no mouse_up yet */
    bool focused;    /* textbox */
    bool removed;
    bool fire;       /* button: scratch flag of one mouse_up dispatch */
} Widget;

static Widget *widget_of(Value v) { return (Widget *)AS_HANDLE(v)->data; }

static int64_t widget_w(const Widget *wd) {
    if (wd->kind == WK_TEXTBOX) return wd->width;
    int64_t tw = (int64_t)utf8_count(wd->text->chars, wd->text->len, NULL) * TEXT_SIZE;
    return wd->kind == WK_BUTTON ? tw + 16 : tw;
}

static bool widget_hit(const Widget *wd, int px, int py) {
    return px >= wd->x && px < wd->x + widget_w(wd) && py >= wd->y && py < wd->y + WIDGET_H;
}

/* Drops removed widgets from the list. Only the start of a pump calls it, never while a dispatch loop
 * is walking the list (a callback can't start a pump: see gui_pump). */
static void widgets_compact(Window *w) {
    ObjList *l = w->widgets;
    if (!l) return;
    int k = 0;
    for (int i = 0; i < l->count; i++)
        if (!widget_of(l->items[i])->removed) l->items[k++] = l->items[i];
    l->count = k;
}

static void textbox_append(Interp *I, Widget *t, const char *u, size_t n) {
    size_t len = t->text->len;
    char *buf = xmalloc(len + n);
    memcpy(buf, t->text->chars, len);
    memcpy(buf + len, u, n);
    t->text = str_new(I, buf, len + n); /* may collect: t is reachable through its window's list */
    free(buf);
}

static void textbox_backspace(Interp *I, Widget *t) {
    size_t p = t->text->len;
    if (p == 0) return;
    p--;
    while (p > 0 && ((unsigned char)t->text->chars[p] & 0xC0) == 0x80) p--; /* back to the code point's start */
    t->text = str_new(I, t->text->chars, p);
}

/* Handles one raw, after raw_apply_final and only while the window is open. Callbacks (on_click) run
 * here, so after each one: re-read the list (it may have grown, or been emptied by a close), skip
 * removed widgets and stop at once when the window closed. Widgets created by a callback can be hit by later raws of the
 * same pump. false = a callback raised (the error is pending). */
static bool widgets_dispatch(Interp *I, Window *w, const GuiRaw *r) {
    ObjList *l = w->widgets;
    if (!l || l->count == 0) return true;
    int n0 = l->count;
    if (r->kind == GUI_MOUSE_DOWN && r->button == GUI_BTN_LEFT) {
        /* G11a: only the topmost (last created) button or textbox under the pointer reacts */
        Widget *top = NULL;
        for (int i = 0; i < n0; i++) {
            Widget *wd = widget_of(l->items[i]);
            if (!wd->removed && wd->kind != WK_LABEL && widget_hit(wd, r->x, r->y)) top = wd;
        }
        for (int i = 0; i < n0; i++) {
            Widget *wd = widget_of(l->items[i]);
            if (wd->removed) continue;
            if (wd->kind == WK_BUTTON) wd->pressed = wd == top;
            else if (wd->kind == WK_TEXTBOX) wd->focused = wd == top;
        }
    } else if (r->kind == GUI_MOUSE_UP && r->button == GUI_BTN_LEFT) {
        /* Phase 1 (no user code): every pressed button is released, those hit by the mouse_up are
         * flagged. Phase 2 runs the callbacks. */
        for (int i = 0; i < n0; i++) {
            Widget *wd = widget_of(l->items[i]);
            if (wd->kind != WK_BUTTON) continue;
            wd->fire = !wd->removed && wd->pressed && widget_hit(wd, r->x, r->y);
            wd->pressed = false;
        }
        bool ok = true;
        for (int i = 0; ok && i < n0 && w->open && i < w->widgets->count; i++) {
            Value hv = w->widgets->items[i];
            Widget *wd = widget_of(hv);
            if (wd->kind != WK_BUTTON || !wd->fire) continue;
            wd->fire = false;
            if (wd->removed) continue;
            Value cb = wd->on_click, res;
            ROOT(I, hv); /* the callback may close the window, which empties the list */
            ROOT(I, cb);
            ok = call_value(I, cb, 0, NULL, NULL, &res);
            UNROOT(I, 2);
        }
        /* an early exit (error or close) leaves flags behind: clear them */
        for (int i = 0; i < n0 && i < w->widgets->count; i++) widget_of(w->widgets->items[i])->fire = false;
        return ok;
    } else if (r->kind == GUI_KEY && strcmp(r->key, "backspace") == 0) {
        for (int i = 0; i < n0; i++) {
            Widget *wd = widget_of(l->items[i]);
            if (!wd->removed && wd->kind == WK_TEXTBOX && wd->focused) textbox_backspace(I, wd);
        }
    } else if (r->kind == GUI_TEXT) {
        size_t n = 0;
        while (n < sizeof r->text && r->text[n]) n++;
        unsigned char c0 = (unsigned char)r->text[0];
        if (n == 0 || c0 < 0x20 || c0 == 0x7f || !utf8_valid(r->text, n)) return true; /* controls aren't typed */
        for (int i = 0; i < n0; i++) {
            Widget *wd = widget_of(l->items[i]);
            if (!wd->removed && wd->kind == WK_TEXTBOX && wd->focused) textbox_append(I, wd, r->text, n);
        }
    }
    return true;
}

/* Draws the widgets in creation order on top of the canvas (show() calls it after the pump). */
static void widgets_draw(Window *w) {
    ObjList *l = w->widgets;
    if (!l) return;
    for (int i = 0; i < l->count; i++) {
        Widget *wd = widget_of(l->items[i]);
        if (wd->removed) continue;
        const ObjStr *s = wd->text;
        if (wd->kind == WK_LABEL) {
            canvas_text(&w->cv, wd->x, wd->y, s->chars, s->len, wd->color, TEXT_SIZE);
        } else if (wd->kind == WK_BUTTON) {
            int64_t bw64 = widget_w(wd);
            int bw = bw64 > 2000000 ? 2000000 : (int)bw64; /* the canvas clips; stay in int range */
            canvas_rect(&w->cv, wd->x, wd->y, bw, WIDGET_H, wd->pressed ? 0xB4B4B4 : 0xDCDCDC, true);
            canvas_rect(&w->cv, wd->x, wd->y, bw, WIDGET_H, 0x000000, false);
            canvas_text(&w->cv, wd->x + 8, wd->y + 8, s->chars, s->len, 0x000000, TEXT_SIZE);
        } else {
            canvas_rect(&w->cv, wd->x, wd->y, wd->width, WIDGET_H, 0xFFFFFF, true);
            canvas_rect(&w->cv, wd->x, wd->y, wd->width, WIDGET_H, wd->focused ? 0x0000FF : 0x808080, false);
            size_t room = (size_t)((wd->width - 16) / 16); /* characters that fit; the last ones show */
            bool ascii;
            size_t cnt = utf8_count(s->chars, s->len, &ascii);
            size_t skip = cnt > room ? cnt - room : 0, shown = cnt - skip;
            size_t off = utf8_offset(s->chars, s->len, ascii, skip);
            canvas_text(&w->cv, wd->x + 8, wd->y + 8, s->chars + off, s->len - off, 0x000000, TEXT_SIZE);
            if (wd->focused)
                canvas_rect(&w->cv, wd->x + 8 + (int)shown * 16, wd->y + 8, 2, 16, 0x000000, true);
        }
    }
}

/* The pump. Order: (1) visible windows: gui_backend_poll, then (2) the simulated raws,
 * each in arrival order; every raw updates key/mouse state, goes through the widget dispatch hook
 * and appends an Event (the six kinds; queue cap 1024, oldest dropped). A close raw
 * closes the window and the rest of that pump's raws are dropped. Closed windows pump nothing.
 * Returns false only when a widget callback raised; the error is then pending. Raws are applied first,
 * then dispatched to the widgets (widgets_dispatch). */
static bool gui_pump(Interp *I, Value win) {
    Window *w = (Window *)AS_HANDLE(win)->data;
    if (!NYA_POLL_INTERRUPT(I)) return false; /* Ctrl+C: the safe point of every pump (gui.run polls here) */
    if (!w->open) return true;
    /* RF5: a widget callback runs in the middle of a pump. A nested pump (w.show(), w.events() or
     * gui.run() from inside on_click) is refused, so the outer dispatch never sees the list or the
     * queues change under it and there is no unbounded recursion. */
    if (w->busy)
        return nya_raise(I, ERR_VALUE,
                         "A widget callback can't call w.show(), w.events() or gui.run(); do that after it returns.");
    ROOT(I, win); /* user code runs below: the window must outlive it */
    w->busy = true;
    widgets_compact(w);
    bool ok = true;
    /* Take the simulated raws present NOW into `batch`, before any callback runs: simulate() calls
     * made by callbacks go to the live ring and wait for the next pump, and however many they queue
     * they can't push the counted raws out. Leftovers of an earlier failed pump stay in front. */
    GuiRaw r;
    while (ring_pop(&w->sim, &r)) ring_push(&w->batch, SIM_CAP, &r);
    /* (1) backend raws an earlier failed pump left behind, with full dispatch */
    while (ok && w->open && ring_pop(&w->carry, &r)) {
        raw_apply_final(w, &r);
        if (w->open) ok = widgets_dispatch(I, w, &r);
    }
    /* (2) the backend; after a callback error the rest of the batch (key_up, mouse_up, close...) is kept */
    if (ok && w->nat) {
        GuiRaw raw[64];
        int n;
        do {
            n = gui_backend_poll(w->nat, raw, 64);
            for (int i = 0; ok && i < n && w->open; i++) {
                raw_apply_final(w, &raw[i]); /* state and Event first: they stay even if a callback raises */
                if (w->open) ok = widgets_dispatch(I, w, &raw[i]);
                if (!ok && w->open)
                    for (int j = i + 1; j < n; j++) ring_push(&w->carry, 128, &raw[j]);
            }
        } while (ok && n == 64 && w->open);
        if (ok && w->open && !gui_backend_is_open(w->nat)) win_backend_died(w);
    }
    /* (3) the simulated raws */
    while (ok && w->open && ring_pop(&w->batch, &r)) {
        raw_apply_final(w, &r);
        if (w->open) ok = widgets_dispatch(I, w, &r);
    }
    w->busy = false;
    UNROOT(I, 1);
    return ok;
}

/* Every method but close() starts with this: the receiver check, then the closed-window check. */
static bool win_self(Interp *I, Value self, const char *fname, Window **w) {
    void *d;
    if (!handle_self(I, self, &WINDOW_TYPE, fname, &d)) return false;
    *w = (Window *)d;
    if (!win_open_now(*w)) return nya_raise(I, ERR_VALUE, "The window is closed.");
    return true;
}

/* ---- handle type ------------------------------------------------------------------------- */

static void window_free(void *p) {
    Window *w = (Window *)p;
    if (!w) return;
    win_close(w); /* an unreachable window is closed at sweep */
    free(w->queue.items);
    free(w->sim.items);
    free(w->batch.items);
    free(w->carry.items);
    free(w->title);
    free(w);
}

/* The window owns its widgets: the list is marked here; each widget handle marks its window back
 * (a cycle the mark phase handles: unreachable windows and widgets are swept together). The event
 * queues hold plain GuiRaws, nothing to mark. */
static void window_mark(Interp *I, void *p) {
    Window *w = (Window *)p;
    if (w->widgets) gc_mark_obj(I, (Obj *)w->widgets);
}

/* Text for display inside `"..."`: quotes and control characters escaped. */
static void append_display(Buf *out, const char *s, size_t len) {
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == '"') buf_append(out, "\\\"", 2);
        else if (c == '\\') buf_append(out, "\\\\", 2);
        else if (c == '\n') buf_append(out, "\\n", 2);
        else if (c == '\t') buf_append(out, "\\t", 2);
        else if (c == '\r') buf_append(out, "\\r", 2);
        else if (c < 0x20 || c == 0x7f) buf_appendf(out, "\\x%02x", c);
        else buf_append(out, (const char *)&c, 1);
    }
}

static int window_get(Interp *I, Value self, ObjStr *name, Value *out) {
    (void)I;
    Window *w = (Window *)AS_HANDLE(self)->data;
    if (name->len == 7 && memcmp(name->chars, "is_open", 7) == 0) {
        *out = V_BOOL(win_open_now(w));
        return 1;
    }
    if (name->len == 5 && memcmp(name->chars, "width", 5) == 0) { *out = V_INT(w->w); return 1; }
    if (name->len == 6 && memcmp(name->chars, "height", 6) == 0) { *out = V_INT(w->h); return 1; }
    return 0;
}

static bool window_repr(Interp *I, Value self, Buf *out) {
    (void)I;
    Window *w = (Window *)AS_HANDLE(self)->data;
    bool open = win_open_now(w); /* a dead native window shows as closed */
    buf_append(out, "<Window \"", 9);
    append_display(out, w->title, w->title_len);
    buf_appendf(out, "\" %dx%d", w->w, w->h);
    if (w->hidden) buf_append(out, " hidden", 7);
    if (!open) buf_append(out, " closed", 7);
    buf_append(out, ">", 1);
    return true;
}

static const char *const WINDOW_ATTRS[] = {"is_open", "width", "height", NULL};
static const HandleType WINDOW_TYPE = {
    "Window", "gui.window()", NULL, window_free, window_mark, window_get, NULL, window_repr, WINDOW_ATTRS,
};

/* ---- widget handles ---------------------------------------------------------------------- */

static void widget_free(void *p) { free(p); } /* the text and callback are GC objects: nothing else to free */

static void widget_mark(Interp *I, void *p) {
    Widget *wd = (Widget *)p;
    gc_mark_value(I, wd->win);
    gc_mark_obj(I, (Obj *)wd->text);
    gc_mark_value(I, wd->on_click);
}

static int widget_attr(const ObjStr *name) { /* 0 x, 1 y, 2 text, -1 other */
    if (name->len == 1 && name->chars[0] == 'x') return 0;
    if (name->len == 1 && name->chars[0] == 'y') return 1;
    if (name->len == 4 && memcmp(name->chars, "text", 4) == 0) return 2;
    return -1;
}

static int widget_get(Interp *I, Value self, ObjStr *name, Value *out) {
    Widget *wd = widget_of(self);
    int k = widget_attr(name);
    if (k < 0) return 0;
    if (wd->removed) {
        nya_raise(I, ERR_VALUE, "This widget was removed.");
        return -1;
    }
    *out = k == 0 ? V_INT(wd->x) : k == 1 ? V_INT(wd->y) : V_OBJ(wd->text);
    return 1;
}

static int widget_set(Interp *I, Value self, ObjStr *name, Value v) {
    Widget *wd = widget_of(self);
    int k = widget_attr(name);
    if (k < 0) return 0;
    if (wd->removed) {
        nya_raise(I, ERR_VALUE, "This widget was removed.");
        return -1;
    }
    const char *kn = WIDGET_NAMES[wd->kind];
    if (k == 2) {
        if (!IS_STR(v)) {
            nya_raise(I, ERR_TYPE, "%s.text must be a string, got %s.", kn, value_type_name(v));
            return -1;
        }
        wd->text = AS_STR(v);
        return 1;
    }
    double d;
    if (IS_INT(v)) d = (double)v.as.i;
    else if (IS_FLOAT(v)) d = v.as.f;
    else {
        nya_raise(I, ERR_TYPE, "%s.%c must be a number, got %s.", kn, k == 0 ? 'x' : 'y', value_type_name(v));
        return -1;
    }
    if (isnan(d) || isinf(d)) {
        nya_raise(I, ERR_VALUE, "%s.%c must be a finite number, got %s.", kn, k == 0 ? 'x' : 'y',
                  isnan(d) ? "nan" : (d < 0 ? "-inf" : "inf"));
        return -1;
    }
    d = floor(d + 0.5);
    if (d > COORD_LIMIT) d = COORD_LIMIT;
    if (d < -COORD_LIMIT) d = -COORD_LIMIT;
    if (k == 0) wd->x = (int)d;
    else wd->y = (int)d;
    return 1;
}

static bool widget_repr(Interp *I, Value self, Buf *out) {
    (void)I;
    Widget *wd = widget_of(self);
    buf_appendf(out, "<%s \"", WIDGET_NAMES[wd->kind]);
    append_display(out, wd->text->chars, wd->text->len);
    buf_append(out, "\"", 1);
    if (wd->removed) buf_append(out, " removed", 8);
    buf_append(out, ">", 1);
    return true;
}

static const char *const WIDGET_ATTRS[] = {"x", "y", "text", NULL};
static const HandleType BUTTON_TYPE = {
    "Button", "w.button()", NULL, widget_free, widget_mark, widget_get, widget_set, widget_repr, WIDGET_ATTRS,
};
static const HandleType LABEL_TYPE = {
    "Label", "w.label()", NULL, widget_free, widget_mark, widget_get, widget_set, widget_repr, WIDGET_ATTRS,
};
static const HandleType TEXTBOX_TYPE = {
    "TextBox", "w.textbox()", NULL, widget_free, widget_mark, widget_get, widget_set, widget_repr, WIDGET_ATTRS,
};

/* ---- gui.window -------------------------------------------------------------------------- */

FN(m_window) {
    FUZZ_REFUSE(I, "gui.window()");
    (void)self;
    BIND("gui.window", 3, "title", "width", "height", "hidden");
    ObjStr *title;
    int wd, ht;
    bool hidden = false;
    if (!arg_str(I, "gui.window", "title", a[0], &title)) return false;
    char sw[48], sh[48];
    if (!arg_coord_s(I, "gui.window", "width", a[1], &wd, sw)) return false;
    if (!arg_coord_s(I, "gui.window", "height", a[2], &ht, sh)) return false;
    if (a[3].type != VAL_UNDEF && !arg_bool(I, "gui.window", "hidden", a[3], &hidden)) return false;
    if (wd < 1 || wd > MAX_WINDOW || ht < 1 || ht > MAX_WINDOW)
        return nya_raise(I, ERR_VALUE, "gui.window() size must be from 1 to %d, got %sx%s.", MAX_WINDOW,
                         sw, sh);
    ObjClan *c = native_clan_get(I, "gui.Window");
    NYA_ASSERT(c);
    Window *w = xmalloc(sizeof *w);
    memset(w, 0, sizeof *w);
    w->w = wd;
    w->h = ht;
    w->hidden = hidden;
    w->title_len = title->len;
    w->title = xmalloc(title->len + 1);
    memcpy(w->title, title->chars, title->len + 1);
    w->I = I;
    /* The canvas is plain malloc: count it toward the GC trigger (and collect first when it would
     * cross it), so abandoned windows are swept before memory piles up. */
    size_t bytes = (size_t)wd * (size_t)ht * sizeof(uint32_t);
    if (!I->in_gc && (I->gc_stress || I->bytes + bytes > I->next_gc)) gc_collect(I);
    if (!canvas_init(&w->cv, wd, ht, 0)) {
        window_free(w);
        return nya_raise(I, ERR_ERROR, "Can't make a %dx%d window: out of memory.", wd, ht);
    }
    w->acct = bytes;
    I->bytes += bytes;
    if (!hidden) {
        /* Only reached for a visible window; the failure path is untested (no goldens may open one). */
        char err[256];
        w->nat = gui_backend_open(w->title, wd, ht, true, err, sizeof err);
        if (!w->nat) {
            window_free(w);
            return nya_raise(I, ERR_ERROR, "%s", err);
        }
    }
    w->open = true;
    return handle_new(I, c, w, out);
}

/* ---- methods ----------------------------------------------------------------------------- */

FN(w_clear) {
    BIND("w.clear", 1, "color");
    Window *w;
    if (!win_self(I, self, "Window.clear", &w)) return false;
    uint32_t col;
    if (!gui_color_arg(I, "w.clear", a[0], &col)) return false;
    canvas_clear(&w->cv, col);
    *out = V_VOID;
    return true;
}

FN(w_rect) {
    BIND("w.rect", 5, "x", "y", "width", "height", "color", "fill");
    Window *w;
    if (!win_self(I, self, "Window.rect", &w)) return false;
    int x, y, wd, ht;
    uint32_t col;
    bool fill = true;
    if (!arg_coord(I, "w.rect", "x", a[0], &x) || !arg_coord(I, "w.rect", "y", a[1], &y) ||
        !arg_coord(I, "w.rect", "width", a[2], &wd) || !arg_coord(I, "w.rect", "height", a[3], &ht) ||
        !gui_color_arg(I, "w.rect", a[4], &col))
        return false;
    if (a[5].type != VAL_UNDEF && !arg_bool(I, "w.rect", "fill", a[5], &fill)) return false;
    canvas_rect(&w->cv, x, y, wd, ht, col, fill);
    *out = V_VOID;
    return true;
}

FN(w_circle) {
    BIND("w.circle", 4, "x", "y", "r", "color", "fill");
    Window *w;
    if (!win_self(I, self, "Window.circle", &w)) return false;
    int x, y, r;
    char sr[48];
    uint32_t col;
    bool fill = true;
    if (!arg_coord(I, "w.circle", "x", a[0], &x) || !arg_coord(I, "w.circle", "y", a[1], &y) ||
        !arg_coord_s(I, "w.circle", "r", a[2], &r, sr) || !gui_color_arg(I, "w.circle", a[3], &col))
        return false;
    if (a[4].type != VAL_UNDEF && !arg_bool(I, "w.circle", "fill", a[4], &fill)) return false;
    if (r < 0) return nya_raise(I, ERR_VALUE, "w.circle() radius must be >= 0, got %s.", sr);
    canvas_circle(&w->cv, x, y, r, col, fill);
    *out = V_VOID;
    return true;
}

FN(w_line) {
    BIND("w.line", 5, "x1", "y1", "x2", "y2", "color", "thick");
    Window *w;
    if (!win_self(I, self, "Window.line", &w)) return false;
    int x1, y1, x2, y2, thick = 1;
    char st[48] = "1";
    uint32_t col;
    if (!arg_coord(I, "w.line", "x1", a[0], &x1) || !arg_coord(I, "w.line", "y1", a[1], &y1) ||
        !arg_coord(I, "w.line", "x2", a[2], &x2) || !arg_coord(I, "w.line", "y2", a[3], &y2) ||
        !gui_color_arg(I, "w.line", a[4], &col))
        return false;
    if (a[5].type != VAL_UNDEF && !arg_coord_s(I, "w.line", "thick", a[5], &thick, st)) return false;
    if (thick < 1 || thick > 100)
        return nya_raise(I, ERR_VALUE, "w.line() thick must be from 1 to 100, got %s.", st);
    canvas_line(&w->cv, x1, y1, x2, y2, col, thick);
    *out = V_VOID;
    return true;
}

FN(w_text) {
    BIND("w.text", 4, "x", "y", "text", "color", "size");
    Window *w;
    if (!win_self(I, self, "Window.text", &w)) return false;
    int x, y, size = 16;
    char ss[48] = "16";
    ObjStr *s;
    uint32_t col;
    if (!arg_coord(I, "w.text", "x", a[0], &x) || !arg_coord(I, "w.text", "y", a[1], &y) ||
        !arg_str(I, "w.text", "text", a[2], &s) || !gui_color_arg(I, "w.text", a[3], &col))
        return false;
    if (a[4].type != VAL_UNDEF && !arg_coord_s(I, "w.text", "size", a[4], &size, ss)) return false;
    if (size < 8 || size > 256)
        return nya_raise(I, ERR_VALUE, "w.text() size must be from 8 to 256, got %s.", ss);
    canvas_text(&w->cv, x, y, s->chars, s->len, col, size);
    *out = V_VOID;
    return true;
}

/* ---- widgets: creation and remove() ----------------------------------------------------- */

/* Makes the widget, puts it at the end of the window's list and returns its handle (*out). `self` is
 * the window's handle (argv, so rooted); text and cb are rooted by the caller (argv). */
static bool widget_make(Interp *I, Value self, Window *w, int kind, int x, int y, int width, ObjStr *text,
                        Value cb, uint32_t color, Value *out) {
    ObjClan *c = native_clan_get(I, kind == WK_BUTTON ? "gui.Button" : kind == WK_LABEL ? "gui.Label" : "gui.TextBox");
    NYA_ASSERT(c);
    Widget *wd = xmalloc(sizeof *wd);
    memset(wd, 0, sizeof *wd);
    wd->kind = kind;
    wd->win = self;
    wd->text = text;
    wd->on_click = cb;
    wd->x = x;
    wd->y = y;
    wd->width = width;
    wd->color = color;
    Value h;
    handle_new(I, c, wd, &h);
    ROOT(I, h);
    if (!w->busy) widgets_compact(w); /* a create/remove loop with no pump can't grow the list (never during a dispatch) */
    if (!w->widgets) w->widgets = list_new(I, 8); /* reachable at once through the (rooted) window */
    list_push(I, w->widgets, h);                  /* roots the list and h itself */
    UNROOT(I, 1);
    *out = h;
    return true;
}

FN(w_button) {
    BIND("w.button", 4, "x", "y", "text", "on_click");
    Window *w;
    if (!win_self(I, self, "Window.button", &w)) return false;
    int x, y;
    ObjStr *s;
    if (!arg_coord(I, "w.button", "x", a[0], &x) || !arg_coord(I, "w.button", "y", a[1], &y) ||
        !arg_str(I, "w.button", "text", a[2], &s) || !arg_func(I, "w.button", "on_click", a[3]))
        return false;
    return widget_make(I, self, w, WK_BUTTON, x, y, 0, s, a[3], 0, out);
}

FN(w_label) {
    BIND("w.label", 3, "x", "y", "text", "color");
    Window *w;
    if (!win_self(I, self, "Window.label", &w)) return false;
    int x, y;
    ObjStr *s;
    uint32_t col = 0xFFFFFF;
    if (!arg_coord(I, "w.label", "x", a[0], &x) || !arg_coord(I, "w.label", "y", a[1], &y) ||
        !arg_str(I, "w.label", "text", a[2], &s))
        return false;
    if (a[3].type != VAL_UNDEF && !gui_color_arg(I, "w.label", a[3], &col)) return false;
    return widget_make(I, self, w, WK_LABEL, x, y, 0, s, V_VOID, col, out);
}

FN(w_textbox) {
    BIND("w.textbox", 3, "x", "y", "width");
    Window *w;
    if (!win_self(I, self, "Window.textbox", &w)) return false;
    int x, y, wd;
    char sw[48];
    if (!arg_coord(I, "w.textbox", "x", a[0], &x) || !arg_coord(I, "w.textbox", "y", a[1], &y) ||
        !arg_coord_s(I, "w.textbox", "width", a[2], &wd, sw))
        return false;
    if (wd < 32 || wd > MAX_WINDOW)
        return nya_raise(I, ERR_VALUE, "w.textbox() width must be from 32 to %d, got %s.", MAX_WINDOW, sw);
    ObjStr *empty = str_intern(I, "", 0);
    return widget_make(I, self, w, WK_TEXTBOX, x, y, wd, empty, V_VOID, 0, out);
}

/* remove(): marks the widget; it stops drawing, hit-testing and dispatching at once and leaves the
 * window's list at the next pump. Works on a closed window and twice. Shared by the three clans. */
FN(w_widget_remove) {
    BIND0("widget.remove");
    if (!IS_HANDLE(self) ||
        (AS_HANDLE(self)->type != &BUTTON_TYPE && AS_HANDLE(self)->type != &LABEL_TYPE &&
         AS_HANDLE(self)->type != &TEXTBOX_TYPE))
        return nya_raise(I, ERR_TYPE, "remove() needs a Button, Label or TextBox to work on.");
    Widget *wd = widget_of(self);
    wd->removed = true;
    wd->pressed = wd->focused = wd->fire = false;
    *out = V_VOID;
    return true;
}

/* show() on an OPEN window: pump first, then draw the widgets and present. The pump may
 * close the window (a close raw or a callback), in which case nothing is drawn or presented. */
static bool win_show_open(Interp *I, Value self, Window *w) {
    if (!gui_pump(I, self)) return false;
    if (w->open) widgets_draw(w);
    if (w->open && w->nat) gui_backend_present(w->nat, &w->cv);
    return true;
}

FN(w_show) {
    BIND0("w.show");
    Window *w;
    if (!win_self(I, self, "Window.show", &w)) return false;
    if (!win_show_open(I, self, w)) return false;
    *out = V_VOID;
    return true;
}

/* ---- gui.run ------------------------------------------------------------------------ */

/* One gui.run at a time per Interp. Cleared on every exit path of m_run (normal, frame/show error,
 * ERR_EXIT, ERR_GEN_CLOSE, ERR_INTERRUPT: all of them come back through call_value as a false return). */
static Interp *gui_running_in = NULL;

FN(m_run) {
    FUZZ_REFUSE(I, "gui.run()");
    (void)self;
    BIND("gui.run", 2, "w", "frame", "fps");
    void *d;
    if (!handle_self(I, a[0], &WINDOW_TYPE, "gui.run", &d)) return false;
    Window *w = (Window *)d;
    if (!arg_func(I, "gui.run", "frame", a[1])) return false;
    double fps = 60;
    if (a[2].type != VAL_UNDEF) {
        if (!IS_INT(a[2]) && !IS_FLOAT(a[2]))
            return nya_raise(I, ERR_TYPE,
                             "gui.run() argument 'fps' must be a number from 1 to 1000, got %s.",
                             value_type_name(a[2]));
        if (!arg_num(I, "gui.run", "fps", a[2], &fps)) return false;
        if (!(fps >= 1 && fps <= 1000)) { /* NaN fails too */
            char s[48];
            show_num(a[2], s, sizeof s);
            return nya_raise(I, ERR_VALUE, "gui.run() fps must be from 1 to 1000, got %s.", s);
        }
    }
    if (gui_running_in == I) return nya_raise(I, ERR_VALUE, "gui.run() is already running.");
    Value win = a[0], frame = a[1];
    ROOT(I, win);
    ROOT(I, frame);
    gui_running_in = I;
    const double period = 1.0 / fps;
    const bool timed = !w->hidden; /* hidden: dt is exactly 1/fps and nothing waits */
    double prev = 0, next = 0;
    bool ok = true;
    if (timed) next = plat_monotonic() + period;
    for (bool first = true; win_open_now(w); first = false) {
        if (!gui_pump(I, win)) { ok = false; break; }
        if (!w->open) break; /* the pump saw a close: no frame; the "close" Event stays queued */
        double dt = period;
        if (timed) {
            double now = plat_monotonic();
            if (!first) dt = now - prev;
            prev = now;
        }
        Value arg = V_FLOAT(dt), res;
        if (!call_value(I, frame, 1, &arg, NULL, &res)) { ok = false; break; } /* result ignored */
        if (win_open_now(w) && !win_show_open(I, win, w)) { ok = false; break; }
        if (timed) {
            double now = plat_monotonic();
            if (now < next) plat_sleep_interruptible(next - now); /* the next pump polls Ctrl+C */
            next += period;
            now = plat_monotonic();
            if (next < now) next = now; /* fell behind: no catch-up burst */
        }
    }
    gui_running_in = NULL;
    UNROOT(I, 2);
    if (!ok) return false;
    *out = V_VOID;
    return true;
}

FN(w_close) {
    BIND0("w.close");
    void *d;
    if (!handle_self(I, self, &WINDOW_TYPE, "Window.close", &d)) return false;
    win_close_all((Window *)d);
    *out = V_VOID;
    return true;
}

FN(w_pixel) {
    BIND("w.pixel", 2, "x", "y");
    Window *w;
    if (!win_self(I, self, "Window.pixel", &w)) return false;
    int x, y;
    char sx[48], sy[48];
    if (!arg_coord_s(I, "w.pixel", "x", a[0], &x, sx) || !arg_coord_s(I, "w.pixel", "y", a[1], &y, sy)) return false;
    if (x < 0 || y < 0 || x >= w->w || y >= w->h)
        return nya_raise(I, ERR_INDEX, "Pixel (%s, %s) is outside the %dx%d window.", sx, sy, w->w, w->h);
    uint32_t c = canvas_get(&w->cv, x, y);
    ObjTuple *t = tuple_new(I, 3);
    t->items[0] = V_INT((c >> 16) & 255);
    t->items[1] = V_INT((c >> 8) & 255);
    t->items[2] = V_INT(c & 255);
    *out = V_OBJ(t);
    return true;
}

/* ---- events: simulate, _next_event, key_down, mouse -------------------------------------- */

/* Name check with Did-you-mean over a table of C strings; *idx = the index found. */
static bool lookup_name(Interp *I, const char *what, ObjStr *s, const char *const *names, int n, int *idx) {
    for (int i = 0; i < n; i++)
        if (names[i] && strlen(names[i]) == s->len && memcmp(names[i], s->chars, s->len) == 0) {
            *idx = i;
            return true;
        }
    const char *cand[80];
    int nc = 0;
    for (int i = 0; i < n && nc < 80; i++)
        if (names[i]) cand[nc++] = names[i];
    return raise_unknown(I, what, s, best_match(s, cand, nc));
}

/* simulate(kind, key=void, x=void, y=void, button=void, text=void): queues raw input for the
 * next pump. A "text" event is split into one raw per code point. Simulated keys must be names. */
FN(w_simulate) {
    BIND("w.simulate", 1, "kind", "key", "x", "y", "button", "text");
    Window *w;
    if (!win_self(I, self, "Window.simulate", &w)) return false;
    ObjStr *ks;
    int kind;
    if (!arg_str(I, "w.simulate", "kind", a[0], &ks)) return false;
    if (!lookup_name(I, "event kind", ks, KIND_NAMES, 7, &kind)) return false;
    #define GIVEN(v) ((v).type != VAL_UNDEF && (v).type != VAL_VOID)
    bool need_key = kind == GUI_KEY || kind == GUI_KEY_UP;
    bool need_xy = kind == GUI_MOUSE_DOWN || kind == GUI_MOUSE_UP || kind == GUI_MOUSE_MOVE;
    bool need_btn = kind == GUI_MOUSE_DOWN || kind == GUI_MOUSE_UP;
    bool need_text = kind == GUI_TEXT;
    const char *kn = KIND_NAMES[kind];
    if (need_key && !GIVEN(a[1])) return nya_raise(I, ERR_TYPE, "w.simulate() needs key=... for a \"%s\" event.", kn);
    if (need_xy && !GIVEN(a[2])) return nya_raise(I, ERR_TYPE, "w.simulate() needs x=... for a \"%s\" event.", kn);
    if (need_xy && !GIVEN(a[3])) return nya_raise(I, ERR_TYPE, "w.simulate() needs y=... for a \"%s\" event.", kn);
    if (need_btn && !GIVEN(a[4])) return nya_raise(I, ERR_TYPE, "w.simulate() needs button=... for a \"%s\" event.", kn);
    if (need_text && !GIVEN(a[5])) return nya_raise(I, ERR_TYPE, "w.simulate() needs text=... for a \"%s\" event.", kn);
    {
        static const char *const pn[] = {"key", "x", "y", "button", "text"};
        const bool used[5] = {need_key, need_xy, need_xy, need_btn, need_text};
        for (int i = 0; i < 5; i++) /* an argument the kind doesn't use is refused */
            if (!used[i] && GIVEN(a[i + 1]))
                return nya_raise(I, ERR_TYPE, "w.simulate() doesn't take %s=... for a \"%s\" event.", pn[i], kn);
    }
    #undef GIVEN
    GuiRaw r;
    memset(&r, 0, sizeof r);
    r.kind = kind;
    ObjStr *s;
    int idx;
    if (need_key) {
        if (!arg_str(I, "w.simulate", "key", a[1], &s) || !lookup_name(I, "key name", s, KEY_NAMES, NKEYS, &idx))
            return false;
        strcpy(r.key, KEY_NAMES[idx]);
    }
    if (need_xy && (!arg_coord(I, "w.simulate", "x", a[2], &r.x) || !arg_coord(I, "w.simulate", "y", a[3], &r.y)))
        return false;
    if (need_btn) {
        if (!arg_str(I, "w.simulate", "button", a[4], &s) || !lookup_name(I, "button name", s, BUTTON_NAMES, 4, &idx))
            return false;
        r.button = idx;
    }
    if (need_text) {
        if (!arg_str(I, "w.simulate", "text", a[5], &s)) return false;
        size_t i = 0;
        while (i < s->len) { /* one raw per code point (the string is valid UTF-8) */
            unsigned char c = (unsigned char)s->chars[i];
            size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
            if (i + n > s->len) n = s->len - i;
            GuiRaw t = r;
            memcpy(t.text, s->chars + i, n);
            ring_push(&w->sim, SIM_CAP, &t);
            i += n;
        }
    } else {
        ring_push(&w->sim, SIM_CAP, &r);
    }
    *out = V_VOID;
    return true;
}

/* _next_event(): internal (the prelude's events() calls it, and it shows up in dir(w)): pumps an
 * OPEN window, then pops the oldest queued Event or brings back void. A closed window is not
 * pumped and does not raise: the Events queued before it closed (including "close") still drain. */
FN(w_next_event) {
    BIND0("w._next_event");
    void *d;
    if (!handle_self(I, self, &WINDOW_TYPE, "Window._next_event", &d)) return false;
    Window *w = (Window *)d;
    if (win_open_now(w) && !gui_pump(I, self)) return false;
    GuiRaw r;
    if (!ring_pop(&w->queue, &r)) {
        *out = V_VOID;
        return true;
    }
    ObjClan *c = native_clan_get(I, "gui.Event");
    NYA_ASSERT(c);
    Value vals[5];
    vals[0] = V_OBJ(str_intern(I, KIND_NAMES[r.kind], strlen(KIND_NAMES[r.kind])));
    bool key = r.kind == GUI_KEY || r.kind == GUI_KEY_UP;
    bool xy = r.kind == GUI_MOUSE_DOWN || r.kind == GUI_MOUSE_UP || r.kind == GUI_MOUSE_MOVE;
    bool btn = r.kind == GUI_MOUSE_DOWN || r.kind == GUI_MOUSE_UP;
    vals[1] = key ? V_OBJ(str_intern(I, r.key, strlen(r.key))) : V_VOID; /* interned = rooted */
    vals[2] = xy ? V_INT(r.x) : V_VOID;
    vals[3] = xy ? V_INT(r.y) : V_VOID;
    vals[4] = btn && r.button > 0 && r.button < 4
                  ? V_OBJ(str_intern(I, BUTTON_NAMES[r.button], strlen(BUTTON_NAMES[r.button])))
                  : V_VOID;
    return record_new(I, c, vals, out);
}

FN(w_key_down) {
    BIND("w.key_down", 1, "name");
    Window *w;
    if (!win_self(I, self, "Window.key_down", &w)) return false;
    ObjStr *s;
    int idx;
    if (!arg_str(I, "w.key_down", "name", a[0], &s) || !lookup_name(I, "key name", s, KEY_NAMES, NKEYS, &idx))
        return false;
    *out = V_BOOL(w->keys[idx]);
    return true;
}

FN(w_mouse) {
    BIND0("w.mouse");
    Window *w;
    if (!win_self(I, self, "Window.mouse", &w)) return false;
    ObjTuple *t = tuple_new(I, 2);
    t->items[0] = V_INT(w->mx);
    t->items[1] = V_INT(w->my);
    *out = V_OBJ(t);
    return true;
}

/* The prelude: events() is a real generator written in Nyathon and compiled once at module
 * init into a hidden module `<gui>` (not cached in I->modules). The function keeps the module
 * alive (ObjFunction.module) and the Window clan's methods table keeps the function alive; being a
 * clan method it binds like any method: `w.events()`. */
static const char PRELUDE[] =
    "think events(w):\n"
    "    while awake:\n"
    "        cat e = w._next_event()\n"
    "        if e == void:\n"
    "            scratch\n"
    "        drop e\n";

static bool install_prelude(Interp *I, ObjClan *wc) {
    ObjModule *pm = module_new(I, str_intern(I, "<gui>", 5), str_intern(I, "<gui>", 5)); /* display path <gui> */
    ROOT(I, V_OBJ(pm));
    ROOT(I, V_OBJ(wc));
    char *src = xmalloc(sizeof PRELUDE);
    memcpy(src, PRELUDE, sizeof PRELUDE);
    bool ok = module_exec_source(I, pm, src, sizeof PRELUDE - 1, true);
    Value fn;
    if (ok) ok = module_attr_get_c(I, pm, "events", &fn);
    if (ok) ok = table_set(I, &wc->methods, V_OBJ(str_intern(I, "events", 6)), fn);
    UNROOT(I, 2);
    return ok;
}

bool mod_gui_init(Interp *I, ObjModule *m) {
    if (!gui_backend_available())
        return nya_raise(I, ERR_IMPORT, "The gui module isn't available on this system (needs X11).");
    ObjClan *c = handle_clan_new(I, &WINDOW_TYPE);
    if (!native_clan_set(I, "gui.Window", c)) return false;
    static const struct {
        const char *name;
        NativeFn fn;
    } ms[] = {
        {"clear", w_clear}, {"rect", w_rect}, {"circle", w_circle}, {"line", w_line},
        {"text", w_text},   {"show", w_show}, {"close", w_close},   {"pixel", w_pixel},
        {"simulate", w_simulate}, {"_next_event", w_next_event}, {"key_down", w_key_down},
        {"mouse", w_mouse}, {"button", w_button}, {"label", w_label}, {"textbox", w_textbox},
    };
    for (size_t i = 0; i < sizeof ms / sizeof ms[0]; i++) handle_method_add(I, c, ms[i].name, ms[i].fn);
    static const struct {
        const char *key;
        const HandleType *type;
    } wts[] = {{"gui.Button", &BUTTON_TYPE}, {"gui.Label", &LABEL_TYPE}, {"gui.TextBox", &TEXTBOX_TYPE}};
    for (size_t i = 0; i < 3; i++) {
        ObjClan *wc = handle_clan_new(I, wts[i].type);
        ROOT(I, V_OBJ(wc));
        handle_method_add(I, wc, "remove", w_widget_remove);
        bool ok = native_clan_set(I, wts[i].key, wc);
        UNROOT(I, 1);
        if (!ok) return false;
    }
    static const char *const ev_fields[] = {"kind", "key", "x", "y", "button"};
    ObjClan *ev = record_clan_new(I, "Event", "w.events()", ev_fields, 5);
    if (!native_clan_set(I, "gui.Event", ev)) return false;
    if (!install_prelude(I, c)) return false;
    if (!module_add_fn(I, m, "window", "gui.window", m_window)) return false;
    return module_add_fn(I, m, "run", "gui.run", m_run);
}
