# picogfx: graphics library for the Nema pico GPU (GPU2D / NeoChrom)

A C99 library for the GPU of the STM32H7S7 and the STM32U5G9. It draws rectangles, images, text and vector graphics without a vendor library. The variant is recognised at run time; the same code works on both.

It is written from a [hardware manual](HARDWARE.md), which rests mainly on measurements, and from the observed behaviour of the original library. It contains no code of the vendor.

## Contents
| Path | Content |
|---|---|
| `HARDWARE.md` | Reference manual of the GPU: registers, instruction set, formats, drawing rules, differences of the variants |
| `include/pgx.h` | Core: start, command lists, textures, blending, drawing, images, transitions, matrices, easing |
| `include/pgx_font.h` | Raster fonts |
| `include/pgx_vg.h` | Vector graphics, vector fonts, TSVG |
| `include/pgx_ext.h` | Functions the original interface does not have |
| `include/pgx_filter.h` | Image filters and colour conversions of the original library |
| `include/pgx_regs.h` | Names of the registers |
| `include/pgx_nema_names.h` | The original names as macros, generated |
| `include/pgx_raw.h` | Registers, program memory and job ring, for programs below the usual interface |
| `compat/` | Headers with the original file names, for existing programs |
| `src/` | The library. Compile all files |
| `port/` | Platform code for STM32 |
| `examples/hello.c` | A small complete example |
| `nemac/` | Shader compiler, see [its description](nemac/README.md) |
| `shaders/` | Sources of compiled programs used by the library |
| `tools/` | Scripts that write the generated files |
| `sim/` | Simulator of the GPU for the PC |
| `test/` | Test pictures, comparison with the original library, test on a board |

