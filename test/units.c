/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* What no picture shows: allocator, waiting, error codes, limits. test_units() returns 0 or the line of the first check
   that failed. */
#include <string.h>
#include "nema_core.h"
#include "test.h"

#ifdef PGX_H
#include "pgx_ext.h"
#include "pgx_raw.h"

#define CHECK(condition)                                                                                               \
    if (!(condition))                                                                                                  \
    return __LINE__

static uint8_t memory[4096 + 64] __attribute__((aligned(64)));

static int allocator(void) {
    enum {
        POOL = 2,
        OFFSET = 0x1000000
    };

    uint8_t* const base = memory + 4; /* not aligned on purpose */
    const uintptr_t phys = (uintptr_t)base + OFFSET;
    CHECK(pgx_malloc_init_pool(POOL, base, phys, 4096, 1) == 0);

    uint8_t *a = pgx_malloc_pool(POOL, 100), *b = pgx_malloc_pool(POOL, 1000), *c = pgx_malloc_pool(POOL, 100);
    CHECK(a && b && c);
    CHECK(((uintptr_t)a & 15) == 0 && ((uintptr_t)b & 15) == 0);
    CHECK(a + 100 <= b && b + 1000 <= c && c + 100 <= base + 4096);
    CHECK(pgx_virt2phys(b) == (uintptr_t)b + OFFSET);
    CHECK(!pgx_malloc_pool(POOL, 4000));

    CHECK(pgx_malloc_init_pool(POOL, base, phys, 4096, 0) == 0); /* without reset everything stays */
    CHECK(pgx_malloc_pool(POOL, 100) != a);

    pgx_free(b);
    CHECK(pgx_malloc_pool(POOL, 1000) == b); /* a free block is used again */
    pgx_free(a);
    pgx_free(b);
    CHECK(pgx_malloc_pool(POOL, 1100) == a); /* neighbours are joined */
    pgx_free(a);
    pgx_free(a); /* twice: no effect */
    pgx_free(0);
    CHECK(pgx_malloc_pool(POOL, 1100) == a);
    CHECK(pgx_malloc_pool(POOL, 100) != a);
    CHECK(!pgx_virt2phys(memory + sizeof memory) && !pgx_phys2virt(1));

    CHECK(pgx_malloc_init_pool(9, base, phys, 4096, 1) != 0);
    CHECK(pgx_malloc_init_pool(POOL, base, phys, 8, 1) == 0); /* too small, which shows only later */
    CHECK(!pgx_malloc_pool(POOL, 1));

    return 0;
}

static int lists(void) {
    pgx_cmdlist_t cl = pgx_cl_create_sized(256);
    CHECK(pgx_cl_done(&cl));
    pgx_cl_bind(&cl);
    CHECK(pgx_cl_get_bound() == &cl);
    CHECK(pgx_cl_enough_space(31) == 0); /* never the last one, like in the original library */
    CHECK(pgx_cl_enough_space(32) != 0);
    CHECK(pgx_cl_enough_space(0x7fffffff) != 0);
    CHECK(!pgx_cl_get_space(0x7fffffff));
    CHECK(pgx_get_error() == PGX_ERR_NON_EXPANDABLE_CL_FULL);

    pgx_cl_rewind(&cl);
    for (int i = 0; i < 40; i++)
        pgx_cl_add_cmd(0x010000, 0);
    CHECK(pgx_get_error() == PGX_ERR_NON_EXPANDABLE_CL_FULL);
    CHECK(cl.offset <= 64);

    pgx_cl_rewind(&cl);
    pgx_set_raster_color(0xff0000ffu);
    pgx_cl_submit(&cl);
    CHECK(pgx_cl_wait(&cl) == 0 && pgx_cl_done(&cl) && pgx_wait_idle() == 0);

    pgx_cl_stats_t stats;
    int at = -1;
    CHECK(pgx_cl_check(&cl, &stats, &at) == PGX_CHECK_GOOD);
    ((uint32_t*)cl.bo.base_virt)[0] = 0x103; /* no address of a register */
    CHECK(pgx_cl_check(&cl, &stats, &at) != PGX_CHECK_GOOD && at == 0);

    pgx_cl_unbind();
    pgx_set_raster_color(0xff00ff00u); /* only sets state */
    CHECK(pgx_get_error() == 0);
    pgx_fill_rect(0, 0, 4, 4, 0xff00ff00u);
    CHECK(pgx_get_error() == PGX_ERR_NO_BOUND_CL);
    pgx_cl_submit(0);
    CHECK(pgx_get_error() == PGX_ERR_INVALID_CL);
    pgx_cl_destroy(&cl);
    CHECK(!cl.bo.base_virt);

    pgx_cmdlist_t small = pgx_cl_create_sized(8);
    CHECK(small.bo.base_virt && small.size == 2);
    pgx_cl_destroy(&small);
    small = pgx_cl_create_sized(4);
    CHECK(!small.bo.base_virt && pgx_get_error() == PGX_ERR_INVALID_BO);

    return 0;
}

