/* X11 (Xlib) window backend for the gui module.
 * Only opens the window, copies the Canvas to it with XPutImage and turns X
 * events into GuiRaw events; Nyathon draws every pixel itself.
 *
 * Tested on Arch Linux (libX11 1.8) with gcc and clang under Xvfb: the unit
 * test tests/unit/test_gui_win.c and tools/linux/gui_smoke.sh (xdotool).
 *
 * Design notes:
 *  - One Display connection per window (XOpenDisplay(NULL) in open, closed in
 *    close). That keeps poll simple (it drains only this window's connection)
 *    and a window's failure cannot disturb another one. Cost: a few sockets.
 *    A server whose last client leaves resets itself (Xvfb under xvfb-run does)
 *    and refuses connections for a moment, so the first open also keeps one
 *    extra, idle connection for the rest of the process (`keep_server`).
 *  - Typed text: an input method (XOpenIM/XCreateIC, Xutf8LookupString) gives
 *    compose and dead keys and IMEs. The IM is opened in the user's LC_CTYPE
 *    (or C.UTF-8) and LC_CTYPE is put back right away: the interpreter assumes
 *    the C locale everywhere else. No IM or IC: XLookupString (Latin-1) plus
 *    Unicode keysyms (0x01000000 + code point) instead.
 *  - Key names come from the group-0 keysym (XLookupKeysym(ev, 0)): the first
 *    keyboard layout. With a non-Latin first layout (say Russian first, US
 *    second) letter keys are named "unknown"; documented, not fixed.
 *  - The X error handler is process-wide and never aborts. During open it
 *    records the first error of the window's connection and open fails with
 *    the X error text. After open only errors about the window's own
 *    resources count (the window, its GC or colormap, or an XPutImage): those
 *    are printed once on stderr by poll/present and close the window (the
 *    program sees a "close" event). Other errors on the connection, such as
 *    Xlib's own traffic with an input method server, are ignored, so an IME
 *    can never close a healthy window; an IM server that goes away only drops
 *    the window to the XLookupString fallback (XNDestroyCallback). A lost
 *    connection still ends the process (Xlib's IO error handler cannot return).
 */
#include "gui_backend.h"

#if NYA_POSIX && defined(NYA_HAVE_X11)

#include <locale.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#define RING_CAP 1024
#define BASE_EVENTS                                                                                      \
    (KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | ExposureMask | \
     FocusChangeMask | StructureNotifyMask)

struct GuiNative {
    Display *dpy;              /* this window's own connection */
    Window win;                /* 0 once destroyed */
    GC gc;
    Colormap cmap;             /* only when we made one for a non-default visual */
    bool own_cmap;
    XImage *img;               /* wraps front */
    uint32_t *front;           /* w*h pixels in the server's format (what Expose copies again) */
    bool open;                 /* false once the close button was used */
    bool detectable;           /* XkbSetDetectableAutoRepeat worked */
    int w, h;
    int depth;
    unsigned shift[3], maxv[3];  /* r, g, b channel position and maximum in the pixel */
    uint32_t unused_bits;      /* bits outside the colour masks, set to 1 (opaque alpha on depth 32) */
    bool lsb;                  /* image byte order is LSBFirst */
    Atom wm_protocols, wm_delete;
    XIM im;                    /* input method and context, or NULL (XLookupString fallback) */
    XIC ic;
    bool opening;              /* inside gui_backend_open: every error on the connection counts */
    XID win_id, gc_id;         /* our resources (kept after the window is destroyed) */
    int xerr_code;             /* first X error that counts (0 = none) */
    unsigned xerr_req, xerr_minor;
    bool xerr_reported;
    GuiNative *next_live;      /* every window with a connection: the error handler's list */
    GuiRaw ring[RING_CAP];     /* oldest event dropped when full */
    int head, count;
    char held[256][12];        /* key name of each keycode currently down ("" = up) */
};

static bool handler_installed = false;
static GuiNative *live = NULL;
static Display *keep_server = NULL;

#define REQ_PUT_IMAGE 72 /* X_PutImage (X11/Xproto.h): only present() sends it */

/* Process-wide: records the first error that concerns the window whose connection it came from:
 * any error while it opens, afterwards only errors about its own resources (window, GC, own colormap)
 * or an XPutImage. Errors on another connection (keep_server, which sends no requests) and other
 * errors (Xlib's input method traffic) are ignored. Never calls Xlib. */
