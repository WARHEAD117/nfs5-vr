"""How much the car shadows flicker in the eyes: reads shadow_trace.csv of a race_test.py run that sent `set shadowtrace 1`.

Usage: shadow_flicker.py RUN_FOLDER [RUN_FOLDER ...] [--list | --list10]

A car's shadow is a patch of (mostly four) white quads lying on the road under the car, drawn one after another (seen
with `set shadowpaint 1`, which tints them red; the black ten-vertex strips are tyre marks, not shadows). The render
driver counts, for every such quad of every frame and both eyes, against the finished picture (cars drawn), the samples of it
that are seen, the samples it covers without a depth test, and the samples seen if depth-tested 5 or 10 cm above the road. The quads of one car are summed,
the car followed from frame to frame. Part = drawn / covered. A flicker: the seen samples jump by more than a
fifth and spring back within two frames, or a slow change is undone at a stroke (saw tooth); a steering wheel or
mirror that sweeps across does neither. Counted per 1000 frames of one car and
eye, per distance, as drawn / 5 cm / 10 cm, each way compared with its own neighbours in time. --list shows some of those
as drawn, --list10 of those at 10 cm.
"""
import csv, sys
from pathlib import Path

BINS = [(0, 15), (15, 30), (30, 45), (45, 60), (60, 80), (80, 120)]


def load(run):
    rows = []
    for r in csv.DictReader(open(Path(run) / 'shadow_trace.csv')):
        try:
            rows.append({k: float(v) for k, v in r.items()})
        except (TypeError, ValueError):
            pass   # the line being written when the game was stopped
    # Frames in which the vertex buffer started over could not be counted to the end: left out (about one in 75), the
    # others numbered on without a gap.
    good = sorted({r['flip'] for r in rows} - {r['flip'] for r in rows if r['split'] == 2})
    number = {f: n for n, f in enumerate(good)}
    return [{**r, 'flip': number[r['flip']]} for r in rows if r['flip'] in number]


def cars(rows):
    """Per frame the shadows, one entry per car: the sums over its quads."""
    by = {}
    for r in rows:
        if r['vertices'] == 4 and r['flat5cm'] > 0:
            by.setdefault(int(r['flip']), []).append(r)
    for f in sorted(by):
        out = []
        for r in by[f]:
            g = out[-1] if out else None
            if g and r['order'] - g['last'] == 1 and g['quads'] < 4 and abs(r['near'] - g['near']) < 4 and r['x0'] < g['x1'] + 4 and r['x1'] > g['x0'] - 4:
                g['last'] = r['order']
                g['quads'] += 1
                for k in COUNTS:
                    g[k] += r[k]
                g['near'], g['x0'], g['x1'] = min(g['near'], r['near']), min(g['x0'], r['x0']), max(g['x1'], r['x1'])
                g['y0'], g['y1'] = min(g['y0'], r['y0']), max(g['y1'], r['y1'])
            else:
                out.append({**r, 'last': r['order'], 'quads': 1})
        yield f, out


COUNTS = [k + e for k in ('drawn', 'covers', 'pull10_', 'pull40_') for e in '01']
KINDS = ('drawn', 'pull10_', 'pull40_')   # as drawn, 5 cm, 10 cm


def tracks(rows):
    live = []   # [last frame, entries]
    for f, now in cars(rows):
        free, still = list(now), []
        for t in live:
            last = t[-1]
            c = [g for g in free if int(last['flip']) == f - 1 and g['quads'] == last['quads'] and abs(g['near'] - last['near']) < 1.2
                 and abs(g['x0'] + g['x1'] - last['x0'] - last['x1']) < 60]
            if c:
                m = min(c, key=lambda g: abs(g['near'] - last['near']) * 20 + abs(g['x0'] + g['x1'] - last['x0'] - last['x1']))
                free = [g for g in free if g is not m]
                t.append(m)
                still.append(t)
            elif len(t) > 12:
                yield t
        live = still + [[g] for g in free]
    yield from (t for t in live if len(t) > 12)


def steady(c):
    return min(c) > .8 * max(c)


def flicker(n, i):
    """A jump in frame i that springs back (one or two frames long), or a slow change undone at a stroke (saw tooth)."""
    size = max(n[i - 4:i + 4])
    up = n[i] - n[i - 1]
    if abs(up) < .2 * size:
        return False
    back = [n[i + 1] - n[i], n[i + 2] - n[i]]
    if any(abs(v) > .7 * abs(up) and v * up < 0 for v in back):
        return True
    slope = [n[i - k] - n[i - k - 1] for k in (1, 2, 3)]
    return all(v * up < 0 for v in slope)


LIST = 0


def flickers(rows):
    """Per distance [frames, flickers as drawn, 5 cm, 10 cm, part drawn]; the list of those as drawn."""
    stat, left = {b: [0, 0, 0, 0, 0.0] for b in BINS}, []
    for t in tracks(rows):
        for e in '01':
            series = [[g[k + e] for g in t] for k in KINDS]
            for i in range(4, len(t) - 3):
                b = next((b for b in BINS if b[0] <= t[i]['near'] < b[1]), None)
                if not b or max(s[i] for s in series) < 100 or not steady([g['covers' + e] for g in t[i - 4:i + 4]]):
                    continue   # quads wrongly put together, a shadow at the picture's edge
                s = stat[b]
                s[0] += 1
                s[4] += series[0][i] / max(x[i] for x in series)
                for k, n in enumerate(series):   # each way against its own neighbours in time
                    if flicker(n, i):
                        s[1 + k] += 1
                        if k == LIST:
                            left.append((t[i], e, n[i - 4:i + 4]))
    return stat, left


def main():
    global LIST
    LIST = 2 if '--list10' in sys.argv else 0
    for run in [a for a in sys.argv[1:] if not a.startswith('--')]:
        rows = load(run)
        stat, left = flickers(rows)
        print(f'{run}: {len(rows)} rows')
        print('  distance   frames of a car   mean part drawn   flickers per 1000 frames: as drawn /  5 cm / 10 cm')
        for b, (n, f0, f5, f10, p) in stat.items():
            if n:
                print(f'  {b[0]:3}-{b[1]:3} m {n:10} {p / n:18.2f} {1000 * f0 / n:34.1f} / {1000 * f5 / n:5.1f} / {1000 * f10 / n:5.1f}')
        if '--list' in sys.argv or '--list10' in sys.argv:
            for g, e, w in left[::max(1, len(left) // 14)][:14]:
                print(f"    flip {g['flip']:.0f} {g['near']:.1f} m covers {g['covers' + e]:.0f} steps {g['steps']:.0f} box {g['x1'] - g['x0']:.0f}x{g['y1'] - g['y0']:.1f} quads {g['quads']}: " + ' '.join(f'{v:.0f}' for v in w))


if __name__ == '__main__':
    main()
