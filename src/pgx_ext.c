/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Functions beyond the original interface, see pgx_ext.h. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize("O3", "no-tree-loop-distribute-patterns", "align-functions=16")
#endif

#include "pgx_internal.h"
#include "pgx_ext.h"
#include "pgx_shader_blur.h"
#include <stddef.h>

/* ------------------------------------------------------------------ what the GPU can do */
pgx_capabilities_t pgx_get_capabilities(void) {
    pgx_capabilities_t c;
    pgx_i_clear(&c, sizeof c);
    if (!pgx_i_dev.ready) {
        pgx_i_error(PGX_ERR_NO_INIT);
        return c;
    }

    c.config = pgx_i_dev.config;
    c.configh = pgx_i_dev.configh;
    c.program_words = (uint8_t)PGX_I_WORDS;
    /* measured on the only known variant with vector unit */
    c.vector_unit = c.dither = c.coverage_register = PGX_I_VG;
    c.radial = PGX_I_RADIAL;

    return c;
}

int pgx_detect_gpu(void) {
    if (!pgx_i_dev.rb || pgx_checkGPUPresence() != 0)
        return PGX_GPU_AUTO;

    const uint32_t have = pgx_reg_read(PGX_REG_CONFIGH);
    int gpu = PGX_GPU_KNOWN;
    if (have & PGX_CONFIGH_VG)
        gpu |= PGX_GPU_VG | PGX_GPU_32_WORDS;
    if (have & PGX_CONFIGH_RADIAL)
        gpu |= PGX_GPU_RADIAL;

    return gpu;
}

const char* pgx_gpu_option(void) {
    switch (pgx_detect_gpu()) {
    case PGX_GPU_H7RS:
        return "-DPGX_GPU=PGX_GPU_H7RS";
    case PGX_GPU_U5G:
        return "-DPGX_GPU=PGX_GPU_U5G";
    case PGX_GPU_KNOWN | PGX_GPU_RADIAL:
        return "-DPGX_GPU=0x102";
    case PGX_GPU_KNOWN | PGX_GPU_VG | PGX_GPU_32_WORDS:
        return "-DPGX_GPU=0x105";
    default:
        return "-DPGX_GPU=PGX_GPU_AUTO";
    }
}

/* 1 source, 2 target, 4 and 8 the same with vector unit only. HARDWARE.md 6.1 and 11.6 */
static int format_use(uint32_t f) {
    switch (f) {
    case PGX_RGBX8888:
    case PGX_RGBA8888:
    case PGX_XRGB8888:
    case PGX_ARGB8888:
    case PGX_RGB565:
    case PGX_RGBA5551:
    case PGX_RGBA4444:
    case PGX_L8:
    case PGX_ABGR8888:
    case PGX_BGRA8888:
    case PGX_BGRX8888:
    case PGX_RV:
    case PGX_GU:
    case PGX_BY:
    case PGX_UV:
    case PGX_RGB332:
        return 3;
    case PGX_A8:
        return 1 | 8;
    case PGX_L1:
    case PGX_A1:
    case PGX_UYVY:
    case PGX_A1LE:
    case PGX_A2LE:
    case PGX_A4LE:
    case PGX_L1LE:
    case PGX_L2LE:
    case PGX_L4LE:
    case PGX_A2:
    case PGX_L2:
    case PGX_A4:
    case PGX_L4:
    case PGX_TSC4:
    case PGX_TSC6:
    case PGX_TSC6A:
        return 1;
    case PGX_XBGR8888:
    case PGX_COV_EVENODD:
    case PGX_COV_NONZERO:
    case PGX_AL88:
    case PGX_AL44:
        return 4;
    case PGX_BGR565:
    case PGX_BGR24:
    case PGX_RGB24:
    case PGX_RGBA2222:
    case PGX_ABGR2222:
    case PGX_BGRA2222:
    case PGX_ARGB2222:
    case PGX_ARGB1555:
    case PGX_ARGB4444:
    case PGX_BGRA5551:
    case PGX_ABGR1555:
    case PGX_BGRA4444:
    case PGX_ABGR4444:
        return 12;
    default:
        return 0;
    }
}

int pgx_format_supported(pgx_tex_format_t format, int use) {
    int u = format_use(format & PGX_FORMAT_MASK), have = (u & 3) | (PGX_I_VG ? u >> 2 : 0);
    if (format & ~PGX_FORMAT_MASK && !(format == ((format & PGX_FORMAT_MASK) | PGX_DITHER) && PGX_I_VG))
        return 0;
    return use && (have & use) == use;
}

