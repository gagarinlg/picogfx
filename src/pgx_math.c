/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Trigonometry, matrices, easing. Single precision only; nothing here touches the GPU. */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize ("O3", "no-tree-loop-distribute-patterns", "align-functions=16")
#endif

#include "pgx_internal.h"

/* sine of q quarter turns; polynomial for -1/2..1/2 after reduction */
static float quarter(float q, int shift)
{
    if (!(q > -4e8f && q < 4e8f)) return shift ? 1.0f : 0.0f;   /* no whole angle left, or no number */
    int n = pgx_i_round(q);
    float x = (q - (float)n) * PGX_PI_2, y = x * x;
    n += shift;
    float r = n & 1 ? 1.0f + y * (-0.5f + y * (0.041666638f + y * (-0.0013888378f + y * 2.4760495e-5f)))
                    : x * (1.0f + y * (-0.16666667f + y * (0.0083333310f + y * (-0.00019840874f + y * 2.7525562e-6f))));
    return n & 2 ? -r : r;
}
float pgx_sin(float d)   { return quarter(d * (1.0f / 90.0f), 0); }
float pgx_cos(float d)   { return quarter(d * (1.0f / 90.0f), 1); }
float pgx_sin_r(float r) { return quarter(r * PGX_2_PI, 0); }
float pgx_cos_r(float r) { return quarter(r * PGX_2_PI, 1); }
float pgx_tan(float d)   { return pgx_sin(d) / pgx_cos(d); }
float pgx_tan_r(float r) { return pgx_sin_r(r) / pgx_cos_r(r); }
float pgx_sqrt(float x)  { return x > 0 ? pgx_i_sqrt(x) : 0; }
float pgx_pow(float x, float y) { return powf(x, y); }
float pgx_atan2_r(float y, float x) { return atan2f(y, x); }
float pgx_atan2(float y, float x)   { return pgx_rad_to_deg(atan2f(y, x)); }
float pgx_atan(float x)  { return pgx_rad_to_deg(atanf(x)); }

int pgx_f2fx(float f)
{
    f *= 65536.0f;
    if (f >= 2147483520.0f) return 0x7fffffff;
    if (f <= -2147483648.0f) return -0x7fffffff - 1;
    return f != f ? 0 : pgx_i_floor(f + 0.5f);
}

/* ------------------------------------------------------------------ 3 x 3 */
void pgx_mat3x3_load_identity(pgx_matrix3x3_t m) 
{
    m[0][0] = 1; m[0][1] = 0; m[0][2] = 0;
    m[1][0] = 0; m[1][1] = 1; m[1][2] = 0;
    m[2][0] = 0; m[2][1] = 0; m[2][2] = 1;
}

void pgx_mat3x3_copy(pgx_matrix3x3_t m, pgx_matrix3x3_t s) { pgx_i_copy9(&m[0][0], &s[0][0]); }

/* m = {{a, b, c}, {d, e, f}, {0, 0, 1}} * m */
static void before(pgx_matrix3x3_t m, float a, float b, float c, float d, float e, float f)
{
    for (int i = 0; i < 3; i++) {
        float x = m[0][i], y = m[1][i], w = m[2][i];
        m[0][i] = a * x + b * y + c * w;
        m[1][i] = d * x + e * y + f * w;
    }
}
void pgx_mat3x3_translate(pgx_matrix3x3_t m, float tx, float ty) { before(m, 1, 0, tx, 0, 1, ty); }
void pgx_mat3x3_scale(pgx_matrix3x3_t m, float sx, float sy)     { before(m, sx, 0, 0, 0, sy, 0); }
void pgx_mat3x3_shear(pgx_matrix3x3_t m, float shx, float shy)   { before(m, 1, shx, 0, shy, 1, 0); }
void pgx_mat3x3_mirror(pgx_matrix3x3_t m, int mx, int my)        { before(m, my ? -1.0f : 1.0f, 0, 0, 0, mx ? -1.0f : 1.0f, 0); }   /* mx: about the x axis */
void pgx_mat3x3_rotate2(pgx_matrix3x3_t m, float c, float s)     { before(m, c, -s, 0, s, c, 0); }
void pgx_mat3x3_rotate(pgx_matrix3x3_t m, float a)               { pgx_mat3x3_rotate2(m, pgx_cos(a), pgx_sin(a)); }

