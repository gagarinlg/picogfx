/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Software model of the Nema pico GPU, written from HARDWARE.md. Not needed on the target: it runs command lists on a
   PC. Instructions, formats, filter, blending and colour gradient are bit-exact where the manual says so. Coverage of
   smooth edges is an approximation with 4 x 4 samples per pixel. See pgx_sim.h. */
#include "pgx_sim.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define REGS 0x400
static uint32_t reg[REGS]; /* indexed by offset / 4 */
static uint64_t imem[32];
static uint32_t imem_lo, imem_adr, ring, loaded; /* loaded: bit per written program word */
static int chip, imem_n;
static pgx_sim_mem_fn mem_fn;
static pgx_sim_stats st;
static uint32_t written[REGS / 32 + 1];

pgx_sim_stats* pgx_sim_get_stats(void) {
    return &st;
}

static void fail(const char* f, ...) {
    if (st.errors++ < 8) {
        va_list a;
        va_start(a, f);
        size_t n = strlen(st.text);
        n += (size_t)vsnprintf(st.text + n, sizeof st.text - n, f, a);
        if (n < sizeof st.text - 1)
            strcat(st.text, "\n");
        va_end(a);
    }
}

static uint8_t* mem(uint32_t adr, uint32_t n, const char* what) {
    uint8_t* p = mem_fn(adr, n);
    if (!p)
        fail("%s outside of the memory: 0x%08x, %u bytes", what, (unsigned)adr, (unsigned)n);
    return p;
}

static float f32(uint32_t v) {
    union bits_u {
        uint32_t u;
        float f;
    } x = {v};

    return x.f;
}

static int c8(int v) {
    return v < 0 ? 0 : v > 255 ? 255 : v;
}

static int s16(uint32_t v) {
    return (int16_t)(v & 0xffff);
}

static uint32_t pack(const int* c) {
    return (uint32_t)c8(c[0]) | (uint32_t)c8(c[1]) << 8 | (uint32_t)c8(c[2]) << 16 | (uint32_t)c8(c[3]) << 24;
}

static void unpack(uint32_t v, int* c) {
    for (int i = 0; i < 4; i++)
        c[i] = (int)(v >> 8 * i & 255);
}

/* ------------------------------------------------------------------ texture formats */
/* pg: only with vector unit; position, width */
typedef struct fmt_s {
    uint8_t fmt, bits, pg, r, nr, g, ng, b, nb, a, na;
} fmt_t;

static const fmt_t FM[] = {{0x00, 32, 0, 0, 8, 8, 8, 16, 8, 24, 0}, {0x01, 32, 0, 0, 8, 8, 8, 16, 8, 24, 8},
                           {0x02, 32, 0, 8, 8, 16, 8, 24, 8, 0, 0}, {0x03, 32, 0, 8, 8, 16, 8, 24, 8, 0, 8},
                           {0x04, 16, 0, 11, 5, 5, 6, 0, 5, 0, 0},  {0x05, 16, 0, 11, 5, 6, 5, 1, 5, 0, 1},
                           {0x06, 16, 0, 12, 4, 8, 4, 4, 4, 0, 4},  {0x0e, 32, 0, 24, 8, 16, 8, 8, 8, 0, 8},
                           {0x0f, 32, 1, 24, 8, 16, 8, 8, 8, 0, 0}, {0x10, 32, 0, 16, 8, 8, 8, 0, 8, 24, 8},
                           {0x11, 32, 0, 16, 8, 8, 8, 0, 8, 0, 0},  {0x13, 16, 1, 0, 5, 5, 6, 11, 5, 0, 0},
                           {0x1e, 32, 0, 0, 8, 8, 8, 16, 8, 24, 8}, {0x38, 8, 0, 5, 3, 2, 3, 0, 2, 0, 0},
                           {0x39, 24, 1, 16, 8, 8, 8, 0, 8, 0, 0},  {0x3c, 24, 1, 0, 8, 8, 8, 16, 8, 0, 0},
                           {0x40, 8, 1, 6, 2, 4, 2, 2, 2, 0, 2},    {0x41, 8, 1, 0, 2, 2, 2, 4, 2, 6, 2},
                           {0x42, 8, 1, 2, 2, 4, 2, 6, 2, 0, 2},    {0x43, 8, 1, 4, 2, 2, 2, 0, 2, 6, 2},
                           {0x44, 16, 1, 0, 8, 0, 8, 0, 8, 8, 8},   {0x45, 8, 1, 0, 4, 0, 4, 0, 4, 4, 4},
                           {0x46, 16, 1, 10, 5, 5, 5, 0, 5, 15, 1}, {0x47, 16, 1, 8, 4, 4, 4, 0, 4, 12, 4},
                           {0x48, 16, 1, 1, 5, 6, 5, 11, 5, 0, 1},  {0x49, 16, 1, 0, 5, 5, 5, 10, 5, 15, 1},
                           {0x4a, 16, 1, 4, 4, 8, 4, 12, 4, 0, 4},  {0x4b, 16, 1, 0, 4, 4, 4, 8, 4, 12, 4}};

static const fmt_t* format(uint32_t f) {
    for (unsigned i = 0; i < sizeof FM / sizeof *FM; i++)
        if (FM[i].fmt == f)
            return FM[i].pg && chip != PGX_SIM_U5G9 ? 0 : &FM[i];
    return 0;
}

static int expand(uint32_t v, int n) /* repeat the bits of a narrow channel */
{
    if (!n)
        return 255;

    v &= (1u << n) - 1;
    uint32_t r = v << (8 - n);
    for (int k = n; k < 8; k *= 2)
        r |= r >> k;

    return (int)r;
}

static uint32_t rd(const uint8_t* p, int bytes) {
    uint32_t v = 0;
    for (int i = 0; i < bytes; i++)
        v |= (uint32_t)p[i] << 8 * i;
    return v;
}

