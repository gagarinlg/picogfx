/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Shared by the source files of picogfx; not part of the interface. */
#ifndef PGX_INTERNAL_H
#define PGX_INTERNAL_H
#undef PGX_NEMA_NAMES /* inside the library everything has its own name */
#include "pgx_ext.h"
#include "pgx_regs.h"
#include <math.h>
#include <string.h>

#if PGX_GPU != PGX_GPU_AUTO && (PGX_GPU & ~PGX_GPU_U5G || !(PGX_GPU & PGX_GPU_KNOWN))
#error "PGX_GPU has to be PGX_GPU_AUTO, PGX_GPU_H7RS, PGX_GPU_U5G or PGX_GPU_KNOWN with features"
#endif
#ifndef PGX_THREAD_LOCAL
#define PGX_THREAD_LOCAL /* e.g. _Thread_local, if several threads build command lists */
#endif
#ifndef PGX_FAST /* functions that write commands; e.g. place them in fast memory */
#define PGX_FAST
#endif

#define PGX_CL_EXPANDABLE 2u /* pgx_cmdlist_t.flags */
#define PGX_CL_CIRCULAR   4u
#define PGX_CL_OWNED      8u  /* the structure was allocated by the library */
#define PGX_CL_PREALLOC   16u /* in memory of the user */
#define PGX_CL_FULL       32u /* something did not fit; closed until the next rewind */
#define PGX_CL_BENT       64u /* begins without counting on 0, 0, 1 in the last row of the matrix */

typedef struct pgx_word_s {
    uint32_t lo, hi;
} pgx_word; /* program word */

typedef struct pgx_i_tex_s {
    uint32_t base, format, mode;
    int w, h, stride;
} pgx_i_tex;

#define PGX_SHADOW           0x210u /* registers below are remembered, if pgx_i_filtered() says so */
#define PGX_LOST_BLEND       1u     /* the library has overwritten state that belongs to the user */
#define PGX_LOST_TEX(n)      (2u << (n))
#define PGX_LOST_CONST       32u
#define PGX_LOST_CLIP        64u
#define PGX_LOST_COLOR       128u
#define PGX_LOST_GRAD_START  256u
#define PGX_LOST_GRAD        768u /* and the steps */
#define PGX_LOST_ALL         1023u
#define PGX_LOST_ROW         1024u /* last row of the matrix; only if no other matrix has been set since */
#define PGX_LOST_VERTEX_MODE 2048u /* the matrix of the vertices is still on */
#define PGX_RAW_CODE         4u    /* in prog_const0: the program was chosen with a raw command, it is not prog[] */

#define PGX_LEFT_BLEND 0x10000u /* no bit of a blend mode */

typedef struct pgx_i_context_s {
    pgx_cmdlist_t *root, *cl; /* bound list; the piece of it that is being written */
    uint32_t shadow[PGX_SHADOW / 4];
    uint32_t known[PGX_SHADOW / 128 + 1];
    pgx_word imem[32];
    uint32_t imem_known;
    int imem_next, imem_last; /* where the next program goes, where the last one that was asked for begins */
    bool no_plain;            /* a program of full length has overwritten the resident word */
    bool bent;                /* the last row of the matrix is not 0, 0, 1 */
    bool row_kept;            /* "row" is that of the matrix which the submitted lists have left */
    bool blend_since;         /* a blend mode with texture has been set after the last translation */
    bool keep_state;          /* pgx_keep_state() */
    bool compressed;          /* there has been a target whose blocks have to be drawn as a whole, for good */
    bool matrix_off; /* a fill has switched the whole matrix to translation only, or a command of the user may have */

    uint32_t lost;
    uint32_t left;       /* lost as well, but like in the original library only given back with the next blend mode */
    uint32_t left_blend; /* PGX_LEFT_BLEND | the mode that the original library leaves, instead of that of the user */
    pgx_i_tex tex[4];
    uint32_t tex_color;
    int fg;            /* source of images: 0..3, -1 = none */
    pgx_word prog[32]; /* the user's blend mode or own program */
    int prog_n;
    uint32_t prog_ptr, rop, prog_const0; /* prog_const0: 1 = C0 must be 0, 2 = C0 is constant[0] */
    uint32_t constant[4];
    uint32_t rop_color, color, dst_key;
    uint32_t row[3];            /* last row of the matrix, for PGX_LOST_ROW */
    int clip[4];                /* x0, y0, x1, y1 */
    uint32_t aa, flags, hidden; /* flags: or-ed into every draw command, for culling and gradients; hidden: direction
                                   that is not drawn */
    int gradient;
    float grad[3][4]; /* start, dx, dy; only valid after pgx_i_grad_ready() */
    int grad_fx[3][4];
    bool grad_is_fx; /* the values are in grad_fx[], not yet in grad[] */
    float tri[6];    /* the last triangle */
    int overdraw;
    bool temp_clip; /* the GPU has another rectangle than clip[], see pgx_set_clip_temp() */
    bool composed;  /* a shape of several parts is being drawn; its gradient begins at ox, oy */
    int ox, oy;
    int clips[8][4], clip_n; /* pgx_clip_push(); up to here state of the user, beginning at "lost" */
    uint32_t epoch;          /* grows whenever a list begins or is bound */

    /* Programs that the user has loaded with raw commands. The library puts its own ones elsewhere than the original
       library does, so it may overwrite words that would have stayed there. */
    pgx_word own[32];
    uint32_t own_words, own_gone; /* which words of own[] are valid, and no longer in the program memory */
    uint32_t own_at;              /* the next word of a raw command */
    uint32_t own_ptr;             /* the program of the user that the end of a list has overwritten, or 0 */
} pgx_i_context;