static int nya_x_error(Display *d, XErrorEvent *e) {
    for (GuiNative *n = live; n; n = n->next_live) {
        if (n->dpy == d) {
            bool ours = n->opening || e->request_code == REQ_PUT_IMAGE ||
                        (n->win_id && e->resourceid == n->win_id) || (n->gc_id && e->resourceid == n->gc_id) ||
                        (n->own_cmap && e->resourceid == n->cmap);
            if (ours && !n->xerr_code) {
                n->xerr_code = e->error_code ? e->error_code : 255;
                n->xerr_req = e->request_code;
                n->xerr_minor = e->minor_code;
            }
            break;
        }
    }
    return 0; /* the default handler would print and exit the process */
}

static void live_remove(GuiNative *n) {
    for (GuiNative **p = &live; *p; p = &(*p)->next_live) {
        if (*p == n) {
            *p = n->next_live;
            return;
        }
    }
}

/* Ends text input for the window: the IC goes before the window it points at (every close path
 * calls this before XDestroyWindow), then the IM. Typing falls back to XLookupString. */
static void drop_input(GuiNative *n) {
    if (n->ic) {
        XUnsetICFocus(n->ic);
        XDestroyIC(n->ic);
        n->ic = NULL;
    }
    if (n->im) {
        XCloseIM(n->im);
        n->im = NULL;
    }
}

/* XNDestroyCallback: the IM server went away. Xlib has already freed the IM and its ICs, so they are
 * only forgotten (never destroyed again); the window keeps working with the XLookupString fallback. */
static void im_destroyed(XIM im, XPointer client_data, XPointer call_data) {
    (void)im;
    (void)call_data;
    GuiNative *n = (GuiNative *)client_data;
    n->ic = NULL;
    n->im = NULL;
}

/* "BadWindow (invalid Window parameter) in X_PutImage" for the recorded error. */
static void x_error_text(GuiNative *n, char *out, size_t len) {
    char what[160] = "", req[80] = "", num[16];
    XGetErrorText(n->dpy, n->xerr_code, what, (int)sizeof what);
    snprintf(num, sizeof num, "%u", n->xerr_req);
    XGetErrorDatabaseText(n->dpy, "XRequest", num, "", req, (int)sizeof req);
    if (!what[0]) snprintf(what, sizeof what, "error %d", n->xerr_code);
    if (req[0]) snprintf(out, len, "%s in %s", what, req);
    else snprintf(out, len, "%s in request %u.%u", what, n->xerr_req, n->xerr_minor);
}

/* Copies a key name (both buffers are 12 bytes). A plain loop: gcc's -Wrestrict can't tell that
 * two arrays inside the same GuiNative never overlap and rejects snprintf here. */
static void copy_key(char *dst, const char *src) {
    size_t i = 0;
    for (; i < 11 && src[i]; i++) dst[i] = src[i];
    dst[i] = 0;
}

static void set_err(char *err, size_t errlen, const char *msg) {
    if (err && errlen) snprintf(err, errlen, "%s", msg);
}

static GuiRaw *ring_push(GuiNative *n, int kind) {
    if (n->count == RING_CAP) {
        n->head = (n->head + 1) % RING_CAP;
        n->count--;
    }
    GuiRaw *e = &n->ring[(n->head + n->count) % RING_CAP];
    n->count++;
    memset(e, 0, sizeof *e);
    e->kind = kind;
    return e;
}

