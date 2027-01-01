/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
#ifndef TEST_H
#define TEST_H
#include <stdint.h>
#define FBW 128
#define FBH 128
extern uint8_t test_mem[];      /* frame buffer, sources */
#define FB   ((uint32_t)(uintptr_t)test_mem)                  /* 128 x 128, RGBA8888 */
#define SRCA (FB + 0x10000)                                    /* 64 x 64, RGBA8888, partly transparent */
#define SRCB (FB + 0x14000)                                    /* 64 x 64, RGBA8888, opaque */
#define SRCI (FB + 0x18000)                                    /* 64 x 64, L8 */
#define SRCP (FB + 0x19000)                                    /* 256 x 1, RGBA8888, palette */
#define SRC4 (FB + 0x19400)                                    /* 64 x 64, A4 */
#define SRC8 (FB + 0x1a000)                                    /* 64 x 64, A8 */
#define SRC5 (FB + 0x1b000)                                    /* 64 x 64, RGB565 */
#ifndef TESTMEM
#define TESTMEM 0x40000
#endif
typedef struct test_case_s { const char *name; void (*run)(void); int tolerance; } test_case;
extern const test_case test_cases[];
void test_reset(void);          /* fill the memory, bind the target */
#endif
