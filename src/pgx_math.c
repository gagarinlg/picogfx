/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Trigonometry, matrices, easing. Single precision only; nothing here touches the GPU. */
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

/* sine of q quarter turns; polynomial for -1/2..1/2 after reduction */
static float quarter(float q, int shift) {
    if (!(q > -4e8f && q < 4e8f))
        return shift ? 1.0f : 0.0f; /* no whole angle left, or no number */

    int n = pgx_i_round(q);
    float x = (q - (float)n) * PGX_PI_2, y = x * x;
    n += shift;
    float r = n & 1 ? 1.0f + y * (-0.5f + y * (0.041666638f + y * (-0.0013888378f + y * 2.4760495e-5f)))
                    : x * (1.0f + y * (-0.16666667f + y * (0.0083333310f + y * (-0.00019840874f + y * 2.7525562e-6f))));

    return n & 2 ? -r : r;
}

float pgx_i_sin_r(float r) {
    return quarter(r * PGX_2_PI, 0);
}

float pgx_i_cos_r(float r) {
    return quarter(r * PGX_2_PI, 1);
}

/* The functions for applications give the values of the original library: a polynomial of the sixth degree with an
   error of 3e-5. Pictures of rotated images and of arcs are the same only with these. */
#define PI     3.14159265f
#define TWO_PI 6.28318531f

static float cosine(float r) {
    if (!(r > -1e9f && r < 1e9f))
        return 0;

    /* The original goes one turn too far for negative angles, which costs some accuracy. */
    if (r < 0)
        r = (float)((int)(-r / TWO_PI) + 1) * TWO_PI - r;
    if (r >= TWO_PI)
        r -= (float)(int)(r / TWO_PI) * TWO_PI;

    bool negative = r >= PI;
    if (negative)
        r -= PI;
    if (r > PI / 2) {
        r = PI - r;
        negative = !negative;
    }

    const float q = r * r;
    const float v = ((0.0415896000f - q * 0.00129810628f) * q - 0.5f) * q + 1;

    return negative ? -v : v;
}

float pgx_sin_r(float r) {
    return cosine(r - PI / 2);
}

float pgx_cos_r(float r) {
    return cosine(r);
}

float pgx_sin(float d) {
    return cosine(d * (PI / 180) - PI / 2);
}

float pgx_cos(float d) {
    return cosine(d * (PI / 180));
}

float pgx_tan(float d) {
    return pgx_sin(d) / pgx_cos(d);
}

float pgx_tan_r(float r) {
    return pgx_sin_r(r) / pgx_cos_r(r);
}

/* One step of the well known approximation of 1 / sqrt(x), at most 0.18 % too small. */
float pgx_sqrt(float x) {
    if (x == 0)
        return 0;

    union bits_u {
        float f;
        uint32_t u;
    } guess = {x};

    guess.u = 0x5f3759dfu - (guess.u >> 1);
    const float y = guess.f;

    return x * y * (1.5f - 0.5f * x * y * y);
}

/* Works on the bits, which are roughly the logarithm: up to 7 % off for powers of 2, 25 % for others up to 3. powf() is
   the exact one. */
float pgx_pow(float x, float y) {
    union signed_bits_u {
        float f;
        int32_t i;
    } v = {x};

    v.i = (int32_t)(y * (float)(v.i - 1065307417) + 1065307417.0f);

    return v.f;
}

/* The angle grows evenly along the sides of a diamond: up to 4 degrees off. atan2f() is the exact one. */
float pgx_atan2_r(float y, float x) {
    const float height = fabsf(y);
    float angle;
    if (x == 0 && height == 0)
        return PI / 2;
    if (x >= 0)
        angle = PI / 4 - PI / 4 * ((x - height) / (x + height));
    else
        angle = 3 * PI / 4 - PI / 4 * ((x + height) / (height - x));

    return y < 0 ? -angle : angle;
}

float pgx_atan2(float y, float x) {
    return pgx_rad_to_deg(pgx_atan2_r(y, x));
}

/* up to 0.3 degrees off */
float pgx_atan(float x) {
    const float scaled = x * 57.2958f;
    if (fabsf(x) <= 1)
        return scaled / (1 + 0.28f * x * x);
    if (fabsf(x) > 1e18f)
        return x > 0 ? 90.0f : -90.0f;

    return (x > 0 ? 90.0f : -90.0f) - scaled / (x * x + 0.28f);
}

