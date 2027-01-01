// SPDX-License-Identifier: MIT
// Changes to the game's code in memory (never to its file), each only where the expected bytes are.
#include "pbshim.h"
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "native/ops.h"

static void put(const char *what, uintptr_t at, const char *old, const char *new, size_t n) {
    long pg = sysconf(_SC_PAGESIZE);
    void *p = (void *)(at & ~(uintptr_t)(pg - 1));
    size_t len = at + n - (uintptr_t)p;
    if (memcmp((void *)at, old, n)) { fprintf(stderr, "pbshim: %s: another version of the game, not done\n", what); return; }
    if (mprotect(p, len, PROT_READ | PROT_WRITE | PROT_EXEC)) return;
    memcpy((void *)at, new, n);
    mprotect(p, len, PROT_READ | PROT_EXEC);
    fprintf(stderr, "pbshim: %s\n", what);
}

// Tests only: the runner's random_set_seed(), and every seed the game sets itself becomes this one,
// so that a battle (its stage, items, the computer's moves) can be repeated.
// The places are changed before the game starts, with PBSHIM_SEED: box64 does not survive a change to
// code it has already translated and linked.
static void fix_seed(unsigned v) {
    char m[8] = "\xbf\0\0\0\0\x90\x90\x90";       // mov $v, %edi
    memcpy(m + 1, &v, 4);
    put("random_set_seed fixed", 0x21b1d82, "\xe8\xc9\x56\xf1\xff\x89\xc7", m, 7);
    put("randomize fixed", 0x21b1dfa, "\x48\xc1\xe0\x10\x09\xc7\x31\xcf", m, 8);
}
void patch_seed(unsigned v) {
    if (!memcmp((void *)0x21b1d8d, "\x5b\x41\x5e\xe9\x8b\xd2\xf0\xff", 8)) ((void (*)(unsigned))0x20bf020)(v);
    else fprintf(stderr, "pbshim: no seed, another version of the game\n");
}

// The garbage collector marks every live object on every step, a fifth of the main thread's time.
// Its on/off switch is the one of the runner's own gc_enable(); here it is on for one step in N, and for the
// step after a long one (a loading screen), where it doesn't show.
static volatile unsigned char *const gc_on = (void *)0x323add1;
static int gc_every;

// The pace. The runner takes one step, draws, swaps, and then sleeps until 1/60 s after the step began;
// when a step comes late it just goes on from there, and the game runs slower. Here the steps keep to
// a clock of their own, and drawing (with the swap) is what gives way: one step in PBSHIM_PACE is drawn,
// up to two more go undrawn while the steps are behind. Only what is more than MAXLATE behind is given
// up as slower play. The switch is the one of the game's draw_enable_drawevent(), which its own frameskip
// uses the same way; the game's calls to it are cut off.
#define MAXLATE 60000
static volatile unsigned char *const draw_on = (void *)0x32d8870;
static volatile int64_t *const step_start = (void *)0x32dcbf8;     // us, on the runner's clock
static volatile const int *const step_rate = (void *)0x32378a4;
static int64_t (*const runner_us)(void) = (void *)0x213f140;
static int known, pace;
long steps, steps_lost_us;

int patch_drawn(void) { return !pace || *draw_on; }     // the runner swaps after undrawn steps too

// One collection is one or more steps of the runner's (gc_state is not 0 between them), and what it finds may call
// for one of the next older generation (gc_next). It stays on until that is over: objects that are never
// collected otherwise fill hundreds of MB within minutes.
static volatile const int *const gc_state = (void *)0x3304d64, *const gc_gen = (void *)0x3304df4, *const gc_next = (void *)0x3304df8;
static void gc_step(void) {
    static long began;
    static int64_t before;
    int64_t t = runner_us();
    if (*gc_on) {
        static int log = -1;
        if (log < 0) log = getenv("PBSHIM_GCLOG") != NULL;
        if (log) LOG("gc step %ld: %d ms, generation %d, state %d, next %d, objects %d %d %d %d", steps, (int)((t - before) / 1000), *gc_gen, *gc_state, *gc_next,
                     *(int *)0x32d8500, *(int *)0x32d8568, *(int *)0x32d85d0, *(int *)0x32d8638);
        if ((!*gc_state && !*gc_next) || steps - began > 240) *gc_on = 0;
    }
    if (!*gc_on && (steps - began >= gc_every || (t - before > 400000 && steps - began > 60))) { *gc_on = 1; began = steps; }
    before = t;
}

