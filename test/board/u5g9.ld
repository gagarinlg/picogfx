/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
__stack = 0x20040000;
/* code in SRAM1 behind the stack, everything else in SRAM3 to SRAM5 */
MEMORY { CODE (rwx) : ORIGIN = 0x20040000, LENGTH = 512K
 DATA (rw) : ORIGIN = 0x200D0000, LENGTH = 1664K }
SECTIONS { .text : { KEEP(*(.vec)) *(.text*) *(.rodata*) *(.data*) . = ALIGN(4); } >CODE .ARM.exidx : { *(.ARM.exidx*) } >CODE
 .bss (NOLOAD) : { __bss_start__ = .; *(.bss.test_mem) *(.bss.heap) *(.bss*) *(COMMON) . = ALIGN(4); __bss_end__ = .; } >DATA }
