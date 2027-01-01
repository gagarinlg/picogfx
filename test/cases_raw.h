/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Functions that the original library exports without declaring them in a header: pgx_raw.h, pgx_filter.h. Included by
   cases.c. */
#ifdef PGX_H
#include "pgx_raw.h"
#include "pgx_filter.h"
#else
uint32_t nema_readHwConfig(void);
void nema_set_error(uint32_t error);
void nema_set_clip_temp(int32_t x, int32_t y, uint32_t w, uint32_t h);
void nema_set_clip_pop(void);
void nema_set_matrix_all(const float m[9]);
void nema_set_matrix_translate(float x, float y);
void nema_set_matrix_scale(float x, float y, float w, float h, float src_x, float src_y, float src_w, float src_h);
void nema_raster_triangle_strip_f(const float* corners, int n, int stride);
void nema_raster_triangle_fan_f(const float* corners, int n, int stride);
void nema_set_gradient_fx(int r, int g, int b, int a, int r_dx, int r_dy, int g_dx, int g_dy, int b_dx, int b_dy,
                          int a_dx, int a_dy);
void nema_load_frag_shader(const uint32_t* words, int count, uint32_t address);
void nema_set_frag_ptr(uint32_t codeptr);
void nema_blender_init(void);
void nema_set_const_reg_single(uint32_t n, uint32_t part, float value);
void nema_set_rop_blend_mode(uint32_t value);
void nema_set_rop_const_color(uint32_t rgba);
int nema_rb_submit_cmdlist(const nema_cmdlist_t* cl, int words);
void nema_rb_submit_cl_id(int id);
void nema_blit_yuv420_planar(uintptr_t y_plane, uintptr_t u_plane, uintptr_t v_plane, int w, int h, int stride, int x,
                             int y);
void nema_blit_yuv422_planar(uintptr_t y_plane, uintptr_t u_plane, uintptr_t v_plane, int w, int h, int stride, int x,
                             int y);
void nema_blit_yuv444_planar(uintptr_t y_plane, uintptr_t u_plane, uintptr_t v_plane, int w, int h, int stride, int x,
                             int y);
void nema_blit_blur(const uint8_t kernel[9], int x, int y, int w, int h);
void nema_blit_edge(const uint8_t kernel[9], int x, int y, int w, int h);
void nema_blit_mean(int x, int y, int w, int h);
void nema_blit_gauss(int x, int y, int w, int h);
void nema_blit_sharpen_gauss(int x, int y, int w, int h, float strength);
void nema_blit_sharpen_laplace(int x, int y, int w, int h, float strength);
void nema_blit_median(int w, int h);
void nema_blit_contrast_linear(int x, int y, int w, int h, int low, int high);
void nema_blit_color_correction(const uint8_t m[9], int x, int y, int w, int h);
void nema_blit_binary(int x, int y, int w, int h, float threshold);
void nema_blit_rgb_to_ycbcr(int w, int h);
void nema_blit_ycbcr_to_rgb(int w, int h);
void nema_blit_hist_equalization(int w, int h, const int histogram[256]);
void nema_blit_gamma(int w, int h, nema_buffer_t* table);
void nema_blit_warp(uintptr_t map, int w, int h, nema_tex_format_t format, int stride, int x, int y);
void nema_blit_bayer_L8_to_RGB(int w, int h);
void nema_blit_debayer(int w, int h);
void nema_blit_3L8_to_RGB(int w, int h);
void nema_blit_RGB_to_3L8(int w, int h);
#endif

/* ------------------------------------------------------------------ registers */
static const float r_corners[] = {10, 10, 60, 14, 14, 50, 64, 60, 20, 110, 70, 100, 110, 120, 120, 30};

static void r_strip(void) {
    nema_set_blend_fill(NEMA_BL_SIMPLE);
    nema_set_raster_color(HALF);
    nema_raster_triangle_strip_f(r_corners, 7, 2);
    nema_enable_aa(1, 1, 1, 1);
    nema_set_raster_color(0x802020e0u);
    nema_raster_triangle_fan_f(r_corners, 8, 2);
    nema_enable_aa(0, 0, 0, 0);
}

