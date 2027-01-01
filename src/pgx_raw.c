/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Direct access to registers and program memory. HARDWARE.md chapters 4 to 8. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize("O3", "no-tree-loop-distribute-patterns", "align-functions=16")
#endif

#include "pgx_internal.h"
#include "pgx_raw.h"

#define TILES     (1u << 30) /* in DRAW_CMD, 7.1 */
#define TILES_2X2 (3u << 30)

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
    pgx_cl_add_cmd(PGX_REG_CONFIG, value);
}

void pgx_set_burst_size(uint32_t a, uint32_t b) {
    a = a < 16 ? a : 0;
    b = b < 16 ? b : 0;
    pgx_cl_add_cmd(PGX_REG_BURST_SIZE, a << 4 | b);
}

/* ------------------------------------------------------------------ clip rectangle */
void pgx_set_clip_temp(int32_t x, int32_t y, uint32_t w, uint32_t h) {
    int c[4];
    pgx_i_clip_corners(c, x, y, w, h);
    if (pgx_i.lost)
        pgx_i_restore(PGX_LOST_CLIP); /* or the next drawing function would undo this */
    pgx_i_clip(c[0], c[1], c[2], c[3]);
}

void pgx_set_clip_pop(void) {
    pgx_i.lost &= ~PGX_LOST_CLIP;
    pgx_i_clip(pgx_i.clip[0], pgx_i.clip[1], pgx_i.clip[2], pgx_i.clip[3]);
}

void pgx_set_clip2(int32_t x, int32_t y, uint32_t w, uint32_t h) {
    int c[4];
    pgx_i_clip_corners(c, x, y, w, h);
    pgx_cl_add_cmd(PGX_REG_CLIP2MIN, pgx_i_yx(c[0], c[1]));
    pgx_cl_add_cmd(PGX_REG_CLIP2MAX, pgx_i_yx(c[2], c[3]));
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
    pgx_cl_add_cmd(PGX_REG_MATMULT, value);
}

void pgx_matmul_bypass(uint32_t enable) {
    pgx_cl_add_cmd(PGX_REG_MATMULT, enable ? 0x80000000u | PGX_MATMULT_TRANSLATE : 0);
}

static uint32_t tiling(uint32_t bits) {
    pgx_i.flags = (pgx_i.flags & ~TILES_2X2) | bits;
    return bits;
}

uint32_t pgx_enable_tiling(uint32_t enable) {
    return tiling(enable ? TILES : 0);
}

uint32_t pgx_enable_tiling_2x2(uint32_t enable) {
    return tiling(enable ? TILES_2X2 : 0);
}

void pgx_set_gradient_fx(int r, int g, int b, int a, int r_dx, int r_dy, int g_dx, int g_dy, int b_dx, int b_dy,
                         int a_dx, int a_dy) {
    /* the values are also for the functions that move the start of the gradient */
    uint32_t* p = pgx_i_room(24);

#define CHANNEL(c, start, dx, dy)                                                                                      \
    pgx_i.grad[0][c] = (float)(start) * (1.0f / 65536);                                                                \
    pgx_i.grad[1][c] = (float)(dx) * (1.0f / 65536);                                                                   \
    pgx_i.grad[2][c] = (float)(dy) * (1.0f / 65536);                                                                   \
    if (p) {                                                                                                           \
        pgx_i_put(&p, PGX_REG_GRAD_START(c), (uint32_t)(start));                                                       \
        pgx_i_put(&p, PGX_REG_GRAD_DX(c), (uint32_t)(dx));                                                             \
        pgx_i_put(&p, PGX_REG_GRAD_DY(c), (uint32_t)(dy));                                                             \
    }

    CHANNEL(0, r, r_dx, r_dy)
    CHANNEL(1, g, g_dx, g_dy)
    CHANNEL(2, b, b_dx, b_dy)
    CHANNEL(3, a, a_dx, a_dy)
#undef CHANNEL

    if (p)
        pgx_i_end(p);
    pgx_i.lost &= ~PGX_LOST_GRAD;
}

