/* Shared by the source files of picogfx; not part of the interface. */
#ifndef PGX_INTERNAL_H
#define PGX_INTERNAL_H
#undef PGX_NEMA_NAMES                   /* inside the library everything has its own name */
#include "pgx.h"
#include "pgx_regs.h"
#include <math.h>
#include <string.h>

#ifndef PGX_THREAD_LOCAL
#define PGX_THREAD_LOCAL                /* e.g. _Thread_local, if several threads build command lists */
#endif
#ifndef PGX_FAST                        /* functions that write commands; e.g. place them in fast memory */
#define PGX_FAST
#endif

#define PGX_CL_EXPANDABLE 2u            /* pgx_cmdlist_t.flags */
#define PGX_CL_CIRCULAR   4u
#define PGX_CL_OWNED      8u            /* the structure was allocated by the library */

typedef struct { uint32_t lo, hi; } pgx_word;           /* program word */

typedef struct {
    uint32_t base, format, mode;
    int      w, h, stride;
} pgx_i_tex;

#define PGX_SHADOW 0x210u               /* registers below are remembered, if pgx_i_filtered() says so */
#define PGX_LOST_BLEND 1u               /* the library has overwritten state that belongs to the user */
#define PGX_LOST_TEX(n) (2u << (n))
#define PGX_LOST_CONST 32u
#define PGX_LOST_CLIP 64u
#define PGX_LOST_COLOR 128u
#define PGX_LOST_GRAD 256u

typedef struct {
    pgx_cmdlist_t *root, *cl;           /* bound list; the piece of it that is being written */
    uint32_t  shadow[PGX_SHADOW / 4];
    uint32_t  known[PGX_SHADOW / 128 + 1];
    pgx_word  imem[32];
    uint32_t  imem_known;
    int       imem_next;

    uint32_t  lost;
    pgx_i_tex tex[4];
    uint32_t  tex_color;
    int       fg;                       /* source of images: 0..3, -1 = none */
    pgx_word  prog[32];                 /* the user's blend mode or own program */
    int       prog_n;
    uint32_t  prog_ptr, rop, prog_const0;     /* prog_const0: 1 = C0 must be 0, 2 = C0 is constant[0] */
    uint32_t  constant[4];
    uint32_t  rop_color, color;
    int       clip[4];                  /* x0, y0, x1, y1 */
    uint32_t  aa, cull;
    int       gradient;
    float     grad[3][4];               /* start, dx, dy */
    float     tri[6];                   /* vertices set one by one */
    int       overdraw;
    int       clips[8][4], clip_n;      /* pgx_clip_push(); up to here state of the user, beginning at "lost" */
    uint32_t  epoch;                    /* grows whenever a list begins or is bound */
} pgx_i_context;

typedef struct {
    pgx_ringbuffer_t *rb;
    int       slots;                    /* jobs that fit into the ring */
    uint32_t  config, configh;
    int       words;                    /* program words */
    bool      vg, radial, ready;
} pgx_i_device;

extern PGX_THREAD_LOCAL pgx_i_context pgx_i;
extern pgx_i_device pgx_i_dev;

void      pgx_i_error(uint32_t e);
void      pgx_i_forget(void);                                   /* the contents of the registers are unknown from here on */
uint32_t *pgx_i_more(int words);
void      pgx_i_poly(const float *v, int n, uint32_t cmd);      /* n corners and DRAW_CMD, nothing else */
void      pgx_i_cmd(uint32_t reg, uint32_t value);              /* always written */
void      pgx_i_set(uint32_t reg, uint32_t value);              /* left out if the register holds the value already */
int       pgx_i_done(int32_t id);
void      pgx_i_close(pgx_cmdlist_t *cl);                       /* finish the lengths of a grown list */
void      pgx_i_factor(uint32_t f, int s, int d, int *colour, int *alpha);      /* pgx_state.c */
int       pgx_i_program(const pgx_word *w, int n);              /* load if necessary, returns the address */
void      pgx_i_code(uint32_t ptr);                             /* CODEPTR, both of them if there are two */
void      pgx_i_restore(uint32_t what);                         /* give back state in "lost" */
void      pgx_i_tex_regs(int unit, const pgx_i_tex *t);
void      pgx_i_draw(uint32_t cmd);                             /* restore, gradient, DRAW_CMD */
void      pgx_i_matrix(const float m[9]);
void      pgx_i_rect(int x0, int y0, int x1, int y1);           /* x1, y1 exclusive */
void      pgx_i_quad(const float *v, uint32_t aa);              /* 8 values */
void      pgx_i_tri(const float *v, uint32_t aa);               /* 6 values */
void      pgx_i_round_shape(float x0, float y0, float x1, float y1, float r, int smooth);
int       pgx_i_utf8(const char **s);                           /* next character, 0 at the end */
void     *pgx_i_alloc(size_t n);                                /* zeroed */

