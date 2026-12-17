"""A whole race on the test copy with nobody at the controls.

The game is started straight into a race by its own configuration file (fe.txt with fe=0: no menus, no clicks) and its
own driver takes the player's car (car[0].aidrive = 1, the game's setting), so no keys, mouse moves or clicks are sent
at all - unless the run is to go through the menus as a player does (--menu, --leave, --quit-at, --again): then keys
and clicks go into the game's window only (refused when it is not the one in front). The run is followed through the game's memory (race state, camera, car, opponents) and the observer's status
file, screenshots are taken at the moments the game data names (fly-by, grid, start, an opponent close by, finish),
and the checks at the end read the logs the mod writes.

  race_test.py [--track coastal] [--reverse] [--mirror] [--weather N] [--time N] [--laps N] [--opponents N]
               [--car NAME] [--field NAME]      the player's car / the opponents' car, from the game's car table
                                                (FEData/Data/nfs5.car): the car's own name ('1956 550 A Spyder RS 1.5'),
                                                its menu name or its physics file name; --cars lists them
               [--set key=value ...]            any other line of the game's race configuration
               [--ini preview|enhanced|nfs5:Section:Key=Value ...]   a setting of NFS5VRPreview.ini / nfs5_enhanced.ini /
                                                nfs5.ini for this run only (put back afterwards), e.g.
                                                enhanced:Dx11:VrDashCheck=1 (the driver's log is copied to driver.log)
               [--background]                   the game on a hidden desktop of its own: nothing on the user's screen, no
                                                focus, no keys; pictures from the observer only (see background.py)
               [--mode 1]                       the headset mode itself, on SteamVR's virtual headset (virtual_headset.py
                                                start first; background only)
               [--mode 2|3] [--plain]           2 = VR eyes on the desktop (default), 3 = flat game; --plain: the game's
                                                own window picture instead of the eye picture
               [--yaw D --pitch D --head x,y,z] where the simulated head looks / sits; at 0, 0 the view is level, as in
                                                the headset ([Test] Head=1); --game-view keeps the game's own tilted
                                                cockpit view there instead
               [--looks 'yaw,pitch[,x,y,z];...']  head poses gone through while racing, one every --look-every seconds
                                                (default 6), a screenshot of each (yaw + left, pitch + up; x right, y up,
                                                z back, metres from the seat); a list that starts with a minus sign
                                                is written --looks=-20,0;...
               [--cameras N]                    after the looks: the game's "next camera" command N times, a shot of each
               [--snaps]                        with every look / camera shot also the observer's own snapshot of both
                                                eyes (snap_NN.png: left and right eye side by side, no desktop overlays)
               [--no-ai]                        the player's car is left to the controls
               [--menu [--menu-track ROW]]      the race is started through the menus, as a player starts it (single
                                                player > quick race > RACE, with clicks into the game window only); the
                                                game still drives. The track is the quick race list's row (0 = first),
                                                the other race settings are the profile's. After the finish: a shot
                                                every 2 s for --after seconds (what the game shows then)
               [--seconds N]                    stop N seconds after the start (0 = run to the finish, the default)
               [--after N]                      seconds of the replay the game shows after the finish (default 12)
               [--leave [bar|esc]]              then go on as a player does. The game follows a finished race with its
                                                replay and lays the race summary (the results) over it. bar (default):
                                                Space ('proceed') goes through its pages (results, track records) and
                                                closes it; the replay's control bar shows
                                                while the cursor is at the bottom of the picture: it is found in the
                                                observer's snapshot of the HUD layer, the game's own cursor is steered
                                                onto it (gamecursor.py) and clicked - the camera button (the game's
                                                camera choice must change), then eject (the race must be gone).
                                                esc: Esc at the summary leaves at once. With --menu the game is back in
                                                its menus and is closed there (exit > ok: it must close by itself, exit
                                                code 0); without menus (fe = 0) the game closes when the replay is left
               [--quit-at N]                    N seconds into the race leave it as a player does: Esc (the pause menu:
                                                the race clock must stand), quit..., exit to game menu - the menus' red
                                                buttons found in the HUD layer and clicked with the game's cursor; then
                                                the menus / the game closing as with --leave
               [--again N]                      with --menu: back in the menus RACE is clicked once more, the second
                                                race runs N seconds and is left through the pause menu, then exit > ok
               [--shot-every N] [--out DIR] [--keep]   --keep leaves the game running at the end
  race_test.py --tracks                         the game's track list (FEData/Data/nfs5.trk)
  race_test.py --cars                           the game's car list

Only the test copy (<work>/testgame). fe.txt is put back as it was when the run ends. A finished race may enter the
test copy's track records (its save data), as any race does.
"""
import argparse
import csv
import ctypes
import json
import os
import shutil
import statistics
import struct
import subprocess
import sys
import time
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
from paths import GAME, WORK  # noqa: E402
import gamemem  # noqa: E402
import gamecursor  # noqa: E402
import background  # noqa: E402

U = ctypes.windll.user32
NL = chr(13) + chr(10)

# Places in the game (see the notes in the observer): the player's car, the 64 Hz step counter, camera mode
# (14 = fly-by before the start, 1 = cockpit, 12 = TV camera after the finish), the replay variable, the race object's
# state (0/1 countdown, 3 racing), the race's car list.
CAR, STEP, CAMERA, REPLAY, IN_RACE, STATE = '[627E80]', '606AA0', '627F3C', '657424', '60C970', '[60CA3C]+c'
RACE_LIST, RACE_COUNT = 0x5E8B34, 0x658080
# The race object (gone in the menus), the replay bar's camera choice (its camera button steps it, 0..8).
RACE_OBJECT, REPLAY_CAMERA = '60CA3C', '60686C'


def tracks():
    """The game's own track table: (number, locale id, name)."""
    d = (GAME / 'FEData/Data/nfs5.trk').read_bytes()
    out = []
    for o in range(0, len(d) - 1191, 1192):
        number, locale = struct.unpack_from('<II', d, o)
        out.append((number, locale, d[o + 8:o + 28].split(b'\0')[0].decode('latin1')))
    return out


def car_table():
    """The game's car table (FEData/Data/nfs5.car, 1648-byte records, see tools/car_list.py for the layout): for every
    car the lines of the race configuration that name it. Offsets from the record's physics file name: menu name -175,
    multiplayer name -125, model file -50, AI file +100, sound +200, body style byte +271."""
    d = (GAME / 'FEData/Data/nfs5.car').read_bytes()
    sims = GAME / 'GameData/Simulation/CarData'

    def text(at):
        return d[at:d.index(b'\0', at)].decode('latin1')
    out = []
    for o in range(177, len(d) - 300, 1648):
        sim = text(o)
        f = sims / (sim + '.sim')
        if not sim.isalnum() or not f.exists():
            continue
        raw = f.read_bytes()
        out.append({'name': raw[:raw.index(b'\0')].decode('latin1').strip(), 'menu': text(o - 175), 'sim': sim,
                    'lines': {'filename': text(o - 50), 'specname': sim, 'aispecname': text(o + 100), 'soundname': text(o + 200),
                              'bodystyle': str(d[o + 271]), 'femultiplayercarname': text(o - 125)}})
    return out


def find_car(name):
    key = name.strip().lower()
    cars = car_table()
    hit = [c for c in cars if key in (c['name'].lower(), c['menu'].lower(), c['sim'].lower())] or \
          [c for c in cars if key in c['name'].lower() or key in c['menu'].lower()]
    if len({c['sim'] for c in hit}) == 1:   # one car listed more than once (its other model files): the first, the showroom's
        hit = hit[:1]
    if len(hit) != 1:
        raise SystemExit(f'car "{name}": {len(hit)} matches in the game\'s list' + (': ' + '; '.join(c['name'] for c in hit[:8]) if hit else ' (see --cars)'))
    return hit[0]


