// SPDX-License-Identifier: MIT
// Included by pbnative.c. A few of the game's own small scripts: the ones that look at the map many
// hundred times per step for the computer players and the springs. Each only reads (but for its
// result), so native code does the common way through the script and says "not done" for the rest.
// V_...: where the game's data has the number of that variable (behind its name).
enum {
    V_object_index = 0x31cc508, V_can_wall_pass = 0x31b93d8, V_can_bomb_pass = 0x31b92e8, V_push_force_x = 0x31c54e8,
    V_push_force_y = 0x31c54f8, V_coverup_bomb = 0x31ba698, V_active_map_w_minus_1 = 0x31b4a08, V_active_map_h_minus_1 = 0x31b49e8,
    V_tile_map_kind0 = 0x31ca0e8, V_tile_map_kind1 = 0x31ca0f8, V_tile_map_kind2 = 0x31ca108, V_tile_map_object2 = 0x31ca138,
    V_tile_map_param0 = 0x31ca158, V_tile_map_param1 = 0x31ca168, V_tile_online_block = 0x31ca1c8, V_tile_online_block_object = 0x31ca1d8,
    V_passage_dx = 0x31c4258, V_passage_dy = 0x31c4268, V_tprop_solid2player = 0x31cac38, V_tprop_solid2player_bomb = 0x31cac48,
    V_tprop_solid2player_wall = 0x31cac58, V_tprop_solid2bomb = 0x31cabb8,
};
#define GLOBAL AT(u64, 0x3305388)
#define TRY(x) ({ int t_ = (x); if (unlikely(t_ < 0)) NOT; t_; })     // -1: not done here

static inline const rv *var(u64 obj, u32 place) {       // 2065a80
    u32 id = AT(u32, place);
    u64 v = look(obj, id);
    for (u64 o = v ? 0 : AT(u64, obj + 0x20); o && !v; o = AT(u64, o + 0x20)) v = look(o, id);
    return v && plain(v) ? (rv *)v : NULL;
}
static inline const rv *arr_item(const rv *v, i32 i) {  // of an array in a variable
    u64 r = v ? v->p : 0;
    if (!r || K(v) != ARR || i < 0 || i >= AT(i32, r + 0x24)) return NULL;
    if (COPYARR && !AT(u64, r + 0x10)) AT(u64, r + 0x10) = ARROWNER;
    return (rv *)(AT(u64, r + 8) + (u64)i * 16);
}
static inline const rv *tile(u32 place, i32 x, i32 y) { // global.map[x][y]
    const rv *row = arr_item(var(GLOBAL, place), x);
    if (!row || K(row) != ARR || !row->p || y < 0 || y >= AT(i32, row->p + 0x24)) return NULL;
    const rv *t = (rv *)(AT(u64, row->p + 8) + (u64)y * 16);
    u32 k = K(t);
    return k == ARR || k == OBJ || k == STR ? NULL : t;
}
static inline int is_int(const rv *v, i64 n) {          // v == n, n being a constant of the game's
    if (!v) return -1;
    rv y = {.l = n, .flags = 0, .kind = I64};
    int r = compare(v, &y, EPS, 0);
    return r == -9 ? -1 : r == 0;
}
static inline int is_num(const rv *v, double d) {
    if (!v) return -1;
    rv y = {.d = d, .flags = 0, .kind = REAL};
    int r = compare(v, &y, EPS, 0);
    return r == -9 ? -1 : r == 0;
}
static inline int truth(const rv *v) {
    if (!v) return -1;
    switch (K(v)) {
    case REAL: case BOOL: return v->d > 0.5;
    case REF: case OBJ: return v->p != 0;
    case UNDEF: return 0;
    case I32: case 15: return v->i > 0;
    case I64: return v->l > 0;
    }
    return -1;
}
static int map_is_1(const rv *m, const rv *key) {       // ds_map_find_value(m, key) == 1
    u64 map, item, lock = AT(u64, 0x330af28);
    if (!m || !key) return -1;
    i64 h = handle(m, 0x2000002, AT(i32, 0x330af88));
    if (h < 0 || !(map = AT(u64, AT(u64, 0x330af80) + (u64)h * 8)) || !lock || AT(i32, lock + 8)) return -1;
    int r = map_find(map, key, &item);
    return r <= 0 ? r : is_num((rv *)(item + 0x10), 1);
}
// round(v) + add, kept between 0 and what is in the variable max
static inline int place(const rv *v, const rv *add, u32 max, double *to) {
    double x, m, more = 0;
    const rv *l = var(GLOBAL, max);
    if (!v || !l || !to_real(l, &m)) return 0;
    if (!to_real(v, &x) || (add && (K(v) != REAL || !to_real(add, &more)))) return 0;
    x += more;
    if (!(x > -1e9 && x < 1e9) || !(m >= 0 && m < 1e6)) return 0;
    x = __builtin_rint(x);
    x = x > 0 ? x : 0;
    *to = x < m ? x : m;
    return 1;
}

