"""Every car of the game from the driver's seat: mirrors, dials and the cockpit HUD panels, in the background.

Usage: car_check.py --out DIR [--only text] [--from N] [--count N] [--track coastal] [--mirror]
       car_check.py --sheets DIR [--per 8] [--width 240]        contact sheets of what is there

For each car of the game's list (race_test.py --cars; names once each) a race is started on a hidden desktop
(background.py), the game's AI drives, and five views of the left eye are saved as <n>_<view>.jpg: left door, ahead,
centre mirror (towards the right and towards the left), right door. report.csv gets one line per car: what the game ran,
how far the dials and the mirror glass placed from the tables are from the ones found in the picture (driver log,
VrDashCheck / VrCarMirrorCheck, millimetres), mirror passes and their images, HUD panels drawn, crash or not.
"""
import argparse, csv, json, re, shutil, subprocess, sys, time
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
import race_test as rt    # noqa: E402
import background         # noqa: E402

GAME = rt.GAME
VIEWS = (('left', 46, -8), ('ahead', 0, -6), ('mirror', -26, 10), ('mirrorL', 26, 10), ('right', -46, -8))
FIELDS = ['n', 'name', 'ran', 'race_s', 'views', 'dial_frames', 'dial_mean_mm', 'dial_over10', 'glass_frames', 'glass_mean_mm', 'glass_max_mm',
          'mirror_passes', 'side_passes', 'refused', 'hud', 'errors', 'ended']


def one(n, car, out, track, mirror):
    fe, orig, template = GAME / 'fe.txt', GAME / 'fe.txt.orig', GAME / 'fe_template.txt'
    row = [t for t in rt.tracks() if t[2].lower() == track.lower()][0]
    settings = {'fe': '0', 'car[0].aidrive': '1', 'track_name': row[2].lower(), 'tracklocaleid0': str(row[1]), 'numopponentracecars': '3'}
    if mirror:
        settings['mirror'] = '1'
    settings.update({f'car[0].{k}': v for k, v in car['lines'].items()})
    fe.write_text(rt.build_fe(template.read_text(encoding='latin1'), settings), encoding='latin1', newline='')
    command_file = GAME / 'VRLogs' / 'test_command.txt'
    command_file.unlink(missing_ok=True)
    r = {'n': n, 'name': car['name'], 'views': 0, 'ended': 'ok'}

    def command(line):
        for _ in range(30):
            if not command_file.exists():
                break
            time.sleep(.05)
        tmp = command_file.with_suffix('.tmp')
        tmp.write_text(line + rt.NL, encoding='ascii', newline='')
        tmp.replace(command_file)
    from PIL import Image
    game, t0, watch = background.Process(GAME / 'nfs5.exe', GAME), time.time(), None
    try:
        while time.time() - t0 < 45:
            if game.poll() is not None:
                r['ended'] = f'game closed itself, code {game.poll()}'
                return r
            time.sleep(.2)
            try:
                watch = watch or rt.Watch(game.pid)
            except (SystemExit, OSError):
                continue
            if (watch.u32('627E80') or 0) >= 0x10000 and watch.u32(rt.STATE) == 3:
                break
        else:
            boxes = [w for w in game.windows() if w[1] == '#32770']
            r['ended'] = f'no race within 45 s {boxes or ""}'
            return r
        r['race_s'] = round(time.time() - t0, 1)
        time.sleep(1.2)
        run = sorted((GAME / 'VRLogs').glob(f'run_{game.pid}_*'))[-1]
        for name, yaw, pitch in VIEWS:
            command(f'head {yaw} {pitch} 0 0 0')
            time.sleep(.45)
            before = set(run.glob('preview_owner_*'))
            command('snap')
            end = time.time() + 4
            while time.time() < end:
                time.sleep(.1)
                new = [f for f in set(run.glob('preview_owner_*')) - before if (f / 'snapshot.json').exists()]
                if not new:
                    continue
                try:
                    e = json.loads((new[0] / 'snapshot.json').read_text())['eyes'][0]
                    raw = (new[0] / 'eye_0.rgba').read_bytes()
                    if len(raw) == e['width'] * e['height'] * 4:
                        Image.frombytes('RGBA', (e['width'], e['height']), raw).convert('RGB').save(out / f'{n:03d}_{name}.jpg', quality=90)
                        r['views'] += 1
                        break
                except (OSError, ValueError, KeyError):
                    pass
        time.sleep(1.0)
        status = next(run.glob('status_*.json'), None)
        if status:
            try:
                j = json.loads(status.read_text(errors='replace'))
                r['ran'] = j.get('car')
                if j.get('drops'):
                    r['errors'] = f"drops {j['drops']}"
            except ValueError:
                pass
        if game.poll() is not None:
            r['ended'] = f'game closed itself, code {game.poll()}'
    finally:
        if game.poll() is None:
            game.kill()
            game.wait(10)
        for folder in (GAME / 'VRLogs').glob(f'run_{game.pid}_*'):   # the pictures are kept as .jpg
            for p in folder.glob('preview_owner_*'):
                shutil.rmtree(p, ignore_errors=True)
    log = (GAME / 'Drivers' / 'dx7' / 'dx7z.log').read_text(errors='replace')

    def last(pattern):
        m = re.findall(pattern, log)
        return m[-1] if m else None
    if v := last(r'dash check \(VrDashCheck\): (\d+) dials searched vs static, largest corner distance mean (\S+) mm, max \S+ mm, (\d+) over'):
        r['dial_frames'], r['dial_mean_mm'], r['dial_over10'] = v
    if v := last(r'check vs matched: (\d+) frames, mean (\S+) mm, max (\S+) mm'):
        r['glass_frames'], r['glass_mean_mm'], r['glass_max_mm'] = v
    if v := last(r'stereo mirror: (\d+) mirror passes.*? (\d+) batches refused.*?side mirrors (\d+) passes'):
        r['mirror_passes'], r['refused'], r['side_passes'] = v
    if v := last(r'HUD panels as drawn: (.*)'):
        r['hud'] = v
    bad = [l for l in log.split('\n') if re.search(r'failed|error|device removed', l, re.I) and 'Focus imports' not in l]
    if bad:
        r['errors'] = (r.get('errors', '') + ' ' + bad[0])[:160].strip()
    return r


