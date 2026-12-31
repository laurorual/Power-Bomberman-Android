// SPDX-License-Identifier: MIT
// Small libc calls that stay in translated code: mutexes, condition variables,
// read-write locks, strncmp, isnan and the like. The runner takes a recursive mutex
// several times per string or allocation; under box64 each one is a call out to the native libc,
// a third of the time of string-heavy GML. All users of a mutex in the process must be on this
// file, so it covers everything the game and its libraries import on mutexes and conditions.
#include "pbshim.h"
#include <errno.h>
#include <limits.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stddef.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

// same size and same place of the type as glibc's, so its static initialisers work
typedef struct { int word, count; long pad; int kind, pad2; long owner; } mtx;   // word: 0 free, 1 taken, 2 with waiters
typedef struct { int seq, clock, waiters; } cnd;
_Static_assert(sizeof(mtx) <= sizeof(pthread_mutex_t) && sizeof(cnd) <= sizeof(pthread_cond_t), "size");
_Static_assert(offsetof(pthread_mutex_t, __data.__kind) == offsetof(mtx, kind), "kind");

static inline long self(void) { long p; __asm__("mov %%fs:0x10, %0" : "=r"(p)); return p; }

static int futex(int *a, int op, int v, const struct timespec *t, int bits) {
    int e = errno, r = (int)syscall(SYS_futex, a, op | FUTEX_PRIVATE_FLAG, v, t, NULL, bits);
    if (r < 0) { r = errno; errno = e; return r; }
    return 0;
}
// until an absolute time (NULL: for ever)
static int fwait(int *a, int v, const struct timespec *t, int clock) {
    return futex(a, FUTEX_WAIT_BITSET | (clock == CLOCK_REALTIME ? FUTEX_CLOCK_REALTIME : 0), v, t, FUTEX_BITSET_MATCH_ANY);
}

static int slow(mtx *m, const struct timespec *t) {
    while (__atomic_exchange_n(&m->word, 2, __ATOMIC_ACQUIRE))
        if (fwait(&m->word, 2, t, CLOCK_REALTIME) == ETIMEDOUT) return ETIMEDOUT;
    return 0;
}
static inline int take(mtx *m, const struct timespec *t, int try) {
    long me = 0;
    if (m->kind) {   // recursive or error checking
        me = self();
        if (__atomic_load_n(&m->owner, __ATOMIC_RELAXED) == me) {
            if (m->kind != PTHREAD_MUTEX_RECURSIVE) return try ? EBUSY : EDEADLK;
            m->count++;
            return 0;
        }
    }
    int z = 0;
    if (!__atomic_compare_exchange_n(&m->word, &z, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
        if (try) return EBUSY;
        int r = slow(m, t);
        if (r) return r;
    }
    if (me) __atomic_store_n(&m->owner, me, __ATOMIC_RELAXED);
    return 0;
}
static inline int drop(mtx *m) {
    if (m->kind) {
        if (m->owner != self()) return EPERM;
        if (m->count) { m->count--; return 0; }
        __atomic_store_n(&m->owner, 0, __ATOMIC_RELAXED);
    }
    if (__atomic_exchange_n(&m->word, 0, __ATOMIC_RELEASE) == 2) futex(&m->word, FUTEX_WAKE, 1, NULL, 0);
    return 0;
}

EXPORT int pthread_mutexattr_init(pthread_mutexattr_t *a) { *(int *)a = 0; return 0; }
EXPORT int pthread_mutexattr_destroy(pthread_mutexattr_t *a) { (void)a; return 0; }
EXPORT int pthread_mutexattr_settype(pthread_mutexattr_t *a, int k) { if (k < 0 || k > 3) return EINVAL; *(int *)a = k; return 0; }
EXPORT int pthread_mutexattr_gettype(const pthread_mutexattr_t *a, int *k) { *k = *(const int *)a; return 0; }
// PulseAudio aborts if this fails; priority inheritance is only a scheduling aid, so it is accepted and not done
EXPORT int pthread_mutexattr_setprotocol(pthread_mutexattr_t *a, int p) { (void)a; (void)p; return 0; }
EXPORT int pthread_mutexattr_setpshared(pthread_mutexattr_t *a, int p) { (void)a; return p ? ENOTSUP : 0; }
EXPORT int pthread_mutexattr_setrobust(pthread_mutexattr_t *a, int p) { (void)a; return p ? ENOTSUP : 0; }

EXPORT int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) {
    int k = a ? *(const int *)a : 0;
    *(mtx *)m = (mtx){.kind = k == PTHREAD_MUTEX_ADAPTIVE_NP ? 0 : k};
    return 0;
}
EXPORT int pthread_mutex_destroy(pthread_mutex_t *m) { return ((mtx *)m)->word ? EBUSY : 0; }
EXPORT int pthread_mutex_lock(pthread_mutex_t *m) { return take((mtx *)m, NULL, 0); }
EXPORT int pthread_mutex_trylock(pthread_mutex_t *m) { return take((mtx *)m, NULL, 1); }
EXPORT int pthread_mutex_timedlock(pthread_mutex_t *m, const struct timespec *t) { return take((mtx *)m, t, 0); }
EXPORT int pthread_mutex_unlock(pthread_mutex_t *m) { return drop((mtx *)m); }

EXPORT int pthread_condattr_init(pthread_condattr_t *a) { *(int *)a = CLOCK_REALTIME; return 0; }
EXPORT int pthread_condattr_destroy(pthread_condattr_t *a) { (void)a; return 0; }
EXPORT int pthread_condattr_setclock(pthread_condattr_t *a, clockid_t c) { *(int *)a = c; return 0; }
EXPORT int pthread_condattr_getclock(const pthread_condattr_t *a, clockid_t *c) { *c = *(const int *)a; return 0; }
EXPORT int pthread_condattr_setpshared(pthread_condattr_t *a, int p) { (void)a; return p ? ENOTSUP : 0; }

