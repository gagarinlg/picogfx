# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""python -m nemac.test [CC]: small shaders with known results, sources that must be refused, and the C functions for constants.

CC: a C compiler for this computer; without it the C functions are not run."""
import os
import random
import subprocess
import sys
import tempfile
from .compiler import PROLOGUE, compile_source
from .glsl import ShaderError

HEAD = '''precision lowp float; varying vec2 v_uv; varying vec2 v_pos; uniform sampler2D src;
uniform float a; uniform float b; uniform vec4 col;
'''

# body of main() or a whole program, expected red channel of 255
RESULTS = [
    ('float x = 0.8; for (int i = 0; i < 3; i++) { if (i == 1) x = 0.2; } gl_FragColor = vec4(x);', 51),
    ('float x = 0.4; { float x = 0.2; } gl_FragColor = vec4(x);', 102),
    ('float x = 0.4; { x = 0.2; } gl_FragColor = vec4(x);', 51),
    ('float x = 0.4; for (int i = 0; i < 2; i++) { float x = 0.2; } gl_FragColor = vec4(x);', 102),
    ('gl_FragColor = vec4(float(3 / 2) * 0.2);', 51),
    ('gl_FragColor = vec4(3.0 / 2.0 * 0.2);', 77),
    ('gl_FragColor = vec4(1.0); return; gl_FragColor = vec4(0.0);', 255),
    ('#ifdef SOMETHING\ngl_FragColor = vec4(1.0);\n#else\ngl_FragColor = vec4(0.2);\n#endif\n', 51),
    ('#ifdef GL_ES\ngl_FragColor = vec4(1.0);\n#else\ngl_FragColor = vec4(0.2);\n#endif\n', 255),
    ('float f() { for (int i = 0; i < 3; i++) { if (i == 1) return 0.2; } return 0.8; }\nvoid main() { gl_FragColor = vec4(f()); }', 51),
    ('float g = 0.4; float f() { return g; }\nvoid main() { float g = 0.2; gl_FragColor = vec4(f()); }', 102),
    ('float g = 0.4; float f() { g = 0.2; return 0.0; }\nvoid main() { float x = f(); gl_FragColor = vec4(g + x); }', 51),
]

REFUSED = [
    'a = 0.5; gl_FragColor = vec4(a);',
    'vec4 s = col; s.rr = vec2(0.1, 0.2); gl_FragColor = s;',
    'float x; x = col; gl_FragColor = vec4(x);',
    'vec4 s = col; s++; gl_FragColor = s;',
    'gl_FragColor = texture2D(src, pixels(1, 0) - v_uv);',
    'gl_FragColor = vec4(1.0 / 0.0);',
    'gl_FragColor = col * 1e999;',
    'gl_FragColor = vec4(float());',
    'gl_FragColor = vec4(int(col.a));',
    'const float x = 0.5; x = 0.2; gl_FragColor = vec4(x);',
    'float x = 0.5; float x = 0.2; gl_FragColor = vec4(x);',
    'int x = 0.5; gl_FragColor = vec4(0.5);',
    'gl_FragColor = vec4(' + '(' * 3000 + 'a' + ')' * 3000 + ');',
    'for (',
    'if (a >= 0.001) discard; gl_FragColor = col;',
    '#pragma nema opqaue\n gl_FragColor = col;',
    '#pragma nema blend 1\n#pragma nema blend 2\n gl_FragColor = col;',
    '#pragma nema blend 1; int x\n gl_FragColor = col;',
    '#ifdef GL_ES\n gl_FragColor = col;',
    'uniform float new; void main() { gl_FragColor = vec4(new); }',
    'uniform float nemac_u8; void main() { gl_FragColor = vec4(nemac_u8); }',
    'precision',
    '',
]

CONSTANTS = ['vec4(a * b * 8.0)', 'vec4(a * b * a * b)', 'yuv2rgb(col)', 'vec4(1.0 - a * b)', 'vec4(max(a, b) - min(a, b) * 0.5)',
             'vec4(mix(a, b, col.r))', 'vec4(a, b, 0.2, 1.0)', 'vec4(0.5)']


def source(text): return HEAD + (text if 'main' in text or text in ('', 'precision') else 'void main() {\n' + text + '\n}')


def c_constants(cc):
    """The C functions against the calculation in the compiler, which verify() has compared with exact arithmetic."""
    rng, programs, bad = random.Random(3), [], 0
    for i, text in enumerate(CONSTANTS):
        programs.append(compile_source(source(f'gl_FragColor = {text};'), f'p{i}'))

    values = [[rng.choice((0, 1, 127, 128, 254, 255, rng.randrange(256))) for _ in range(6)] for _ in range(500)]
    calls = ''.join(f'  {{ uint32_t c[4] = {{0}}; p{i}_constants(c, v[i][0], v[i][1], &v[i][2]); printf("%u %u %u %u\\n", c[0], c[1], c[2], c[3]); }}\n'
                    for i in range(len(programs)))
    table = ', '.join('{' + ', '.join(map(str, v)) + '}' for v in values)
    text = PROLOGUE.format(guard='T_H') + '\n\n'.join(p.header() for p in programs) + f'''
#endif
#include <stdio.h>
static const uint8_t v[{len(values)}][6] = {{{table}}};
int main(void) {{
 for (int i = 0; i < {len(values)}; i++) {{
{calls} }}
 return 0;
}}
'''
    with tempfile.TemporaryDirectory() as folder:
        path, program = os.path.join(folder, 't.c'), os.path.join(folder, 't.exe')
        with open(path, 'w') as f: f.write(text)
        subprocess.run([cc, '-std=c99', '-Wall', '-Wextra', '-Werror', '-Wno-unused-const-variable', path, '-o', program], check=True)
        lines = subprocess.run([program], check=True, capture_output=True, text=True).stdout.split('\n')
    for k, v in enumerate(values):
        uniforms = {'a': (v[0] / 255,), 'b': (v[1] / 255,), 'col': tuple(x / 255 for x in v[2:])}
        for i, p in enumerate(programs):
            want, got = p.constants(uniforms), list(map(int, lines[k * len(programs) + i].split()))
            if got[:len(want)] != want: bad += 1; print('constants differ:', CONSTANTS[i], v, got, want)
    return bad


def main(cc=None):
    bad = 0
    for text, want in RESULTS:
        p = compile_source(source(text))
        p.verify(200)
        got = round(255 * p.value(p.p.out[0], {}))
        if got != want: bad += 1; print('wrong result:', text, got, want)
    for text in REFUSED:
        try: compile_source(source(text))
        except ShaderError: continue
        bad += 1; print('not refused:', text[:100])
    for text in CONSTANTS:
        worst = compile_source(source(f'gl_FragColor = {text};')).verify()[0]
        if worst > 2: bad += 1; print('inexact:', text, worst)
    if cc: bad += c_constants(cc)
    print(f'{len(RESULTS) + len(REFUSED) + len(CONSTANTS)} shaders, {bad} problems' + ('' if cc else '; C functions not checked'))
    return bad != 0


if __name__ == '__main__':
    sys.exit(main(*sys.argv[1:2]))
