/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Image filters and colour conversions. The programs are explained in tools/make_filters.py. HARDWARE.md chapter 5 and
   appendix B. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize("O3", "no-tree-loop-distribute-patterns", "align-functions=16")
#endif

#include "pgx_internal.h"
#include "pgx_ext.h"
#include "pgx_filter.h"
#include "pgx_filter_code.h"

#define CHANGED   (PGX_LOST_BLEND | PGX_LOST_CONST)
#define USE(name) use(code_##name, (int)(sizeof code_##name / sizeof *code_##name), START_##name)

/* Before a filter: the textures and the clip rectangle of the user, no blending, no matrix mode left over */
static bool begin(void) {
    if (!pgx_i.cl) {
        pgx_i_error(PGX_ERR_NO_BOUND_CL);
        return false;
    }

    pgx_i_nothing_left();
    if (pgx_i.lost)
        pgx_i_restore(PGX_LOST_CLIP | PGX_LOST_TEX(0) | PGX_LOST_TEX(1) | PGX_LOST_TEX(2) | PGX_LOST_TEX(3));
    if (pgx_i.keep_state)
        pgx_i.lost |= CHANGED;
    else { /* the original library leaves its program and constants behind */
        pgx_i.lost &= ~CHANGED;
        pgx_i.left = CHANGED;
    }

    pgx_i_set(PGX_REG_ROP, 1);

    return true;
}

static void use(const pgx_word* w, int n, uint32_t start) {
    pgx_i_code(start | (uint32_t)pgx_i_program(w, n));
}

static void constants(uint32_t c0, uint32_t c1, uint32_t c2, uint32_t c3) {
    pgx_i_set(PGX_REG_CONST(0), c0);
    pgx_i_set(PGX_REG_CONST(1), c1);
    pgx_i_set(PGX_REG_CONST(2), c2);
    pgx_i_set(PGX_REG_CONST(3), c3);
}

/* the pixels from x0, y0 up to, but not including, x1, y1 */
static void draw(int x0, int y0, int x1, int y1) {
    x0 = pgx_i_max(x0, 0);
    y0 = pgx_i_max(y0, 0);
    if (x0 >= x1 || y0 >= y1)
        return;

    uint32_t* p = pgx_i_room(6);
    if (!p)
        return;

    pgx_i_put(&p, PGX_REG_STARTXY, pgx_i_yx(x0, y0));
    pgx_i_put(&p, PGX_REG_ENDXY, pgx_i_yx(x1, y1));
    pgx_i_put(&p, PGX_CMD_HOLD | PGX_REG_DRAW_CMD, PGX_DRAW_RECT | (pgx_i.flags & ~PGX_DRAW_GRADIENT));
    pgx_i_end(p);
}

/* Pixel x, y shows texel u, v; a program with neighbours begins there */
static void place(int x, int y, int w, int h, int u, int v) {
    pgx_i_translate((float)(u - x), (float)(v - y)); /* stays for whatever follows, even if nothing is drawn */
    if (w > 0 && h > 0)
        draw(x, y, pgx_i_end_of(x, w), pgx_i_end_of(y, h));
}

#define HALF (0.5f / 255)

static uint32_t grey(int v) {
    return (uint32_t)pgx_i_min(pgx_i_max(v, 0), 255) * 0x010101u;
}

static uint32_t weights(const uint8_t* k) {
    return (uint32_t)k[0] << 16 | (uint32_t)k[1] << 8 | k[2];
}

/* ------------------------------------------------------------------ YUV */
/* Without the address of the second plane the others follow the first one directly. */
static bool planes(uintptr_t y, uintptr_t u, uintptr_t v, int w, int h, int stride, int across, int down) {
    if (!begin())
        return false;
    if (!u) {
        const uint32_t size = (uint32_t)w * (uint32_t)h;
        u = y + size;
        v = u + size / (uint32_t)(across * down);
    }

    const int other = stride / across; /* 0 if the caller gives -1, as in the original library */
    pgx_bind_tex(PGX_TEX1, y, (uint32_t)w, (uint32_t)h, PGX_BY, stride, 0);
    pgx_bind_tex(PGX_TEX2, u, (uint32_t)w / (uint32_t)across, (uint32_t)h / (uint32_t)down, PGX_GU, other, 0);
    pgx_bind_tex(PGX_TEX3, v, (uint32_t)w / (uint32_t)across, (uint32_t)h / (uint32_t)down, PGX_RV, other, 0);

    return true;
}

