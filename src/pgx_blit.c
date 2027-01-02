/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Images, interpolation of attributes, transitions. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize("O3", "no-tree-loop-distribute-patterns", "align-functions=16", "fp-contract=off")
#endif
/* Joined operations (fp-contract) round differently from the original library, and the last bits of a corner decide
   about pixels. */
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#endif

#include "pgx_internal.h"

/* The size of an image is always that of this slot, like in the original library, even if another one is drawn. */
static const pgx_i_tex* source(void) {
    return &pgx_i.tex[PGX_TEX1];
}

/* u = a x + b y + c, v = d x + e y + f */
static void affine(float a, float b, float c, float d, float e, float f) {
    const float m[9] = {a, b, c, d, e, f, 0, 0, 1};
    pgx_i_matrix(m);
}

void pgx_blit_subrect(int dst_x, int dst_y, int w, int h, int src_x, int src_y) {
    pgx_i_image((float)(src_x - dst_x), (float)(src_y - dst_y), dst_x, dst_y, w, h);
}

void pgx_blit_rect(int x, int y, int w, int h) {
    pgx_i_image((float)-x, (float)-y, x, y, w, h);
}

void pgx_blit(int x, int y) {
    const pgx_i_tex* t = source();
    pgx_i_image((float)-x, (float)-y, x, y, t->w, t->h);
}

void pgx_blit_rounded(int x, int y, int r) {
    pgx_i_translate((float)-x, (float)-y);
    pgx_raster_rounded_rect(x, y, source()->w, source()->h, r);
}

PGX_INLINE void fit(int dst_x, int dst_y, int dst_w, int dst_h, int src_x, int src_y, int src_w, int src_h) {
    const float a = (float)src_w / (float)dst_w, e = (float)src_h / (float)dst_h;
    const float c = (float)src_x - a * (float)dst_x, f = (float)src_y - e * (float)dst_y;
    if (dst_w <= 0 || dst_h <= 0)
        pgx_i_scaling(a, c, e, f); /* the matrix stays, like in the original library */
    else
        pgx_i_scaled_rect(a, c, e, f, dst_x, dst_y, pgx_i_end_of(dst_x, dst_w), pgx_i_end_of(dst_y, dst_h));
}

void pgx_blit_subrect_fit(int dst_x, int dst_y, int dst_w, int dst_h, int src_x, int src_y, int src_w, int src_h) {
    fit(dst_x, dst_y, dst_w, dst_h, src_x, src_y, src_w, src_h);
}

void pgx_blit_rect_fit(int x, int y, int w, int h) {
    const pgx_i_tex* t = source();
    fit(x, y, w, h, 0, 0, t->w, t->h);
}

void pgx_blit_rotate_partial(int sx, int sy, int sw, int sh, int x, int y, uint32_t rotation) {
    if (rotation > (PGX_ROT_270_CCW | PGX_MIR_HOR | PGX_MIR_VERT))
        rotation = PGX_ROT_000_CCW;

    bool turned = rotation & 1u;
    int w = turned ? sh : sw, h = turned ? sw : sh;
    /* position in the target rectangle (p, q), mirrored if requested; then the turn */
    float px = 1, pc = (float)-x, qy = 1, qc = (float)-y;
    if (rotation & PGX_MIR_HOR) {
        px = -1;
        pc = (float)(x + w);
    }

    if (rotation & PGX_MIR_VERT) {
        qy = -1;
        qc = (float)(y + h);
    }

    float ox = (float)sx, oy = (float)sy, fw = (float)sw, fh = (float)sh;
    switch (rotation & 3u) {
    case PGX_ROT_000_CCW:
        affine(px, 0, ox + pc, 0, qy, oy + qc);
        break;
    case PGX_ROT_090_CCW:
        affine(0, -qy, ox + fw - qc, px, 0, oy + pc);
        break;
    case PGX_ROT_180_CCW:
        affine(-px, 0, ox + fw - pc, 0, -qy, oy + fh - qc);
        break;
    default:
        affine(0, qy, ox + qc, -px, 0, oy + fh - pc);
        break;
    }

    pgx_raster_rect(x, y, w, h);
}

void pgx_blit_rotate(int x, int y, uint32_t rotation) {
    pgx_blit_rotate_partial(0, 0, source()->w, source()->h, x, y, rotation);
}

