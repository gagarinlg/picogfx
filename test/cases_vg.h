/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Pictures of the vector part, included by cases.c. The font of the tests is made of simple shapes. */
#include "nema_vg.h"
#include "nema_vg_font.h"
#include "nema_vg_tsvg.h"
#include "tsvg_data.h"
static NEMA_VG_PATH_HANDLE vp;
static NEMA_VG_PAINT_HANDLE vq;
static NEMA_VG_GRAD_HANDLE vg;
static nema_matrix3x3_t vm;
uint32_t test_vg_error;
#define SHAPE(s, d) nema_vg_path_set_shape(vp, sizeof s, s, sizeof d / 4, d)
#define DONE        test_vg_error |= nema_vg_get_error()

static void vstart(void) {
    if (!vp) {
        nema_vg_init(FBW, FBH);
        vp = nema_vg_path_create();
        vq = nema_vg_paint_create();
        vg = nema_vg_grad_create();
    }

    nema_vg_path_clear(vp);
    nema_vg_paint_clear(vq);
    nema_vg_paint_set_type(vq, NEMA_VG_PAINT_COLOR);
    nema_vg_paint_set_paint_color(vq, 0xff00ffffu);
    nema_vg_set_fill_rule(NEMA_VG_FILL_NON_ZERO);
    nema_vg_reset_global_matrix();
    nema_vg_set_quality(NEMA_VG_QUALITY_BETTER);
    nema_vg_stroke_set_width(1);
    nema_vg_stroke_set_cap_style(0, 0);
    nema_vg_stroke_set_join_style(0);
    nema_vg_stroke_set_miter_limit(4);
    nema_vg_stroke_set_dash_pattern(0, 0);
    nema_vg_set_blend(NEMA_BL_SRC_OVER | NEMA_BLOP_SRC_PREMULT);
    nema_mat3x3_load_identity(vm);
}

static const uint8_t quad_s[] = {1, 2, 2, 2, 0};
static const float quad_d[] = {10, 10, 100, 20, 80, 90, 30, 70};

static void quad(void) {
    vstart();
    SHAPE(quad_s, quad_d);
}

static void draw(void) {
    nema_vg_draw_path(vp, vq);
    DONE;
}

static void v_fill(void) {
    quad();
    draw();
}

static void v_matrix(void) {
    quad();
    nema_mat3x3_translate(vm, 100, 10);
    nema_mat3x3_rotate(vm, 60);
    nema_mat3x3_scale(vm, 0.8f, 1.1f);
    nema_vg_path_set_matrix(vp, vm);
    draw();
}

static void v_persp(void) {
    quad();
    vm[2][0] = 0.004f;
    vm[2][1] = 0.002f;
    nema_vg_path_set_matrix(vp, vm);
    draw();
}

static void v_polygon(void) {
    static const uint8_t s[] = {1, NEMA_VG_PRIM_POLYGON};
    static const float d[] = {10, 10, 6, 100, 20, 80, 90, 30, 70};
    vstart();
    SHAPE(s, d);
    draw();
}

static void v_polyrel(void) {
    static const uint8_t s[] = {1, NEMA_VG_PRIM_POLYLINE_REL, 0};
    static const float d[] = {10, 10, 6, 90, 10, -20, 70, -50, -20};
    vstart();
    SHAPE(s, d);
    draw();
}

static void v_arcs(void) {
    static const uint8_t s[] = {1, NEMA_VG_PRIM_SCWARC, 0, 1, NEMA_VG_PRIM_LCCWARC, 0};
    static const float d[] = {20, 40, 20, 20, 0, 60, 40, 60, 90, 25, 15, 30, 90, 90};
    vstart();
    SHAPE(s, d);
    draw();
}

static void v_curves(void) {
    static const uint8_t s[] = {1, 6, 8, 0};
    static const float d[] = {10, 60, 20, 0, 60, 0, 64, 60, 110, 120, 118, 60};
    vstart();
    SHAPE(s, d);
    draw();
}

static void v_quads(void) {
    static const uint8_t s[] = {1, 5, 7, 0x17, 0};
    static const float d[] = {10, 60, 40, 0, 60, 60, 90, 80, 20, 30};
    vstart();
    SHAPE(s, d);
    draw();
}

static const uint8_t star_s[] = {1, 2, 2, 2, 2, 0};
static const float star_d[] = {64, 5, 100, 118, 6, 48, 122, 48, 28, 118};

static void v_star_nz(void) {
    vstart();
    SHAPE(star_s, star_d);
    draw();
}

static void v_star_eo(void) {
    vstart();
    nema_vg_set_fill_rule(NEMA_VG_FILL_EVEN_ODD);
    SHAPE(star_s, star_d);
    draw();
}

