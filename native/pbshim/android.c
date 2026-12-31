// SPDX-License-Identifier: MIT
// Android, in place of video.c: the window, the pads and the keys are the app's, through libpbhost.so (native/pbhost), which
// box64 wraps. The runner opens /dev/input/event0 to 31 itself, which Android forbids: the first four are the app's pads.
#include "pbshim.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>

int pb_w = 1280, pb_h = 720, video_hold;
unsigned video_shown[5];
static int (*h_open)(int *, int *), (*h_bind)(int), (*h_event)(void *), (*h_pad)(int), (*h_pad_there)(int);
static unsigned (*h_fbo)(void);
static void (*h_swap)(void), (*h_text)(int, const char *), (*h_note)(int, const char *);

static void crash_init(void);
static int load(void) {
    static int rc = 1;
    if (rc <= 0) return rc;
    void *h = dlopen("libpbhost.so", RTLD_NOW);
    if (!h) { LOG("no libpbhost: %s", dlerror()); return rc = -1; }
#define SYM(n) if (!(*(void **)&h_##n = dlsym(h, "pbhost_" #n))) { LOG("libpbhost lacks " #n); return rc = -1; }
    SYM(open) SYM(bind) SYM(event) SYM(pad) SYM(pad_there) SYM(fbo) SYM(swap) SYM(text) SYM(note)
    return rc = h_open(&pb_w, &pb_h);
}
int video_open(void) { return load(); }
int video_bind(int on) { crash_init(); return load() ? 0 : h_bind(on); }
unsigned video_fbo(void) { return h_fbo ? h_fbo() : 0; }
void video_swap(void) { h_swap(); }
void video_interval(int n) { DBG("swap interval %d", n); }
void video_close(void) {}
void *video_proc(const char *name) { return dlsym(RTLD_DEFAULT, name); }
int video_poll(pb_event *ev) {
    int e[4];
    if (script_poll(ev) || osk_poll(ev)) return 1;
    if (!h_event || !h_event(e)) return 0;
    *ev = (pb_event){.type = e[0] ? PB_QUIT : e[2] ? PB_KEYDOWN : PB_KEYUP, .scancode = e[1], .mods = e[3]};
    return 1;
}
void host_text(int want, int in_chat) { if (h_text) h_text(want, in_chat ? "chat" : ""); }
void host_note(int what, const char *s) { if (!load()) h_note(what, s); }

