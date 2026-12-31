// SPDX-License-Identifier: MIT
// The part of Xlib, XRandR, XFixes, XF86VidMode and GLX that the GameMaker runner uses, for one
// fixed full-screen window. No X server: keys come from SDL2 (video.c).
#include "pbshim.h"
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#include <SDL2/SDL_scancode.h>
#include <X11/Xlibint.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/Xresource.h>
#include <X11/keysym.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/xf86vmode.h>
#include <GL/glx.h>
#include <string.h>
#include <stdlib.h>
#include <ifaddrs.h>
#include <dlfcn.h>
#undef XFree
#undef XFlush
#undef Xmalloc
#undef Xfree

int pb_debug;
#define STUB(r, n, a, v) EXPORT r n a { DBG("%s", #n); return v; }
#define UNUSED __attribute__((unused))

static Visual visual;
static Depth depth;
static Screen screen;
static struct _XDisplay *dpy;
enum { ROOT = 1, WIN = 2 };
static long win_mask;
static Bool mapped;

__attribute__((constructor)) static void init(void) {
    const char *e = getenv("PBSHIM_DEBUG");
    pb_debug = e && *e == '1';
    // The log goes through a pipe. A front end can end its reader first: the game must still save and write its cache.
    signal(SIGPIPE, SIG_IGN);
    patch_game();
}

// ---- display ---------------------------------------------------------------------------------
EXPORT Display *XOpenDisplay(const char *name UNUSED) {
    if (dpy) return (Display *)dpy;
    if (video_open()) return NULL;
    dpy = calloc(1, sizeof *dpy);
    visual.visualid = 0x21; visual.class = TrueColor; visual.bits_per_rgb = 8; visual.map_entries = 256;
    visual.red_mask = 0xff0000; visual.green_mask = 0xff00; visual.blue_mask = 0xff;
    depth.depth = 24; depth.nvisuals = 1; depth.visuals = &visual;
    screen.display = (Display *)dpy; screen.root = ROOT; screen.width = pb_w; screen.height = pb_h;
    screen.mwidth = pb_w / 4; screen.mheight = pb_h / 4;
    screen.ndepths = 1; screen.depths = &depth; screen.root_depth = 24; screen.root_visual = &visual;
    screen.cmap = 0x20; screen.white_pixel = 0xffffff;
    dpy->fd = -1; dpy->proto_major_version = 11; dpy->vendor = (char *)"pbshim"; dpy->display_name = (char *)":0";
    dpy->nscreens = 1; dpy->screens = &screen; dpy->min_keycode = 8; dpy->max_keycode = 255;
    dpy->bitmap_unit = 32; dpy->bitmap_pad = 32;
    return (Display *)dpy;
}
EXPORT int XCloseDisplay(Display *d UNUSED) { video_close(); return 0; }
EXPORT int XDefaultScreen(Display *d UNUSED) { return 0; }
EXPORT int XDisplayWidth(Display *d UNUSED, int s UNUSED) { return pb_w; }
EXPORT int XDisplayHeight(Display *d UNUSED, int s UNUSED) { return pb_h; }
EXPORT int XDisplayWidthMM(Display *d UNUSED, int s UNUSED) { return pb_w / 4; }
EXPORT int XDisplayHeightMM(Display *d UNUSED, int s UNUSED) { return pb_h / 4; }
EXPORT int XFree(void *p) { free(p); return 1; }
STUB(int, XFlush, (Display *d UNUSED), 1)
STUB(int, XSync, (Display *d UNUSED, Bool x UNUSED), 1)

static const char *atom_names[256];
static int natoms;
EXPORT Atom XInternAtom(Display *d UNUSED, const char *n, Bool only UNUSED) {
    for (int i = 0; i < natoms; i++) if (!strcmp(atom_names[i], n)) return (Atom)(100 + i);
    if (natoms == 256) return None;
    atom_names[natoms++] = strdup(n);
    return (Atom)(100 + natoms - 1);
}
EXPORT char *XGetAtomName(Display *d UNUSED, Atom a) {
    return strdup(a >= 100 && a < (Atom)(100 + natoms) ? atom_names[a - 100] : "UNKNOWN");
}

