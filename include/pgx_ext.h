/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* picogfx: functions beyond the original interface.
 *
 * Everything here works on both known variants unless a comment says otherwise. All functions use the bound command
 * list.
 *
 * What is drawn to the bound target respects the clip rectangle. The functions pgx_image_... write to an image of their
 * own, always the whole of it. Both keep the state of the caller (target, textures, blend mode, constants, clip
 * rectangle); the exception is pgx_set_shader(), which replaces the blend mode.
 */
#ifndef PGX_EXT_H
#define PGX_EXT_H
#include "pgx.h"
#ifdef __cplusplus
extern "C" {
#endif

/* =============================================================== what the GPU can do */
typedef struct pgx_capabilities_s {
    uint32_t config, configh;  /* CONFIG and CONFIGH as read */
    uint8_t program_words;     /* 16 or 32 */
    uint8_t vector_unit;       /* draws curves and winding numbers itself */
    uint8_t radial;            /* radial gradients in the texture unit */
    uint8_t dither;            /* dithering while a target is written */
    uint8_t coverage_register; /* r3 holds the coverage at the start of a program */
} pgx_capabilities_t;

pgx_capabilities_t pgx_get_capabilities(void); /* valid after pgx_init() */

/* Which setting of PGX_GPU fits the GPU that is there? It does not matter for which one the library was compiled. Call
   it after pgx_init(), also if that has failed because of the wrong setting. */
int pgx_detect_gpu(void);         /* PGX_GPU_KNOWN | features, or PGX_GPU_AUTO if no GPU was found */
const char* pgx_gpu_option(void); /* the same as an option for the compiler, e.g. "-DPGX_GPU=PGX_GPU_H7RS" */

#define PGX_USE_SOURCE 1
#define PGX_USE_TARGET 2
int pgx_format_supported(pgx_tex_format_t format, int use); /* use: PGX_USE_... ; 1 if all of them work on this GPU */

/* =============================================================== jobs */
/* 1 if the GPU has finished the list, or if it was never submitted. Does not wait */
int pgx_cl_done(const pgx_cmdlist_t* cl);
int pgx_wait_idle(void); /* wait for everything that was submitted. 0 = good */

/* =============================================================== images */
typedef struct pgx_image_s {
    uintptr_t base; /* address for the GPU */
    uint16_t w, h;
    int32_t stride; /* -1 = calculated */
    pgx_tex_format_t format;
} pgx_image_t;

/* Both return 0, or -1 if a format is not possible or the images do not fit. Copies convert between formats. */
int pgx_image_copy(const pgx_image_t* dst, const pgx_image_t* src); /* same size */
/* bilinear; below half the size texels are skipped */
int pgx_image_scale(const pgx_image_t* dst, const pgx_image_t* src);

/* Smooth an image. level 1..5: standard deviation 0.7, 1.6, 3.2, 6.5, 13 pixels; cost: level * 6 texture reads per
   pixel. tmp has the size of dst and holds intermediate results. dst may be src. Colours with alpha should be
   premultiplied. All images need the same size; dst and tmp should have 8 bits per channel. Values are cut off, not
   rounded, so an area may become up to about one level darker per pass. */
int pgx_image_blur(const pgx_image_t* dst, const pgx_image_t* tmp, const pgx_image_t* src, int level);

/* What the functions of the original library with similar names should do (pgx_filter.h). All of them work on both
   variants and use one pass for the whole image, dst and tmp must have the size of src, and the results are 0 or -1 as
   above. */
/* BT.601, 0..255; red = y, green = cb, blue = cr */
int pgx_image_rgb_to_ycbcr(const pgx_image_t* dst, const pgx_image_t* src);
int pgx_image_ycbcr_to_rgb(const pgx_image_t* dst, const pgx_image_t* src);

/* Add the difference between a pixel and the mean value around it. strength: 0 to 1. dst must not be src */
typedef enum pgx_sharpen_e {
    PGX_SHARPEN_GAUSS = 0,  /* of 3 x 3 pixels, those in the middle count more */
    PGX_SHARPEN_LAPLACE = 1 /* of the four neighbours */
} pgx_sharpen_t;

int pgx_image_sharpen(const pgx_image_t* dst, const pgx_image_t* src, pgx_sharpen_t kind, float strength);

/* Remove single wrong pixels: the middle one of three in a row, then of three in a column. tmp holds the first result;
   dst may be src */
int pgx_image_median(const pgx_image_t* dst, const pgx_image_t* tmp, const pgx_image_t* src);
/* Picture of a sensor (PGX_L8; blue, green over green, red) to colours, bilinear. Five passes. tmp needs 8 bits per
   channel */
int pgx_image_debayer(const pgx_image_t* dst, const pgx_image_t* tmp, const pgx_image_t* src);

/* Each pixel of dst shows the texel of src whose place is in map, which has the size of dst and 4 bytes per pixel in
   the format PGX_RGBA8888: 16 * u + (16 * v << 16). mode: of the texture src, for example PGX_FILTER_BL */
int pgx_image_warp(const pgx_image_t* dst, const pgx_image_t* src, const pgx_image_t* map, uint32_t mode);

/* Replace every value of red, green and blue by another one: table[old] = new. The functions below fill the 256 values,
   and pgx_table_store() brings them to a buffer of 256 bytes in the order that the GPU needs. dst may be src. */
int pgx_image_table(const pgx_image_t* dst, const pgx_image_t* src, const pgx_buffer_t* table);
int pgx_table_store(pgx_buffer_t* table, const uint8_t values[256]); /* 0 = good, -1 = no memory or too small */
void pgx_table_gamma(uint8_t values[256], float exponent);
void pgx_table_contrast(uint8_t values[256], int low, int high);        /* low..high becomes 0..255 */
void pgx_table_equalize(uint8_t values[256], const int histogram[256]); /* number of pixels for each value */

/* Bring a palette of up to 256 entries into the order that PGX_BLOP_LUT needs. entry_size: 2 or 4 bytes. dst has 256
   entries and must not be src. Entries beyond count become 0. */
void pgx_palette_swizzle(void* dst, const void* src, int count, int entry_size);

/* =============================================================== drawing */
#define PGX_CLIP_DEPTH 8
int pgx_clip_push(int32_t x, int32_t y, uint32_t w, uint32_t h); /* intersect with the current one. -1 = too deep */
int pgx_clip_pop(void);                                          /* -1 = nothing there */

/* with the blend mode for fills */
void pgx_fill_rect_hgradient(int x, int y, int w, int h, uint32_t left, uint32_t right);
void pgx_fill_rect_vgradient(int x, int y, int w, int h, uint32_t top, uint32_t bottom);

/* Bound source image with borders that keep their size; the middle parts are stretched. */
void pgx_blit_nine_patch(int x, int y, int w, int h, int left, int top, int right, int bottom);

/* screen position, depth for perspective (1 = none), texel position */
typedef struct pgx_vertex_s {
    float x, y, w, u, v;
} pgx_vertex_t;

/* Triangles of the bound source image. index = 0: vertices in order. Triangles with a depth <= 0 are left out. */
void pgx_blit_mesh(const pgx_vertex_t* vertices, const uint16_t* index, int triangles);

/* Soft shadow or glow of a rounded rectangle. create() draws a small mask into memory it allocates; then any number of
   shadows of any size can be drawn from it. radius: of the corners, level: as in pgx_image_blur(). */
typedef struct pgx_shadow_s {
    pgx_buffer_t bo;
    int16_t size, border, margin;
} pgx_shadow_t;

/* radius 0 to 256, level 1 to 5. 0 = good, -1 = no memory, no bound list or a wrong value. Needs 2 * n * n bytes with
   n = 2 * (radius + 2 * m + 1) + 2, rounded up to a multiple of 4, and m = 1, 3, 7, 15, 31 for level 1 to 5. */
int pgx_shadow_create(pgx_shadow_t* s, int radius, int level);
/* x, y, w, h: the rectangle that casts it */
void pgx_shadow_draw(const pgx_shadow_t* s, int x, int y, int w, int h, uint32_t rgba);
void pgx_shadow_destroy(pgx_shadow_t* s); /* only when the GPU has finished */

/* =============================================================== own programs
   A program made by nemac (see nemac/README.md):
       #include "contrast.h"
       uint32_t c[4];
       contrast_constants(c, 40);
       pgx_set_shader(contrast_code, CONTRAST_WORDS, CONTRAST_CODEPTR, c, PGX_TEX1, PGX_BL_SRC);
       pgx_blit(0, 0);
   fg: texture that blits take their size from. blending_mode: applied to the result, without PGX_BLOP_ flags except the
   DST_CKEY ones. The program stays active until pgx_set_blend() or the next pgx_set_shader(). -1 = it is too long for
   this GPU, or it has no valid end and would hang the GPU. */
int pgx_set_shader(const uint32_t (*code)[2], int words, uint32_t codeptr, const uint32_t constants[4], pgx_tex_t fg,
                   uint32_t blending_mode);

/* =============================================================== looking into command lists */
typedef struct pgx_cl_stats_s {
    uint32_t words; /* length including called and continued lists */
    uint32_t draws, texture_binds, program_words, matrix_writes, waits;
} pgx_cl_stats_t;

typedef enum pgx_check_e {
    PGX_CHECK_GOOD = 0,
    PGX_CHECK_LENGTH = 1,      /* odd or no length, or a list that calls itself */
    PGX_CHECK_ALIGNMENT = 2,   /* a called list does not begin at a multiple of 8 bytes */
    PGX_CHECK_REGISTER = 3,    /* no address of a register, or one that hangs the command processor */
    PGX_CHECK_FORBIDDEN = 4,   /* registers that a list must not write */
    PGX_CHECK_UNSUPPORTED = 5, /* this variant of the GPU does not have it */
    PGX_CHECK_NESTING = 6,     /* too many lists that call each other */
    PGX_CHECK_PROGRAM = 7      /* drawing with a program that never ends */
} pgx_check_t;

/* Read a list as the GPU would and look for contents that hang or upset it. Called and continued lists are followed
   with pgx_phys2virt(); outside of all pools the addresses have to be the same for the CPU and the GPU. stats and
   position (index of the problematic word, in the list where it was found) may be 0. */
pgx_check_t pgx_cl_check(pgx_cmdlist_t* cl, pgx_cl_stats_t* stats, int* position);

#ifdef __cplusplus
}
#endif
#endif
