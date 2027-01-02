/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
/* clang-format off */
/* Platform code for STM32 with NeoChrom GPU ("GPU2D"). One of these is required:
 *
 *   -DPGX_PORT_STM32H7S7      registers only, no HAL and no CMSIS needed
 *   -DPGX_PORT_STM32U5G9      the same for this chip
 *   -DPGX_PORT_STM32_HAL='"stm32u5xx_hal.h"'      any chip for which ST's HAL has a GPU2D driver; the value is the
 *                             name of its header
 *
 * and these are optional:
 *
 *   -DPGX_GPU2D_HANDLE=...    HAL only: name of the GPU2D_HandleTypeDef (default hgpu2d, as made by STM32CubeMX)
 *   -DPGX_HEAP_SIZE=...       bytes for command lists, buffers and the ring (default 256 KB, a static array)
 *   -DPGX_HEAP_ADDRESS=...    use this memory instead of an array
 *   -DPGX_WAIT()=...          what to do while waiting for the GPU, for example a call that yields to other tasks
 *                             (default: nothing)
 *   -DPGX_TIMEOUT=...         rounds of PGX_WAIT() until a wait gives up with -1 (default: never)
 *
 * The code polls and needs no interrupt. With an operating system, replace the functions marked "weak": the mutexes if
 * several tasks use the library, pgx_wait_irq_cl() if tasks should sleep while they wait.
 *
 * STM32H7S7: the data cache is written back in pgx_buffer_flush(). Before the CPU reads what the GPU has drawn, call
 * pgx_port_invalidate(), or keep such memory out of the cache. Textures in cached memory that the CPU has written need
 * pgx_port_clean(). Reading addresses 0x25000000 to 0x25ffffff while the GFXMMU has no clock stops this chip, even if
 * it is only a speculative read of the CPU (ST errata sheet ES0596, 2.2.17). This code switches the clock on; closing
 * the range in the MPU as well is up to the application.
 *
 * With the HAL, HAL_GPU2D_Init() has to run before pgx_init(); it switches on the clock. If the GPU2D interrupt is
 * enabled, its handler has to call HAL_GPU2D_IRQHandler(). The cache of the CPU core is taken care of as described
 * above. Cache peripherals outside the core (DCACHE1, DCACHE2 of the STM32U5) are not: they are up to the application.
 */
/* clang-format on */
#if defined(__GNUC__) && !defined(__clang__)
/* whatever the project is built with; and no calls of memcpy() and memset(), which may be slow, in place of loops */
#pragma GCC optimize("O3", "no-tree-loop-distribute-patterns", "align-functions=16")
#endif

#include "pgx.h"
#include "pgx_port.h"
#include <string.h>

#if defined(PGX_PORT_STM32_HAL)
#include PGX_PORT_STM32_HAL
#ifndef PGX_GPU2D_HANDLE
#define PGX_GPU2D_HANDLE hgpu2d
#endif
extern GPU2D_HandleTypeDef PGX_GPU2D_HANDLE;
#define GPU_BASE ((uint32_t)PGX_GPU2D_HANDLE.Instance)
#if defined(__DCACHE_PRESENT) && __DCACHE_PRESENT
#define CORE_CACHE
#endif
#elif defined(PGX_PORT_STM32H7S7)
#define CORE_CACHE
#define GPU_BASE    0x52014000u
#define RCC_ENR     (*(volatile uint32_t*)0x58024534u)
#define RCC_RSTR    (*(volatile uint32_t*)0x5802447cu)
#define EXTRA_CLOCK (1u << 19) /* GFXMMU */
#elif defined(PGX_PORT_STM32U5G9)
#define GPU_BASE    0x4002f000u
#define RCC_ENR     (*(volatile uint32_t*)0x46020c88u)
#define RCC_RSTR    (*(volatile uint32_t*)0x46020c60u)
#define EXTRA_CLOCK 0u
#else
#error "define PGX_PORT_STM32H7S7, PGX_PORT_STM32U5G9 or PGX_PORT_STM32_HAL"
#endif
#define GPU_BIT (1u << 20)

#ifndef PGX_HEAP_SIZE
#define PGX_HEAP_SIZE (256 * 1024)
#endif
#ifndef PGX_WAIT
#define PGX_WAIT() ((void)0)
#endif
#ifndef PGX_TIMEOUT
#define PGX_TIMEOUT 0
#endif
#define LIMIT ((uint32_t)(PGX_TIMEOUT) ? (uint32_t)(PGX_TIMEOUT) : 0xffffffffu)
#define WEAK  __attribute__((weak))

static inline void barrier(void) {
    __asm volatile("dsb 0xf" ::: "memory");
}

#ifdef PGX_HEAP_ADDRESS
#define heap ((void*)(PGX_HEAP_ADDRESS))
#else
static uint8_t heap[PGX_HEAP_SIZE] __attribute__((aligned(32)));
#endif
static pgx_ringbuffer_t ring;

static inline uint32_t reg_read(uint32_t reg) {
    return *(volatile uint32_t*)(GPU_BASE + reg);
}

uint32_t pgx_reg_read(uint32_t reg) {
    return reg_read(reg);
}

/* What the GPU is going to read was completed by the barrier in pgx_port_clean(). */
void pgx_reg_write(uint32_t reg, uint32_t value) {
    *(volatile uint32_t*)(GPU_BASE + reg) = value;
}