// ---- the window ------------------------------------------------------------------------------
EXPORT Window XCreateWindow(Display *d UNUSED, Window p UNUSED, int x UNUSED, int y UNUSED, unsigned w, unsigned h,
                            unsigned b UNUSED, int dep UNUSED, unsigned c UNUSED, Visual *v UNUSED, unsigned long m,
                            XSetWindowAttributes *a) {
    if (a && (m & CWEventMask)) win_mask = a->event_mask;
    static Window next = WIN;      // the game's window first, then the runner's message box
    DBG("window %lu: %ux%u, mask 0x%lx", next, w, h, win_mask);
    return next++;
}
// The game has saved and is only giving its memory back, for seconds, and box64 has its cache to write. A front
// end that is quitting the port does not wait that long: a copy of the process in its own session writes the
// cache, this one ends now.
void exit_with_cache(int status) {
    LOG("end at %llu ms", (unsigned long long)now_us() / 1000);
    pid_t p = status ? -1 : fork();
#ifdef PB_ANDROID
    if (p > 0) host_note(2, "");        // a good end, whatever the signal says
#endif
    if (p > 0) kill(getpid(), SIGKILL);
    if (p == 0) {
        setsid();
        alarm(30);      // a copy made while the game was at work (see quit_limit) could wait for a lock forever
        // the display too: held open, it would show the game's last picture until the cache is written
        for (int fd = 3; fd < 256; fd++) {
            char l[32], t[32] = "";
            snprintf(l, sizeof l, "/proc/self/fd/%d", fd);
            if (readlink(l, t, sizeof t - 1) > 0 && !strncmp(t, "/dev/dri/", 9)) close(fd);
        }
    }
    _exit(status);
}
// Closed inside an online room the game never ends: "Window closed", then a loop that writes nothing (watched for a
// minute). The front end would kill the whole port after three seconds, the launcher with its clean-up too.
static void *quit_limit(void *a UNUSED) {
    usleep(1500000);
    LOG("still closing");
    exit_with_cache(0);
}
EXPORT int XDestroyWindow(Display *d UNUSED, Window w UNUSED) { exit_with_cache(0); return 0; }
STUB(int, XUnmapWindow, (Display *d UNUSED, Window w UNUSED), 1)
STUB(int, XClearWindow, (Display *d UNUSED, Window w UNUSED), 1)
STUB(int, XMoveWindow, (Display *d UNUSED, Window w UNUSED, int x UNUSED, int y UNUSED), 1)
STUB(Status, XIconifyWindow, (Display *d UNUSED, Window w UNUSED, int s UNUSED), 1)
STUB(int, XSetWindowBackground, (Display *d UNUSED, Window w UNUSED, unsigned long p UNUSED), 1)
STUB(int, XSetTransientForHint, (Display *d UNUSED, Window w UNUSED, Window o UNUSED), 1)
STUB(int, XSetStandardProperties, (Display *d UNUSED, Window w UNUSED, const char *n UNUSED, const char *i UNUSED, Pixmap p UNUSED, char **a UNUSED, int c UNUSED, XSizeHints *h UNUSED), 1)
STUB(int, XChangeProperty, (Display *d UNUSED, Window w UNUSED, Atom p UNUSED, Atom t UNUSED, int f UNUSED, int m UNUSED, const unsigned char *x UNUSED, int n UNUSED), 1)
STUB(Status, XSetWMProtocols, (Display *d UNUSED, Window w UNUSED, Atom *p UNUSED, int n UNUSED), 1)
EXPORT void XSetWMName(Display *d UNUSED, Window w UNUSED, XTextProperty *t UNUSED) {}
EXPORT void XSetWMNormalHints(Display *d UNUSED, Window w UNUSED, XSizeHints *h UNUSED) {}
EXPORT Status XStringListToTextProperty(char **l, int n, XTextProperty *t) {
    t->value = (unsigned char *)strdup(n > 0 ? l[0] : "");
    t->encoding = XA_STRING; t->format = 8; t->nitems = strlen((char *)t->value);
    return 1;
}
EXPORT int XGetWindowProperty(Display *d UNUSED, Window w UNUSED, Atom p UNUSED, long o UNUSED, long l UNUSED, Bool del UNUSED,
                              Atom rt UNUSED, Atom *at, int *af, unsigned long *n, unsigned long *after, unsigned char **prop) {
    *at = None; *af = 0; *n = 0; *after = 0; *prop = NULL;
    return Success;
}
EXPORT Status XGetWindowAttributes(Display *d UNUSED, Window w UNUSED, XWindowAttributes *a) {
    memset(a, 0, sizeof *a);
    a->width = pb_w; a->height = pb_h; a->depth = 24; a->visual = &visual; a->root = ROOT; a->class = InputOutput;
    a->map_state = IsViewable; a->screen = &screen; a->colormap = 0x20; a->your_event_mask = win_mask;
    return 1;
}
EXPORT Status XGetGeometry(Display *d UNUSED, Drawable w UNUSED, Window *r, int *x, int *y, unsigned *ww, unsigned *hh, unsigned *b, unsigned *dep) {
    *r = ROOT; *x = *y = 0; *ww = (unsigned)pb_w; *hh = (unsigned)pb_h; *b = 0; *dep = 24;
    return 1;
}
EXPORT Bool XTranslateCoordinates(Display *d UNUSED, Window s UNUSED, Window t UNUSED, int x, int y, int *dx, int *dy, Window *c) {
    *dx = x; *dy = y; *c = None;
    return True;
}
EXPORT int XGetInputFocus(Display *d UNUSED, Window *w, int *r) { *w = WIN; *r = RevertToParent; return 1; }
STUB(int, XSetInputFocus, (Display *d UNUSED, Window w UNUSED, int r UNUSED, Time t UNUSED), 1)

