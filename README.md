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

### Smaller for one GPU
By default `pgx_init()` reads the features of the GPU and the library contains the code for all of them. If the GPU is known, set `PGX_GPU` for all files of the library and the other code is left out:

| Option | For |
|---|---|
| `-DPGX_GPU=PGX_GPU_AUTO` | every GPU, decided at run time; the default |
| `-DPGX_GPU=PGX_GPU_H7RS` | STM32H7R7, H7S7: no vector unit, no radial gradients, programs of 16 words |
| `-DPGX_GPU=PGX_GPU_U5G` | STM32U5F9, U5G9: vector unit, radial gradients, programs of 32 words |
| `-DPGX_GPU="(PGX_GPU_KNOWN\|PGX_GPU_RADIAL)"` and so on | any other mix of `PGX_GPU_VG`, `PGX_GPU_RADIAL` and `PGX_GPU_32_WORDS` |

`pgx_gpu_option()` returns the option that fits the GPU it runs on, as text; `pgx_detect_gpu()` the same as a number. Both read the feature register and work with every setting. The length of the programs is in no register, it is concluded from the vector unit. The library gets about 3 % smaller for the STM32H7RS and 5 % for the STM32U5G, see [Speed](#speed). If a feature that was set is missing on the chip, `pgx_init()` fails with `PGX_ERR_OTHER_GPU`. The other mixes ran only in the simulator, as no such chip was available.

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
| default | `pgx_vg_handle_large_coords(1, 1)` | shapes with large coordinates are cut; otherwise paths and lines are refused. An original function; with 0 as the second argument it needs the buffer of `pgx_vg_bind_clip_coords_buffer()`, like the original |
| default | `pgx_vg_set_exact_paths(1)` | elliptical arcs are right if the matrix turns or mirrors, and closed parts have a corner at their start if another part follows |
| default | `pgx_vg_set_exact_thin_lines(1)` | translucent lines thinner than a pixel are not mixed twice where they cross, at about ten times the cost |

## Differences from the original
The functions of the original interface give the same pictures, results and error codes as the original, also where it is peculiar. They differ only where the original has a real mistake: it crashes, never returns, writes or reads memory that is not its own, runs a program that it has never loaded, or draws with what an earlier drawing happened to leave behind. All others are mistakes of this library.

The original does not return, or crashes:

- `pgx_draw_rounded_rect()` with sizes around 10^9, some dashed strokes, `pgx_vg_generate_raster_font()` if all glyphs together have less than 8192 bytes or with a strongly negative size, and on the STM32H7S7 circles, ellipses and rounded rectangles with a matrix of zeros.
- Null pointers: of 1716 calls, one for every pointer argument of every function, the original crashes in 33. This library does so only in `pgx_vg_get_coord_limits()`.
- When memory runs out: `pgx_vg_path_create()` and `pgx_vg_grad_create()` crash, `pgx_vg_generate_raster_font()` does not return, and a list that got no memory is written to address 0. Here the functions return 0, and the list reports errors.
- A list that branches or jumps to itself, TSVG files with a gradient without stops, and paints of a gradient type that never got a gradient.

It uses memory that is not its own:

- `pgx_blit_median()`, `pgx_blit_sharpen_laplace()` and `pgx_blit_debayer()` write to rows above the target.
- `pgx_blit_contrast_linear()` with a very small range overwrites the programs of the GPU or memory beyond an array. On the STM32H7S7 nothing is drawn any more afterwards.
- `pgx_blit_hist_equalization()` writes beyond its buffer.
- A gradient that was created at a low quality and is set again at a higher one is written beyond its table.
- Accurate gradients read beyond the array of stops, if the first stop is not 0 or the last one not 1, and leave entries as they were in memory. These entries are transparent black here.
- A block of commands that is larger than a sector of a circular list is written over the next sectors and beyond the end of the list. Here it is refused with `PGX_ERR_NON_EXPANDABLE_CL_FULL`.
- Broken UTF-8 is read beyond the end of the text, and a path whose segments need more numbers than it has beyond the end of its data. Here this is the error `PGX_VG_ERR_INVALID_VERTEX_DATA`.
- `pgx_vg_init()` and `pgx_vg_deinit()` lose memory each time.
- `pgx_set_matrix()` with (0, 0, w) as the last row divides the matrix of the caller itself by w, so the second call with the same matrix gives something else. So do the matrices of paints.

It uses what is left from earlier drawings:

- Outlines of which no line is left after cutting, and points and gaps at the start of dashed paths: the original draws the caps or corners of an earlier shape in their place, here nothing is drawn. Within one path, parts without a line do get the caps of the part before, as in the original.
- A ring uses the matrix of the shape before it to decide whether it has to be cut at the range of the coordinates, and for a locked paint. This is the same here, except after letters: in the original a blank one leaves no matrix, and on the STM32H7S7 one with a wide outline leaves another decision than other shapes.
- STM32U5G9: after a path or text was refused because of an invalid fill rule, its matrix stays in the GPU, and the next shape is displaced by it.
- STM32H7S7: ellipses, circles and rounded rectangles that are filled with the non-zero rule, also in TSVG files and with `pgx_vg_masking()`, run a program that was never loaded.
- STM32H7S7: with a conical gradient, a clip rectangle and the non-zero rule, paths and text tint the box around them outside the clip rectangle with the contents of the stencil.
- STM32H7S7: an even-odd fill that begins with a CLOSE draws a triangle to a corner of the drawing before.
- Drawing functions that follow refused shapes, strokes or `pgx_vg_grad_set()` without a new blend mode use a program for the stencil, or draw into the table of the gradient.
- A conical paint that was never given a gradient, and a rectangle with a texture before any matrix was set, use matrices that were never set.
- Operations with the stencils (`PGX_BLOP_STENCIL_...`) in vector graphics use coordinates of an earlier drawing. They do so here as well, but these are not always the same.

It loses its state, or calculates with numbers that do not fit:

- After one shape for which the buffer of `pgx_vg_handle_large_coords()` was too small, the original refuses all later ones until `pgx_vg_init()`. Here they are drawn again.
- After a line with a matrix of zeros was refused, the fill rule stays that of strokes, and the paint locked.
- A matrix of zeros leads to 0 / 0 and misses the error `PGX_VG_ERR_NON_INVERTIBLE_MATRIX`.
- Integer coordinates beyond 16 bits wrap around in the raster functions. They are limited here.
- Floating point coordinates from about 10^19 on overflow.
- When a list that cannot grow is full, the error of ellipses and circles gets lost, and a line that was refused is drawn together with the next line or shape. The last command that fits exactly is refused.
- A circular list that is bound a second time loses the commands that follow.
- Circles with a negative radius are diamonds.
- Dash patterns with a gap of 0 can fill the list or never end, and so can strokes of TSVG files that have a gradient only.
- STM32U5G9: as long as there is a dash pattern, arcs in filled paths have the gaps of the dashes.
- STM32H7S7: with flags of `pgx_enable_aa()` or `pgx_enable_depth()` left on, fills with the non-zero rule show a faint frame.
- Curves that need more than ten halvings end too early.

Where it cannot be the same, or is not worth it:

- `pgx_debug_overdraws()` shows the steps in which each library draws, and they are not the same steps.
- `pgx_cl_get_bound()` of a list that has grown gives the list itself; the original gives the piece of it that is being filled. `pgx_cl_almost_full()` of such lists and of circular ones depends on how large the pieces are.
- Drawing a picture from the target into itself: where both overlap, the result depends on the order of the commands.
- Raster fonts that are generated with a negative size of -7 or less are refused; those of the original have bitmaps before the start of their memory.
- Raw commands that change a single element of the matrix need a matrix set by the program before: what the drawing functions leave there is not the same.
- `pgx_vg_set_blend()` with factors or flags that do not exist, for instance -1.
- Segment codes 129, 139, 145 and 154: the original marks lines along the border of the picture with bit 7, and a few pixels differ if a program sets it.
- Rings of one pixel width: a pixel at an end can be a little lighter. This was seen in one of 1500 random sequences, and in none of 3000 random rings.
- Dashes that are only some 0.00001 pixels long, where a pattern happens to end at a corner: the cap can be missing or added, as the last bit of the calculation decides.
- Dashed paths that are closed several times in a row and reach far out of the picture, or have segment codes that do not exist: about three in 150,000 random ones differ, by 2 to 128 pixels. The original goes on from a point there that could not be derived from the path.

The list comes from tests, which run 95.1 % of the instructions of the original on the STM32H7S7 and 94.4 % on the STM32U5G9. What they do not reach is listed in [HARDWARE.md](HARDWARE.md): mostly variants for other GPUs, failed allocations and code that nothing calls.

Peculiar, but the same as in the original, so that programs look the same with both:

- Text from outlines: each pair of letters with kerning is half a pixel closer than the font says, and a space always has the default width of the font.
- Gradients: with a stop that is smaller than the one before it, or without any stop in 0..1, `pgx_vg_grad_set()` makes a grey ramp from black to white. A single stop at 0 sets only the two ends of the table.
- Conical gradients: the quadrants meet at whole pixels, so a centre between two pixels shows seams. On the STM32H7S7 rectangles, circles, ellipses, rounded rectangles and lines without caps ignore the clip rectangle with such a gradient. `pgx_vg_paint_set_grad_conical_exact()` has neither.
- Strokes: whether a line is visible is decided with a margin of three pixels around it, so long miters can be missing at the border.

## Speed
CPU and GPU time of the 185 comparable test pictures, sums in cycles. The library is measured against the original with the same test program, on the STM32U5G9J-DK2 and the STM32H7S78-DK:

| | CPU | GPU |
|---|---|---|
| STM32U5G9 | 83 % of the original | 93 % |
| STM32H7S7 | 51 % | 83 % |

On the STM32H7S7 no picture takes the CPU longer, and none the GPU more than 0.8 %. On the STM32U5G9 the CPU time of a short function depends on where the linker puts things, in both libraries: for a stroke of three lines between 5900 and 6400 cycles with the original. So each library was linked in eight different orders there. In the mean six pictures, all with a single small path, take the CPU about 2 to 6 % longer, although fewer instructions are executed. The GPU takes at most 0.6 % longer.

Of 302 calls of single functions these are slower than in the original:

| Function | STM32U5G9, cycles | STM32H7S7, cycles | Why |
|---|---|---|---|
| `pgx_cl_rewind` of a used list | 108 instead of 35 | 171 instead of 107 | forgets what the registers hold; this saves commands later |
| `pgx_cl_rewind` of an empty list | 73 instead of 35 | 122 instead of 58 | the same |
| `pgx_cl_get_space` | 103 instead of 59 | 147 instead of 108 | the same |
| `pgx_cl_bind` | faster | 115 instead of 93 | the same |
| `pgx_load_frag_shader_ptr` | 289 instead of 208 | faster | keeps a copy, so that programs of the user survive the drawing functions |
| text or a path that lies outside the target | up to 2.5 % | faster | |
| `pgx_cl_add_multiple_cmds` with 4 commands, `pgx_set_gradient_fx`, `pgx_vg_draw_ellipse` | 7, 4 and 3 cycles | faster | |
| `pgx_mat4x4_load_identity`, some `pgx_ez_` functions | faster | 1 to 6 cycles | the place in the memory |

The start of a picture as a whole, with list, target and clip rectangle, is faster: 435 instead of 497 cycles on the STM32U5G9, 618 instead of 1008 on the STM32H7S7.

Every source file asks GCC for `-O3` by pragma, so the optimisation level of the project does not matter. To save flash, change or remove the pragma. Size of the whole library in units of 1000 bytes, for every GPU and with `PGX_GPU` set to the one of the chip, CPU time in percent of the original, and how many of the 185 pictures take the CPU longer than the original by more than 0.5 %:

| | STM32H7S7 (Cortex-M7) | STM32U5G9 (Cortex-M33) |
|---|---|---|
| `-O3` | 271 KB, fixed 263 KB; 51 %, none | 275 KB, fixed 260 KB; 83 %, 6 |
| `-O2` | 202 KB, fixed 197 KB; 54 %, 1 | 203 KB, fixed 192 KB; 87 %, 15 |
| `-Os` | 164 KB, fixed 159 KB; 60 %, 1 | 164 KB, fixed 155 KB; 93 %, 29 |
| Original | 156 KB | 146 KB |

The functions beyond the original take 18 KB of that with `-O3` and 13 KB with `-O2`. The rest of the difference comes from shorter ways for common cases and from `-O3`.

Compile with `-ffunction-sections -fdata-sections` and link with `-Wl,--gc-sections`, then only what is used counts: 21 KB for a single rectangle, 177 KB for `examples/hello.c` with its vector graphics and text.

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
python test/api.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7                       # every function, good and bad arguments
python test/calls.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7 100                 # functions that return structures or addresses
python test/rare.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7                      # files, buffers and shapes of unusual sizes and formats
python test/odd.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7                       # unusual orders of calls, and what earlier drawings leave
python test/edges.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7                     # input at the edge of what makes sense
python test/command_lists.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7             # growing, fixed and circular lists, filled at random
python test/jumps.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7                     # branches and jumps between lists, many commands at once
python test/full.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7                      # lists that are too small
python test/no_memory.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7                 # every allocation fails once
python test/file_fields.py build/own_h7s7.elf build/vendor_h7s7.elf h7s7               # TSVG files in which fields are missing
python test/search.py compare build/own_h7s7.elf build/vendor_h7s7.elf h7s7 test/found.jsonl    # calls that reach rare code; also finds new ones
python test/mixed.py build/own_h7s7.elf h7s7 100                                       # several command lists in turns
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
`rare.py` and `edges.py` count trials separately in which the original draws something left from an earlier shape (see [Differences](#differences-from-the-original)): each shape of them alone is the same. `api.py`, `search.py`, `full.py`, `jumps.py` and `no_memory.py` also report the other differences listed there.

There are 211 test pictures. Those that exist in the original have to be the same in every pixel, including alpha, and leave the same error codes. The others, and those that differ on purpose, are compared with the checksums in `test/reference/`. Without `VENDOR`, use `-` in place of the vendor's program of `compare.py`; then all pictures are compared with the checksums. `lists.py`, `mixed.py`, `units.py` and the compiler's test do not need it, the others do. `UPDATE=1` writes new ones: look at the pictures before committing them.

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