## Use
1. Compile `src/*.c` and the platform code for your chip, see [Chips](#chips), with the include paths `include/` and `port/`.
2. Call `pgx_init()`, and `pgx_vg_init(width, height)` for vector graphics.
3. Create a command list, bind it, draw, submit it, wait. See `examples/hello.c`.

The platform code has a heap of 256 KB. Vector graphics needs one byte per pixel of it for the stencil, so for 800x480 pixels set `-DPGX_HEAP_SIZE=...` to 384000 more than the command lists and the 1 KB ring need, or hand over memory of your own with `pgx_vg_init_stencil_prealloc()`.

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

The interface is that of version 1.4.17 (vector graphics 1.1.14): all functions, constants and structures with the same layout. The 81 `nema_` functions that the original library exports without declaring them in a header are in `pgx_raw.h`, `pgx_filter.h` and `pgx_vg.h`.

**The pictures are the same.** With the original names and with the `pgx_` names every function draws the same pixels as the original, also where the original does something odd. Where that looked like a mistake, a second function with a name of its own does it properly, see below. What still differs is listed under [Differences](#differences-from-the-original).

Without `PGX_NEMA_NAMES` only names with `pgx_` and `PGX_` are defined, so both libraries can be linked into one program. Only one of them may drive the GPU, as each keeps its own ring of jobs and its own idea of the state of the registers. Object files compiled against the original headers cannot be linked with this library, since the names are macros; `compat/nema_symbols.txt` has the list for `objcopy --redefine-syms`.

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

### Second functions
Each of them does what the function of the original interface was probably meant to do. They have no `nema_` names.

| Instead of | Use | What is different |
|---|---|---|
| `pgx_tri_cull` | `pgx_hide_triangles` | leaves out the triangles and quads of one direction; the original hides whole kinds of shapes |
| `pgx_enable_gradient` | `pgx_enable_anchored_gradient` | the gradient keeps its place when a clip rectangle cuts the shape |
| `pgx_interpolate_tx_ty` | `pgx_interpolate_texture` | 0 to 1 is the whole texture, not one texel |
| `pgx_set_blend` | `pgx_set_blend_complete` | applies every operation of the mode; the original leaves some out of some combinations |
| `pgx_mat4x4_load_perspective_rh` | `pgx_mat4x4_perspective_rh` | last element 0 |
| `pgx_draw_rounded_rect_aa` | `pgx_stroke_rounded_rect_aa` | leaves the flags of `pgx_enable_aa()` as they were |
| `pgx_string_indexed_get_bbox` | `pgx_string_indexed_size` | the width as it is printed; the original adds the offsets of all glyphs |
| `pgx_vg_generate_raster_font` | `pgx_vg_generate_raster_font_exact` | smooth edges on the STM32H7S7 as well, whose GPU cannot write the format that the original uses |
| `pgx_blit_sharpen_...`, `pgx_blit_debayer`, `pgx_blit_warp` and others | `pgx_image_...`, `pgx_table_...` | filters that do what their names say |
| `pgx_vg_draw_path` | `pgx_vg_draw_path_perspective` | uses the last row of the matrix |
| `pgx_vg_draw_ring` | `pgx_vg_draw_ring_transformed` | follows the global matrix and one of its own; takes any angle |
| `pgx_vg_draw_tsvg` | `pgx_vg_draw_tsvg_isolated` | the style of one shape does not go on into the next |
| `pgx_vg_grad_set_accurate` | `pgx_vg_grad_set_exact` | no holes at the stops |
| `pgx_vg_paint_set_grad_conical` | `pgx_vg_paint_set_grad_conical_exact` | the true angle instead of an approximation, and follows the matrices |
| `pgx_vg_set_mask` | `pgx_vg_set_mask_any_order` | takes the formats with the other bit order (`PGX_A1LE` and so on) as well |
| `pgx_texture_size` | `pgx_texture_bytes` | rounds the height up as well for formats in Morton order |
| `pgx_vg_masking` | `pgx_vg_masking_all` | the mask acts on rectangles, circles and lines too |
| default | `pgx_keep_state(1)` | after vector graphics, filters and `pgx_clear()` everything that the program has set is valid again |
| default | `pgx_vg_enable_radial_gradients(1)` | radial gradients on the STM32H7S7 as well, with a table of 16 KB; the original draws one colour and reports an error |
| default | `pgx_vg_handle_large_coords(1, 1)` | shapes with large coordinates are cut; otherwise paths and lines are refused. An original function, its buffer is not needed here |
| default | `pgx_vg_set_exact_paths(1)` | elliptical arcs are right if the matrix turns or mirrors, and closed parts have a corner at their start if another part follows |
| default | `pgx_vg_set_exact_thin_lines(1)` | translucent lines thinner than a pixel are not mixed twice where they cross, at about ten times the cost |

## Differences from the original
Known differences in the pictures, all others are mistakes of this library:

- STM32H7S7: filled ellipses, circles and rounded rectangles are complete with the non-zero fill rule, also in TSVG files. The original uses a program there that it has never loaded, so the result depends on what was drawn before.
- STM32H7S7: after `pgx_blit_contrast_linear()` with a very small range everything else is still drawn. The original overwrites its own programs then, or memory beyond an array.
- A path that reaches out of the box given with `pgx_vg_path_set_shape_and_bbox()` is cut about one pixel earlier. Paths inside their box are the same.
- Accurate gradients: where the original reads beyond the end of the array of stops, which it does if the first stop is not 0 or the last one not 1, or leaves entries of the table as they were in memory, the entries are transparent black.
- Nothing is written outside the target. `pgx_blit_median()`, `pgx_blit_sharpen_laplace()` and `pgx_blit_debayer()` of the original write to rows above it. On the STM32U5G9 the original's `debayer` leaves most pixels untouched, and here it does too, with other pixels in a few places.
- Single pixels at the edges of shapes, in about one of 200 random drawings, because a corner differs by 1/65536 of a pixel. In some letters of the STM32U5G9 it is up to about 10 pixels.
- Shapes many times larger than the target, or with lines that wide: in about one of 2000 random drawings more than a few pixels differ.
- Large coordinates, if `pgx_vg_handle_large_coords()` is on: in about one of 100 random paths a few pixels differ where the path is cut.
- Conical gradients on the STM32H7S7, with a clip rectangle and the non-zero fill rule, for paths and text: the original tints the box around the path outside the clip rectangle with what an earlier drawing has left in the stencil. Nothing is drawn there here.
- Large coordinates: with a clip buffer that is too small for a shape it is drawn; the original draws nothing. The outline of a rectangle that reaches beyond 1536 is drawn as an outline; the original fills it. Circles and rounded rectangles that reach far outside differ along their edge, and beyond +-32767 altogether.
- Even-odd fills whose path begins with a CLOSE, on the STM32H7S7: the original draws a triangle to a corner that the drawing before has left in the GPU. Nothing is drawn here.
- Broken UTF-8 is read like in the original, but never beyond the end of the text.
- Drawing functions that follow vector graphics without setting the blend mode, colour and texture anew find the same state as with the original in most cases, but not after thin lines and opaque strokes of paths, and not after `pgx_blit_sharpen_gauss()` and the conversions from and to YCbCr and from Bayer patterns.
- A colour key of the source (`PGX_BLOP_SRC_CKEY`) in vector graphics, with translucent colours or thin lines: smooth edges differ, mostly by 1 or 2 of 255 levels, for thin translucent lines by up to 58. The original headers do not allow this key there. 31 of 54,000 pictures of `test/vg_blend.py`, all with this key.
- Operations with the stencils (`PGX_BLOP_STENCIL_...`) in vector graphics use coordinates that an earlier drawing has left; single pixels can differ.
- `pgx_load_shader_codeptr()` and the like: a program in the last word of the program memory is overwritten by the next drawing function.

Other differences:

- STM32U5G9: a second clip rectangle (`pgx_set_clip2()`) stays. The original uses it itself and switches it off after some rectangles and lines of the vector graphics.
- A raw command that changes a single element of the matrix needs a matrix set by the program before it; what the drawing functions leave there is not the same.
- Every function returns. The original does not in these cases: `pgx_draw_rounded_rect()` with sizes around 10^9, some dashed strokes (1 to 7 % of random TSVG files), and `pgx_vg_generate_raster_font()` if all glyphs together have less than 8192 bytes.

The list comes from tests, and about 12 % of the original's code never ran in them: mostly error paths, memory functions, the cutting of large coordinates and variants for other cores. Further special cases are possible.

Peculiar, but the same as in the original, so that programs look the same with both:

- Text from outlines: each pair of letters with kerning is half a pixel closer than the font says, and a space always has the default width of the font.
- Gradients: with a stop that is smaller than the one before it, or without any stop in 0..1, `pgx_vg_grad_set()` makes a grey ramp from black to white. A single stop at 0 sets only the two ends of the table.
- Conical gradients: the quadrants meet at whole pixels, so a centre between two pixels shows seams. On the STM32H7S7 rectangles, circles, ellipses, rounded rectangles and lines without caps ignore the clip rectangle with such a gradient. `pgx_vg_paint_set_grad_conical_exact()` has neither.
- Strokes: whether a line is visible is decided with a margin of three pixels around it, so long miters can be missing at the border.

## Speed
CPU and GPU time of the 185 comparable test pictures, sums in cycles. The library is measured against the original with the same test program, on the STM32U5G9J-DK2 and the STM32H7S78-DK:

| | CPU | GPU |
|---|---|---|
| STM32U5G9 | 80 % of the original | 92 % |
| STM32H7S7 | 40 % | 68 % |

No single picture takes longer, up to 1 % that depends on where the linker puts things. On the STM32U5G9 this place in the flash can change the CPU time of a short function by about 10 %: one picture with a textured triangle needed between 2065 and 2325 cycles in different builds, the original 2091. The exception is the clip-buffer case above, in which the original draws nothing.

Every source file asks GCC for `-O3` by pragma, so the optimisation level of the project does not matter. To save flash, change or remove the pragma. Size of the whole library, CPU time in percent of the original, and how many of the 185 pictures take the CPU longer than the original by more than 0.5 %:

| | Cortex-M7 (STM32H7S7) | Cortex-M33 (STM32U5G9) |
|---|---|---|
| `-O3` | 220 KB, 40 %, none | 222 KB, 80 %, 1 |
| `-O2` | 163 KB, 41 %, none | 164 KB, 84 %, 11 |
| `-Os` | 130 KB, 45 %, none | 130 KB, 90 %, 30 |
| Original | 155 KB | 145 KB |

Compile with `-ffunction-sections -fdata-sections` and link with `-Wl,--gc-sections`, then only what is used counts: 13 KB for a single rectangle, about 120 KB for `examples/hello.c` with its vector graphics and text.

## Limits
- No depth buffer: neither variant has one. The functions exist and do nothing.
- State is global. `PGX_THREAD_LOCAL` makes the drawing state one per thread; submitting is protected by the mutex functions of the platform. The error word is shared by all threads.
- Lists must not be submitted from an interrupt while another one is being built.
- Coordinates: fixed point 16.16 in the GPU, so +-32767. Vector graphics cuts larger coordinates itself; the raster functions limit them.
- Filled paths count up to 7 windings at one place on the STM32H7S7 with the non-zero rule.
- Without `PGX_TIMEOUT` the platform code waits for the GPU for ever.

## Tests
They need `arm-none-eabi-gcc`, a GCC for the PC and Python 3 with `unicorn` and `pyelftools`. The programs run on an emulated CPU and a simulated GPU (`sim/`).
```
export ARM_GCC=... HOST_GCC=... VENDOR=...                                             # directories, see test/build.sh
sh test/build.sh
python test/compare.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7 sheet.png         # the test pictures
python test/lists.py build/own_h7s7.elf h7s7                                           # the same with growing and circular lists
python test/units.py build/own_h7s7.elf h7s7                                           # single functions, and that all exist
python test/maths.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7 200                 # mathematical functions
python test/fuzz.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7 100                  # random arguments
python test/fuzz_vg.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7 100               # random vector graphics
python test/sequences.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7 500            # random sequences of state changes
python test/vg_blend.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7                  # the same for vector graphics
python test/direct.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7 0 100              # functions the pictures do not reach
python test/special.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7 0 100             # input that programs should not pass
python test/fuzz_tsvg.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7 0 200           # random TSVG files
python test/vg_masks.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7 200              # masks after other drawings
python test/blend.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7 blit 2              # combinations of blend operations; also fill, compose, ...
python -m nemac.test gcc                                                               # the shader compiler
python test/board/board.py u5g9 --show sheet.png                                       # on a board; --show: on its display as well
```
There are 211 test pictures. Those that exist in the original have to be the same in every pixel, including alpha, and leave the same error codes. The others, and those that differ on purpose, are compared with the checksums in `test/reference/`. Without `VENDOR`, use `-` in place of the vendor's program of `compare.py`; then all pictures are compared with the checksums. `lists.py`, `units.py` and the compiler's test do not need it, the others do. `UPDATE=1` writes new ones: look at the pictures before committing them.

The simulator rounds the smoothed edges of triangles in its own way. So its pictures are not those of a chip, but the comparison of both libraries is valid, and has been repeated on both boards.

## Generated files
| File | Command |
|---|---|
| `include/pgx_nema_names.h`, `compat/` | `python tools/make_names.py` |
| `test/tsvg_data.h` | `python test/make_tsvg.py` |
| filter programs | `python tools/make_filters.py` |
| `src/pgx_shader_blur.h` | `python -m nemac shaders/blur3d.frag -o src/pgx_shader_blur.h`, then put the two licence lines on top again |

## Legal
The functions, names and structures of the original interface are reproduced for compatibility. NemaGFX and NemaVG are products of Think Silicon; this library is not connected with them or with STMicroelectronics. The original library is needed for the comparison tests only and is not included. Have the legal situation checked before publishing or selling products based on this library.

## Licence
MIT, see [LICENSE](LICENSE). Every source file carries the identifier `SPDX-License-Identifier: MIT`.