/* ------------------------------------------------------------------ jobs */
int pgx_cl_done(const pgx_cmdlist_t* cl) {
    return !cl || pgx_i_done(cl->submission_id);
}

int pgx_wait_idle(void) {
    if (!pgx_i_dev.rb) {
        pgx_i_error(PGX_ERR_NO_INIT);
        return -1;
    }

    int32_t id = pgx_i_dev.rb->last_submission_id;

    return pgx_i_done(id) ? 0 : pgx_wait_irq_cl(id);
}

/* ------------------------------------------------------------------ own drawing: everything it changes is marked as
   lost */
void pgx_i_bind_image(int unit, const pgx_image_t* i, uint32_t mode) {
    const pgx_i_tex t = {(uint32_t)i->base,
                         i->format,
                         mode,
                         i->w,
                         i->h,
                         i->stride == -1 ? pgx_stride_size(i->format, (pgx_tex_mode_t)mode, i->w) : i->stride};
    pgx_i_tex_regs(unit, &t);
}

void pgx_i_cover(int w, int h) /* one rectangle over the whole target */
{
    pgx_i_clip(0, 0, w, h);
    pgx_i_cmd(PGX_REG_STARTXY, 0);
    pgx_i_cmd(PGX_REG_ENDXY, pgx_i_yx(w, h));
    pgx_i_cmd(PGX_CMD_HOLD | PGX_REG_DRAW_CMD, PGX_DRAW_RECT);
}

#define LOST (PGX_LOST_BLEND | PGX_LOST_CONST | PGX_LOST_CLIP | PGX_LOST_TEX(0) | PGX_LOST_TEX(1))

bool pgx_i_usable(const pgx_image_t* d, const pgx_image_t* s) {
    if (!pgx_i.cl) {
        pgx_i_error(PGX_ERR_NO_BOUND_CL);
        return false;
    }

    return d && s && d->w && d->h && s->w && s->h && d->w <= 0x7fff && d->h <= 0x7fff && s->w <= 2048 && s->h <= 2048
           && pgx_format_supported(d->format, PGX_USE_TARGET) && pgx_format_supported(s->format, PGX_USE_SOURCE);
}

static void copy(const pgx_image_t* dst, const pgx_image_t* src, uint32_t mode) {
    static const pgx_word w = {LO_OUT, HI_END | HI_R0};
    const float m[9] = {(float)src->w / (float)dst->w, 0, 0, 0, (float)src->h / (float)dst->h, 0, 0, 0, 1};
    pgx_i_nothing_left();
    pgx_i.lost |= LOST;
    pgx_i_bind_image(0, dst, 0);
    pgx_i_bind_image(1, src, mode);
    pgx_i_matrix(m);
    pgx_i_set(PGX_REG_ROP, 1);
    pgx_i_code(CODE(0) | CODE_PRELOAD(1, 0, 0) | (uint32_t)pgx_i_program(&w, 1));
    pgx_i_cover(dst->w, dst->h);
}

int pgx_image_copy(const pgx_image_t* dst, const pgx_image_t* src) {
    if (!pgx_i_usable(dst, src) || dst->w != src->w || dst->h != src->h)
        return -1;

    copy(dst, src, 0);
    return 0;
}

int pgx_image_scale(const pgx_image_t* dst, const pgx_image_t* src) {
    if (!pgx_i_usable(dst, src))
        return -1;

    copy(dst, src, PGX_FILTER_BL);
    return 0;
}

