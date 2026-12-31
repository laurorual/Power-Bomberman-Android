// SPDX-License-Identifier: MIT
// The runner's desktop GL 2.1 on GLES 3: shader text, the calls GLES names differently and
// texture formats. Everything not defined here resolves to libGLESv2 itself.
#include "pbshim.h"
#include "indexed.h"
#include <GLES3/gl3.h>
#include "glq_names.h"   // the names below: i_* here is what glq.c runs on the GL thread
#include <stdlib.h>
#include <string.h>

#define REAL(r, n, a) static r (*real_##n) a; if (!real_##n) *(void **)&real_##n = next_sym(#n)
#include <dlfcn.h>
static void *next_sym(const char *n) {
    void *p = dlsym(RTLD_NEXT, n);
    if (!p) { LOG("GLES lacks %s", n); abort(); }
    return p;
}

// ---- shaders: "#version 120" -> "#version 300 es" --------------------------------------------
static char *replace(char *s, const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b), n = 0;
    for (char *p = s; (p = strstr(p, a)); p += la) n++;
    if (!n) return s;
    char *o = malloc(strlen(s) + n * (lb > la ? lb - la : 0) + 1), *w = o, *r = s;
    for (char *p; (p = strstr(r, a)); r = p + la) {
        memcpy(w, r, (size_t)(p - r)); w += p - r;
        memcpy(w, b, lb); w += lb;
    }
    strcpy(w, r);
    free(s);
    return o;
}

char *shader_translate(const char *src, int vertex) {
    size_t n = strlen(src);
    char *body = malloc(2 * n + 64), *w = body;
    int depth = 0;
    // lines out: the version, extensions, and desktop's empty "#define lowp" (keywords in ES)
    for (const char *l = src; *l;) {
        const char *e = strchr(l, '\n');
        size_t len = e ? (size_t)(e - l) + 1 : strlen(l);
        const char *t = l + strspn(l, " \t");
        char word[32] = "";
        int drop = !strncmp(t, "#version", 8) || !strncmp(t, "#extension", 10) || !strncmp(t, "precision ", 10);
        if (sscanf(t, "#define %31s", word) == 1)
            drop |= !strcmp(word, "lowp") || !strcmp(word, "mediump") || !strcmp(word, "highp") || !strcmp(word, "precision");
        // a global set from a uniform (the CRT shader's "vec2 aspect = ...;") is an error in ES: a macro
        char *q;
        if (!drop && !depth && sscanf(t, "%*[a-z0-9] %31[A-Za-z0-9_] =", word) == 1 && strncmp(t, "const", 5) &&
            (q = memchr(t, '=', len)) && memchr(q, ';', len - (size_t)(q - l))) {
            char *semi = memchr(q, ';', len - (size_t)(q - l));
            w += sprintf(w, "#define %s (%.*s)\n", word, (int)(semi - q - 1), q + 1);
            drop = 1;
        }
        for (const char *c = l; c < l + len; c++) depth += (*c == '{') - (*c == '}');
        if (!drop) { memcpy(w, l, len); w += len; }
        l += len;
    }
    *w = 0;
    body = replace(body, "gl_FragColor", "pb_FragColor");
    body = replace(body, "gl_FragData", "pb_FragData");
    if (!vertex) { char *x = indexed_shader(body); free(body); body = x; }
    const char *head = vertex
        ? "#version 300 es\nprecision highp float;\nprecision highp int;\n#define attribute in\n#define varying out\n#define texture2D texture\n"
        : strstr(body, "pb_FragData")
        ? "#version 300 es\nprecision highp float;\nprecision highp int;\n#define varying in\n#define texture2D texture\nout vec4 pb_FragData[4];\n"
        : "#version 300 es\nprecision highp float;\nprecision highp int;\n#define varying in\n#define texture2D texture\nout vec4 pb_FragColor;\n";
    char *o = malloc(strlen(head) + strlen(body) + 1);
    strcpy(o, head);
    strcat(o, body);
    free(body);
    return o;
}

