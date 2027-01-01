/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
__stack = 0x20010000;
/* The pictures and the heap come first, so that programs can be compared: the time for a texture depends on where it lies in the memory. */
/* code in the AXI SRAM, where the GPU sees the pictures as well; stack in the DTCM */
MEMORY { ITCM (rwx) : ORIGIN = 0x00000400, LENGTH = 63K
 CODE (rwx) : ORIGIN = 0x24000000, LENGTH = 192K
 DATA (rw) : ORIGIN = 0x24030000, LENGTH = 264K }
/* the functions of the compiler's libraries and the vector test cases in the ITCM, as the AXI SRAM is almost full */
SECTIONS { .itcm : { *(.text.v_*) *libm*.a:*(.text*) *libc*.a:*(.text*) *libg*.a:*(.text*) . = ALIGN(4); } >ITCM
 .text : { KEEP(*(.vec)) *(.text*) *(.rodata*) *(.data*) . = ALIGN(4); } >CODE .ARM.exidx : { *(.ARM.exidx*) } >CODE
 .bss (NOLOAD) : { __bss_start__ = .; *(.bss.test_mem) *(.bss.heap) *(.bss*) *(COMMON) . = ALIGN(4); __bss_end__ = .; } >DATA }
