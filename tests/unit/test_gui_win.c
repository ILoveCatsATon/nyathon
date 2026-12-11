#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L /* setenv, strdup (the X11 branch) */
#endif
#include "unit.h"

#include <stdbool.h>
#include <string.h>

#include "common.h"
#include "gui_backend.h"
#include "gui_raster.h"

#if NYA_WINDOWS

#include <windows.h>
#include <windowsx.h>

/* Every window here is created hidden (show=false) and never shown. */

static GuiNative *open_hidden_win(char *err, size_t errlen) {
    return gui_backend_open("Nyathon test", 64, 32, false, err, errlen);
}

/* TranslateMessage turns a posted WM_KEYDOWN of a character key into a real
 * WM_CHAR. Bit 31 (transition) makes it look like a release to TranslateMessage,
 * so the test only sees the characters it posts itself. */
#define NOCHAR ((LPARAM)0x80000000u)

static void check_key(const GuiRaw *e, int kind, const char *key) {
    CHECK_INT(e->kind, kind);
    CHECK_STR(e->key, key);
}

static void test_open_hidden(void) {
    char err[256] = "";
    CHECK(gui_backend_available());
    GuiNative *n = open_hidden_win(err, sizeof err);
    CHECK(n != NULL);
    if (!n) {
        printf("  open error: %s\n", err);
        return;
    }
    HWND h = (HWND)gui_backend_win_hwnd(n);
    CHECK(h != NULL && IsWindow(h));
    CHECK(!IsWindowVisible(h));
    RECT r;
    CHECK(GetClientRect(h, &r));
    CHECK_INT(r.right - r.left, 64);
    CHECK_INT(r.bottom - r.top, 32);
    CHECK(gui_backend_is_open(n));
    gui_backend_close(n);
    CHECK(!IsWindow(h));
    gui_backend_close(NULL);

    /* bad sizes fail with a message */
    err[0] = 0;
    CHECK(gui_backend_open("x", 0, 10, false, err, sizeof err) == NULL);
    CHECK(err[0] != 0);
}

static void test_translate(void) {
    char err[256];
    GuiNative *n = open_hidden_win(err, sizeof err);
    CHECK(n != NULL);
    if (!n) return;
    HWND h = (HWND)gui_backend_win_hwnd(n);
    PostMessageW(h, WM_KEYDOWN, VK_LEFT, NOCHAR);
    PostMessageW(h, WM_CHAR, 0xE9, 0);
    PostMessageW(h, WM_KEYDOWN, 'A', NOCHAR);
    PostMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 6));
    PostMessageW(h, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(7, 8));
    PostMessageW(h, WM_LBUTTONUP, 0, MAKELPARAM(7, 8));
    PostMessageW(h, WM_KEYUP, VK_LEFT, 0);
    GuiRaw ev[16];
    int got = gui_backend_poll(n, ev, 16);
    CHECK_INT(got, 7);
    if (got >= 7) {
        check_key(&ev[0], GUI_KEY, "left");
        CHECK_INT(ev[1].kind, GUI_TEXT);
        CHECK_STR(ev[1].text, "\xC3\xA9");
        check_key(&ev[2], GUI_KEY, "a");
        CHECK_INT(ev[3].kind, GUI_MOUSE_DOWN);
        CHECK_INT(ev[3].button, GUI_BTN_LEFT);
        CHECK_INT(ev[3].x, 5);
        CHECK_INT(ev[3].y, 6);
        CHECK_INT(ev[4].kind, GUI_MOUSE_MOVE);
        CHECK_INT(ev[4].x, 7);
        CHECK_INT(ev[4].y, 8);
        CHECK_INT(ev[5].kind, GUI_MOUSE_UP);
        CHECK_INT(ev[5].button, GUI_BTN_LEFT);
        CHECK_INT(ev[5].x, 7);
        CHECK_INT(ev[5].y, 8);
        check_key(&ev[6], GUI_KEY_UP, "left");
    }
    CHECK_INT(gui_backend_poll(n, ev, 16), 0);
    gui_backend_close(n);
    CHECK(!IsWindow(h));
}

