/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* picogfx - open driver library for the Nema pico GPU (ST: GPU2D, NeoChrom, NeoChromVG).
 *
 * Works on both known variants of the core and finds out at run time which one it has, unless PGX_GPU is set:
 *   STM32H7S7 / H7R7   16 program words, no vector unit
 *   STM32U5G9 / U5F9   32 program words, vector unit
 *
 * The functions of this header, pgx_font.h and pgx_vg.h correspond to those of the vendor's interface, version 1.4.17.
 * With PGX_NEMA_NAMES defined, pgx_nema_names.h gives them their original names, and existing source code compiles
 * unchanged. New functions are in pgx_ext.h.
 *
 * Conventions: colours are r | g << 8 | b << 16 | a << 24. Coordinates are pixels, y points down. Angles are degrees
 * unless the name ends in _r. Functions that draw write commands into the bound command list; nothing happens before it
 * is submitted.
 *
 * Memory: the GPU does not see the data cache of the CPU. Textures, fonts and targets that the CPU has written have to
 * be written back before the list is submitted (pgx_buffer_flush(), or what the platform code offers), and what the GPU
 * has drawn must not be read through old cache lines. Nothing that a submitted list uses may be changed or freed before
 * the GPU has finished it.
 */
#ifndef PGX_H
#define PGX_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

/* version of the original interface that this one corresponds to */
#define PGX_MAJOR_VERSION    0x01U
#define PGX_MINOR_VERSION    0x04U
#define PGX_REVISION_VERSION 0x11U
#define PGX_IMP_VERSION      0x00241004U
#define PGX_API_VERSION      ((PGX_MAJOR_VERSION << 16) + (PGX_MINOR_VERSION << 8) + (PGX_REVISION_VERSION))
#define PGX_FONT_VERSION     0x01U

#ifndef PGX_OLD
#ifdef __GNUC__
#define PGX_OLD(text) __attribute__((deprecated(text)))
#else
#define PGX_OLD(text)
#endif
#endif

/* The GPU that the library is compiled for. By default it finds out at run time what the GPU can do. If that is known,
   code for anything else can be left out: pgx_gpu_option() in pgx_ext.h tells the setting that fits. Only src/ has to
   be compiled with it. Other chips than those named here can be described by their features, for example as
   (PGX_GPU_KNOWN | PGX_GPU_RADIAL) or 0x102; there is no such chip to test that with. */
#define PGX_GPU_VG     0x001 /* vector unit, CONFIGH bit 9 */
#define PGX_GPU_RADIAL 0x002 /* radial gradients, CONFIGH bit 8 */
#define PGX_GPU_32_WORDS                                                                                               \
    0x004 /* programs of 32 words instead of 16. No register tells it; it is assumed with PGX_GPU_VG */
#define PGX_GPU_KNOWN 0x100         /* what is not named is not there */
#define PGX_GPU_AUTO  0x200         /* found out by pgx_init() */
#define PGX_GPU_H7RS  PGX_GPU_KNOWN /* STM32H7R7, H7S7 */
#define PGX_GPU_U5G   (PGX_GPU_KNOWN | PGX_GPU_VG | PGX_GPU_RADIAL | PGX_GPU_32_WORDS) /* STM32U5F9, U5G9 */
#ifndef PGX_GPU
#define PGX_GPU PGX_GPU_AUTO
#endif

#define PGX_VERSION_MAJOR 1
#define PGX_VERSION_MINOR 0
#define PGX_VERSION_PATCH 0

/* =============================================================== errors */
#define PGX_ERR_NO_ERROR                 0x00000000u
#define PGX_ERR_SYS_INIT_FAILURE         0x00000001u
#define PGX_ERR_GPU_ABSENT               0x00000002u
#define PGX_ERR_RB_INIT_FAILURE          0x00000004u
#define PGX_ERR_NON_EXPANDABLE_CL_FULL   0x00000008u
#define PGX_ERR_CL_EXPANSION             0x00000010u
#define PGX_ERR_OUT_OF_GFX_MEMORY        0x00000020u
#define PGX_ERR_OUT_OF_HOST_MEMORY       0x00000040u
#define PGX_ERR_NO_BOUND_CL              0x00000080u
#define PGX_ERR_NO_BOUND_FONT            0x00000100u
#define PGX_ERR_GFX_MEMORY_INIT          0x00000200u
#define PGX_ERR_DRIVER_FAILURE           0x00000400u
#define PGX_ERR_MUTEX_INIT               0x00000800u
#define PGX_ERR_INVALID_BO               0x00001000u
#define PGX_ERR_INVALID_CL               0x00002000u
#define PGX_ERR_INVALID_CL_ALIGMENT      0x00004000u /* spelling as in the original */
#define PGX_ERR_NO_INIT                  0x00008000u
#define PGX_ERR_INVALID_SECTORED_CL_SIZE 0x00010000u
#define PGX_ERR_OTHER_GPU                0x80000000u /* not in the original: compiled for another one, see PGX_GPU */
/* All errors since the last call, or 0. The call clears them. MUTEX_INIT is for the platform code;
   the library never sets it. DRIVER_FAILURE: a list could not be submitted, as waiting for room in the job ring failed.
   pgx_cl_wait() and pgx_wait_idle() report a failure only with their result. */
uint32_t pgx_get_error(void);

/* =============================================================== platform: to be provided by the application or port/
 */
typedef struct pgx_buffer_t_ {
    int size;            /* bytes */
    int fd;              /* free for the platform code */
    void* base_virt;     /* address for the CPU */
    uintptr_t base_phys; /* address for the GPU */
} pgx_buffer_t;

typedef struct pgx_ringbuffer_t_ {
    pgx_buffer_t bo; /* a multiple of 16 bytes, 256 at least; 4096 is a good size */
    int offset;      /* next entry, in 32-bit words */
    int last_submission_id;
} pgx_ringbuffer_t;

#define PGX_MUTEX_RB     0
#define PGX_MUTEX_MALLOC 1
#define PGX_MUTEX_FLUSH  2
#define PGX_MUTEX_MAX    2

int32_t pgx_sys_init(void); /* clock, memory; must call pgx_rb_init(). 0 = good */
int pgx_wait_irq(void);     /* wait for the next GPU interrupt */
/* Wait until job cl_id is done. 0 = good. Jobs of pgx_cl_submit_no_irq() raise no interrupt: code that sleeps here has
   to look at the job number (register 0x148) as well, for example with a time limit, or it will sleep forever. */
