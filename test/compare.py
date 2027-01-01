# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Runs the test pictures with picogfx and with the vendor library and compares the results.

    python test/compare.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9 SHEET.png [NAME ...]

Both programs run in a CPU emulator (packages unicorn and pyelftools); the command lists are drawn by the simulator in sim/.
test/build.sh makes the programs. With "-" instead of the vendor's program only picogfx is run and checked for errors.

Pictures that differ from the vendor's on purpose, or that have no counterpart, must be as they were when somebody looked at them
last: test/reference/CHIP_NAME.png and, with alpha and error codes, the checksums in test/reference/CHIP.txt. Without the vendor's
program all pictures are compared with the checksums. UPDATE=1 in the environment writes these files; look at the pictures before
they are committed. Another version of the compiler may round differently and need new checksums."""
import ctypes, glob, os, struct, sys, tempfile, time, zlib
from unicorn import *
from unicorn.arm_const import *
from elftools.elf.elffile import ELFFile
HERE = os.path.dirname(os.path.abspath(__file__))
CONFIG = {'h7s7': (0, 0xf4010104, 0x23), 'u5g9': (1, 0x74010104, 0x3e3)}
GPU, RAM, RAMSIZE, W = 0x52014000, 0x20000000, 16 << 20, 128
MEMFN = ctypes.CFUNCTYPE(ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32)

class Stats(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint32) for n in ('errors', 'hang', 'jobs', 'irqs', 'draws', 'commands', 'writes')] + \
               [(n, ctypes.c_uint64) for n in ('list_words', 'pixels', 'words', 'texels', 'written')] + [('text', ctypes.c_char * 1200)]

def simulator_copy():
    """Every machine needs its own copy of the simulator, whose state is global. Windows cannot delete a loaded library, so old copies
    are removed by a later run."""
    folder = os.path.join(tempfile.gettempdir(), 'pgx_sim'); os.makedirs(folder, exist_ok=True)
    for old in glob.glob(os.path.join(folder, '*.dll')):
        try:
            if time.time() - os.path.getmtime(old) > 3600: os.remove(old)
        except OSError: pass
    Machine.count += 1
    return os.path.join(folder, '%d_%d.dll' % (os.getpid(), Machine.count))

def arguments(doc, least, chip_at=3, alone=False):
    """the arguments of a test script, after a check of the files and the chip; alone: works without the vendor's program"""
    a = sys.argv
    if len(a) <= least: sys.exit(doc)
    if a[chip_at] not in CONFIG: sys.exit('unknown chip: ' + a[chip_at])
    for path in a[1:chip_at]:
        if path == '-' and not alone: sys.exit('this test needs the vendor\'s program')
        if path != '-' and not os.path.isfile(path): sys.exit('no such file, run test/build.sh: ' + path)
    return a[1:]

