// SPDX-License-Identifier: MIT
// libpbapp.so, in the app: starts the game's process, shows its pictures (SurfaceControl) and passes the controls on.
#define _GNU_SOURCE
#include <errno.h>
#include "proto.h"
#include <android/choreographer.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/looper.h>
#include <android/native_window_jni.h>
#include "surface.h"
#include <dlfcn.h>
#include <fcntl.h>
#include <jni.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <time.h>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "pbapp", __VA_ARGS__)
#define JNI(r, n) JNIEXPORT r JNICALL Java_io_github_laurorual_powerbomberman_Native_##n

static JavaVM *vm;
static jobject listener;
static jmethodID on_message, on_exit;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int sock = -1;
static pid_t child;
static AHardwareBuffer *buffer[PB_BUFFERS];
static int bw, bh, shown = -1;                      // shown: the buffer on the screen
static struct { int i, fence; } queue[PB_BUFFERS];  // pictures that wait for their turn
static int queued;
static ASurfaceControl *sc;
static ARect dest;
static long frames;
static int set;                                     // how many times there were new buffers

static void release(int s, int i, int fence) {
    struct msg m = {.type = MSG_RELEASE, .a = i};
    msg_send(s, &m, fence);
    if (fence >= 0) close(fence);
}
struct done { int sock, prev, set; };
// How evenly the pictures come on the screen, once in 600 in the log: the time between them in 1/120 s
static int dropped, missed;
static void rhythm(int64_t t) {
    static int64_t was;
    static int n, hist[6], lost;
    if (t <= 0) lost++;
    else {
        int64_t d = (t - was + 4166667) / 8333333;
        was = t;
        hist[d < 0 ? 0 : d > 5 ? 5 : d]++;
    }
    if (++n < 600) return;
    LOG("rhythm, after 0..5 refreshes: %d %d %d %d %d %d, lost %d, left out %d, too late %d", hist[0], hist[1], hist[2], hist[3], hist[4], hist[5], lost, dropped, missed);
    memset(hist, 0, sizeof hist);
    n = lost = dropped = missed = 0;
}
static void completed(void *p, ASurfaceTransactionStats *st) {
    struct done *d = p;
    ASurfaceControl **list;
    size_t n = 0;
    int fence = -1;
    ASurfaceTransactionStats_getASurfaceControls(st, &list, &n);
    rhythm(ASurfaceTransactionStats_getLatchTime(st));
    if (n) fence = ASurfaceTransactionStats_getPreviousReleaseFenceFd(st, list[0]);
    ASurfaceTransactionStats_releaseASurfaceControls(list);
    pthread_mutex_lock(&lock);
    if (d->prev >= 0 && d->sock == sock && d->set == set) release(sock, d->prev, fence);
    else if (fence >= 0) close(fence);
    pthread_mutex_unlock(&lock);
    free(d);
}
// With the lock held. prev: the buffer that this one takes off the screen, -1 if none
static int64_t vsync_id, present_at;    // for which refresh: Android 13's number of it, and a time a little before it
static void show(int i, int fence, int prev) {
    static void (*rate)(ASurfaceTransaction *, ASurfaceControl *, float, int8_t);
    static void (*timeline)(ASurfaceTransaction *, int64_t);
    static int looked;
    if (!looked++) *(void **)&timeline = dlsym(RTLD_DEFAULT, "ASurfaceTransaction_setFrameTimeline"), *(void **)&rate = dlsym(RTLD_DEFAULT, "ASurfaceTransaction_setFrameRate");
    ASurfaceTransaction *t = ASurfaceTransaction_create();
    ARect src = {0, 0, bw, bh};
    ASurfaceTransaction_setBuffer(t, sc, buffer[i], fence);
    ASurfaceTransaction_setGeometry(t, sc, &src, &dest, 0);
    ASurfaceTransaction_setBufferTransparency(t, sc, ASURFACE_TRANSACTION_TRANSPARENCY_OPAQUE);
    ASurfaceTransaction_setVisibility(t, sc, ASURFACE_TRANSACTION_VISIBILITY_SHOW);
    if (rate) rate(t, sc, 60, 0);
    if (timeline && vsync_id) timeline(t, vsync_id);
    if (present_at) ASurfaceTransaction_setDesiredPresentTime(t, present_at);
    struct done *d = malloc(sizeof *d);
    *d = (struct done){sock, prev, set};
    ASurfaceTransaction_setOnComplete(t, d, completed);
    ASurfaceTransaction_apply(t);
    ASurfaceTransaction_delete(t);
}
static void put_back(int n) {       // the first n of the queue, unseen; with the lock held
    for (int k = 0; k < n; k++) release(sock, queue[k].i, queue[k].fence);
    memmove(queue, queue + n, (size_t)(queued - n) * sizeof *queue);
    queued -= n;
}
static void frame(int i, int fence) {
    pthread_mutex_lock(&lock);
    frames++;
    if (i < 0 || i >= PB_BUFFERS || !buffer[i] || queued == PB_BUFFERS) { if (fence >= 0) close(fence); }
    else {
        queue[queued].i = i; queue[queued++].fence = fence;
        if (!sc) {          // nowhere to show it: only the newest is kept
            if (shown >= 0) { release(sock, shown, -1); shown = -1; }
            put_back(queued - 1);
        }
    }
    pthread_mutex_unlock(&lock);
}