static void r_matrix(void) {
    static const float m[9] = {0.7f, 0.4f, -3, -0.3f, 0.9f, 12, 0.002f, 0.001f, 1};

    srcb(NEMA_FILTER_BL | NEMA_TEX_REPEAT);
    nema_set_blend_blit(NEMA_BL_SRC);
    nema_set_matrix_translate(5, 7);
    nema_raster_rect(5, 7, 50, 50);
    nema_set_matrix_scale(64, 4, 60, 40, 8, 8, 30, 50);
    nema_raster_rect(64, 4, 60, 40);
    nema_set_matrix_all(m);
    nema_raster_rect(4, 62, 120, 62);
}

static void r_gradient(void) {
    nema_set_blend_fill(NEMA_BL_SRC);
    nema_enable_gradient(1);
    nema_set_gradient_fx(10 << 16, 200 << 16, 90 << 16, 255 << 16, 1 << 16, 1 << 15, -(1 << 16), 0, 0, 1 << 16, 0, 0);
    nema_raster_rect(10, 10, 100, 100);
    nema_enable_gradient(0);
}

static void r_program(void) {
    srcb(0);
    nema_set_blend_blit(NEMA_BL_SRC);
    nema_blender_init();
    nema_blit(4, 4);
    nema_set_rop_const_color(0xff808080u);
    nema_set_rop_blend_mode(NEMA_BF_ONE | NEMA_BF_ZERO << 8);
    nema_blit(60, 60);
}

static void r_constants(void) {
    srcb(0);
    nema_set_blend_blit(NEMA_BL_SRC | NEMA_BLOP_MODULATE_RGB);
    nema_set_const_color(0xff4080ffu);
    nema_blit(0, 0);
    nema_cl_add_cmd(0x200, 0xff80ff40u);
    nema_blit(64, 64);
    nema_cl_add_cmd(0x200, 0);
}

static void r_clip(void) {
    nema_set_clip(10, 10, 100, 100);
    nema_set_clip_temp(20, 30, 40, 50);
    nema_fill_rect(0, 0, 128, 128, RED);
    nema_set_clip_pop();
    nema_fill_rect(70, 0, 128, 128, GREEN);
}

static void r_values(void) {
    note_position = 0;
    note(nema_readHwConfig());
    nema_get_error();
    nema_set_error(5);
    note(nema_get_error());
    note(nema_get_error());
}

static void r_ring(void) {
    nema_cmdlist_t* list = nema_cl_get_bound();
    static nema_cmdlist_t own;

    if (!own.bo.base_virt)
        own = nema_cl_create_sized(1024);
    nema_cl_rewind(&own);
    nema_cl_bind(&own);
    nema_bind_dst_tex(FB, FBW, FBH, NEMA_RGBA8888, -1);
    nema_set_clip(0, 0, FBW, FBH);
    nema_set_blend_fill(NEMA_BL_SRC);
    nema_fill_rect(20, 20, 60, 60, RED);
    nema_buffer_flush(&own.bo);

    const int id = nema_rb_submit_cmdlist(&own, own.offset);
    nema_rb_submit_cl_id(id);
    nema_cl_bind(list);
}

#ifdef TEST_VG
void nema_vg_path_get_bbox(NEMA_VG_PATH_HANDLE path, float* x0, float* y0, float* x1, float* y1);

static void r_vg(void) {
    static const uint8_t s[] = {NEMA_VG_PRIM_MOVE, NEMA_VG_PRIM_BEZIER_CUBIC, NEMA_VG_PRIM_ARC, NEMA_VG_PRIM_LINE};
    static const float d[] = {20, 20, 90, -30, 140, 70, 60, 80, 25, 12, 20, 30, 100, 10, 20};
    float box[4] = {0, 0, 0, 0};

    vstart();
    note_position = 0;
    SHAPE(s, d);
    nema_vg_path_get_bbox(vp, &box[0], &box[1], &box[2], &box[3]);
    for (int i = 0; i < 4; i++)
        note((uint32_t)(int)box[i]);
}
#endif

/* ------------------------------------------------------------------ filters */
/* The filters of the original library leave constants behind that spoil what is drawn later with vector paths. */
#define DONE_FILTER nema_cl_add_cmd(0x200, 0)

static void f_source(uint32_t mode) {
    nema_bind_tex(NEMA_TEX1, SRCB, 64, 64, NEMA_RGBA8888, -1, mode);
}