static uint32_t block(uint32_t base, uint32_t stride, uint32_t x, uint32_t y, uint32_t bytes) {
    return base + (y >> 2) * 4 * stride
           + bytes * ((x >> 2) * 16 + (x & 1) + 2 * (y & 1) + 4 * (x >> 1 & 1) + 8 * (y >> 1 & 1));
}

static uint32_t texel_at(int u, int x, int y) {
    uint32_t base = reg[4 * u], fs = reg[4 * u + 1], f = fs >> 24 & 0x7f, stride = fs & 0xffff, col = reg[7] & 0xffffff,
             v;
    int mode = (int)(fs >> 16 & 255), c[4] = {0, 0, 0, 255};
    st.texels++;
    if (!(written[(4 * u) / 32] >> (4 * u) % 32 & 1)) {
        fail("texture %d is read but was never bound", u);
        return 0;
    }

    /* small formats */
    static const struct small_s {
        uint8_t f, bits, le, alpha;
    } S[] = {{0x08, 8, 0, 1}, {0x09, 8, 0, 0}, {0x0b, 1, 0, 0}, {0x0c, 1, 0, 1}, {0x27, 1, 1, 1}, {0x28, 2, 1, 1},
             {0x29, 4, 1, 1}, {0x2a, 1, 1, 0}, {0x2b, 2, 1, 0}, {0x2c, 4, 1, 0}, {0x30, 2, 0, 1}, {0x34, 4, 0, 1},
             {0x31, 2, 0, 0}, {0x35, 4, 0, 0}, {0x32, 2, 0, 0}, {0x36, 4, 0, 0}, {0x18, 8, 0, 2}, {0x19, 8, 0, 3},
             {0x1a, 8, 0, 4}, {0x2e, 8, 0, 5}, {0x2f, 8, 0, 6}};

    for (unsigned i = 0; i < sizeof S / sizeof *S; i++)
        if (S[i].f == f) {
            uint32_t adr = S[i].bits == 8 && mode & 16 ? block(base, stride, (uint32_t)x, (uint32_t)y, 1)
                                                       : base + (uint32_t)y * stride + (uint32_t)x * S[i].bits / 8;
            uint8_t* p = mem(adr, 1, "texture");
            if (!p)
                return 0;

            int n = S[i].bits, at = x % (8 / n) * n, w = expand(*p >> (S[i].le ? at : 8 - n - at), n);
            if (S[i].alpha == 1)
                return col | (uint32_t)w << 24;
            if (S[i].alpha == 0)
                return 0xff000000u | (uint32_t)w * 0x10101u;
            if (S[i].alpha <= 4)
                return 0xff000000u | (uint32_t)w << 8 * (S[i].alpha - 2);
            if (chip != PGX_SIM_U5G9)
                return 0;

            int k = S[i].alpha == 5 ? (*p & 15) : (*p & 127);
            if (S[i].alpha == 5)
                k = k > 8 ? 16 - k : k;
            else {
                if (k > 63)
                    k = 128 - k;
                if (k > 8)
                    k = 8;
            }

            return col | (uint32_t)(k ? k * 32 - 1 : 0) << 24;
        }
    if (f == 0x0d) { /* UYVY */
        uint8_t* p = mem(base + (uint32_t)y * stride + (uint32_t)(x & ~1) * 2, 4, "texture");
        if (!p)
            return 0;

        int Y = p[1 + 2 * (x & 1)], U = p[0] - 128, V = p[2] - 128;
        c[0] = Y + 2 * V;
        c[1] = Y - U - V;
        c[2] = Y + 2 * U;
        return pack(c);
    }

    if (f == 0x1d) {
        uint8_t* p = mem(base + (uint32_t)y * stride + (uint32_t)x * 2, 2, "texture");
        return p ? 0xff000000u | rd(p, 2) : 0;
    }

    if (f >= 0x3d && f <= 0x3f) {
        uint8_t* p = mem(base + (uint32_t)y * stride + (uint32_t)x * 2, 2, "texture");
        return p ? 0xff000000u | (rd(p, 2) >> 2 & 255) << 8 * (f - 0x3d) : 0;
    }

    const fmt_t* m = format(f);
    if (!m) {
        fail("texture format 0x%02x cannot be read", (unsigned)f);
        return 0;
    }

    uint32_t by = m->bits / 8, adr = mode & 16 ? block(base, stride, (uint32_t)x, (uint32_t)y, by)
                                               : base + (uint32_t)y * stride + (uint32_t)x * by;
    uint8_t* p = mem(adr, by, "texture");
    if (!p)
        return 0;

    v = rd(p, (int)by);
    if (f == 0x01 || f == 0x1e)
        return v;

    c[0] = expand(v >> m->r, m->nr);
    c[1] = expand(v >> m->g, m->ng);
    c[2] = expand(v >> m->b, m->nb);
    c[3] = expand(v >> m->a, m->na);

    return pack(c);
}

static int wrap(int x, int n, int how, int* border) {
    if (x >= 0 && x < n)
        return x;
    if (how == 1)
        return x & (n - 1);
    if (how == 2) {
        *border = 1;
        return 0;
    }

    if (how == 3) {
        x &= 2 * n - 1;
        return x < n ? x : 2 * n - 1 - x;
    }

    return x < 0 ? 0 : n - 1;
}

static uint32_t texel(int u, int x, int y) {
    uint32_t r = reg[4 * u + 2];
    int w = (int)(r & 0xffff), h = (int)(r >> 16), how = (int)(reg[4 * u + 1] >> 18 & 3), b = 0;
    x = wrap(x, w, how, &b);
    y = wrap(y, h, how, &b);
    return b ? reg[7] : texel_at(u, x, y);
}

