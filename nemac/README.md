# nemac: optimising shader compiler for the Nema pico / GPU2D

Compiles a small subset of GLSL ES 1.00 into fragment programs for the GPU of the STM32H7S7 and the STM32U5G9 and writes a C header. Pure Python 3, no dependencies, no vendor library. The instruction set comes from the same measurements as the library.

## Use
```
python -m nemac nemac/examples/text.frag nemac/examples/blend_over.frag -o shaders.h      # C header
python -m nemac nemac/examples/text.frag             # listing
python -m nemac --chip u5g9 nemac/examples/stencil_add.frag -o s.h                        # up to 32 words, v_coverage
python -m nemac --dis 800b0286_004e0002              # disassemble words
python -m nemac.test gcc                             # self test; gcc: compiler for this computer, runs the C functions
python -m nemac.fuzz 1 40                            # random shaders: seed, seconds
```
Run these in the directory above `nemac/`.

## Example
```glsl
precision lowp float;
varying vec2 v_uv;            // coordinate from the matrix registers
varying vec2 v_pos;           // pixel position
uniform sampler2D src;        // texture 1
uniform sampler2D dst;        // texture 0, the destination
void main() {
  vec4 s = texture2D(src, v_uv);
  vec4 d = texture2D(dst, v_pos);
  gl_FragColor = vec4(s.rgb + d.rgb * (1.0 - s.a), 1.0);
}
```

## Chips
| `--chip` | Program words | Result runs on |
|---|---|---|
| `h7s7` (default) | 16 | every known variant |
| `u5g9` | 32 | variants with vector unit only, if it is longer than 16 words or uses `v_coverage` |

With `--chip u5g9` a shader may read `varying float v_coverage;`, the part of the pixel that is covered. It is 0 to 8 of 255, not 0 to 1: 8/255 is a whole pixel, and shapes without smooth edges have it everywhere. It is meant for adding up in a stencil, as in `stencil_add.frag`. Define `NEMAC_CHIP_WORDS` as 16 or 32 in your project, and headers made for the other chip stop the build with an error. The listing says on which chips a program runs. The instruction set is the same on both.

## Language
- Types `float`, `vec2..vec4`, functions, `for` loops with constant bounds (unrolled), swizzles.
- Uniforms can be `float`, `vec3`, `vec4` and `sampler2D`, one name per declaration. They become C0..C3. Expressions of uniforms are computed once by the generated `<name>_constants()` function on the CPU.
- `mix`, `min`, `max`, `clamp`, `dot`, `texture2D`, `discard`.
- Extensions: `texture2D(s, v_uv + pixels(x, y))` for neighbours, `textureRaw(s, vec4)` for a coordinate held in a texel, `yuv2rgb(vec4)`.
- `#pragma nema`:
  - `sampler NAME UNIT`: texture unit 0 to 3. Without it `dst`, `src`, `mask` and `lut` get 0, 1, 2 and 3, others the first free one.
  - `blend VALUE`: writes `#define <NAME>_ROP VALUE` into the header, the blend mode to use with the shader.
  - `opaque`: the alpha of the result does not matter.
  - `linear`: neighbours are always read at the exact distance. Needed if the image is scaled or read with a bilinear filter.
- `#ifdef`, `#ifndef`, `#else` and `#endif`; only `GL_ES` is defined. No `#define`.
- No arrays, no `out` and `inout` parameters. Coordinates (`v_uv`, `v_pos`) can only be used to read textures, not in calculations.
- `int` only for numbers that are known at compile time.
- `stencil_add.frag` and `blur4x4_masked.frag` need `--chip u5g9`.
- No branches other than `discard`: the hardware has none.

## How it optimises
1. The front end turns the shader into expressions, folds constants, removes common subexpressions and flattens sums and products.
2. A search runs forward over the contents of the four registers. Each step is one whole instruction word: colour operation, alpha operation, texture read and compare together, in both instruction formats.
3. The first program found at the smallest word count wins. The listing says whether the search was exhaustive ("nothing shorter found") or cut ("maybe not the shortest").
4. Every result is executed on the bit-exact hardware model with random pixels and compared with exact arithmetic. If the error is above `--max-error` (default 6 of 255) the compiler refuses it.

## Results
| Shader | Words |
|---|---|
| text, swap_rb | 1 |
| blend_over, masked_image, contrast, palette | 2 |
| grey, image_recolor | 3 |
| blur3 | 4 |
| box3x3 | 10 |

## Limits
- 16 words (32 with `--chip u5g9`), four constants, values 0..1 with 8 bits. Intermediate results are clamped to 0..1.
- **A refusal is not a proof.** Some nested expressions have a program that the search does not find. In random tests this affected a few percent of the shaders. Rewriting the expression or storing a value in a variable often helps.
- Errors of 1 to 3 of 255 are normal, in long programs up to 5: the hardware truncates after each multiplication.
- The search is limited by time (`--seconds`). A program that the listing does not call "exhausted" may differ between two runs or computers; keep the generated header in your repository.
- Other variants of the core have not been measured. The vector unit works through drawing commands, not instructions, and needs no compiler support.

The library [picogfx](../README.md) runs these programs with `pgx_set_shader()`.
