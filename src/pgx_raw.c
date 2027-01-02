/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Direct access to registers and program memory. HARDWARE.md chapters 4 to 8. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize("O3", "no-tree-loop-distribute-patterns", "align-functions=16")
#endif

#include "pgx_internal.h"
#include "pgx_raw.h"

/* ------------------------------------------------------------------ state of the library */
void* pgx_get_context(void) {
    return &pgx_i;
}

void pgx_set_error(uint32_t error) {
    pgx_i_error(error);
}

void pgx_reset_error(void) {
    (void)pgx_get_error();
}

uint32_t pgx_readHwConfig(void) {
    return pgx_i_dev.config;
}

uint32_t pgx_readHwConfigH(void) {
    return pgx_reg_read(PGX_REG_CONFIGH);
}

void pgx_setLoadCtrlReg(uint32_t value) {
    pgx_i_command(PGX_REG_CONFIG, value);
}

void pgx_set_burst_size(uint32_t a, uint32_t b) {
    a = a < 16 ? a : 0;
    b = b < 16 ? b : 0;
    pgx_i_command(PGX_REG_BURST_SIZE, a << 4 | b);
}

/* ------------------------------------------------------------------ clip rectangle */
void pgx_set_clip_temp(int32_t x, int32_t y, uint32_t w, uint32_t h) {
    int c[4];
    pgx_i_clip_corners(c, x, y, w, h);
    if (pgx_i.lost)
        pgx_i_restore(PGX_LOST_CLIP); /* or the next drawing function would undo this */
    pgx_i_clip(c[0], c[1], c[2], c[3]);
    pgx_i.temp_clip = true;
}

void pgx_set_clip_pop(void) {
    pgx_i.lost &= ~PGX_LOST_CLIP;
    pgx_i.temp_clip = false;
    pgx_i_clip(pgx_i.clip[0], pgx_i.clip[1], pgx_i.clip[2], pgx_i.clip[3]);
}

void pgx_set_clip2(int32_t x, int32_t y, uint32_t w, uint32_t h) {
    /* a far side below 0 is not moved there, as in the original library */
    const uint32_t right = (uint32_t)x + w, bottom = (uint32_t)y + h;
    const uint32_t reg[] = {PGX_REG_CLIP2MIN, PGX_REG_CLIP2MAX},
                   value[] = {pgx_i_yx(pgx_i_max(x, 0), pgx_i_max(y, 0)), (right & 0xffff) | bottom << 16};
    pgx_i_commands(reg, value, 2);
}

uint32_t pgx_supports_clip2(void) {
    return pgx_reg_read(PGX_REG_CLIP2MAX) != 0;
}

/* ------------------------------------------------------------------ matrix */
/* The drawing functions write all of it anew after this. */
static void matrix_unknown(void) {
    pgx_i.known[PGX_REG_MATRIX(0) / 128] &= 0x00ffffffu; /* MM00 to MM21 */
    pgx_i_drop(PGX_REG_MATRIX(8));
    pgx_i_drop(PGX_REG_MATMULT);
    pgx_i.bent = pgx_i.matrix_off = true;
    pgx_i.row_kept = false;
}

void pgx_set_matrix(const float m[9]) {
    uint32_t* p = pgx_i_room(18);
    if (!p)
        return;

    /* MM02 before the rows it may change, 6.4 */
    pgx_i_put(&p, PGX_REG_MATRIX(2), pgx_i_bits(m[2]));
    pgx_i_put(&p, PGX_REG_MATRIX(5), pgx_i_bits(m[5]));
    pgx_i_put(&p, PGX_REG_MATRIX(0), pgx_i_bits(m[0]));
    pgx_i_put(&p, PGX_REG_MATRIX(1), pgx_i_bits(m[1]));
    pgx_i_put(&p, PGX_REG_MATRIX(3), pgx_i_bits(m[3]));
    pgx_i_put(&p, PGX_REG_MATRIX(4), pgx_i_bits(m[4]));
    pgx_i_put(&p, PGX_REG_MATRIX(6), pgx_i_bits(m[6]));
    pgx_i_put(&p, PGX_REG_MATRIX(7), pgx_i_bits(m[7]));
    pgx_i_put(&p, PGX_REG_MATRIX(8), pgx_i_bits(m[8]));

    pgx_i_end(p);
    pgx_i.lost &= ~PGX_LOST_ROW;
    matrix_unknown();
}

