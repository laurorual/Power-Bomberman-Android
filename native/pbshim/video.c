// SPDX-License-Identifier: MIT
#include "pbshim.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <drm/drm.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int pb_w = 640, pb_h = 480;
static int headless = -1, current;
static SDL_Window *win;
static SDL_GLContext ctx;

// SDL2 and EGL are looked up at run time: the console needs only the first, the PC tests only the second
#define SDLF(r, n, a) static r (*p_##n) a;
#define SDL_LIST(F) \
    F(int, SDL_Init, (Uint32)) F(const char *, SDL_GetError, (void)) F(int, SDL_GL_SetAttribute, (SDL_GLattr, int)) \
    F(SDL_Window *, SDL_CreateWindow, (const char *, int, int, int, int, Uint32)) \
    F(SDL_GLContext, SDL_GL_CreateContext, (SDL_Window *)) F(int, SDL_GL_MakeCurrent, (SDL_Window *, SDL_GLContext)) \
    F(void, SDL_GL_SwapWindow, (SDL_Window *)) F(int, SDL_GL_SetSwapInterval, (int)) F(int, SDL_PollEvent, (SDL_Event *)) \
    F(void, SDL_Quit, (void)) F(int, SDL_ShowCursor, (int)) F(void, SDL_GetWindowSize, (SDL_Window *, int *, int *)) \
    F(void, SDL_GL_DeleteContext, (SDL_GLContext)) F(const char *, SDL_GetCurrentVideoDriver, (void))
SDL_LIST(SDLF)

static int open_sdl(void) {
    void *h = dlopen("libSDL2-2.0.so.0", RTLD_NOW | RTLD_GLOBAL);
    if (!h) { LOG("no SDL2: %s", dlerror()); return -1; }
#define LOADF(r, n, a) if (!(*(void **)&p_##n = dlsym(h, #n))) { LOG("SDL2 lacks " #n); return -1; }
    SDL_LIST(LOADF)
    if (p_SDL_Init(SDL_INIT_VIDEO)) { LOG("SDL_Init: %s", p_SDL_GetError()); return -1; }
    p_SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    p_SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    p_SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    p_SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    p_SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    p_SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
    p_SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    p_SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    win = p_SDL_CreateWindow("Power Bomberman", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, pb_w, pb_h,
                             SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN);
    if (!win) { LOG("SDL_CreateWindow: %s", p_SDL_GetError()); return -1; }
    p_SDL_GetWindowSize(win, &pb_w, &pb_h);
    ctx = p_SDL_GL_CreateContext(win);
    if (!ctx) { LOG("SDL_GL_CreateContext: %s", p_SDL_GetError()); return -1; }
    p_SDL_ShowCursor(0);
    LOG("SDL2 %s, %dx%d", p_SDL_GetCurrentVideoDriver(), pb_w, pb_h);
    return 0;
}