/* ------------------------------------------------------------------ data cache of the core */
#ifdef CORE_CACHE
#define LINE 32u /* bytes of a cache line, Cortex-M7 and M55 */

static void lines(uint32_t reg, const void* p, size_t n) {
    barrier();
    if (!n || !(*(volatile uint32_t*)0xe000ed14u & 1u << 16))
        return; /* cache is off */

    uint32_t a = (uint32_t)(uintptr_t)p & ~(LINE - 1), end = (uint32_t)(uintptr_t)p + (uint32_t)n;
    for (; a < end; a += LINE)
        *(volatile uint32_t*)reg = a;
    barrier();
    __asm volatile("isb 0xf" ::: "memory");
}

void pgx_port_clean(const void* p, size_t n) {
    lines(0xe000ef68u, p, n);
}

/* written back first, so that neighbours survive */
void pgx_port_invalidate(void* p, size_t n) {
    lines(0xe000ef70u, p, n);
}
#else
void pgx_port_clean(const void* p, size_t n) {
    (void)p;
    (void)n;
    barrier();
}

void pgx_port_invalidate(void* p, size_t n) {
    (void)p;
    (void)n;
    barrier();
}
#endif

/* ------------------------------------------------------------------ start */
int32_t pgx_sys_init(void) {
#ifdef PGX_PORT_STM32_HAL
    if (HAL_GPU2D_GetState(&PGX_GPU2D_HANDLE) == HAL_GPU2D_STATE_RESET)
        return -1;
#ifdef __HAL_RCC_GFXMMU_CLK_ENABLE
    __HAL_RCC_GFXMMU_CLK_ENABLE(); /* see the erratum above */
#endif
#else
    RCC_ENR |= GPU_BIT | EXTRA_CLOCK;
    (void)RCC_ENR;
    barrier();
    RCC_RSTR |= GPU_BIT;
    barrier();
    RCC_RSTR &= ~GPU_BIT;
    barrier();
    (void)RCC_RSTR;
#endif

    if (pgx_malloc_init_pool_aligned(0, heap, (uintptr_t)heap, PGX_HEAP_SIZE, 1, 32)) /* lines of the cache */
        return -1;

    ring.bo = pgx_buffer_create(4096);

    return ring.bo.base_virt ? pgx_rb_init(&ring, 1) : -1;
}

/* ------------------------------------------------------------------ waiting */
WEAK int pgx_wait_irq_cl(int id) {
    if (id < 0)
        return 0;

    /* The numbers have 24 bits. A job that is older than the ring can hold was done long ago. */
    const uint32_t jobs = (uint32_t)ring.bo.size / 48u;
    if ((((uint32_t)ring.last_submission_id - (uint32_t)id) & PGX_SUBMISSION_ID_MASK) > jobs)
        return 0;

    /* A short loop that leaves the memory alone, since the GPU needs it */
    for (uint32_t n = 0; ((reg_read(0x148u) - (uint32_t)id) & 0x800000u) != 0; n += LIMIT != 0xffffffffu) {
        if (n >= LIMIT)
            return -1;

        PGX_WAIT();
    }

    return 0;
}

WEAK int pgx_wait_irq(void) {
    return pgx_wait_irq_cl(ring.last_submission_id);
}

WEAK int pgx_wait_irq_brk(int id) {
    for (uint32_t n = 0;; n += LIMIT != 0xffffffffu) {
        uint32_t v = pgx_reg_read(0x080u);
        if (v && (id == 0 || v == (uint32_t)id))
            return 0;
        if (n >= LIMIT)
            return -1;

        PGX_WAIT();
    }
}

/* ------------------------------------------------------------------ memory */
pgx_buffer_t pgx_buffer_create_pool(int pool, int size) {
    pgx_buffer_t bo;
    memset(&bo, 0, sizeof bo);
    bo.fd = -1;
    bo.base_virt = pgx_malloc_pool(pool, size);
    if (bo.base_virt) {
        bo.size = size;
        bo.base_phys = pgx_virt2phys(bo.base_virt);
    }

    return bo;
}

pgx_buffer_t pgx_buffer_create(int size) {
    return pgx_buffer_create_pool(0, size);
}

void* pgx_buffer_map(pgx_buffer_t* bo) {
    return bo->base_virt;
}

void pgx_buffer_unmap(pgx_buffer_t* bo) {
    (void)bo;
}

void pgx_buffer_destroy(pgx_buffer_t* bo) {
    pgx_free(bo->base_virt);
    bo->base_virt = 0;
    bo->base_phys = 0;
    bo->size = 0;
}

uintptr_t pgx_buffer_phys(pgx_buffer_t* bo) {
    return bo->base_phys;
}

void pgx_buffer_flush(pgx_buffer_t* bo) {
    pgx_port_clean(bo->base_virt, (size_t)bo->size);
}

WEAK void* pgx_host_malloc(size_t n) {
    return pgx_malloc((int)n);
}

WEAK void pgx_host_free(void* p) {
    pgx_free(p);
}

WEAK int pgx_mutex_lock(int id) {
    (void)id;
    return 0;
}

WEAK int pgx_mutex_unlock(int id) {
    (void)id;
    return 0;
}