static uint32_t sample(int u, uint32_t co) /* co: y << 16 | x, 12.4 each */
{
    int x = s16(co), y = s16(co >> 16);
    if (chip == PGX_SIM_U5G9 && reg[4 * u + 1] >> 23 & 1) { /* radial, a mode of this texture alone (M5) */
        y = (int)fmin(floor(sqrt((double)x * x + (double)y * y) + 1e-4), 32767);
        x = 0;
    }

    if ((reg[4 * u + 1] >> 16 & 3) != 1)
        return texel(u, x >> 4, y >> 4);

    x -= 8;
    y -= 8;
    int fx = x & 15, fy = y & 15, a[4], b[4], c[4], d[4], o[4];
    fx += fx >> 3;
    fy += fy >> 3;
    x >>= 4;
    y >>= 4;
    unpack(texel(u, x, y), a);
    unpack(fx ? texel(u, x + 1, y) : 0, b);
    unpack(fy ? texel(u, x, y + 1) : 0, c);
    unpack(fx && fy ? texel(u, x + 1, y + 1) : 0, d);
    for (int i = 0; i < 4; i++) {
        int p = (a[i] * (16 - fx) + b[i] * fx) >> 4, q = (c[i] * (16 - fx) + d[i] * fx) >> 4;
        o[i] = (p * (16 - fy) + q * fy) >> 4;
    }

    return pack(o);
}

/* ------------------------------------------------------------------ raster operation and output */
static void output(int u, int x, int y, uint32_t s, int w, int direct) {
    uint32_t base = reg[4 * u], fs = reg[4 * u + 1], f = fs >> 24 & 0x7f, stride = fs & 0xffff, rop = reg[0x1d0 / 4],
             res = reg[4 * u + 2];
    int dither = fs >> 31, S[4], D[4] = {0}, o[4], k[4], fs_ = (int)(rop & 15), fd = (int)(rop >> 8 & 15);
    if (x < 0 || y < 0)
        return;
    if (!(written[(4 * u) / 32] >> (4 * u) % 32 & 1)) {
        fail("output to texture %d, which was never bound", u);
        return;
    }

    if (direct && (x >= (int)(res & 0xffff) || y >= (int)(res >> 16))) {
        fail("pixel %d,%d is outside of the target, which has %ux%u", x, y, (unsigned)(res & 0xffff),
             (unsigned)(res >> 16));
        return;
    }

    int need = fd || fs_ == 6 || fs_ == 7 || fs_ == 8 || fs_ == 9 || w < 16 || rop >> 31 || rop >> 25 & 1;
    if (need)
        unpack(texel_at(u, x, y), D);
    if (rop >> 31 || rop >> 25 & 1) {
        int same = (pack(D) & 0xffffff) == (reg[0x1d4 / 4] & 0xffffff);
        if (rop >> 31 && !same)
            return;
        if (rop >> 25 & 1 && same)
            return;
    }

    unpack(s, S);
    unpack(reg[0x1d8 / 4], k);
    for (int i = 0; i < 4; i++) {
        int t[2], q[2] = {fs_, fd};
        for (int j = 0; j < 2; j++) {
            int v = j ? D[i] : S[i], fc = 255;
            switch (q[j]) {
            case 0:
            case 13:
                fc = -1;
                break;
            case 2:
                fc = S[i];
                break;
            case 3:
                fc = 255 - S[i];
                break;
            case 4:
                fc = S[3];
                break;
            case 5:
                fc = 255 - S[3];
                break;
            case 6:
                fc = D[3];
                break;
            case 7:
                fc = 255 - D[3];
                break;
            case 8:
                fc = D[i];
                break;
            case 9:
                fc = 255 - D[i];
                break;
            case 10:
                fc = k[i];
                break;
            case 11:
                fc = k[3];
                break;
            }

            t[j] = v * (fc + 1) >> 8;
        }

        o[i] = t[0] + t[1] > 255 ? 255 : t[0] + t[1];
        if (w < 16)
            o[i] = (o[i] * w + D[i] * (16 - w)) >> 4;
    }

    if (f == 0x09 || f == 0x2e || f == 0x2f) {
        uint8_t* p = mem(base + (uint32_t)y * stride + (uint32_t)x, 1, "target");
        if (p)
            *p = (uint8_t)((2 * o[0] + 5 * o[1] + o[2]) >> 3);
        st.written++;
        return;
    }

    /* measured */
    if (f == 0x08 && chip == PGX_SIM_U5G9) {
        uint8_t* p = mem(base + (uint32_t)y * stride + (uint32_t)x, 1, "target");
        if (p)
            *p = (uint8_t)o[3];
        st.written++;
        return;
    }

    /* measured: the other core stores the whole colour of every fourth pixel */
    if (f == 0x08) {
        const uint32_t adr = base + (uint32_t)y * stride + (uint32_t)x;
        uint8_t* p = adr & 3 ? 0 : mem(adr, 4, "target");
        for (int i = 0; p && i < 4; i++)
            p[i] = (uint8_t)o[i];
        st.written++;
        return;
    }

    if (f >= 0x18 && f <= 0x1a) {
        uint8_t* p = mem(base + (uint32_t)y * stride + (uint32_t)x, 1, "target");
        if (p)
            *p = (uint8_t)o[f - 0x18];
        st.written++;
        return;
    }

    const fmt_t* m = format(f);
    if (!m || (dither && chip != PGX_SIM_U5G9)) {
        fail("texture format 0x%02x cannot be written", (unsigned)(fs >> 24));
        return;
    }

    int by = m->bits / 8, n[4] = {m->nr, m->ng, m->nb, m->na}, at[4] = {m->r, m->g, m->b, m->a};
    uint8_t* p = mem(base + (uint32_t)y * stride + (uint32_t)(x * by), (uint32_t)by, "target");
    if (!p)
        return;

    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        if (dither && i < 3 && n[i] < 8) {
            static const uint8_t T[4] = {0, 2, 3, 1};
            o[i] = c8(o[i] + ((256 >> n[i]) * T[(y & 1) * 2 + (x & 1)] >> 2));
        }

        if (n[i])
            v |= (uint32_t)(o[i] >> (8 - n[i])) << at[i];
    }

    if (f == 0x00)
        v |= 0xff000000u;
    if (f == 0x02)
        v |= 255;
    if (f == 0x11 || f == 0x0f)
        v |= f == 0x11 ? 0xff000000u : 255;
    for (int i = 0; i < by; i++)
        p[i] = (uint8_t)(v >> 8 * i);
    st.written++;
}