/* Words of a program that are written in one piece: two of these fit into the smallest sector of a circular list. */
#define PGX_I_AT_ONCE 8

typedef struct pgx_i_device_s {
    pgx_ringbuffer_t* rb;
    int next;         /* ring entry after the prepared one, in words */
    int slots;        /* jobs that fit into the ring */
    int32_t seen;     /* number of a job that was done; later ones may be done as well */
    int extra;        /* entries without a number of their own that may still be waiting ... */
    int32_t extra_id; /* ... the last of them after this job */
    uint32_t config, configh;
#if PGX_GPU == PGX_GPU_AUTO
    int words; /* program words */
    bool vg, radial;
#endif
    bool ready;
    const void* bent; /* whose lists have left a matrix with perspective behind, or 0 */
    uint32_t starts;  /* calls of pgx_init(): memory from before the last one is gone */
} pgx_i_device;

extern PGX_THREAD_LOCAL pgx_i_context pgx_i;
extern pgx_i_device pgx_i_dev;

#define PGX_I_TILES     (1u << 30) /* order of the pixels in DRAW_CMD, 7.1 */
#define PGX_I_TILES_2X2 (3u << 30)

/* What the variants of the GPU differ in. With constants the compiler leaves out the code for the other ones. */
#if PGX_GPU == PGX_GPU_AUTO
#define PGX_I_VG     pgx_i_dev.vg
#define PGX_I_RADIAL pgx_i_dev.radial
#define PGX_I_WORDS  pgx_i_dev.words
#else
#define PGX_I_VG     ((PGX_GPU & PGX_GPU_VG) != 0)
#define PGX_I_RADIAL ((PGX_GPU & PGX_GPU_RADIAL) != 0)
#define PGX_I_WORDS  (PGX_GPU & PGX_GPU_32_WORDS ? 32 : 16)
#endif

void pgx_i_error(uint32_t e);
void pgx_i_forget(void); /* the contents of the registers are unknown from here on */
uint32_t* pgx_i_more(int words);
uint32_t* pgx_i_more_state(int words);                   /* no error if there is no list */
void pgx_i_poly(const float* v, int n, uint32_t cmd);    /* n corners and DRAW_CMD, nothing else */
void pgx_i_strip(const float* v, int odd, uint32_t cmd); /* the next quad of a strip */
void pgx_i_clip(int x0, int y0, int x1, int y1);
/* what the registers can hold of a rectangle */
void pgx_i_clip_corners(int c[4], int32_t x, int32_t y, uint32_t w, uint32_t h);
void pgx_i_cmd(uint32_t reg, uint32_t value); /* always written */
/* State that is set while no list is bound goes directly to the GPU, as in the original library. */
void pgx_i_without_list(uint32_t reg, uint32_t value);
/* pgx_i_set(): left out if the register holds the value already */
void pgx_i_set_any(uint32_t reg, uint32_t value);
int pgx_i_done(int32_t id);
void pgx_i_close(pgx_cmdlist_t* cl);                                  /* finish the lengths of a grown list */
void pgx_i_factor(uint32_t f, int s, int d, int* colour, int* alpha); /* pgx_state.c */
/* bring back what every list finds and leaves behind: the resident word, the last row of the matrix */
void pgx_i_settle(void);
void pgx_i_own_gone(void);
void pgx_i_own_back(uint32_t codeptr);
int pgx_i_program(const pgx_word* w, int n);           /* load if necessary, returns the address */
void pgx_i_code(uint32_t ptr);                         /* CODEPTR, both of them if there are two */
void pgx_i_restore(uint32_t what);                     /* give back state in "lost" */
void pgx_i_foreign_blend(uint32_t mode, pgx_tex_t fg); /* without changing the blend mode of the user */
void pgx_i_blend_left(uint32_t mode);
void pgx_i_tex_regs(int unit, const pgx_i_tex* t);

