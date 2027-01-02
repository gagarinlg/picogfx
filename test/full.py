# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Draws with a command list that is too small, so that it is full somewhere in the middle, and goes on with a good one.

    python test/full.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 [FIRST COUNT]

picogfx needs fewer commands. So both are only compared if the list is too small for both: then the errors have to be the same,
and what is drawn afterwards."""
import json, os, random, sys
from compare import arguments
from direct import Direct
import search
from search import DRAW, Search, UcError, functions, play
from api import HERE, Fresh

LIST, ROOM = 0x5e00, 20                                             # where the list stands, and the words of an empty one
FULL = 0x8, 0x200                                                   # of the core and of the vector graphics
LATER = [['vg_set_fill_rule', 2], ['set_clip', 0, 0, 128, 128], ['set_blend_fill', 0x501], ['fill_rect', 90, 5, 30, 20, 0x80ff4020], ['vg_set_blend', 0x501],
         ['vg_draw_line', 5., 100., 120., 110., 0, 'paint'], ['vg_draw_circle', 100., 90., 20., 0, 'paint'], ['vg_get_error'], ['get_error']]

def main():
    own, vendor, chip, first, count = [*arguments(__doc__, 3)[:3], 0, 300] if len(sys.argv) < 6 else [*sys.argv[1:4], int(sys.argv[4]), int(sys.argv[5])]
    known = [json.loads(l) for l in open(os.path.join(HERE, 'found.jsonl'))]; bad = both = 0; a = b = None
    for seed in range(first, first + count):
        R = random.Random(seed)
        if not a or seed % 100 == 99: a, b = Fresh(own, chip, True), Fresh(vendor, chip, False); table = functions(a, b)
        steps = R.choice(known); places = [i for i, s in enumerate(steps) if s[0] in DRAW]
        if not places: continue
        at = R.choice(places); size = R.choice([8, 16, 40, 80, 120, 200, 300])
        steps = [*steps[:at], ['cl_create_sized', '@%d' % LIST, size], ['cl_bind', '@%d' % LIST], steps[at], ['cl_bind', 'CL'], *LATER]
        try: x, y = play(a, steps, table), play(b, steps, table)
        except (UcError, RuntimeError, ValueError): a = None; continue        # what the original does not survive is looked at elsewhere
        name, *p = x[0][-len(LATER) - 2]; q = y[0][-len(LATER) - 2][1:]
        if not all(any(r[2] & FULL[1] or r[3] & FULL[0] for r in z[0][-len(LATER) - 2:-len(LATER) - 1]) for z in (x, y)): continue
        both += 1; n = sum(x[2][i:i + 4] != y[2][i:i + 4] for i in range(0, 65536, 4))
        if p[2] == q[2] and q[0] != p[0] == q[0] | FULL[1]: p = q         # the original does not always report it twice
        if p != q or n or x[0][-len(LATER):] != y[0][-len(LATER):]:
            whole = [s for s in steps if s[0] not in ('cl_create_sized', 'cl_bind')]
            if n and play(a, whole, table)[2] != play(b, whole, table)[2]: continue     # not because of the list
            bad += 1; print('%d: %s with %d bytes: %s, original %s, %d pixels afterwards' % (seed, name, size, p, q, n))
    print('%d of %d different' % (bad, both))
    return bad != 0

if __name__ == '__main__': sys.exit(main())
