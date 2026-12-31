# picogfx: graphics library for the Nema pico GPU (GPU2D / NeoChrom)

A C99 library for the GPU of the STM32H7S7 and the STM32U5G9. It draws rectangles, images, text and vector graphics without a vendor library. The variant is recognised at run time; the same code works on both.

It is written from a hardware manual (`HARDWARE.md`, not part of this repository), which rests on measurements, and from the observed behaviour of the original library. It contains no code of the vendor.

## Contents
| Path | Content |
|---|---|
| `include/pgx.h` | Core: start, command lists, textures, blending, drawing, images, transitions, matrices, easing |
| `include/pgx_font.h` | Raster fonts |
| `include/pgx_vg.h` | Vector graphics, vector fonts, TSVG |
| `include/pgx_ext.h` | Functions the original interface does not have |
| `compat/` | Headers with the original file names, for existing programs |
| `src/` | The library. Compile all files |
| `port/` | Platform code for STM32 |
| `examples/hello.c` | A small complete example |
| `nemac/` | Shader compiler, see [its description](nemac/README.md) |
| `shaders/` | Sources of compiled programs used by the library |
| `sim/` | Simulator of the GPU for the PC |
| `test/` | Test pictures, comparison with the original library, test on a board |

## Use
1. Compile `src/*.c` and the platform code for your chip, see [Chips](#chips).
2. Call `pgx_init()`, and `pgx_vg_init(width, height)` for vector graphics.
3. Create a command list, bind it, draw, submit it, wait. See `examples/hello.c`.

`pgx_get_error()` and `pgx_vg_get_error()` tell what went wrong; an error is reported once.

## Chips
The drawing code is the same for all chips. What differs is the platform code: address of the registers, clock, waiting, data cache, memory. `port/pgx_port_stm32.c` provides it for STM32; its options are described at the top of the file.

| Chip | Option | State |
|---|---|---|
| STM32H7S7 | `-DPGX_PORT_STM32H7S7` (no HAL), or HAL | tested on the STM32H7S78-DK |
| STM32U5G9 | `-DPGX_PORT_STM32U5G9` (no HAL), or HAL | tested on the STM32U5G9J-DK2 |
| STM32U599, U5A9, U5F9, H7R7 | `-DPGX_PORT_STM32_HAL='"stm32u5xx_hal.h"'` or `'"stm32h7rsxx_hal.h"'` | compiles, not tested on a chip |
| Other STM32 with a GPU2D driver in ST's HAL, for example the STM32N6 | the same with the header of the family | not compiled, not tested |
| Ambiq Apollo4, Apollo5 | own platform code | not tested |

With the HAL, STM32CubeMX generates `HAL_GPU2D_Init()` and the handle `hgpu2d`; both have to exist before `pgx_init()`.

For any other chip write the functions of the section "platform" in `pgx.h`, with the STM32 file as a template. `pgx_buffer_flush()` must not return before all writes to memory are complete (on Arm: end with `DSB`), as the GPU is started right after it.

## Existing programs
Programs written for the original interface need no changes to their source:

- add `compat/` to the include path; its headers define the original names as macros, or
- define `PGX_NEMA_NAMES` and include `pgx.h`, `pgx_vg.h` and so on.

All 311 functions, 308 constants and all structures of version 1.4.17 (vector graphics 1.1.14) exist with the same layout. Without `PGX_NEMA_NAMES` only names with `pgx_` and `PGX_` are defined, so both libraries can be linked into one program. Object files compiled against the original headers cannot be linked with this library, since the names are macros.

Platform code (`nema_hal`) can stay as it is if it is compiled with the compat headers.

## Functions beyond the original
| Function | Purpose |
|---|---|
| `pgx_get_capabilities`, `pgx_format_supported` | What this GPU can do |
| `pgx_cl_done`, `pgx_wait_idle` | Ask or wait for jobs |
| `pgx_image_copy`, `pgx_image_scale`, `pgx_image_blur` | Images in memory, with format conversion |
| `pgx_shadow_create`, `pgx_shadow_draw` | Soft shadows and glow |
| `pgx_blit_nine_patch`, `pgx_blit_mesh` | Stretchable frames, textured triangles with perspective |
| `pgx_fill_rect_hgradient`, `pgx_fill_rect_vgradient` | Gradients |
| `pgx_clip_push`, `pgx_clip_pop` | Nested clip rectangles |
| `pgx_palette_swizzle` | Order of palettes for `PGX_BLOP_LUT` |
| `pgx_set_shader` | Programs of the compiler [nemac](nemac/README.md) |
| `pgx_cl_check` | Finds contents of a list that would hang the GPU, and counts what is in it |

## Differences from the original
The pictures differ on purpose where the original draws something wrong or coarse:

- Paths with a matrix with perspective are drawn with perspective; the original ignores the last row.
- Arcs may pass 0 degrees. A gradient keeps its position when a clip rectangle cuts it.
- Dashes end smoothly and stay at the positions the pattern gives, also around corners.
- Ellipses and rounded rectangles with different radii have no holes on the STM32H7S7.
- Radial gradients work on the STM32H7S7 too, where the hardware has no unit for them.
- Wrapped lines of text do not count the blank at their end when they are aligned.
- `PGX_BLOP_SRC_PREMULT` together with `PGX_BLOP_MODULATE_A` multiplies with the final alpha.
- Smoothed edges differ by a few levels, since curves are divided differently.

## Limits
- No depth buffer: neither variant has one. The functions exist and do nothing.
- State is global. `PGX_THREAD_LOCAL` makes the drawing state one per thread; submitting is protected by the mutex functions of the platform.
- Lists must not be submitted from an interrupt while another one is being built.
- Coordinates: fixed point 16.16 in the GPU, so +-32767. Vector graphics clips larger coordinates itself; the raster functions limit them.

## Tests
```
export ARM_GCC=... HOST_GCC=... VENDOR=...        # directories, see test/build.sh
sh test/build.sh
python test/compare.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7 sheet.png
python test/board/board.py u5g9 sheet.png         # on an STM32U5G9J-DK2
```
There are 144 test pictures. Those that also exist in the original are compared with it, except where the difference is intended.

## Legal
The functions, names and structures of the original interface are reproduced for compatibility. NemaGFX and NemaVG are products of Think Silicon; this library is not connected with them or with STMicroelectronics. The original library is needed for the comparison tests only and is not included. Have the legal situation checked before publishing or selling products based on this library.

## Licence
MIT, see [LICENSE](LICENSE). Every source file carries the identifier `SPDX-License-Identifier: MIT`.
