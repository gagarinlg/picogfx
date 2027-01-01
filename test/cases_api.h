/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Functions that draw nothing themselves or are rarely used, included by cases.c. Results of calls become pixels in the
   picture. */

static int note_position;

/* Writes a result into the lower half of the picture, one pixel for each half of the word. */
static void note(uint32_t value) {
    uint32_t* fb = (uint32_t*)test_mem;

    fb[64 * FBW + note_position++] = 0xff000000u | (value & 0xffffu);
    fb[64 * FBW + note_position++] = 0xff000000u | value >> 16;
}

/* ------------------------------------------------------------------ command lists */
static nema_cmdlist_t a_part[2];
static nema_buffer_t a_memory;

static void a_lists(void) {
    nema_cmdlist_t* list = nema_cl_get_bound();

    for (int i = 0; i < 2; i++) {
        if (!a_part[i].bo.base_virt)
            a_part[i] = nema_cl_create_sized(4096);
        nema_cl_rewind(&a_part[i]);
        nema_cl_bind(&a_part[i]);
        nema_set_blend_fill(NEMA_BL_SRC);
        nema_fill_rect(10 + 30 * i, 10, 20, 20, i ? RED : GREEN);
        nema_cl_return();
    }

    nema_cl_bind(list);
    nema_fill_rect(10, 40, 50, 10, BLUE);
    nema_cl_branch(&a_part[0]);
    nema_cl_branch(&a_part[1]);
    nema_set_blend_fill(NEMA_BL_SRC);
    nema_fill_rect(70, 10, 20, 20, BLUE);
}

static void a_raw_commands(void) {
    static uint32_t commands[8] = {0x12c, 0xff10a0f0u, 0x120, 8u << 16 | 8u, 0x130, 0, 0x100, 0};

    note_position = 0;
    nema_fill_rect(40, 10, 20, 20, GREEN);
    nema_cl_add_cmd(0x12c, RED);
    note((uint32_t)nema_cl_add_multiple_cmds(1, commands));
    note((uint32_t)nema_cl_almost_full(nema_cl_get_bound()));
    nema_raster_rect(10, 10, 20, 20);
}

static void a_own_memory(void) {
    nema_cmdlist_t *list = nema_cl_get_bound(), own;

    note_position = 0;
    if (!a_memory.base_virt)
        a_memory = nema_buffer_create(4096);
    own = nema_cl_create_prealloc(&a_memory);
    note((uint32_t)own.size);
    note((uint32_t)own.offset);
    note((uint32_t)own.flags);
    note(own.submission_id == -1);
    nema_cl_bind(&own);
    nema_bind_dst_tex(FB, FBW, FBH, NEMA_RGBA8888, -1);
    nema_set_clip(0, 0, FBW, FBH);
    nema_set_blend_fill(NEMA_BL_SRC);
    nema_fill_rect(20, 20, 30, 30, RED);
    nema_cl_submit(&own);
    note((uint32_t)nema_cl_wait(&own));
    nema_cl_unbind();
    note(nema_cl_get_bound() == 0);
    nema_cl_bind(list);
}

static void a_ring_list(int sectors) {
    static nema_cmdlist_t ring[2];
    nema_cmdlist_t *list = nema_cl_get_bound(), *own = &ring[sectors > 0];

    if (!own->bo.base_virt)
        *own = nema_cl_create_sized(2048);
    if (sectors)
        nema_cl_bind_sectored_circular(own, sectors);
    else
        nema_cl_bind_circular(own);
    nema_bind_dst_tex(FB, FBW, FBH, NEMA_RGBA8888, -1);
    nema_set_clip(0, 0, FBW, FBH);
    nema_set_blend_fill(NEMA_BL_SRC);
    for (int i = 0; i < 400; i++)
        nema_fill_rect(i % 20 * 6, i / 20 * 6, 5, 5, 0xff000000u | (uint32_t)i * 1234567u);
    nema_cl_submit(own);
    nema_cl_wait(own);
    nema_cl_bind(list);
}

static void a_circular(void) {
    a_ring_list(0);
}

static void a_sectored(void) {
    a_ring_list(4);
}

/* ------------------------------------------------------------------ core */
static void a_sizes(void) {
    static const uint8_t formats[] = {
        NEMA_RGBX8888, NEMA_RGBA8888, NEMA_XRGB8888, NEMA_ARGB8888, NEMA_RGB565, NEMA_RGBA5551, NEMA_RGBA4444,
        NEMA_A8,       NEMA_L8,       NEMA_BW1,      NEMA_A1,       NEMA_L1,     NEMA_RGB24,    NEMA_RGB332,
        NEMA_A2LE,     NEMA_A4LE,     NEMA_L2,       NEMA_L4,       NEMA_TSC4,   NEMA_TSC6,     NEMA_TSC6A};

    note_position = 0;
    for (unsigned i = 0; i < sizeof formats; i++) {
        note((uint32_t)nema_format_size(formats[i]));
        note((uint32_t)nema_texture_size(formats[i], 0, 60, 33));
        note((uint32_t)nema_stride_size(formats[i], 0, 57));
    }

    note(nema_rgba(1, 2, 3, 200));
    note(nema_premultiply_rgba(0x80ff4010u));
}