/* ------------------------------------------------------------------ fragment program */
static int m1(int a, int b) {
    return a * (b + 1) >> 8;
}

static int m2(int a, int b) {
    return (a + 1) * b >> 8;
}

static int half_byte(uint32_t h) {
    if (h >> 15 & 1)
        return 0;

    double v = ldexp(1 + (double)(h & 1023) / 1024, (int)(h >> 10 & 31) - 15) * 256;
    return v > 255 ? 255 : (int)v;
}

static void program(uint32_t cp, int px, int py, uint32_t uv, uint32_t col, int w, int cov) {
    uint32_t R[8] = {col, uv, 0, chip == PGX_SIM_U5G9 ? (uint32_t)cov * 0x01010101u : 0};
    for (int i = 0; i < 4; i++)
        R[4 + i] = reg[0x200 / 4 + i];
    uint32_t pos = (uint32_t)(py * 16 & 0xffff) << 16 | (uint32_t)(px * 16 & 0xffff);
    if (cp >> 15 & 1) {
        static const int U[4] = {1, 0, 2, 3};
        R[cp >> 13 & 3] = sample(U[cp >> 10 & 3], cp >> 12 & 1 ? pos : uv);
    }

    for (uint32_t pc = cp & 31, n = 0;; pc++, n++) {
        pc %= (uint32_t)imem_n;
        if (n >= (uint32_t)imem_n) {
            fail("program at word %u has no end", (unsigned)(cp & 31));
            st.hang = 1;
            return;
        }

        if (!(loaded >> pc & 1)) {
            fail("program word %u was never loaded", (unsigned)pc);
            st.hang = 1;
            return;
        }

        uint64_t q = imem[pc];
        uint32_t lo = (uint32_t)q, h = (uint32_t)(q >> 32), N[4], out = 0;
        int on = !(lo >> 31), op3 = (int)(lo & 7), sub = (int)(lo >> 4 & 7), keep = 1, d = (int)(h >> 24 & 3), old[4],
            r[8][4];
        for (int i = 0; i < 8; i++)
            unpack(R[i], r[i]);
        memcpy(N, R, 16);
        unpack(R[d], old);
        st.words++;
        if (on && (lo >> 20 & 3)) {
            uint32_t a = R[lo >> 17 & 7], b = R[lo >> 22 & 7];
            if (lo >> 25 & 3) {
                a >>= 24;
                b >>= 24;
            } else {
                a &= 0xffffff;
                b &= 0xffffff;
            }

            keep = (lo >> 20 & 3) == 1 ? a != b : (lo >> 20 & 3) == 2 ? a == b : a <= b;
        }

        if (on && op3 == 2 && ((sub == 1 && r[0][3] == 255) || (sub == 2 && r[0][3] == 0)))
            keep = 0;
        if (h >> 28 & 1) { /* format 2 */
            int op = (int)(h & 31), x = (int)(h >> 5 & 15), c = (int)(h >> 19 & 31), ok = 1, ins = -1, t[4];
#define SRC(n) R[(n) >> 2 == 4 ? 4 + ((n) & 3) : (n) >> 2 == 0 ? (n) & 3 : 0]
            uint32_t A = SRC(h >> 9 & 31), B = SRC(h >> 14 & 31), C = SRC(h >> 19 & 31), v = 0;
            int a[4], b[4], g[4], xl = (x & 1) | (x >> 2 & 1) << 1, xh = (x >> 1 & 1) | (x >> 3 & 1) << 1,
                                  bs = (c >> 4 & 1) | (x >> 1 & 1) << 1;
            uint32_t bn = h >> 14 & 31, an = h >> 9 & 31;
            unpack(A, a);
            unpack(B, b);
            unpack(C, g);
            memcpy(t, old, sizeof t);
            int imm = half_byte((uint32_t)(c & 7) << 13 | bn << 8 | an << 3 | (uint32_t)x >> 1);
            if (op == 0 && c == 6) {
                t[0] = a[bn & 3];
                t[1] = a[bn >> 2 & 3];
                t[2] = a[x & 3];
                t[3] = a[x >> 2];
                v = pack(t);
            } else if (op == 1 && c == 5) {
                t[ins = xh] = a[xl];
                v = pack(t);
            } else if (op == 4 && (c & 7) < 3) {
                int k = (c & 7) == 0 ? a[xl] + b[bs] : (c & 7) == 1 ? a[xl] - b[bs] : m2(a[xl], b[bs]);
                ins = (c >> 3 & 1) | (x >> 3 & 1) << 1;
                t[ins] = c8(k);
                v = pack(t);
            } else if (op == 8) {
                uint32_t H[4] = {A & 0xffff, A >> 16, B & 0xffff, B >> 16};
                v = H[(x >> 3 & 1) << 1 | (x >> 2 & 1)] << 16 | H[(x >> 1 & 1) << 1 | (x & 1)];
            } else if (op == 9)
                v = A & B;
            else if (op == 16 && c == 0) {
                int V = a[0] - 128, U = a[1] - 128;
                t[0] = a[2] + 2 * V;
                t[1] = a[2] - U - V;
                t[2] = a[2] + 2 * U;
                t[3] = a[3];
                v = pack(t);
            } else if (op == 16 && c == 1)
                v = A & 0xff000000u;
            else if (op == 17 && c == 5)
                v = A;
            else if (op == 18)
                v = (uint32_t)imm * 0x01010101u;
            else if (op == 19) {
                t[ins = c >> 3] = imm;
                v = pack(t);
            } else if (op == 24 && ((c & 7) < 3 || (c & 7) == 7)) {
                for (int i = 0; i < 4; i++)
                    t[i] = (c & 7) == 0   ? a[i] + b[i]
                           : (c & 7) == 1 ? a[i] - b[i]
                                          : m2(a[i], (c & 7) == 2 ? b[i] : b[bs]);
                v = pack(t);
            } else if (op == 25) {
                for (int i = 0; i < 4; i++)
                    t[i] = m2(a[i], b[i]) + g[i];
                v = pack(t);
            } else if (op == 28)
                v = ((A + B) & 0xffff) | ((A >> 16) + (B >> 16)) << 16;
            else
                ok = 0;
            if (ok) {
                N[d] = v;
                out = ins < 0 ? v : (v >> 8 * ins & 255) * 0x01010101u;
            } else
                out = A | 0xff000000u;
        } else { /* format 1 */
            int A = (int)(h >> 9 & 3), Ci = (int)(h >> 11 & 7), j = (int)(h >> 14 & 3), md = (int)(h >> 16 & 7),
                cop = (int)(h >> 2 & 7), aop = (int)(h & 3), bn = (int)(h >> 5 & 15), c[4];
            for (int i = 0; i < 3; i++) {
                int a = r[A][i], q2 = r[Ci][i], b;
                switch (md) {
                case 0:
                    b = r[j][i];
                    break;
                case 1:
                    b = r[j][3];
                    break;
                case 2:
                    b = 255 - r[j][i];
                    break;
                case 3:
                    b = 255 - r[j][3];
                    break;
                case 4:
                    b = r[4 + j][i];
                    break;
                case 5:
                    b = r[4 + j][3];
                    break;
                case 6:
                    b = j < 3 ? r[3][j] : r[3][(i + 1) % 3];
                    break;
                default:
                    b = j == 0 ? r[3][(i + 2) % 3] : j == 1 ? 255 : 0;
                }

                switch (cop) {
                case 1:
                    c[i] = m1(a, b) + q2;
                    break;
                case 2:
                    c[i] = b;
                    break;
                case 3:
                    c[i] = b + q2;
                    break;
                case 5:
                    c[i] = m1(a, b) - q2;
                    break;
                case 6:
                    c[i] = b > q2 ? b : q2;
                    break;
                case 7:
                    c[i] = b < q2 ? b : q2;
                    break;
                default:
                    c[i] = a;
                }
            }

            int b = bn < 4     ? r[bn][3]
                    : bn < 8   ? 255 - r[bn - 4][3]
                    : bn < 11  ? r[0][10 - bn]
                    : bn < 14  ? r[4 + bn - 11][3]
                    : bn == 14 ? 255
                               : 0;
            int a = r[h >> 19 & 3][3], q2 = r[h >> 21 & 7][3];
            c[3] = aop == 0 ? a : aop == 1 ? b : aop == 2 ? m1(a, b) + q2 : m1(b, q2);
            out = pack(c);
            if (cop & 3)
                for (int i = 0; i < 3; i++)
                    if (!(lo >> (9 + i) & 1))
                        N[d] = (N[d] & ~(255u << 8 * i)) | (out & 255u << 8 * i);
            if (aop) {
                int e = (int)(h >> 26 & 3);
                N[e] = (N[e] & 0xffffff) | (out & 0xff000000u);
            }
        }

        uint32_t cs = lo >> 12 & 31, co = lo >> 3 & 1 ? SRC(cs) : pos;
        int unit = (int)(lo >> 7 & 3), a0 = r[0][3];
        if (on && op3 == 3 && sub) {
            int x = s16(co & 0xfff0), y = s16(co >> 16 & 0xfff0);
            switch (sub) {
            case 1:
                x += 16;
                break;
            case 2:
                y += 16;
                break;
            case 3:
                x -= 16;
                break;
            case 4:
                y -= 16;
                break;
            case 5:
                y >>= 1;
                break;
            case 6:
                x >>= 1;
                y >>= 1;
                break;
            case 7:
                x >>= 1;
                break;
            }

            N[1] = (uint32_t)(y & 0xffff) << 16 | (uint32_t)(x & 0xffff);
        }

        if (on
            && (op3 == 3
                || (op3 == 1
                    && !((sub == 1 && a0 == 255) || (sub == 2 && a0 == 0) || (sub == 3 && (a0 == 0 || a0 == 255))))))
            N[lo >> 27 & 3] = sample(unit, co);
        if (!keep)
            return;
        if (on && op3 == 2) {
            int own = lo >> 3 & 1;
            output(unit, own ? s16(co) >> 4 : px, own ? s16(co >> 16) >> 4 : py, out, w, !own);
        }

        memcpy(R, N, 16);
        if (h >> 31) {
            if (on && op3 == 3) {
                fail("last word of a program with [2:0] = 3");
                st.hang = 1;
            }

            return;
        }
    }
}

