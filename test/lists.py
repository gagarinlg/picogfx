# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Draws the test pictures with command lists that grow and with circular ones. They have to be the same as with one large list.

    python test/lists.py ELF h7s7|u5g9 [NAME ...]           after test/build.sh

The beginning of the list is moved step by step, so that different commands fall on the places where a list is continued."""
import os, sys
from compare import HERE, Machine, arguments, errors

GROWING, CIRCULAR, SMALL, STEPS = 1, 2, 3, 4

def main(elf, chip, names):
    sim = os.path.join(HERE, '..', 'build', 'pgx_sim.dll')
    prefix = 'pgx_' if 'own' in os.path.basename(elf) else 'nema_'
    m = Machine(elf, chip, sim)
    if m.call('t_init'): sys.exit('t_init failed')

    cases = [(i, name) for i, (name, _) in enumerate(m.cases()) if not names or name in names]
    if names and len(cases) != len(set(names)): sys.exit('no such picture')

    expected = {}
    for _ in range(2):                                          # a_dirty_region shows something of the picture before it
        for i, name in cases: expected[name] = m.picture(i)[0], errors(m, prefix)

    bad = 0
    for kind in GROWING, CIRCULAR, SMALL:
        for step in range(STEPS):
            m.call('t_list', kind, 11 * step)
            for i, name in cases:
                picture, counts, text = m.picture(i)
                found = errors(m, prefix)
                if name == 'a_raw_commands' and kind != GROWING: continue   # it shows whether the list is almost full
                different = sum(picture[k:k + 4] != expected[name][0][k:k + 4] for k in range(0, len(picture), 4))
                if different or counts[0] or found != expected[name][1]:
                    bad += 1
                    print('%-18s %s, step %d: %d pixels different, errors %x %x %s' % (name, ('growing', 'circular', 'small sectors')[kind - 1], step, different, *found, text.split('\n')[0][:100]))

    print('%d pictures with %d lists, %d failed' % (len(cases), 3 * STEPS, bad))
    return bad != 0

if __name__ == '__main__':
    a = arguments(__doc__, 2, 2)
    sys.exit(main(a[0], a[1], a[2:]))
