/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Test pictures. The same source is compiled for picogfx and, for comparison, for the vendor library; hence the
   original names. */
#include "nema_core.h"
#include "nema_font.h"
#include "nema_provisional.h"
#include "nema_transitions.h"
#include "nema_raster.h"
#include "nema_interpolators.h"
#include "test.h"
#include <math.h>
#include <string.h>

uint8_t test_mem[TESTMEM] __attribute__((aligned(1024)));
#define RED   0xff2020e0u
#define GREEN 0xff30c040u
#define BLUE  0xffe06020u
#define HALF  0x8020c0f0u

static uint32_t at(uint32_t a) {
    return a - FB;
}

void test_reset(void) {
    uint32_t *fb = (uint32_t*)test_mem, *a = (uint32_t*)(test_mem + at(SRCA)), *b = (uint32_t*)(test_mem + at(SRCB)),
             *p = (uint32_t*)(test_mem + at(SRCP));
    uint16_t* h = (uint16_t*)(test_mem + at(SRC5));
    for (int y = 0; y < FBH; y++)
        for (int x = 0; x < FBW; x++)
            fb[y * FBW + x] = 0xff000000u | ((x ^ y) & 16 ? 0x504030u : 0x302018u);
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            int d = (x - 32) * (x - 32) + (y - 32) * (y - 32),
                al = d < 400   ? 255
                     : d < 900 ? (900 - d) * 255 / 500
                               : 0,
                i = y * 64 + x;
            uint32_t r = (uint32_t)x * 4, g = (uint32_t)y * 4, bl = (uint32_t)(255 - x * 4);
            if ((x >> 3 ^ y >> 3) & 1)
                bl = 255 - bl;
            /* premultiplied */
            a[i] = (r * (uint32_t)al / 255) | (g * (uint32_t)al / 255) << 8 | (bl * (uint32_t)al / 255) << 16
                   | (uint32_t)al << 24;
            b[i] = r | g << 8 | bl << 16 | 0xff000000u;
            if (x > 40 && y < 20)
                b[i] = 0xffff00ffu;
            test_mem[at(SRCI) + (uint32_t)i] = (uint8_t)(x * 2 + y * 2);
            test_mem[at(SRC8) + (uint32_t)i] = (uint8_t)al;
            h[i] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | bl >> 3);
        }
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 32; x++)
            test_mem[at(SRC4) + (uint32_t)(y * 32 + x)] = (uint8_t)((x * 8 + y * 3) & 0xff);
    for (uint32_t i = 0; i < 256; i++)
        p[(i & 15) << 4 | i >> 4] = 0xff000000u | i | (255 - i) << 8 | (i * 3 & 255) << 16;
    nema_bind_dst_tex(FB, FBW, FBH, NEMA_RGBA8888, -1);
    nema_set_clip(0, 0, FBW, FBH);
    nema_enable_aa(0, 0, 0, 0);
    nema_enable_gradient(0);
    nema_tri_cull(NEMA_CULL_NONE);
    nema_set_const_color(0xffffffffu);
    nema_set_blend_fill(NEMA_BL_SRC);
}

static void srca(int mode) {
    nema_bind_src_tex(SRCA, 64, 64, NEMA_RGBA8888, -1, (nema_tex_mode_t)mode);
}

static void srcb(int mode) {
    nema_bind_src_tex(SRCB, 64, 64, NEMA_RGBA8888, -1, (nema_tex_mode_t)mode);
}

/* ------------------------------------------------------------------ fills */
static void c_clear(void) {
    nema_clear(0xff336699u);
}

static void c_clear_clip(void) {
    nema_set_clip(20, 30, 50, 40);
    nema_clear(GREEN);
}

static void c_rects(void) {
    nema_fill_rect(10, 12, 40, 20, RED);
    nema_fill_rect(-10, 60, 30, 20, GREEN);
    nema_fill_rect(100, 100, 60, 60, BLUE);
    nema_fill_rect(60, 60, 0, 10, RED);
    nema_draw_rect(60, 10, 50, 30, GREEN);
    nema_draw_rect(-5, 90, 30, 30, RED);
    nema_fill_rect(70, 60, 1, 30, RED);
}

static void c_rect_blend(void) {
    nema_set_blend_fill(NEMA_BL_SIMPLE);
    nema_fill_rect(10, 12, 60, 50, HALF);
    nema_fill_rect(40, 40, 60, 50, 0x40ffffffu);
}

