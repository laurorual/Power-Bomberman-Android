// SPDX-License-Identifier: MIT
// libpbapp.so, in the app: starts the game's process, shows its pictures (SurfaceControl) and passes the controls on.
#define _GNU_SOURCE
#include <errno.h>
#include "proto.h"
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include "surface.h"
#include <dlfcn.h>
#include <fcntl.h>
#include <jni.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "pbapp", __VA_ARGS__)
#define JNI(r, n) JNIEXPORT r JNICALL Java_io_github_laurorual_powerbomberman_Native_##n

static JavaVM *vm;
static jobject listener;
static jmethodID on_message, on_exit;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int sock = -1;
static pid_t child;
static AHardwareBuffer *buffer[PB_BUFFERS];
static int bw, bh, last = -1;            // last: the buffer that is on the screen, or waits for a surface to be shown on
static int last_fence = -1, last_shown;
static ASurfaceControl *sc;
static ARect dest;
static long frames;

static void release(int s, int i, int fence) {
    struct msg m = {.type = MSG_RELEASE, .a = i};
    msg_send(s, &m, fence);
    if (fence >= 0) close(fence);
}
struct done { int sock, prev; };
static void completed(void *p, ASurfaceTransactionStats *st) {
    struct done *d = p;
    ASurfaceControl **list;
    size_t n = 0;
    int fence = -1;
    ASurfaceTransactionStats_getASurfaceControls(st, &list, &n);
    if (n) fence = ASurfaceTransactionStats_getPreviousReleaseFenceFd(st, list[0]);
    ASurfaceTransactionStats_releaseASurfaceControls(list);
    pthread_mutex_lock(&lock);
    if (d->prev >= 0 && d->sock == sock) release(sock, d->prev, fence);
    else if (fence >= 0) close(fence);
    pthread_mutex_unlock(&lock);
    free(d);
}
// With the lock held. prev: the buffer that this one takes off the screen, -1 if none
static void show(int i, int fence, int prev) {
    static void (*rate)(ASurfaceTransaction *, ASurfaceControl *, float, int8_t);
    static int looked;
    if (!looked++) *(void **)&rate = dlsym(RTLD_DEFAULT, "ASurfaceTransaction_setFrameRate");
    ASurfaceTransaction *t = ASurfaceTransaction_create();
    ARect src = {0, 0, bw, bh};
    ASurfaceTransaction_setBuffer(t, sc, buffer[i], fence);
    ASurfaceTransaction_setGeometry(t, sc, &src, &dest, 0);
    ASurfaceTransaction_setBufferTransparency(t, sc, ASURFACE_TRANSACTION_TRANSPARENCY_OPAQUE);
    ASurfaceTransaction_setVisibility(t, sc, ASURFACE_TRANSACTION_VISIBILITY_SHOW);
    if (rate) rate(t, sc, 60, 0);
    struct done *d = malloc(sizeof *d);
    *d = (struct done){sock, prev};
    ASurfaceTransaction_setOnComplete(t, d, completed);
    ASurfaceTransaction_apply(t);
    ASurfaceTransaction_delete(t);
}
static void frame(int i, int fence) {
    pthread_mutex_lock(&lock);
    int prev = last;
    frames++;
    if (i < 0 || i >= PB_BUFFERS || !buffer[i]) { if (fence >= 0) close(fence); }
    else if (sc) {
        // one that was never shown is free at once; the one on the screen when this one has taken its place
        if (prev >= 0 && !last_shown) { release(sock, prev, last_fence); last_fence = -1; prev = -1; }
        show(i, fence, prev);
        last = i; last_shown = 1;
    } else {
        if (prev >= 0) { release(sock, prev, last_shown ? -1 : last_fence); }
        last = i; last_fence = fence; last_shown = 0;
    }
    pthread_mutex_unlock(&lock);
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
            bw = m.a; bh = m.b; last = -1; last_shown = 0;
            if (last_fence >= 0) { close(last_fence); last_fence = -1; }
            for (int i = 0; i < PB_BUFFERS; i++) {
                if (buffer[i]) AHardwareBuffer_release(buffer[i]);
                buffer[i] = NULL;
                int e = AHardwareBuffer_recvHandleFromUnixSocket(s, &buffer[i]);
                if (e) LOG("buffer %d: %d", i, e);
            }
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
    sock = -1; child = 0; last = -1;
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
    sock = s[0]; child = p; last = -1; last_shown = 0; frames = 0;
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
JNI(void, surface)(JNIEnv *env, jclass k, jobject surface, jint l, jint t, jint r, jint b) {
    (void)k;
    pthread_mutex_lock(&lock);
    if (sc) {       // the picture stays with us, to be shown on the next surface
        ASurfaceControl_release(sc);
        sc = NULL;
        last_shown = 0;
    }
    if (surface) {
        ANativeWindow *w = ANativeWindow_fromSurface(env, surface);
        sc = w ? ASurfaceControl_createFromWindow(w, "game") : NULL;
        if (w) ANativeWindow_release(w);
        dest = (ARect){l, t, r, b};
        if (sc && last >= 0 && buffer[last]) { show(last, last_fence, -1); last_fence = -1; last_shown = 1; }
    }
    pthread_mutex_unlock(&lock);
}
