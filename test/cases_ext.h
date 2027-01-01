/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Pictures of the functions in pgx_ext.h. There is nothing to compare them with; they are checked by eye and for
   simulator errors. In the vendor's test program they are empty. */
#ifdef PGX_H
#include "pgx_ext.h"
#include "../src/pgx_shader_blur.h"

static void e_blur(void) {
    const pgx_buffer_t memory = scratch();

    pgx_image_t src = {SRCB, 64, 64, -1, PGX_RGBA8888};
    pgx_image_t w = {memory.base_phys, 64, 64, -1, PGX_RGBA8888}, o = {SPARE, 64, 64, -1, PGX_RGBA8888};
    pgx_set_blend_blit(PGX_BL_SRC);
    static const uint8_t level[4] = {1, 2, 3, 5};
    for (int i = 0; i < 4; i++) {
        pgx_image_blur(&o, &w, &src, level[i]);
        pgx_bind_src_tex(o.base, 64, 64, PGX_RGBA8888, -1, 0);
        pgx_blit((i & 1) * 64, (i >> 1) * 64);
    }
}

static void e_copy(void) {
    pgx_image_t f = {FB, 128, 128, -1, PGX_RGBA8888}, s = {SRCB, 64, 64, -1, PGX_RGBA8888};
    static uint16_t small[32 * 32] __attribute__((aligned(16)));
    pgx_image_t t = {(uintptr_t)small, 32, 32, -1, PGX_RGB565};
    pgx_image_scale(&t, &s);
    pgx_image_scale(&f, &t);
    pgx_fill_rect(40, 40, 20, 20, RED);
}

static void e_shadow(void) {
    static pgx_shadow_t a, b, c;
    pgx_shadow_create(&a, 8, 3);
    pgx_shadow_create(&b, 0, 2);
    pgx_shadow_create(&c, 12, 4);
    pgx_shadow_draw(&a, 14, 14, 50, 30, 0xc0000000u);
    pgx_fill_rounded_rect_aa(10, 10, 50, 30, 8, 0xffe0e0e0u);
    pgx_shadow_draw(&b, 80, 14, 30, 30, 0xff000000u);
    pgx_fill_rect(78, 12, 30, 30, GREEN);
    pgx_shadow_draw(&c, 30, 75, 70, 30, 0xff40c0ffu);
    pgx_fill_rounded_rect_aa(30, 75, 70, 30, 12, 0xff202020u);
    pgx_shadow_draw(&c, 5, 60, 8, 8, 0xff4040ffu);
}

static void e_patch(void) {
    srcb(PGX_FILTER_BL);
    pgx_set_blend_blit(PGX_BL_SRC);
    pgx_blit_nine_patch(4, 4, 120, 50, 16, 16, 16, 16);
    pgx_blit_nine_patch(4, 60, 20, 60, 16, 16, 16, 16);
    pgx_blit_nine_patch(40, 60, 80, 64, 0, 8, 8, 0);
}

static void e_grad(void) {
    pgx_fill_rect_hgradient(4, 4, 120, 30, RED, GREEN);
    pgx_clip_push(20, 0, 60, 128);
    pgx_fill_rect_vgradient(4, 40, 120, 40, 0xffffffffu, 0xff000000u);
    pgx_clip_push(30, 90, 200, 20);
    pgx_fill_rect_hgradient(4, 40, 120, 80, BLUE, GREEN);
    pgx_clip_pop();
    pgx_fill_rect(0, 115, 128, 4, RED);
    pgx_clip_pop();
    pgx_fill_rect(0, 122, 128, 4, RED);
    pgx_set_blend_fill(PGX_BL_SRC_OVER);
    pgx_fill_rect_hgradient(4, 60, 120, 10, 0, 0xff0000ffu);
}

static void e_mesh(void) {
    static const pgx_vertex_t v[5] = {
        {10, 10, 1, 0, 0}, {118, 20, 2, 64, 0}, {110, 120, 1.5f, 64, 64}, {20, 100, 1, 0, 64}, {60, 60, 1.3f, 32, 32}};
    static const uint16_t i[12] = {0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4};
    srcb(PGX_FILTER_BL);
    pgx_set_blend_blit(PGX_BL_SRC);
    pgx_blit_mesh(v, i, 4);
}

static void e_shader(void) {
    uint32_t c[4];
    blur3d_constants(c);
    c[2] = 0xffc0ffc0u;
    c[3] = 0x00400040u;
    srcb(0);
    pgx_set_shader(blur3d_code, BLUR3D_WORDS, BLUR3D_CODEPTR, c, PGX_TEX1, PGX_BL_SRC);
    pgx_blit(0, 0);
    pgx_set_blend_blit(PGX_BL_SRC_OVER | PGX_BLOP_MODULATE_RGB);
    pgx_set_const_color(0xff80ff80u);
    pgx_blit(64, 0);
    pgx_set_shader(blur3d_code, BLUR3D_WORDS, BLUR3D_CODEPTR, c, PGX_TEX1, PGX_BL_ADD);
    pgx_blit(30, 60);
    pgx_fill_rounded_rect_aa(70, 70, 40, 40, 10, RED);
}

static void e_clear565(void) {
    nema_bind_dst_tex(FB, 256, FBH, NEMA_RGB565, FBW * 4);
    nema_clear(0xff4080c0u);
    nema_set_clip(20, 20, 60, 60);
    nema_clear(0xffe0a010u);
    nema_set_clip(121, 30, 40, 41);
    nema_clear(0xff20ff40u);
    nema_set_clip(0, 0, FBW, FBH);
    nema_set_blend_fill(NEMA_BL_SRC);
    nema_fill_rect(90, 90, 20, 20, 0xff0000ffu);
    nema_bind_dst_tex(FB, FBW, FBH, NEMA_RGBA8888, -1);
}

static uint32_t pal[256] __attribute__((aligned(16)));

static void e_palette(void) {
    static uint32_t p[256];
    for (uint32_t i = 0; i < 256; i++)
        p[i] = 0xff000000u | i << 16 | (255 - i) << 8 | (i & 32 ? 255 : 0);
    pgx_palette_swizzle(pal, p, 256, 4);
    pgx_bind_lut_tex(SRCI, 64, 64, PGX_L8, -1, 0, (uintptr_t)pal, PGX_RGBA8888);
    pgx_set_blend_blit(PGX_BL_SRC | PGX_BLOP_LUT);
    pgx_blit(0, 0);
    pgx_cl_stats_t s;
    int at = 0;
    pgx_check_t e = pgx_cl_check(pgx_cl_get_bound(), &s, &at);
    pgx_set_blend_fill(PGX_BL_SRC);
    pgx_fill_rect(70, 4, 50, 10, e == PGX_CHECK_GOOD && s.draws == 3 ? GREEN : RED);
    pgx_fill_rect(70, 20, 50, 10,
                  !pgx_format_supported(PGX_L1, PGX_USE_TARGET) && pgx_format_supported(PGX_RGB565, 3) ? GREEN : RED);
}

static void e_persp(void) {
    quad();
    vm[2][0] = 0.004f;
    vm[2][1] = 0.002f;
    nema_vg_path_set_matrix(vp, vm);
    test_vg_error |= pgx_vg_draw_path_perspective(vp, vq);
}
#else
static void e_none(void) {
}

#define e_persp    e_none
#define e_blur     e_none
#define e_copy     e_none
#define e_shadow   e_none
#define e_patch    e_none
#define e_grad     e_none
#define e_mesh     e_none
#define e_shader   e_none
#define e_palette  e_none
#define e_clear565 e_none
#endif