def sheets(folder, per, width):
    from PIL import Image, ImageDraw, ImageFont
    rows = list(csv.DictReader(open(folder / 'report.csv', encoding='utf-8')))
    font = ImageFont.truetype(r'C:\Windows\Fonts\msyh.ttc', 15)
    made = []
    for k in range(0, len(rows), per):
        part = rows[k:k + per]
        sheet = Image.new('RGB', (len(VIEWS) * (width + 3), len(part) * (width + 22)), (15, 15, 15))
        d = ImageDraw.Draw(sheet)
        for y, r in enumerate(part):
            d.text((4, y * (width + 22) + 1), f"{r['n']} {r['name']}   dials {r['dial_mean_mm'] or '-'} mm   glass {r['glass_mean_mm'] or '-'} mm   {r['ended']}", fill=(255, 235, 120), font=font)
            for x, (view, _, _) in enumerate(VIEWS):
                p = folder / f"{int(r['n']):03d}_{view}.jpg"
                if p.exists():
                    sheet.paste(Image.open(p).resize((width, width)), (x * (width + 3), y * (width + 22) + 21))
        name = folder / f'sheet_{k // per:02d}.png'
        sheet.save(name)
        made.append(name.name)
    print('sheets', made)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out'), ap.add_argument('--sheets'), ap.add_argument('--only', default=''), ap.add_argument('--track', default='coastal')
    ap.add_argument('--from', dest='start', type=int, default=0), ap.add_argument('--count', type=int, default=999)
    ap.add_argument('--per', type=int, default=8), ap.add_argument('--width', type=int, default=240), ap.add_argument('--mirror', action='store_true')
    a = ap.parse_args()
    if a.sheets:
        return sheets(Path(a.sheets), a.per, a.width)
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    seen, cars = set(), []
    for c in rt.car_table():
        if c['name'] not in seen:
            seen.add(c['name'])
            cars.append(c)
    cars = [(n, c) for n, c in enumerate(cars) if a.only.lower() in c['name'].lower()][a.start:a.start + a.count]
    preview, enhanced = GAME / 'NFS5VRPreview.ini', GAME / 'nfs5_enhanced.ini'
    want = [(preview, 'Preview', 'Mode', 2), (preview, 'Preview', 'EyeWidth', 1400), (preview, 'Preview', 'EyeHeight', 1430), (preview, 'Preview', 'AutoArm', 1),
            (preview, 'Test', 'Control', 1), (preview, 'Test', 'Head', 1), (preview, 'VR', 'SimYaw', 0), (preview, 'VR', 'SimPitch', 0),
            (enhanced, 'Dx11', 'VrDesktopView', 1), (enhanced, 'Dx11', 'VrDashCheck', 1), (enhanced, 'Dx11', 'VrCarMirrorCheck', 1)]
    undo = [(p, s, k, rt.get_ini(p, s, k)) for p, s, k, _ in want]
    report = out / 'report.csv'
    new = not report.exists()
    try:
        for p, s, k, v in want:
            rt.set_ini(p, s, k, v)
        with open(report, 'a', newline='', encoding='utf-8') as f:
            w = csv.DictWriter(f, FIELDS)
            if new:
                w.writeheader()
            for n, c in cars:
                r = one(n, c, out, a.track, a.mirror)
                w.writerow(r)
                f.flush()
                print(n, c['name'], '|', r['ended'], '| views', r['views'], '| dials', r.get('dial_mean_mm'), '| glass', r.get('glass_mean_mm'), '|', r.get('errors', ''), flush=True)
    finally:
        shutil.copyfile(GAME / 'fe.txt.orig', GAME / 'fe.txt')
        for p, s, k, old in undo:
            rt.del_ini(p, s, k) if old is None else rt.set_ini(p, s, k, old)


if __name__ == '__main__':
    main()