static void c_lines(void) {
    for (int i = 0; i < 128; i += 16) {
        nema_draw_line(0, 0, i, 100, RED);
        nema_draw_line(127, 10, 60, i, GREEN);
    }

    nema_draw_line(10, 110, 100, 110, BLUE);
    nema_draw_line(110, 100, 110, 20, BLUE);
    nema_draw_line(5, 5, 5, 5, 0xffffffffu);
}

static void c_lines_aa(void) {
    for (int i = 0; i < 7; i++)
        nema_draw_line_aa(8.0f, 8.5f, 20.0f + 16.0f * (float)i, 118.0f, 1.0f + 0.5f * (float)i, 0xffffffffu);
    nema_draw_line_aa(20, 6, 120, 20, 4, RED);
}

static void c_tri(void) {
    nema_fill_triangle(5, 5, 60, 12, 20, 60, RED);
    nema_fill_triangle_f(70.5f, 8.2f, 120.3f, 30.7f, 80.1f, 60.4f, GREEN);
    nema_fill_triangle(30, 120, 64, 70, 100, 115, BLUE);
}

static void c_tri_aa(void) {
    nema_enable_aa(1, 1, 1, 1);
    c_tri();
}

static void c_quad(void) {
    nema_fill_quad(10, 5, 60, 15, 55, 60, 5, 50, RED);
    nema_fill_quad_f(70.5f, 60.2f, 120.5f, 70.0f, 100.0f, 120.7f, 64.3f, 100.0f, GREEN);
    nema_fill_rect_f(70.25f, 10.5f, 30.5f, 20.25f, BLUE);
}

static void c_quad_aa(void) {
    nema_enable_aa(1, 1, 1, 1);
    c_quad();
}

static void c_cull(void) {
    nema_tri_cull(NEMA_CULL_CW);
    nema_fill_triangle(10, 10, 50, 10, 30, 50, RED);
    nema_fill_triangle(60, 10, 80, 50, 100, 10, GREEN);
    nema_tri_cull(NEMA_CULL_CCW);
    nema_fill_triangle(10, 70, 50, 70, 30, 110, RED);
    nema_fill_triangle(60, 70, 80, 110, 100, 70, GREEN);
}

static void c_circles(void) {
    nema_fill_circle(30, 30, 25, RED);
    nema_fill_circle(80, 20, 3, GREEN);
    nema_fill_circle(100, 20, 1, GREEN);
    nema_draw_circle(90, 80, 30, BLUE);
    nema_draw_circle(30, 90, 8, 0xffffffffu);
    nema_draw_circle(60, 60, 2, 0xffffffffu);
}

static void c_circles_aa(void) {
    nema_fill_circle_aa(30, 30, 25, RED);
    nema_fill_circle_aa(80.5f, 20.5f, 3, GREEN);
    nema_fill_circle_aa(100, 20, 1, GREEN);
    nema_draw_circle_aa(90, 80, 30, 3, BLUE);
    nema_draw_circle_aa(30, 90, 8, 1.5f, 0xffffffffu);
    nema_fill_circle_aa(60.3f, 70.7f, 12.4f, 0xffffffffu);
}

static void c_circle_blend(void) {
    nema_set_blend_fill(NEMA_BL_SIMPLE);
    nema_fill_circle_aa(50, 50, 40, 0x60ffffffu);
    nema_draw_circle_aa(80, 80, 30, 10, 0x800000ffu);
    nema_fill_rounded_rect_aa(70, 5, 50, 40, 12, 0x8000ff00u);
}

static void c_rounded(void) {
    nema_fill_rounded_rect(5, 5, 60, 40, 10, RED);
    nema_draw_rounded_rect(70, 5, 50, 40, 10, 0xffffffffu);
    nema_fill_rounded_rect_aa(5, 55, 60, 40, 12, GREEN);
    nema_draw_rounded_rect_aa(72, 56, 48, 38, 10, 4, BLUE);
    nema_fill_rounded_rect_aa(5.5f, 104.5f, 50, 9, 4.5f, 0xffffffffu);
    nema_fill_rounded_rect_aa(70, 104, 50, 4, 2, 0xffffffffu);
}

