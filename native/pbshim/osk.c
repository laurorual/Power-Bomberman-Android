// SPDX-License-Identifier: MIT
// The on-screen keyboard: small, half transparent, over the game's picture for as long as the game waits for text
// (a nickname, a room's name, a password; patch.c tells). Meanwhile the pads write here and the game does not get
// their buttons; the keyboard's keys reach it like a real keyboard's.
#include "pbshim.h"
#include "font.h"
#include <GLES3/gl3.h>
#include <SDL2/SDL_scancode.h>
#include <dlfcn.h>
#include <linux/input.h>
#include <stdlib.h>
#include <string.h>

enum { COLS = 10, ROWS = 5, CW = 26, CH = 21, PAD = 4, W = COLS * CW + 2 * PAD, H = ROWS * CH + 2 * PAD };
enum { SHIFT, PAGE, SPACE, DELETE, ENTER };          // the last row, two columns each
static const char *const pages[2][ROWS - 1] = {{"1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm,.-"},
                                               {"1234567890", "!@#$%^&*()", "-_=+[]{}\\|", ";:'\"<>/?~`"}};
static const char *const names[ROWS] = {"X Aa", "L1 #@", "Y spc", "B del", "St OK"};

struct look { int open, x, y, shift, page, top; };   // shift: 1 for one letter, 2 until it is pressed again
static struct look now;
static long asked = -10;       // the last step at which the game wanted text
static int chat, place[2] = {0, 1};   // the chat's lines are at the bottom of the screen: the keyboard begins at the top there
static int hidden;             // a real keyboard is in use
static int dir[2], since;      // the direction held, and for how many steps

// ---- keys to the game ------------------------------------------------------------------------
static struct { int code, mods, wait; } out[32];
static int nout, sent, down;
static void type(int code, int mods) {
    if (nout < 32) { out[nout].code = code; out[nout].mods = mods; nout++; }
}
static void type_char(char c) {
    static const char plain[] = "-=[]\\;'`,./", up[] = "_+{}|:\"~<>?", digits[] = "1234567890", signs[] = "!@#$%^&*()";
    static const int code[] = {SDL_SCANCODE_MINUS, SDL_SCANCODE_EQUALS, SDL_SCANCODE_LEFTBRACKET, SDL_SCANCODE_RIGHTBRACKET, SDL_SCANCODE_BACKSLASH,
        SDL_SCANCODE_SEMICOLON, SDL_SCANCODE_APOSTROPHE, SDL_SCANCODE_GRAVE, SDL_SCANCODE_COMMA, SDL_SCANCODE_PERIOD, SDL_SCANCODE_SLASH};
    const char *p;
    if (c >= 'a' && c <= 'z') type(SDL_SCANCODE_A + c - 'a', 0);
    else if (c >= 'A' && c <= 'Z') type(SDL_SCANCODE_A + c - 'A', 1);
    else if ((p = strchr(digits, c))) type(SDL_SCANCODE_1 + (int)(p - digits), 0);
    else if ((p = strchr(signs, c))) type(SDL_SCANCODE_1 + (int)(p - signs), 1);
    else if ((p = strchr(plain, c))) type(code[p - plain], 0);
    else if ((p = strchr(up, c))) type(code[p - up], 1);
}
// one key at a time: down on one step, up two steps later, the next one after that
int osk_poll(pb_event *ev) {
    static long at;
    if (sent >= nout) { sent = nout = 0; return 0; }
    if (steps < at) return 0;
    memset(ev, 0, sizeof *ev);
    ev->type = down ? PB_KEYUP : PB_KEYDOWN;
    ev->scancode = out[sent].code;
    ev->mods = out[sent].mods;
    if (down) sent++;
    down = !down;
    at = steps + (down ? 2 : 1);
    return 1;
}

// The online chat opens with a key of the player's choice, T if there is none: Select presses it. "vk" is the
// runner's number of that key, a capital letter's or a digit's own.
static long chat_at = -10;
static char chat_key;
void osk_chat(int vk) { chat_at = steps; chat_key = (char)(vk >= 'A' && vk <= 'Z' ? vk + 32 : vk >= '0' && vk <= '9' ? vk : 0); }

// A message still open when a battle begins: the chat's lines would stay over the stage, with no button to close them.
void osk_close(void) {
    static long last = -60;
    if (steps - last < 60) return;
    last = steps;
    LOG("the chat is closed for the battle");
    type(SDL_SCANCODE_ESCAPE, 0);
}

