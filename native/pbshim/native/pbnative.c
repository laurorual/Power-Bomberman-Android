// SPDX-License-Identifier: MIT
// The runner's busiest small functions as native code (AArch64), called straight from box64's
// translated code by our instruction 0F 3F n, which patch.c puts at their entries. Every function
// here does exactly what the x86 one does in its common cases, or says "not done" (done = 0) before
// it has changed anything, and then the x86 code runs. Compiled with x10-x18 fixed: there box64
// keeps the x86 registers (the rest of them are callee-saved). So no calls to libc here (libc_*: the few that save them).
#include <malloc.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include "ops.h"

typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64; typedef int32_t i32; typedef int64_t i64;
typedef struct { u64 rax, done; } R;
typedef u64 A;
#define OPFN(name) __attribute__((used)) static R name(A a, A b, A c, A d, A e, A f, void *emu)
#define UNUSED (void)a, (void)b, (void)c, (void)d, (void)e, (void)f, (void)emu
#define DONE(v) return (R){(u64)(v), 1}
#ifdef COUNT        // tools: how often each function is called and gives up, and where (the line)
static u32 n_call[64], n_not[1000], n_fn[8192];
#define NOT do { n_not[__LINE__]++; return (R){0, 0}; } while (0)
#else
#define NOT return (R){0, 0}
#endif
#define AT(type, addr) (*(volatile type *)(uintptr_t)(addr))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)

// Large blocks go back to the system when they are freed, and two arenas do: memory is what a 1 GB console lacks.
__attribute__((constructor)) static void malloc_settings(void) {
    mallopt(M_MMAP_THRESHOLD, 131072);
    mallopt(M_TRIM_THRESHOLD, 131072);
    mallopt(M_ARENA_MAX, 2);
}

static inline u64 self(void) { u64 t; __asm__("mrs %0, tpidr_el0" : "=r"(t)); return t; }
static u64 main_thread;

// ---- memory ------------------------------------------------------------------------------------
// Blocks up to MAXSMALL from one region, in 64 KB spans of one size each, no headers. The main thread
// has an arena without locks, all other threads share the second one. Larger blocks stay with the
// runner's own code. A block freed by the "wrong" side goes on the other arena's locked list.
#define SPAN 16
#define REGION (512ul << 20)
#define NSPAN (REGION >> SPAN)
#define MAXSMALL 2048
#define NCLASS 40
typedef struct node { struct node *next; } node;
typedef struct { node *free[NCLASS]; char *at[NCLASS], *end[NCLASS]; node *remote; } arena;
static arena ar[2];
static u32 lock1;
static char *region;
static u32 spans;                   // used so far
static u8 span_class[NSPAN], span_arena[NSPAN], class_of[MAXSMALL / 16 + 1];
static u32 class_size[NCLASS];

static inline void spin(u32 *l) { while (__atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE)) __asm__("yield"); }
static inline void unspin(u32 *l) { __atomic_store_n(l, 0, __ATOMIC_RELEASE); }
static inline int mine(u64 p) { return p - (u64)region < REGION; }
static inline u32 size_of(u64 p) { return class_size[span_class[(p - (u64)region) >> SPAN]]; }

static void copy(void *to, const void *from, u64 n) {
    char *q = to, *e = q + ((n + 15) & ~15ul); const char *s = from;
    while (q < e) { u64 x, y; __asm__("ldp %0, %1, [%3], #16\n stp %0, %1, [%2], #16" : "=&r"(x), "=&r"(y), "+r"(q), "+r"(s) : : "memory"); }
}

static __attribute__((noinline)) void *more(arena *r, int k) {
    // what other threads gave back first
    if (__atomic_load_n(&r->remote, __ATOMIC_RELAXED)) {
        node *n = __atomic_exchange_n(&r->remote, NULL, __ATOMIC_ACQUIRE), *x;
        while (n) { x = n->next; int c = span_class[((u64)n - (u64)region) >> SPAN]; n->next = r->free[c]; r->free[c] = n; n = x; }
        if ((n = r->free[k])) { r->free[k] = n->next; return n; }
    }
    u32 sz = class_size[k];
    if (r->at[k] + sz > r->end[k] || !r->at[k]) {
        u32 s = __atomic_fetch_add(&spans, 1, __ATOMIC_RELAXED);
        if (s >= NSPAN) { __atomic_fetch_sub(&spans, 1, __ATOMIC_RELAXED); return NULL; }
        span_class[s] = (u8)k; span_arena[s] = (u8)(r - ar);
        r->at[k] = region + ((u64)s << SPAN); r->end[k] = r->at[k] + (1u << SPAN);
    }
    void *p = r->at[k]; r->at[k] += sz;
    return p;
}
static inline void *take(arena *r, int k) {
    node *n = r->free[k];
    if (likely(n != NULL)) { r->free[k] = n->next; return n; }
    return more(r, k);
}
static inline void give(arena *r, u64 p) {
    node *n = (node *)p; int k = span_class[(p - (u64)region) >> SPAN];
    n->next = r->free[k]; r->free[k] = n;
}
static inline void *small(u64 n) {
    int k = class_of[(n + 15) >> 4];
    if (likely(self() == main_thread)) return take(&ar[0], k);
    spin(&lock1); void *p = take(&ar[1], k); unspin(&lock1);
    return p;
}
static void small_free(u64 p) {
    int o = span_arena[(p - (u64)region) >> SPAN], main = self() == main_thread;
    if (likely(o == 0 && main)) { give(&ar[0], p); return; }
    if (o == 1 && !main) { spin(&lock1); give(&ar[1], p); unspin(&lock1); return; }
    node *n = (node *)p, *h = __atomic_load_n(&ar[o].remote, __ATOMIC_RELAXED);
    do n->next = h; while (!__atomic_compare_exchange_n(&ar[o].remote, &h, n, 1, __ATOMIC_RELEASE, __ATOMIC_RELAXED));
}

// native malloc for a block that outgrows the region, with the header the runner's code expects
__asm__(".text\n.type libc_malloc, %function\nlibc_malloc:\n"
        "stp x29, x30, [sp, #-96]!\n mov x29, sp\n stp x10, x11, [sp, #16]\n stp x12, x13, [sp, #32]\n"
        "stp x14, x15, [sp, #48]\n stp x16, x17, [sp, #64]\n str x18, [sp, #80]\n bl malloc\n"
        "ldp x10, x11, [sp, #16]\n ldp x12, x13, [sp, #32]\n ldp x14, x15, [sp, #48]\n"
        "ldp x16, x17, [sp, #64]\n ldr x18, [sp, #80]\n ldp x29, x30, [sp], #96\n ret\n");