/* The point px, py of the image comes to cx, cy; the image is turned about it. */
void pgx_blit_rotate_pivot(float cx, float cy, float px, float py, float degrees_cw) {
    const float c = pgx_cos(degrees_cw), s = pgx_sin(degrees_cw), w = (float)source()->w, h = (float)source()->h;
    float v[8];
    for (int i = 0; i < 4; i++) {
        const float dx = (i == 1 || i == 2 ? w : 0) - px, dy = (i >= 2 ? h : 0) - py;
        v[2 * i] = cx + (c * dx - s * dy);
        v[2 * i + 1] = cy + (s * dx + c * dy);
    }

    /* From the corners like the original: the last bit of the matrix decides which pixel of the image is taken. */
    pgx_matrix3x3_t m;
    if (pgx_mat3x3_quad_to_rect(source()->w, source()->h, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], m) != 0)
        return;

    pgx_i_matrix((const float*)m);
    pgx_i_quad(v, pgx_i.aa);
}

/* A value that is linear on the screen, a x + b y + c, from its values at the corners of a triangle */
typedef struct plane_s {
    float x0, y0, ax, ay, bx, by;
} plane;

static bool plane_of(const float* v, plane* p) {
    const float x1 = v[2] - v[0], y1 = v[3] - v[1], x2 = v[4] - v[0], y2 = v[5] - v[1], det = x1 * y2 - x2 * y1;
    if (!(fabsf(det) > 1e-6f))
        return false;

    const float k = 1.0f / det;
    p->x0 = v[0];
    p->y0 = v[1];
    p->ax = y2 * k;
    p->ay = -y1 * k; /* by the differences to the first corner */
    p->bx = -x2 * k;
    p->by = x1 * k;

    return true;
}

PGX_INLINE void linear(const plane* p, float f0, float f1, float f2, float* m) {
    const float d1 = f1 - f0, d2 = f2 - f0, a = d1 * p->ax + d2 * p->ay, b = d1 * p->bx + d2 * p->by;
    m[0] = a;
    m[1] = b;
    m[2] = f0 - a * p->x0 - b * p->y0;
}

/* The matrix for a triangle, by the cofactors of its corners. Divided by the determinant each row would be a function
   of the position, but as all rows lack that alike, it cancels out. The order of the operations is that of the original
   library, as the last bits decide about the pixels. */
PGX_INLINE bool triangle_matrix(const float* v, const float* w, const float* t, float m[9]) {
    const float x0 = v[0], y0 = v[1], x1 = v[2], y1 = v[3], x2 = v[4], y2 = v[5];
    const uint32_t one = 0x3f800000u, w0 = pgx_i_bits(w[0]), w1 = pgx_i_bits(w[1]), w2 = pgx_i_bits(w[2]);
    float k0 = 1, k1 = 1, k2 = 1;
    if ((w0 ^ one) | (w1 ^ one) | (w2 ^ one)) {
        /* Almost no weight, up to 1e-5, leaves the matrix as it is, like in the original library; what is not a number
           counts as weight. */
        const uint32_t least = 0x3727c5acu << 1;
        if (w0 << 1 <= least || w1 << 1 <= least || w2 << 1 <= least)
            return false;

        k0 /= w[0];
        k1 /= w[1];
        k2 /= w[2];
    }

    const float u0 = t[0] * k0, u1 = t[2] * k1, u2 = t[4] * k2;
    const float v0 = t[1] * k0, v1 = t[3] * k1, v2 = t[5] * k2;

    const float a0 = y1 - y2, a1 = x2 - x1, a2 = x1 * y2 - x2 * y1;
    m[0] = u0 * a0;
    m[3] = v0 * a0;
    m[6] = k0 * a0;
    m[1] = u0 * a1;
    m[4] = v0 * a1;
    m[7] = k0 * a1;
    m[2] = u0 * a2;
    m[5] = v0 * a2;
    m[8] = k0 * a2;

    const float b0 = y2 - y0, b1 = x0 - x2, b2 = x2 * y0 - x0 * y2;
    m[0] += u1 * b0;
    m[3] += v1 * b0;
    m[6] += k1 * b0;
    m[1] += u1 * b1;
    m[4] += v1 * b1;
    m[7] += k1 * b1;
    m[2] += u1 * b2;
    m[5] += v1 * b2;
    m[8] += k1 * b2;

    const float c0 = y0 - y1, c1 = x1 - x0, c2 = x0 * y1 - x1 * y0;
    m[0] += u2 * c0;
    m[3] += v2 * c0;
    m[6] += k2 * c0;
    m[1] += u2 * c1;
    m[4] += v2 * c1;
    m[7] += k2 * c1;
    m[2] += u2 * c2;
    m[5] += v2 * c2;
    m[8] += k2 * c2;

    return true;
}

