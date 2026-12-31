// SPDX-License-Identifier: MIT
// libpbhost.so, in the game's process (arm64, called by pbshim through box64): the picture goes to the app in
// AHardwareBuffers, the pads and keys come from it. The game's window is a framebuffer object of the size PB_W x PB_H.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include "proto.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <android/hardware_buffer.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define API __attribute__((visibility("default")))
#define LOG(...) (fprintf(stderr, "pbhost: " __VA_ARGS__), fputc('\n', stderr))

static int sock = -1, width, height;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t freed = PTHREAD_COND_INITIALIZER;
static struct { int busy, fence; } state[PB_BUFFERS];
static AHardwareBuffer *buffer[PB_BUFFERS];
static int have;                            // the buffers: 1 they are there, -1 there are none
static struct msg events[256];
static unsigned ev_in, ev_out;
static struct { int there, readers[8]; } pads[PB_PADS];

static void pad_event(int n, int type, int code, int value) {
    if (getenv("PB_PADLOG")) {
        struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
        LOG("pad %d: %d %d %d at %ld ms", n, type, code, value, (long)(t.tv_sec * 1000 + t.tv_nsec / 1000000));
    }
    struct input_event e[2] = {{.type = (uint16_t)type, .code = (uint16_t)code, .value = value}, {.type = EV_SYN, .code = SYN_REPORT}};
    for (int i = 0; i < 8; i++) {
        int *fd = &pads[n].readers[i];
        if (*fd > 0 && send(*fd, e, sizeof e, MSG_NOSIGNAL | MSG_DONTWAIT) < 0 && errno != EAGAIN) { close(*fd); *fd = 0; }
    }
}
// A stopped process with its sound open: Android gives up on it after some seconds, and it stays silent for good. So OpenAL
// closes the output before, and opens it again after.
static void hold(int on) {
    void *al = dlopen("libopenal.so", RTLD_NOW | RTLD_NOLOAD);
    void *(*current)(void) = al ? (void *(*)(void))dlsym(al, "alcGetCurrentContext") : NULL;
    void *(*device)(void *) = al ? (void *(*)(void *))dlsym(al, "alcGetContextsDevice") : NULL;
    void (*set)(void *) = al ? (void (*)(void *))dlsym(al, on ? "alcDevicePauseSOFT" : "alcDeviceResumeSOFT") : NULL;
    void *c = current ? current() : NULL, *d = c && device ? device(c) : NULL;
    if (d && set) set(d);
    if (al) dlclose(al);
}
// Made by the app (app.c says why). What came before is about the buffers of the game's last start in this process.
static void take_buffers(int there) {
    for (int i = 0; i < PB_BUFFERS; i++) {
        if (state[i].fence >= 0) close(state[i].fence);
        state[i].busy = 0; state[i].fence = -1;
        if (there && AHardwareBuffer_recvHandleFromUnixSocket(sock, &buffer[i])) { LOG("buffer %d did not come", i); there = 0; }
    }
    have = there ? 1 : -1;
    pthread_cond_broadcast(&freed);
}
static void *reader(void *a) {
    (void)a;
    struct msg m;
    int fd;
    pthread_setname_np(pthread_self(), "pb-host");
    while (msg_recv(sock, &m, &fd)) {
        if (m.type == MSG_HOLD) {
            hold(m.a);
            if (m.a) { struct msg r = {.type = MSG_NOTE, .a = NOTE_HELD, .b = m.b}; msg_send(sock, &r, -1); }
            continue;
        }
        pthread_mutex_lock(&lock);
        switch (m.type) {
        case MSG_BUFFERS: take_buffers(m.a); break;
        case MSG_RELEASE:
            if (m.a >= 0 && m.a < PB_BUFFERS) { if (state[m.a].fence >= 0) close(state[m.a].fence); state[m.a].busy = 0; state[m.a].fence = fd; fd = -1; pthread_cond_signal(&freed); }
            break;
        case MSG_PAD: if (m.a >= 0 && m.a < PB_PADS) pad_event(m.a, m.b, m.c, m.d); break;
        case MSG_PLUG:
            if (m.a < 0 || m.a >= PB_PADS) break;
            pads[m.a].there = m.b;
            if (!m.b) for (int i = 0; i < 8; i++) if (pads[m.a].readers[i] > 0) { close(pads[m.a].readers[i]); pads[m.a].readers[i] = 0; }
            break;
        default: if (ev_in - ev_out < 256) events[ev_in++ % 256] = m;
        }
        pthread_mutex_unlock(&lock);
        if (fd >= 0) close(fd);
    }
    LOG("the app is gone");
    _exit(0);
}