class Machine:
    """One program with its own memory and its own simulated GPU."""
    count = 0
    def __init__(self, elf, chip, sim):
        copy = simulator_copy()
        open(copy, 'wb').write(open(sim, 'rb').read())
        s = self.sim = ctypes.CDLL(copy)
        s.pgx_sim_read.restype = ctypes.c_uint32
        s.pgx_sim_get_stats.restype = ctypes.POINTER(Stats)
        self.f = ELFFile(open(elf, 'rb'))
        self.sym = {x.name: x['st_value'] & ~1 for x in self.f.get_section_by_name('.symtab').iter_symbols() if x.name}
        self.ram = ctypes.create_string_buffer(RAMSIZE + 4096)
        base = (ctypes.addressof(self.ram) + 4095) & ~4095
        self.base = base
        self.memfn = MEMFN(lambda a, n: base + a - RAM if RAM <= a and a + n <= RAM + RAMSIZE else (self.rom_at(a, n)))
        number, config, configh = CONFIG[chip]
        s.pgx_sim_reset(number, self.memfn)
        u = self.u = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        u.ctl_set_cpu_model(UC_CPU_ARM_MAX)
        self.rom = ctypes.create_string_buffer((4 << 20) + 4096)
        self.rombase = (ctypes.addressof(self.rom) + 4095) & ~4095
        u.mem_map_ptr(0x08000000, 4 << 20, UC_PROT_ALL, self.rombase)
        u.mem_map_ptr(RAM, RAMSIZE, UC_PROT_ALL, base)
        u.mem_map(0x30000000, 1 << 20)
        u.mem_map(GPU, 0x1000)
        for p in self.f.iter_segments():
            if p['p_type'] == 'PT_LOAD' and p['p_filesz']: u.mem_write(p['p_vaddr'], p.data())
        u.reg_write(UC_ARM_REG_C1_C0_2, u.reg_read(UC_ARM_REG_C1_C0_2) | 0xf << 20)
        u.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
        self.id = {0x1ec: 0x86362000, 0x1f0: config, 0x1f4: configh}
        self.log = []
        u.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, self.io, begin=GPU, end=GPU + 0xfff)
    def rom_at(self, a, n):
        return self.rombase + a - 0x08000000 if 0x08000000 <= a and a + n <= 0x08000000 + (4 << 20) else None
    def io(self, u, kind, a, n, v, _):
        r = a & 0xfff
        if kind == UC_MEM_WRITE:
            self.log.append((r, v & 0xffffffff))
            self.sim.pgx_sim_write(r, v & 0xffffffff)
        else: u.mem_write(a, struct.pack('<I', self.id.get(r, self.sim.pgx_sim_read(r) & 0xffffffff)))
    def call(self, name, *a, fl=(), limit=2_000_000_000):
        u = self.u
        sp = 0x300ff000 - 8 * ((len(a) + 1) // 2)
        u.reg_write(UC_ARM_REG_SP, sp)
        for i, x in enumerate(a):
            if i < 4: u.reg_write(UC_ARM_REG_R0 + i, x & 0xffffffff)
            else: u.mem_write(sp + 4 * (i - 4), struct.pack('<I', x & 0xffffffff))
        for i, x in enumerate(fl): u.reg_write(UC_ARM_REG_S0 + i, struct.unpack('<I', struct.pack('<f', x))[0])
        u.reg_write(UC_ARM_REG_LR, 0x30000001)
        u.emu_start((name if isinstance(name, int) else self.sym[name]) | 1, 0x30000000, count=limit)
        if u.reg_read(UC_ARM_REG_PC) & ~1 != 0x30000000: raise RuntimeError('%s does not return, pc %x' % (name, u.reg_read(UC_ARM_REG_PC)))
        return u.reg_read(UC_ARM_REG_R0)
    def fret(self): return struct.unpack('<f', struct.pack('<I', self.u.reg_read(UC_ARM_REG_S0)))[0]
    def words(self, a, n=1): return struct.unpack('<%dI' % n, self.u.mem_read(a, 4 * n))
    def cases(self):
        r, a = [], self.sym['test_cases']
        while True:
            n, f, t = self.words(a, 3)
            if not n: return r
            r.append((bytes(self.u.mem_read(n, 40)).split(b'\0')[0].decode(), struct.unpack('<i', struct.pack('<I', t))[0]))
            a += 12
    def stats(self): return self.sim.pgx_sim_get_stats().contents
    def picture(self, i):
        s = self.stats(); before = s.errors, s.list_words, s.pixels, s.words
        self.call('t_run', i)
        s = self.stats(); text = s.text.decode('latin1');
        d = [s.errors - before[0], s.list_words - before[1], s.pixels - before[2], s.words - before[3]]
        s.text = b''
        return bytes(self.u.mem_read(self.sym['test_mem'], W * W * 4)), d, text

def png(path, w, h, rgb):
    raw = b''.join(b'\0' + rgb[3 * w * y:3 * w * (y + 1)] for y in range(h))
    ch = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + ch(b'IDAT', zlib.compress(raw)) + ch(b'IEND', b''))

def load(path):                                                 # only files written by png()
    data, at, packed = open(path, 'rb').read(), 8, b''
    while at < len(data):
        n, kind = struct.unpack('>I4s', data[at:at + 8])
        if kind == b'IDAT': packed += data[at + 8:at + 8 + n]
        at += 12 + n
    raw = zlib.decompress(packed)
    return b''.join(raw[y * (3 * W + 1) + 1:(y + 1) * (3 * W + 1)] for y in range(W))

def distance(P, Q): return [max(abs(P[k] - Q[k]), abs(P[k + 1] - Q[k + 1]), abs(P[k + 2] - Q[k + 2])) for k in range(0, len(P), 3)]

def rgb(p): return b''.join(p[i:i + 3] for i in range(0, len(p), 4))

def alpha_differs(p, q, tol): return [abs(p[i] - q[i]) > tol for i in range(3, len(p), 4)]

