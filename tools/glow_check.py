"""Car light glows beside the camera (the red flash next to opponents' brake lights).

The game draws a glow as one quad at the lamp, facing the camera, stretched along the lamp's second axis by that axis's
length on the screen. A lamp a few metres to the side and just in front of the camera plane has its image far outside
the picture, where that length runs away, and the quad came back across the whole view for a frame. The observer
(integration/observer.cpp, nl_glow_submit) measures both halves of the lamp and takes the shorter. With [Test]
GlowTrace=1 in NFS5VRPreview.ini it writes every glow the game sends to <game>/VRLogs/glow_trace.csv (race_test.py moves
the file into the run's folder): what the game worked with, the quad it made and what the rule did with it.

  glow_check.py TRACE.csv           the glows of a run: how many the rule shortened and by how much, by how far the lamp
                                    is from the view axis, and how much of the picture the largest quads cover as the
                                    game made them and after the rule
  glow_check.py TRACE.csv --lamps   the lamps that stay at one place in view space while the head is still: the own
                                    car's (where they are from the seat, x right, y up, z back, and their second axis)
  glow_check.py --run [--off] [--out DIR]
                                    the repro, alone, on the test copy (about 40 s): a 993 Turbo stands on the grid at
                                    Monaco (race_test.py --no-ai; its tail lamps are lit there), the simulated head is
                                    put 3 m to its left, looking ahead and 11 degrees left, and moved back centimetre by
                                    centimetre past the place where the left tail lamp is 16 cm in front of the camera
                                    plane and the end of its axis lies in that plane (13 places, a snapshot of both eyes
                                    at each). --off runs it with the rule off ([Test] GlowLimit=0): the view goes red.
                                    The lamp's place (x -0.115, y -0.466, z 1.836 m from the seat, axis 0.437, -0.002,
                                    0.078) was read from a trace with --lamps; another car needs its own numbers.
Checks of --run: the place was reached (the game's own quad covers more than 30 % of the picture there), after the rule
no glow quad covers more than 2 % of it, no eye snapshot is redder than the others, every quad was read as described.
"""
import argparse
import csv
import math
import subprocess
import sys
import time
from collections import defaultdict
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
sys.path.insert(0, str(TOOLS))
from paths import GAME, WORK  # noqa: E402
sys.path.insert(0, str(WORK / 'toolchain' / 'pylib'))
import numpy as np
from PIL import Image

LAMP, AXIS, YAW, SIDE = (-0.115, -0.466, 1.836), (0.437, -0.002, 0.078), 11.0, 3.0   # 993 Turbo, left tail lamp


def looks():
    """Head poses 'yaw,pitch,x,y,z' for race_test.py: the lamp SIDE metres to the right of the view, 26 .. 14 cm ahead."""
    f = (-math.sin(math.radians(YAW)), 0.0, -math.cos(math.radians(YAW)))   # the view's forward and right, seat axes
    r = (math.cos(math.radians(YAW)), 0.0, -math.sin(math.radians(YAW)))
    out = []
    for i in range(13):
        d = 0.26 - 0.01 * i
        c = [LAMP[k] - d * f[k] - SIDE * r[k] for k in range(3)]
        out.append('%.1f,0,%.4f,0,%.4f' % (YAW, c[0], c[2]))
    return ';'.join(out)


def read(path):
    with open(path, newline='') as fh:
        rd = csv.reader(fh)
        head = next(rd)
        rows = [[float(v) for v in r] for r in rd if len(r) == len(head) and '' not in r]   # the last row may be cut off
    return {k: i for i, k in enumerate(head)}, np.array(rows[::2])   # two sprites per lamp: the same numbers twice


def clip_area(poly, hx, hy):
    """Area of a polygon cut to |x| <= hx, |y| <= hy."""
    def cut(p, a, b, c):
        out = []
        for i in range(len(p)):
            s, e = p[i - 1], p[i]
            ds, de = a * s[0] + b * s[1] - c, a * e[0] + b * e[1] - c
            if ds <= 0:
                out.append(s)
            if (ds < 0) != (de < 0) and ds != de:
                t = ds / (ds - de)
                out.append((s[0] + t * (e[0] - s[0]), s[1] + t * (e[1] - s[1])))
        return out
    for a, b, c in ((1, 0, hx), (-1, 0, hx), (0, 1, hy), (0, -1, hy)):
        poly = cut(poly, a, b, c)
        if not poly:
            return 0.0
    return abs(sum(poly[i - 1][0] * poly[i][1] - poly[i][0] * poly[i - 1][1] for i in range(len(poly)))) / 2


