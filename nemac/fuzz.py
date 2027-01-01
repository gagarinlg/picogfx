# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""python -m nemac.fuzz SEED SECONDS [CHIP]: random shaders, compiled and checked against exact arithmetic."""
import random
import sys
import time
from collections import Counter
from .compiler import CHIPS, compile_source
from .glsl import ShaderError

HEAD = '''precision lowp float; varying vec2 v_uv; varying vec2 v_pos;
uniform sampler2D src; uniform sampler2D dst; uniform sampler2D mask;
uniform vec4 col; uniform vec3 tint; uniform float opa;
void main() { vec4 s = texture2D(src, v_uv); vec4 d = texture2D(dst, v_pos); vec4 m = texture2D(mask, v_pos);
'''


def scalar(r, n):
    if n == 0 or r.random() < .3: return r.choice(['s.a', 'd.a', 'm.a', 'opa', 'col.a', '0.5', 's.g', '0.2'])
    a, b, c = (scalar(r, n - 1) for _ in range(3))
    return r.choice([f'({a} * {b})', f'({a} + {b})', f'(1.0 - {a})', f'max({a}, {b})', f'min({a}, {b})', f'({a} - {b})',
                     f'mix({a}, {b}, {c})', f'({a} * {b})'])


def colour(r, n):
    if n == 0 or r.random() < .2: return r.choice(['s.rgb', 'd.rgb', 'm.rgb', 'col.rgb', 'tint', 's.rgb', f'vec3({scalar(r, 0)})', 's.bgr'])
    a, b, t = colour(r, n - 1), colour(r, n - 1), scalar(r, n - 1)
    return r.choice([f'({a} * {b})', f'({a} * {t})', f'({a} + {b})', f'(vec3(1.0) - {a})', f'max({a}, {b})', f'min({a}, {b})',
                     f'({a} - {b})', f'mix({a}, {b}, {t})', f'vec3(dot({a}, vec3(0.3, 0.5, 0.2)))'])


def main(seed=1, seconds=40, chip='h7s7'):
    if not (str(seed).isdigit() and str(seconds).isdigit() and int(seconds) > 0 and chip in CHIPS): sys.exit(__doc__)
    seed, seconds, deep = int(seed), int(seconds), 3 if chip == 'u5g9' else 2
    r, t0, n = random.Random(seed), time.time(), Counter()
    while time.time() - t0 < seconds:
        c, a = colour(r, deep), scalar(r, r.choice((0, 1, 2)))
        key = r.choice(['', '', 'if (s.rgb == tint) discard; ', 'if (m.a < 0.5) discard; ', 'if (d.a != opa) discard; '])
        src = HEAD + f'{key}gl_FragColor = vec4({c}, {a}); }}'
        try: p = compile_source(src, width=60, seconds=3, chip=chip)
        except ShaderError as e:
            n['refused: ' + str(e).split(': ')[-1][:60]] += 1; print('REF', src.split(chr(10))[-1]) if 'no program' in str(e) else 0; continue
        except Exception as e:
            n['CRASH'] += 1; print('CRASH', repr(e)[:200], src.split('\n')[-1]); continue
        try: worst, mean, _, _ = p.verify(400, seed)
        except AssertionError as e: n['WRONG'] += 1; print('WRONG', e, src.split('\n')[-1]); continue
        n['ok'] += 1; n['words'] += len(p.words); n['only ' + p.chip + ' can run it'] += not p.portable; n['cut'] += p.o.cut and not p.minimal
        if worst > 3 + 1.5 * len(p.words): n['WRONG'] += 1; print(f'ERROR {worst:.1f}', len(p.words), src.split('\n')[-1])
    print(dict(n))
    if not n['ok']: print('nothing was compiled')
    return n['CRASH'] + n['WRONG'] > 0 or not n['ok']


if __name__ == '__main__':
    sys.exit(main(*sys.argv[1:]))