/* The key name for a keysym (the unshifted one, or a keypad digit). */
static const char *key_name(KeySym ks, char *buf) {
    if (ks >= XK_a && ks <= XK_z) {
        buf[0] = (char)('a' + (ks - XK_a));
        buf[1] = 0;
        return buf;
    }
    if (ks >= XK_A && ks <= XK_Z) { /* letters are lowercase whatever Shift/Caps says */
        buf[0] = (char)('a' + (ks - XK_A));
        buf[1] = 0;
        return buf;
    }
    if (ks >= XK_0 && ks <= XK_9) {
        buf[0] = (char)('0' + (ks - XK_0));
        buf[1] = 0;
        return buf;
    }
    if (ks >= XK_KP_0 && ks <= XK_KP_9) { /* numpad digits (NumLock on) */
        buf[0] = (char)('0' + (ks - XK_KP_0));
        buf[1] = 0;
        return buf;
    }
    if (ks >= XK_F1 && ks <= XK_F12) {
        snprintf(buf, 12, "f%u", (unsigned)(ks - XK_F1 + 1));
        return buf;
    }
    switch (ks) {
    case XK_Left: case XK_KP_Left: return "left";
    case XK_Right: case XK_KP_Right: return "right";
    case XK_Up: case XK_KP_Up: return "up";
    case XK_Down: case XK_KP_Down: return "down";
    case XK_space: return "space";
    case XK_Return: case XK_KP_Enter: return "enter";
    case XK_Escape: return "escape";
    case XK_BackSpace: return "backspace";
    case XK_Tab: case XK_ISO_Left_Tab: return "tab";
    case XK_Shift_L: case XK_Shift_R: return "shift";
    case XK_Control_L: case XK_Control_R: return "ctrl";
    case XK_Alt_L: case XK_Alt_R: return "alt";
    case XK_Delete: case XK_KP_Delete: return "delete";
    case XK_Home: case XK_KP_Home: return "home";
    case XK_End: case XK_KP_End: return "end";
    case XK_Prior: case XK_KP_Prior: return "page_up";   /* XK_Page_Up is the same value */
    case XK_Next: case XK_KP_Next: return "page_down";   /* XK_Page_Down is the same value */
    default: return "unknown";
    }
}

/* The name of a key event. The unshifted keysym of the first layout is
 * used, so Shift+1 is "1" and a Cyrillic layout still gives "a" for the A key;
 * keypad digits come from the full lookup (it knows about NumLock). */
static void event_key_name(XKeyEvent *ke, char *out) {
    char tmp[12], text[16];
    KeySym full = NoSymbol;
    XLookupString(ke, text, (int)sizeof text, &full, NULL);
    if (full >= XK_KP_0 && full <= XK_KP_9) {
        snprintf(out, 12, "%s", key_name(full, tmp));
        return;
    }
    snprintf(out, 12, "%s", key_name(XLookupKeysym(ke, 0), tmp));
}

static void push_text(GuiNative *n, unsigned long cp) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return; /* not a character */
    GuiRaw *e = ring_push(n, GUI_TEXT);
    char *o = e->text;
    if (cp < 0x80) {
        *o++ = (char)cp;
    } else if (cp < 0x800) {
        *o++ = (char)(0xC0 | (cp >> 6));
        *o++ = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        *o++ = (char)(0xE0 | (cp >> 12));
        *o++ = (char)(0x80 | ((cp >> 6) & 0x3F));
        *o++ = (char)(0x80 | (cp & 0x3F));
    } else {
        *o++ = (char)(0xF0 | (cp >> 18));
        *o++ = (char)(0x80 | ((cp >> 12) & 0x3F));
        *o++ = (char)(0x80 | ((cp >> 6) & 0x3F));
        *o++ = (char)(0x80 | (cp & 0x3F));
    }
    *o = 0;
}

/* Typed text, already UTF-8 (from the input method): one GUI_TEXT per character; control characters
 * and malformed bytes are dropped. */
static void push_utf8(GuiNative *n, const unsigned char *s, int len) {
    int i = 0;
    while (i < len) {
        unsigned c = s[i];
        int k = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
        if (k < 0 || i + k >= len) { /* not a lead byte, or the character is cut off */
            i++;
            continue;
        }
        unsigned long cp = k == 0 ? c : k == 1 ? (c & 0x1F) : k == 2 ? (c & 0x0F) : (c & 0x07);
        bool ok = true;
        for (int j = 1; j <= k; j++) {
            if ((s[i + j] & 0xC0) != 0x80) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (s[i + j] & 0x3F);
        }
        static const unsigned long min_cp[4] = {0, 0x80, 0x800, 0x10000};
        if (!ok || cp < min_cp[k]) { /* malformed or overlong: skip the lead byte */
            i++;
            continue;
        }
        i += k + 1;
        if (cp < 32 || cp == 127) continue; /* control characters are keys, not text */
        push_text(n, cp);
    }
}

