/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* picogfx: vector graphics - paths, strokes, gradients, text from outlines, TSVG files.
 *
 * On a core with vector unit (STM32U5G9) curves go to the GPU as they are. On the others the CPU splits them into
 * chords and the GPU collects the triangles; the picture is the same except for the steps of the edge smoothing.
 *
 * Start with one of the pgx_vg_init functions, after pgx_init(). They set up a stencil of width * height bytes, which
 * must cover the target. Path, paint and gradient objects refer to the arrays given to them and do not copy them.
 */
#ifndef PGX_VG_H
#define PGX_VG_H
#include "pgx_font.h"
#ifdef __cplusplus
extern "C" {
#endif

typedef float pgx_vg_float_t;
#define PGX_VG_HANDLE       void*
#define PGX_VG_PATH_HANDLE  PGX_VG_HANDLE
#define PGX_VG_PAINT_HANDLE PGX_VG_HANDLE
#define PGX_VG_GRAD_HANDLE  PGX_VG_HANDLE

#define PGX_VG_MAJOR_VERSION    0x01U
#define PGX_VG_MINOR_VERSION    0x01U
#define PGX_VG_REVISION_VERSION 0x0EU
#define PGX_VG_IMP_VERSION      0x00241005U
#define PGX_VG_API_VERSION      ((PGX_VG_MAJOR_VERSION << 16) + (PGX_VG_MINOR_VERSION << 8) + (PGX_VG_REVISION_VERSION))
#define PGX_VG_FONT_VERSION     0x02U

/* =============================================================== errors */
#define PGX_VG_ERR_NO_ERROR               0x00000000U
#define PGX_VG_ERR_BAD_HANDLE             0x00000001U
#define PGX_VG_ERR_BAD_BUFFER             0x00000002U
#define PGX_VG_ERR_INVALID_FILL_RULE      0x00000004U
#define PGX_VG_ERR_INVALID_PAINT_TYPE     0x00000008U
#define PGX_VG_ERR_INVALID_VERTEX_DATA    0x00000010U /* also a coordinate that is not a number or infinite */
#define PGX_VG_ERR_NO_RADIAL_ENABLED      0x00000020U /* no unit for them, see pgx_vg_enable_radial_gradients() */
#define PGX_VG_ERR_NO_BOUND_CL            0x00000040U
#define PGX_VG_ERR_INVALID_ARGUMENTS      0x00000080U
#define PGX_VG_ERR_INVALID_ARC_DATA       0x00000100U /* arc without length; its path is not painted */
#define PGX_VG_ERR_CL_FULL                0x00000200U
#define PGX_VG_ERR_DRAW_OUT_OF_BOUNDS     0x00000400U /* a path without segments */
#define PGX_VG_ERR_INVALID_MASKING_OBJ    0x00000800U
#define PGX_VG_ERR_INVALID_MASKING_FORMAT 0x00001000U
#define PGX_VG_ERR_INVALID_LUT_IDX_FORMAT 0x00002000U
#define PGX_VG_ERR_COORDS_OUT_OF_RANGE    0x00004000U /* see pgx_vg_handle_large_coords() */
#define PGX_VG_ERR_EMPTY_TSVG             0x00008000U
#define PGX_VG_ERR_NO_BOUND_FONT          0x00010000U
#define PGX_VG_ERR_UNSUPPORTED_FONT       0x00020000U
#define PGX_VG_ERR_NON_INVERTIBLE_MATRIX  0x00040000U
#define PGX_VG_ERR_INVALID_GRAD_STOPS     0x00080000U
#define PGX_VG_ERR_NO_INIT                0x00100000U
#define PGX_VG_ERR_INVALID_STROKE_WIDTH   0x00200000U
#define PGX_VG_ERR_INVALID_OPACITY        0x00400000U
#define PGX_VG_ERR_INVALID_CAP_STYLE      0x00800000U
#define PGX_VG_ERR_INVALID_JOIN_STYLE     0x01000000U
#define PGX_VG_ERR_INVALID_STENCIL_SIZE   0x02000000U
#define PGX_VG_ERR_DEPRECATED_FONT        0x04000000U
uint32_t pgx_vg_get_error(void); /* all errors since the last call; clears them */

/* =============================================================== start */
void pgx_vg_init(int width, int height);
void pgx_vg_init_stencil_pool(int width, int height, int pool);
/* stencil of the application: width * height bytes, both rounded up to multiples of 4 */
void pgx_vg_init_stencil_prealloc(int width, int height, pgx_buffer_t stencil_bo);
void pgx_vg_reinit(void); /* after the GPU was without power */
void pgx_vg_deinit(void); /* only after the GPU has finished */
/* in every further thread, if PGX_THREAD_LOCAL is used; followed by a stencil of its own */
void pgx_vg_thread_init(void);
/* another stencil, e.g. for another size. One that the library has allocated is freed. */
void pgx_vg_bind_stencil(int width, int height);
void pgx_vg_bind_stencil_pool(int width, int height, int pool);
void pgx_vg_bind_stencil_prealloc(int width, int height, pgx_buffer_t stencil_bo);

/* =============================================================== settings */
#define PGX_VG_FILL_DRAW     0x00U
#define PGX_VG_STROKE        0x00U /* draw the outline */
#define PGX_VG_FILL_EVEN_ODD 0x01U
#define PGX_VG_FILL_NON_ZERO 0x02U            /* cores without vector unit count up to 7 windings at one place */
void pgx_vg_set_fill_rule(uint8_t fill_rule); /* default: non-zero */
uint32_t pgx_vg_set_global_matrix(pgx_matrix3x3_t m); /* applied after the matrix of the path */
void pgx_vg_reset_global_matrix(void);
/* Default PGX_BL_SRC_OVER, for colours that are multiplied by alpha already: for others add PGX_BLOP_SRC_PREMULT. Works
   with every mode: where the shape does not cover, the target stays. Of the operations (PGX_BLOP_...) SRC_PREMULT is
   meant for it. The others act like in the original library: all of them on shapes that are drawn without stencil, only
   some on paths and text. */
void pgx_vg_set_blend(uint32_t blend);

#define PGX_VG_QUALITY_BETTER  0x00U
#define PGX_VG_QUALITY_FASTER  0x01U /* coarser curves */
#define PGX_VG_QUALITY_MAXIMUM 0x02U /* finer curves */
#define PGX_VG_QUALITY_NON_AA  0x10U /* may be combined with the others: edges without smoothing */
void pgx_vg_set_quality(uint8_t quality);

#define PGX_VG_CAP_BUTT   0x00U
#define PGX_VG_CAP_ROUND  0x01U
#define PGX_VG_CAP_SQUARE 0x02U
#define PGX_VG_CAP_MAX    0x03U
#define PGX_VG_JOIN_BEVEL 0x00U
#define PGX_VG_JOIN_MITER 0x01U
#define PGX_VG_JOIN_ROUND 0x02U
#define PGX_VG_JOIN_MAX   0x03U
void pgx_vg_stroke_set_width(float width); /* default 1. Below one pixel: one pixel wide and paler */
void pgx_vg_stroke_set_cap_style(uint8_t start_cap_style, uint8_t end_cap_style);
void pgx_vg_stroke_set_join_style(uint8_t join_style);
void pgx_vg_stroke_set_miter_limit(float miter_limit); /* default 4 */
/* Strokes thinner than a pixel are drawn straight to the target, so where translucent pieces meet or cross, pixels are
   mixed twice. With 1 they go through the stencil: every pixel is mixed once, at about ten times the cost. */
void pgx_vg_set_exact_thin_lines(int enable);
/* The original library draws two things in paths wrongly, and so does this one: an ellipse is turned by up to 3 degrees
   too far if the matrix turns or mirrors, and with strokes the corner at the start of a closed part is missing if
   another part follows. With 1 both are right. Circles and paths of one part are right anyway. */
void pgx_vg_set_exact_paths(int enable);
/* Lengths of dash, gap, dash, gap ... The array must stay valid. Size 0 = solid. A single length is used for both; of
   any other odd number of lengths the last one is ignored, unlike in SVG, which repeats the list. */
void pgx_vg_stroke_set_dash_pattern(const float* dash_pattern, size_t dash_pattern_size);
void pgx_vg_stroke_set_dash_phase(float dash_phase);
/* 1: every part of a path begins with the phase again. 0 (default): it begins with the rest of the dash or gap in which
   the part before it ended, as a dash. */
void pgx_vg_stroke_reset_dash_phase(uint8_t enable);

/* A mask (A1, A2, A4 or A8) multiplies the coverage of paths and text; outside of it nothing is drawn.
   Its pixels are never interpolated. Like in the original library pgx_vg_masking() has no effect on shapes that are
   drawn without stencil: rectangles, circles, ellipses, rings and lines in most cases. With pgx_vg_masking_all() the
   mask acts on them, too. */
void pgx_vg_masking(uint8_t masking);
void pgx_vg_masking_all(uint8_t masking);
uint32_t pgx_vg_set_mask(pgx_img_obj_t* mask_obj);
/* also A1LE, A2LE and A4LE, which the original library refuses */
uint32_t pgx_vg_set_mask_any_order(pgx_img_obj_t* mask_obj);
void pgx_vg_set_mask_translation(float x, float y);

/* Paths, lines and all shapes that need the stencil, such as rounded rectangles with a gradient, are refused with
   PGX_VG_ERR_COORDS_OUT_OF_RANGE if they are visible and reach too far outside, see pgx_vg_get_coord_limits().
   With enable = 1 they are cut instead. That needs a buffer of the program or allow_internal_alloc = 1, otherwise it is
   PGX_VG_ERR_BAD_BUFFER. This library does not use the buffer, but asks for it like the original one. */
void pgx_vg_handle_large_coords(uint8_t enable, uint8_t allow_internal_alloc);
uint32_t pgx_vg_bind_clip_coords_buffer(void* segs, uint32_t segs_size, void* data, uint32_t data_size);
/* segs and data are buffer objects (pgx_buffer_t*) */
uint32_t pgx_vg_bind_clip_coords_buf(void* segs, uint32_t segs_size_bytes, void* data, uint32_t data_size_bytes)
    PGX_OLD("use pgx_vg_bind_clip_coords_buffer");
void pgx_vg_unbind_clip_coords_buf(void);
void pgx_vg_get_coord_limits(float* min_coord, float* max_coord);

/* =============================================================== paths */
#define PGX_VG_PRIM_CLOSE             0x00U /* values in data: */
#define PGX_VG_PRIM_MOVE              0x01U /* x, y */
#define PGX_VG_PRIM_LINE              0x02U /* x, y */
#define PGX_VG_PRIM_HLINE             0x03U /* x */
#define PGX_VG_PRIM_VLINE             0x04U /* y */
#define PGX_VG_PRIM_BEZIER_QUAD       0x05U /* control point, end point */
#define PGX_VG_PRIM_BEZIER_CUBIC      0x06U /* two control points, end point */
#define PGX_VG_PRIM_BEZIER_SQUAD      0x07U /* end point; control point mirrored from the last segment */
#define PGX_VG_PRIM_BEZIER_SCUBIC     0x08U /* second control point, end point */
#define PGX_VG_PRIM_ARC               0x09U /* rx, ry, rotation, end point */
#define PGX_VG_PRIM_POLYGON           0x0AU /* number of the values that follow, points; is closed */
#define PGX_VG_PRIM_POLYLINE          0x0BU /* the same, stays open */
#define PGX_VG_PRIM_MASK              0x0FU
#define PGX_VG_REL                    0x10U /* coordinates relative to the end of the last segment */
#define PGX_VG_ARC_LARGE              0x20U
#define PGX_VG_ARC_CW                 0x40U
#define PGX_VG_PRIM_SCCWARC           (PGX_VG_PRIM_ARC)
#define PGX_VG_PRIM_SCWARC            (PGX_VG_PRIM_ARC | PGX_VG_ARC_CW)
#define PGX_VG_PRIM_LCCWARC           (PGX_VG_PRIM_ARC | PGX_VG_ARC_LARGE)
#define PGX_VG_PRIM_LCWARC            (PGX_VG_PRIM_ARC | PGX_VG_ARC_CW | PGX_VG_ARC_LARGE)
#define PGX_VG_PRIM_MOVE_REL          (PGX_VG_PRIM_MOVE | PGX_VG_REL)
#define PGX_VG_PRIM_LINE_REL          (PGX_VG_PRIM_LINE | PGX_VG_REL)
#define PGX_VG_PRIM_HLINE_REL         (PGX_VG_PRIM_HLINE | PGX_VG_REL)
#define PGX_VG_PRIM_VLINE_REL         (PGX_VG_PRIM_VLINE | PGX_VG_REL)
#define PGX_VG_PRIM_BEZIER_QUAD_REL   (PGX_VG_PRIM_BEZIER_QUAD | PGX_VG_REL)
#define PGX_VG_PRIM_BEZIER_CUBIC_REL  (PGX_VG_PRIM_BEZIER_CUBIC | PGX_VG_REL)
#define PGX_VG_PRIM_BEZIER_SQUAD_REL  (PGX_VG_PRIM_BEZIER_SQUAD | PGX_VG_REL)
#define PGX_VG_PRIM_BEZIER_SCUBIC_REL (PGX_VG_PRIM_BEZIER_SCUBIC | PGX_VG_REL)
#define PGX_VG_PRIM_SCCWARC_REL       (PGX_VG_PRIM_SCCWARC | PGX_VG_REL)
#define PGX_VG_PRIM_SCWARC_REL        (PGX_VG_PRIM_SCWARC | PGX_VG_REL)
#define PGX_VG_PRIM_LCCWARC_REL       (PGX_VG_PRIM_LCCWARC | PGX_VG_REL)
#define PGX_VG_PRIM_LCWARC_REL        (PGX_VG_PRIM_LCWARC | PGX_VG_REL)
#define PGX_VG_PRIM_POLYGON_REL       (PGX_VG_PRIM_POLYGON | PGX_VG_REL)
#define PGX_VG_PRIM_POLYLINE_REL      (PGX_VG_PRIM_POLYLINE | PGX_VG_REL)
PGX_VG_PATH_HANDLE pgx_vg_path_create(void);
void pgx_vg_path_destroy(PGX_VG_PATH_HANDLE path);
void pgx_vg_path_clear(PGX_VG_PATH_HANDLE path);
void pgx_vg_path_set_shape(PGX_VG_PATH_HANDLE path, const size_t seg_size, const uint8_t* seg, const size_t data_size,
                           const pgx_vg_float_t* data);
void pgx_vg_path_set_shape_and_bbox(PGX_VG_PATH_HANDLE path, const size_t seg_size, const uint8_t* seg,
                                    const size_t data_size,
                                    /* min x, min y, max x, max y */
                                    const pgx_vg_float_t* data, const pgx_vg_float_t* bbox);
void pgx_vg_path_set_matrix(PGX_VG_PATH_HANDLE path, pgx_matrix3x3_t m);
uint32_t pgx_vg_verify_path(PGX_VG_PATH_HANDLE path); /* looks for values that are no numbers */

/* =============================================================== paints */
#define PGX_VG_PAINT_COLOR          0x00U
#define PGX_VG_PAINT_FILL           0x00U
#define PGX_VG_PAINT_GRAD_LINEAR    0x01U
#define PGX_VG_PAINT_TEXTURE        0x02U
#define PGX_VG_PAINT_GRAD_RADIAL    0x03U
#define PGX_VG_PAINT_GRAD_CONICAL   0x04U
#define PGX_VG_PAINT_MAX_GRAD_STOPS (32)
PGX_VG_PAINT_HANDLE pgx_vg_paint_create(void);
void pgx_vg_paint_destroy(PGX_VG_PAINT_HANDLE paint);
void pgx_vg_paint_clear(PGX_VG_PAINT_HANDLE paint);
void pgx_vg_paint_set_type(PGX_VG_PAINT_HANDLE paint, uint8_t type);
/* 1: the paint moves with the path; 0 (default): only with the global matrix */
void pgx_vg_paint_lock_tran_to_path(PGX_VG_PAINT_HANDLE paint, int locked);
void pgx_vg_paint_set_paint_color(PGX_VG_PAINT_HANDLE paint, uint32_t rgba);
void pgx_vg_paint_set_opacity(PGX_VG_PAINT_HANDLE paint, float opacity);
void pgx_vg_paint_set_stroke_width(PGX_VG_PAINT_HANDLE paint, float stroke_width)
    PGX_OLD("use pgx_vg_stroke_set_width");
void pgx_vg_paint_set_tex_matrix(PGX_VG_PAINT_HANDLE paint, pgx_matrix3x3_t m);
void pgx_vg_paint_set_tex(PGX_VG_PAINT_HANDLE paint, pgx_img_obj_t* tex);
void pgx_vg_paint_set_lut_tex(PGX_VG_PAINT_HANDLE paint, pgx_img_obj_t* lut_palette, pgx_img_obj_t* lut_indices);
/* PGX_TEX_CLAMP, _REPEAT or _MIRROR say what follows after the end. On cores without radial unit (see
   pgx_get_capabilities()) a radial gradient always clamps. The conical one begins at the right and runs towards
   positive y. */
void pgx_vg_paint_set_grad_linear(PGX_VG_PAINT_HANDLE paint, PGX_VG_GRAD_HANDLE grad, float x0, float y0, float x1,
                                  float y1, pgx_tex_mode_t sampling_mode);
void pgx_vg_paint_set_grad_conical(PGX_VG_PAINT_HANDLE paint, PGX_VG_GRAD_HANDLE grad, float cx, float cy,
                                   pgx_tex_mode_t sampling_mode);
/* Cores without a unit for radial gradients draw the colour of the paint instead and report
   PGX_VG_ERR_NO_RADIAL_ENABLED, like the original library. With 1 they draw the gradient with a table of 16 KB.
   Call it after pgx_vg_init() and before pgx_vg_paint_set_type(), as paints take the setting over there. */
void pgx_vg_enable_radial_gradients(int enable);
void pgx_vg_paint_set_grad_radial(PGX_VG_PAINT_HANDLE paint, PGX_VG_GRAD_HANDLE grad, float x0, float y0, float r,
                                  pgx_tex_mode_t sampling_mode);
/* The colours of the conical gradient follow an approximation of the angle, up to 4 degrees off, and no matrix. The
   exact one follows the true angle and the matrices, like the other paints. */
void pgx_vg_paint_set_grad_conical_exact(PGX_VG_PAINT_HANDLE paint, PGX_VG_GRAD_HANDLE grad, float cx, float cy,
                                         pgx_tex_mode_t sampling_mode);
void pgx_vg_paint_set_grad_radial2(PGX_VG_PAINT_HANDLE paint, PGX_VG_GRAD_HANDLE grad, float x0, float y0, float rx,
                                   float ry, pgx_tex_mode_t sampling_mode);

#define PGX_VG_GRAD_QUALITY_FASTER  0x00000040U
#define PGX_VG_GRAD_QUALITY_BETTER  0x00000100U
#define PGX_VG_GRAD_QUALITY_MAXIMUM 0x00000200U
#define PGX_VG_GRAD_DEFAULT_ALGO    0x00U
#define PGX_VG_GRAD_ACCURATE_ALGO   0x01U
#define PGX_VG_GRAD_ALGO_MAX        0x02U
/* Number of colours that a gradient is divided into, 2 to 2048, for gradients set from now on (default 64). With
   PGX_VG_GRAD_ACCURATE_ALGO pgx_vg_grad_set() does the same as pgx_vg_grad_set_accurate(). */
void pgx_vg_set_grad_quality(uint32_t grad_quality, uint8_t grad_algo);
PGX_VG_GRAD_HANDLE pgx_vg_grad_create(void);
void pgx_vg_grad_destroy(PGX_VG_GRAD_HANDLE grad); /* only after the GPU has finished */
/* stops: rising from 0 to 1; if one is smaller than the one before, the gradient is grey. Both functions copy the
   values. The accurate one does not mix the colours beyond a stop, which shows where two stops are at the same place;
   its first stop has to be at 0 and its last one at 1. Otherwise it leaves holes at the stops, like the original
   library; pgx_vg_grad_set_exact() is the same function without this error. Both write to the bound command list, as
   the GPU draws the colours. */
void pgx_vg_grad_set(PGX_VG_GRAD_HANDLE grad, int stops_count, float* stops, pgx_color_var_t* colors);
void pgx_vg_grad_set_accurate(PGX_VG_GRAD_HANDLE grad, int stops_count, const float* stops,
                              const pgx_color_var_t* colors);
void pgx_vg_grad_set_exact(PGX_VG_GRAD_HANDLE grad, int stops_count, const float* stops, const pgx_color_var_t* colors);

/* =============================================================== drawing. All return an error code, 0 = good */
/* Everything here uses the first two rows of a matrix only, like the original library. pgx_vg_draw_path_perspective()
   uses the third one too. */
uint32_t pgx_vg_draw_path(PGX_VG_PATH_HANDLE path, PGX_VG_PAINT_HANDLE paint);
uint32_t pgx_vg_draw_path_perspective(PGX_VG_PATH_HANDLE path, PGX_VG_PAINT_HANDLE paint);
uint32_t pgx_vg_draw_line(float x1, float y1, float x2, float y2, pgx_matrix3x3_t m, PGX_VG_PAINT_HANDLE paint);
uint32_t pgx_vg_draw_rect(float x, float y, float width, float height, pgx_matrix3x3_t m, PGX_VG_PAINT_HANDLE paint);
uint32_t pgx_vg_draw_rounded_rect(float x, float y, float width, float height, float rx, float ry, pgx_matrix3x3_t m,
                                  PGX_VG_PAINT_HANDLE paint);
uint32_t pgx_vg_draw_ellipse(float cx, float cy, float rx, float ry, pgx_matrix3x3_t m, PGX_VG_PAINT_HANDLE paint);
uint32_t pgx_vg_draw_circle(float cx, float cy, float r, pgx_matrix3x3_t m, PGX_VG_PAINT_HANDLE paint);
/* Arc from angle_start to the larger angle_end, as wide as the stroke width, with its caps. Keep the start between -360
   and 360: like the original library this function takes full turns from it, but not from the end. */
uint32_t pgx_vg_draw_ring(float cx, float cy, float ring_radius, float angle_start, float angle_end,
                          PGX_VG_PAINT_HANDLE paint);
/* The ring above ignores the global matrix, like in the original library. This one follows it, and a matrix of its own
   (or 0), and the start can be any angle */
uint32_t pgx_vg_draw_ring_transformed(float cx, float cy, float ring_radius, float angle_start, float angle_end,
                                      pgx_matrix3x3_t m, PGX_VG_PAINT_HANDLE paint);
uint32_t pgx_vg_draw_ring_generic(float cx, float cy, float ring_radius, float angle_start, float angle_end,
                                  PGX_VG_PAINT_HANDLE paint, uint8_t has_caps) PGX_OLD("use pgx_vg_draw_ring");

/* =============================================================== below the usual interface
   Exported by the original library, but not declared in its headers */
/* without matrix and stroke, whole numbers */
void pgx_vg_path_get_bbox(PGX_VG_PATH_HANDLE path, float* min_x, float* min_y, float* max_x, float* max_y);
void pgx_vg_set_error(uint32_t error);    /* add bits to those that pgx_vg_get_error() will return */
void* pgx_vg_get_context(void);           /* internal state of this thread; its layout may change with every version */
const pgx_buffer_t* pgx_vg_get_lut(void); /* colours of the gradient that was prepared last, or 0 */
const pgx_buffer_t* pgx_vg_get_stencil(void);

/* =============================================================== TSVG files */
#define PGX_VG_TSVG_DISABLE_NONE    0x00000000U
#define PGX_VG_TSVG_DISABLE_CAPS    0x00000001U
#define PGX_VG_TSVG_DISABLE_JOINS   0x00000002U
#define PGX_VG_TSVG_DISABLE_DASHING 0x00000003U /* and with them caps and joins */
/* Calls add up, NONE changes nothing. One setting for each thread; pgx_init() and pgx_vg_init() set it back. */
void pgx_vg_tsvg_disable_feature(uint32_t feature);
void pgx_vg_draw_tsvg(const void* buffer); /* the buffer is trusted: offsets in it are not checked against its size */
/* The same with a style of its own for each shape and the user's one afterwards. pgx_vg_draw_tsvg(), like the original
   library, lets the stroke style of a file go on into the shapes without one and into whatever is drawn afterwards. */
void pgx_vg_draw_tsvg_isolated(const void* buffer);
void pgx_vg_get_tsvg_resolution(const void* buffer, uint32_t* width, uint32_t* height);

/* =============================================================== text from outlines. Strings are UTF-8 */
#define PGX_VG_ALIGNX_LEFT    0x00U
#define PGX_VG_ALIGNX_RIGHT   0x01U
#define PGX_VG_ALIGNX_CENTER  0x02U
#define PGX_VG_ALIGNX_JUSTIFY 0x03U
#define PGX_VG_ALIGNX_MASK    0x03U
#define PGX_VG_ALIGNY_TOP     0x00U
#define PGX_VG_ALIGNY_BOTTOM  0x04U
#define PGX_VG_ALIGNY_CENTER  0x08U
#define PGX_VG_ALIGNY_JUSTIFY 0x0cU
#define PGX_VG_ALIGNY_MASK    0x0cU
#define PGX_VG_TEXT_WRAP      0x10U
#define PGX_VG_CHAR_LTR       0x00U /* the character is at the right of x */
#define PGX_VG_CHAR_RTL       0x01U /* at the left of x */
#define PGX_VG_CHAR_TTB       0x00U /* y is the base line */
#define PGX_VG_CHAR_BTT       0x02U /* one line height above y */

typedef struct pgx_vg_kern_pair_s {
    const uint32_t left; /* character before this one */
    const float x_offset;
} pgx_vg_kern_pair_t;

typedef struct pgx_vg_glyph_s {
    const uint32_t data_offset;
    const size_t data_length;
    const uint32_t segment_offset;
    const size_t segment_length;
    const float xAdvance;
    const uint32_t kern_offset;
    const uint8_t kern_length;
    const int16_t bbox_xmin, bbox_ymin, bbox_xmax, bbox_ymax;
} pgx_vg_glyph_t;

typedef struct pgx_vg_font_range_s {
    const uint32_t first, last;
    const pgx_vg_glyph_t* glyphs;
} pgx_vg_font_range_t; /* the list of ranges ends with glyphs = 0 */

typedef struct pgx_vg_font_s { /* all lengths in font units, y points up */
    const uint32_t version;
    const pgx_vg_font_range_t* ranges;
    const pgx_vg_float_t* data;
    const size_t data_length;
    const uint8_t* segment;
    const size_t segment_length;
    const float size;     /* distance of lines */
    const float xAdvance; /* of missing characters, only when text is measured: drawing skips them without a gap */
    const float ascender, descender;
    const pgx_vg_kern_pair_t* kern_pairs;
    uint32_t flags;
    const uint32_t units_per_em; /* since version 2; 0 = 2048 */
} pgx_vg_font_t;

void pgx_vg_bind_font(pgx_vg_font_t* font);
/* Points at 96 dpi: 72 = 96 pixels per em. Without it, one unit is one pixel. Goes by the font that is bound then, so
   it is needed again for a font with another units_per_em. */
void pgx_vg_set_font_size(float size);
void pgx_vg_print(PGX_VG_PAINT_HANDLE paint, const char* str, float x, float y, float w, float h, uint32_t align,
                  pgx_matrix3x3_t m);
/* returns the number of lines */
int pgx_vg_string_get_bbox(const char* str, float* w, float* h, float max_w, uint32_t wrap);
int pgx_vg_get_ascender_pt(void);
/* returns the advance */
float pgx_vg_print_char(PGX_VG_PAINT_HANDLE paint, char ch, float x, float y, pgx_matrix3x3_t m, uint32_t orientation);
/* Bitmap font with 8 bits per pixel; size as in pgx_vg_set_font_size(). The bitmaps are drawn by the bound command
   list: the font can be used in this list or later ones, by the CPU after the list has been run. 0 = no memory, the
   list is full, a glyph is larger than the stencil or 255 pixels wide, begins more than 128 pixels away from its place,
   or a height or advance is more than 255. */
pgx_font_t* pgx_vg_generate_raster_font(int size, int pool);
/* The same with smooth edges on every core. Cores without vector unit cannot write 8 bits of alpha: with the function
   above, as with the original library, groups of four pixels at the edges get the same value there. */
pgx_font_t* pgx_vg_generate_raster_font_exact(int size, int pool);
void pgx_vg_destroy_raster_font(pgx_font_t* font);

#ifdef __cplusplus
}
#endif
#include "pgx_nema_names.h"
#endif