PGX_INLINE void map_triangle(const float* v, const float* w, const float* t) {
    float m[9];
    if (triangle_matrix(v, w, t, m))
        pgx_i_matrix(m);
}

void pgx_blit_tri_uv(float dx0, float dy0, float dw0, float dx1, float dy1, float dw1, float dx2, float dy2, float dw2,
                     float sx0, float sy0, float sx1, float sy1, float sx2, float sy2) {
    const float v[6] = {dx0, dy0, dx1, dy1, dx2, dy2}, t[6] = {sx0, sy0, sx1, sy1, sx2, sy2}, w[3] = {dw0, dw1, dw2};

    map_triangle(v, w, t);
    pgx_raster_triangle_f(dx0, dy0, dx1, dy1, dx2, dy2);
}

void pgx_blit_tri_fit(float dx0, float dy0, int v0, float dx1, float dy1, int v1, float dx2, float dy2, int v2) {
    if ((unsigned)v0 > 3 || (unsigned)v1 > 3 || (unsigned)v2 > 3)
        return;

    /* the corners of the texture, clockwise from the upper left one */
    const float w = (float)source()->w, h = (float)source()->h;
    const float u[4] = {0, w, w, 0}, v[4] = {0, 0, h, h};

    pgx_blit_tri_uv(dx0, dy0, 1, dx1, dy1, 1, dx2, dy2, 1, u[v0], v[v0], u[v1], v[v1], u[v2], v[v2]);
}

void pgx_blit_quad_m(float dx0, float dy0, float dx1, float dy1, float dx2, float dy2, float dx3, float dy3,
                     pgx_matrix3x3_t m) {
    pgx_i_matrix(&m[0][0]);
    pgx_raster_quad_f(dx0, dy0, dx1, dy1, dx2, dy2, dx3, dy3);
}

void pgx_blit_subrect_quad_fit(float dx0, float dy0, float dx1, float dy1, float dx2, float dy2, float dx3, float dy3,
                               int sx, int sy, int sw, int sh) {
    pgx_matrix3x3_t m;
    if (pgx_mat3x3_quad_to_rect(sw, sh, dx0, dy0, dx1, dy1, dx2, dy2, dx3, dy3, m) != 0)
        return;

    for (int i = 0; i < 3; i++) {
        m[0][i] += (float)sx * m[2][i];
        m[1][i] += (float)sy * m[2][i];
    }

    pgx_blit_quad_m(dx0, dy0, dx1, dy1, dx2, dy2, dx3, dy3, m);
}

void pgx_blit_quad_fit(float dx0, float dy0, float dx1, float dy1, float dx2, float dy2, float dx3, float dy3) {
    pgx_blit_subrect_quad_fit(dx0, dy0, dx1, dy1, dx2, dy2, dx3, dy3, 0, 0, source()->w, source()->h);
}

/* ------------------------------------------------------------------ interpolation */
void pgx_interpolate_rect_colors(int x0, int y0, int w, int h, pgx_color_var_t* c0, pgx_color_var_t* c1,
                                 pgx_color_var_t* c2) {
    (void)x0;
    (void)y0;
    if (w <= 0 || h <= 0)
        return;

    const float fw = (float)w, fh = (float)h;
    pgx_set_gradient(c0->r, c0->g, c0->b, c0->a, (c1->r - c0->r) / fw, (c2->r - c1->r) / fh, (c1->g - c0->g) / fw,
                     (c2->g - c1->g) / fh, (c1->b - c0->b) / fw, (c2->b - c1->b) / fh, (c1->a - c0->a) / fw,
                     (c2->a - c1->a) / fh);
}

