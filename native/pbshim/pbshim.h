// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stdio.h>

#define EXPORT __attribute__((visibility("default")))

extern int pb_debug;
#define LOG(...) do { fprintf(stderr, "pbshim: " __VA_ARGS__); fputc('\n', stderr); } while (0)
#define DBG(...) do { if (pb_debug) LOG(__VA_ARGS__); } while (0)

enum { PB_KEYDOWN, PB_KEYUP, PB_QUIT, PB_MOTION, PB_BUTTONDOWN, PB_BUTTONUP };
typedef struct { int type, scancode, mods, x, y; } pb_event;

// video.c: one 640x480 GLES 3 window, on SDL2 (the console) or an EGL pbuffer (PC tests)
extern int pb_w, pb_h;
int video_open(void);
int video_bind(int on);          // the context on the calling thread, or off it
void video_swap(void);
extern int video_hold;             // refreshes each frame stays on the screen, at least
extern unsigned video_shown[5];
void video_interval(int n);
void video_close(void);
int video_poll(pb_event *ev);
void *video_proc(const char *name);
#ifdef PB_ANDROID            // android.c instead of video.c
unsigned video_fbo(void);    // the window is a framebuffer object
int host_pad(int fd);
int host_ioctl(unsigned long what, void *to);
void host_text(int want, int in_chat);
void host_note(int what, const char *s);
void host_step(void);
#else
#define video_fbo() 0u
#endif

// stats.c: frame times and memory (PBSHIM_STATS), scripted keys and pictures (PBSHIM_SCRIPT)
void stats_frame(uint64_t before_swap, uint64_t after_swap);
int script_poll(pb_event *ev);
void script_frame(void);     // before a swap
void script_step(void);      // before a step of the game
uint64_t now_us(void);
void patch_game(void);
void patch_step(void);
int patch_drawn(void);
extern long steps, steps_lost_us;
void patch_seed(unsigned v);

// setup.c: before the game starts
extern char conf_dir[256], previews_dir[300];
void setup(void);
void setup_step(void);

// x11.c
void exit_with_cache(int status) __attribute__((noreturn));
extern uint64_t first_draw;

// osk.c: the on-screen keyboard
void osk_wanted(int in_chat);            // the game waits for text on this step
void osk_chat(int vk);                   // the game would open its chat on this step, with this key
void osk_close(void);                    // ends the chat on this step
void osk_step(void);                     // once a step
void osk_frame(void);                    // before a swap
int osk_poll(pb_event *ev);
void osk_real_key(void);
int osk_button(int code, int value);     // 1: the keyboard has it, not the game
int osk_axis(int axis, int v);

// glq.c: the game's GL calls on a thread of their own
void glq_call(void (*f)(const void *), const void *data, size_t n);     // f there, with a copy of the data
int glq_make_current(void);
void glq_interval(int n);
void glq_swap(void);

// gl.c
void *gl_override(const char *name);
void gl_report(FILE *f);
void gl_dump_frame(void);