static void on_key_press(GuiNative *n, XKeyEvent *ke) {
    /* keycode 0 is no key: the input method hands over finished text that way (a compose result) */
    if (ke->keycode != 0) {
        GuiRaw *e = ring_push(n, GUI_KEY);
        event_key_name(ke, e->key);
        if (ke->keycode < 256) copy_key(n->held[ke->keycode], e->key);
    }

    if (ke->state & (ControlMask | Mod1Mask)) return; /* shortcuts are keys, not text */
    if (n->ic) {
        char sbuf[64];
        char *buf = sbuf;
        KeySym ks = NoSymbol;
        Status st = 0;
        int len = Xutf8LookupString(n->ic, ke, buf, (int)sizeof sbuf, &ks, &st);
        if (st == XBufferOverflow && len > 0) { /* a long commit string from an IME */
            buf = (char *)malloc((size_t)len + 1);
            if (!buf) return;
            len = Xutf8LookupString(n->ic, ke, buf, len + 1, &ks, &st);
        }
        if ((st == XLookupChars || st == XLookupBoth) && len > 0) push_utf8(n, (const unsigned char *)buf, len);
        if (buf != sbuf) free(buf);
        return;
    }
    char buf[16];
    KeySym ks = NoSymbol;
    int len = XLookupString(ke, buf, (int)sizeof buf, &ks, NULL);
    if (len == 1) {
        unsigned char c = (unsigned char)buf[0];
        if (c < 32 || c == 127) return; /* control characters are keys, not text */
        push_text(n, c);                /* Latin-1 -> UTF-8 */
    } else if (len == 0 && ks >= 0x01000100 && ks <= 0x0110FFFF) {
        push_text(n, (unsigned long)(ks - 0x01000000)); /* Unicode keysym */
    }
}

static void on_key_release(GuiNative *n, XKeyEvent *ke) {
    GuiRaw *e = ring_push(n, GUI_KEY_UP);
    if (ke->keycode < 256 && n->held[ke->keycode][0]) {
        copy_key(e->key, n->held[ke->keycode]); /* same name as the press */
        n->held[ke->keycode][0] = 0;
    } else {
        event_key_name(ke, e->key);
    }
}

static void release_all_keys(GuiNative *n) {
    for (int kc = 0; kc < 256; kc++) {
        if (n->held[kc][0]) {
            GuiRaw *e = ring_push(n, GUI_KEY_UP);
            copy_key(e->key, n->held[kc]);
            n->held[kc][0] = 0;
        }
    }
}

static void push_button(GuiNative *n, XButtonEvent *be, bool down) {
    int button;
    switch (be->button) {
    case Button1: button = GUI_BTN_LEFT; break;
    case Button2: button = GUI_BTN_MIDDLE; break;
    case Button3: button = GUI_BTN_RIGHT; break;
    default: return; /* 4-7 are the wheel and sideways scroll: ignored */
    }
    GuiRaw *e = ring_push(n, down ? GUI_MOUSE_DOWN : GUI_MOUSE_UP);
    e->button = button;
    e->x = be->x;
    e->y = be->y;
}

/* Copy the converted front image to the window. */
static void put_image(GuiNative *n) {
    if (n->win && n->img) {
        XPutImage(n->dpy, n->win, n->gc, n->img, 0, 0, 0, 0, (unsigned)n->w, (unsigned)n->h);
        XFlush(n->dpy);
    }
}