// before every step; the caller may come more than once between two steps
void patch_step(void) {
    static int64_t last = -1, due;
    static int undrawn;
    if (!known || *step_start == last) return;
    steps++;
    setup_step();
    script_step();
    osk_step();
    if (gc_every > 1) gc_step();
    if (pace) {
        int64_t now = runner_us(), period = 1000000 / (*step_rate > 0 ? *step_rate : 60);
        due += period;                                      // when the coming step should begin
        if (now - due > MAXLATE) { steps_lost_us += now - due - MAXLATE; due = now - MAXLATE; }
        if (due - now > period) due = now + period;
        *step_start = due - period;                         // the runner sleeps until due, or not at all
        undrawn++;
        int draw = undrawn >= pace + 2 || (undrawn >= pace && now - due < period);
        *draw_on = (unsigned char)draw;
        if (draw) undrawn = 0;
    }
    last = *step_start;
}

// The runner's busiest small functions have native code (native/pbnative.c). Our box64 takes the
// instruction 0F 3F n for it; after it a jump to the bytes it replaced, for what the native code leaves
// to the x86 one. Those go where the runner's block pools were: the native allocator replaces them.
#define ROOM 0x223c650
#define ROOM_END 0x223d2d0
static void native_ops(void) {
    static const struct { int n; uintptr_t at; int len, rip; const char *bytes; } op[] = {
#define X(n, name, addr, len, rip, bytes) {n, addr, len, rip, bytes},
        OPS(X)
#undef X
    };
    enum { N = sizeof op / sizeof *op };
    uintptr_t from = 0x447000, to = 0x25d9000, r = ROOM;
    for (int i = 0; i < N; i++) if (memcmp((void *)op[i].at, op[i].bytes, op[i].len)) { fprintf(stderr, "pbshim: no native code, another version of the game\n"); return; }
    if (mprotect((void *)from, to - from, PROT_READ | PROT_WRITE | PROT_EXEC)) return;
    for (int i = 0; i < N; i++) {
        unsigned char *f = (void *)op[i].at, *t = (void *)r;
        int l = op[i].len, d;
        memcpy(t, f, l);
        if (op[i].rip) { memcpy(&d, t + op[i].rip, 4); d += (int)(op[i].at - r); memcpy(t + op[i].rip, &d, 4); }
        t[l] = 0xe9; d = (int)(op[i].at + l - (r + l + 5)); memcpy(t + l + 1, &d, 4);
        f[0] = 0x0f; f[1] = 0x3f; f[2] = (unsigned char)op[i].n;
        f[3] = 0xe9; d = (int)(r - (op[i].at + 8)); memcpy(f + 4, &d, 4);
        r += (l + 5 + 15) & ~15;
        if (r > ROOM_END) abort();
    }
    mprotect((void *)from, to - from, PROT_READ | PROT_EXEC);
    fprintf(stderr, "pbshim: %d functions with native code\n", N);
}

// On every loading screen obj_global's step sets its border sprite to -1 and loads border.png again; the old
// one is never freed: with 1920x1080 pixels, twice in memory and once on the GPU, 20 MB each time. Here it is
// loaded once. The code goes to a page of its own at a low address, in reach of the game's jumps, and the note
// that it's done to the page after it.
static unsigned char *low;                             // that page, or NULL
#define LOW 0x20000
#define TEXT(x) #x
#define TEXT2(x) TEXT(x)
__asm__(".pushsection .rodata\n"
    "once: movl $0x2f, 0x15f8(%rsp)\n cmpb $0, " TEXT2(LOW) "+0x1000\n movb $1, " TEXT2(LOW) "+0x1000\n je 2f\n"
    " mov 0x38(%rsp), %rax\n cmpl $5, 0xc(%rax)\n je 2f\n"              // the border sprite: undefined
    " cmpl $0, 0xc(%rax)\n jne 1f\n cmpq $0, (%rax)\n jl 2f\n"         // or a number below 0
    "1: mov $0x177df4e, %r11d\n jmp *%r11\n2: mov $0x177d8cc, %r11d\n jmp *%r11\n"
    "once_end:\n .popsection");
