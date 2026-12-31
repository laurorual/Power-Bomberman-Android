// SPDX-License-Identifier: MIT
// Lossless 8-bit textures. The game loads all of its ~750 MB of RGBA pages at once; nearly every
// block of 32..256 pixels in them has at most 256 colours. Such a page becomes an R8 index texture
// and a palette texture (one 256-colour row part per block, 4 across), a quarter of the size, and
// the fragment shaders look the colour up. Exact colours: shd_palette compares them.
#include "pbshim.h"
#include "indexed.h"
#include <stdlib.h>
#include <string.h>

#define HASH 1024
// px -> idx + pal for block size 1<<shift; 0 when a block has more than 256 colours
static int convert(const uint32_t *px, int w, int h, int shift, uint8_t *idx, uint32_t *pal) {
    static uint32_t key[HASH], stamp[HASH], gen;
    static uint8_t val[HASH];
    int t = 1 << shift, cols = (w + t - 1) >> shift;
    for (int y = 0; y < h; y += t) for (int x = 0; x < w; x += t) {
        int tile = (y >> shift) * cols + (x >> shift), n = 0;
        uint32_t *p = pal + (size_t)(tile >> 2) * 1024 + (size_t)(tile & 3) * 256, last = 0;
        uint8_t li = 0;
        int have = 0;
        gen++;
        for (int j = y; j < h && j < y + t; j++) {
            const uint32_t *s = px + (size_t)j * (size_t)w + x;
            uint8_t *d = idx + (size_t)j * (size_t)w + x;
            int e = w - x < t ? w - x : t;
            for (int i = 0; i < e; i++) {
                uint32_t c = s[i];
                if (!(c >> 24)) c = 0;
                if (!have || c != last) {
                    uint32_t q = (c * 2654435761u) >> 22;
                    while (stamp[q] == gen && key[q] != c) q = (q + 1) & (HASH - 1);
                    if (stamp[q] != gen) {
                        if (n == 256) return 0;
                        stamp[q] = gen; key[q] = c; val[q] = (uint8_t)n; p[n++] = c;
                    }
                    last = c; li = val[q]; have = 1;
                }
                d[i] = li;
            }
        }
    }
    return 1;
}

int indexed_make(const uint32_t *px, int w, int h, struct indexed *o) {
    if ((long)w * h < 256 * 256) return 0;
    uint8_t *idx = malloc((size_t)w * (size_t)h);
    for (int shift = 7; shift >= 5; shift--) {
        int cols = (w + (1 << shift) - 1) >> shift, rows = (h + (1 << shift) - 1) >> shift;
        int ph = (cols * rows + 3) >> 2;
        uint32_t *pal = calloc((size_t)ph * 1024, 4);
        if (idx && pal && convert(px, w, h, shift, idx, pal)) {
            o->idx = idx; o->pal = pal; o->pal_h = ph; o->shift = shift; o->cols = cols;
            return 1;
        }
        free(pal);
    }
    free(idx);
    return 0;
}

// Fragment shader text: every sampler gets a palette and a description, and its texture2D() calls a
// function that uses them. pb_N = (width, height, block shift, blocks per row); width 0 = plain.
static const char *skip(const char *p) { return p + strspn(p, " \t\r\n"); }
char *indexed_shader(const char *src) {
    char name[8][64];
    int n = 0;
    size_t cap = strlen(src) * 2 + 8192;
    char *o = malloc(cap), *w = o;
    for (const char *p = src; *p;) {
        char nm[64];
        int used = 0;
        if (!strncmp(p, "uniform", 7) && sscanf(p, "uniform sampler2D %63[A-Za-z0-9_] ;%n", nm, &used) == 1 && used && n < 8) {
            strcpy(name[n++], nm);
            w += sprintf(w, "uniform sampler2D %s;\nuniform sampler2D pbp_%s;\nuniform vec4 pbi_%s;\n"
                "vec4 pbt_%s(vec2 uv) {\n if (pbi_%s.x == 0.0) return texture(%s, uv);\n"
                " ivec2 p = clamp(ivec2(floor(uv * pbi_%s.xy)), ivec2(0), ivec2(pbi_%s.xy) - 1);\n"
                " int i = int(texelFetch(%s, p, 0).r * 255.0 + 0.5), s = int(pbi_%s.z);\n"
                " int t = (p.y >> s) * int(pbi_%s.w) + (p.x >> s);\n"
                " return texelFetch(pbp_%s, ivec2((t & 3) * 256 + i, t >> 2), 0);\n}\n",
                nm, nm, nm, nm, nm, nm, nm, nm, nm, nm, nm, nm);
            p += used;
            continue;
        }
        if (!strncmp(p, "texture2D", 9)) {
            const char *q = skip(p + 9);
            if (*q == '(') {
                q = skip(q + 1);
                int i;
                for (i = 0; i < n; i++) {
                    size_t l = strlen(name[i]);
                    if (!strncmp(q, name[i], l) && *skip(q + l) == ',') { q = skip(q + l) + 1; break; }
                }
                if (i < n) { w += sprintf(w, "pbt_%s(", name[i]); p = q; continue; }
            }
        }
        *w++ = *p++;
    }
    *w = 0;
    return o;
}