def set_ini(path, section, key, value):
    """One value of an INI file; the other lines stay (as tools/ini.ps1)."""
    lines = path.read_text(encoding='latin1').splitlines() if path.exists() else []
    inside, header, end = False, -1, -1
    for i, raw in enumerate(lines):
        t = raw.strip()
        if t.startswith('[') and t.endswith(']'):
            if inside:
                end = i
                break
            inside = t[1:-1].lower() == section.lower()
            if inside:
                header = i
            continue
        if inside and t.lower().startswith(key.lower()) and t[len(key):].lstrip().startswith('='):
            lines[i] = f'{key}={value}'
            path.write_text(NL.join(lines) + NL, encoding='latin1', newline='')
            return
    if header < 0:
        if lines and lines[-1].strip():
            lines.append('')
        lines += [f'[{section}]', f'{key}={value}']
    else:
        at = end if end >= 0 else len(lines)
        while at > header + 1 and not lines[at - 1].strip():
            at -= 1
        lines.insert(at, f'{key}={value}')
    path.write_text(NL.join(lines) + NL, encoding='latin1', newline='')


def del_ini(path, section, key):
    """The key's line taken out again (a setting the file did not have before the run)."""
    lines, inside = (path.read_text(encoding='latin1').splitlines() if path.exists() else []), False
    for i, raw in enumerate(lines):
        t = raw.strip()
        if t.startswith('[') and t.endswith(']'):
            inside = t[1:-1].lower() == section.lower()
        elif inside and t.lower().startswith(key.lower()) and t[len(key):].lstrip().startswith('='):
            del lines[i]
            path.write_text(NL.join(lines) + NL, encoding='latin1', newline='')
            return


def get_ini(path, section, key):
    inside = False
    for raw in (path.read_text(encoding='latin1').splitlines() if path.exists() else []):
        t = raw.strip()
        if t.startswith('[') and t.endswith(']'):
            inside = t[1:-1].lower() == section.lower()
        elif inside and t.lower().startswith(key.lower()) and t[len(key):].lstrip().startswith('='):
            return t.split('=', 1)[1].strip()
    return None


def fe_lines(text):
    return [l for l in text.replace('\0', '').replace(chr(13), '').split(chr(10)) if l.strip()]


def build_fe(template, settings):
    """The game's race configuration with `settings` (key -> value) put in: lines the template has are replaced,
    the others go on top."""
    left = {k.lower(): (k, v) for k, v in settings.items()}
    out = []
    for line in fe_lines(template):
        key = line.split('=', 1)[0].strip().lower()
        if key in left:
            k, v = left.pop(key)
            out.append(f'{k} = {v}')
        else:
            out.append(line)
    return NL.join([f'{k} = {v}' for k, v in left.values()] + out) + NL


def fe_value(lines, key):
    for line in lines:
        k, _, v = line.partition('=')
        if k.strip().lower() == key.lower():
            return v.strip()
    return None


class Watch:
    """The running game, read through its memory."""

    def __init__(self, pid):
        self.g = gamemem.Game(pid)

    def u32(self, place):
        try:
            return self.g.u32(self.g.place(place))
        except (OSError, AssertionError):
            return None

    def floats(self, place, n):
        try:
            return struct.unpack(f'<{n}f', self.g.read(self.g.place(place), 4 * n))
        except (OSError, AssertionError, struct.error):
            return None

    def sample(self):
        cam = self.u32(CAMERA)   # low word: the camera mode; high word: the place in the player's view list (camera key)
        s = {'car': self.u32('627E80') or 0, 'step': self.u32(STEP), 'cam': None if cam is None else cam & 0xFFFF, 'view': None if cam is None else cam >> 16,
             'replay': self.u32(REPLAY),
             'in_race': self.u32(IN_RACE), 'race_object': self.u32(RACE_OBJECT), 'state': None, 'pos': None, 'speed': None, 'ai': None, 'near': None}
        if s['car'] >= 0x10000:
            s['state'] = self.u32(STATE)
            s['pos'] = self.floats(CAR + '+330', 3)
            v = self.floats(CAR + '+35c', 1)
            s['speed'] = v[0] if v else None
            s['ai'] = self.u32(CAR + '+da8')
            s['near'] = self.nearest(s['car'], s['pos'])
        return s

    def nearest(self, car, pos):
        """Distance from the player's car to the nearest other car of the race (centres, metres)."""
        try:
            n = self.g.u32(RACE_COUNT)
            if not pos or not 0 < n <= 32:
                return None
            cars = struct.unpack(f'<{n}I', self.g.read(RACE_LIST, 4 * n))
            best = None
            for c in cars:
                if c < 0x10000 or c == car:
                    continue
                p = struct.unpack('<3f', self.g.read(c + 0x330, 12))
                d = sum((a - b) ** 2 for a, b in zip(p, pos)) ** .5
                best = d if best is None or d < best else best
            return best
        except (OSError, struct.error):
            return None


def phase_of(s):
    """Where the run is, from the game's own state: after the finish the game goes into its replay of the race
    (replay variable 2 or 3, step counter back at 0, TV cameras)."""
    if s['car'] < 0x10000:
        return 'loading'
    if s['race_object'] == 0:   # no race: the menus after one (the replay variable stays), else a race being set up
        return 'menu' if s['replay'] in (2, 3) else 'loading'
    if s['replay'] in (2, 3):
        return 'replay'
    if s['cam'] == 14:
        return 'fly-by'
    if s['state'] == 3:
        return 'finished' if s['cam'] == 12 else 'racing'   # the TV camera takes over at the finish line
    return 'grid'


def game_in_front(pid):
    w = U.GetForegroundWindow()
    owner = ctypes.c_ulong()
    U.GetWindowThreadProcessId(w, ctypes.byref(owner))
    return owner.value == pid


def windows_on_top(limit=4):
    """The topmost visible windows, front first: (pid, class, rect) - what a screenshot is going to show."""
    out, w = [], U.GetTopWindow(None)
    name = ctypes.create_unicode_buffer(64)

    class RECT(ctypes.Structure):
        _fields_ = [('l', ctypes.c_long), ('t', ctypes.c_long), ('r', ctypes.c_long), ('b', ctypes.c_long)]
    while w and len(out) < limit:
        if U.IsWindowVisible(w) and not U.IsIconic(w):
            r, owner = RECT(), ctypes.c_ulong()
            U.GetWindowRect(w, ctypes.byref(r))
            U.GetWindowThreadProcessId(w, ctypes.byref(owner))
            U.GetClassNameW(w, name, 64)
            if r.r - r.l > 200 and r.b - r.t > 200:
                out.append((owner.value, name.value, (r.l, r.t, r.r, r.b)))
        w = U.GetWindow(w, 2)
    return out


