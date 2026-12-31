/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* A panel with shadow, a gradient, a rotated image and curves, drawn into a buffer of 320 x 240 pixels in RGB565.
   Runs on both variants. Showing the buffer on a display is up to the application. */
#include "pgx.h"
#include "pgx_ext.h"
#include "pgx_vg.h"
#include "pgx_port.h"

#define W 320
#define H 240
static uint16_t frame[W * H] __attribute__((aligned(32)));
static uint32_t image[32 * 32] __attribute__((aligned(32)));

static pgx_cmdlist_t list;
static pgx_shadow_t shadow;
static PGX_VG_PAINT_HANDLE paint;

int hello_init(void)
{
    if (pgx_init()) return -1;
    pgx_vg_init(W, H);
    if (pgx_get_error() || pgx_vg_get_error()) return -1;
    for (uint32_t y = 0; y < 32; y++) for (uint32_t x = 0; x < 32; x++) image[y * 32 + x] = pgx_rgba((uint8_t)(x * 8), (uint8_t)(y * 8), 128, 255);
    pgx_port_clean(image, sizeof image);
    list = pgx_cl_create();
    pgx_cl_bind(&list);
    if (pgx_shadow_create(&shadow, 12, 3)) return -1;           /* drawn once, used in every frame */
    pgx_cl_submit(&list);
    paint = pgx_vg_paint_create();
    return paint ? 0 : -1;
}

void hello_draw(float angle)
{
    pgx_cl_wait(&list);                                         /* the GPU must have finished the list before it is written again */
    pgx_cl_rewind(&list);
    pgx_cl_bind(&list);
    pgx_bind_dst_tex((uintptr_t)frame, W, H, PGX_RGB565, -1);
    pgx_set_clip(0, 0, W, H);

    pgx_set_blend_fill(PGX_BL_SRC);
    pgx_fill_rect_vgradient(0, 0, W, H, pgx_rgba(40, 60, 90, 255), pgx_rgba(10, 15, 25, 255));
    pgx_shadow_draw(&shadow, 30, 34, 260, 180, pgx_rgba(0, 0, 0, 160));
    pgx_set_blend_fill(PGX_BL_SRC_OVER);
    pgx_fill_rounded_rect_aa(30, 30, 260, 180, 12, pgx_rgba(225, 230, 240, 255));

    pgx_bind_src_tex((uintptr_t)image, 32, 32, PGX_RGBA8888, -1, PGX_FILTER_BL);
    pgx_set_blend_blit(PGX_BL_SRC_OVER);
    pgx_enable_aa(1, 1, 1, 1);
    pgx_blit_rotate_pivot(90, 120, 16, 16, angle);
    pgx_enable_aa(0, 0, 0, 0);

    pgx_vg_paint_set_type(paint, PGX_VG_PAINT_COLOR);
    pgx_vg_paint_set_paint_color(paint, pgx_rgba(220, 80, 40, 255));
    pgx_vg_set_fill_rule(PGX_VG_STROKE);
    pgx_vg_stroke_set_width(8);
    pgx_vg_draw_circle(210, 120, 50, 0, paint);
    pgx_cl_submit(&list);
}

const uint16_t *hello_frame(void)                               /* wait and give the picture to the CPU */
{
    pgx_cl_wait(&list);
    pgx_port_invalidate(frame, sizeof frame);
    return frame;
}