static void f_yuv(void) {
    nema_blit_yuv420_planar(SRCI, SRC8, SRC4, 64, 60, 64, 0, 0);
    nema_blit_yuv422_planar(SRCI, SRC8, SRC4, 64, 32, 64, 64, 0);
    nema_blit_yuv444_planar(SRCI, SRC8, SRC5, 64, 64, -1, 30, 64);
    DONE_FILTER;
}

static void f_kernels(void) {
    static const uint8_t blur[9] = {60, 50, 90, 120, 140, 80, 70, 60, 80},
                         edge[9] = {255, 200, 100, 0, 0, 0, 255, 200, 100};

    f_source(0);
    nema_blit_blur(blur, 0, 0, 62, 62);
    f_source(0);
    nema_blit_edge(edge, 64, 0, 62, 62);
    f_source(0);
    nema_blit_mean(0, 64, 62, 62);
    f_source(0);
    nema_blit_gauss(64, 64, 62, 62);
    DONE_FILTER;
}

static void f_colours(void) {
    static const uint8_t m[9] = {200, 180, 210, 20, 30, 5, 10, 15, 25};

    f_source(0);
    nema_blit_contrast_linear(0, 0, 64, 64, 30, 220);
    f_source(0);
    nema_blit_color_correction(m, 64, 0, 64, 64);
    nema_bind_tex(NEMA_TEX1, SRCI, 64, 64, NEMA_L8, -1, 0);
    nema_blit_binary(32, 64, 64, 64, 100);
    DONE_FILTER;
}

static void f_wrong(void) {
    f_source(0);
    nema_blit_rgb_to_ycbcr(60, 60);
    nema_set_clip(64, 0, 64, 128);
    nema_bind_dst_tex(FB + 64 * 4, 64, FBH, NEMA_RGBA8888, FBW * 4);
    nema_set_clip(0, 0, 64, FBH);
    f_source(0);
    nema_blit_ycbcr_to_rgb(60, 60);
    nema_bind_dst_tex(FB + 64 * FBW * 4, 64, 64, NEMA_RGBA8888, FBW * 4);
    f_source(0);
    nema_blit_sharpen_laplace(4, 4, 50, 50, 1);
    nema_blit_sharpen_gauss(4, 4, 50, 50, 1);
    nema_bind_dst_tex(FB + (64 * FBW + 64) * 4, 64, 64, NEMA_RGBA8888, FBW * 4);
    f_source(0);
    nema_blit_median(60, 60);
    nema_bind_dst_tex(FB, FBW, FBH, NEMA_RGBA8888, -1);
    DONE_FILTER;
}

static void f_table(void) {
    static int histogram[256];
    static nema_buffer_t table;

    for (int i = 0; i < 256; i++)
        histogram[i] = i * i / 255;
    if (!table.base_virt)
        table = nema_buffer_create(4096);
    f_source(0);
    nema_blit_hist_equalization(64, 64, histogram);
    nema_bind_dst_tex(FB + 64 * 4, 64, FBH, NEMA_RGBA8888, FBW * 4);
    nema_set_clip(0, 0, 64, FBH);
    f_source(0);
    nema_blit_gamma(64, 64, &table);
    nema_bind_dst_tex(FB, FBW, FBH, NEMA_RGBA8888, -1);
    DONE_FILTER;
}

static void f_warp(void) {
    uint32_t* map = (uint32_t*)(test_mem + (SPARE - FB));

    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
            map[y * 64 + x] = (uint32_t)(x * 8 + (y * y >> 5)) | (uint32_t)(y * 8 + (x * (64 - x) >> 5)) << 16;
    f_source(NEMA_FILTER_BL);
    nema_blit_warp(SPARE, 64, 64, NEMA_RGBA8888, -1, 30, 30);
    DONE_FILTER;
}

static void f_sensor(void) {
    nema_bind_tex(NEMA_TEX3, SRCI, 64, 64, NEMA_L8, -1, 0);
    nema_blit_bayer_L8_to_RGB(32, 32);
    nema_bind_dst_tex(FB + 64 * FBW * 4, 64, 64, NEMA_RGBA8888, FBW * 4);
    nema_set_clip(0, 0, 64, 64);
    f_source(0);
    nema_set_raster_color(0); /* the program adds it, also in the original library */
    nema_blit_debayer(60, 60);
    nema_bind_dst_tex(FB, FBW, FBH, NEMA_RGBA8888, -1);
    DONE_FILTER;
}