def analyse(path, quiet=False):
    """-> dict: counts, and the largest share of the picture a quad covers as the game made it / after the rule."""
    c, A = read(path)
    say = (lambda *a: None) if quiet else print
    col = lambda k: A[:, c[k]]
    d1 = -col('z1')
    front = d1 > 0
    state = col('state').astype(int)
    fac = col('factor')
    # sent on to the renderer and drawn by it: z at least 0 with the near plane it has, and with the game's own
    drawn = front & (col('flatZ') >= 0) & (col('zNow') >= 0) & (state != 3)
    res = {'glows': len(A), 'drawn': int(drawn.sum()), 'odd': int((state == 2).sum()), 'broken': int((state == 3).sum())}
    say('%d lamp glows, %d of them drawn (in front of the camera plane, z at least 0); read otherwise than described: %d, not finite: %d' % (
        len(A), res['drawn'], res['odd'], res['broken']))
    safe = np.where(front, d1, 1)
    theta = np.degrees(np.arctan(np.hypot(col('x1') / safe, col('y1') / safe)))
    say('what the rule does to the long side of a drawn quad, by the lamp\'s angle from the view axis:')
    for name, lo, hi in (('up to 20 degrees', 0, 20), ('20 to 37.5 (a 4:3 picture ends there)', 20, 37.5), ('37.5 to 55', 37.5, 55), ('55 to 75', 55, 75), ('beyond 75', 75, 91)):
        m = drawn & (theta >= lo) & (theta < hi)
        if not m.any():
            say('  %-38s none' % name)
            continue
        k = fac[m]
        say('  %-38s %7d glows  shorter by more than 1 %%: %6.2f %%, by more than 5 %%: %6.2f %%; shortest: x %.4f' % (
            name, m.sum(), 100 * (k < .99).mean(), 100 * (k < .95).mean(), k.min()))
    res['in_picture_cut'] = float(1 - fac[drawn & (theta < 37.5)].min()) if (drawn & (theta < 37.5)).any() else 0.0
    # the share of the picture a quad covers: its corners at the lamp's depth against the game camera's own field of
    # view there (half angle in the trace; taken as high as wide, as an eye's picture nearly is)
    u = A[:, c['u0x']:c['u0x'] + 8].reshape(-1, 4, 2)
    x1, y1, x2, y2, z1, z2 = (col(k) for k in ('x1', 'y1', 'x2', 'y2', 'z1', 'z2'))
    fov = col('fov')
    far = np.sqrt(np.max(np.sum(u ** 2, 2), 1))
    idx = np.where(drawn & (far > 0.6))[0]
    cov = np.zeros((len(idx), 2))
    for n, i in enumerate(idx):
        g = np.array([x2[i] / z2[i] - x1[i] / z1[i], y2[i] / z2[i] - y1[i] / z1[i]]) if z2[i] != 0 else np.array([1.0, 0.0])
        size = float(np.hypot(*g))
        e = g / size if size > 0 and math.isfinite(size) else np.array([1.0, 0.0])
        t = math.tan(math.radians(fov[i] if fov[i] > 0 else 45.0)) * d1[i]
        centre = np.array([x1[i], y1[i]])
        for j, k in enumerate((1.0, fac[i])):
            cov[n, j] = clip_area([tuple(centre + v - (1 - k) * (v @ e) * e) for v in u[i]], t, t) / (4 * t * t)
    res['cover_game'] = float(cov[:, 0].max()) if len(idx) else 0.0
    res['cover_rule'] = float(cov[:, 1].max()) if len(idx) else 0.0
    say('drawn quads reaching more than 0.6 m from their lamp: %d; the largest covers %.1f %% of the picture as the game made it, %.1f %% after the rule' % (
        len(idx), 100 * res['cover_game'], 100 * res['cover_rule']))
    for lim in (.02, .3):
        say('   covering more than %2.0f %% of the picture: %d as the game made them, %d after the rule' % (lim * 100, (cov[:, 0] > lim).sum(), (cov[:, 1] > lim).sum()))
    for o in np.argsort(-cov[:, 0])[:5]:
        i = idx[o]
        if cov[o, 0] <= 0:
            break
        say('   lamp %.2f m to the side, %.3f m ahead (end of its axis %.3f m), lit %.2f, type %d: L kept x %.4f, long side x %.4f, cover %.1f %% -> %.1f %%' % (
            math.hypot(x1[i], y1[i]), d1[i], -z2[i], A[i, c['lit']], A[i, c['type']], A[i, c['kept']], fac[i], 100 * cov[o, 0], 100 * cov[o, 1]))
    return res