void pgx_interpolate_tri_colors(float x0, float y0, float x1, float y1, float x2, float y2, pgx_color_var_t* c0,
                                pgx_color_var_t* c1, pgx_color_var_t* c2) {
    /* The determinants are divided last, like in the original: whole coordinates and colours give an exact start. */
    const float xa = y1 - y2, xb = y2 - y0, xc = y0 - y1, ya = x2 - x1, yb = x0 - x2, yc = x1 - x0;
    const float a = x1 * y2 - x2 * y1, b = x2 * y0 - x0 * y2, c = x0 * y1 - x1 * y0,
                det = c + x1 * y2 - x2 * y1 + x2 * y0 - x0 * y2;
    if (fabsf(det) <= 1e-5f) {
        pgx_set_gradient(c0->r, c0->g, c0->b, c0->a, 0, 0, 0, 0, 0, 0, 0, 0);
        return;
    }

    /* the core starts at the uppermost corner; pixels decide which one that is */
    int left = (int)(x0 + 0.5f), top = (int)(y0 + 0.5f);
    const int px[2] = {(int)(x1 + 0.5f), (int)(x2 + 0.5f)}, py[2] = {(int)(y1 + 0.5f), (int)(y2 + 0.5f)};
    for (int i = 0; i < 2; i++)
        if (py[i] < top || (py[i] == top && px[i] < left)) {
            left = px[i];
            top = py[i];
        }

    const float x = (float)pgx_i_max(left, 0), y = (float)pgx_i_max(top, 0);

    const float* const v[3] = {&c0->r, &c1->r, &c2->r};
    float start[4], dx[4], dy[4];
    for (int i = 0; i < 4; i++) {
        const float p = v[0][i], q = v[1][i], r = v[2][i];
        const float u = xa * p + xb * q + xc * r, w = ya * p + yb * q + yc * r, k = a * p + b * q + c * r;
        dx[i] = u / det;
        dy[i] = w / det;
        start[i] = (u * x + w * y + k) / det + 0.5f;
    }

    pgx_set_gradient(start[0], start[1], start[2], start[3], dx[0], dy[0], dx[1], dy[1], dx[2], dy[2], dx[3], dy[3]);
}

void pgx_interpolate_tri_depth(float x0, float y0, float z0, float x1, float y1, float z1, float x2, float y2,
                               float z2) {
    const float v[6] = {x0, y0, x1, y1, x2, y2};
    float m[3];
    plane p;
    if (!plane_of(v, &p))
        return;

    linear(&p, z0, z1, z2, m);
    pgx_set_depth(m[0] * x0 + m[1] * y0 + m[2], m[0], m[1]);
}

void pgx_interpolate_tx_ty(float x0, float y0, float w0, float tx0, float ty0, float x1, float y1, float w1, float tx1,
                           float ty1, float x2, float y2, float w2, float tx2, float ty2, int tex_width,
                           int tex_height) {
    (void)tex_width;
    (void)tex_height;
    const float v[6] = {x0, y0, x1, y1, x2, y2}, t[6] = {tx0, ty0, tx1, ty1, tx2, ty2}, w[3] = {w0, w1, w2};
    map_triangle(v, w, t);
}

void pgx_interpolate_texture(float x0, float y0, float w0, float tx0, float ty0, float x1, float y1, float w1,
                             float tx1, float ty1, float x2, float y2, float w2, float tx2, float ty2, int tex_width,
                             int tex_height) {
    const float tw = (float)tex_width, th = (float)tex_height;
    pgx_interpolate_tx_ty(x0, y0, w0, tx0 * tw, ty0 * th, x1, y1, w1, tx1 * tw, ty1 * th, x2, y2, w2, tx2 * tw,
                          ty2 * th, tex_width, tex_height);
}

/* ------------------------------------------------------------------ transitions */
static void show(pgx_tex_t t, uint32_t mode) {
    pgx_set_blend(mode, PGX_TEX0, t, PGX_NOTEX);
}

/* The background is transparent black, as in the original library. */
static void clear_area(int width, int height) {
    pgx_set_blend_fill(PGX_BL_SRC);
    pgx_fill_rect(0, 0, width, height, 0);
}

void pgx_transition_linear_hor(pgx_tex_t left, pgx_tex_t right, uint32_t mode, float step, int width) {
    const int x = (int)(step * (float)width);

    show(left, mode);
    pgx_blit(x - width, 0);
    show(right, mode);
    pgx_blit(x, 0);
}

void pgx_transition_linear_ver(pgx_tex_t up, pgx_tex_t down, uint32_t mode, float step, int height) {
    const int y = (int)(step * (float)height);

    show(up, mode);
    pgx_blit(0, y - height);
    show(down, mode);
    pgx_blit(0, y);
}

