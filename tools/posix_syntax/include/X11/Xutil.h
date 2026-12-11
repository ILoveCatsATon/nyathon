/* Stub of <X11/Xutil.h>: only what Nyathon uses (see Xlib.h). */
#ifndef STUB_X11_XUTIL_H
#define STUB_X11_XUTIL_H
#include <X11/Xlib.h>

#define PMinSize (1L << 4)
#define PMaxSize (1L << 5)
#define TrueColor 4

typedef struct {
    long flags;
    int x, y;
    int width, height;
    int min_width, min_height;
    int max_width, max_height;
    int width_inc, height_inc;
    struct { int x; int y; } min_aspect, max_aspect;
    int base_width, base_height;
    int win_gravity;
} XSizeHints;

typedef struct {
    char *res_name;
    char *res_class;
} XClassHint;

typedef struct {
    Visual *visual;
    VisualID visualid;
    int screen;
    int depth;
    int class;
    unsigned long red_mask, green_mask, blue_mask;
    int colormap_size;
    int bits_per_rgb;
} XVisualInfo;

#define InputHint (1L << 0)
#define StateHint (1L << 1)
#define NormalState 1

typedef struct {
    long flags;
    Bool input;
    int initial_state;
    Pixmap icon_pixmap;
    Window icon_window;
    int icon_x, icon_y;
    Pixmap icon_mask;
    XID window_group;
} XWMHints;

int XSetWMHints(Display *, Window, XWMHints *);
void XSetWMNormalHints(Display *, Window, XSizeHints *);
int XSetClassHint(Display *, Window, XClassHint *);
Status XSetWMProtocols(Display *, Window, Atom *, int);
Status XMatchVisualInfo(Display *, int, int, int, XVisualInfo *);
#endif
