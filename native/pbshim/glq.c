// SPDX-License-Identifier: MIT
// OpenGL on a second core. The game's main thread only writes its GL calls into a ring; a thread of
// ours owns the context and runs them (gl.c, then the driver), the swap included. Calls that return
// something wait for their turn. PBSHIM_THREAD=0: everything on the main thread, as before.
// PBSHIM_GLCOUNT=1: calls per frame, every 600 frames.
#include "pbshim.h"
#include <GLES3/gl3.h>
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#define RING (8u << 20)
#define GLQ_BIG (1u << 20)      // more data than this is not copied: the call waits
#define BATCH (12u << 10)       // the thread hears about new work in lots of this size

struct cmd { void (*run)(struct cmd *); uint32_t len, wake; };
static char *ring;
static uint64_t wpos, told;             // main thread: written, and made known
static uint64_t head, tail;             // shared: known, and done
static int head_seq, tail_seq, idle, waiting;    // futexes: new work, work done; who sleeps on them
static int swaps_in, swaps_out;
static int glq_on;

static void fut(int *a, int op, int v) {
    int e = errno;
    syscall(SYS_futex, a, op | FUTEX_PRIVATE_FLAG, v, NULL, NULL, 0);
    errno = e;
}
#define GET(x) __atomic_load_n(&(x), __ATOMIC_SEQ_CST)
// a locked instruction: box64 turns plain x86 stores into plain ARM ones, which other cores may see out of order
#define SET(x, v) ((void)__atomic_exchange_n(&(x), (v), __ATOMIC_SEQ_CST))
#define ADD(x, v) __atomic_add_fetch(&(x), (v), __ATOMIC_SEQ_CST)

static void tell(void) {
    if (told == wpos) return;
    SET(head, told = wpos);
    ADD(head_seq, 1);
    if (ADD(idle, 0)) fut(&head_seq, FUTEX_WAKE, 1);
}

// main thread: until the GL thread has done everything up to pos
static void wait_tail(uint64_t pos) {
    tell();
    for (int i = 0; i < 200; i++) if (ADD(tail, 0) >= pos) return;
    for (;;) {
        int s = ADD(tail_seq, 0);
        SET(waiting, 1);
        if (ADD(tail, 0) >= pos) break;
        fut(&tail_seq, FUTEX_WAIT, s);
    }
    SET(waiting, 0);
}

static void x_skip(struct cmd *h) { (void)h; }
static void *glq_push(void (*run)(struct cmd *), size_t len) {
    len = (len + 15) & ~(size_t)15;
    size_t at = wpos & (RING - 1), left = RING - at;
    if (left < len + sizeof(struct cmd)) {      // not in one piece before the end: start over at 0
        if (wpos + left - GET(tail) > RING) wait_tail(wpos + left - RING);
        struct cmd *s = (void *)(ring + at);
        s->run = x_skip; s->len = (uint32_t)left; s->wake = 0;
        wpos += left;
        at = 0;
    }
    if (wpos + len - GET(tail) > RING) wait_tail(wpos + len - RING);
    if (wpos - told > BATCH) tell();
    struct cmd *c = (void *)(ring + at);
    c->run = run; c->len = (uint32_t)len; c->wake = 0;
    wpos += len;
    return c;
}
static void glq_sync(void) {
    // the last command: its thread reports as soon as it is done
    wait_tail(wpos);
}

static void *gl_thread(void *x) {
    (void)x;
    uint64_t pos = 0, end = 0, shown = 0;
    for (;;) {
        if (pos == end) {
            SET(tail, shown = pos);
            ADD(tail_seq, 1);
            if (ADD(waiting, 0)) fut(&tail_seq, FUTEX_WAKE, 1);
            for (int i = 0; i < 100 && (end = ADD(head, 0)) == pos; i++) ;
            while (end == pos) {
                int s = ADD(head_seq, 0);
                SET(idle, 1);
                if ((end = ADD(head, 0)) == pos) { fut(&head_seq, FUTEX_WAIT, s); end = ADD(head, 0); }
                SET(idle, 0);
            }
        }
        struct cmd *c = (void *)(ring + (pos & (RING - 1)));
        uint32_t len = c->len;
        c->run(c);
        pos += len;
        if (pos - shown > (256u << 10)) SET(tail, shown = pos);
    }
    return NULL;
}

