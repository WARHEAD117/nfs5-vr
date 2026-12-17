"""The same race moment drawn by one of the game's own render drivers: the reference for how the game looks.

Usage: driver_ref.py --driver d3d7|opengl3|nglide|ours --at S[,S...] --out DIR
                     [--track NAME] [--car NAME] [--field NAME] [--laps N] [--set key=value ...] [--command 'line']
                     [--ab 'line|line']

  d3d7      the game's Direct3D 7 driver (reference/stock_drivers/dx7z_d3d7.dll, put into testgame/Drivers/dx7stock)
  opengl3   the OpenGL driver of the test copy (Drivers/opengl3)
  nglide    the game's 3dfx driver through nGlide (Drivers/nglide)
  ours      our driver, flat mode (Mode 3); --command sends one line to the observer's test control, e.g. 'set fog 2';
            --ab 'set fog 2|set fog 0': at each moment a second picture a quarter of a second later under the first
            line (at_<seconds>_b.png), then the second line puts things back

The race starts by itself and the game's AI drives, as in race_test.py (same fe.txt, so the same race: the AI repeats
within about 0.1 s). At each of the --at race seconds (counted in the game's 64 Hz steps) the screen is grabbed:
at_<seconds>.png (the game's window) in DIR, with the player's position in result.json. With a foreign driver our
.asi files are set aside for the run (the game runs as shipped: its own picture format, field of view, view distance)
and put back afterwards, like nfs5.ini and fe.txt. Nothing is pressed or clicked.
"""
import argparse, ctypes, json, shutil, subprocess, sys, time
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
import race_test as rt  # noqa: E402