static void handle_event(GuiNative *n, XEvent *ev) {
    switch (ev->type) {
    case KeyPress:
        on_key_press(n, &ev->xkey);
        break;
    case KeyRelease:
        on_key_release(n, &ev->xkey);
        break;
    case ButtonPress:
        push_button(n, &ev->xbutton, true);
        break;
    case ButtonRelease:
        push_button(n, &ev->xbutton, false);
        break;
    case MotionNotify: {
        GuiRaw *e = ring_push(n, GUI_MOUSE_MOVE);
        e->button = GUI_BTN_NONE;
        e->x = ev->xmotion.x;
        e->y = ev->xmotion.y;
        break;
    }
    case Expose:
        if (ev->xexpose.count == 0) put_image(n); /* the last of a burst repaints everything */
        break;
    case FocusIn:
        if (n->ic) XSetICFocus(n->ic);
        break;
    case FocusOut:
        /* Grabs (a mouse button going down) also send FocusOut; those keep the keys held. */
        if (ev->xfocus.mode == NotifyNormal || ev->xfocus.mode == NotifyUngrab) {
            release_all_keys(n);
            if (n->ic) XUnsetICFocus(n->ic);
        }
        break;
    case MappingNotify: /* the keyboard layout changed (setxkbmap, xdotool typing a missing letter) */
        if (ev->xmapping.request == MappingKeyboard || ev->xmapping.request == MappingModifier)
            XRefreshKeyboardMapping(&ev->xmapping);
        break;
    case ClientMessage:
        if (ev->xclient.message_type == n->wm_protocols && ev->xclient.format == 32 &&
            (Atom)ev->xclient.data.l[0] == n->wm_delete) {
            if (n->open) {
                n->open = false;
                ring_push(n, GUI_CLOSE);
            }
            drop_input(n); /* the IC goes before its window */
            if (n->win) { /* the struct stays valid until gui_backend_close */
                XDestroyWindow(n->dpy, n->win);
                n->win = 0;
                XFlush(n->dpy);
            }
        }
        break;
    case DestroyNotify:
        if (ev->xdestroywindow.window == n->win) { /* destroyed behind our back */
            drop_input(n);
            n->win = 0;
            n->open = false;
        }
        break;
    default:
        break;
    }
}

bool gui_backend_available(void) { return true; }

/* Channel position/maximum from a colour mask: contiguous, at most 8 bits wide, inside 32 bits. */
static bool chan_from_mask(unsigned long mask, unsigned *shift, unsigned *maxv) {
    if (mask == 0 || (mask >> 16 >> 16) != 0) return false;
    unsigned s = 0;
    while (!((mask >> s) & 1ul)) s++;
    unsigned long m = mask >> s;
    if ((m & (m + 1)) != 0 || m > 255) return false;
    *shift = s;
    *maxv = (unsigned)m;
    return true;
}

static void free_native(GuiNative *n) {
    if (n->img) {
        n->img->data = NULL; /* front is ours: XDestroyImage must not free it */
        XDestroyImage(n->img);
    }
    free(n->front);
    drop_input(n); /* before the window */
    if (n->dpy) {
        live_remove(n); /* XCloseDisplay below may still report errors: nobody records them now */
        if (n->gc) XFreeGC(n->dpy, n->gc);
        if (n->win) XDestroyWindow(n->dpy, n->win);
        if (n->own_cmap) XFreeColormap(n->dpy, n->cmap);
        XCloseDisplay(n->dpy);
    }
    free(n);
}

/* The input method and context for typed text (Xutf8LookupString). The IM takes its locale data from
 * LC_CTYPE at XOpenIM; LC_CTYPE goes back to what it was (the C locale) before returning, and Xutf8
 * lookups keep using the IM's own data. Any failure leaves im/ic NULL: the XLookupString fallback. */
static void open_input(GuiNative *n) {
    const char *cur = setlocale(LC_CTYPE, NULL);
    char saved[128];
    snprintf(saved, sizeof saved, "%s", cur ? cur : "C");
    bool ok = setlocale(LC_CTYPE, "") && XSupportsLocale();
    if (!ok) ok = setlocale(LC_CTYPE, "C.UTF-8") && XSupportsLocale();
    if (ok) {
        if (XSetLocaleModifiers("")) n->im = XOpenIM(n->dpy, NULL, NULL, NULL); /* XMODIFIERS (an IME) */
        if (!n->im && XSetLocaleModifiers("@im=none")) n->im = XOpenIM(n->dpy, NULL, NULL, NULL); /* built-in */
    }
    if (n->im) { /* an IM server that dies later only drops this window to the fallback */
        XIMCallback cb;
        cb.client_data = (XPointer)n;
        cb.callback = im_destroyed;
        XSetIMValues(n->im, XNDestroyCallback, &cb, (char *)NULL);
    }
    if (n->im) {
        XIMStyles *styles = NULL;
        XIMStyle style = 0;
        if (!XGetIMValues(n->im, XNQueryInputStyle, &styles, (char *)NULL) && styles) {
            for (int i = 0; i < styles->count_styles && !style; i++)
                if (styles->supported_styles[i] == (XIMPreeditNothing | XIMStatusNothing))
                    style = XIMPreeditNothing | XIMStatusNothing;
            for (int i = 0; i < styles->count_styles && !style; i++)
                if (styles->supported_styles[i] == (XIMPreeditNone | XIMStatusNone))
                    style = XIMPreeditNone | XIMStatusNone;
            XFree(styles);
        }
        if (style)
            n->ic = XCreateIC(n->im, XNInputStyle, style, XNClientWindow, n->win, XNFocusWindow, n->win, (char *)NULL);
        if (n->ic) {
            unsigned long filter = 0; /* events the IM wants to see as well (it filters them in poll) */
            if (XGetICValues(n->ic, XNFilterEvents, &filter, (char *)NULL)) filter = 0;
            XSelectInput(n->dpy, n->win, (long)(BASE_EVENTS | filter));
        } else {
            XCloseIM(n->im);
            n->im = NULL;
        }
    }
    setlocale(LC_CTYPE, saved);
}