extern void *libc_malloc(size_t n) __attribute__((visibility("hidden")));
static void *big(u64 n) {
    u32 *h = libc_malloc(n + 32);
    if (!h) return NULL;
    h[0] = h[1] = 0; h[2] = (u32)n; h[3] = 0xdeadc0de; h[4] = 0xbaadb00b; h[5] = h[6] = h[7] = 0;
    // the runner's totals: only shown by its debugger
    u64 t = AT(u64, 0x3639e60) += n; if (t > AT(u64, 0x3639e68)) AT(u64, 0x3639e68) = t;
    AT(u64, 0x3639e70) += n; AT(u32, 0x3639e7c) += 1; AT(u32, 0x3639e80) += (u32)n;
    return h + 8;
}

// The runner clears what a block grows by, counted from the exact old size, which is not kept here.
// So the rest of a block past the size asked for is always kept zero.
static inline void rest(void *p, u64 from) {
    char *q = (char *)p + from, *z = (char *)p + size_of((u64)p);
    for (; (u64)q & 15; q++) *q = 0;
    while (q < z) { __asm__("stp xzr, xzr, [%0], #16" : "+r"(q) : : "memory"); }
}
OPFN(op_alloc) {        // (size, file, line, clear)
    UNUSED;
    if (unlikely(a > MAXSMALL)) NOT;
    if (!a) a = 1;
    void *p = small(a);
    if (unlikely(!p)) NOT;
    rest(p, d & 0xff ? 0 : a);
    DONE(p);
}
OPFN(op_calloc) {       // (size)
    UNUSED;
    if (unlikely(a - 1 >= MAXSMALL)) NOT;
    void *p = small(a);
    if (unlikely(!p)) NOT;
    rest(p, 0);
    DONE(p);
}
OPFN(op_free) {         // (p, no lock)
    UNUSED;
    if (!a) DONE(0);
    if (!mine(a)) NOT;
    small_free(a);
    DONE(0);
}
OPFN(op_realloc) {      // (p, size, file, line, clear)
    UNUSED;
    if (!a) {
        if (!b) DONE(0);
        return op_alloc(b, 0, 0, e, 0, 0, emu);
    }
    if (!mine(a)) NOT;
    if (!b) { small_free(a); DONE(0); }
    u32 old = size_of(a);
    if (b <= MAXSMALL && class_of[(b + 15) >> 4] == span_class[(a - (u64)region) >> SPAN]) { rest((void *)a, b); DONE(a); }
    u64 n = b < old ? b : old;
    void *p = b <= MAXSMALL ? small(b) : NULL;
    int in = p != NULL;                 // the region can be full: the x86 code must not get a block of it
    if (!in && !(p = big(b))) __builtin_trap();
    copy(p, (void *)a, n);
    if (in) rest(p, n);
    else if (e & 0xff) for (u64 i = old; i < b; i++) ((volatile char *)p)[i] = 0;
    small_free(a);
    DONE(p);
}
OPFN(op_is_block) { UNUSED; if (!mine(a)) NOT; DONE(1); }

// ---- the runner's values -----------------------------------------------------------------------
typedef struct { union { double d; u64 p; i32 i; i64 l; }; u32 flags, kind; } rv;
enum { REAL, STR, ARR, REF, UNDEF = 5, OBJ, I32, I64 = 10, BOOL = 13, UNSET = 0xffffff };
#define COPYARR AT(u8, 0x323ab40)       // arrays are copied on write
#define ARROWNER AT(u64, 0x32fe890)
#define K(v) ((v)->kind & 0xffffff)
#define COUNTED(kind) (0x46u >> ((kind) & 31) & 1)

static inline u64 gc_top(void) { i64 n = AT(i32, 0x32fea58); return n <= 0 ? 0 : ((u64 *)AT(u64, 0x32fea50))[n - 1]; }
// the collector has nothing to note when owner comes to hold child (2064c00)
static inline int no_note(u64 owner, u64 child) {
    if (!AT(u8, 0x323add0) || !owner || !child) return 1;
    if (AT(i32, 0x3304d64) == 1) return 0;
    return AT(i32, owner + 0x68) <= AT(i32, child + 0x68);
}
static inline void note_gen(u64 obj) {  // 2064d50
    if (!obj) return;
    i32 g = AT(i32, 0x323ae40), h = AT(i32, obj + 0x68);
    if (h > g) AT(i32, 0x323ae40) = h;
}
// string: {char *text; i32 refs; i32 length}
static inline int str_can(u64 s) { return !s || AT(i32, s + 8) != 1 || (mine(s) && (AT(i32, s + 12) < 0 || !AT(u64, s) || mine(AT(u64, s)))); }
static inline void str_drop(u64 s) {
    i32 n = AT(i32, s + 8) - 1;
    AT(i32, s + 8) = n;
    if (n) return;
    if (AT(i32, s + 12) >= 0 && AT(u64, s)) small_free(AT(u64, s));
    small_free(s);
}
static inline int can_free(const rv *v) {
    switch (K(v)) {
    case STR: return str_can(v->p);
    case REF: return !(v->flags & 8) || !v->p;
    }
    return 1;
}
static inline void do_free(rv *v) {
    u32 k = K(v);
    if (k == STR) { if (v->p) str_drop(v->p); v->p = 0; }
    else if (k == ARR && COPYARR && v->p) {
        AT(i32, v->p + 0x18) -= 1;
        if (!AT(u64, v->p + 0x10)) AT(u64, v->p + 0x10) = ARROWNER;
    }
}
static inline int can_hold(const rv *v) {
    u32 k = K(v);
    if (k == ARR) return !v->p || no_note(gc_top(), AT(u64, v->p));
    if (k == OBJ) return !v->p || no_note(gc_top(), v->p);
    return 1;
}
static inline void do_hold(const rv *v) {       // the count of what v points to; the pointer is copied by the caller
    u32 k = K(v);
    if (k == STR) { if (v->p) AT(i32, v->p + 8) += 1; }
    else if (k == ARR && v->p && COPYARR) {
        AT(i32, v->p + 0x18) += 1;
        if (!AT(u64, v->p + 0x10)) AT(u64, v->p + 0x10) = ARROWNER;
    }
}
// *to = *from, as the runner does it: let go of the old value, then hold the new one
static __attribute__((noinline)) int assign_counted(rv *to, const rv *from) {
    u64 p = from->p; u32 fl = from->flags, nk = from->kind, ok = to->kind;
    if ((COUNTED(ok) && !can_free(to)) || (COUNTED(nk) && !can_hold(from))) return 0;
    rv v = {.p = p, .flags = fl, .kind = nk};
    if (COUNTED(ok)) do_free(to);
    if (COUNTED(nk)) do_hold(&v);
    else if ((nk & 0xffffff) == UNDEF) {
        if ((ok & 0xffffff) == ARR) { if (to->p) note_gen(AT(u64, to->p)); }
        else if (0x844u >> (ok & 31) & 1) note_gen(to->p);
    }
    to->p = p; to->flags = fl; to->kind = nk;
    return 1;
}
static inline int assign(rv *to, const rv *from) {
    u32 nk = from->kind;
    if (unlikely((COUNTED(to->kind) | COUNTED(nk)) || (nk & 0xffffff) == UNDEF)) return assign_counted(to, from);
    to->p = from->p; to->flags = from->flags; to->kind = nk;
    return 1;
}