/* Unlike the functions above these two set the upper rows: a matrix from the screen to an image, i.e. the inverse turn. */
void pgx_mat3x3_scale_rotate_pivot(pgx_matrix3x3_t m, float sx, float sy, float angle, float x, float y)
{
    float c = pgx_cos(angle), s = pgx_sin(angle);
    m[0][0] = c * sx;  m[0][1] = s * sy; m[0][2] = x - c * x - s * y;
    m[1][0] = -s * sx; m[1][1] = c * sy; m[1][2] = y + s * x - c * y;
}
void pgx_mat3x3_rotate_pivot(pgx_matrix3x3_t m, float angle, float x, float y) { pgx_mat3x3_scale_rotate_pivot(m, 1, 1, angle, x, y); }

void pgx_mat3x3_mul(pgx_matrix3x3_t m, pgx_matrix3x3_t n)
{
    pgx_matrix3x3_t r;
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r[i][j] = m[i][0] * n[0][j] + m[i][1] * n[1][j] + m[i][2] * n[2][j];
    pgx_i_copy9(&m[0][0], &r[0][0]);
}

void pgx_mat3x3_mul_vec_affine(pgx_matrix3x3_t m, float *x, float *y)
{
    float a = *x, b = *y;
    *x = m[0][0] * a + m[0][1] * b + m[0][2];
    *y = m[1][0] * a + m[1][1] * b + m[1][2];
}
void pgx_mat3x3_mul_vec(pgx_matrix3x3_t m, float *x, float *y)
{
    float w = m[2][0] * *x + m[2][1] * *y + m[2][2];
    pgx_mat3x3_mul_vec_affine(m, x, y);
    if (w != 0) { *x /= w; *y /= w; }
}

void pgx_mat3x3_adj(pgx_matrix3x3_t m)
{
    const float a = m[0][0], b = m[0][1], c = m[0][2], d = m[1][0], e = m[1][1], f = m[1][2], g = m[2][0], h = m[2][1], i = m[2][2];
    m[0][0] = e * i - f * h; m[0][1] = c * h - b * i; m[0][2] = b * f - c * e;
    m[1][0] = f * g - d * i; m[1][1] = a * i - c * g; m[1][2] = c * d - a * f;
    m[2][0] = d * h - e * g; m[2][1] = b * g - a * h; m[2][2] = a * e - b * d;
}
void pgx_mat3x3_div_scalar(pgx_matrix3x3_t m, float s) { float k = 1.0f / s; for (int i = 0; i < 3; i++) { m[i][0] *= k; m[i][1] *= k; m[i][2] *= k; } }

int pgx_mat3x3_invert(pgx_matrix3x3_t m)
{
    pgx_matrix3x3_t a;
    pgx_mat3x3_copy(a, m);
    pgx_mat3x3_adj(a);
    float t0 = m[0][0] * a[0][0], t1 = m[0][1] * a[1][0], t2 = m[0][2] * a[2][0], det = t0 + t1 + t2;
    if (!(fabsf(det) > 1e-6f * (fabsf(t0) + fabsf(t1) + fabsf(t2)))) return -1;
    pgx_mat3x3_div_scalar(a, det);
    pgx_mat3x3_copy(m, a);
    return 0;
}