// ---- events ----------------------------------------------------------------------------------
static XEvent queue[64];
static int qn;
static unsigned long serial;
static XEvent *push(int type) {
    if (qn == 64) { memmove(queue, queue + 1, sizeof queue[0] * 63); qn--; }
    XEvent *e = &queue[qn++];
    memset(e, 0, sizeof *e);
    e->type = type;
    e->xany.serial = ++serial; e->xany.display = (Display *)dpy; e->xany.window = WIN;
    return e;
}
// The window never changes. The runner keeps the size it asked for until it is told another one, and
// ignores a notice equal to the last: confirm the request first, then "the user resized it".
static void notice(int w, int h) {
    XEvent *e = push(ConfigureNotify);
    e->xconfigure.event = e->xconfigure.window = WIN; e->xconfigure.width = w; e->xconfigure.height = h;
}
static void configure(int w, int h) {
    if (w != pb_w || h != pb_h) notice(w, h);
    notice(pb_w, pb_h);
}
EXPORT int XResizeWindow(Display *d UNUSED, Window w, unsigned x, unsigned y) { DBG("resize %ux%u", x, y); if (w == WIN) configure((int)x, (int)y); return 1; }
EXPORT int XConfigureWindow(Display *d UNUSED, Window w, unsigned m, XWindowChanges *c) {
    if (w == WIN && (m & (CWWidth | CWHeight))) { DBG("configure %dx%d", c->width, c->height); configure(c->width, c->height); }
    return 1;
}
EXPORT int XMapRaised(Display *d UNUSED, Window w) {
    if (mapped || w != WIN) return 1;
    mapped = True;
    notice(pb_w, pb_h);
    XEvent *e = push(MapNotify); e->xmap.event = e->xmap.window = WIN;
    push(VisibilityNotify);
    e = push(FocusIn); e->xfocus.mode = NotifyNormal; e->xfocus.detail = NotifyAncestor;
    e = push(Expose); e->xexpose.width = pb_w; e->xexpose.height = pb_h;
    return 1;
}
static int quitting;
static void pump(void) {
    pb_event ev;
    while (qn < 60 && video_poll(&ev)) {
        if (ev.type == PB_KEYDOWN || ev.type == PB_KEYUP) {
            XEvent *e = push(ev.type == PB_KEYDOWN ? KeyPress : KeyRelease);
            e->xkey.root = ROOT; e->xkey.same_screen = True; e->xkey.time = (Time)(now_us() / 1000);
            e->xkey.keycode = (unsigned)ev.scancode + 8;
            e->xkey.state = (unsigned)((ev.mods & 3 ? ShiftMask : 0) | (ev.mods & 0xc0 ? ControlMask : 0) |
                                       (ev.mods & 0x100 ? Mod1Mask : 0) | (ev.mods & 0x2000 ? LockMask : 0));
        } else if (ev.type == PB_QUIT) {
            LOG("quit at %llu ms", (unsigned long long)now_us() / 1000);
            pthread_t t;
            if (!quitting++ && !pthread_create(&t, NULL, quit_limit, NULL)) pthread_detach(t);
            XEvent *e = push(ClientMessage);
            e->xclient.message_type = XInternAtom(NULL, "WM_PROTOCOLS", False);
            e->xclient.format = 32;
            e->xclient.data.l[0] = (long)XInternAtom(NULL, "WM_DELETE_WINDOW", False);
        }
    }
}
EXPORT int XPending(Display *d UNUSED) { pump(); if (!qn) patch_step(); return qn; }
EXPORT int XEventsQueued(Display *d UNUSED, int m UNUSED) { pump(); return qn; }
EXPORT int XPeekEvent(Display *d UNUSED, XEvent *e) { if (qn) *e = queue[0]; else memset(e, 0, sizeof *e); return 0; }
EXPORT int XNextEvent(Display *d UNUSED, XEvent *e) {
    if (!qn) { memset(e, 0, sizeof *e); return 0; }
    *e = queue[0];
    DBG("event %d, code %u", e->type, e->type <= KeyRelease ? e->xkey.keycode : 0);
    memmove(queue, queue + 1, sizeof queue[0] * (size_t)--qn);
    return 0;
}
EXPORT Status XSendEvent(Display *d UNUSED, Window w UNUSED, Bool p UNUSED, long m UNUSED, XEvent *e) {
    // _NET_WM_STATE: to full screen or back
    if (e->type == ClientMessage) { DBG("window state %ld", e->xclient.data.l[0]); notice(pb_w - 1, pb_h); notice(pb_w, pb_h); }
    return 1;
}