GuiNative *gui_backend_open(const char *title_utf8, int w, int h, bool show, char *err, size_t errlen) {
    if (w < 1 || h < 1 || w > 8192 || h > 8192) {
        set_err(err, errlen, "Can't open a window: the size must be from 1 to 8192.");
        return NULL;
    }
    if (!handler_installed) {
        XSetErrorHandler(nya_x_error);
        handler_installed = true;
    }
    Display *dpy = XOpenDisplay(NULL);
    if (!dpy) {
        const char *name = getenv("DISPLAY");
        if (name && name[0]) { /* set, but no server answered (not running, or it refused us) */
            char msg[200];
            snprintf(msg, sizeof msg, "Can't open a window: the X display '%.60s' can't be reached (is it running, and may we use it?).", name);
            set_err(err, errlen, msg);
        } else {
            set_err(err, errlen, "Can't open a window: no display found (is DISPLAY set?).");
        }
        return NULL;
    }
    GuiNative *n = (GuiNative *)calloc(1, sizeof *n);
    if (!n) {
        XCloseDisplay(dpy);
        set_err(err, errlen, "Can't open a window: out of memory.");
        return NULL;
    }
    n->dpy = dpy;
    n->w = w;
    n->h = h;
    n->next_live = live; /* from here on the error handler records this connection's errors */
    live = n;
    n->opening = true;
    /* Keep the server from resetting when this connection closes (see the notes at the top). Idle:
     * it sends no requests; poll drains the events every client gets (MappingNotify). */
    if (!keep_server) keep_server = XOpenDisplay(NULL);

    /* A 24/32-bit TrueColor visual: the default one if it qualifies, else any 24-bit TrueColor one. */
    int screen = XDefaultScreen(dpy);
    Window root = XRootWindow(dpy, screen);
    Visual *vis = XDefaultVisual(dpy, screen);
    int depth = XDefaultDepth(dpy, screen);
    n->cmap = XDefaultColormap(dpy, screen);
    if (!(vis && vis->class == TrueColor && (depth == 24 || depth == 32))) {
        XVisualInfo vi;
        memset(&vi, 0, sizeof vi);
        if (!XMatchVisualInfo(dpy, screen, 24, TrueColor, &vi)) {
            free_native(n);
            set_err(err, errlen,
                    "Can't open a window: the display's color format isn't supported (needs 24 or 32-bit TrueColor).");
            return NULL;
        }
        vis = vi.visual;
        depth = 24;
        n->cmap = XCreateColormap(dpy, root, vis, AllocNone);
        n->own_cmap = true;
    }
    n->depth = depth;
    if (!chan_from_mask(vis->red_mask, &n->shift[0], &n->maxv[0]) ||
        !chan_from_mask(vis->green_mask, &n->shift[1], &n->maxv[1]) ||
        !chan_from_mask(vis->blue_mask, &n->shift[2], &n->maxv[2])) {
        free_native(n);
        set_err(err, errlen,
                "Can't open a window: the display's color format isn't supported (needs 8 bits per color).");
        return NULL;
    }
    uint32_t used = ((uint32_t)n->maxv[0] << n->shift[0]) | ((uint32_t)n->maxv[1] << n->shift[1]) |
                    ((uint32_t)n->maxv[2] << n->shift[2]);
    n->unused_bits = depth == 32 ? ~used : 0; /* opaque alpha if the visual has one */

    n->front = (uint32_t *)calloc((size_t)w * (size_t)h, sizeof(uint32_t));
    if (!n->front) {
        free_native(n);
        set_err(err, errlen, "Can't open a window: out of memory.");
        return NULL;
    }
    n->img = XCreateImage(dpy, vis, (unsigned)depth, ZPixmap, 0, (char *)n->front, (unsigned)w, (unsigned)h, 32, w * 4);
    if (!n->img || n->img->bits_per_pixel != 32) {
        if (n->img) { /* keep front for free_native, which frees it once */
            n->img->data = NULL;
            XDestroyImage(n->img);
            n->img = NULL;
        }
        free_native(n);
        set_err(err, errlen,
                "Can't open a window: the display's color format isn't supported (needs 32 bits per pixel).");
        return NULL;
    }
    n->lsb = n->img->byte_order == LSBFirst;

    XSetWindowAttributes at;
    memset(&at, 0, sizeof at);
    at.background_pixmap = None; /* every pixel is ours: no server-side clearing */
    at.border_pixel = 0;
    at.colormap = n->cmap;
    at.event_mask = BASE_EVENTS;
    n->win = XCreateWindow(dpy, root, 0, 0, (unsigned)w, (unsigned)h, 0, depth, InputOutput, vis,
                           CWBackPixmap | CWBorderPixel | CWColormap | CWEventMask, &at);
    n->gc = XCreateGC(dpy, n->win, 0, NULL);
    n->win_id = n->win;
    n->gc_id = XGContextFromGC(n->gc);

    /* Input focus from window managers that follow the ICCCM "passive" model needs InputHint. */
    XWMHints wmh;
    memset(&wmh, 0, sizeof wmh);
    wmh.flags = InputHint | StateHint;
    wmh.input = True;
    wmh.initial_state = NormalState;
    XSetWMHints(dpy, n->win, &wmh);

    /* Fixed size: min = max. */
    XSizeHints sh;
    memset(&sh, 0, sizeof sh);
    sh.flags = PMinSize | PMaxSize;
    sh.min_width = sh.max_width = w;
    sh.min_height = sh.max_height = h;
    XSetWMNormalHints(dpy, n->win, &sh);

    /* Title: WM_NAME (Latin-1 by convention) and _NET_WM_NAME (UTF-8, what window managers prefer). */
    const char *title = title_utf8 ? title_utf8 : "";
    XStoreName(dpy, n->win, title);
    Atom net_name = XInternAtom(dpy, "_NET_WM_NAME", False);
    Atom utf8 = XInternAtom(dpy, "UTF8_STRING", False);
    XChangeProperty(dpy, n->win, net_name, utf8, 8, PropModeReplace, (const unsigned char *)title, (int)strlen(title));
    static char res_name[] = "nyathon", res_class[] = "Nyathon";
    XClassHint ch;
    ch.res_name = res_name;
    ch.res_class = res_class;
    XSetClassHint(dpy, n->win, &ch);

    /* WM_DELETE_WINDOW: the close button arrives as a ClientMessage instead of killing the connection. */
    n->wm_protocols = XInternAtom(dpy, "WM_PROTOCOLS", False);
    n->wm_delete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(dpy, n->win, &n->wm_delete, 1);

    /* A held key gives repeated KeyPress without KeyRelease in between (else a fallback in poll pairs them). */
    Bool supported = False;
    XkbSetDetectableAutoRepeat(dpy, True, &supported);
    n->detectable = supported ? true : false;

    /* Every request so far has been answered: an error means the window is unusable. */
    XSync(dpy, False);
    if (n->xerr_code) {
        char what[256], msg[320];
        x_error_text(n, what, sizeof what);
        snprintf(msg, sizeof msg, "Can't open a window: the X server refused it (%s).", what);
        set_err(err, errlen, msg);
        free_native(n);
        return NULL;
    }

    /* The input method is optional: an error while setting it up only means typing falls back. */
    open_input(n);
    XSync(dpy, False);
    if (n->xerr_code) {
        drop_input(n);
        XSelectInput(dpy, n->win, (long)BASE_EVENTS);
        XSync(dpy, False);
        n->xerr_code = 0;
    }
    n->opening = false; /* from now on only errors about our own resources count */

    n->open = true;
    if (show) XMapWindow(dpy, n->win);
    XFlush(dpy);
    return n;
}