void pgx_i_blend_letters(void);
void pgx_i_scaling(float a, float c, float e, float f);
void pgx_i_scaled_rect(float a, float c, float e, float f, int x0, int y0, int x1, int y1);
void pgx_i_translate(float x, float y);
void pgx_i_grad_ready(void);
void pgx_i_gradient_regs(void);
void pgx_i_gradient(int x, int y);    /* x, y: first pixel of what comes next */
bool pgx_i_compose(float x, float y); /* a shape of several parts begins, x, y: its upper left corner */

/* The library is about to draw on its own, or the user has set a blend mode: nothing is left as it was any more. */
static inline void pgx_i_nothing_left(void) {
    pgx_i.lost |= pgx_i.left;
    pgx_i.left = 0;
}

/* what pgx_i_compose() returned */
static inline void pgx_i_composed(bool begun) {
    if (begun)
        pgx_i.composed = false;
}

/* own drawing: the caller marks as lost what it changes */
void pgx_i_bind_image(int unit, const pgx_image_t* i, uint32_t mode);
void pgx_i_cover(int w, int h); /* one rectangle over the whole target */
bool pgx_i_usable(const pgx_image_t* d, const pgx_image_t* s);
void pgx_i_rect(int x0, int y0, int x1, int y1); /* x1, y1 exclusive */
void pgx_i_image(float tx, float ty, int x0, int y0, int w, int h);
void pgx_i_quad(const float* v, uint32_t aa);                /* 8 values */
void pgx_i_tri(const float* v, uint32_t aa);                 /* 6 values */
void pgx_i_tri_corner(int i, float x, float y, uint32_t aa); /* the last triangle with one corner moved */
float pgx_i_sin_r(float r);                                  /* exact */
float pgx_i_cos_r(float r);
int pgx_i_utf8(const char** s); /* next character, 0 at the end */
/* This bit marks an unusual code of a control character or space: it is looked up in the font, but ends no word. */
#define PGX_I_NO_BREAK 0x40000000u
#define PGX_I_CODE(c)  ((uint32_t)(c) & ~PGX_I_NO_BREAK)
void* pgx_i_alloc(size_t n); /* zeroed */

/* --- program words, HARDWARE.md 5.2 to 5.5 */
#define LO_IDLE            0x000c0000u
#define LO_OUT             0x000c0002u
#define LO_READ_XY(t, d)   (0x000c0001u | (uint32_t)(t) << 7 | (uint32_t)(d) << 27) /* rd = TEXt[pixel] */
#define LO_READ_R(t, r, d) (LO_READ_XY(t, d) | 8u | (uint32_t)(r) << 12)            /* rd = TEXt[rr] */
#define HI_END             0x80000000u
/* colour and alpha operation; operands as numbered in 5.3 */
#define HI(cop, ca, cb, cbm, cc, cd, aop, aa, ab, ac, ad)                                                              \
    ((uint32_t)(aop) | (uint32_t)(cop) << 2 | (uint32_t)(ab) << 5 | (uint32_t)(ca) << 9 | (uint32_t)(cc) << 11         \
     | (uint32_t)(cb) << 14 | (uint32_t)(cbm) << 16 | (uint32_t)(aa) << 19 | (uint32_t)(ac) << 21                      \
     | (uint32_t)(cd) << 24 | (uint32_t)(ad) << 26)
#define HI_R0 0x00000009u /* r0, for output */

/* The most frequent program, r0 to texture 0, is always in the last word: pgx_init() loads it, and no list ends without
   it. */
#define PGX_I_PLAIN    {LO_OUT, HI_END | HI_R0}
#define PGX_I_PLAIN_AT ((uint32_t)PGX_I_WORDS - 1)

#define CODE(start) (0x141f0000u | (uint32_t)(start))
#define CODE_PRELOAD(t, pixel, d)                                                                                      \
    (0x8000u | (uint32_t)((t) == 1 ? 0 : (t) == 0 ? 1 : (t)) << 10 | ((pixel) ? 0x1000u : 0u) | (uint32_t)(d) << 13)

static inline uint32_t pgx_i_bits(float f) {
    union bits_u {
        float f;
        uint32_t u;
    } v;

    v.f = f;

    return v.u;
}

static inline float pgx_i_float(uint32_t u) {
    union bits_u {
        float f;
        uint32_t u;
    } v;

    v.u = u;

    return v.f;
}

