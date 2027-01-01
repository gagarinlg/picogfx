/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
__stack = 0x20010000;
/* The pictures and the heap come first, so that programs can be compared: the time for a texture depends on where it lies in the memory. */
/* code in the AXI SRAM, where the GPU sees the pictures as well; stack in the DTCM */
MEMORY { ITCM (rwx) : ORIGIN = 0x00000400, LENGTH = 63K
 CODE (rwx) : ORIGIN = 0x24000000, LENGTH = 176K
 DATA (rw) : ORIGIN = 0x2402c000, LENGTH = 280K }
/* the functions of the compiler's libraries, the test cases and some functions without counterpart in the original in the ITCM, as the AXI SRAM is almost full */
SECTIONS { .itcm : { *(.text.[abcefrtv]_*) *(.text.main) *(.text.pgx_image_* .text.pgx_shadow_* .text.pgx_cl_check* .text.pgx_blit_mesh* .text.pgx_vg_generate*) *libm*.a:*(.text*) *libc*.a:*(.text*) *libg*.a:*(.text*) . = ALIGN(4); } >ITCM
 .text : { KEEP(*(.vec)) *(.text*) *(.rodata*) *(.data*) . = ALIGN(4); } >CODE .ARM.exidx : { *(.ARM.exidx*) } >CODE
 .bss (NOLOAD) : { __bss_start__ = .; *(.bss.test_mem) *(.bss.heap) *(.bss*) *(COMMON) . = ALIGN(4); __bss_end__ = .; } >DATA }