extern const char once[], once_end[];
// The build code: at every start obj_game_build_code_calculator turns all rooms into text and hashes them, over a
// minute here, so that online players can tell that their games are the same. The same files give the same
// result: it is kept in ~/.config/pb/build-code with the sizes and times of those files.
__asm__(".pushsection .rodata\n"
    "hash: jns 1f\n mov 0x330(%rsp), %rdi\n xor %esi, %esi\n call *" TEXT2(LOW) "+0x1008\n test %eax, %eax\n jne 2f\n"
    " mov $0x1703985, %r11d\n jmp *%r11\n"                               // the next room
    "1: mov 0x330(%rsp), %rdi\n mov $1, %esi\n call *" TEXT2(LOW) "+0x1008\n"
    "2: mov $0x1704c6c, %r11d\n jmp *%r11\n"                             // all rooms done
    "hash_end:\n .popsection");
extern const char hash[], hash_end[];
struct text { char *s; int refs, size; };
struct value { struct text *t; int flags, kind; };
static int build_code(void *self, int finished) {
    static int asked, had;
    char file[300];
    if (!finished && asked) return 0;
    snprintf(file, sizeof file, "%s/build-code", conf_dir);
    asked = 1;
    struct value *(*var)(void *, int) = (*(void ***)self)[3];
    struct value *v = var(self, *(int *)0x31c6a18);             // s2: the hash so far
    struct stat a, b;
    char now[200], old[200] = "", code[200] = "";
    int size = 0;
    if (!v || (v->kind & 0xffffff) != 1 || !v->t || stat("/proc/self/exe", &a) || stat("assets/game.unx", &b)) return 0;
    snprintf(now, sizeof now, "%lld %lld %lld %lld\n", (long long)a.st_size, (long long)a.st_mtime, (long long)b.st_size, (long long)b.st_mtime);
    FILE *f;
    if (!finished) {
        if (!(f = fopen(file, "r"))) return 0;
        had = fgets(old, sizeof old, f) && !strcmp(old, now) && fscanf(f, "%d %199s", &size, code) == 2 && *code;
        fclose(f);
        if (!had) return 0;
        struct text *t = malloc(sizeof *t);
        *t = (struct text){strdup(code), 1 << 30, size};        // never freed by the game
        v->t = t;
        LOG("build code from %s", file);
        return 1;
    }
    if (!had && v->t->s && *v->t->s && (f = fopen(file, "w"))) { fprintf(f, "%s%d %s\n", now, v->t->size, v->t->s); fclose(f); }
    return 0;
}
static void keep_build_code(void) {
    int d = LOW + 0x200 - (0x170397f + 5);
    char new[] = "\xe9....\x90";
    memcpy(new + 1, &d, 4);
    *(int (**)(void *, int))(LOW + 0x1008) = build_code;
    put("the build code is kept", 0x170397f, "\x0f\x89\xe7\x12\x00\x00", new, 6);
}
// A function of ours before one of the game's, with what that one is called with. All begin with the same bytes,
// push %rbp; push %r15; push %r14, which move into the way there.
__asm__(".pushsection .rodata\n"
    "hook: push %rdi\n push %rsi\n push %rdx\n push %rcx\n push %r8\n push %r9\n sub $8, %rsp\n"
    " mov $0x11223344, %r11d\n call *(%r11)\n"                         // where our function's address is
    " add $8, %rsp\n pop %r9\n pop %r8\n pop %rcx\n pop %rdx\n pop %rsi\n pop %rdi\n"
    " push %rbp\n push %r15\n push %r14\n mov $0x55667788, %r11d\n jmp *%r11\n"
    "hook_end:\n .popsection");