// ---- the pads --------------------------------------------------------------------------------
static char letter(int x, int y) {
    char c = pages[now.page][y][x];
    return now.shift && c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
}
static void special(int k) {
    switch (k) {
    case SHIFT: now.shift = (now.shift + 1) % 3; break;
    case PAGE: now.page ^= 1; break;
    case SPACE: type(SDL_SCANCODE_SPACE, 0); break;
    case DELETE: type(SDL_SCANCODE_BACKSPACE, 0); break;
    case ENTER: type(SDL_SCANCODE_RETURN, 0); break;
    }
}
static void press(int code) {
    switch (code) {
    case BTN_SOUTH:
        if (now.y == ROWS - 1) { special(now.x / 2); break; }
        type_char(letter(now.x, now.y));
        if (now.shift == 1) now.shift = 0;
        break;
    case BTN_EAST: special(DELETE); break;
    case BTN_NORTH: special(SHIFT); break;
    case BTN_WEST: special(SPACE); break;
    case BTN_START: special(ENTER); break;
    case BTN_SELECT: type(SDL_SCANCODE_ESCAPE, 0); break;
    case BTN_TL: special(PAGE); break;
    case BTN_TR: now.top = place[chat] ^= 1; break;
    }
}
static void move(int x, int y) {
    int wide = now.y == ROWS - 1;
    if (x) now.x = wide ? (now.x / 2 + x + COLS / 2) % (COLS / 2) * 2 : (now.x + x + COLS) % COLS;
    if (y) now.y = (now.y + y + ROWS) % ROWS;
}
// A pad's button or, with the stick and the direction keys already made one, its axis (v: -1, 0, 1). True: the
// keyboard has it and the game must not.
int osk_button(int code, int value) {
    if (!now.open) {
        if (code == BTN_SELECT && value == 1) {
            int can = steps - chat_at <= 2 && chat_key;
            LOG("Select: %s", can ? "the chat's key" : "no chat here");
            if (can) type_char(chat_key);
        }
        return 0;
    }
    if (value == 1) press(code);
    return value != 0;       // the game sees every button go up: it may know it as down from before
}
int osk_axis(int axis, int v) {
    if (!now.open) return 0;
    if (dir[axis] != v) {
        dir[axis] = v;
        since = 0;
        if (v) { if (axis) move(0, v); else move(v, 0); }
    }
    return 1;
}

// ---- open or not -----------------------------------------------------------------------------
void osk_wanted(int in_chat) { asked = steps; chat = in_chat; }
void osk_real_key(void) { hidden = 1; }
void osk_step(void) {
    int open = steps - asked <= 2;
    if (!open) hidden = 0;
    open = open && !hidden;
#ifdef PB_ANDROID           // the phone's own keyboard
    static int told;
    if (open != told) host_text(told = open, chat);
    return;
#endif
    if (open != now.open) {
        DBG("keyboard %s", open ? "on" : "off");
        dir[0] = dir[1] = since = 0;
        now.shift = now.page = 0;
        now.open = open;
        now.top = place[chat];
    }
    if (!open || !(dir[0] || dir[1])) return;
    if (++since > 24 && since % 6 == 0) move(dir[0], dir[1]);
}

// ---- the picture, on the GL thread -----------------------------------------------------------
#define GLF(r, n, a) static r (*n##_) a;
#define GL_LIST(F) F(void, glGetIntegerv, (GLenum, GLint *)) F(GLboolean, glIsEnabled, (GLenum)) F(void, glEnable, (GLenum)) F(void, glDisable, (GLenum)) \
    F(GLuint, glCreateShader, (GLenum)) F(void, glShaderSource, (GLuint, GLsizei, const char *const *, const GLint *)) F(void, glCompileShader, (GLuint)) \
    F(GLuint, glCreateProgram, (void)) F(void, glAttachShader, (GLuint, GLuint)) F(void, glLinkProgram, (GLuint)) F(void, glUseProgram, (GLuint)) \
    F(GLint, glGetUniformLocation, (GLuint, const char *)) F(void, glUniform4f, (GLint, GLfloat, GLfloat, GLfloat, GLfloat)) F(void, glUniform1i, (GLint, GLint)) \
    F(void, glGenTextures, (GLsizei, GLuint *)) F(void, glBindTexture, (GLenum, GLuint)) F(void, glActiveTexture, (GLenum)) F(void, glTexParameteri, (GLenum, GLenum, GLint)) \
    F(void, glTexImage2D, (GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *)) F(void, glPixelStorei, (GLenum, GLint)) \
    F(void, glBindBuffer, (GLenum, GLuint)) F(void, glGenVertexArrays, (GLsizei, GLuint *)) F(void, glBindVertexArray, (GLuint)) F(void, glBindFramebuffer, (GLenum, GLuint)) \
    F(void, glBlendFuncSeparate, (GLenum, GLenum, GLenum, GLenum)) F(void, glBlendEquationSeparate, (GLenum, GLenum)) F(void, glViewport, (GLint, GLint, GLsizei, GLsizei)) \
    F(void, glColorMask, (GLboolean, GLboolean, GLboolean, GLboolean)) F(void, glGetBooleanv, (GLenum, GLboolean *)) F(void, glDrawArrays, (GLenum, GLint, GLsizei)) \
    F(void, glBindSampler, (GLuint, GLuint)) F(GLuint, glGetError, (void)) F(void, glGetProgramiv, (GLuint, GLenum, GLint *))
