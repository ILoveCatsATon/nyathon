/* Window backend for the gui module. A backend only opens the OS
 * window, copies a Canvas to it and turns OS input into raw events; all
 * drawing is done by gui_raster. Implementations: gui_backend_win.c (Win32 +
 * GDI), gui_backend_x11.c (X11, only with NYA_HAVE_X11), gui_backend_none.c
 * (every build that is neither). Exactly one of them has a body per build. */
#ifndef NYA_GUI_BACKEND_H
#define NYA_GUI_BACKEND_H

#include <stdbool.h>
#include <stddef.h>

#include "common.h"
#include "gui_raster.h"

enum { GUI_KEY, GUI_KEY_UP, GUI_MOUSE_DOWN, GUI_MOUSE_UP, GUI_MOUSE_MOVE, GUI_CLOSE, GUI_TEXT };
enum { GUI_BTN_NONE, GUI_BTN_LEFT, GUI_BTN_RIGHT, GUI_BTN_MIDDLE };

/* key: a key name ("a", "left", "f5", "unknown"...); text: one UTF-8 character. */
typedef struct GuiRaw {
    int kind;
    char key[12];
    int x, y;
    int button;
    char text[8];
} GuiRaw;

typedef struct GuiNative GuiNative;

bool gui_backend_available(void);
/* NULL on failure with `err` set (the text without the "Error: " prefix).
 * show=false: create but never show (tests, hidden windows). */
GuiNative *gui_backend_open(const char *title_utf8, int w, int h, bool show, char *err, size_t errlen);
/* Copy c into the window's front image and repaint. */
void gui_backend_present(GuiNative *n, const Canvas *c);
/* Non-blocking: pumps the OS queue, returns raw events (at most max). */
int gui_backend_poll(GuiNative *n, GuiRaw *out, int max);
/* False once the close button was used. */
bool gui_backend_is_open(const GuiNative *n);
/* Destroys the window and frees n; NULL is fine. */
void gui_backend_close(GuiNative *n);

#if NYA_WINDOWS
/* The window's HWND (for tests), or NULL once it was destroyed. */
void *gui_backend_win_hwnd(GuiNative *n);
#endif

#if NYA_POSIX && defined(NYA_HAVE_X11)
/* The window's Display* and Window id (for tests; Window is 0 once destroyed). */
void *gui_backend_x11_display(GuiNative *n);
unsigned long gui_backend_x11_window(GuiNative *n);
#endif

#endif