static void a_dirty_region(void) {
    int x0, y0, x1, y1;

    note_position = 0;
    nema_clear_dirty_region();
    nema_get_dirty_region(&x0, &y0, &x1, &y1);
    note((uint32_t)x0);
    note((uint32_t)y0);
    note((uint32_t)x1);
    note((uint32_t)y1);
    nema_fill_rect(20, 10, 30, 20, RED);
    nema_get_dirty_region(&x0, &y0, &x1, &y1);
    note((uint32_t)x0);
    note((uint32_t)y0);
    note((uint32_t)x1);
    note((uint32_t)y1);
    nema_fill_circle_aa(80, 30, 12.5f, GREEN);
    nema_get_dirty_region(&x0, &y0, &x1, &y1);
    note((uint32_t)x0);
    note((uint32_t)y0);
    note((uint32_t)x1);
    note((uint32_t)y1);
}

static void a_fixed_point(void) {
    nema_set_raster_color(RED);
    nema_raster_rect_fx(10 << 16 | 0x8000, 10 << 16, 20 << 16, 15 << 16 | 0x4000);
    nema_set_raster_color(GREEN);
    nema_raster_triangle_fx(40 << 16, 10 << 16, 90 << 16, 20 << 16 | 0x8000, 60 << 16, 50 << 16);
    nema_set_raster_color(BLUE);
    nema_raster_quad_fx(10 << 16, 60 << 16, 60 << 16 | 0x4000, 65 << 16, 50 << 16, 100 << 16, 5 << 16, 90 << 16);
}

static void a_depth(void) {
    nema_bind_depth_buffer(FB + 0x20000u, FBW, FBH);
    nema_set_depth(0.5f, 0, 0);
    nema_enable_depth(0);
    nema_fill_rect(10, 10, 30, 30, RED);
    nema_interpolate_tri_depth(10, 10, 0.1f, 90, 20, 0.5f, 40, 90, 0.9f);
    nema_fill_triangle(10, 50, 90, 60, 40, 110, GREEN);
}

static void a_overdraw(void) {
    nema_debug_overdraws(1);
    nema_set_blend_fill(NEMA_BL_SRC);
    nema_fill_rect(10, 10, 60, 60, RED);
    nema_fill_rect(40, 40, 60, 60, GREEN);
    srcb(0);
    nema_set_blend_blit(NEMA_BL_SIMPLE);
    nema_blit(50, 50);
    nema_debug_overdraws(0);
    nema_set_blend_fill(NEMA_BL_SRC);
    nema_fill_rect(100, 4, 20, 20, BLUE);
}

static void a_hold(void) {
    nema_ext_hold_enable(1);
    nema_ext_hold_deassert(1);
    nema_fill_rect(10, 10, 30, 30, RED);
    nema_ext_hold_irq_enable(1);
    nema_ext_hold_irq_disable(1);
    nema_ext_hold_assert_imm(1);
    nema_ext_hold_deassert_imm(1);
    nema_ext_hold_disable(1);
    nema_fill_rect(50, 10, 30, 30, GREEN);
}

static void a_transitions(void) {
    nema_bind_tex(NEMA_TEX1, SRCB, 64, 64, NEMA_RGBA8888, -1, NEMA_FILTER_BL);
    nema_bind_tex(NEMA_TEX2, SRCA, 64, 64, NEMA_RGBA8888, -1, NEMA_FILTER_BL);
    nema_transition_linear_hor(NEMA_TEX1, NEMA_TEX2, NEMA_BL_SRC, 0.3f, 64);
    nema_transition_linear_ver(NEMA_TEX2, NEMA_TEX1, NEMA_BL_SRC_OVER, 0.6f, 64);
    nema_transition_fade(NEMA_TEX1, NEMA_TEX2, NEMA_BL_SRC, 0.4f, 30, 64);
}

static void a_quad_matrix(void) {
    nema_matrix3x3_t m;

    nema_mat3x3_load_identity(m);
    nema_mat3x3_translate(m, -20, -15);
    nema_mat3x3_rotate(m, 20);
    nema_mat3x3_scale(m, 0.8f, 0.7f);
    srcb(NEMA_FILTER_BL);
    nema_set_blend_blit(NEMA_BL_SRC);
    nema_blit_quad_m(20, 10, 100, 20, 90, 95, 15, 80, m);
}

/* ------------------------------------------------------------------ text by glyph number */
static void a_glyph_numbers(void) {
    static const int ids[] = {1, 2, 3, 40, 41, 94};
    int w, h;

    note_position = 0;
    nema_bind_font(make_font(8));
    nema_print_indexed(ids, 6, 4, 4, 0xffffffffu);
    nema_print_char_indexed(35, 60, 20, RED);
    nema_string_indexed_get_bbox(ids, 6, &w, &h, 100);
    note((uint32_t)w);
    note((uint32_t)h);
    note((uint32_t)nema_font_get_x_advance());
    note((uint32_t)nema_string_get_bbox("Hello\nyou two", &w, &h, 40, NEMA_TEXT_WRAP));
    note((uint32_t)w);
    note((uint32_t)h);
}