// ---- keyboard: keycode = SDL scancode + 8, US layout ------------------------------------------
static KeySym keysym(unsigned code, int shift) {
    int s = (int)code - 8;
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return (KeySym)((shift ? 'A' : 'a') + s - SDL_SCANCODE_A);
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_0) return (KeySym)(shift ? "!@#$%^&*()" : "1234567890")[s - SDL_SCANCODE_1];
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F12) return (KeySym)(XK_F1 + s - SDL_SCANCODE_F1);
    if (s >= SDL_SCANCODE_KP_1 && s <= SDL_SCANCODE_KP_9) return (KeySym)(XK_KP_1 + s - SDL_SCANCODE_KP_1);
    static const struct { short s; KeySym k, up; } t[] = {
        {SDL_SCANCODE_RETURN, XK_Return, XK_Return}, {SDL_SCANCODE_ESCAPE, XK_Escape, XK_Escape},
        {SDL_SCANCODE_BACKSPACE, XK_BackSpace, XK_BackSpace}, {SDL_SCANCODE_TAB, XK_Tab, XK_Tab}, {SDL_SCANCODE_SPACE, XK_space, XK_space},
        {SDL_SCANCODE_MINUS, '-', '_'}, {SDL_SCANCODE_EQUALS, '=', '+'}, {SDL_SCANCODE_LEFTBRACKET, '[', '{'},
        {SDL_SCANCODE_RIGHTBRACKET, ']', '}'}, {SDL_SCANCODE_BACKSLASH, '\\', '|'}, {SDL_SCANCODE_SEMICOLON, ';', ':'},
        {SDL_SCANCODE_APOSTROPHE, '\'', '"'}, {SDL_SCANCODE_GRAVE, '`', '~'}, {SDL_SCANCODE_COMMA, ',', '<'},
        {SDL_SCANCODE_PERIOD, '.', '>'}, {SDL_SCANCODE_SLASH, '/', '?'}, {SDL_SCANCODE_CAPSLOCK, XK_Caps_Lock, XK_Caps_Lock},
        {SDL_SCANCODE_INSERT, XK_Insert, XK_Insert}, {SDL_SCANCODE_HOME, XK_Home, XK_Home}, {SDL_SCANCODE_PAGEUP, XK_Prior, XK_Prior},
        {SDL_SCANCODE_DELETE, XK_Delete, XK_Delete}, {SDL_SCANCODE_END, XK_End, XK_End}, {SDL_SCANCODE_PAGEDOWN, XK_Next, XK_Next},
        {SDL_SCANCODE_RIGHT, XK_Right, XK_Right}, {SDL_SCANCODE_LEFT, XK_Left, XK_Left}, {SDL_SCANCODE_DOWN, XK_Down, XK_Down},
        {SDL_SCANCODE_UP, XK_Up, XK_Up}, {SDL_SCANCODE_KP_0, XK_KP_0, XK_KP_0}, {SDL_SCANCODE_KP_ENTER, XK_KP_Enter, XK_KP_Enter},
        {SDL_SCANCODE_LCTRL, XK_Control_L, XK_Control_L}, {SDL_SCANCODE_LSHIFT, XK_Shift_L, XK_Shift_L}, {SDL_SCANCODE_LALT, XK_Alt_L, XK_Alt_L},
        {SDL_SCANCODE_RCTRL, XK_Control_R, XK_Control_R}, {SDL_SCANCODE_RSHIFT, XK_Shift_R, XK_Shift_R}, {SDL_SCANCODE_RALT, XK_Alt_R, XK_Alt_R},
    };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) if (t[i].s == s) return shift ? t[i].up : t[i].k;
    return NoSymbol;
}
EXPORT KeySym XLookupKeysym(XKeyEvent *e, int i) { return keysym(e->keycode, i & 1); }
static int lookup(XKeyEvent *e, char *b, int n, KeySym *k) {
    KeySym s = keysym(e->keycode, !!(e->state & ShiftMask));
    if (k) *k = s;
    int c = s >= 0x20 && s < 0x7f ? (int)s : s == XK_Return || s == XK_KP_Enter ? '\r' : s == XK_BackSpace ? 8 : s == XK_Tab ? 9 :
            s == XK_Escape ? 27 : s == XK_Delete ? 127 : 0;
    if (!c || n < 1 || !b) return 0;
    b[0] = (char)c;
    if (n > 1) b[1] = 0;
    return 1;
}
EXPORT int XLookupString(XKeyEvent *e, char *b, int n, KeySym *k, XComposeStatus *c UNUSED) { return lookup(e, b, n, k); }
EXPORT int Xutf8LookupString(XIC ic UNUSED, XKeyPressedEvent *e, char *b, int n, KeySym *k, Status *st) {
    int r = lookup(e, b, n, k);
    if (st) *st = r ? XLookupBoth : XLookupKeySym;
    return r;
}
static char im, ic;
EXPORT XIM XOpenIM(Display *d UNUSED, XrmDatabase db UNUSED, char *n UNUSED, char *c UNUSED) { return (XIM)(void *)&im; }
EXPORT XIC XCreateIC(XIM i UNUSED, ...) { return (XIC)(void *)&ic; }
EXPORT void XSetICFocus(XIC c UNUSED) {}
STUB(int, XGrabKeyboard, (Display *d UNUSED, Window w UNUSED, Bool o UNUSED, int p UNUSED, int k UNUSED, Time t UNUSED), GrabSuccess)

