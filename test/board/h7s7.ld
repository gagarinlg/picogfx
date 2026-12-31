__stack = 0x20010000;
/* code in the AXI SRAM, where the GPU sees the pictures as well; stack in the DTCM */
MEMORY { CODE (rwx) : ORIGIN = 0x24000000, LENGTH = 144K
 DATA (rw) : ORIGIN = 0x24024000, LENGTH = 312K }
SECTIONS { .text : { KEEP(*(.vec)) *(.text*) *(.rodata*) *(.data*) . = ALIGN(4); } >CODE .ARM.exidx : { *(.ARM.exidx*) } >CODE
 .bss (NOLOAD) : { __bss_start__ = .; *(.bss*) *(COMMON) . = ALIGN(4); __bss_end__ = .; } >DATA }
