/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Direct access to registers and program memory. HARDWARE.md chapters 4 to 8. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize ("O3", "no-tree-loop-distribute-patterns", "align-functions=16")
#endif

#include "pgx_internal.h"
#include "pgx_raw.h"

#define TILES     (1u << 30)            /* in DRAW_CMD, 7.1 */
#define TILES_2X2 (3u << 30)

/* ------------------------------------------------------------------ state of the library */
void *pgx_get_context(void) { return &pgx_i; }
void pgx_set_error(uint32_t error) { pgx_i_error(error); }
void pgx_reset_error(void) { (void)pgx_get_error(); }

uint32_t pgx_readHwConfig(void) { return pgx_i_dev.config; }
uint32_t pgx_readHwConfigH(void) { return pgx_reg_read(PGX_REG_CONFIGH); }
void pgx_setLoadCtrlReg(uint32_t value) { pgx_cl_add_cmd(PGX_REG_CONFIG, value); }

void pgx_set_burst_size(uint32_t a, uint32_t b)
{
    a = a < 16 ? a : 0;
    b = b < 16 ? b : 0;
    pgx_cl_add_cmd(PGX_REG_BURST_SIZE, a << 4 | b);
}

/* ------------------------------------------------------------------ clip rectangle */
void pgx_set_clip_temp(int32_t x, int32_t y, uint32_t w, uint32_t h)
{
    int c[4];
    pgx_i_clip_corners(c, x, y, w, h);
    if (pgx_i.lost) pgx_i_restore(PGX_LOST_CLIP);               /* or the next drawing function would undo this */
    pgx_i_clip(c[0], c[1], c[2], c[3]);
}

void pgx_set_clip_pop(void)
{
    pgx_i.lost &= ~PGX_LOST_CLIP;
    pgx_i_clip(pgx_i.clip[0], pgx_i.clip[1], pgx_i.clip[2], pgx_i.clip[3]);
}

void pgx_set_clip2(int32_t x, int32_t y, uint32_t w, uint32_t h)
{
    int c[4];
    pgx_i_clip_corners(c, x, y, w, h);
    pgx_cl_add_cmd(PGX_REG_CLIP2MIN, pgx_i_yx(c[0], c[1]));
    pgx_cl_add_cmd(PGX_REG_CLIP2MAX, pgx_i_yx(c[2], c[3]));
}

uint32_t pgx_supports_clip2(void) { return pgx_reg_read(PGX_REG_CLIP2MAX) != 0; }

/* ------------------------------------------------------------------ matrix */
void pgx_set_matrix(const float m[9])
{
    /* MM02 last of the rows it may change, 6.4 */
    static const uint8_t order[9] = { 2, 5, 0, 1, 3, 4, 6, 7, 8 };
    for (int i = 0; i < 9; i++) pgx_cl_add_cmd(PGX_REG_MATRIX(order[i]), pgx_i_bits(m[order[i]]));
}

void pgx_set_matrix_all(const float m[9]) { pgx_set_matrix(m); }

void pgx_set_matrix_translate(float x, float y)
{
    pgx_cl_add_cmd(PGX_REG_MATRIX(5), pgx_i_bits(-y));
    pgx_cl_add_cmd(PGX_REG_MATRIX(2), pgx_i_bits(-x));
}

void pgx_set_matrix_scale(float x, float y, float w, float h, float src_x, float src_y, float src_w, float src_h)
{
    const float across = src_w / w, down = src_h / h;
    pgx_cl_add_cmd(PGX_REG_MATRIX(5), pgx_i_bits(src_y - y * down));
    pgx_cl_add_cmd(PGX_REG_MATRIX(2), pgx_i_bits(src_x - x * across));
    pgx_cl_add_cmd(PGX_REG_MATRIX(0), pgx_i_bits(across));
    pgx_cl_add_cmd(PGX_REG_MATRIX(4), pgx_i_bits(down));
}

void pgx_set_matmul_ctrl(uint32_t value) { pgx_cl_add_cmd(PGX_REG_MATMULT, value); }
void pgx_matmul_bypass(void) { pgx_cl_add_cmd(PGX_REG_MATMULT, 0x80000000u | PGX_MATMULT_TRANSLATE); }

static uint32_t tiling(uint32_t bits)
{
    pgx_i.flags = (pgx_i.flags & ~TILES_2X2) | bits;
    return bits;
}
uint32_t pgx_enable_tiling(uint32_t enable) { return tiling(enable ? TILES : 0); }
uint32_t pgx_enable_tiling_2x2(uint32_t enable) { return tiling(enable ? TILES_2X2 : 0); }

void pgx_set_gradient_fx(int r, int g, int b, int a, int r_dx, int r_dy, int g_dx, int g_dy, int b_dx, int b_dy, int a_dx, int a_dy)
{
    const uint32_t start[4] = { (uint32_t)r, (uint32_t)g, (uint32_t)b, (uint32_t)a };
    const uint32_t steps[8] = { (uint32_t)r_dx, (uint32_t)r_dy, (uint32_t)g_dx, (uint32_t)g_dy,
                                (uint32_t)b_dx, (uint32_t)b_dy, (uint32_t)a_dx, (uint32_t)a_dy };

    for (uint32_t i = 0; i < 4; i++) pgx_i_cmd(PGX_REG_GRAD_START(i), start[i]);
    for (uint32_t i = 0; i < 8; i++) pgx_i_cmd(PGX_REG_GRAD_DX(0) + 4 * i, steps[i]);

    for (uint32_t c = 0; c < 4; c++) {                          /* for the functions that move the start of the gradient */
        pgx_i.grad[0][c] = (float)(int32_t)start[c] * (1.0f / 65536);
        pgx_i.grad[1][c] = (float)(int32_t)steps[2 * c] * (1.0f / 65536);
        pgx_i.grad[2][c] = (float)(int32_t)steps[2 * c + 1] * (1.0f / 65536);
    }
    pgx_i.lost &= ~PGX_LOST_GRAD;
}