/* ------------------------------------------------------------------ rasteriser */
static int clip_x0, clip_y0, clip_x1, clip_y1;

typedef struct pt_s {
    float x, y;
} pt;

static uint32_t coord(int x, int y) {
    const uint32_t* m = reg + 0x160 / 4;
    double h = reg[0x118 / 4] >> 29 & 1 ? 0 : .5, X = x + h, Y = y + h, u, v, w;
    if (reg[0x118 / 4] >> 28 & 1) {
        u = X + f32(m[2]);
        v = Y + f32(m[5]);
        w = 1;
    } else {
        u = (double)f32(m[0]) * X + (double)f32(m[1]) * Y + f32(m[2]);
        v = (double)f32(m[3]) * X + (double)f32(m[4]) * Y + f32(m[5]);
        w = (double)f32(m[6]) * X + (double)f32(m[7]) * Y + f32(m[8]);
    }

    if (w == 0)
        return 0;

    u /= w;
    v /= w;
    double a = floor(u * 16 + 1e-4), b = floor(v * 16 + 1e-4);
    if (a > 32767)
        a = 32767;
    if (a < -32768)
        a = -32768;
    if (b > 32767)
        b = 32767;
    if (b < -32768)
        b = -32768;

    return (uint32_t)((int)b & 0xffff) << 16 | (uint32_t)((int)a & 0xffff);
}

static int gx0, gy0; /* first corner after clipping: origin of the gradient */