extern const char hook[], hook_end[];
static void before(const char *what, uintptr_t at, void (*f)(void *, void *)) {
    static int n;
    unsigned char *p = low + 0x400 + n * 0x50, *q = memcpy(p, hook, (size_t)(hook_end - hook));
    int slot = LOW + 0x1010 + 8 * n++, back = (int)at + 5, d = (int)((uintptr_t)p - (at + 5));
    memcpy(memmem(q, 0x50, "\x44\x33\x22\x11", 4), &slot, 4);
    memcpy(memmem(q, 0x50, "\x88\x77\x66\x55", 4), &back, 4);
    *(void (**)(void *, void *))(uintptr_t)slot = f;
    char new[] = "\xe9....";
    memcpy(new + 1, &d, 4);
    put(what, at, "\x55\x41\x57\x41\x56", new, 5);
}
static double number(const struct value *v) {
    int k = v->kind & 0xffffff;
    return k == 0 || k == 13 ? *(const double *)v : k == 7 ? *(const int *)v : k == 10 ? (double)*(const int64_t *)v : -1;
}
static void release(struct value *v) { ((void (*)(struct value *))0x448050)(v); }       // the runner's own
// obj_battle_map_crawler's Step_2 goes to the next stage of its list: room_i[++step]. With a file missing the list
// has all of them again; before that step this passes over those that have their file.
static void next_stage(void *self, void *other) {
    if (!*previews_dir) return;
    struct value *(**var)(void *, int) = *(void **)self;                        // 2: to read, 3: to write
    struct value *step = var[3](self, *(int *)0x31c9168), *list = var[2](self, *(int *)0x31c6348);
    if (!step || !list || (list->kind & 0xffffff) != 2 || !list->t || number(step) < 0) return;
    const char *a = (const char *)list->t;
    struct value *rooms = *(struct value *const *)(a + 8);
    int n = *(const int *)(a + 0x24), from = (int)number(step), i = from;
    for (; i + 2 < n; i++) {
        struct value name = {.kind = 5}, *arg = &rooms[i + 1];
        struct value *r = ((struct value *(*)(void *, void *, struct value *, int, int, struct value **))0x20da1f0)
            (self, other, &name, 1, *(int *)0x31d90b8, &arg);                   // room_get_name()
        char file[512];
        if (!r || (r->kind & 0xffffff) != 1 || !r->t || !r->t->s) break;
        snprintf(file, sizeof file, "%s/%s.txt", previews_dir, r->t->s);
        release(r);
        if (access(file, F_OK)) break;
    }
    if (i == from) return;
    LOG("previews: %d stages are done", i - from);
    *(double *)step = i;
    step->kind = 0;
}
// The steps of the screens where the game takes text. Two have a list of options and only sometimes a text to write.
static void text_screen(void *self, void *other) { (void)self; (void)other; osk_wanted(0); }
static void option_screen(void *self, void *other) {
    (void)other;
    struct value *v = (*(struct value *(***)(void *, int))self)[2](self, *(int *)0x31bea48);     // inputting_text
    if (v && number(v) > 0.5) osk_wanted(0);
}
// The stages are called rm_battle_*, and so are four screens around a battle, where the players do talk.
static int in_battle(const char *room) {
    static const char *const screens[] = {"results", "draw", "victory", "config"};
    if (strncmp(room, "rm_battle_", 10)) return 0;
    for (size_t i = 0; i < sizeof screens / sizeof *screens; i++) if (!strcmp(room + 10, screens[i])) return 0;
    return 1;
}
// The online part's step, in all its screens: the chat, there once the player is in a room. Not in a battle: the
// keyboard takes the pad, and the player would stand still.
static void online_step(void *self, void *other) {
    struct value *(*get)(void *, int) = (*(struct value *(***)(void *, int))self)[2];
    enum { TYPING = 0x31b9be8, LOCK = 0x31b9b68, KEY = 0x31b9b58, IN_ROOM = 0x31c60e8, ROOM_ID = 0x31cc588 };
#define VAR(id) number(get(self, *(int *)(uintptr_t)(id)))
    if (VAR(IN_ROOM) <= 0.5) return;
    struct value room = {.kind = 5}, name = {.kind = 5}, *arg = &room;
    ((int (*)(void *, int, int, struct value *))0x2093190)(self, *(int *)ROOM_ID, (int)0x80000000, &room);
    struct value *r = ((struct value *(*)(void *, void *, struct value *, int, int, struct value **))0x20da1f0)
        (self, other, &name, 1, *(int *)0x31d90b8, &arg);                       // room_get_name()
    if (!r || (r->kind & 0xffffff) != 1 || !r->t || !r->t->s) return;
    int battle = in_battle(r->t->s);
    static char last[64];
    if (strncmp(last, r->t->s, sizeof last - 1)) { snprintf(last, sizeof last, "%s", r->t->s); LOG("online, in %s", last); }
    release(r);
    if (battle) { if (VAR(TYPING) > 0.5) osk_close(); return; }
    if (VAR(TYPING) > 0.5) osk_wanted(1);
    else if (VAR(LOCK) <= 0.5) osk_chat((int)VAR(KEY));
}
static void hooks(void) {
    mprotect(low, 0x1000, PROT_READ | PROT_WRITE);
    if (*previews_dir) before("previews in parts", 0x1380d30, next_stage);
    before("keyboard: nickname", 0x1b950c0, text_screen);              // obj_olob_nickname, Other_10
    before("keyboard: password", 0x1bced40, text_screen);              // obj_olob_roompassword, Other_10
    before("keyboard: rooms, servers", 0x1f52560, option_screen);      // par_olob_input_menu, Other_10
    before("keyboard: saved rules", 0x14103d0, text_screen);           // obj_bcon_gameplay_new, process_namebox
    before("keyboard: chat", 0x1bf5580, online_step);                  // obj_online, Step_2
    mprotect(low, 0x1000, PROT_READ | PROT_EXEC);
}
static void load_once(void) {
    unsigned char *b = (void *)0x177d8c1, *p = (void *)LOW;
    const char old[] = "\xc7\x84\x24\xf8\x15\x00\x00\x2f\x00\x00\x00";
    char new[] = "\xe9....\x90\x90\x90\x90\x90\x90";
    if (memcmp(b, old, 11) || mmap(p, 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) != p) return;
    memcpy(p, once, (size_t)(once_end - once));
    memcpy(p + 0x200, hash, (size_t)(hash_end - hash));
    mprotect(p, 0x1000, PROT_READ | PROT_EXEC);
    low = p;
    int d = (int)(p - (b + 5));
    memcpy(new + 1, &d, 4);
    put("the border picture is loaded once", 0x177d8c1, old, new, 11);
}