static void v_large(void) {
    static const float d[] = {-30000, 40, 30000, 10, 20000, 30000, -9000, 25000};
    vstart();
    nema_vg_handle_large_coords(1, 1);
    SHAPE(quad_s, d);
    draw();
}

static void v_large_curve(void) {
    static const uint8_t s[] = {1, 6, 0};
    static const float d[] = {10, 100, -20000, -40000, 20000, -40000, 118, 100};
    vstart();
    nema_vg_handle_large_coords(1, 1);
    SHAPE(s, d);
    draw();
}

static void stroke(int cap, int join) {
    static const uint8_t s[] = {1, 2, 2};
    static const float d[] = {20, 20, 100, 40, 30, 100};
    vstart();
    SHAPE(s, d);
    nema_vg_set_fill_rule(NEMA_VG_STROKE);
    nema_vg_stroke_set_width(12);
    nema_vg_stroke_set_cap_style((uint8_t)cap, (uint8_t)cap);
    nema_vg_stroke_set_join_style((uint8_t)join);
}

static void v_stroke_butt(void) {
    stroke(0, 0);
    draw();
}

static void v_stroke_round(void) {
    stroke(1, 2);
    draw();
}

static void v_stroke_square(void) {
    stroke(2, 1);
    draw();
}

static void v_stroke_limit(void) {
    stroke(0, 1);
    nema_vg_stroke_set_miter_limit(1.2f);
    draw();
}

static void v_stroke_closed(void) {
    quad();
    nema_vg_set_fill_rule(NEMA_VG_STROKE);
    nema_vg_stroke_set_width(9);
    nema_vg_stroke_set_join_style(NEMA_VG_JOIN_MITER);
    draw();
}

static void v_stroke_thin(void) {
    stroke(0, 0);
    nema_vg_stroke_set_width(0.4f);
    draw();
}

static void v_stroke_scaled(void) {
    quad();
    nema_vg_set_fill_rule(NEMA_VG_STROKE);
    nema_vg_stroke_set_width(4);
    nema_mat3x3_scale(vm, 0.4f, 1.3f);
    nema_vg_path_set_matrix(vp, vm);
    draw();
}

static void v_dash(void) {
    static const float p[] = {10, 6};
    stroke(0, 0);
    nema_vg_stroke_set_dash_pattern(p, 2);
    nema_vg_stroke_set_dash_phase(4);
    draw();
    nema_vg_stroke_set_dash_phase(0);
}

static void v_dash_closed(void) {
    static const float p[] = {25, 9, 6, 9};
    quad();
    nema_vg_set_fill_rule(NEMA_VG_STROKE);
    nema_vg_stroke_set_width(7);
    nema_vg_stroke_set_join_style(NEMA_VG_JOIN_ROUND);
    nema_vg_stroke_set_dash_pattern(p, 4);
    draw();
}

/* closed and open parts in one path, with and without dashes */
static void v_parts(void) {
    static const uint8_t s[] = {1, 2, 2, 0, 1, 2, 5, 0, 1, 2, 1, 2};
    static const float d[] = {20, 20, 60, 20, 40, 50,  80, 20, 115, 20,  115,
                              60, 80, 50, 15, 65, 110, 65, 15, 75,  110, 75};
    static const float p[] = {20, 8};
    for (int i = 0; i < 3; i++) {
        vstart();
        nema_vg_set_fill_rule(NEMA_VG_STROKE);
        nema_vg_stroke_set_width(i ? 5 : 9);
        nema_vg_stroke_set_join_style(NEMA_VG_JOIN_MITER);
        nema_mat3x3_scale(vm, i ? 0.5f : 1, i ? 0.6f : 0.9f);
        nema_mat3x3_translate(vm, i == 2 ? 62.0f : 0, i ? 75.0f : 0);
        nema_vg_path_set_matrix(vp, vm);
        nema_vg_stroke_set_dash_pattern(i ? p : 0, i ? 2 : 0);
        nema_vg_stroke_reset_dash_phase(i == 2);
        SHAPE(s, d);
        draw();
    }

    nema_vg_stroke_reset_dash_phase(0);
}

/* angles of more than one turn */
static void v_ring_turns(void) {
    static const float angles[] = {360,  450, 400, 500, 720, 721,  -400, 10,   -360,
                                   -300, 400, 390, 350, 370, 1000, 1100, -720, 0};
    vstart();
    nema_vg_stroke_set_width(6);
    nema_vg_stroke_set_cap_style(NEMA_VG_CAP_ROUND, NEMA_VG_CAP_BUTT);

    for (int i = 0; i < 9; i++) {
        nema_vg_draw_ring((float)(22 + 42 * (i % 3)), (float)(22 + 42 * (i / 3)), 15, angles[2 * i], angles[2 * i + 1],
                          vq);
        DONE;
    }
}

