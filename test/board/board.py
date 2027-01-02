# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Draws the test pictures on a board and compares them with the simulator.

    python test/board/board.py u5g9|h7s7 [--show] SHEET.png [NAME ...]      after test/build.sh; needs the packages of test/compare.py

With --show the pictures also appear on the display of the board. On the STM32H7S78-DK the firmware in the flash has to set the display up.

The program runs from RAM and is loaded through the ST-LINK; a reset brings back what is in the flash. Do not stop this script by
force, the ST-LINK then hangs until it is reconnected."""
import glob, os, struct, subprocess, sys, time
HERE = os.path.dirname(os.path.abspath(__file__)); TOP = os.path.join(HERE, '..', '..'); sys.path.insert(0, os.path.dirname(HERE))
show = '--show' in sys.argv
if show: sys.argv.remove('--show')
if len(sys.argv) < 3: sys.exit(__doc__)
chip, sheet, names = sys.argv[1], sys.argv[2], sys.argv[3:]
from compare import Machine, png, rgb, W
from elftools.elf.elffile import ELFFile
from stlink import Board
T = os.path.join(os.environ['ARM_GCC'], 'arm-none-eabi-'); elf = os.path.join(TOP, 'build', 'board_%s.elf' % chip)
inc = ['-I' + os.path.join(TOP, d) for d in ('compat', 'include', 'test', 'port')]
src = sum((glob.glob(os.path.join(TOP, g)) for g in ('src/*.c', 'port/*.c', 'test/cases.c')), []) + [os.path.join(HERE, 'main.c')]
CPU = {'u5g9': ['-mcpu=cortex-m33', '-mfpu=fpv5-sp-d16', '-DPGX_PORT_STM32U5G9', '-DPGX_HEAP_SIZE=1000000'],
       'h7s7': ['-mcpu=cortex-m7', '-mfpu=fpv5-d16', '-DPGX_PORT_STM32H7S7', '-DPGX_GPU=PGX_GPU_H7RS', '-DPGX_HEAP_SIZE=136000', '-DLIST_BYTES=20000', '-DTESTMEM=0x20000', '-DNO_EXAMPLE']}[chip]
build = subprocess.run([T + 'gcc', *CPU, '-mthumb', '-mfloat-abi=hard', '-std=gnu11', '-Os', '-w', '-DTEST_VG', *['-DSHOW'] * show, '-DPGX_TIMEOUT=30000000',
                '-ffunction-sections', '-fdata-sections', *inc, *src, '-nostartfiles', '-Wl,--gc-sections', '-T', os.path.join(HERE, chip + '.ld'), '-lm', '--specs=nosys.specs', '-o', elf], stderr=subprocess.PIPE, text=True)
if build.returncode: sys.exit('build failed:\n' + '\n'.join(l for l in build.stderr.splitlines() if 'garbage collection' not in l and 'not implemented' not in l))
f = ELFFile(open(elf, 'rb')); sym = {s.name: s['st_value'] & ~1 for s in f.get_section_by_name('.symtab').iter_symbols() if s.name}
sim = Machine(os.path.join(TOP, 'build', 'own_%s.elf' % chip), chip, os.path.join(TOP, 'build', 'pgx_sim.dll')); sim.call('t_init')
b = Board(chip)
if show and chip == 'h7s7': b.run(4); b.cmd('set $primask=1', 'set *(unsigned int*)0xe000ed94=0')      # no interrupts, no memory protection
for p in f.iter_segments():
    if p['p_type'] == 'PT_LOAD' and p['p_filesz']: b.put(p['p_paddr'], p.data())
b.cmd('set $primask=1', 'set $control=0', 'set $xpsr=0x01000000', 'set $sp=%#x' % sym['__stack'], 'set $pc=%#x' % sym['start'], 'continue')
m = b.words(sym['mbox'], 5); print('start:', [hex(x) for x in m], flush=True)
def ask(n):
    if show: time.sleep(.4)
    b.cmd('set *(unsigned int*)%#x=%d' % (sym['mbox'], n), 'set $pc=$pc+2', 'continue'); return b.words(sym['mbox'], 5)
rows, bad = [], 0
if m[1] == 0x1000:
    for i, (n, _) in enumerate(sim.cases()):
        if names and n not in names: continue
        s, d, text = sim.picture(i); m = ask(i + 1); g = b.get(sym['test_mem'], W * W * 4)
        if m[1] != i + 1: print(n, 'program stopped:', [hex(x) for x in m]); bad += 1; break
        S, G = rgb(s), rgb(g); e = [max(abs(S[k + j] - G[k + j]) for j in range(3)) for k in range(0, len(S), 3)]; c = sum(x > 8 for x in e)
        ok = not m[2] and not m[3] and not d[0]; bad += not ok
        print('%-18s max %3d  over 8: %5d  different %5d  mean %.2f  cycles %7d%s' % (n, max(e), c, sum(x > 0 for x in e), sum(e) / len(e), m[4], '' if ok else '  ERROR %x %x %d' % (m[2], m[3], d[0])), flush=True)
        rows.append((G, S, b''.join(bytes([min(255, 4 * x)]) * 3 for x in e)))
    if not names and 'hello_init' in sym:
        m = ask(0x2000); fr = struct.unpack('<76800H', b.get(sym['frame'], 153600)); print('example:', [hex(x) for x in m])
        png(sheet.replace('.png', '_hello.png'), 320, 240, b''.join(bytes(((v >> 11) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31)) for v in fr))
if show:
    adr, w, h, stride = b.words(sym['show_target'], 4); print('display: %d x %d' % (w, h) if adr else 'display: not set up by the firmware in the flash')
    if adr and os.environ.get('SCREEN'):                    # name of a picture with what the display shows
        o = b''.join(bytes(c for v in struct.unpack('<%dH' % w, d[y * stride:y * stride + 2 * w]) for c in ((v >> 11) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31)) for d in [b.get(adr, h * stride)] for y in range(h))
        png(os.environ['SCREEN'], w, h, o)
b.cmd('monitor reset')
print('%d pictures, %d with errors' % (len(rows), bad))
cols = 5; cw, ch = 3 * W + 8, W + 6; n = (len(rows) + cols - 1) // cols; img = bytearray(b'\x60' * (cols * cw * n * ch * 3))
for i, r in enumerate(rows):
    for j, x in enumerate(r):
        for y in range(W):
            o = 3 * ((i // cols * ch + y) * cols * cw + i % cols * cw + j * W); img[o:o + 3 * W] = x[3 * W * y:3 * W * (y + 1)]
if rows: png(sheet, cols * cw, n * ch, bytes(img))
sys.exit(bad != 0)