EXPORT void glShaderSource(GLuint sh, GLsizei count, const GLchar *const *str, const GLint *len) {
    REAL(void, glShaderSource, (GLuint, GLsizei, const GLchar *const *, const GLint *));
    size_t n = 0;
    for (int i = 0; i < count; i++) n += len && len[i] >= 0 ? (size_t)len[i] : strlen(str[i]);
    char *all = malloc(n + 1), *w = all;
    for (int i = 0; i < count; i++) {
        size_t l = len && len[i] >= 0 ? (size_t)len[i] : strlen(str[i]);
        memcpy(w, str[i], l);
        w += l;
    }
    *w = 0;
    GLint type;
    glGetShaderiv(sh, GL_SHADER_TYPE, &type);
    char *t = shader_translate(all, type == GL_VERTEX_SHADER);
    const GLchar *one = t;
    real_glShaderSource(sh, 1, &one, NULL);
    free(all);
    free(t);
}

EXPORT void glCompileShader(GLuint sh) {
    REAL(void, glCompileShader, (GLuint));
    real_glCompileShader(sh);
    GLint ok, n = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    static int count;
    count++;
    if (ok) { DBG("shader %d compiled", count); return; }
    char log[2000] = "", src[8000] = "";
    glGetShaderInfoLog(sh, sizeof log, &n, log);
    glGetShaderSource(sh, sizeof src, &n, src);
    LOG("shader %d failed: %s\n%s", count, log, src);
}

// ---- strings ---------------------------------------------------------------------------------
EXPORT const GLubyte *glGetString(GLenum name) {
    REAL(const GLubyte *, glGetString, (GLenum));
    static char *ext;
    switch (name) {
    case GL_VERSION: return (const GLubyte *)"2.1 pbshim";
    case GL_SHADING_LANGUAGE_VERSION: return (const GLubyte *)"1.20";
    case GL_EXTENSIONS:
        if (!ext) {
            const char *e = (const char *)real_glGetString(name);
            static const char add[] = " GL_ARB_framebuffer_object GL_EXT_framebuffer_object GL_EXT_packed_depth_stencil"
                                      " GL_ARB_texture_non_power_of_two GL_ARB_vertex_buffer_object GL_ARB_draw_buffers"
                                      " GL_EXT_blend_minmax GL_ARB_shader_objects GL_EXT_blend_func_separate";
            ext = malloc((e ? strlen(e) : 0) + sizeof add);
            strcpy(ext, e ? e : "");
            strcat(ext, add);
        }
        return (const GLubyte *)ext;
    default: return real_glGetString(name);
    }
}

// ---- calls desktop GL has and GLES has not (or under another name) -----------------------------
EXPORT void glClearDepth(double d) { glClearDepthf((float)d); }
EXPORT void glDepthRange(double a, double b) { glDepthRangef((float)a, (float)b); }
EXPORT void glShadeModel(GLenum m) { (void)m; }
EXPORT void glDrawBuffer(GLenum m) { (void)m; }

static int sc_on, blend_on;
EXPORT void glEnable(GLenum c) {
    REAL(void, glEnable, (GLenum));
    if (c == GL_BLEND) blend_on = 1;
    if (c == GL_SCISSOR_TEST) sc_on = 1;
    if (c == GL_BLEND || c == GL_SCISSOR_TEST || c == GL_DEPTH_TEST || c == GL_CULL_FACE || c == GL_STENCIL_TEST) real_glEnable(c);
}
EXPORT void glDisable(GLenum c) {
    REAL(void, glDisable, (GLenum));
    if (c == GL_BLEND) blend_on = 0;
    if (c == GL_SCISSOR_TEST) sc_on = 0;
    if (c == GL_BLEND || c == GL_SCISSOR_TEST || c == GL_DEPTH_TEST || c == GL_CULL_FACE || c == GL_STENCIL_TEST) real_glDisable(c);
}
EXPORT void glHint(GLenum t, GLenum m) { (void)t; (void)m; }