static void f_planes(void) {
    nema_bind_tex(NEMA_TEX0, SRCB, 64, 64, NEMA_RGBA8888, -1, 0);
    for (uint32_t i = 0; i < 3; i++)
        nema_bind_tex((nema_tex_t)(NEMA_TEX1 + i), SPARE + i * 0x1000, 64, 64, NEMA_L8, -1, 0);
    nema_blit_RGB_to_3L8(64, 64);

    /* back again, with the colours in another order */
    static const uint32_t plane[4] = {1, 2, 0, 0};
    for (uint32_t i = 0; i < 4; i++)
        if (i != 2)
            nema_bind_tex((nema_tex_t)(NEMA_TEX0 + i), SPARE + plane[i] * 0x1000, 64, 64, NEMA_L8, -1, 0);
    nema_bind_tex(NEMA_TEX2, FB + 20 * FBW * 4, 64, 64, NEMA_RGBA8888, FBW * 4, 0);
    nema_blit_3L8_to_RGB(64, 64);
    DONE_FILTER;
}

/* ------------------------------------------------------------------ the functions of pgx_ext.h that replace the wrong
   ones */
#ifdef PGX_H
static pgx_image_t part(int x, int y) {
    return (pgx_image_t){FB + (uint32_t)(y * FBW + x) * 4, 64, 64, FBW * 4, PGX_RGBA8888};
}

static void e_filters(void) {
    const pgx_image_t src = {SRCB, 64, 64, -1, PGX_RGBA8888}, tmp = {SPARE, 64, 64, -1, PGX_RGBA8888};
    pgx_image_t place[4];

    for (int i = 0; i < 4; i++)
        place[i] = part((i & 1) * 64, (i >> 1) * 64);
    pgx_image_rgb_to_ycbcr(&tmp, &src);
    pgx_image_ycbcr_to_rgb(&place[0], &tmp);
    pgx_image_sharpen(&place[1], &src, PGX_SHARPEN_GAUSS, 1);
    pgx_image_sharpen(&place[2], &src, PGX_SHARPEN_LAPLACE, 0.5f);
    pgx_image_median(&place[3], &tmp, &src);
}

static void e_debayer(void) {
    static const uint8_t channel[4] = {2, 1, 1, 0}; /* blue, green over green, red */
    const uint8_t* rgba = test_mem + (SRCB - FB);
    uint8_t* sensor = test_mem + (SPARE - FB);

    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
            sensor[y * 64 + x] = rgba[(y * 64 + x) * 4 + channel[(y & 1) * 2 + (x & 1)]];

    const pgx_image_t src = {SPARE, 64, 64, -1, PGX_L8}, tmp = {SPARE + 0x1000, 64, 64, -1, PGX_RGBA8888},
                      dst = part(32, 32);
    pgx_image_debayer(&dst, &tmp, &src);
}

static void e_tables(void) {
    static pgx_buffer_t table[3];
    static int histogram[256];
    const pgx_image_t src = {SRCB, 64, 64, -1, PGX_RGBA8888};
    uint8_t values[256];

    for (int i = 0; i < 256; i++)
        histogram[i] = i * i / 255;
    for (int i = 0; i < 3; i++) {
        const pgx_image_t dst = part((i & 1) * 64, (i >> 1) * 64);

        if (!table[i].base_virt)
            table[i] = pgx_buffer_create(256);
        if (i == 0)
            pgx_table_gamma(values, 2.2f);
        else if (i == 1)
            pgx_table_contrast(values, 60, 180);
        else
            pgx_table_equalize(values, histogram);
        pgx_table_store(&table[i], values);
        pgx_image_table(&dst, &src, &table[i]);
    }
}

static void e_warp(void) {
    const pgx_image_t src = {SRCB, 64, 64, -1, PGX_RGBA8888}, map = {SPARE, 64, 64, -1, PGX_RGBA8888},
                      dst = part(32, 32);
    uint32_t* to = (uint32_t*)(test_mem + (SPARE - FB));

    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++)
            to[y * 64 + x] = (uint32_t)(x * 8 + (y * y >> 4)) | (uint32_t)(y * 8 + (x * (64 - x) >> 3)) << 16;
    pgx_image_warp(&dst, &src, &map, PGX_FILTER_BL);
}

