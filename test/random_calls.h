/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Random calls of functions whose results are structures, addresses or the contents of a list: memory pools, command
   lists, functions that take a buffer. What they return is written down and compared by calls.py. Included by cases.c.
 */
#ifndef PGX_H
#include "nema_easing.h"
#include "tsi_malloc.h"
void nema_ocd_clear(void);
void nema_ocd_start(void);
void nema_ocd_stop(void);
void nema_ocd_write(uint32_t address, uint32_t data);
uint32_t nema_ocd_read(void);
uint32_t nema_ocd_read_counter(uint32_t n);
uint32_t nema_ocd_read_hi(void);
uint32_t nema_ocd_read_lo(void);
void nema_rb_reset(void);
void nema_rb_inline_cmd(uint32_t reg, uint32_t value);
void nema_rb_force_flush(void);
void nema_rb_submit_cl_id(int id);
int nema_rb_submit_cmdlist(const nema_cmdlist_t* cl, int words);
int nema_rb_submit_cmdlist2(uintptr_t address, int words);
void nema_vg_tsvg_disable_feature(uint32_t feature);
uint32_t nema_vg_draw_ring_generic(float cx, float cy, float ring_radius, float angle_start, float angle_end,
                                   NEMA_VG_PAINT_HANDLE paint, uint8_t has_caps);
#endif

uint32_t calls_log[1600];
int calls_count;

static uint32_t float_bits(float f) {
    union bits_u {
        float f;
        uint32_t u;
    } b = {f};

    return f == f ? b.u : 0x7fc00000u; /* whatever the sign of no number is */
}

static void write_down(uint32_t value) {
    if (calls_count < (int)(sizeof calls_log / sizeof calls_log[0]))
        calls_log[calls_count++] = value;
}

/* ------------------------------------------------------------------ memory pools */
static uint8_t
    pool_room[3 * 3840 + 3840]; /* the places depend on the addresses, which must not depend on the program */
static uint8_t (*pool_memory)[3840];

static uint32_t pool_place(const void* p) {
    return p ? (uint32_t)((const uint8_t*)p - pool_memory[0]) : 0xffffffffu;
}

static int pool_size(void) {
    static const int sizes[] = {0, -1, -40, 1, 15, 16, 17, 2000, 2048, 5000, 30000};
    return random_int(0, 5) ? random_int(1, 300) : sizes[random_int(0, 10)];
}

static void random_pools(void) {
    static const int numbers[] = {0, 3, 7}, wrong[] = {-1, 8, 100}, aligns[] = {0, 4, 16, 18, 20, 32, 48, 64, -8, 256};
    void* held[40] = {0};
    int count = 0;

    pool_memory = (uint8_t (*)[3840])(pool_room + 3840 - (uintptr_t)pool_room % 3840);
    memset(pool_memory, 0, 3 * sizeof pool_memory[0]);
    int few = 5; /* The original does not count what it skips at the beginning: that pool must not be full. */
    for (int i = 0; i < 3; i++) {
        const int skip = i < 2 ? 0 : random_int(1, 31);
        uint8_t* const base = pool_memory[i] + skip;
        const uintptr_t phys = 0x1000000u * (uintptr_t)(i + 1);
        const int size = i < 2 ? 1024 + 4 * random_int(0, 100) : 3400;
        if (random_int(0, 1))
            write_down((uint32_t)tsi_malloc_init_pool(numbers[i], base, phys, size, 1));
        else
            write_down(
                (uint32_t)tsi_malloc_init_pool_aligned(numbers[i], base, phys, size, 1, aligns[random_int(0, 9)]));
    }

    write_down((uint32_t)tsi_malloc_init_pool(wrong[random_int(0, 2)], pool_memory[0], 0, 1024, 1));
    write_down((uint32_t)tsi_malloc_init_pool_aligned(wrong[random_int(0, 2)], pool_memory[0], 0, 1024, 1, 16));
    write_down((uint32_t)tsi_malloc_init_pool(1, 0, 0, 1024, 1));
    write_down(pool_place(tsi_malloc_pool(1, 16)));

    for (int i = 0; i < 60; i++) {
        const int what = random_int(0, 9);
        if (what < 6 && count < 40) {
            const int k = random_int(0, few > 0 ? 2 : 1), size = pool_size();
            void* const p = tsi_malloc_pool(random_int(0, 12) ? numbers[k] : wrong[random_int(0, 2)],
                                            k < 2 || size > 2048 ? size : size % 17);
            few -= k == 2;
            write_down(pool_place(p));
            if (p) {
                held[count++] = p;
                write_down((uint32_t)tsi_virt2phys(p));
                write_down(pool_place(tsi_phys2virt(tsi_virt2phys(p))));
            }
        } else if (count) {
            const int k = random_int(0, count - 1);
            tsi_free(held[k]);
            if (random_int(0, 5) == 0)
                tsi_free(held[k]); /* twice */
            held[k] = held[--count];
        } else
            tsi_free(0);
    }

    tsi_free(&count); /* not from a pool */
    write_down((uint32_t)tsi_virt2phys(&count));
    write_down(pool_place(tsi_phys2virt(0x100)));
    write_down(tsi_malloc_init_pool(1, pool_memory[0], 0x1000000, 1024, 0) == 0); /* what is there already */
    for (int i = 0; i < 3; i++)
        tsi_malloc_init_pool(numbers[i], 0, 0, 0, 1);
    tsi_malloc_init_pool(1, 0, 0, 0, 1);
}