void pgx_blit_yuv420_planar(uintptr_t y_plane, uintptr_t u_plane, uintptr_t v_plane, int w, int h, int stride, int x,
                            int y) {
    if (!planes(y_plane, u_plane, v_plane, w, h, stride, 2, 2))
        return;

    USE(yuv_xy2);
    place(x, y, w, h, 0, 0);
}

void pgx_blit_yuv422_planar(uintptr_t y_plane, uintptr_t u_plane, uintptr_t v_plane, int w, int h, int stride, int x,
                            int y) {
    if (!planes(y_plane, u_plane, v_plane, w, h, stride, 2, 1))
        return;

    USE(yuv_x2);
    place(x, y, w, h, 0, 0);
}

void pgx_blit_yuv444_planar(uintptr_t y_plane, uintptr_t u_plane, uintptr_t v_plane, int w, int h, int stride, int x,
                            int y) {
    if (!planes(y_plane, u_plane, v_plane, w, h, stride, 1, 1))
        return;

    USE(yuv_same);
    place(x, y, w, h, 0, 0);
}

void pgx_blit_yuv420_semiplanar(uintptr_t y_plane, uintptr_t uv_plane, int w, int h, int stride, int x, int y) {
    if (!begin())
        return;
    if (!uv_plane)
        uv_plane = y_plane + (uint32_t)w * (uint32_t)h;
    pgx_bind_tex(PGX_TEX1, y_plane, (uint32_t)w, (uint32_t)h, PGX_BY, stride, 0);
    pgx_bind_tex(PGX_TEX2, uv_plane, (uint32_t)w / 2, (uint32_t)h / 2, PGX_AL88, stride, 0);
    USE(yuv_pairs);
    place(x, y, w, h, 0, 0);
}

void pgx_blit_yuv444_packed(uintptr_t image, int w, int h, int stride, int x, int y) {
    if (!begin())
        return;

    pgx_bind_tex(PGX_TEX1, image, (uint32_t)w, (uint32_t)h, PGX_RGB24, stride, 0);
    USE(yuv_packed);
    place(x, y, w, h, 0, 0);
}

/* ------------------------------------------------------------------ neighbours */
void pgx_blit_blur(const uint8_t kernel[9], int x, int y, int w, int h) {
    if (!begin())
        return;

    constants(0, weights(kernel), weights(kernel + 3), weights(kernel + 6));
    USE(taps3);
    place(x, y, w, h, -1, 0);
}

void pgx_blit_edge(const uint8_t kernel[9], int x, int y, int w, int h) {
    if (!begin())
        return;

    constants(0, weights(kernel), weights(kernel + 3), weights(kernel + 6));
    USE(edge);
    place(x, y, w, h, -1, 0);
}

void pgx_blit_mean(int x, int y, int w, int h) {
    if (!begin())
        return;

    constants(0, 0x1d1d1d, 0x1c1c1c, 0); /* 30, 30, 30 and six times 29 of 256 */
    USE(mean);
    place(x, y, w, h, 0, 0);
}

void pgx_blit_gauss(int x, int y, int w, int h) {
    if (!begin())
        return;

    constants(0, 0x101010, 0x202020, 0x404040);
    USE(gauss);
    place(x, y, w, h, 0, 0);
}

void pgx_blit_sharpen_gauss(int x, int y, int w, int h, float strength) {
    (void)w;
    (void)h;
    (void)strength;
    if (!begin())
        return;

    /* only what the original library leaves behind without drawing */
    constants(0, 0x404040, 0x808080, 0);
    pgx_i_translate((float)(1 - x), (float)-y);
}

void pgx_blit_sharpen_laplace(int x, int y, int w, int h, float strength) {
    (void)strength;
    if (!begin())
        return;
    if (PGX_I_WORDS == 16)
        USE(old_sharpen_16);
    else
        USE(old_sharpen);
    /* rows whose results would go to the memory in front of the target */
    const int skip = PGX_I_WORDS == 16 ? 0 : 2;
    place(x + 1, y + skip, w, h - skip, 0, skip);
}

void pgx_blit_median(int w, int h) {
    if (!begin())
        return;

    USE(old_median);
    place(1, 2, w, h - 2, -1, 2); /* the results of the first two rows would be above the target */
}

