# Nema pico (STM32 GPU2D / NeoChrom) Hardware Reference Manual

| | |
|---|---|
| Document type | Unofficial reference manual, written from measurements |
| Revision | 2.14, 2 January 2027 |
| Reference device | STM32H7S7 on an STM32H7S78-DK board |
| Second device | STM32U5G9 on an STM32U5G9J-DK2 board, core variant with vector unit, section 11 |
| Core identification | IDREG `0x86362000`, CONFIG `0xf4010104`, CONFIGH `0x00000023` |
| Audience | Authors of drivers, assemblers, compilers and emulators |

This document is not affiliated with, endorsed by or derived from documentation of STMicroelectronics or Think Silicon. NeoChrom, STM32 and Nema are names of their respective owners and are used for identification only. Section 12.3 contains legal notes.

## Contents
1. [Introduction](#1-introduction)
2. [Functional overview](#2-functional-overview)
3. [Command processor](#3-command-processor)
4. [Register reference](#4-register-reference)
5. [Fragment processor](#5-fragment-processor)
6. [Texture unit](#6-texture-unit)
7. [Rasteriser](#7-rasteriser)
8. [Raster operation unit (ROP)](#8-raster-operation-unit-rop)
9. [Programming guide](#9-programming-guide)
10. [Performance](#10-performance)
11. [Core variants](#11-core-variants)
12. [Validation, limitations and legal notes](#12-validation-limitations-and-legal-notes)

Appendices: [A. Register index](#appendix-a-register-index), [B. Notes on the vendor library](#appendix-b-notes-on-the-vendor-library), [C. Tools](#appendix-c-tools), [D. Revision history](#appendix-d-revision-history)

---

## 1. Introduction

### 1.1 Scope
This manual describes the 2.5D graphics core that STMicroelectronics calls GPU2D or NeoChrom, as found in the STM32H7S7. It is detailed enough to write a driver, an assembler or a compiler without the vendor library.

Other variants of the core are covered in section 11 only. The variant with vector graphics unit (PVG) was measured on an STM32U5G9; statements marked M5 come from there. No other variant has been measured.

### 1.2 Evidence levels
Every statement can be traced to one of these sources. The mark appears in the column "Src" or in parentheses.

| Mark | Source |
|---|---|
| **M** | Measured on the reference device |
| **M5** | Measured on the second device, the STM32U5G9 |
| **L** | Observed in command lists that the vendor library produces when it is executed; the effect was not measured separately |
| **H** | Name or number taken from a public vendor header |
| **V** | Register documentation published by Ambiq for its chips with a core of the same family; not necessarily valid here |
| **S** | Static analysis (disassembly) of the vendor library |
| **?** | Unknown, or an interpretation |

"No effect found" means that none of the tests in section 12 showed an effect. It does not prove that no effect exists.

### 1.3 Notation
| Notation | Meaning |
|---|---|
| `0x104` | Register offset from the GPU base address |
| `[31:16]` | Bit field, most significant bit first. Bit 0 is the least significant bit |
| `r0.rgb`, `C1.a` | Channels of a program register or constant |
| `hhhhhhhh_llllllll` | 64-bit program word, high half first |
| `x >> n` | Logical shift; `clamp(v)` limits v to 0..255 |
| 16.16, 12.4 | Signed fixed point with 16 or 4 fraction bits |

All registers are 32 bits wide. Memory is little-endian. In 32-bit colour values of the core, r is in bits [7:0], g in [15:8], b in [23:16] and a in [31:24].

### 1.4 Abbreviations
| Term | Meaning |
|---|---|
| CKEY | Colour key |
| IMEM | Instruction memory of the fragment processor |
| PVG | Core variant with vector graphics unit, marketed as NeoChromVG |
| ROP | Raster operation unit, blends program output with the destination |
| TEX0..TEX3 | Texture units; TEX0 is the default render target |

---

## 2. Functional overview

```
 CPU ──► ring buffer ──► command processor ──► registers
              │                 │
              └─ command lists ─┘
                                ▼
  rasteriser ──► fragment processor ──► ROP ──► render target (TEX0..TEX3)
  (clip, edges,   (16 words, r0..r3,    (blend,
   coverage)       C0..C3)               colour key)
                     ▲
                     └── texture unit (TEX0..TEX3)
```

1. The CPU writes *command lists*, pairs of register offset and value, to memory. It starts them through a *ring buffer*.
2. A write to DRAW_CMD rasterises one line, rectangle, triangle or quad inside the clip rectangle.
3. For each pixel the fragment processor runs a program of at most 16 words of 64 bits (32 words on the STM32U5G9).
4. The program reads up to four textures, computes on 8-bit channels, may discard the pixel, and writes its result to a texture unit, normally TEX0.
5. The ROP can blend that result with the destination.

### 2.1 Characteristics of the reference device
| Property | Value | Src |
|---|---|---|
| Instruction memory | 16 words of 64 bits; 32 words on the STM32U5G9 (M5) | M |
| Program registers | 4 (r0..r3), 4 x 8 bits each | M |
| Program constants | 4 (C0..C3), 4 x 8 bits each | M |
| Texture units | 4, each readable and writable | M |
| Flow control | none: no branches, loops or calls; pixels can be discarded | M |
| State shared between pixels | none, except through textures | M |
| Texture coordinates | signed 12.4 fixed point | M |
| Vertex coordinates | signed 16.16 fixed point | M |
| Transformation | 3 x 3 matrix with perspective division | M |
| Anti-aliasing | per edge, 16 coverage steps | M |
| Depth unit, second clip rectangle, vector unit | not present | M |

### 2.2 Integration in the STM32H7S7
| Item | Value | Src |
|---|---|---|
| Base address | `0x52014000` | M, H |
| Clock enable | RCC_AHB5ENR (`0x58024534`) bit 20, GPU2DEN | M, H |
| Reset | RCC_AHB5RSTR (`0x5802447C`) bit 20, GPU2DRST | M, H |
| Interrupts | GPU2D_IRQn = 149, GPU2D_ER_IRQn = 150 | H |

The core reads and writes memory directly. The Cortex-M7 data cache must be cleaned for command lists, ring buffer and textures before a job starts (M). It must be invalidated for render targets before the CPU reads them.

**System stop outside the GPU.** On the STM32H7S7 any read of the GFXMMU range `0x25000000` to `0x25ffffff` while the GFXMMU clock is off stops the whole chip, including debug access (ST errata sheet ES0596 rev 11, section 2.2.17). According to ST, speculative reads by the CPU are enough, so correct code can be affected. Reproduced on the board with one debugger read (M). With the clock enabled (RCC_AHB5ENR bit 19, GFXMMUEN) the same read returns 0 and the program keeps running (M). Enable this clock and close the range in the MPU, even if the GFXMMU is not used.

---

## 3. Command processor

### 3.1 Command format
A command is a pair of 32-bit words:

| Word | Bits | Field | Src |
|---|---|---|---|
| 0 | [31:24] | Hold flag. `0x00` = continue, `0xff` = wait until the preceding work allows the next command | L, exact condition ? |
| 0 | [23:0] | Register offset. `0x200f4` is used for the list length in a ring entry; bits [19:16] are described in section 3.5 | L |
| 1 | [31:0] | Value | M |

The library sets the hold flag on DRAW_CMD writes and on the two commands that close a ring entry. This manual uses the same convention.

### 3.2 Ring buffer and job layout
The ring buffer lies in memory. One job takes 12 words (48 bytes):

| Words | Command | Purpose | Src |
|---|---|---|---|
| 0, 1 | `0x000000f0` = list address | select the command list | M |
| 2, 3 | `0x000200f4` = length | length of the list in 32-bit words; starts execution | M |
| 4, 5 | `0x00000148` = job number | written after the list is finished | M |
| 6, 7 | `0x000000f8` = 1 | raise the interrupt | M |
| 8, 9 | `0xff0000f0` = next ring address | continue in the ring | M |
| 10, 11 | `0xff0000f4` = `0x1000` | remaining ring size | M |

**Jobs must start at multiples of 16 bytes.** Otherwise every second job hangs (M).

### 3.3 Initialisation
After enabling the clock and releasing the reset, write in this order (M):

| Step | Register | Value |
|---|---|---|
| 1 | CLID `0x148` | 0 |
| 2 | CMDRINGSTOP `0x0ec` | ring address \| 6 |
| 3 | CMDADDR `0x0f0` | ring address |
| 4 | CMDSIZE `0x0f4` | `0x1000` |
| 5 | CMDSTATUS `0x0e8` | 0 |
| 6 | STATUS `0x0fc` | 0 |
| 7 | `0x388` | 1 |

Then write all nine matrix registers. **They hold no useful value after power-up, and a GPU reset does not set them** (M).

### 3.4 Submission and completion
1. Write the job to the ring and clean the data cache for ring, list and textures.
2. Write CMDRINGSTOP = (address after the first four words of the job) | 4.
3. Write CMDRINGSTOP = (end of the job) | 4.
4. The job is complete when CLID reads the job number. Alternatively use the interrupt.

The library also continues a list at another address by writing `0x0f0` and `0x0f4` inside the list (L).

### 3.5 Jumps, calls and returns in command lists
Bits 16 to 19 of command word 0 control the command processor (M, M5: same results on both devices). Write the list address to `0x0f0` first, then:

| Word 0 | Effect |
|---|---|
| `0x000000f4`, value = length | Jump: execution continues there and does not come back |
| `0x000200f4`, value = length | Call: after the called list the next command of the caller follows. Calls can be nested; two levels were tested |
| bit 18 set, any offset and value | Return: ends this list and continues in the caller. The value is not written. Set bit 16 as well, that is, use `0x00050000`: with bit 18 alone a driver did not get back reliably |
| bit 19 set, any offset and value | Ends all nested lists at once; the ring continues with the next entry. The value is not written |
| bit 16 set | The register is not written. With offset `0x0f4` the core hangs |

A ring entry is therefore a call from the ring. Frequently used state or shapes can be kept as fixed lists and called.

---

## 4. Register reference

Access: R = read by software, W = written by software. Reading back registers marked W was not checked systematically. "–" as a name means that no name is given here.

### 4.1 Texture units
n = 0..3, one block of 16 bytes per unit.

| Offset | Name | Access | Content | Src |
|---|---|---|---|---|
| 0x000 + 16n | TEXn_BASE | W | Memory address | M |
| 0x004 + 16n | TEXn_FSTRIDE | W | [31:24] format (section 6.1), [23:16] mode (section 6.2), [15:0] line length in bytes | M |
| 0x008 + 16n | TEXn_RESXY | W | [31:16] height, [15:0] width | M |
| 0x01c | TEX_COLOR | W | r, g, b returned by alpha-only formats; also the border colour | M |
| 0x00c, 0x02c, 0x03c | – | RW | Same slot as TEX_COLOR for units 0, 2 and 3; no effect found | M |

### 4.2 Fragment program
| Offset | Name | Access | Content | Src |
|---|---|---|---|---|
| 0x0c4 | IMEM_ADDR | W | Word index for the next load; increments after each load | M |
| 0x0c8 | IMEM_DATAL | W | Low half of a program word | M |
| 0x0cc | IMEM_DATAH | W | High half; writing it stores the word | M |
| 0x11c | CODEPTR | W | Program start and texel preload, see below | M |
| 0x200, 0x204, 0x208, 0x20c | C0..C3 | W | Program constants: r in [7:0], g in [15:8], b in [23:16], a in [31:24] | M |
| 0x210, 0x214 | FRAG_CONADDR, FRAG_CONDATA | W | No effect found. The library has unused functions that set constants in half precision (`0x210` = reg + (0x10 << channel)) or single precision (reg + (0x30 << channel)), value in `0x214` | M, L |

IMEM addresses wrap modulo 16: loading a 17th word replaces the first (M). On the STM32U5G9 they wrap modulo 32 (M5).

**CODEPTR (0x11c)**

| Bits | Field | Src |
|---|---|---|
| [4:0] | Start address, 0..31. Only the low four bits select a word on the STM32H7S7 (M), all five on the STM32U5G9 (M5) | M |
| [11:10] | Texture to preload: 0 = TEX1, 1 = TEX0, 2 = TEX2, 3 = TEX3 | M |
| [12] | Coordinate of the preload: 0 = interpolated u,v; 1 = pixel position | M |
| [14:13] | Register that receives the preloaded texel | M |
| [15] | 1 = preload a texel before the first word | M |
| [31:16] | No effect found with ten values on rectangles and five on anti-aliased quads. Use `0x141f` | M |

The library writes other upper halves such as `0x941f`; bit 31 appears when the program itself reads the destination (L, meaning ?).

### 4.3 Rasteriser
| Offset | Name | Access | Content | Src |
|---|---|---|---|---|
| 0x100 | DRAW_CMD | W | Starts a primitive (section 7.1) | M |
| 0x104 | STARTXY | W | [31:16] y, [15:0] x, inclusive | M |
| 0x108 | ENDXY | W | Same layout, exclusive | M |
| 0x110 | CLIPMIN | W | Same layout, inclusive | M |
| 0x114 | CLIPMAX | W | Same layout, exclusive | M |
| 0x118 | MATMULT | W | Bits 26 and 27: number format of u,v in registers, section 11.3. Bit 29: 1 = evaluate u,v at the pixel corner instead of the centre. Use 0. The library writes `0x90000000` for solid fills | M, L |
| 0x120, 0x124 | PT0_X, PT0_Y | W | Vertex 0, 16.16 | M |
| 0x130, 0x134 | PT1_X, PT1_Y | W | Vertex 1, 16.16 | M |
| 0x140, 0x144 | PT2_X, PT2_Y | W | Vertex 2, 16.16 | M |
| 0x150, 0x154 | PT3_X, PT3_Y | W | Vertex 3, 16.16 | M |
| 0x12c | DRAW_COLOR | W | Start value of r0 without preload | M |
| 0x138, 0x13c | BYPASS_ADDR, BYPASS_DATA (H) | RW | Index and data port to the inputs of the rasteriser (section 11.4). Without effect on the STM32H7S7 (M) and the STM32U5G9 (M5), with every value 0 to 3 of `0x388` | M, M5, H |
| 0x160..0x180 | MM00..MM22 | W | 3 x 3 matrix, IEEE 754 single precision, row by row (section 6.4) | M |
| 0x184..0x198 | – | W | Depth start, dx, dy; two registers each | L |
| 0x1a0 + 8c | – | W | Colour gradient dx of channel c (0..3 = r, g, b, a), 16.16 | M |
| 0x1a4 + 8c | – | W | Colour gradient dy of channel c, 16.16 | M |
| 0x1c0..0x1cc | – | W | Colour gradient start for r, g, b, a, 16.16 | M |

### 4.4 Raster operation unit
| Offset | Name | Access | Content | Src |
|---|---|---|---|---|
| 0x1d0 | ROPBLEND_MODE | W | Blend factors and destination colour key (section 8) | M |
| 0x1d4 | ROPBLEND_DST_CKEY | W | Destination colour key | M |
| 0x1d8 | ROPBLEND_CONST_COLOR | W | Constant colour for the blend factors | M |
| 0x1e0, 0x1e4, 0x1e8 | ZFUNC, DEPTH_MIN, DEPTH_MAX (H) | – | Read 0 on this device; `0x1e0` is the second CODEPTR on the STM32U5G9, section 11.3 | M |

### 4.5 Command processor
| Offset | Name | Access | Content | Src |
|---|---|---|---|---|
| 0x0e8 | CMDSTATUS | W | Written 0 at initialisation | L |
| 0x0ec | CMDRINGSTOP | W | End of valid ring data, flags in [2:0] (section 3) | M |
| 0x0f0 | CMDADDR | RW | Next address the command processor reads | M |
| 0x0f4 | CMDSIZE | RW | Remaining words | M |
| 0x0f8 | INTERRUPT | W | 1 raises the interrupt | M |
| 0x0fc | STATUS | RW | Busy flags | M |
| 0x148 | CLID | RW | Free for software; receives the job number | M |
| 0x388 | RAST_BYPASS (H) | W | Written 1 at initialisation. 0, 1 and `0xffffffff` made no difference to a quad. STM32U5G9: section 11.3 | M, L |

### 4.6 Identification
| Offset | Name | Access | Value | Src |
|---|---|---|---|---|
| 0x1ec | IDREG | R | `0x86362000` | M |
| 0x1f0 | CONFIG | R | `0xf4010104`, capability bits in section 11.2 | M |
| 0x1f4 | CONFIGH | R | `0x00000023` | M |

### 4.7 Synchronisation and debug
Used by library functions; not measured (L).

| Offset | Use in the library |
|---|---|
| 0x080 | Breakpoint: number, written in the list, followed by `0x0f8` = 1; written directly to continue |
| 0x08c | Breakpoints: `0xffff` = enable, 0 = disable |
| 0x098, 0x09c | Dirty region; writing `0x098` = 0 clears it. `0x098` reads `0xffffffff` (M). `0x098` holds the smallest, `0x09c` the largest y and x, inclusive, layout as CLIPMIN (M5) |
| 0x0d0 | BURST_SIZE (H): (a << 4) + b, 16 encoded as 0. Not writable and without effect on speed on the STM32U5G9 (M5) |
| 0x2f0, 0x2f4, 0x2f8, 0x2fc | DBG_STATUS, DBG_ADDR, DBG_DATA, DBG_CTRL (H). Write: index to `0x2f8`, value to `0x2f4`. Read: poll `0x2f0` until non-zero, then read `0x2f8`. Counter n: `0x2f8` = n, `0x2f4` = 8, then read. Five groups of counters, `0x2f8` = `0x1fffc0`, `0x1ffffc1`, `0xc2`, `0x7fc3`, `0x3fffffcd`, each followed by `0x2f4` = 1 to start, 2 to stop, 4 to clear (L). All read 0 on the STM32U5G9, no counter answered (M5) |
| 0x090, 0x094 | CGCMD, CGCTRL (H), clock gating. On the STM32U5G9 `0x094` is writable without effect on picture or speed (M5) |
| 0xff0 | IRQ_ID (H). Reads 0 on the STM32U5G9 (M5) |
| 0xff8 | SYS_INTERRUPT (H). On the STM32U5G9 it shows bits [3:0] of `0xff4` (M5) |
| 0xff4 | External hold signals n = 0..3: bit 4+n enable, 8+n interrupt, n hold; from a list `1 << (16+n)` |

### 4.8 Registers without a known purpose
| Offset | Observation (M) |
|---|---|
| 0x0c0 | Writable, no single bit has an effect |
| 0x0e4 | Writable, reset value 7, no single bit has an effect. See section 11.6 for the STM32U5G9 |
| 0x158, 0x15c | Read 0, writes ignored. Second clip rectangle on the STM32U5G9 (M5), section 11.3 |
| 0x1dc | Read-only, `0x00010009`; `0x00210011` on the STM32U5G9 (M5) |
| 0x368, 0x374 | Read 0 (section 11.3) |
| 0x4d0 | Reset value `0x00000fff`. A margin for the edges of polygons, curves and lines, 16.16. On the STM32U5G9 single bits up to [15] move only a few edge pixels; from bit 16 on whole blocks are misplaced, for rectangles too (M5). Program results do not change. **Leave at the reset value** |
| 0x600 | Writable, reset value `0x20000000`, no single bit has an effect |

No register was found on the STM32H7S7 that changes the meaning of an instruction (section 12.1). The STM32U5G9 has a key register for loading programs (section 11.6).

The texture address registers are mirrored from `0x800` upwards. Do not write test patterns there: the core could then write to arbitrary memory.

---

## 5. Fragment processor

### 5.1 Program state
| State | Size | Start value (M) |
|---|---|---|
| r0 | 4 x 8 bits | DRAW_COLOR, or the interpolated colour if DRAW_CMD bit 27 is set |
| r1 | 32 bits | Coordinate u,v of the pixel (section 5.6) |
| r2, r3 | 4 x 8 bits | 0 |
| C0..C3 | 4 x 8 bits | Registers `0x200`..`0x20c` |

If CODEPTR enables the preload, the selected register holds the texel instead.

Registers and constants are 32 bits: byte 0 = r, byte 1 = g, byte 2 = b, byte 3 = a.

### 5.2 Instruction word
A word has 64 bits. The high half computes. The low half accesses textures, writes output and compares; it is identical in both formats.

| Bits | Field |
|---|---|
| [63] | Last word of the program |
| [62:61] | No effect found |
| [60] | Format of the high half: 0 = format 1, 1 = format 2 |
| [59:32] | Computation, sections 5.3 and 5.4 |
| [31:0] | Texture, output and compare, section 5.5 |

Execution rules (M):

- All parts of a word read the registers **as they were before the word**.
- If several parts write the same register, the texture read wins over the next coordinate, which wins over the computation.
- An output word writes the result of its own computation.
- Discarding a pixel stops all later writes of that pixel. Outputs made by earlier words remain.
- Words before the last one may also write output, so one program can fill all four textures.

### 5.3 Format 1: separate colour and alpha operation

**Fields**

| Bits | Field |
|---|---|
| [33:32] | Alpha operation |
| [36:34] | Colour operation |
| [40:37] | Alpha source B |
| [42:41] | Colour source A: r0..r3 |
| [45:43] | Colour source C: 0..3 = r0..r3, 4..7 = C0..C3 |
| [47:46] | Colour source B, register number n |
| [50:48] | Colour source B, modifier |
| [52:51] | Alpha source A: r0..r3 |
| [55:53] | Alpha source C: 0..3 = r0..r3, 4..7 = C0..C3 |
| [57:56] | Colour destination: r0..r3 |
| [59:58] | Alpha destination: r0..r3 |

**Colour operation [36:34]**

| Value | Result |
|---|---|
| 0, 4 | A, for output only; writes no register |
| 1 | A * B + C |
| 2 | B |
| 3 | B + C |
| 5 | A * B - C |
| 6 | max(B, C) |
| 7 | min(B, C) |

**Alpha operation [33:32]**

| Value | Result |
|---|---|
| 0 | A, for output only; writes no register |
| 1 | B |
| 2 | A * B + C |
| 3 | B * C |

**Colour source B, modifier [50:48]**

| Value | Colour B, depending on n |
|---|---|
| 0 | rn.rgb |
| 1 | rn.aaa |
| 2 | 1 - rn.rgb |
| 3 | 1 - rn.aaa |
| 4 | Cn.rgb |
| 5 | Cn.aaa |
| 6 | n = 0..3: r3.rrr, r3.ggg, r3.bbb, r3.gbr |
| 7 | n = 0..3: r3.brg, 1, 0, 0 |

**Alpha source B [40:37]**

| Value | Alpha B |
|---|---|
| 0..3 | r0.a .. r3.a |
| 4..7 | 1 - r0.a .. 1 - r3.a |
| 8, 9, 10 | r0.b, r0.g, r0.r |
| 11, 12, 13 | C0.a, C1.a, C2.a |
| 14, 15 | 1, 0 |

**Arithmetic** (M, bit-exact)

```
A * B     = (a * (b + 1)) >> 8        a, b = 0..255
1 - x     = 255 - x                   the constant 1 is 255
A * B + C = clamp((A * B) + c)        same for A * B - C and B + C
```

### 5.4 Format 2: byte, 16-bit and vector operations

**Fields**

| Bits | Field |
|---|---|
| [36:32] | Opcode |
| [40:37] | X, additional field |
| [45:41] | A: 0..3 = r0..r3, 16..19 = C0..C3, all others read r0 |
| [50:46] | B, same coding |
| [55:51] | C, same coding, or a sub-opcode |
| [57:56] | Destination: r0..r3 |
| [59:58] | No effect found |

**Multiplication differs from format 1:** `A * B = ((a + 1) * b) >> 8` (M).

`[X3,X1]` is the two-bit number formed by bits 3 and 1 of field X, the first being the high bit. It selects a byte: 0 = r, 1 = g, 2 = b, 3 = a.

**Opcodes**

| Op | C field | Result |
|---|---|---|
| 0 | 6 | Shuffle: r = A[B1..0], g = A[B3..2], b = A[X1..0], a = A[X3..2]; the B field is a number here |
| 1 | 5 | Insert a byte: dest[X3,X1] = A[X2,X0], other bytes unchanged |
| 4 | bits 2..0 = 0, 1, 2 | One byte: dest[X3,C3] = A[X2,X0] +, -, * B[X1,C4], clamped, other bytes unchanged |
| 8 | any | Pack halves: low half chosen by X1..0, high half by X3..2; upper bit 0 = A, 1 = B; lower bit 0 = low, 1 = high half |
| 9 | any | A & B, 32 bits |
| 16 | 0 | YUV to RGB: Y = A.b, V = A.r - 128, U = A.g - 128; r = Y + 2V, g = Y - U - V, b = Y + 2U, clamped; a = A.a. Fits the plane formats 0x18, 0x19, 0x1a |
| 16 | 1 | A & 0xff000000 |
| 17 | 5 | Copy A |
| 18 | part of value | Immediate into all four bytes: half-precision float from C2..0, B4..0, A4..0, X3..1 (high to low), times 256, truncated, clamped to 0..255 |
| 19 | part of value | Same immediate into byte C4..3 only |
| 24 | bits 2..0 = 0, 1, 2 | Per channel A + B, A - B, A * B, clamped |
| 24 | bits 2..0 = 7 | Per channel A * B[X1,C4] |
| 25 | operand C | Per channel A * B + C, clamped |
| 28 | any | A + B in two independent 16-bit halves, wrapping; adds coordinates |
| 2, 3, 5..7, 10..15, 20..23, 26, 27, 29..31 | any | No effect found; behaves like a NOP |

- Other C values of ops 0, 1, 4, 16, 17 and 24 write nothing (M).
- In an output word, ops 1, 4 and 19 output their byte on all four channels. Opcodes without effect output A with alpha 255 (M).

### 5.5 Low half: texture, output, compare

| Bits | Field |
|---|---|
| [2:0] | 1 = read texture; 2 = write output; 3 = read texture and compute the next coordinate into r1; others = nothing |
| [3] | Coordinate: 0 = pixel position, 1 = register named in [16:12]. Applies to reads **and output**, so a program can write to any position |
| [6:4] | Condition or coordinate step, see below |
| [8:7] | Texture unit, for reads and output |
| [11:9] | Protect r, g, b of the colour destination register; format 1 only, no influence on the output |
| [16:12] | Coordinate register: 0..3 = r0..r3, 16..19 = C0..C3, others read r0 |
| [19:17] | Compare, left value L: 0..3 = r0..r3, 4..7 = C0..C3 |
| [21:20] | Compare: 0 = off, 1 = keep if L != R, 2 = keep if L == R, 3 = keep if L <= R |
| [24:22] | Compare, right value R, same coding as L |
| [26:25] | Compared part: 0 = rgb as a 24-bit number with b on top, 1..3 = alpha |
| [28:27] | Destination register of the texel |
| [30:29] | No effect found |
| [31] | 1 = disable read, output, compare and alpha test of this word |

**Field [6:4]**

| Value | With [2:0] = 1 (read) | With 2 (output) | With 3: new r1 |
|---|---|---|---|
| 0 | always | always | unchanged |
| 1 | skip if r0.a = 255 | discard if r0.a = 255 | x + 1, y |
| 2 | skip if r0.a = 0 | discard if r0.a = 0 | x, y + 1 |
| 3 | skip if r0.a = 0 or 255 | always | x - 1, y |
| 4 | always | always | x, y - 1 |
| 5 | always | always | x, y / 2 |
| 6 | always | always | x / 2, y / 2 |
| 7 | always | always | x / 2, y |

A neutral low half is `0x000c0000`.

### 5.6 Coordinates in registers
A coordinate is a 32-bit value: x in [15:0], y in [31:16], each signed 12.4 fixed point (M). The next coordinate is computed with the fraction cleared.

Formats 0x01 and 0x1e pass 32 bits unchanged in both directions, so coordinates can be stored in and read from textures.

### 5.7 Conditions that hang the core
| Situation | Result (M) |
|---|---|
| No word has bit 63 set | Hangs until reset |
| Last word has [2:0] = 3 and bit 31 = 0 | Hangs until reset |
| Last word has [2:0] = 0, 1 or 4..7 | Runs, writes nothing |
| Jobs in the ring not aligned to 16 bytes | Every second job hangs |

### 5.8 Encoding example
`800b0286_004e0002` is the last word of a source-over blend with premultiplied alpha, source in r0 and destination in r1:

```
out = r1 * (1 - r0.a) + r0;  write TEX0;  end
```

| Field | Bits | Value | Meaning |
|---|---|---|---|
| End | [63] | 1 | last word |
| Format | [60] | 0 | format 1 |
| Alpha op | [33:32] | 2 | A * B + C |
| Colour op | [36:34] | 1 | A * B + C |
| Alpha B | [40:37] | 4 | 1 - r0.a |
| Colour A | [42:41] | 1 | r1.rgb |
| Colour C | [45:43] | 0 | r0.rgb |
| Colour B | [47:46], [50:48] | 0, 3 | 1 - r0.aaa |
| Alpha A | [52:51] | 1 | r1.a |
| Alpha C | [55:53] | 0 | r0.a |
| Operation | [2:0] | 2 | write output |
| Texture unit | [8:7] | 0 | TEX0 |
| Compare | [21:20] | 0 | off |

---

## 6. Texture unit

### 6.1 Formats
Read and write layouts were measured by comparing memory bits with channel values. Channels narrower than 8 bits are expanded by repeating their bits, so 5-bit 31 becomes 255. On writing the upper bits are kept and the rest is cut off. Bit positions refer to a little-endian pixel value.

Values not listed read as zero on this chip. **"Write: no"** means that the unit writes something, but not a usable image. Most often it stores the full 32-bit colour of every second, fourth or eighth pixel. The same holds for formats not listed.

| Format | Name | Bits | r | g | b | a | Write |
|---|---|---|---|---|---|---|---|
| 0x00 | RGBX8888 | 32 | 7..0 | 15..8 | 23..16 | 255 | yes, x = 255 |
| 0x01 | RGBA8888 | 32 | 7..0 | 15..8 | 23..16 | 31..24 | yes |
| 0x02 | XRGB8888 | 32 | 15..8 | 23..16 | 31..24 | 255 | yes, x = 255 |
| 0x03 | ARGB8888 | 32 | 15..8 | 23..16 | 31..24 | 7..0 | yes |
| 0x04 | RGB565 | 16 | 15..11 | 10..5 | 4..0 | 255 | yes |
| 0x05 | RGBA5551 | 16 | 15..11 | 10..6 | 5..1 | 0 | yes |
| 0x06 | RGBA4444 | 16 | 15..12 | 11..8 | 7..4 | 3..0 | yes |
| 0x08 | A8 | 8 | TEX_COLOR | TEX_COLOR | TEX_COLOR | 7..0 | no |
| 0x09 | L8 | 8 | 7..0 | 7..0 | 7..0 | 255 | yes: (2r + 5g + b) >> 3 |
| 0x0b | L1 | 1, first pixel in bit 7 | bit | bit | bit | 255 | no |
| 0x0c | A1 | 1, first pixel in bit 7 | TEX_COLOR | TEX_COLOR | TEX_COLOR | bit | no |
| 0x0d | UYVY | 16 | Y + 2(V-128) | Y - (U-128) - (V-128) | Y + 2(U-128) | 255 | no |
| 0x0e | ABGR8888 | 32 | 31..24 | 23..16 | 15..8 | 7..0 | yes |
| 0x10 | BGRA8888 | 32 | 23..16 | 15..8 | 7..0 | 31..24 | yes |
| 0x11 | BGRX8888 | 32 | 23..16 | 15..8 | 7..0 | 255 | yes, x = 255 |
| 0x12 | TSC4 | 4, compressed | block | block | block | 255 | no |
| 0x16 | TSC6 | 6, compressed | block | block | block | 255 | no |
| 0x17 | TSC6A | 6, compressed | block | block | block | block | no |
| 0x18 | RV | 8 | 7..0 | 0 | 0 | 255 | yes, writes r |
| 0x19 | GU | 8 | 0 | 7..0 | 0 | 255 | yes, writes g |
| 0x1a | BY | 8 | 0 | 0 | 7..0 | 255 | yes, writes b |
| 0x1c | Z24_8 | 32 | 31..24 | 23..16 | 15..8 | 7..0 | r, g, b only; bits 7..0 unchanged |
| 0x1d | Z16 | 16 | 7..0 | 15..8 | 0 | 255 | swapped against the read: g to 7..0, r to 15..8 |
| 0x1e | UV | 32 | 7..0 | 15..8 | 23..16 | 31..24 | yes; use it to store raw 32-bit values |
| 0x27, 0x28, 0x29 | A1LE, A2LE, A4LE | 1, 2, 4, first pixel in the low bits | TEX_COLOR | TEX_COLOR | TEX_COLOR | value | no |
| 0x2a, 0x2b, 0x2c | L1LE, L2LE, L4LE | 1, 2, 4, first pixel in the low bits | value | value | value | 255 | no |
| 0x30, 0x34 | A2, A4 | 2, 4, first pixel in the high bits | TEX_COLOR | TEX_COLOR | TEX_COLOR | value | no |
| 0x31, 0x35 | L2, L4 | 2, 4, first pixel in the high bits | value | value | value | 255 | no |
| 0x32, 0x36 | – | 2, 4 | read like 0x31, 0x35 | | | | no |
| 0x38 | RGB332 | 8 | 7..5 | 4..2 | 1..0 | 255 | yes |
| 0x39 | BGR24 | 24 | not usable, see below | | | 255 | no |
| 0x3c | RGB24 | 24 | not usable, see below | | | 255 | no |
| 0x3d, 0x3e, 0x3f | RV10, GU10, BY10 | 16 | 9..2 of 0x3d | 9..2 of 0x3e | 9..2 of 0x3f | 255 | no |

Formats 0x13 and 0x40..0x4d (2222, AL88, AL44, 1555, BGR variants, TSC12) are declared "if enabled" in the header. They read as zero on the STM32H7S7 (M). On the STM32U5G9 0x0f, 0x13 and 0x40..0x4b work, section 11.6.

- **UYVY:** bytes are U, Y0, V, Y1. All results are clamped (M). This is a simple approximation of the usual conversion, not BT.601.
- **RGB24 and BGR24** read the right channel order, but from wrong addresses with a line length of 256 bytes. Whether another layout works is unknown (?). On the STM32U5G9 both work as packed 24-bit formats, section 11.6.
- **TSC** is a block compression. The encoding was not analysed (?).
- **Raw data:** formats 0x01 and 0x1e pass 32 bits unchanged in both directions. Coordinates can therefore be read from a texture.

**A8 as a target:** the STM32H7S7 stores the whole 32-bit colour of every pixel whose address is a multiple of 4 and ignores the other three (M). The STM32U5G9 writes the alpha of each pixel (section 11.6). For coverage use L8 on both.

### 6.2 Texture mode, FSTRIDE [23:16]
| Bits | Meaning | |
|---|---|---|
| [0] | 0 = nearest texel, 1 = bilinear | M |
| [1] | 1 = nearest texel, also with bit 0 set (M5). No effect without bit 0 | M, M5 |
| [3:2] | outside the texture: 0 = clamp to the edge, 1 = repeat, 2 = border, 3 = mirror | M |
| [4] | storage in blocks of 4 x 4 texels, see below | M |
| [7:5] | no effect found for texel coordinates; the header names bit 5 "range 0..1" and bit 6 "left handed". Bit 7 selects the radial coordinate on the STM32U5G9 (M5), section 11.3 | M, H |

The border value is TEX_COLOR. 

**Repeat and mirror need a width and height that are powers of two** (M). The texture unit only masks bits: repeat uses `u & (width - 1)`. With a width of 20 this gives the columns 0..3 and 16..19 only.

**4 x 4 blocks** (M): the 16 texels of a block lie one after the other, blocks follow each other from left to right, and a row of blocks takes four lines (line length as in FSTRIDE):

```
address = BASE + (y >> 2) * 4 * stride + bytes_per_texel * ((x >> 2) * 16 + x0 + 2 * y0 + 4 * x1 + 8 * y1)
```

x0, x1, y0, y1 are the low two bits of x and y. Measured with 32-bit texels and widths and heights from 8 to 64.

### 6.3 Filtering
**Nearest:** texel index is floor(u), floor(v).

**Bilinear**, bit-exact (M): subtract 0.5 from u and v and keep four fraction bits f. The weight is w = f + (f >> 3), so 15/16 becomes a full 16/16. First horizontally, then vertically: `(a * (16 - w) + b * w) >> 4`, truncated both times. At the border the outside texel follows the mode above.

### 6.4 Coordinates u, v
u and v come from the matrix, evaluated at the pixel centre (x + 0.5, y + 0.5) (M):

```
u = (MM00 x + MM01 y + MM02) / w
v = (MM10 x + MM11 y + MM12) / w
w =  MM20 x + MM21 y + MM22
```

- Registers: MM00 0x160, MM01 0x164, MM02 0x168, MM10 0x16c, MM11 0x170, MM12 0x174, MM20 0x178, MM21 0x17c, MM22 0x180.
- **Write all nine matrix registers once after power-up** (section 3.3). With MM22 = 0 all coordinates are 0.
- Precision of u and v at the program input (12.4): at most 1.16/16 texel off for w >= 0.4, 573,440 values (M).
- MATMULT bit 29 = 1 evaluates at the pixel corner (x, y) instead. Bits 31, 30, 1 and 0 made no difference to u,v. Bit 28 reads back as 0.
- The registers keep 22 bits on the STM32U5G9: sign, 6 bits exponent with an offset of 31, 15 bits fraction. 1.0 reads back as `0x0f8000`, 0.5 as `0x0f0000` (M5).
- **Side effects on the STM32U5G9 (M5):** if MM02 (`0x168`) is written directly after MM12 (`0x174`) in a command list, or by the CPU without a preceding write from a list, the core assumes a pure translation: MM00, MM11 and MM22 become 1, the other registers except MM12 become 0, and MATMULT bit 28 is set. With any other register in between nothing of this happens. Writing MM00 clears bit 28. To be safe, write MM02 before the other registers, and MATMULT last.
- **A palette lookup** uses a texel as coordinate for the next read. With an L8 index i, a palette of 256 x 1 texels in repeat mode returns the entry (i & 15) << 4 | i >> 4, so the palette has to be stored in this order (M5).

---

## 7. Rasteriser

### 7.1 Primitives
**DRAW_CMD [3:0], primitive** (M)

| Value | Primitive | Geometry |
|---|---|---|
| 1 | line, one pixel wide | PT0 to PT1, or STARTXY to ENDXY |
| 2 | rectangle | STARTXY inclusive to ENDXY exclusive |
| 4 | triangle | PT0, PT1, PT2 |
| 5 | quad, convex | PT0 .. PT3 |
| 0, 3, 6..15 | nothing drawn, no hang | |

**DRAW_CMD, modifier bits**

| Bit | Meaning (M) |
|---|---|
| [26:23] | anti-aliasing, one bit per edge, section 7.3 |
| [27] | colour gradient: r0 starts with the interpolated colour instead of DRAW_COLOR (section 7.4) |
| [28] | triangles and quads are not drawn; rectangles are drawn normally. The library sets it for culling by orientation (L) |
| [29] | rectangles are not drawn; triangles and quads are drawn normally. The Cortex-M33 r01 library uses command 0x30000002 for shapes set up through 0x138/0x13c (L); on the STM32H7S7 this draws nothing |
| [31:30] | order of the pixels (tiling), no change of the picture; `nema_enable_tiling` sets bit 30, `nema_enable_tiling_2x2` both (L). TouchGFX switches this on before texture-mapped triangles and quads, so it probably speeds up rotated textures (S, purpose ?). The library also sets both bits in every draw command as long as the target has a compressed format (TSC), and then draws all vector shapes except rectangles and plain lines through the stencil (S) |

Other bits: not described; write 0.

### 7.2 Drawing rules
- Vertices are 16.16 fixed point. A pixel is drawn if its centre lies inside. Orientation does not matter. Pixels were judged wrongly only up to 0.067 pixels from an edge, 450,560 pixels (M).
- **Write the vertices last.** Writing STARTXY or ENDXY after them changed the shape, so these registers seem to share storage with the vertices (M, cause ?).
- All primitives are clipped to CLIPMIN and CLIPMAX (M).

### 7.3 Edge anti-aliasing
Coverage w has 16 steps. The ROP result is computed first and then mixed with the destination D, alpha included (M, bit-exact):

```
out = (ROP * w + D * (16 - w)) >> 4
```

Smooth edges therefore work with every blend mode, including plain copy (`0x001`).

On the STM32U5G9 only the partial weights w = 3, 5, 7, 9, 11, 13 and 15 occurred, which fits a coverage counted in eighths (M5).

Bits 26, 25, 24 and 23 belong to the edges from corner 0 to 1, 1 to 2, 2 to 3 and 3 to 0. For the edge of a triangle from corner 2 to 0 set 24 and 23.

The pixels at smooth edges depend on more than the shape:

- The corner with which the list of corners begins never matters (M, M5). The direction does on the STM32H7S7: some edge pixels change if the corners are given the other way round (M). On the STM32U5G9 they do not (M5).
- The uppermost corner pixel of a smooth shape can depend on the shape drawn before it (M, M5).

Software that has to reproduce a picture exactly must therefore send the same pieces in the same order.

### 7.4 Colour gradient
With DRAW_CMD bit 27 set, r0 starts with (M):

```
colour = start + x * dx + y * dy        per channel, 16.16
```

- dx and dy are used with ten fraction bits: the low six bits are ignored. With that the formula is bit-exact.
- **x and y count from the first corner that is left after clipping**, not from STARTXY. For polygons this is the topmost vertex, rounded down and moved into the clip rectangle (M5). For lines (command 1) it is the end with the smaller y, with the same y the one with the smaller x, moved into the clip rectangle as well (M, M5). When a clip rectangle cuts off the left or upper part, software must advance the start values.

---

## 8. Raster operation unit (ROP)

### 8.1 Blend equation
Result per channel, alpha included (M):

```
out = min(255, (S * (fs + 1) >> 8) + (D * (fd + 1) >> 8))
```

S is the program output, D the destination. fs is chosen by ROPBLEND_MODE [3:0], fd by [11:8]:

| Value | Factor | Value | Factor |
|---|---|---|---|
| 0 | 0 | 6 | D.a |
| 1 | 1 | 7 | 1 - D.a |
| 2 | S.rgb (alpha: S.a) | 8 | D.rgb (alpha: D.a) |
| 3 | 1 - S.rgb | 9 | 1 - D.rgb |
| 4 | S.a | 10 | constant colour 0x1d8 |
| 5 | 1 - S.a | 11 | constant alpha |

Values 12, 14 and 15 behave like 1, value 13 like 0. A factor of 0 gives exactly 0.

### 8.2 Other bits of ROPBLEND_MODE
| Bit | Meaning (M) |
|---|---|
| [31] | draw only where the destination rgb equals ROPBLEND_DST_CKEY; alpha is ignored |
| [25] | draw only where it differs |
| [26] | no effect (M, M5). A mark of the vendor library that reaches the register, see below |
| [7:4], [24:12], [30:27] | no effect found on plain copies, except bit 16 with the vector unit (section 11.3) |

**Bit 26** is the library's operation `NEMA_BLOP_SRC_PREMULT`, "multiply the colour by its alpha". The CPU evaluates it when it chooses the program; the multiplication is done by the program or by the CPU. `nema_set_blend` removes it before it writes the register. The vector functions write the mode of `nema_vg_set_blend` unchanged, which contains the bit by default (`0x04000501`), in two places (L, S):

- shapes that are drawn through the stencil: paths, text, TSVG, and circles, ellipses and rounded rectangles with a gradient, a texture or a translucent outline; only with the factors `0x501`, as the library blends in the program otherwise;
- rectangles, lines and rings with a gradient or a texture and an opacity below 1, with all factors.

209 test pictures were drawn with the bit set in every write to this register and without it. Pictures and GPU time were the same on both devices (M, M5).

The same two places pass on other operations too, although the library's header allows only this one for vector graphics. Of these the two colour key bits [25] and [31] act (L).

With blending, an image whose alpha is 1 of 255 still changes some pixels by one level (M, M5).

### 8.3 Common modes
| Value | Effect |
|---|---|
| `0x001` | Copy |
| `0x501` | Source over, premultiplied alpha |
| `0x504` | Source over, alpha not premultiplied; the stored alpha is S.a * S.a + D.a * (1 - S.a) |

---

## 9. Programming guide

### 9.1 Initialisation checklist
1. Enable the clock and pulse the reset (section 2.2). On the STM32H7S7 also enable the GFXMMU clock and close its address range in the MPU (section 2.2).
2. Perform the sequence of section 3.3.
3. Write the matrix: `0x160` = `0x170` = `0x180` = `0x3f800000` (1.0), all other matrix registers 0.
4. Do not change `0x4d0`.

### 9.2 Per-job checklist
1. Bind the target (TEX0) and the clip rectangle.
2. Load the program, set CODEPTR, and set **every constant the program reads**. Constants keep their values across jobs, so leftovers from earlier jobs show up in the picture otherwise.
3. Set ROPBLEND_MODE.
4. Write STARTXY and ENDXY or the vertices, vertices last, then DRAW_CMD with the hold flag.
5. Several draws with the same state can follow each other in one list. This is much faster than separate jobs (section 10).

### 9.3 Examples
Each line is one command: register, value, comment. The target is a 64 x 64 RGBA8888 image at `0x24058000`, the source an image of the same size at `0x24050000`. All examples assume the initialisation of section 9.1 and were executed on the reference device.

**Clear a rectangle.** Rectangle from (8, 4) to (40, 20).

```nema clear
0x000 0x24058000   TEX0_BASE
0x004 0x01000100   TEX0_FSTRIDE: RGBA8888, 256 bytes per line
0x008 0x00400040   TEX0_RESXY: 64 x 64
0x110 0x00000000   CLIPMIN
0x114 0x00400040   CLIPMAX
0x118 0x00000000   MATMULT
0x0c4 0x00000000   IMEM_ADDR
0x0c8 0x000c0002   program: out = r0; end
0x0cc 0x80000009
0x11c 0x141f0000   CODEPTR: start 0, no preload
0x1d0 0x00000001   ROP: copy
0x12c 0xff336699   DRAW_COLOR
0x104 0x00040008   STARTXY
0x108 0x00140028   ENDXY
0x100 0x00000002   draw rectangle (with hold flag: 0xff000100)
```

**Source-over with the ROP**, premultiplied alpha. Uses the same program; the source texel is preloaded into r0.

```nema blend_rop
0x000 0x24058000   TEX0_BASE
0x004 0x01000100   TEX0_FSTRIDE
0x008 0x00400040   TEX0_RESXY
0x010 0x24050000   TEX1_BASE
0x014 0x01000100   TEX1_FSTRIDE: RGBA8888, nearest, clamp
0x018 0x00400040   TEX1_RESXY
0x110 0x00000000   CLIPMIN
0x114 0x00400040   CLIPMAX
0x118 0x00000000   MATMULT
0x0c4 0x00000000   IMEM_ADDR
0x0c8 0x000c0002   program: out = r0; end
0x0cc 0x80000009
0x11c 0x141f8000   CODEPTR: preload TEX1[u,v] into r0
0x1d0 0x00000501   ROP: S + D * (1 - S.a)
0x104 0x00000000   STARTXY
0x108 0x00400040   ENDXY
0x100 0x00000002   draw rectangle (with hold flag: 0xff000100)
```

Use `0x1d0` = `0x001` instead to copy.

**The same blend inside the program.** The first word reads the destination into r1, the second is the word of section 5.8.

```nema blend_program
0x000 0x24058000   TEX0_BASE
0x004 0x01000100   TEX0_FSTRIDE
0x008 0x00400040   TEX0_RESXY
0x010 0x24050000   TEX1_BASE
0x014 0x01000100   TEX1_FSTRIDE
0x018 0x00400040   TEX1_RESXY
0x110 0x00000000   CLIPMIN
0x114 0x00400040   CLIPMAX
0x118 0x00000000   MATMULT
0x0c4 0x00000000   IMEM_ADDR
0x0c8 0x080c0001   word 0: r1 = TEX0[x,y]
0x0cc 0x00000000
0x0c8 0x004e0002   word 1: out = r1 * (1 - r0.a) + r0; end
0x0cc 0x800b0286
0x11c 0x141f8000   CODEPTR: preload TEX1[u,v] into r0
0x1d0 0x00000001   ROP: copy
0x104 0x00000000   STARTXY
0x108 0x00400040   ENDXY
0x100 0x00000002   draw rectangle (with hold flag: 0xff000100)
```

**Copy with a colour key.** Pixels whose rgb equals C2 are not drawn.

```nema colour_key
0x000 0x24058000   TEX0_BASE
0x004 0x01000100   TEX0_FSTRIDE
0x008 0x00400040   TEX0_RESXY
0x010 0x24050000   TEX1_BASE
0x014 0x01000100   TEX1_FSTRIDE
0x018 0x00400040   TEX1_RESXY
0x110 0x00000000   CLIPMIN
0x114 0x00400040   CLIPMAX
0x118 0x00000000   MATMULT
0x0c4 0x00000000   IMEM_ADDR
0x0c8 0x001c0002   program: keep if C2.rgb != r0.rgb; out = r0; end
0x0cc 0x80000009
0x11c 0x141f8000   CODEPTR: preload TEX1[u,v] into r0
0x208 0x00ff00ff   C2: key colour magenta
0x1d0 0x00000001   ROP: copy
0x104 0x00000000   STARTXY
0x108 0x00400040   ENDXY
0x100 0x00000002   draw rectangle (with hold flag: 0xff000100)
```

Larger programs with their GLSL source and generated words are in `nemac/examples`.

---

## 10. Performance
Conditions: STM32H7S7, CPU at 600 MHz, target RGB565 with 800 pixels per line. Clock and PSRAM settings came from the installed firmware, whose display output kept running. All times are microseconds.

- **CPU, DMA2D, GPU single:** best of 8 runs (full screen: 2), cache maintenance for the affected full lines included.
- **GPU batched:** 32 jobs in one list (one from 200 x 200 upwards), time per job, **without** cache maintenance, one measurement. It is not directly comparable with the other columns.
- The CPU code reproduces the LVGL software paths; it is not LVGL itself.

Output of all four methods: fills and images identical, text at most 1 step apart.

### 10.1 Target and source in PSRAM
| Job | Size | CPU | DMA2D | GPU single | GPU batched |
|---|---|---:|---:|---:|---:|
| Fill | 8 x 8 | 6.6 | 6.0 | 6.9 | 2.3 |
| Fill | 16 x 16 | 16.8 | 12.9 | 14.3 | 5.0 |
| Fill | 40 x 40 | 53.2 | 34.1 | 48.8 | 26.5 |
| Fill | 100 x 40 | 89.5 | 41.7 | 59.3 | 37.8 |
| Fill | 200 x 200 | 483.8 | 314.5 | 394.1 | 281.0 |
| Fill | 800 x 480 | 1877.8 | 1921.1 | 2274.8 | 1696.2 |
| Blend 50 % | 8 x 8 | 7.1 | 7.7 | 8.8 | 5.3 |
| Blend 50 % | 16 x 16 | 18.8 | 20.9 | 20.8 | 13.6 |
| Blend 50 % | 40 x 40 | 68.2 | 73.3 | 74.5 | 59.2 |
| Blend 50 % | 100 x 40 | 119.9 | 136.8 | 124.1 | 122.8 |
| Blend 50 % | 200 x 200 | 1116.1 | 1154.6 | 1194.0 | 1094.2 |
| Blend 50 % | 800 x 480 | 10783.1 | 10174.1 | 10336.1 | 10055.0 |
| RGB565 image | 8 x 8 | 7.9 | 7.0 | 8.3 | 4.2 |
| RGB565 image | 16 x 16 | 18.5 | 16.8 | 19.0 | 9.5 |
| RGB565 image | 40 x 40 | 90.4 | 65.4 | 75.6 | 56.1 |
| RGB565 image | 100 x 40 | 185.6 | 120.5 | 151.7 | 130.3 |
| RGB565 image | 200 x 200 | 1890.2 | 1175.2 | 1200.6 | 1049.8 |
| RGB565 image | 800 x 480 | 10628.8 | 10198.6 | 10388.1 | 10108.5 |
| A4 glyph | 8 x 8 | 8.9 | 8.5 | 9.4 | 6.1 |
| A4 glyph | 16 x 16 | 26.4 | 23.8 | 25.3 | 16.1 |
| A4 glyph | 40 x 40 | 114.5 | 77.2 | 86.9 | 71.1 |

### 10.2 Target in internal RAM, source in PSRAM
| Job | Size | CPU | DMA2D | GPU single | GPU batched |
|---|---|---:|---:|---:|---:|
| Fill | 8 x 8 | 5.2 | 5.1 | 5.9 | 0.8 |
| Fill | 16 x 16 | 10.9 | 10.4 | 11.9 | 2.0 |
| Fill | 40 x 40 | 28.0 | 28.8 | 32.7 | 9.3 |
| Fill | 100 x 40 | 31.8 | 36.8 | 44.8 | 21.2 |
| Fill | 200 x 200 | 185.6 | 250.2 | 319.9 | 203.2 |
| Blend 50 % | 8 x 8 | 6.0 | 5.2 | 6.0 | 0.9 |
| Blend 50 % | 16 x 16 | 14.2 | 10.6 | 11.9 | 2.1 |
| Blend 50 % | 40 x 40 | 48.6 | 28.9 | 32.7 | 9.4 |
| Blend 50 % | 100 x 40 | 84.3 | 36.9 | 44.9 | 21.3 |
| Blend 50 % | 200 x 200 | 695.6 | 250.2 | 319.9 | 203.3 |
| RGB565 image | 8 x 8 | 5.8 | 5.4 | 7.2 | 2.3 |
| RGB565 image | 16 x 16 | 13.4 | 11.1 | 12.6 | 2.9 |
| RGB565 image | 40 x 40 | 42.6 | 35.2 | 41.2 | 18.1 |
| RGB565 image | 100 x 40 | 80.6 | 53.3 | 62.1 | 38.5 |
| RGB565 image | 200 x 200 | 610.3 | 351.9 | 386.8 | 327.4 |
| A4 glyph | 8 x 8 | 7.6 | 5.3 | 6.5 | 1.5 |
| A4 glyph | 16 x 16 | 20.4 | 10.7 | 12.5 | 3.0 |
| A4 glyph | 40 x 40 | 87.0 | 29.1 | 36.4 | 15.7 |

### 10.3 Throughput
Million pixels per second, RGB565, 400 x 200 pixels per draw, four draws per list, measured by the demo program (M). Source and target lie in the same memory; the display controller reads the PSRAM at the same time.

| Operation | Internal RAM | PSRAM |
|---|---:|---:|
| Fill | 299.6 | 245.5 |
| Copy | 240.6 | 65.0 |
| Blend, 50 % | 240.5 | 30.1 |
| Rotated image, nearest | 79.8 | 4.5 |
| Rotated image, bilinear | 71.0 | 4.2 |
| Blur, 4 words | 63.9 | 46.3 |
| Box filter, 10 words | 23.9 | 12.1 |
| Game of Life, 13 words | 19.3 | 11.6 |

Conclusions:
- In internal memory the GPU writes one pixel per clock cycle at most, whatever the size of the pixel. Areas of one colour in RGB565 or A8 are therefore filled two or four times as fast when the target is described as 32-bit pixels (M5).
- A texture access that jumps to a distant address costs much more than bilinear filtering. Small tables with filtering are faster than large ones without (M5).
- Start-up and cache maintenance cost several microseconds per job, so small objects should be batched.
- With source or target in external memory, bandwidth dominates, and GPU, DMA2D and CPU move closer together.
- **Draw in strips in internal RAM and copy the finished strips to the PSRAM** when a frame blends or rotates much. In the demo program this reduced the start scene from 35 to 12 ms per frame, together with moving its texture to internal RAM.

---

## 11. Core variants

> Unless marked M, nothing in this section was measured. It lists what the vendor library does for other cores when it is executed in an emulator (L), or what its code shows (S).

### 11.1 Known devices
| Device | Marketing name | Vector unit | Library build | Src |
|---|---|---|---|---|
| STM32H7R7, H7S7 | NeoChrom | no | Cortex-M7 r01 | M for H7S7, vendor documentation |
| STM32U599, U5A9 | NeoChrom | no | Cortex-M33, revision not verified | vendor documentation |
| STM32N6 | NeoChrom | no | Cortex-M55 r01 | vendor documentation and forum |
| STM32U5F7, U5F9, U5G7, U5G9 | NeoChromVG | yes | Cortex-M33 PVG | M5 for U5G9, vendor documentation |

A PVG library build for the Cortex-M85 exists. No matching device is known.

### 11.2 Capability bits
| Bit | Meaning for the library | STM32H7S7 | STM32U5G9 |
|---|---|---|---|
| CONFIG 28 | ROP present; without it the library blends inside the program | 1 | 1 |
| CONFIG 18 | Depth test through `0x1e0` | 0 | 0 |
| CONFIG 20 | Together with bit 18 and depth enabled: draw commands get bit 30 | 0 | 0 |
| CONFIG 31 | not used by the library; name AXIM (H) | 1 | 0 |
| CONFIGH 8 | Radial gradient | 0 | 1 |
| CONFIGH 9 | Vector unit; `0x368` and `0x374` are initialised with 0 | 0 | 1 |
| CONFIG 17 | Compressed formats (TSC); name from the header (H) | 0 | 0 |
| none | Length of the program memory, 16 or 32 words. No register was found that tells it | 16 | 32 |
| CONFIGH 6, 7 | not used by the library | 0 | 1 |

- The whole registers read CONFIG `0x74010104` and CONFIGH `0x000003e3` on the STM32U5G9, IDREG is the same on both devices (M5).
- Names of further bits in the public header (H): CONFIG [30] texture filter, [29] TSC6, [27] asynchronous clock, [26] dirty region, [21] MMU, [20] depth compression, [18] depth buffer, [17] TSC, [16] clock gating, [11:8] cores, [7:0] threads; CONFIGH [0] anti-aliasing, [1] DEC, [2] 10 bit, [8] radial, [9] VG, [10] TSC12. Both devices therefore report one core and four threads.
- The remaining bits made no difference to the library when all were 0, all 1 or all inverted (L).
- The library accepts only IDREG `0x86362000`, for both variants. The ID does not tell them apart (L).
- A second clip rectangle (`0x158`, `0x15c`) is used if `0x15c` reads non-zero (L).
- `0x1dc` >= `0x00240600` makes the library choose depth format 0x1d instead of 0x1c (L).

### 11.3 Vector graphics unit (PVG)
Measured on the STM32U5G9 at `0x4002f000`; clock enable RCC_AHB1ENR (`0x46020c88`) bit 20, reset RCC_AHB1RSTR (`0x46020c60`) bit 20. Sections 3 to 9 apply to this device as well: 282,624 random program words gave the results of the model without an exception (M5).

**Registers**

| Offset | Content | Src |
|---|---|---|
| 0x320/324, 0x330/334, 0x340/344, 0x350/354 | Vertices 0..3 as 32-bit floats. The values are converted to 16.16, cut off towards 0 and not rounded, and stored in `0x120`..`0x154`; the last write wins. Read as 0 | M5 |
| 0x328/32c | Fan point as 32-bit floats, stored in `0x10c`/`0x128`. Read as 0 | M5 |
| 0x10c, 0x128 | Fan point x, y in 16.16 | M5 |
| 0x360 .. 0x380 | 3 x 3 vertex matrix, row by row, 32-bit floats: X = a x + b y + c, Y and W likewise; the vertex is (X / W, Y / W). Perspective is therefore possible. 1, 0, 0, 0, 1, 0, 0, 0, 1 after a reset | M5 |
| 0x4d4 | Largest distance between a curve and its chords, 16.16 pixels; `0x8000` = 0.5 after a reset. Larger values give fewer chords, see section 11.6 | M5 |
| 0x388 | 0 = vertex matrix on, 1 = off. With 2, 3 and `0xffffffff` nothing was drawn | M5 |
| 0x1e0 | Second CODEPTR, layout as `0x11c`. Used by triangles, quads and curves of the other winding direction, see below | M5 |
| 0x1d0 [16] | 1 = edge pixels are written like inner pixels, without mixing by coverage. The program handles the coverage itself | M5 |
| 0x158, 0x15c | Second clip rectangle, layout as `0x110`, `0x114`. `0x15c` is `0x7fff7fff` after a reset | M5 |

- The matrix acts when the primitive is drawn, so it may be written before or after the vertices. It applies to all vertices including the fan point, whether they were written as float or as fixed point.
- **A primitive uses `0x1e0` instead of `0x11c`** if the polygon runs clockwise on the screen (y downwards), for a curve decided separately for each part of the fan. **Writing `0x11c` also sets `0x1e0` to the same value**; writing `0x1e0` changes only `0x1e0`. A driver that uses one program for everything therefore needs `0x11c` only, and one that uses two must write `0x11c` first.

**Draw commands (M5)**

| DRAW_CMD | Primitive | Vertices |
|---|---|---|
| 6 | Quadratic Bézier curve, filled as a fan | start, control, end, fan point |
| 7 | Cubic Bézier curve, filled as a fan | start, two controls, end, fan point |
| 8 | Quadratic curve, one pixel wide | as 6, no fan point |
| 9 | Cubic curve, one pixel wide | as 7, no fan point |
| 10 | Line, one pixel wide | two |
| 11 | Triangle from the fan point to one edge | two, fan point |

- Commands 6 and 7 cover the area between the curve and the fan point. Parts that overlap are drawn several times, each with the program of its direction. The number of hits, counted with sign, equals the winding number; against the exact curve 1 to 7 pixels at the edges differed for curves within 64 x 64 pixels.
- **Anti-aliasing:** DRAW_CMD bit 26 smooths the outer edge or curve of commands 6, 7 and 11 and is sufficient for filling. Bits 23 to 25 also smooth the inner edges of the fan, which adds nothing to a filled path. Thin lines and curves need bits [26:23].
- Edges of quads and triangles (M5): bit 26 = P0 to P1, 25 = P1 to P2; quad 24 = P2 to P3, 23 = P3 to P0; triangle 24 or 23 = P2 to P0. Compared with exact areas the coverage was 0.05 too large on average, at most 0.18.
- **r3 holds the coverage** of the pixel in eighths, 0 to 8, in all four channels when the program starts.
- Command 4 with a float in vertices 0 and 1 and a 16.16 value in vertex 2 is a normal triangle.
- Large fans cost time: everything between the curve and the fan point is drawn. It is faster to place the fan point at the start of a curve, so that only the area between curve and chord is filled, and to add one triangle between chord and centre. The library does this as well (M5, L).

**Stencil formats (M5)**

| Format | 8-bit value s in memory | Alpha when read |
|---|---|---|
| 0x2e | even-odd rule | s modulo 16: rises from 0 to 1 at 8, falls back to 0 at 16 |
| 0x2f | non-zero rule | low seven bits as a signed number n: the smaller of \|n\| / 8 and 1 |

r, g and b come from TEX_COLOR. Between 0 and 8 the values are 00, 1f, 3f, 5f, 7f, 9f, bf, df, ff.

**Filling a path (M5)**
1. Fill the stencil with `0x80`. This value stands for winding number 0. Starting with 0 fails, because subtraction stops at 0.
2. Bind the stencil as TEX3 in format 0x09 (L8). Format 0x08 does not work, since its r, g and b are constant.
3. Load the two words `8a9f5a24_080c0182` (r1 + r3) and `8a9f5a34_080c0182` (r1 - r3). Write their addresses to `0x11c` and `0x1e0` with a preload of TEX3 at the pixel position into r1, for example `0x141fbc08` and `0x141fbc09`. Set `0x1d0` to `0x00010001`.
4. Set any fan point. Send command 11 for each straight edge, 6 or 7 for each curve, with bit 26 set. All parts of the path, also holes, go into the same stencil.
5. Bind the stencil as TEX3 in format 0x2e or 0x2f and draw the bounding rectangle, with the alpha as coverage.

The stencil has room for 15 windings in each direction. Compared with exact areas, a star, a circle, a quad with a hole and a path of mixed segments had a mean error of 12 to 19 of 255 levels at edge pixels; without anti-aliasing it was 56. The winding number and both rules were correct. `vecdemo.py` draws a complete picture this way.

**Radial gradient (M5)**

Bit 7 of the texture mode, FSTRIDE [23], replaces the coordinate (u, v) by (0, sqrt(u² + v²)). The gradient is a texture one texel wide whose rows are the colours from the centre outwards. The matrix places the centre and scales the radius, so ellipses are possible. Clamp, repeat, border and mirror act on the radius. For 32,768 random positions the row was the integer part of the radius, except for radii less than 0.1 from a whole number.

The bit belongs to the texture that is read: that texture is read at (0, length), whether it is preloaded or read by the program with the coordinates in r1. Other textures use their plain coordinates in the same draw command, also if TEX1 has the bit set.

**Other observations (M5)**

- MATMULT bit 28 = 1: u and v advance by 1 per pixel, m02 and m12 still apply, the scale factors do not. This is the bypass bit of the matrix (H). With the bit set, a primitive takes 24 cycles less (M, M5: 1,532 and 1,529 cycles less for 64 rectangles). Set it for everything without a texture as well, since the coordinates are calculated there too.
- MATMULT bit 26 = 1: u and v arrive as two half-precision floats instead of 12.4 numbers, x in the low half. Their value is 16 u and 16 v; with bit 27 set as well it is u and v. 49,152 values each were right within the precision of the format. Bit 27 alone gives 12.4 numbers divided by 16. Bits 26 and 27 work the same on the STM32H7S7 (M).
- Constant port `0x210`/`0x214`: no effect, as on the STM32H7S7.

**On the STM32H7S7** the float vertex registers read 0 and are ignored, DRAW_CMD 6..11 draw nothing, formats 0x2e and 0x2f read as zero, the matrix at `0x360` has no effect, and `0x1e0` and ROP bit 16 have no effect on a plain quad (M).

### 11.4 Edge port of the Cortex-M33 r01 build
This build sends triangles, rectangles and quads through an indexed port instead of the vertex registers (L). It writes an index to `0x138` and data to `0x13c` with the hold flag, and draws with command `0x30000002`.

| Index | Data |
|---|---|
| 0x06 | 0, before the draw command |
| 0x08, 0x09 | Start x, y in 16.16; the top vertex, usually rounded down |
| 0x12..0x1d | Four edges with three values each in 24.8: E at the centre of the start pixel, dE/dy, dE/dx |
| 0x1e | 1, only sent for the orientation in which the inside is negative |
| 0x2b | 4 |

E is 0 on the edge. STARTXY is always 0; only ENDXY follows the shape. On the STM32H7S7 eight recorded quads drew nothing (M).

### 11.5 Differences between library builds
| Build | Family | Observation | Src |
|---|---|---|---|
| Cortex-M7 r01, Cortex-M33 r02 | P | Same command lists in all 91,343 test calls | L |
| Cortex-M33 r01 | P | Edge port of section 11.4; writes `0x094` = 4 at start | L |
| Cortex-M55 r01 | P | 300 of 300 core cases and 283 of 300 vector cases identical to the M7 build; inspected differences are rounding | L |
| Cortex-M33 PVG r01 | PVG | Section 11.3 | L |
| Cortex-M85 PVG r01 | PVG | 300 of 300 core cases and 279 of 300 vector cases identical to the M33 PVG build; inspected differences are rounding | L |

### 11.6 Further features of the STM32U5G9
All statements in this section were measured on the STM32U5G9 (M5). **The STM32H7S7 has none of these features (M):** there `0x040`, `0x0e0`, `0x10c`, `0x128`, `0x14c`, `0x158`, `0x15c`, `0x19c`, `0x1e0`, `0x360` to `0x380`, `0x388`, `0x4d4` and `0xffc` cannot be written, and the additional formats are not usable. Bit 7 of the format does not dither there; the unit then stores 32-bit values and destroys the image. The same sweep of the whole 4 KB window on both chips (`regmap1.py`) found no register that only the STM32H7S7 has, and the writable registers of both keep the same bits.

**Program key, `0x14c`**

Each half of a program word is combined with the 32-bit value of `0x14c` by exclusive or while it is loaded through `0x0c8` and `0x0cc`. The value is 0 after a reset. With another value, programs must be loaded in the changed form. Words already loaded are not affected. 512 random words for each of seven keys agreed with the model. **Leave the register at 0.**

**Additional texture formats**

| Format | Bits | r | g | b | a |
|---|---|---|---|---|---|
| 0x0f | 32 | 31..24 | 23..16 | 15..8 | 255 |
| 0x13 | 16 | 4..0 | 10..5 | 15..11 | 255 |
| 0x39 | 24, packed | 23..16 | 15..8 | 7..0 | 255 |
| 0x3c | 24, packed | 7..0 | 15..8 | 23..16 | 255 |
| 0x40 | 8 | 7..6 | 5..4 | 3..2 | 1..0 |
| 0x41 | 8 | 1..0 | 3..2 | 5..4 | 7..6 |
| 0x42 | 8 | 3..2 | 5..4 | 7..6 | 1..0 |
| 0x43 | 8 | 5..4 | 3..2 | 1..0 | 7..6 |
| 0x44 | 16 | 7..0 | 7..0 | 7..0 | 15..8 |
| 0x45 | 8 | 3..0 | 3..0 | 3..0 | 7..4 |
| 0x46 | 16 | 14..10 | 9..5 | 4..0 | 15 |
| 0x47 | 16 | 11..8 | 7..4 | 3..0 | 15..12 |
| 0x48 | 16 | 5..1 | 10..6 | 15..11 | 0 |
| 0x49 | 16 | 4..0 | 9..5 | 14..10 | 15 |
| 0x4a | 16 | 7..4 | 11..8 | 15..12 | 3..0 |
| 0x4b | 16 | 3..0 | 7..4 | 11..8 | 15..12 |

Formats 0x13, 0x39, 0x3c, 0x40..0x43 and 0x46..0x4b were also written correctly. 0x44 and 0x45 store alpha as shown and a grey value that was not analysed (?). Writing 0x0f was not analysed (?). **Format 0x08 (A8) can be written on this device:** it stores the alpha, and the blend unit works with it. With `0x1d0` = `0x400` a stencil can therefore be multiplied by a mask in one pass. All remaining values up to 0x7f read as zero.

**Dithering, bit 7 of the format**

When a texture is read, format f + 0x80 is the same as f. When it is written, bit 7 switches on ordered dithering for formats with less than 8 bits per channel. Before the lower bits are cut off, a value is added that depends on the lowest bit of the pixel position. The step of a channel with n bits is q = 256 / 2^n:

| | x even | x odd |
|---|---|---|
| y even | 0 | q / 2 |
| y odd | 3 q / 4 | q / 4 |

The sum is limited to 255. For RGB565 the values are 0, 4, 6, 2 for r and b and 0, 2, 3, 1 for g. Alpha is not changed. All 256 input values were checked for the formats 0x04, 0x05, 0x06, 0x13, 0x38, 0x40, 0x46 and 0x47. Example: format `0x84` writes RGB565 with dithering at no extra program words.

The same result is possible on every variant with one more program word. TEX3 is a 2 x 2 texture in format 0x01 with repeat mode that holds the four offsets; the program reads it at the pixel position and adds it with clamping. For a copy with the source preloaded into r0 (M, 4,096 of 4,096 pixels as computed for RGB565, `dith_sw.py`):

```
00000000_180c0181    r3 = TEX3[pixel]
8000180d_000c0002    out.rgb = r0 + r3, out.a = r0.a; write TEX0; end
```

**Texture row offset, `0x040`**

A signed number with four fraction bits in [31:12] that is added to the v coordinate of every texel read, for TEX1 to TEX3, for the preload and for both kinds of texture reads in a program. With nearest filtering, bits [15:12] act through the rounding to a row; with bilinear filtering they shift by sixteenths of a texel. The result is clamped in clamp mode. Bits [11:0] had no effect. TEX0 was not tested.

**Curve quality, `0x4d4`**

A filled cubic curve, 56 pixels wide, had these differences from the exact curve:

| 0x4d4 | Pixels that differ | Remark |
|---|---|---|
| `0x00008000`, reset value | 2 | like 32 chords |
| `0x00020000` | 8 | like 16 chords |
| `0x00040000` | 23 | |
| `0x01000000` and above | 200 | like 4 chords |

Values below the reset value did not improve the result.

**Other registers**

| Offset | Observation |
|---|---|
| 0x118 [24] | 1 after a reset, cleared by any write to `0x360`: marks the vertex matrix as identity (V). No effect of its own on the picture |
| 0x118 [31] | MMUL_NONPERSP (H). No effect on picture or speed found |
| 0x118 [25] | Named MMUL_QUAD_BEZ (H). No effect found on u,v or on the shape for rectangles, triangles and quads |
| 0x11c [31:16] | Program address for "background pixels" (V, H). No primitive and no DRAW_CMD bit was found that runs it |
| 0x0e4 | Only bit 2 has an effect: it changes a few edge pixels of thin smooth curves. No effect on speed. Purpose unknown |
| 0x19c | `0xff000000` after a reset. Bits 29 and 30 change a few pixels of thin smooth curves; with 0 a test of rectangles and curves ran 3 % faster. Purpose unknown |
| 0x00c, 0x02c, 0x03c, 0x08c, 0x094, 0x0c0, 0x0e0, 0x600, 0xffc | Writable; no single bit has an effect on the test pictures. For those from `0x094` on the speed was measured as well: no difference. `0xffc` keeps bits [6:1] only |
| 0x184..0x18c | Depth registers: writable, no effect |
| 0x800..0x81c | Texture base addresses of TEX0 to TEX3 as pairs of low and high half; the headers name `0x804`, `0x80c`, `0x814`, `0x81c` as high halves (H). On this device both show the 32-bit address and cannot be written |
| 0x840..0x84c | The same for CMDRINGSTOP and CMDADDR |
| DRAW_CMD [30] | Colour gradient counts from the corner of the 4 x 4 pixel block that holds the first pixel, not from the pixel itself: the start value is meant for x and y rounded down to a multiple of 4. No effect without gradient |
| DRAW_CMD [31] | No effect found |
| DRAW_CMD [28], [29] | Bit 28 suppresses everything that is drawn as polygon (triangles, quads, edges of curves), bit 29 everything that is drawn as rectangle. Thin curves consist of both |

**Search for unknown instructions**

- The 20 format 2 opcodes without effect have none on this device either. All 32,768 combinations of opcode, C field, X field and position in the program were run.
- 1,392,640 cases of systematic tests agreed with the model: these combinations, all operand selectors, all fields of the low half, and pairs of words that could pass on hidden state.
- 10,752 random programs were run inside rectangles, polygons, lines and curves, 251,151 pixels. 14 pixels differed. The ten that were examined belong to programs that discard pixels depending on r3, in curves that draw some pixels twice with different coverage. The model computes one pass only.
- DRAW_CMD values 0x10 to 0xff behave like their low four bits.

### 11.7 Vector drawing without the vector unit
The STM32H7S7 can fill paths with smooth edges as follows (M, `emuvg.py`):

1. The CPU applies the vertex matrix and splits curves into chords.
2. Fill an L8 stencil with `0x80` and bind it as TEX3. Bind the program for each triangle (fan point, chord start, chord end) by its direction: one program writes stencil + 16, the other stencil - 16.
3. Use command 4 with DRAW_CMD bit 25 and ROPBLEND_MODE 1. The mixing of section 7.3 then adds or subtracts exactly the coverage w of 0 to 16. With the vertex order above, bit 25 smooths the outer edge. The stencil has room for 7 windings in each direction.
4. Draw the bounding rectangle. The program computes n = |stencil - 128|, for the even-odd rule the distance of n to the next multiple of 32, multiplies by 16 with clamping and uses the result as alpha. The non-zero rule needs 8 words, the even-odd rule 12, both with paint texture and colour.
5. A radial gradient is a small texture of one quarter of the circle in mirror mode with bilinear filter.
6. Thin curves are quads, one pixel wide, with DRAW_CMD bits 24 and 26 for the two long edges.

The picture of `vecdemo.py` drawn this way differs from the one of the STM32U5G9 by 1.3 of 255 levels on average; 18 of 65,536 pixels differ by more than 48 levels. It takes 924 triangles and quads and 17,200 list words instead of 3,088. The time was not measured.

---

## 12. Validation, limitations and legal notes

### 12.1 Validation
| Test | Result | Tool |
|---|---|---|
| Random 64-bit words with random register contents, chip against software model | 937,984 of 937,984 cases bit-exact | `pruefung.py` |
| Systematic search for unknown instructions on the STM32U5G9 | section 11.6 | `search1.py`, `search2.py` |
| Draw commands, formats, registers, command words and program key on the STM32U5G9 | section 11.6 | `search3.py` to `search9.py`, `key.py`, `half.py`, `dith.py`, `tess.py` |
| The same test on the STM32U5G9 | 282,624 of 282,624 cases bit-exact | `pruefung.py` |
| Vector unit of the STM32U5G9 against computed shapes | section 11.3 | `vec1.py` to `vec11.py` |
| 396 words recorded from the vendor library, 24,408 pixels | bit-exact | `hwtest.py` |
| 19 image filters of the vendor library, 3,600 pixels each | bit-exact | `chipfilt.py` |
| 35 compiled programs, 3,600 pixels each | bit-exact | `hw_compiler.py` |
| All 16,384 combinations of format 2 opcode, C and X | effects as listed in section 5.4 | – |
| The 20 format 2 opcodes without effect, 52,736 runs with random fields, executed words counted | no jump, skip or repetition | `sprungtest.py` |
| The same opcodes with other textures, modes, formats, primitives and register settings | no difference from a NOP | `regs4.py` |
| Registers `0x118`..`0x2ec`, `0x388`, `0x4d0`, `0x600`, `0x01c` set to two patterns, 512 random programs each | no change of instruction behaviour | `regact.py` |
| Remaining registers of the 4 KB window, except addresses and command registers, set to all ones | no change of instruction behaviour | `gaps.py`, `gapfx.py` |
| Formats, filtering, blending, primitives, matrix, anti-aliasing | sections 6 to 8 | `texfmt.py`, `filt.py`, `prim2.py`, `matrix.py`, `aa.py`, `drawbits.py`, `spec_check.py` |
| Search of the shader tables in 17 vendor library builds for unknown words (static; confirmed independently for 6 builds) | no format 2 word outside the image filters; words assembled at run time are not covered | – |
| Self test of the demo program, 14 groups, 1.69 million pixels in one run: instructions, formats, filter, wrapping, blending, colour key, primitives, anti-aliasing, matrix, gradient, four targets | bit-exact; edges and matrix within the limits of sections 6.4 and 7.2 | `demo/selftest.h` |
| Gradient, wrapping, block layout, precision | as stated in sections 6 and 7 | `gradmat.py`, `wrapfilt.py`, `blockedge.py` |
| Command lists of section 9.3 | output as computed from sections 5 and 8 | `manual_check.py` |

The model is `nemac/isa.py`. Apart from `nemac/`, the scripts and recordings in the column "Tool" are not part of this repository.

### 12.2 Limitations and open points
| Topic | Status |
|---|---|
| Upper half of CODEPTR | Named as program address for background pixels (V, H); no effect found |
| Registers `0x600`, `0x0c0`, `0x0e0`, `0x0e4`, `0x19c`, `0xffc` | Measured effects in section 11.6 are small or none; purpose unknown |
| Combinations of registers and the order of writes | Every single bit was tested on its own (`regbits.py`), on both chips. Side effects that need a certain order, like the one of MM02 (section 6.4), cannot be excluded |
| 20 format 2 opcodes without effect | May belong to units this device lacks |
| Block compression TSC, 24-bit formats on the STM32H7S7, writing 10-bit formats | Not analysed or not usable |
| Hold flag of the command processor | Used as the library uses it |
| DRAW_CMD bit 31 | No effect found |
| Depth, debug and hold registers | Not measured |
| Code of the vendor library that no test reached | See B.5 |
| All devices other than the STM32H7S7 and the STM32U5G9 | Not measured |

### 12.3 Legal notes
- The instruction set, formats, blending and drawing rules in sections 3 and 5 to 8 rest on measurements, apart from the entries marked otherwise. Statements marked S come from disassembly of the vendor library. No vendor code is reproduced.
- The vendor library is subject to its own licence (SLA0048).
- The core may be covered by patents, for example US 9,202,308.
- Have the legal situation checked before shipping products based on this document.

---

## Appendix A. Register index
Offsets that software uses or that were found on the STM32H7S7. Additional registers of other variants are in section 11.

| Offset | Name | Section |
|---|---|---|
| 0x000 | TEX0_BASE | 4.1 |
| 0x004 | TEX0_FSTRIDE | 4.1 |
| 0x008 | TEX0_RESXY | 4.1 |
| 0x00c | – | 4.1 |
| 0x010 | TEX1_BASE | 4.1 |
| 0x014 | TEX1_FSTRIDE | 4.1 |
| 0x018 | TEX1_RESXY | 4.1 |
| 0x01c | TEX_COLOR | 4.1 |
| 0x020 | TEX2_BASE | 4.1 |
| 0x024 | TEX2_FSTRIDE | 4.1 |
| 0x028 | TEX2_RESXY | 4.1 |
| 0x02c | – | 4.1 |
| 0x030 | TEX3_BASE | 4.1 |
| 0x034 | TEX3_FSTRIDE | 4.1 |
| 0x038 | TEX3_RESXY | 4.1 |
| 0x03c | – | 4.1 |
| 0x080 | – | 4.7 |
| 0x08c | – | 4.7 |
| 0x098 | – | 4.7 |
| 0x09c | – | 4.7 |
| 0x0c0 | – | 4.8 |
| 0x0c4 | IMEM_ADDR | 4.2 |
| 0x0c8 | IMEM_DATAL | 4.2 |
| 0x0cc | IMEM_DATAH | 4.2 |
| 0x0d0 | – | 4.7 |
| 0x0e4 | – | 4.8 |
| 0x0e8 | CMDSTATUS | 4.5 |
| 0x0ec | CMDRINGSTOP | 4.5 |
| 0x0f0 | CMDADDR | 4.5 |
| 0x0f4 | CMDSIZE | 4.5 |
| 0x0f8 | INTERRUPT | 4.5 |
| 0x0fc | STATUS | 4.5 |
| 0x100 | DRAW_CMD | 4.3 |
| 0x104 | STARTXY | 4.3 |
| 0x108 | ENDXY | 4.3 |
| 0x110 | CLIPMIN | 4.3 |
| 0x114 | CLIPMAX | 4.3 |
| 0x118 | MATMULT | 4.3 |
| 0x11c | CODEPTR | 4.2 |
| 0x120 | PT0_X | 4.3 |
| 0x124 | PT0_Y | 4.3 |
| 0x12c | DRAW_COLOR | 4.3 |
| 0x130 | PT1_X | 4.3 |
| 0x134 | PT1_Y | 4.3 |
| 0x138 | – | 4.3 |
| 0x13c | – | 4.3 |
| 0x140 | PT2_X | 4.3 |
| 0x144 | PT2_Y | 4.3 |
| 0x148 | CLID | 4.5 |
| 0x150 | PT3_X | 4.3 |
| 0x154 | PT3_Y | 4.3 |
| 0x158 | – | 4.8 |
| 0x15c | – | 4.8 |
| 0x160..0x180 | MM00..MM22 | 4.3 |
| 0x184..0x198 | – | 4.3 |
| 0x1a0..0x1bc | – | 4.3 |
| 0x1c0..0x1cc | – | 4.3 |
| 0x1d0 | ROPBLEND_MODE | 4.4 |
| 0x1d4 | ROPBLEND_DST_CKEY | 4.4 |
| 0x1d8 | ROPBLEND_CONST_COLOR | 4.4 |
| 0x1dc | – | 4.8 |
| 0x1e0 | ZFUNC | 4.4 |
| 0x1e4 | ZMIN | 4.4 |
| 0x1e8 | ZMAX | 4.4 |
| 0x1ec | IDREG | 4.6 |
| 0x1f0 | CONFIG | 4.6 |
| 0x1f4 | CONFIGH | 4.6 |
| 0x200 | C0 | 4.2 |
| 0x204 | C1 | 4.2 |
| 0x208 | C2 | 4.2 |
| 0x20c | C3 | 4.2 |
| 0x210 | FRAG_CONADDR | 4.2 |
| 0x214 | FRAG_CONDATA | 4.2 |
| 0x2f0 | – | 4.7 |
| 0x2f4 | – | 4.7 |
| 0x2f8 | – | 4.7 |
| 0x368 | – | 4.8 |
| 0x374 | – | 4.8 |
| 0x388 | – | 4.5 |
| 0x4d0 | – | 4.8 |
| 0x600 | – | 4.8 |
| 0xff4 | – | 4.7 |

---

## Appendix B. Notes on the vendor library
Findings about NemaGFX 1.4.17 that matter when its output is compared with this manual, or when it is used together with own code.

### B.1 Image filters
The library contains 24 image filters (`nema_blit_*`) that were found in none of the public headers examined. They use instruction features that the public functions never use: format 2, coordinate steps, min and max, output to a computed position. Their programs are in `libscan/programs.json`.

| Function | Computes | On the STM32H7S7 |
|---|---|---|
| `yuv420_planar`, `yuv422_planar`, `yuv444_planar`, `yuv420_semiplanar` | YUV to RGB with op 16 | program matches the model; the semiplanar input format 0x44 reads as zero on this device |
| `yuv444_packed` | The same from 24-bit input, format 0x3c | input format not usable |
| `mean`, `gauss` | 3 x 3 kernels | works, up to 4.2 of 255 off through truncation |
| `blur`, `edge`, `color_correction` | 3-tap filter, horizontal difference, 3 x 3 colour matrix | works if the weights are passed in reverse order |
| `contrast_linear`, `binary`, `warp`, `3L8_to_RGB` | Stretch, threshold, lookup by coordinate image, merge of planes | works |
| `ycbcr_to_rgb` | BT.601 full range | **wrong colours as shipped**; correct with byte-reversed constants (mean error 0.5, maximum 3.7) (M) |
| `rgb_to_ycbcr` | BT.601 full range | same problem, according to the model |
| `gamma` | Table lookup, exponent 2.2 | **black picture** (M), see B.2 |
| `hist_equalization` | Table lookup | lookup misses the table, according to the model |
| `median`, `sharpen_laplace`, `debayer` | | wrong; they assume a coordinate step without texture access and step 5 = (x, y + 2), the last two also more than 16 words |
| `sharpen_gauss` | 2 * centre - gauss | issues no draw command and overwrites half of its own program (M), see B.2 |
| `bayer_L8_to_RGB`, `RGB_to_3L8` | Mosaic to RGB, split into planes | not run on the chip; exact in the model |

### B.2 Defects to be aware of
- **Leftover constants.** `nema_blit_gamma` leaves C0 = `0x00000ff0`, `nema_blit_ycbcr_to_rgb` leaves C0 = `0x00ff0088`. A following `nema_set_blend` expects C0 = 0 but does not write it. A blend after gamma was tinted by up to 240 in red and 15 in green (M). Write `0x200` = 0 after these filters.
- **Gamma table.** `nema_blit_gamma` spreads 256 bytes over a 4096-byte buffer, entry i at byte 16 * i + (i >> 4). A smaller buffer is overrun. The program reads only the first 256 bytes, so a grey ramp comes out black (M).
- **`nema_blit_sharpen_gauss`** ends with writes to IMEM addresses 0x18..0x1f. They wrap around to words 8..15 and destroy the program. Without these writes and with an own draw command the result is correct, mean error 0.6 (M).
- **`nema_vg_generate_raster_font`** never returns if all bitmaps together have less than 8192 bytes (L, S). It returns NULL without an error if no target is bound that is at least as high as a line (S). It binds each glyph as an A8 target, which the STM32H7S7 cannot write: groups of four pixels at the edges get the same value (M). The fonts of the STM32U5G9 are clean (M5).
- **Dashed strokes:** the loop that divides a line into dashes does not end for some lengths, 1 to 7 % of random TSVG files (S).
- **Table filters.** Both filters with a table put entry i to byte 16 * i + (i >> 4), but the program looks at (i & 15) * 16 + (i >> 4). Only the first 16 entries are where they are read. `nema_blit_hist_equalization` allocates 256 bytes and writes up to byte 4095, beyond the end of its buffer; later calls read what earlier ones left (L).
- **`nema_blit_gamma`** also exchanges red and blue and scales texture 1 to w x h (M).
- **`nema_blit_warp`** draws a rectangle of the size of texture 1; w and h describe the map only (L).
- **`nema_blit_bayer_L8_to_RGB`** reads texture 3, and w and h are half the size of the image (L).
- **`nema_blit_yuv420_planar`, `nema_blit_yuv422_planar`** with stride -1 give the U and V planes a stride of 0 (L).
- **`nema_blit_contrast_linear`** multiplies a sum that is already limited, which is too bright for ranges below 128, and writes beyond its array of 16 words for very small ranges (L). On a core with 16 program words it then also overwrites the resident words, and nothing is drawn correctly until the next initialisation (S).
- **`nema_blit_median`, `nema_blit_sharpen_laplace`, `nema_blit_debayer`** also write to rows above the target (M). The last pass of `debayer` starts with DRAW_COLOR in r0, so its result depends on what was drawn before (L).
- **Filled ellipses, circles and rounded rectangles of the build without vector unit** lack parts with the non-zero rule (M).
- **Accurate gradients:** the entries between two colour stops that the GPU does not fill keep what was in the memory (L). If the first stop is not 0 or the last one not 1, the library reads beyond the end of both arrays (S).
- **Gradients with unordered stops**, or without any stop in 0..1, become a grey ramp from black to white (S).
- **Conical gradients:** the borders of the quadrants are cut to whole pixels, the centre is not. A centre between two pixels shows seams (S). The build without vector unit ignores the clip rectangle of the program for shapes that it draws without stencil, except rings (S).
- **Dashed strokes of a single point** draw a cap in the direction that the last dashed line has left (S). A part of a path that lies in a gap as a whole gets the end cap of an earlier dash (S).
- **Nearly flat fills.** Fills are painted in the box around the path, 1.5 pixels larger along the axes of the path. If the matrix makes nearly a line of the shape, or a row of it is not longer than 0.001, that box contains hardly any pixel centres and the shape is missing in part or as a whole (S).
- **Even-odd fills that begin with a CLOSE**, build without vector unit: a triangle goes to a corner that the drawing before has left in the GPU (S).
- **Text:** a UTF-8 sequence that is cut off at the end of a string makes the library read beyond that end. Kerning in vector fonts is 0.5 pixels too narrow for each pair (S).
- **Matrix of zeros**, build without vector unit: circles, ellipses and rounded rectangles of the vector graphics never return (S). `nema_set_matrix` with a last element of 0 writes NaN into the matrix of the caller (S).
- **Circular lists.** A block of commands given to `nema_cl_add_multiple_cmds` that is larger than a sector is written over the next sectors, and one larger than the list beyond its end: 400 commands into a ring of 2048 bytes write 316 words behind it (S). Binding a circular list a second time loses the commands that follow (S).
- **Lists that are full.** The last command that would fit exactly is refused. A line that was refused is drawn together with the next line or shape (S).
- **Lists that jump or branch to themselves** never end (S).
- **Gradients of changing quality.** A gradient that was created at a low quality and is set again at a higher one is written beyond its table (S).
- **Clip buffers.** After one shape for which the buffer for large coordinates was too small, all later ones are refused until the next initialisation (S).
- **Dash patterns and filled arcs**, PVG build: as long as a dash pattern is set, arcs in filled paths have gaps (S).
- **Failed allocations.** `nema_vg_path_create` and `nema_vg_grad_create` write to address 0, and so does a list that got no memory. `nema_vg_generate_raster_font` does not return if a later allocation fails (S).
- **Gradient paints without a gradient** crash; a conical paint uses matrices that were never set (S).
- **Failed initialisation.** If the ID check fails, the library treats all capability bits as 0 (L).

### B.3 Resident words
`nema_init` loads NOPs to 0x18..0x1e and `80000009_08000002` (out = r0) to 0x1f. With 16 words of IMEM these are the locations 8..15 (L). `nema_vg_init` of the PVG build loads five more words to 0x13..0x17.

### B.4 Vector fonts and TSVG
**Fonts.** Vector font version 2 is accepted, version 1 is accepted with a "deprecated" error, others are rejected (L). Both use the units per em of the font, and 2048 if that is 0 (S).

**TSVG** is a FlatBuffer with the file identifier `TSVG` at byte offset 4 (S, confirmed by running with synthetic files). Numbers are FlatBuffers field indices; field names are chosen here.

| Table | Field: type, meaning (default) |
|---|---|
| Root | 0: vector of Shape tables; 1: float width; 2: float height; 3: vector of 9 floats, matrix |
| Shape | 0: Path; 1: Paint for the fill; 2: Paint for the stroke; 3: byte, fill rule (0 = even-odd, other = non-zero; absent or 0 selects rule 1 of the API); 4: Predefined shape; 5: Text; 6: Stroke style |
| Path | 0: byte vector, segments as in the path API; 1: float vector, coordinates; 2: float vector, 9-element matrix; 3: float vector, bounding box |
| Paint | 1: uint32 colour (0xff000000); 2: Gradient; 3: float stroke width (1.0); 4: float opacity (1.0) |
| Gradient | 0..3: float x1, y1, x2, y2 (linear); 4, 5: float cx, cy; 6: float radius x (0.5); 7: byte, edge mode; 8: float vector, stops; 9: uint32 vector, colours; 10: byte type (0 = radial, absent or other = linear); 11: float radius y (0.5) |
| Predefined | 0: byte type (1 rectangle, 2 line, 3 ellipse, 4 circle); 1, 2: x, y; 3..6: x1, y1, x2, y2; 7, 8: width, height; 9, 10: rx, ry; 11: r; 12, 13: cx, cy; 14: float vector, matrix. A rectangle with rx or ry is drawn rounded |
| Text | 0, 1: float x, y (baseline); 2: float size (12.0); 3: string; 4: float vector, matrix |
| Stroke style | 0: byte join style; 1: byte cap style; 2: float miter limit (4.0); 3: float vector, dash pattern; 4: int32 number of dashes (without it the pattern is ignored); 5: float dash phase (0) |

Per shape the fill is drawn first, then the stroke. A file without the identifier is refused with error `0x8000`. Text needs a bound vector font.

### B.5 Parts of the library that were not executed
The functions were run in an emulator with many arguments. 41,779 of 44,263 instructions (94.4 %) of the Cortex-M33 PVG build and 44,654 of 46,973 (95.1 %) of the Cortex-M7 build were executed. Instructions under a condition count only if the condition was met. The rest was read and searched for constants that did not occur before (S). It consists of:

| Code | Why it was not executed |
|---|---|
| `clipped_path_free`, `color_lerp`, `get_paint_type`, `get_stroke_width`, `lerp`, `reenable_global_matrix`; `enable_scaling` in the Cortex-M7 build, `set_vertex_matrix` in the Cortex-M33 build | Nothing calls these functions, and no header declares them |
| `nema_set_blend`, `nema_enable_depth`, `nema_bind_depth_buffer`, start-up | Branches for GPUs without a blend unit, with a depth buffer or with another identification |
| `nema_vg_print`, second half of the line wrapping | Its condition contradicts one that was checked before |
| `nema_vg_generate_raster_font` | Fonts with more than 16 MB of bitmaps, and a loop for a width that is never left over |
| Paths, strokes, circles, ellipses, rounded rectangles | Ends after a list got full or an allocation failed at just this place; parts for compressed targets that are checked earlier; signs that values cannot have |
| `nema_cl_...`, `nema_rb_...` | Lists that vanish while they are in use, errors of the mutex functions, and waiting for other programs. The end of the ring within a single short entry was not tried |
| `nema_vg_draw_tsvg` and its helpers | Versions of files that are refused before |

All registers that it uses are listed in this manual: breakpoints (`0x080`, `0x08c`), debug registers (`0x2f0` to `0x2f8`), identification (`0x1ec`, `0x1f4`), initialisation (`0x0e8`, `0x0fc`). The only format that occurs nowhere else is the depth format `0x1d` (16 bits), which the two measured devices do not support. No further unknown bit was found.

---

## Appendix C. Tools
These tools were used for the measurements. **Only `nemac/` is part of this repository**, the other files are named to tell where a result comes from. The library picogfx next to this manual has a simulator of the GPU (`sim/`) and tests for both boards (`test/board/`).

The scripts expect STM32CubeIDE 1.14 in `C:/ST` and a board connected through its ST-LINK. They hold the CPU in reset and use only RAM and registers.

> Do not kill board scripts. The ST-LINK then hangs until it is reconnected.

| File | Purpose |
|---|---|
| `nemac/` | Optimising compiler, GLSL subset to C header; `python -m nemac --dis WORD` disassembles |
| `nemac/isa.py` | Bit-exact instruction model |
| `gpu.py`, `isa2.py` | Second, independent formulation of the model |
| `hw.py`, `fast.py` | Control of the GPU through ST-LINK and GDB; `BOARD=U5G9` selects the STM32U5G9J-DK2 |
| `manual_check.py` | Checks this manual: tables, word list and examples |
| `vec.py`, `vec1.py` to `vec11.py` | Vector unit of the STM32U5G9: vertices, matrix, curves, stencil, radial gradient, second clip rectangle |
| `vecdemo.py` | Picture drawn with the vector unit |
| `search1.py` to `search9.py`, `key.py`, `half.py`, `dith.py`, `tess.py` | Search for unknown features on the STM32U5G9, section 11.6; with `BOARD=H7S7` most of them also run on the STM32H7S7 |
| `dith_sw.py` | Dithering by a program |
| `regmap1.py`, `regbits.py`, `regdet.py`, `reglast.py` | All registers of the STM32U5G9: writable bits, side effects, effect of every single bit, speed |
| `emuvg.py` | Picture of `vecdemo.py` on a device without vector unit, section 11.7 |
| `demo/run.py` | Loads the demo program with self test into RAM and starts it on the board |
| `gradmat.py`, `wrapfilt.py`, `blockedge.py` | Gradient and matrix precision, wrapping and filter, block layout and edges |
| `pruefung.py`, `chipfilt.py`, `replay.py`, `drawbits.py` | Chip against model, vendor filters, recorded lists, draw command bits |
| `bench/`, `runbench.py` | Timing with a small own driver |
| `libscan/words.json` | 396 program words of the vendor library with meaning |
| `libscan/programs.json`, `libscan/registers.json` | Recorded filter programs and register writes |

---

## Appendix D. Revision history
| Revision | Date | Changes |
|---|---|---|
| 2.14 | 2 January 2027 | Defects of full and circular lists, failed allocations and clip buffers (B.2). Units of vector fonts (B.4). Code that no test reaches, with the reasons (B.5) |
| 2.13 | 1 January 2027 | Float vertices are cut off, not rounded (11.3). Nearly flat fills, dashes in gaps, fills that begin with CLOSE, conical gradients and the clip rectangle (B.2) |
| 2.12 | 1 January 2027 | Defects with unusual gradients, dashes, text and conical gradients (B.2). Share of the library that was executed corrected (B.5) |
| 2.11 | 1 January 2027 | Radial mode belongs to the texture that is read; the statement on strokes under a mask after a radial gradient was wrong and is gone (11.3, B.2). Writing A8 on the STM32H7S7 confirmed (M). Groups of counters (4.7). Defects of raster fonts, dashes and the contrast filter (B.2) |
| 2.10 | 1 January 2027 | ROP bit 26: when the library writes it, and comparison with and without it (8.2). Published together with picogfx (12.1, 12.3, appendix C) |
| 2.9 | 1 January 2027 | Found while the vendor's pictures were reproduced exactly: smooth edges depend on direction and on the shape before (7.3), origin of the gradient of lines (7.4), ROP bit 26 (8.2), A8 as target with blending (11.6), return from a list needs `0x00050000` (3.5), more defects of the image filters (B.2), search of the code that was never executed (B.5) |
| 2.8 | 31 December 2026 | Register sweep repeated on the STM32H7S7 (4.8, 11.6, 12.2). Speed of fills by pixel size and of tables (10.3) |
| 2.7 | 31 December 2026 | Every register of the STM32U5G9 swept bit by bit: matrix storage and side effects (6.4), `0x4d0`, `0x040`, `0x388`, DRAW_CMD bits 28 to 31, texture mode bit 1, edge bits, dirty region, A8 as target. Register names from headers published by Ambiq. Corrected: writing `0x11c` sets `0x1e0` as well |
| 2.6 | 31 December 2026 | Section 11.7: vector drawing without the vector unit |
| 2.5 | 31 December 2026 | Features of revision 2.4 checked on the STM32H7S7: list control and half-float coordinates work there, the others do not. Dithering by a program added |
| 2.4 | 31 December 2026 | Second search for unknown functions, on the STM32U5G9: section 11.6 (program key, 16 more formats, dithering, row offset, curve quality), section 3.5 (calls and returns in command lists), half-float coordinates. Corrected: the vertex matrix is 3 x 3 with perspective; the program memory holds 32 words there. Names from the register documentation of Ambiq added |
| 2.3 | 31 December 2026 | Vector unit measured on an STM32U5G9 (sections 11.1 to 11.3). Corrected: `0x328`/`0x32c` is the fan point, not a start point; `0x388` = 0 switches the vertex matrix on; `0x1e0` applies to all polygons; the stencil stores coverage in eighths and starts at `0x80`. New: texture mode bit 7 is the radial coordinate |
| 2.2 | 26 December 2026 | System stop caused by reads of the GFXMMU range and its prevention (section 2.2) |
| 2.1 | 26 December 2026 | Found with the self test of the demo program: gradient registers are pairs of dx and dy per channel (was: all dx, then all dy); gradient origin with clipping and step precision; texture mode bit 4 is a 4 x 4 block layout (was: Morton order); repeat and mirror need powers of two; precision of matrix and edges; throughput table |
| 2.0 | 26 December 2026 | Restructured as a reference manual. Contents of the former separate documents on opcodes, library behaviour, verification and timing merged. Register index, encoding example and tested command lists added |
| 1.1 | 26 December 2026 | DRAW_CMD bits 28 and 29 corrected; `0x388` and the edge port measured; vendor filters checked on the chip |
| 1.0 | 26 December 2026 | First complete specification |