/* ------------------------------------------------------------------ programs and constants */
void pgx_load_frag_shader(const uint32_t* words, int count, uint32_t address) {
    if (count < 0)
        count = 0;
    pgx_i_restore(PGX_LOST_BLEND); /* later its program would be written over this one */

    uint32_t* p = pgx_i_room(2);
    if (!p)
        return;

    pgx_i_put(&p, PGX_REG_IMEM_ADDR, address);
    for (int i = 0; i < count; i++) {
        if (i % PGX_I_AT_ONCE == 0) {
            pgx_i_end(p);
            p = pgx_i_room(4 * pgx_i_min(count - i, PGX_I_AT_ONCE));
            if (!p)
                return;
        }

        pgx_i_put(&p, PGX_REG_IMEM_LOW, words[2 * i]);
        pgx_i_put(&p, PGX_REG_IMEM_HIGH, words[2 * i + 1]);
    }

    pgx_i_end(p);
    pgx_i.imem_known = 0;
    pgx_i.imem_next = 0;
    if (address > PGX_I_PLAIN_AT || address + (uint32_t)count > PGX_I_PLAIN_AT)
        pgx_i.no_plain = true;
}

void pgx_load_frag_shader_ptr(const uint32_t* words, int count, uint32_t address, uint32_t codeptr) {
    pgx_load_frag_shader(words, count, address);
    pgx_set_frag_ptr(codeptr);
}

void pgx_set_frag_ptr(uint32_t codeptr) {
    pgx_cl_add_cmd(PGX_REG_CODEPTR, codeptr);
}

void pgx_blender_init(void) {
    static const uint32_t resident[2] = {LO_OUT, HI_END | HI_R0};
    pgx_load_frag_shader(resident, 1, PGX_I_PLAIN_AT);
    pgx_i.no_plain = false;
    pgx_set_rop_blend_mode(1);
}

static void float_constant(uint32_t select, float value) {
    pgx_cl_add_cmd(PGX_REG_CONST(4), select);
    pgx_cl_add_cmd(PGX_REG_CONST(5), pgx_i_bits(value));
}

void pgx_set_const_reg_half(uint32_t n, uint32_t part, float value) {
    float_constant((n & 0xffu) | 0x10u << part, value);
}

void pgx_set_const_reg_single(uint32_t n, uint32_t part, float value) {
    float_constant((n & 0xffu) | 0x30u << part, value);
}

/* ------------------------------------------------------------------ output and depth */
void pgx_set_rop_blend_mode(uint32_t value) {
    pgx_cl_add_cmd(PGX_REG_ROP, value);
}

void pgx_set_rop_const_color(uint32_t rgba) {
    pgx_cl_add_cmd(PGX_REG_ROP_COLOR, rgba);
}

void pgx_set_rop_dst_color_key(uint32_t rgba) {
    pgx_cl_add_cmd(PGX_REG_DST_KEY, rgba);
}

void pgx_set_bypass_reg(uint32_t a, uint32_t b) {
    pgx_cl_add_cmd(PGX_REG_BYPASS(0), a);
    pgx_cl_add_cmd(PGX_REG_BYPASS(1), b);
}

void pgx_set_depth_ctrl(uint32_t value) {
    pgx_cl_add_cmd(PGX_REG_CODEPTR2, value);
}

void pgx_set_depth_range(float near_, float far_) {
    pgx_cl_add_cmd(PGX_REG_DEPTH_RANGE(0), pgx_i_bits(near_));
    pgx_cl_add_cmd(PGX_REG_DEPTH_RANGE(1), pgx_i_bits(far_));
}

void pgx_set_depth_imm(uint32_t start_low, uint32_t start_high, uint32_t dx_low, uint32_t dx_high, uint32_t dy_low,
                       uint32_t dy_high) {
    const uint32_t v[6] = {start_low, start_high, dx_low, dx_high, dy_low, dy_high};
    for (int i = 0; i < 6; i++)
        pgx_cl_add_cmd(PGX_REG_DEPTH(i), v[i]);
}

void pgx_set_interrupt_ctrl(uint32_t value) {
    pgx_cl_add_cmd(PGX_REG_INTERRUPT, value);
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
    return pgx_ocd_read_hi();
}

uint32_t pgx_ocd_read_counter(uint32_t n) {
    pgx_ocd_write(COUNTER_READ, n);
    return pgx_ocd_read();
}