// ---- the pace ----------------------------------------------------------------------------------
// The game keeps 60 steps a second, but its pictures are ready a little earlier or later each time; shown as they come they
// would stay for one, then for three refreshes. So they wait for the screen's own signal, one picture each 1/60 s. When one
// comes too late the queue grows by itself and covers for it from then on; when it was not needed for a while a picture is
// left out, and the delay is gone again.
static ALooper *pacer;
static int ticking;
static void next_tick(void);
static void tick(int64_t now, int64_t id, int64_t expected) {
    enum { PERIOD = 16666667 };
    static int64_t due, was;
    static int spare, need = 120;       // pictures in a row that found another one behind them; how many before one is left out
    int64_t refresh = now - was;
    was = now;
    if (refresh > PERIOD + 1000000 || refresh <= 0) refresh = PERIOD;
    pthread_mutex_lock(&lock);
    vsync_id = id;
    present_at = expected ? expected - refresh / 2 : now + refresh * 3 / 2;
    if (sc && now >= due - refresh / 2) {
        struct pollfd done = {.fd = queued ? queue[0].fence : -1, .events = POLLIN};      // has the GPU finished it?
        if (queued && (done.fd < 0 || poll(&done, 1, 0) > 0)) {
            due = now > due + PERIOD ? now + PERIOD : due + PERIOD;
            spare = queued > 1 ? spare + 1 : 0;
            if (spare > need) { put_back(1); spare = 0; dropped++; }
            show(queue[0].i, queue[0].fence, shown);
            shown = queue[0].i;
            queued--;
            memmove(queue, queue + 1, (size_t)queued * sizeof *queue);
            if (need > 120) need--;
        } else if (shown >= 0 && now > due + refresh / 2) {
            missed++;
            if (need < 1800) need += 240;
        }
    }
    ticking = sc != NULL;
    pthread_mutex_unlock(&lock);
    if (ticking) next_tick();
}
// The system wakes for the same refresh at the same moment as we do, and a picture could make it or not: with the
// refresh's number (Android 13), or a time between two of them, it is always the same one.
static int64_t (*data_time)(const void *), (*data_id)(const void *, size_t), (*data_expected)(const void *, size_t);
static size_t (*data_best)(const void *);
static int (*post)(AChoreographer *, void (*)(const void *, void *), void *);
static void tick_new(const void *d, void *p) { (void)p; size_t i = data_best(d); tick(data_time(d), data_id(d, i), data_expected(d, i)); }
static void tick_old(int64_t now, void *p) { (void)p; tick(now, 0, 0); }
static void next_tick(void) {
    static int looked;
    if (!looked++) {
#define DATA "AChoreographerFrameCallbackData_get"
        *(void **)&data_time = dlsym(RTLD_DEFAULT, DATA "FrameTimeNanos");
        *(void **)&data_best = dlsym(RTLD_DEFAULT, DATA "PreferredFrameTimelineIndex");
        *(void **)&data_id = dlsym(RTLD_DEFAULT, DATA "FrameTimelineVsyncId");
        *(void **)&data_expected = dlsym(RTLD_DEFAULT, DATA "FrameTimelineExpectedPresentationTimeNanos");
        if (data_time && data_best && data_id && data_expected) *(void **)&post = dlsym(RTLD_DEFAULT, "AChoreographer_postVsyncCallback");
        LOG("refresh timelines: %s", post ? "yes" : "no");
    }
    if (post) post(AChoreographer_getInstance(), tick_new, NULL);
    else AChoreographer_postFrameCallback64(AChoreographer_getInstance(), tick_old, NULL);
}
static void *pace(void *a) {
    (void)a;
    pthread_setname_np(pthread_self(), "pb-pace");
    setpriority(PRIO_PROCESS, 0, -8);       // as the system's own display threads
    ALooper *l = ALooper_prepare(0);
    pthread_mutex_lock(&lock);
    pacer = l;
    pthread_mutex_unlock(&lock);
    for (;;) {
        pthread_mutex_lock(&lock);
        int start = sc && !ticking;
        if (start) ticking = 1;
        pthread_mutex_unlock(&lock);
        if (start) next_tick();
        ALooper_pollOnce(-1, NULL, NULL, NULL);
    }
    return NULL;
}