int pgx_wait_irq_cl(int cl_id);
int pgx_wait_irq_brk(int brk_id);
uint32_t pgx_reg_read(uint32_t reg);
void pgx_reg_write(uint32_t reg, uint32_t value);
pgx_buffer_t pgx_buffer_create(int size); /* base_virt = 0 if there is no memory */
pgx_buffer_t pgx_buffer_create_pool(int pool, int size);
void* pgx_buffer_map(pgx_buffer_t* bo);
void pgx_buffer_unmap(pgx_buffer_t* bo);
void pgx_buffer_destroy(pgx_buffer_t* bo);
uintptr_t pgx_buffer_phys(pgx_buffer_t* bo);
/* write the data cache back and complete all writes (DSB), so that the GPU sees the content */
void pgx_buffer_flush(pgx_buffer_t* bo);
void* pgx_host_malloc(size_t size);
void pgx_host_free(void* ptr);
int pgx_mutex_lock(int mutex_id);
int pgx_mutex_unlock(int mutex_id);
/* Called from pgx_sys_init() with a ring whose .bo is filled in. */
int pgx_rb_init(pgx_ringbuffer_t* rb, int reset);

/* A simple allocator for the platform code: first fit, up to 8 pools. The blocks are aligned to 16
   bytes, or as given. With reset = 0 a pool that is in the memory already is used as it is. pgx_virt2phys() and
   pgx_phys2virt() return 0 for addresses outside of all pools. */
int pgx_malloc_init_pool(int pool, void* base_virt, uintptr_t base_phys, int size, int reset);
int pgx_malloc_init_pool_aligned(int pool, void* base_virt, uintptr_t base_phys, int size, int reset, int alignment);
void* pgx_malloc_pool(int pool, int size);
void pgx_free(void* ptr);
uintptr_t pgx_virt2phys(void* addr);
void* pgx_phys2virt(uintptr_t addr);
#define pgx_malloc_init(base_virt, base_phys, size, reset) pgx_malloc_init_pool(0, base_virt, base_phys, size, reset)
#define pgx_malloc(size)                                   pgx_malloc_pool(0, size)

/* =============================================================== start */
int pgx_init(void);                       /* negative = error, see pgx_get_error() */
int pgx_reinit(void);                     /* after the GPU was without power; allocates nothing */
int pgx_checkGPUPresence(void);           /* 0, or -1 if the ID register shows no known core */
const char* pgx_get_sw_device_name(void); /* name of the variant found by pgx_init() */

/* =============================================================== command lists */
#define PGX_CL_NOP             0x010000U
#define PGX_CL_PUSH            0x020000U
#define PGX_CL_RETURN          0x040000U
#define PGX_CL_ABORT           0x080000U
#define PGX_CL_BATCH_SHIFT     12
#define PGX_CL_BATCH_LOOP      0x8000
#define PGX_SUBMISSION_ID_MASK 0xffffff
#define PGX_CL_ALIGNMENT_MASK  0x00000007U

typedef struct pgx_cmdlist_t_ {
    pgx_buffer_t bo;
    int size;                    /* 32-bit words */
    int offset;                  /* next free word */
    uint32_t flags;              /* internal */
    int32_t submission_id;       /* job to wait for, -1 = never submitted */
    struct pgx_cmdlist_t_* next; /* next piece of a list that has grown */
    struct pgx_cmdlist_t_* root;
    int sectors; /* circular lists */
    int sector_size;
    uint32_t sector_id;
    int32_t internal_submitted_id;
    int32_t internal_executed_id;
} pgx_cmdlist_t;

/* The structure belongs to the caller and must stay where it is while the list is bound or has grown. An empty list is
   not submitted. */
pgx_cmdlist_t pgx_cl_create_prealloc(pgx_buffer_t* bo);
pgx_cmdlist_t pgx_cl_create_sized(int size_bytes); /* fixed size */
pgx_cmdlist_t pgx_cl_create(void);                 /* grows when needed */
/* only when the GPU has finished it, as for every function that frees memory */
void pgx_cl_destroy(pgx_cmdlist_t* cl);
void pgx_cl_rewind(pgx_cmdlist_t* cl); /* start again at the beginning; only when the GPU has finished it */
void pgx_cl_bind(pgx_cmdlist_t* cl);   /* following commands go into this list */
/* Never full: filled parts are submitted automatically. The sectored version keeps the GPU busy while the CPU goes on.
   More than two sectors need 512 bytes each, or there will be fewer; the list must divide evenly. If waiting for the
   GPU fails, nothing more is drawn until pgx_cl_rewind(). Submit a circular list before another one: a part of its
   commands may be on the way already, and what the other list sets then applies to the rest. */
void pgx_cl_bind_circular(pgx_cmdlist_t* cl);
void pgx_cl_bind_sectored_circular(pgx_cmdlist_t* cl, int sectors);
void pgx_cl_unbind(void);
pgx_cmdlist_t* pgx_cl_get_bound(void);
void pgx_cl_submit(pgx_cmdlist_t* cl);
/* no interrupt; completion is visible in the job number only */
void pgx_cl_submit_no_irq(pgx_cmdlist_t* cl);
int pgx_cl_wait(pgx_cmdlist_t* cl); /* 0 = done */
void pgx_cl_add_cmd(uint32_t reg, uint32_t data);
int pgx_cl_add_multiple_cmds(int cmd_no, uint32_t* cmd); /* pairs of register and value. 0 = good */
/* Room for cmd_no commands (pairs of words) to be filled by the caller, or 0. In lists that grow cmd_no can be 126 at
   most, here and in pgx_cl_add_multiple_cmds(). */
uint32_t* pgx_cl_get_space(int cmd_no);
void pgx_cl_branch(pgx_cmdlist_t* cl); /* call another list from the bound one */
void pgx_cl_jump(pgx_cmdlist_t* cl);   /* continue in another list, no way back */
void pgx_cl_return(void);
int pgx_cl_almost_full(pgx_cmdlist_t* cl);
int pgx_cl_enough_space(int cmd_no); /* 0 = fits, negative = does not fit */

/* =============================================================== textures and formats */
typedef enum pgx_tex_e {
    PGX_NOTEX = -1,
    PGX_TEX0 = 0,
    PGX_TEX1 = 1,
    PGX_TEX2 = 2,
    PGX_TEX3 = 3,
    PGX_TEXMAX = 4
} pgx_tex_t;