static void test_more_translate(void) {
    char err[256];
    GuiNative *n = open_hidden_win(err, sizeof err);
    CHECK(n != NULL);
    if (!n) return;
    HWND h = (HWND)gui_backend_win_hwnd(n);
    /* surrogate pair -> one character (U+1F431, a cat face) */
    PostMessageW(h, WM_CHAR, 0xD83D, 0);
    PostMessageW(h, WM_CHAR, 0xDC31, 0);
    /* control characters are skipped, plain ASCII is text */
    PostMessageW(h, WM_CHAR, 8, 0);
    PostMessageW(h, WM_CHAR, 13, 0);
    PostMessageW(h, WM_CHAR, 'z', 0);
    /* negative coordinates, right/middle buttons, key names */
    PostMessageW(h, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM((WORD)(short)-3, (WORD)(short)-4));
    PostMessageW(h, WM_RBUTTONUP, 0, MAKELPARAM(1, 2));
    PostMessageW(h, WM_MBUTTONDOWN, MK_MBUTTON, MAKELPARAM(1, 2));
    PostMessageW(h, WM_MBUTTONUP, 0, MAKELPARAM(1, 2));
    PostMessageW(h, WM_KEYDOWN, VK_F12, NOCHAR);
    PostMessageW(h, WM_KEYUP, VK_F12, 0);
    PostMessageW(h, WM_SYSKEYDOWN, VK_MENU, NOCHAR);
    PostMessageW(h, WM_SYSKEYUP, VK_MENU, 0);
    PostMessageW(h, WM_KEYDOWN, VK_PRIOR, NOCHAR);
    PostMessageW(h, WM_KEYUP, VK_PRIOR, 0);
    PostMessageW(h, WM_KEYDOWN, VK_F13, NOCHAR);
    PostMessageW(h, WM_KEYUP, VK_F13, 0);
    GuiRaw ev[32];
    int got = gui_backend_poll(n, ev, 32);
    CHECK_INT(got, 14);
    if (got >= 14) {
        CHECK_INT(ev[0].kind, GUI_TEXT);
        CHECK_STR(ev[0].text, "\xF0\x9F\x90\xB1");
        CHECK_INT(ev[1].kind, GUI_TEXT);
        CHECK_STR(ev[1].text, "z");
        CHECK_INT(ev[2].kind, GUI_MOUSE_DOWN);
        CHECK_INT(ev[2].button, GUI_BTN_RIGHT);
        CHECK_INT(ev[2].x, -3);
        CHECK_INT(ev[2].y, -4);
        CHECK_INT(ev[3].kind, GUI_MOUSE_UP);
        CHECK_INT(ev[3].button, GUI_BTN_RIGHT);
        CHECK_INT(ev[4].kind, GUI_MOUSE_DOWN);
        CHECK_INT(ev[4].button, GUI_BTN_MIDDLE);
        CHECK_INT(ev[5].kind, GUI_MOUSE_UP);
        CHECK_INT(ev[5].button, GUI_BTN_MIDDLE);
        check_key(&ev[6], GUI_KEY, "f12");
        check_key(&ev[7], GUI_KEY_UP, "f12");
        check_key(&ev[8], GUI_KEY, "alt");
        check_key(&ev[9], GUI_KEY_UP, "alt");
        check_key(&ev[10], GUI_KEY, "page_up");
        check_key(&ev[11], GUI_KEY_UP, "page_up");
        check_key(&ev[12], GUI_KEY, "unknown");
        check_key(&ev[13], GUI_KEY_UP, "unknown");
    }
    gui_backend_close(n);
}

