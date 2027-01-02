/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Textures, blend modes, drawing state. HARDWARE.md chapters 4, 5, 6 and 8. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize("O3", "no-tree-loop-distribute-patterns", "align-functions=16")
#endif

#include "pgx_internal.h"

/* ------------------------------------------------------------------ formats */
/* Bits per pixel; the block formats are handled in pgx_stride_size(). 0: 32, in the original library also for what it
   does not know. */
static const uint8_t bits_per_pixel[PGX_FORMAT_MASK + 1] = {
    [PGX_L1] = 1,        [PGX_A1] = 1,        [PGX_A1LE] = 1,      [PGX_L1LE] = 1,      [PGX_A2] = 2,
    [PGX_L2] = 2,        [PGX_A2LE] = 2,      [PGX_L2LE] = 2,      [PGX_A4] = 4,        [PGX_L4] = 4,
    [PGX_A4LE] = 4,      [PGX_L4LE] = 4,      [PGX_TSC4] = 4,      [PGX_TSC6] = 6,      [PGX_TSC6A] = 6,
    [PGX_TSC6AP] = 6,    [PGX_RGBA0800] = 8,  [PGX_A8] = 8,        [PGX_L8] = 8,        [PGX_RV] = 8,
    [PGX_GU] = 8,        [PGX_BY] = 8,        [PGX_RGB332] = 8,    [PGX_AL44] = 8,      [PGX_RGBA2222] = 8,
    [PGX_ABGR2222] = 8,  [PGX_BGRA2222] = 8,  [PGX_ARGB2222] = 8,  [PGX_TSC12] = 12,    [PGX_TSC12A] = 12,
    [PGX_RGB565] = 16,   [PGX_RGBA5551] = 16, [PGX_RGBA4444] = 16, [PGX_UYVY] = 16,     [PGX_BGR565] = 16,
    [PGX_Z16] = 16,      [PGX_RV10] = 16,     [PGX_GU10] = 16,     [PGX_BY10] = 16,     [PGX_AL88] = 16,
    [PGX_ARGB1555] = 16, [PGX_ARGB4444] = 16, [PGX_BGRA5551] = 16, [PGX_ABGR1555] = 16, [PGX_BGRA4444] = 16,
    [PGX_ABGR4444] = 16, [PGX_RGB24] = 24,    [PGX_BGR24] = 24,
};

static inline int format_bits(pgx_tex_format_t f) {
    const int bits = bits_per_pixel[f & PGX_FORMAT_MASK];

    return bits ? bits : 32;
}

/* 0: 4 bytes, like in the original library also for some formats that take less */
static const uint8_t bytes_per_pixel[PGX_FORMAT_MASK + 1] = {
    [PGX_A1] = 1,       [PGX_A1LE] = 1,     [PGX_A2] = 1,       [PGX_L2] = 1,       [PGX_A2LE] = 1,
    [PGX_A4] = 1,       [PGX_L4] = 1,       [PGX_TSC4] = 1,     [PGX_TSC6] = 1,     [PGX_TSC6A] = 1,
    [PGX_TSC6AP] = 1,   [PGX_RGBA0800] = 1, [PGX_A8] = 1,       [PGX_L8] = 1,       [PGX_RV] = 1,
    [PGX_GU] = 1,       [PGX_BY] = 1,       [PGX_RGB332] = 1,   [PGX_AL44] = 1,     [PGX_RGBA2222] = 1,
    [PGX_ABGR2222] = 1, [PGX_BGRA2222] = 1, [PGX_ARGB2222] = 1, [PGX_TSC12] = 2,    [PGX_TSC12A] = 2,
    [PGX_RGB565] = 2,   [PGX_RGBA5551] = 2, [PGX_RGBA4444] = 2, [PGX_UYVY] = 2,     [PGX_BGR565] = 2,
    [PGX_Z16] = 2,      [PGX_RV10] = 2,     [PGX_GU10] = 2,     [PGX_BY10] = 2,     [PGX_AL88] = 2,
    [PGX_ARGB1555] = 2, [PGX_ARGB4444] = 2, [PGX_BGRA5551] = 2, [PGX_ABGR1555] = 2, [PGX_BGRA4444] = 2,
    [PGX_ABGR4444] = 2, [PGX_RGB24] = 3,    [PGX_BGR24] = 3,
};

int pgx_format_size(pgx_tex_format_t format) {
    const int bytes = bytes_per_pixel[format & PGX_FORMAT_MASK];

    return bytes ? bytes : 4;
}

/* bytes of a line; for the block formats bytes of a row of blocks */
int pgx_stride_size(pgx_tex_format_t format, pgx_tex_mode_t wrap_mode, int width) {
    if (wrap_mode & PGX_TEX_MORTON_ORDER)
        width = (width + 3) / 4 * 4;

    switch (format & PGX_FORMAT_MASK) {
    case PGX_TSC4:
        return (width + 3) / 4 * 8;
    case PGX_TSC6:
    case PGX_TSC6A:
    case PGX_TSC6AP:
        return (width + 3) / 4 * 12;
    case PGX_TSC12:
    case PGX_TSC12A:
        return (width + 1) / 2 * 6;
    default:
        break;
    }

    const int bits = format_bits(format);

    return bits < 8 ? (width * bits + 7) / 8 : width * (bits / 8);
}

int pgx_texture_size(pgx_tex_format_t format, pgx_tex_mode_t wrap_mode, int width, int height) {
    switch (format & PGX_FORMAT_MASK) {
    case PGX_TSC4:
    case PGX_TSC6:
    case PGX_TSC6A:
    case PGX_TSC6AP:
        return pgx_stride_size(format, 0, width) * ((height + 3) / 4);
    case PGX_TSC12:
    case PGX_TSC12A:
        return pgx_stride_size(format, 0, width) * ((height + 1) / 2);
    default:
        return pgx_stride_size(format, wrap_mode, width) * height;
    }
}

int pgx_texture_bytes(pgx_tex_format_t format, pgx_tex_mode_t wrap_mode, int width, int height) {
    return pgx_texture_size(format, wrap_mode, width, wrap_mode & PGX_TEX_MORTON_ORDER ? (height + 3) & ~3 : height);
}

uint32_t pgx_rgba(unsigned char R, unsigned char G, unsigned char B, unsigned char A) {
    return (uint32_t)R | (uint32_t)G << 8 | (uint32_t)B << 16 | (uint32_t)A << 24;
}

uint32_t pgx_premultiply_rgba(uint32_t c) {
    /* x * a / 255 rounded down; v = x * a: (v + 1 + (v >> 8)) >> 8 */
    const uint32_t a = c >> 24, rb = (c & 0xff00ffu) * a, g = (c >> 8 & 0xffu) * a;
    const uint32_t rb1 = (rb + 0x10001u + (rb >> 8 & 0xff00ffu)) >> 8 & 0xff00ffu, g1 = (g + 1 + (g >> 8)) >> 8;

    return (c & 0xff000000u) | rb1 | g1 << 8;
}

/* ------------------------------------------------------------------ textures */
PGX_INLINE uint32_t* texture_words(uint32_t* p, int unit, const pgx_i_tex* t) {
    const uint32_t base = t->base, layout = t->format << 24 | (t->mode & 0xffu) << 16 | ((uint32_t)t->stride & 0xffffu),
                   size = (uint32_t)t->w | (uint32_t)t->h << 16; /* a width beyond 16 bits spoils the height */
    const uint32_t reg = PGX_REG_TEX_BASE(unit), bits = 7u << 4 * unit;
    uint32_t* s = &pgx_i.shadow[4 * unit];

    const bool all = (pgx_i.known[0] & bits) != bits;
    if (all || s[0] != base) {
        s[0] = base;
        p[0] = reg;
        p[1] = base;
        p += 2;
    }

    if (all || s[1] != layout) {
        s[1] = layout;
        p[0] = reg + 4;
        p[1] = layout;
        p += 2;
    }

    if (all || s[2] != size) {
        s[2] = size;
        p[0] = reg + 8;
        p[1] = size;
        p += 2;
    }

    pgx_i.known[0] |= bits;
    return p;
}