def errors(m, prefix):                                          # of the library, which forgets them
    found = []
    for name in prefix + 'get_error', prefix + 'vg_get_error':
        try: found.append(m.call(name) if name in m.sym else 0)
        except UcError: found.append(0)                         # the vendor's function crashes before nema_vg_init()
    if 'test_vg_error' in m.sym:                                # the test program has asked already
        found[1] |= m.words(m.sym['test_vg_error'])[0]
        m.u.mem_write(m.sym['test_vg_error'], bytes(4))
    return tuple(found)

if __name__ == '__main__':
    mine, vendor, chip, sheet = arguments(__doc__, 4, alone=True)[:4]
    update = os.environ.get('UPDATE') == '1'
    sums_path = os.path.join(HERE, 'reference', chip + '.txt')
    sums = dict(line.split(maxsplit=1) for line in open(sums_path)) if os.path.exists(sums_path) else {}
    sim = os.path.join(HERE, '..', 'build', 'pgx_sim.dll')
    a = Machine(mine, chip, sim); b = Machine(vendor, chip, sim) if vendor != '-' else None
    for m in (a, b):
        if m and m.call('t_init'): sys.exit('t_init failed: %x' % m.call('nema_get_error' if m is b else 'pgx_get_error'))
    unknown = set(sys.argv[5:]) - {name for name, _ in a.cases()}
    if unknown: sys.exit('no such picture: ' + ' '.join(sorted(unknown)))
    rows, bad, total = [], 0, [[0] * 3, [0] * 3]
    for i, (name, tol) in enumerate(a.cases()):
        if len(sys.argv) > 5 and name not in sys.argv[5:]: continue
        p, s, t = a.picture(i)
        found = errors(a, 'pgx_')
        q, r, e = b.picture(i) if b and tol > -2 else (p, s, '')       # -2: the vendor's function crashes, -3: there is none
        expected = errors(b, 'nema_') if b and tol > -2 else found
        P, Q = rgb(p), rgb(q)
        d = distance(P, Q)
        over = sum(x > abs(tol) or y for x, y in zip(d, alpha_differs(p, q, abs(tol))))
        ok = s[0] == 0 and (tol < 0 or over <= (0 if tol == 0 else len(d) // 100))
        if tol < 0:
            path = os.path.join(HERE, 'reference', '%s_%s.png' % (chip, name))
            if update: png(path, W, W, P)
            elif not os.path.exists(path): ok = False
            else: ok = ok and not any(distance(P, load(path)))
        now = '%08x %x %x\n' % (zlib.crc32(p), *found)
        if update: sums[name] = now
        elif (tol < 0 or not b) and sums.get(name) != now: ok = False
        bad += not ok
        for k in range(3): total[0][k] += s[k + 1]; total[1][k] += r[k + 1]
        note = '' if ok and tol >= 0 else '  own reference' if ok else '  FAILED'
        print('%-18s max %3d  over tolerance %5d  mean %6.2f  list words %5d / %5d  pixels %6d / %6d%s' % (name, max(d), over, sum(d) / len(d), s[1], r[1], s[2], r[2], note))
        if b and r[0]: print('   simulator, vendor library:', e.split('\n')[0])
        if s[0]: print('   simulator:', t.replace('\n', '\n   '))
        if found != expected:
            print('   errors %x, vector graphics %x; the vendor library: %x, %x' % (*found, *expected))
            if tol >= 0: bad += ok
        rows.append((P, Q, b''.join(bytes([min(255, 4 * x)]) * 3 for x in d)))
    print('list words %d / %d, pixels %d / %d, program words %d / %d' % tuple(x for k in range(3) for x in (total[0][k], total[1][k])))
    print('%d pictures, %d failed' % (len(rows), bad))
    if update: open(sums_path, 'w', newline='\n').writelines('%s %s' % x for x in sorted(sums.items()))
    cols = 5; cw, chh = 3 * W + 8, W + 6; n = (len(rows) + cols - 1) // cols
    img = bytearray(b'\x60' * (cols * cw * n * chh * 3))
    for i, r in enumerate(rows):
        for j, x in enumerate(r):
            for y in range(W):
                o = 3 * ((i // cols * chh + y) * cols * cw + i % cols * cw + j * W)
                img[o:o + 3 * W] = x[3 * W * y:3 * W * (y + 1)]
    png(sheet, cols * cw, n * chh, bytes(img))
    sys.exit(bad != 0)
