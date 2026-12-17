"""Read and write the memory of the running test copy's nfs5.exe.

  gamemem.py r <place>[:count][:type] ...     read; type u32 (default) i32 u8 i8 u16 f32 str
  gamemem.py w <place> <value>[:type]         write one value
  gamemem.py watch <seconds> <place>[:type] ...   print the places once a second

A place is a hex address or a chain: [627E80]+da8 is the dword at 0x627E80 plus 0xDA8 (brackets nest).
Only the test copy: a nfs5.exe started from another folder is refused (the play copy is never touched).
"""
import ctypes, struct, subprocess, sys, time
from pathlib import Path
from paths import GAME

TESTGAME = GAME / 'nfs5.exe'
K = ctypes.windll.kernel32
FMT = {'u32': '<I', 'i32': '<i', 'u8': '<B', 'i8': '<b', 'u16': '<H', 'f32': '<f'}


class Game:
    def __init__(self, pid=None):
        """The running test copy (found by name), or the process `pid` the caller started itself."""
        if pid is None:
            out = subprocess.check_output(['powershell', '-NoProfile', '-Command',
                                           "Get-Process nfs5 -ErrorAction SilentlyContinue | ForEach-Object { \"$($_.Id)|$($_.Path)\" }"]).decode(errors='replace').split()
            if not out:
                raise SystemExit('nfs5 is not running')
            pid, path = out[0].split('|', 1)
            if Path(path).resolve() != TESTGAME.resolve():
                raise SystemExit(f'refused: {path} is not the test copy')
        self.pid = int(pid)
        self.h = K.OpenProcess(0x0010 | 0x0020 | 0x0008 | 0x0400, False, self.pid)
        if not self.h:
            raise SystemExit('OpenProcess failed')

    def alive(self):
        code = ctypes.c_ulong()
        return bool(K.GetExitCodeProcess(self.h, ctypes.byref(code))) and code.value == 259

    def read(self, addr, n):
        buf = ctypes.create_string_buffer(n)
        got = ctypes.c_size_t()
        if not K.ReadProcessMemory(self.h, ctypes.c_void_p(addr), buf, n, ctypes.byref(got)) or got.value != n:
            raise OSError(f'read {addr:08X}+{n} failed')
        return buf.raw

    def write(self, addr, data):
        got = ctypes.c_size_t()
        if not K.WriteProcessMemory(self.h, ctypes.c_void_p(addr), data, len(data), ctypes.byref(got)) or got.value != len(data):
            raise OSError(f'write {addr:08X} failed')

    def u32(self, addr):
        return struct.unpack('<I', self.read(addr, 4))[0]

    def place(self, text):
        """'627E80', '[627E80]+da8', '[[60CA3C]]+18' -> address"""
        text = text.replace(' ', '')
        pos = 0

        def term():
            nonlocal pos
            if text[pos] == '[':
                pos += 1
                a = expr()
                assert text[pos] == ']', text
                pos += 1
                return self.u32(a)
            start = pos
            while pos < len(text) and text[pos] in '0123456789abcdefABCDEFxX':
                pos += 1
            return int(text[start:pos], 16)

        def expr():
            nonlocal pos
            a = term()
            while pos < len(text) and text[pos] in '+-':
                sign = 1 if text[pos] == '+' else -1
                pos += 1
                a += sign * term()
            return a

        a = expr()
        assert pos == len(text), text
        return a

    def get(self, spec):
        parts = spec.split(':')
        addr = self.place(parts[0])
        count, kind = 1, 'u32'
        for p in parts[1:]:
            if p.isdigit():
                count = int(p)
            else:
                kind = p
        if kind == 'str':
            raw = self.read(addr, count if count > 1 else 64)
            return addr, raw.split(b'\0')[0].decode('latin1')
        size = struct.calcsize(FMT[kind])
        raw = self.read(addr, size * count)
        return addr, [struct.unpack_from(FMT[kind], raw, i * size)[0] for i in range(count)]


def show(v):
    if isinstance(v, str):
        return repr(v)
    return ' '.join(f'{x:.4f}' if isinstance(x, float) else str(x) for x in v)


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    g = Game()
    act = sys.argv[1]
    if act == 'r':
        for spec in sys.argv[2:]:
            try:
                addr, v = g.get(spec)
                print(f'{spec} @{addr:08X} = {show(v)}')
            except (OSError, AssertionError) as e:
                print(f'{spec}: {e}')
    elif act == 'w':
        value, _, kind = sys.argv[3].partition(':')
        kind = kind or 'u32'
        addr = g.place(sys.argv[2])
        g.write(addr, struct.pack(FMT[kind], float(value) if kind == 'f32' else int(value, 0)))
        print(f'{sys.argv[2]} @{addr:08X} <- {value}')
    elif act == 'watch':
        for _ in range(int(sys.argv[2])):
            row = []
            for spec in sys.argv[3:]:
                try:
                    row.append(show(g.get(spec)[1]))
                except (OSError, AssertionError):
                    row.append('?')
            print(' | '.join(row), flush=True)
            time.sleep(1)


if __name__ == '__main__':
    main()