void pgx_i_tex_regs(int unit, const pgx_i_tex* t) {
    uint32_t* p = pgx_i_room(6);
    if (p)
        pgx_i_end(texture_words(p, unit, t));
}

/* Blocks of a compressed target have to be drawn as a whole. Any other target ends that order of the pixels, also if
   the program had switched it on. */
static uint32_t order_for(pgx_tex_format_t format) {
    switch (format & 0x7f) {
    case PGX_TSC4:
    case PGX_TSC6:
    case PGX_TSC6A:
        pgx_i.compressed = true;
        return PGX_I_TILES;
    case PGX_TSC12:
    case PGX_TSC12A:
        pgx_i.compressed = true;
        return PGX_I_TILES_2X2;
    default:
        return 0;
    }
}

void pgx_bind_tex(pgx_tex_t texid, uintptr_t addr_gpu, uint32_t width, uint32_t height, pgx_tex_format_t format,
                  int32_t stride, pgx_tex_mode_t wrap_mode) {
    if (texid < PGX_TEX0 || texid > PGX_TEX3)
        return;

    pgx_i_tex* t = &pgx_i.tex[texid];
    t->base = (uint32_t)addr_gpu;
    t->format = format;
    t->mode = wrap_mode;
    t->w = (int)width;
    t->h = (int)height;
    t->stride = stride == -1 ? pgx_stride_size(format, wrap_mode, (int)width) : stride;
    pgx_i.lost &= ~PGX_LOST_TEX(texid);
    if (texid == PGX_TEX0)
        pgx_i.flags = (pgx_i.flags & ~PGX_I_TILES_2X2) | order_for(format);

    pgx_i_tex_regs(texid, t);
}

void pgx_bind_dst_tex(uintptr_t addr_gpu, uint32_t width, uint32_t height, pgx_tex_format_t format, int32_t stride) {
    pgx_bind_tex(PGX_TEX0, addr_gpu, width, height, format, stride, 0);
}

void pgx_bind_src_tex(uintptr_t addr_gpu, uint32_t width, uint32_t height, pgx_tex_format_t format, int32_t stride,
                      pgx_tex_mode_t mode) {
    pgx_bind_tex(PGX_TEX1, addr_gpu, width, height, format, stride, mode);
}

void pgx_bind_src2_tex(uintptr_t addr_gpu, uint32_t width, uint32_t height, pgx_tex_format_t format, int32_t stride,
                       pgx_tex_mode_t mode) {
    pgx_bind_tex(PGX_TEX2, addr_gpu, width, height, format, stride, mode);
}

void pgx_bind_lut_tex(uintptr_t addr_gpu, uint32_t width, uint32_t height, pgx_tex_format_t format, int32_t stride,
                      pgx_tex_mode_t mode, uintptr_t palette_addr_gpu, pgx_tex_format_t palette_format) {
    /* The index i arrives as the coordinate (i * 257, i + 65280) / 16; repeat reduces x to the entries, clamp y to
       the only row. */
    const pgx_i_tex palette = {(uint32_t)palette_addr_gpu,
                               palette_format,
                               PGX_FILTER_PS | PGX_TEX_REPEAT,
                               pgx_i_palette_size(format),
                               1,
                               pgx_stride_size(palette_format, PGX_TEX_REPEAT, pgx_i_palette_size(format))};
    pgx_i.tex[PGX_TEX2] = palette;

    pgx_i_tex* t = &pgx_i.tex[PGX_TEX1];
    t->base = (uint32_t)addr_gpu;
    t->format = format;
    t->mode = mode & ~(uint32_t)PGX_FILTER_BL; /* indices cannot be mixed */
    t->w = (int)width;
    t->h = (int)height;
    t->stride = stride == -1 ? pgx_stride_size(format, mode, (int)width) : stride;
    pgx_i.lost &= ~(PGX_LOST_TEX(PGX_TEX1) | PGX_LOST_TEX(PGX_TEX2));

    uint32_t* p = pgx_i_room(12);
    if (p)
        pgx_i_end(texture_words(texture_words(p, PGX_TEX2, &palette), PGX_TEX1, t));
}

void pgx_bind_depth_buffer(uintptr_t addr_gpu, uint32_t width, uint32_t height) {
    pgx_bind_tex(PGX_TEX3, addr_gpu, width, height, PGX_Z24_8, -1, 0);
}

void pgx_set_tex_color(uint32_t color) {
    pgx_i.tex_color = color;
    pgx_i_set(PGX_REG_TEX_COLOR, color);
}

void pgx_keep_state(int enable) {
    pgx_i_nothing_left();
    if (enable)
        pgx_i.left_blend = 0;
    pgx_i.keep_state = enable != 0;
}

/* ------------------------------------------------------------------ constants */
static void constant(int n, uint32_t v) {
    pgx_i.constant[n] = v;
    uint32_t* p = pgx_i_room_state(2);
    if (!p) {
        pgx_i_without_list(PGX_REG_CONST(n), v);
        return;
    }

    pgx_i_keep(&p, PGX_REG_CONST(n), v);
    pgx_i_end(p);
}

void pgx_set_const_reg(int reg, uint32_t value) {
    if (reg < 0 || reg > 3) {
        const uint32_t any = ((uint32_t)reg + PGX_REG_CONST(0) / 4) * 4;
        if (any < PGX_REG_CONST(0))
            pgx_cl_add_cmd(any, value); /* the original library takes -128..-1 for the registers before C0 */
        return;
    }

    constant(reg, value);
    if (reg == 0 && !(pgx_i.prog_const0 & PGX_RAW_CODE))
        pgx_i.lost |= PGX_LOST_BLEND; /* some blend modes need zero there and write it again */
}

void pgx_set_const_color(uint32_t rgba) {
    constant(1, rgba);
    pgx_i.rop_color = rgba;
    pgx_i_set(PGX_REG_ROP_COLOR, rgba);
}

/* out = source * (1 - a) + colour * a: C3 holds colour * a and 1 - a */
void pgx_set_recolor_color(uint32_t rgba) {
    constant(3, pgx_premultiply_rgba(rgba) ^ 0xff000000u);
}

void pgx_set_src_color_key(uint32_t rgba) {
    constant(2, rgba);
}

void pgx_set_dst_color_key(uint32_t rgba) {
    pgx_i.dst_key = rgba;
    pgx_i_set(PGX_REG_DST_KEY, rgba);
}

/* ------------------------------------------------------------------ blend modes
   Registers in the program: r0 source, r1 texture coordinate, r2 background, r3 stencil or intermediate result.
   All parts of a word see the registers as they were before it. So a texture read can share a word with a computation
   that does not need the texel yet. */
typedef struct builder_s {
    pgx_word w[12];
    int n;
} builder;

enum operation_e {
    A_COPY = 1,
    A_MAD = 2,
    A_MUL = 3,
    C_MAD = 1,
    C_B = 2
};

/* alpha operand B: 0..3 rn.a, 4..7 1 - rn.a, 11..13 C0.a..C2.a, 14 one, 15 zero. Colour operand B: number, modifier */
#define ZERO 4 /* operand C = C0, which the driver keeps at 0 */

static void low(builder* b, uint32_t lo) {
    b->w[b->n].lo = lo;
    b->w[b->n].hi = 0;
    b->n++;
}