/* ------------------------------------------------------------------ programs and constants */
void pgx_load_frag_shader(const uint32_t *words, int count, uint32_t address)
{
    pgx_cl_add_cmd(PGX_REG_IMEM_ADDR, address);
    for (int i = 0; i < count; i++) {
        pgx_cl_add_cmd(PGX_REG_IMEM_LOW, words[2 * i]);
        pgx_cl_add_cmd(PGX_REG_IMEM_HIGH, words[2 * i + 1]);
    }
}

void pgx_load_frag_shader_ptr(const uint32_t *words, int count, uint32_t address, uint32_t codeptr)
{
    pgx_load_frag_shader(words, count, address);
    pgx_set_frag_ptr(codeptr);
}

void pgx_set_frag_ptr(uint32_t codeptr) { pgx_cl_add_cmd(PGX_REG_CODEPTR, codeptr); }

void pgx_blender_init(void)
{
    static const uint32_t resident[2] = { LO_OUT, HI_END | HI_R0 };
    pgx_load_frag_shader(resident, 1, PGX_I_PLAIN_AT);
    pgx_i.no_plain = false;
    pgx_set_rop_blend_mode(1);
}

static void float_constant(uint32_t select, float value)
{
    pgx_cl_add_cmd(PGX_REG_CONST(4), select);
    pgx_cl_add_cmd(PGX_REG_CONST(5), pgx_i_bits(value));
}
void pgx_set_const_reg_half(uint32_t n, uint32_t part, float value) { float_constant((n & 0xffu) | 0x10u << part, value); }
void pgx_set_const_reg_single(uint32_t n, uint32_t part, float value) { float_constant((n & 0xffu) | 0x30u << part, value); }

/* ------------------------------------------------------------------ output and depth */
void pgx_set_rop_blend_mode(uint32_t value) { pgx_cl_add_cmd(PGX_REG_ROP, value); }
void pgx_set_rop_const_color(uint32_t rgba) { pgx_cl_add_cmd(PGX_REG_ROP_COLOR, rgba); }
void pgx_set_rop_dst_color_key(uint32_t rgba) { pgx_cl_add_cmd(PGX_REG_DST_KEY, rgba); }
void pgx_set_bypass_reg(uint32_t a, uint32_t b)
{
    pgx_cl_add_cmd(PGX_REG_BYPASS(0), a);
    pgx_cl_add_cmd(PGX_REG_BYPASS(1), b);
}

void pgx_set_depth_ctrl(uint32_t value) { pgx_cl_add_cmd(PGX_REG_CODEPTR2, value); }
void pgx_set_depth_range(float near_, float far_)
{
    pgx_cl_add_cmd(PGX_REG_DEPTH_RANGE(0), pgx_i_bits(near_));
    pgx_cl_add_cmd(PGX_REG_DEPTH_RANGE(1), pgx_i_bits(far_));
}
void pgx_set_depth_imm(uint32_t start_low, uint32_t start_high, uint32_t dx_low, uint32_t dx_high, uint32_t dy_low, uint32_t dy_high)
{
    const uint32_t v[6] = { start_low, start_high, dx_low, dx_high, dy_low, dy_high };
    for (int i = 0; i < 6; i++) pgx_cl_add_cmd(PGX_REG_DEPTH(i), v[i]);
}

void pgx_set_interrupt_ctrl(uint32_t value) { pgx_cl_add_cmd(PGX_REG_INTERRUPT, value); }
void pgx_set_interrupt_ctrl_imm(uint32_t value) { pgx_reg_write(PGX_REG_INTERRUPT, value); }

/* ------------------------------------------------------------------ performance counters */
enum counter_command_e { COUNTER_START = 1, COUNTER_STOP = 2, COUNTER_CLEAR = 4, COUNTER_READ = 8 };

static void all_counters(uint32_t command)
{
    static const uint32_t groups[3] = { 0x1fffc0u, 0x1ffffc1u, 0xc2u };         /* counters in the upper bits, number of the group below */
    for (int i = 0; i < 3; i++) pgx_ocd_write(command, groups[i]);
}
void pgx_ocd_clear(void) { all_counters(COUNTER_CLEAR); }
void pgx_ocd_start(void) { all_counters(COUNTER_START); }
void pgx_ocd_stop(void) { all_counters(COUNTER_STOP); }

void pgx_ocd_write(uint32_t address, uint32_t data)
{
    pgx_reg_write(PGX_REG_DEBUG_DATA, data);
    pgx_reg_write(PGX_REG_DEBUG_ADDR, address);
}

uint32_t pgx_ocd_read_hi(void) { return pgx_reg_read(PGX_REG_DEBUG_DATA); }
uint32_t pgx_ocd_read_lo(void) { return pgx_reg_read(PGX_REG_DEBUG_ADDR); }

uint32_t pgx_ocd_read(void)
{
    while (pgx_reg_read(PGX_REG_DEBUG_STATUS) == 0) { }
    return pgx_ocd_read_hi();
}

uint32_t pgx_ocd_read_counter(uint32_t n)
{
    pgx_ocd_write(COUNTER_READ, n);
    return pgx_ocd_read();
}