// ---- pointer, cursors, drawing, selections: nothing to do --------------------------------------
EXPORT Bool XQueryPointer(Display *d UNUSED, Window w UNUSED, Window *r, Window *c, int *rx, int *ry, int *x, int *y, unsigned *m) {
    *r = ROOT; *c = None; *rx = *ry = *x = *y = 0; *m = 0;
    return True;
}
STUB(int, XGrabPointer, (Display *d UNUSED, Window w UNUSED, Bool o UNUSED, unsigned m UNUSED, int p UNUSED, int k UNUSED, Window c UNUSED, Cursor u UNUSED, Time t UNUSED), GrabSuccess)
STUB(int, XWarpPointer, (Display *d UNUSED, Window s UNUSED, Window t UNUSED, int a UNUSED, int b UNUSED, unsigned w UNUSED, unsigned h UNUSED, int x UNUSED, int y UNUSED), 1)
STUB(int, XDefineCursor, (Display *d UNUSED, Window w UNUSED, Cursor c UNUSED), 1)
STUB(int, XUndefineCursor, (Display *d UNUSED, Window w UNUSED), 1)
STUB(int, XFreeCursor, (Display *d UNUSED, Cursor c UNUSED), 1)
STUB(int, XFreePixmap, (Display *d UNUSED, Pixmap p UNUSED), 1)
STUB(Cursor, XCreateFontCursor, (Display *d UNUSED, unsigned s UNUSED), 0x30)
STUB(Cursor, XCreatePixmapCursor, (Display *d UNUSED, Pixmap s UNUSED, Pixmap m UNUSED, XColor *f UNUSED, XColor *b UNUSED, unsigned x UNUSED, unsigned y UNUSED), 0x31)
STUB(Pixmap, XCreateBitmapFromData, (Display *d UNUSED, Drawable w UNUSED, const char *b UNUSED, unsigned x UNUSED, unsigned y UNUSED), 0x32)
STUB(Colormap, XCreateColormap, (Display *d UNUSED, Window w UNUSED, Visual *v UNUSED, int a UNUSED), 0x20)
EXPORT GC XCreateGC(Display *d UNUSED, Drawable w UNUSED, unsigned long m UNUSED, XGCValues *v UNUSED) { return calloc(1, sizeof(struct _XGC)); }
STUB(int, XSetFillStyle, (Display *d UNUSED, GC g UNUSED, int s UNUSED), 1)
STUB(int, XSetFont, (Display *d UNUSED, GC g UNUSED, Font f UNUSED), 1)
STUB(int, XSetForeground, (Display *d UNUSED, GC g UNUSED, unsigned long c UNUSED), 1)
STUB(int, XDrawLine, (Display *d UNUSED, Drawable w UNUSED, GC g UNUSED, int a UNUSED, int b UNUSED, int c UNUSED, int e UNUSED), 1)
STUB(int, XDrawRectangle, (Display *d UNUSED, Drawable w UNUSED, GC g UNUSED, int a UNUSED, int b UNUSED, unsigned c UNUSED, unsigned e UNUSED), 1)
STUB(int, XFillRectangle, (Display *d UNUSED, Drawable w UNUSED, GC g UNUSED, int a UNUSED, int b UNUSED, unsigned c UNUSED, unsigned e UNUSED), 1)
// the runner's own message box (an error) is drawn with these: keep its text in the log
EXPORT int XDrawString(Display *d UNUSED, Drawable w UNUSED, GC g UNUSED, int x UNUSED, int y UNUSED, const char *s, int n) { LOG("message box: %.*s", n, s); return 1; }
EXPORT int XTextWidth(XFontStruct *f UNUSED, const char *s UNUSED, int n) { return n * 8; }
EXPORT XFontStruct *XLoadQueryFont(Display *d UNUSED, const char *n UNUSED) {
    XFontStruct *f = calloc(1, sizeof *f);
    f->ascent = 10; f->descent = 3;
    return f;
}
STUB(int, XConvertSelection, (Display *d UNUSED, Atom s UNUSED, Atom t UNUSED, Atom p UNUSED, Window w UNUSED, Time x UNUSED), 1)
STUB(int, XSetSelectionOwner, (Display *d UNUSED, Atom s UNUSED, Window w UNUSED, Time t UNUSED), 1)

