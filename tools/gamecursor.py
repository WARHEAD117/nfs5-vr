"""The game's own cursor in a race or replay (the replay bar, the pause menu): put it somewhere and click.

  gamecursor.py where                 the cursor: device position (window pixels), the limits, the race UI's copy
  gamecursor.py to <x> <y>            move it to device position x, y
  gamecursor.py click <x> <y>         move it there and press the left button
  gamecursor.py hud <x> <y> [click]   the same with a position in the observer's snapshot of the HUD layer (hud.rgba)

In a race the game's cursor follows the mouse's motion, not the desktop position: the cursor is steered by relative
mouse moves until the game's own position (0x69E07C / 0x69E080, clamped to 0x69E08C..0x69E070 / 0x69E090..0x69E074)
says it is there. Input goes only into the test copy: every move and click is refused unless its window is in front.
"""
import ctypes
import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gamemem  # noqa: E402

U = ctypes.windll.user32
POS_X, POS_Y, MIN_X, MAX_X, MIN_Y, MAX_Y = 0x69E07C, 0x69E080, 0x69E08C, 0x69E070, 0x69E090, 0x69E074
UI_X, UI_Y = 0x60CA80, 0x60CA84


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [('dx', ctypes.c_long), ('dy', ctypes.c_long), ('mouseData', ctypes.c_ulong), ('dwFlags', ctypes.c_ulong),
                ('time', ctypes.c_ulong), ('dwExtraInfo', ctypes.c_void_p)]


class INPUT(ctypes.Structure):
    class _U(ctypes.Union):
        _fields_ = [('mi', MOUSEINPUT), ('pad', ctypes.c_byte * 32)]
    _anonymous_ = ('u',)
    _fields_ = [('type', ctypes.c_ulong), ('u', _U)]


class NotInFront(RuntimeError):
    pass


def in_front(pid):
    owner = ctypes.c_ulong()
    U.GetWindowThreadProcessId(U.GetForegroundWindow(), ctypes.byref(owner))
    return owner.value == pid


def send(pid, dx, dy, flags):
    """One mouse input, only when the game's window is the one in front. A button release always goes out: a button
    pressed into the game must come up again, also when that press closed the game's window."""
    if flags != 0x0004 and not in_front(pid):
        raise NotInFront('refused: the game is not in front')
    i = INPUT()
    i.type = 0
    i.mi = MOUSEINPUT(dx, dy, 0, flags, 0, None)
    U.SendInput(1, ctypes.byref(i), ctypes.sizeof(INPUT))


def where(game):
    x, y, lx, hx, ly, hy, ux, uy = (struct.unpack('<i', game.read(a, 4))[0] for a in (POS_X, POS_Y, MIN_X, MAX_X, MIN_Y, MAX_Y, UI_X, UI_Y))
    return {'x': x, 'y': y, 'limits': (lx, ly, hx, hy), 'ui': (ux, uy)}


def to(game, x, y, tolerance=2, tries=120):
    """Steer the game's cursor to device position (x, y); True when its own position says it arrived.
    The game takes the mouse once a frame and the pointer's speed setting stretches a move, so each step goes half of
    what is left (at most 30 pixels) and the next one waits until the game's position has answered."""
    for _ in range(tries):
        w = where(game)
        dx, dy = x - w['x'], y - w['y']
        if abs(dx) <= tolerance and abs(dy) <= tolerance:
            return True

        def step(d):
            return 0 if d == 0 else max(-30, min(30, int(d / 2) or (1 if d > 0 else -1)))
        send(game.pid, step(dx), step(dy), 0x0001)
        for _ in range(10):   # until the game has taken the move (or 0.2 s: at a limit it does not change)
            time.sleep(.02)
            n = where(game)
            if (n['x'], n['y']) != (w['x'], w['y']):
                time.sleep(.02)
                break
    return False


def click(game, x, y):
    if not to(game, x, y):
        return False
    time.sleep(.15)
    send(game.pid, 0, 0, 0x0002)
    time.sleep(.09)
    send(game.pid, 0, 0, 0x0004)
    return True


def hud_to_device(game, hx, hy, hud=(768, 576)):
    """A position in the observer's HUD layer picture (hud.rgba) -> the game's device position. The layer shows the
    whole window width, at one scale, centred in its height (a 16:9 window in the 4:3 layer: bands above and below)."""
    _, _, w, h = where(game)['limits']
    k = w / hud[0]
    return round(hx * k), round((hy - (hud[1] - h / k) / 2) * k)


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    game = gamemem.Game()
    what = sys.argv[1]
    if what == 'where':
        print(where(game))
        return 0
    x, y = float(sys.argv[2]), float(sys.argv[3])
    press = what == 'click' or (what == 'hud' and 'click' in sys.argv[4:])
    if what == 'hud':
        x, y = hud_to_device(game, x, y)
    ok = click(game, round(x), round(y)) if press else to(game, round(x), round(y))
    print(('clicked' if press else 'moved') if ok else 'did not arrive', where(game))
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