typedef uint32_t pgx_tex_format_t;
typedef uint8_t pgx_tex_mode_t;

typedef struct pgx_img_obj_t_ {
    pgx_buffer_t bo;
    uint16_t w, h;
    int stride;     /* bytes per line; -1 = calculated */
    uint32_t color; /* not used, see pgx_set_tex_color() */
    uint8_t format;
    uint8_t sampling_mode;
} pgx_img_obj_t;

/* [V] needs the variant with vector unit, [S] source only. Ask pgx_format_supported() in pgx_ext.h at run time.
   Names list the channels from the high bits to the low ones for 16 bits, and in memory order for 32 bits. */
#define PGX_RGBX8888    0x00U
#define PGX_RGBA8888    0x01U
#define PGX_XRGB8888    0x02U
#define PGX_ARGB8888    0x03U
#define PGX_RGB565      0x04U
#define PGX_RGBA5650    0x04U
#define PGX_RGBA5551    0x05U
#define PGX_RGBA4444    0x06U
#define PGX_RGBA0800    0x07U /* neither variant has it */
#define PGX_A8          0x08U /* [S] */
#define PGX_RGBA0008    0x08U
#define PGX_L8          0x09U
#define PGX_L1          0x0BU /* [S] */
#define PGX_BW1         0x0CU
#define PGX_A1          0x0CU /* [S], first pixel in the high bit */
#define PGX_UYVY        0x0DU /* [S] */
#define PGX_ABGR8888    0x0EU
#define PGX_XBGR8888    0x0FU /* [V] [S] */
#define PGX_BGRA8888    0x10U
#define PGX_BGRX8888    0x11U
#define PGX_TSC4        0x12U /* block compression, [S]; the encoding is not documented */
#define PGX_BGRA5650    0x13U /* [V] */
#define PGX_BGR565      0x13U
#define PGX_TSC6        0x16U
#define PGX_TSC6A       0x17U
#define PGX_RV          0x18U
#define PGX_GU          0x19U
#define PGX_BY          0x1AU
#define PGX_YUV         0x1BU /* neither variant has it */
#define PGX_Z24_8       0x1cU
#define PGX_Z16         0x1dU
#define PGX_UV          0x1eU /* two coordinates, 12.4 each */
#define PGX_A1LE        0x27U /* [S], first pixel in the low bits */
#define PGX_A2LE        0x28U
#define PGX_A4LE        0x29U
#define PGX_L1LE        0x2AU
#define PGX_L2LE        0x2BU
#define PGX_L4LE        0x2CU
#define PGX_COV_EVENODD 0x2eU /* [V] [S] winding numbers as coverage */
#define PGX_COV_NONZERO 0x2fU
#define PGX_A2          0x30U /* [S] */
#define PGX_L2          0x31U
#define PGX_A4          0x34U
#define PGX_L4          0x35U
#define PGX_RGBA3320    0x38U
#define PGX_RGB332      0x38U
#define PGX_BGR24       0x39U /* [V] */
#define PGX_RGB24       0x3CU /* [V] */
#define PGX_RV10        0x3DU
#define PGX_GU10        0x3EU
#define PGX_BY10        0x3FU
#define PGX_RGBA2222    0x40U /* [V] from here on */
#define PGX_ABGR2222    0x41U
#define PGX_BGRA2222    0x42U
#define PGX_ARGB2222    0x43U
#define PGX_AL88        0x44U
#define PGX_AL44        0x45U
#define PGX_ARGB1555    0x46U
#define PGX_ARGB4444    0x47U
#define PGX_BGRA5551    0x48U
#define PGX_ABGR1555    0x49U
#define PGX_BGRA4444    0x4aU
#define PGX_ABGR4444    0x4bU
#define PGX_TSC12       0x4cU /* neither variant has these */
#define PGX_TSC12A      0x4dU
#define PGX_TSC6AP      0x4eU
#define PGX_DITHER      0x80U /* [V] add to the format of the target. */
#define PGX_FORMAT_MASK 0x7FU

#define PGX_FILTER_PS        0x00U /* nearest texel */
#define PGX_FILTER_BL        0x01U /* bilinear */
#define PGX_TEX_CLAMP        0x00U
#define PGX_TEX_REPEAT       (0x01U << 2) /* repeat and mirror: width and height must be powers of two */
#define PGX_TEX_BORDER       (0x02U << 2) /* outside: texture colour */
#define PGX_TEX_MIRROR       (0x03U << 2)
#define PGX_TEX_MORTON_ORDER 0x10U       /* blocks of 4 x 4 texels */
#define PGX_TEX_RANGE_0_1    (0x1U << 5) /* no effect found */
#define PGX_TEX_LEFT_HANDED  (0x1U << 6) /* no effect found */

/* Width and height up to 2048 for sources that are scaled or turned, since texture coordinates have 12 bits before the
   point. The stride is a 16-bit number of bytes for the GPU: 65535 at most. -1: calculated from the width. */
void pgx_bind_tex(pgx_tex_t texid, uintptr_t addr_gpu, uint32_t width, uint32_t height, pgx_tex_format_t format,
                  int32_t stride, pgx_tex_mode_t wrap_mode);
/* TEX0 */
void pgx_bind_dst_tex(uintptr_t addr_gpu, uint32_t width, uint32_t height, pgx_tex_format_t format, int32_t stride);
/* TEX1 */
void pgx_bind_src_tex(uintptr_t addr_gpu, uint32_t width, uint32_t height, pgx_tex_format_t format, int32_t stride,
                      pgx_tex_mode_t mode);
/* TEX2 */
void pgx_bind_src2_tex(uintptr_t addr_gpu, uint32_t width, uint32_t height, pgx_tex_format_t format, int32_t stride,
                       pgx_tex_mode_t mode);
/* Indices in TEX1, palette of 256 entries in TEX2. Use with PGX_BLOP_LUT. The hardware reads the colour of index i from
   entry (i & 15) << 4 | i >> 4. pgx_palette_swizzle() in pgx_ext.h brings an ordinary palette into this order. */
void pgx_bind_lut_tex(uintptr_t addr_gpu, uint32_t width, uint32_t height, pgx_tex_format_t format, int32_t stride,
                      pgx_tex_mode_t mode, uintptr_t palette_addr_gpu, pgx_tex_format_t palette_format);
