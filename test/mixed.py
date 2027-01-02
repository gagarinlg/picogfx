# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Draws random shapes and images with one list, and the same with several lists that take turns, a circular one among
them, and with a prepared list that is submitted in between. The pictures have to be the same: no list may leave anything
behind that another one does not expect, for example a matrix with perspective.

    python test/mixed.py ELF h7s7|u5g9 COUNT [FIRST_SEED]           after test/build.sh"""
import sys
import sequences
from sequences import DRAW, Library, arguments
from compare import W

SHAPES = ['blit_quad_fit', 'transition_cube_ver', 'transition_fade_zoom', 'blit', 'blit_rect_fit', 'blit_rotate', 'blit_rounded', 'fill_rect', 'fill_circle', 'draw_line', 'draw_triangle_aa']
PREPARED = [('set_blend', (1, 0, 2, 0xffffffff)), ('blit_rect_fit', (30, 40, 50, 30)), ('set_blend', (1, 0, 1, 0xffffffff))]

def shorten(steps, differs):
    k = 0
    while k < len(steps):
        less = steps[:k] + steps[k + 1:]
        if differs(less): steps = less
        else: k += 1
    return steps

def main():
    a = arguments(__doc__, 3, 2)
    library = Library(a[0], a[1], True)
    memory = library.m.sym['test_mem']
    fixed, second, ring = (memory + 0x1f100 + 0x80 * n for n in range(3))
    for at, size in (fixed, 4096), (second, 65536), (ring, 4096): library.m.call('pgx_cl_create_sized', at, size)

    library.draw([])                                            # binds the textures
    library.call('cl_bind', (fixed,))
    for step in PREPARED: library.call(*step)
    library.call('cl_bind', (library.list,))

    def draw(steps, lists):
        """steps: shapes, 'prepared', or 'next' for the next one of the lists"""
        library.draw([])                                        # the same beginning
        number = 0

        def take(n):
            at = lists[n % len(lists)]
            if at == ring: library.call('cl_bind_circular', (at,))
            else: library.call('cl_bind', (at,)); library.call('cl_rewind', (at,))
            return at

        now = take(0)
        for step in steps:
            if step == 'next':
                if len(lists) > 1:
                    library.call('cl_submit', (now,)); number += 1
                    now = take(number)
            elif step == 'prepared':
                if len(lists) > 1: library.call('cl_submit', (now,)); library.call('cl_submit', (fixed,)); library.call('cl_rewind', (now,))
                else:
                    for part in PREPARED: library.call(*part)
            else:
                coloured = step[0].startswith(('fill', 'draw'))
                library.call('set_blend', (1, 0, 0xffffffff if coloured else 1, 0xffffffff))
                library.call(*step)

        library.call('cl_submit', (now,))
        return bytes(library.m.u.mem_read(memory, W * W * 4))

    bad, count, first = 0, int(a[2]), int(a[3]) if len(a) > 3 else 0
    for seed in range(first, first + count):
        sequences.R.seed(seed)
        steps = []
        for _ in range(sequences.R.randint(2, 9)):
            kind = sequences.R.random()
            if kind < .25: steps.append('next')
            elif kind < .45: steps.append('prepared')
            else:
                name = sequences.R.choice(SHAPES)
                steps.append((name, DRAW[name]()))

        expected = draw(steps, [library.list])
        for name, lists in ('two', [library.list, second]), ('with a ring', [library.list, ring, second]):
            picture = draw(steps, lists)
            if picture != expected:
                bad += 1
                steps = shorten(steps, lambda s: draw(s, lists) != draw(s, [library.list]))
                print('seed %d, lists: %s: %d pixels: %s' % (seed, name, sum(picture[k:k + 4] != expected[k:k + 4] for k in range(0, len(picture), 4)), steps))

    print('%d sequences, %d different' % (count, bad))
    return bad != 0

if __name__ == '__main__': sys.exit(main())
