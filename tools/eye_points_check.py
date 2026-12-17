"""Offline check of the VR eye point table (no game run).

usage: python eye_points_check.py [GameData\\CarModel dir] [integration\\eye_points_table.hpp]

Rebuilds the table with tools/eye_points_table.py, prints it per car with the roof clearance (stock camera and
table eye), the calibration residuals (356_1: stock is right; 550: the user's saved seat +0.150 up, +0.016 forward),
and checks that the generated header matches and that the runtime lookup (|x|, y, z within 5e-4, float32) finds
every style's base offset, including the mirrored x of 0x441E1F. Exit code 1 on a mismatch.
"""
import sys, os, re
from paths import CAR_MODEL
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import eye_points_table as ept


def header_entries(path):
    text = open(path, encoding='utf-8').read()
    return [tuple(float(v) for v in m.groups()) for m in re.finditer(r'\{(-?[\d.]+)f, (-?[\d.]+)f, (-?[\d.]+)f, ([+-][\d.]+)f, ([+-][\d.]+)f\}', text)]


def find(entries, offset):
    f = np.float32; o = [f(v) for v in offset]; x = -o[0] if o[0] < 0 else o[0]
    same = lambda a, b: abs(f(a) - f(b)) < f(5e-4)
    return next((e for e in entries if same(x, e[0]) and same(o[1], e[1]) and same(o[2], e[2])), None)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    cm = sys.argv[1] if len(sys.argv) > 1 else CAR_MODEL
    hpp = sys.argv[2] if len(sys.argv) > 2 else os.path.join(here, '..', 'integration', 'eye_points_table.hpp')
    rows, k = ept.build(cm); table = ept.groups(rows)
    ok = True
    print('rule: eye = mean driver head centre %+.3f m up, %.3f m behind the wheel hub; open cockpit with the screen top < %.2f m over'
          ' that eye: %.3f m over the screen; >= %.2f m under the roof' % (k['k_up'], k['k_back'], ept.OPEN_LOW, k['open_margin'], ept.ROOF_MIN))
    print('\n%-14s %-34s %7s %7s  %-24s %s' % ('car', 'styles', 'up', 'fwd', 'roof clearance m', 'notes'))
    entry = {id(r): t for t in table for r in t['rows']}
    by_car = {}
    for r in rows: by_car.setdefault(r['car'], []).append(r)
    for car, rs in by_car.items():
        for t in sorted({id(entry[id(r)]): entry[id(r)] for r in rs}.values(), key=lambda t: min(r['style'] for r in t['rows'] if r['car'] == car)):
            mine = [r for r in rs if entry[id(r)] is t]
            closed = [r for r in mine if not r['open']]
            if closed:
                lo = min(closed, key=lambda r: r['clear'] - r['final'][1])
                roof = '%.3f (stock %.3f)' % (lo['clear'] - lo['final'][1], lo['stock_clear'] - lo['cam'][1])
                if len(closed) < len(mine): roof += ' +open'
            else: roof = 'open'
            notes = sorted({n for r in mine for n in r['notes']})
            if any(r not in t['used'] for r in mine): notes.append('shares the entry of ' + ept.label(t['used']))
            if t['spread'] > 0.01 and all(r in t['used'] for r in mine): notes.append('styles/cars sharing it differ by %.3f' % t['spread'])
            names = '/'.join(r['name'] if r['name'] != '-' else 's%d' % r['style'] for r in mine)
            print('%-14s %-34s %+7.3f %+7.3f  %-24s %s' % (car, names[:34], t['up'], t['fwd'], roof, '; '.join(notes)))
    print()
    for car, up, fwd, got_up, got_fwd, b_up, b_fwd in ept.calibration(rows, table):
        print('calibration %-6s wanted up %+.3f fwd %+.3f | table %+.3f %+.3f | residual %+.3f %+.3f | driver body alone %+.3f %+.3f' % (
            car, up, fwd, got_up, got_fwd, got_up - up, got_fwd - fwd, b_up, b_fwd))
    # Camera frame check: the driver logged the 356_1 mirror glass centre in level camera space (dx7z.log, runs of 2026-10-22).
    from mirror_glass_table import unrefpack, glass_triangles
    ref = next(r for r in rows if r['car'] == '356_1' and r['style'] == 0)
    d = unrefpack(open(os.path.join(cm, '356_1.crp'), 'rb').read())
    g = np.concatenate([t[2] for _, _, tris in glass_triangles('356_1', d) for t in tris]); g = (g.min(0) + g.max(0)) / 2
    seen = np.array([-(g[0] - ref['cam'][0]), g[1] - ref['cam'][1], -(g[2] - ref['cam'][2])]); logged = np.array([0.294, 0.004, 0.500])
    print('356_1 mirror glass in camera space: model %s, logged %s, difference %.1f mm' % (seen.round(3), logged, 1000 * np.linalg.norm(seen - logged)))
    if np.linalg.norm(seen - logged) > 0.005: print('FRAME: car frame / H mismatch'); ok = False
    bad = [r for r in rows if not r['open'] and r['clear'] - r['final'][1] < ept.ROOF_MIN - 1e-6 and r in entry[id(r)]['used']]
    for r in bad: print('ROOF: %s %s eye %.3f under the roof' % (r['car'], r['name'], r['clear'] - r['final'][1])); ok = False
    if os.path.exists(hpp):
        entries = header_entries(hpp)
        if len(entries) != len(table): print('HEADER: %d entries, generator %d (regenerate)' % (len(entries), len(table))); ok = False
        for r in rows:
            t = entry[id(r)]
            for sign in (1, -1):
                e = find(entries, (sign * r['key'][0], r['key'][1], r['key'][2]))
                if e is None or abs(e[3] - round(t['up'], 3)) > 1e-6 or abs(e[4] - round(t['fwd'], 3)) > 1e-6:
                    print('HEADER: %s %s offset %s -> %s, generator %+.3f %+.3f' % (r['car'], r['name'], r['key'], e, t['up'], t['fwd'])); ok = False
        print('header %s: %d entries, every style found (x and -x)%s' % (hpp, len(entries), '' if ok else ' - MISMATCH'))
    else:
        print('no header at', hpp); ok = False
    sys.exit(0 if ok else 1)


if __name__ == '__main__':
    main()