EXPORT void glDrawBuffers(GLsizei n, const GLenum *b) {
    REAL(void, glDrawBuffers, (GLsizei, const GLenum *));
    GLint fb;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fb);
    if ((GLuint)fb != video_fbo()) real_glDrawBuffers(n, b);
}

// ---- textures --------------------------------------------------------------------------------
#define BGRA 0x80E1
#define UINT_8888_REV 0x8367
#define MAXTEX 16384
static struct tex { long bytes; GLuint pal; float info[4]; int w, h; GLbitfield clear; } tex[MAXTEX];   // clear: see "surfaces with nothing on them"
static long tex_total, tex_peak;
static GLuint bound[32], palbound[8];   // GL_TEXTURE_2D of each unit; units 8+ hold the palettes
static int unit, use_indexed = -1;

static void account(long bytes) {
    GLuint id = bound[unit];
    if (id >= MAXTEX) return;
    tex[id].clear = 0;
    tex_total += bytes - tex[id].bytes;
    tex[id].bytes = bytes;
    if (tex_total > tex_peak) tex_peak = tex_total;
}

EXPORT void glActiveTexture(GLenum t) {
    REAL(void, glActiveTexture, (GLenum));
    unit = (int)(t - GL_TEXTURE0) & 31;
    real_glActiveTexture(t);
}

EXPORT void glBindTexture(GLenum t, GLuint id) {
    REAL(void, glBindTexture, (GLenum, GLuint));
    if (t == GL_TEXTURE_2D) bound[unit] = id;
    real_glBindTexture(t, id);
}

static void drop_palette(GLuint id) {
    REAL(void, glDeleteTextures, (GLsizei, const GLuint *));
    if (id >= MAXTEX || !tex[id].pal) return;
    for (int i = 0; i < 8; i++) if (palbound[i] == tex[id].pal) palbound[i] = 0;
    real_glDeleteTextures(1, &tex[id].pal);
    tex[id].pal = 0;
    memset(tex[id].info, 0, sizeof tex[id].info);
}

EXPORT void glDeleteTextures(GLsizei n, const GLuint *ids) {
    REAL(void, glDeleteTextures, (GLsizei, const GLuint *));
    for (int k = 0; k < n; k++) {
        if (!ids[k] || ids[k] >= MAXTEX) continue;
        drop_palette(ids[k]);
        tex_total -= tex[ids[k]].bytes;
        tex[ids[k]].bytes = 0;
        tex[ids[k]].clear = 0;
        for (int i = 0; i < 32; i++) if (bound[i] == ids[k]) bound[i] = 0;
    }
    real_glDeleteTextures(n, ids);
}

static int bpp(GLenum ifmt) {
    switch (ifmt) {
    case GL_R8: case GL_LUMINANCE: case GL_ALPHA: return 1;
    case GL_RGB565: case GL_RGBA4: case GL_RGB5_A1: case GL_RG8: case GL_LUMINANCE_ALPHA: return 2;
    case GL_RGBA16F: return 8;
    case GL_RGBA32F: return 16;
    default: return 4;
    }
}

