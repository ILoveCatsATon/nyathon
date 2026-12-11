/* "No window system" backend: every build that is neither Windows nor X11
 * (the Makefile defines NYA_HAVE_X11 only when pkg-config finds x11, and then
 * gui_backend_x11.c takes over). Exactly one backend file has a body. */
#include "gui_backend.h"

#if !NYA_WINDOWS && !defined(NYA_HAVE_X11)

bool gui_backend_available(void) { return false; }

GuiNative *gui_backend_open(const char *title_utf8, int w, int h, bool show, char *err, size_t errlen) {
    (void)title_utf8;
    (void)w;
    (void)h;
    (void)show;
    if (err && errlen) err[0] = 0;
    return NULL;
}

void gui_backend_present(GuiNative *n, const Canvas *c) {
    (void)n;
    (void)c;
}

int gui_backend_poll(GuiNative *n, GuiRaw *out, int max) {
    (void)n;
    (void)out;
    (void)max;
    return 0;
}

bool gui_backend_is_open(const GuiNative *n) {
    (void)n;
    return false;
}

void gui_backend_close(GuiNative *n) { (void)n; }

#else
typedef int gui_backend_none_unused_;
#endif