int pgx_f2fx(float f) {
    f *= 65536.0f;
    if (f >= 2147483520.0f)
        return 0x7fffffff;
    if (f <= -2147483648.0f)
        return -0x7fffffff - 1;
    return f != f ? 0 : pgx_i_floor(f + 0.5f);
}

/* ------------------------------------------------------------------ 3 x 3 */
void pgx_mat3x3_load_identity(pgx_matrix3x3_t m) {
    m[0][0] = 1;
    m[0][1] = 0;
    m[0][2] = 0;
    m[1][0] = 0;
    m[1][1] = 1;
    m[1][2] = 0;
    m[2][0] = 0;
    m[2][1] = 0;
    m[2][2] = 1;
}

void pgx_mat3x3_copy(pgx_matrix3x3_t m, pgx_matrix3x3_t s) {
    pgx_i_copy9(&m[0][0], &s[0][0]);
}

/* m = {{a, b, c}, {d, e, f}, {0, 0, 1}} * m */
static void before(pgx_matrix3x3_t m, float a, float b, float c, float d, float e, float f) {
    for (int i = 0; i < 3; i++) {
        float x = m[0][i], y = m[1][i], w = m[2][i];
        m[0][i] = a * x + b * y + c * w;
        m[1][i] = d * x + e * y + f * w;
    }
}

void pgx_mat3x3_translate(pgx_matrix3x3_t m, float tx, float ty) {
    before(m, 1, 0, tx, 0, 1, ty);
}

void pgx_mat3x3_scale(pgx_matrix3x3_t m, float sx, float sy) {
    before(m, sx, 0, 0, 0, sy, 0);
}

void pgx_mat3x3_shear(pgx_matrix3x3_t m, float shx, float shy) {
    before(m, 1, shx, 0, shy, 1, 0);
}

/* mx: about the x axis */
void pgx_mat3x3_mirror(pgx_matrix3x3_t m, int mx, int my) {
    before(m, my ? -1.0f : 1.0f, 0, 0, 0, mx ? -1.0f : 1.0f, 0);
}

void pgx_mat3x3_rotate2(pgx_matrix3x3_t m, float c, float s) {
    before(m, c, -s, 0, s, c, 0);
}

void pgx_mat3x3_rotate(pgx_matrix3x3_t m, float a) {
    pgx_mat3x3_rotate2(m, pgx_cos(a), pgx_sin(a));
}

/* Unlike the functions above these two set the upper rows: a matrix from the screen to an image, i.e. the inverse turn.
 */
void pgx_mat3x3_scale_rotate_pivot(pgx_matrix3x3_t m, float sx, float sy, float angle, float x, float y) {
    float c = pgx_cos(angle), s = pgx_sin(angle);
    m[0][0] = c * sx;
    m[0][1] = s * sy;
    m[0][2] = x - c * x - s * y;
    m[1][0] = -s * sx;
    m[1][1] = c * sy;
    m[1][2] = y + s * x - c * y;
}

void pgx_mat3x3_rotate_pivot(pgx_matrix3x3_t m, float angle, float x, float y) {
    pgx_mat3x3_scale_rotate_pivot(m, 1, 1, angle, x, y);
}

void pgx_mat3x3_mul(pgx_matrix3x3_t m, pgx_matrix3x3_t n) {
    pgx_matrix3x3_t r;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++)
            r[i][j] = m[i][0] * n[0][j] + m[i][1] * n[1][j] + m[i][2] * n[2][j];
    pgx_i_copy9(&m[0][0], &r[0][0]);
}

void pgx_mat3x3_mul_vec_affine(pgx_matrix3x3_t m, float* x, float* y) {
    float a = *x, b = *y;
    *x = m[0][0] * a + m[0][1] * b + m[0][2];
    *y = m[1][0] * a + m[1][1] * b + m[1][2];
}

void pgx_mat3x3_mul_vec(pgx_matrix3x3_t m, float* x, float* y) {
    float w = m[2][0] * *x + m[2][1] * *y + m[2][2];
    pgx_mat3x3_mul_vec_affine(m, x, y);
    if (w != 0) {
        *x /= w;
        *y /= w;
    }
}