static uint32_t gradient(int x, int y) {
    int c[4];
    for (int i = 0; i < 4; i++) {
        int32_t dx = (int32_t)reg[(0x1a0 + 8 * i) / 4] >> 6, dy = (int32_t)reg[(0x1a4 + 8 * i) / 4] >> 6,
                s = (int32_t)reg[(0x1c0 + 4 * i) / 4] >> 6;
        int64_t v = (int64_t)s + (int64_t)dx * (x - gx0) + (int64_t)dy * (y - gy0);
        c[i] = c8((int)(v >> 10));
    }

    return pack(c);
}

static void pixel(int x, int y, int n16, int second) /* n16: covered samples of 16 */
{
    if (x < clip_x0 || y < clip_y0 || x >= clip_x1 || y >= clip_y1 || !n16)
        return;
    if (chip == PGX_SIM_U5G9
        && (x < s16(reg[0x158 / 4]) || y < s16(reg[0x158 / 4] >> 16) || x >= s16(reg[0x15c / 4])
            || y >= s16(reg[0x15c / 4] >> 16)))
        return;

    int cov = 8, w = n16;
    if (chip == PGX_SIM_U5G9) {
        cov = (n16 + 1) / 2;
        w = cov == 8 ? 16 : 2 * cov + 1;
        if (reg[0x1d0 / 4] >> 16 & 1)
            w = 16;
    }

    uint32_t cmd = reg[0x100 / 4];
    st.pixels++;
    program(chip == PGX_SIM_U5G9 && second ? reg[0x1e0 / 4] : reg[0x11c / 4], x, y, coord(x, y),
            cmd >> 27 & 1 ? gradient(x, y) : reg[0x12c / 4], w, cov);
}

/* exact for 16.16 coordinates: the result must not depend on the corner at which a shape begins */
static double cross(pt a, pt b, double x, double y) {
    return ((double)b.x - a.x) * (y - a.y) - ((double)b.y - a.y) * (x - a.x);
}

static void polygon(const pt* p, int n, int aa, int second) {
    double a = 0;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    for (int i = 0; i < n; i++) {
        pt q = p[(i + 1) % n];
        a += (double)p[i].x * q.y - (double)q.x * p[i].y;
        x0 = fminf(x0, p[i].x);
        x1 = fmaxf(x1, p[i].x);
        y0 = fminf(y0, p[i].y);
        y1 = fmaxf(y1, p[i].y);
    }

    if (a == 0 || x0 != x0)
        return;

    float s = a > 0 ? 1.f : -1.f;
    int bx0 = (int)floorf(fmaxf(x0, (float)clip_x0)), by0 = (int)floorf(fmaxf(y0, (float)clip_y0)),
        bx1 = (int)ceilf(fminf(x1, (float)clip_x1)), by1 = (int)ceilf(fminf(y1, (float)clip_y1));
    int top = 0; /* the gradient starts at the pixel of the top vertex, moved into the clip rectangle (M5) */
    for (int i = 1; i < n; i++)
        if (p[i].y < p[top].y || (p[i].y == p[top].y && p[i].x < p[top].x))
            top = i;
    gx0 = (int)floorf(p[top].x);
    gy0 = (int)floorf(p[top].y);
    if (gx0 < clip_x0)
        gx0 = clip_x0;
    if (gy0 < clip_y0)
        gy0 = clip_y0;
    if (second < 0)
        second = a > 0; /* clockwise on the screen */
    for (int y = by0; y < by1; y++)
        for (int x = bx0; x < bx1; x++) {
            int cnt = 0;
            for (int k = 0; k < 16; k++) {
                float sx = (float)x + ((float)(k & 3) + .5f) / 4, sy = (float)y + ((float)(k >> 2) + .5f) / 4;
                int in = 1;
                for (int i = 0; i < n && in; i++) {
                    /* edge 0..3 = DRAW_CMD bits 26..23; the last edge of a triangle: 24 or 23 */
                    int sm = aa >> (3 - i) & 1 || (n == 3 && i == 2 && aa & 1);
                    double e = s * cross(p[i], p[(i + 1) % n], sm ? sx : (float)x + .5f, sm ? sy : (float)y + .5f);
                    pt d = {p[(i + 1) % n].x - p[i].x, p[(i + 1) % n].y - p[i].y};
                    if (e < 0 || (e == 0 && !(s * d.y < 0 || (d.y == 0 && s * d.x > 0))))
                        in = 0;
                }

                cnt += in;
            }

            pixel(x, y, cnt, second);
        }
}

static void line(pt a, pt b, int aa) {
    if (aa) {
        float dx = b.x - a.x, dy = b.y - a.y, l = hypotf(dx, dy) * 2;
        if (l == 0)
            return;

        pt q[4] = {{a.x - dy / l, a.y + dx / l},
                   {a.x + dy / l, a.y - dx / l},
                   {b.x + dy / l, b.y - dx / l},
                   {b.x - dy / l, b.y + dx / l}};
        polygon(q, 4, 15, 0);
        return;
    }

    int x0 = (int)floorf(a.x), y0 = (int)floorf(a.y), x1 = (int)floorf(b.x), y1 = (int)floorf(b.y), dx = abs(x1 - x0),
        dy = -abs(y1 - y0), e = dx + dy;
    const int second = y1 < y0 || (y1 == y0 && x1 < x0);
    gx0 = second ? x1 : x0;
    gy0 = second ? y1 : y0;
    if (gx0 < clip_x0)
        gx0 = clip_x0;
    if (gy0 < clip_y0)
        gy0 = clip_y0;
    for (;;) {
        pixel(x0, y0, 16, 0);
        if (x0 == x1 && y0 == y1)
            break;

        int e2 = 2 * e;
        if (e2 >= dy) {
            e += dy;
            x0 += x1 > x0 ? 1 : -1;
        }

        if (e2 <= dx) {
            e += dx;
            y0 += y1 > y0 ? 1 : -1;
        }
    }
}

