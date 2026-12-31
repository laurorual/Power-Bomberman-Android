// SPDX-License-Identifier: MIT
// Gamepads. The runner reads /dev/input/event* itself, but the game takes one control for each direction
// and never the pad's direction keys when they are a "hat". Here the direction keys move the left stick's axes,
// all the way, so that both work, in the game and where it asks for the controls. The stick's axes are the ones the
// mapping names (on the RG351P/V they are ABS_Z and ABS_RX, both the wrong way round). A pad without any axis gets
// a stick that only the direction keys move. While the on-screen keyboard is there, it has the pads.
#include "pbshim.h"
#include <errno.h>
#include <sys/socket.h>
#include <dlfcn.h>
#include <signal.h>
#include <stdarg.h>
#include <unistd.h>
#include <stdlib.h>
#include <linux/input.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/types.h>

static struct pad { dev_t dev; int is, keys, quit, made, axis[2], back[2], lo[2], hi[2], stick[2], held[2], code[8]; } pads[256];   // by file descriptor
#define HAS(set, b) ((set)[(b) / 8] >> ((b) % 8) & 1)

static int ask(int fd, unsigned long what, void *to) {
    static int (*real)(int, unsigned long, ...);
#ifdef PB_ANDROID
    if (host_pad(fd) >= 0) return host_ioctl(what, to);
#endif
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "ioctl");
    return real(fd, what, to);
}
// The runner's own count of the axes: all but the "hats" (0x10 to 0x17)
static int axis_code(const unsigned char *abs, int n) {
    for (int c = 0; c < ABS_CNT - 1; c++) if ((c & ~7) != ABS_HAT0X && HAS(abs, c) && n-- == 0) return c;
    return -1;
}

// What the keyboard's buttons are on this pad, in the order of "to": from the runner's own mapping file, where
// "a:b1" is the pad's second button; its buttons count from BTN_JOYSTICK up.
static const int to[8] = {BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST, BTN_TL, BTN_TR, BTN_SELECT, BTN_START};
static void mapping(int fd, struct pad *p, const unsigned char *keys, const unsigned char *abs) {
    static const char *const name[8] = {",a:b", ",b:b", ",x:b", ",y:b", ",leftshoulder:b", ",rightshoulder:b", ",back:b", ",start:b"};
    static const char *const stick[2] = {",leftx:a", ",lefty:a"};
    memcpy(p->code, to, sizeof to);
    for (int i = 0; i < 2; i++) p->axis[i] = HAS(abs, ABS_X + i) ? ABS_X + i : axis_code(abs, i);
    struct input_id id;
    FILE *f = fopen("assets/gamecontrollerdb.txt", "r");
    char guid[33], line[1024];
    if (!f) return;
    if (!ask(fd, EVIOCGID, &id)) {
        snprintf(guid, sizeof guid, "%02x%02x0000%02x%02x0000%02x%02x0000%02x%02x0000", id.bustype & 255, id.bustype >> 8, id.vendor & 255, id.vendor >> 8,
                 id.product & 255, id.product >> 8, id.version & 255, id.version >> 8);
        while (fgets(line, sizeof line, f)) {
            if (strncmp(line, guid, 32)) continue;
            for (int i = 0; i < 8; i++) {
                char *s = strstr(line, name[i]);
                int n = s ? atoi(s + strlen(name[i])) : -1;
                for (int c = BTN_JOYSTICK; n >= 0 && c < KEY_CNT; c++) if (keys[c / 8] >> (c % 8) & 1 && n-- == 0) p->code[i] = c;
            }
            for (int i = 0; i < 2; i++) {       // "leftx:a0~" = the first axis, the wrong way round
                char *a = strstr(line, stick[i]), *end;
                if (!a) continue;
                int c = axis_code(abs, (int)strtol(a + strlen(stick[i]), &end, 10));
                if (c >= 0) { p->axis[i] = c; p->back[i] = *end == '~'; }
            }
            DBG("pad %d: axes %d %d, back %d %d", fd, p->axis[0], p->axis[1], p->back[0], p->back[1]);
            DBG("pad %d: buttons %d %d %d %d", fd, p->code[0], p->code[1], p->code[2], p->code[3]);
            break;
        }
    }
    fclose(f);
}
static int osk_code(const struct pad *p, int code) {
    for (int i = 0; i < 8; i++) if (p->code[i] == code) return to[i];
    return 0;
}

static struct pad *pad(int fd) {
    struct stat s;
#ifdef PB_ANDROID
    if (host_pad(fd) < 0 || fstat(fd, &s)) return NULL;
    s.st_rdev = s.st_ino;
#else
    if (fd < 0 || fd >= 256 || fstat(fd, &s) || !S_ISCHR(s.st_mode)) return NULL;
#endif
    struct pad *p = &pads[fd];
    if (p->dev == s.st_rdev) return p;
    unsigned char abs[ABS_CNT / 8 + 1] = {0}, keys[KEY_CNT / 8 + 1] = {0};
    *p = (struct pad){.dev = s.st_rdev};
    if (ask(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys) < 0 || !HAS(keys, BTN_SOUTH)) return p;
    ask(fd, EVIOCGBIT(EV_ABS, sizeof abs), abs);
    p->keys = (HAS(abs, ABS_HAT0X) && HAS(abs, ABS_HAT0Y)) || HAS(keys, BTN_DPAD_UP);
    p->made = p->keys && axis_code(abs, 0) < 0;
    if (p->made) abs[0] |= 3;       // ABS_X and ABS_Y
    mapping(fd, p, keys, abs);
    for (int i = 0; i < 2; i++) {
        struct input_absinfo a = {.minimum = -32767, .maximum = 32767};
        if (p->axis[i] < 0 || (!p->made && ask(fd, EVIOCGABS(p->axis[i]), &a) < 0)) return p;
        p->lo[i] = a.minimum; p->hi[i] = a.maximum; p->stick[i] = a.value;
    }
    p->is = 1;
    return p;
}

