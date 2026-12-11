/* Stub of <X11/Xlib.h> (+ the parts of X.h Nyathon uses), modelled on the real declarations and types, for
 * tools/posix_syntax/check.sh only. Not a complete Xlib. Real values are used for every constant so a wrong
 * name or a wrong argument list in src/gui_backend_x11.c fails here the way it would against libX11. */
#ifndef STUB_X11_XLIB_H
#define STUB_X11_XLIB_H
#include <stddef.h>

typedef unsigned long XID;
typedef XID Window;
typedef XID Drawable;
typedef XID Pixmap;
typedef XID Colormap;
typedef XID KeySym;
typedef unsigned long Atom;
typedef unsigned long VisualID;
typedef unsigned long Time;
typedef unsigned char KeyCode;
typedef int Status;
typedef int Bool;
#define True 1
#define False 0
#define None 0L
#define CurrentTime 0L
#define NoSymbol 0L
#define NoEventMask 0L

/* X.h */
#define KeyPressMask (1L << 0)
#define KeyReleaseMask (1L << 1)
#define ButtonPressMask (1L << 2)
#define ButtonReleaseMask (1L << 3)
#define PointerMotionMask (1L << 6)
#define ExposureMask (1L << 15)
#define StructureNotifyMask (1L << 17)
#define FocusChangeMask (1L << 21)
#define KeyPress 2
#define KeyRelease 3
#define ButtonPress 4
#define ButtonRelease 5
#define MotionNotify 6
#define FocusIn 9
#define FocusOut 10
#define Expose 12
#define DestroyNotify 17
#define ClientMessage 33
#define MappingNotify 34
#define MappingModifier 0
#define MappingKeyboard 1
#define MappingPointer 2
#define ControlMask (1 << 2)
#define Mod1Mask (1 << 3)
#define Button1 1
#define Button2 2
#define Button3 3
#define Button4 4
#define Button5 5
#define NotifyNormal 0
#define NotifyGrab 1
#define NotifyUngrab 2
#define NotifyWhileGrabbed 3
#define NotifyAncestor 0
#define InputOutput 1
#define CWBackPixmap (1L << 0)
#define CWBorderPixel (1L << 3)
#define CWEventMask (1L << 11)
#define CWColormap (1L << 13)
#define AllocNone 0
#define PropModeReplace 0
#define LSBFirst 0
#define MSBFirst 1
#define ZPixmap 2
#define QueuedAlready 0
#define QueuedAfterReading 1
#define QueuedAfterFlush 2

typedef struct _XDisplay Display;
typedef struct _XGC *GC;
typedef struct _XExtData XExtData;

typedef struct {
    XExtData *ext_data;
    VisualID visualid;
    int class;
    unsigned long red_mask, green_mask, blue_mask;
    int bits_per_rgb;
    int map_entries;
} Visual;

typedef struct {
    Pixmap background_pixmap;
    unsigned long background_pixel;
    Pixmap border_pixmap;
    unsigned long border_pixel;
    int bit_gravity;
    int win_gravity;
    int backing_store;
    unsigned long backing_planes;
    unsigned long backing_pixel;
    Bool save_under;
    long event_mask;
    long do_not_propagate_mask;
    Bool override_redirect;
    Colormap colormap;
    XID cursor;
} XSetWindowAttributes;

typedef struct {
    int function;
    unsigned long plane_mask;
    unsigned long foreground;
    unsigned long background;
    int line_width;
} XGCValues;

typedef struct _XImage {
    int width, height;
    int xoffset;
    int format;
    char *data;
    int byte_order;
    int bitmap_unit;
    int bitmap_bit_order;
    int bitmap_pad;
    int depth;
    int bytes_per_line;
    int bits_per_pixel;
    unsigned long red_mask, green_mask, blue_mask;
    char *obdata;
    struct funcs {
        struct _XImage *(*create_image)(void);
        int (*destroy_image)(struct _XImage *);
        unsigned long (*get_pixel)(struct _XImage *, int, int);
        int (*put_pixel)(struct _XImage *, int, int, unsigned long);
    } f;
} XImage;
#define XDestroyImage(ximage) ((*((ximage)->f.destroy_image))((ximage)))

typedef struct { int type; unsigned long serial; Bool send_event; Display *display; Window window; } XAnyEvent;
typedef struct {
    int type; unsigned long serial; Bool send_event; Display *display; Window window;
    Window root; Window subwindow; Time time;
    int x, y; int x_root, y_root;
    unsigned int state; unsigned int keycode; Bool same_screen;
} XKeyEvent;
typedef struct {
    int type; unsigned long serial; Bool send_event; Display *display; Window window;
    Window root; Window subwindow; Time time;
    int x, y; int x_root, y_root;
    unsigned int state; unsigned int button; Bool same_screen;
} XButtonEvent;
typedef struct {
    int type; unsigned long serial; Bool send_event; Display *display; Window window;
    Window root; Window subwindow; Time time;
    int x, y; int x_root, y_root;
    unsigned int state; char is_hint; Bool same_screen;
} XMotionEvent;
typedef struct {
    int type; unsigned long serial; Bool send_event; Display *display; Window window;
    int mode; int detail;
} XFocusChangeEvent;
typedef struct {
    int type; unsigned long serial; Bool send_event; Display *display; Window window;
    int x, y; int width, height; int count;
} XExposeEvent;
typedef struct {
    int type; unsigned long serial; Bool send_event; Display *display; Window event; Window window;
} XDestroyWindowEvent;
typedef struct {
    int type; unsigned long serial; Bool send_event; Display *display; Window window;
    Atom message_type; int format;
    union { char b[20]; short s[10]; long l[5]; } data;
} XClientMessageEvent;

