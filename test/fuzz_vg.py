# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Random vector graphics (test/random_vg.h) with picogfx and the vendor library.

    python test/fuzz_vg.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 COUNT [KIND ...]       fill stroke dash shape ring paint text

COUNT: pictures per kind. A pixel differs if a channel is more than 8 of 255 away. Single pixels do at the edges of few
pictures, as the last bit of a float decides there; more than PIXELS of them, or an error that only picogfx reports, count as
bad, and the test fails if more than SHARE of the pictures are bad. Set SHOW=1 to see these. Without the vendor library ("-") only
errors of picogfx are found."""
import os, sys
from compare import HERE, W, Machine, arguments, distance, rgb

KINDS = 'fill stroke dash shape ring paint text'.split()
PIXELS, SHARE = 20, {'text': .08}                                    # a seam in some turned letters
DEFAULT = .03

def draw(m, seed, kind):
    cl = m.sym['CL']; prefix = 'pgx_' if 'pgx_cl_rewind' in m.sym else 'nema_'
    m.call(prefix + 'cl_rewind', cl); m.call(prefix + 'cl_bind', cl); m.call('test_reset')
    m.call('random_vg', seed, kind, limit=100_000_000)
    m.call(prefix + 'cl_submit', cl)
    wrong = m.stats().errors != getattr(m, 'seen', 0); m.seen = m.stats().errors
    return rgb(bytes(m.u.mem_read(m.sym['test_mem'], W * W * 4))), m.words(m.sym['random_error'])[0], wrong

def main():
    own, vendor, chip, count = arguments(__doc__, 4)[:4]
    if not count.isdigit() or int(count) < 1: sys.exit('COUNT must be at least 1')
    if set(sys.argv[5:]) - set(KINDS): sys.exit('unknown kind: ' + ' '.join(sorted(set(sys.argv[5:]) - set(KINDS))))
    machines = [Machine(e, chip, os.path.join(HERE, '..', 'build', 'pgx_sim.dll')) for e in (own, vendor) if e != '-']
    for m in machines:
        if m.call('t_init'): sys.exit('t_init failed')

    failed = False
    for name in sys.argv[5:] or KINDS:
        bad, exact, errors = [], 0, 0
        for seed in range(int(count)):
            r = [draw(m, seed, KINDS.index(name)) for m in machines]
            if r[0][2]: errors += 1; print('   %s %d: the simulator found an error in the list' % (name, seed))
            if len(r) < 2: continue
            exact += r[0][0] == r[1][0]
            n = sum(x > 8 for x in distance(r[0][0], r[1][0]))
            if n > PIXELS or r[0][1] & ~r[1][1]: bad.append((n, seed, '%x' % r[0][1], '%x' % r[1][1]))
        many = len(bad) > SHARE.get(name, DEFAULT) * int(count)
        failed |= many or errors > 0
        print('%-7s %4d pictures, %4d identical, %3d bad%s' % (name, int(count), exact, len(bad), '  FAILED' if many or errors else ''), flush=True)
        if os.environ.get('SHOW') == '1':
            for b in sorted(bad, reverse=True): print('   %d pixels, seed %d, errors %s %s' % b)
    sys.exit(failed)

if __name__ == '__main__': main()