/* ------------------------------------------------------------------ command lists */
static void write_list(const nema_cmdlist_t* cl) {
    write_down((uint32_t)cl->size);
    write_down((uint32_t)cl->offset);
    write_down(nema_cl_get_bound() == cl);
    write_down((uint32_t)nema_cl_almost_full((nema_cmdlist_t*)(uintptr_t)cl) != 0);
    write_down(nema_get_error());
}

static void random_lists(void) {
    static uint32_t room[4][512] __attribute__((aligned(64)));
    static nema_cmdlist_t lists[4];
    static const int bytes[] = {64, 128, 256, 1024, 2048};
    nema_cmdlist_t* const before = nema_cl_get_bound();
    const uint32_t color_reg = 0x12cu; /* DRAW_COLOR */

    memset(room, 0, sizeof room);
    for (int i = 0; i < 4; i++) {
        nema_buffer_t bo = {bytes[random_int(0, 4)], 0, room[i], (uintptr_t)room[i]};
        lists[i] = random_int(0, 3) ? nema_cl_create_prealloc(&bo) : nema_cl_create_sized(bo.size);
        write_list(&lists[i]);
    }

    nema_cmdlist_t* cl = &lists[0];
    nema_cl_bind(cl);
    for (int i = 0; i < 40; i++) {
        uint32_t words[16];
        for (int k = 0; k < 8; k++) {
            words[2 * k] = color_reg;
            words[2 * k + 1] = random_bits();
        }

        const int what = random_int(0, 9);
        write_down(0x1000u + (uint32_t)what); /* shows where it was */
        switch (what) {
        case 0:
        case 1:
        case 2:
            nema_cl_add_cmd(color_reg, random_bits());
            break;
        case 3:
        case 4:
            write_down((uint32_t)nema_cl_add_multiple_cmds(random_int(1, 8), words));
            break;
        case 5:
            write_down((uint32_t)nema_cl_enough_space(random_int(1, 8)));
            break;
        case 6: /* each list has one that it may call, so that there is no circle */
            if (cl != &lists[3] && random_int(0, 1))
                nema_cl_branch(&lists[3]);
            break;
        case 7:
            cl = &lists[random_int(0, 2)];
            nema_cl_bind(cl);
            break;
        case 8:
            if (random_int(0, 2) == 0) {
                cl = &lists[random_int(0, 2)];
                nema_cl_rewind(cl);
            } else if (random_int(0, 2) == 0) {
                nema_cl_unbind();
                nema_cl_bind(cl);
            }
            break;
        default:
            nema_cl_submit(cl);
            write_down((uint32_t)nema_cl_wait(cl));
            break;
        }

        write_list(cl);
    }

    for (int i = 0; i < 3; i++) {
        const int n = random_int(1, 5);
        nema_cl_rewind(&lists[i]);
        nema_cl_bind(&lists[i]);
        uint32_t* const p = nema_cl_get_space(n);
        write_down(p == lists[i].bo.base_virt);
        for (int k = 0; p && k < n; k++) {
            p[2 * k] = color_reg;
            p[2 * k + 1] = random_bits();
        }
        write_list(&lists[i]);
    }

    /* picogfx writes something into a list with unknown commands when it is left, which does not count */
    nema_cl_unbind();
    for (int i = 0; i < 4; i++) {
        nema_cl_rewind(&lists[i]);
        if (random_int(0, 1))
            nema_cl_destroy(&lists[i]); /* leaves nothing that could be compared */
        else
            write_list(&lists[i]);
    }

    nema_cl_bind(before);
    test_reset();
}