static int clips(void) {
    pgx_cmdlist_t cl = pgx_cl_create();
    pgx_cl_bind(&cl);
    pgx_set_clip(0, 0, 100, 100);
    CHECK(pgx_clip_pop() == -1);
    int depth = 0;
    while (depth < 100 && pgx_clip_push(depth, 0, 50, 50) == 0)
        depth++;
    CHECK(depth == 8);
    for (int i = 0; i < depth; i++)
        CHECK(pgx_clip_pop() == 0);
    CHECK(pgx_clip_pop() == -1);
    pgx_cl_unbind();

    return 0;
}

/* Every drawing function has to report that no list is bound. */
static int without_list(void) {
    pgx_cl_unbind();
    for (int i = 0; i < 8; i++) {
        (void)pgx_get_error();

        switch (i) {
        case 0:
            pgx_raster_circle(50, 50, 20);
            break;
        case 1:
            pgx_fill_circle_aa(50, 50, 20, 0xffffffffu);
            break;
        case 2:
            pgx_fill_rect(5, 5, 20, 20, 0xffffffffu);
            break;
        case 3:
            pgx_draw_circle_aa(50, 50, 20, 4, 0xffffffffu);
            break;
        case 4:
            pgx_fill_rounded_rect_aa(5, 5, 40, 40, 8, 0xffffffffu);
            break;
        case 5:
            pgx_set_blend_fill(PGX_BL_SIMPLE);
            break;
        case 6:
            pgx_draw_line(5, 5, 50, 40, 0xffffffffu);
            break;
        default:
            pgx_draw_triangle_aa(5, 5, 50, 10, 20, 60, 3, 0xffffffffu);
            break;
        }

        CHECK(!(pgx_get_error() & PGX_ERR_NO_BOUND_CL) == (i == 5)); /* which only sets state */
    }

    return 0;
}

/* A program that the user has loaded stays, although the blend mode, a program as well, has to come back. */
static int own_program(void) {
    static const uint32_t times_c1[2] = {0x000c0002u, 0x80000000u | 1 | 1 << 2 | 1 << 14 | 4 << 16 | 4 << 11};
    volatile uint32_t *const picture = (volatile uint32_t*)FB, *const image = (volatile uint32_t*)SRCA;

    for (int i = 0; i < 64 * 64; i++)
        image[i] = 0xffffffffu;

    for (int i = 0; i < 2; i++) {
        pgx_cmdlist_t cl = pgx_cl_create_sized(2048);
        pgx_cl_bind(&cl);
        pgx_bind_dst_tex(FB, FBW, FBH, PGX_RGBA8888, -1);
        pgx_bind_src_tex(SRCA, 64, 64, PGX_RGBA8888, -1, PGX_FILTER_PS);
        pgx_set_clip(0, 0, FBW, FBH);
        pgx_set_blend_blit(PGX_BL_SIMPLE | PGX_BLOP_MODULATE_A);
        pgx_set_const_color(0xff4080ffu);

        if (i)
            pgx_clear(0xff00ff00u);
        pgx_load_frag_shader(times_c1, 1, 0);
        if (!i)
            pgx_clear(0xff00ff00u);
        pgx_set_rop_blend_mode(PGX_BL_SRC);
        pgx_set_frag_ptr(0x141f8000u);
        pgx_raster_rect(0, 0, 64, 64);

        pgx_cl_submit(&cl);
        pgx_cl_wait(&cl);
        CHECK((picture[20 * FBW + 20] & 0xffffffu) == 0x4080ffu);
        CHECK(picture[100 * FBW + 100] == 0xff00ff00u);
        pgx_cl_unbind();
        pgx_cl_destroy(&cl);
    }

    return 0;
}