void pgx_bind_depth_buffer(uintptr_t addr_gpu, uint32_t width, uint32_t height);
void pgx_set_tex_color(uint32_t color);

/* Bytes per pixel, with the values of the original library: 1 for most formats with less than 8 bits, but 4 for L1 and
   for A4LE, L1LE, L2LE and L4LE, and also for unknown formats. For the size of an image use the two functions after it.
 */
int pgx_format_size(pgx_tex_format_t format);
int pgx_stride_size(pgx_tex_format_t format, pgx_tex_mode_t wrap_mode, int width);
int pgx_texture_size(pgx_tex_format_t format, pgx_tex_mode_t wrap_mode, int width, int height);
/* The same, but with whole blocks of 4 rows for textures in Morton order, which the GPU reads; the original library
   leaves the last rows out. */
int pgx_texture_bytes(pgx_tex_format_t format, pgx_tex_mode_t wrap_mode, int width, int height);
uint32_t pgx_rgba(unsigned char R, unsigned char G, unsigned char B, unsigned char A);
uint32_t pgx_premultiply_rgba(uint32_t rgba);

/* =============================================================== blending */
#define PGX_BF_ZERO           0x0U
#define PGX_BF_ONE            0x1U
#define PGX_BF_SRCCOLOR       0x2U
#define PGX_BF_INVSRCCOLOR    0x3U
#define PGX_BF_SRCALPHA       0x4U
#define PGX_BF_INVSRCALPHA    0x5U
#define PGX_BF_DESTALPHA      0x6U
#define PGX_BF_INVDESTALPHA   0x7U
#define PGX_BF_DESTCOLOR      0x8U
#define PGX_BF_INVDESTCOLOR   0x9U
#define PGX_BF_CONSTCOLOR     0xaU
#define PGX_BF_CONSTALPHA     0xbU
#define PGX_BL_(src, dst)     ((uint32_t)(src) | (uint32_t)(dst) << 8)
#define PGX_BL_SIMPLE         PGX_BL_(PGX_BF_SRCALPHA, PGX_BF_INVSRCALPHA) /* source over, alpha not premultiplied */
#define PGX_BL_CLEAR          PGX_BL_(PGX_BF_ZERO, PGX_BF_ZERO)
#define PGX_BL_SRC            PGX_BL_(PGX_BF_ONE, PGX_BF_ZERO)
#define PGX_BL_SRC_OVER       PGX_BL_(PGX_BF_ONE, PGX_BF_INVSRCALPHA) /* premultiplied from here on */
#define PGX_BL_DST_OVER       PGX_BL_(PGX_BF_INVDESTALPHA, PGX_BF_ONE)
#define PGX_BL_SRC_IN         PGX_BL_(PGX_BF_DESTALPHA, PGX_BF_ZERO)
#define PGX_BL_DST_IN         PGX_BL_(PGX_BF_ZERO, PGX_BF_SRCALPHA)
#define PGX_BL_SRC_OUT        PGX_BL_(PGX_BF_INVDESTALPHA, PGX_BF_ZERO)
#define PGX_BL_DST_OUT        PGX_BL_(PGX_BF_ZERO, PGX_BF_INVSRCALPHA)
#define PGX_BL_SRC_ATOP       PGX_BL_(PGX_BF_DESTALPHA, PGX_BF_INVSRCALPHA)
#define PGX_BL_DST_ATOP       PGX_BL_(PGX_BF_INVDESTALPHA, PGX_BF_SRCALPHA)
#define PGX_BL_ADD            PGX_BL_(PGX_BF_ONE, PGX_BF_ONE)
#define PGX_BL_XOR            PGX_BL_(PGX_BF_INVDESTALPHA, PGX_BF_INVSRCALPHA)
#define PGX_BLOP_NONE         0U
#define PGX_BLOP_RECOLOR      0x00100000U /* mix the source with the recolor colour; replaces MODULATE_RGB */
#define PGX_BLOP_LUT          0x00200000U /* the source is an index into the palette in TEX2 */
#define PGX_BLOP_STENCIL_XY   0x00400000U /* multiply alpha by that of TEX3 at the pixel position */
#define PGX_BLOP_STENCIL_TXTY 0x00800000U /* the same at the texture position */
#define PGX_BLOP_NO_USE_ROPBL 0x01000000U /* blend in the program */
#define PGX_BLOP_DST_CKEY_NEG 0x02000000U /* draw only where the target differs from the key */
#define PGX_BLOP_SRC_PREMULT  0x04000000U /* multiply r, g, b of the source by its alpha */
#define PGX_BLOP_MODULATE_A   0x08000000U /* multiply alpha by that of the constant colour */
#define PGX_BLOP_FORCE_A      0x10000000U /* replace alpha by that of the constant colour */
#define PGX_BLOP_MODULATE_RGB 0x20000000U /* multiply r, g, b by the constant colour */
#define PGX_BLOP_SRC_CKEY     0x40000000U /* do not draw where the source equals the key */
#define PGX_BLOP_DST_CKEY     0x80000000U /* draw only where the target equals the key */
#define PGX_BLOP_MASK         0xfff00000U

static inline uint32_t pgx_blending_mode(uint32_t src_bf, uint32_t dst_bf, uint32_t blops) {
    return src_bf | dst_bf << 8 | (blops & PGX_BLOP_MASK);
}

/* fg_tex = PGX_NOTEX: fill with a colour. bg_tex: background instead of the target's own content. Without a texture
   this switches the matrix of the texture coordinates off. A program that sets registers itself has to set the matrix
   after it. */
void pgx_set_blend(uint32_t blending_mode, pgx_tex_t dst_tex, pgx_tex_t fg_tex, pgx_tex_t bg_tex);
/* pgx_set_blend() treats some combinations of operations like the original library:
   - SRC_PREMULT has no effect together with RECOLOR or MODULATE_RGB. With MODULATE_A or FORCE_A it multiplies by the
     alpha before these.
   - With NO_USE_ROPBL or a background texture RECOLOR has no effect; the target itself does not count as
     one. A fill with a stencil then mixes with the texture coordinates instead of the background.
   - The stencils have no effect together with FORCE_A.
   - LUT takes the palette from the background texture if there is one, else from texture 2.
   pgx_set_blend_complete() applies all operations, SRC_PREMULT with the final alpha. */
