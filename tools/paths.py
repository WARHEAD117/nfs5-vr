"""Where this checkout finds its compiler and the game copy it builds for and tests on.

The folder the checkout lies in is the work folder:
  <work>/<this checkout>
  <work>/toolchain/zig/zig.exe   zig 0.15.2          (or the environment variable NFS5VR_ZIG, or zig on the PATH)
  <work>/testgame                a copy of the game  (or the environment variable NFS5VR_GAME)
"""
import os
import shutil
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT.parent
GAME = Path(os.environ.get('NFS5VR_GAME') or WORK / 'testgame')
CAR_MODEL = str(GAME / 'GameData' / 'CarModel')


def _zig():
    own = WORK / 'toolchain' / 'zig' / 'zig.exe'
    return Path(os.environ.get('NFS5VR_ZIG') or (own if own.exists() else shutil.which('zig') or own))


ZIG = _zig()