OPFN(op_rv_free) { UNUSED; rv *v = (rv *)a; if (!can_free(v)) NOT; do_free(v); DONE(0); }
OPFN(op_rv_hold) {      // (to, from): to's kind and flags are already set
    UNUSED;
    rv *v = (rv *)b; u32 k = K(v);
    if (k != STR && k != ARR && k != OBJ) DONE(0);
    if (!can_hold(v)) NOT;
    do_hold(v); ((rv *)a)->p = v->p;
    DONE(0);
}
static __attribute__((noinline)) R rv_assign_counted(A a, A b) { if (a != b && !assign_counted((rv *)a, (rv *)b)) NOT; DONE(a); }
OPFN(op_rv_assign) {
    UNUSED;
    rv *to = (rv *)a; const rv *from = (rv *)b;
    if (unlikely((COUNTED(to->kind) | COUNTED(from->kind)) || K(from) == UNDEF)) return rv_assign_counted(a, b);
    u64 x = from->p; u32 y = from->flags, z = from->kind;
    to->p = x; to->flags = y; to->kind = z;
    DONE(a);
}
OPFN(op_note) { UNUSED; if (!no_note(a, b)) NOT; DONE(0); }

// ---- variables: {i32 size, n, mask, grow; entry *} of {value *, i32 id, i32 hash} --------------
typedef struct { u64 val; i32 id; u32 hash; } ent;
static inline u64 look(u64 obj, u32 id) {
    u64 m = AT(u64, obj + 8);
    if (unlikely(!m)) return 0;
    u32 h = (id + 1) & 0x7fffffff, mask = AT(u32, m + 8), at = h & mask;
    ent *t = (ent *)AT(u64, m + 0x10);
    u32 x = t[at].hash;
    if (likely(x == h)) return t[at].val;
    u32 size = AT(u32, m);
    for (i32 n = 0;;) {
        if (!x || n > (i32)((at + size - (x & mask)) & mask)) return 0;
        at = (at + 1) & mask; n++;
        x = t[at].hash;
        if (x == h) return t[at].val;
    }
}
static inline int plain(u64 v) { const rv *x = (rv *)v; return x->kind != OBJ || !x->p || AT(i32, x->p + 0x74) != 4; }
OPFN(op_look) { UNUSED; DONE(look(a, (u32)b)); }
OPFN(op_var_ref) {      // 2065a80: the variable, or the one of a prototype; made when missing (x86)
    UNUSED;
    u64 v = look(a, (u32)b);
    if (!v) {
        if (!AT(u64, a + 8)) NOT;
        for (u64 o = AT(u64, a + 0x20); o && !v; o = AT(u64, o + 0x20)) v = look(o, (u32)b);
        if (!v) NOT;
    }
    if (!plain(v)) NOT;
    DONE(v);
}
OPFN(op_var_own) { UNUSED; u64 v = look(a, (u32)b); if (!v) NOT; DONE(v); }

// 20c99c0, reading: the variable itself, or an element of the array it holds
static inline int get(rv *to, rv *v, i32 idx) {
    if (idx == (i32)0x80000000) {
        if (!plain((u64)v)) return 0;
        if (K(v) == ARR && COPYARR) { if (!v->p) return 0; if (!AT(u64, v->p + 0x10)) AT(u64, v->p + 0x10) = ARROWNER; }
        return assign(to, v);
    }
    if (K(v) != ARR || idx < 0 || !v->p) return 0;
    if (!AT(u64, v->p + 0x10)) AT(u64, v->p + 0x10) = ARROWNER;
    if (idx >= AT(i32, v->p + 0x24) || !AT(u64, v->p + 8)) return 0;
    rv *x = (rv *)(AT(u64, v->p + 8) + (u64)idx * 16);
    if (!plain((u64)x) || !assign(to, x)) return 0;
    AT(u64, 0x32fe908) = 0;
    return 1;
}
static inline int same(u64 s, u64 t) { while (AT(u8, s) && AT(u8, s) == AT(u8, t)) s++, t++; return AT(u8, s) == AT(u8, t); }
static inline int obj_get(u64 o, u32 id, i32 idx, rv *to) {     // 20931f0, reading
    if (id <= 9999 && (i32)id < AT(i32, 0x32dccd4) && AT(i32, o + 0x74) == 1) {     // built in: by its getter
        switch (AT(u64, 0x32dccf8 + (u64)id * 32)) {
        case 0x208f2d0: to->kind = REAL; to->d = AT(float, o + 0xec); return 1;     // x
        case 0x208f2f0: to->kind = REAL; to->d = AT(float, o + 0xf0); return 1;     // y
        case 0x208f3d0: to->kind = REAL; to->d = AT(float, o + 0x104); return 1;
        case 0x208f640: to->kind = REAL; to->d = AT(float, o + 0x1f0); return 1;
        case 0x208f620: to->kind = 15; to->p = AT(u32, o + 0xb8) | 0x100000000000000; return 1;     // id
        case 0x208f7a0: to->kind = 15; to->p = AT(u32, o + 0xbc) | 0x100000100000000; return 1;
        case 0x208f4a0:                                                             // object_index
            if (AT(u64, o + 0x28) && same(AT(u64, o + 0x28), 0x27af165)) return 0;
            to->kind = 15; to->p = AT(u32, o + 0xb4) | 0x400000100000000; return 1;
        }
        return 0;
    }
    u64 v = look(o, id);
    if (!v) {
        u64 q = AT(u64, o + 0x20);
        if (!q) { u64 g = AT(u64, 0x32fe968); if (!g || !(g = AT(u64, g + 0x38))) return 0; q = AT(u64, g + 0xb0); }
        for (; q && !v; q = AT(u64, q + 0x20)) v = look(q, id);
        if (!v) return 0;
    }
    return get(to, (rv *)v, idx);
}
OPFN(op_get) { UNUSED; if ((e & 0xff) || !get((rv *)a, (rv *)b, (i32)d)) NOT; DONE(1); }
OPFN(op_obj_get) { UNUSED; if ((e & 0xff) || !obj_get(a, (u32)b, (i32)c, (rv *)d)) NOT; DONE(1); }
// 2093700, 20938d0: the object by its number (instances from 100000 on), or in a value
static inline u64 instance(i32 n) {
    if (n < 100000) return 0;
    u64 x = AT(u64, AT(u64, 0x32d8380) + (u64)(u32)(AT(i32, 0x32d8388) & n) * 16);
    while (x && AT(i32, x + 0x10) != n) x = AT(u64, x + 8);
    if (!x || !(x = AT(u64, x + 0x18)) || (AT(u32, x + 0xb0) & 0x100001)) return 0;
    return x;
}
OPFN(op_id_get) { UNUSED; u64 o = instance((i32)a); if (!o || (e & 0xff) || !obj_get(o, (u32)b, (i32)c, (rv *)d)) NOT; DONE(1); }
static inline int to_i32(const rv *v, i32 *to) {
    switch (K(v)) {
    case REAL: case BOOL:
        if (!(v->d > -2147483649.0 && v->d < 2147483648.0)) return 0;
        *to = (i32)v->d; return 1;
    case REF: case I32: case I64: case 15: *to = v->i; return 1;
    }
    return 0;
}
OPFN(op_val_get) {
    UNUSED;
    const rv *v = (rv *)a; i32 n; u64 o;
    if (e & 0xff) NOT;
    if (v->kind == OBJ) o = v->p;
    else if (v->kind == REAL || v->kind == I32 || v->kind == 15) { if (!to_i32(v, &n)) NOT; o = instance(n); }
    else NOT;
    if (!o || !obj_get(o, (u32)b, (i32)c, (rv *)d)) NOT;
    DONE(1);
}
OPFN(op_to_i32) { UNUSED; i32 n; if (!to_i32((rv *)a, &n)) NOT; DONE((u32)n); }

