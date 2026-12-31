// SPDX-License-Identifier: MIT
// PBSHIM_STATS=SECONDS: one line per period on stderr: frames/s, the time the game takes between
//   two swaps (without the swap), its part before the first draw, the time in the swap, the worst frame, memory, texture memory.
// PBSHIM_SCRIPT=FILE: lines "FRAME key SCANCODE [HOLD]", "FRAME shot FILE.ppm", "FRAME maps FILE" (/proc/self/smaps),
//   "FRAME exit", "FRAME seed N FRAMES" (the random numbers, held for that long),
//   "FRAME win NAME" (one line about the frames since the last one: the same frames in every run),
//   "FRAME prof FRAMES" (callgrind, on the PC only);
// PBSHIM_TRACE=FILE: every frame of the windows, see trace_frame().
//   +N instead of FRAME counts from the line before. A shot is what the game drew, before the swap.
#include "pbshim.h"
#include <GLES3/gl3.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#include <valgrind/callgrind.h>

uint64_t now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
}

static long status_kb(const char *key) {
    char l[128];
    long v = 0;
    FILE *f = fopen("/proc/self/status", "r");
    if (!f) return 0;
    while (fgets(l, sizeof l, f)) if (!strncmp(l, key, strlen(key))) { v = atol(l + strlen(key)); break; }
    fclose(f);
    return v;
}

static long frame;