/* ------------------------------------------------------------------ colours */
void pgx_blit_contrast_linear(int x, int y, int w, int h, int low, int high) {
    if (!begin())
        return;

    /* first times the whole part of the factor, then plus the rest of it times this product, not times the original
       value */
    const int range = (high - low) & 255;
    const float factor = range ? 255.0f / (float)range : 0;
    const int whole = (int)factor;
    constants(0, range ? grey(low & 255) : 0, grey((int)((factor - (float)whole + HALF) * 255)), 0);

    enum part_e {
        PART_SUBTRACT,
        PART_TWICE,
        PART_TWICE_AGAIN,
        PART_ADD,
        PART_OUT,
        PART_OUT_SUM
    };

    pgx_word code[16];
    int n = 0, bit = 128;
    while (bit > 1 && bit > whole)
        bit >>= 1;

    code[n++] = code_contrast[PART_SUBTRACT];
    for (int first = 1; bit > 1; first = 0) {
        code[n++] = code_contrast[first ? PART_TWICE : PART_TWICE_AGAIN];
        bit >>= 1;
        if (whole & bit)
            code[n++] = code_contrast[PART_ADD];
    }

    code[n] = code_contrast[n == 1 ? PART_OUT : PART_OUT_SUM];
    use(code, n + 1, START_contrast);
    place(x, y, w, h, 0, 0);
}

void pgx_blit_color_correction(const uint8_t m[9], int x, int y, int w, int h) {
    if (!begin())
        return;

    constants(0, weights(m), weights(m + 3), weights(m + 6));
    USE(matrix);
    place(x, y, w, h, 0, 0);
}

void pgx_blit_binary(int x, int y, int w, int h, float threshold) {
    if (!begin())
        return;

    const uint32_t t = ((uint32_t)(threshold > 0 ? (int)(threshold + 0.5f) : 0) & 255u) * 0x010101u;
    constants(0, t, 0xffffffu - t, 0);
    USE(threshold);
    place(x, y, w, h, 0, 0);
}

static void to_ycbcr(uint32_t c1, uint32_t c2, uint32_t c3, int w, int h) {
    if (pgx_i.keep_state)
        pgx_i.lost |= PGX_LOST_COLOR;
    else
        pgx_i.color = 0x808000; /* stays, as in the original library */
    pgx_i_set(PGX_REG_DRAW_COLOR, 0x808000);
    constants(0, c1, c2, c3);
    USE(to_ycbcr);
    place(0, 0, w, h, 0, 0);
}

void pgx_blit_rgb_to_ycbcr(int w, int h) {
    if (begin())
        to_ycbcr(0x4c2c6b, 0x967f7f, 0x1d5516, w, h);
}

void pgx_blit_ycbcr_to_rgb(int w, int h) {
    if (!begin())
        return;

    constants(0xff0088, 0xff80802c, 0x80805c, 0xc36600);
    USE(old_from_ycbcr);
    place(0, 0, w, h, 0, 0);
}

void pgx_blit_warp(uintptr_t map, int w, int h, pgx_tex_format_t format, int stride, int x, int y) {
    if (!begin())
        return;

    pgx_bind_tex(PGX_TEX2, map, (uint32_t)w, (uint32_t)h, format, stride, 0);
    USE(warp);
    place(x, y, pgx_i.tex[1].w, pgx_i.tex[1].h, 0, 0); /* like the original: not the size of the map */
}

/* ------------------------------------------------------------------ tables
   The hardware makes the index from value * 257 & 0xff0, so its two halves are exchanged. */
#define TABLE_SIZE 256

/* The filters of the original library put entry i to 16 * i + i / 16, so that only the first 16 are where the program
   looks. */
static void few_entries(uint8_t* to, int size, const uint8_t* values) {
    for (int i = 0; i < TABLE_SIZE && 16 * i + (i >> 4) < size; i++)
        to[16 * i + (i >> 4)] = values[i];
}

static uint8_t rounded(float v) {
    return (uint8_t)(v >= 255 ? 255 : (int)(v + 0.5f));
}

void pgx_table_gamma(uint8_t values[256], float exponent) {
    for (int i = 0; i < TABLE_SIZE; i++)
        values[i] = rounded(255 * powf((float)i * (1.0f / 255), exponent));
}