static void draw(uint32_t cmd) {
    pt v[4], fan = {(float)(int32_t)reg[0x10c / 4] / 65536, (float)(int32_t)reg[0x128 / 4] / 65536};
    int aa = (int)(cmd >> 23 & 15), k = (int)(cmd & 15);
    clip_x0 = s16(reg[0x110 / 4]);
    clip_y0 = s16(reg[0x110 / 4] >> 16);
    clip_x1 = s16(reg[0x114 / 4]);
    clip_y1 = s16(reg[0x114 / 4] >> 16);
    for (int i = 0; i < 4; i++) {
        v[i].x = (float)(int32_t)reg[(0x120 + 16 * i) / 4] / 65536;
        v[i].y = (float)(int32_t)reg[(0x124 + 16 * i) / 4] / 65536;
    }

    if (chip == PGX_SIM_U5G9 && !(reg[0x388 / 4] & 1))
        for (int i = 0; i < 5; i++) {
            pt* q = i < 4 ? v + i : &fan;
            const uint32_t* m = reg + 0x360 / 4;
            float x = q->x, y = q->y, w = f32(m[6]) * x + f32(m[7]) * y + f32(m[8]);
            q->x = (f32(m[0]) * x + f32(m[1]) * y + f32(m[2])) / w;
            q->y = (f32(m[3]) * x + f32(m[4]) * y + f32(m[5])) / w;
        }
    st.draws++;
    /* measured: independent of the direction */
    if (((k == 4 || k == 5) && cmd >> 28 & 1) || (k == 2 && cmd >> 29 & 1))
        return;
    if (k > 5 && chip != PGX_SIM_U5G9) {
        fail("draw command %d needs the vector unit", k);
        return;
    }

    switch (k) {
    case 1:
    case 10:
        line(v[0], v[1], aa);
        return;
    case 2: {
        int x0 = (int)floorf(v[0].x), y0 = (int)floorf(v[0].y), x1 = (int)floorf(v[1].x), y1 = (int)floorf(v[1].y);
        if (x0 < clip_x0)
            x0 = clip_x0;
        if (y0 < clip_y0)
            y0 = clip_y0;
        if (x1 > clip_x1)
            x1 = clip_x1;
        if (y1 > clip_y1)
            y1 = clip_y1;
        gx0 = x0;
        gy0 = y0;
        for (int y = y0; y < y1; y++)
            for (int x = x0; x < x1; x++)
                pixel(x, y, 16, 0);
        return;
    }
    case 4:
        polygon(v, 3, aa, -1);
        return;
    case 5:
        polygon(v, 4, aa, -1);
        return;
    case 11: {
        pt t[3] = {v[0], v[1], fan};
        polygon(t, 3, aa & 8, -1);
        return;
    }
    case 6:
    case 7:
    case 8:
    case 9: {
        int cubic = k & 1, n = 24;
        pt a = v[0];
        for (int i = 1; i <= n; i++) {
            float t = (float)i / (float)n, u = 1 - t, c[4] = {u * u, 2 * u * t, t * t, 0};
            if (cubic) {
                c[0] = u * u * u;
                c[1] = 3 * u * u * t;
                c[2] = 3 * u * t * t;
                c[3] = t * t * t;
            }

            pt b = {0, 0};
            for (int j = 0; j < 4; j++) {
                b.x += c[j] * v[j].x;
                b.y += c[j] * v[j].y;
            }

            if (k < 8) {
                pt q[3] = {a, b, fan};
                polygon(q, 3, aa & 8, -1);
            } else
                line(a, b, aa);
            a = b;
        }

        return;
    }
    default:
        fail("draw command %d draws nothing", k);
    }
}

/* ------------------------------------------------------------------ registers and command processor */
int pgx_sim_keep_matrix; /* for tests: 1 = leave out the side effect of MM02 */
/* which bits have ever been written as 1 and as 0, and how often: ones, zeros, count for each register */
static uint32_t seen[1024][3];

const uint32_t* pgx_sim_seen(void) {
    return seen[0];
}

/* Float vertex as 16.16: cut off, not rounded (measured) */
static int32_t from_float(uint32_t v) {
    return (int32_t)fmaxf(-2147483648.0f, fminf(f32(v) * 65536, 2147483520.0f));
}

static void write_reg(uint32_t r, uint32_t v) {
    uint32_t* const record = seen[(r & 0xfffu) / 4];
    record[0] |= v;
    record[1] |= ~v;
    record[2]++;

    static uint32_t last;
    uint32_t before = last;
    last = r;
    r &= 0xffc;
    written[r / 4 / 32] |= 1u << (r / 4 % 32);
    st.writes++;
    switch (r) {
    case 0x0c4:
        imem_adr = v;
        return;
    case 0x0c8:
        imem_lo = v;
        return;
    case 0x0cc: {
        uint32_t i = imem_adr++ % (uint32_t)imem_n;
        imem[i] = (uint64_t)v << 32 | imem_lo;
        loaded |= 1u << i;
        return;
    }
    case 0x100:
        if (!st.hang)
            draw(reg[0x100 / 4] = v);
        return;

    /* shared storage with the vertices */
    case 0x104:
        reg[0x120 / 4] = v << 16;
        reg[0x124 / 4] = v & 0xffff0000u;
        break;
    case 0x108:
        reg[0x130 / 4] = v << 16;
        reg[0x134 / 4] = v & 0xffff0000u;
        break;
    case 0x1ec:
    case 0x1f0:
    case 0x1f4:
    case 0x1dc:
        return;

    /* sets both (measured) */
    case 0x11c:
        reg[0x1e0 / 4] = v;
        written[(0x1e0 / 4) / 32] |= 1u << (0x1e0 / 4) % 32;
        break;
    case 0x160:
        reg[0x118 / 4] &= ~(1u << 28);
        break;  /* measured, as the following */
    case 0x168: /* directly behind 0x174: resets the rest of the matrix, translation only */
        if (before != 0x174 || pgx_sim_keep_matrix)
            break;

        for (int i = 0; i < 9; i++)
            if (i != 5)
                reg[0x160 / 4 + i] = i % 4 ? 0 : 0x3f800000u;
        reg[0x118 / 4] |= 1u << 28;
        break;
    case 0x4d0:
        fail("write to 0x4d0");
        return;
    case 0x0f8:
        if (v)
            st.irqs++;
        break;
    }

    if (chip == PGX_SIM_U5G9 && r >= 0x320 && r < 0x360 && (r & 12) != 12) {
        int32_t q = from_float(v);
        if ((r & 15) == 8) {
            reg[0x10c / 4] = (uint32_t)q;
            return;
        }

        reg[(r - 0x200) / 4] = (uint32_t)q;
        return;
    }

    if (chip == PGX_SIM_U5G9 && (r == 0x32c)) {
        reg[0x128 / 4] = (uint32_t)from_float(v);
        return;
    }

    if (chip != PGX_SIM_U5G9 && (r == 0x158 || r == 0x15c || r == 0x1e0 || (r >= 0x320 && r < 0x384)))
        return;

    reg[r / 4] = v;
}