#ifdef TEST_VG
static void e_exact_stops(void) {
    static const float stops[4] = {0.1f, 0.25f, 0.3f, 0.95f};
    static const pgx_color_var_t colors[4] = {
        {255, 0, 0, 255}, {0, 255, 0, 255}, {20, 20, 255, 255}, {255, 255, 0, 128}};

    linear(12, 12, 100, 60, PGX_TEX_CLAMP);
    pgx_vg_grad_set_exact(vg, 4, stops, colors);
    draw();
}

static void e_exact_conical(void) {
    ramp();
    pgx_vg_paint_set_type(vq, PGX_VG_PAINT_GRAD_CONICAL);
    pgx_vg_paint_set_grad_conical_exact(vq, vg, 64, 64, PGX_TEX_CLAMP);
    draw();
}

/* left: like the original, right: the second function with its own name */
static void e_second(void) {
    for (int i = 0; i < 2; i++) {
        const float x = (float)(64 * i);
        if (i)
            pgx_hide_triangles(PGX_CULL_CCW);
        pgx_fill_triangle_f(x + 2, 2, x + 20, 2, x + 2, 20, RED);
        pgx_fill_triangle_f(x + 40, 2, x + 22, 2, x + 40, 20, GREEN); /* the other direction */
        pgx_hide_triangles(PGX_CULL_NONE);

        if (i)
            pgx_stroke_rounded_rect_aa(x + 4, 24, 50, 18, 6, 3, 0xffffffffu);
        else
            pgx_draw_rounded_rect_aa(x + 4, 24, 50, 18, 6, 3, 0xffffffffu);

        pgx_set_gradient(255, 0, 0, 255, -5, 0, 5, 0, 0, 0, 0, 0);
        pgx_set_clip(64 * i + 20, 46, 40, 16);
        if (i)
            pgx_enable_anchored_gradient(1);
        else
            pgx_enable_gradient(1);
        pgx_fill_rect(64 * i + 4, 46, 50, 16, 0);
        pgx_enable_gradient(0);
        pgx_set_clip(0, 0, FBW, FBH);

        srcb(0);
        pgx_set_const_color(0x80ff80ffu);
        const uint32_t mode = PGX_BL_SIMPLE | PGX_BLOP_MODULATE_RGB | PGX_BLOP_MODULATE_A | PGX_BLOP_SRC_PREMULT;
        if (i)
            pgx_set_blend_complete(mode, PGX_TEX0, PGX_TEX1, PGX_NOTEX);
        else
            pgx_set_blend(mode, PGX_TEX0, PGX_TEX1, PGX_NOTEX);
        pgx_blit_rect_fit(64 * i + 4, 66, 50, 20);

        pgx_set_blend(PGX_BL_SRC, PGX_TEX0, PGX_TEX1, PGX_NOTEX);
        if (i)
            pgx_interpolate_texture(x, 90, 1, 0, 0, x + 60, 90, 1, 1, 0, x, 126, 1, 0, 1, 64, 64);
        else
            pgx_interpolate_tx_ty(x, 90, 1, 0, 0, x + 60, 90, 1, 64, 0, x, 126, 1, 0, 64, 64, 64);
        pgx_raster_triangle_f(x, 90, x + 60, 90, x, 126);
        pgx_set_blend_fill(PGX_BL_SRC);
    }

    static const int ids[] = {1, 2, 3, 40, 41, 94};
    int w = 0, h = 0;
    pgx_bind_font(make_font(8));
    pgx_string_indexed_size(ids, 6, &w, &h);
    pgx_fill_rect(70, 110, w, h, BLUE);
}

/* The mask acts on shapes without stencil as well; a ring with a matrix. */
static void e_second_vg(void) {
    vstart();
    mask_on(0);
    pgx_vg_masking_all(1);
    pgx_vg_draw_rect(10, 10, 40, 30, vm, vq);
    pgx_vg_draw_circle(80, 30, 20, vm, vq);
    DONE;
    pgx_vg_masking_all(0);

    pgx_matrix3x3_t m;
    pgx_mat3x3_load_identity(m);
    pgx_mat3x3_scale(m, 1.5f, 0.6f);
    pgx_mat3x3_rotate(m, 20);
    pgx_mat3x3_translate(m, 10, 40);
    pgx_vg_stroke_set_width(9);
    pgx_vg_draw_ring_transformed(50, 60, 20, 0, 200, m, vq);
    DONE;
}