/* factor of the blend equation as operand B for colour (number | modifier << 4) and alpha; s = register of the source,
   d of the target */
void pgx_i_factor(uint32_t f, int s, int d, int* colour, int* alpha) {
    switch (f) {
    case PGX_BF_ZERO:
        *colour = 2 | 7 << 4;
        *alpha = 15;
        break;
    case PGX_BF_SRCCOLOR:
        *colour = s;
        *alpha = s;
        break;
    case PGX_BF_INVSRCCOLOR:
        *colour = s | 2 << 4;
        *alpha = 4 + s;
        break;
    case PGX_BF_SRCALPHA:
        *colour = s | 1 << 4;
        *alpha = s;
        break;
    case PGX_BF_INVSRCALPHA:
        *colour = s | 3 << 4;
        *alpha = 4 + s;
        break;
    case PGX_BF_DESTALPHA:
        *colour = d | 1 << 4;
        *alpha = d;
        break;
    case PGX_BF_INVDESTALPHA:
        *colour = d | 3 << 4;
        *alpha = 4 + d;
        break;
    case PGX_BF_DESTCOLOR:
        *colour = d;
        *alpha = d;
        break;
    case PGX_BF_INVDESTCOLOR:
        *colour = d | 2 << 4;
        *alpha = 4 + d;
        break;
    case PGX_BF_CONSTCOLOR:
        *colour = 1 | 4 << 4;
        *alpha = 12;
        break;
    case PGX_BF_CONSTALPHA:
        *colour = 1 | 5 << 4;
        *alpha = 12;
        break;
    case PGX_BF_ONE:
        *colour = 1 | 7 << 4;
        *alpha = 14;
        break;
    default: /* does not exist: these are the bits that the original library sets */
        *colour = s;
        *alpha = f == 12 ? 14 : f == 13 ? 13 : f == 14 ? s : 8;
        break;
    }
}

static bool of_target(uint32_t f) {
    return f == PGX_BF_DESTALPHA || f == PGX_BF_INVDESTALPHA || f == PGX_BF_DESTCOLOR || f == PGX_BF_INVDESTCOLOR
           || f > PGX_BF_CONSTALPHA;
}

/* With a background the program multiplies instead of the ROP. That rounds 1 - alpha differently. */
static bool by_program(uint32_t f) {
    return of_target(f) || f == PGX_BF_INVSRCCOLOR || f == PGX_BF_INVSRCALPHA;
}

static uint32_t mad(int ca, int cb, int cc, int cd, int aa, int ab, int ac, int ad) {
    return HI(C_MAD, ca, cb & 15, cb >> 4, cc, cd, A_MAD, aa, ab, ac, ad);
}

/* Fills need no texture coordinates; without the whole matrix they take 24 cycles less per primitive. The next blend
   mode with a texture switches it on again, as the matrix may be one that the user wants to go on with. */
PGX_INLINE void matrix_for(uint32_t** p, bool texture) {
    if (!texture) {
        if (pgx_i.shadow[PGX_REG_MATMULT / 4] != PGX_MATMULT_TRANSLATE)
            pgx_i.matrix_off = true;
        pgx_i_keep(p, PGX_REG_MATMULT, PGX_MATMULT_TRANSLATE);
    } else if (pgx_i.matrix_off) {
        pgx_i_keep(p, PGX_REG_MATMULT, 0);
        pgx_i.matrix_off = false;
    } else
        pgx_i.blend_since = true;
}

/* most frequent: nothing but the blend equation */
static void plain_blend(uint32_t rop, uint32_t out, pgx_tex_t fg) {
    const uint32_t hi = HI_END | HI_R0, ptr = CODE(0) | (fg != PGX_NOTEX ? CODE_PRELOAD(fg, 0, 0) : 0);
    pgx_i.fg = fg;
    pgx_i.prog[0].lo = out;
    pgx_i.prog[0].hi = hi;
    pgx_i.prog_n = 1;
    pgx_i.prog_ptr = ptr;
    pgx_i.prog_const0 = 0;
    pgx_i.rop = rop;
    pgx_i.lost = (pgx_i.lost | pgx_i.left) & ~PGX_LOST_BLEND;
    pgx_i.left = 0;
    pgx_i.left_blend = 0;
    uint32_t *p = pgx_i_room_state(14), known = pgx_i.imem_known;
    if (!p) {
        pgx_i.lost |= PGX_LOST_BLEND;
        return;
    }

    matrix_for(&p, fg != PGX_NOTEX);
    pgx_i_keep(&p, PGX_REG_ROP, rop);
    uint32_t at = PGX_I_PLAIN_AT;
    bool loaded = out == LO_OUT && !pgx_i.no_plain;
    if (!loaded) {
        const pgx_word* w = pgx_i.imem;
        for (at = 0; known & 1u && !(w->lo == out && w->hi == hi); known >>= 1, w++)
            at++;
        loaded = known & 1u;
    }

    if (loaded) {
        /* nothing to do */
    } else if (at < PGX_I_PLAIN_AT && at == (uint32_t)pgx_i.imem_next) {
        pgx_i_put(&p, PGX_REG_IMEM_ADDR, at);
        pgx_i_put(&p, PGX_REG_IMEM_LOW, out);
        pgx_i_put(&p, PGX_REG_IMEM_HIGH, hi);
        pgx_i.imem[at] = pgx_i.prog[0];
        pgx_i.imem_known |= 1u << at;
        pgx_i.imem_next = (int)at + 1;
    } else {
        pgx_i_end(p);
        at = (uint32_t)pgx_i_program(pgx_i.prog, 1);
        p = pgx_i_room(4);
        if (!p)
            return;
    }

    pgx_i_keep_code(&p, ptr | at);
    pgx_i_end(p);
}

static PGX_RARE void general_blend(uint32_t mode, pgx_tex_t dst_tex, pgx_tex_t fg, pgx_tex_t bg, bool complete);

PGX_INLINE void set_blend(uint32_t mode, pgx_tex_t dst_tex, pgx_tex_t fg, pgx_tex_t bg, bool complete) {
    /* slots that do not exist, like in the original library */
    if ((uint8_t)fg > PGX_TEX3)
        fg = PGX_NOTEX;
    if ((uint8_t)dst_tex > PGX_TEX3)
        dst_tex = PGX_TEX0;
    if (bg != PGX_NOTEX && (uint8_t)bg > PGX_TEX3)
        bg = PGX_NOTEX;

    const bool operations = mode & ~(0xf0fu | PGX_BLOP_DST_CKEY | PGX_BLOP_DST_CKEY_NEG);
    const pgx_tex_t target = dst_tex > 0 ? dst_tex : PGX_TEX0;
    const bool background = bg != PGX_NOTEX && bg != target && (mode >> 8 != PGX_BF_ZERO || by_program(mode & 15u));

    if (operations || pgx_i.overdraw || background)
        general_blend(mode, dst_tex, fg, bg, complete);
    else
        plain_blend(mode, LO_OUT | (uint32_t)target << 7, fg);
}

void pgx_set_blend(uint32_t mode, pgx_tex_t dst_tex, pgx_tex_t fg, pgx_tex_t bg) {
    set_blend(mode, dst_tex, fg, bg, false);
}

void pgx_set_blend_complete(uint32_t mode, pgx_tex_t dst_tex, pgx_tex_t fg, pgx_tex_t bg) {
    set_blend(mode, dst_tex, fg, bg, true);
}