/* ------------------------------------------------------------------ with buffers */
static void random_buffers(void) {
    static uint8_t stencils[2][(FBW + 32) * (FBH + 32)] __attribute__((aligned(64)));
    nema_buffer_t bo = {sizeof stencils[0], 0, stencils[random_int(0, 1)], 0};
    bo.base_phys = (uintptr_t)bo.base_virt;

    const int w = random_int(0, 2) ? FBW : 32 * random_int(1, 5), h = random_int(0, 2) ? FBH : random_int(20, FBH + 32);
    if (random_int(0, 1))
        nema_vg_init_stencil_prealloc(w, h, bo);
    else {
        nema_vg_init(FBW, FBH);
        if (random_int(0, 1))
            nema_vg_bind_stencil_prealloc(w, h, bo);
        else
            nema_vg_bind_stencil(w, h);
    }

    write_down(nema_vg_get_error());
    vstart();
    write_down(nema_vg_get_error());
    const float r = random_float(5, 50), a0 = random_float(-90, 360), a1 = random_float(-90, 360);
    nema_vg_paint_set_paint_color(vq, 0xff20c0ffu);
    nema_vg_stroke_set_width(random_float(1, 14));
    nema_vg_set_fill_rule((uint8_t)random_int(0, 1));
    nema_vg_stroke_set_cap_style((uint8_t)random_int(0, 2), (uint8_t)random_int(0, 2));
    int what = random_int(0, 2);
#ifdef __ARM_ARCH_7EM__ /* STM32H7S7: the original library leaves the size of the stencil behind as the clip rectangle \
                         */
    if (what == 1 && (w < FBW || h < FBH))
        what = 2;
#endif
    write_down(0x1000u + (uint32_t)what);
    switch (what) {
    case 0:
        write_down(nema_vg_draw_ring_generic(60, 60, r, a0, a1, vq, (uint8_t)random_int(0, 3)));
        break;
    case 1:
        nema_vg_bind_font(&vfont);
        nema_vg_tsvg_disable_feature((uint32_t)random_int(0, 7));
        nema_vg_draw_tsvg(tsvg_data);
        nema_vg_tsvg_disable_feature(0);
        break;
    default:
        random_path();
        break;
    }

    write_down(nema_vg_get_error());
    nema_vg_deinit();
    nema_vg_init(FBW, FBH);
    nema_vg_get_error();
    nema_get_error();
}

/* ------------------------------------------------------------------ lists that grow or begin again */
static void random_long_list(void) {
    static nema_cmdlist_t called;
    nema_cmdlist_t* const before = nema_cl_get_bound();
    called = nema_cl_create_sized(256);
    nema_cl_bind(&called);
    nema_cl_add_cmd(0x12cu, 0xff3060c0u);
    nema_cl_unbind();

    const int kind = random_int(0, 2);
    nema_cmdlist_t list = kind == 0 ? nema_cl_create() : nema_cl_create_sized(4096 << random_int(0, 2));
    if (kind == 1)
        nema_cl_bind_circular(&list);
    else if (kind == 2)
        nema_cl_bind_sectored_circular(&list, 1 << random_int(0, 2));
    else
        nema_cl_bind(&list);
    write_down(nema_get_error());
    nema_bind_dst_tex((uintptr_t)test_mem, FBW, FBH, NEMA_RGBA8888, 4 * FBW);
    nema_set_clip(0, 0, FBW, FBH);
    nema_set_blend_fill(NEMA_BL_SIMPLE);

    for (int i = 0; i < 150; i++) {
        uint32_t words[40];
        const int n = random_int(1, 20);
        for (int k = 0; k < n; k++) {
            words[2 * k] = 0x12cu;
            words[2 * k + 1] = random_bits();
        }

        switch (random_int(0, 7)) {
        case 0:
            write_down((uint32_t)nema_cl_add_multiple_cmds(n, words));
            break;
        case 1: {
            uint32_t* const p = nema_cl_get_space(n);
            write_down(p != 0);
            for (int k = 0; p && k < 2 * n; k++)
                p[k] = words[k];
            break;
        }
        case 2:
            if (kind == 0)
                nema_cl_branch(&called);
            break;
        case 3:
            write_down((uint32_t)nema_cl_enough_space(n));
            break;
        case 4:
            if (random_int(0, 5) == 0 && kind)
                nema_cl_submit(&list);
            break;
        default:
            nema_set_raster_color(random_bits() | 0xff000000u);
            break;
        }

        nema_raster_rect(random_int(0, 120), random_int(0, 120), random_int(1, 30), random_int(1, 30));
        write_down(nema_get_error());
    }

    if (kind == 0 && random_int(0, 1))
        random_int(0, 1) ? nema_cl_return() : nema_cl_jump(&called);
    write_down(nema_get_error());
    nema_cl_submit(&list);
    write_down((uint32_t)nema_cl_wait(&list));
    nema_cl_bind(before);
    test_reset();
}