/* Two faces of a cube, or of a room seen from the inside. The corners A, B, C are turned by step * 90 degrees; the
   first image is on A-B, the second one on B-C. A face seen from the front has its natural size. The turning cube
   reaches beyond the area; set a clip rectangle if that matters. This is what the matrices of the original library
   amount to, with the same rounding. */
static void cube(pgx_tex_t first, pgx_tex_t second, uint32_t mode, float step, int width, int height, bool vertical,
                 bool inner) {
    if (inner && (step == 0.0f || step == 1.0f)) { /* one image, filling the area */
        show(step == 0.0f ? second : first, mode);
        pgx_blit_quad_fit(0, 0, (float)width, 0, (float)width, (float)height, 0, (float)height);
        return;
    }

    clear_area(width, height);

    const float edge = inner ? 0.25f : 0.5f;        /* half of it */
    const float distance = inner ? 0.75f : 1.5f;    /* from the camera to the middle */
    const float focus = inner ? 3.99962211f : 2.0f; /* 1 / tan(angle / 2): 28.07 and 53.13 degrees */
    const float turned = 90.0f * (1.0f - step), angle = vertical == inner ? turned : -turned;
    const float c = pgx_cos(angle), s = vertical ? -pgx_sin(angle) : pgx_sin(angle);
    const float focus_c = focus * c, focus_s = focus * s, focus_edge = focus * edge;

    const float half = 0.5f * (float)(vertical ? height : width), middle = 0.5f * (float)(vertical ? width : height);
    const float position[3] = {-edge, edge, edge};
    const float depth[3] = {inner ? edge : -edge, inner ? edge : -edge, inner ? -edge : edge};
    float at[3], low[3], high[3]; /* along the turning direction, and the ends of the edges across it */

    for (int i = 0; i < 3; i++) {
        const float w = -s * position[i] + c * depth[i] + distance;
        at[i] = (focus_c * position[i] + focus_s * depth[i]) / w * half + half;
        low[i] = -focus_edge / w * middle + middle;
        high[i] = focus_edge / w * middle + middle;
    }

    for (int i = 0; i < 2; i++) {
        const int f = inner ? i : 1 - i;
        const float a = at[f], b = at[f + 1];

        if (!inner && b <= a)
            continue; /* seen from behind */

        show(f ? second : first, mode);
        if (vertical)
            pgx_blit_quad_fit(low[f], a, high[f], a, high[f + 1], b, low[f + 1], b);
        else
            pgx_blit_quad_fit(a, low[f], b, low[f + 1], b, high[f + 1], a, high[f]);
    }
}

void pgx_transition_cube_hor(pgx_tex_t l, pgx_tex_t r, uint32_t mode, float step, int w, int h) {
    cube(l, r, mode, step, w, h, false, false);
}

void pgx_transition_cube_ver(pgx_tex_t u, pgx_tex_t d, uint32_t mode, float step, int w, int h) {
    cube(u, d, mode, step, w, h, true, false);
}

void pgx_transition_innercube_hor(pgx_tex_t l, pgx_tex_t r, uint32_t mode, float step, int w, int h) {
    cube(l, r, mode, step, w, h, false, true);
}

void pgx_transition_innercube_ver(pgx_tex_t u, pgx_tex_t d, uint32_t mode, float step, int w, int h) {
    cube(u, d, mode, step, w, h, true, true);
}

/* The constant colour carries the opacity and keeps it afterwards. */
static uint32_t opacity(float step) {
    return step <= 0 ? 0 : step >= 1 ? 255u : (uint32_t)(255.0f * step);
}

/* Image t, scaled by k around the centre of the area and mixed with what is there. The part that stays free is not
   exactly 1 - k. */
static void faded_within(pgx_tex_t t, float k, float free, uint32_t alpha, int width, int height) {
    const float w = (float)width, h = (float)height;

    pgx_set_const_color(alpha << 24);
    show(t, PGX_BL_SIMPLE | PGX_BLOP_MODULATE_A);
    pgx_blit_rect_fit((int)(w * free * 0.5f), (int)(h * free * 0.5f), (int)(w * k), (int)(h * k));
}