// ---- XFixes, XRandR, XF86VidMode: one 60 Hz mode -----------------------------------------------
EXPORT Bool XFixesQueryExtension(Display *d UNUSED, int *e, int *r) { *e = 90; *r = 150; return True; }
EXPORT Status XFixesQueryVersion(Display *d UNUSED, int *a, int *b) { *a = 5; *b = 0; return 1; }
EXPORT void XFixesSelectSelectionInput(Display *d UNUSED, Window w UNUSED, Atom s UNUSED, unsigned long m UNUSED) {}

EXPORT Bool XRRQueryExtension(Display *d UNUSED, int *e, int *r) { *e = 89; *r = 147; return True; }
EXPORT void XRRSelectInput(Display *d UNUSED, Window w UNUSED, int m UNUSED) {}
EXPORT XRRScreenResources *XRRGetScreenResources(Display *d UNUSED, Window w UNUSED) {
    struct all { XRRScreenResources r; RRCrtc crtc; RROutput out; XRRModeInfo mode; } *a = calloc(1, sizeof *a);
    a->crtc = 0x40; a->out = 0x41;
    a->mode.id = 0x42; a->mode.width = (unsigned)pb_w; a->mode.height = (unsigned)pb_h; a->mode.name = (char *)"panel";
    a->mode.hTotal = 800; a->mode.vTotal = 525; a->mode.dotClock = 800 * 525 * 60;
    a->r.ncrtc = a->r.noutput = a->r.nmode = 1;
    a->r.crtcs = &a->crtc; a->r.outputs = &a->out; a->r.modes = &a->mode;
    return &a->r;
}
EXPORT void XRRFreeScreenResources(XRRScreenResources *r) { free(r); }
EXPORT XRRCrtcInfo *XRRGetCrtcInfo(Display *d UNUSED, XRRScreenResources *r UNUSED, RRCrtc c UNUSED) {
    struct all { XRRCrtcInfo i; RROutput out; } *a = calloc(1, sizeof *a);
    a->out = 0x41;
    a->i.width = (unsigned)pb_w; a->i.height = (unsigned)pb_h; a->i.mode = 0x42; a->i.rotation = a->i.rotations = RR_Rotate_0;
    a->i.noutput = a->i.npossible = 1; a->i.outputs = a->i.possible = &a->out;
    return &a->i;
}
EXPORT void XRRFreeCrtcInfo(XRRCrtcInfo *i) { free(i); }