static void c_arcs(void) {
    nema_set_raster_color(0xffffffffu);
    nema_raster_stroked_arc_aa(40, 40, 30, 8, 20, 200);
    nema_set_raster_color(RED);
    nema_raster_stroked_arc(90, 40, 20, 6, 270, 350);
    nema_set_raster_color(GREEN);
    nema_raster_stroked_arc_aa_mask(64, 90, 25, 10, 180, 330, 0x05000000u);
    nema_set_raster_color(BLUE);
    nema_raster_stroked_circle(110, 110, 12, 3);
}

static void c_arc_wrap(void) {
    nema_set_raster_color(RED);
    nema_raster_stroked_arc_aa(64, 64, 40, 10, 270, 45);
}

static void c_outline(void) {
    nema_draw_triangle_aa(10, 10, 70, 14, 30, 60, 4, 0xffffffffu);
    nema_draw_quad_aa(70, 60, 120, 70, 110, 120, 60, 110, 5, GREEN);
}

static void c_strip(void) {
    float v[] = {10, 10, 40, 60, 50, 10, 80, 60, 90, 10, 120, 60},
          f[] = {60, 90, 0, 100, 80, 0, 90, 115, 0, 40, 120, 0, 20, 85, 0};
    nema_fill_triangle_strip_f(v, 6, 2, RED);
    nema_fill_triangle_fan_f(f, 5, 3, GREEN);
}

static void c_gradient(void) {
    color_var_t a = {255, 0, 0, 255}, b = {0, 255, 0, 255}, c = {0, 0, 255, 255};
    nema_enable_gradient(1);
    nema_interpolate_rect_colors(10, 10, 60, 40, &a, &b, &c);
    nema_fill_rect(10, 10, 60, 40, 0);
    nema_interpolate_tri_colors(20, 60, 110, 80, 50, 120, &a, &b, &c);
    nema_fill_triangle_f(20, 60, 110, 80, 50, 120, 0);
}

static void c_gradient_clip(void) {
    nema_set_clip(30, 25, 60, 70);
    c_gradient();
}

static void c_gradient_line(void) {
    static const int ends[8][2] = {{26, 0}, {26, 12}, {14, 26}, {0, 26}, {-14, 26}, {-26, 12}, {-26, 0}, {-20, -20}};
    nema_set_clip(6, 6, 116, 116);
    nema_set_gradient(250, 10, 30, 255, -4, 3, 7, 2, 2, 6, 0, 0);
    nema_enable_gradient(1);
    for (int i = 0; i < 16; i++) {
        const int x = 30 + 62 * (i & 1) + 3 * (i >> 1), y = 30 + 62 * (i >> 1 & 1);
        if (i < 8)
            nema_draw_line(x, y, x + ends[i][0], y + ends[i][1], RED);
        else
            nema_draw_line_aa(x - 28, y - 28, x - 28 + 0.5f * ends[i - 8][0], y - 28 + 0.5f * ends[i - 8][1], 1, RED);
    }

    nema_draw_circle(64, 64, 20, RED);
    nema_fill_circle(64, 64, 9, RED);
    nema_fill_circle_aa(112, 64, 14, RED);
    nema_raster_stroked_arc_aa(16, 64, 12, 4, 0, 300);
    nema_enable_gradient(0);
}

static void c_tri_flags(void) {
    static const nema_tri_cull_t flags[4] = {NEMA_CULL_NONE, NEMA_CULL_CW, NEMA_CULL_CCW, NEMA_CULL_ALL};
    for (int i = 0; i < 4; i++) {
        const int x = 64 * (i & 1), y = 64 * (i >> 1);
        nema_tri_cull(flags[i]);
        nema_fill_rect(x + 4, y + 4, 20, 20, RED);
        nema_fill_triangle(x + 30, y + 4, x + 58, y + 4, x + 58, y + 24, GREEN);
        nema_fill_circle(x + 16, y + 44, 12, BLUE);
        nema_draw_line(x + 32, y + 32, x + 60, y + 60, HALF);
    }

    nema_tri_cull(NEMA_CULL_NONE);
}

/* ------------------------------------------------------------------ images */
static void c_blit(void) {
    srcb(0);
    nema_set_blend_blit(NEMA_BL_SRC);
    nema_blit(4, 6);
    nema_blit_rect(90, 4, 20, 90);
    nema_blit_subrect(4, 80, 30, 40, 20, 10);
    nema_blit(100, 100);
    nema_blit(-40, 90);
}