void pgx_mat3x3_adj(pgx_matrix3x3_t m) {
    const float a = m[0][0], b = m[0][1], c = m[0][2], d = m[1][0], e = m[1][1], f = m[1][2], g = m[2][0], h = m[2][1],
                i = m[2][2];
    m[0][0] = e * i - f * h;
    m[0][1] = c * h - b * i;
    m[0][2] = b * f - c * e;
    m[1][0] = f * g - d * i;
    m[1][1] = a * i - c * g;
    m[1][2] = c * d - a * f;
    m[2][0] = d * h - e * g;
    m[2][1] = b * g - a * h;
    m[2][2] = a * e - b * d;
}

void pgx_mat3x3_div_scalar(pgx_matrix3x3_t m, float s) {
    float k = 1.0f / s;
    for (int i = 0; i < 3; i++) {
        m[i][0] *= k;
        m[i][1] *= k;
        m[i][2] *= k;
    }
}

int pgx_mat3x3_invert(pgx_matrix3x3_t m) {
    pgx_matrix3x3_t a;
    pgx_mat3x3_copy(a, m);
    pgx_mat3x3_adj(a);
    float t0 = m[0][0] * a[0][0], t1 = m[0][1] * a[1][0], t2 = m[0][2] * a[2][0], det = t0 + t1 + t2;
    if (!(fabsf(det) > 1e-6f * (fabsf(t0) + fabsf(t1) + fabsf(t2))))
        return -1;

    pgx_mat3x3_div_scalar(a, det);
    pgx_mat3x3_copy(m, a);

    return 0;
}

/* The unit square becomes the quad: corner (0,0) -> 0, (1,0) -> 1, (1,1) -> 2, (0,1) -> 3. The last element of m is 1.
 */
int pgx_mat3x3_square_to_quad(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3,
                              pgx_matrix3x3_t m) {
    const float sx = x0 - x1 + x2 - x3, sy = y0 - y1 + y2 - y3;
    m[0][2] = x0;
    m[1][2] = y0;
    m[2][2] = 1;
    if (fabsf(sx) < 1e-5f && fabsf(sy) < 1e-5f) { /* a parallelogram */
        m[0][0] = x1 - x0;
        m[0][1] = x2 - x1;
        m[1][0] = y1 - y0;
        m[1][1] = y2 - y1;
        m[2][0] = m[2][1] = 0;
        return 0;
    }

    const float ax = x1 - x2, bx = x3 - x2, ay = y1 - y2, by = y3 - y2, det = ax * by - bx * ay;
    if (!(fabsf(det) > 1e-9f))
        return -1;

    const float k = 1 / det, g = (sx * by - bx * sy) * k, h = (ax * sy - sx * ay) * k;
    m[0][0] = x1 - x0 + g * x1;
    m[0][1] = x3 - x0 + h * x3;
    m[1][0] = y1 - y0 + g * y1;
    m[1][1] = y3 - y0 + h * y3;
    m[2][0] = g;
    m[2][1] = h;

    return 0;
}

int pgx_mat3x3_quad_to_rect(int width, int height, float x0, float y0, float x1, float y1, float x2, float y2, float x3,
                            float y3, pgx_matrix3x3_t m) {
    if (width <= 0 || height <= 0)
        return -1;

    if (pgx_mat3x3_square_to_quad(x0, y0, x1, y1, x2, y2, x3, y3, m) != 0)
        return -1;

    /* pgx_mat3x3_invert() for a matrix whose last element is 1, and the scaling to the size of the image */
    const float a = m[0][0], b = m[0][1], c = m[0][2], d = m[1][0], e = m[1][1], f = m[1][2], g = m[2][0], h = m[2][1];
    const float r0 = e - f * h, r1 = f * g - d, r2 = d * h - e * g;
    const float t0 = a * r0, t1 = b * r1, t2 = c * r2, det = t0 + t1 + t2;
    if (!(fabsf(det) > 1e-6f * (fabsf(t0) + fabsf(t1) + fabsf(t2))))
        return -1;

    const float k = 1.0f / det, across = (float)width, down = (float)height;
    m[0][0] = r0 * k * across;
    m[0][1] = (c * h - b) * k * across;
    m[0][2] = (b * f - c * e) * k * across;
    m[1][0] = r1 * k * down;
    m[1][1] = (a - c * g) * k * down;
    m[1][2] = (c * d - a * f) * k * down;
    m[2][0] = r2 * k;
    m[2][1] = (b * g - a * h) * k;
    m[2][2] = (a * e - b * d) * k;

    return 0;
}