static inline uint32_t pgx_i_yx(int x, int y) {
    return ((uint32_t)y & 0xffffu) << 16 | ((uint32_t)x & 0xffffu);
}

#define PGX_CL_TAIL 4 /* words a grown list needs for the jump to its next piece */
#if defined(__GNUC__)
#define PGX_INLINE    static inline __attribute__((always_inline))
#define PGX_RARE      __attribute__((noinline)) /* keeps long branches that are seldom taken out of the short ones */
#define PGX_LIKELY(x) __builtin_expect(!!(x), 1)
/* In one of two short branches: keeps the compiler from calculating both, which costs more than the jump. */
#define PGX_I_BRANCH  __asm__ volatile("")
#else
#define PGX_INLINE static inline
#define PGX_RARE
#define PGX_LIKELY(x) (x)
#define PGX_I_BRANCH  (void)0
#endif
/* contiguous space, not yet taken; 0 = list full */
PGX_INLINE uint32_t* pgx_i_room(int words) {
    const pgx_cmdlist_t* cl = pgx_i.cl;
    return cl && cl->offset + words + PGX_CL_TAIL <= cl->size ? (uint32_t*)cl->bo.base_virt + cl->offset
                                                              : pgx_i_more(words);
}

/* Entries of a palette; the GPU repeats them, as indices of less than 8 bits arrive stretched. */
PGX_INLINE int pgx_i_palette_size(uint32_t format) {
    switch (format) {
    case PGX_L1:
    case PGX_L1LE:
        return 2;
    case PGX_L2:
    case PGX_L2LE:
        return 4;
    case PGX_L4:
    case PGX_L4LE:
        return 16;
    default:
        return 256;
    }
}

void pgx_i_draw(uint32_t cmd); /* restore, gradient, DRAW_CMD */
void pgx_i_matrix(const float m[9]);
void pgx_i_whole_matrix(void); /* only if pgx_i_translated() */

/* The library has set a translation and left out the other elements of the matrix. They are missing as soon as somebody
   else writes matrix registers. */
static inline bool pgx_i_translated(void) {
    return !pgx_i.matrix_off && pgx_i.shadow[PGX_REG_MATMULT / 4] == PGX_MATMULT_TRANSLATE;
}

/* The same for functions that only set state. Without a list they report nothing, like those of the original library;
   drawing functions do. */
PGX_INLINE uint32_t* pgx_i_room_state(int words) {
    const pgx_cmdlist_t* cl = pgx_i.cl;
    return cl && cl->offset + words + PGX_CL_TAIL <= cl->size ? (uint32_t*)cl->bo.base_virt + cl->offset
                                                              : pgx_i_more_state(words);
}

/* Registers whose value stays until the next write. STARTXY, ENDXY and the vertices share storage and are always
   written, the gradient as well, since it was not examined whether drawing changes it. */
PGX_INLINE bool pgx_i_filtered(uint32_t reg) {
    const uint32_t kept = reg < 0x80u    ? 0x0000ffffu /* 0x000..0x03c textures */
                          : reg < 0x100u ? 0
                          : reg < 0x180u ? 0xff0008f0u  /* 0x110..0x11c, DRAW_COLOR, 0x160..0x17c */
                          : reg < 0x200u ? 0xfff00001u  /* 0x180, 0x1d0..0x1fc */
                                         : 0x0000000fu; /* 0x200..0x20c constants */
    return reg < PGX_SHADOW && kept >> (reg / 4 & 31) & 1u;
}

PGX_INLINE void pgx_i_drop(uint32_t reg) {
    pgx_i.known[reg / 128] &= ~(1u << (reg / 4 & 31));
}

/* Note what the registers hold after a write. Some writes have side effects (measured): CODEPTR sets CODEPTR2 as well.
   MM02 may set the rest of the matrix except MM12 to identity and switch to translation only; it depends on the write
   before it. MM00 may switch back. What may have changed counts as unknown, so nothing relies on this. */
