# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Lets each allocation of memory fail once: what the functions return then, the errors they leave, and that drawing goes on.

    python test/no_memory.py ELF_PICOGFX ELF_VENDOR h7s7|u5g9"""
import sys
from compare import arguments
from unicorn import UC_HOOK_CODE, UcError
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0
from search import functions, play
from api import Fresh

LIST = 0x5e00
PATH = [['memory', 0x4000, 'B', 1, 2, 2, 0], ['memory', 0x4100, 'f', 10., 10., 90., 20., 50., 100.], ['vg_path_set_shape', 'path', 4, '@%d' % 0x4000, 6, '@%d' % 0x4100], ['vg_draw_path', 'path', 'paint']]
LATER = [['set_clip', 0, 0, 128, 128], ['set_blend_fill', 1], ['fill_rect', 90, 5, 30, 20, 0xff4020ff], ['vg_draw_circle', 90., 90., 20., 0, 'paint'], *PATH]
CASES = {
    'path': [['vg_path_create']], 'paint': [['vg_paint_create']], 'gradient': [['vg_grad_create']],
    'font': [['vg_bind_font', 'vfont'], ['vg_generate_raster_font', 20, 0]], 'font in a pool': [['vg_bind_font', 'vfont2'], ['vg_generate_raster_font', 40, 1]],
    'list': [['cl_create', '@%d' % LIST]], 'sized list': [['cl_create_sized', '@%d' % LIST, 4096]],
    'list in use': [['cl_create', '@%d' % LIST], ['cl_bind', '@%d' % LIST], ['fill_rect', 3, 50, 20, 9, 0xff40ff40], ['cl_unbind']],
    'growing list': [['cl_create_sized', '@%d' % LIST, -256], ['cl_bind', '@%d' % LIST], *[['fill_rect', 3 * i, 50, 2, 9, 0xff40ff40] for i in range(40)], ['cl_unbind']],
}

class Failing(Fresh):
    """the allocation with this number fails"""
    wanted, hooked = -1, False
    def start(self):
        """also before every sequence of calls; the hooks have to be there before the code runs for the first time"""
        for name in () if self.hooked else ('host_malloc', 'buffer_create', 'buffer_create_pool'):
            at = self.sym.get('pgx_' + name) or self.sym.get('nema_' + name)
            self.u.hook_add(UC_HOOK_CODE, self.allocation, 'buffer' in name, begin=at & ~1, end=at & ~1)
        self.hooked, self.fail, self.seen = True, -1, 0
        super().start()
        self.fail, self.seen = self.wanted, 0
    def allocation(self, u, at, size, buffer):
        self.seen += 1
        if self.seen != self.fail: return
        if buffer: self.u.mem_write(u.reg_read(UC_ARM_REG_R0), bytes(16))
        else: u.reg_write(UC_ARM_REG_R0, 0)
        u.reg_write(UC_ARM_REG_PC, u.reg_read(UC_ARM_REG_LR))

def main():
    own, vendor, chip = arguments(__doc__, 3)[:3]; bad = n = 0
    for name, steps in CASES.items():
        for k in range(1, 9):
            r, seen = [], []
            for m in (Failing(own, chip, True), Failing(vendor, chip, False)):
                table = functions(m); table.update({x: ('void', []) for x in ('cl_create', 'cl_create_sized', 'cl_bind', 'cl_unbind')}); m.wanted = k
                try: x = play(m, [*steps, *LATER], table); r.append((x[0], x[2]))
                except (UcError, RuntimeError) as e: r.append(str(e)[:60])
                seen.append(m.seen)
            if k > max(seen): break
            n += 1; same = r[0] == r[1]; bad += not same
            if same: print('%s, allocation %d: the same' % (name, k)); continue
            if isinstance(r[1], str) or isinstance(r[0], str): print('%s, allocation %d: %s, original %s' % (name, k, *[x if isinstance(x, str) else 'goes on' for x in r])); continue
            pixels = sum(r[0][1][i:i + 4] != r[1][1][i:i + 4] for i in range(0, 65536, 4))
            print('%s, allocation %d of %s: %d pixels, %s' % (name, k, seen, pixels, [(p, q[1:]) for p, q in zip(r[0][0], r[1][0]) if p != q][:3]))
    print('%d of %d different' % (bad, n))

if __name__ == '__main__': sys.exit(main())