/* One pass of 1/4, 1/2, 1/4 over texels at a distance of dx, dy. */
static void blur_pass(const pgx_image_t* dst, const pgx_image_t* src, int dx, int dy) {
    static const float one[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    pgx_word w[BLUR3D_WORDS];
    uint32_t c[4];
    for (int i = 0; i < BLUR3D_WORDS; i++) {
        w[i].lo = blur3d_code[i][0];
        w[i].hi = blur3d_code[i][1];
    }

    blur3d_constants(c);
    c[2] = pgx_i_yx(-16 * dx, -16 * dy);
    c[3] = pgx_i_yx(16 * dx, 16 * dy);
    pgx_i_nothing_left();
    pgx_i.lost |= LOST;
    pgx_i_bind_image(0, dst, 0);
    pgx_i_bind_image(1, src, 0);
    pgx_i_matrix(one);
    pgx_i_set(PGX_REG_ROP, 1);
    for (int i = 0; i < 4; i++)
        pgx_i_set(PGX_REG_CONST(i), c[i]);
    pgx_i_code(BLUR3D_CODEPTR | (uint32_t)pgx_i_program(w, BLUR3D_WORDS));
    pgx_i_cover(dst->w, dst->h);
}

/* Repeated with the distances 1, 2, 4, ... this comes close to a Gaussian curve. */
int pgx_image_blur(const pgx_image_t* dst, const pgx_image_t* tmp, const pgx_image_t* src, int level) {
    if (!pgx_i_usable(dst, src) || !pgx_i_usable(tmp, dst) || !pgx_format_supported(tmp->format, PGX_USE_SOURCE))
        return -1;
    if (dst->w != src->w || dst->h != src->h || tmp->w != src->w || tmp->h != src->h || tmp->base == dst->base
        || tmp->base == src->base)
        return -1;
    if (level < 1 || level > 5)
        return -1;

    for (int i = 0; i < level; i++) {
        blur_pass(tmp, i ? dst : src, 1 << i, 0);
        blur_pass(dst, tmp, 0, 1 << i);
    }

    return 0;
}

void pgx_palette_swizzle(void* dst, const void* src, int count, int entry_size) {
    uint8_t* d = (uint8_t*)dst;
    const uint8_t* s = (const uint8_t*)src;
    size_t n = (size_t)entry_size;
    if (!d || !s || (n != 2 && n != 4))
        return;

    for (int i = 0; i < 256; i++) {
        uint8_t* to = d + n * (size_t)((i & 15) << 4 | i >> 4);
        if (i < count)
            memcpy(to, s + n * (size_t)i, n);
        else
            memset(to, 0, n);
    }
}

/* ------------------------------------------------------------------ clip stack */
int pgx_clip_push(int32_t x, int32_t y, uint32_t w, uint32_t h) {
    if (pgx_i.clip_n >= PGX_CLIP_DEPTH)
        return -1;

    int c[4];
    pgx_i_copy(c, pgx_i.clip, sizeof c);
    pgx_i_copy(pgx_i.clips[pgx_i.clip_n++], c, sizeof c);
    int64_t x1 = (int64_t)x + w, y1 = (int64_t)y + h;
    if (x > c[0])
        c[0] = x;
    if (y > c[1])
        c[1] = y;
    if (x1 < c[2])
        c[2] = x1 < 0 ? 0 : (int)x1;
    if (y1 < c[3])
        c[3] = y1 < 0 ? 0 : (int)y1;
    pgx_set_clip(c[0], c[1], (uint32_t)pgx_i_max(c[2] - c[0], 0), (uint32_t)pgx_i_max(c[3] - c[1], 0));

    return 0;
}

int pgx_clip_pop(void) {
    if (pgx_i.clip_n <= 0)
        return -1;

    const int* c = pgx_i.clips[--pgx_i.clip_n];
    pgx_set_clip(c[0], c[1], (uint32_t)(c[2] - c[0]), (uint32_t)(c[3] - c[1]));
    return 0;
}

/* ------------------------------------------------------------------ gradients */
static void gradient_rect(int x, int y, int w, int h, const uint32_t colour[3]) {
    if (w <= 0 || h <= 0)
        return;

    float old[3][4];
    int enabled = pgx_i.gradient;
    pgx_color_var_t c[3];
    pgx_i_grad_ready();
    pgx_i_copy(old, pgx_i.grad, sizeof old);
    for (int i = 0; i < 3; i++) {
        c[i].r = (float)(colour[i] & 255u);
        c[i].g = (float)(colour[i] >> 8 & 255u);
        c[i].b = (float)(colour[i] >> 16 & 255u);
        c[i].a = (float)(colour[i] >> 24);
    }

    pgx_interpolate_rect_colors(x, y, w, h, &c[0], &c[1], &c[2]);
    pgx_i.gradient = 1;
    pgx_raster_rect(x, y, w, h);
    pgx_i.gradient = enabled;
    pgx_set_gradient(old[0][0], old[0][1], old[0][2], old[0][3], old[1][0], old[2][0], old[1][1], old[2][1], old[1][2],
                     old[2][2], old[1][3], old[2][3]);
}

void pgx_fill_rect_hgradient(int x, int y, int w, int h, uint32_t left, uint32_t right) {
    const uint32_t c[3] = {left, right, right};
    gradient_rect(x, y, w, h, c);
}

void pgx_fill_rect_vgradient(int x, int y, int w, int h, uint32_t top, uint32_t bottom) {
    const uint32_t c[3] = {top, top, bottom};
    gradient_rect(x, y, w, h, c);
}

/* ------------------------------------------------------------------ images on the screen */
/* Borders of the target; they shrink if there is no room for them. */
static void borders(int from, int size, int a, int b, int out[4]) {
    if (a + b > size) {
        a = a * size / (a + b);
        b = size - a;
    }

    out[0] = from;
    out[1] = from + a;
    out[2] = from + size - b;
    out[3] = from + size;
}

void pgx_blit_nine_patch(int x, int y, int w, int h, int left, int top, int right, int bottom) {
    const pgx_i_tex* t = &pgx_i.tex[pgx_i.fg >= 0 ? pgx_i.fg : 1];
    if (w <= 0 || h <= 0 || left < 0 || top < 0 || right < 0 || bottom < 0 || left > t->w || top > t->h
        || right > t->w - left || bottom > t->h - top)
        return;

    int sx[4] = {0, left, t->w - right, t->w}, sy[4] = {0, top, t->h - bottom, t->h}, dx[4], dy[4];
    borders(x, w, left, right, dx);
    borders(y, h, top, bottom, dy);
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++)
            if (sx[i + 1] > sx[i] && sy[j + 1] > sy[j])
                pgx_blit_subrect_fit(dx[i], dy[j], dx[i + 1] - dx[i], dy[j + 1] - dy[j], sx[i], sy[j],
                                     sx[i + 1] - sx[i], sy[j + 1] - sy[j]);
}

