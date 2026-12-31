/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* picogfx: direct access to registers, program memory and the job ring.
 *
 * The original library exports these functions, but none of its headers declares them. They are for programs that go below the
 * usual interface. Unless something else is said, a function writes one or more registers through the bound command list, and
 * the value stays until another function needs the register. Section numbers refer to HARDWARE.md.
 */
#ifndef PGX_RAW_H
#define PGX_RAW_H
#include "pgx.h"
#ifdef __cplusplus
extern "C" {
#endif

/* =============================================================== state of the library */
void *pgx_get_context(void);                            /* internal state of this thread; its layout may change with every version */
void  pgx_set_error(uint32_t error);                    /* add bits to those that pgx_get_error() will return */
void  pgx_reset_error(void);

uint32_t pgx_readHwConfig(void);                        /* CONFIG as read by pgx_init() */
uint32_t pgx_readHwConfigH(void);                       /* CONFIGH, read now */
void     pgx_setLoadCtrlReg(uint32_t value);            /* 0x1f0. Without effect on the known variants */
void     pgx_set_burst_size(uint32_t a, uint32_t b);    /* 0x0d0: a and b from 1 to 16. Without effect on the known variants */

/* =============================================================== clip rectangle */
void pgx_set_clip_temp(int32_t x, int32_t y, uint32_t w, uint32_t h);   /* until pgx_set_clip_pop(), which goes back to the last pgx_set_clip() */
void pgx_set_clip_pop(void);
void pgx_set_clip2(int32_t x, int32_t y, uint32_t w, uint32_t h);       /* second rectangle, for cores that have one: none of the known variants */
uint32_t pgx_supports_clip2(void);

/* =============================================================== coordinates and drawing */
void pgx_set_matrix(const float m[9]);                  /* all three rows, 6.4. The mode of the unit stays as it is, see pgx_set_matmul_ctrl() */
void pgx_set_matrix_all(const float m[9]);              /* the same */
void pgx_set_matrix_translate(float x, float y);        /* the pixel x, y shows the texel 0, 0 */
void pgx_set_matrix_scale(float x, float y, float w, float h, float src_x, float src_y, float src_w, float src_h);
                                                        /* the rectangle x, y, w, h shows the rectangle src_... of the texture */
void pgx_set_matmul_ctrl(uint32_t value);               /* 0x118 */
void pgx_matmul_bypass(void);                           /* texture coordinates are those of the pixel, without the matrix */

/* Order in which pixels are drawn: in blocks instead of rows, which can be faster with turned textures. Return the bits that are
   from now on part of every draw command. 0 switches it off */
uint32_t pgx_enable_tiling(uint32_t enable);
uint32_t pgx_enable_tiling_2x2(uint32_t enable);

/* n corners, x and y being the first two of stride floats each. Edges as in pgx_raster_triangle_f() */
void pgx_raster_triangle_strip_f(const float *corners, int n, int stride);
void pgx_raster_triangle_fan_f(const float *corners, int n, int stride);
void pgx_raster_quad_f_(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3);     /* the same as pgx_raster_quad_f() */

/* start, then the steps in x and y, of each channel; 16.16 */
void pgx_set_gradient_fx(int r, int g, int b, int a, int r_dx, int r_dy, int g_dx, int g_dy, int b_dx, int b_dy, int a_dx, int a_dy);

/* =============================================================== programs and constants */
/* count program words of 64 bits, low half first, to the address in the program memory. The second function sets CODEPTR as well */
void pgx_load_frag_shader(const uint32_t *words, int count, uint32_t address);
void pgx_load_frag_shader_ptr(const uint32_t *words, int count, uint32_t address, uint32_t codeptr);
void pgx_set_frag_ptr(uint32_t codeptr);                /* 0x11c */
void pgx_blender_init(void);                            /* what pgx_init() puts into the program memory, and the blend mode PGX_BL_SRC */

/* A floating-point constant for cores that have such registers: none of the known variants. half: part 0..3 of constant n, single: parts
   n and n + 1 */
void pgx_set_const_reg_half(uint32_t n, uint32_t part, float value);
void pgx_set_const_reg_single(uint32_t n, uint32_t part, float value);

/* =============================================================== output and depth */
void pgx_set_rop_blend_mode(uint32_t value);            /* 0x1d0, 8.1 */
void pgx_set_rop_const_color(uint32_t rgba);            /* 0x1d8 */
void pgx_set_rop_dst_color_key(uint32_t rgba);          /* 0x1d4 */
void pgx_set_bypass_reg(uint32_t a, uint32_t b);        /* 0x138, 0x13c */
/* Depth unit: none of the known variants has one. On cores with vector unit 0x1e0 is the second CODEPTR */
void pgx_set_depth_ctrl(uint32_t value);                /* 0x1e0 */
void pgx_set_depth_range(float near_, float far_);      /* 0x1e4, 0x1e8 */
void pgx_set_depth_imm(uint32_t start_low, uint32_t start_high, uint32_t dx_low, uint32_t dx_high, uint32_t dy_low, uint32_t dy_high);     /* 0x184.. */

/* =============================================================== interrupt and job ring */
void pgx_set_interrupt_ctrl(uint32_t value);            /* 0x0f8, 4.5: 1 = interrupt when the list gets here */
void pgx_set_interrupt_ctrl_imm(uint32_t value);        /* at once, not through the list */

/* The next entry of the ring. The GPU must be finished before pgx_rb_reset(), which begins again with job number 0. */
void pgx_rb_reset(void);
void pgx_rb_inline_cmd(uint32_t reg, uint32_t value);   /* a single command */
void pgx_rb_force_flush(void);                          /* an entry without effect, so that everything before it is fetched */
/* A piece of a command list of so many words, without interrupt. Return the job number, or -1. The data cache is not written back */
int  pgx_rb_submit_cmdlist(const pgx_cmdlist_t *cl, int words);
int  pgx_rb_submit_cmdlist2(uintptr_t address, int words);
void pgx_rb_submit_cl_id(int id);                       /* interrupt after job id, which was submitted without one */

/* =============================================================== performance counters, 4.7
   They exist on cores with debug unit. All of them read 0 on the STM32U5G9, and the read functions wait until the unit answers. */
void     pgx_ocd_clear(void);
void     pgx_ocd_start(void);
void     pgx_ocd_stop(void);
void     pgx_ocd_write(uint32_t address, uint32_t data);
uint32_t pgx_ocd_read(void);
uint32_t pgx_ocd_read_counter(uint32_t n);
uint32_t pgx_ocd_read_hi(void);
uint32_t pgx_ocd_read_lo(void);

#ifdef __cplusplus
}
#endif
#include "pgx_nema_names.h"
#endif