/* what pgx_table_gamma() calculates for 2.2, which would take the CPU longer than the GPU needs for the image */
static const uint8_t gamma_2_2[TABLE_SIZE] = {
    0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   1,   1,   1,   1,   1,   1,   1,
    1,   1,   1,   2,   2,   2,   2,   2,   2,   2,   3,   3,   3,   3,   3,   4,   4,   4,   4,   5,   5,   5,
    5,   6,   6,   6,   6,   7,   7,   7,   8,   8,   8,   9,   9,   9,   10,  10,  11,  11,  11,  12,  12,  13,
    13,  13,  14,  14,  15,  15,  16,  16,  17,  17,  18,  18,  19,  19,  20,  20,  21,  22,  22,  23,  23,  24,
    25,  25,  26,  26,  27,  28,  28,  29,  30,  30,  31,  32,  33,  33,  34,  35,  35,  36,  37,  38,  39,  39,
    40,  41,  42,  43,  43,  44,  45,  46,  47,  48,  49,  49,  50,  51,  52,  53,  54,  55,  56,  57,  58,  59,
    60,  61,  62,  63,  64,  65,  66,  67,  68,  69,  70,  71,  73,  74,  75,  76,  77,  78,  79,  81,  82,  83,
    84,  85,  87,  88,  89,  90,  91,  93,  94,  95,  97,  98,  99,  100, 102, 103, 105, 106, 107, 109, 110, 111,
    113, 114, 116, 117, 119, 120, 121, 123, 124, 126, 127, 129, 130, 132, 133, 135, 137, 138, 140, 141, 143, 145,
    146, 148, 149, 151, 153, 154, 156, 158, 159, 161, 163, 165, 166, 168, 170, 172, 173, 175, 177, 179, 181, 182,
    184, 186, 188, 190, 192, 194, 196, 197, 199, 201, 203, 205, 207, 209, 211, 213, 215, 217, 219, 221, 223, 225,
    227, 229, 231, 234, 236, 238, 240, 242, 244, 246, 248, 251, 253, 255};

void pgx_table_contrast(uint8_t values[256], int low, int high) {
    const float factor = 255.0f / (float)pgx_i_max(high - low, 1);
    for (int i = 0; i < TABLE_SIZE; i++)
        values[i] = i <= low ? 0 : rounded((float)(i - low) * factor);
}

void pgx_table_equalize(uint8_t values[256], const int histogram[256]) {
    int64_t all = 0, sum = 0;
    for (int i = 0; i < TABLE_SIZE; i++)
        all += histogram[i];
    for (int i = 0; i < TABLE_SIZE; i++) {
        sum += histogram[i];
        values[i] = (uint8_t)(all ? (2 * 255 * sum + all) / (2 * all) : i);
    }
}

int pgx_table_store(pgx_buffer_t* table, const uint8_t values[256]) {
    if (!table || !table->base_virt || table->size < TABLE_SIZE)
        return -1;

    uint8_t* to = table->base_virt;
    for (int i = 0; i < TABLE_SIZE; i++)
        to[(i & 15) << 4 | i >> 4] = values[i];
    pgx_buffer_flush(table);

    return 0;
}

static void bind_table(uintptr_t address) {
    const pgx_image_t t = {address, TABLE_SIZE, 1, TABLE_SIZE, PGX_L8};
    pgx_i.lost |= PGX_LOST_TEX(2);
    pgx_i_bind_image(2, &t, 0);
}

void pgx_blit_hist_equalization(int w, int h, const int histogram[256]) {
    static pgx_buffer_t tables; /* for some calls in a row, as the GPU reads them later */
    static uint32_t next, start;
    if (start != pgx_i_dev.starts) { /* pgx_init() has emptied the memory */
        start = pgx_i_dev.starts;
        tables.base_virt = 0;
    }

    if (!begin())
        return;
    if (!tables.base_virt)
        tables = pgx_buffer_create(PGX_EQUALIZE_CALLS * TABLE_SIZE);
    if (!tables.base_virt) {
        pgx_i_error(PGX_ERR_OUT_OF_GFX_MEMORY);
        return;
    }

    uint8_t values[TABLE_SIZE];
    const float pixels = (float)(w * h); /* the order of the calculation is that of the original library */
    uint32_t sum = 0;
    for (int i = 0; i < TABLE_SIZE; i++) {
        sum += (uint32_t)histogram[i];
        values[i] = (uint8_t)(uint32_t)(((float)sum / pixels + HALF) * 255);
    }

    const uint32_t offset = next++ % PGX_EQUALIZE_CALLS * TABLE_SIZE;
    uint8_t* to = (uint8_t*)tables.base_virt + offset;
    for (int i = 0; i < TABLE_SIZE; i++)
        to[i] = 0;
    few_entries(to, TABLE_SIZE, values);
    pgx_buffer_flush(&tables);

    bind_table(tables.base_phys + offset);
    pgx_i_set(PGX_REG_CONST(1), 0xff0);
    USE(old_equalize);
    place(0, 0, w, h, 0, 0);
}