PGX_INLINE void pgx_i_note(uint32_t reg, uint32_t value) {
    pgx_i.shadow[reg / 4] = value;
    pgx_i.known[reg / 128] |= 1u << (reg / 4 & 31);
    if (reg != PGX_REG_CODEPTR && reg != PGX_REG_MATRIX(0) && reg != PGX_REG_MATRIX(2))
        return;
    if (reg == PGX_REG_CODEPTR) {
        pgx_i.shadow[PGX_REG_CODEPTR2 / 4] = value;
        pgx_i.known[PGX_REG_CODEPTR2 / 128] |= 1u << (PGX_REG_CODEPTR2 / 4 & 31);
        return;
    }

    bool translate = (pgx_i.shadow[PGX_REG_MATMULT / 4] & PGX_MATMULT_TRANSLATE) != 0;
    if (reg == PGX_REG_MATRIX(0) && translate)
        pgx_i_drop(PGX_REG_MATMULT);
    if (reg == PGX_REG_MATRIX(2)) {
        /* MM00 to MM21 except MM02 and MM12; in one word with */
        pgx_i.known[PGX_REG_MATRIX(0) / 128] &= ~(0xdbu << (PGX_REG_MATRIX(0) / 4 & 31));
        pgx_i_drop(PGX_REG_MATRIX(8)); /* bits 24 to 31, MM22 follows in the next one */
        if (!translate)
            pgx_i_drop(PGX_REG_MATMULT);
    }
}

/* Several writes at once: uint32_t *p = pgx_i_room(words for all of them); if (p) { pgx_i_put(&p, ...); pgx_i_keep(&p,
   ...); pgx_i_end(p); } With a constant register the compiler reduces these to a few instructions. */
PGX_INLINE void pgx_i_put(uint32_t** p, uint32_t reg, uint32_t value) {
    (*p)[0] = reg;
    (*p)[1] = value;
    *p += 2;
}

PGX_INLINE void pgx_i_keep(uint32_t** p, uint32_t reg,
                           uint32_t value) /* only for registers that pgx_i_filtered() accepts */
{
    if (pgx_i.known[reg / 128] >> (reg / 4 & 31) & 1u && pgx_i.shadow[reg / 4] == value)
        return;

    pgx_i_note(reg, value);
    pgx_i_put(p, reg, value);
}

/* The same for many registers in a row that belong to one word of pgx_i.known: that is kept in a variable of the
   caller, as the compiler cannot know that the list does not overwrite it. Not for registers that change others. */
PGX_INLINE void pgx_i_keep_in(uint32_t* known, uint32_t** p, uint32_t reg, uint32_t value) {
    const uint32_t bit = 1u << (reg / 4 & 31);
    if (*known & bit && pgx_i.shadow[reg / 4] == value)
        return;

    pgx_i.shadow[reg / 4] = value;
    *known |= bit;
    pgx_i_put(p, reg, value);
}

/* Both program pointers. Writing CODEPTR sets the other one as well, so that one is only needed if the first was left
   out. others, programs: the words of pgx_i.known with CODEPTR and CODEPTR2, see pgx_i_keep_in(). */
PGX_INLINE void pgx_i_keep_code_in(uint32_t* others, uint32_t* programs, uint32_t** p, uint32_t ptr) {
    const uint32_t bit = 1u << (PGX_REG_CODEPTR / 4 & 31), second = 1u << (PGX_REG_CODEPTR2 / 4 & 31);
    if (!(*others & bit) || pgx_i.shadow[PGX_REG_CODEPTR / 4] != ptr) {
        *others |= bit;
        *programs |= second;
        pgx_i.shadow[PGX_REG_CODEPTR / 4] = ptr;
        pgx_i.shadow[PGX_REG_CODEPTR2 / 4] = ptr;
        pgx_i_put(p, PGX_REG_CODEPTR, ptr);
    } else if (PGX_I_VG && (!(*programs & second) || pgx_i.shadow[PGX_REG_CODEPTR2 / 4] != ptr)) {
        *programs |= second;
        pgx_i.shadow[PGX_REG_CODEPTR2 / 4] = ptr;
        pgx_i_put(p, PGX_REG_CODEPTR2, ptr);
    }
}

PGX_INLINE void pgx_i_keep_code(uint32_t** p, uint32_t ptr) {
    uint32_t others = pgx_i.known[PGX_REG_CODEPTR / 128], programs = pgx_i.known[PGX_REG_CODEPTR2 / 128];
    pgx_i_keep_code_in(&others, &programs, p, ptr);
    pgx_i.known[PGX_REG_CODEPTR / 128] = others;
    pgx_i.known[PGX_REG_CODEPTR2 / 128] = programs;
}

PGX_INLINE void pgx_i_end(const uint32_t* p) {
    pgx_i.cl->offset = (int)(p - (const uint32_t*)pgx_i.cl->bo.base_virt);
}

