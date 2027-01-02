/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Random vector graphics for fuzz_vg.py, the same for both libraries. Included by cases.c. */
enum random_kind_e {
    RANDOM_FILL,
    RANDOM_STROKE,
    RANDOM_DASH,
    RANDOM_SHAPE,
    RANDOM_RING,
    RANDOM_PAINT,
    RANDOM_TEXT,
    RANDOM_LARGE
};

static uint32_t random_state;

static uint32_t random_bits(void) {
    random_state = random_state * 1664525u + 1013904223u;

    return random_state >> 8;
}

static int random_int(int low, int high) {
    return low + (int)(random_bits() % (uint32_t)(high - low + 1));
}

/* often a whole number, or half of one */
static float random_float(float low, float high) {
    const float v = low + (high - low) * (float)(random_bits() & 0xffff) / 65536.0f;
    const int kind = random_int(0, 2);

    return kind == 0 ? floorf(v) : kind == 1 ? floorf(v * 2) / 2 : v;
}

static void random_path(void) {
    static const uint8_t kinds[10] = {2, 2, 2, 3, 4, 5, 6, 7, 8, 9}, need[10] = {2, 2, 2, 1, 1, 4, 6, 2, 4, 5};
    static uint8_t seg[40];
    static float data[200];
    size_t ns = 0, nd = 0;

    seg[ns++] = 1;
    data[nd++] = random_float(5, 120);
    data[nd++] = random_float(5, 120);

    for (int i = random_int(2, 8); i > 0; i--) {
        const int kind = random_int(0, 9);
        const bool rel = random_int(0, 3) == 0;
        uint8_t g = kinds[kind];
        if (g == 9) { /* not too flat: the original library refuses such arcs */
            g |= (uint8_t)(random_int(0, 3) << 5);
            data[nd++] = random_float(20, 60);
            data[nd++] = random_float(20, 60);
            data[nd++] = random_float(0, 90);
        }

        for (int k = g & 0x60 || kinds[kind] == 9 ? 3 : 0; k < need[kind]; k++)
            data[nd++] = rel ? random_float(-40, 40) : random_float(5, 120);
        seg[ns++] = (uint8_t)(rel ? g | 0x10 : g);

        if (i > 1 && random_int(0, 5) == 0) {
            seg[ns++] = 0;
            if (random_int(0, 1)) {
                seg[ns++] = 1;
                data[nd++] = random_float(5, 120);
                data[nd++] = random_float(5, 120);
            }
        }
    }

    if (random_int(0, 1))
        seg[ns++] = 0;
    nema_vg_path_set_shape(vp, ns, seg, nd, data);
    nema_vg_path_set_matrix(vp, vm);
    nema_vg_draw_path(vp, vq);
}

static void random_paint(void) {
    static color_var_t colors[3];
    static float stops[3];
    static nema_img_obj_t image;
    const bool opaque = random_int(0, 1);
    const int pick = random_int(0, 2), mode = pick == 0   ? NEMA_TEX_CLAMP
                                              : pick == 1 ? NEMA_TEX_REPEAT
                                                          : NEMA_TEX_MIRROR;

    for (int i = 0; i < 3; i++) {
        colors[i].r = (float)random_int(0, 255);
        colors[i].g = (float)random_int(0, 255);
        colors[i].b = (float)random_int(0, 255);
        colors[i].a = opaque ? 255 : (float)random_int(0, 255);
    }

    stops[0] = 0;
    stops[1] = random_int(0, 5) ? random_float(0.1f, 0.9f) : 0;
    stops[2] = 1;
    nema_vg_paint_lock_tran_to_path(vq, random_int(0, 1));

    if (random_int(0, 1)) {
        nema_vg_grad_set(vg, 3, stops, colors);
        nema_vg_paint_set_type(vq, NEMA_VG_PAINT_GRAD_LINEAR);
        nema_vg_paint_set_grad_linear(vq, vg, random_float(0, 60), random_float(0, 60), random_float(61, 120),
                                      random_float(61, 120), (nema_tex_mode_t)mode);
    } else {
        image = (nema_img_obj_t){0};
        image.bo.base_phys = SRCA;
        image.bo.base_virt = (void*)(uintptr_t)SRCA;
        image.w = image.h = 64;
        image.stride = 256;
        image.format = NEMA_RGBA8888;
        image.sampling_mode = (uint8_t)mode;
        nema_matrix3x3_t t;
        nema_mat3x3_load_identity(t);
        nema_mat3x3_translate(t, random_float(0, 40), random_float(0, 40));
        nema_mat3x3_rotate(t, random_float(0, 90));
        nema_vg_paint_set_type(vq, NEMA_VG_PAINT_TEXTURE);
        nema_vg_paint_set_tex(vq, &image);
        nema_vg_paint_set_tex_matrix(vq, t);
    }
}

static float random_large_size(void) {
    static const float most[4] = {600, 2000, 6000, 15000};

    return random_float(300, most[random_int(0, 3)]);
}

static void random_shape(void) {
    const float x = random_float(10, 90), y = random_float(10, 90), w = random_float(3, 70), h = random_float(3, 70);

    switch (random_int(0, 4)) {
    case 0:
        nema_vg_draw_rect(x, y, w, h, vm, vq);
        break;
    case 1:
        nema_vg_draw_rounded_rect(x, y, w, h, random_float(0, 30), random_float(0, 30), vm, vq);
        break;
    case 2:
        nema_vg_draw_ellipse(x, y, w / 2, h / 2, vm, vq);
        break;
    case 3:
        nema_vg_draw_circle(x, y, w / 2, vm, vq);
        break;
    default:
        nema_vg_draw_line(x, y, w, h, vm, vq);
        break;
    }
}

