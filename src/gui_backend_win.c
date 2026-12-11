/* Win32 + GDI window backend for the gui module.
 * Only opens the window, blits the Canvas with SetDIBitsToDevice and turns
 * window messages into GuiRaw events; Nyathon draws every pixel itself. */
#include "gui_backend.h"

#if NYA_WINDOWS

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <windowsx.h>

#define RING_CAP 1024
#define CLASS_NAME L"NyathonGui"

struct GuiNative {
    HWND hwnd;                 /* NULL once destroyed */
    bool open;                 /* false once the close button was used */
    int w, h;                  /* client size */
    uint32_t *front;           /* w*h pixels, 0x00RRGGBB, the image WM_PAINT copies */
    GuiRaw ring[RING_CAP];     /* oldest event dropped when full */
    int head, count;
    bool held[256];            /* virtual keys currently down (for WM_KILLFOCUS) */
    unsigned buttons;          /* mouse buttons down, for SetCapture/ReleaseCapture */
    int last_x, last_y;        /* last mouse position, for the mouse_up queued when capture is lost */
    unsigned high_surrogate;   /* pending first half of a WM_CHAR surrogate pair */
};

static bool class_registered = false;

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

/* The key name for a virtual key code. */
static const char *key_name(unsigned vk, char *buf) {
    if (vk >= 'A' && vk <= 'Z') {
        buf[0] = (char)(vk - 'A' + 'a');
        buf[1] = 0;
        return buf;
    }
    if (vk >= '0' && vk <= '9') {
        buf[0] = (char)vk;
        buf[1] = 0;
        return buf;
    }
    if (vk >= VK_F1 && vk <= VK_F12) {
        snprintf(buf, 12, "f%u", vk - VK_F1 + 1);
        return buf;
    }
    switch (vk) {
    case VK_LEFT: return "left";
    case VK_RIGHT: return "right";
    case VK_UP: return "up";
    case VK_DOWN: return "down";
    case VK_SPACE: return "space";
    case VK_NUMPAD0: case VK_NUMPAD1: case VK_NUMPAD2: case VK_NUMPAD3: case VK_NUMPAD4:
    case VK_NUMPAD5: case VK_NUMPAD6: case VK_NUMPAD7: case VK_NUMPAD8: case VK_NUMPAD9:
        buf[0] = (char)('0' + (vk - VK_NUMPAD0));
        buf[1] = 0;
        return buf;
    case VK_RETURN: return "enter";
    case VK_ESCAPE: return "escape";
    case VK_BACK: return "backspace";
    case VK_TAB: return "tab";
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return "shift";
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return "ctrl";
    case VK_MENU: case VK_LMENU: case VK_RMENU: return "alt";
    case VK_DELETE: return "delete";
    case VK_HOME: return "home";
    case VK_END: return "end";
    case VK_PRIOR: return "page_up";
    case VK_NEXT: return "page_down";
    default: return "unknown";
    }
}

static void push_key(GuiNative *n, int kind, unsigned vk) {
    GuiRaw *e = ring_push(n, kind);
    char tmp[12];
    snprintf(e->key, sizeof e->key, "%s", key_name(vk, tmp));
}

static void push_mouse(GuiNative *n, int kind, int button, LPARAM lp) {
    GuiRaw *e = ring_push(n, kind);
    e->button = button;
    e->x = GET_X_LPARAM(lp);
    e->y = GET_Y_LPARAM(lp);
    n->last_x = e->x;
    n->last_y = e->y;
}

static void mouse_button(GuiNative *n, HWND hwnd, bool down, int button, LPARAM lp) {
    unsigned bit = 1u << button;
    if (down) {
        if (n->buttons == 0) SetCapture(hwnd);
        n->buttons |= bit;
        push_mouse(n, GUI_MOUSE_DOWN, button, lp);
    } else {
        n->buttons &= ~bit;
        if (n->buttons == 0 && GetCapture() == hwnd) ReleaseCapture();
        push_mouse(n, GUI_MOUSE_UP, button, lp);
    }
}