EXPORT int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) {
    *(cnd *)c = (cnd){.clock = a ? *(const int *)a : CLOCK_REALTIME};
    return 0;
}
EXPORT int pthread_cond_destroy(pthread_cond_t *c) { (void)c; return 0; }
static int cwait(cnd *c, mtx *m, const struct timespec *t, int clock) {
    __atomic_add_fetch(&c->waiters, 1, __ATOMIC_SEQ_CST);
    int s = __atomic_load_n(&c->seq, __ATOMIC_SEQ_CST), n = m->count, r;
    m->count = 0;   // the runner waits with its recursive mutex; let go of all of it
    if ((r = drop(m))) { m->count = n; __atomic_sub_fetch(&c->waiters, 1, __ATOMIC_SEQ_CST); return r; }
    r = fwait(&c->seq, s, t, clock);
    __atomic_sub_fetch(&c->waiters, 1, __ATOMIC_SEQ_CST);
    take(m, NULL, 0);
    m->count = n;
    return r == ETIMEDOUT || r == EINVAL ? r : 0;
}
EXPORT int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) { return cwait((cnd *)c, (mtx *)m, NULL, CLOCK_MONOTONIC); }
EXPORT int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *t) {
    return cwait((cnd *)c, (mtx *)m, t, ((cnd *)c)->clock);
}
EXPORT int pthread_cond_clockwait(pthread_cond_t *c, pthread_mutex_t *m, clockid_t k, const struct timespec *t) {
    return cwait((cnd *)c, (mtx *)m, t, k);
}
static int wake(cnd *c, int n) {
    if (__atomic_load_n(&c->waiters, __ATOMIC_SEQ_CST)) {
        __atomic_add_fetch(&c->seq, 1, __ATOMIC_SEQ_CST);
        futex(&c->seq, FUTEX_WAKE, n, NULL, 0);
    }
    return 0;
}
EXPORT int pthread_cond_signal(pthread_cond_t *c) { return wake((cnd *)c, 1); }
EXPORT int pthread_cond_broadcast(pthread_cond_t *c) { return wake((cnd *)c, INT_MAX); }

// string_count and string_pos call it once per character, with a short needle
EXPORT int strncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) {
        unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
    return 0;
}

// ---- read-write locks: state is the number of readers, or -1 for a writer ----------------------
typedef struct { int state, waiters, seq; } rwl;
_Static_assert(sizeof(rwl) <= sizeof(pthread_rwlock_t), "size");
static inline int rw_try(rwl *l, int write) {
    int s = __atomic_load_n(&l->state, __ATOMIC_RELAXED);
    while (write ? s == 0 : s >= 0)
        if (__atomic_compare_exchange_n(&l->state, &s, write ? -1 : s + 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) return 1;
    return 0;
}
static int rw_take(rwl *l, int write) {
    if (rw_try(l, write)) return 0;
    __atomic_add_fetch(&l->waiters, 1, __ATOMIC_SEQ_CST);
    for (;;) {
        int q = __atomic_load_n(&l->seq, __ATOMIC_SEQ_CST);
        if (rw_try(l, write)) break;
        fwait(&l->seq, q, NULL, CLOCK_MONOTONIC);
    }
    __atomic_sub_fetch(&l->waiters, 1, __ATOMIC_SEQ_CST);
    return 0;
}
EXPORT int pthread_rwlock_init(pthread_rwlock_t *l, const pthread_rwlockattr_t *a) { (void)a; *(rwl *)l = (rwl){0}; return 0; }
EXPORT int pthread_rwlock_destroy(pthread_rwlock_t *l) { (void)l; return 0; }
EXPORT int pthread_rwlock_rdlock(pthread_rwlock_t *l) { return rw_take((rwl *)l, 0); }
EXPORT int pthread_rwlock_wrlock(pthread_rwlock_t *l) { return rw_take((rwl *)l, 1); }
EXPORT int pthread_rwlock_tryrdlock(pthread_rwlock_t *l) { return rw_try((rwl *)l, 0) ? 0 : EBUSY; }
EXPORT int pthread_rwlock_trywrlock(pthread_rwlock_t *l) { return rw_try((rwl *)l, 1) ? 0 : EBUSY; }
EXPORT int pthread_rwlock_unlock(pthread_rwlock_t *l0) {
    rwl *l = (rwl *)l0;
    if (__atomic_load_n(&l->state, __ATOMIC_RELAXED) < 0) __atomic_store_n(&l->state, 0, __ATOMIC_SEQ_CST);
    else if (__atomic_sub_fetch(&l->state, 1, __ATOMIC_SEQ_CST)) return 0;
    if (__atomic_load_n(&l->waiters, __ATOMIC_SEQ_CST)) {
        __atomic_add_fetch(&l->seq, 1, __ATOMIC_SEQ_CST);
        futex(&l->seq, FUTEX_WAKE, INT_MAX, NULL, 0);
    }
    return 0;
}

// ---- number tests, thousands per frame ---------------------------------------------------------
#undef isnan
#undef isinf
EXPORT int isnan(double v) { return v != v; }
EXPORT int isinf(double v) {
    union { double d; uint64_t u; } x = {v};
    return x.u << 1 != 0xffe0000000000000u ? 0 : x.u >> 63 ? -1 : 1;
}
EXPORT long lrint(double v) { long r; __asm__("cvtsd2si %1, %0" : "=r"(r) : "x"(v)); return r; }