static int grow(u64 r, i32 i) {         // room for item i
    u64 old = AT(u64, r + 8); i32 room = AT(i32, r + 0x28), to = AT(i32, r + 0x1c) & 2 ? (room * 3) / 2 : i + 1;
    if (to < i + 1) to = i + 1;
    if ((old && !mine(old)) || (u64)to * 16 > MAXSMALL) return 0;
    void *p = small((u64)to * 16);
    if (!p) return 0;
    rest(p, 0);
    if (old) { copy(p, (void *)old, (u64)room * 16); small_free(old); }
    AT(u64, r + 8) = (u64)p; AT(i32, r + 0x28) = to;
    return 1;
}
// 20ca150: an element of an array for writing
OPFN(op_arr_ref) {
    UNUSED;
    rv *v = (rv *)a; u64 r = v->p; i32 i = (i32)b;
    if (!r || K(v) != ARR) NOT;
    if (COPYARR && AT(u64, r + 0x10) != ARROWNER && AT(i32, r + 0x18) != 1) NOT;
    if (AT(u8, r + 0x1c) & 1) NOT;
    if (i >= AT(i32, r + 0x24)) {
        if (i >= AT(i32, r + 0x28) && !grow(r, i)) NOT;
        AT(i32, r + 0x24) = i + 1;
    }
    DONE(i < 0 ? 0 : AT(u64, r + 8) + (u64)i * 16);
}

// 21441a0: compare two values: -1 0 1, -2 for not comparable, -9 not done here; eps = how near is equal;
// loud: say so when text is no number
static inline int order(i64 x, i64 y) { return x < y ? -1 : x > y; }
static inline int fits(double d) { return d > -2147483649.0 && d < 2147483648.0; }
// text that strtod makes nothing of, by its first letter (and not "ref ", which the runner knows)
static inline int no_number(const rv *v) {
    const u8 *s = (u8 *)(v->p ? AT(u64, v->p) : 0);
    if (!s) return 0;
    u32 c = *s | 32;
    return !*s || *s == '_' || (c >= 'a' && c <= 'z' && c != 'i' && c != 'n' && c != 'r');
}
static int compare_rest(const rv *x, const rv *y, u32 p, u32 q, double eps, int loud) {
    double w;
    if (p > 15 || q > 15) return -9;
    int xi = p == I32 || p == 15, yi = q == I32 || q == 15;
    if (p == UNDEF && q == UNDEF) return 0;
    if (p == ARR && q == ARR) return !(x->p && x->p == y->p);
    if (p == ARR && q == UNDEF) return x->p != 0;
    if (p == UNDEF && q == ARR) return y->p != 0;
    if ((p == UNDEF && (q == REAL || q == OBJ || yi || q == I64 || q == BOOL)) ||
        (q == UNDEF && (p == REAL || p == OBJ || xi || p == I64 || p == BOOL))) return -2;
    if ((p == ARR && (q == REAL || q == OBJ || yi || q == I64 || q == BOOL)) ||
        (q == ARR && (p == REAL || p == OBJ || xi || p == I64 || p == BOOL))) return loud ? -9 : 1;
    if (p == q && (p == REF || p == OBJ)) return x->p < y->p ? -1 : x->p > y->p;
    if (xi && yi) return order(x->i, y->i);
    if (p == I64 && q == I64) return order(x->l, y->l);
    if (xi && q == I64) return order(x->i, y->l);
    if (p == I64 && yi) return order(x->l, y->i);
    if (xi && q == BOOL) return fits(y->d) ? order(x->i, (i32)y->d) : -9;
    if (p == BOOL && yi) return fits(x->d) ? order((i32)x->d, y->i) : -9;
    if ((p == REAL && q == I64) || (p == I64 && q == REAL)) {
        w = p == REAL ? x->d - (double)y->l : (double)x->l - y->d;
        return w != w ? -9 : eps < __builtin_fabs(w) ? w < 0 ? -1 : 1 : 0;
    }
    if ((p == STR && q == REAL && no_number(x)) || (p == REAL && q == STR && no_number(y))) return loud ? -9 : 1;
    if ((p == STR && (q == REAL || yi || q == I64 || q == BOOL)) || (q == STR && (p == REAL || xi || p == I64 || p == BOOL)) ||
        (p == I64 && q == BOOL) || (p == BOOL && q == I64)) return -9;
    return p == REAL ? -1 : 1;      // of kinds that have no order
}
static inline int compare(const rv *x, const rv *y, double eps, int loud) {
    u32 p = K(x), q = K(y);
    if (p == STR && q == STR) {
        const u8 *s = (u8 *)(x->p ? AT(u64, x->p) : 0), *t = (u8 *)(y->p ? AT(u64, y->p) : 0);
        if (s == t) return 0;
        if (!s || !t) return *(s ? s : t) != 0;
        while (*s && *s == *t) s++, t++;
        return *s == *t ? 0 : *s < *t ? -1 : 1;
    }
    int xi = p == I32 || p == 15, yi = q == I32 || q == 15, xd = p == REAL || p == BOOL, yd = q == REAL || q == BOOL;
    if (xd && yd) {
        double u = x->d, v = y->d, w = u - v;
        if (unlikely(w != w)) { if (__builtin_isinf(u) && __builtin_isinf(v)) w = 0; else return -2; }
        return eps < __builtin_fabs(w) ? w < 0 ? -1 : 1 : 0;
    }
    if (p == 15 && q == 15) return order(x->l, y->l);
    if ((p == REAL && yi) || (xi && q == REAL)) {   // the runner does these two in single precision
        float w = xi ? (float)x->i - (float)y->d : (float)x->d - (float)y->i;
        if (w != w) return -9;
        return eps < (double)__builtin_fabsf(w) ? w < 0 ? -1 : 1 : 0;
    }
    return compare_rest(x, y, p, q, eps, loud);
}
OPFN(op_compare) {
    UNUSED;
    int r = compare((rv *)a, (rv *)b, *(double *)((char *)emu + EMU_XMM0), c & 0xff);
    if (r == -9) NOT;
    DONE((u32)r);
}