void pgx_i_whole_matrix(void) {
    const uint32_t* s = &pgx_i.shadow[PGX_REG_MATRIX(0) / 4];
    const bool on = pgx_i.blend_since; /* the original switches the matrix on with every such blend mode */
    pgx_set_matrix((const float[9]){1, 0, pgx_i_float(s[2]), 0, 1, pgx_i_float(s[5]), 0, 0, 1});
    pgx_i_cmd(PGX_REG_MATMULT, on ? 0 : PGX_MATMULT_TRANSLATE); /* writing MM00 has changed it */
}

void pgx_set_matrix_all(const float m[9]) {
    pgx_set_matrix(m);
}

void pgx_set_matrix_translate(float x, float y) {
    if (pgx_i.lost || pgx_i.flags & PGX_DRAW_GRADIENT)
        pgx_i_restore(PGX_LOST_ROW); /* stays as it is */
    uint32_t* p = pgx_i_room(4);
    if (!p)
        return;

    pgx_i_put(&p, PGX_REG_MATRIX(5), pgx_i_bits(-y));
    pgx_i_put(&p, PGX_REG_MATRIX(2), pgx_i_bits(-x));

    pgx_i_end(p);
    matrix_unknown();
}

void pgx_set_matrix_scale(float x, float y, float w, float h, float src_x, float src_y, float src_w, float src_h) {
    const float across = src_w / w, down = src_h / h;
    if (pgx_i.lost || pgx_i.flags & PGX_DRAW_GRADIENT)
        pgx_i_restore(PGX_LOST_ROW); /* stays as it is */
    uint32_t* p = pgx_i_room(8);
    if (!p)
        return;

    pgx_i_put(&p, PGX_REG_MATRIX(5), pgx_i_bits(src_y - y * down));
    pgx_i_put(&p, PGX_REG_MATRIX(2), pgx_i_bits(src_x - x * across));
    pgx_i_put(&p, PGX_REG_MATRIX(0), pgx_i_bits(across));
    pgx_i_put(&p, PGX_REG_MATRIX(4), pgx_i_bits(down));

    pgx_i_end(p);
    matrix_unknown();
}

void pgx_set_matmul_ctrl(uint32_t value) {
    pgx_i_command(PGX_REG_MATMULT, value);
}

void pgx_matmul_bypass(uint32_t enable) {
    pgx_i_command(PGX_REG_MATMULT, enable ? 0x80000000u | PGX_MATMULT_TRANSLATE : 0);
}

static uint32_t tiling(uint32_t bits) {
    pgx_i.flags = (pgx_i.flags & ~PGX_I_TILES_2X2) | bits;
    return bits;
}

uint32_t pgx_enable_tiling(uint32_t enable) {
    return tiling(enable ? PGX_I_TILES : 0);
}

uint32_t pgx_enable_tiling_2x2(uint32_t enable) {
    return tiling(enable ? PGX_I_TILES_2X2 : 0);
}

void pgx_set_gradient_fx(int r, int g, int b, int a, int r_dx, int r_dy, int g_dx, int g_dy, int b_dx, int b_dy,
                         int a_dx, int a_dy) {
    static uint32_t nowhere[24]; /* without room for them in the list; never read */
    uint32_t* p = pgx_i_room(24);
    if (p)
        pgx_i.cl->offset += 24;
    else
        p = nowhere;

    /* the values are also for the functions that move the start of the gradient */
#define VALUE(i, c, reg, v)                                                                                            \
    pgx_i.grad_fx[i][c] = v;                                                                                           \
    pgx_i_put(&p, reg(c), (uint32_t)(v));
#define CHANNEL(c, start, dx, dy)                                                                                      \
    VALUE(0, c, PGX_REG_GRAD_START, start)                                                                             \
    VALUE(1, c, PGX_REG_GRAD_DX, dx)                                                                                   \
    VALUE(2, c, PGX_REG_GRAD_DY, dy)

    CHANNEL(0, r, r_dx, r_dy)
    CHANNEL(1, g, g_dx, g_dy)
    CHANNEL(2, b, b_dx, b_dy)
    CHANNEL(3, a, a_dx, a_dy)
#undef CHANNEL
#undef VALUE

    pgx_i.grad_is_fx = true;
    pgx_i.lost &= ~PGX_LOST_GRAD;
}