PGX_RARE void pgx_i_foreign_blend(uint32_t mode, pgx_tex_t fg) {
    const int user_fg = pgx_i.fg, n = pgx_i.prog_n;
    const uint32_t ptr = pgx_i.prog_ptr, rop = pgx_i.rop, const0 = pgx_i.prog_const0;
    pgx_word words[32];
    for (int i = 0; i < n; i++)
        words[i] = pgx_i.prog[i];

    set_blend(mode, PGX_TEX0, fg, PGX_NOTEX, false);

    for (int i = 0; i < n; i++)
        pgx_i.prog[i] = words[i];
    pgx_i.prog_n = n;
    pgx_i.prog_ptr = ptr;
    pgx_i.rop = rop;
    pgx_i.prog_const0 = const0;
    pgx_i.fg = user_fg;
}

PGX_RARE void pgx_i_blend_left(uint32_t mode) {
    set_blend(mode, PGX_TEX0, PGX_NOTEX, PGX_NOTEX, false);
}

/* What the original library leaves out of some combinations. */
static uint32_t like_original(uint32_t mode, bool in_program) {
    if (in_program)
        mode &= ~PGX_BLOP_RECOLOR;
    if (mode & (PGX_BLOP_RECOLOR | PGX_BLOP_MODULATE_RGB))
        mode &= ~PGX_BLOP_SRC_PREMULT;
    if (mode & PGX_BLOP_FORCE_A && !(mode & PGX_BLOP_SRC_PREMULT))
        mode &= ~(PGX_BLOP_STENCIL_XY | PGX_BLOP_STENCIL_TXTY);

    return mode;
}

/* complete: apply all operations of the mode, else only what the original library applies */
static void general_blend(uint32_t mode, pgx_tex_t dst_tex, pgx_tex_t fg, pgx_tex_t bg, bool complete) {
    /* The original takes the palette from the background texture. */
    const pgx_tex_t palette = bg != PGX_NOTEX && !complete ? bg : PGX_TEX2;
    if (bg == (dst_tex > 0 ? dst_tex : PGX_TEX0))
        bg = PGX_NOTEX; /* the target itself */

    builder b;
    b.n = 0;
    uint32_t src = mode & 15u, dst = mode >> 8 & 15u, code = CODE(0), rop,
             out = LO_OUT | (uint32_t)(dst_tex > 0 ? dst_tex : 0) << 7;
    const bool copy = src == PGX_BF_ONE && dst == PGX_BF_ZERO;
    bool in_program =
        !copy && (mode & PGX_BLOP_NO_USE_ROPBL || (bg != PGX_NOTEX && (dst != PGX_BF_ZERO || by_program(src))));
    bool preload = false, zero = false;
    pgx_i.fg = fg;
    /* A fill with a stencil: the original does not read the background and takes what is in r1, the texture
       coordinates. */
    const bool unread = !complete && fg == PGX_NOTEX && mode & (PGX_BLOP_STENCIL_XY | PGX_BLOP_STENCIL_TXTY);
    if (!complete)
        mode = like_original(mode, bg != PGX_NOTEX || mode & PGX_BLOP_NO_USE_ROPBL);

    if (pgx_i.overdraw) { /* every image becomes a fill with this colour */
        pgx_set_raster_color(0x20202020u);
        plain_blend(PGX_BL_ADD, out, PGX_NOTEX);
        return;
    }

    /* what to read */
    int index = mode & PGX_BLOP_LUT ? 2 : 0;
    /* The stencil and a source that nothing uses before both have been read: measured, reading the source last is
       faster. */
    const bool late =
        fg != PGX_NOTEX && !index && (mode & PGX_BLOP_STENCIL_TXTY) && !(mode & (PGX_BLOP_SRC_CKEY | PGX_BLOP_FORCE_A));
    if (fg != PGX_NOTEX && !late) {
        code |= CODE_PRELOAD(fg, 0, index);
        preload = true;
    }

    if (mode & PGX_BLOP_SRC_CKEY && !index)
        low(&b, LO_IDLE); /* gets the comparison */
    if (mode & (PGX_BLOP_STENCIL_XY | PGX_BLOP_STENCIL_TXTY)) {
        bool pixel = (mode & PGX_BLOP_STENCIL_XY) != 0;
        if (!preload) {
            code |= CODE_PRELOAD(3, pixel, 3);
            preload = true;
            if (late)
                low(&b, LO_READ_R(fg, 1, 0));
        } else
            low(&b, pixel ? LO_READ_XY(3, 3) : LO_READ_R(3, 1, 3));
    }

    if (index && fg != PGX_NOTEX)
        low(&b, LO_READ_R(palette, index, 0));
    int spare = -1; /* word that reads the background and can compute something else meanwhile */
    const int back = unread ? 1 : 2;
    if (in_program && !unread) {
        int t = bg != PGX_NOTEX ? bg : dst_tex > 0 ? dst_tex : 0;
        if (!preload)
            code |= CODE_PRELOAD(t, 1, 2);
        else {
            spare = b.n;
            low(&b, LO_READ_XY(t, 2));
        }
    }

    /* colour key: in the first word if the source is there from the beginning, else in a word after the palette */
    if (mode & PGX_BLOP_SRC_CKEY) {
        /* It has to come before the first change of the colour, which the spare word may contain. */
        if (index && spare < 0)
            low(&b, LO_IDLE);
        uint32_t* lo = &b.w[!index ? 0 : spare < 0 ? b.n - 1 : spare].lo;
        *lo = (*lo & ~0x000e0000u) | 6u << 17 | 1u << 20; /* keep if C2 != r0 */
    }

    /* What to compute. The order of the steps and of the factors is that of the original library; another one changes
       the last bit. */
    const bool stencil = mode & (PGX_BLOP_STENCIL_XY | PGX_BLOP_STENCIL_TXTY), force = mode & PGX_BLOP_FORCE_A;
    const bool alpha_op = (force && !complete) || (mode & PGX_BLOP_MODULATE_A && !force);
    const bool early = !complete && alpha_op && mode & PGX_BLOP_SRC_PREMULT; /* before the constant colour */
    uint32_t hi[7], c = 0, a = 0;
    int n = 0;

    if (mode & PGX_BLOP_RECOLOR)
        c = HI(C_MAD, 0, 3, 5, 7, 0, 0, 0, 0, 0, 0);
    else if (mode & PGX_BLOP_MODULATE_RGB)
        c = HI(C_MAD, 0, 1, 4, ZERO, 0, 0, 0, 0, 0, 0);
    else if (early)
        c = HI(C_MAD, 0, 0, 1, ZERO, 0, 0, 0, 0, 0, 0);

    if (alpha_op)
        a = force ? HI(0, 0, 0, 0, 0, 0, A_COPY, 0, 12, 0, 0) : HI(0, 0, 0, 0, 0, 0, A_MUL, 0, 12, 0, 0);
    else if (force)
        hi[n++] = HI(0, 0, 0, 0, 0, 0, A_COPY, 0, 12, 0, 0);

    if (stencil) {
        const uint32_t by_stencil = HI(0, 0, 0, 0, 0, 0, A_MAD, 0, 3, ZERO, 0);
        if (alpha_op)
            hi[n++] = by_stencil;
        else
            a = by_stencil;
        zero = true;
    }

    if (c | a)
        hi[n++] = c | a;
    if (mode & (PGX_BLOP_MODULATE_RGB | PGX_BLOP_SRC_PREMULT))
        zero = true;
    /* the alpha stays */
    if (mode & PGX_BLOP_SRC_PREMULT && !early)
        hi[n++] = HI(C_MAD, 0, 0, 1, ZERO, 0, A_COPY, 0, 0, 0, 0);

    bool independent = n > 0 || (src != PGX_BF_ONE && !of_target(src)); /* hi[0] does not use the background */
    if (in_program) {
        int fc, fa, s = 0;
        if (src != PGX_BF_ONE) {
            pgx_i_factor(src, 0, back, &fc, &fa);
            const int by = src == 12 || src == 13 ? back : 0;
            hi[n++] = HI(C_MAD, by, fc & 15, fc >> 4, ZERO, 3, A_MUL, 0, fa, 0, 3); /* r3 = source * factor */
            zero = true;
            s = 3;
        }

        if (dst != PGX_BF_ZERO) {
            pgx_i_factor(dst, 0, back, &fc, &fa);
            hi[n++] = mad(back, fc, s, 0, back, fa, s, 0);
        }

        rop = 1;
    } else
        rop = src | dst << 8;
    if (!n)
        hi[n++] = HI_R0;
    int first = 0;
    if (spare >= 0 && independent)
        b.w[spare].hi = hi[first++];
    for (int i = first; i < n; i++) {
        b.w[b.n].lo = LO_IDLE;
        b.w[b.n].hi = hi[i];
        b.n++;
    }

    b.w[b.n - 1].lo = (b.w[b.n - 1].lo & 0x7ff80000u) | (out & 0x7ffffu);
    if (mode & PGX_BLOP_SRC_CKEY && !index && b.n >= 2 && b.w[0].hi == 0 && (b.w[0].lo & 7u) == 0) {
        /* the comparison sits in a word of its own: move it into the next one */
        uint32_t compare = b.w[0].lo & 0x07fe0000u;
        b.w[1].lo = (b.w[1].lo & ~0x07fe0000u) | compare;
        for (int i = 1; i < b.n; i++)
            b.w[i - 1] = b.w[i];
        b.n--;
    }

    if (spare == 0 && !(mode & (PGX_BLOP_STENCIL_XY | PGX_BLOP_STENCIL_TXTY)))
        pgx_i_busy(b.w, b.n);
    b.w[b.n - 1].hi |= HI_END;
    rop |= mode & (PGX_BLOP_DST_CKEY | PGX_BLOP_DST_CKEY_NEG);
    uint32_t* p = pgx_i_room_state(2);
    if (p) {
        matrix_for(&p, fg != PGX_NOTEX || (complete && mode & PGX_BLOP_STENCIL_TXTY));
        pgx_i_end(p);
    }

    for (int i = 0; i < b.n; i++)
        pgx_i.prog[i] = b.w[i];
    pgx_i.prog_n = b.n;
    pgx_i.prog_ptr = code;
    pgx_i.prog_const0 = zero;
    pgx_i.rop = rop;
    pgx_i_nothing_left();
    pgx_i.left_blend = 0;
    pgx_i.lost |= PGX_LOST_BLEND;
    pgx_i_restore(PGX_LOST_BLEND);
}

