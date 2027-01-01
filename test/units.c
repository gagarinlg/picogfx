/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* What no picture shows: allocator, waiting, error codes, limits. test_units() returns 0 or the line of the first check
   that failed. */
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
    enum { POOL = 2, OFFSET = 0x1000000 };
    uint8_t* const base = memory + 4; /* not aligned on purpose */
    const uintptr_t phys = (uintptr_t)base + OFFSET;
    CHECK(pgx_malloc_init_pool(POOL, base, phys, 4096, 1) == 0);

    uint8_t *a = pgx_malloc_pool(POOL, 100), *b = pgx_malloc_pool(POOL, 1000), *c = pgx_malloc_pool(POOL, 100);
    CHECK(a && b && c);
    CHECK(((uintptr_t)a & 31) == 0 && ((uintptr_t)b & 31) == 0);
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
    (void)pgx_get_error();

    CHECK(pgx_malloc_init_pool(9, base, phys, 4096, 1) != 0);
    CHECK(pgx_malloc_init_pool(POOL, base, phys, 8, 1) != 0);
    CHECK(pgx_get_error() & PGX_ERR_GFX_MEMORY_INIT);

    return 0;
}

static int lists(void) {
    pgx_cmdlist_t cl = pgx_cl_create_sized(256);
    CHECK(pgx_cl_done(&cl));
    pgx_cl_bind(&cl);
    CHECK(pgx_cl_get_bound() == &cl);
    CHECK(pgx_cl_enough_space(32) == 0);
    CHECK(pgx_cl_enough_space(33) != 0);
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
    pgx_set_raster_color(0xff00ff00u);
    CHECK(pgx_get_error() == PGX_ERR_NO_BOUND_CL);
    pgx_cl_submit(0);
    CHECK(pgx_get_error() == PGX_ERR_INVALID_CL);
    pgx_cl_destroy(&cl);
    CHECK(!cl.bo.base_virt);

    pgx_cmdlist_t small = pgx_cl_create_sized(8);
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

static int others(void) {
    const pgx_capabilities_t c = pgx_get_capabilities();
    CHECK(c.program_words == (c.vector_unit ? 32 : 16));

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
        line = others();
    (void)pgx_get_error();

    return line;
}
#endif