/* ------------------------------------------------------------------ 4 x 4 */
void pgx_mat4x4_load_identity(pgx_matrix4x4_t m) {
    pgx_i_clear(m, sizeof(pgx_matrix4x4_t));
    m[0][0] = m[1][1] = m[2][2] = m[3][3] = 1;
}

void pgx_mat4x4_copy(pgx_matrix4x4_t d, pgx_matrix4x4_t s) {
    pgx_i_copy(d, s, sizeof(pgx_matrix4x4_t));
}

void pgx_mat4x4_mul(pgx_matrix4x4_t m, pgx_matrix4x4_t l, pgx_matrix4x4_t r) {
    pgx_matrix4x4_t t;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            t[i][j] = l[i][0] * r[0][j] + l[i][1] * r[1][j] + l[i][2] * r[2][j] + l[i][3] * r[3][j];
    pgx_i_copy(m, t, sizeof t);
}

void pgx_mat4x4_mul_vec(pgx_matrix4x4_t m, float* x, float* y, float* z, float* w) {
    const float v[4] = {*x, *y, *z, *w};
    float r[4];
    for (int i = 0; i < 4; i++)
        r[i] = m[i][0] * v[0] + m[i][1] * v[1] + m[i][2] * v[2] + m[i][3] * v[3];
    *x = r[0];
    *y = r[1];
    *z = r[2];
    *w = r[3];
}

void pgx_mat4x4_translate(pgx_matrix4x4_t m, float tx, float ty, float tz) {
    for (int i = 0; i < 4; i++) {
        m[0][i] += tx * m[3][i];
        m[1][i] += ty * m[3][i];
        m[2][i] += tz * m[3][i];
    }
}

void pgx_mat4x4_scale(pgx_matrix4x4_t m, float sx, float sy, float sz) {
    for (int i = 0; i < 4; i++) {
        m[0][i] *= sx;
        m[1][i] *= sy;
        m[2][i] *= sz;
    }
}

static void turn(pgx_matrix4x4_t m, int a, int b, float angle) {
    float c = pgx_cos(angle), s = pgx_sin(angle);
    for (int i = 0; i < 4; i++) {
        float x = m[a][i], y = m[b][i];
        m[a][i] = c * x - s * y;
        m[b][i] = s * x + c * y;
    }
}

void pgx_mat4x4_rotate_X(pgx_matrix4x4_t m, float a) {
    turn(m, 1, 2, a);
}

void pgx_mat4x4_rotate_Y(pgx_matrix4x4_t m, float a) {
    turn(m, 2, 0, a);
}

void pgx_mat4x4_rotate_Z(pgx_matrix4x4_t m, float a) {
    turn(m, 0, 1, a);
}

static void perspective(pgx_matrix4x4_t m, float fovy, float aspect, float dir) {
    const float half = 0.5f * fovy, t = pgx_cos(half) / pgx_sin(half);
    pgx_i_clear(m, sizeof(pgx_matrix4x4_t));
    m[0][0] = t / aspect;
    m[1][1] = t;
    m[3][2] = dir;
}

/* z points into the picture, depth -1..1 */
void pgx_mat4x4_load_perspective(pgx_matrix4x4_t m, float fovy, float aspect, float n, float f) {
    perspective(m, fovy, aspect, 1);
    m[2][2] = (f + n) / (f - n);
    m[2][3] = -2.0f * f * n / (f - n);
}

/* z points out of the picture, depth 0..1 */
void pgx_mat4x4_perspective_rh(pgx_matrix4x4_t m, float fovy, float aspect, float n, float f) {
    perspective(m, fovy, aspect, -1);
    m[2][2] = f / (n - f);
    m[2][3] = n * f / (n - f);
}