void pgx_set_blend_complete(uint32_t blending_mode, pgx_tex_t dst_tex, pgx_tex_t fg_tex, pgx_tex_t bg_tex);
/* Like the original library, pgx_clear() leaves the mode for filling without blending. Vector graphics leave their
   blend mode, colour and texture 1, and filters their program: set the blend mode again after them. With 1 the library
   gives back everything that the program has set. Call it before the drawing whose state it is to keep. One setting
   for each thread, back to 0 with pgx_init(). */
void pgx_keep_state(int enable);

static inline void pgx_set_blend_fill(uint32_t blending_mode) {
    pgx_set_blend(blending_mode, PGX_TEX0, PGX_NOTEX, PGX_NOTEX);
}

static inline void pgx_set_blend_fill_compose(uint32_t blending_mode) {
    pgx_set_blend(blending_mode, PGX_TEX0, PGX_NOTEX, PGX_TEX2);
}

static inline void pgx_set_blend_blit(uint32_t blending_mode) {
    pgx_set_blend(blending_mode, PGX_TEX0, PGX_TEX1, PGX_NOTEX);
}

static inline void pgx_set_blend_blit_compose(uint32_t blending_mode) {
    pgx_set_blend(blending_mode, PGX_TEX0, PGX_TEX1, PGX_TEX2);
}

void pgx_set_const_color(uint32_t rgba);
void pgx_set_recolor_color(uint32_t rgba);
void pgx_set_src_color_key(uint32_t rgba);
void pgx_set_dst_color_key(uint32_t rgba);
void pgx_debug_overdraws(uint32_t enable); /* add up all fills instead of blending */
/* Constant 0 to 3 of the program. The blend modes set 1 to 3, and those that calculate in the program expect 0 in
   constant 0: who changes it has to set it to 0 before the next pgx_set_blend(). */
void pgx_set_const_reg(int reg, uint32_t value);

/* =============================================================== drawing state */
#define PGX_AA_E0  (1U << 26) /* smooth edge from vertex 0 to 1 */
#define PGX_AA_E1  (1U << 25)
#define PGX_AA_E2  (1U << 24)
#define PGX_AA_E3  (1U << 23)
#define PGX_AA_ALL (PGX_AA_E0 | PGX_AA_E1 | PGX_AA_E2 | PGX_AA_E3)

typedef enum pgx_tri_cull_e {
    PGX_CULL_NONE = 0,
    PGX_CULL_CW = (1U << 28),
    PGX_CULL_CCW = (1U << 29),
    PGX_CULL_ALL = PGX_CULL_CW | PGX_CULL_CCW
} pgx_tri_cull_t;

/* Nothing is drawn outside of this rectangle. It must not be larger than the target: the GPU does not know the height
   of the memory. */
void pgx_set_clip(int32_t x, int32_t y, uint32_t w, uint32_t h);
/* Fills use the colour gradient instead of a colour. As in the original library the core starts it anew at the first
   visible pixel of every piece it draws: a rectangle whose upper left corner is clipped shows the start colour at the
   edge of the clip rectangle, and in a circle every row begins anew. With pgx_enable_anchored_gradient() the gradient
   starts at the upper left corner of the whole shape in any case. */
void pgx_enable_gradient(int enable);
void pgx_enable_anchored_gradient(int enable);
void pgx_enable_depth(int enable); /* no effect: neither variant has a depth unit */
uint32_t pgx_enable_aa(uint8_t e0, uint8_t e1, uint8_t e2, uint8_t e3); /* returns the previous flags */
uint32_t pgx_enable_aa_flags(uint32_t aa);
/* As in the original library this sets two bits of the draw command that have nothing to do with the direction: with
   PGX_CULL_CW no triangle and no quad is drawn, with PGX_CULL_CCW no rectangle. pgx_hide_triangles() leaves out the
   triangles and quads of one direction. */
void pgx_tri_cull(pgx_tri_cull_t cull);
/* for functions that take three or four corners as float, and for images on quads */
void pgx_hide_triangles(pgx_tri_cull_t direction);
void pgx_set_depth(float start, float dx, float dy);
/* Colour values 0..255 at the first pixel of the next shape and their change per pixel. For triangles and quads the
   first pixel is that of the top vertex. */
void pgx_set_gradient(float r_init, float g_init, float b_init, float a_init, float r_dx, float r_dy, float g_dx,
                      float g_dy, float b_dx, float b_dy, float a_dx, float a_dy);

/* Rectangle around all pixels drawn since the last call, both corners inclusive. Nothing drawn: maximum < minimum. Wait
   for the list first. */
void pgx_get_dirty_region(int* minx, int* miny, int* maxx, int* maxy);
void pgx_clear_dirty_region(void);     /* through the command list */
void pgx_clear_dirty_region_imm(void); /* at once */

typedef struct pgx_color_var_t_ {
    float r, g, b, a;
} pgx_color_var_t; /* 0..255 */

/* top left, top right, bottom right */
void pgx_interpolate_rect_colors(int x0, int y0, int w, int h, pgx_color_var_t* col0, pgx_color_var_t* col1,
                                 pgx_color_var_t* col2);
void pgx_interpolate_tri_colors(float x0, float y0, float x1, float y1, float x2, float y2, pgx_color_var_t* col0,
                                pgx_color_var_t* col1, pgx_color_var_t* col2);
void pgx_interpolate_tri_depth(float x0, float y0, float z0, float x1, float y1, float z1, float x2, float y2,
                               float z2);
/* Sets the matrix for a triangle. pgx_interpolate_tx_ty() ignores the size of the texture, as in the original library,
   so tx and ty are pixels. pgx_interpolate_texture() multiplies by it: 0..1 is the whole texture. */
void pgx_interpolate_tx_ty(float x0, float y0, float w0, float tx0, float ty0, float x1, float y1, float w1, float tx1,
                           float ty1, float x2, float y2, float w2, float tx2, float ty2, int tex_width,
                           int tex_height);
void pgx_interpolate_texture(float x0, float y0, float w0, float tx0, float ty0, float x1, float y1, float w1,
                             float tx1, float ty1, float x2, float y2, float w2, float tx2, float ty2, int tex_width,
                             int tex_height);