OPFN(op_tneigh) {       // 12dc720 tneigh([x, y], dx, dy): the tile next to it, through passages
    UNUSED;
    const rv **arg = (const rv **)e, *t, *p;
    double x, y, q;
    if ((i32)d < 3 || !arr_item(arg[0], 1)) NOT;
    if (!place(arr_item(arg[0], 0), arg[1], V_active_map_w_minus_1, &x) || !place(arr_item(arg[0], 1), arg[2], V_active_map_h_minus_1, &y)) NOT;
    for (int i = 0; i < 2; i++) {
        t = tile(i ? V_tile_map_kind1 : V_tile_map_kind0, (i32)x, (i32)y);
        if (TRY(is_int(t, 0x300))) {
            i32 n;
            t = tile(i ? V_tile_map_param1 : V_tile_map_param0, (i32)x, (i32)y);
            if (!t || !to_i32(t, &n)) NOT;
            if (!(p = arr_item(var(GLOBAL, V_passage_dx), n)) || K(p) != REAL || !((q = p->d / 16) > -1e6 && q < 1e6)) NOT;
            x += __builtin_rint(q);
            if (!(p = arr_item(var(GLOBAL, V_passage_dy), n)) || K(p) != REAL || !((q = p->d / 16) > -1e6 && q < 1e6)) NOT;
            y += __builtin_rint(q);
        }
    }
    rv *it = small(32);
    if (!it) NOT;
    u64 r = new_array();
    if (!r) { small_free((u64)it); NOT; }
    real(&it[0], x); real(&it[1], y);
    AT(i32, r + 0x18) += 1; AT(u64, r + 8) = (u64)it; AT(i32, r + 0x24) = AT(i32, r + 0x28) = 2;
    if (COPYARR) AT(u64, r + 0x10) = ARROWNER;
    rv *to = (rv *)c;
    to->p = r; to->flags = 0; to->kind = ARR;
    DONE(to);
}