static void c_blit_over(void) {
    srca(0);
    nema_set_blend_blit(NEMA_BL_SRC_OVER);
    nema_blit(4, 6);
    nema_blit(50, 50);
}

static void c_blit_fit(void) {
    srcb(NEMA_FILTER_BL);
    nema_set_blend_blit(NEMA_BL_SRC);
    nema_blit_rect_fit(4, 4, 100, 50);
    nema_blit_subrect_fit(10, 60, 50, 60, 10, 10, 20, 24);
    srcb(0);
    nema_blit_rect_fit(70, 60, 30, 30);
}

static void rot(int k) {
    srcb(0);
    nema_set_blend_blit(NEMA_BL_SRC);
    for (int i = 0; i < 4; i++)
        nema_blit_rotate_partial(4, 6, 50, 30, 4 + (i & 1) * 60, 4 + (i >> 1) * 60, (uint32_t)(4 * k + i));
}

static void c_rot0(void) {
    rot(0);
}

static void c_rot1(void) {
    rot(1);
}

static void c_rot2(void) {
    rot(2);
}

static void c_rot3(void) {
    rot(3);
}

static void c_pivot(void) {
    nema_enable_aa(1, 1, 1, 1);
    srcb(NEMA_FILTER_BL);
    nema_set_blend_blit(NEMA_BL_SRC);
    nema_blit_rotate_pivot(64, 64, 32, 32, 30);
    nema_blit_rotate_pivot(20, 100, 0, 0, -20);
}

static void c_blit_tri(void) {
    srcb(0);
    nema_set_blend_blit(NEMA_BL_SRC);
    nema_blit_tri_fit(10, 10, 0, 100, 20, 1, 90, 70, 2);
    nema_blit_tri_uv(10, 60, 1, 60, 70, 2, 40, 120, 1.5f, 0, 0, 64, 0, 64, 64);
}

static void c_blit_quad(void) {
    srcb(NEMA_FILTER_BL);
    nema_set_blend_blit(NEMA_BL_SRC);
    nema_blit_quad_fit(20, 10, 70, 5, 100, 60, 5, 70);
    nema_blit_subrect_quad_fit(60, 70, 110, 70, 120, 120, 50, 110, 8, 8, 30, 20);
}

static void c_blit_rounded(void) {
    srcb(0);
    nema_set_blend_blit(NEMA_BL_SRC);
    nema_blit_rounded(20, 20, 16);
}

static void c_wrap(void) {
    static const uint8_t m[4] = {NEMA_TEX_CLAMP, NEMA_TEX_REPEAT, NEMA_TEX_BORDER, NEMA_TEX_MIRROR};
    nema_set_tex_color(0xff00ffffu);
    nema_set_blend_blit(NEMA_BL_SRC);
    for (int i = 0; i < 4; i++) {
        srcb(m[i]);
        nema_blit_subrect((i & 1) * 64, (i >> 1) * 64, 62, 62, 30, 30);
    }
}

static void c_formats(void) {
    nema_set_blend_blit(NEMA_BL_SRC);
    nema_bind_src_tex(SRC5, 64, 64, NEMA_RGB565, -1, 0);
    nema_blit(0, 0);
    nema_bind_src_tex(SRCI, 64, 64, NEMA_L8, -1, 0);
    nema_blit(64, 0);
    nema_set_blend_blit(NEMA_BL_SRC_OVER | NEMA_BLOP_SRC_PREMULT);
    nema_set_tex_color(0xff40e0ffu);
    nema_bind_src_tex(SRC4, 64, 64, NEMA_A4, -1, 0);
    nema_blit(0, 64);
    nema_bind_src_tex(SRC8, 64, 64, NEMA_A8, -1, 0);
    nema_blit(64, 64);
}

static void c_dst565(void) {
    nema_bind_dst_tex(FB, FBW, FBH, NEMA_RGB565, FBW * 4);
    nema_fill_rect(5, 5, 60, 60, 0xff4080c0u);
    srca(0);
    nema_set_blend_blit(NEMA_BL_SRC_OVER);
    nema_blit(20, 20);
}