// ---- the calls -------------------------------------------------------------------------------
static int glq_count = -1;
static struct count { const char *n; long c; } counts[128];
static int ncounts;
#define COUNT(name) do { static int k_ = -1; if (glq_count) { if (k_ < 0) { k_ = ncounts++; counts[k_].n = name; } counts[k_].c++; } } while (0)

static GLuint array_buffer;
static void glq_bind_buffer(GLenum t, GLuint b) { if (t == GL_ARRAY_BUFFER) array_buffer = b; }
static void *glq_sym(const char *n) {
    void *p = dlsym(RTLD_NEXT, n);
    if (!p) { LOG("GLES lacks %s", n); abort(); }
    return p;
}

#include "glq_names.h"
// the exported functions carry the real names; what they run is N_name (GLES) or i_name (gl.c)
#include "glq_undef.h"
#include "glq_gen.h"

// ---- vertices: the game draws from its own memory, which it reuses at once. A draw takes a copy of
// its vertices along, and the whole attribute state, so that the thread sets only what changed.
#define NATTR 16
struct attr { const void *p; GLuint buf; GLint size; GLenum type; GLsizei stride; GLboolean norm; };
static struct attr attr[NATTR];
static unsigned attr_on;

EXPORT void glVertexAttribPointer(GLuint i, GLint size, GLenum type, GLboolean norm, GLsizei stride, const void *p) {
    COUNT("glVertexAttribPointer");
    if (!glq_on) { N_glVertexAttribPointer(i, size, type, norm, stride, p); return; }
    if (i < NATTR) attr[i] = (struct attr){p, array_buffer, size, type, stride, norm};
}
EXPORT void glEnableVertexAttribArray(GLuint i) {
    if (!glq_on) { N_glEnableVertexAttribArray(i); return; }
    if (i < NATTR) attr_on |= 1u << i;
}
EXPORT void glDisableVertexAttribArray(GLuint i) {
    if (!glq_on) { N_glDisableVertexAttribArray(i); return; }
    if (i < NATTR) attr_on &= ~(1u << i);
}

struct c_draw { struct cmd h; GLenum mode; GLint first; GLsizei n; unsigned on; GLuint bound; int na; struct { GLuint i; struct attr a; } a[]; };
static void x_draw(struct cmd *h) {
    struct c_draw *q = (void *)h;
    static unsigned on;
    GLuint buf = ~0u;
    for (unsigned d = on ^ q->on; d; d &= d - 1) {
        GLuint i = (GLuint)__builtin_ctz(d);
        if (q->on >> i & 1) N_glEnableVertexAttribArray(i); else N_glDisableVertexAttribArray(i);
    }
    on = q->on;
    for (int k = 0; k < q->na; k++) {
        const struct attr *a = &q->a[k].a;
        if (a->buf != buf) N_glBindBuffer(GL_ARRAY_BUFFER, buf = a->buf);
        N_glVertexAttribPointer(q->a[k].i, a->size, a->type, a->norm, a->stride, a->p);
    }
    i_glDrawArrays(q->mode, q->first, q->n);
    if (q->na && buf != q->bound) N_glBindBuffer(GL_ARRAY_BUFFER, q->bound);
}

static size_t attr_bytes(const struct attr *a) {
    return (size_t)a->size * (a->type == GL_FLOAT || a->type == GL_UNSIGNED_INT || a->type == GL_INT ? 4 : a->type == GL_SHORT || a->type == GL_UNSIGNED_SHORT || a->type == GL_HALF_FLOAT ? 2 : 1);
}