typedef struct {
    int type; unsigned long serial; Bool send_event; Display *display; Window window;
    int request; int first_keycode; int count;
} XMappingEvent;

typedef union _XEvent {
    int type;
    XMappingEvent xmapping;
    XAnyEvent xany;
    XKeyEvent xkey;
    XButtonEvent xbutton;
    XMotionEvent xmotion;
    XFocusChangeEvent xfocus;
    XExposeEvent xexpose;
    XDestroyWindowEvent xdestroywindow;
    XClientMessageEvent xclient;
    long pad[24];
} XEvent;

typedef struct {
    int type; Display *display; XID resourceid; unsigned long serial;
    unsigned char error_code; unsigned char request_code; unsigned char minor_code;
} XErrorEvent;

typedef struct _XComposeStatus XComposeStatus;
typedef int (*XErrorHandler)(Display *, XErrorEvent *);

Display *XOpenDisplay(const char *);
int XCloseDisplay(Display *);
int XDefaultScreen(Display *);
Window XRootWindow(Display *, int);
Visual *XDefaultVisual(Display *, int);
int XDefaultDepth(Display *, int);
Colormap XDefaultColormap(Display *, int);
Colormap XCreateColormap(Display *, Window, Visual *, int);
int XFreeColormap(Display *, Colormap);
Window XCreateWindow(Display *, Window, int, int, unsigned int, unsigned int, unsigned int, int, unsigned int,
                     Visual *, unsigned long, XSetWindowAttributes *);
int XDestroyWindow(Display *, Window);
int XMapWindow(Display *, Window);
GC XCreateGC(Display *, Drawable, unsigned long, XGCValues *);
int XFreeGC(Display *, GC);
XImage *XCreateImage(Display *, Visual *, unsigned int, int, int, char *, unsigned int, unsigned int, int, int);
int XPutImage(Display *, Drawable, GC, XImage *, int, int, int, int, unsigned int, unsigned int);
int XFlush(Display *);
int XSync(Display *, Bool);
int XPending(Display *);
int XEventsQueued(Display *, int);
int XNextEvent(Display *, XEvent *);
int XPeekEvent(Display *, XEvent *);
Status XSendEvent(Display *, Window, Bool, long, XEvent *);
Atom XInternAtom(Display *, const char *, Bool);
int XStoreName(Display *, Window, const char *);
int XChangeProperty(Display *, Window, Atom, Atom, int, int, const unsigned char *, int);
KeySym XLookupKeysym(XKeyEvent *, int);
int XLookupString(XKeyEvent *, char *, int, KeySym *, XComposeStatus *);
KeyCode XKeysymToKeycode(Display *, KeySym);
XErrorHandler XSetErrorHandler(XErrorHandler);
int XGetErrorText(Display *, int, char *, int);
int XGetErrorDatabaseText(Display *, const char *, const char *, const char *, char *, int);
int XSelectInput(Display *, Window, long);
int XFree(void *);
int XRefreshKeyboardMapping(XMappingEvent *);

/* Input methods. */
typedef struct _XIM *XIM;
typedef struct _XIC *XIC;
typedef unsigned long XIMStyle;
typedef struct {
    unsigned short count_styles;
    XIMStyle *supported_styles;
} XIMStyles;
struct _XrmHashBucketRec;
#define XIMPreeditNothing 0x0008L
#define XIMPreeditNone 0x0010L
#define XIMStatusNothing 0x0400L
#define XIMStatusNone 0x0800L
#define XNQueryInputStyle "queryInputStyle"
#define XNClientWindow "clientWindow"
#define XNInputStyle "inputStyle"
#define XNFocusWindow "focusWindow"
#define XNFilterEvents "filterEvents"
#define XNDestroyCallback "destroyCallback"
typedef char *XPointer;
typedef void (*XIMProc)(XIM, XPointer, XPointer);
typedef struct {
    XPointer client_data;
    XIMProc callback;
} XIMCallback;
char *XSetIMValues(XIM, ...) __attribute__((sentinel));
typedef XID GContext;
GContext XGContextFromGC(GC);
#define XBufferOverflow -1
#define XLookupNone 1
#define XLookupChars 2
#define XLookupKeySym 3
#define XLookupBoth 4
Bool XSupportsLocale(void);
char *XSetLocaleModifiers(const char *);
XIM XOpenIM(Display *, struct _XrmHashBucketRec *, char *, char *);
Status XCloseIM(XIM);
char *XGetIMValues(XIM, ...) __attribute__((sentinel));
XIC XCreateIC(XIM, ...) __attribute__((sentinel));
void XDestroyIC(XIC);
char *XGetICValues(XIC, ...) __attribute__((sentinel));
void XSetICFocus(XIC);
void XUnsetICFocus(XIC);
int Xutf8LookupString(XIC, XKeyEvent *, char *, int, KeySym *, Status *);
Bool XFilterEvent(XEvent *, Window);
#endif