GL_LIST(GLF)

static unsigned char pic[H][W][4];       // colours already multiplied by their opacity
static void rect(int x, int y, int w, int h, unsigned rgb, int a) {
    unsigned char c[4] = {(unsigned char)((int)(rgb >> 16) * a / 255), (unsigned char)((int)(rgb >> 8 & 255) * a / 255), (unsigned char)((int)(rgb & 255) * a / 255), (unsigned char)a};
    for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) memcpy(pic[j][i], c, 4);
}
static void text(int x, int y, int w, const char *s, unsigned rgb) {
    x += (w - (int)strlen(s) * FW) / 2;
    y += (CH - FH) / 2;
    for (; *s; s++, x += FW) for (int j = 0; j < FH; j++) for (int i = 0; i < FW; i++) {
        char d = font[*s - 32][j * FW + i];
        int a = (d <= '9' ? d - '0' : d - 'a' + 10) * 17;
        unsigned char *p = pic[y + j][x + i];
        for (int k = 0; k < 4; k++) p[k] = (unsigned char)((p[k] * (255 - a) + (k == 3 ? 255 : (int)(rgb >> (16 - 8 * k) & 255)) * a) / 255);
    }
}
static void paint(const struct look *l) {
    rect(0, 0, W, H, 0x101020, 130);
    for (int y = 0; y < ROWS; y++) for (int x = 0; x < COLS; x++) {
        int wide = y == ROWS - 1, on = l->y == y && (wide ? l->x / 2 == x / 2 : l->x == x), k = x / 2;
        if (wide && x & 1) continue;
        int lit = wide && ((k == SHIFT && l->shift) || (k == PAGE && l->page));
        int px = PAD + x * CW, py = PAD + y * CH, w = wide ? 2 * CW : CW;
        rect(px + 1, py + 1, w - 2, CH - 2, on ? 0xf0b000 : lit ? 0x3070d0 : 0x506090, on ? 225 : lit ? 200 : 95);
        char s[2] = {0};
        if (!wide) { *s = pages[l->page][y][x]; if (l->shift && *s >= 'a' && *s <= 'z') *s = (char)(*s - 32); }
        text(px, py, w, !wide ? s : k == SHIFT && l->shift == 2 ? "X AA" : names[k], on ? 0x000000 : 0xffffff);
    }
}