/* Rings that are closed, scaled, masked or only moved; the caps belong to their ends. */
static void e_rings(void) {
    vstart();
    pgx_vg_stroke_set_width(8);
    pgx_vg_stroke_set_cap_style(PGX_VG_CAP_ROUND, PGX_VG_CAP_ROUND);

    for (int i = 0; i < 6; i++) {
        pgx_mat3x3_load_identity(vm);
        if (i & 1)
            pgx_mat3x3_scale(vm, 1.2f, 0.9f);
        pgx_mat3x3_translate(vm, (float)(22 + 40 * (i % 3)), (float)(22 + 44 * (i / 3)));
        pgx_vg_draw_ring_transformed(0, 0, 14, i < 2 ? 0 : 370, i < 2 ? 200 : i < 4 ? 730 : 500, vm, vq);
        DONE;
    }

    mask_on(0);
    pgx_vg_set_mask_translation(0, 88);
    pgx_vg_masking_all(1);
    pgx_vg_draw_ring(40, 108, 14, 0, 360, vq);
    pgx_vg_masking_all(0);
    DONE;
}

static void e_exact_paths(void) {
    pgx_vg_set_exact_paths(1);
    v_arcs_turned();
    vstart();
    pgx_vg_set_fill_rule(PGX_VG_STROKE);
    static const uint8_t s[] = {1, 2, 2, 0, 1, 2, 2, 0};
    static const float d[] = {10, 60, 30, 60, 20, 80, 90, 60, 115, 60, 100, 80};
    pgx_vg_stroke_set_width(6);
    pgx_vg_stroke_set_join_style(PGX_VG_JOIN_MITER);
    SHAPE(s, d);
    draw();
    pgx_vg_set_exact_paths(0);
}

/* The radial mode belongs to one texture: texels of the others are read at the plain coordinates. From left to right:
   read before the program from texture 1 and 2, in the program from texture 1 and 2; above texture 1 is radial, below
   it is texture 2. */
static void e_radial_units(void) {
    static const uint32_t start[4] = {0x141f8000u, 0x141f8800u, 0x141f0000u, 0x141f0000u};
    pgx_cl_add_cmd(0x118, 0);
    static const float m[9] = {1, 0, -40, 0, 1, -50, 0, 0, 1};
    for (uint32_t i = 0; i < 9; i++) {
        union {
            float f;
            uint32_t u;
        } x = {m[i]};

        pgx_cl_add_cmd(0x160 + 4 * i, x.u);
    }

    for (uint32_t i = 0; i < 8; i++) {
        const uint32_t radial = i < 4 ? 1 : 2;
        for (uint32_t t = 1; t < 3; t++) {
            pgx_cl_add_cmd(16 * t, SRCB);
            pgx_cl_add_cmd(16 * t + 4, 0x01000100u | (t == radial ? 0x800000u : 0));
            pgx_cl_add_cmd(16 * t + 8, 0x00400040u);
        }

        const bool read = (i & 2) != 0;
        pgx_cl_add_cmd(0xc4, 0);
        if (read) {
            pgx_cl_add_cmd(0xc8, 0x000c0001u | (1 + (i & 1)) << 7 | 8u | 1u << 12);
            pgx_cl_add_cmd(0xcc, 0);
        }

        pgx_cl_add_cmd(0xc8, 0x000c0002u);
        pgx_cl_add_cmd(0xcc, 0x80000009u);
        pgx_cl_add_cmd(0x1d0, 1);
        pgx_cl_add_cmd(0x11c, start[i & 3]);
        pgx_cl_add_cmd(0x104, (4 + 64 * (i >> 2)) << 16 | (32 * (i & 3)));
        pgx_cl_add_cmd(0x108, (60 + 64 * (i >> 2)) << 16 | (32 * (i & 3) + 30));
        pgx_cl_add_cmd(0xff000100u, 2);
    }
}

/* Glyphs with smooth edges on every core, above the ones of the original function */
static void e_raster_font(void) {
    static pgx_font_t* fonts[2]; /* the GPU needs them until it has finished, so they are freed by the next run */
    vstart();
    pgx_vg_bind_font(&vfont);
    for (int i = 0; i < 2; i++) {
        pgx_vg_destroy_raster_font(fonts[i]);
        fonts[i] = i ? pgx_vg_generate_raster_font(60, 0) : pgx_vg_generate_raster_font_exact(60, 0);
        pgx_bind_font(fonts[i]);
        pgx_print("AB", 5, 2 + 62 * i, 118, 60, 0xff00ffffu, 0);
    }

    DONE;
}

