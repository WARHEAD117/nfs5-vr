"""Every track driven by the game's AI in the background, every frame looked at for something that flashes.

Usage: track_check.py --out DIR [--tracks a,b,...] [--extra '--mirror'] [--seconds N] [--name suffix]
       track_check.py --scan tiles.bin [...]                     only the flash scan

Each race is a race_test.py --background run (its checks count: crash, frames without eyes, red flash, ...), in the
cockpit with a still head, 120 frames a second, to the finish (or --seconds). With NFS5_PROBE_TILES=1 the observer keeps
32 x 32 samples of both eyes of every frame (tiles.bin). Flash: a sample that jumps in one frame (or two) and is back
where it was in the next; a frame is listed when many samples of one eye do so together, and apart when only one eye
does. Thin things passing close by do that to a few samples, so a small number is normal. summary.csv: one line a race.
"""
import argparse, csv, json, os, subprocess, sys, time
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
from paths import GAME  # noqa: E402
REC = 8 + 32 * 96 * 4
MANY = 26    # samples of one eye's 1024 that flash in the same frame: 2.5 % of the picture


def samples(path):
    """The records in the order of their frames: a frame's samples are read back some frames later, now and then after
    the next one's, and a pair the wrong way round looks like a flash."""
    import numpy as np
    raw = np.fromfile(path, dtype=np.uint8)
    raw = raw[:len(raw) // REC * REC].reshape(-1, REC)
    return raw[np.argsort(raw[:, :4].copy().view(np.uint32)[:, 0], kind='stable')]


def scan(path, many=MANY):
    """[(frame number in file, flip, samples left, samples right, kind)], frames, flips without new eyes."""
    import numpy as np
    raw = samples(path)
    n = len(raw)
    if n < 10:
        return [], n, 0
    head = raw[:, :8].copy().view(np.uint32)
    flips, flags = head[:, 0], head[:, 1]
    out, step = [], 2000
    for s in range(0, n, step):
        a, b = max(0, s - 2), min(n, s + step + 3)
        px = raw[a:b, 8:].reshape(b - a, 32, 96, 4)[:, :, :64, :3].astype(np.int16)
        lum = (px[..., 0] * 3 + px[..., 1] * 6 + px[..., 2]) / 10
        for i in range(2, b - a - 3):
            k = a + i
            if not s <= k < s + step or not all(flags[k + d] & 1 for d in (-1, 0, 1, 2)):
                continue
            for length in (1, 2):
                before, after = lum[i - 1], lum[i + length]
                here = lum[i:i + length]
                same = np.abs(before - after) < 14
                off = np.minimum(np.abs(here - before).min(0), np.abs(here - after).min(0))
                hit = same & (off > 26)
                left, right = int(hit[:, :32].sum()), int(hit[:, 32:].sum())
                if max(left, right) >= many:
                    out.append((k, int(flips[k]), left, right, 'one eye' if min(left, right) * 4 < max(left, right) else 'both eyes'))
                    break
    return out, n, int(((flags & 1) == 0).sum())


def strips(path, hits, out, most=14):
    """The samples two frames before to three after each flash (the worst ones), left eye above right eye."""
    import numpy as np
    from PIL import Image
    raw = samples(path)
    rows = []
    for k, flip, *_ in sorted(sorted(hits, key=lambda h: -max(h[2], h[3]))[:most]):
        px = raw[k - 2:k + 4, 8:].reshape(6, 32, 96, 4)[:, :, :64, :3]
        rows.append(np.concatenate([np.concatenate([f, np.zeros((32, 1, 3), np.uint8)], 1) for f in px], 1))
        rows.append(np.zeros((1, rows[-1].shape[1], 3), np.uint8))
    if rows:
        im = Image.fromarray(np.concatenate(rows, 0))
        im.resize((im.width * 4, im.height * 4), Image.NEAREST).save(out)


def phases(run, flip_list):
    """What the race was doing at those flips: from probe.bin's clock and race_test's timeline (seconds after the launch)."""
    import struct
    d = (run / 'probe.bin').read_bytes()
    first = struct.unpack_from('<II', d, 0)[1]
    at = {struct.unpack_from('<I', d, i)[0]: (struct.unpack_from('<I', d, i + 4)[0] - first) / 1000 for i in range(0, len(d) - 23, 24)}
    return [at.get(f) for f in flip_list]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--out'), ap.add_argument('--tracks', default=''), ap.add_argument('--extra', default=''), ap.add_argument('--name', default='')
    ap.add_argument('--seconds', type=int, default=0), ap.add_argument('--car', default='993Tcoupe36'), ap.add_argument('--scan', nargs='*')
    a = ap.parse_args()
    if a.scan:
        for f in a.scan:
            hits, n, held = scan(f)
            print(f, n, 'frames,', held, 'without new eyes,', len(hits), 'flashing:', hits[:12])
        return
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    listing = subprocess.run([sys.executable, str(TOOLS / 'race_test.py'), '--tracks'], capture_output=True, text=True).stdout
    names = [t for t in a.tracks.split(',') if t] or [l.split()[0] for l in listing.splitlines() if l.strip()]
    summary = out / 'summary.csv'
    new = not summary.exists()
    with open(summary, 'a', newline='', encoding='utf-8') as f:
        w = csv.writer(f)
        if new:
            w.writerow(['race', 'reached', 'raced_s', 'frames', 'no_new_eyes', 'flashes', 'one_eye', 'worst', 'hitches', 'failed checks'])
        for t in names:
            tag = t + a.name
            cmd = [sys.executable, str(TOOLS / 'race_test.py'), '--background', '--track', t, '--car', a.car, '--field', a.car, '--laps', '1', '--after', '4', '--snap-every', '12',
                   '--ini', 'preview:Preview:EyeWidth=1200', '--ini', 'preview:Preview:EyeHeight=1226', '--ini', 'preview:VR:PaceHz=120', '--out', str(out / tag)]
            if a.seconds:
                cmd += ['--seconds', str(a.seconds)]
            cmd += a.extra.split()
            t0 = time.time()
            with open(out / f'{tag}.log', 'w', encoding='utf-8', errors='replace') as log:
                try:
                    subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, env={**os.environ, 'NFS5_PROBE_TILES': '1'}, timeout=900)
                except subprocess.TimeoutExpired:
                    log.write('\nFAIL  timeout\n')
            failed, hits, n, held, r = [], [], 0, 0, {}
            try:
                r = json.loads((out / tag / 'result.json').read_text())
                failed = [c['check'] for c in r['checks'] if not c['ok'] and not (a.seconds and c['check'] == 'race finished')]
                tiles = GAME / 'VRLogs' / Path(r['run_folder']).name / 'tiles.bin'
                if tiles.exists():
                    hits, n, held = scan(tiles)
                    when = phases(tiles.parent, [h[1] for h in hits])
                    hits = [[*h, w] for h, w in zip(hits, when)]
                    (out / tag / 'flashes.json').write_text(json.dumps(hits))
                    strips(tiles, [h[:5] for h in hits], out / tag / 'flashes.png')
                    tiles.unlink()
                for p in tiles.parent.glob('preview_owner_*'):
                    for q in p.iterdir():
                        q.unlink()
                    p.rmdir()
            except (OSError, ValueError, KeyError) as e:
                failed.append(f'no result: {e}')
            worst = max(hits, key=lambda h: max(h[2], h[3])) if hits else ''
            w.writerow([tag, r.get('reached'), r.get('raced_seconds'), n, held, len(hits), sum(h[4] == 'one eye' for h in hits), worst, r.get('hitches'), '; '.join(failed)])
            f.flush()
            print(tag, r.get('reached'), r.get('raced_seconds'), 's', n, 'frames', len(hits), 'flashing', worst, 'failed:', failed, f'({time.time() - t0:.0f} s)', flush=True)


if __name__ == '__main__':
    main()