static inline int to_real(const rv *v, double *d) {
    switch (K(v)) {
    case REAL: case BOOL: *d = v->d; return 1;
    case I32: case 15: *d = v->i; return 1;
    case I64: *d = (double)v->l; return 1;
    }
    return 0;
}
// ---- truth, numbers, arguments -----------------------------------------------------------------
#define XMM0(emu) (*(double *)((char *)(emu) + EMU_XMM0))
OPFN(op_to_bool) {      // 20ca8f0
    UNUSED;
    const rv *v = (rv *)a;
    switch (K(v)) {
    case REAL: case BOOL: DONE(v->d > 0.5);
    case REF: case OBJ: DONE(v->p != 0);
    case UNDEF: DONE(0);
    case I32: case 15: DONE(v->i > 0);
    case I64: DONE(v->l > 0);
    }
    NOT;
}
OPFN(op_to_real) { UNUSED; double x; if (!to_real((rv *)a, &x)) NOT; XMM0(emu) = x; DONE(0); }   // 20ca5e0
OPFN(op_push) {         // 20cbae0, 20cbb60: whose values are being written, for the collector
    UNUSED;
    if (!AT(u8, 0x323add0)) DONE(0);
    i32 n = AT(i32, 0x32fea58);
    if (n == AT(i32, 0x32fea5c)) NOT;
    ((u64 *)AT(u64, 0x32fea50))[n] = a; AT(i32, 0x32fea58) = n + 1;
    DONE(0);
}
OPFN(op_pop) { UNUSED; i32 n = AT(i32, 0x32fea58) - (i32)a; AT(i32, 0x32fea58) = n < 0 ? 0 : n; DONE(0); }
OPFN(op_arg_handle) {   // 20c6fc0 (args, i, type): the number of a ds_map, a list...
    UNUSED;
    const rv *v = (rv *)a + (i32)b;
    if (K(v) != 15 || (u32)(v->p >> 32) != (u32)c) NOT;
    DONE((u32)v->i);
}
OPFN(op_arg_thing) {    // 20c6ed0 (args, i, type, n, table, any): the same, and it is there
    UNUSED;
    const rv *v = (rv *)a + (i32)b;
    if (K(v) != 15 || (u32)(v->p >> 32) != (u32)c) NOT;
    if (!(f & 0xff) && (v->i < 0 || v->i >= (i32)d || (e && !((u64 *)e)[v->i]))) NOT;
    DONE((u32)v->i);
}
OPFN(op_arg_int) {      // 20c72e0 (args, i)
    UNUSED;
    const rv *v = (rv *)a + (i32)b;
    switch (K(v)) {
    case REAL: case BOOL: if (!(v->d > -9e18 && v->d < 9e18)) NOT; DONE((u32)(i64)v->d);
    case I32: case I64: case 15: DONE((u32)v->i);
    }
    NOT;
}
OPFN(op_look2) {        // 20bcc40: a map with two numbers as the key
    UNUSED;
    u64 m = AT(u64, a + 0x18), key = b << 32 | (u64)(i64)(i32)c;
    u32 h = ((u32)((key * 0x9e3779b97f4a7c55ul) >> 32) + 1) & 0x7fffffff, mask = AT(u32, m + 8), size = AT(u32, m), at = h & mask;
    struct { u64 val, key; u32 hash, x; } *t = (void *)AT(u64, m + 0x10);
    for (i32 n = -1; t[at].hash; at = (at + 1) & mask) {
        if (t[at].hash == h && t[at].key == key) DONE(t[at].val);
        if (++n > (i32)((at - (t[at].hash & mask) + size) & mask)) break;
    }
    DONE(0);
}