/* ------------------------------------------------------------------ blend modes */
#define BLEND(name, mode, fx)                                                                                          \
    static void name(void) {                                                                                           \
        fx;                                                                                                            \
        nema_set_blend_blit(mode);                                                                                     \
        nema_blit(4, 4);                                                                                               \
        nema_blit(50, 50);                                                                                             \
    }
BLEND(b_simple, NEMA_BL_SIMPLE, srca(0))
BLEND(b_add, NEMA_BL_ADD, srca(0))
BLEND(b_xor, NEMA_BL_XOR, srca(0))
BLEND(b_dstover, NEMA_BL_DST_OVER, srca(0))
BLEND(b_srcin, NEMA_BL_SRC_IN, srca(0))
BLEND(b_dstout, NEMA_BL_DST_OUT, srca(0))
BLEND(b_atop, NEMA_BL_SRC_ATOP, srca(0))
BLEND(b_mul, nema_blending_mode(NEMA_BF_DESTCOLOR, NEMA_BF_ZERO, 0), srca(0))
BLEND(b_const, nema_blending_mode(NEMA_BF_CONSTCOLOR, NEMA_BF_CONSTALPHA, 0), srca(0);
      nema_set_const_color(0x4080c0ffu))
BLEND(b_recolor, NEMA_BL_SRC_OVER | NEMA_BLOP_RECOLOR, srca(0); nema_set_recolor_color(0x802040ffu))
BLEND(b_lut, NEMA_BL_SRC | NEMA_BLOP_LUT, nema_bind_lut_tex(SRCI, 64, 64, NEMA_L8, -1, 0, SRCP, NEMA_RGBA8888))
BLEND(b_stxy, NEMA_BL_SIMPLE | NEMA_BLOP_STENCIL_XY, srcb(0); nema_bind_tex(NEMA_TEX3, SRC8, 64, 64, NEMA_A8, -1, 0))
BLEND(b_sttx, NEMA_BL_SIMPLE | NEMA_BLOP_STENCIL_TXTY, srcb(0); nema_bind_tex(NEMA_TEX3, SRC8, 64, 64, NEMA_A8, -1, 0))
BLEND(b_noropbl, NEMA_BL_SRC_OVER | NEMA_BLOP_NO_USE_ROPBL, srca(0))
BLEND(b_noropbl_xor, NEMA_BL_XOR | NEMA_BLOP_NO_USE_ROPBL, srca(0))
BLEND(b_noropbl_simple, NEMA_BL_SIMPLE | NEMA_BLOP_NO_USE_ROPBL, srca(0))
BLEND(b_dckey, NEMA_BL_SRC | NEMA_BLOP_DST_CKEY, srcb(0); nema_set_dst_color_key(0x302018u))
BLEND(b_dckeyneg, NEMA_BL_SRC | NEMA_BLOP_DST_CKEY_NEG, srcb(0); nema_set_dst_color_key(0x302018u))
BLEND(b_premult, NEMA_BL_SRC_OVER | NEMA_BLOP_SRC_PREMULT, srca(0))
BLEND(b_moda, NEMA_BL_SIMPLE | NEMA_BLOP_MODULATE_A, srcb(0); nema_set_const_color(0x60ffffffu))
BLEND(b_forcea, NEMA_BL_SIMPLE | NEMA_BLOP_FORCE_A, srca(0); nema_set_const_color(0x60ffffffu))
BLEND(b_modrgb, NEMA_BL_SRC_OVER | NEMA_BLOP_MODULATE_RGB, srca(0); nema_set_const_color(0xff4080ffu))
BLEND(b_modrgba, NEMA_BL_SRC_OVER | NEMA_BLOP_MODULATE_RGB | NEMA_BLOP_MODULATE_A, srca(0);
      nema_set_const_color(0x804080ffu))
BLEND(b_sckey, NEMA_BL_SRC | NEMA_BLOP_SRC_CKEY, srcb(0); nema_set_src_color_key(0xffff00ffu))
BLEND(b_all, NEMA_BL_SRC_OVER | NEMA_BLOP_SRC_CKEY | NEMA_BLOP_MODULATE_A | NEMA_BLOP_SRC_PREMULT, srcb(0);
      nema_set_src_color_key(0xffff00ffu); nema_set_const_color(0x80ffffffu))
