# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Compares vector graphics of picogfx and of the vendor library for the additional blend operations, which the headers of the
original do not allow there except SRC_PREMULT, but which have an effect.

    python test/vg_blend.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 [PART PARTS]

Every operation alone, and together with SRC_PREMULT, with several factors, paints, shapes and opacities. The programs are those
of test/build.sh. SHOW=1 prints every difference."""
import collections, itertools, os, random, struct, sys
from blend import OPS
from compare import arguments
from fuzz import Program

FACTORS = {'SRC_OVER': 0x501, 'SIMPLE': 0x504, 'SRC': 0x001, 'ADD': 0x101, 'DST_ATOP': 0x407, 'CONST': 0xb0a}
PAINTS = 'color linear texture radial conical'.split()
SHAPES = {'path': ('draw_path', ()), 'rect': ('draw_rect', (10., 10., 50., 40., 0)), 'circle': ('draw_circle', (50., 50., 30., 0)),
          'rounded': ('draw_rounded_rect', (10., 10., 60., 50., 8., 8., 0)), 'line': ('draw_line', (10., 10., 90., 70., 0)),
          'ring': ('draw_ring', (50., 50., 30., 20., 200.))}
STYLES = {'opaque': (1, 0xff2040e0, 1.), 'translucent': (1, 0x802040e0, .5), 'stroke': (0, 0xff2040e0, 1.), 'stroke, translucent': (0, 0x802040e0, .5),
          'thin': (0, 0xff2040e0, 1.), 'thin, translucent': (0, 0x802040e0, 1.)}

class Vector(Program):
    def __init__(self, elf, chip, own):
        super().__init__(elf, chip, own)
        R, m = random.Random(3), self.m
        self.target = m.sym['test_mem']; self.source = self.target + 0x14000; self.data = self.target + 0x38000
        self.noise = struct.pack('<16384I', *[R.choice([0xff000000, 0x40000000, R.getrandbits(32), R.getrandbits(32)]) for _ in range(16384)])
        self.texels = struct.pack('<4096I', *[R.choice([0xffff00ff, R.getrandbits(32)]) for _ in range(4096)])
        self.mask = bytes(R.randrange(256) for _ in range(4096))
        self.call('vg_init', (128, 128))
        self.path, self.paint, self.grad = (self.call('vg_%s_create' % n) for n in ('path', 'paint', 'grad'))
    def put(self, offset, form, *v): self.m.u.mem_write(self.data + offset, struct.pack('<' + form, *v))
    def picture(self, mode, paint, shape, style):
        m, d, cl, q = self.m, self.data, self.m.sym['CL'], self.paint
        rule, color, opacity = STYLES[style]
        key = 0xffff00ff if paint == 'texture' else 0xff2040e0 if shape in ('path', 'circle') else 0xff102030
        self.call('cl_rewind', (cl,)); self.call('cl_bind', (cl,)); m.call('test_reset')
        m.u.mem_write(self.target, self.noise); m.u.mem_write(self.source, self.texels); m.u.mem_write(d + 0x1000, self.mask)
        self.put(0, '5B', 1, 2, 2, 2, 0); self.put(16, '8f', 10, 10, 90, 20, 80, 90, 20, 70)
        self.put(64, '2f', 0, 1); self.put(80, '8f', 255, 0, 0, 128, 0, 0, 255, 255)
        self.put(128, 'iiIIHHiIBB', 16384, 0, self.source, self.source, 64, 64, 256, 0, 1, 0)
        self.call('bind_tex', (3, d + 0x1000, 64, 64, 8, -1, 0))
        self.call('set_const_color', (0x90c0f040,)); self.call('set_src_color_key', (key,)); self.call('set_dst_color_key', (0xff000000,))
        self.call('set_recolor_color', (0x60ff8020,)); self.call('set_tex_color', (0xff20c0e0,))
        self.call('vg_path_set_shape', (self.path, 5, d, 8, d + 16)); self.call('vg_grad_set', (self.grad, 2, d + 64, d + 80))
        self.call('vg_set_blend', (mode,)); self.call('vg_set_fill_rule', (rule,)); self.call('vg_stroke_set_width', (0.6 if style.startswith('thin') else 6.,))
        self.call('vg_set_quality', (0,))
        self.put(256, '9f', 1, 0, 0, 0, 1, 0, 0, 0, 1); self.call('set_matrix', (d + 256,)) # STENCIL_TXTY uses whatever the last list has left
        kind = PAINTS.index(paint)
        self.call('vg_paint_set_type', (q, kind)); self.call('vg_paint_set_paint_color', (q, color)); self.call('vg_paint_set_opacity', (q, opacity))
        if paint == 'linear': self.call('vg_paint_set_grad_linear', (q, self.grad, 10., 30., 90., 70., 0))
        if paint == 'texture': self.call('vg_paint_set_texture' if ('pgx_' if self.own else 'nema_') + 'vg_paint_set_texture' in m.sym else 'vg_paint_set_tex', (q, d + 128))
        if paint == 'radial': self.call('vg_paint_set_grad_radial', (q, self.grad, 50., 50., 40., 0))
        if paint == 'conical': self.call('vg_paint_set_grad_conical', (q, self.grad, 50., 50., 0))
        name, args = SHAPES[shape]
        self.call('vg_' + name, (self.path, q) if shape == 'path' else (*args, q))
        self.call('cl_submit', (cl,))
        return bytes(m.u.mem_read(self.target, 65536)), self.call('vg_get_error')

def main():
    own, vendor, chip = arguments(__doc__, 3)[:3]
    part, parts = (int(x) for x in sys.argv[4:6]) if len(sys.argv) > 5 else (0, 1)
    a, b = Vector(own, chip, True), Vector(vendor, chip, False)
    table, count, bad = collections.Counter(), 0, 0
    for i, (op, (f, bits), paint, shape, style) in enumerate(itertools.product([None, *OPS], FACTORS.items(), PAINTS, SHAPES, STYLES)):
        if i % parts != part: continue
        for premult in (0, 1 << OPS['SRC_PREMULT']):
            if op == 'SRC_PREMULT' and premult: continue
            x, y = (p.picture(bits | (1 << OPS[op] if op else 0) | premult, paint, shape, style) for p in (a, b))
            count += 1
            if x == y: continue
            bad += 1; n = sum(x[0][k:k + 4] != y[0][k:k + 4] for k in range(0, 65536, 4)); table[op, f, paint, shape, style] += 1
            if os.environ.get('SHOW') == '1': print('%-13s %-8s premult %d %-8s %-8s %-20s %5d pixels, up to %d, errors %x %x' % (op, f, premult > 0, paint, shape, style, n, max(abs(s - t) for s, t in zip(x[0], y[0])), x[1], y[1]))
    print('%s part %d: %d pictures, %d different' % (chip, part, count, bad))
    return bad > 0

if __name__ == '__main__': sys.exit(main())