// ---- the scripts' operators --------------------------------------------------------------------
#define EPS AT(double, 0x323adc8)
static inline int with_int(u64 a, u64 b, int loud) { rv y = {.d = (double)(i32)b, .flags = 0, .kind = REAL}; return compare((rv *)a, &y, EPS, loud); }
#define CMPOP(name, how, loud) OPFN(name) { UNUSED; int r = with_int(a, b, loud); if (r == -9) NOT; DONE(how); }
CMPOP(op_eq_int, r == 0, 0)
CMPOP(op_gt_int, r > 0, 1)
CMPOP(op_ge_int, r >= 0, 1)
CMPOP(op_lt_int, r < 0 && r != -2, 1)
CMPOP(op_le_int, r <= 0 && r != -2, 1)
OPFN(op_eq_long) {      // 4e1ff0: a == int64
    UNUSED;
    rv y = {.l = (i64)b, .flags = 0, .kind = I64};
    int r = compare((rv *)a, &y, EPS, 0);
    if (r == -9) NOT;
    DONE(r == 0);
}
#define ISNUM(k) ((k) == REAL || (k) == BOOL)
OPFN(op_add) {          // 4ff6f0: a += b
    UNUSED;
    rv *v = (rv *)a; const rv *w = (rv *)b; double x; i32 i;
    switch (K(v)) {
    case REAL: case BOOL: if (!to_real(w, &x)) NOT; if (K(v) == BOOL) v->kind = REAL; v->d += x; DONE(a);
    case I32: if (K(w) == REAL) { v->d = (double)v->i + w->d; v->kind = REAL; DONE(a); }
              if (K(w) == I64 || !to_i32(w, &i)) NOT;
              v->i += i; DONE(a);
    }
    NOT;
}
OPFN(op_sub) {          // 52fc50: a -= b
    UNUSED;
    rv *v = (rv *)a; const rv *w = (rv *)b; double x; i32 i;
    switch (K(v)) {
    case REAL: case BOOL: if (!to_real(w, &x)) NOT; if (K(v) == BOOL) v->kind = REAL; v->d -= x; DONE(a);
    case I32: if (K(w) == REAL) { v->d = (double)v->i - w->d; v->kind = REAL; DONE(a); }
              if (K(w) == I64 || !to_i32(w, &i)) NOT;
              v->i -= i; DONE(a);
    }
    NOT;
}
OPFN(op_mul) {          // 51e8a0: a *= b
    UNUSED;
    rv *v = (rv *)a; const rv *w = (rv *)b; double x;
    if (!ISNUM(K(v)) || !to_real(w, &x)) NOT;
    if (K(v) == BOOL) v->kind = REAL;
    v->d *= x; DONE(a);
}
OPFN(op_div) {          // 502060: a /= b
    UNUSED;
    rv *v = (rv *)a; const rv *w = (rv *)b; double x;
    if (!ISNUM(K(v)) || !to_real(w, &x)) NOT;
    if (K(v) == BOOL) v->kind = REAL;
    v->d /= x; DONE(a);
}
OPFN(op_mul_by) {       // 5bd550 (to, from, number): to = from * number
    UNUSED;
    const rv *v = (rv *)b; rv *to = (rv *)a;
    if (v->kind != REAL && v->kind != BOOL) NOT;
    to->flags = v->flags; to->d = v->d * XMM0(emu); to->kind = REAL; DONE(a);
}
OPFN(op_div_by) {       // 52fac0 (to, from, number): to = from / number
    UNUSED;
    const rv *v = (rv *)b; rv *to = (rv *)a;
    if (v->kind != REAL && v->kind != BOOL) NOT;
    to->flags = v->flags; to->d = v->d / XMM0(emu); to->kind = REAL; DONE(a);
}
OPFN(op_add_int) {      // 540280: a += int
    UNUSED;
    rv *v = (rv *)a;
    switch (v->kind) {
    case BOOL: v->kind = REAL; // fall through
    case REAL: v->d += (double)(i32)b; DONE(a);
    case I32: v->i += (i32)b; DONE(a);
    case I64: v->l += (i32)b; DONE(a);
    }
    NOT;
}

// ---- writing to arrays: {object *; rv *items; owner; i32 refs, flags, x, n, room} --------------
static inline int can_hold_in(u64 owner, const rv *v) {
    u32 k = K(v);
    if (k == ARR) return !v->p || no_note(owner, AT(u64, v->p));
    if (k == OBJ) return !v->p || no_note(owner, v->p);
    return 1;
}
OPFN(op_set) {          // 20c9850 (to, from, ...)
    UNUSED;
    rv *v = (rv *)a;
    if (!plain(a) || (a != b && !assign(v, (rv *)b))) NOT;
    DONE(0);
}
static int set_item(u64 r, const rv *from, i32 i) {     // 20c9dd0
    rv it = *from;
    i32 n = AT(i32, r + 0x24), room = AT(i32, r + 0x28), fl = AT(i32, r + 0x1c);
    if (i < 0 || (fl & 1) || !can_hold_in(AT(u64, r), &it)) return 0;
    if (i < room) {
        rv *x = (rv *)(AT(u64, r + 8) + (u64)i * 16);
        if (!plain((u64)x) || (COUNTED(x->kind) && !can_free(x))) return 0;
    } else {
        if (!grow(r, i)) return 0;
    }
    rv *x = (rv *)(AT(u64, r + 8) + (u64)i * 16);
    if (i >= n) AT(i32, r + 0x24) = i + 1;
    if ((rv *)from == x) return 1;
    u32 ok = x->kind;
    if (COUNTED(ok)) do_free(x);
    if (COUNTED(it.kind)) do_hold(&it);
    else if (K(&it) == UNDEF) {
        if ((ok & 0xffffff) == ARR) { if (x->p) note_gen(AT(u64, x->p)); }
        else if (0x844u >> (ok & 31) & 1) note_gen(x->p);
    }
    *x = it;
    return 1;
}
OPFN(op_set_item) { UNUSED; if (!set_item(AT(u64, a), (rv *)b, (i32)d)) NOT; DONE(0); }
OPFN(op_set_var) {      // 20c9f00 (variable, from, ?, i): the variable, or an item of the array in it
    UNUSED;
    rv *v = (rv *)a; i32 i = (i32)d;
    if (i == (i32)0x80000000) { if (!plain(a) || a == b || !assign(v, (rv *)b)) NOT; DONE(0); }
    u64 r = v->p;
    if (!plain(a) || K(v) != ARR || !r) NOT;
    if (COPYARR && AT(u64, r + 0x10) != ARROWNER && AT(i32, r + 0x18) != 1) NOT;
    if (!set_item(r, (rv *)b, i)) NOT;
    if (!AT(u64, r + 0x10)) AT(u64, r + 0x10) = ARROWNER;
    DONE(0);
}
// 20c9400: a new array's two blocks, known to the collector. 0: not done, nothing changed
static u64 new_array(void) {
    enum { ALL = 0x32d8490 };   // {object **; i32 room, n, last; i32 *free, nfree; u32 *used}
    i32 room = AT(i32, ALL + 8), nfree = AT(i32, ALL + 0x20), at = -1;
    if (AT(i32, ALL + 12) >= room || self() != main_thread) return 0;
    u64 *all = (u64 *)AT(u64, ALL); i32 *fr = (i32 *)AT(u64, ALL + 0x18);
    void *o = small(0x88), *q = small(0x30);
    if (!o || !q) { if (o) small_free((u64)o); return 0; }
    rest(o, 0); rest(q, 0);
    while (nfree > 0) {
        i32 k = fr[nfree - 2];
        if (!all[k]) at = k;
        if (k < fr[nfree - 1]) fr[nfree - 2] = k + 1; else nfree -= 2;
        if (at >= 0) break;
    }
    AT(i32, ALL + 0x20) = nfree;
    if (at < 0) for (i32 k = AT(i32, ALL + 0x10), left = room; left > 0; left--, k++) { if (k >= room) k = 0; if (!all[k]) { at = k; break; } }
    all[at] = (u64)o; AT(i32, ALL + 0x10) = at; AT(i32, ALL + 12) += 1;
    ((u32 *)AT(u64, ALL + 0x28))[at >> 5] |= 1u << (at & 31);
    u64 p = (u64)o, r = (u64)q;
    AT(u64, p) = 0x27a8d90; AT(u64, p + 0x50) = AT(u64, 0x27a8ba0); AT(u64, p + 0x58) = AT(u64, 0x27a8ba8);
    AT(i32, p + 0x6c) = AT(i32, 0x32376f8); AT(i32, p + 0x70) = at; AT(i32, p + 0x74) = 5; AT(u32, p + 0x78) = 0xffffff; AT(u64, p + 0x80) = r;
    if (AT(u8, 0x323add0)) {
        i32 g = AT(i32, 0x32fec70); AT(i32, p + 0x68) = g;
        u64 G = 0x32d84ec + (u64)(i64)g * 0x68;
        if (AT(i32, G) > at) AT(i32, G) = at;
        if (AT(i32, G + 4) < at) AT(i32, G + 4) = at;
    }
    AT(u64, r) = p;
    if (COPYARR) AT(i32, r + 0x18) = 1;
    return r;
}