void pgx_blit_gamma(int w, int h, pgx_buffer_t* table) {
    if (!table || !table->base_virt || !begin())
        return;

    few_entries(table->base_virt, table->size, gamma_2_2);
    pgx_buffer_flush(table);
    bind_table(table->base_phys);
    constants(0xff0, 0xff0000, 0xff00, 0xff); /* red and blue change places */
    USE(table);

    const float m[9] = {(float)pgx_i.tex[1].w / (float)w, 0, 0, 0, (float)pgx_i.tex[1].h / (float)h, 0, 0, 0, 1};
    pgx_i_matrix(m);
    draw(0, 0, w, h);
}

/* ------------------------------------------------------------------ one colour per texel or per image */
/* every second pixel of every second row, from u, v on. The program finds its target itself */
static void every_second(int u, int v, int x0, int y0, int w, int h) {
    const float m[9] = {2, 0, (float)u, 0, 2, (float)v, 0, 0, 1};
    pgx_i_matrix(m);
    draw(x0, y0, w, h);
}

/* number of blue columns and rows, then of red ones */
static void sort_mosaic(int blue_w, int blue_h, int red_w, int red_h) {
    constants(0, 0xff0000, 0xff00, 0xff);
    USE(mosaic_2);
    every_second(0, -1, 0, 0, red_w, blue_h);
    every_second(-1, 0, 0, 0, blue_w, red_h);
    USE(mosaic_1);
    every_second(-1, -1, 0, 0, blue_w, blue_h);
    USE(mosaic_3);
    every_second(0, 0, 0, 0, red_w, red_h);
}

void pgx_blit_bayer_L8_to_RGB(int w, int h) {
    if (begin())
        sort_mosaic(w, h, w, h);
}

void pgx_blit_debayer(int w, int h) {
    if (!begin())
        return;

    constants(0, 0x808080, 0x404040, 0);
    if (PGX_I_WORDS == 16)
        USE(old_mosaic_16);
    else
        USE(old_mosaic);
    /* the results of the first one would be outside of the target */
    const int column = PGX_I_WORDS == 16, row = !column;
    every_second(-2, 0, column, row, w, h);
    every_second(-1, -1, 0, row, w, h);
    USE(old_mosaic_all);
    every_second(-1, -1, 0, 0, w, h);
    every_second(-2, -2, 0, 0, w, h);
}

void pgx_blit_3L8_to_RGB(int w, int h) {
    if (!begin())
        return;

    constants(0, 0xff0000, 0xff00, 0xff);
    USE(join);
    place(0, 0, w, h, 0, 0);
}

void pgx_blit_RGB_to_3L8(int w, int h) {
    if (!begin())
        return;

    USE(split);
    place(0, 0, w, h, 0, 0);
}

/* ------------------------------------------------------------------ whole images, pgx_ext.h */
#define IMAGES (CHANGED | PGX_LOST_CLIP | PGX_LOST_TEX(0) | PGX_LOST_TEX(1))

static bool begin_image(const pgx_image_t* dst, const pgx_image_t* src) {
    if (!pgx_i_usable(dst, src) || dst->w != src->w || dst->h != src->h)
        return false;

    pgx_i_nothing_left();
    pgx_i.lost |= IMAGES;
    pgx_i_bind_image(0, dst, 0);
    pgx_i_bind_image(1, src, 0);
    pgx_i_translate(0, 0);
    pgx_i_set(PGX_REG_ROP, 1);

    return true;
}

int pgx_image_table(const pgx_image_t* dst, const pgx_image_t* src, const pgx_buffer_t* table) {
    if (!table || table->size < TABLE_SIZE || !begin_image(dst, src))
        return -1;

    bind_table(table->base_phys);
    constants(0xff0, 0xff, 0xff00, 0xff0000);
    USE(table);
    pgx_i_cover(dst->w, dst->h);

    return 0;
}