/* up to the limit of 16 bits, with one corner near the target */
static void random_large(void) {
    const float x = random_float(-30, 120), y = random_float(-30, 120), w = random_large_size(),
                h = random_large_size(), sx = random_int(0, 2) ? 1 : -1, sy = random_int(0, 2) ? 1 : -1;

    switch (random_int(0, 5)) {
    case 0:
        nema_vg_draw_rect(sx < 0 ? x - w : x, sy < 0 ? y - h : y, w, h, vm, vq);
        break;
    case 1:
        nema_vg_draw_rounded_rect(sx < 0 ? x - w : x, sy < 0 ? y - h : y, w, h, random_float(0, w / 2),
                                  random_float(0, h / 2), vm, vq);
        break;
    case 2:
        nema_vg_draw_ellipse(x + sx * w / 2, random_int(0, 1) ? y : y + sy * h / 2, w / 2, h / 2, vm, vq);
        break;
    case 3:
        nema_vg_draw_circle(x + sx * w / 2, y, w / 2, vm, vq);
        break;
    case 4:
        nema_vg_draw_line(x, y, x + sx * w, y + sy * h, vm, vq);
        break;
    default:
        nema_vg_draw_ring(x + sx * w / 2, y, w / 2, random_float(0, 360), random_float(0, 700), vq);
        break;
    }
}

static void random_text(void) {
    static const char* const texts[] = {"AB BA\nBAB", "A A A B  BA AB AB", "BABA", " AB", "AxB\n\nB"};
    static const uint32_t aligns[] = {0, 1, 2, 3, 4, 8, 12, 16, 17, 18, 19, 24, 28, 31};

    nema_vg_bind_font(&vfont);
    nema_vg_set_font_size((int)random_float(10, 30));
    nema_vg_print(vq, texts[random_int(0, 4)], random_float(0, 10), random_float(0, 10), random_float(60, 120),
                  random_float(60, 120), aligns[random_int(0, 13)], vm);
}

uint32_t random_error;

void random_vg(uint32_t seed, int kind) {
    static float dashes[4];
    random_state = seed * 7919u + 17u;
    for (int i = 0; i < 5; i++)
        random_bits();

    vstart();
    nema_vg_get_error();
    const int rule = kind == RANDOM_STROKE || kind == RANDOM_DASH ? 0 : random_int(kind == RANDOM_FILL ? 1 : 0, 2);
    /* Shapes with the rule NON_ZERO are another thing without vector unit, see "Differences" in the README. */
    const bool shapes = kind == RANDOM_SHAPE || kind == RANDOM_PAINT || kind == RANDOM_LARGE;
    nema_vg_set_fill_rule((uint8_t)(shapes && rule == NEMA_VG_FILL_NON_ZERO ? NEMA_VG_FILL_EVEN_ODD : rule));
    nema_vg_paint_set_paint_color(vq, random_int(0, 1) ? 0xff20c0ffu : 0x9020c0ffu);
    if (random_int(0, 3) == 0)
        nema_vg_paint_set_opacity(vq, 0.6f);
    nema_vg_stroke_set_width(random_int(0, 3) ? random_float(1, 14) : random_float(0.1f, 1.2f) + 0.05f);
    nema_vg_stroke_set_cap_style((uint8_t)random_int(0, 2), (uint8_t)random_int(0, 2));
    nema_vg_stroke_set_join_style((uint8_t)random_int(0, 2));
    nema_vg_stroke_reset_dash_phase((uint8_t)random_int(0, 1));
    nema_vg_stroke_set_dash_phase(0);

    if (kind == RANDOM_DASH) {
        const int n = 2 * random_int(1, 2);
        for (int i = 0; i < n; i++)
            dashes[i] = random_float(2, 20);
        nema_vg_stroke_set_dash_pattern(dashes, (size_t)n);
        nema_vg_stroke_set_dash_phase(random_float(0, 15));
    }

    if (random_int(0, 1)) {
        nema_mat3x3_translate(vm, random_float(-10, 20), random_float(-10, 20));
        if (random_int(0, 1))
            nema_mat3x3_rotate(vm, random_float(0, 360));
        if (random_int(0, 1)) {
            const float scale = random_float(0.5f, 2) + 0.01f;
            nema_mat3x3_scale(vm, scale, random_int(0, 1) ? scale : random_float(0.5f, 2) + 0.01f);
        }
    }

    switch (kind) {
    case RANDOM_SHAPE:
        random_shape();
        break;
    case RANDOM_RING: {
        const float x = random_float(20, 90), y = random_float(20, 90), r = random_float(3, 50),
                    from = random_int(0, 2) ? random_float(0, 360) : random_float(-4000, 4000);
        nema_vg_draw_ring(x, y, r, from, from + random_float(0, 400), vq);
        break;
    }
    case RANDOM_LARGE:
        if (random_int(0, 3) == 0)
            random_paint();
        if (random_int(0, 3) == 0) {
            dashes[0] = random_float(100, 400);
            dashes[1] = random_float(20, 400);
            nema_vg_stroke_set_dash_pattern(dashes, 2);
        }

        nema_vg_handle_large_coords((uint8_t)random_int(0, 1), 1);
        random_large();
        nema_vg_handle_large_coords(0, 0);
        break;
    case RANDOM_PAINT:
        random_paint();
        random_shape();
        break;
    case RANDOM_TEXT:
        random_text();
        break;
    default:
        random_path();
        break;
    }

    random_error = nema_vg_get_error();
    nema_vg_stroke_set_dash_phase(0);
    nema_vg_stroke_reset_dash_phase(0);
}