/* Another list is submitted while commands wait in a circular list that change what every list finds at its beginning.
 */
static int circular(void) {
    static uint32_t expected[FBW * FBH];
    volatile uint32_t *const picture = (volatile uint32_t*)FB, *const image = (volatile uint32_t*)SRCA;

    for (uint32_t i = 0; i < 64 * 64; i++)
        image[i] = 0xff000000u | i * 1021;

    for (int pass = 0; pass < 2; pass++) {
        pgx_cmdlist_t other = pgx_cl_create_sized(1024), cl = pgx_cl_create_sized(4096);
        pgx_cl_bind(&other);
        pgx_bind_dst_tex(FB, FBW, FBH, PGX_RGBA8888, -1);
        pgx_set_clip(0, 0, FBW, FBH);
        pgx_set_blend_fill(PGX_BL_SRC);
        pgx_fill_rect(0, 0, FBW, FBH, 0xff302010u);

        if (!pass) { /* as it should be: the other list comes first */
            pgx_cl_submit(&other);
            pgx_cl_wait(&other);
        }

        pgx_cl_bind_sectored_circular(&cl, 1);
        pgx_bind_dst_tex(FB, FBW, FBH, PGX_RGBA8888, -1);
        pgx_bind_src_tex(SRCA, 64, 64, PGX_RGBA8888, -1, PGX_FILTER_PS);
        pgx_set_clip(0, 0, FBW, FBH);
        pgx_set_blend_blit(PGX_BL_SRC);
        pgx_blit_quad_fit(5, 5, 90, 15, 80, 100, 0, 70);
        if (pass)
            pgx_cl_submit(&other);
        pgx_blit_rotate_pivot(60, 60, 32, 32, 30);
        pgx_cl_submit(&cl);
        pgx_cl_wait(&cl);

        for (int i = 0; i < FBW * FBH; i++)
            if (!pass)
                expected[i] = picture[i];
            else
                CHECK(picture[i] == expected[i]);

        pgx_cl_unbind();
        pgx_cl_destroy(&other);
        pgx_cl_destroy(&cl);
    }

    return 0;
}

static int others(void) {
    const pgx_capabilities_t c = pgx_get_capabilities();
    CHECK(c.program_words == (c.vector_unit ? 32 : 16));
    /* of the GPU, not of the library */
    static const char* const option[4] = {"PGX_GPU_H7RS", "0x102", "0x105", "PGX_GPU_U5G"};
    static const int detected[4] = {PGX_GPU_H7RS, 0x102, 0x105, PGX_GPU_U5G};
    const int features = (int)(c.configh >> 8 & 1) | (int)(c.configh >> 9 & 1) << 1;
    CHECK(pgx_detect_gpu() == detected[features]);
    CHECK(!strncmp(pgx_gpu_option(), "-DPGX_GPU=", 10) && !strcmp(pgx_gpu_option() + 10, option[features]));

    pgx_image_t a = {SRCA, 64, 64, -1, PGX_RGBA8888}, b = {SRCB, 32, 64, -1, PGX_RGBA8888};
    CHECK(pgx_image_copy(&b, &a) != 0); /* not the same size */
    CHECK(pgx_image_copy(0, &a) != 0);
    (void)pgx_get_error();

    pgx_shadow_t s;
    pgx_cmdlist_t cl = pgx_cl_create();
    pgx_cl_bind(&cl);
    CHECK(pgx_shadow_create(&s, 8, 2) == 0);
    pgx_shadow_destroy(&s);
    pgx_shadow_destroy(&s);
    pgx_cl_unbind();

    pgx_matrix4x4_t m, n;
    pgx_mat4x4_load_perspective_rh(m, 60, 1.5f, 1, 100);
    pgx_mat4x4_perspective_rh(n, 60, 1.5f, 1, 100);
    CHECK(pgx_floats_equal(m[3][3], 1) && n[3][3] == 0);
    for (int i = 0; i < 15; i++)
        CHECK(pgx_floats_equal(m[i / 4][i % 4], n[i / 4][i % 4]));

    return 0;
}

int test_units(void) {
    int line = allocator();
    if (!line)
        line = lists();
    if (!line)
        line = clips();
    if (!line)
        line = without_list();
    if (!line)
        line = own_program();
    if (!line)
        line = circular();
    if (!line)
        line = others();
    (void)pgx_get_error();

    return line;
}
#endif