API int pbhost_open(int *w, int *h) {
    static int rc = 1;
    if (rc <= 0) { *w = width; *h = height; return rc; }
    const char *fd = getenv("PB_HOST_FD"), *pw = getenv("PB_W"), *ph = getenv("PB_H"), *n = getenv("PB_PADS");
    pthread_t t;
    if (!fd) { LOG("no PB_HOST_FD"); return rc = -1; }
    sock = atoi(fd);
    *w = width = pw ? atoi(pw) : 1280;
    *h = height = ph ? atoi(ph) : 720;
    for (int i = 0; i < PB_PADS; i++) pads[i].there = i < (n ? atoi(n) : 1);
    for (int i = 0; i < PB_BUFFERS; i++) state[i].fence = -1;
    if (pthread_create(&t, NULL, reader, NULL)) return rc = -1;
    return rc = 0;
}

// ---- picture ---------------------------------------------------------------------------------
static EGLDisplay dpy;
static EGLSurface surf;
static EGLContext ctx;
static GLuint screen, screen_tex, fbo[PB_BUFFERS];
static PFNEGLCREATESYNCKHRPROC create_sync;
static PFNEGLDESTROYSYNCKHRPROC destroy_sync;
static PFNEGLDUPNATIVEFENCEFDANDROIDPROC dup_fence;

static int egl_open(void) {
    EGLint n, ca[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                      EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    EGLint pa[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE}, xa[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLConfig cfg;
    dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(dpy, NULL, NULL) || !eglChooseConfig(dpy, ca, &cfg, 1, &n) || !n) { LOG("no EGL: 0x%x", eglGetError()); return -1; }
    surf = eglCreatePbufferSurface(dpy, cfg, pa);
    ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, xa);
    if (!surf || !ctx) { LOG("no context: 0x%x", eglGetError()); return -1; }
    const char *ext = eglQueryString(dpy, EGL_EXTENSIONS);
    if (ext && strstr(ext, "EGL_ANDROID_native_fence_sync")) {
        create_sync = (PFNEGLCREATESYNCKHRPROC)eglGetProcAddress("eglCreateSyncKHR");
        destroy_sync = (PFNEGLDESTROYSYNCKHRPROC)eglGetProcAddress("eglDestroySyncKHR");
        dup_fence = (PFNEGLDUPNATIVEFENCEFDANDROIDPROC)eglGetProcAddress("eglDupNativeFenceFDANDROID");
    }
    return 0;
}
static int buffers(void) {
    PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC client = (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
    PFNEGLCREATEIMAGEKHRPROC image = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    PFNGLEGLIMAGETARGETTEXTURE2DOESPROC target = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (!client || !image || !target) { LOG("the GPU driver lacks EGLImage"); return -1; }
    glGenTextures(1, &screen_tex);
    glBindTexture(GL_TEXTURE_2D, screen_tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, width, height);
    glGenFramebuffers(1, &screen);
    glBindFramebuffer(GL_FRAMEBUFFER, screen);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, screen_tex, 0);
    struct msg m = {.type = MSG_BUFFERS, .a = width, .b = height};
    if (msg_send(sock, &m, -1)) return -1;
    pthread_mutex_lock(&lock);
    while (!have) pthread_cond_wait(&freed, &lock);
    pthread_mutex_unlock(&lock);
    if (have < 0) { LOG("no buffers of %dx%d", width, height); return -1; }
    glGenFramebuffers(PB_BUFFERS, fbo);
    for (int i = 0; i < PB_BUFFERS; i++) {
        GLuint t;
        EGLint ia[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
        EGLImageKHR im = image(dpy, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, client(buffer[i]), ia);
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        target(GL_TEXTURE_2D, im);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { LOG("buffer %d can't be drawn to", i); return -1; }
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, screen);
    glViewport(0, 0, width, height);
    glScissor(0, 0, width, height);
    glClear(GL_COLOR_BUFFER_BIT);
    LOG("%s, %s, %dx%d, fences: %s", glGetString(GL_RENDERER), glGetString(GL_VERSION), width, height, dup_fence ? "yes" : "no");
    return 0;
}
API int pbhost_bind(int on) {
    static int made;
    if (!dpy && egl_open()) return 0;
    if (!on) return eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT) == EGL_TRUE;
    if (!eglMakeCurrent(dpy, surf, surf, ctx)) { LOG("no current context: 0x%x", eglGetError()); return 0; }
    if (!made && buffers()) return 0;
    made = 1;
    return 1;
}
API unsigned pbhost_fbo(void) { return screen; }