/* Input that once did not come to an end or drew nonsense: numbers that are too large, dashes that are too short, a
   file with text but no font, thin lines and text with the exact lines, a pattern of one length around a file. */
static void e_extremes(void) {
    static const uint8_t line[] = {1, 2}, arc[] = {1, 0x29};
    static const float far[] = {5, 10, 1e8f, 10}, flat[] = {10, 20, 1e25f, 1e25f, 0, 60, 20};
    static const float normal[] = {5, 30, 120, 30}, thin[] = {5, 40.5f, 120, 40.5f};
    static const float pattern[] = {10, 5}, fine[] = {1e-6f, 1e-6f}, one[] = {20};

    vstart();
    pgx_vg_handle_large_coords(1, 1);
    pgx_vg_enable_radial_gradients(1);
    pgx_vg_set_fill_rule(PGX_VG_STROKE);
    pgx_vg_stroke_set_width(4);
    pgx_vg_stroke_set_dash_pattern(pattern, 2);
    SHAPE(line, far);
    draw();
    SHAPE(arc, flat);
    draw();
    pgx_vg_stroke_set_dash_phase(5e7f);
    SHAPE(line, normal);
    draw();
    pgx_vg_stroke_set_dash_phase(0);

    pgx_mat3x3_translate(vm, 0, 20);
    pgx_vg_path_set_matrix(vp, vm);
    pgx_vg_stroke_set_dash_pattern(fine, 2);
    draw();

    pgx_mat3x3_load_identity(vm);
    pgx_vg_path_set_matrix(vp, vm);
    pgx_vg_stroke_set_dash_pattern(one, 1);
    pgx_vg_bind_font(0);
    pgx_vg_get_error();
    pgx_vg_draw_tsvg_isolated(tsvg_data);
    if (!(pgx_vg_get_error() & PGX_VG_ERR_NO_BOUND_FONT))
        test_vg_error |= PGX_VG_ERR_NO_BOUND_FONT;

    pgx_vg_set_fill_rule(PGX_VG_STROKE);
    pgx_mat3x3_translate(vm, 0, 80);
    pgx_vg_path_set_matrix(vp, vm);
    draw();
    pgx_vg_stroke_set_dash_pattern(0, 0);
    pgx_mat3x3_load_identity(vm);
    pgx_vg_path_set_matrix(vp, vm);

    pgx_vg_set_exact_thin_lines(1);
    pgx_vg_paint_set_paint_color(vq, 0xffffffffu);
    pgx_vg_stroke_set_width(0.3f);
    SHAPE(line, thin);
    draw();
    pgx_vg_bind_font(&vfont);
    pgx_vg_set_font_size(24);
    pgx_vg_stroke_set_width(1);
    pgx_vg_print(vq, "AB", 60, 90, 60, 40, 0, 0);
    DONE;
    pgx_vg_set_exact_thin_lines(0);
    pgx_vg_enable_radial_gradients(0);
    pgx_vg_handle_large_coords(0, 0);
}

static void e_exact_lines(void) {
    static const uint8_t s[] = {1, 2, 2, 2};
    static const float d[] = {10, 10, 60, 100, 110, 10, 20, 70};

    vstart();
    pgx_vg_set_fill_rule(PGX_VG_STROKE);
    pgx_vg_stroke_set_width(1);
    pgx_vg_paint_set_paint_color(vq, 0x80ffffffu);
    SHAPE(s, d);
    pgx_vg_set_exact_thin_lines(1);
    draw();
    pgx_vg_set_exact_thin_lines(0);
}

static void e_isolated(void) {
    vstart();
    pgx_vg_bind_font(&vfont);
    pgx_vg_enable_radial_gradients(1);
    pgx_vg_draw_tsvg_isolated(tsvg_data);
    pgx_vg_enable_radial_gradients(0);
    DONE;
}
#endif
#else
#define e_exact_stops   e_none
#define e_exact_conical e_none
#define e_exact_lines   e_none
#define e_second        e_none
#define e_rings         e_none
#define e_exact_paths   e_none
#define e_extremes      e_none
#define e_radial_units  e_none
#define e_raster_font   e_none
#define e_second_vg     e_none
#define e_isolated      e_none
#define e_warp          e_none
#define e_filters       e_none
#define e_debayer       e_none
#define e_tables        e_none
#endif