/* An X error after open: reported once on stderr, and the window closes (a "close" event follows). */
static void check_x_error(GuiNative *n) {
    if (!n->xerr_code || n->xerr_reported) return;
    n->xerr_reported = true;
    char what[256];
    x_error_text(n, what, sizeof what);
    fprintf(stderr, "gui: the X server reported an error for a window (%s); the window was closed.\n", what);
    fflush(stderr);
    if (n->open) {
        n->open = false;
        ring_push(n, GUI_CLOSE);
    }
    drop_input(n); /* the IC goes before its window */
    if (n->win) {
        XDestroyWindow(n->dpy, n->win);
        n->win = 0;
        XFlush(n->dpy);
    }
}

/* Convert the canvas into the server's pixel format. A canvas smaller than the window leaves the old pixels
 * outside it (the module always passes a matching canvas). */
void gui_backend_present(GuiNative *n, const Canvas *c) {
    if (!n || !c || !c->px) return;
    check_x_error(n);
    if (!n->win) return;
    int cw = c->w < n->w ? c->w : n->w;
    int ch = c->h < n->h ? c->h : n->h;
    for (int y = 0; y < ch; y++) {
        const uint32_t *src = c->px + (size_t)y * (size_t)c->w;
        unsigned char *dst = (unsigned char *)(n->front + (size_t)y * (size_t)n->w);
        for (int x = 0; x < cw; x++) {
            uint32_t p = src[x];
            uint32_t r = (p >> 16) & 0xFF, g = (p >> 8) & 0xFF, b = p & 0xFF;
            uint32_t v = (((r * n->maxv[0] + 127) / 255) << n->shift[0]) |
                         (((g * n->maxv[1] + 127) / 255) << n->shift[1]) |
                         (((b * n->maxv[2] + 127) / 255) << n->shift[2]) | n->unused_bits;
            if (n->lsb) {
                dst[0] = (unsigned char)v;
                dst[1] = (unsigned char)(v >> 8);
                dst[2] = (unsigned char)(v >> 16);
                dst[3] = (unsigned char)(v >> 24);
            } else {
                dst[0] = (unsigned char)(v >> 24);
                dst[1] = (unsigned char)(v >> 16);
                dst[2] = (unsigned char)(v >> 8);
                dst[3] = (unsigned char)v;
            }
            dst += 4;
        }
    }
    put_image(n);
}