/* The unit square becomes the quad: corner (0,0) -> 0, (1,0) -> 1, (1,1) -> 2, (0,1) -> 3. The last element of m is 1. */
int pgx_mat3x3_square_to_quad(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, pgx_matrix3x3_t m)
{
    float sx = x0 - x1 + x2 - x3, sy = y0 - y1 + y2 - y3, g = 0, h = 0;
    if (sx != 0 || sy != 0) {
        float ax = x1 - x2, bx = x3 - x2, ay = y1 - y2, by = y3 - y2, det = ax * by - bx * ay;
        if (!(fabsf(det) > 1e-9f)) return -1;
        g = (sx * by - bx * sy) / det;
        h = (ax * sy - sx * ay) / det;
    }
    m[0][0] = x1 - x0 + g * x1; m[0][1] = x3 - x0 + h * x3; m[0][2] = x0;
    m[1][0] = y1 - y0 + g * y1; m[1][1] = y3 - y0 + h * y3; m[1][2] = y0;
    m[2][0] = g; m[2][1] = h; m[2][2] = 1;
    return 0;
}

int pgx_mat3x3_quad_to_rect(int width, int height, float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, pgx_matrix3x3_t m)
{
    if (width <= 0 || height <= 0) return -1;
    const float sx = x0 - x1 + x2 - x3, sy = y0 - y1 + y2 - y3;
    float g = 0, h = 0;                                         /* pgx_mat3x3_square_to_quad() */
    if (sx != 0 || sy != 0) {
        const float ax = x1 - x2, bx = x3 - x2, ay = y1 - y2, by = y3 - y2, det = ax * by - bx * ay;
        if (!(fabsf(det) > 1e-9f)) return -1;
        const float k = 1 / det;
        g = (sx * by - bx * sy) * k;
        h = (ax * sy - sx * ay) * k;
    }
    const float a = x1 - x0 + g * x1, b = x3 - x0 + h * x3, d = y1 - y0 + g * y1, e = y3 - y0 + h * y3;
    /* its adjugate, which is the inverse except for the scale */
    const float p0 = e - y0 * h, p1 = x0 * h - b, p2 = b * y0 - x0 * e, q0 = y0 * g - d, q1 = a - x0 * g, q2 = x0 * d - a * y0, r0 = d * h - e * g, r1 = b * g - a * h, r2 = a * e - b * d;
    const float t0 = a * p0, t1 = b * q0, t2 = x0 * r0;
    if (!(fabsf(t0 + t1 + t2) > 1e-6f * (fabsf(t0) + fabsf(t1) + fabsf(t2)))) return -1;
    /* The scale is free: w = 1 in the middle of the quad keeps the numbers small; an affine result gets the row 0, 0, 1. */
    const float w = r0 * 0.25f * (x0 + x1 + x2 + x3) + r1 * 0.25f * (y0 + y1 + y2 + y3) + r2;
    if (!(fabsf(w) > 1e-12f)) return -1;
    const float k = 1 / w, ku = k * (float)width, kv = k * (float)height;
    m[0][0] = p0 * ku; m[0][1] = p1 * ku; m[0][2] = p2 * ku;
    m[1][0] = q0 * kv; m[1][1] = q1 * kv; m[1][2] = q2 * kv;
    if (sx == 0 && sy == 0) { m[2][0] = m[2][1] = 0; m[2][2] = 1; }
    else { m[2][0] = r0 * k; m[2][1] = r1 * k; m[2][2] = r2 * k; }
    return 0;
}

/* ------------------------------------------------------------------ 4 x 4 */
void pgx_mat4x4_load_identity(pgx_matrix4x4_t m) 
{
    pgx_i_clear(m, sizeof(pgx_matrix4x4_t));
    m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1;
}

