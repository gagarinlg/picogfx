# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""python -m nemac shader.frag [...] [-o shaders.h]   |   python -m nemac --dis HHHHHHHH_LLLLLLLL ..."""
import argparse
import os
import re
import sys
import time
from . import isa
from .compiler import CHIPS, PROLOGUE, compile_source
from .glsl import ShaderError


def main():
    a = argparse.ArgumentParser(prog='nemac', description='Optimizing shader compiler for Nema pico (GPU2D)')
    a.add_argument('files', nargs='*')
    a.add_argument('-o', '--output', help='write a C header')
    a.add_argument('--chip', choices=sorted(CHIPS), default='h7s7', help='h7s7: at most 16 words, the result runs on every known chip (default); u5g9: up to 32 words and v_coverage')
    a.add_argument('--dis', nargs='+', metavar='WORD', help='disassemble 64-bit words')
    a.add_argument('--width', type=int, default=150, help='search width: larger is slower, sometimes shorter programs')
    a.add_argument('--seconds', type=float, default=20, help='time per shader before the search narrows')
    a.add_argument('--max-error', type=float, default=6, help='fail if a channel is off by more than this many 1/255 steps')
    o = a.parse_args()
    if o.dis:
        for w in o.dis:
            try: value = int(w.replace('_', ''), 16)
            except ValueError: a.error(f'not a hexadecimal number: {w}')
            if value >> 64: a.error(f'more than 64 bits: {w}')
            print(w, ' ', isa.dis(value))
        return 0
    if not o.files: a.error('no input')
    if o.width < 1 or not o.seconds > 0 or not o.max_error >= 0: a.error('--width and --seconds must be positive')
    out, bad, names, macros = [], 0, {}, set()
    for f in o.files:
        name = re.sub(r'\W', '_', os.path.splitext(os.path.basename(f))[0])
        if not name[:1].isalpha(): name = 's_' + name
        if name.lower() in names:                               # the macros have capital letters only
            print(f'{f}: error: gives the same names as {names[name.lower()]}', file=sys.stderr)
            bad = 1
            continue
        names[name.lower()] = f

        t = time.time()
        try:
            p = compile_source(open(f, encoding='utf-8-sig').read(), name, o.width, o.seconds, chip=o.chip)
            worst, mean, drop, n = p.verify()
        except ShaderError as e:
            print(f'{f}: error: {e}', file=sys.stderr)
            bad = 1
            continue
        except (OSError, UnicodeDecodeError, ValueError) as e:
            print(f'{f}: error: cannot read the file: {e}', file=sys.stderr)
            bad = 1
            continue
        print(p.listing())
        print(f'; checked on the model: {n} random pixels, largest error {worst:.1f}/255, mean {mean:.2f}/255, {time.time() - t:.1f} s\n')
        if worst > o.max_error: print(f'{f}: error: largest error {worst:.1f} is above --max-error {o.max_error}', file=sys.stderr); bad = 1
        found = p.macros()
        again = {m for m in found if m in macros or found.count(m) > 1} | {m for m in p.p.uniforms if m in macros or m in found}
        macros |= set(found)
        if again: print(f'{f}: error: the header would define {", ".join(sorted(again))} twice; rename the shader or the sampler', file=sys.stderr); bad = 1
        out.append(p.header())
    if o.output and not bad:
        g = re.sub(r'\W', '_', os.path.basename(o.output)).upper()
        if not g[:1].isalpha(): g = 'H_' + g
        text = (PROLOGUE.format(guard=g) + '\n' + '\n\n'.join(out) + '\n#endif\n')
        try:
            with open(o.output, 'w', encoding='utf8', newline='\n') as h: h.write(text)
        except OSError as e:
            print(f'{o.output}: error: cannot write the file: {e}', file=sys.stderr)
            return 1
    return bad


sys.exit(main())