def shot(path, width=1280):
    from PIL import ImageGrab
    im = ImageGrab.grab()
    im.resize((width, im.height * width // im.width)).save(path)


def flash_scan(path):
    """The red flash test of the consumer's own catcher over probe.bin (24 bytes per flip)."""
    d = path.read_bytes()
    n = len(d) // 24
    rec = [struct.unpack_from('<IIBB3B9B2x', d, i * 24) for i in range(n)]
    hits = []
    for e in (0, 1):
        r = [x[7 + 3 * e] for x in rec]
        g = [x[8 + 3 * e] for x in rec]
        for i in range(8, n - 2):
            dr = r[i] - statistics.median(r[i - 8:i])
            dg = g[i] - statistics.median(g[i - 8:i])
            if dr >= 20 and r[i] - r[i + 1] >= 15 and r[i] - r[i + 2] >= 15 and dg <= dr / 2:
                hits.append(rec[i][0])
    return n, sorted(set(hits))


def eye_snaps(run, out):
    """The observer's snapshots of a run (preview_owner_*: eye_0.rgba, eye_1.rgba) as snap_NN.png, eyes side by side."""
    from PIL import Image
    n = 0
    for folder in sorted(run.glob('preview_owner_*'), key=lambda f: f.stat().st_mtime):
        try:
            info = json.loads((folder / 'snapshot.json').read_text())
            eyes = [Image.frombytes('RGBA', (e['width'], e['height']), (folder / f'eye_{i}.rgba').read_bytes()).convert('RGB')
                    for i, e in enumerate(info['eyes'])]
        except (OSError, ValueError, KeyError):
            continue
        both = Image.new('RGB', (sum(e.width for e in eyes) + 8, max(e.height for e in eyes)))
        x = 0
        for e in eyes:
            both.paste(e, (x, 0))
            x += e.width + 8
        both.save(out / f'snap_{n:02d}.png')
        n += 1
    return n


def game_picture(command, timeout=4):
    """The game's own finished frame (its menus, the flat game) as the render driver has it, wherever the window is."""
    from PIL import Image
    number = int(time.time() * 10) % 1000000   # exact as a float
    path = GAME / 'VRLogs' / f'screen_{number}.rgba'
    command(f'set screen {number}')
    end = time.time() + timeout
    while time.time() < end:
        time.sleep(.1)
        if path.exists():
            raw = path.read_bytes()
            path.unlink()
            w, h, form = struct.unpack_from('<3I', raw)
            im = Image.frombytes('RGB', (w, h), raw[12:], 'raw', 'BGRX' if form in (87, 88, 90, 91) else 'RGBX')
            return im
    return None


def hud_snapshot(run, command, timeout=5):
    """The HUD layer as the observer has it now (its snapshot's hud.rgba): the game's 2D drawing in a race or replay,
    which the eye picture on the desktop does not show. RGBA picture or None."""
    from PIL import Image
    before = set(run.glob('preview_owner_*'))
    command('snap')
    end = time.time() + timeout
    while time.time() < end:
        time.sleep(.25)
        for folder in set(run.glob('preview_owner_*')) - before:
            try:
                info = json.loads((folder / 'snapshot.json').read_text())
                raw = (folder / 'hud.rgba').read_bytes()
                size = (info['hudWidth'], info['hudHeight'])
                if info.get('hudRendered') and len(raw) == size[0] * size[1] * 4:
                    return Image.frombytes('RGBA', size, raw)
            except (OSError, ValueError, KeyError):
                pass   # still being written
    return None


def race_button_lit(path):
    """The menus' RACE button in a screen shot: lit (yellow) on a screen a race starts from (quick race), dim on the
    others (main menu, a dialog over the screen)."""
    import numpy as np
    from PIL import Image
    a = np.asarray(Image.open(path).convert('RGB')).astype(int)
    h, w = a.shape[:2]
    box = a[int(h * .955):int(h * .99), int(w * .51):int(w * .57)]
    return int(((box[..., 0] > 170) & (box[..., 1] > 130) & (box[..., 2] < 110)).sum()) > min(40, 12 * w * h / (640 * 480))


def menu_buttons(hud, flat=False):
    """The red buttons of a race menu (pause menu, its exit menu): centres, top to bottom. In the HUD layer picture
    nothing else is red; in the flat mode's screen picture the scene is behind the menu, so there only rows that are
    red across the middle of the picture count (the buttons sit centred, the longest words on them leave a third red)."""
    import numpy as np
    a = np.asarray(hud.convert('RGB')).astype(int)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    red = (r > 50) & (g < r // 3) & (b < r // 3)
    h, w = red.shape
    gap = h // 144   # a row of letters across a wide button is no gap between two (6 rows of the headset's 864)
    x0, x1 = (int(w * .44), int(w * .56)) if flat else (0, w)
    rows = red[:, x0:x1].mean(axis=1) > (.25 if flat else .06)
    found, y = [], 0
    while y < h:
        if not rows[y]:
            y += 1
            continue
        top = y
        while y < h and rows[y:y + 1 + (0 if flat else gap // 2)].any():
            y += 1
        while y > top and not rows[y - 1]:
            y -= 1
        cols = np.nonzero(red[top:y, x0:x1].sum(axis=0) > (y - top) // 2)[0]
        if y - top >= 4 and len(cols):
            found.append((x0 + (cols[0] + cols[-1]) / 2, (top + y - 1) / 2))
    return found


def summary_shown(pic, flat=False):
    """Whether the race summary is up (the results panel the game lays over the replay after a finish), and how that
    was seen. HUD layer picture: a light panel in the middle, about a sixth of the layer (without it only the bar and
    the cursor are there). Flat mode's screen picture: the scene shows through the panel, so the table's yellow rows
    count there (its header, the player's line): rows that are yellow across the middle of the picture."""
    import numpy as np
    a = np.asarray(pic.convert('RGB')).astype(int)
    if not flat:
        share = float(((a[..., 0] * 3 + a[..., 1] * 6 + a[..., 2]) // 10 > 40).mean())
        return share > .08, f'panel over {share:.0%} of the HUD layer'
    h, w = a.shape[:2]
    box = a[int(h * .25):int(h * .72), int(w * .36):int(w * .64)]
    r, g, b = box[..., 0], box[..., 1], box[..., 2]
    rows = int((((r > 190) & (g > 120) & (b < 100) & (r - b > 110)).mean(axis=1) > .6).sum())
    return rows > h * .015, f'{rows} yellow table rows in the middle of the {h}-line picture'


def bar_buttons(pic, flat=False):
    """The replay's control bar in the picture of the game's 2D: the centres of its seven buttons (camera, to the start,
    pause, eject, speed, view, car), or None when the bar is not there. The buttons are yellow icons in one row, evenly
    spaced, at the bottom in the middle; in the flat mode's screen picture only that part is looked at (the scene has
    yellow of its own)."""
    import numpy as np
    a = np.asarray(pic.convert('RGB')).astype(int)
    h, w = a.shape[:2]
    top, left, right = (int(h * .88), int(w * .30), int(w * .70)) if flat else (h * 6 // 10, 0, w)
    r, g, b = a[top:, left:right, 0], a[top:, left:right, 1], a[top:, left:right, 2]
    # the icons' own orange-yellow (241, 174, 0); lit windows and road lines in the scene are paler
    yellow = (r > 200) & (g > 130) & (g < 205) & (b < 60) if flat else (r > 60) & (g > 45) & (b < r // 2)
    ys, xs = np.nonzero(yellow)
    if len(xs) < 100:
        return None
    x0, x1, y0, y1 = xs.min(), xs.max(), ys.min(), ys.max()
    if y1 - y0 > h * .08 or x1 - x0 < w * .13:
        return None
    pitch = (x1 - x0 + 1) / 6.436   # seven buttons: six steps and one button's width (0.436 of a step)
    half = pitch * .218
    centres = [(left + x0 + half + i * pitch, top + (y0 + y1) / 2) for i in range(7)]
    if not all(yellow[:, int(x - left - half):int(x - left + half) + 1].any() for x, _ in centres):
        return None
    return centres


def sheet(shots, path):
    from PIL import Image, ImageDraw
    if not shots:
        return
    w, cols = 640, 3
    ims = [(name, Image.open(p)) for name, p in shots]
    h = ims[0][1].height * w // ims[0][1].width
    rows = (len(ims) + cols - 1) // cols
    out = Image.new('RGB', (cols * w, rows * (h + 18)), (20, 20, 20))
    d = ImageDraw.Draw(out)
    for i, (name, im) in enumerate(ims):
        x, y = (i % cols) * w, (i // cols) * (h + 18)
        out.paste(im.resize((w, h)), (x, y + 18))
        d.text((x + 4, y + 3), name, fill=(255, 255, 255))
    out.save(path)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--tracks', action='store_true')
    ap.add_argument('--track')
    ap.add_argument('--reverse', action='store_true')
    ap.add_argument('--mirror', action='store_true')
    ap.add_argument('--weather', type=int)
    ap.add_argument('--time', type=int)
    ap.add_argument('--laps', type=int)
    ap.add_argument('--opponents', type=int)
    ap.add_argument('--cars', action='store_true')
    ap.add_argument('--car')
    ap.add_argument('--field')
    ap.add_argument('--set', action='append', default=[])
    ap.add_argument('--ini', action='append', default=[])
    ap.add_argument('--game-view', action='store_true')
    ap.add_argument('--headset-head', default='level', choices=('level', 'sway', 'lean'), help='--mode 1: the head keeps still, looks about, or leans to either side')
    ap.add_argument('--mode', type=int, default=2, choices=(1, 2, 3))
    ap.add_argument('--plain', action='store_true')
    ap.add_argument('--yaw', type=float, default=0)
    ap.add_argument('--pitch', type=float, default=0)
    ap.add_argument('--head', default='0,0,0')
    ap.add_argument('--looks', default='')
    ap.add_argument('--look-every', type=float, default=6)
    ap.add_argument('--cameras', type=int, default=0)
    ap.add_argument('--snaps', action='store_true')
    ap.add_argument('--snap-every', type=float, default=0)   # eye snapshots all along the race, one every so many seconds
    ap.add_argument('--snap-ab', default='')                 # 'a,b': each of them as a pair under the occlusion rules a and b
    ap.add_argument('--snap-dense', default='')              # 'from-to,from-to' in race seconds: there one every --snap-dense-every
    ap.add_argument('--snap-dense-every', type=float, default=0.5)
    ap.add_argument('--early-commands', default='')          # the same, sent at the launch (snapfly 8: the fly-by's first 8 pictures)
    ap.add_argument('--commands', default='')                # 'line;line': lines for the observer, sent once two seconds into the race
    ap.add_argument('--pause-at', type=float, default=0)     # race seconds: Esc there (the race stands still), then --pause-steps
    ap.add_argument('--pause-steps', default='')             # 'line|line;line;...': each step's lines to the observer, then a snapshot
    ap.add_argument('--no-ai', action='store_true')
    ap.add_argument('--leave', nargs='?', const='bar', choices=('bar', 'esc'))
    ap.add_argument('--quit-at', type=float, default=0)
    ap.add_argument('--again', type=float, default=0)
    ap.add_argument('--menu', action='store_true')
    ap.add_argument('--menu-track', type=int, default=-1)
    ap.add_argument('--seconds', type=float, default=0)
    ap.add_argument('--after', type=float, default=12)
    ap.add_argument('--shot-every', type=float, default=20)
    ap.add_argument('--out', default=None)
    ap.add_argument('--keep', action='store_true')
    ap.add_argument('--background', action='store_true')
    a = ap.parse_args()

    if a.mode == 1:
        import virtual_headset
        if not a.background or 'vrserver.exe' not in virtual_headset.running().values():
            raise SystemExit('--mode 1: with --background, and virtual_headset.py start first')
        os.environ.update(virtual_headset.environment(a.headset_head))
    if a.tracks:
        for number, locale, name in tracks():
            print(f'{name:12} number {number:2}  locale id {locale}')
        return 0

    if a.cars:
        for c in car_table():
            print(f"{c['name']:28} {c['sim']:18} {c['lines']['filename']:10} style {c['lines']['bodystyle']:>2}  {c['menu']}")
        return 0

    exe = GAME / 'nfs5.exe'
    running = subprocess.run(['tasklist', '/FI', 'IMAGENAME eq nfs5.exe', '/NH'], capture_output=True, text=True).stdout
    if 'nfs5.exe' in running:
        raise SystemExit('nfs5 is already running')
    if shutil.disk_usage(GAME).free < 5e9:   # full once (2026-12-16): the test died half way and left its game running
        raise SystemExit('less than 5 GB free on the disk of the test copy')
    out = Path(a.out) if a.out else GAME / 'VRLogs' / 'race_tests' / time.strftime('%Y%m%d_%H%M%S')
    out.mkdir(parents=True, exist_ok=True)

    # The race, in the game's own configuration lines.
    fe, orig, template = GAME / 'fe.txt', GAME / 'fe.txt.orig', GAME / 'fe_template.txt'
    if not orig.exists():
        shutil.copyfile(fe, orig)
    if not template.exists():
        raise SystemExit('no fe_template.txt: start one race from the menu, then copy the game\'s fe_out.txt to it')
    config_ai = '0' if a.no_ai else '1'
    settings = {'fe': '0', 'car[0].aidrive': config_ai}
    if a.menu:   # the front end runs: the game's file as shipped, plus who drives (the menus leave that line alone)
        if a.track or a.reverse or a.mirror or a.laps is not None or a.opponents is not None or a.set or a.car or a.field:
            raise SystemExit('--menu takes the race from the menus: use --menu-track, not the race settings')
        settings = {'car[0].aidrive': config_ai}
        template = orig
    if a.track:
        row = [t for t in tracks() if t[2].lower() == a.track.lower()]
        if not row:
            raise SystemExit(f'no track "{a.track}" in the game\'s list (see --tracks)')
        settings.update({'track_name': row[0][2].lower(), 'tracklocaleid0': str(row[0][1])})
    if a.reverse:
        settings.update({'reverse': '1', 'trackdirection0': '1'})
    if a.mirror:
        settings['mirror'] = '1'
    for key, value in (('weather', a.weather), ('time', a.time), ('num_laps', a.laps), ('numopponentracecars', a.opponents)):
        if value is not None:
            settings[key] = str(value)
    if a.laps is not None:
        settings['tracklaps0'] = str(a.laps)
    for who, slots in ((a.car, (0,)), (a.field, range(1, 8))):
        if who:
            car = find_car(who)
            for n in slots:
                settings.update({f'car[{n}].{k}': v for k, v in car['lines'].items()})
    for kv in a.set:
        k, _, v = kv.partition('=')
        settings[k.strip()] = v.strip()

    preview, enhanced = GAME / 'NFS5VRPreview.ini', GAME / 'nfs5_enhanced.ini'
    hx, hy, hz = (float(v) for v in a.head.split(','))
    for key, value in (('Mode', a.mode), ('AutoArm', 1), ('MouseLook', 0), ('SnapshotOwner', 0)):
        set_ini(preview, 'Preview', key, value)
    for key, value in (('SimYaw', a.yaw), ('SimPitch', a.pitch), ('SimHeadX', hx), ('SimHeadY', hy), ('SimHeadZ', hz),
                       ('SimMotion', 0), ('SimController', 0), ('SimCommand', 0)):
        set_ini(preview, 'VR', key, value)
    set_ini(enhanced, 'Dx11', 'VrDesktopView', 0 if a.plain or a.mode == 3 else 1)
    set_ini(preview, 'Test', 'Control', 1)   # the observer's test control: head, camera and snapshots without keys
    # --ini preview|enhanced|nfs5:Section:Key=Value : a setting for this run only, put back afterwards.
    ini_files, ini_undo = {'preview': preview, 'enhanced': enhanced, 'nfs5': GAME / 'nfs5.ini'}, []
    # A head at yaw 0, pitch 0 is a head (level, as in the headset); --game-view keeps the game's own tilted view there.
    ini_undo.append((preview, 'Test', 'Head', get_ini(preview, 'Test', 'Head') or '0'))
    set_ini(preview, 'Test', 'Head', 0 if a.game_view else 1)
    for spec in a.ini:
        where, _, value = spec.partition('=')
        name, section, key = (where.split(':') + ['', ''])[:3]
        if name not in ini_files or not section or not key:
            raise SystemExit(f'--ini {spec}: expected preview|enhanced|nfs5:Section:Key=Value')
        ini_undo.append((ini_files[name], section, key, get_ini(ini_files[name], section, key)))
        set_ini(ini_files[name], section, key, value)
    command_file = GAME / 'VRLogs' / 'test_command.txt'
    command_file.unlink(missing_ok=True)
    glow_trace = GAME / 'VRLogs' / 'glow_trace.csv'   # written with [Test] GlowTrace=1 (tools/glow_check.py reads it)
    glow_trace.unlink(missing_ok=True)
    occlusion_trace = GAME / 'VRLogs' / 'occlusion_trace.csv'   # written with [Test] OcclusionTrace=1 (tools/occlusion_check.py reads it)
    occlusion_trace.unlink(missing_ok=True)
    shadow_trace = GAME / 'VRLogs' / 'shadow_trace.csv'   # written after the test line `set shadowtrace 1` (tools/shadow_flicker.py reads it)
    shadow_trace.unlink(missing_ok=True)
    snap_ab = [int(v) for v in a.snap_ab.split(',')] if a.snap_ab else []
    if snap_ab and len(snap_ab) != 2:
        raise SystemExit('--snap-ab a,b: two occlusion rules')
    snap_log, snap_at = [], None
    snap_dense = [tuple(float(v) for v in w.split('-')) for w in a.snap_dense.split(',') if w.strip()]
    looks = [[float(v) for v in look.split(',')] + [0.0] * 5 for look in a.looks.split(';') if look.strip()]
    steps = [('look', look[:5]) for look in looks] + ([('look', [a.yaw, a.pitch, hx, hy, hz])] if looks else []) + [('camera', None)] * a.cameras

    def command(*lines):
        """Lines for the observer (it takes the file within a tenth of a second and deletes it)."""
        for _ in range(20):
            if not command_file.exists():
                break
            time.sleep(.05)
        tmp = command_file.with_suffix('.tmp')
        tmp.write_text(NL.join(lines) + NL, encoding='ascii', newline='')
        tmp.replace(command_file)

    if a.early_commands:
        command(*[x.strip() for x in a.early_commands.split(';') if x.strip()])
    enabled = GAME / 'preview.enabled'
    if not enabled.exists() and (GAME / 'preview.enabled.off').exists():
        (GAME / 'preview.enabled.off').rename(enabled)

    log = open(out / 'timeline.csv', 'w', newline='')
    rows = csv.writer(log)
    rows.writerow(['t', 'phase', 'step', 'camera', 'state', 'replay', 'x', 'y', 'z', 'speed', 'ai', 'nearest', 'in_front'])
    shots, events, window_log, result, post, pause_checks = [], [], [], {'settings': settings}, [], []
    again = [a.again] if a.again else []
    if a.again and not a.menu:
        raise SystemExit('--again starts the second race from the menus: it needs --menu')
    t0 = time.time()

    def note(text):
        events.append((round(time.time() - t0, 1), text))
        print(f'{time.time() - t0:6.1f}s  {text}', flush=True)

    def take(name):
        if a.background:   # a screen grab would show the user's screen: the game's 2D as the observer has it
            im = game_picture(command) if a.mode == 3 or name.startswith(('menu', 'exit')) else None
            if im:
                p = out / f'{len(shots):02d}_{name}.png'
                im.save(p)
                shots.append((f'{time.time() - t0:.0f}s {name}', p))
            return
        if not game_in_front(game.pid):
            note(f'shot {name} skipped: the game window is not in front')
            return
        p = out / f'{len(shots):02d}_{name}.png'
        try:
            at = time.time() - t0
            top = windows_on_top()
            shot(p)
            shots.append((f'{at:.0f}s {name}', p))
            if top and top[0][0] != game.pid:   # something else covers the game: the shot shows that, not the game
                note(f'shot {name}: another window is on top: {top[:3]}')
            window_log.append((round(at, 1), name, top))
        except OSError as e:
            note(f'shot {name} failed: {e}')

    game = None
    try:
        fe.write_text(build_fe(template.read_text(encoding='latin1'), settings), encoding='latin1', newline='')
        if a.menu:
            set_ini(GAME / 'nfs5.ini', 'NFS5', 'NoMovies', 1)   # the menu clicks expect the menu, not the intro movies
        subprocess.Popen(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(TOOLS / 'mute.ps1'), '-Seconds', '1800'],
                         creationflags=0x08000000)
        os.environ['NFS5_FAULT_LOG'] = str(out / 'faults.txt')   # every access violation and what was on the stack (integration/fast_read.cpp)
        game = background.Process(exe, GAME) if a.background else subprocess.Popen([str(exe)], cwd=str(GAME))
        if a.background:   # the same steps as messages to the game's window
            def background_to(g, x, y, *_, **__):
                game.mouse(x, y)
                time.sleep(.1)
                w = gamecursor.where(g)
                return abs(w['x'] - x) <= 3 and abs(w['y'] - y) <= 3

            def background_click(g, x, y):
                game.mouse(x, y, click=True)
                return True
            gamecursor.to, gamecursor.click = background_to, background_click

        def ctl(*args):
            if a.background:
                if args[0] == 'key':
                    game.key(*{'esc': (0x1B, 0x01), 'space': (0x20, 0x39), 'enter': (0x0D, 0x1C)}[args[1]])
                elif args[0] == 'click':   # gamectl.ps1 counts in quarters of a 3840 x 2160 screen
                    w, h = game.size()
                    game.mouse(float(args[1]) / 960 * w, float(args[2]) / 540 * h, click=True)
                return
            r = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(TOOLS / 'gamectl.ps1'), *[str(x) for x in args]],
                               capture_output=True, text=True, creationflags=0x08000000)
            if r.returncode:
                raise RuntimeError(f'gamectl {args}: refused, the game is not in front')

        def ui_picture():
            """What the game's 2D shows now, and how a place in that picture maps to the game's cursor: in the VR
            modes the observer's HUD layer (the desktop shows the eyes, not the 2D); in the flat mode the screen."""
            g = watch.g
            if a.mode == 3:
                from PIL import ImageGrab
                if not a.background and not game_in_front(game.pid):
                    raise gamecursor.NotInFront('the game is not in front: no picture of its menus')
                _, _, w, h = gamecursor.where(g)['limits']
                im = game_picture(command) if a.background else ImageGrab.grab()
                if not im:
                    return None, None
                im = im.resize((w, h))   # the game's window is the whole screen: picture = cursor space
                return im, (lambda x, y: (round(x), round(y)))
            runs_now = sorted((GAME / 'VRLogs').glob(f'run_{game.pid}_*'))
            hud = hud_snapshot(runs_now[-1], command) if runs_now else None
            return hud, (lambda x, y: gamecursor.hud_to_device(g, x, y, hud.size))

        def leave():
            """After the finish, as a player goes on. The game follows a finished race with its replay and lays the
            race summary (the results) over it: 'Spacebar to proceed' leaves the replay with its control bar (camera
            button, then eject), 'Esc to exit' leaves at once. In a menu-started run the menus follow (exit > ok).
            Each step is judged by the game's own state or by what the game's 2D picture shows."""
            g = watch.g
            flat = a.mode == 3
            _, _, w, h = gamecursor.where(g)['limits']
            gamecursor.to(g, w // 2, h - 20)   # the bar shows while the cursor is at the bottom of the picture
            time.sleep(1.0)
            hud, place = ui_picture()
            if hud:
                hud.save(out / 'race_summary.png')
            shown, detail = summary_shown(hud, flat) if hud else (False, 'no picture of the 2D layer')
            post.append(('race summary shown after the finish', shown, detail))
            clicked = None
            if a.leave == 'esc':
                ctl('key', 'esc')
                clicked = time.time()
                note('race summary: Esc pressed')
            else:
                pages = 1   # Space goes on through the panel's pages (race summary, track records, ...), then closes it
                for _ in range(5):
                    ctl('key', 'space')
                    time.sleep(1.0)
                    hud, place = ui_picture()
                    shown, detail = summary_shown(hud, flat) if hud else (True, 'no picture of the 2D layer')
                    if not shown:
                        break
                    pages += 1
                    if hud:
                        hud.save(out / f'race_summary_page{pages}.png')
                note(f'race summary: Space pressed through {pages} page(s)')
                buttons = bar_buttons(hud, flat) if hud else None
                if hud:
                    hud.save(out / 'replay_bar.png')
                post.append(('Space went through the race summary and closed it', not shown, f'{pages} page(s); then {detail}'))
                post.append(('replay bar shown', bool(buttons), 'seven buttons found' if buttons else 'not found (replay_bar.png)' if hud else 'no picture of the 2D layer'))
                if not buttons:
                    return
                device = [place(x, y) for x, y in buttons]
                camera = watch.u32(REPLAY_CAMERA)
                gamecursor.click(g, *device[0])
                for _ in range(20):
                    time.sleep(.1)
                    if watch.u32(REPLAY_CAMERA) != camera:
                        break
                s2 = watch.sample()
                post.append(('replay bar: camera button', watch.u32(REPLAY_CAMERA) != camera, f'camera choice {camera} -> {watch.u32(REPLAY_CAMERA)}, camera mode {s2["cam"]}'))
                note(f'replay bar: camera button clicked, camera choice {camera} -> {watch.u32(REPLAY_CAMERA)}')
                time.sleep(2.0)
                take('replay_other_camera')
                clicked = time.time()
                gamecursor.click(g, *device[3])
                note('replay bar: eject clicked')
            left_race('Esc' if a.leave == 'esc' else 'eject', clicked)

        def left_race(how, clicked):
            """What follows leaving a race or replay: the menus (no race object for a second), or with no menus in
            the run (fe = 0) the game closing. From the menus: once more a race if asked (--again), else exit > ok."""
            gone = None
            while time.time() - clicked < 40:
                time.sleep(.25)
                if game.poll() is not None:
                    break
                if watch.u32(RACE_OBJECT) == 0:
                    gone = gone or time.time()
                    if time.time() - gone >= 1:
                        break
                else:
                    gone = None
            if not a.menu:
                closed = game.poll() is not None
                post.append((f'{how}: the race ended and the game closed (no menus in this run)', closed and game.returncode == 0,
                             f'exit code {game.returncode} after {time.time() - clicked:.1f} s' if closed else 'still running after 40 s'))
                return
            in_menu = game.poll() is None and gone is not None
            post.append((f'{how}: back in the menus', in_menu, f'race object gone {gone - clicked:.1f} s after it' if in_menu else
                         f'the game closed, exit code {game.returncode}' if game.poll() is not None else 'the race object is still there after 40 s'))
            if not in_menu:
                return
            note('back in the menus')
            time.sleep(4)
            take('menu_after_race')
            if again and again[0]:   # the same race once more from the menu it came back to, left through the pause menu
                seconds = again.pop()
                again.clear()
                # The replay's eject comes back to the quick race screen, the pause menu's exit to the main menu:
                # from there single player > quick race, as at the start.
                if shots and not race_button_lit(shots[-1][1]):
                    for x, y, wait in ((380, 62, 3), (480, 296, 4)):
                        ctl('click', x, y)
                        time.sleep(wait)
                    take('menu_before_second_race')
                ready = bool(shots) and race_button_lit(shots[-1][1])
                post.append(('menus: a screen with RACE reached again', ready, shots[-1][1].name if shots else 'no shot'))
                if not ready:
                    return
                ctl('click', 520, 526)   # RACE
                note('menus: RACE clicked again')
                started = time.time()
                racing = None
                while time.time() - started < 90 and game.poll() is None:
                    time.sleep(.25)
                    if phase_of(watch.sample()) == 'racing':
                        racing = time.time()
                        break
                post.append(('second race from the menus reached', racing is not None, f'{racing - started:.1f} s after RACE' if racing else
                             f'the game closed, exit code {game.returncode}' if game.poll() is not None else 'no race after 90 s'))
                if not racing:
                    return
                note('second race: racing')
                while time.time() - racing < seconds and game.poll() is None:
                    time.sleep(.25)
                take('second_race')
                quit_race('second race: ')
                return
            ctl('click', 802, 525)   # exit
            time.sleep(2)
            take('exit_dialog')
            ctl('click', 480, 276)   # ok
            asked = time.time()
            while game.poll() is None and time.time() - asked < 20:
                time.sleep(.2)
            closed = game.poll() is not None
            post.append(('menus: exit > ok closed the game', closed and game.returncode == 0,
                         f'exit code {game.returncode} after {time.time() - asked:.1f} s' if closed else 'still running after 20 s'))
            note('exit > ok: ' + (f'the game closed, exit code {game.returncode}' if closed else 'the game is still running'))

        def quit_race(label=''):
            """Leave a running race as a player does: Esc, the pause menu's 'quit...', then 'exit to game menu'. The
            menus' buttons are the red bars of the game's 2D picture, clicked with the game's own cursor."""
            g = watch.g
            ctl('key', 'esc')
            time.sleep(.6)
            gamecursor.to(g, 40, 40)   # a button under the cursor is drawn yellow, not red: the cursor out of the way
            time.sleep(.4)
            step = watch.u32(STEP)
            hud, place = ui_picture()
            buttons = menu_buttons(hud, a.mode == 3) if hud else []
            if hud:
                hud.save(out / f'pause_menu_{len(post)}.png')
            stopped = watch.u32(STEP) == step
            post.append((label + 'Esc: pause menu shown, race stopped', len(buttons) == 3 and stopped,
                         f'{len(buttons)} buttons (continue, race again, quit...), the race clock {"stands" if stopped else "runs on"}' if hud else 'no picture of the 2D layer'))
            if len(buttons) != 3:
                return
            gamecursor.click(g, *place(*buttons[2]))
            time.sleep(.6)
            gamecursor.to(g, 40, 40)
            time.sleep(.4)
            hud, place = ui_picture()
            buttons = menu_buttons(hud, a.mode == 3) if hud else []
            if hud:
                hud.save(out / f'exit_menu_{len(post)}.png')
            post.append((label + 'quit...: exit menu shown', len(buttons) == 4, f'{len(buttons)} buttons (view replay, exit to windows, exit to game menu, cancel)' if hud else 'no picture of the 2D layer'))
            if len(buttons) != 4:
                return
            clicked = time.time()
            gamecursor.click(g, *place(*buttons[2]))
            note(label + 'pause menu > quit... > exit to game menu clicked')
            left_race(label + 'exit to game menu', clicked)

        if a.menu:
            time.sleep(12)
            ctl('focus')
            for x, y, wait in ((482, 452, 3), (380, 62, 3), (480, 296, 4)):   # user dialog: continue; single player; quick race
                ctl('click', x, y)
                time.sleep(wait)
            if a.menu_track >= 0:   # the location list's row
                ctl('click', 640, 62)
                time.sleep(2)
                ctl('click', 560, 81 + 15.7 * a.menu_track)
                time.sleep(3)
            take_early = out / 'menu.png'
            if not a.background:
                shot(take_early)
            ctl('click', 520, 526)   # RACE
            note('menus: RACE clicked')
        watch = None
        phase, phase_at, last_shot, last_near, start_pos, travelled, last_pos = 'loading', t0, 0, -99, None, 0.0, None
        step_at, step_shot, step_name = None, None, ''
        race_at = finish_at = None
        steps_at_race = last_step = None
        while True:
            time.sleep(.25)
            now = time.time()
            if game.poll() is not None:
                note(f'the game ended by itself, exit code {game.returncode}')
                result['exit_code'] = game.returncode
                break
            if watch is None:
                try:
                    watch = Watch(game.pid)
                except SystemExit:
                    continue
            s = watch.sample()
            p = phase_of(s)
            front = a.background or game_in_front(game.pid)
            pos = s['pos'] or (None, None, None)
            rows.writerow([f'{now - t0:.2f}', p, s['step'], s['cam'], s['state'], s['replay'], *[None if v is None else f'{v:.2f}' for v in pos],
                           None if s['speed'] is None else f"{s['speed']:.2f}", s['ai'], None if s['near'] is None else f"{s['near']:.2f}", int(front)])
            if p != phase:
                note(f'{phase} -> {p}  (camera {s["cam"]}, race state {s["state"]}, step {s["step"]})')
                phase, phase_at = p, now
                if p == 'racing' and race_at is None:
                    race_at, steps_at_race, start_pos = now, s['step'], s['pos']
                if p == 'replay' and finish_at is None and race_at is not None:
                    finish_at = now
                    result['race_seconds'] = round((last_step - steps_at_race) / 64, 2) if steps_at_race and last_step else None
                if p in ('fly-by', 'grid', 'replay'):
                    time.sleep(1.0)
                    take(p)
                    if a.snaps and p == 'fly-by':   # both eyes of the fly-by too (is it in stereo?)
                        command('snap')
            if p == 'racing':
                last_step = s['step'] or last_step
                if s['pos'] and last_pos:
                    travelled += sum((x - y) ** 2 for x, y in zip(s['pos'], last_pos)) ** .5
                last_pos = s['pos']
                if steps and now - race_at > 4 and step_shot is None and (step_at is None or now - step_at >= a.look_every):
                    kind, look = steps.pop(0)   # the next head pose or camera; its shot a second later, when it shows
                    if kind == 'look':
                        command('head ' + ' '.join(f'{v:g}' for v in look))
                        step_name = f'look_{look[0]:g}_{look[1]:g}' + ('' if not any(look[2:]) else '_moved')
                    else:
                        command('view')
                        step_name = 'camera'
                    step_at, step_shot = now, now + 1.0
                elif step_shot is not None and now >= step_shot:
                    step_shot = None
                    take(step_name)
                    if a.snaps:
                        command('snap')
                    note(f'{step_name}: camera {s["cam"]}, view {s["view"]}')
                elif step_shot is not None:
                    pass
                elif (a.snap_every or snap_dense) and now - race_at > 3 and (snap_at is None or now - snap_at >= (
                        a.snap_dense_every if any(lo <= now - race_at <= hi for lo, hi in snap_dense) else a.snap_every or 1e9)):
                    command(f'snapab {snap_ab[0]} {snap_ab[1]}' if snap_ab else 'snap')   # where: the timeline's place at this time
                    snap_at = now
                    snap_log.append([round(now - t0, 2), *[None if v is None else round(v, 2) for v in pos], None if s['speed'] is None else round(s['speed'], 2),
                                     round(now - race_at, 2)])
                elif now - race_at > 3 and (not last_shot or now - last_shot >= a.shot_every):
                    take('racing')
                    last_shot = now
                elif s['near'] is not None and s['near'] < 4.5 and now - last_near > 8:
                    take(f'near_{s["near"]:.1f}m')
                    last_near = now
                if a.quit_at and now - race_at >= a.quit_at:
                    take('before_quit')
                    try:
                        quit_race()
                    except (gamecursor.NotInFront, RuntimeError) as e:   # input is never sent past another window
                        post.append(('the quit steps ran to the end', False, str(e)))
                        note(f'quit steps stopped: {e}')
                    if game.poll() is not None:
                        result['exit_code'] = game.returncode
                    break
                if a.commands and now - race_at > 2:
                    command(*[x.strip() for x in a.commands.split(';') if x.strip()])
                    note(f'sent to the observer: {a.commands}')
                    a.commands = ''
                if a.pause_at and now - race_at >= a.pause_at:   # one place, looked at under several settings
                    try:
                        ctl('key', 'esc')
                    except RuntimeError as e:
                        pause_checks.append(('the race was paused', False, str(e)))
                        break
                    time.sleep(1.5)
                    step0 = watch.u32(STEP)
                    time.sleep(.3)
                    if watch.u32(STEP) != step0:   # the key did not reach the game (someone else's key or click came between): once more
                        note('the race still runs after Esc: Esc once more')
                        try:
                            ctl('key', 'esc')
                        except RuntimeError as e:
                            pause_checks.append(('the race was paused', False, str(e)))
                            break
                        time.sleep(1.5)
                        step0 = watch.u32(STEP)
                    for n, step in enumerate([''] + [x for x in a.pause_steps.split(';') if x.strip()]):
                        if step:
                            command(*[x.strip() for x in step.split('|') if x.strip()])
                            time.sleep(.7)
                        command('snap')
                        time.sleep(.6)
                        snap_log.append([round(time.time() - t0, 2), *[None if v is None else round(v, 2) for v in pos], 0, round(now - race_at, 2), step or 'paused'])
                        note(f'paused, step {n}: {step or "as it was"}')
                    pause_checks.append(('the race stood still while paused', watch.u32(STEP) == step0, f'step {step0} -> {watch.u32(STEP)}'))
                    break
                if a.seconds and now - race_at >= a.seconds:
                    note(f'stopping after {a.seconds:.0f} s of racing, as asked')
                    break
            if a.menu and race_at is not None and finish_at is None and p != 'racing':
                finish_at = now   # the menu path: whatever follows the race
                result['race_seconds'] = round((last_step - steps_at_race) / 64, 2) if steps_at_race and last_step else None
                note(f'the race is over: phase {p}, camera {s["cam"]}, race state {s["state"]}, replay {s["replay"]}, in race {s["in_race"]}')
            if a.menu and not a.leave and finish_at is not None:
                if now - last_shot >= 2:
                    take(f'after_{now - finish_at:.0f}s_cam{s["cam"]}_st{s["state"]}_rp{s["replay"]}_in{s["in_race"]}')
                    last_shot = now
                if now - finish_at >= a.after:
                    break
                continue
            if phase == 'replay' and finish_at is not None and now - finish_at >= a.after:
                take('replay')
                if a.leave:
                    try:
                        leave()
                    except (gamecursor.NotInFront, RuntimeError) as e:   # input is never sent past another window
                        post.append(('the after-race steps ran to the end', False, str(e)))
                        note(f'after-race steps stopped: {e}')
                    if game.poll() is not None:
                        result['exit_code'] = game.returncode
                break
            if now - t0 > 1500 or (phase == 'loading' and now - t0 > 90):
                note('gave up waiting: ' + ('no race after 90 s' if phase == 'loading' else 'over 25 minutes'))
                result['timeout'] = True
                break
        result.update({'reached': phase, 'travelled_m': round(travelled, 1), 'raced_seconds': round((time.time() - race_at), 1) if race_at else 0,
                       'finished': finish_at is not None, 'launch_to_race_s': round(race_at - t0, 1) if race_at else None})
    finally:
        log.close()
        shutil.copyfile(orig, fe)   # the game's file as it was
        for path, section, key, old in reversed(ini_undo):
            if old is None:
                del_ini(path, section, key)   # it was not there: an empty value would not be the same
            else:
                set_ini(path, section, key, old)
        if game and game.poll() is None and not a.keep:
            time.sleep(1.2)         # the observer writes its status once a second
            game.kill()
            game.wait(10)

    # What the game says it ran, and what the mod logged.
    used = fe_lines((GAME / 'fe_out.txt').read_text(encoding='latin1')) if (GAME / 'fe_out.txt').exists() else []
    result['game_used'] = {k: fe_value(used, k) for k in ('track_name', 'reverse', 'mirror', 'weather', 'time', 'num_laps', 'numopponentracecars',
                                                           'car[0].aidrive', 'car[0].specname', 'car[0].filename', 'car[1].specname')}
    runs = sorted((GAME / 'VRLogs').glob(f'run_{game.pid}_*')) if game else []
    driver_log = GAME / 'Drivers' / 'dx7' / 'dx7z.log'   # the render driver's own log of this launch
    if game and driver_log.exists() and driver_log.stat().st_mtime >= t0 - 5:
        shutil.copyfile(driver_log, out / 'driver.log')
    if glow_trace.exists():
        shutil.move(str(glow_trace), str(out / 'glow_trace.csv'))
    if shadow_trace.exists():
        shutil.move(str(shadow_trace), str(out / 'shadow_trace.csv'))
    if occlusion_trace.exists():
        shutil.move(str(occlusion_trace), str(out / 'occlusion_trace.csv'))
    if snap_log:
        result['snap_log'] = snap_log   # [seconds, x, y, z, speed, race seconds] at each snapshot command
    checks = []
    if runs:
        run = runs[-1]
        result['run_folder'] = str(run)
        st = run / f'status_{game.pid}.json'
        if st.exists():
            j = json.loads(st.read_text(encoding='latin1'))
            result['status'] = {k: j.get(k) for k in ('mode', 'owners', 'flips', 'drops', 'dropStreakMax', 'reason', 'stopped', 'car', 'cockpitSettled', 'worldMoves', 'decalSteps', 'glowSkips', 'glowLimits', 'occlusion', 'mainOutcomes',
                                                       'cameraSkew', 'sun', 'sunSeen', 'beginFail', 'closureFail', 'xr', 'preloadWait', 'race')}
            checks.append(('eyes drawn (Mains taken)', j.get('owners', 0) > 0 or a.mode == 3, f"owners {j.get('owners')}"))
            checks.append(('no Main dropped', not j.get('drops'), json.dumps(j.get('drops'))))
            checks.append(('preview still running at the end', not j.get('stopped'), str(j.get('reason'))))
            if j.get('glowLimits'):   # [quads shortened at all, the strongest factor, quads not as the rule reads them, shortened to less than half]
                checks.append(('car light glows read as described', j['glowLimits'][2] == 0, f"{j['glowLimits'][2]} read otherwise; {j.get('glowSkips')} dropped at the game's own near plane, {j['glowLimits'][3]} shortened to less than half (strongest x {j['glowLimits'][1]})"))
        if (run / 'probe.bin').exists():
            n, hits = flash_scan(run / 'probe.bin')
            result['flash'] = {'flips': n, 'hits': hits}
            checks.append(('no red flash', not hits, f'{len(hits)} in {n} flips' + (f' at flips {hits[:6]}' if hits else '')))
        if 'status' in result and result['status'] is not None and st.exists():
            result['status']['test'] = j.get('test')
        result['snaps'] = eye_snaps(run, out)
        asked = ((len(looks) + (1 if looks else 0) + a.cameras + 1) if a.snaps else 0) + len(snap_log) * (2 if snap_ab else 1)
        if asked:
            checks.append(('eye snapshots written', result['snaps'] >= asked - len(steps), f"{result['snaps']} of {asked - len(steps)}"))
        hitch = run / 'hitches.csv'
        result['hitches'] = max(0, len(hitch.read_text().splitlines()) - 1) if hitch.exists() else 0
        dumps = list(run.glob('crash_*.dmp'))
        checks.append(('no crash dump', not dumps, ', '.join(d.name for d in dumps)))
    else:
        checks.append(('observer run folder found', False, 'no VRLogs/run_<pid>_* folder'))
    checks += pause_checks   # --pause-at: whether the race really stood still for the pictures
    if a.leave or a.quit_at:
        checks += post or [('the after-race steps were reached', False, f"the run ended in '{result.get('reached')}'")]
        dumps = [d.name for d in (Path(os.environ.get('LOCALAPPDATA', '')) / 'CrashDumps').glob('nfs5.exe.*.dmp') if d.stat().st_mtime >= t0]
        checks.append(('no Windows crash dump of the game', not dumps, ', '.join(dumps)))
        if 'exit_code' in result and (out / 'driver.log').exists():   # the game closed by itself
            tail = (out / 'driver.log').read_text(encoding='latin1', errors='replace').splitlines()[-4:]
            checks.append(('the render driver shut down in order', any('Device released' in l for l in tail), ' | '.join(tail[-2:])))
    checks.insert(0, ('race reached', result.get('launch_to_race_s') is not None, f"{result.get('launch_to_race_s')} s after launch"))
    if not a.seconds and not a.quit_at:
        checks.insert(1, ('race finished', result.get('finished', False), f"{result.get('race_seconds')} s race, {result.get('travelled_m')} m"))
    if not a.no_ai:
        checks.insert(1, ('the game drove the car', result.get('travelled_m', 0) > 50, f"{result.get('travelled_m')} m"))
    result['checks'] = [{'check': c, 'ok': bool(ok), 'detail': d} for c, ok, d in checks]
    result['events'] = events
    result['windows_at_shots'] = window_log
    (out / 'result.json').write_text(json.dumps(result, indent=1))
    sheet(shots, out / 'sheet.png')
    print()
    for c, ok, d in checks:
        print(f"{'ok  ' if ok else 'FAIL'}  {c}: {d}")
    print(f'folder: {out}')
    return 0 if all(ok for _, ok, _ in checks) else 1


def squeeze(since):
    """The raw pictures of this test's runs packed in place (NTFS, lossless, 4 : 1; the files read as before)."""
    for d in (GAME / 'VRLogs').glob('run_*'):
        if d.stat().st_mtime >= since:
            subprocess.run(['compact', '/c', f'/s:{d}', '/i', '/q', '/exe:xpress8k', '*.*'], capture_output=True, creationflags=0x4000)


if __name__ == '__main__':
    began = time.time()
    try:
        code = main()
    finally:
        squeeze(began)
    sys.exit(code)