/* ------------------------------------------------------------------ texts */
static const nema_vg_kern_pair_t font_kerns[] = {{'A', -120}, {'B', 80}, {'@', 33}, {0, 0}};
static const nema_vg_glyph_t font_g2[] = {{0, 0, 0, 0, 500, 0, 0, 0, 0, 0, 0},
                                          {0, 8, 0, 5, 800, 0, 2, 0, 0, 600, 700},
                                          {8, 6, 5, 4, 400, 1, 2, 100, 0, 300, 700}};
static const nema_vg_font_range_t font_r2[] = {
    {'@', 'B', font_g2}, {0xe4, 0xe5, font_g2 + 1}, {0x20ac, 0x20ac, font_g2 + 2}, {0, 0, 0}};
static nema_vg_font_t vfont2 = {2, font_r2, font_d, 14, font_s, 9, 1000, 500, 800, -200, font_kerns, 0, 1000};

static void random_string(char* s, int longest) {
    static const char* const parts[] = {"A",   "B",        "AB",
                                        "BA",  "ABBA",     " ",
                                        "  ",  "\n",       "\n\n",
                                        "@",   "\xc3\xa4", "\xe2\x82\xac",
                                        "x",   "\r",       "\xf0\x9f\x98\x80",
                                        "A B", "BAAB BA"};
    int n = 0;
    for (int i = random_int(0, 14); i > 0 && n < longest - 9; i--) {
        const char* const part = parts[random_int(0, 16)];
        memcpy(s + n, part, strlen(part));
        n += (int)strlen(part);
    }

    s[n] = 0;
}

static void random_texts(void) {
    char s[80];
    vstart();
    nema_vg_paint_set_paint_color(vq, 0xff20c0ffu);
    nema_vg_bind_font(random_int(0, 3) ? &vfont2 : &vfont);
    for (int i = 0; i < 3; i++) {
        random_string(s, sizeof s);
        nema_vg_set_font_size(random_float(4, 40));
        const float x = random_float(-10, 60), y = random_float(-10, 60), w = random_float(0, 130);
        const float h = random_float(0, 130);
        float a = 0, b = 0;
        nema_vg_print(vq, s, x, y, w, h, (uint32_t)random_int(0, 31), 0);
        write_down((uint32_t)nema_vg_string_get_bbox(s, &a, &b, random_int(0, 1) ? w : 0, (uint32_t)random_int(0, 1)));
        write_down(float_bits(a));
        write_down(float_bits(b));
        write_down(nema_vg_get_error());
    }

    if (random_int(0, 1)) {
        nema_font_t* const f = nema_vg_generate_raster_font(random_int(75, 127), 0);
        write_down(f != 0);
        write_down(nema_vg_get_error());
        if (f) {
            random_string(s, sizeof s);
            nema_bind_dst_tex((uintptr_t)test_mem, FBW, FBH, NEMA_RGBA8888, 4 * FBW);
            nema_set_clip(0, 0, FBW, FBH);
            nema_bind_font(f);
            nema_print(s, random_int(-9, 40), random_int(-9, 40), random_int(0, 130), random_int(0, 130), 0xff00ff80u,
                       (uint32_t)random_int(0, 63));
            write_down((uint32_t)f->bpp << 24 | (uint32_t)f->yAdvance << 8 | (uint32_t)f->xAdvance);
            write_down((uint32_t)f->max_ascender);
        }
    }

    write_down(nema_get_error());
}