/* The first image slides in and appears, the second one shrinks to one half and disappears. */
static void stack(pgx_tex_t first, pgx_tex_t second, float step, int width, int height, bool vertical) {
    const float left = 1.0f - step; /* and not step itself, as the last bit decides about the pixels */
    clear_area(width, height);
    pgx_set_const_color((255u - opacity(step)) << 24);
    show(second, PGX_BL_SIMPLE | PGX_BLOP_MODULATE_A);
    if (left > 0) {
        const float w = (float)width, h = (float)height;
        const float smaller_w = (w * left + w) * 0.5f, smaller_h = (h * left + h) * 0.5f;
        pgx_blit_rect_fit((int)((w - smaller_w) * 0.5f), (int)((h - smaller_h) * 0.5f), (int)smaller_w, (int)smaller_h);
    }

    if (!(left < 1))
        return; /* the first image is not visible yet */

    pgx_set_const_color(opacity(step) << 24);
    show(first, PGX_BL_SIMPLE | PGX_BLOP_MODULATE_A);
    if (vertical)
        pgx_blit(0, (int)((1.0f - left) * (float)height) - height);
    else
        pgx_blit((int)((1.0f - left) * (float)width) - width, 0);
}

void pgx_transition_stack_hor(pgx_tex_t l, pgx_tex_t r, float step, int w, int h) {
    stack(l, r, step, w, h, false);
}

void pgx_transition_stack_ver(pgx_tex_t u, pgx_tex_t d, float step, int w, int h) {
    stack(u, d, step, w, h, true);
}

/* Both images are mixed in the program, which writes every pixel; the blend mode has no influence. */
void pgx_transition_fade(pgx_tex_t initial, pgx_tex_t final, uint32_t mode, float step, int w, int h) {
    if (initial == PGX_TEX0 || final == PGX_TEX0) { /* otherwise nothing of the target remains anyway */
        pgx_set_blend_fill(mode);
        pgx_fill_rect(0, 0, w, h, 0);
    }

    pgx_set_raster_color(0); /* the original leaves it like this */
    pgx_set_const_color(opacity(step) << 24);
    pgx_set_blend(PGX_BL_SIMPLE | PGX_BLOP_MODULATE_A, PGX_TEX0, initial, final);
    pgx_blit_rect_fit(0, 0, w, h);
}

/* The first image grows from the middle and appears, the second one shrinks to nothing and disappears. */
void pgx_transition_fade_zoom(pgx_tex_t initial, pgx_tex_t final, uint32_t mode, float step, int w, int h) {
    (void)mode;
    const float second = 1.0f - step, first = 1.0f - second;
    clear_area(w, h);
    faded_within(initial, first, second, opacity(step), w, h);
    faded_within(final, second, first, 255u - opacity(step), w, h);
}

void pgx_transition(pgx_transition_t effect, pgx_tex_t initial, pgx_tex_t final, uint32_t mode, float step, int w,
                    int h) {
    switch (effect) {
    case PGX_TRANS_CUBE_H:
        pgx_transition_cube_hor(initial, final, mode, step, w, h);
        break;
    case PGX_TRANS_INNERCUBE_H:
        pgx_transition_innercube_hor(initial, final, mode, step, w, h);
        break;
    case PGX_TRANS_STACK_H:
        pgx_transition_stack_hor(initial, final, step, w, h);
        break;
    case PGX_TRANS_LINEAR_V:
        pgx_transition_linear_ver(initial, final, mode, step, h);
        break;
    case PGX_TRANS_CUBE_V:
        pgx_transition_cube_ver(initial, final, mode, step, w, h);
        break;
    case PGX_TRANS_INNERCUBE_V:
        pgx_transition_innercube_ver(initial, final, mode, step, w, h);
        break;
    case PGX_TRANS_STACK_V:
        pgx_transition_stack_ver(initial, final, step, w, h);
        break;
    case PGX_TRANS_FADE:
        pgx_transition_fade(initial, final, mode, step, w, h);
        break;
    case PGX_TRANS_FADE_ZOOM:
        pgx_transition_fade_zoom(initial, final, mode, step, w, h);
        break;
    case PGX_TRANS_MAX:
    case PGX_TRANS_NONE:
        break;
    case PGX_TRANS_LINEAR_H:
    default: /* other numbers too, like in the original library */
        pgx_transition_linear_hor(initial, final, mode, step, w);
        break;
    }
}