BLEND(b_st_mod_pre, NEMA_BL_SRC_OVER | NEMA_BLOP_STENCIL_TXTY | NEMA_BLOP_MODULATE_A | NEMA_BLOP_SRC_PREMULT, srcb(0);
      nema_set_const_color(0xc0ffffffu); nema_bind_tex(NEMA_TEX3, SRC8, 64, 64, NEMA_A8, -1, 0))

static void compose(uint32_t mode) {
    srca(0);
    nema_bind_src2_tex(SRCB, 64, 64, NEMA_RGBA8888, -1, NEMA_TEX_REPEAT);
    nema_set_blend_blit_compose(mode);
    nema_blit(4, 4);
    nema_blit(50, 50);
}

static void b_compose(void) {
    compose(NEMA_BL_SRC_OVER);
}

static void b_compose_simple(void) {
    compose(NEMA_BL_SIMPLE);
}

static void b_compose_mod(void) {
    nema_set_const_color(0x80ffffffu);
    compose(NEMA_BL_SIMPLE | NEMA_BLOP_MODULATE_A);
}

static void b_compose_src(void) {
    compose(NEMA_BL_SRC);
}

static void b_fill_compose(void) {
    nema_bind_src2_tex(SRCB, 64, 64, NEMA_RGBA8888, -1, NEMA_TEX_REPEAT);
    nema_set_blend_fill_compose(NEMA_BL_SIMPLE);
    nema_fill_rect(10, 10, 100, 100, HALF);
}

static void b_fill_stencil(void) {
    nema_bind_tex(NEMA_TEX3, SRC8, 64, 64, NEMA_A8, -1, 0);
    nema_set_blend_fill(NEMA_BL_SIMPLE | NEMA_BLOP_STENCIL_XY);
    nema_fill_rect(0, 0, 64, 64, RED);
}

#define SPARE SRC8 /* 0x6000 bytes for intermediate images, where SRC8 and SRC5 are not needed */

/* one buffer for several tests, as some boards have little memory */
static nema_buffer_t scratch(void) {
    static nema_buffer_t memory;

    if (!memory.base_virt)
        memory = nema_buffer_create(FBW * FBH);

    return memory;
}

/* ------------------------------------------------------------------ transitions */
static void trans(nema_transition_t t, float s) {
    srcb(NEMA_FILTER_BL);
    nema_bind_src2_tex(SRCI, 64, 64, NEMA_L8, -1, NEMA_FILTER_BL);
    nema_transition(t, NEMA_TEX1, NEMA_TEX2, NEMA_BL_SRC, s, 64, 64);
}

#define TRANS(n, t)                                                                                                    \
    static void n(void) {                                                                                              \
        trans(t, 0.3f);                                                                                                \
    }
TRANS(t_lh, NEMA_TRANS_LINEAR_H)
TRANS(t_lv, NEMA_TRANS_LINEAR_V)
TRANS(t_ch, NEMA_TRANS_CUBE_H)
TRANS(t_cv, NEMA_TRANS_CUBE_V)
TRANS(t_ih, NEMA_TRANS_INNERCUBE_H)
TRANS(t_iv, NEMA_TRANS_INNERCUBE_V)
TRANS(t_sh, NEMA_TRANS_STACK_H)
TRANS(t_sv, NEMA_TRANS_STACK_V)
TRANS(t_fade, NEMA_TRANS_FADE)
TRANS(t_zoom, NEMA_TRANS_FADE_ZOOM)

/* ------------------------------------------------------------------ text: a font with 95 made-up glyphs of 5 x 7
   pixels */
static nema_glyph_t glyphs[96];
static nema_font_range_t ranges[2];
static nema_kern_pair_t kern[1] = {{'A', -2}};
static uint8_t bitmaps[96 * 7 * 5] __attribute__((aligned(16)));