EXPORT void glTexImage2D(GLenum t, GLint lvl, GLint ifmt, GLsizei w, GLsizei h, GLint b, GLenum fmt, GLenum type, const void *px) {
    REAL(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *));
    static int first = 40;
    if (pb_debug || first > 0) { first--; LOG("texture %dx%d level %d, 0x%x 0x%x 0x%x%s", w, h, lvl, ifmt, fmt, type, px ? "" : ", empty"); }
    static int notex = -1;      // PBSHIM_NOTEX=1: leave the pages out, to measure the game's own memory
    if (notex < 0) { const char *e = getenv("PBSHIM_NOTEX"); notex = e && *e == '1'; }
    if (notex && px && (long)w * h >= 65536) { static const uint32_t one; w = h = 1; px = &one; }
    void *tmp = NULL;
    if (type == UINT_8888_REV) type = GL_UNSIGNED_BYTE;
    if (fmt == BGRA) {
        if (px) {
            size_t n = (size_t)w * (size_t)h;
            const uint32_t *s = px;
            uint32_t *d = tmp = malloc(n * 4);
            for (size_t i = 0; i < n; i++) d[i] = (s[i] & 0xff00ff00u) | ((s[i] >> 16) & 0xffu) | ((s[i] & 0xffu) << 16);
            px = tmp;
        }
        fmt = GL_RGBA;
    }
    if (ifmt == 4 || ifmt == BGRA || (ifmt == GL_RGBA && type == GL_UNSIGNED_BYTE)) ifmt = GL_RGBA8;
    else if (ifmt == GL_RGBA && type == GL_FLOAT) ifmt = GL_RGBA32F;
    else if (ifmt == GL_RGBA && type == GL_HALF_FLOAT) ifmt = GL_RGBA16F;
    else if (ifmt == 0x81A5 || ifmt == 0x81A6 || ifmt == 0x81A7) { ifmt = GL_DEPTH_COMPONENT24; type = GL_UNSIGNED_INT; }
    if (use_indexed < 0) { const char *e = getenv("PBSHIM_INDEXED"); use_indexed = !e || *e != '0'; }
    GLuint id = bound[unit];
    struct indexed x;
    if (t == GL_TEXTURE_2D && lvl == 0) drop_palette(id);
    if (use_indexed && t == GL_TEXTURE_2D && lvl == 0 && px && ifmt == GL_RGBA8 && fmt == GL_RGBA && type == GL_UNSIGNED_BYTE &&
        id && id < MAXTEX && indexed_make(px, w, h, &x)) {
        REAL(void, glBindTexture, (GLenum, GLuint));
        REAL(void, glTexParameteri, (GLenum, GLenum, GLint));
        REAL(void, glPixelStorei, (GLenum, GLint));
        GLint align;
        glGetIntegerv(GL_UNPACK_ALIGNMENT, &align);
        real_glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        real_glTexImage2D(t, 0, GL_R8, w, h, 0, GL_RED, GL_UNSIGNED_BYTE, x.idx);
        real_glPixelStorei(GL_UNPACK_ALIGNMENT, align);
        real_glTexParameteri(t, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        real_glTexParameteri(t, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glGenTextures(1, &tex[id].pal);
        real_glBindTexture(t, tex[id].pal);
        real_glTexImage2D(t, 0, GL_RGBA8, 1024, x.pal_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, x.pal);
        real_glTexParameteri(t, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        real_glTexParameteri(t, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        real_glBindTexture(t, id);
        tex[id].info[0] = (float)w; tex[id].info[1] = (float)h; tex[id].info[2] = (float)x.shift; tex[id].info[3] = (float)x.cols;
        account((long)w * h + 4096L * x.pal_h);
        DBG("texture %u: %dx%d indexed, blocks of %d", id, w, h, 1 << x.shift);
        free(x.idx);
        free(x.pal);
        free(tmp);
        return;
    }
    real_glTexImage2D(t, lvl, ifmt, w, h, b, fmt, type, px);
    account((long)w * h * bpp((GLenum)ifmt));
    if (id < MAXTEX) { tex[id].w = w; tex[id].h = h; }
    free(tmp);
}

EXPORT void glTexSubImage2D(GLenum t, GLint lvl, GLint x, GLint y, GLsizei w, GLsizei h, GLenum fmt, GLenum type, const void *px) {
    REAL(void, glTexSubImage2D, (GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *));
    if (bound[unit] < MAXTEX && tex[bound[unit]].pal) { LOG("part of an indexed texture replaced: not supported"); return; }
    if (bound[unit] < MAXTEX) tex[bound[unit]].clear = 0;
    real_glTexSubImage2D(t, lvl, x, y, w, h, fmt, type == UINT_8888_REV ? GL_UNSIGNED_BYTE : type, px);
}

// ---- programs: the samplers' extra uniforms, hidden from the runner's own uniform list ---------
struct sampler { GLint loc, pal, info; int unit; float set[4]; };
static struct prog { int n, nvis, copies, *vis; struct sampler s[8]; } prog[1024];
static GLuint cur;

EXPORT void glLinkProgram(GLuint p) {
    REAL(void, glLinkProgram, (GLuint));
    REAL(void, glGetActiveUniform, (GLuint, GLuint, GLsizei, GLsizei *, GLint *, GLenum *, GLchar *));
    REAL(void, glGetProgramiv, (GLuint, GLenum, GLint *));
    REAL(void, glUseProgram, (GLuint));
    REAL(void, glUniform1i, (GLint, GLint));
    real_glLinkProgram(p);
    if (p >= 1024) { LOG("program %u: too many", p); return; }
    struct prog *g = &prog[p];
    GLint n = 0;
    real_glGetProgramiv(p, GL_ACTIVE_UNIFORMS, &n);
    free(g->vis);
    memset(g, 0, sizeof *g);
    g->vis = malloc((size_t)(n + 1) * sizeof *g->vis);
    real_glUseProgram(p);
    for (int i = 0; i < n; i++) {
        char nm[128], x[140];
        GLint size;
        GLenum type;
        real_glGetActiveUniform(p, (GLuint)i, sizeof nm, NULL, &size, &type, nm);
        if (!strncmp(nm, "pbp_", 4) || !strncmp(nm, "pbi_", 4)) continue;
        g->vis[g->nvis++] = i;
        if (type != GL_SAMPLER_2D || g->n == 8) continue;
        struct sampler *s = &g->s[g->n];
        s->loc = glGetUniformLocation(p, nm);
        snprintf(x, sizeof x, "pbp_%s", nm); s->pal = glGetUniformLocation(p, x);
        snprintf(x, sizeof x, "pbi_%s", nm); s->info = glGetUniformLocation(p, x);
        if (s->pal >= 0) real_glUniform1i(s->pal, 8 + g->n);
        g->n++;
    }
    g->copies = glGetUniformLocation(p, "wave_amount") >= 0 && glGetUniformLocation(p, "wave_distortion") >= 0;   // the waves: a texture, only moved
    real_glUseProgram(cur);
}
EXPORT void glGetProgramiv(GLuint p, GLenum q, GLint *v) {
    REAL(void, glGetProgramiv, (GLuint, GLenum, GLint *));
    if (q == GL_ACTIVE_UNIFORMS && p < 1024 && prog[p].vis) *v = prog[p].nvis;
    else real_glGetProgramiv(p, q, v);
}
EXPORT void glGetActiveUniform(GLuint p, GLuint i, GLsizei cap, GLsizei *len, GLint *size, GLenum *type, GLchar *name) {
    REAL(void, glGetActiveUniform, (GLuint, GLuint, GLsizei, GLsizei *, GLint *, GLenum *, GLchar *));
    if (p < 1024 && prog[p].vis && (int)i < prog[p].nvis) i = (GLuint)prog[p].vis[i];
    real_glGetActiveUniform(p, i, cap, len, size, type, name);
}
// ---- surfaces with nothing on them -------------------------------------------------------------
// The underwater stages put each layer on a surface and that surface, waving, on the screen; they do it in
// every kind of draw event, where nearly always nothing was drawn on the surface: 21 passes over the whole
// screen for nothing, most of the GPU's time. A surface just cleared to transparent black isn't cleared
// again, and what only copies from it with ordinary blending isn't drawn.
static GLuint fb, fbtex[64];      // the framebuffer in use, the texture each one draws to
static int sc[4], blend_keeps, mask_all = 1;
static float cc[4];
static int skip_empty = -1;
static struct tex *target(void) { return fb && fb < 64 && fbtex[fb] && fbtex[fb] < MAXTEX ? &tex[fbtex[fb]] : NULL; }

EXPORT void glBindFramebuffer(GLenum t, GLuint id) {
    REAL(void, glBindFramebuffer, (GLenum, GLuint));
    if (id == video_fbo()) id = 0;
    if (t != GL_READ_FRAMEBUFFER) fb = id;
    real_glBindFramebuffer(t, id ? id : video_fbo());
}
EXPORT void glFramebufferTexture2D(GLenum t, GLenum at, GLenum tt, GLuint id, GLint lvl) {
    REAL(void, glFramebufferTexture2D, (GLenum, GLenum, GLenum, GLuint, GLint));
    if (at == GL_COLOR_ATTACHMENT0 && fb < 64 && t != GL_READ_FRAMEBUFFER) fbtex[fb] = lvl ? 0 : id;
    else if (at != GL_COLOR_ATTACHMENT0 && at != GL_DEPTH_ATTACHMENT && at != GL_STENCIL_ATTACHMENT && at != GL_DEPTH_STENCIL_ATTACHMENT && id) skip_empty = 0;   // several targets: not followed here
    real_glFramebufferTexture2D(t, at, tt, id, lvl);
}
EXPORT void glScissor(GLint x, GLint y, GLsizei w, GLsizei h) {
    REAL(void, glScissor, (GLint, GLint, GLsizei, GLsizei));
    sc[0] = x; sc[1] = y; sc[2] = w; sc[3] = h;
    real_glScissor(x, y, w, h);
}
EXPORT void glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
    REAL(void, glClearColor, (GLfloat, GLfloat, GLfloat, GLfloat));
    cc[0] = r; cc[1] = g; cc[2] = b; cc[3] = a;
    real_glClearColor(r, g, b, a);
}
EXPORT void glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) {
    REAL(void, glColorMask, (GLboolean, GLboolean, GLboolean, GLboolean));
    mask_all = r && g && b && a;
    real_glColorMask(r, g, b, a);
}
static int keeps(GLenum dst) { return dst == GL_ONE || dst == GL_ONE_MINUS_SRC_ALPHA || dst == GL_ONE_MINUS_SRC_COLOR; }
EXPORT void glBlendFuncSeparate(GLenum s, GLenum d, GLenum sa, GLenum da) {
    REAL(void, glBlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum));
    blend_keeps = keeps(d) && keeps(da);
    real_glBlendFuncSeparate(s, d, sa, da);
}
EXPORT void glBlendFunc(GLenum s, GLenum d) { glBlendFuncSeparate(s, d, s, d); }
static int blend_adds = 1;
EXPORT void glBlendEquationSeparate(GLenum c, GLenum a) {
    REAL(void, glBlendEquationSeparate, (GLenum, GLenum));
    blend_adds = c == GL_FUNC_ADD && a == GL_FUNC_ADD;
    real_glBlendEquationSeparate(c, a);
}
EXPORT void glClear(GLbitfield m) {
    REAL(void, glClear, (GLbitfield));
    struct tex *t = target();
    if (skip_empty < 0) { const char *e = getenv("PBSHIM_SKIPEMPTY"); skip_empty = !e || *e != '0'; }
    if (t && skip_empty) {
        int whole = t->w && mask_all && (!sc_on || (sc[0] <= 0 && sc[1] <= 0 && sc[0] + sc[2] >= t->w && sc[1] + sc[3] >= t->h));
        int none = !cc[0] && !cc[1] && !cc[2] && !cc[3];
        if (whole && none && t->clear && !(m & ~t->clear)) return;
        if (m & GL_COLOR_BUFFER_BIT) t->clear = whole && none ? m : 0;
        else t->clear &= ~m;
    }
    real_glClear(m);
}
// before every draw: 1 when it would leave everything as it is
static int draws_nothing(void) {
    if (!skip_empty) return 0;
    if (cur < 1024 && prog[cur].copies && blend_on && blend_keeps && blend_adds) {
        unsigned u = prog[cur].n ? (unsigned)prog[cur].s[0].unit : 32;
        GLuint id = u < 32 ? bound[u] : 0;
        if (id && id < MAXTEX && tex[id].clear & GL_COLOR_BUFFER_BIT) return 1;
    }
    struct tex *t = target();
    if (t) t->clear = 0;
    return 0;
}

