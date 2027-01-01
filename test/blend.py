# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Compares the pictures of picogfx and of the vendor library for all combinations of up to DEPTH additional blend operations.

    python test/blend.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 fill|blit|compose|fill_compose|blit_same|fill_same|
                              blit_to2|blit_to2_under|blit_to2_same DEPTH [PART PARTS]

compose: with a background in texture 2, same: with the target as the background,
to2: the target is texture 2, under: with texture 0 as the background. The programs are those of test/build.sh. Prints the smallest combinations with a difference."""
import itertools, os, random, struct, sys
from compare import W, arguments
from fuzz import Program

OPS = {'RECOLOR': 20, 'LUT': 21, 'STENCIL_XY': 22, 'STENCIL_TXTY': 23, 'NO_USE_ROPBL': 24, 'DST_CKEY_NEG': 25, 'SRC_PREMULT': 26,
       'MODULATE_A': 27, 'FORCE_A': 28, 'MODULATE_RGB': 29, 'SRC_CKEY': 30, 'DST_CKEY': 31}
FACTORS = {'SRC': 0x001, 'SIMPLE': 0x504, 'SRC_OVER': 0x501, 'ADD': 0x101, 'DST_ATOP': 0x407, 'MULTIPLY': 0x008, 'CONST': 0xb0a, 'SCREEN': 0x301}

def setup(p):
    """random texels with a few exact keys among them"""
    m, R = p.m, random.Random(5)
    p.src, p.dst, p.index, p.palette, p.mask, p.second = (m.sym['test_mem'] + 0x20000 + 0x1000 * i for i in range(6))
    texel = lambda: R.choice([0xffff00ff, 0xff000000, 0xffffffff, 0, R.getrandbits(32), R.getrandbits(32), R.getrandbits(32), R.getrandbits(32)])
    p.words = {a: struct.pack('<%dI' % n, *[texel() for _ in range(n)]) for a, n in ((p.src, 1024), (p.dst, 1024), (p.palette, 256), (p.second, 1024))}
    for a in p.index, p.mask: p.words[a] = bytes(R.choice([0, 255, R.randrange(256), R.randrange(256)]) for _ in range(1024))

def picture(p, kind, mode):
    m, cl = p.m, p.m.sym['CL']
    p.call('cl_rewind', (cl,)); p.call('cl_bind', (cl,))
    for a, data in p.words.items(): m.u.mem_write(a, data)
    p.call('bind_dst_tex', (p.dst, 32, 32, 1, -1)); p.call('set_clip', (0, 0, 32, 32))
    p.call('bind_tex', (3, p.mask, 32, 32, 8, -1, 0))
    p.call('set_const_color', (0x90c0f040,)); p.call('set_src_color_key', (0xffff00ff,)); p.call('set_dst_color_key', (0xff000000,))
    p.call('set_recolor_color', (0x60ff8020,)); p.call('set_tex_color', (0xff20c0e0,))
    lut, compose = mode >> 21 & 1, 'compose' in kind
    if compose: p.call('bind_src2_tex', (p.second, 32, 32, 1, -1, 0))
    elif lut: p.call('bind_lut_tex', (p.index, 32, 32, 9, -1, 0, p.palette, 1))
    if not (lut and not compose): p.call('bind_src_tex', (p.src, 32, 32, 1, -1, 0))
    target = 2 if 'to2' in kind else 0
    bg = 2 if compose else target if 'same' in kind else 0 if 'under' in kind else -1
    if target:
        p.call('bind_tex', (0, p.second, 32, 32, 1, -1, 0)); p.call('bind_tex', (2, p.dst, 32, 32, 1, -1, 0))
    p.call('set_blend', (mode, target, -1 if kind.startswith('fill') else 1, bg))
    if kind.startswith('fill'):
        p.call('fill_rect', (0, 0, 32, 16, 0x9040c0f0)); p.call('fill_rect', (0, 16, 32, 16, 0xffff00ff))
    else: p.call('blit', (0, 0))
    p.call('set_clip', (0, 0, W, W)); p.call('cl_submit', (cl,))
    return bytes(m.u.mem_read(p.dst, 4096))

def main():
    own, vendor, chip, kind, depth = arguments(__doc__, 5)[:5]
    part, parts = (int(x) for x in sys.argv[6:8]) if len(sys.argv) > 7 else (0, 1)
    if kind not in ('fill', 'blit', 'compose', 'fill_compose', 'blit_same', 'fill_same', 'blit_to2', 'blit_to2_under', 'blit_to2_same'): sys.exit('unknown kind: ' + kind)
    if not depth.isdigit() or not 0 <= part < parts: sys.exit(__doc__)
    a, b = Program(own, chip, True), Program(vendor, chip, False)
    setup(a); setup(b)
    found, count, different = [], 0, 0
    for n in range(int(depth) + 1):
        for ops in itertools.combinations(OPS, n):
            for f, bits in FACTORS.items():
                count += 1
                if count % parts != part or any(set(o) <= set(ops) and g == f for o, g in found): continue
                mode = bits | sum(1 << OPS[o] for o in ops)
                x, y = picture(a, kind, mode), picture(b, kind, mode)
                m, v = a.state(), b.state()
                if m[1] or m[0] != v[0]: print('%s %s: errors %s, the vendor library %s' % (f, ' '.join(ops), m, v)); different += 1
                off = [max(abs(x[i + k] - y[i + k]) for k in range(4)) for i in range(0, 4096, 4)]
                if not any(off): continue
                different += 1
                found.append((ops, f))
                print('%s %-13s %-9s %-45s %4d pixels, up to %d' % (chip, kind, f, ' '.join(ops), sum(o > 0 for o in off), max(off)), flush=True)
    print('%s %-13s part %d: %d different' % (chip, kind, part, different))
    return different > 0

if __name__ == '__main__': sys.exit(main())