void patch_game(void) {
    char exe[256];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe - 1);
    exe[n > 0 ? n : 0] = 0;
    const char *b = strrchr(exe, '/');
    if (!b || strcmp(b, "/pb")) return;
    setup();
    // Tests only: the hash over every room that online play compares (Step_1 of
    // obj_game_build_code_calculator) counts as finished at once.
    const char *e = getenv("PBSHIM_NOHASH");
    if (e && *e == '1') put("build code skipped, no online play", 0x170397f, "\x0f\x89\xe7\x12\x00\x00", "\x90\xe9\xe7\x12\x00\x00", 6);
    load_once();
    if (low && !(e && *e == '1')) keep_build_code();
    if (low) hooks();
#ifdef PB_ANDROID
    // The collector has a thread of its own that frees what the main one listed; they agree with plain counters (asked for
    // 0x32fecb4, done 0x32fecb0), counting on x86's order of writes. On the phone, battles crashed within a minute: blocks
    // already freed were written to. Barriers around the counters were not enough. This is the runner's own switch (in use,
    // wanted) for doing it on the main thread; it took less CPU in all.
    e = getenv("PBSHIM_GCTHREAD");
    if (!(e && *e == '1') && *(short *)0x323adc4 == 0x0101) { *(short *)0x323adc4 = 0; LOG("the collector stays on the main thread"); }
#endif
    if (getenv("BOX64_NATIVE_OPS")) native_ops();
    e = getenv("PBSHIM_SEED");
    if (e) fix_seed((unsigned)atoi(e));
    // the main loop: cmpl $0, exit code; sets %al; cmpb $0, draw_on; setne %cl
    known = !memcmp((void *)0x208528b, "\x0f\x98\xc0\x80\x3d\xdb\x35\x25\x01\x00\x0f\x95\xc1", 13);
    e = getenv("PBSHIM_PACE");
    pace = known ? e ? atoi(e) : 2 : 0;      // 60 steps a second, every second one drawn: an even 30 frames
    e = getenv("PBSHIM_HOLD");
    video_hold = pace ? e ? atoi(e) : pace : 0;
    if (pace) put("steps on their own clock", 0x2158b70, "\x50\x31\xf6\x4c\x89\xc7", "\xc3\x31\xf6\x4c\x89\xc7", 6);
    // gc_enable(): push %rax; xor %esi, %esi; mov %r8, %rdi; call; mov %al, gc_on
    e = getenv("PBSHIM_GC");
    if (!memcmp((void *)0x21c2b3b, "\x88\x05\x90\x82\x07\x01", 6)) gc_every = e ? atoi(e) : 20;
}