PGX_INLINE void pgx_i_set_known(uint32_t reg, uint32_t value) {
    if (pgx_i.known[reg / 128] >> (reg / 4 & 31) & 1u && pgx_i.shadow[reg / 4] == value)
        return;

    uint32_t* p = pgx_i_room_state(2); /* a new list may begin here, after which nothing is known */
    if (!p) {
        pgx_i_without_list(reg, value);
        return;
    }

    pgx_i_note(reg, value);
    p[0] = reg;
    p[1] = value;
    pgx_i.cl->offset += 2;
}
#if defined(__GNUC__) /* for a constant register only a few instructions are left */
#define pgx_i_set(reg, value)                                                                                          \
    (__builtin_constant_p(reg) && pgx_i_filtered(reg) ? pgx_i_set_known(reg, value) : pgx_i_set_any(reg, value))
#else
#define pgx_i_set(reg, value) pgx_i_set_any(reg, value)
#endif
/* Nothing of what the library may still have to restore or has left behind concerns this register, and drawing does not
   begin with it either. Then a write from outside needs no preparation. */
PGX_INLINE bool pgx_i_undisturbed(uint32_t reg) {
    if (!(pgx_i.lost | pgx_i.left))
        return true;
    if (reg == PGX_REG_DIRTY_MIN || reg == PGX_REG_BURST_SIZE || reg == PGX_REG_INTERRUPT || reg == PGX_REG_BYPASS(0)
        || reg == PGX_REG_BYPASS(1) || reg == PGX_REG_CLID || reg == PGX_REG_CLIP2MIN || reg == PGX_REG_CLIP2MAX
        || (reg >= PGX_REG_DEPTH(0) && reg <= PGX_REG_DEPTH(5)) || reg == PGX_REG_DEPTH_RANGE(0)
        || reg == PGX_REG_DEPTH_RANGE(1) || reg == PGX_REG_CONFIG || reg == PGX_REG_CONST(4) || reg == PGX_REG_CONST(5))
        return true;
    if (pgx_i.left_blend)
        return false;
    if (reg == PGX_REG_ROP)
        return true;
    if (reg == PGX_REG_MATMULT)
        return !(pgx_i.lost & PGX_LOST_ROW);
    if (reg == PGX_REG_ROP_COLOR || reg == PGX_REG_DST_KEY)
        return !((pgx_i.lost | pgx_i.left) & PGX_LOST_CONST);

    return (reg == PGX_REG_CODEPTR || reg == PGX_REG_CODEPTR2) && !pgx_i.lost;
}

/* pgx_cl_add_cmd() for a constant register, of which the compiler leaves a few instructions. */
PGX_INLINE void pgx_i_command(uint32_t reg, uint32_t value) {
    const bool matrix = reg >= PGX_REG_MATRIX(0) && reg <= PGX_REG_MATRIX(8);
    const bool program = reg >= PGX_REG_IMEM_ADDR && reg <= PGX_REG_IMEM_HIGH;
    const bool list = reg == PGX_REG_CMDADDR || reg == PGX_REG_CMDSIZE || reg >= 0x10000u;
    if (matrix || program || list || !pgx_i.cl || !pgx_i_undisturbed(reg)
        || (reg == PGX_REG_MATMULT && pgx_i_translated())) {
        pgx_cl_add_cmd(reg, value);
        return;
    }

    if (reg == PGX_REG_MATMULT)
        pgx_i.matrix_off = true;
    if (reg == PGX_REG_ROP)
        pgx_i.rop = value;
    if (reg == PGX_REG_CODEPTR)
        pgx_i.prog_const0 |= PGX_RAW_CODE;
    if (pgx_i_filtered(reg))
        pgx_i_note(reg, value);

    uint32_t* p = pgx_i_room(2);
    if (!p)
        return;

    p[0] = reg;
    p[1] = value;
    pgx_i.cl->offset += 2;
}

/* The same for several registers; only for those that pgx_i_undisturbed() always accepts. */
PGX_INLINE void pgx_i_commands(const uint32_t* reg, const uint32_t* value, int n) {
    if (!pgx_i.cl) {
        for (int i = 0; i < n; i++)
            pgx_cl_add_cmd(reg[i], value[i]);
        return;
    }

    uint32_t* p = pgx_i_room(2 * n);
    if (!p)
        return;

    for (int i = 0; i < n; i++) {
        if (pgx_i_filtered(reg[i]))
            pgx_i_note(reg[i], value[i]);
        pgx_i_put(&p, reg[i], value[i]);
    }

    pgx_i_end(p);
}

/* The matrix registers are written by pgx_i_translate() and pgx_i_matrix() only, which avoid the side effects of MM02.
   It has none if the command before it is not a write to MM12. p: next command; at the start of a piece of the list the
   one before is not known. */
PGX_INLINE bool pgx_i_after_mm12(const uint32_t* p) {
    return pgx_i.cl->offset < 4 || p[-2] == PGX_REG_MATRIX(5);
}