/* ------------------------------------------------------------------ the rest */
static void random_others(void) {
    static float (*const curves[])(float) = {nema_ez_linear, nema_ez_cub_in, nema_ez_elast_out, nema_ez_bounce_in_out};
    for (int i = 0; i < 20; i++) {
        const float a = random_float(-99, 99), b = random_float(-99, 99), steps = (float)random_int(0, 30);
        write_down(float_bits(nema_ez(a, b, steps, (float)random_int(0, 40), curves[random_int(0, 3)])));
    }

    write_down(nema_get_sw_device_name() != 0);
    write_down((uint32_t)nema_brk_wait(random_int(-1, 1)));
    write_down((uint32_t)nema_brk_wait(3)); /* calls.py says that it has been reached */
    nema_ocd_clear();
    nema_ocd_start();
    nema_ocd_stop();
    nema_ocd_write(random_bits(), random_bits());
    write_down(nema_ocd_read());
    write_down(nema_ocd_read_counter((uint32_t)random_int(0, 7)));
    write_down(nema_ocd_read_hi());
    write_down(nema_ocd_read_lo());
}

/* the macros of the headers */
static void random_macros(void) {
    for (int i = 0; i < 20; i++) {
        const float a = random_float(-99, 99), b = random_int(0, 3) ? random_float(-9, 9) + 0.3f : a * 1.000001f;
        const int x = random_int(-50, 50), y = random_int(-50, 50);
        write_down(float_bits(nema_absf(a)));
        write_down((uint32_t)nema_abs(x));
        write_down((uint32_t)nema_min2(x, y));
        write_down((uint32_t)nema_max2(x, y));
        write_down((uint32_t)nema_clamp(x, -20, 20));
        write_down((uint32_t)nema_floor(a));
        write_down((uint32_t)nema_ceil(a));
        write_down((uint32_t)nema_i2fx(x));
        write_down(float_bits((float)nema_truncf(a)));
        write_down(float_bits((float)nema_fmod(a, b)));
        write_down(float_bits((float)nema_deg_to_rad(a)));
        write_down(float_bits((float)nema_rad_to_deg(a)));
        write_down(nema_floats_equal(a, b));
        write_down(nema_float_is_zero(a * 1e-6f));
    }
}

/* ------------------------------------------------------------------ entries of the job ring */
static void random_ring_entries(void) {
    static nema_cmdlist_t part;
    nema_cmdlist_t* bound = nema_cl_get_bound();
    if (!part.bo.base_virt)
        part = nema_cl_create_sized(1024);

    /* the original library does not notice that the program would be loaded by a list that is executed later */
    nema_set_blend_fill(NEMA_BL_SIMPLE);
    nema_fill_rect(0, 0, 1, 1, 0xff000000u);
    nema_cl_submit(bound);

    for (int i = random_int(5, 30); i > 0; i--) {
        switch (random_int(0, 7)) {
        case 0:
            nema_rb_reset();
            break;
        case 1:
            nema_rb_inline_cmd(0x12c, random_bits());
            break;
        case 2:
            nema_rb_force_flush();
            break;
        case 3:
            nema_rb_submit_cl_id(random_int(-1, 9));
            break;
        case 4:
        case 5:
        case 6:
            nema_cl_bind(&part);
            nema_cl_rewind(&part);
            nema_fill_rect(random_int(0, 90), random_int(0, 90), random_int(1, 30), random_int(1, 30),
                           random_bits() | 0xff000000u);
            if (random_int(0, 2) == 0) {
                nema_cl_submit_no_irq(&part);
                write_down((uint32_t)part.submission_id);
                write_down((uint32_t)nema_cl_wait(&part));
            } else if (random_int(0, 1))
                write_down((uint32_t)nema_rb_submit_cmdlist(&part, part.offset));
            else
                write_down((uint32_t)nema_rb_submit_cmdlist2(part.bo.base_phys, part.offset));
            break;
        default:
            nema_cl_submit(&part);
            write_down((uint32_t)part.submission_id);
            break;
        }

        write_down(nema_get_error());
    }

    nema_cl_bind(bound);
}

void random_calls(uint32_t seed, int kind) {
    random_state = seed * 7919u + 17u;
    for (int i = 0; i < 5; i++)
        random_bits();

    calls_count = 0;
    if (kind == 0)
        random_pools();
    else if (kind == 1)
        random_lists();
    else if (kind == 2)
        random_buffers();
    else if (kind == 3)
        random_long_list();
    else if (kind == 4)
        random_texts();
    else if (kind == 5)
        random_others();
    else if (kind == 6)
        random_macros();
    else
        random_ring_entries();
}