static void test_killfocus(void) {
    char err[256];
    GuiNative *n = open_hidden_win(err, sizeof err);
    CHECK(n != NULL);
    if (!n) return;
    HWND h = (HWND)gui_backend_win_hwnd(n);
    PostMessageW(h, WM_KEYDOWN, 'W', NOCHAR);
    PostMessageW(h, WM_KEYDOWN, VK_SPACE, NOCHAR);
    PostMessageW(h, WM_KEYDOWN, 'W', NOCHAR); /* auto-repeat: still one held key */
    PostMessageW(h, WM_KEYDOWN, VK_SHIFT, NOCHAR);
    PostMessageW(h, WM_KEYUP, VK_SHIFT, 0);
    PostMessageW(h, WM_KILLFOCUS, 0, 0);
    PostMessageW(h, WM_KILLFOCUS, 0, 0); /* nothing held now: no more events */
    GuiRaw ev[16];
    int got = gui_backend_poll(n, ev, 16);
    CHECK_INT(got, 7);
    int ups = 0, saw_w = 0, saw_space = 0;
    for (int i = 5; i < got; i++) {
        if (ev[i].kind == GUI_KEY_UP) {
            ups++;
            if (strcmp(ev[i].key, "w") == 0) saw_w++;
            if (strcmp(ev[i].key, "space") == 0) saw_space++;
        }
    }
    CHECK_INT(ups, 2);
    CHECK_INT(saw_w, 1);
    CHECK_INT(saw_space, 1);
    gui_backend_close(n);
}

static void test_ring_cap(void) {
    char err[256];
    GuiNative *n = open_hidden_win(err, sizeof err);
    CHECK(n != NULL);
    if (!n) return;
    HWND h = (HWND)gui_backend_win_hwnd(n);
    /* 2000 mouse-move messages with x = index; the newest 1024 survive in order */
    for (int i = 0; i < 2000; i++) PostMessageW(h, WM_MOUSEMOVE, 0, MAKELPARAM(i, 1));
    static GuiRaw ev[3000];
    int got = gui_backend_poll(n, ev, 3000);
    CHECK_INT(got, 1024);
    bool in_order = got == 1024;
    for (int i = 0; in_order && i < got; i++)
        if (ev[i].kind != GUI_MOUSE_MOVE || ev[i].x != 976 + i) in_order = false;
    CHECK(in_order);
    /* a small max leaves the rest queued */
    for (int i = 0; i < 5; i++) PostMessageW(h, WM_MOUSEMOVE, 0, MAKELPARAM(i, 2));
    CHECK_INT(gui_backend_poll(n, ev, 2), 2);
    CHECK_INT(ev[1].x, 1);
    CHECK_INT(gui_backend_poll(n, ev, 10), 3);
    CHECK_INT(ev[0].x, 2);
    CHECK_INT(gui_backend_poll(n, ev, 10), 0);
    gui_backend_close(n);
}

static void test_present_hidden(void) {
    char err[256];
    GuiNative *n = open_hidden_win(err, sizeof err);
    CHECK(n != NULL);
    if (!n) return;
    HWND h = (HWND)gui_backend_win_hwnd(n);
    Canvas c;
    CHECK(canvas_init(&c, 64, 32, 0x336699));
    gui_backend_present(n, &c);
    CHECK(UpdateWindow(h));
    CHECK(!IsWindowVisible(h));
    /* a canvas of another size is clipped, not a crash */
    Canvas small, big;
    CHECK(canvas_init(&small, 10, 5, 0xFFFFFF));
    CHECK(canvas_init(&big, 200, 100, 0xFFFFFF));
    gui_backend_present(n, &small);
    gui_backend_present(n, &big);
    gui_backend_present(n, NULL);
    CHECK(UpdateWindow(h));
    canvas_free(&c);
    canvas_free(&small);
    canvas_free(&big);
    gui_backend_close(n);
    CHECK(!IsWindow(h));
}

static void test_close_message(void) {
    char err[256];
    GuiNative *n = open_hidden_win(err, sizeof err);
    CHECK(n != NULL);
    if (!n) return;
    HWND h = (HWND)gui_backend_win_hwnd(n);
    PostMessageW(h, WM_CLOSE, 0, 0);
    GuiRaw ev[4];
    int got = gui_backend_poll(n, ev, 4);
    CHECK_INT(got, 1);
    if (got >= 1) CHECK_INT(ev[0].kind, GUI_CLOSE);
    CHECK(!gui_backend_is_open(n));
    CHECK(!IsWindow(h));
    /* the struct stays valid until gui_backend_close: poll/present are harmless */
    CHECK_INT(gui_backend_poll(n, ev, 4), 0);
    Canvas c;
    CHECK(canvas_init(&c, 64, 32, 0));
    gui_backend_present(n, &c);
    canvas_free(&c);
    gui_backend_close(n);
}