/* =============================================================== drawing. Set the blend mode first */
void pgx_clear(uint32_t rgba8888); /* the clip rectangle applies */
void pgx_clear_depth(uint32_t val);
void pgx_draw_line(int x0, int y0, int x1, int y1, uint32_t rgba8888);
void pgx_draw_line_aa(float x0, float y0, float x1, float y1, float w, uint32_t rgba8888);
void pgx_draw_circle(int x, int y, int r, uint32_t rgba8888);
void pgx_draw_circle_aa(float x, float y, float r, float w, uint32_t rgba8888);
void pgx_draw_rounded_rect(int x0, int y0, int w, int h, int r, uint32_t rgba8888);
void pgx_draw_rect(int x, int y, int w, int h, uint32_t rgba8888);
void pgx_fill_circle(int x, int y, int r, uint32_t rgba8888);
void pgx_fill_circle_aa(float x, float y, float r, uint32_t rgba8888);
void pgx_fill_triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t rgba8888);
void pgx_fill_rounded_rect(int x0, int y0, int w, int h, int r, uint32_t rgba8888);
void pgx_fill_rect(int x, int y, int w, int h, uint32_t rgba8888);
void pgx_fill_quad(int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3, uint32_t rgba8888); /* convex */
void pgx_fill_rect_f(float x, float y, float w, float h, uint32_t rgba8888);
void pgx_fill_quad_f(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, uint32_t rgba8888);
void pgx_fill_triangle_f(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t rgba8888);
/* stride in floats */
void pgx_fill_triangle_strip_f(float* vertices, int num_vertices, int stride, uint32_t rgba8888);
void pgx_fill_triangle_fan_f(float* vertices, int num_vertices, int stride, uint32_t rgba8888);
void pgx_draw_triangle_aa(float x0, float y0, float x1, float y1, float x2, float y2, float border_width,
                          uint32_t color);
/* Like the original library this one leaves the flags of pgx_enable_aa() changed: edges 0 and 2 are smooth afterwards.
 */
void pgx_draw_rounded_rect_aa(float x, float y, float w, float h, float r, float border_width, uint32_t rgba8888);
/* without this */
void pgx_stroke_rounded_rect_aa(float x, float y, float w, float h, float r, float border_width, uint32_t rgba8888);
void pgx_fill_rounded_rect_aa(float x, float y, float w, float h, float r, uint32_t rgba8888);
void pgx_draw_quad_aa(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3,
                      float border_width, uint32_t color);

/* Shapes without setting the colour or the texture matrix. "_fx": 16.16. "_aa": smooth outer edges */
void pgx_set_raster_color(uint32_t rgba8888);
void pgx_raster_pixel(int x, int y);
void pgx_raster_line(int x0, int y0, int x1, int y1);
void pgx_raster_rect(int x, int y, int w, int h);
void pgx_raster_rect_fx(int xfx, int yfx, int wfx, int hfx);
void pgx_raster_rect_f(float x, float y, float w, float h);
void pgx_raster_rounded_rect(int x0, int y0, int w, int h, int r);
void pgx_raster_triangle(int x0, int y0, int x1, int y1, int x2, int y2);
void pgx_raster_triangle_fx(int x0fx, int y0fx, int x1fx, int y1fx, int x2fx, int y2fx);
void pgx_raster_triangle_f(float x0, float y0, float x1, float y1, float x2, float y2);
/* The last triangle again with one corner moved, for strips and fans. Each of them draws. Only directly after a
   triangle: other shapes use the same registers. */
void pgx_raster_triangle_p0_f(float x0, float y0);
void pgx_raster_triangle_p1_f(float x1, float y1);
void pgx_raster_triangle_p2_f(float x2, float y2);
void pgx_raster_quad(int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3);
void pgx_raster_quad_fx(int x0fx, int y0fx, int x1fx, int y1fx, int x2fx, int y2fx, int x3fx, int y3fx);
void pgx_raster_quad_f(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3);
void pgx_raster_circle(float x, float y, float r);
void pgx_raster_circle_aa(float x, float y, float r);
void pgx_raster_stroked_circle(float x, float y, float r, float w);
void pgx_raster_stroked_circle_aa(float x, float y, float r, float w);
void pgx_raster_stroked_arc(float x0, float y0, float r, float w, float start_angle, float end_angle);
void pgx_raster_stroked_arc_aa(float x0, float y0, float r, float w, float start_angle, float end_angle);
/* PGX_AA_E0, _E2: smooth start, end */
void pgx_raster_stroked_arc_aa_mask(float x0, float y0, float r, float w, float start_angle, float end_angle,
                                    uint32_t aa_mask);

/* =============================================================== images. The source is the foreground texture of the
   blend mode */
#define PGX_ROT_000_CCW 0x0U
#define PGX_ROT_090_CCW 0x1U
#define PGX_ROT_180_CCW 0x2U
#define PGX_ROT_270_CCW 0x3U
#define PGX_ROT_000_CW  0x0U
#define PGX_ROT_270_CW  0x1U
#define PGX_ROT_180_CW  0x2U
#define PGX_ROT_090_CW  0x3U
#define PGX_MIR_VERT    0x4U
#define PGX_MIR_HOR     0x8U

typedef float pgx_matrix3x3_t[3][3];
typedef float pgx_matrix4x4_t[4][4];

void pgx_blit(int x, int y);
void pgx_blit_rounded(int x, int y, int r);
void pgx_blit_rect(int x, int y, int w, int h);
void pgx_blit_subrect(int dst_x, int dst_y, int w, int h, int src_x, int src_y);
void pgx_blit_rect_fit(int x, int y, int w, int h);
void pgx_blit_subrect_fit(int dst_x, int dst_y, int dst_w, int dst_h, int src_x, int src_y, int src_w, int src_h);
void pgx_blit_rotate_pivot(float cx, float cy, float px, float py, float degrees_cw);
void pgx_blit_rotate(int x, int y, uint32_t rotation);
void pgx_blit_rotate_partial(int sx, int sy, int sw, int sh, int x, int y, uint32_t rotation);
/* v: corner of the texture, 0 top left, clockwise */
void pgx_blit_tri_fit(float dx0, float dy0, int v0, float dx1, float dy1, int v1, float dx2, float dy2, int v2);
void pgx_blit_tri_uv(float dx0, float dy0, float dw0, float dx1, float dy1, float dw1, float dx2, float dy2, float dw2,
                     float sx0, float sy0, float sx1, float sy1, float sx2, float sy2);
void pgx_blit_quad_fit(float dx0, float dy0, float dx1, float dy1, float dx2, float dy2, float dx3, float dy3);
void pgx_blit_subrect_quad_fit(float dx0, float dy0, float dx1, float dy1, float dx2, float dy2, float dx3, float dy3,
                               int sx, int sy, int sw, int sh);