// The runner asks the pad for its axes: the made stick is there too
EXPORT int ioctl(int fd, unsigned long what, ...) {
    va_list l;
    va_start(l, what);
    void *to = va_arg(l, void *);
    va_end(l);
    int r = ask(fd, what, to), nr = (int)_IOC_NR(what);
    if (_IOC_TYPE(what) != 'E' || (nr != 0x20 + EV_ABS && nr != 0x40 + ABS_X && nr != 0x40 + ABS_Y)) return r;
    struct pad *p = pad(fd);
    if (!p || !p->made) return r;
    if (nr == 0x20 + EV_ABS) { if (r >= 0 && _IOC_SIZE(what)) *(unsigned char *)to |= 3; return r; }
    int i = nr - 0x40;
    *(struct input_absinfo *)to = (struct input_absinfo){.value = p->held[i] < 0 ? p->lo[i] : p->held[i] ? p->hi[i] : 0, .minimum = p->lo[i], .maximum = p->hi[i]};
    return 0;
}

#ifdef PB_ANDROID
// The runner looks at a pad once a step and keeps only how it was left: a button pressed and let go since the last look would
// be lost (Android can deliver both at once). So a step gets no more than one change of each button; the rest waits for the next.
static int one_change(int fd, size_t *n) {
    static struct { int fd; long step; } cut[8];
    struct input_event e[32];
    ssize_t r = recv(fd, e, sizeof e, MSG_PEEK | MSG_DONTWAIT);
    if (r < (ssize_t)sizeof *e) return 1;                      // nothing, closed or not a socket: read() tells
    int all = (int)((size_t)r / sizeof *e), k = fd & 7;
    if (cut[k].fd == fd && cut[k].step == steps) return 0;
    for (int i = 1; i < all; i++)
        for (int j = 0; j < i; j++)
            if (e[i].type != EV_SYN && e[i].type == e[j].type && e[i].code == e[j].code) {
                cut[k].fd = fd; cut[k].step = steps;
                *n = (size_t)i * sizeof *e;
                return 1;
            }
    return 1;
}
#endif
EXPORT ssize_t read(int fd, void *buf, size_t n) {
    static ssize_t (*real)(int, void *, size_t);
    if (!real) *(void **)&real = dlsym(RTLD_NEXT, "read");
#ifdef PB_ANDROID
    if (n == 32 * sizeof(struct input_event) && !one_change(fd, &n)) { errno = EAGAIN; return -1; }
    int runner = n % sizeof(struct input_event) == 0 && n;
#else
    int runner = n == 32 * sizeof(struct input_event);     // the runner's size
#endif
    ssize_t r = real(fd, buf, n);
    if (!runner || r < (ssize_t)sizeof(struct input_event)) return r;
    struct pad *p = pad(fd);
    if (!p || !p->is) return r;
    for (struct input_event *e = buf, *end = e + (size_t)r / sizeof *e; e < end; e++) {
        int i, v;
        if (e->type == EV_ABS && (e->code == p->axis[0] || e->code == p->axis[1])) {
            i = e->code == p->axis[1];
            p->stick[i] = e->value;
            if (p->held[i]) { e->type = EV_SYN; e->code = SYN_REPORT; continue; }
            int mid = (p->lo[i] + p->hi[i]) / 2, half = (p->hi[i] - p->lo[i]) / 4;
            v = e->value > mid + half ? 1 : e->value < mid - half ? -1 : 0;
            if (osk_axis(i, p->back[i] ? -v : v)) e->value = mid;
            continue;
        }
        if (e->type == EV_KEY && !(e->code >= BTN_DPAD_UP && e->code <= BTN_DPAD_RIGHT)) {
            int c = osk_code(p, e->code), bit = c == BTN_SELECT ? 1 : c == BTN_START ? 2 : 0;
            // Select + Start ends the game, as SIGTERM does: it saves, and box64 writes its cache. gptokeyb2 would use
            // SIGKILL, and does not find the process: box64 gives it the name of the game's program.
            p->quit = e->value ? p->quit | bit : p->quit & ~bit;
#ifndef PB_ANDROID       // the app has a menu for that
            if (bit && p->quit == 3) kill(getpid(), SIGTERM);
#endif
            if (osk_button(c, e->value)) { e->type = EV_SYN; e->code = SYN_REPORT; }
            continue;
        }
        if (!p->keys) continue;
        if (e->type == EV_ABS && (e->code == ABS_HAT0X || e->code == ABS_HAT0Y)) { i = e->code - ABS_HAT0X; v = e->value; }
        else if (e->type == EV_KEY && e->code >= BTN_DPAD_UP && e->code <= BTN_DPAD_RIGHT) {    // up, down, left, right
            i = e->code < BTN_DPAD_LEFT;
            v = !e->value ? 0 : e->code & 1 ? 1 : -1;
        } else continue;
        p->held[i] = v;
        e->type = EV_ABS;
        e->code = (__u16)p->axis[i];
        int mine = osk_axis(i, v);
        if (p->back[i]) v = -v;
        e->value = mine ? (p->lo[i] + p->hi[i]) / 2 : v < 0 ? p->lo[i] : v > 0 ? p->hi[i] : p->stick[i];
    }
    return r;
}