void pgx_blit_mesh(const pgx_vertex_t* v, const uint16_t* index, int triangles) {
    if (!v)
        return;

    for (int i = 0; i < triangles; i++) {
        const pgx_vertex_t* p[3];
        for (int k = 0; k < 3; k++)
            p[k] = &v[index ? index[3 * i + k] : 3 * i + k];
        if (!(p[0]->w > 0 && p[1]->w > 0 && p[2]->w > 0))
            continue;

        pgx_blit_tri_uv(p[0]->x, p[0]->y, p[0]->w, p[1]->x, p[1]->y, p[1]->w, p[2]->x, p[2]->y, p[2]->w, p[0]->u,
                        p[0]->v, p[1]->u, p[1]->v, p[2]->u, p[2]->v);
    }
}

/* ------------------------------------------------------------------ shadows
   The mask holds a rounded square of white on black, blurred. It has "margin" pixels around the shape; "border" pixels
   from the edge inwards it no longer changes along the edge, so that the middle can be stretched. */
#define STATE_AT   offsetof(pgx_i_context, lost)
#define STATE_SIZE (offsetof(pgx_i_context, epoch) - STATE_AT)

static void state_save(uint32_t* s) {
    pgx_i_copy(s, (uint8_t*)&pgx_i + STATE_AT, STATE_SIZE);
}

static void state_back(const uint32_t* s) {
    uint32_t grad = pgx_i.lost & PGX_LOST_GRAD;
    pgx_i_copy((uint8_t*)&pgx_i + STATE_AT, s, STATE_SIZE);
    pgx_i_nothing_left();
    pgx_i.lost |= grad | LOST | PGX_LOST_COLOR;
}