// may the player self go through something of this kind? The three maps say what is solid, to whom
static inline int passes(u64 self, const rv *kind) {
    int r = map_is_1(var(GLOBAL, V_tprop_solid2player), kind);
    if (r <= 0) return r < 0 ? r : 1;
    if ((r = truth(var(self, V_can_bomb_pass))) < 0) return r;
    if (r && (r = map_is_1(var(GLOBAL, V_tprop_solid2player_bomb), kind))) return r;
    if ((r = truth(var(self, V_can_wall_pass))) < 0) return r;
    return r ? map_is_1(var(GLOBAL, V_tprop_solid2player_wall), kind) : 0;
}
static int there(const rv *v) {                         // instance_exists
    if (!v || K(v) != 15 || v->i < 100000 || (v->p >> 32 != 0x4000001 && v->p >> 32 != 0x1000000)) return -1;
    u64 o = AT(u64, AT(u64, 0x32d8380) + (u64)(u32)(AT(i32, 0x32d8388) & v->i) * 16);
    while (o && AT(i32, o + 0x10) != v->i) o = AT(u64, o + 8);
    if (o) o = AT(u64, o + 0x18);
    return o && !(AT(u32, o + 0xb0) & 0x100003);
}
OPFN(op_accessible_bomber) {    // 511500 accessible_bomber(x, y)
    UNUSED;
    const rv **arg = (const rv **)e, *k, *o;
    rv *to = (rv *)c;
    double x, y;
    if ((i32)d < 2 || AT(i32, a + 0x74) != 1) NOT;
    if (!place(arg[0], NULL, V_active_map_w_minus_1, &x) || !place(arg[1], NULL, V_active_map_h_minus_1, &y)) NOT;
    i32 kind = AT(i32, a + 0xb8), X = (i32)x, Y = (i32)y;
    if (kind != 0x5b && kind != 0x2d2 && kind != 0xee) {        // nobody who has these two: false
        rv *w = (rv *)look(a, AT(u32, V_can_wall_pass)), *m = (rv *)look(a, AT(u32, V_can_bomb_pass));
        if (!w || !m || COUNTED(w->kind) || COUNTED(m->kind) || K(w) == OBJ || K(m) == OBJ) NOT;
        w->kind = REAL; w->d = 0; m->kind = REAL; m->d = 0;
    }
    if (!TRY(passes(a, tile(V_tile_map_kind0, X, Y)))) goto no;
    if (kind == 0x5b) {
        if (!(k = tile(V_tile_online_block, X, Y))) NOT;
        int r = with_int((u64)k, (u64)-1, 0);
        if (r == -9 || (r > 0 && TRY(there(tile(V_tile_online_block_object, X, Y))))) NOT;
        if (!TRY(is_num(var(a, V_push_force_x), 0)) || !TRY(is_num(var(a, V_push_force_y), 0))) {
            k = tile(V_tile_map_kind1, X, Y);
            if (TRY(is_int(k, 0x1a)) || TRY(is_int(k, 0x2d))) goto yes;
        }
    }
    if (!TRY(passes(a, tile(V_tile_map_kind1, X, Y)))) goto no;
    k = tile(V_tile_map_kind2, X, Y);
    if (kind == 0x5b && TRY(is_int(k, 0x200))) {
        o = tile(V_tile_map_object2, X, Y);
        if (TRY(there(o))) {
            u64 i = instance(o->i);
            if (!i || TRY(there(var(i, V_coverup_bomb)))) NOT;
        }
    }
    int r = TRY(map_is_1(var(GLOBAL, V_tprop_solid2player), k));
    if (!r) goto yes;
    if (TRY(truth(var(a, V_can_bomb_pass))) && TRY(map_is_1(var(GLOBAL, V_tprop_solid2player_bomb), k))) goto yes;
    if (TRY(truth(var(a, V_can_wall_pass)))) NOT;
no: real(to, 0); DONE(to);
yes: real(to, 1); DONE(to);
}
// 51e9f0: the same for a tile that is known to be on the map
OPFN(op_accessible_bomber_unsafe) {
    UNUSED;
    const rv **arg = (const rv **)e, *k, *o;
    rv *to = (rv *)c;
    i32 X, Y, kind = AT(i32, a + 0xb8);
    if ((i32)d < 2 || AT(i32, a + 0x74) != 1 || !to_i32(arg[0], &X) || !to_i32(arg[1], &Y)) NOT;
    if (!TRY(passes(a, tile(V_tile_map_kind0, X, Y)))) goto no;
    if (!(k = tile(V_tile_online_block, X, Y))) NOT;
    if (kind == 0x5b) {
        int r = with_int((u64)k, (u64)-1, 0);
        if (r == -9 || (r > 0 && TRY(there(tile(V_tile_online_block_object, X, Y))))) NOT;
    }
    k = tile(V_tile_map_kind1, X, Y);
    if (kind == 0x5b && (!TRY(is_num(var(a, V_push_force_x), 0)) || !TRY(is_num(var(a, V_push_force_y), 0))) &&
        (TRY(is_int(k, 0x1a)) || TRY(is_int(k, 0x2d)))) goto yes;
    if (!TRY(passes(a, k))) goto no;
    k = tile(V_tile_map_kind2, X, Y);
    if (TRY(is_int(k, 0x200)) && kind == 0x5b) {
        o = tile(V_tile_map_object2, X, Y);
        if (TRY(there(o))) {
            u64 i = instance(o->i);
            if (!i || TRY(there(var(i, V_coverup_bomb)))) NOT;
        }
    }
    if (TRY(passes(a, k))) goto yes;
no: real(to, 0); DONE(to);
yes: real(to, 1); DONE(to);
}
// 50eaa0: may a bomb go there? Here only the three noes of the map itself
OPFN(op_accessible_bomb_unsafe) {
    UNUSED;
    const rv **arg = (const rv **)e, *solid = var(GLOBAL, V_tprop_solid2bomb), *k;
    rv *to = (rv *)c;
    i32 X, Y;
    if ((i32)d < 2 || AT(i32, a + 0x74) != 1 || !to_i32(arg[0], &X) || !to_i32(arg[1], &Y)) NOT;
    if (TRY(map_is_1(solid, tile(V_tile_map_kind0, X, Y)))) goto no;
    if (!(k = tile(V_tile_online_block, X, Y))) NOT;
    int r = with_int((u64)k, (u64)-1, 0);
    if (r == -9 || r > 0) NOT;
    if (TRY(map_is_1(solid, tile(V_tile_map_kind1, X, Y)))) goto no;
    k = tile(V_tile_map_kind2, X, Y);
    if ((AT(i32, a + 0xb8) == 0x78 && TRY(is_int(k, 0x200))) || !TRY(map_is_1(solid, k))) NOT;
no: real(to, 0); to->kind = BOOL; DONE(to);
}

// 17705fa, in obj_global's step: the top of the loop over 11 buttons of each of 16 pads. A button that is up, was
// up and has no count writes the same zeros again: on to the first one that isn't like that. The x86 code goes on
// from there, so this is never "done".
OPFN(op_idle_buttons) {
    UNUSED;
    register char *rsp __asm__("x14");
    const rv *i = (rv *)(rsp + 0x13d0);
    rv *j = (rv *)(rsp + 0x1340);
    if (K(i) != REAL || K(j) != REAL || !(i->d >= 0 && i->d < 64) || !(j->d >= 0 && j->d < 11)) NOT;
    i32 y = (i32)j->d, from = y;
    const rv *row[3];
    static const u32 name[3] = {0x31be7d8, 0x31be808, 0x31be7b8};
    for (int k = 0; k < 3; k++) {
        row[k] = arr_item(var(GLOBAL, name[k]), (i32)i->d);
        if (!row[k] || K(row[k]) != ARR || !row[k]->p || AT(i32, row[k]->p + 0x24) < 11) NOT;
    }
    if ((double)y != j->d) NOT;
    for (; y < 11; y++) {
        int busy = 0;
        for (int k = 0; k < 3; k++) { const rv *v = (rv *)(AT(u64, row[k]->p + 8) + (u64)y * 16); busy |= K(v) != REAL || v->l != 0; }
        if (busy) break;
    }
    if (y != from) j->d = y;
    NOT;
}