void pgx_debug_overdraws(uint32_t enable) {
    pgx_i.overdraw = enable != 0;
}

void pgx_i_clip(int x0, int y0, int x1, int y1) {
    uint32_t* p = pgx_i_room_state(4);
    if (!p) {
        pgx_i_without_list(PGX_REG_CLIPMIN, pgx_i_yx(x0, y0));
        pgx_i_without_list(PGX_REG_CLIPMAX, pgx_i_yx(x1, y1));
        return;
    }

    pgx_i_keep(&p, PGX_REG_CLIPMIN, pgx_i_yx(x0, y0));
    pgx_i_keep(&p, PGX_REG_CLIPMAX, pgx_i_yx(x1, y1));
    pgx_i_end(p);
}

/* A matrix with perspective that the user has set stays, although every list leaves 0, 0, 1 behind. */
static PGX_RARE void restore_row(void) {
    if (pgx_i.known[PGX_REG_MATRIX(0) / 128] >> (PGX_REG_MATRIX(0) / 4 & 31) & 0x3fu)
        return; /* another one has been set */

    uint32_t* p = pgx_i_room(6);
    if (!p)
        return;

    for (int i = 0; i < 3; i++) {
        pgx_i_note(PGX_REG_MATRIX(6 + i), pgx_i.row[i]);
        pgx_i_put(&p, PGX_REG_MATRIX(6 + i), pgx_i.row[i]);
    }

    pgx_i_end(p);
    pgx_i.bent = true;
}

/* The library's own drawing (vector graphics, filters, transitions) changes state that belongs to the user. It marks
   what it changed in "lost", and the next drawing function writes it again. */
void pgx_i_restore(uint32_t what) {
    if (pgx_i.flags & PGX_DRAW_GRADIENT)
        pgx_i_gradient_regs();
    if (pgx_i.left && pgx_i.lost & PGX_LOST_BLEND)
        pgx_i_nothing_left(); /* its program is gone */
    what &= pgx_i.lost;
    if (!what)
        return;

    pgx_i.lost &= ~what;
    for (int i = 0; i < 4; i++)
        if (what & PGX_LOST_TEX(i))
            pgx_i_tex_regs(i, &pgx_i.tex[i]);
    if (what & PGX_LOST_COLOR) {
        pgx_i_set(PGX_REG_TEX_COLOR, pgx_i.tex_color);
        pgx_i_set(PGX_REG_DRAW_COLOR, pgx_i.color);
    }

    if (what & PGX_LOST_CONST) {
        for (int i = 1; i < 4; i++)
            pgx_i_set(PGX_REG_CONST(i), pgx_i.constant[i]);
        pgx_i_set(PGX_REG_ROP_COLOR, pgx_i.rop_color);
        pgx_i_set(PGX_REG_DST_KEY, pgx_i.dst_key);
    }

    if (what & PGX_LOST_CLIP) {
        pgx_i_clip(pgx_i.clip[0], pgx_i.clip[1], pgx_i.clip[2], pgx_i.clip[3]);
    }

    if (what & PGX_LOST_ROW)
        restore_row();
    if (what & PGX_LOST_VERTEX_MODE)
        pgx_i_set(PGX_REG_VERTEX_MODE, 1);

    if (what & PGX_LOST_BLEND) {
        if (pgx_i.left_blend) {
            const int fg = pgx_i.fg;
            pgx_i_blend_left(pgx_i.left_blend & ~PGX_LEFT_BLEND);
            pgx_i.fg = fg;
            return;
        }

        if (pgx_i.prog_const0 & PGX_RAW_CODE && pgx_i.own_ptr
            && pgx_i.own_ptr
                   == pgx_i.shadow[PGX_REG_CODEPTR / 4]) { /* only the end of the last list has overwritten it */
            pgx_i_own_back(pgx_i.own_ptr);
            return;
        }

        pgx_i.prog_const0 &= ~PGX_RAW_CODE;
        uint32_t* p = pgx_i_room_state(4);
        if (!p)
            return;

        pgx_i_keep(&p, PGX_REG_ROP, pgx_i.rop);
        if (pgx_i.prog_const0)
            pgx_i_keep(&p, PGX_REG_CONST(0), pgx_i.prog_const0 == 2 ? pgx_i.constant[0] : 0);
        pgx_i_end(p);
        pgx_i_code(pgx_i.prog_ptr | (uint32_t)pgx_i_program(pgx_i.prog, pgx_i.prog_n));
    }
}

/* ------------------------------------------------------------------ clip rectangle, edges, gradient */
void pgx_i_clip_corners(int c[4], int32_t x, int32_t y, uint32_t w, uint32_t h) {
    const int64_t x1 = (int64_t)x + (int32_t)w, y1 = (int64_t)y + (int32_t)h; /* negative: nothing is drawn */
    c[2] = x1 > 0x7fff ? 0x7fff : x1 < 0 ? 0 : (int)x1;
    c[3] = y1 > 0x7fff ? 0x7fff : y1 < 0 ? 0 : (int)y1;
    c[0] = pgx_i_min(pgx_i_max(x, 0), c[2]);
    c[1] = pgx_i_min(pgx_i_max(y, 0), c[3]);
}