static int run_list(uint32_t adr, uint32_t n, int depth) /* 0 = go on, 1 = all lists ended */
{
    uint32_t next = 0;
    if (depth > 8) {
        fail("lists nested too deeply");
        st.hang = 1;
        return 1;
    }

    if (adr & 7) {
        fail("list at 0x%08x is not aligned to 8 bytes", (unsigned)adr);
    }

    for (uint32_t i = 0; i + 1 < n && !st.hang; i += 2) {
        uint8_t* p = mem(adr + 4 * i, 8, "command list");
        if (!p) {
            st.hang = 1;
            return 1;
        }

        uint32_t w = rd(p, 4), v = rd(p + 4, 4), r = w & 0xffff;
        st.list_words += 2;
        if (++st.commands > 40000000) {
            fail("list does not end");
            st.hang = 1;
            return 1;
        }

        if (w & 0x80000)
            return 1;
        if (w & 0x40000)
            return 0;
        if (r >= 0x1000 && !(w & 0x10000)) {
            fail("command word 0x%08x at 0x%08x", (unsigned)w, (unsigned)(adr + 4 * i));
            st.hang = 1;
            return 1;
        }

        if (r == 0x0f0 && !(w & 0x10000)) {
            next = v;
            continue;
        }

        if (r == 0x0f4) {
            if (w & 0x10000) {
                fail("CMDSIZE with bit 16 hangs");
                st.hang = 1;
                return 1;
            }

            if (!next) {
                fail("jump without address");
                st.hang = 1;
                return 1;
            }

            if (!v) {
                fail("jump or call with length 0");
                st.hang = 1;
                return 1;
            }

            if (w & 0x20000) {
                if (run_list(next, v, depth + 1))
                    return 1;
            } else {
                adr = next;
                n = v;
                i = (uint32_t)-2;
            }

            next = 0;
            continue;
        }

        if (w & 0x10000)
            continue;

        write_reg(r, v);
    }

    return 0;
}

static void run_ring(uint32_t stop) {
    for (int k = 0; ring != stop && !st.hang; k++) {
        uint8_t* p = mem(ring, 8, "ring");
        if (!p || k > 100000) {
            fail("ring runs away, at 0x%08x, stop 0x%08x", (unsigned)ring, (unsigned)stop);
            st.hang = 1;
            return;
        }

        uint32_t w = rd(p, 4), v = rd(p + 4, 4);
        ring += 8;
        if ((w & 0xffff) == 0x0f0) {
            reg[0x0f0 / 4] = v;
            continue;
        }

        if ((w & 0xffff) == 0x0f4) {
            if (w & 0x20000) {
                if ((ring - 16) & 15) {
                    fail("job at 0x%08x is not aligned to 16 bytes", (unsigned)(ring - 16));
                    st.hang = 1;
                    return;
                }

                if (!v) {
                    fail("job with length 0");
                    st.hang = 1;
                    return;
                }

                st.jobs++;
                run_list(reg[0x0f0 / 4], v, 0);
            } else
                ring = reg[0x0f0 / 4];
            continue;
        }

        if (!(w & 0x10000))
            write_reg(w & 0xfff, v);
    }
}

void pgx_sim_reset(int c, pgx_sim_mem_fn f) {
    memset(reg, 0, sizeof reg);
    memset(imem, 0, sizeof imem);
    memset(written, 0, sizeof written);
    memset(&st, 0, sizeof st);
    chip = c;
    mem_fn = f;
    loaded = 0;
    imem_n = c == PGX_SIM_U5G9 ? 32 : 16;
    imem_adr = 0;
    ring = 0;
    reg[0x1ec / 4] = 0x86362000;
    reg[0x1f0 / 4] = c == PGX_SIM_U5G9 ? 0x74010104 : 0xf4010104;
    reg[0x1f4 / 4] = c == PGX_SIM_U5G9 ? 0x3e3 : 0x23;
    reg[0x1dc / 4] = c == PGX_SIM_U5G9 ? 0x00210011 : 0x00010009;
    reg[0x4d0 / 4] = 0xfff;
    reg[0x98 / 4] = 0xffffffffu;
    if (c == PGX_SIM_U5G9) {
        reg[0x15c / 4] = 0x7fff7fff;
        reg[0x388 / 4] = 1;
        reg[0x360 / 4] = reg[0x370 / 4] = reg[0x380 / 4] = 0x3f800000;
        reg[0x4d4 / 4] = 0x8000;
    }
}

void pgx_sim_write(uint32_t r, uint32_t v) {
    if (r == 0x0ec) {
        if ((v & 6) == 6)
            ring = v & ~7u;
        else
            run_ring(v & ~7u);
        return;
    }

    if (r == 0x0f0) {
        ring = v;
        reg[r / 4] = v;
        return;
    }

    write_reg(r, v);
}

uint32_t pgx_sim_read(uint32_t r) {
    return reg[(r & 0xffc) / 4];
}

void pgx_sim_run(uint32_t adr, uint32_t words) {
    run_list(adr, words, 0);
}