void pgx_blit_quad_m(float dx0, float dy0, float dx1, float dy1, float dx2, float dy2, float dx3, float dy3,
                     pgx_matrix3x3_t m);

/* =============================================================== transitions between two images
   step 0 shows the second image, 1 the first one. The other values of step are the way between them. */
typedef enum pgx_transition_e {
    PGX_TRANS_LINEAR_H,
    PGX_TRANS_CUBE_H,
    PGX_TRANS_INNERCUBE_H,
    PGX_TRANS_STACK_H,
    PGX_TRANS_LINEAR_V,
    PGX_TRANS_CUBE_V,
    PGX_TRANS_INNERCUBE_V,
    PGX_TRANS_STACK_V,
    PGX_TRANS_FADE,
    PGX_TRANS_FADE_ZOOM,
    PGX_TRANS_MAX,
    PGX_TRANS_NONE
} pgx_transition_t;

/* step: 0 to 1. They leave another blend mode behind, and those that fade (stack, fade, fade_zoom) another constant
   colour. The last two draw the same with every blending_mode. */
void pgx_transition(pgx_transition_t effect, pgx_tex_t initial, pgx_tex_t final, uint32_t blending_mode, float step,
                    int width, int height);
void pgx_transition_linear_hor(pgx_tex_t left, pgx_tex_t right, uint32_t blending_mode, float step, int width);
void pgx_transition_linear_ver(pgx_tex_t up, pgx_tex_t down, uint32_t blending_mode, float step, int height);
void pgx_transition_cube_hor(pgx_tex_t left, pgx_tex_t right, uint32_t blending_mode, float step, int width,
                             int height);
void pgx_transition_cube_ver(pgx_tex_t up, pgx_tex_t down, uint32_t blending_mode, float step, int width, int height);
void pgx_transition_innercube_hor(pgx_tex_t left, pgx_tex_t right, uint32_t blending_mode, float step, int width,
                                  int height);
void pgx_transition_innercube_ver(pgx_tex_t up, pgx_tex_t down, uint32_t blending_mode, float step, int width,
                                  int height);
void pgx_transition_stack_hor(pgx_tex_t left, pgx_tex_t right, float step, int width, int height);
void pgx_transition_stack_ver(pgx_tex_t up, pgx_tex_t down, float step, int width, int height);
void pgx_transition_fade(pgx_tex_t initial, pgx_tex_t final, uint32_t blending_mode, float step, int width, int height);
void pgx_transition_fade_zoom(pgx_tex_t initial, pgx_tex_t final, uint32_t blending_mode, float step, int width,
                              int height);

/* =============================================================== breakpoints and hold signals (not measured on
   hardware) */
void pgx_brk_enable(void);
void pgx_brk_disable(void);
int pgx_brk_add(void);        /* returns the number of the breakpoint */
int pgx_brk_wait(int brk_id); /* 0 or less: for any. Returns the number of the one reached, 0 = switched off */
void pgx_brk_continue(void);
void pgx_ext_hold_enable(uint32_t hold_id); /* 0..3 */
void pgx_ext_hold_disable(uint32_t hold_id);
void pgx_ext_hold_irq_enable(uint32_t hold_id);
void pgx_ext_hold_irq_disable(uint32_t hold_id);
void pgx_ext_hold_assert(uint32_t hold_id, int stop);
void pgx_ext_hold_deassert(uint32_t hold_id);
void pgx_ext_hold_assert_imm(uint32_t hold_id);
void pgx_ext_hold_deassert_imm(uint32_t hold_id);

/* =============================================================== mathematics */
#define PGX_E                    2.71828182845904523536f
#define PGX_LOG2E                1.44269504088896340736f
#define PGX_LOG10E               0.434294481903251827651f
#define PGX_LN2                  0.693147180559945309417f
#define PGX_LN10                 2.30258509299404568402f
#define PGX_PI                   3.14159265358979323846f
#define PGX_PI_2                 1.57079632679489661923f
#define PGX_PI_4                 0.785398163397448309616f
#define PGX_1_PI                 0.318309886183790671538f
#define PGX_2_PI                 0.636619772367581343076f
#define PGX_2_SQRTPI             1.12837916709551257390f
#define PGX_SQRT2                1.41421356237309504880f
#define PGX_SQRT1_2              0.707106781186547524401f
#define pgx_min2(a, b)           (((a) < (b)) ? (a) : (b))
#define pgx_max2(a, b)           (((a) > (b)) ? (a) : (b))
#define pgx_clamp(val, min, max) pgx_min2((max), pgx_max2((min), (val)))
#define pgx_abs(a)               (((a) < 0) ? (-(a)) : (a))
#define pgx_absf(a)              (((a) < 0.f) ? (-(a)) : (a))
#define pgx_floats_equal(x, y)   (pgx_absf((x) - (y)) <= 0.00001f * pgx_min2(pgx_absf(x), pgx_absf(y)))
#define pgx_float_is_zero(x)     (pgx_absf(x) <= 0.00001f)
#define pgx_deg_to_rad(d)        (0.0174532925199f * (d))
#define pgx_rad_to_deg(r)        (57.295779513f * (r))
#define pgx_i2fx(a)              ((a) * 0x10000)
#define pgx_floor(f)             ((int)(f) - ((int)(f) > (f)))
#define pgx_ceil(f)              ((int)(f) + ((int)(f) < (f)))
#define pgx_truncf(x)            ((x) < 0.0f ? pgx_ceil(x) : pgx_floor(x))
#define pgx_fmod(x, y)           ((x) - pgx_truncf((x) / (y)) * (y))
float pgx_sin(float angle_degrees); /* error up to 4e-5, the same values as the original library */
float pgx_cos(float angle_degrees);
float pgx_tan(float angle_degrees);
float pgx_sin_r(float angle_radians);
float pgx_cos_r(float angle_radians);
float pgx_tan_r(float angle_radians);
/* Fast and rough, with the values of the original library. The functions of <math.h> are the exact ones. Largest
   errors: pgx_atan 0.3 degrees, pgx_atan2 4.1 degrees, pgx_pow 25 % for y from -3 to 3 and more beyond, pgx_sqrt 0.18
   %. Not for negative x in pgx_sqrt and pgx_pow. */