void pgx_set_clip(int32_t x, int32_t y, uint32_t w, uint32_t h) {
    int c[4];
    pgx_i_clip_corners(c, x, y, w, h);
    for (int i = 0; i < 4; i++)
        pgx_i.clip[i] = c[i];
    pgx_i.lost &= ~PGX_LOST_CLIP;
    pgx_i.temp_clip = false;
    pgx_i_clip(c[0], c[1], c[2], c[3]);
}

uint32_t pgx_enable_aa_flags(uint32_t aa) {
    uint32_t old = pgx_i.aa;
    pgx_i.aa = aa & PGX_AA_ALL;
    return old;
}

uint32_t pgx_enable_aa(uint8_t e0, uint8_t e1, uint8_t e2, uint8_t e3) {
    return pgx_enable_aa_flags((e0 ? PGX_AA_E0 : 0) | (e1 ? PGX_AA_E1 : 0) | (e2 ? PGX_AA_E2 : 0)
                               | (e3 ? PGX_AA_E3 : 0));
}

void pgx_tri_cull(pgx_tri_cull_t cull) {
    pgx_i.flags = (pgx_i.flags & ~(uint32_t)PGX_CULL_ALL) | ((uint32_t)cull & PGX_CULL_ALL);
}

void pgx_hide_triangles(pgx_tri_cull_t direction) {
    pgx_i.hidden = (uint32_t)direction & PGX_CULL_ALL;
}

void pgx_enable_depth(int enable) {
    (void)enable;
}

void pgx_enable_gradient(int enable) {
    pgx_i.gradient = 0;
    pgx_i.flags &= ~PGX_DRAW_GRADIENT;
    if (!enable)
        return;

    pgx_i.flags |= PGX_DRAW_GRADIENT;
    pgx_i_gradient_regs();
}

void pgx_enable_anchored_gradient(int enable) {
    pgx_i.flags &= ~PGX_DRAW_GRADIENT;
    pgx_i.gradient = enable != 0;
}

static void gradient_part(uint32_t reg, uint32_t step, const float* v) {
    uint32_t* p = pgx_i_room(8);
    if (!p)
        return;

    for (uint32_t c = 0; c < 4; c++)
        pgx_i_put(&p, reg + step * c, pgx_i_fx(v[c]));
    pgx_i_end(p);
}

void pgx_set_gradient(float r_init, float g_init, float b_init, float a_init, float r_dx, float r_dy, float g_dx,
                      float g_dy, float b_dx, float b_dy, float a_dx, float a_dy) {
    /* pgx_i_gradient() probably has to write another start */
    const bool later = pgx_i.gradient && (pgx_i.clip[0] > 0 || pgx_i.clip[1] > 0);
    uint32_t* p = pgx_i_room(24);
    pgx_i.grad_is_fx = false;
    pgx_i.lost = (pgx_i.lost & ~PGX_LOST_GRAD) | (!p ? PGX_LOST_GRAD : later ? PGX_LOST_GRAD_START : 0);

#define VALUE(i, c, reg, v)                                                                                            \
    pgx_i.grad[i][c] = v;                                                                                              \
    if (p)                                                                                                             \
        pgx_i_put(&p, reg(c), pgx_i_fx(v));
#define START(c, v)                                                                                                    \
    pgx_i.grad[0][c] = v;                                                                                              \
    if (p && !later)                                                                                                   \
        pgx_i_put(&p, PGX_REG_GRAD_START(c), pgx_i_fx(v));
    START(0, r_init)
    VALUE(1, 0, PGX_REG_GRAD_DX, r_dx)
    VALUE(2, 0, PGX_REG_GRAD_DY, r_dy)
    START(1, g_init)
    VALUE(1, 1, PGX_REG_GRAD_DX, g_dx)
    VALUE(2, 1, PGX_REG_GRAD_DY, g_dy)
    START(2, b_init)
    VALUE(1, 2, PGX_REG_GRAD_DX, b_dx)
    VALUE(2, 2, PGX_REG_GRAD_DY, b_dy)
    START(3, a_init)
    VALUE(1, 3, PGX_REG_GRAD_DX, a_dx)
    VALUE(2, 3, PGX_REG_GRAD_DY, a_dy)
#undef START
#undef VALUE

    if (p)
        pgx_i_end(p);
}

/* what pgx_set_gradient_fx() has set, as numbers for all functions that need them */
void pgx_i_grad_ready(void) {
    if (!pgx_i.grad_is_fx)
        return;

    for (int i = 0; i < 3; i++)
        for (int c = 0; c < 4; c++)
            pgx_i.grad[i][c] = (float)pgx_i.grad_fx[i][c] * (1.0f / 65536);
    pgx_i.grad_is_fx = false;
}

/* what pgx_set_gradient() has set, if a new command list or the anchored gradient has changed it */
void pgx_i_gradient_regs(void) {
    if (!(pgx_i.lost & PGX_LOST_GRAD))
        return;

    pgx_i_grad_ready();
    if (pgx_i.lost & PGX_LOST_GRAD & ~PGX_LOST_GRAD_START) {
        gradient_part(PGX_REG_GRAD_DX(0), 8, pgx_i.grad[1]);
        gradient_part(PGX_REG_GRAD_DY(0), 8, pgx_i.grad[2]);
    }

    gradient_part(PGX_REG_GRAD_START(0), 4, pgx_i.grad[0]);
    pgx_i.lost &= ~PGX_LOST_GRAD;
}

/* The core counts from the first corner that is left after clipping (7.4). x, y: first pixel of what is drawn next. */
void pgx_i_gradient(int x, int y) {
    pgx_i_grad_ready();
    if (pgx_i.lost & PGX_LOST_GRAD & ~PGX_LOST_GRAD_START) {
        gradient_part(PGX_REG_GRAD_DX(0), 8, pgx_i.grad[1]);
        gradient_part(PGX_REG_GRAD_DY(0), 8, pgx_i.grad[2]);
        pgx_i.lost = (pgx_i.lost & ~PGX_LOST_GRAD) | PGX_LOST_GRAD_START;
    }

    int dx = pgx_i_max(pgx_i.clip[0], x) - (pgx_i.composed ? pgx_i.ox : x),
        dy = pgx_i_max(pgx_i.clip[1], y) - (pgx_i.composed ? pgx_i.oy : y);
    if (!dx && !dy) {
        if (pgx_i.lost & PGX_LOST_GRAD) {
            gradient_part(PGX_REG_GRAD_START(0), 4, pgx_i.grad[0]);
            pgx_i.lost &= ~PGX_LOST_GRAD;
        }

        return;
    }

    float s[4];
    for (int c = 0; c < 4; c++)
        s[c] = pgx_i.grad[0][c] + (float)dx * pgx_i.grad[1][c] + (float)dy * pgx_i.grad[2][c];
    gradient_part(PGX_REG_GRAD_START(0), 4, s);
    pgx_i.lost |= PGX_LOST_GRAD_START;
}

bool pgx_i_compose(float x, float y) {
    if (!pgx_i.gradient || pgx_i.composed)
        return false;

    pgx_i.composed = true;
    pgx_i.ox = pgx_i_floor(x);
    pgx_i.oy = pgx_i_floor(y);

    return true;
}