static EGLDisplay edpy;
static EGLSurface esurf;
static EGLContext ectx;
static int open_egl(void) {
    PFNEGLGETPLATFORMDISPLAYEXTPROC gpd = (void *)eglGetProcAddress("eglGetPlatformDisplayEXT");
    edpy = gpd ? gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL) : EGL_NO_DISPLAY;
    EGLint n, ca[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
                      EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
    EGLint pa[] = {EGL_WIDTH, pb_w, EGL_HEIGHT, pb_h, EGL_NONE}, xa[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLConfig cfg;
    if (!eglInitialize(edpy, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API) || !eglChooseConfig(edpy, ca, &cfg, 1, &n) || !n) {
        LOG("headless EGL failed: 0x%x", eglGetError());
        return -1;
    }
    esurf = eglCreatePbufferSurface(edpy, cfg, pa);
    ectx = eglCreateContext(edpy, cfg, EGL_NO_CONTEXT, xa);
    return esurf && ectx ? 0 : -1;
}

int video_open(void) {
    static int done, rc;
    if (done) return rc;
    done = 1;
    const char *e = getenv("PBSHIM_HEADLESS");
    headless = e && *e == '1';
    rc = headless ? open_egl() : open_sdl();
    return rc;
}

int video_bind(int on) {
    if (video_open()) return 0;
    current = on;
    if (headless) return eglBindAPI(EGL_OPENGL_ES_API) && (on ? eglMakeCurrent(edpy, esurf, esurf, ectx)
                                                             : eglMakeCurrent(edpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT)) == EGL_TRUE;
    return p_SDL_GL_MakeCurrent(win, on ? ctx : NULL) == 0;
}

// The screen's own refreshes, counted by the kernel. Frames that come at an uneven pace are shown at an
// even one: a frame is held back until the one before it has been on the screen for "hold" refreshes.
int video_hold;
unsigned video_shown[5];     // frames by how many refreshes they stayed on the screen (4: that many or more)
static int vblank(int how, unsigned seq, unsigned *now) {
    static int fd = -2, pipe;
    if (fd == -2) {
        fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
        for (pipe = 0; fd >= 0 && pipe < 3; pipe++) {
            union drm_wait_vblank t = {.request = {.type = pipe == 1 ? _DRM_VBLANK_RELATIVE | _DRM_VBLANK_SECONDARY : _DRM_VBLANK_RELATIVE | pipe << _DRM_VBLANK_HIGH_CRTC_SHIFT}};
            if (!ioctl(fd, DRM_IOCTL_WAIT_VBLANK, &t)) break;
        }
        if (fd >= 0 && pipe == 3) { close(fd); fd = -1; }
        LOG("refresh count: %s", fd < 0 ? "none" : "yes");
    }
    if (fd < 0) return -1;
    union drm_wait_vblank v = {.request = {.type = (unsigned)how | (pipe == 1 ? _DRM_VBLANK_SECONDARY : (unsigned)pipe << _DRM_VBLANK_HIGH_CRTC_SHIFT), .sequence = seq}};
    if (ioctl(fd, DRM_IOCTL_WAIT_VBLANK, &v)) return -1;
    *now = v.reply.sequence;
    return 0;
}

void video_swap(void) {
    static unsigned last;      // the refresh that brings the newest frame to the screen
    unsigned now;
    if (!current) return;
    if (headless) { eglSwapBuffers(edpy, esurf); return; }
    if (video_hold > 1 && last && !vblank(_DRM_VBLANK_RELATIVE, 0, &now) && (int)(now - last) < video_hold - 1)
        vblank(_DRM_VBLANK_ABSOLUTE, last + (unsigned)video_hold - 1, &now);
    p_SDL_GL_SwapWindow(win);
    if (video_hold && !vblank(_DRM_VBLANK_RELATIVE, 0, &now)) {
        unsigned d = now + 1 - last;
        if (last) video_shown[d < 4 ? d : 4]++;
        last = now + 1;
    }
}

void video_interval(int n) {
    const char *e = getenv("PBSHIM_INTERVAL");
    if (e) n = atoi(e);
    DBG("swap interval %d", n);
    if (!headless && current) p_SDL_GL_SetSwapInterval(n);
}

void video_close(void) {
    if (headless || !win) return;
    p_SDL_GL_DeleteContext(ctx);
    p_SDL_Quit();
    win = NULL;
    current = 0;
}

int video_poll(pb_event *ev) {
    if (script_poll(ev) || osk_poll(ev)) return 1;
    if (headless || !win) return 0;
    SDL_Event e;
    while (p_SDL_PollEvent(&e)) {
        memset(ev, 0, sizeof *ev);
        switch (e.type) {
        case SDL_QUIT: ev->type = PB_QUIT; return 1;
        case SDL_KEYDOWN: osk_real_key(); // fall through
        case SDL_KEYUP:
            ev->type = e.type == SDL_KEYDOWN ? PB_KEYDOWN : PB_KEYUP;
            ev->scancode = e.key.keysym.scancode;
            ev->mods = e.key.keysym.mod;
            return 1;
        default: break;
        }
    }
    return 0;
}

void *video_proc(const char *name) { return dlsym(RTLD_DEFAULT, name); }