// ---- the busiest built-in functions, in place of the runner's call of them (20da1f0) -----------
static int crc_cpu;
// the runner's hash is the CRC-32 that the CPU has an instruction for (its table is filled in by now)
static inline int crc_ok(void) { return crc_cpu && AT(u32, 0x363a1d4) == 0x77073096 && AT(u32, 0x363a5cc) == 0x2d02ef8d; }
// a number that stands for one of the runner's things: its place in the table, or -1
static inline i64 handle(const rv *v, u32 type, i32 n) {
    if (K(v) != 15 || (u32)(v->p >> 32) != type || v->i < 0 || v->i >= n) return -1;
    return v->i;
}
// 21478d0: the entry of a ds_map: 1 found, 0 not there, -1 not done here
static inline int map_find(u64 map, const rv *key, u64 *item) {
    u32 hash = 0xffffffff, k = K(key);
    rv x = *key;
    if (k == STR) {
        if (!key->p || !AT(u64, key->p) || !crc_ok()) return -1;
        for (const u8 *s = (u8 *)AT(u64, key->p); *s; s++) __asm__(".arch_extension crc\n crc32b %w0, %w0, %w1" : "+r"(hash) : "r"(*s));
    } else {
        double d;
        if (!to_real(key, &d) || !crc_ok()) return -1;
        __asm__(".arch_extension crc\n crc32x %w0, %w0, %1" : "+r"(hash) : "r"(d));
    }
    u64 t = AT(u64, map);
    for (u64 n = AT(u64, AT(u64, t) + (u64)(AT(u32, t + 8) & hash) * 16); n; n = AT(u64, n + 8)) {
        if (AT(u32, n + 0x10) != hash) continue;
        int r = compare((rv *)AT(u64, n + 0x18), &x, AT(double, 0x323b670), 1);
        if (r == -9) return -1;
        if (!r) { *item = AT(u64, n + 0x18); return 1; }
    }
    return 0;
}
static inline void real(rv *to, double d) { to->d = d; to->flags = 0; to->kind = REAL; }
OPFN(op_call) {         // (self, other, result, how many, function, arguments)
    UNUSED;
    rv *to = (rv *)c;
    const rv **arg = (const rv **)f;
    double x;
    u64 item;
#ifdef COUNT
    n_call[20]++; n_fn[e & 8191]++;
#endif
    switch (AT(u64, AT(u64, 0x3304ec8) + (u64)(i64)(i32)e * 24 + 8)) {
    case 0x21b1e60:     // round, to even
        if (!to_real(arg[0], &x) || !(x > -9e18 && x < 9e18) || !can_free(to)) NOT;
        do_free(to); real(to, (double)(i64)__builtin_rint(x)); DONE(to);
    case 0x21b1ed0:     // floor
        if (!to_real(arg[0], &x) || !can_free(to)) NOT;
        do_free(to); real(to, __builtin_floor(x)); DONE(to);
    case 0x21b1ef0:     // ceil
        if (!to_real(arg[0], &x) || !can_free(to)) NOT;
        do_free(to); real(to, __builtin_ceil(x)); DONE(to);
    case 0x2195c90: {   // ds_map_find_value
        i64 h = handle(arg[0], 0x2000002, AT(i32, 0x330af88));
        u64 map, lock = AT(u64, 0x330af28);
        if (h < 0 || !(map = AT(u64, AT(u64, 0x330af80) + (u64)h * 8)) || !lock || AT(i32, lock + 8) || !can_free(to)) NOT;
        int r = map_find(map, arg[1], &item);
        if (r < 0) NOT;
        rv v = {.p = 0, .flags = 0, .kind = UNDEF};
        if (r) {
            v = *(rv *)(item + 0x10); v.kind &= 0xffffff;
            if (!can_hold(&v)) NOT;
        }
        do_free(to);
        if (r) do_hold(&v);
        *to = v;
        DONE(to);
    }
    case 0x2046dd0: {   // @@NewGMLArray@@
        i32 n = (i32)d;
        if (n < 0 || n * 16 > MAXSMALL || !can_free(to)) NOT;
        if (AT(u8, 0x323add0) && AT(i32, 0x3304d64) == 1) NOT;
        i32 g = AT(u8, 0x323add0) ? AT(i32, 0x32fec70) : 0;
        for (i32 i = 0; i < n; i++) {   // the collector has nothing to note
            u32 k = K(arg[i]); u64 p = arg[i]->p;
            if ((k == ARR || k == OBJ) && p && g > AT(i32, (k == ARR ? AT(u64, p) : p) + 0x68)) NOT;
        }
        rv *it = NULL;
        if (n) { if (!(it = small((u64)n * 16))) NOT; rest(it, (u64)n * 16); }
        u64 r = new_array();
        if (!r) { if (it) small_free((u64)it); NOT; }
        for (i32 i = 0; i < n; i++) {
            rv v = *arg[i]; u32 k = K(&v);
            if (k == STR && v.p) AT(i32, v.p + 8) += 1;
            else if (k == ARR && v.p && COPYARR) AT(i32, v.p + 0x18) += 1;  // no owner in here
            it[i] = v;
        }
        AT(i32, r + 0x18) += 1; AT(u64, r + 8) = (u64)it; AT(i32, r + 0x24) = AT(i32, r + 0x28) = n;
        do_free(to); to->p = r; to->flags = 0; to->kind = ARR;
        DONE(to);
    }
    case 0x2193450: {   // ds_list_size
        i64 h = handle(arg[0], 0x2000001, AT(i32, 0x330af70));
        u64 l;
        if (h < 0 || !(l = AT(u64, AT(u64, 0x330af68) + (u64)h * 8)) || !can_free(to)) NOT;
        do_free(to); real(to, AT(i32, l + 8)); DONE(to);
    }
    case 0x2197520: {   // ds_priority_empty
        i64 h = handle(arg[0], 0x2000020, AT(i32, 0x330afa0));
        u64 l;
        if (h < 0 || !(l = AT(u64, AT(u64, 0x330af98) + (u64)h * 8)) || !can_free(to)) NOT;
        do_free(to); real(to, AT(i32, l + 8) == 0); DONE(to);
    }
    case 0x21aa300: {   // is_undefined
        int r = arg[0]->kind == UNDEF;
        if (!can_free(to)) NOT;
        do_free(to); real(to, r); to->kind = BOOL; DONE(to);
    }
    case 0x2177b00: {   // instance_exists, of an instance or of an object that has one
        const rv *v = arg[0];
        u64 o; int r;
        if (K(v) != 15 || !can_free(to)) NOT;
        if (v->i >= 100000 && (v->p >> 32 == 0x4000001 || v->p >> 32 == 0x1000000)) {
            o = AT(u64, AT(u64, 0x32d8380) + (u64)(u32)(AT(i32, 0x32d8388) & v->i) * 16);
            while (o && AT(i32, o + 0x10) != v->i) o = AT(u64, o + 8);
            if (o) o = AT(u64, o + 0x18);
            r = o && !(AT(u32, o + 0xb0) & 0x100003);
        } else if (v->i >= 0 && v->i < 100000 && v->p >> 32 == 0x1000000) {
            u64 t = AT(u64, 0x32eb740);
            o = AT(u64, AT(u64, t) + (u64)(u32)(AT(i32, t + 8) & v->i) * 16);
            while (o && AT(i32, o + 0x10) != v->i) o = AT(u64, o + 8);
            if (!o || !(o = AT(u64, o + 0x18)) || !(o = AT(u64, o + 0x68)) || !(o = AT(u64, o + 0x10)) || (AT(u32, o + 0xb0) & 0x100003)) NOT;
            r = 1;
        } else NOT;
        do_free(to); real(to, r); DONE(to);
    }
    case 0x2195660: {   // ds_map_exists
        i64 h = handle(arg[0], 0x2000002, AT(i32, 0x330af88));
        u64 map, lock = AT(u64, 0x330af28);
        if (h < 0 || !(map = AT(u64, AT(u64, 0x330af80) + (u64)h * 8)) || !lock || AT(i32, lock + 8) || !can_free(to)) NOT;
        int r = map_find(map, arg[1], &item);
        if (r < 0) NOT;
        do_free(to); real(to, r); DONE(to);
    }
    }
    NOT;
}