void pgx_set_depth(float start, float dx, float dy) {
    if (!(pgx_i_dev.config & PGX_CONFIG_DEPTH)) {
        if (!pgx_i.cl)
            (void)pgx_i_room(0); /* reports that */
        return;
    }

    const float v[3] = {start, dx, dy};
    for (int i = 0; i < 3; i++) { /* 1.0 = 0xffffff; low word with the fraction first */
        double z = floor((double)v[i] * 16777215.0 * 4294967296.0 + 0.5);
        double hi = floor(z / 4294967296.0);
        pgx_i_cmd(PGX_REG_DEPTH(2 * i), (uint32_t)(z - hi * 4294967296.0));
        pgx_i_cmd(PGX_REG_DEPTH(2 * i + 1), (uint32_t)(int32_t)hi);
    }
}

void pgx_get_dirty_region(int* minx, int* miny, int* maxx, int* maxy) {
    uint32_t a = pgx_reg_read(PGX_REG_DIRTY_MIN), b = pgx_reg_read(PGX_REG_DIRTY_MAX);
    *minx = (int)(a & 0xffffu);
    *miny = (int)(a >> 16);
    *maxx = (int)(b & 0xffffu);
    *maxy = (int)(b >> 16);
    pgx_clear_dirty_region_imm();
}

void pgx_clear_dirty_region(void) {
    pgx_i_command(PGX_REG_DIRTY_MIN, 0);
}

void pgx_clear_dirty_region_imm(void) {
    pgx_reg_write(PGX_REG_DIRTY_MIN, 0);
}

/* ------------------------------------------------------------------ primitives */
void pgx_i_draw(uint32_t cmd) {
    pgx_i_cmd(PGX_CMD_HOLD | PGX_REG_DRAW_CMD, cmd | (pgx_i.gradient ? PGX_DRAW_GRADIENT : 0));
}

void pgx_i_translate(float x, float y) {
    uint32_t* p = pgx_i_room(8);
    if (p)
        pgx_i_end(pgx_i_translate_words(p, x, y));
}

/* Like the original: a perspective as weak as this is none. */
static PGX_RARE void flat_matrix(const float* m) {
    const float w = m[8], flat[9] = {m[0] / w, m[1] / w, m[2] / w, m[3] / w, m[4] / w, m[5] / w, 0, 0, 1};
    pgx_i_matrix(flat);
}

void pgx_i_matrix(const float m[9]) {
    if (m[8] != 1 && m[8] != 0 && fabsf(m[6]) < 1e-7f && fabsf(m[7]) < 1e-7f) {
        flat_matrix(m);
        return;
    }

    const uint32_t* b = (const uint32_t*)(const void*)m;
    uint32_t t[9];
#if !defined(__GNUC__) /* others may assume that floats are not read as integers */
    for (int i = 0; i < 9; i++)
        t[i] = pgx_i_bits(m[i]);
    b = t;
#else
    __asm("" : : "m"(*(const float (*)[9])m));
    (void)t;
#endif
    if (!((b[0] ^ 0x3f800000u) | (b[4] ^ 0x3f800000u) | (b[8] ^ 0x3f800000u) | ((b[1] | b[3] | b[6] | b[7]) << 1))) {
        pgx_i_translate(m[2], m[5]);
        return;
    }

    uint32_t *p = pgx_i_room(22), *s = &pgx_i.shadow[PGX_REG_MATRIX(0) / 4];
    if (!p)
        return;

    /* MM00 to MM21 are the bits 24 to 31 of one word, MM22 is bit 0 of the next one */
    const uint32_t known =
        pgx_i.known[PGX_REG_MATRIX(0) / 128] >> 24 | (pgx_i.known[PGX_REG_MATRIX(8) / 128] & 1u) << 8;
    if (pgx_i_after_mm12(p)) {
        pgx_i_drop(PGX_REG_MATMULT);
        pgx_i_keep(&p, PGX_REG_MATMULT, 0);
    }

#define ELEMENT(i)                                                                                                     \
    if (!(known >> (i) & 1u) || s[i] != b[i]) {                                                                        \
        s[i] = b[i];                                                                                                   \
        p[0] = PGX_REG_MATRIX(i);                                                                                      \
        p[1] = b[i];                                                                                                   \
        p += 2;                                                                                                        \
    }

    ELEMENT(0)
    ELEMENT(1)
    ELEMENT(2) ELEMENT(3) ELEMENT(4) ELEMENT(5) const uint32_t bent = ((b[6] | b[7]) << 1) | (b[8] ^ 0x3f800000u);
    if (bent || (known & 0x1c0u) != 0x1c0u || pgx_i.bent) {
        ELEMENT(6) ELEMENT(7) ELEMENT(8) pgx_i.bent = bent != 0;
    }
#undef ELEMENT

    pgx_i.known[PGX_REG_MATRIX(0) / 128] |= 0xff000000u;
    pgx_i.known[PGX_REG_MATRIX(8) / 128] |= 1u;
    pgx_i_keep(&p, PGX_REG_MATMULT, 0); /* last, since writing MM00 changes it */
    pgx_i.matrix_off = false;
    pgx_i_end(p);
}

/* see scaling_words(): what is known of the matrix in the GPU decides which numbers have to be written */
static PGX_RARE uint32_t* scaling_words_needed(uint32_t* p, float a, float c, float e, float f) {
    const uint32_t known = pgx_i.known[PGX_REG_MATRIX(0) / 128] >> 24;
    uint32_t* const s = &pgx_i.shadow[PGX_REG_MATRIX(0) / 4];
    if (pgx_i_after_mm12(p)) {
        pgx_i_drop(PGX_REG_MATMULT);
        pgx_i_keep(&p, PGX_REG_MATMULT, 0);
    }

#define ELEMENT(i, f)                                                                                                  \
    do {                                                                                                               \
        const uint32_t v = pgx_i_bits(f);                                                                              \
        if (!(known >> (i) & 1u) || s[i] != v) {                                                                       \
            s[i] = v;                                                                                                  \
            pgx_i_put(&p, PGX_REG_MATRIX(i), v);                                                                       \
        }                                                                                                              \
    } while (0)
    ELEMENT(0, a);
    ELEMENT(2, c);
    if ((known & 0xau) != 0xau || s[1] | s[3]) {
        s[1] = s[3] = 0;
        pgx_i_put(&p, PGX_REG_MATRIX(1), 0);
        pgx_i_put(&p, PGX_REG_MATRIX(3), 0);
    }

    ELEMENT(4, e);
    ELEMENT(5, f);
    if ((known & 0xc0u) != 0xc0u || !(pgx_i.known[PGX_REG_MATRIX(8) / 128] & 1u) || pgx_i.bent) {
        s[6] = s[7] = 0;
        s[8] = 0x3f800000u;
        pgx_i_put(&p, PGX_REG_MATRIX(6), 0);
        pgx_i_put(&p, PGX_REG_MATRIX(7), 0);
        pgx_i_put(&p, PGX_REG_MATRIX(8), 0x3f800000u);
        pgx_i.bent = false;
    }
#undef ELEMENT

    pgx_i.known[PGX_REG_MATRIX(0) / 128] |= 0xff000000u;
    pgx_i.known[PGX_REG_MATRIX(8) / 128] |= 1u;
    pgx_i_keep(&p, PGX_REG_MATMULT, 0);
    pgx_i.matrix_off = false;

    return p;
}