int pgx_shadow_create(pgx_shadow_t* s, int radius, int level) {
    if (!s)
        return -1;

    pgx_i_clear(s, sizeof *s);
    if (radius < 0 || radius > 256 || level < 1 || level > 5)
        return -1;
    if (!pgx_i.cl) {
        pgx_i_error(PGX_ERR_NO_BOUND_CL);
        return -1;
    }

    int m = (1 << level) - 1, b = 2 * m + radius + 1, n = (2 * b + 2 + 3) & ~3;
    s->bo = pgx_buffer_create(2 * n * n);
    if (!s->bo.base_virt) {
        pgx_i_error(PGX_ERR_OUT_OF_GFX_MEMORY);
        return -1;
    }

    pgx_buffer_flush(&s->bo); /* nothing in the data cache may be written over the picture later */
    s->size = (int16_t)n;
    s->border = (int16_t)b;
    s->margin = (int16_t)m;
    pgx_image_t mask = {s->bo.base_phys, (uint16_t)n, (uint16_t)n, n, PGX_L8}, tmp = mask;
    tmp.base += (uintptr_t)(n * n);
    uint32_t state[STATE_SIZE / 4];
    state_save(state);
    pgx_i.gradient = 0;
    pgx_i.flags = 0;
    pgx_i.overdraw = 0;
    pgx_bind_dst_tex(mask.base, mask.w, mask.h, mask.format, n);
    pgx_set_clip(0, 0, mask.w, mask.h);
    pgx_set_blend_fill(PGX_BL_SRC);
    pgx_fill_rect(0, 0, n, n, 0xff000000u);
    if (radius)
        pgx_fill_rounded_rect_aa((float)m, (float)m, (float)(n - 2 * m), (float)(n - 2 * m), (float)radius,
                                 0xffffffffu);
    else
        pgx_fill_rect(m, m, n - 2 * m, n - 2 * m, 0xffffffffu);
    int r = pgx_image_blur(&mask, &tmp, &mask, level);
    state_back(state);
    if (r)
        pgx_shadow_destroy(s);

    return r;
}

void pgx_shadow_draw(const pgx_shadow_t* s, int x, int y, int w, int h, uint32_t rgba) {
    if (!s || !s->size || w <= 0 || h <= 0)
        return;

    uint32_t state[STATE_SIZE / 4];
    state_save(state);
    int n = s->size, m = s->margin, b = s->border;
    pgx_i.gradient = 0;
    pgx_i.flags = 0;
    pgx_bind_src_tex(s->bo.base_phys, (uint32_t)n, (uint32_t)n, PGX_A8, n, PGX_FILTER_BL);
    pgx_set_tex_color(rgba);
    pgx_set_const_color(rgba);
    pgx_set_blend_complete(PGX_BL_SRC_OVER | PGX_BLOP_MODULATE_A | PGX_BLOP_SRC_PREMULT, PGX_TEX0, PGX_TEX1, PGX_NOTEX);
    pgx_blit_nine_patch(x - m, y - m, w + 2 * m, h + 2 * m, b, b, b, b);
    state_back(state);
}

void pgx_shadow_destroy(pgx_shadow_t* s) {
    if (!s)
        return;
    if (s->bo.base_virt)
        pgx_buffer_destroy(&s->bo);
    pgx_i_clear(s, sizeof *s);
}

/* ------------------------------------------------------------------ own programs */
/* HARDWARE.md 5.7: a last word of this kind never ends */
static bool hangs(uint32_t lo) {
    return (lo & 0x80000007u) == 3u;
}

int pgx_set_shader(const uint32_t (*code)[2], int words, uint32_t codeptr, const uint32_t constants[4], pgx_tex_t fg,
                   uint32_t mode) {
    int last = 0;
    if (!code || words < 1 || words > PGX_I_WORDS)
        return -1;

    while (last < words && !(code[last][1] & HI_END))
        last++;
    if (last == words || hangs(code[last][0]))
        return -1;

    for (int i = 0; i < words; i++) {
        pgx_i.prog[i].lo = code[i][0];
        pgx_i.prog[i].hi = code[i][1];
    }

    pgx_i.prog_n = words;
    pgx_i.prog_ptr = codeptr & ~31u;
    pgx_i.prog_const0 = 2;
    pgx_i.fg = fg;
    pgx_i.rop = (mode & 15u) | (mode >> 8 & 15u) << 8 | (mode & (PGX_BLOP_DST_CKEY | PGX_BLOP_DST_CKEY_NEG));
    if (constants)
        for (int i = 0; i < 4; i++)
            pgx_set_const_reg(i, constants[i]);
    pgx_i_nothing_left();
    pgx_i.left_blend = 0;
    pgx_i.lost |= PGX_LOST_BLEND;
    if (pgx_i.cl)
        pgx_i_restore(PGX_LOST_BLEND);

    return 0;
}

/* ------------------------------------------------------------------ looking into command lists, HARDWARE.md 3.1
   and 3.5 */
#define NESTING 8

/* program memory; start: 32 = unknown */
typedef struct loaded_s {
    uint32_t lo[32], hi[32], known, at, start;
} loaded;

