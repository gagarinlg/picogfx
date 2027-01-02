# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Random calls of functions that return or take structures and addresses (memory pools, command lists, stencils) with
picogfx and with the vendor library: are the results, the errors and the pictures the same?

    python test/calls.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 COUNT [pools|lists|buffers|long|texts|others|macros|ring ...]

The programs are those of test/build.sh; the calls are in random_calls.h."""
import os, sys
from compare import Machine, W, HERE, arguments

KINDS = ['pools', 'lists', 'buffers', 'long', 'texts', 'others', 'macros', 'ring']
ANSWERS = {0x2f0: 1, 0x2f4: 0x1234, 0x2f8: 0x5678, 0x80: 3, 0x8c: 1}       # registers that the simulator does not have

class Answers(dict):
    """with a next breakpoint after each one that was passed"""
    def __init__(self, machine, values): super().__init__(values); self.log = machine.log
    def get(self, r, other=None): return 1 + sum(w == (0x80, 0) for w in self.log) if r == 0x80 else super().get(r, other)

def run(m, seed, kind):
    prefix = 'nema_' if 'nema_cl_bind' in m.sym else 'pgx_'
    cl = m.sym['CL']
    m.call(prefix + 'cl_unbind'); m.call(prefix + 'cl_rewind', cl); m.call(prefix + 'cl_bind', cl); m.call('test_reset')
    others = KINDS[kind] == 'others'; m.log.clear()
    before = m.id
    if others: m.id = Answers(m, {**before, **ANSWERS, **({} if seed % 4 else {0x8c: 0})})
    m.call('random_calls', seed, kind, limit=100_000_000)
    written = [x for x in m.log if x[0] in ANSWERS]
    m.id = before
    m.call(prefix + 'cl_bind', cl); m.call(prefix + 'cl_submit', cl)
    wrong = m.stats().errors != getattr(m, 'seen', 0); m.seen = m.stats().errors
    count = m.words(m.sym['calls_count'])[0]
    return list(m.words(m.sym['calls_log'], count)) + [x for w in written for x in w], bytes(m.u.mem_read(m.sym['test_mem'], W * W * 4)), wrong

def main():
    own, vendor, chip, count = arguments(__doc__, 4)[:4]
    failed = 0
    for name in sys.argv[5:] or KINDS:
        bad = []
        for seed in range(int(count)):
            if seed % 50 == 0: # the vendor library loses memory each time
                machines = [Machine(e, chip, os.path.join(HERE, '..', 'build', 'pgx_sim.dll')) for e in (own, vendor)]
                for m in machines:
                    if m.call('t_init'): sys.exit('t_init failed')

            a, b = (run(m, seed, KINDS.index(name)) for m in machines)
            first = next((i for i, (x, y) in enumerate(zip(a[0], b[0])) if x != y), None if len(a[0]) == len(b[0]) else -1)
            pixels = sum(a[1][i:i + 4] != b[1][i:i + 4] for i in range(0, len(a[1]), 4))
            if first is not None or pixels or a[2] and not b[2]:
                bad.append((seed, 'result %s: %s' % (first, ' '.join('%x' % x[0][first] for x in (a, b))) if first is not None else 'same results', '%d pixels' % pixels))
        failed += len(bad)
        print('%-8s %d trials, %d different' % (name, int(count), len(bad)), *bad[:int(os.environ.get('SHOW', 4))], sep='\n   ')
    sys.exit(failed > 0)

if __name__ == '__main__': main()