int gui_backend_poll(GuiNative *n, GuiRaw *out, int max) {
    if (!n) return 0;
    XEvent ev;
    while (XPending(n->dpy) > 0) {
        XNextEvent(n->dpy, &ev);
        if (XFilterEvent(&ev, None)) continue; /* the input method used it (a dead key, an IME) */
        if (ev.type == KeyRelease && !n->detectable && XEventsQueued(n->dpy, QueuedAfterFlush) > 0) {
            /* No detectable auto-repeat: a repeat is a KeyRelease immediately followed by a KeyPress of the
             * same key at the same time. Swallow the release so the key stays down and repeats as "key". */
            XEvent next;
            XPeekEvent(n->dpy, &next);
            if (next.type == KeyPress && next.xkey.keycode == ev.xkey.keycode && next.xkey.time == ev.xkey.time)
                continue;
        }
        handle_event(n, &ev);
    }
    check_x_error(n); /* errors are read with the events */
    if (keep_server) /* only events every client gets (MappingNotify): drop them so they don't pile up */
        while (XPending(keep_server) > 0) XNextEvent(keep_server, &ev);
    int got = 0;
    while (got < max && n->count > 0) {
        out[got++] = n->ring[n->head];
        n->head = (n->head + 1) % RING_CAP;
        n->count--;
    }
    return got;
}

bool gui_backend_is_open(const GuiNative *n) { return n && n->open; }

void gui_backend_close(GuiNative *n) {
    if (!n) return;
    free_native(n);
}

void *gui_backend_x11_display(GuiNative *n) { return n ? (void *)n->dpy : NULL; }

unsigned long gui_backend_x11_window(GuiNative *n) { return n ? (unsigned long)n->win : 0; }

#else
typedef int gui_backend_x11_unused_;
#endif