static bool ends(const loaded* m) {
    for (uint32_t i = m->start; i < (uint32_t)PGX_I_WORDS; i++) {
        if (!(m->known >> i & 1u))
            return true; /* was there before the list */
        if (m->hi[i] & HI_END)
            return !hangs(m->lo[i]);
    }

    return m->start > 31;
}

static pgx_check_t look(const uint32_t* p, uint32_t n, int depth, pgx_cl_stats_t* s, int* position, loaded* m) {
    uint32_t next = 0;
    for (uint32_t i = 0; i + 1 < n; i += 2) {
        uint32_t c = p[i], v = p[i + 1], r = c & 0xffffu;
        if (position)
            *position = (int)i;
        s->words += 2;
        if (s->words > 0x4000000u)
            return PGX_CHECK_LENGTH; /* a list that calls itself */
        if (c & 0xc0000u)
            return PGX_CHECK_GOOD;
        if (c & PGX_CMD_NOP) {
            if (r == PGX_REG_CMDSIZE)
                return PGX_CHECK_REGISTER;

            continue;
        }

        if (r >= 0x1000u || r & 3u)
            return PGX_CHECK_REGISTER;
        if (c >> 24 == 0xffu)
            s->waits++;
        if (r == PGX_REG_CMDADDR) {
            next = v;
            continue;
        }

        if (r == PGX_REG_CMDSIZE) {
            if (!next || !v || v & 1u)
                return PGX_CHECK_LENGTH;
            if (next & 7u)
                return PGX_CHECK_ALIGNMENT;
            if (depth >= NESTING)
                return PGX_CHECK_NESTING;

            const uint32_t* q = (const uint32_t*)pgx_phys2virt(next);
            if (!q) /* not from a pool */
                q = (const uint32_t*)(uintptr_t)next;
            /* the list goes on there */
            if (!(c & PGX_CMD_CALL)) {
                p = q;
                n = v;
                i = (uint32_t)-2;
                next = 0;
                continue;
            }

            pgx_check_t e = look(q, v, depth + 1, s, position, m);
            if (e != PGX_CHECK_GOOD)
                return e;

            next = 0;
            continue;
        }

        if (r == 0x4d0u || r == 0x14cu || r == PGX_REG_CMDRINGSTOP || (r >= 0x800u && r != PGX_REG_HOLD))
            return PGX_CHECK_FORBIDDEN;
        if (r == PGX_REG_IMEM_ADDR && v >= (uint32_t)PGX_I_WORDS)
            return PGX_CHECK_UNSUPPORTED;
        if (r == PGX_REG_DRAW_CMD) {
            s->draws++;
            if ((v & 15u) > PGX_DRAW_QUAD && !PGX_I_VG)
                return PGX_CHECK_UNSUPPORTED;
            if (!ends(m))
                return PGX_CHECK_PROGRAM;
        }

        if (r == PGX_REG_CODEPTR)
            m->start = v & 31u;
        if (r == PGX_REG_IMEM_ADDR)
            m->at = v;
        if (r == PGX_REG_IMEM_LOW && m->at < 32)
            m->lo[m->at] = v;
        if (r == PGX_REG_IMEM_HIGH) {
            s->program_words++;
            if (m->at < 32) {
                m->hi[m->at] = v;
                m->known |= 1u << m->at++;
            }
        }

        if (r < 0x40u && (r & 15u) == 0)
            s->texture_binds++;
        if (r >= PGX_REG_MATRIX(0) && r <= PGX_REG_MATRIX(8))
            s->matrix_writes++;
    }

    return PGX_CHECK_GOOD;
}

pgx_check_t pgx_cl_check(pgx_cmdlist_t* cl, pgx_cl_stats_t* stats, int* position) {
    pgx_cl_stats_t s;
    loaded m;
    pgx_i_clear(&s, sizeof s);
    pgx_i_clear(&m, sizeof m);
    m.at = m.start = 32;
    pgx_check_t e = PGX_CHECK_LENGTH;
    if (cl && cl->bo.base_virt) {
        int from = cl->flags & PGX_CL_CIRCULAR ? cl->internal_submitted_id : 0;
        if (!(cl->flags & PGX_CL_CIRCULAR))
            pgx_i_close(cl);
        e = look((const uint32_t*)cl->bo.base_virt + from, (uint32_t)(cl->offset - from), 0, &s, position, &m);
    }

    if (stats)
        *stats = s;

    return e;
}