/* --- program words, HARDWARE.md 5.2 to 5.5 */
#define LO_IDLE         0x000c0000u
#define LO_OUT          0x000c0002u
#define LO_READ_XY(t, d) (0x000c0001u | (uint32_t)(t) << 7 | (uint32_t)(d) << 27)               /* rd = TEXt[pixel] */
#define LO_READ_R(t, r, d) (LO_READ_XY(t, d) | 8u | (uint32_t)(r) << 12)                        /* rd = TEXt[rr] */
#define HI_END          0x80000000u
/* colour and alpha operation; operands as numbered in 5.3 */
#define HI(cop, ca, cb, cbm, cc, cd, aop, aa, ab, ac, ad) ((uint32_t)(aop) | (uint32_t)(cop) << 2 | (uint32_t)(ab) << 5 | \
    (uint32_t)(ca) << 9 | (uint32_t)(cc) << 11 | (uint32_t)(cb) << 14 | (uint32_t)(cbm) << 16 | (uint32_t)(aa) << 19 | \
    (uint32_t)(ac) << 21 | (uint32_t)(cd) << 24 | (uint32_t)(ad) << 26)
#define HI_R0           0x00000009u                             /* r0, for output */

#define CODE(start) (0x141f0000u | (uint32_t)(start))
#define CODE_PRELOAD(t, pixel, d) (0x8000u | (uint32_t)((t) == 1 ? 0 : (t) == 0 ? 1 : (t)) << 10 | ((pixel) ? 0x1000u : 0u) | (uint32_t)(d) << 13)

static inline uint32_t pgx_i_bits(float f) { union { float f; uint32_t u; } v; v.f = f; return v.u; }
static inline uint32_t pgx_i_yx(int x, int y) { return ((uint32_t)y & 0xffffu) << 16 | ((uint32_t)x & 0xffffu); }
#define PGX_CL_TAIL 4                   /* words a grown list needs for the jump to its next piece */
/* contiguous space, not yet taken; 0 = list full */
static inline uint32_t *pgx_i_room(int words)
{
    const pgx_cmdlist_t *cl = pgx_i.cl;
    return cl && cl->offset + words + PGX_CL_TAIL <= cl->size ? (uint32_t *)cl->bo.base_virt + cl->offset : pgx_i_more(words);
}
static inline int pgx_i_floor(float f) { int i = (int)f; return i - ((float)i > f); }
static inline int pgx_i_ceil(float f) { int i = (int)f; return i + ((float)i < f); }
static inline int pgx_i_round(float f) { return pgx_i_floor(f + 0.5f); }
/* pgx_f2fx() for coordinates; negative ones may be one step (1/65536) larger */
static inline uint32_t pgx_i_fx(float f)
{
#if defined(__GNUC__) && defined(__thumb2__) && defined(__ARM_FP) && __ARM_FP & 4 && !defined(__SOFTFP__)
    f += 1.0f / 131072;
    __asm("vcvt.s32.f32 %0, %0, #16" : "+t"(f));               /* saturates */
    return pgx_i_bits(f);
#else
    if (!(f > -32767.0f && f < 32767.0f)) return (uint32_t)pgx_f2fx(f);
    return (uint32_t)(int32_t)(f * 65536.0f + (f < 0 ? -0.5f : 0.5f));
#endif
}
static inline int pgx_i_min(int a, int b) { return a < b ? a : b; }
static inline int pgx_i_max(int a, int b) { return a > b ? a : b; }
static inline float pgx_i_len(float x, float y) { return sqrtf(x * x + y * y); }
static inline float pgx_i_minf(float a, float b) { return a < b ? a : b; }
static inline float pgx_i_maxf(float a, float b) { return a > b ? a : b; }
#endif
