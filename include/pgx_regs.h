/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* Registers of the Nema pico GPU. Source: HARDWARE.md, whose section numbers are given on the right. */
#ifndef PGX_REGS_H
#define PGX_REGS_H

#define PGX_REG_TEX_BASE(n)     (0x000u + 16u * (uint32_t)(n))    /* 4.1 */
#define PGX_REG_TEX_FSTRIDE(n)  (0x004u + 16u * (uint32_t)(n))
#define PGX_REG_TEX_RESXY(n)    (0x008u + 16u * (uint32_t)(n))
#define PGX_REG_TEX_COLOR       0x01cu
#define PGX_REG_BREAKPOINT      0x080u                  /* 4.7 */
#define PGX_REG_BREAKPOINT_MASK 0x08cu
#define PGX_REG_DIRTY_MIN       0x098u
#define PGX_REG_DIRTY_MAX       0x09cu
#define PGX_REG_IMEM_ADDR       0x0c4u                  /* 4.2 */
#define PGX_REG_IMEM_LOW        0x0c8u
#define PGX_REG_IMEM_HIGH       0x0ccu
#define PGX_REG_BURST_SIZE      0x0d0u                  /* 4.7 */
#define PGX_REG_CMDSTATUS       0x0e8u                  /* 4.5 */
#define PGX_REG_CMDRINGSTOP     0x0ecu
#define PGX_REG_CMDADDR         0x0f0u
#define PGX_REG_CMDSIZE         0x0f4u
#define PGX_REG_INTERRUPT       0x0f8u
#define PGX_REG_STATUS          0x0fcu
#define PGX_REG_DRAW_CMD        0x100u                  /* 4.3 */
#define PGX_REG_STARTXY         0x104u
#define PGX_REG_ENDXY           0x108u
#define PGX_REG_FAN_X           0x10cu                  /* 11.3 */
#define PGX_REG_CLIPMIN         0x110u
#define PGX_REG_CLIPMAX         0x114u
#define PGX_REG_MATMULT         0x118u
#define PGX_REG_CODEPTR         0x11cu
#define PGX_REG_VERTEX_X(n)     (0x120u + 16u * (uint32_t)(n))
#define PGX_REG_VERTEX_Y(n)     (0x124u + 16u * (uint32_t)(n))
#define PGX_REG_FAN_Y           0x128u                  /* 11.3 */
#define PGX_REG_DRAW_COLOR      0x12cu
#define PGX_REG_BYPASS(n)       (0x138u + 4u * (uint32_t)(n))
#define PGX_REG_CLID            0x148u
#define PGX_REG_CLIP2MIN        0x158u
#define PGX_REG_CLIP2MAX        0x15cu
#define PGX_REG_MATRIX(n)       (0x160u + 4u * (uint32_t)(n))     /* 6.4 */
#define PGX_REG_DEPTH(n)        (0x184u + 4u * (uint32_t)(n))
#define PGX_REG_GRAD_DX(c)      (0x1a0u + 8u * (c))     /* 7.4 */
#define PGX_REG_GRAD_DY(c)      (0x1a4u + 8u * (c))
#define PGX_REG_GRAD_START(c)   (0x1c0u + 4u * (c))
#define PGX_REG_ROP             0x1d0u                  /* 8 */
#define PGX_REG_DST_KEY         0x1d4u
#define PGX_REG_ROP_COLOR       0x1d8u
#define PGX_REG_CODEPTR2        0x1e0u                  /* 11.3; the depth function on cores with depth unit */
#define PGX_REG_DEPTH_RANGE(n)  (0x1e4u + 4u * (uint32_t)(n))
#define PGX_REG_ID              0x1ecu                  /* 4.6 */
#define PGX_REG_CONFIG          0x1f0u
#define PGX_REG_CONFIGH         0x1f4u
#define PGX_REG_CONST(n)        (0x200u + 4u * (uint32_t)(n))     /* 4.2 */
#define PGX_REG_DEBUG_STATUS    0x2f0u                  /* 4.7 */
#define PGX_REG_DEBUG_ADDR      0x2f4u
#define PGX_REG_DEBUG_DATA      0x2f8u
#define PGX_REG_VERTEX_MATRIX(n) (0x360u + 4u * (uint32_t)(n))
#define PGX_REG_VERTEX_MODE     0x388u
#define PGX_REG_HOLD            0xff4u                  /* 4.7 */

#define PGX_ID_PICO             0x86362000u
#define PGX_CMD_HOLD            0xff000000u             /* wait for the preceding work, 3.1 */
#define PGX_CMD_NOP             0x00010000u             /* 3.5 */
#define PGX_CMD_CALL            0x00020000u
#define PGX_CMD_RETURN          0x00050000u

#define PGX_DRAW_LINE           1u                      /* 7.1 */
#define PGX_DRAW_RECT           2u
#define PGX_DRAW_TRIANGLE       4u
#define PGX_DRAW_QUAD           5u
#define PGX_DRAW_FAN_QUADRATIC  6u                      /* 11.3, vector unit only */
#define PGX_DRAW_FAN_CUBIC      7u
#define PGX_DRAW_THIN_QUADRATIC 8u
#define PGX_DRAW_THIN_CUBIC     9u
#define PGX_DRAW_THIN_LINE      10u
#define PGX_DRAW_FAN_EDGE       11u
#define PGX_DRAW_GRADIENT       (1u << 27)

#define PGX_MATMULT_TRANSLATE   (1u << 28)              /* 6.4: only MM02 and MM12 count */
#define PGX_TEX_RADIAL          0x80u                   /* 11.3, texture mode: (u, v) becomes (0, length) */

#define PGX_CONFIG_DEPTH        (1u << 18)              /* 11.2 */
#define PGX_CONFIGH_RADIAL      (1u << 8)
#define PGX_CONFIGH_VG          (1u << 9)
#endif