/* ------------------------------------------------------------------ programs and constants */
/* what stands in the program memory from now on; the words themselves are in pgx_i.own[] */
PGX_INLINE void program_known(int count, uint32_t address) {
    const uint32_t ones = count > 31 ? ~0u : (1u << count) - 1u, at = address & 31u;
    const uint32_t bits = at ? ones << at | ones >> (32 - at) : ones;

    const uint32_t known = pgx_i.imem_known | (pgx_i.no_plain ? 0 : 1u << PGX_I_PLAIN_AT); /* see pgx_i_own_gone() */
    const uint32_t own = pgx_i.own_words;
    pgx_i.own_words = own | bits;
    pgx_i.own_gone = (pgx_i.own_gone | (own & known)) & ~bits;
    pgx_i.imem_known = 0;
    pgx_i.imem_next = 0;
    if (address > PGX_I_PLAIN_AT || address + (uint32_t)count > PGX_I_PLAIN_AT)
        pgx_i.no_plain = true;
}

/* into the command list and into pgx_i.own[] */
PGX_INLINE uint32_t* program_words(uint32_t* p, const uint32_t* words, int count, uint32_t address) {
    pgx_word *own = &pgx_i.own[address & 31u], *const end = pgx_i.own + 32;
#pragma GCC unroll 1
    for (; count > 0; count--, words += 2, p += 4, own++) {
        const uint32_t low = words[0], high = words[1];
        if (own == end)
            own -= 32;
        p[0] = PGX_REG_IMEM_LOW;
        p[1] = low;
        p[2] = PGX_REG_IMEM_HIGH;
        p[3] = high;
        own->lo = low;
        own->hi = high;
    }

    return p;
}

/* more than fits into the smallest list at once */
static __attribute__((noinline)) void load_long(const uint32_t* words, int count, uint32_t address) {
    uint32_t* p = pgx_i_room(2);
    if (!p)
        return;

    pgx_i_put(&p, PGX_REG_IMEM_ADDR, address);
    pgx_i_end(p);
    for (int done = 0; done < count; done += PGX_I_AT_ONCE) {
        const int n = pgx_i_min(count - done, PGX_I_AT_ONCE);
        p = pgx_i_room(4 * n);
        if (!p)
            return;

        pgx_i_end(program_words(p, words + 2 * done, n, address + (uint32_t)done));
    }

    program_known(count, address);
}

void pgx_load_frag_shader(const uint32_t* words, int count, uint32_t address) {
    if (pgx_i.lost || pgx_i.flags & PGX_DRAW_GRADIENT)
        pgx_i_restore(PGX_LOST_BLEND); /* later its program would be written over this one */
    if (count > PGX_I_AT_ONCE) {
        load_long(words, count, address);
        return;
    }

    count = pgx_i_max(count, 0);
    uint32_t* p = pgx_i_room(2 + 4 * count);
    if (!p)
        return;

    p[0] = PGX_REG_IMEM_ADDR;
    p[1] = address;
    pgx_i_end(program_words(p + 2, words, count, address));
    program_known(count, address);
}

void pgx_load_frag_shader_ptr(const uint32_t* words, int count, uint32_t address, uint32_t codeptr) {
    uint32_t* p;
    if (pgx_i.lost || pgx_i.left || pgx_i.flags & PGX_DRAW_GRADIENT || count < 0 || count > PGX_I_AT_ONCE
        || !(p = pgx_i_room(4 + 4 * count))) {
        pgx_load_frag_shader(words, count, address);
        pgx_set_frag_ptr(codeptr);
        return;
    }

    p[0] = PGX_REG_IMEM_ADDR;
    p[1] = address;
    p = program_words(p + 2, words, count, address);
    p[0] = PGX_REG_CODEPTR;
    p[1] = codeptr;
    pgx_i.prog_const0 |= PGX_RAW_CODE;
    pgx_i_note(PGX_REG_CODEPTR, codeptr);
    pgx_i_end(p + 2);
    program_known(count, address);
}

void pgx_set_frag_ptr(uint32_t codeptr) {
    if (pgx_i.own_words)
        pgx_i_own_back(codeptr);
    pgx_i_command(PGX_REG_CODEPTR, codeptr);
}

void pgx_blender_init(void) {
    static const uint32_t resident[2] = {LO_OUT, HI_END | HI_R0};
    pgx_load_frag_shader(resident, 1, PGX_I_PLAIN_AT);
    pgx_i.no_plain = false;
    pgx_i.own_words &= ~(1u << PGX_I_PLAIN_AT); /* that was not the user */
    pgx_set_rop_blend_mode(1);
}

static void float_constant(uint32_t select, float value) {
    const uint32_t reg[] = {PGX_REG_CONST(4), PGX_REG_CONST(5)}, values[] = {select, pgx_i_bits(value)};
    pgx_i_commands(reg, values, 2);
}

void pgx_set_const_reg_half(uint32_t n, uint32_t part, float value) {
    float_constant((n & 0xffu) | 0x10u << part, value);
}