EXPORT Bool XF86VidModeQueryVersion(Display *d UNUSED, int *a, int *b) { *a = 2; *b = 2; return True; }
EXPORT Bool XF86VidModeGetAllModeLines(Display *d UNUSED, int s UNUSED, int *n, XF86VidModeModeInfo ***m) {
    struct all { XF86VidModeModeInfo *p[2]; XF86VidModeModeInfo i; } *a = calloc(1, sizeof *a);
    a->i.dotclock = 25200; a->i.hdisplay = (unsigned short)pb_w; a->i.vdisplay = (unsigned short)pb_h; a->i.htotal = 800; a->i.vtotal = 525;
    a->p[0] = &a->i;
    *n = 1; *m = a->p;
    return True;
}
STUB(Bool, XF86VidModeSetViewPort, (Display *d UNUSED, int s UNUSED, int x UNUSED, int y UNUSED), True)
STUB(Bool, XF86VidModeSwitchToMode, (Display *d UNUSED, int s UNUSED, XF86VidModeModeInfo *m UNUSED), True)

// ---- GLX -------------------------------------------------------------------------------------
EXPORT XVisualInfo *glXChooseVisual(Display *d UNUSED, int s UNUSED, int *a UNUSED) {
    XVisualInfo *v = calloc(1, sizeof *v);
    v->visual = &visual; v->visualid = visual.visualid; v->depth = 24; v->class = TrueColor;
    v->red_mask = 0xff0000; v->green_mask = 0xff00; v->blue_mask = 0xff; v->colormap_size = 256; v->bits_per_rgb = 8;
    return v;
}
static int glxctx;
EXPORT GLXContext glXCreateContext(Display *d UNUSED, XVisualInfo *v UNUSED, GLXContext s UNUSED, Bool dir UNUSED) { return (GLXContext)(void *)&glxctx; }
EXPORT void glXDestroyContext(Display *d UNUSED, GLXContext c UNUSED) {}
EXPORT Bool glXIsDirect(Display *d UNUSED, GLXContext c UNUSED) { return True; }
EXPORT Bool glXMakeCurrent(Display *d UNUSED, GLXDrawable w UNUSED, GLXContext c) { return c ? glq_make_current() : True; }
EXPORT Bool glXQueryVersion(Display *d UNUSED, int *a, int *b) { *a = 1; *b = 4; return True; }
EXPORT const char *glXQueryExtensionsString(Display *d UNUSED, int s UNUSED) { return "GLX_ARB_get_proc_address GLX_EXT_swap_control"; }
EXPORT void glXSwapIntervalEXT(Display *d UNUSED, GLXDrawable w UNUSED, int n) { glq_interval(n); }
EXPORT void glXSwapBuffers(Display *d UNUSED, GLXDrawable w UNUSED) {
    if (!patch_drawn()) return;
    osk_frame();
    script_frame();
    uint64_t a = now_us();
    glq_swap();
    stats_frame(a, now_us());
}
EXPORT __GLXextFuncPtr glXGetProcAddressARB(const GLubyte *name) {
    char n[128];
    snprintf(n, sizeof n, "%s", (const char *)name);
    void *p = video_proc(n);
    size_t l = strlen(n);
    if (!p && l > 3 && (!strcmp(n + l - 3, "EXT") || !strcmp(n + l - 3, "ARB") || !strcmp(n + l - 3, "OES"))) { n[l - 3] = 0; p = video_proc(n); }
    DBG("proc %s %s", (const char *)name, p ? "ok" : "missing");
    return (__GLXextFuncPtr)p;
}

// ---- the runner's getifaddrs() crash -----------------------------------------------------------
// Its first network_create_socket() reads ifa_addr->sa_family of every multicast interface without
// a NULL check (pb @ 0x2208ebe): VPN interfaces have none. AF_UNSPEC makes it skip them.
EXPORT int getifaddrs(struct ifaddrs **out) {
    static int (*real)(struct ifaddrs **);
    static struct sockaddr none = {.sa_family = AF_UNSPEC};
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "getifaddrs");
    int rc = real ? real(out) : -1;
    if (!rc) for (struct ifaddrs *i = *out; i; i = i->ifa_next) if (!i->ifa_addr) i->ifa_addr = &none;
    return rc;
}