static void forget(void) {          // the buffers of a game that is gone
    for (int k = 0; k < queued; k++) if (queue[k].fence >= 0) close(queue[k].fence);
    queued = 0;
    shown = -1;
}
// The buffers are made here, not by the game. Android knows a buffer by its process and a count from 0, and keeps the ones it
// has seen: the game starts itself again in the same process during its first start (pbshim's setup.c), its new buffers would
// have the numbers of the old ones, and one of those stays on the screen, in turn with the new pictures. With the lock held.
static void make_buffers(int s, int w, int h) {
    AHardwareBuffer_Desc d = {.width = (uint32_t)w, .height = (uint32_t)h, .layers = 1, .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
                              .usage = AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE | AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY};
    struct msg m = {.type = MSG_BUFFERS, .a = w, .b = h};
    bw = w; bh = h; set++;
    forget();
    for (int i = 0; i < PB_BUFFERS; i++) {
        if (buffer[i]) AHardwareBuffer_release(buffer[i]);
        buffer[i] = NULL;
    }
    for (int i = 0; i < PB_BUFFERS && m.a; i++) if (AHardwareBuffer_allocate(&d, &buffer[i])) { LOG("no buffer of %dx%d", w, h); buffer[i] = NULL; m.a = 0; }
    if (msg_send(s, &m, -1) || !m.a) return;
    for (int i = 0; i < PB_BUFFERS; i++) {
        int e = AHardwareBuffer_sendHandleToUnixSocket(buffer[i], s);
        if (e) { LOG("buffer %d not sent: %d", i, e); return; }
    }
}
static void *reader(void *a) {
    int s = (int)(intptr_t)a, fd, status = 0;
    pid_t pid = child;
    struct msg m;
    JNIEnv *env;
    (*vm)->AttachCurrentThread(vm, &env, NULL);
    while (msg_recv(s, &m, &fd)) {
        if (m.type == MSG_FRAME) { frame(m.a, fd); continue; }
        if (fd >= 0) close(fd);
        if (m.type == MSG_BUFFERS) {
            pthread_mutex_lock(&lock);
            make_buffers(s, m.a, m.b);
            pthread_mutex_unlock(&lock);
        } else {
            m.s[sizeof m.s - 1] = 0;
            jstring str = (*env)->NewStringUTF(env, m.s);
            (*env)->CallVoidMethod(env, listener, on_message, m.type, m.a, m.b, str);
            (*env)->DeleteLocalRef(env, str);
        }
    }
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR);
    pthread_mutex_lock(&lock);
    close(s);
    sock = -1; child = 0; forget();
    pthread_mutex_unlock(&lock);
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
    LOG("the game ended: %d", code);
    (*env)->CallVoidMethod(env, listener, on_exit, code);
    (*vm)->DetachCurrentThread(vm);
    return NULL;
}

