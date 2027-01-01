# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Draws paths under a mask after other drawings with picogfx and with the vendor library and compares the pictures: the original
reads the mask with what the drawing before has left.

    python test/vg_masks.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 COUNT [FIRST_SEED]

The programs are those of test/build.sh."""
import random, sys
from compare import arguments
from vg_blend import PAINTS, SHAPES, Vector

BEFORE = ['nothing', 'fit', 'blit', 'matrix', 'linear', 'texture', 'radial', 'radial', 'conical']

def one(p, R):
    call, cl, d = p.call, p.m.sym['CL'], p.data
    before = R.choice(BEFORE)
    call('vg_masking', (0,))
    p.picture(R.choice([0x501, 0x504]), before if before in PAINTS else 'color', R.choice(list(SHAPES)), R.choice(['opaque', 'stroke', 'translucent']))
    call('cl_rewind', (cl,)); call('cl_bind', (cl,))
    if before in ('fit', 'blit'):
        call('set_blend_blit', (1,)); call('bind_src_tex', (p.source, 64, 64, 1, -1, 0))
        if before == 'fit': call('blit_rect_fit', (0, 0, R.randint(20, 120), R.randint(20, 120)))
        else: call('blit', (R.randint(0, 20), 5))
    if before == 'matrix':
        p.put(700, '9f', R.uniform(.5, 2), R.uniform(-1, 1), 3., R.uniform(-1, 1), R.uniform(.5, 2), 3., 0., 0., 1.); call('set_matrix', (d + 700,))
    p.put(600, 'iiIIHHiIBB', 4096, 0, d + 0x1000, d + 0x1000, 64, 64, 64, 0, 8, 0); call('vg_set_mask', (d + 600,))
    call('vg_set_mask_translation', (float(R.randint(-10, 40)), float(R.randint(-10, 40))))
    for _ in range(R.randint(1, 4)):
        if R.random() < .3: call('vg_paint_set_type', (p.paint, 0))
        call('vg_masking', (R.choice([0, 1, 1]),)); call('vg_set_fill_rule', (R.choice([0, 0, 1, 2]),)); call('vg_stroke_set_width', (R.choice([1., 6.]),))
        call('vg_draw_path', (p.path, p.paint))
    call('vg_masking', (0,)); call('cl_submit', (cl,))
    return bytes(p.m.u.mem_read(p.target, 65536)), call('vg_get_error'), before

def main():
    own, vendor, chip, count = arguments(__doc__, 4)[:4]
    first = int(sys.argv[5]) if len(sys.argv) > 5 else 0
    programs = Vector(own, chip, True), Vector(vendor, chip, False)
    bad = 0
    for seed in range(first, first + int(count)):
        x, y = (one(p, random.Random(seed)) for p in programs)
        if x == y: continue
        bad += 1; print('seed %d, after %s: %d pixels, errors %x %x' % (seed, x[2], sum(x[0][k:k + 4] != y[0][k:k + 4] for k in range(0, 65536, 4)), x[1], y[1]))
    print('%s: %s drawings, %d different' % (chip, count, bad))
    return bad > 0

if __name__ == '__main__': sys.exit(main())