void pgx_mat4x4_copy(pgx_matrix4x4_t d, pgx_matrix4x4_t s) { pgx_i_copy(d, s, sizeof(pgx_matrix4x4_t)); }
void pgx_mat4x4_mul(pgx_matrix4x4_t m, pgx_matrix4x4_t l, pgx_matrix4x4_t r)
{
    pgx_matrix4x4_t t;
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) t[i][j] = l[i][0] * r[0][j] + l[i][1] * r[1][j] + l[i][2] * r[2][j] + l[i][3] * r[3][j];
    pgx_i_copy(m, t, sizeof t);
}
void pgx_mat4x4_mul_vec(pgx_matrix4x4_t m, float *x, float *y, float *z, float *w)
{
    const float v[4] = { *x, *y, *z, *w };
    float r[4];
    for (int i = 0; i < 4; i++) r[i] = m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2] + m[i][3] * v[3];
    *x = r[0]; *y = r[1]; *z = r[2]; *w = r[3];
}
void pgx_mat4x4_translate(pgx_matrix4x4_t m, float tx, float ty, float tz)
{
    for (int i = 0; i < 4; i++) { m[0][i] += tx * m[3][i]; m[1][i] += ty * m[3][i]; m[2][i] += tz * m[3][i]; }
}
void pgx_mat4x4_scale(pgx_matrix4x4_t m, float sx, float sy, float sz) { for (int i = 0; i < 4; i++) { m[0][i] *= sx; m[1][i] *= sy; m[2][i] *= sz; } }
static void turn(pgx_matrix4x4_t m, int a, int b, float angle)
{
    float c = pgx_cos(angle), s = pgx_sin(angle);
    for (int i = 0; i < 4; i++) { float x = m[a][i], y = m[b][i]; m[a][i] = c * x - s * y; m[b][i] = s * x + c * y; }
}
void pgx_mat4x4_rotate_X(pgx_matrix4x4_t m, float a) { turn(m, 1, 2, a); }
void pgx_mat4x4_rotate_Y(pgx_matrix4x4_t m, float a) { turn(m, 2, 0, a); }
void pgx_mat4x4_rotate_Z(pgx_matrix4x4_t m, float a) { turn(m, 0, 1, a); }

static void perspective(pgx_matrix4x4_t m, float fovy, float aspect, float dir)
{
    float t = 1.0f / pgx_tan(0.5f * fovy);
    pgx_i_clear(m, sizeof(pgx_matrix4x4_t));
    m[0][0] = t / aspect; m[1][1] = t; m[3][2] = dir;
}
/* z points into the picture, depth -1..1 */
void pgx_mat4x4_load_perspective(pgx_matrix4x4_t m, float fovy, float aspect, float n, float f)
{
    perspective(m, fovy, aspect, 1);
    m[2][2] = (f + n) / (f - n);
    m[2][3] = -2.0f * f * n / (f - n);
}
/* z points out of the picture, depth 0..1 */
void pgx_mat4x4_load_perspective_rh(pgx_matrix4x4_t m, float fovy, float aspect, float n, float f)
{
    perspective(m, fovy, aspect, -1);
    m[2][2] = f / (n - f);
    m[2][3] = n * f / (n - f);
}
void pgx_mat4x4_load_ortho(pgx_matrix4x4_t m, float l, float r, float b, float t, float n, float f)
{
    pgx_i_clear(m, sizeof(pgx_matrix4x4_t));
    m[0][0] = 2.0f / (r - l); m[0][3] = -(r + l) / (r - l);
    m[1][1] = 2.0f / (t - b); m[1][3] = -(t + b) / (t - b);
    m[2][2] = -2.0f / (f - n); m[2][3] = -(f + n) / (f - n);
    m[3][3] = 1;
}
void pgx_mat4x4_load_ortho_2d(pgx_matrix4x4_t m, float l, float r, float b, float t) { pgx_mat4x4_load_ortho(m, l, r, b, t, -1, 1); }

void pgx_mat4x4_look_at_rh(pgx_matrix4x4_t m, float ex, float ey, float ez, float cx, float cy, float cz, float ux, float uy, float uz)
{
    float f[3] = { cx - ex, cy - ey, cz - ez }, l = pgx_i_sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    pgx_mat4x4_load_identity(m);
    if (!(l > 0)) return;
    for (int i = 0; i < 3; i++) f[i] /= l;
    float s[3] = { f[1] * uz - f[2] * uy, f[2] * ux - f[0] * uz, f[0] * uy - f[1] * ux };
    l = pgx_i_sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
    if (!(l > 0)) return;
    for (int i = 0; i < 3; i++) s[i] /= l;
    const float u[3] = { s[1] * f[2] - s[2] * f[1], s[2] * f[0] - s[0] * f[2], s[0] * f[1] - s[1] * f[0] };
    for (int i = 0; i < 3; i++) { m[0][i] = s[i]; m[1][i] = u[i]; m[2][i] = -f[i]; }
    m[0][3] = -(s[0] * ex + s[1] * ey + s[2] * ez);
    m[1][3] = -(u[0] * ex + u[1] * ey + u[2] * ez);
    m[2][3] = f[0] * ex + f[1] * ey + f[2] * ez;
}