static nema_font_t* make_font(int bpp) {
    static union {
        nema_font_t f;
        uint32_t w[sizeof(nema_font_t) / 4];
    } u;

    int stride = (5 * bpp + 7) / 8, n = 0;
    memset(bitmaps, 0, sizeof bitmaps);
    for (int c = 0; c < 96; c++) {
        nema_glyph_t g = {(uint32_t)n, (uint8_t)(c ? 5 : 0),    (uint8_t)(6 + (c & 3)), 1, -7,
                          0,           (uint8_t)(c == 'B' - 32)};
        glyphs[c] = g;
        if (!c)
            continue;

        uint32_t s = (uint32_t)c * 0x9e3779b1u;
        for (int y = 0; y < 7; y++)
            for (int x = 0; x < 5; x++)
                if (y == 0 || x == 0 || s >> ((y * 5 + x) % 31) & 1) {
                    int v = (1 << bpp) - 1, bit = x * bpp;
                    bitmaps[n + y * stride + bit / 8] |= (uint8_t)(v << (8 - bpp - bit % 8));
                }
        n += 7 * stride;
    }

    ranges[0].first = 32;
    ranges[0].last = 126;
    ranges[0].glyphs = glyphs;
    ranges[1].first = ranges[1].last = 0;
    ranges[1].glyphs = 0;
    nema_font_t f = {{n, 0, bitmaps, (uintptr_t)bitmaps}, ranges, n, bitmaps, 0, 6, 10, 8, (uint8_t)bpp, kern, 0};
    memcpy(&u, &f, sizeof f);

    return &u.f;
}

static void c_text(void) {
    static const int b[4] = {1, 2, 4, 8};
    for (int i = 0; i < 4; i++) {
        nema_bind_font(make_font(8));
        nema_bind_font(make_font(b[3]));
        nema_print("Hello ABBA", 4, 4 + 30 * i, 120, 20, 0xff00ffffu >> 0, 0);
        break;
    }

    nema_print("second line\nthird one", 4, 30, 120, 40, 0xffffffffu, 0);
    nema_print("translucent", 4, 80, 120, 40, 0x80ffffffu, 0);
}

static void c_text1(void) {
    nema_bind_font(make_font(1));
    nema_print("Mono font 123", 4, 4, 120, 20, 0xffffffffu, 0);
}

static void c_text4(void) {
    nema_bind_font(make_font(4));
    nema_print("4 bits ABC", 4, 4, 120, 20, RED, 0);
}

static void c_text_wrap(void) {
    nema_bind_font(make_font(8));
    nema_print("the quick brown fox jumps over the lazy dog", 4, 4, 70, 110, 0xffffffffu, NEMA_TEXT_WRAP);
}

static void c_text_align(void) {
    nema_bind_font(make_font(8));
    nema_print("right", 4, 4, 120, 20, 0xffffffffu, NEMA_ALIGNX_RIGHT);
    nema_print("centre", 4, 24, 120, 20, 0xffffffffu, NEMA_ALIGNX_CENTER);
    nema_print("down\nhere", 4, 44, 120, 80, RED, NEMA_ALIGNY_BOTTOM);
    nema_print("middle", 60, 44, 60, 80, GREEN, NEMA_ALIGNY_CENTER | NEMA_ALIGNX_CENTER);
}

/* tolerance: 0 = the same as the original library in every pixel. -1 = intended differences, compared with
   test/reference. -2 = the same, and the original crashes. -3 = the original does not have the function. */