static unsigned wall[4096], logic[4096];   // us of each frame of the window
static int nwin;
static struct { long frame; uint64_t end; unsigned cpu, maj, min, vol, inv; } more[4096];
// wall, logic, CPU time of this thread, page faults, switches (waits, preempted) and end of each frame
static void trace_frame(int i) {
    static struct rusage a;
    static uint64_t c0;
    struct rusage u;
    struct timespec t;
    getrusage(RUSAGE_THREAD, &u);
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    uint64_t c = (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
    more[i].cpu = (unsigned)(c - c0);
    more[i].maj = (unsigned)(u.ru_majflt - a.ru_majflt); more[i].min = (unsigned)(u.ru_minflt - a.ru_minflt);
    more[i].vol = (unsigned)(u.ru_nvcsw - a.ru_nvcsw); more[i].inv = (unsigned)(u.ru_nivcsw - a.ru_nivcsw);
    a = u; c0 = c;
}
static void trace_write(void) {
    const char *p = getenv("PBSHIM_TRACE");
    FILE *f = p ? fopen(p, "a") : NULL;
    if (!f) return;
    for (int i = 0; i < nwin; i++) fprintf(f, "%ld %u %u %u %u %u %u %u %llu\n", more[i].frame, wall[i], logic[i], more[i].cpu, more[i].maj, more[i].min, more[i].vol, more[i].inv, (unsigned long long)more[i].end);
    fclose(f);
}
static int cmp(const void *a, const void *b) { unsigned x = *(const unsigned *)a, y = *(const unsigned *)b; return (x > y) - (x < y); }
static void window(const char *name) {
    static char open_name[32];
    static long steps0, lost0;
    static unsigned shown0[5];
    if (*open_name && nwin) {
        trace_write();
        double t = 0, l = 0;
        int slow = 0;
        for (int i = 0; i < nwin; i++) { t += wall[i]; l += logic[i]; slow += wall[i] > 35000; }
        qsort(wall, (size_t)nwin, sizeof *wall, cmp);
        qsort(logic, (size_t)nwin, sizeof *logic, cmp);
        fprintf(stderr, "pbwin %s speed %.0f%% fps %.1f ms %.1f p50 %.1f p95 %.1f p99 %.1f max %.1f over35 %d%% step %.1f p95 %.1f lost %.0f ms refreshes 1:%u 2:%u 3:%u 4+:%u\n", open_name, (double)(steps - steps0) / 60 * 1e8 / t, 
                nwin * 1e6 / t, t / nwin / 1e3, wall[nwin / 2] / 1e3, wall[nwin * 95 / 100] / 1e3, wall[nwin * 99 / 100] / 1e3, wall[nwin - 1] / 1e3,
                slow * 100 / nwin, l / nwin / 1e3, logic[nwin * 95 / 100] / 1e3, (double)(steps_lost_us - lost0) / 1e3,
                video_shown[1] - shown0[1], video_shown[2] - shown0[2], video_shown[3] - shown0[3], video_shown[4] - shown0[4]);
    }
    snprintf(open_name, sizeof open_name, "%.31s", name);
    nwin = 0;
    steps0 = steps; lost0 = steps_lost_us; memcpy(shown0, video_shown, sizeof shown0);
}

uint64_t first_draw;   // of this frame, set in gl.c: what comes before it is the game's logic
void stats_frame(uint64_t before, uint64_t after) {
    static int secs = -1;
    static uint64_t last, start, game, swap, step, worst, cpu0;
    static long n, slow;
    if (secs < 0) { const char *e = getenv("PBSHIM_STATS"); secs = e ? atoi(e) : 0; }
    frame++;
    if (!secs) return;
    if (last) {
        uint64_t g = before - last, all = after - last;
        game += g; swap += after - before; n++;
        step += first_draw > last ? first_draw - last : g;
        if (all > worst) worst = all;
        if (nwin < 4096) { trace_frame(nwin); more[nwin].frame = frame; more[nwin].end = after; wall[nwin] = (unsigned)all; logic[nwin++] = (unsigned)(first_draw > last ? first_draw - last : g); }
        slow += all > 25000;
        if (all > 100000) LOG("frame %ld took %.0f ms", frame, all / 1000.0);
    } else start = after;
    last = after;
    first_draw = 0;
    if (after - start < (uint64_t)secs * 1000000u || !n) return;
    struct rusage u;
    getrusage(RUSAGE_SELF, &u);
    uint64_t cpu = (uint64_t)(u.ru_utime.tv_sec + u.ru_stime.tv_sec) * 1000000u + (uint64_t)(u.ru_utime.tv_usec + u.ru_stime.tv_usec);
    fprintf(stderr, "pbstat frame %ld fps %.1f game %.2f (step %.2f) swap %.2f worst %.1f slow %ld cpu %.0f%% rss %ld MB ", frame,
            n * 1e6 / (double)(after - start), game / 1000.0 / n, step / 1000.0 / n, swap / 1000.0 / n, worst / 1000.0, slow,
            cpu0 ? 100.0 * (double)(cpu - cpu0) / (double)(after - start) : 0.0, status_kb("VmRSS:") / 1024);
    gl_report(stderr);
    fputc('\n', stderr);
    cpu0 = cpu; start = after; game = swap = step = worst = 0; n = slow = 0;
}

struct act { long at; int kind, code; char arg[200]; };   // kind: 0 down, 1 up, 2 shot, 3 exit, 4 maps, 5 seed, 6/7 callgrind on/off, 8 win, 9 pad
static struct act *acts;
static int nacts, pos;
static void add(long at, int kind, int code, const char *arg) {
    acts = realloc(acts, (size_t)(nacts + 1) * sizeof *acts);
    int i = nacts++;
    while (i && acts[i - 1].at > at) { acts[i] = acts[i - 1]; i--; }
    acts[i].at = at; acts[i].kind = kind; acts[i].code = code;
    snprintf(acts[i].arg, sizeof acts[i].arg, "%s", arg);
}

static void script_load(void) {
    static int done;
    if (done) return;
    done = 1;
    const char *p = getenv("PBSHIM_SCRIPT");
    FILE *f = p ? fopen(p, "r") : NULL;
    if (!f) return;
    char l[300], when[32], what[32], arg[200];
    long at = 0;
    while (fgets(l, sizeof l, f)) {
        int hold = 6;
        if (*l == '#' || sscanf(l, "%31s %31s %199s %d", when, what, arg, &hold) < 2) continue;
        at = *when == '+' ? at + atol(when + 1) : atol(when);
        if (!strcmp(what, "key")) { add(at, 0, atoi(arg), ""); add(at + hold, 1, atoi(arg), ""); }
        else if (!strcmp(what, "shot")) add(at, 2, 0, arg);
        else if (!strcmp(what, "maps")) add(at, 4, 0, arg);
        else if (!strcmp(what, "seed")) { char n[16]; snprintf(n, sizeof n, "%d", hold); add(at, 5, atoi(arg), n); }
        else if (!strcmp(what, "prof")) { add(at, 6, 0, ""); add(at + atol(arg), 7, 0, ""); }
        else if (!strcmp(what, "pad")) add(at, 9, atoi(arg), "");        // for the on-screen keyboard: a button's code; 1 2 3 4: up, down, left, right
        else if (!strcmp(what, "win")) add(at, 8, 0, arg);
        else if (!strcmp(what, "exit")) add(at, 3, 0, "");
    }
    fclose(f);
}

int script_poll(pb_event *ev) {
    script_load();
    if (pos >= nacts || acts[pos].at > steps || acts[pos].kind > 1) return 0;
    memset(ev, 0, sizeof *ev);
    ev->type = acts[pos].kind ? PB_KEYUP : PB_KEYDOWN;
    ev->scancode = acts[pos++].code;
    return 1;
}

static void shot(const char *path) {
    unsigned char *b = malloc((size_t)pb_w * (size_t)pb_h * 4);
    GLint fb;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fb);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glReadPixels(0, 0, pb_w, pb_h, GL_RGBA, GL_UNSIGNED_BYTE, b);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)fb);
    FILE *f = fopen(path, "wb");
    if (f) {
        fprintf(f, "P6\n%d %d\n255\n", pb_w, pb_h);
        for (int y = pb_h - 1; y >= 0; y--) for (int x = 0; x < pb_w; x++) fwrite(b + (y * pb_w + x) * 4, 1, 3, f);
        fclose(f);
        LOG("step %ld: %s", steps, path);
    }
    free(b);
}