GAME, WORK = rt.GAME, rt.WORK
OURS = ('LiveNative.asi', 'DesktopHUD.asi')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--driver', required=True)
    ap.add_argument('--at', required=True)
    ap.add_argument('--out', required=True)
    ap.add_argument('--track', default='coastal')
    ap.add_argument('--car'), ap.add_argument('--field'), ap.add_argument('--laps', type=int)
    ap.add_argument('--set', action='append', default=[])
    ap.add_argument('--command', default='')
    ap.add_argument('--ab', default='')
    a = ap.parse_args()
    rt.U.SetProcessDPIAware()   # window places in the screen grab's own pixels
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    ats = sorted(float(v) for v in a.at.split(','))
    fe, orig, template = GAME / 'fe.txt', GAME / 'fe.txt.orig', GAME / 'fe_template.txt'
    if not orig.exists():
        shutil.copyfile(fe, orig)
    settings = {'fe': '0', 'car[0].aidrive': '1'}
    row = [t for t in rt.tracks() if t[2].lower() == a.track.lower()]
    if not row:
        raise SystemExit(f'no track "{a.track}"')
    settings.update({'track_name': row[0][2].lower(), 'tracklocaleid0': str(row[0][1])})
    if a.laps is not None:
        settings.update({'num_laps': str(a.laps), 'tracklaps0': str(a.laps)})
    for who, slots in ((a.car, (0,)), (a.field, range(1, 8))):
        if who:
            car = rt.find_car(who)
            for n in slots:
                settings.update({f'car[{n}].{k}': v for k, v in car['lines'].items()})
    for kv in a.set:
        k, _, v = kv.partition('=')
        settings[k.strip()] = v.strip()

    ours = a.driver == 'ours'
    folder = {'ours': 'dx7', 'd3d7': 'dx7stock'}.get(a.driver, a.driver)
    if a.driver == 'd3d7':   # the game's own Direct3D driver, next to ours
        d = GAME / 'Drivers' / folder
        d.mkdir(exist_ok=True)
        shutil.copyfile(WORK / 'reference' / 'stock_drivers' / 'dx7z_d3d7.dll', d / 'dx7z.dll')
        (d / 'thrash.ini').write_text('[THRASH]\nFile=dx7z.dll\nType=d3d\n[DDRAW]\nDisableMaxWindowedMode=0\nNoDwmOffForPrimaryLock=0\n', newline='\r\n')
    if not (GAME / 'Drivers' / folder / 'thrash.ini').exists():
        raise SystemExit(f'no driver folder Drivers/{folder}')
    nfs5, preview = GAME / 'nfs5.ini', GAME / 'NFS5VRPreview.ini'
    undo = [(nfs5, 'NFS5', 'ThrashDriver', rt.get_ini(nfs5, 'NFS5', 'ThrashDriver'))]
    rt.set_ini(nfs5, 'NFS5', 'ThrashDriver', folder)
    aside = []
    command_file = GAME / 'VRLogs' / 'test_command.txt'
    if ours:
        for section, key, value in (('Preview', 'Mode', 3), ('Test', 'Control', 1), ('Test', 'Head', 0)):
            undo.append((preview, section, key, rt.get_ini(preview, section, key)))
            rt.set_ini(preview, section, key, value)
        command_file.unlink(missing_ok=True)
    else:
        for name in OURS:
            if (GAME / name).exists():
                (GAME / name).rename(GAME / (name + '.aside'))
                aside.append(name)
    game, result = None, {'driver': a.driver, 'folder': folder, 'shots': []}
    try:
        fe.write_text(rt.build_fe(template.read_text(encoding='latin1'), settings), encoding='latin1', newline='')
        subprocess.Popen(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', str(TOOLS / 'mute.ps1'), '-Seconds', '600'], creationflags=0x08000000)
        game = subprocess.Popen([str(GAME / 'nfs5.exe')], cwd=str(GAME))
        watch, t0, start = None, time.time(), None
        while time.time() - t0 < 90 and game.poll() is None:
            try:
                watch = watch or rt.Watch(game.pid)
            except OSError:
                time.sleep(0.5)
                continue
            car = watch.u32('627E80') or 0
            if car >= 0x10000 and watch.u32(rt.STATE) == 3:
                start = watch.u32(rt.STEP)
                break
            time.sleep(0.05)
        if start is None:
            raise SystemExit(f'no race within 90 s (game exit code {game.poll()})')
        result['launch_to_race_s'] = round(time.time() - t0, 1)
        def command(line):
            for _ in range(20):
                if not command_file.exists():
                    break
                time.sleep(.05)
            tmp = command_file.with_suffix('.tmp')
            tmp.write_text(line + rt.NL, encoding='ascii', newline='')
            tmp.replace(command_file)
        if ours and a.command:
            command(a.command)
        from PIL import ImageGrab

        class RECT(ctypes.Structure):
            _fields_ = [('l', ctypes.c_long), ('t', ctypes.c_long), ('r', ctypes.c_long), ('b', ctypes.c_long)]

        class POINT(ctypes.Structure):
            _fields_ = [('x', ctypes.c_long), ('y', ctypes.c_long)]
        for at in ats:
            while game.poll() is None and (watch.u32(rt.STEP) or 0) - start < at * 64:
                time.sleep(0.002)
            step, pos = watch.u32(rt.STEP), watch.floats(rt.CAR + '+330', 3)
            front = rt.game_in_front(game.pid)
            im = ImageGrab.grab()
            w, r, p = rt.U.GetForegroundWindow(), RECT(), POINT(0, 0)
            box = None
            if front and rt.U.GetClientRect(w, ctypes.byref(r)) and rt.U.ClientToScreen(w, ctypes.byref(p)) and r.r > 100 and r.b > 100:
                box = (p.x, p.y, p.x + r.r, p.y + r.b)
                im = im.crop(box)
            name = f'at_{at:g}.png'
            im.save(out / name)
            result['shots'].append({'at': at, 'race_s': round((step - start) / 64, 3), 'pos': [round(v, 2) for v in pos] if pos else None,
                                    'game_in_front': front, 'window': box, 'file': name, 'on_top': rt.windows_on_top()[:2]})
            print(f'{at:g} s: {name} pos {result["shots"][-1]["pos"]} in front {front} window {box}')
            if ours and a.ab:
                first, _, second = a.ab.partition('|')
                command(first)
                time.sleep(.25)
                im = ImageGrab.grab()
                (im.crop(box) if box else im).save(out / f'at_{at:g}_b.png')
                result['shots'][-1]['b'] = {'line': first, 'pos': [round(v, 2) for v in (watch.floats(rt.CAR + '+330', 3) or [])]}
                if second:
                    command(second)
    finally:
        if game and game.poll() is None:
            time.sleep(0.5)
            game.kill()
            game.wait(10)
        shutil.copyfile(orig, fe)
        for path, section, key, old in reversed(undo):
            rt.del_ini(path, section, key) if old is None else rt.set_ini(path, section, key, old)
        for name in aside:
            (GAME / (name + '.aside')).rename(GAME / name)
        command_file.unlink(missing_ok=True)
        (out / 'result.json').write_text(json.dumps(result, indent=1))


if __name__ == '__main__':
    main()