static void test_two_windows(void) {
    char err[256];
    GuiNative *a = open_hidden_win(err, sizeof err);
    GuiNative *b = gui_backend_open("\xC3\xA9 title", 20, 10, false, err, sizeof err);
    CHECK(a != NULL && b != NULL);
    if (!a || !b) {
        gui_backend_close(a);
        gui_backend_close(b);
        return;
    }
    HWND ha = (HWND)gui_backend_win_hwnd(a), hb = (HWND)gui_backend_win_hwnd(b);
    CHECK(ha != hb);
    wchar_t title[64];
    GetWindowTextW(hb, title, 64);
    CHECK_INT(title[0], 0xE9);
    PostMessageW(hb, WM_KEYDOWN, VK_UP, NOCHAR);
    GuiRaw ev[4];
    CHECK_INT(gui_backend_poll(a, ev, 4), 0);
    CHECK_INT(gui_backend_poll(b, ev, 4), 1);
    /* closing one window with a message still posted for it must not touch freed memory */
    PostMessageW(ha, WM_KEYDOWN, VK_UP, NOCHAR);
    gui_backend_close(a);
    CHECK(!IsWindow(ha));
    CHECK_INT(gui_backend_poll(b, ev, 4), 0);
    gui_backend_close(b);
    CHECK(!IsWindow(hb));
}

static void test_exact_sizes(void) {
    static const int sizes[][2] = {{8192, 8192}, {8192, 1}, {1, 8192}, {4000, 3000}};
    for (int i = 0; i < 4; i++) {
        char err[256] = "";
        GuiNative *n = gui_backend_open("big", sizes[i][0], sizes[i][1], false, err, sizeof err);
        CHECK(n != NULL);
        if (!n) {
            printf("  open error: %s\n", err);
            continue;
        }
        RECT r;
        CHECK(GetClientRect((HWND)gui_backend_win_hwnd(n), &r));
        CHECK_INT(r.right - r.left, sizes[i][0]);
        CHECK_INT(r.bottom - r.top, sizes[i][1]);
        gui_backend_close(n);
    }
}

static void test_edge_cases(void) {
    char err[256];
    GuiNative *n = open_hidden_win(err, sizeof err);
    CHECK(n != NULL);
    if (!n) return;
    HWND h = (HWND)gui_backend_win_hwnd(n);
    GuiRaw ev[16];
    /* WM_CHAR above U+10FFFF is dropped; numpad digits are digits */
    PostMessageW(h, WM_CHAR, 0x110000, 0);
    PostMessageW(h, WM_CHAR, 0xFFFFFF, 0);
    PostMessageW(h, WM_KEYDOWN, VK_NUMPAD7, NOCHAR);
    PostMessageW(h, WM_KEYUP, VK_NUMPAD7, NOCHAR);
    {
        /* Windows may already replace such values; whatever arrives must be valid UTF-8 */
        int c = gui_backend_poll(n, ev, 16), keys = 0;
        for (int i = 0; i < c; i++) {
            if (ev[i].kind == GUI_TEXT) {
                unsigned char b = (unsigned char)ev[i].text[0];
                CHECK(b < 0x80 || (b >= 0xC2 && b <= 0xF4));
            } else {
                keys++;
                if (keys == 1) check_key(&ev[i], GUI_KEY, "7");
                else check_key(&ev[i], GUI_KEY_UP, "7");
            }
        }
        CHECK_INT(keys, 2);
    }
    /* lost capture resets the button state: the next press captures again */
    PostMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(1, 1));
    CHECK_INT(gui_backend_poll(n, ev, 16), 1);
    CHECK(GetCapture() == h);
    ReleaseCapture(); /* sends WM_CAPTURECHANGED with another (NULL) window */
    gui_backend_poll(n, ev, 16);
    CHECK(GetCapture() != h);
    PostMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(2, 2));
    CHECK_INT(gui_backend_poll(n, ev, 16), 1);
    CHECK(GetCapture() == h);
    PostMessageW(h, WM_LBUTTONUP, 0, MAKELPARAM(2, 2));
    CHECK_INT(gui_backend_poll(n, ev, 16), 1);
    CHECK(GetCapture() != h);
    /* capture taken by another window mid-drag: a mouse_up is queued at the last position */
    {
        GuiNative *n2 = open_hidden_win(err, sizeof err);
        CHECK(n2 != NULL);
        if (n2) {
            HWND h2 = (HWND)gui_backend_win_hwnd(n2);
            PostMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(7, 9));
            CHECK_INT(gui_backend_poll(n, ev, 16), 1);
            PostMessageW(h, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(8, 10));
            CHECK_INT(gui_backend_poll(n, ev, 16), 1);
            SetCapture(h2); /* the old owner gets WM_CAPTURECHANGED with h2 */
            int c = gui_backend_poll(n, ev, 16);
            CHECK_INT(c, 2);
            if (c == 2) {
                CHECK_INT(ev[0].kind, GUI_MOUSE_UP);
                CHECK_INT(ev[0].button, GUI_BTN_LEFT);
                CHECK_INT(ev[0].x, 8);
                CHECK_INT(ev[0].y, 10);
                CHECK_INT(ev[1].kind, GUI_MOUSE_UP);
                CHECK_INT(ev[1].button, GUI_BTN_RIGHT);
                CHECK_INT(ev[1].x, 8);
            }
            ReleaseCapture();
            CHECK_INT(gui_backend_poll(n, ev, 16), 0); /* mask cleared: no second mouse_up */
            gui_backend_close(n2);
        }
    }
    /* Alt/F10 menu activation is swallowed; Alt+F4 (SC_CLOSE) still closes */
    PostMessageW(h, WM_SYSCOMMAND, SC_KEYMENU, 0);
    CHECK_INT(gui_backend_poll(n, ev, 16), 0);
    CHECK(gui_backend_is_open(n));
    PostMessageW(h, WM_SYSCOMMAND, SC_CLOSE, 0);
    CHECK_INT(gui_backend_poll(n, ev, 16), 1);
    CHECK_INT(ev[0].kind, GUI_CLOSE);
    CHECK(!gui_backend_is_open(n));
    gui_backend_close(n);
}