static void push_text(GuiNative *n, unsigned cp) {
    if (cp > 0x10FFFF) return; /* not a character: would encode as invalid UTF-8 */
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

static void on_char(GuiNative *n, unsigned unit) {
    if (unit >= 0xD800 && unit <= 0xDBFF) { /* first half: wait for the second */
        n->high_surrogate = unit;
        return;
    }
    if (unit >= 0xDC00 && unit <= 0xDFFF) {
        if (n->high_surrogate) {
            unsigned cp = 0x10000 + ((n->high_surrogate - 0xD800) << 10) + (unit - 0xDC00);
            n->high_surrogate = 0;
            push_text(n, cp);
        } /* a lone second half is dropped */
        return;
    }
    n->high_surrogate = 0;
    if (unit < 32 || unit == 127) return; /* control characters are keys, not text */
    push_text(n, unit);
}

static void release_all_keys(GuiNative *n) {
    for (unsigned vk = 0; vk < 256; vk++) {
        if (n->held[vk]) {
            n->held[vk] = false;
            push_key(n, GUI_KEY_UP, vk);
        }
    }
}

static void paint(GuiNative *n, HWND hwnd) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    if (dc && n->front) {
        BITMAPINFO bi;
        memset(&bi, 0, sizeof bi);
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = n->w;
        bi.bmiHeader.biHeight = -n->h; /* top-down */
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        SetDIBitsToDevice(dc, 0, 0, (DWORD)n->w, (DWORD)n->h, 0, 0, 0, (UINT)n->h, n->front, &bi,
                          DIB_RGB_COLORS);
    }
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_GETMINMAXINFO) { /* Windows' own minimum would make tiny client areas bigger */
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = 1;
        mm->ptMinTrackSize.y = 1;
        mm->ptMaxTrackSize.x = 16384; /* CreateWindowEx clamps to this: 8192-pixel clients need it */
        mm->ptMaxTrackSize.y = 16384;
        return 0;
    }
    GuiNative *n = (GuiNative *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    if (!n) return DefWindowProcW(hwnd, msg, wp, lp); /* before attach / after detach */
    switch (msg) {
    case WM_PAINT:
        paint(n, hwnd);
        return 0;
    case WM_ERASEBKGND:
        return 1; /* every pixel is ours */
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        n->held[wp & 0xFF] = true;
        push_key(n, GUI_KEY, (unsigned)wp);
        break; /* Alt+F4 and friends still reach DefWindowProc */
    case WM_KEYUP:
    case WM_SYSKEYUP:
        n->held[wp & 0xFF] = false;
        push_key(n, GUI_KEY_UP, (unsigned)wp);
        break;
    case WM_CHAR:
        if (wp <= 0x10FFFF) on_char(n, (unsigned)wp); /* a larger WPARAM is not a character: never truncate it */
        return 0;
    case WM_LBUTTONDOWN: mouse_button(n, hwnd, true, GUI_BTN_LEFT, lp); return 0;
    case WM_LBUTTONUP: mouse_button(n, hwnd, false, GUI_BTN_LEFT, lp); return 0;
    case WM_RBUTTONDOWN: mouse_button(n, hwnd, true, GUI_BTN_RIGHT, lp); return 0;
    case WM_RBUTTONUP: mouse_button(n, hwnd, false, GUI_BTN_RIGHT, lp); return 0;
    case WM_MBUTTONDOWN: mouse_button(n, hwnd, true, GUI_BTN_MIDDLE, lp); return 0;
    case WM_MBUTTONUP: mouse_button(n, hwnd, false, GUI_BTN_MIDDLE, lp); return 0;
    case WM_MOUSEMOVE:
        push_mouse(n, GUI_MOUSE_MOVE, GUI_BTN_NONE, lp);
        return 0;
    case WM_CAPTURECHANGED:
        if ((HWND)lp != hwnd) {
            /* capture lost while a button was down: release each held button at the last position */
            for (int b = GUI_BTN_LEFT; b <= GUI_BTN_MIDDLE; b++) {
                if (n->buttons & (1u << b)) {
                    GuiRaw *e = ring_push(n, GUI_MOUSE_UP);
                    e->button = b;
                    e->x = n->last_x;
                    e->y = n->last_y;
                }
            }
            n->buttons = 0;
        }
        break;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_KEYMENU) return 0; /* Alt/F10 must not enter the modal menu loop */
        break;
    case WM_KILLFOCUS:
        release_all_keys(n);
        break;
    case WM_CLOSE:
        if (n->open) {
            n->open = false;
            ring_push(n, GUI_CLOSE);
        }
        DestroyWindow(hwnd); /* n stays valid until gui_backend_close */
        return 0;
    case WM_DESTROY:
        n->hwnd = NULL;
        n->open = false;
        break;
    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0); /* no later message may touch n */
        break;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