int pgx_image_warp(const pgx_image_t* dst, const pgx_image_t* src, const pgx_image_t* map, uint32_t mode) {
    if (!pgx_i_usable(dst, src) || !pgx_i_usable(dst, map) || dst->w != map->w || dst->h != map->h)
        return -1;
    if (pgx_stride_size(map->format, 0, 8) != 32 || dst->base == src->base || dst->base == map->base)
        return -1;

    pgx_i_nothing_left();
    pgx_i.lost |= IMAGES | PGX_LOST_TEX(2);
    pgx_i_bind_image(0, dst, 0);
    pgx_i_bind_image(1, src, mode);
    pgx_i_bind_image(2, map, 0);
    pgx_i_translate(0, 0);
    pgx_i_set(PGX_REG_ROP, 1);
    USE(warp);
    pgx_i_cover(dst->w, dst->h);

    return 0;
}

int pgx_image_rgb_to_ycbcr(const pgx_image_t* dst, const pgx_image_t* src) {
    if (!begin_image(dst, src))
        return -1;

    pgx_i.lost |= PGX_LOST_COLOR;
    pgx_i_set(PGX_REG_DRAW_COLOR, 0x808000);
    constants(0, 0x6b2c4c, 0x7f7f96, 0x15551d);
    USE(to_ycbcr);
    pgx_i_cover(dst->w, dst->h);

    return 0;
}

int pgx_image_ycbcr_to_rgb(const pgx_image_t* dst, const pgx_image_t* src) {
    if (!begin_image(dst, src))
        return -1;

    /* cb, cr, y: first 0.886, 0.701, 1, which the YUV instruction doubles for blue and red, then 0.344, 0.714, 1 for
       green */
    constants(0x260f, 0xffb2e2, 0xffb657, 0x2554);
    USE(from_ycbcr);
    pgx_i_cover(dst->w, dst->h);

    return 0;
}

int pgx_image_sharpen(const pgx_image_t* dst, const pgx_image_t* src, pgx_sharpen_t kind, float strength) {
    if (dst && src && dst->base == src->base)
        return -1;
    if (!begin_image(dst, src))
        return -1;

    const uint32_t s = (uint32_t)(pgx_clamp(strength, 0.0f, 1.0f) * 255 + 0.5f) << 24;
    /* the middle balances what the multiplications cut off */
    if (kind == PGX_SHARPEN_LAPLACE)
        constants(s, 0, 0x3f3f3f, 0x030303);
    else
        constants(s, 0x0f0f0f, 0x1f1f1f, 0x474747);
    USE(sharpen);
    pgx_i_cover(dst->w, dst->h);

    return 0;
}

int pgx_image_median(const pgx_image_t* dst, const pgx_image_t* tmp, const pgx_image_t* src) {
    if (!pgx_i_usable(tmp, src) || !pgx_i_usable(dst, tmp) || !pgx_format_supported(tmp->format, PGX_USE_SOURCE))
        return -1;
    if (tmp->base == src->base || tmp->base == dst->base || dst->w != tmp->w || dst->h != tmp->h)
        return -1;
    if (!begin_image(tmp, src))
        return -1;

    pgx_i_translate(-1, 0);
    USE(median3_x);
    pgx_i_cover(dst->w, dst->h);

    begin_image(dst, tmp);
    pgx_i_translate(0, -1);
    USE(median3_y);
    pgx_i_cover(dst->w, dst->h);

    return 0;
}

int pgx_image_debayer(const pgx_image_t* dst, const pgx_image_t* tmp, const pgx_image_t* src) {
    if (!pgx_i_usable(tmp, src) || !pgx_i_usable(dst, tmp) || !pgx_format_supported(tmp->format, PGX_USE_SOURCE))
        return -1;
    if (tmp->base == src->base || tmp->base == dst->base || dst->w != tmp->w || dst->h != tmp->h)
        return -1;
    if (!begin_image(tmp, src))
        return -1;

    pgx_i.lost |= PGX_LOST_TEX(3);
    pgx_i_bind_image(3, src, 0);
    pgx_i_clip(0, 0, dst->w, dst->h);
    sort_mosaic((dst->w + 1) / 2, (dst->h + 1) / 2, dst->w / 2, dst->h / 2);

    begin_image(dst, tmp);
    constants(0, 0x3f003f, 0x7f3f7f, 0);
    USE(mosaic);
    pgx_i_cover(dst->w, dst->h);

    return 0;
}