EXPORT void glUseProgram(GLuint p) {
    REAL(void, glUseProgram, (GLuint));
    cur = p;
    real_glUseProgram(p);
}
EXPORT void glUniform1i(GLint loc, GLint v) {
    REAL(void, glUniform1i, (GLint, GLint));
    if (cur < 1024) for (int i = 0; i < prog[cur].n; i++) if (prog[cur].s[i].loc == loc) prog[cur].s[i].unit = v;
    real_glUniform1i(loc, v);
}

static void bind_palettes(void) {
    REAL(void, glActiveTexture, (GLenum));
    REAL(void, glBindTexture, (GLenum, GLuint));
    if (cur >= 1024) return;
    struct prog *g = &prog[cur];
    int moved = 0;
    for (int i = 0; i < g->n; i++) {
        struct sampler *s = &g->s[i];
        GLuint id = s->unit < 32 ? bound[s->unit] : 0;
        if (s->info < 0 || id >= MAXTEX) continue;
        struct tex *t = &tex[id];
        if (memcmp(s->set, t->info, sizeof s->set)) {
            memcpy(s->set, t->info, sizeof s->set);
            glUniform4fv(s->info, 1, s->set);
        }
        if (t->pal && palbound[i] != t->pal) {
            real_glActiveTexture(GL_TEXTURE8 + (GLenum)i);
            real_glBindTexture(GL_TEXTURE_2D, t->pal);
            palbound[i] = t->pal;
            moved = 1;
        }
    }
    if (moved) real_glActiveTexture(GL_TEXTURE0 + (GLenum)unit);
}