static void run_tests(void) {
    test_open_hidden();
    test_translate();
    test_more_translate();
    test_killfocus();
    test_ring_cap();
    test_present_hidden();
    test_close_message();
    test_two_windows();
    test_exact_sizes();
    test_edge_cases();
}

#else /* not Windows */

#if defined(NYA_HAVE_X11)

#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <stdlib.h>

#define NO_DISPLAY_TEXT "Can't open a window: no display found (is DISPLAY set?)."

/* Never-mapped window (show=false): no window ever appears on screen. */
static void send_key(Display *d, Window w, int type, KeySym ks) {
    XEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.xkey.type = type;
    ev.xkey.display = d;
    ev.xkey.window = w;
    ev.xkey.root = w;
    ev.xkey.keycode = XKeysymToKeycode(d, ks);
    ev.xkey.same_screen = True;
    XSendEvent(d, w, False, type == KeyPress ? KeyPressMask : KeyReleaseMask, &ev);
}

static void send_close(Display *d, Window w) {
    XEvent ev;
    memset(&ev, 0, sizeof ev);
    ev.xclient.type = ClientMessage;
    ev.xclient.display = d;
    ev.xclient.window = w;
    ev.xclient.message_type = XInternAtom(d, "WM_PROTOCOLS", False);
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = (long)XInternAtom(d, "WM_DELETE_WINDOW", False);
    ev.xclient.data.l[1] = CurrentTime;
    XSendEvent(d, w, False, NoEventMask, &ev);
}

static void test_no_display(void) {
    const char *old = getenv("DISPLAY");
    char *saved = old ? strdup(old) : NULL;
    unsetenv("DISPLAY");
    char err[256] = "";
    CHECK(gui_backend_available()); /* hidden windows need no display */
    CHECK(gui_backend_open("x", 10, 10, false, err, sizeof err) == NULL);
    CHECK_STR(err, NO_DISPLAY_TEXT);
    /* set, but nothing listens there: its own message, no hang */
    setenv("DISPLAY", ":4321", 1);
    CHECK(gui_backend_open("x", 10, 10, false, err, sizeof err) == NULL);
    CHECK_STR(err, "Can't open a window: the X display ':4321' can't be reached (is it running, and may we use it?).");
    unsetenv("DISPLAY");
    if (saved) {
        setenv("DISPLAY", saved, 1);
        free(saved);
    }
}