def lamps(path):
    seen = defaultdict(list)
    with open(path, newline='') as fh:
        for r in csv.DictReader(fh):
            if None in r.values() or '' in r.values():
                continue
            seen[(r['type'], round(float(r['x1']), 2), round(float(r['y1']), 2), round(float(r['z1']), 2))].append(r)
    for key, rs in sorted(seen.items(), key=lambda kv: -len(kv[1]))[:12]:
        r = rs[0]
        print('type %s at x %.3f y %.3f z %.3f  axis 2 (%.3f, %.3f, %.3f)  lengths %s / %s  lit %.2f..%.2f  %d rows over %.1f s' % (
            key[0], float(r['x1']), float(r['y1']), float(r['z1']), *(float(r[a + '2']) - float(r[a + '1']) for a in 'xyz'), r['a1'], r['a2'],
            min(float(x['lit']) for x in rs), max(float(x['lit']) for x in rs), len(rs), (int(rs[-1]['ms']) - int(rs[0]['ms'])) / 1000))


def run(a):
    out = Path(a.out) if a.out else GAME / 'VRLogs' / 'race_tests' / ('glow_check_' + time.strftime('%Y%m%d_%H%M%S'))
    cmd = [sys.executable, str(TOOLS / 'race_test.py'), '--background', '--track', 'monaco3', '--laps', '1', '--car', '993Tcoupe36', '--field', '993Tcoupe36', '--no-ai',
           '--seconds', '26', '--looks', looks(), '--look-every', '1.2', '--snaps', '--ini', 'preview:Test:GlowTrace=1', '--out', str(out)]
    if a.off:
        cmd += ['--ini', 'preview:Test:GlowLimit=0']
    done = subprocess.run(cmd, capture_output=True, text=True)
    (out / 'race_test.log').write_text(done.stdout + done.stderr, encoding='utf-8')
    print(''.join(line + '\n' for line in done.stdout.splitlines() if line.startswith(('ok ', 'FAIL', 'folder'))), end='')
    trace = out / 'glow_trace.csv'
    if not trace.exists():
        print('FAIL  no glow trace written')
        return 1
    res = analyse(trace)
    snaps = sorted(out.glob('snap_*.png'))
    excess = [float(np.asarray(Image.open(p).convert('RGB')).astype(float)[..., 0].mean() - np.asarray(Image.open(p).convert('RGB')).astype(float)[..., 1].mean()) for p in snaps]
    base = float(np.median(excess)) if excess else 0.0
    worst = max(excess) - base if excess else 0.0
    checks = [('the place was reached: the game\'s own quad covers more than 30 % of the picture', res['cover_game'] > .3, '%.1f %%' % (100 * res['cover_game'])),
              ('every glow quad read as described', res['odd'] == 0, '%d read otherwise' % res['odd'])]
    if a.off:
        print('rule off: the red view is what this run shows (reddest eye snapshot: red over green %.0f above the others)' % worst)
    else:
        checks += [('after the rule no glow quad covers more than 2 % of the picture', res['cover_rule'] <= .02, '%.2f %%' % (100 * res['cover_rule'])),
                   ('no eye snapshot redder than the others', bool(snaps) and worst <= 10, 'red over green at most %.1f above the median of %d snapshots' % (worst, len(snaps)))]
    for name, ok, detail in checks:
        print(('ok    ' if ok else 'FAIL  ') + name + ': ' + detail)
    print('folder:', out)
    return 0 if all(ok for _, ok, _ in checks) and done.returncode == 0 else 1


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('trace', nargs='?')
    ap.add_argument('--lamps', action='store_true')
    ap.add_argument('--run', action='store_true')
    ap.add_argument('--off', action='store_true')
    ap.add_argument('--out')
    a = ap.parse_args()
    if a.run:
        return run(a)
    if not a.trace:
        ap.error('a trace file, or --run')
    if a.lamps:
        lamps(a.trace)
    else:
        analyse(a.trace)
    return 0


if __name__ == '__main__':
    sys.exit(main())