static void v_arcs_turned(void) {
    static const uint8_t s[] = {1, 0x49, 0};
    static const float d[] = {20, 60, 45, 20, 20, 100, 50};
    for (int i = 0; i < 4; i++) {
        vstart();
        nema_vg_set_fill_rule(i & 1 ? NEMA_VG_STROKE : NEMA_VG_FILL_EVEN_ODD);
        nema_vg_stroke_set_width(4);
        nema_vg_paint_set_paint_color(vq, 0xff4040c0u << i | 0xff000000u);
        nema_mat3x3_translate(vm, -60, -55);
        if (i < 2)
            nema_mat3x3_rotate(vm, 180);
        else
            nema_mat3x3_mirror(vm, 1, 0);
        nema_mat3x3_scale(vm, 1.1f, 1);
        nema_mat3x3_translate(vm, 64, i < 2 ? 40.0f : 95.0f);
        nema_vg_path_set_matrix(vp, vm);
        SHAPE(s, d);
        draw();
    }
}

/* the second stop is at 0, too */
static void v_grad_start(void) {
    static float stops[3] = {0, 0, 1};
    static color_var_t colors[3] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {20, 20, 255, 255}};
    quad();
    nema_vg_grad_set(vg, 3, stops, colors);
    nema_vg_paint_set_type(vq, NEMA_VG_PAINT_GRAD_LINEAR);
    nema_vg_paint_set_grad_linear(vq, vg, 40, 30, 80, 40, NEMA_TEX_CLAMP);
    draw();
}

static void v_stroke_curve(void) {
    static const uint8_t s[] = {1, 6, 8};
    static const float d[] = {15, 60, 20, 0, 60, 0, 64, 60, 110, 120, 113, 60};
    vstart();
    SHAPE(s, d);
    nema_vg_set_fill_rule(NEMA_VG_STROKE);
    nema_vg_stroke_set_width(10);
    nema_vg_stroke_set_cap_style(1, 1);
    draw();
}

static void v_stroke_alpha(void) {
    v_stroke_curve();
    stroke(1, 2);
    nema_vg_paint_set_paint_color(vq, 0x80ff4000u);
    draw();
}

static void ramp(void) {
    static float s[3] = {0, .5f, 1};
    static color_var_t c[3] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {0, 0, 255, 128}};
    static const float d[] = {10, 10, 118, 10, 118, 118, 10, 118};
    vstart();
    nema_vg_grad_set(vg, 3, s, c);
    SHAPE(quad_s, d);
}

static void linear(float x0, float y0, float x1, float y1, int mode) {
    ramp();
    nema_vg_paint_set_type(vq, NEMA_VG_PAINT_GRAD_LINEAR);
    nema_vg_paint_set_grad_linear(vq, vg, x0, y0, x1, y1, (nema_tex_mode_t)mode);
}

static void v_linear(void) {
    linear(30, 30, 90, 60, NEMA_TEX_CLAMP);
    draw();
}

static void v_linear_opacity(void) {
    linear(30, 30, 90, 60, NEMA_TEX_CLAMP);
    nema_vg_paint_set_opacity(vq, 0.5f);
    draw();
}

static void v_linear_repeat(void) {
    linear(30, 30, 60, 30, NEMA_TEX_REPEAT);
    draw();
}

static void v_linear_mirror(void) {
    linear(30, 30, 60, 30, NEMA_TEX_MIRROR);
    draw();
}

static void v_radial(void) {
    ramp();
    nema_vg_paint_set_type(vq, NEMA_VG_PAINT_GRAD_RADIAL);
    nema_vg_paint_set_grad_radial(vq, vg, 60, 64, 44, NEMA_TEX_CLAMP);
    draw();
}

static void v_radial2(void) {
    ramp();
    nema_vg_paint_set_type(vq, NEMA_VG_PAINT_GRAD_RADIAL);
    nema_vg_paint_set_grad_radial2(vq, vg, 60, 64, 50, 25, NEMA_TEX_CLAMP);
    draw();
}

static void v_conical(void) {
    ramp();
    nema_vg_paint_set_type(vq, NEMA_VG_PAINT_GRAD_CONICAL);
    nema_vg_paint_set_grad_conical(vq, vg, 64, 64, NEMA_TEX_CLAMP);
    draw();
}

static nema_img_obj_t vimg, vpal, vidx, vmask;