static void test_keys_and_close(void) {
    char err[256] = "";
    GuiNative *n = gui_backend_open("Nyathon test", 64, 32, false, err, sizeof err);
    CHECK(n != NULL);
    if (!n) {
        printf("  open error: %s\n", err);
        return;
    }
    Display *d = (Display *)gui_backend_x11_display(n);
    Window w = (Window)gui_backend_x11_window(n);
    CHECK(d != NULL && w != 0);
    CHECK(gui_backend_is_open(n));
    GuiRaw raw[16];

    /* XK_Left then WM_DELETE_WINDOW: "left", then GUI_CLOSE and a closed window. */
    send_key(d, w, KeyPress, XK_Left);
    XSync(d, False);
    int got = gui_backend_poll(n, raw, 16);
    CHECK_INT(got, 1);
    if (got >= 1) {
        CHECK_INT(raw[0].kind, GUI_KEY);
        CHECK_STR(raw[0].key, "left");
    }
    send_key(d, w, KeyRelease, XK_Left);
    send_close(d, w);
    XSync(d, False);
    got = gui_backend_poll(n, raw, 16);
    CHECK_INT(got, 2);
    if (got >= 2) {
        CHECK_INT(raw[0].kind, GUI_KEY_UP);
        CHECK_STR(raw[0].key, "left");
        CHECK_INT(raw[1].kind, GUI_CLOSE);
    }
    CHECK(!gui_backend_is_open(n));
    CHECK_INT(gui_backend_poll(n, raw, 16), 0);
    gui_backend_close(n);
}

static void test_text_and_focus(void) {
    char err[256] = "";
    GuiNative *n = gui_backend_open("Nyathon test", 64, 32, false, err, sizeof err);
    CHECK(n != NULL);
    if (!n) {
        printf("  open error: %s\n", err);
        return;
    }
    Display *d = (Display *)gui_backend_x11_display(n);
    Window w = (Window)gui_backend_x11_window(n);
    GuiRaw raw[16];

    /* 'a' gives key "a" and text "a"; losing focus releases it. */
    send_key(d, w, KeyPress, XK_a);
    XEvent fo;
    memset(&fo, 0, sizeof fo);
    fo.xfocus.type = FocusOut;
    fo.xfocus.display = d;
    fo.xfocus.window = w;
    fo.xfocus.mode = NotifyNormal;
    fo.xfocus.detail = NotifyAncestor;
    XSendEvent(d, w, False, FocusChangeMask, &fo);
    XSync(d, False);
    int got = gui_backend_poll(n, raw, 16);
    CHECK_INT(got, 3);
    if (got >= 3) {
        CHECK_INT(raw[0].kind, GUI_KEY);
        CHECK_STR(raw[0].key, "a");
        CHECK_INT(raw[1].kind, GUI_TEXT);
        CHECK_STR(raw[1].text, "a");
        CHECK_INT(raw[2].kind, GUI_KEY_UP);
        CHECK_STR(raw[2].key, "a");
    }
    gui_backend_close(n);
}

static void test_ring_cap(void) {
    char err[256] = "";
    GuiNative *n = gui_backend_open("Nyathon test", 64, 32, false, err, sizeof err);
    CHECK(n != NULL);
    if (!n) return;
    Display *d = (Display *)gui_backend_x11_display(n);
    Window w = (Window)gui_backend_x11_window(n);
    for (int i = 0; i < 1100; i++) {
        XEvent ev;
        memset(&ev, 0, sizeof ev);
        ev.xmotion.type = MotionNotify;
        ev.xmotion.display = d;
        ev.xmotion.window = w;
        ev.xmotion.x = i;
        ev.xmotion.y = 5;
        XSendEvent(d, w, False, PointerMotionMask, &ev);
    }
    XSync(d, False);
    static GuiRaw raw[2000];
    int got = gui_backend_poll(n, raw, 2000);
    CHECK_INT(got, 1024);
    if (got == 1024) {
        CHECK_INT(raw[0].x, 76); /* the oldest 76 were dropped */
        CHECK_INT(raw[1023].x, 1099);
        CHECK_INT(raw[0].kind, GUI_MOUSE_MOVE);
    }
    gui_backend_close(n);
}