#define T(f, t) {#f, f, t}
#ifdef TEST_VG
#include "cases_vg.h"
#include "random_vg.h"
#endif
#include "cases_ext.h"
#include "cases_api.h"
#include "cases_raw.h"
#include "random_calls.h"
const test_case test_cases[] = {T(c_clear, 0),
                                T(c_clear_clip, 0),
                                T(c_rects, 0),
                                T(c_rect_blend, 0),
                                T(c_lines, 0),
                                T(c_lines_aa, 0),
                                T(c_tri, 0),
                                T(c_tri_aa, 0),
                                T(c_quad, 0),
                                T(c_quad_aa, 0),
                                T(c_cull, 0),
                                T(c_circles, 0),
                                T(c_circles_aa, 0),
                                T(c_circle_blend, 0),
                                T(c_rounded, 0),
                                T(c_arcs, 0),
                                T(c_arc_wrap, 0),
                                T(c_outline, 0),
                                T(c_strip, 0),
                                T(c_gradient, 0),
                                T(c_gradient_clip, 0),
                                T(c_gradient_line, 0),
                                T(c_tri_flags, 0),
                                T(c_blit, 0),
                                T(c_blit_over, 0),
                                T(c_blit_fit, 0),
                                T(c_rot0, 0),
                                T(c_rot1, 0),
                                T(c_rot2, 0),
                                T(c_rot3, 0),
                                T(c_pivot, 0),
                                T(c_blit_tri, 0),
                                T(c_blit_quad, 0),
                                T(c_blit_rounded, 0),
                                T(c_wrap, 0),
                                T(c_formats, 0),
                                T(c_dst565, 0),
                                T(b_simple, 0),
                                T(b_add, 0),
                                T(b_xor, 0),
                                T(b_dstover, 0),
                                T(b_srcin, 0),
                                T(b_dstout, 0),
                                T(b_atop, 0),
                                T(b_mul, 0),
                                T(b_const, 0),
                                T(b_recolor, 0),
                                T(b_lut, 0),
                                T(b_stxy, 0),
                                T(b_sttx, 0),
                                T(b_noropbl, 0),
                                T(b_noropbl_xor, 0),
                                T(b_noropbl_simple, 0),
                                T(b_dckey, 0),
                                T(b_dckeyneg, 0),
                                T(b_premult, 0),
                                T(b_moda, 0),
                                T(b_forcea, 0),
                                T(b_modrgb, 0),
                                T(b_modrgba, 0),
                                T(b_sckey, 0),
                                T(b_all, 0),
                                T(b_st_mod_pre, 0),
                                T(b_compose, 0),
                                T(b_compose_simple, 0),
                                T(b_compose_mod, 0),
                                T(b_compose_src, 0),
                                T(b_fill_compose, 0),
                                T(b_fill_stencil, 0),
                                T(t_lh, 0),
                                T(t_lv, 0),
                                T(t_ch, 0),
                                T(t_cv, 0),
                                T(t_ih, 0),
                                T(t_iv, 0),
                                T(t_sh, 0),
                                T(t_sv, 0),
                                T(t_fade, 0),
                                T(t_zoom, 0),
                                T(c_text, 0),
                                T(c_text1, 0),
                                T(c_text4, 0),
                                T(c_text_wrap, 0),
                                T(c_text_align, 0),
                                T(e_blur, -3),
                                T(e_copy, -3),
                                T(e_shadow, -3),
                                T(e_patch, -3),
                                T(e_grad, -3),
                                T(e_mesh, -3),
                                T(e_shader, -3),
                                T(e_palette, -3),
                                T(e_clear565, -3),
                                T(e_persp, -3),
                                T(e_filters, -3),
                                T(e_debayer, -3),
                                T(e_tables, -3),
                                T(e_warp, -3),
                                T(a_lists, 0),
                                T(a_raw_commands, 0),
                                T(a_own_memory, 0),
                                T(a_circular, 0),
                                T(a_sectored, 0),
                                T(a_sizes, 0),
                                T(a_dirty_region, 0),
                                T(a_fixed_point, 0),
                                T(a_depth, 0),
                                T(a_overdraw, 0),
                                T(a_hold, 0),
                                T(a_transitions, 0),
                                T(a_quad_matrix, 0),
                                T(a_glyph_numbers, 0),
                                T(a_text_layout, 0),
                                T(r_strip, 0),
                                T(r_matrix, 0),
                                T(r_gradient, 0),
                                T(r_program, 0),
                                T(r_constants, 0),
                                T(r_clip, 0),
                                T(r_values, 0),
                                T(r_ring, 0),
                                T(f_yuv, 0),
                                T(f_kernels, 0),
                                T(f_colours, 0),
                                T(f_wrong, 0),
                                T(f_table, 0),
                                T(f_warp, 0),
                                T(f_sensor, 0),
                                T(f_planes, 0),
#ifdef TEST_VG
#include "cases_vg.inc"
                                T(a_vg_matrix, -1),
                                T(a_vg_accurate_gradient, 1),
                                T(a_vg_stencils, 0),
                                T(a_vg_again, 0),
                                T(a_vg_paint, -2),
                                T(a_vg_values, 0),
                                T(a_vg_clip_buffer, 0),
                                T(r_vg, 0),
                                T(e_exact_stops, -3),
                                T(e_exact_conical, -3),
                                T(e_exact_lines, -3),
                                T(e_isolated, -3),
                                T(e_second, -3),
                                T(e_second_vg, -3),
                                T(e_rings, -3),
                                T(e_exact_paths, -3),
                                T(e_extremes, -3),
                                T(e_radial_units, -3),
                                T(e_raster_font, -3),
#endif
                                {0, 0, 0}};