EXPORT void glDrawArrays(GLenum mode, GLint first, GLsizei n) {
    COUNT("glDrawArrays");
    if (!first_draw) first_draw = now_us();
    if (!glq_on) { i_glDrawArrays(mode, first, n); return; }
    if (n <= 0) return;
    const char *lo = NULL, *hi = NULL;
    GLsizei stride = 0;
    int na = 0, plain = 1;
    for (unsigned m = attr_on; m; m &= m - 1) {
        const struct attr *a = &attr[__builtin_ctz(m)];
        na++;
        if (a->buf) continue;
        const char *p = a->p, *e = p + attr_bytes(a);
        if (!lo) { lo = p; hi = e; stride = a->stride; }
        else { if (p < lo) lo = p; if (e > hi) hi = e; if (a->stride != stride) plain = 0; }
    }
    // the usual case: one array of structs. Anything else is drawn while the game waits.
    if (lo && (stride <= 0 || hi - lo > stride)) plain = 0;
    size_t head_len = sizeof(struct c_draw) + (size_t)na * sizeof(((struct c_draw *)0)->a[0]);
    head_len = (head_len + 15) & ~(size_t)15;
    size_t len = lo && plain ? (size_t)stride * (size_t)(n - 1) + (size_t)(hi - lo) : 0;
    if (len > GLQ_BIG) { plain = 0; len = 0; }
    struct c_draw *q = glq_push(x_draw, head_len + len);
    q->mode = mode; q->n = n; q->on = attr_on; q->bound = array_buffer; q->na = na;
    q->first = len ? 0 : first;
    const char *src = lo + (ptrdiff_t)first * stride;
    char *data = (char *)q + head_len;
    int k = 0;
    for (unsigned m = attr_on; m; m &= m - 1, k++) {
        GLuint i = (GLuint)__builtin_ctz(m);
        q->a[k].i = i;
        q->a[k].a = attr[i];
        if (len && !attr[i].buf) q->a[k].a.p = data + ((const char *)attr[i].p - lo);
        else if (len) q->a[k].a.p = (const char *)attr[i].p + (ptrdiff_t)first * attr[i].stride;
    }
    if (len) memcpy(data, src, len);
    else if (lo) glq_sync();
}

// ---- context and swap ------------------------------------------------------------------------
struct c_int { struct cmd h; int v, *ret; };
static void x_current(struct cmd *h) { *((struct c_int *)h)->ret = video_bind(1); }
static void x_interval(struct cmd *h) { video_interval(((struct c_int *)h)->v); }
static void x_swap(struct cmd *h) {
    (void)h;
    static int finish = -1;   // tests: the GPU's time counts too, the swap is only the wait for the screen
    if (finish < 0) { const char *e = getenv("PBSHIM_FINISH"); finish = e && *e == '1'; }
    if (finish) N_glFinish();
    video_swap();
    gl_dump_frame();
    ADD(swaps_out, 1);
    ADD(tail_seq, 1);
    if (ADD(waiting, 0)) fut(&tail_seq, FUTEX_WAKE, 1);
}

__attribute__((constructor)) static void glq_init(void) {
    const char *e = getenv("PBSHIM_GLCOUNT");
    glq_count = e && *e == '1';
    glq_load();
}

int glq_make_current(void) {
    static int done, ok;
    if (done) return ok;
    done = 1;
    const char *e = getenv("PBSHIM_THREAD");
    if (e && *e == '0') return ok = video_bind(1);
    if (video_open()) return 0;
    video_bind(0);
    ring = aligned_alloc(64, RING);
    pthread_t t;
    if (!ring || pthread_create(&t, NULL, gl_thread, NULL)) { LOG("no GL thread"); return ok = video_bind(1); }
    pthread_setname_np(t, "pb-gl");
    glq_on = 1;
    struct c_int *q = glq_push(x_current, sizeof *q);
    q->ret = &ok;
    glq_sync();
    return ok;
}

void glq_interval(int n) {
    if (!glq_on) { video_interval(n); return; }
    struct c_int *q = glq_push(x_interval, sizeof *q);
    q->v = n;
}

struct c_call { struct cmd h; void (*f)(const void *); long long data[]; };
static void x_call(struct cmd *h) { struct c_call *q = (void *)h; q->f(q->data); }
void glq_call(void (*f)(const void *), const void *data, size_t n) {
    if (!glq_on) { f(data); return; }
    struct c_call *q = glq_push(x_call, sizeof *q + n);
    q->f = f;
    memcpy(q->data, data, n);
}
void glq_swap(void) {
    static long frames;
    if (glq_count && ++frames % 600 == 0) {
        fprintf(stderr, "pbshim: GL calls per frame:");
        for (int i = 0; i < ncounts; i++) if (counts[i].c >= 60) fprintf(stderr, " %s %.1f", counts[i].n, (double)counts[i].c / 600);
        fprintf(stderr, " | %.0f KB\n", (double)wpos / 1024 / (double)frames);
        for (int i = 0; i < ncounts; i++) counts[i].c = 0;
    }
    if (!glq_on) { struct cmd c; x_swap(&c); return; }
    glq_push(x_swap, sizeof(struct cmd));
    tell();
    swaps_in++;
    // one finished frame may wait for the screen while the next one is made, not more
    while (swaps_in - ADD(swaps_out, 0) > 1) {
        int s = ADD(tail_seq, 0);
        SET(waiting, 1);
        if (swaps_in - ADD(swaps_out, 0) > 1) fut(&tail_seq, FUTEX_WAIT, s);
        SET(waiting, 0);
    }
}
