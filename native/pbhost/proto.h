// SPDX-License-Identifier: MIT
// What the app and the game's process say to each other, over one SOCK_SEQPACKET pair (the game's end is PB_HOST_FD).
#pragma once
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

enum { PB_BUFFERS = 5, PB_PADS = 4 };
enum {
    // game -> app
    MSG_BUFFERS = 1,    // a, b: the size it needs. The app answers with the same message (a: 0 if it has none), then PB_BUFFERS
                        // AHardwareBuffer handles; what it says about buffers from then on is about these
    MSG_FRAME,          // a: buffer, ready when the fence that comes with it is; no fence: ready now
    MSG_WANT_TEXT,      // a: the game waits for text (1) or not any more (0); b: 1 for the online chat
    MSG_NOTE,           // a: what (NOTE_*), s
    // app -> game
    MSG_RELEASE = 32,   // a: a buffer that is off the screen when its fence is
    MSG_PAD,            // a: pad, b: evdev type, c: code, d: value
    MSG_PLUG,           // a: pad, b: there or not
    MSG_KEY,            // a: SDL scancode, b: down, c: SDL modifiers
    MSG_QUIT,
    MSG_HOLD,           // a: the game is about to be stopped (1) or goes on (0); b: comes back with NOTE_HELD
};
enum { NOTE_ONLINE = 1,     // s: "1" while the game has a connection to a server
       NOTE_END,            // it has saved and ends
       NOTE_HELD };         // b: of MSG_HOLD; the sound is closed, it may be stopped now
struct msg { int32_t type, a, b, c, d; char s[108]; };

static inline int msg_send(int sock, const struct msg *m, int fd) {
    struct iovec v = {(void *)m, sizeof *m};
    union { struct cmsghdr h; char b[CMSG_SPACE(sizeof(int))]; } c;
    struct msghdr h = {.msg_iov = &v, .msg_iovlen = 1};
    if (fd >= 0) {
        memset(&c, 0, sizeof c);
        h.msg_control = &c; h.msg_controllen = sizeof c;
        struct cmsghdr *p = CMSG_FIRSTHDR(&h);
        p->cmsg_level = SOL_SOCKET; p->cmsg_type = SCM_RIGHTS; p->cmsg_len = CMSG_LEN(sizeof fd);
        memcpy(CMSG_DATA(p), &fd, sizeof fd);
    }
    return sendmsg(sock, &h, MSG_NOSIGNAL) == (ssize_t)sizeof *m ? 0 : -1;
}
// 1: a message, *fd is its descriptor or -1; 0: the other side is gone
static inline int msg_recv(int sock, struct msg *m, int *fd) {
    struct iovec v = {m, sizeof *m};
    union { struct cmsghdr h; char b[CMSG_SPACE(sizeof(int))]; } c;
    struct msghdr h = {.msg_iov = &v, .msg_iovlen = 1, .msg_control = &c, .msg_controllen = sizeof c};
    ssize_t n;
    *fd = -1;
    do n = recvmsg(sock, &h, MSG_CMSG_CLOEXEC); while (n < 0 && errno == EINTR);
    if (n != (ssize_t)sizeof *m) return 0;
    struct cmsghdr *p = CMSG_FIRSTHDR(&h);
    if (p && p->cmsg_type == SCM_RIGHTS) memcpy(fd, CMSG_DATA(p), sizeof *fd);
    return 1;
}