#include "scripts.c"
#include "audio.c"

// Called from translated code: x0 is box64's emulator, the arguments are in the x86 registers' places.
// Back: the result in x10 (rax), done or not in x1.
#define STUB(n, name, addr, len, rip, bytes) void stub_##n(void); __asm__( \
    ".type stub_" #n ", %function\nstub_" #n ":\n stp x0, x30, [sp, #-16]!\n mov x6, x0\n mov x0, x17\n mov x1, x16\n" \
    " mov x2, x12\n mov x3, x11\n mov x4, x18\n mov x5, x19\n bl " #name "\n mov x10, x0\n ldp x0, x30, [sp], #16\n ret\n");
OPS(STUB)
__attribute__((visibility("default"))) void *box64_native_ops[] = {
#define OP(n, name, addr, len, rip, bytes) [n] = (void *)stub_##n,
    OPS(OP)
#undef OP
};
// op_rv_hold: the compiler left a copy of this function in each of the game's 3800 scripts' files
__attribute__((visibility("default"))) struct { const char *code; u64 len, addr; } box64_native_same = {
    "\x53\x48\x89\xf3\xb8\xff\xff\xff\x00\x23\x43\x0c\x83\xf8\x01\x74\x35\x83\xf8\x06\x74\x40\x83\xf8\x02", 25, 0x460020 };

// slots 2 and 3 of the table of every class of objects: the variable to read, and to write
__attribute__((visibility("default"))) struct { u32 slot, addr; } box64_native_virtual[] = {{0x10, 0x2065a80}, {0x18, 0x2065d60}, {0, 0}};

#ifdef COUNT
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
static void *report(void *x) {
    for (;; sleep(10)) {
        for (int i = 0; i < 1000; i++) if (n_not[i] > 500) fprintf(stderr, "count not line %d %u\n", i, n_not[i]);
        for (int k = 0; k < 25; k++) {
            int b = 0; for (int i = 0; i < 8192; i++) if (n_fn[i] > n_fn[b]) b = i;
            if (n_fn[b] < 500) break;
            fprintf(stderr, "count fn %d %u\n", b, n_fn[b]); n_fn[b] = 0;
        }
        fprintf(stderr, "count end\n"); memset(n_not, 0, sizeof n_not); memset(n_fn, 0, sizeof n_fn);
    }
    return x;
}
#endif

__attribute__((constructor)) static void init(void) {
#ifdef COUNT
    pthread_t t; pthread_create(&t, NULL, report, NULL);
#endif
    crc_cpu = getauxval(AT_HWCAP) & HWCAP_CRC32 ? 1 : 0;
    u32 k = 0;
    for (u32 s = 16; s <= MAXSMALL; k++) {
        class_size[k] = s;
        s += s < 128 ? 16 : s < 256 ? 32 : s < 512 ? 64 : s < 1024 ? 128 : 256;
    }
    for (u32 i = 0, c = 0; i <= MAXSMALL / 16; i++) { while (class_size[c] < i * 16) c++; class_of[i] = (u8)c; }
    region = mmap(NULL, REGION + (1 << SPAN), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    region = (char *)(((u64)region + (1 << SPAN) - 1) & ~(u64)((1 << SPAN) - 1));
    main_thread = self();
}