/* In: object coordinates x, y, z. Out: pixels, depth between near and far, w. Returns 1 if the point is outside of the visible volume.
   As in the original, y keeps its direction: a projection for y upwards needs a scale of -1. */
int pgx_mat4x4_obj_to_win_coords(pgx_matrix4x4_t mvp, float x_orig, float y_orig, int width, int height, float n, float f, float *x, float *y, float *z, float *w)
{
    *w = 1.0f;
    pgx_mat4x4_mul_vec(mvp, x, y, z, w);
    int outside = !(*w > 0) || fabsf(*x) > *w || fabsf(*y) > *w || fabsf(*z) > *w;
    if (*w == 0) return 1;
    float k = 1.0f / *w;
    *x = x_orig + 0.5f * (float)width * (1.0f + *x * k);
    *y = y_orig + 0.5f * (float)height * (1.0f + *y * k);
    *z = 0.5f * (f - n) * *z * k + 0.5f * (f + n);
    return outside;
}

/* ------------------------------------------------------------------ easing. "in" functions; the others follow by symmetry */
static float power(float p, int n) { float r = p; while (--n) r *= p; return r; }
static float back(float p) { return p * p * p - p * pgx_sin(180.0f * p); }
static float elastic(float p) { return p <= 0 ? 0 : p >= 1 ? 1 : pgx_sin(1170.0f * p) * powf(2.0f, 10.0f * (p - 1.0f)); }
static float expo(float p) { return p <= 0 ? 0 : p >= 1 ? 1 : powf(2.0f, 10.0f * (p - 1.0f)); }
static float circ(float p) { return 1.0f - pgx_i_sqrt(pgx_i_maxf(0, 1.0f - p * p)); }
static float sine(float p) { return 1.0f - pgx_cos(90.0f * p); }
static float bounce(float p)
{
    static const float start[4] = { 0, 1.5f / 2.75f, 2.25f / 2.75f, 2.625f / 2.75f }, height[4] = { 0, 0.75f, 0.9375f, 0.984375f };
    p = 1.0f - p;
    int i = p < 1 / 2.75f ? 0 : p < 2 / 2.75f ? 1 : p < 2.5f / 2.75f ? 2 : 3;
    p -= start[i];
    return 1.0f - (7.5625f * p * p + height[i]);
}
float pgx_ez_linear(float p) { return p; }
#define EASE(name, f) \
    float pgx_ez_##name##_in(float p)     { return f(p); } \
    float pgx_ez_##name##_out(float p)    { return 1.0f - f(1.0f - p); } \
    float pgx_ez_##name##_in_out(float p) { return p < 0.5f ? 0.5f * f(2.0f * p) : 1.0f - 0.5f * f(2.0f - 2.0f * p); }
#define P2(p) power(p, 2)
#define P3(p) power(p, 3)
#define P4(p) power(p, 4)
#define P5(p) power(p, 5)
EASE(quad, P2)
EASE(cub, P3)
EASE(quar, P4)
EASE(quin, P5)
EASE(sin, sine)
EASE(circ, circ)
EASE(exp, expo)
EASE(elast, elastic)
EASE(back, back)
EASE(bounce, bounce)
float pgx_ez(float A, float B, float steps, float cur_step, float (*ez_func)(float p)) { return A + (B - A) * ez_func(steps > 0 ? cur_step / steps : 1.0f); }