static GLuint compile(GLenum type, const char *src) {
    GLuint s = glCreateShader_(type);
    glShaderSource_(s, 1, &src, NULL);
    glCompileShader_(s);
    return s;
}
void osk_draw(const void *state) {
    static GLuint prog, tex, vao;
    static GLint at;
    static struct look drawn;
    static int failed;
    const struct look *l = state;
    if (!l->open || failed) return;
    if (!prog) {
#define GLL(r, n, a) if (!(*(void **)&n##_ = dlsym(RTLD_NEXT, #n))) { LOG("keyboard: no " #n); failed = 1; return; }
        GL_LIST(GLL)
    }
    // what the game has set, put back at the end: it is not told that somebody drew
    static const GLenum caps[] = {GL_BLEND, GL_SCISSOR_TEST, GL_DEPTH_TEST, GL_STENCIL_TEST, GL_CULL_FACE};
    GLboolean cap[5], mask[4];
    GLint program, unit, bound, sampler, array, vertices, view[4], f[4], eq[2], fb, align, row, unpack;
    for (int i = 0; i < 5; i++) cap[i] = glIsEnabled_(caps[i]);
    glGetBooleanv_(GL_COLOR_WRITEMASK, mask);
    glGetIntegerv_(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv_(GL_ACTIVE_TEXTURE, &unit);
    glActiveTexture_(GL_TEXTURE0);
    glGetIntegerv_(GL_TEXTURE_BINDING_2D, &bound);
    glGetIntegerv_(GL_SAMPLER_BINDING, &sampler);
    glGetIntegerv_(GL_VERTEX_ARRAY_BINDING, &array);
    glGetIntegerv_(GL_ARRAY_BUFFER_BINDING, &vertices);
    glGetIntegerv_(GL_VIEWPORT, view);
    glGetIntegerv_(GL_BLEND_SRC_RGB, &f[0]); glGetIntegerv_(GL_BLEND_DST_RGB, &f[1]);
    glGetIntegerv_(GL_BLEND_SRC_ALPHA, &f[2]); glGetIntegerv_(GL_BLEND_DST_ALPHA, &f[3]);
    glGetIntegerv_(GL_BLEND_EQUATION_RGB, &eq[0]); glGetIntegerv_(GL_BLEND_EQUATION_ALPHA, &eq[1]);
    glGetIntegerv_(GL_DRAW_FRAMEBUFFER_BINDING, &fb);
    glGetIntegerv_(GL_UNPACK_ALIGNMENT, &align); glGetIntegerv_(GL_UNPACK_ROW_LENGTH, &row);
    glGetIntegerv_(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);

    if (!prog) {
        prog = glCreateProgram_();
        glAttachShader_(prog, compile(GL_VERTEX_SHADER, "#version 300 es\nuniform vec4 r;out vec2 t;void main(){t=vec2(gl_VertexID&1,gl_VertexID>>1);"
                                                        "gl_Position=vec4(r.xy+t*r.zw,0,1);}"));
        glAttachShader_(prog, compile(GL_FRAGMENT_SHADER, "#version 300 es\nprecision mediump float;uniform sampler2D s;in vec2 t;out vec4 c;void main(){c=texture(s,t);}"));
        glLinkProgram_(prog);
        GLint ok = 0;
        glGetProgramiv_(prog, GL_LINK_STATUS, &ok);
        if (!ok) { LOG("keyboard: its shader failed"); failed = 1; }
        at = glGetUniformLocation_(prog, "r");
        glGenTextures_(1, &tex);
        glGenVertexArrays_(1, &vao);
    }
    glBindTexture_(GL_TEXTURE_2D, tex);
    glBindSampler_(0, 0);
    if (memcmp(l, &drawn, sizeof drawn)) {
        paint(l);
        glBindBuffer_(GL_PIXEL_UNPACK_BUFFER, 0);
        glPixelStorei_(GL_UNPACK_ALIGNMENT, 4); glPixelStorei_(GL_UNPACK_ROW_LENGTH, 0);
        glTexImage2D_(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, pic);
        glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei_(GL_UNPACK_ALIGNMENT, align); glPixelStorei_(GL_UNPACK_ROW_LENGTH, row);
        glBindBuffer_(GL_PIXEL_UNPACK_BUFFER, (GLuint)unpack);
        drawn = *l;
    }
    glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, 0);
    glViewport_(0, 0, pb_w, pb_h);
    for (int i = 1; i < 5; i++) glDisable_(caps[i]);
    glEnable_(GL_BLEND);
    glBlendEquationSeparate_(GL_FUNC_ADD, GL_FUNC_ADD);
    glBlendFuncSeparate_(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glColorMask_(1, 1, 1, 1);
    glUseProgram_(prog);
    glBindVertexArray_(vao);
    // in pixels of a 640x480 screen, 60 from its edge, off the game's title and help lines; the texture's first row is the top one
    float s = (float)pb_h / 480, w = (float)W * s * 2 / (float)pb_w, h = (float)H * s * 2 / (float)pb_h, m = 60 * s * 2 / (float)pb_h;
    glUniform4f_(at, -w / 2, l->top ? 1 - m : -1 + m + h, w, -h);
    if (!failed) glDrawArrays_(GL_TRIANGLE_STRIP, 0, 4);

    glBindVertexArray_((GLuint)array);
    glBindBuffer_(GL_ARRAY_BUFFER, (GLuint)vertices);
    glUseProgram_((GLuint)program);
    glColorMask_(mask[0], mask[1], mask[2], mask[3]);
    glBlendFuncSeparate_((GLenum)f[0], (GLenum)f[1], (GLenum)f[2], (GLenum)f[3]);
    glBlendEquationSeparate_((GLenum)eq[0], (GLenum)eq[1]);
    for (int i = 0; i < 5; i++) if (cap[i]) glEnable_(caps[i]); else glDisable_(caps[i]);
    glViewport_(view[0], view[1], view[2], view[3]);
    glBindFramebuffer_(GL_DRAW_FRAMEBUFFER, (GLuint)fb);
    glBindSampler_(0, (GLuint)sampler);
    glBindTexture_(GL_TEXTURE_2D, (GLuint)bound);
    glActiveTexture_((GLenum)unit);
}
void osk_frame(void) { if (now.open) glq_call(osk_draw, &now, sizeof now); }