void pgx_mat4x4_load_perspective_rh(pgx_matrix4x4_t m, float fovy, float aspect, float n, float f) {
    pgx_mat4x4_perspective_rh(m, fovy, aspect, n, f);
    m[3][3] = 1; /* as the original library has it */
}

static bool normalise(float v[3]) {
    const float square = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (!(square > 0))
        return false;

    const float k = 1 / pgx_sqrt(square);
    for (int i = 0; i < 3; i++)
        v[i] *= k;

    return true;
}

void pgx_mat4x4_load_ortho(pgx_matrix4x4_t m, float l, float r, float b, float t, float n, float f) {
    pgx_i_clear(m, sizeof(pgx_matrix4x4_t));
    m[0][0] = 2.0f / (r - l);
    m[0][3] = -(r + l) / (r - l);
    m[1][1] = 2.0f / (t - b);
    m[1][3] = -(t + b) / (t - b);
    m[2][2] = -2.0f / (f - n);
    m[2][3] = -(f + n) / (f - n);
    m[3][3] = 1;
}

void pgx_mat4x4_load_ortho_2d(pgx_matrix4x4_t m, float l, float r, float b, float t) {
    pgx_mat4x4_load_ortho(m, l, r, b, t, -1, 1);
}

void pgx_mat4x4_look_at_rh(pgx_matrix4x4_t m, float ex, float ey, float ez, float cx, float cy, float cz, float ux,
                           float uy, float uz) {
    float z[3] = {ex - cx, ey - cy, ez - cz}; /* backwards */
    if (!normalise(z))
        return;

    float x[3] = {uy * z[2] - uz * z[1], uz * z[0] - ux * z[2], ux * z[1] - uy * z[0]};
    if (!normalise(x))
        return;

    const float y[3] = {z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]};
    for (int i = 0; i < 3; i++) {
        m[0][i] = x[i];
        m[1][i] = y[i];
        m[2][i] = z[i];
    }

    for (int i = 0; i < 3; i++)
        m[i][3] = -(m[i][0] * ex + m[i][1] * ey + m[i][2] * ez);
}

int pgx_mat4x4_obj_to_win_coords(pgx_matrix4x4_t mvp, float x_orig, float y_orig, int width, int height, float n,
                                 float f, float* x, float* y, float* z, float* w) {
    *w = 1.0f;
    pgx_mat4x4_mul_vec(mvp, x, y, z, w);
    if (*w == 0)
        return 1;

    const float limit = fabsf(*w), across = 0.5f * (float)width, down = 0.5f * (float)height;
    const int outside = fabsf(*x) > limit || fabsf(*y) > limit || fabsf(*z) > limit;
    *x = *x / *w * across + x_orig + across;
    *y = *y / *w * down + y_orig + down;
    *z = 0.5f * ((f - n) * (*z / *w) + f + n);

    return outside;
}

/* ------------------------------------------------------------------ easing. "in" functions; the others follow by
   symmetry */
#define DEGREES        57.2957795f /* the way through degrees gives the last bits of the original library */
#define SIN_QUARTER(p) pgx_sin((p) * (PI / 2) * DEGREES) /* p quarter turns */
#define SIN_HALF(p)    pgx_sin((p) * PI * DEGREES)
#define COS_HALF(p)    pgx_cos((p) * PI * DEGREES)
#define SIN_13(p)      pgx_sin((p) * (13 * PI / 2) * DEGREES) /* 13 quarter turns */

float pgx_ez_linear(float p) {
    return p;
}

float pgx_ez_quad_in(float p) {
    return p * p;
}

float pgx_ez_quad_out(float p) {
    return 1 - (1 - p) * (1 - p);
}

float pgx_ez_quad_in_out(float p) {
    const float f = 2 - 2 * p;
    return p < 0.5f ? 2 * p * p : 1 - 0.5f * (f * f);
}

float pgx_ez_cub_in(float p) {
    return p * p * p;
}

float pgx_ez_cub_out(float p) {
    const float f = p - 1;
    return f * f * f + 1;
}

float pgx_ez_cub_in_out(float p) {
    const float f = 2 * p - 2;
    return p < 0.5f ? 4 * p * p * p : 0.5f * f * f * f + 1;
}

float pgx_ez_quar_in(float p) {
    return p * p * p * p;
}