// ---- the clock speed (Android 13 and later) ---------------------------------------------------
// The scheduler sees threads that are done in time and lowers the clock until they only just are. It is told how long the
// two busy threads work for each picture and how long they should.
#define WORK_NS 9000000
static int64_t cpu_time(int tid) {
    struct timespec t = {0};
    clock_gettime((clockid_t)(~(unsigned)tid << 3 | 6), &t);        // CPUCLOCK_PERTHREAD_MASK | CPUCLOCK_SCHED
    return t.tv_sec * 1000000000ll + t.tv_nsec;
}
static void hint(void) {
    static int state, tid[2];
    static int64_t was[2];
    static void *session;
    static int (*report)(void *, int64_t);
    if (state < 0) return;
    if (!state) {
        state = -1;
        const char *want = getenv("PB_WORK_NS");
        int64_t target = want ? atoll(want) : WORK_NS;
        void *(*manager)(void), *(*create)(void *, const int32_t *, size_t, int64_t);
        *(void **)&manager = dlsym(RTLD_DEFAULT, "APerformanceHint_getManager");
        *(void **)&create = dlsym(RTLD_DEFAULT, "APerformanceHint_createSession");
        *(void **)&report = dlsym(RTLD_DEFAULT, "APerformanceHint_reportActualWorkDuration");
        void *m = manager && create && report && target > 0 ? manager() : NULL;
        tid[0] = getpid(); tid[1] = gettid();
        session = m ? create(m, tid, 2, target) : NULL;
        LOG("performance hints: %s", session ? "yes" : "no");
        if (!session) return;
        for (int i = 0; i < 2; i++) was[i] = cpu_time(tid[i]);
        state = 1;
        return;
    }
    int64_t most = 1;
    for (int i = 0; i < 2; i++) { int64_t t = cpu_time(tid[i]); if (t - was[i] > most) most = t - was[i]; was[i] = t; }
    report(session, most);
}

API void pbhost_swap(void) {
    hint();
    static int next;
    int i = next, fence;
    pthread_mutex_lock(&lock);
    while (state[i].busy) pthread_cond_wait(&freed, &lock);
    state[i].busy = 1;
    fence = state[i].fence;
    state[i].fence = -1;
    pthread_mutex_unlock(&lock);
    next = (next + 1) % PB_BUFFERS;
    if (fence >= 0) {
        struct pollfd p = {.fd = fence, .events = POLLIN};
        poll(&p, 1, 500);
        close(fence);
    }
    GLint rd, dr;
    GLboolean cut = glIsEnabled(GL_SCISSOR_TEST);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &rd);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &dr);
    if (cut) glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, screen);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo[i]);
    glBlitFramebuffer(0, 0, width, height, 0, height, width, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);   // GL's first line is the lowest
    glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)rd);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)dr);
    if (cut) glEnable(GL_SCISSOR_TEST);
    int done = -1;
    EGLSyncKHR s = dup_fence ? create_sync(dpy, EGL_SYNC_NATIVE_FENCE_ANDROID, NULL) : EGL_NO_SYNC_KHR;
    if (s != EGL_NO_SYNC_KHR) { glFlush(); done = dup_fence(dpy, s); destroy_sync(dpy, s); }
    if (done < 0) glFinish();
    struct msg m = {.type = MSG_FRAME, .a = i};
    msg_send(sock, &m, done);
    if (done >= 0) close(done);
}

// ---- pads, keys, text ------------------------------------------------------------------------
API int pbhost_event(void *to) {        // int[4]: type (0 key, 1 quit), scancode, down, modifiers
    int *o = to, got = 0;
    pthread_mutex_lock(&lock);
    if (ev_in != ev_out) {
        struct msg *m = &events[ev_out++ % 256];
        o[0] = m->type == MSG_QUIT; o[1] = m->a; o[2] = m->b; o[3] = m->c;
        got = 1;
    }
    pthread_mutex_unlock(&lock);
    return got;
}
// A new descriptor of the pad's events, as if /dev/input/eventN had been opened
API int pbhost_pad(int n) {
    int s[2] = {-1, -1};
    if (n < 0 || n >= PB_PADS) return -1;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < 8; i++) {       // the game opens the pad again and again: drop what it has closed
        struct pollfd p = {.fd = pads[n].readers[i]};
        if (p.fd > 0 && poll(&p, 1, 0) > 0 && p.revents & (POLLHUP | POLLERR)) { close(p.fd); pads[n].readers[i] = 0; }
    }
    for (int i = 0; pads[n].there && i < 8; i++) if (pads[n].readers[i] <= 0) {
        if (!socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, s)) pads[n].readers[i] = s[1];
        break;
    }
    pthread_mutex_unlock(&lock);
    return s[0];
}
API int pbhost_pad_there(int n) { return n >= 0 && n < PB_PADS && pads[n].there; }
API void pbhost_text(int want, const char *kind) {
    struct msg m = {.type = MSG_WANT_TEXT, .a = want, .b = kind && *kind == 'c'};
    msg_send(sock, &m, -1);
}
API void pbhost_note(int what, const char *s) {
    struct msg m = {.type = MSG_NOTE, .a = what};
    snprintf(m.s, sizeof m.s, "%s", s ? s : "");
    msg_send(sock, &m, -1);
}