static char **strings(JNIEnv *env, jobjectArray a) {
    int n = (*env)->GetArrayLength(env, a);
    char **v = calloc((size_t)n + 1, sizeof *v);
    for (int i = 0; i < n; i++) {
        jstring s = (*env)->GetObjectArrayElement(env, a, i);
        const char *c = (*env)->GetStringUTFChars(env, s, NULL);
        v[i] = strdup(c);
        (*env)->ReleaseStringUTFChars(env, s, c);
        (*env)->DeleteLocalRef(env, s);
    }
    return v;
}
static void drop(char **v) { for (char **p = v; *p; p++) free(*p); free(v); }

// env must hold PB_HOST_FD=3. Returns the process or 0.
JNI(jint, start)(JNIEnv *env, jclass c, jobjectArray jargv, jobjectArray jenv, jstring jdir, jstring jlog, jobject l) {
    (void)c;
    int s[2];
    if (child || socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, s)) return 0;
    if (!listener) {
        (*env)->GetJavaVM(env, &vm);
        jclass k = (*env)->GetObjectClass(env, l);
        on_message = (*env)->GetMethodID(env, k, "onMessage", "(IIILjava/lang/String;)V");
        on_exit = (*env)->GetMethodID(env, k, "onExit", "(I)V");
        listener = (*env)->NewGlobalRef(env, l);
    }
    char **argv = strings(env, jargv), **envp = strings(env, jenv);
    const char *dir = (*env)->GetStringUTFChars(env, jdir, NULL), *log = (*env)->GetStringUTFChars(env, jlog, NULL);
    pid_t p = fork();
    if (!p) {
        // only async-signal-safe calls: other threads may have held locks
        sigset_t none;
        prctl(PR_SET_PDEATHSIG, SIGKILL);       // a frozen game would outlive the app otherwise
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        for (int i = 1; i < 32; i++) signal(i, SIG_DFL);
        int out = open(log, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600), in = open("/dev/null", O_RDONLY | O_CLOEXEC);
        int sk = fcntl(s[1], F_DUPFD_CLOEXEC, 10);
        dup2(in, 0); dup2(out, 1); dup2(out, 2); dup2(sk, 3);
        if (chdir(dir)) _exit(126);
        execve(argv[0], argv, envp);
        dprintf(2, "exec: errno %d\n", errno);
        _exit(127);
    }
    close(s[1]);
    (*env)->ReleaseStringUTFChars(env, jdir, dir);
    (*env)->ReleaseStringUTFChars(env, jlog, log);
    drop(argv); drop(envp);
    if (p < 0) { close(s[0]); return 0; }
    pthread_mutex_lock(&lock);
    sock = s[0]; child = p; forget(); frames = 0;
    pthread_mutex_unlock(&lock);
    pthread_t t;
    pthread_create(&t, NULL, reader, (void *)(intptr_t)s[0]);
    pthread_detach(t);
    return p;
}
JNI(void, send)(JNIEnv *env, jclass k, jint type, jint a, jint b, jint c, jint d) {
    (void)env; (void)k;
    struct msg m = {.type = type, .a = a, .b = b, .c = c, .d = d};
    pthread_mutex_lock(&lock);
    if (sock >= 0) msg_send(sock, &m, -1);
    pthread_mutex_unlock(&lock);
}
JNI(void, signal)(JNIEnv *env, jclass k, jint sig) {
    (void)env; (void)k;
    pthread_mutex_lock(&lock);
    if (child > 0) kill(child, sig);
    pthread_mutex_unlock(&lock);
}
JNI(jlong, frames)(JNIEnv *env, jclass k) { (void)env; (void)k; return frames; }
JNI(void, surface)(JNIEnv *env, jclass k, jobject surface, jint l, jint top, jint r, jint b) {
    (void)k;
    pthread_mutex_lock(&lock);
    if (sc) { ASurfaceControl_release(sc); sc = NULL; }
    if (surface) {
        ANativeWindow *w = ANativeWindow_fromSurface(env, surface);
        sc = w ? ASurfaceControl_createFromWindow(w, "game") : NULL;
        if (w) ANativeWindow_release(w);
        dest = (ARect){l, top, r, b};
        vsync_id = present_at = 0;
        if (sc && shown >= 0) show(shown, -1, -1);      // the last picture again, until the game sends another
        static pthread_t t;
        if (!t) pthread_create(&t, NULL, pace, NULL);
        else if (pacer) ALooper_wake(pacer);
    }
    pthread_mutex_unlock(&lock);
}