float pgx_atan(float x);           /* degrees */
float pgx_atan2(float y, float x); /* -180..180 degrees; 90 for 0, 0 */
float pgx_atan2_r(float y, float x);
float pgx_pow(float x, float y);
float pgx_sqrt(float x);
int pgx_f2fx(float f); /* 16.16, rounded, limited to the range */

void pgx_mat3x3_load_identity(pgx_matrix3x3_t m);
void pgx_mat3x3_copy(pgx_matrix3x3_t m, pgx_matrix3x3_t _m);      /* m = _m */
void pgx_mat3x3_translate(pgx_matrix3x3_t m, float tx, float ty); /* these apply to points after what m already does */
void pgx_mat3x3_scale(pgx_matrix3x3_t m, float sx, float sy);
void pgx_mat3x3_shear(pgx_matrix3x3_t m, float shx, float shy);
void pgx_mat3x3_mirror(pgx_matrix3x3_t m, int mx, int my);      /* mx: y becomes -y, my: x becomes -x */
void pgx_mat3x3_rotate(pgx_matrix3x3_t m, float angle_degrees); /* clockwise on the screen */
void pgx_mat3x3_rotate2(pgx_matrix3x3_t m, float cosa, float sina);
/* These two replace the two upper rows of m, whatever it was. The result leads from the screen to an image that is
   turned clockwise around the point x, y, so its own turn is the other way round. */
void pgx_mat3x3_rotate_pivot(pgx_matrix3x3_t m, float angle_degrees, float x, float y);
void pgx_mat3x3_scale_rotate_pivot(pgx_matrix3x3_t m, float sx, float sy, float angle_degrees, float x, float y);
void pgx_mat3x3_mul(pgx_matrix3x3_t m, pgx_matrix3x3_t _m); /* m = m * _m */
void pgx_mat3x3_mul_vec(pgx_matrix3x3_t m, float* x, float* y);
void pgx_mat3x3_mul_vec_affine(pgx_matrix3x3_t m, float* x, float* y);
void pgx_mat3x3_adj(pgx_matrix3x3_t m);
void pgx_mat3x3_div_scalar(pgx_matrix3x3_t m, float s);
int pgx_mat3x3_invert(pgx_matrix3x3_t m); /* 0 = done, else m is unchanged */
int pgx_mat3x3_square_to_quad(float dx0, float dy0, float dx1, float dy1, float dx2, float dy2, float dx3, float dy3,
                              pgx_matrix3x3_t m);
int pgx_mat3x3_quad_to_rect(int width, int height, float sx0, float sy0, float sx1, float sy1, float sx2, float sy2,
                            float sx3, float sy3, pgx_matrix3x3_t m);

void pgx_mat4x4_load_identity(pgx_matrix4x4_t m);
void pgx_mat4x4_mul(pgx_matrix4x4_t m, pgx_matrix4x4_t m_l, pgx_matrix4x4_t m_r);
void pgx_mat4x4_copy(pgx_matrix4x4_t m_l, pgx_matrix4x4_t m_r); /* m_l = m_r */
void pgx_mat4x4_mul_vec(pgx_matrix4x4_t m, float* x, float* y, float* z, float* w);
void pgx_mat4x4_translate(pgx_matrix4x4_t m, float tx, float ty, float tz);
void pgx_mat4x4_scale(pgx_matrix4x4_t m, float sx, float sy, float sz);
void pgx_mat4x4_rotate_X(pgx_matrix4x4_t m, float angle_degrees);
void pgx_mat4x4_rotate_Y(pgx_matrix4x4_t m, float angle_degrees);
void pgx_mat4x4_rotate_Z(pgx_matrix4x4_t m, float angle_degrees);
void pgx_mat4x4_load_perspective(pgx_matrix4x4_t m, float fovy_degrees, float aspect, float nearVal, float farVal);
/* the original sets the last element to 1, which is wrong */
void pgx_mat4x4_load_perspective_rh(pgx_matrix4x4_t m, float fovy_degrees, float aspect, float nearVal, float farVal);
/* the same with 0, correct */
void pgx_mat4x4_perspective_rh(pgx_matrix4x4_t m, float fovy_degrees, float aspect, float nearVal, float farVal);
void pgx_mat4x4_load_ortho(pgx_matrix4x4_t m, float left, float right, float bottom, float top, float nearVal,
                           float farVal);
void pgx_mat4x4_load_ortho_2d(pgx_matrix4x4_t m, float left, float right, float bottom, float top);
/* Writes the first three rows only; load the identity before. */
void pgx_mat4x4_look_at_rh(pgx_matrix4x4_t m, float eye_x, float eye_y, float eye_z, float center_x, float center_y,
                           float center_z, float up_x, float up_y, float up_z);
int pgx_mat4x4_obj_to_win_coords(pgx_matrix4x4_t mvp, float x_orig, float y_orig, int width, int height, float nearVal,
                                 float farVal, float* x, float* y, float* z, float* w);

/* Easing curves, input and output 0..1 */
float pgx_ez_linear(float p);
float pgx_ez_quad_in(float p);
float pgx_ez_quad_out(float p);
float pgx_ez_quad_in_out(float p);
float pgx_ez_cub_in(float p);
float pgx_ez_cub_out(float p);
float pgx_ez_cub_in_out(float p);
float pgx_ez_quar_in(float p);
float pgx_ez_quar_out(float p);
float pgx_ez_quar_in_out(float p);
float pgx_ez_quin_in(float p);
float pgx_ez_quin_out(float p);
float pgx_ez_quin_in_out(float p);
float pgx_ez_sin_in(float p);
float pgx_ez_sin_out(float p);
float pgx_ez_sin_in_out(float p);
float pgx_ez_circ_in(float p);
float pgx_ez_circ_out(float p);
float pgx_ez_circ_in_out(float p);
float pgx_ez_exp_in(float p);
float pgx_ez_exp_out(float p);
float pgx_ez_exp_in_out(float p);
float pgx_ez_elast_in(float p);
float pgx_ez_elast_out(float p);
float pgx_ez_elast_in_out(float p);
float pgx_ez_back_in(float p);
float pgx_ez_back_out(float p);
float pgx_ez_back_in_out(float p);
float pgx_ez_bounce_out(float p);
float pgx_ez_bounce_in(float p);
float pgx_ez_bounce_in_out(float p);
float pgx_ez(float A, float B, float steps, float cur_step, float (*ez_func)(float p)); /* from A to B */

#ifdef __cplusplus
}
#endif
#include "pgx_nema_names.h"
#endif