/* ------------------------------------------------------------------ text layout */
static void a_text_layout(void) {
    static const uint32_t aligns[8] = {NEMA_ALIGNX_JUSTIFY | NEMA_TEXT_WRAP,
                                       NEMA_ALIGNX_CENTER | NEMA_TEXT_WRAP,
                                       NEMA_ALIGNX_RIGHT | NEMA_ALIGNY_CENTER | NEMA_TEXT_WRAP,
                                       NEMA_ALIGNY_JUSTIFY,
                                       NEMA_ALIGNX_CENTER | NEMA_ALIGNY_BOTTOM,
                                       NEMA_ALIGNX_JUSTIFY | NEMA_ALIGNY_JUSTIFY | NEMA_TEXT_WRAP,
                                       NEMA_ALIGNX_RIGHT | NEMA_ALIGNY_BOTTOM,
                                       NEMA_ALIGNX_CENTER | NEMA_ALIGNY_CENTER | NEMA_TEXT_WRAP};
    static const char* const texts[4] = {"you and  me\nABBA you", "  a b c", "longerword a WAVE \n\nB",
                                         "one two three  four\n"};

    note_position = 0;
    nema_bind_font(make_font(8));
    for (int i = 0; i < 8; i++) {
        int x = 3 * (i & 1), y = 2 * (i & 3), w, h;
        nema_print_to_position(texts[i & 3], &x, &y, 2 + 62 * (i & 1), 1 + 32 * (i >> 1), 57, 27,
                               i & 1 ? GREEN : 0xffffffffu, aligns[i]);
        note((uint32_t)x);
        note((uint32_t)y);
        note((uint32_t)nema_string_get_bbox(texts[i & 3], &w, &h, 57, aligns[i] & NEMA_TEXT_WRAP));
        note((uint32_t)w);
        note((uint32_t)h);
    }
}

/* ------------------------------------------------------------------ vector part */
#ifdef TEST_VG
static void a_vg_matrix(void) {
    quad();
    nema_mat3x3_translate(vm, 20, 10);
    nema_mat3x3_scale(vm, 0.5f, 0.6f);
    nema_mat3x3_rotate(vm, 15);
    nema_vg_set_global_matrix(vm);
    draw();
    nema_vg_draw_circle(90, 40, 18, 0, vq);
    DONE;
    nema_vg_reset_global_matrix();
}

static void a_vg_accurate_gradient(void) {
    static float stops[4] = {0.1f, 0.25f, 0.3f, 1};
    static color_var_t colors[4] = {{255, 0, 0, 255}, {0, 255, 0, 255}, {20, 20, 255, 255}, {255, 255, 0, 128}};

    linear(12, 12, 100, 60, NEMA_TEX_CLAMP);
    nema_vg_grad_set_accurate(vg, 4, stops, colors);
    draw();
}

static void a_vg_stencils(void) {
    quad();
    nema_vg_bind_stencil_prealloc(FBW, FBH, scratch());
    draw();
    nema_vg_bind_stencil(FBW, FBH);
    v_star_eo();
}

static void a_vg_again(void) {
    vstart();
    nema_vg_deinit();
    nema_vg_init(FBW, FBH);
    v_star_nz();
    nema_vg_reinit();
    v_curves();
}

static void a_vg_paint(void) {
    NEMA_VG_PAINT_HANDLE paint = nema_vg_paint_create();
    NEMA_VG_GRAD_HANDLE gradient = nema_vg_grad_create();

    quad();
    nema_vg_paint_set_type(paint, NEMA_VG_PAINT_COLOR);
    nema_vg_paint_set_paint_color(paint, 0xff40a0ffu);
    nema_vg_paint_set_stroke_width(paint, 7);
    nema_vg_set_fill_rule(NEMA_VG_STROKE);
    nema_vg_draw_path(vp, paint);
    DONE;
    nema_vg_stroke_set_width(9);
    nema_vg_draw_ring_generic(64, 90, 20, 30, 250, paint, 1);
    DONE;
    nema_vg_paint_destroy(paint);
    nema_vg_grad_destroy(gradient);
}

static void a_vg_values(void) {
    uint32_t w = 0, h = 0;

    vstart();
    note_position = 0;
    nema_vg_get_tsvg_resolution(tsvg_data, &w, &h);
    note(w);
    note(h);
    SHAPE(star_s, star_d);
    note(nema_vg_verify_path(vp));
    note(nema_vg_get_error());
}

static void a_vg_clip_buffer(void) {
    static uint8_t segments[256];
    static float data[512];
    static const float d[] = {-30000, 40, 30000, 10, 20000, 30000, -9000, 25000};

    vstart();
    nema_vg_handle_large_coords(1, 0);
    nema_vg_bind_clip_coords_buf(segments, sizeof segments, data, sizeof data);
    SHAPE(quad_s, d);
    draw();
    nema_vg_unbind_clip_coords_buf();
    nema_vg_handle_large_coords(1, 1);
}
#endif