float pgx_ez_quar_out(float p) {
    const float f = p - 1;
    return f * f * f * (1 - p) + 1;
}

float pgx_ez_quar_in_out(float p) {
    const float f = p - 1;
    return p < 0.5f ? 8 * p * p * p * p : -8 * f * f * f * f + 1;
}

float pgx_ez_quin_in(float p) {
    return p * p * p * p * p;
}

float pgx_ez_quin_out(float p) {
    const float f = p - 1;
    return f * f * f * f * f + 1;
}

float pgx_ez_quin_in_out(float p) {
    const float f = 2 * p - 2;
    return p < 0.5f ? 16 * p * p * p * p * p : 0.5f * f * f * f * f * f + 1;
}

float pgx_ez_sin_in(float p) {
    return SIN_QUARTER(p - 1) + 1;
}

float pgx_ez_sin_out(float p) {
    return SIN_QUARTER(p);
}

float pgx_ez_sin_in_out(float p) {
    return 0.5f * (1 - COS_HALF(p));
}

float pgx_ez_circ_in(float p) {
    return 1 - pgx_sqrt(1 - p * p);
}

float pgx_ez_circ_out(float p) {
    return pgx_sqrt((2 - p) * p);
}

float pgx_ez_circ_in_out(float p) {
    if (p < 0.5f)
        return 0.5f * (1 - pgx_sqrt(1 - 4 * (p * p)));
    return 0.5f * (pgx_sqrt(-((2 * p - 3) * (2 * p - 1))) + 1);
}

float pgx_ez_exp_in(float p) {
    return p == 0 ? 0 : pgx_pow(2, 10 * (p - 1));
}

float pgx_ez_exp_out(float p) {
    return p == 1 ? 1 : 1 - pgx_pow(2, -10 * p);
}

float pgx_ez_exp_in_out(float p) {
    if (p == 0 || p == 1)
        return p;
    return p < 0.5f ? 0.5f * pgx_pow(2, 20 * p - 10) : -0.5f * pgx_pow(2, -20 * p + 10) + 1;
}

float pgx_ez_elast_in(float p) {
    return SIN_13(p) * pgx_pow(2, 10 * (p - 1));
}

float pgx_ez_elast_out(float p) {
    return SIN_13(-(p + 1)) * pgx_pow(2, -10 * p) + 1;
}

float pgx_ez_elast_in_out(float p) {
    const float t = 2 * p;
    if (p < 0.5f)
        return 0.5f * SIN_13(t) * pgx_pow(2, 10 * (t - 1));
    return 0.5f * (SIN_13(-(t - 1 + 1)) * pgx_pow(2, -10 * (t - 1)) + 2);
}

float pgx_ez_back_in(float p) {
    return p * p * p - p * SIN_HALF(p);
}

float pgx_ez_back_out(float p) {
    return 1 - pgx_ez_back_in(1 - p);
}

float pgx_ez_back_in_out(float p) {
    if (p < 0.5f)
        return 0.5f * pgx_ez_back_in(2 * p);
    return 0.5f * (1 - pgx_ez_back_in(1 - (2 * p - 1))) + 0.5f;
}

float pgx_ez_bounce_out(float p) {
    if (p < 4 / 11.0f)
        return 121 * p * p / 16;
    if (p < 8 / 11.0f)
        return 363 / 40.0f * p * p - 99 / 10.0f * p + 17 / 5.0f;
    if (p < 9 / 10.0f)
        return 4356 / 361.0f * p * p - 35442 / 1805.0f * p + 16061 / 1805.0f;

    return 54 / 5.0f * p * p - 513 / 25.0f * p + 268 / 25.0f;
}

float pgx_ez_bounce_in(float p) {
    return 1 - pgx_ez_bounce_out(1 - p);
}

float pgx_ez_bounce_in_out(float p) {
    if (p < 0.5f)
        return 0.5f * pgx_ez_bounce_in(p * 2);
    return 0.5f * pgx_ez_bounce_out(p * 2 - 1) + 0.5f;
}

float pgx_ez(float A, float B, float steps, float cur_step, float (*ez_func)(float p)) {
    return A + (B - A) * ez_func(steps > 0 ? cur_step / steps : 1.0f);
}