PGX_INLINE uint32_t* pgx_i_translate_words(uint32_t* p, float x, float y) /* at most 8 */
{
    pgx_i.blend_since = false;
    const uint32_t u = pgx_i_bits(x), v = pgx_i_bits(y),
                   known = pgx_i.known[PGX_REG_MATRIX(0) / 128] >> (PGX_REG_MATRIX(0) / 4 & 31);
    uint32_t* s = &pgx_i.shadow[PGX_REG_MATRIX(0) / 4];
    if (!(known >> 2 & 1u) || s[2] != u) {
        if (pgx_i_after_mm12(p)) {
            pgx_i_drop(PGX_REG_MATMULT);
            pgx_i_keep(&p, PGX_REG_MATMULT, PGX_MATMULT_TRANSLATE);
        }

        s[2] = u;
        pgx_i_put(&p, PGX_REG_MATRIX(2), u);
    }

    if (!(known >> 5 & 1u) || s[5] != v) {
        s[5] = v;
        pgx_i_put(&p, PGX_REG_MATRIX(5), v);
    }

    pgx_i.known[PGX_REG_MATRIX(0) / 128] |= 0x24u << (PGX_REG_MATRIX(0) / 4 & 31);
    pgx_i_keep(&p, PGX_REG_MATMULT, PGX_MATMULT_TRANSLATE);
    pgx_i.matrix_off = false;

    return p;
}

/* Rectangle, x1 and y1 exclusive. A line is faster than a rectangle one pixel wide. */
PGX_INLINE uint32_t* pgx_i_rect_words(uint32_t* p, int x0, int y0, int x1, int y1) {
    const uint32_t flags = pgx_i.flags;
    const bool line = x1 - x0 == 1 && !flags;
    p[0] = PGX_REG_STARTXY;
    p[1] = pgx_i_yx(x0, y0);
    p[2] = PGX_REG_ENDXY;
    p[3] = line ? pgx_i_yx(x0, y1 - 1) : pgx_i_yx(x1, y1);
    p[4] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
    p[5] = line ? PGX_DRAW_LINE : PGX_DRAW_RECT | flags;

    return p + 6;
}

/* memcpy() and memset() of small libraries work byte by byte. These two take whole words; the pointers must be aligned
   to them. */
void pgx_i_copy(void* to, const void* from, size_t bytes);
void pgx_i_clear(void* to, size_t bytes);

void pgx_i_disc(float x, float y, float r, bool smooth, bool fine); /* fine: also strips of less than half a pixel */
void pgx_i_plain_disc(float x, float y, float r, bool smooth);
void pgx_i_ring(float x, float y, float r, float w, bool smooth);
/* first, last: these ends are smooth */
void pgx_i_arc(float x, float y, float r, float w, float a, float b, bool first, bool last, bool smooth);

bool pgx_i_invertible(const float* m); /* would pgx_mat3x3_invert() succeed? */

/* a matrix; d and s may be the same */
PGX_INLINE void pgx_i_copy9(float* d, const float* s) {
    float a = s[0], b = s[1], c = s[2];
    d[0] = a;
    d[1] = b;
    d[2] = c;
    a = s[3];
    b = s[4];
    c = s[5];
    d[3] = a;
    d[4] = b;
    d[5] = c;
    a = s[6];
    b = s[7];
    c = s[8];
    d[6] = a;
    d[7] = b;
    d[8] = c;
}

/* The FPU of the Cortex-M7 and of the Cortex-M33 (FPv5) has instructions for rounding, minimum and maximum. */
#if defined(__GNUC__) && defined(__ARM_FP) && __ARM_FP & 4 && !defined(__SOFTFP__)                                     \
    && (defined(__ARM_ARCH_8M_MAIN__) || defined(__ARM_ARCH_8_1M_MAIN__)                                               \
        || (defined(__ARM_ARCH_7EM__) && __ARM_FP & 8))
#define PGX_FPV5
#endif
#ifdef PGX_FPV5
PGX_INLINE int pgx_i_floor(float f) {
    __asm("vcvtm.s32.f32 %0, %0" : "+t"(f));
    return (int)pgx_i_bits(f);
}

PGX_INLINE int pgx_i_ceil(float f) {
    __asm("vcvtp.s32.f32 %0, %0" : "+t"(f));
    return (int)pgx_i_bits(f);
}

PGX_INLINE float pgx_i_minf(float a, float b) {
    return __builtin_fminf(a, b);
}

PGX_INLINE float pgx_i_maxf(float a, float b) {
    return __builtin_fmaxf(a, b);
}
#else
PGX_INLINE int pgx_i_floor(float f) {
    int i = (int)f;
    return i - ((float)i > f);
}

