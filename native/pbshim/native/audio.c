// SPDX-License-Identifier: MIT
// Two effects of the runner's mixer, run for every sample on the sound thread. The results are the same to
// the bit as the original's (tests/audio.c compares them).
typedef float v4 __attribute__((vector_size(16)));
typedef int32_t m4 __attribute__((vector_size(16)));

typedef struct { float *buf; i32 size, at; float keep, take, back, low; } comb;     // 32 bytes
typedef struct { float *buf; i32 size, at; float gain, pad; } pass;                 // 24 bytes
typedef struct { float to, now, step; i32 left; } ramp;                             // a setting on its way to a new value

static inline float next(ramp *r) {
    if (r->left > 0) { r->now += r->step; r->left--; } else { r->now = r->to; r->step = 0; r->left = 0; }
    return r->now;
}
static inline float normal(float f) { u32 u; memcpy(&u, &f, 4); return u & 0x7f800000 ? f : 0; }
static inline v4 normal4(v4 f) { return (v4)((m4)f & (((m4)f & 0x7f800000) != 0)); }

// 25d8900 (effect, samples, channels, frames): reverb, eight combs and four all-passes per channel
static void reverb(char *o, float *s, int frames) {
    ramp *mix = (ramp *)(o + 0xb10);
    for (int f = 0; f < frames; f++) {
        float wet = next(mix);
        if (*(uint8_t *)(o + 0xc)) wet = 0;
        float dry = 1 - wet;
        int ch = *(i32 *)(o + 0xb30);
        for (int c = 0; c < ch; c++, s++) {
            comb *k = (comb *)(o + 0x10) + c * 8;
            v4 in = {0};
            in += *s * 0x1.eb851ep-7f;
            float out = 0;
            for (int h = 0; h < 2; h++, k += 4) {
                v4 y = {k[0].buf[k[0].at], k[1].buf[k[1].at], k[2].buf[k[2].at], k[3].buf[k[3].at]};
                v4 low = {k[0].low, k[1].low, k[2].low, k[3].low}, keep = {k[0].keep, k[1].keep, k[2].keep, k[3].keep};
                v4 take = {k[0].take, k[1].take, k[2].take, k[3].take}, back = {k[0].back, k[1].back, k[2].back, k[3].back};
                y = normal4(y);
                low = normal4(low * keep + take * y);
                v4 w = low * back + in;
                for (int i = 0; i < 4; i++) {
                    k[i].low = low[i];
                    k[i].buf[k[i].at] = w[i];
                    k[i].at = k[i].at + 1 == k[i].size ? 0 : k[i].at + 1;
                    out += y[i];
                }
            }
            pass *p = (pass *)(o + 0x810) + c * 4;
            for (int i = 0; i < 4; i++, p++) {
                float y = normal(p->buf[p->at]);
                p->buf[p->at] = p->gain * y + out;
                p->at = p->at + 1 == p->size ? 0 : p->at + 1;
                out = y - out;
            }
            *s = out * wet + *s * dry;
        }
    }
}

// 25d65d0 (effect, samples, channels, frames): an echo. 0 when it is set up in a way not handled here
static int echo(char *o, float *s, int ch, int frames) {
    float *buf = *(float **)(o + 0x58);
    i32 bch = *(i32 *)(o + 0x68), len = *(i32 *)(o + 0x6c), *at = *(i32 **)(o + 0x70), rate = *(i32 *)(o + 0x78);
    if (ch > bch || len <= 0) return 0;
    for (int c = 0; c < ch; c++) if (at[c] < 0 || at[c] >= len) return 0;
    for (int f = 0; f < frames; f++) {
        double time = next((ramp *)(o + 0x10)), back = next((ramp *)(o + 0x24)), wet = next((ramp *)(o + 0x38));
        if (*(uint8_t *)(o + 0xc)) wet = 0;
        double dry = 1 - wet, d = rate * time;
        i32 whole = (i32)d;
        double part = d - whole;
        for (int c = 0; c < ch; c++, s++) {
            i32 i = at[c] - whole, j = i - 1;
            while (i < 0) i += len;
            if (at[c] - whole <= 0) while (j < 0) j += len;
            float x = i < len ? buf[i * bch + c] : 0, y = j < len ? buf[j * bch + c] : 0;
            float e = (float)((double)(y - x) * part + (double)x);
            float in = (float)(back * (double)e + (double)*s);
            at[c] = (at[c] + 1) % len;
            buf[at[c] * bch + c] = in;
            *s = (float)((double)e * wet + (double)(float)((double)*s * dry));
        }
    }
    return 1;
}
#ifndef AUDIO_TEST
OPFN(op_reverb) { UNUSED; reverb((char *)a, (float *)b, (i32)d); DONE(0); }
OPFN(op_echo) { UNUSED; if ((i32)d > 0 && !echo((char *)a, (float *)b, (i32)c, (i32)d)) NOT; DONE(0); }
#endif