static void maps(const char *path) {
    char b[4096];
    size_t n;
    FILE *i = fopen("/proc/self/smaps", "r"), *o = fopen(path, "w");
    while (i && o && (n = fread(b, 1, sizeof b, i)) > 0) fwrite(b, 1, n, o);
    if (i) fclose(i);
    if (o) fclose(o);
    void (*f)(void) = (void (*)(void))video_proc("mt_dump");    // an allocation tracer, when one is preloaded
    if (f) f();
}

// "FRAME" counts the game's steps, drawn or not. A picture is taken at the first swap from then on.
static void script_run(int swap) {
    static long until;
    static int seed;
    script_load();
    while (pos < nacts && acts[pos].at <= steps && acts[pos].kind > 1) {
        if ((acts[pos].kind == 2) != swap) return;
        if (acts[pos].kind == 3) { LOG("script end at step %ld", steps); _exit(0); }
        if (acts[pos].kind == 5) { until = steps + atol(acts[pos].arg); seed = acts[pos++].code; continue; }
        if (acts[pos].kind == 6) { pos++; CALLGRIND_START_INSTRUMENTATION; continue; }
        if (acts[pos].kind == 7) { pos++; CALLGRIND_STOP_INSTRUMENTATION; CALLGRIND_DUMP_STATS; continue; }
        if (acts[pos].kind == 9) {
            int c = acts[pos++].code;
            if (c > 4) { osk_button(c, 1); osk_button(c, 0); }
            else { osk_axis(c < 3, c & 1 ? -1 : 1); osk_axis(c < 3, 0); }
            continue;
        }
        if (acts[pos].kind == 8) { window(acts[pos++].arg); continue; }
        if (acts[pos].kind == 4) maps(acts[pos++].arg); else shot(acts[pos++].arg);
    }
    if (steps < until) patch_seed((unsigned)seed);   // again every step: what follows may start some steps later
}
void script_frame(void) { script_run(1); }
void script_step(void) { script_run(0); }
