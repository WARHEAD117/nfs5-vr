"""Once per game copy, before the first build: the car models at their finest detail, and the tables the build includes.

usage: python prepare_game.py [game folder] [--tables-only]
       (game folder: default <work>/testgame or the environment variable NFS5VR_GAME, see paths.py)

Nothing taken from the game's files is part of this repository. What the code needs to know about the cars (where the
mirror glasses, the dials, the driver's eyes and hands are) is read here from your own copy of the game:
  1. GameData/CarModel/*.crp   the originals go to GameData/CarModel.orig, the cars are rewritten with their finest
                               detail level in the race (carmodel_hilod.py). A copy already converted is left as it is.
  2. the tables below          generated C++ headers; .gitignore keeps them out of the repository. Do not publish them, nor
                               programs built with them.
  3. native_font_fixture.h     two functions of nfs5.exe the HUD test runs against (desktop_hud/hud_test.c)
--tables-only leaves the game folder untouched (2 and 3 only).
"""
import hashlib
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
from paths import GAME, ROOT  # noqa: E402

EXE_SHA = 'c318af393d4c2b7071a820ca3d69e956bbd94769b6e5c2e3e49f498ecbc94906'   # nfs5.exe, file version 2019.06.21.027
TABLES = {  # generator: what it writes
    'hand_table': ['backend/driver/src/hand_table.hpp'],
    'dash_gauges_table': ['backend/driver/src/dash_gauges_table.hpp', 'backend/dash_gauges_fixture.hpp'],
    'mirror_glass_table': ['backend/driver/src/mirror_glass_table.hpp'],
    'eye_points_table': ['integration/eye_points_table.hpp'],
    'mirror_points_table': ['integration/mirror_points_table.hpp'],
    'dash_points_table': ['integration/dash_points_table.hpp'],
    'side_mirror_table': ['integration/side_mirrors.hpp'],
}


def convert_cars(game):
    import carmodel_hilod
    cars = game / 'GameData' / 'CarModel'; orig = game / 'GameData' / 'CarModel.orig'
    with tempfile.TemporaryDirectory() as tmp:
        quiet, sys.stdout = sys.stdout, open(os.devnull, 'w')
        try: total = carmodel_hilod.convert(str(orig if orig.exists() else cars), tmp)
        finally: sys.stdout = quiet
        if not orig.exists():
            if not total.get('articles'): return 'car models: converted already'
            orig.mkdir()
            for f in cars.glob('*.crp'): shutil.copy2(f, orig / f.name)
        for f in Path(tmp).glob('*.crp'): shutil.copyfile(f, cars / f.name)
    return f'car models: {total["articles"]} parts at their finest detail; the originals are in {orig}'


def font_fixture(exe):
    raw = exe.read_bytes(); nt = struct.unpack_from('<I', raw, 0x3C)[0]
    count, opt = struct.unpack_from('<H', raw, nt + 6)[0], struct.unpack_from('<H', raw, nt + 20)[0]

    def at(va, n):
        for i in range(count):
            size, rva, rsize, off = struct.unpack_from('<4I', raw, nt + 24 + opt + 40 * i + 8)
            if rva <= va - 0x400000 < rva + max(size, rsize): return raw[off + va - 0x400000 - rva:][:n]
        raise SystemExit(f'{va:#x} is not in {exe}')
    lines = ['/* Executed only by the offline fixture; exact native font setter and dispatch. */']
    for i, (va, n) in enumerate(((0x536CE0, 0x2A), (0x53E890, 0x128))):
        lines.append('static const unsigned char nativeFont%d[]={%s};' % (i, ','.join(hex(x) for x in at(va, n))))
    (ROOT / 'desktop_hud' / 'native_font_fixture.h').write_text('\n'.join(lines) + '\n', encoding='utf-8')


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    game = Path(args[0]).resolve() if args else GAME
    exe = game / 'nfs5.exe'
    if not exe.exists(): raise SystemExit(f'no nfs5.exe in {game}')
    if hashlib.sha256(exe.read_bytes()).hexdigest() != EXE_SHA:
        raise SystemExit(f'{exe} is another version of the game: this mod only works with file version 2019.06.21.027 (SHA-256 {EXE_SHA})')
    if '--tables-only' not in sys.argv: print(convert_cars(game), flush=True)
    env = dict(os.environ, NFS5VR_GAME=str(game), PYTHONDONTWRITEBYTECODE='1')
    for tool, outputs in TABLES.items():
        r = subprocess.run([sys.executable, str(TOOLS / f'{tool}.py'), str(game / 'GameData' / 'CarModel'), *(str(ROOT / o) for o in outputs)],
                           env=env, capture_output=True, text=True, errors='replace')
        if r.returncode: raise SystemExit(f'{tool} failed:\n{r.stdout[-2000:]}{r.stderr[-4000:]}')
        print('wrote', ', '.join(outputs), flush=True)
    font_fixture(exe); print('wrote desktop_hud/native_font_fixture.h')


if __name__ == '__main__':
    main()
