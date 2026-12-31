/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 Malte Langermann */
__stack = 0x20040000;
/* The code lies in SRAM1 behind the stack, but the processor sees it at 0x0A040000 through the instruction cache, as fast as it would be in
   the flash; see boot() in main.c. The pictures and the heap come first in SRAM3 to SRAM5, so that programs can be compared: the time for a
   texture depends on where it lies in the memory. */
MEMORY { CODE (rx) : ORIGIN = 0x0A040000, LENGTH = 512K
 LOAD (rw) : ORIGIN = 0x20040000, LENGTH = 512K
 BOOT (rwx) : ORIGIN = 0x200C0000, LENGTH = 64K
 DATA (rw) : ORIGIN = 0x200D0000, LENGTH = 1664K }
SECTIONS { .boot : { KEEP(*(.vec)) *(.boot*) . = ALIGN(4); } >BOOT
 .text : { *(.text*) . = ALIGN(4); } >CODE AT>LOAD
 .ARM.exidx : { *(.ARM.exidx*) } >BOOT
 .bss (NOLOAD) : { __bss_start__ = .; *(.bss.test_mem) *(.bss.heap) *(.bss*) *(COMMON) . = ALIGN(4); __bss_end__ = .; } >DATA
 .data : { *(.rodata*) *(.data*) . = ALIGN(4); } >DATA }