PGX_INLINE int pgx_i_ceil(float f) {
    int i = (int)f;
    return i + ((float)i < f);
}

PGX_INLINE float pgx_i_minf(float a, float b) {
    return a < b ? a : b;
}

PGX_INLINE float pgx_i_maxf(float a, float b) {
    return a > b ? a : b;
}
#endif
/* towards zero; too large values become the largest one, and what is no number 0 */
PGX_INLINE int pgx_i_whole(float f) {
#if defined(__GNUC__) && defined(__ARM_FP) && __ARM_FP & 4 && !defined(__SOFTFP__)
    __asm("vcvt.s32.f32 %0, %0" : "+t"(f));
    return (int)pgx_i_bits(f);
#else
    if (f >= 2147483648.0f)
        return 0x7fffffff;
    if (f < -2147483648.0f)
        return -0x7fffffff - 1;
    return f != f ? 0 : (int)f;
#endif
}

PGX_INLINE int pgx_i_round(float f) {
    return pgx_i_floor(f + 0.5f);
}

/* pgx_f2fx() for coordinates; negative ones may be one step (1/65536) larger */
static inline uint32_t pgx_i_fx(float f) {
#if defined(__GNUC__) && defined(__thumb2__) && defined(__ARM_FP) && __ARM_FP & 4 && !defined(__SOFTFP__)
    f += 1.0f / 131072;
    __asm("vcvt.s32.f32 %0, %0, #16" : "+t"(f)); /* saturates */
    return pgx_i_bits(f);
#else
    if (!(f > -32767.0f && f < 32767.0f))
        return (uint32_t)pgx_f2fx(f);
    return (uint32_t)(int32_t)(f * 65536.0f + (f < 0 ? -0.5f : 0.5f));
#endif
}

PGX_INLINE uint32_t* pgx_i_corner(uint32_t* p, int i, float x, float y) {
    p[0] = PGX_REG_VERTEX_X(i);
    p[1] = pgx_i_fx(x);
    p[2] = PGX_REG_VERTEX_Y(i);
    p[3] = pgx_i_fx(y);
    return p + 4;
}

PGX_INLINE uint32_t* pgx_i_vertex(uint32_t* p, int i, const float* v) {
    return pgx_i_corner(p, i, v[0], v[1]);
}

/* The new end of the next quad of a strip, see pgx_i_strip(); 10 words. a, b: corners on the side of corner 0 and on
   the other side */
PGX_INLINE uint32_t* pgx_i_strip_words(uint32_t* p, bool odd, float ax, float ay, float bx, float by, uint32_t cmd) {
    const uint32_t step = odd ? 0x10u : 0, a = PGX_REG_VERTEX_X(1) - step, b = PGX_REG_VERTEX_X(2) + step;
    p[0] = a;
    p[1] = pgx_i_fx(ax);
    p[2] = a + 4;
    p[3] = pgx_i_fx(ay);
    p[4] = b;
    p[5] = pgx_i_fx(bx);
    p[6] = b + 4;
    p[7] = pgx_i_fx(by);
    p[8] = PGX_CMD_HOLD | PGX_REG_DRAW_CMD;
    p[9] = cmd;

    return p + 10;
}

/* Measured: a program of three words is faster if its first word, which only reads, also calculates something; one of
   two words only with the vector unit. The result goes to r3, which must be free. */
#define PGX_I_BUSY 0x0f000001u /* r3.a = r0.a */

PGX_INLINE void pgx_i_busy(pgx_word* w, int n) {
    if (w->hi == 0 && (n == 3 || (n == 2 && PGX_I_VG)))
        w->hi = PGX_I_BUSY;
}

static inline int pgx_i_min(int a, int b) {
    return a < b ? a : b;
}

static inline int pgx_i_max(int a, int b) {
    return a > b ? a : b;
}

/* end of a stretch of n > 0 pixels, without overflow */
static inline int pgx_i_end_of(int x, int n) {
    return x > 0x7fff - n ? 0x7fff : x + n;
}

PGX_INLINE float pgx_i_sqrt(float f) /* sqrtf() of the C library also takes care of errno */
{
#if defined(__GNUC__) && defined(__thumb2__) && defined(__ARM_FP) && __ARM_FP & 4 && !defined(__SOFTFP__)
    __asm("vsqrt.f32 %0, %1" : "=t"(f) : "t"(f));
    return f;
#else
    return sqrtf(f);
#endif
}

static inline float pgx_i_len(float x, float y) {
    return pgx_i_sqrt(x * x + y * y);
}
#endif