// an index can't be filtered: the look-up is always "nearest"
EXPORT void glTexParameteri(GLenum t, GLenum q, GLint v) {
    REAL(void, glTexParameteri, (GLenum, GLenum, GLint));
    if (t == GL_TEXTURE_2D && bound[unit] < MAXTEX && tex[bound[unit]].pal && (q == GL_TEXTURE_MIN_FILTER || q == GL_TEXTURE_MAG_FILTER)) {
        static long asked;
        if (v != GL_NEAREST && !(asked++ % 1000)) DBG("texture %u: smooth filter asked %ld times", bound[unit], asked);
        return;
    }
    real_glTexParameteri(t, q, v);
}


EXPORT void glRenderbufferStorage(GLenum t, GLenum ifmt, GLsizei w, GLsizei h) {
    REAL(void, glRenderbufferStorage, (GLenum, GLenum, GLsizei, GLsizei));
    if (ifmt == 0x81A6 || ifmt == 0x81A7 || ifmt == GL_DEPTH_COMPONENT) ifmt = GL_DEPTH_COMPONENT24;
    else if (ifmt == GL_DEPTH_STENCIL) ifmt = GL_DEPTH24_STENCIL8;
    real_glRenderbufferStorage(t, ifmt, w, h);
}

// PBSHIM_GLDUMP=SECONDS: after that time, every draw of one frame, with the GPU's time for it
static int dumping;
static uint64_t dump_at;
void gl_dump_frame(void) {              // on the GL thread, after a swap
    static int state = -1; static uint64_t from;
    if (state < 0) { const char *e = getenv("PBSHIM_GLDUMP"); state = e ? 1 : 0; dump_at = e ? (uint64_t)atol(e) * 1000000 : 0; from = now_us(); }
    if (state == 1 && now_us() - from > dump_at) { state = 2; dumping = 1; return; }
    if (dumping) { dumping = 0; state = 0; LOG("dump end"); }
}
static void dump_draw(GLenum m, GLint first, GLsizei n, void (*draw)(GLenum, GLint, GLsizei)) {
    void (*finish)(void) = (void (*)(void))dlsym(RTLD_NEXT, "glFinish");
    void (*get)(GLenum, GLint *) = (void (*)(GLenum, GLint *))dlsym(RTLD_NEXT, "glGetIntegerv");
    GLint fb, vp[4], bl, tx, sc;
    get(GL_FRAMEBUFFER_BINDING, &fb); get(GL_VIEWPORT, vp); get(GL_BLEND, &bl); get(GL_TEXTURE_BINDING_2D, &tx); get(GL_SCISSOR_TEST, &sc);
    finish(); uint64_t t = now_us(); draw(m, first, n); finish();
    LOG("dump fb %d %dx%d prog %u tex %d blend %d scissor %d mode %u n %d: %d us", fb, vp[2], vp[3], cur, tx, bl, sc, m, n, (int)(now_us() - t));
    // where it is: the corners, with their place in the texture; and what the frame looks like after it
    void (*atp)(GLuint, GLenum, void **) = (void (*)(GLuint, GLenum, void **))dlsym(RTLD_NEXT, "glGetVertexAttribPointerv");
    void (*ati)(GLuint, GLenum, GLint *) = (void (*)(GLuint, GLenum, GLint *))dlsym(RTLD_NEXT, "glGetVertexAttribiv");
    char l[400]; int k = 0;
    for (GLuint a = 0; a < 3; a++) {
        void *p; GLint on, st, ty, sz, buf;
        ati(a, GL_VERTEX_ATTRIB_ARRAY_ENABLED, &on); ati(a, GL_VERTEX_ATTRIB_ARRAY_STRIDE, &st); ati(a, GL_VERTEX_ATTRIB_ARRAY_TYPE, &ty); ati(a, GL_VERTEX_ATTRIB_ARRAY_SIZE, &sz); ati(a, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING, &buf);
        atp(a, GL_VERTEX_ATTRIB_ARRAY_POINTER, &p);
        if (!on || buf || !p) continue;
        for (int v = 0; v < 6 && v < n; v += 2) {
            const unsigned char *q = (const unsigned char *)p + (first + v) * st;
            if (ty == GL_FLOAT) k += snprintf(l + k, sizeof l - (size_t)k, " %.4g,%.4g", ((const float *)q)[0], ((const float *)q)[1]);
            else k += snprintf(l + k, sizeof l - (size_t)k, " #%02x%02x%02x%02x", q[0], q[1], q[2], q[3]);
        }
    }
    static int pic;
    LOG("dump  at%s pic %d", l, pic);
    unsigned char *b = malloc((size_t)vp[2] * (size_t)vp[3] * 4);
    void (*rd)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *) = (void (*)(GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void *))dlsym(RTLD_NEXT, "glReadPixels");
    rd(0, 0, vp[2], vp[3], GL_RGBA, GL_UNSIGNED_BYTE, b);
    char f[64]; snprintf(f, sizeof f, "/tmp/pb/d%02d.pam", pic++);
    FILE *o = fopen(f, "wb");
    if (o) { fprintf(o, "P7\nWIDTH %d\nHEIGHT %d\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n", vp[2], vp[3]); fwrite(b, 4, (size_t)vp[2] * (size_t)vp[3], o); fclose(o); }
    free(b);
}

static long draws;
EXPORT void glDrawArrays(GLenum m, GLint first, GLsizei n) {
    REAL(void, glDrawArrays, (GLenum, GLint, GLsizei));
    draws++;
    static int off = -1;
    if (off < 0) { const char *e = getenv("PBSHIM_NODRAW"); off = e && *e == '1'; }
    if (off) return;
    if (draws_nothing()) return;
    bind_palettes();
    if (dumping) dump_draw(m, first, n, real_glDrawArrays);
    else real_glDrawArrays(m, first, n);
}

EXPORT GLenum glGetError(void) {
    REAL(GLenum, glGetError, (void));
    GLenum e = real_glGetError();
    static int left = 20;
    if (e && left > 0) { left--; LOG("GL error 0x%x", e); }
    return e;
}

void gl_report(FILE *f) {
    static long last;
    fprintf(f, "tex %ld MB (peak %ld) draws %ld", tex_total >> 20, tex_peak >> 20, draws - last);
    last = draws;
}
