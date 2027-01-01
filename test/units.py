# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Runs the checks in test/units.c and looks for functions that are declared but do not exist.

    python test/units.py ELF_PICOGFX h7s7|u5g9              after test/build.sh"""
import glob, os, re, sys
from elftools.elf.elffile import ELFFile
from compare import HERE, Machine, arguments

TOP = os.path.join(HERE, '..')

def declared():
    """functions in the headers; not inline ones, macros and those that the platform provides"""
    names = set()
    for path in glob.glob(os.path.join(TOP, 'include', '*.h')):
        text = re.sub(r'/\*.*?\*/', '', open(path, encoding='utf-8').read(), flags=re.S)
        if os.path.basename(path) == 'pgx_nema_names.h': continue
        names |= set(re.findall(r'^(?!static|#|typedef)[\w ]+[ *](pgx_\w+)\(', text, flags=re.M))
    return names

def defined(folder):
    names = set()
    for path in glob.glob(os.path.join(folder, '*.o')):
        for s in ELFFile(open(path, 'rb')).get_section_by_name('.symtab').iter_symbols():
            if s['st_info']['bind'] in ('STB_GLOBAL', 'STB_WEAK') and s['st_shndx'] != 'SHN_UNDEF': names.add(s.name)
    return names

def main(elf, chip):
    bad = 0
    for name in sorted(declared() - defined(os.path.join(TOP, 'build', 'obj_' + chip)) - defined(os.path.join(TOP, 'build', 'port_' + chip))):
        print('declared, but missing:', name); bad += 1

    m = Machine(elf, chip, os.path.join(TOP, 'build', 'pgx_sim.dll'))
    if m.call('t_init'): sys.exit('t_init failed')
    line = m.call('test_units')
    if line: print('test/units.c:%d: the check failed' % line); bad += 1

    print('%d functions declared, %d problems' % (len(declared()), bad))
    return bad != 0

if __name__ == '__main__': sys.exit(main(*arguments(__doc__, 2, 2)[:2]))