void pgx_set_const_reg_single(uint32_t n, uint32_t part, float value) {
    float_constant((n & 0xffu) | 0x30u << part, value);
}

/* ------------------------------------------------------------------ output and depth */
void pgx_set_rop_blend_mode(uint32_t value) {
    pgx_i_command(PGX_REG_ROP, value);
}

void pgx_set_rop_const_color(uint32_t rgba) {
    pgx_i_command(PGX_REG_ROP_COLOR, rgba);
}

void pgx_set_rop_dst_color_key(uint32_t rgba) {
    pgx_i_command(PGX_REG_DST_KEY, rgba);
}

void pgx_set_bypass_reg(uint32_t a, uint32_t b) {
    const uint32_t reg[] = {PGX_REG_BYPASS(0), PGX_REG_BYPASS(1)}, value[] = {a, b};
    pgx_i_commands(reg, value, 2);
}

void pgx_set_depth_ctrl(uint32_t value) {
    pgx_i_command(PGX_REG_CODEPTR2, value);
}

void pgx_set_depth_range(float near_, float far_) {
    const uint32_t reg[] = {PGX_REG_DEPTH_RANGE(0), PGX_REG_DEPTH_RANGE(1)},
                   value[] = {pgx_i_bits(near_), pgx_i_bits(far_)};
    pgx_i_commands(reg, value, 2);
}

void pgx_set_depth_imm(uint32_t start_low, uint32_t start_high, uint32_t dx_low, uint32_t dx_high, uint32_t dy_low,
                       uint32_t dy_high) {
    const uint32_t v[6] = {start_low, start_high, dx_low, dx_high, dy_low, dy_high};
    uint32_t* p = pgx_i_room_state(12);
    if (!p) {
        for (int i = 0; i < 6; i++)
            pgx_cl_add_cmd(PGX_REG_DEPTH(i), v[i]);
        return;
    }

    pgx_i_put(&p, PGX_REG_DEPTH(0), v[0]);
    pgx_i_put(&p, PGX_REG_DEPTH(1), v[1]);
    pgx_i_put(&p, PGX_REG_DEPTH(2), v[2]);
    pgx_i_put(&p, PGX_REG_DEPTH(3), v[3]);
    pgx_i_put(&p, PGX_REG_DEPTH(4), v[4]);
    pgx_i_put(&p, PGX_REG_DEPTH(5), v[5]);
    pgx_i_end(p);
}

void pgx_set_interrupt_ctrl(uint32_t value) {
    pgx_i_command(PGX_REG_INTERRUPT, value);
}

void pgx_set_interrupt_ctrl_imm(uint32_t value) {
    pgx_reg_write(PGX_REG_INTERRUPT, value);
}

/* ------------------------------------------------------------------ performance counters */
enum counter_command_e {
    COUNTER_START = 1,
    COUNTER_STOP = 2,
    COUNTER_CLEAR = 4,
    COUNTER_READ = 8
};

static void all_counters(uint32_t command) {
    /* counters in the upper bits, number of the group below */
    static const uint32_t groups[] = {0x1fffc0u, 0x1ffffc1u, 0xc2u, 0x7fc3u, 0x3fffffcdu};
    for (size_t i = 0; i < sizeof groups / sizeof *groups; i++)
        pgx_ocd_write(command, groups[i]);
}

void pgx_ocd_clear(void) {
    all_counters(COUNTER_CLEAR);
}

void pgx_ocd_start(void) {
    all_counters(COUNTER_START);
}

void pgx_ocd_stop(void) {
    all_counters(COUNTER_STOP);
}

void pgx_ocd_write(uint32_t address, uint32_t data) {
    pgx_reg_write(PGX_REG_DEBUG_DATA, data);
    pgx_reg_write(PGX_REG_DEBUG_ADDR, address);
}

uint32_t pgx_ocd_read_hi(void) {
    return pgx_reg_read(PGX_REG_DEBUG_DATA);
}

uint32_t pgx_ocd_read_lo(void) {
    return pgx_reg_read(PGX_REG_DEBUG_ADDR);
}

uint32_t pgx_ocd_read(void) {
    while (pgx_reg_read(PGX_REG_DEBUG_STATUS) == 0) {}
    const uint32_t high = pgx_ocd_read_hi();
    (void)pgx_ocd_read_lo(); /* the block may wait until both words have been read */

    return high;
}

uint32_t pgx_ocd_read_counter(uint32_t n) {
    pgx_ocd_write(COUNTER_READ, n);
    return pgx_ocd_read();
}