static void image(nema_img_obj_t* o, uint32_t a, int w, int h, int stride, int f, int mode) {
    o->bo.base_phys = a;
    o->bo.base_virt = (void*)(uintptr_t)a;
    o->w = (uint16_t)w;
    o->h = (uint16_t)h;
    o->stride = stride;
    o->format = (uint8_t)f;
    o->sampling_mode = (uint8_t)mode;
}

static void texture(int mode) {
    ramp();
    image(&vimg, SRCB, 64, 64, 256, NEMA_RGBA8888, mode);
    nema_mat3x3_translate(vm, 20, 20);
    nema_mat3x3_rotate(vm, 20);
    nema_vg_paint_set_type(vq, NEMA_VG_PAINT_TEXTURE);
    nema_vg_paint_set_tex(vq, &vimg);
    nema_vg_paint_set_tex_matrix(vq, vm);
}

static void v_texture(void) {
    texture(NEMA_FILTER_BL);
    draw();
}

static void v_texture_repeat(void) {
    texture(NEMA_FILTER_BL | NEMA_TEX_REPEAT);
    nema_vg_paint_set_opacity(vq, 0.6f);
    draw();
}

static void v_palette(void) {
    texture(0);
    image(&vidx, SRCI, 64, 64, 64, NEMA_L8, NEMA_TEX_REPEAT);
    image(&vpal, SRCP, 256, 1, 1024, NEMA_RGBA8888, 0);
    nema_vg_paint_set_lut_tex(vq, &vpal, &vidx);
    draw();
}

static void v_mask(void) {
    linear(30, 30, 90, 60, NEMA_TEX_CLAMP);
    image(&vmask, SRC8, 64, 64, 64, NEMA_A8, 0);
    nema_vg_masking(1);
    nema_vg_set_mask(&vmask);
    nema_vg_set_mask_translation(20, 30);
    draw();
    nema_vg_masking(0);
}

static void v_ring(void) {
    vstart();
    nema_vg_stroke_set_width(12);
    nema_vg_stroke_set_cap_style(1, 0);
    nema_vg_draw_ring(64, 64, 40, 20, 200, vq);
    DONE;
}

static void v_ring_full(void) {
    vstart();
    nema_vg_stroke_set_width(12);
    nema_vg_draw_ring(64, 64, 40, 0, 360, vq);
    DONE;
}

static void shapes(void) {
    nema_vg_draw_rect(5.5f, 5.3f, 40, 30, vm, vq);
    nema_vg_draw_rounded_rect(55, 5, 60, 30, 12, 8, vm, vq);
    nema_vg_draw_ellipse(30, 70, 25, 15, vm, vq);
    nema_vg_draw_circle(90, 70, 20, vm, vq);
}

static void v_shapes(void) {
    vstart();
    shapes();
    nema_vg_stroke_set_width(3);
    nema_vg_draw_line(10, 110, 110, 100, vm, vq);
    DONE;
}

static void v_shapes_rot(void) {
    vstart();
    nema_mat3x3_translate(vm, 30, -20);
    nema_mat3x3_rotate(vm, 25);
    nema_vg_paint_set_paint_color(vq, 0x80ff4000u);
    shapes();
    DONE;
}

static void v_shapes_stroke(void) {
    vstart();
    nema_vg_set_fill_rule(NEMA_VG_STROKE);
    nema_vg_stroke_set_width(3);
    shapes();
    DONE;
}

static void v_alpha(void) {
    static const float d[] = {30, 30, 120, 40, 100, 120, 20, 90};
    v_fill();
    vstart();
    nema_vg_paint_set_paint_color(vq, 0x80ff0000u);
    nema_vg_paint_set_opacity(vq, 0.5f);
    SHAPE(quad_s, d);
    draw();
}

static void blend(uint32_t m) {
    quad();
    nema_vg_paint_set_paint_color(vq, 0x8020c0f0u);
    nema_vg_set_blend(m);
    draw();
    nema_vg_set_blend(NEMA_BL_SRC_OVER | NEMA_BLOP_SRC_PREMULT);
}

static void v_bl_src(void) {
    blend(NEMA_BL_SRC);
}

static void v_bl_simple(void) {
    blend(NEMA_BL_SIMPLE);
}

static void v_bl_add(void) {
    blend(NEMA_BL_ADD);
}

static void v_bl_dst_in(void) {
    blend(NEMA_BL_DST_IN);
}

static void v_bl_src_in(void) {
    blend(NEMA_BL_SRC_IN);
}

static void v_clip(void) {
    nema_set_clip(30, 25, 50, 50);
    quad();
    draw();
    nema_set_clip(0, 0, FBW, FBH);
}

