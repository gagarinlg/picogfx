# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Malte Langermann
"""Access to a board through its ST-LINK with ST's GDB server. The processor is halted after the reset; only RAM and registers are written.

STM32CUBEIDE names the directory of STM32CubeIDE; without it the newest one in C:/ST is taken."""
import atexit, glob, os, re, subprocess, tempfile, time


def tool(pattern):
    ide = os.environ.get('STM32CUBEIDE') or (sorted(glob.glob('C:/ST/STM32CubeIDE_*/STM32CubeIDE')) or [''])[-1]
    f = sorted(glob.glob(ide + '/plugins/*' + pattern))
    if not f: raise RuntimeError('not found: %s in %s; set STM32CUBEIDE' % (pattern, ide or 'C:/ST'))
    return f


class Board:
    def __init__(s, chip):
        u5, port = chip == 'u5g9', 61299 if chip == 'u5g9' else 61399
        # the oldest version that knows the chip: newer ones insist on a firmware update of the ST-LINK
        server, cli = (tool(p)[0 if u5 else -1] for p in ('stlink-gdb-server.win32_*/tools/bin/ST-LINK_gdbserver.exe', 'cubeprogrammer.win32_*/tools/bin/STM32_Programmer_CLI.exe'))
        o = subprocess.run([cli, '-l', 'st-link'], capture_output=True, text=True, errors='replace').stdout
        sn = [a for a, b in zip(re.findall(r'ST-LINK SN\s*:\s*(\w+)', o), re.findall(r'Board Name\s*:\s*(\S+)', o)) if chip.upper() in b]
        if not sn: raise RuntimeError('no board with %s found' % chip.upper())
        s.dir = tempfile.mkdtemp(prefix='pgx_').replace('\\', '/')
        s.gdb, s.n, s.log = None, 0, open(s.dir + '/server.log', 'w')
        s.server = subprocess.Popen([server, '-p', str(port), '-d', '-i', sn[0], '-m', '0' if u5 else '1', '-cp', os.path.dirname(cli), '-k'], stdout=s.log, stderr=s.log, stdin=subprocess.DEVNULL)
        atexit.register(s.close)
        t = time.time()
        while 'Waiting for debugger' not in open(s.dir + '/server.log').read():
            if s.server.poll() is not None or time.time() - t > 20: raise RuntimeError(open(s.dir + '/server.log').read()[-800:])
            time.sleep(.2)
        s.gdb = subprocess.Popen([tool('gnu-tools-for-stm32*/tools/bin/arm-none-eabi-gdb.exe')[-1], '-q', '-nx'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
        s.cmd('set confirm off', 'set pagination off', 'set architecture ' + ('armv8-m.main' if u5 else 'armv7e-m'), 'set mem inaccessible-by-default off', 'target remote localhost:%d' % port)
        s.cmd('monitor reset')

    def run(s, seconds):
        """lets the program in the flash run for a while"""
        s.gdb.stdin.write('continue &\n'); s.gdb.stdin.flush(); time.sleep(seconds); s.cmd('interrupt'); time.sleep(.5)

    def cmd(s, *c):
        s.n += 1; mark = '@@%d@@' % s.n; o = ''
        s.gdb.stdin.write('\n'.join(c) + '\necho %s\\n\n' % mark); s.gdb.stdin.flush()
        while True:
            line = s.gdb.stdout.readline()
            if not line: raise RuntimeError('gdb has ended: ' + o[-500:])
            if mark in line: break
            o += line
        if re.search(r'Cannot access|rror|not being run|Remote (connection|communication)', o): raise RuntimeError(o[-600:])
        return o.replace('(gdb) ', '')

    def words(s, a, n=1): return [int(x, 16) for x in re.findall(r'(?<=\s)0x[0-9a-f]{8}\b(?!:)', s.cmd('x/%dxw %#x' % (n, a)).replace('>:', '>:\t'))][-n:]

    def put(s, a, data):
        with open(s.dir + '/in.bin', 'wb') as f: f.write(data)
        s.cmd('restore %s/in.bin binary %#x' % (s.dir, a))

    def get(s, a, n):
        s.cmd('dump binary memory %s/out.bin %#x %#x' % (s.dir, a, a + n))
        with open(s.dir + '/out.bin', 'rb') as f: return f.read()

    def close(s):
        # GDB signs off, then the server ends by itself. Ending the server by force would hang the ST-LINK.
        try:
            if s.gdb and s.gdb.poll() is None: s.gdb.stdin.write('disconnect\nquit\n'); s.gdb.stdin.flush(); s.gdb.wait(5)
        except Exception: pass
        try: s.server.wait(8)
        except Exception: pass
        for p in (s.gdb, s.server):
            if p and p.poll() is None: p.terminate()
        s.log.close()