// ---- the pads --------------------------------------------------------------------------------
static struct { ino_t ino; int pad; } fds[256];       // which descriptor is which pad's: a socket with that inode
EXPORT int open(const char *path, int flags, ...) {
    static int (*real)(const char *, int, ...);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "open");
    va_list l;
    va_start(l, flags);
    mode_t mode = flags & (O_CREAT | O_TMPFILE) ? va_arg(l, mode_t) : 0;
    va_end(l);
    if (strncmp(path, "/dev/input/event", 16)) return real(path, flags, mode);
    struct stat s;
    int n = atoi(path + 16), fd = load() ? -1 : h_pad(n);
    if (fd < 0) { errno = ENOENT; return -1; }
    if (fd < 256 && !fstat(fd, &s)) { fds[fd].ino = s.st_ino; fds[fd].pad = n; }
    DBG("pad %d is descriptor %d", n, fd);
    return fd;
}
// The runner asks at every step whether the file is still there: that is how it notices an unplugged pad
EXPORT int access(const char *path, int mode) {
    static int (*real)(const char *, int);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "access");
    if (strncmp(path, "/dev/input/event", 16)) return real(path, mode);
    if (!load() && h_pad_there(atoi(path + 16))) return 0;
    errno = ENOENT;
    return -1;
}
// ---- online or not: the app freezes the game behind its menu, but not while others are waiting for it ------------
static int server = -1;
EXPORT int connect(int fd, const struct sockaddr *to, socklen_t len) {
    static int (*real)(int, const struct sockaddr *, socklen_t);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "connect");
    int r = real(fd, to, len), e = errno, type = 0;
    socklen_t n = sizeof type;
    if ((to->sa_family == AF_INET || to->sa_family == AF_INET6) && !getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &n) && type == SOCK_STREAM) server = fd;
    errno = e;
    return r;
}
void host_step(void) {
    static int steps, was;
    if (steps++ % 30) return;
    struct sockaddr_storage a;
    socklen_t n = sizeof a;
    int on = server >= 0 && !getpeername(server, (struct sockaddr *)&a, &n) && (a.ss_family == AF_INET || a.ss_family == AF_INET6);
    if (on != was) host_note(1, on ? "1" : "0");
    was = on;
}
// The pad behind a descriptor, or -1
int host_pad(int fd) {
    struct stat s;
    if (fd < 0 || fd >= 256 || !fds[fd].ino || fstat(fd, &s) || !S_ISSOCK(s.st_mode) || s.st_ino != fds[fd].ino) return -1;
    return fds[fd].pad;
}
// All pads look the same to the game: ten buttons, a stick and a hat. The app has already sorted out the real one.
// The mapping (PAD_ID and the order of the buttons) is setup.c's.
static const int keys[] = {BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST, BTN_TL, BTN_TR, BTN_TL2, BTN_TR2, BTN_SELECT, BTN_START};
int host_ioctl(unsigned long what, void *to) {
    unsigned nr = _IOC_NR(what), size = _IOC_SIZE(what);
    if (_IOC_TYPE(what) != 'E') { errno = ENOTTY; return -1; }
    unsigned char set[KEY_CNT / 8 + 1] = {0};
#define PUT(b) set[(b) / 8] |= (unsigned char)(1 << (b) % 8)
    if (nr == _IOC_NR(EVIOCGID)) { *(struct input_id *)to = (struct input_id){BUS_USB, 0x1209, 0x5042, 1}; return 0; }
    if (nr == _IOC_NR(EVIOCGNAME(0))) { snprintf(to, size, "PB Android pad"); return (int)strlen(to) + 1; }
    if (nr == 0x20) { PUT(EV_SYN); PUT(EV_KEY); PUT(EV_ABS); }
    else if (nr == 0x20 + EV_KEY) for (unsigned i = 0; i < sizeof keys / sizeof *keys; i++) PUT(keys[i]);
    else if (nr == 0x20 + EV_ABS) { PUT(ABS_X); PUT(ABS_Y); PUT(ABS_HAT0X); PUT(ABS_HAT0Y); }
    else if (nr >= 0x40 && nr < 0x40 + ABS_CNT) {
        int hat = nr - 0x40 >= ABS_HAT0X;
        *(struct input_absinfo *)to = (struct input_absinfo){.minimum = hat ? -1 : -32767, .maximum = hat ? 1 : 32767};
        return 0;
    }
    else if (nr >= 0x20 + EV_CNT && nr != _IOC_NR(EVIOCGKEY(0)) && nr != _IOC_NR(EVIOCGUNIQ(0)) && nr != _IOC_NR(EVIOCGPHYS(0))) return 0;
    if (size > sizeof set) { memset(to, 0, size); size = sizeof set; }
    memcpy(to, set, size);
    return (int)size;
}

// ---- a crash in the log ------------------------------------------------------------------------
// The registers, and what on the stack looks like a return address of the game (0x410000 to 0x26a9000).
// The game keeps its temporary files in /tmp, which Android does not have.
EXPORT char *mkdtemp(char *path) {
    static char *(*real)(char *);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "mkdtemp");
    const char *dir = getenv("TMPDIR");
    static char own[512];
    if (!dir || strncmp(path, "/tmp/", 5) || (size_t)snprintf(own, sizeof own, "%s/%s", dir, path + 5) >= sizeof own) return real(path);
    return real(own);
}

#include <signal.h>
#include <ucontext.h>
#include <unistd.h>
static void crash(int sig, siginfo_t *si, void *c) {
    static int again;
    const greg_t *r = ((ucontext_t *)c)->uc_mcontext.gregs;
    if (again++) _exit(128 + sig);
    LOG("crash: signal %d at %llx, address %p, step %ld", sig, r[REG_RIP], si->si_addr, steps);
    LOG("rax %llx rbx %llx rcx %llx rdx %llx rsi %llx rdi %llx rbp %llx rsp %llx", r[REG_RAX], r[REG_RBX], r[REG_RCX], r[REG_RDX], r[REG_RSI], r[REG_RDI], r[REG_RBP], r[REG_RSP]);
    LOG("r8 %llx r9 %llx r10 %llx r11 %llx r12 %llx r13 %llx r14 %llx r15 %llx", r[REG_R8], r[REG_R9], r[REG_R10], r[REG_R11], r[REG_R12], r[REG_R13], r[REG_R14], r[REG_R15]);
    const unsigned long *s = (void *)r[REG_RSP];
    for (int i = 0, n = 0; i < 4000 && n < 24; i++) if (s[i] > 0x410000 && s[i] < 0x26a9000) { LOG("  +%x %lx", i * 8, s[i]); n++; }
    _exit(128 + sig);
}
static void crash_init(void) {          // once a window is there: the runner sets its own at its start
    struct sigaction a = {.sa_sigaction = crash, .sa_flags = SA_SIGINFO | SA_NODEFER};
    sigaction(SIGSEGV, &a, NULL);
    sigaction(SIGBUS, &a, NULL);
    sigaction(SIGILL, &a, NULL);
}