bool gui_backend_available(void) { return true; }

static bool register_class(void) {
    if (class_registered) return true;
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = CLASS_NAME;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    class_registered = true;
    return true;
}

GuiNative *gui_backend_open(const char *title_utf8, int w, int h, bool show, char *err, size_t errlen) {
    if (w < 1 || h < 1 || w > 8192 || h > 8192) {
        set_err(err, errlen, "Can't open a window: the size must be from 1 to 8192.");
        return NULL;
    }
    if (!register_class()) {
        set_err(err, errlen, "Can't open a window: Windows refused to register the window class.");
        return NULL;
    }
    GuiNative *n = (GuiNative *)calloc(1, sizeof *n);
    if (!n) {
        set_err(err, errlen, "Can't open a window: out of memory.");
        return NULL;
    }
    n->w = w;
    n->h = h;
    n->front = (uint32_t *)calloc((size_t)w * (size_t)h, sizeof(uint32_t));
    int tlen = MultiByteToWideChar(CP_UTF8, 0, title_utf8 ? title_utf8 : "", -1, NULL, 0);
    wchar_t *title = (wchar_t *)malloc(sizeof(wchar_t) * (size_t)(tlen > 0 ? tlen : 1));
    if (!n->front || !title) {
        free(n->front);
        free(title);
        free(n);
        set_err(err, errlen, "Can't open a window: out of memory.");
        return NULL;
    }
    if (tlen > 0) MultiByteToWideChar(CP_UTF8, 0, title_utf8 ? title_utf8 : "", -1, title, tlen);
    else title[0] = 0;

    DWORD style = WS_OVERLAPPEDWINDOW & ~(DWORD)(WS_THICKFRAME | WS_MAXIMIZEBOX);
    RECT r = {0, 0, w, h};
    AdjustWindowRectEx(&r, style, FALSE, 0);
    /* No WS_VISIBLE: the window is only shown below, and only when asked. */
    HWND hwnd = CreateWindowExW(0, CLASS_NAME, title, style, CW_USEDEFAULT, CW_USEDEFAULT,
                                r.right - r.left, r.bottom - r.top, NULL, NULL,
                                GetModuleHandleW(NULL), NULL);
    free(title);
    if (!hwnd) {
        free(n->front);
        free(n);
        set_err(err, errlen, "Can't open a window: Windows refused to create it.");
        return NULL;
    }
    n->hwnd = hwnd;
    n->open = true;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)n);
    if (show) {
        ShowWindow(hwnd, SW_SHOW);
        SetForegroundWindow(hwnd); /* keyboard focus even when started from a console */
        SetFocus(hwnd);
    }
    return n;
}

/* A canvas smaller than the window leaves the old pixels outside it (the module always passes a matching canvas). */
void gui_backend_present(GuiNative *n, const Canvas *c) {
    if (!n || !c || !c->px) return;
    int cw = c->w < n->w ? c->w : n->w;
    int ch = c->h < n->h ? c->h : n->h;
    for (int y = 0; y < ch; y++)
        memcpy(n->front + (size_t)y * (size_t)n->w, c->px + (size_t)y * (size_t)c->w,
               (size_t)cw * sizeof(uint32_t));
    if (n->hwnd) {
        InvalidateRect(n->hwnd, NULL, FALSE);
        UpdateWindow(n->hwnd);
    }
}

int gui_backend_poll(GuiNative *n, GuiRaw *out, int max) {
    if (!n) return 0;
    MSG m;
    while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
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
    if (n->hwnd) {
        HWND h = n->hwnd;
        SetWindowLongPtrW(h, GWLP_USERDATA, 0); /* the WndProc must not see n any more */
        n->hwnd = NULL;
        DestroyWindow(h);
    }
    free(n->front);
    free(n);
}

void *gui_backend_win_hwnd(GuiNative *n) { return n ? (void *)n->hwnd : NULL; }

#else
typedef int gui_backend_win_unused_;
#endif