static void test_present_hidden(void) {
    char err[256] = "";
    GuiNative *n = gui_backend_open("Nyathon test", 8, 4, false, err, sizeof err);
    CHECK(n != NULL);
    if (!n) {
        printf("  open error: %s\n", err);
        return;
    }
    Canvas c;
    CHECK(canvas_init(&c, 8, 4, 0x00123456));
    gui_backend_present(n, &c); /* never mapped: must simply not crash */
    canvas_free(&c);
    CHECK(gui_backend_open("x", 0, 10, false, err, sizeof err) == NULL);
    CHECK(err[0] != 0);
    gui_backend_close(n);
}

/* X errors after open. One about another resource (a never-created window id of this client's own
 * range: what Xlib's input method traffic could cause) is ignored and the window stays open. One about
 * the window itself is not swallowed: the window closes (a GUI_CLOSE raw) and the backend prints the
 * error once on stderr. The test destroys the window behind the backend's back, then present() sends an
 * XPutImage to it (BadDrawable); the next present() reports it before any DestroyNotify is read. */
static void test_x_error(void) {
    char err[256] = "";
    GuiNative *n = gui_backend_open("Nyathon test", 16, 16, false, err, sizeof err);
    CHECK(n != NULL);
    if (!n) {
        printf("  open error: %s\n", err);
        return;
    }
    Display *d = (Display *)gui_backend_x11_display(n);
    Window w = (Window)gui_backend_x11_window(n);
    GuiRaw raw[16];
    Canvas c;
    CHECK(canvas_init(&c, 16, 16, 0x00336699));
    CHECK_INT(gui_backend_poll(n, raw, 16), 0); /* no error so far */
    CHECK(gui_backend_is_open(n));

    XMapWindow(d, w + 0x10000); /* BadWindow on an id that isn't ours: ignored */
    XSync(d, False);
    CHECK_INT(gui_backend_poll(n, raw, 16), 0);
    CHECK(gui_backend_is_open(n));
    CHECK(gui_backend_x11_window(n) == w);
    gui_backend_present(n, &c); /* still works */
    XSync(d, False);
    CHECK_INT(gui_backend_poll(n, raw, 16), 0);
    CHECK(gui_backend_is_open(n));

    printf("  (an expected X error message follows)\n");
    fflush(stdout);
    XDestroyWindow(d, w);
    XSync(d, False);
    gui_backend_present(n, &c); /* XPutImage on the dead window */
    XSync(d, False);
    gui_backend_present(n, &c); /* reports it */
    CHECK(!gui_backend_is_open(n));
    CHECK(gui_backend_x11_window(n) == 0);
    int got = gui_backend_poll(n, raw, 16);
    CHECK_INT(got, 1);
    if (got >= 1) CHECK_INT(raw[0].kind, GUI_CLOSE);
    CHECK_INT(gui_backend_poll(n, raw, 16), 0); /* reported once */
    canvas_free(&c);
    gui_backend_close(n);
}

/* Open, close, open again at once: a server that resets when its last client leaves (Xvfb under
 * xvfb-run) must not make the second open fail. */
static void test_reopen(void) {
    char err[256] = "";
    for (int i = 0; i < 3; i++) {
        GuiNative *n = gui_backend_open("Nyathon test", 8, 8, false, err, sizeof err);
        CHECK(n != NULL);
        if (!n) {
            printf("  open %d error: %s\n", i, err);
            return;
        }
        gui_backend_close(n);
    }
}

static void run_tests(void) {
    test_no_display();
    const char *disp = getenv("DISPLAY");
    if (!disp || !disp[0]) {
        printf("  DISPLAY not set: window tests skipped\n");
        return;
    }
    test_keys_and_close();
    test_text_and_focus();
    test_ring_cap();
    test_present_hidden();
    test_x_error();
    test_reopen();
}

#else /* no window system in this build */

static void run_tests(void) {
    char err[64];
    CHECK(!gui_backend_available());
    CHECK(gui_backend_open("x", 10, 10, false, err, sizeof err) == NULL);
}

#endif

#endif

UNIT_MAIN()
