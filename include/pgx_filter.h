/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* picogfx: image filters and colour conversions.
 *
 * The original library exports these functions, but none of its headers declares them. They read the textures that are bound with
 * pgx_bind_tex() and write to the bound target. x and y are the place on the target, w and h the size. Texels of the source outside
 * of the image count as 0, unless its mode says something else. Alpha is copied, from the middle texel if nothing else is said.
 *
 * Eight of them do not do in the original library what their names say. The pictures here are the same as there; the comments say
 * what one gets, and which function to use instead (pgx_ext.h). HARDWARE.md, appendix B.
 */
#ifndef PGX_FILTER_H
#define PGX_FILTER_H
#include "pgx.h"
#ifdef __cplusplus
extern "C" {
#endif

/* =============================================================== YUV to RGB
   The planes are given by their address for the GPU and become the textures 1 to 3. stride: of the first plane; the others have
   half of it, or the same with yuv444. -1 = w works only where all strides are the same. BT.601 */
void pgx_blit_yuv420_planar(uintptr_t y_plane, uintptr_t u_plane, uintptr_t v_plane, int w, int h, int stride, int x, int y);
void pgx_blit_yuv422_planar(uintptr_t y_plane, uintptr_t u_plane, uintptr_t v_plane, int w, int h, int stride, int x, int y);
void pgx_blit_yuv444_planar(uintptr_t y_plane, uintptr_t u_plane, uintptr_t v_plane, int w, int h, int stride, int x, int y);
/* These two need formats that the STM32H7S7 does not have */
void pgx_blit_yuv420_semiplanar(uintptr_t y_plane, uintptr_t uv_plane, int w, int h, int stride, int x, int y);
void pgx_blit_yuv444_packed(uintptr_t image, int w, int h, int stride, int x, int y);

/* =============================================================== neighbours. Source: texture 1 */
/* Three texels in a row. Every colour has its own weights, from 0 to 255 for 1: left, middle, right are kernel[2], [5], [8] for red,
   kernel[1], [4], [7] for green, kernel[0], [3], [6] for blue. */
void pgx_blit_blur(const uint8_t kernel[9], int x, int y, int w, int h);
void pgx_blit_edge(const uint8_t kernel[9], int x, int y, int w, int h);        /* (right - left) * weight of the left one */
/* 3 x 3 texels. Alpha comes from the right upper one. Up to 4 of 255 darker than exact */
void pgx_blit_mean(int x, int y, int w, int h);
void pgx_blit_gauss(int x, int y, int w, int h);

void pgx_blit_sharpen_gauss(int x, int y, int w, int h, float strength);        /* draws nothing. Use pgx_image_sharpen() */
void pgx_blit_sharpen_laplace(int x, int y, int w, int h, float strength);      /* neighbours from wrong rows, to a wrong place, and no strength.
                                                                                   Use pgx_image_sharpen() */
void pgx_blit_median(int w, int h);                                             /* the same. Use pgx_image_median() */

/* =============================================================== colours. Source: texture 1 */
void pgx_blit_contrast_linear(int x, int y, int w, int h, int low, int high);   /* low..high, each 0 to 255, becomes 0..255. Too bright if
                                                                                   high - low < 128, see pgx_table_contrast() */
/* red = r * m[2] + g * m[5] + b * m[8], green = g * m[1] + b * m[4] + r * m[7], blue = b * m[0] + r * m[3] + g * m[6]; 255 = 1 */
void pgx_blit_color_correction(const uint8_t m[9], int x, int y, int w, int h);
void pgx_blit_binary(int x, int y, int w, int h, float threshold);              /* 0..255. For grey images: brighter ones become white, others are not drawn */
void pgx_blit_rgb_to_ycbcr(int w, int h);               /* wrong weights. Use pgx_image_rgb_to_ycbcr() */
void pgx_blit_ycbcr_to_rgb(int w, int h);               /* wrong weights. Use pgx_image_ycbcr_to_rgb() */
#define PGX_EQUALIZE_CALLS 8                            /* so many calls of pgx_blit_hist_equalization() may wait for the GPU */
/* Without effect on more than the darkest colours, the rest becomes black; gamma also exchanges red and blue. Use
   pgx_image_table(). histogram: number of pixels for each value. table: 4096 bytes, or fewer if the rest shall not be written.
   Gamma scales texture 1 to w x h */
void pgx_blit_hist_equalization(int w, int h, const int histogram[256]);
void pgx_blit_gamma(int w, int h, pgx_buffer_t *table);

/* Each pixel shows the texel of texture 1 whose place is in the map, two numbers of 16 bits: 16 * u, 16 * v. format, stride: of the map,
   which becomes texture 2. w, h: of the map; but so much is drawn as texture 1 is large, so both should have the same size. Otherwise use
   pgx_image_warp() */
void pgx_blit_warp(uintptr_t map, int w, int h, pgx_tex_format_t format, int stride, int x, int y);

/* =============================================================== one colour per texel or per image */
void pgx_blit_bayer_L8_to_RGB(int w, int h);            /* sort the values of a sensor (texture 3; blue, green over green,
                                                           red) into their colours, the others are 0. w, h: half the size */
void pgx_blit_debayer(int w, int h);                    /* the same size; fill the gaps, but in wrong places, and add the last
                                                           colour of pgx_set_raster_color(). On the STM32U5G9 most pixels
                                                           stay as they are. Use pgx_image_debayer() */
void pgx_blit_3L8_to_RGB(int w, int h);                 /* red from texture 0, green from 1, blue from 3; to texture 2 */
void pgx_blit_RGB_to_3L8(int w, int h);                 /* from texture 0; red to texture 1, green to 2, blue to 3 */

#ifdef __cplusplus
}
#endif
#include "pgx_nema_names.h"
#endif
