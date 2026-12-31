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
#include <sys/stat.h>
#include <sys/types.h>

int pb_w = 1280, pb_h = 720, video_hold;
unsigned video_shown[5];
static int (*h_open)(int *, int *), (*h_bind)(int), (*h_event)(void *), (*h_pad)(int);
static unsigned (*h_fbo)(void);
static void (*h_swap)(void), (*h_text)(int, const char *), (*h_note)(int, const char *);

static int load(void) {
    static int rc = 1;
    if (rc <= 0) return rc;
    void *h = dlopen("libpbhost.so", RTLD_NOW);
    if (!h) { LOG("no libpbhost: %s", dlerror()); return rc = -1; }
#define SYM(n) if (!(*(void **)&h_##n = dlsym(h, "pbhost_" #n))) { LOG("libpbhost lacks " #n); return rc = -1; }
    SYM(open) SYM(bind) SYM(event) SYM(pad) SYM(fbo) SYM(swap) SYM(text) SYM(note)
    return rc = h_open(&pb_w, &pb_h);
}
int video_open(void) { return load(); }
int video_bind(int on) { return load() ? 0 : h_bind(on); }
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