/* the same for a scaling without rotation, which is frequent: u = a x + c, v = e y + f */
/* at most 22 words */
PGX_INLINE uint32_t* scaling_words(uint32_t* p, float a, float c, float e, float f) {
    const uint32_t row = pgx_i.known[PGX_REG_MATRIX(0) / 128], needed = 0xff000000u | 1u << (PGX_REG_MATMULT / 4 & 31);
    uint32_t* const s = &pgx_i.shadow[PGX_REG_MATRIX(0) / 4];
    if ((row & needed) != needed || s[1] | s[3] | pgx_i.shadow[PGX_REG_MATMULT / 4]
        || !(pgx_i.known[PGX_REG_MATRIX(8) / 128] & 1u) || pgx_i.bent)
        return scaling_words_needed(p, a, c, e, f);

    if (pgx_i_after_mm12(p))
        pgx_i_put(&p, PGX_REG_MATMULT, 0);

    /* only four numbers, which are not compared first */
    s[0] = pgx_i_bits(a);
    s[2] = pgx_i_bits(c);
    s[4] = pgx_i_bits(e);
    s[5] = pgx_i_bits(f);
    pgx_i_put(&p, PGX_REG_MATRIX(0), s[0]);
    pgx_i_put(&p, PGX_REG_MATRIX(2), s[2]);
    pgx_i_put(&p, PGX_REG_MATRIX(4), s[4]);
    pgx_i_put(&p, PGX_REG_MATRIX(5), s[5]);
    pgx_i.matrix_off = false;

    return p;
}

void pgx_i_scaling(float a, float c, float e, float f) {
    if (a == 1 && e == 1) {
        pgx_i_translate(c, f);
        return;
    }

    uint32_t* p = pgx_i_room(22);
    if (p)
        pgx_i_end(scaling_words(p, a, c, e, f));
}

void pgx_i_rect(int x0, int y0, int x1, int y1) {
    if (x1 > 0x7fff)
        x1 = 0x7fff;
    if (y1 > 0x7fff)
        y1 = 0x7fff;
    int cx = pgx_i_max(x0, 0), cy = pgx_i_max(y0, 0);
    if (cx >= x1 || cy >= y1)
        return;
    if (pgx_i.lost)
        pgx_i_restore(~PGX_LOST_GRAD);
    if (!pgx_i.gradient) {
        uint32_t* p = pgx_i_room(6);
        if (p)
            pgx_i_end(pgx_i_rect_words(p, cx, cy, x1, y1));
        return;
    }

    pgx_i_gradient(x0, y0);
    uint32_t* p = pgx_i_room(6);
    if (!p)
        return;

    pgx_i_put(&p, PGX_REG_STARTXY, pgx_i_yx(cx, cy));
    pgx_i_put(&p, PGX_REG_ENDXY, pgx_i_yx(x1, y1));
    pgx_i_put(&p, PGX_CMD_HOLD | PGX_REG_DRAW_CMD, PGX_DRAW_RECT | PGX_DRAW_GRADIENT | pgx_i.flags);
    pgx_i_end(p);
}

/* both at once */
static PGX_RARE void scaled_rect_apart(float a, float c, float e, float f, int x0, int y0, int x1, int y1) {
    pgx_i_scaling(a, c, e, f);
    pgx_i_rect(x0, y0, x1, y1);
}

void pgx_i_scaled_rect(float a, float c, float e, float f, int x0, int y0, int x1, int y1) {
    const int cx = pgx_i_max(x0, 0), cy = pgx_i_max(y0, 0);
    if ((a == 1 && e == 1) || pgx_i.lost || pgx_i.gradient || x1 > 0x7fff || y1 > 0x7fff || cx >= x1 || cy >= y1) {
        scaled_rect_apart(a, c, e, f, x0, y0, x1, y1);
        return;
    }

    uint32_t* p = pgx_i_room(28);
    if (p)
        pgx_i_end(pgx_i_rect_words(scaling_words(p, a, c, e, f), cx, cy, x1, y1));
}

/* image without scaling: u = x + tx, v = y + ty */
void pgx_i_image(float tx, float ty, int x0, int y0, int w, int h) {
    if (w <= 0 || h <= 0) {
        pgx_i_translate(tx, ty); /* the matrix stays for whatever follows */
        return;
    }

    const int x1 = pgx_i_end_of(x0, w), y1 = pgx_i_end_of(y0, h), cx = pgx_i_max(x0, 0), cy = pgx_i_max(y0, 0);
    if (pgx_i.gradient) {
        pgx_i_translate(tx, ty);
        pgx_i_rect(x0, y0, x1, y1);
        return;
    }

    if (cx >= x1 || cy >= y1) {
        pgx_i_translate(tx, ty);
        return;
    }

    if (pgx_i.lost)
        pgx_i_restore(~PGX_LOST_GRAD);
    uint32_t* p = pgx_i_room(14);
    if (p)
        pgx_i_end(pgx_i_rect_words(pgx_i_translate_words(p, tx, ty), cx, cy, x1, y1));
}

PGX_FAST void pgx_i_poly(const float* v, int n, uint32_t cmd) {
    uint32_t* p = pgx_i_room(18);
    if (!p)
        return;

    p = pgx_i_vertex(pgx_i_vertex(p, 0, v), 1, v + 2);
    if (n > 2)
        p = pgx_i_vertex(p, 2, v + 4);
    if (n > 3)
        p = pgx_i_vertex(p, 3, v + 6);
    p[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
    p[1] = cmd;
    pgx_i_end(p + 2);
}

/* The next quad of a strip that began with pgx_i_poly(): two new corners, the other two stay in the registers. The
   first quad ends at corners 1 and 2; these are replaced after 0 and 3, and so on in turn. v: the new end, on the side
   of corners 0 and 1 first. */
PGX_FAST void pgx_i_strip(const float* v, int odd, uint32_t cmd) {
    uint32_t* p = pgx_i_room(10);
    if (!p)
        return;
    if (odd)
        p = pgx_i_vertex(pgx_i_vertex(p, 0, v), 3, v + 2);
    else
        p = pgx_i_vertex(pgx_i_vertex(p, 1, v), 2, v + 2);
    p[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
    p[1] = cmd;
    pgx_i_end(p + 2);
}

static inline void prepare(const float* v, int n) {
    if (pgx_i.lost)
        pgx_i_restore(~PGX_LOST_GRAD);
    if (pgx_i.gradient) {
        int top = 0;
        for (int i = 1; i < n; i++)
            if (v[2 * i + 1] < v[2 * top + 1] || (v[2 * i + 1] == v[2 * top + 1] && v[2 * i] < v[2 * top]))
                top = i;
        pgx_i_gradient(pgx_i_floor(v[2 * top]), pgx_i_floor(v[2 * top + 1]));
    }
}

static void polygon(const float* v, int n, uint32_t cmd) {
    prepare(v, n);
    pgx_i_poly(v, n, cmd | (pgx_i.gradient ? PGX_DRAW_GRADIENT : 0) | pgx_i.flags);
}

void pgx_i_quad(const float* v, uint32_t aa) {
    polygon(v, 4, PGX_DRAW_QUAD | aa);
}

void pgx_i_tri(const float* v, uint32_t aa) {
    polygon(v, 3, PGX_DRAW_TRIANGLE | aa);
}

void pgx_i_tri_corner(int i, float x, float y, uint32_t aa) {
    float* const v = pgx_i.tri;
    v[2 * i] = x;
    v[2 * i + 1] = y;
    bool hidden = false;
    if (pgx_i.hidden) {
        const float a = (v[2] - v[0]) * (v[5] - v[1]) - (v[4] - v[0]) * (v[3] - v[1]);
        hidden = (a > 0 && pgx_i.hidden & PGX_CULL_CW) || (a < 0 && pgx_i.hidden & PGX_CULL_CCW);
    }

    if (!hidden)
        prepare(v, 3);

    uint32_t* p = pgx_i_room(6);
    if (!p)
        return;
    p = pgx_i_vertex(p, i, v + 2 * i);
    if (!hidden) {
        p[0] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
        p[1] = PGX_DRAW_TRIANGLE | aa | (pgx_i.gradient ? PGX_DRAW_GRADIENT : 0) | pgx_i.flags;
        p += 2;
    }

    pgx_i_end(p);
}