static const float font_d[] = {0, 0, 600, 0, 600, 700, 0, 700, 100, 0, 100, 700, 300, 0};
static const uint8_t font_s[] = {1, 2, 2, 2, 0, 1, 2, 2, 0};
static const nema_vg_glyph_t font_g[] = {{0, 0, 0, 0, 500, 0, 0, 0, 0, 0, 0},
                                         {0, 8, 0, 5, 800, 0, 0, 0, 0, 600, 700},
                                         {8, 6, 5, 4, 400, 0, 0, 100, 0, 300, 700}};
static const nema_vg_font_range_t font_r[] = {{'@', 'B', font_g}, {0, 0, 0}};
static nema_vg_font_t vfont = {2, font_r, font_d, 14, font_s, 9, 1000, 500, 800, -200, 0, 0, 1000};

static void text(const char* s, uint32_t align) {
    vstart();
    nema_vg_bind_font(&vfont);
    nema_vg_set_font_size(20);
    nema_vg_print(vq, s, 5, 5, 118, 118, align, vm);
    DONE;
}

static void v_text(void) {
    text("ABA\nB", 0);
}

static void v_text_right(void) {
    text("ABA AB\nBA", NEMA_VG_ALIGNX_RIGHT | NEMA_VG_ALIGNY_BOTTOM);
}

static void v_text_wrap(void) {
    text("AB AB AA BBB A", NEMA_VG_ALIGNX_CENTER | NEMA_VG_ALIGNY_CENTER | NEMA_VG_TEXT_WRAP);
}

static void v_text_justify(void) {
    text("AB AB AA BBB A", NEMA_VG_ALIGNX_JUSTIFY | NEMA_VG_TEXT_WRAP);
}

static void v_chars(void) {
    vstart();
    nema_vg_bind_font(&vfont);
    nema_vg_set_font_size(20);
    nema_vg_print_char(vq, 'A', 60, 60, vm, 0);
    nema_vg_print_char(vq, 'B', 60, 60, vm, 1);
    nema_vg_print_char(vq, 'A', 60, 60, vm, 3);
    DONE;
}

static void v_raster_font(void) {
    static nema_font_t* f;
    vstart();
    nema_vg_bind_font(&vfont);
    f = nema_vg_generate_raster_font(86, 0); /* with less than 8192 bytes the original library hangs */
    nema_bind_font(f);
    nema_print("ABA\nB", 5, 5, 118, 118, 0xff00ffffu, 0);
    DONE;
}

static void v_tsvg(void) {
    vstart();
    nema_vg_bind_font(&vfont);
    nema_vg_draw_tsvg(tsvg_data);
    DONE;
}

/* what a mask does to everything that can be drawn */
static void mask_on(uint8_t sampling) {
    image(&vmask, SRC8, 64, 64, 64, NEMA_A8, sampling);
    nema_vg_masking(1);
    nema_vg_set_mask(&vmask);
    nema_vg_set_mask_translation(20, 30);
}

static void v_mask_stroke(void) {
    stroke(0, 0);
    mask_on(0);
    draw();
    nema_vg_masking(0);
}

static void v_mask_smooth(void) {
    quad();
    mask_on(NEMA_FILTER_BL);
    nema_vg_set_mask_translation(20.4f, 29.8f);
    draw();
    nema_vg_masking(0);
}

static void v_mask_shapes(void) {
    vstart();
    mask_on(0);
    nema_vg_draw_rect(10, 10, 40, 30, vm, vq);
    nema_vg_draw_circle(80, 30, 20, vm, vq);
    nema_vg_draw_line(10, 60, 110, 70, vm, vq);
    nema_vg_stroke_set_width(9);
    nema_vg_draw_ring(60, 90, 20, 0, 200, vq);
    DONE;
    nema_vg_masking(0);
}

static void v_mask_text(void) {
    vstart();
    mask_on(0);
    text("ABA\nB", 0);
    nema_vg_masking(0);
}

static void v_mask_tsvg(void) {
    vstart();
    mask_on(0);
    nema_vg_bind_font(&vfont);
    nema_vg_draw_tsvg(tsvg_data);
    DONE;
    nema_vg_masking(0);
}

/* Without a usable mask nothing is drawn. The library reports that, so the error is taken away here. */
static void v_mask_none(void) {
    quad();
    mask_on(0);
    image(&vmask, SRC8, 64, 64, 64, NEMA_L8, 0);
    nema_vg_set_mask(&vmask);
    nema_vg_draw_path(vp, vq);
    nema_vg_get_error();
    nema_vg_masking(0);
}
