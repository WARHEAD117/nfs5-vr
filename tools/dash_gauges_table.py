"""Offline: find the speedometer and tachometer dial faces in every NFS5 cockpit and emit the driver's table.

usage: python dash_gauges_table.py [GameData\\CarModel dir] [table .hpp] [test fixture .hpp] [--report]

Car models (GameData\\CarModel\\<car>.crp) are read with tools/mirror_glass_table.py. Each cockpit has
animated needle articles 'Needle1' (speedometer) and 'Needle2' (tachometer); a body-style variant adds
'Needle1a'/'Needle2a' on a second dial article. A needle is one triangle in its own frame, placed by its
'tr' part (4x4, row 3 = the pivot). Its dial face is the coplanar face group of a 'DecalGauge*' article
(LOD 1) whose plane passes the pivot; the face's texture (interior atlas, tpage 3, 256x256) is the dial
art. Needle1 = speedometer and Needle2 = tachometer was checked by eye on every car (odometer windows on
Needle1's dial, red zone on Needle2's).

The game's 2D HUD draws its own gauge (DashHud speedK/speedM/tach.fsh, 128x128, needle about the
image centre) in a square on the logical screen; the driver crops that square and draws it on the dial.
Per dial the table defines the dial square on the face: centred on the needle pivot, as wide as the
dial texture (the face's texture extent, or the face height for the 928 strip). Per face vertex:
(u, v) as the game submits it and (s, t) = its place in that square (s along the dial image's x, t down
it; outside 0..1 when the face is larger than the dial). 'width'/'height' are the square's sides in metres (928, GT1: the dial texture is stretched on the face), 'lift'
how far the needle stands in front of the face (the drawn square must cover the 3D needle) plus 1.5 mm,
'clip' the part of the square that lies on the face (GT1: the dial is cut at the bottom).
A car (model) lists its dials; dials of one model must be found together in one cockpit batch and at
the table's distance from each other, which tells cars apart whose dials share texture coordinates
(the 356 A speedometer has the 914 tachometer's coordinates).
"""
import sys, os, glob
from paths import CAR_MODEL
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mirror_glass_table import unrefpack, articles, prims, faces

GAUGES = ('speedometer', 'tachometer')


def needles(d):
    out = []
    for a in articles(d):
        name = a['name']
        if name.rstrip('a') not in ('Needle1', 'Needle2'): continue
        tr = [p for p in a['parts'] if p['typ'] == 'tr' and p['lvl'] == 1]
        if not tr: continue
        M = np.frombuffer(d[tr[0]['data']:tr[0]['data'] + 64], np.float32).reshape(4, 4).astype(np.float64)
        V = [np.array(c[0]) for pr in prims(d, a) if pr['lvl'] >> 12 == 1 for t in pr['tris'] for c in t]
        if not V: continue
        W = np.array(V) @ M[:3, :3] + M[3, :3]
        out.append(dict(name=name, gauge=0 if name.startswith('Needle1') else 1, pivot=M[3, :3].copy(), verts=W))
    return out


def all_needles(d):
    """Every needle triangle of the cockpit (LOD 1), placed by its 'tr' when it has one (static needles of
    the small gauges have none): texture coordinates, car positions, gauge (0 Needle1*, 1 Needle2*, -1 other)."""
    out = []
    for a in articles(d):
        name = a['name']
        if not name.startswith('Needle'): continue
        tr = [p for p in a['parts'] if p['typ'] == 'tr' and p['lvl'] == 1]
        M = np.frombuffer(d[tr[0]['data']:tr[0]['data'] + 64], np.float32).reshape(4, 4).astype(np.float64) if tr else np.eye(4)
        gauge = {'Needle1': 0, 'Needle2': 1}.get(name.rstrip('a'), -1) if tr else -1
        for pr in prims(d, a):
            if pr['lvl'] >> 12 != 1: continue
            for t in pr['tris']:
                P = np.array([c[0] for c in t]) @ M[:3, :3] + M[3, :3]
                out.append(dict(name=name, gauge=gauge, uv=[tuple(c[1]) for c in t], pos=P, pivot=M[3, :3].copy() if tr else None))
    return out


def needle_shape(n):
    """Texture coordinates (sorted) and edge lengths (sorted, metres) of a needle triangle."""
    P = n['pos']
    return tuple(sorted((round(u, 5), round(v, 5)) for u, v in n['uv'])), tuple(sorted(round(float(np.linalg.norm(P[i] - P[(i + 1) % 3])), 5) for i in range(3)))


def inside(g, Q):
    for t in g['tris']:
        A, B, C = t[2]
        v0, v1, v2 = C - A, B - A, Q - A
        d00, d01, d11, d20, d21 = v0 @ v0, v0 @ v1, v1 @ v1, v2 @ v0, v2 @ v1
        den = d00 * d11 - d01 * d01
        if abs(den) < 1e-14: continue
        v = (d11 * d20 - d01 * d21) / den; w = (d00 * d21 - d01 * d20) / den
        if v >= -1e-3 and w >= -1e-3 and v + w <= 1 + 1e-3: return t
    return None


def dial_face(needle, groups):
    """Face group under the needle pivot, DecalGauge articles first."""
    best = None
    for g in groups:
        n = g['n']; p0 = g['tris'][0][2][0]; dist = (needle['pivot'] - p0) @ n
        if abs(dist) > 0.02: continue
        tri = inside(g, needle['pivot'] - dist * n)
        if tri is None: continue
        rank = (0 if g['art'].startswith('DecalGauge') else 1, abs(dist))
        if best is None or rank < best[0]: best = (rank, g, tri)
    return best


def dial(car, needle, groups):
    found = dial_face(needle, groups)
    if not found: return None
    _, g, tri = found
    pts = {}
    for t in g['tris']:
        for pos, uv in t[0]: pts.setdefault((round(uv[0], 5), round(uv[1], 5)), set()).add(tuple(np.round(pos, 5)))
    K = [k for k, v in pts.items() if len(v) == 1]  # a coordinate on two places of the face would be ambiguous
    P = np.array([next(iter(pts[k])) for k in K]); U = np.array(K) * 256.0
    # Affine texture-pixel -> position map of the face (least squares): position = u X0 + v X1 + X2.
    A = np.hstack([U, np.ones((len(U), 1))]); X, *_ = np.linalg.lstsq(A, P, rcond=None)
    n = g['n'] / np.linalg.norm(g['n'])
    # The pivot's texture coordinate: the point of the face plane under the pivot, mapped back.
    Q = needle['pivot'] - ((needle['pivot'] - P[0]) @ n) * n
    (cu, cv), *_ = np.linalg.lstsq(X[:2].T, Q - X[2], rcond=None)
    ext = U.max(0) - U.min(0)
    side = float(min(ext))  # texture pixels: the dial image (the 928 strip: its height)
    mpp = 0.5 * (np.linalg.norm(X[0]) + np.linalg.norm(X[1]))
    off = (needle['verts'] - P[0]) @ n; piv = (needle['pivot'] - P[0]) @ n
    lift = float(max(abs(off.min()), abs(off.max()), abs(piv)))
    keys = [(k[0], k[1], float((U[i, 0] - (cu - side / 2)) / side), float((U[i, 1] - (cv - side / 2)) / side)) for i, k in enumerate(K)]
    planar = float(np.abs((P - P.mean(0)) @ n).max())
    return dict(car=car, needle=needle['name'], gauge=needle['gauge'], art=g['art'], keys=keys, size=float(side * mpp), lift=lift + 0.0015,
                width=float(np.linalg.norm(X[0]) * side), height=float(np.linalg.norm(X[1]) * side),
                mirrored=bool(np.cross(X[0], X[1])[2] < 0),  # unmirrored: image right = car -x, down = -y, right x down = +z (rearward, to the driver)
                centre=needle['pivot'], pivot_uv=(cu, cv), origin=X[0] * cu + X[1] * cv + X[2], a=X[0] * side, b=X[1] * side,
                side_px=side, ext_px=ext, planar=planar)


def car_dials(car, d):
    groups = list(faces(d))
    out = []
    for nd in sorted(needles(d), key=lambda x: x['name']):
        r = dial(car, nd, groups)
        if r: out.append(r)
    return out


def same_dial(x, y):
    if x['gauge'] != y['gauge'] or x['mirror_ok'] != y['mirror_ok'] or len(x['keys']) != len(y['keys']) or abs(x['width'] - y['width']) > 0.004 or abs(x['height'] - y['height']) > 0.004: return False
    kx = sorted(x['keys']); ky = sorted(y['keys'])
    return all(abs(a[0] - b[0]) < 1e-4 and abs(a[1] - b[1]) < 1e-4 and abs(a[2] - b[2]) < 0.025 and abs(a[3] - b[3]) < 0.025 for a, b in zip(kx, ky))


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    cm = args[0] if args else CAR_MODEL
    out = args[1] if len(args) > 1 else None
    fixture = args[2] if len(args) > 2 else None
    report = '--report' in sys.argv
    models = []; cars = []
    for fn in sorted(glob.glob(os.path.join(cm, '*.crp'))):
        car = os.path.basename(fn)[:-4]
        if car.startswith(('eas', 'eden', 'postship')): continue  # traffic cars and the transporter: never driven
        d = unrefpack(open(fn, 'rb').read())
        dials = car_dials(car, d)
        cars.append((car, d, dials))
        shapes = {}
        for n in all_needles(d):
            if n['gauge'] >= 0: shapes.setdefault(n['gauge'], set()).add(needle_shape(n))
        if report:
            for r in dials:
                print('%-14s %-8s %-11s %-11s face %3.0fx%3.0f px dial %2.0f px at uv %5.1f %5.1f size %.3f m lift %.1f mm keys %d s %.2f..%.2f t %.2f..%.2f' % (
                    car, r['needle'], GAUGES[r['gauge']], r['art'], r['ext_px'][0], r['ext_px'][1], r['side_px'], r['pivot_uv'][0], r['pivot_uv'][1], r['size'], r['lift'] * 1000,
                    len(r['keys']), min(k[2] for k in r['keys']), max(k[2] for k in r['keys']), min(k[3] for k in r['keys']), max(k[3] for k in r['keys'])))
        if not dials:
            print('%-14s no dial' % car); continue
        # One dial per gauge (a body-style variant 'a' sits elsewhere with the same texture
        # coordinates); the distance between the gauges' centres is a range over the variants.
        per = {}
        for r in dials: per.setdefault(r['gauge'], []).append(r)
        chosen = [dict(per[g][0], mirror_ok=any(r['mirrored'] for r in per[g])) for g in sorted(per)]
        dist = [float(np.linalg.norm(a['centre'] - b['centre'])) for a in per.get(0, []) for b in per.get(1, [])
                if (a['needle'][-1] == 'a') == (b['needle'][-1] == 'a')] if len(per) == 2 else []
        same = [m for m in models if len(m['dials']) == len(chosen) and all(same_dial(x, y) for x, y in zip(m['dials'], chosen))]
        if same:
            m = same[0]; m['cars'].append(car)
            for g, ss in shapes.items(): m['needles'].setdefault(g, set()).update(ss)
            if dist: m['dist'] = [min(m['dist'][0], min(dist)), max(m['dist'][1], max(dist))]
        else:
            models.append(dict(cars=[car], dials=chosen, dist=[min(dist), max(dist)] if dist else [0, 0], needles={g: set(ss) for g, ss in shapes.items()}))
        print('%-14s %s' % (car, ', '.join('%s %s (%s, %.0f px, %.3f m)' % (GAUGES[r['gauge']], r['needle'], r['art'], r['side_px'], r['size']) for r in chosen)))
    for i, a in enumerate(models):
        for b in models[i + 1:]:
            for da in a['dials']:
                for db in b['dials']:
                    ka = {(round(k[0], 4), round(k[1], 4)) for k in da['keys']}; kb = {(round(k[0], 4), round(k[1], 4)) for k in db['keys']}
                    if ka & kb: print('shared coordinates: %s %s (%.3f m) / %s %s (%.3f m)' % (' '.join(a['cars']), GAUGES[da['gauge']], da['size'], ' '.join(b['cars']), GAUGES[db['gauge']], db['size']))
    lines = ['// Generated by tools/dash_gauges_table.py from GameData\\CarModel\\*.crp (LOD 1 cockpit), do not edit.',
             '// Per dial face vertex: texture coordinate as the game submits it and its place (s right, t down) in the',
             '// dial square the HUD gauge image is drawn on (centred on the needle pivot, width x height metres: the dial',
             '// texture is stretched on the 928 and GT1 faces); lift: how',
             '// far the 3D needle stands in front of the face; clip: the part of the square on the face (s0, t0, s1, t1).',
             "// A model's dials are found together, their centres dmin..dmax metres apart.",
             '#pragma once', '', '#include "dash_gauges.hpp"', '', 'namespace dx11z::dash_gauges', '{', '    inline constexpr Key kKeys[] = {']
    first = 0; dial_rows = []; model_rows = []; needle_rows = []
    for m in models:
        firstDial = len(dial_rows)
        for r in m['dials']:
            ks = sorted(r['keys'], key=lambda k: (k[3], k[2]))
            lines.append('        // %s %s (%s %s): %d vertices%s' % (' '.join(m['cars']), GAUGES[r['gauge']], r['needle'], r['art'], len(ks), ', off-plane %.1f mm' % (r['planar'] * 1000) if r['planar'] > 1e-4 else ''))
            for i in range(0, len(ks), 4): lines.append('        ' + ' '.join('{%.5ff, %.5ff, %.4ff, %.4ff},' % k for k in ks[i:i + 4]))
            S = [k[2] for k in ks]; T = [k[3] for k in ks]
            clip = (max(0.0, min(S) - 0.02), max(0.0, min(T) - 0.02), min(1.0, max(S) + 0.02), min(1.0, max(T) + 0.02))
            dial_rows.append('        {%u, %.4ff, %.4ff, %.4ff, {%.3ff, %.3ff, %.3ff, %.3ff}, %d, %d, %d}, // %s %s%s' % (r['gauge'], r['width'], r['height'], r['lift'], *clip, first, len(ks), int(r['mirror_ok']), m['cars'][0], GAUGES[r['gauge']], ', a body style maps it mirrored' if r['mirror_ok'] else ''))
            first += len(ks)
            for uv, ln in sorted(m['needles'].get(r['gauge'], ())):
                needle_rows.append('        {%d, {%.5ff, %.5ff, %.5ff}, {%.5ff, %.5ff, %.5ff}, {%.5ff, %.5ff, %.5ff}}, // %s %s' % (
                    len(dial_rows) - 1, uv[0][0], uv[1][0], uv[2][0], uv[0][1], uv[1][1], uv[2][1], *ln, m['cars'][0], GAUGES[r['gauge']]))
        model_rows.append('        {"%s", %.4ff, %.4ff, %d, %d},' % (' '.join(m['cars']), m['dist'][0], m['dist'][1], firstDial, len(m['dials'])))
    lines += ['    };', '    inline constexpr Dial kDials[] = {'] + dial_rows + ['    };', '    inline constexpr Model kModels[] = {'] + model_rows + ['    };',
              "    // The car's own needle of each dial (Needle1/Needle2, body-style variants 'a'): one triangle, texture",
              '    // coordinates and edge lengths (metres, sorted); not drawn into the eyes while the HUD gauge covers the dial.',
              '    inline constexpr Needle kNeedles[] = {'] + needle_rows + ['    };', '}', '']
    text = '\n'.join(lines)
    if out: open(out, 'w', newline='\n').write(text)
    elif not report: print(text)
    if fixture: write_fixture(fixture, cars, models)


def write_fixture(path, cars, models):
    """Test fixture: per car every LOD 1 vertex carrying a table coordinate (the driver's candidates), by
    article, in car coordinates (x toward the driver's left, y up, z rearward), and the car's own dial
    squares (body-style variants included)."""
    keys = sorted({(k[0], k[1]) for m in models for r in m['dials'] for k in r['keys']})
    ku = np.array([k[0] for k in keys]); kv = np.array([k[1] for k in keys])
    lines = ['// Generated by tools/dash_gauges_table.py: backend test fixture (test_dash_gauges.cpp), do not edit.', '#pragma once', '',
             'namespace dash_fixture', '{', '    struct Vertex { unsigned article; float u, v, x, y, z; };',
             '    struct Square { unsigned gauge; float centre[3], a[3], b[3]; };  // point (s, t) = centre + (s - 0.5) a + (t - 0.5) b, car coordinates',
             '    // Needle triangle: square = index (in the car) of the dial it turns on, -1 for the other needles (static, small gauges).',
             '    struct NeedleTri { int square; float u[3], v[3], p[3][3]; };',
             '    struct Car { const char * name; int model; unsigned firstVertex, vertices, firstSquare, squares, firstNeedle, needles; };', '    inline constexpr Vertex kVertices[] = {']
    rows = []; sq = []; nv = 0; nt = []
    for car, d, dials in cars:
        verts = set()
        for ai, a in enumerate(articles(d)):
            for pr in prims(d, a):
                if pr['lvl'] >> 12 != 1: continue
                for t in pr['tris']:
                    for pos, uv in t:
                        if np.any((np.abs(ku - uv[0]) < 0.0008) & (np.abs(kv - uv[1]) < 0.0008)):
                            verts.add((ai, round(uv[0], 5), round(uv[1], 5), round(pos[0], 5), round(pos[1], 5), round(pos[2], 5)))
        verts = sorted(verts)
        lines.append('        // %s' % car)
        for i in range(0, len(verts), 3): lines.append('        ' + ' '.join('{%d, %.5ff, %.5ff, %.5ff, %.5ff, %.5ff},' % v for v in verts[i:i + 3]))
        model = next((i for i, m in enumerate(models) if car in m['cars']), -1)
        fs = len(sq)
        for r in dials:
            sq.append('        {%u, {%.5ff, %.5ff, %.5ff}, {%.5ff, %.5ff, %.5ff}, {%.5ff, %.5ff, %.5ff}}, // %s %s' % (r['gauge'], *r['origin'], *r['a'], *r['b'], car, r['needle']))
        fn = len(nt)
        for n in all_needles(d):
            square = -1
            if n['pivot'] is not None:
                for qi, r in enumerate(dials):
                    if r['gauge'] == n['gauge'] and np.linalg.norm(r['centre'] - n['pivot']) < 0.02: square = qi
            P = n['pos']
            nt.append('        {%d, {%.5ff, %.5ff, %.5ff}, {%.5ff, %.5ff, %.5ff}, {{%.5ff, %.5ff, %.5ff}, {%.5ff, %.5ff, %.5ff}, {%.5ff, %.5ff, %.5ff}}}, // %s %s' % (
                square, n['uv'][0][0], n['uv'][1][0], n['uv'][2][0], n['uv'][0][1], n['uv'][1][1], n['uv'][2][1], *P[0], *P[1], *P[2], car, n['name']))
        rows.append('        {"%s", %d, %d, %d, %d, %d, %d, %d},' % (car, model, nv, len(verts), fs, len(sq) - fs, fn, len(nt) - fn)); nv += len(verts)
    lines += ['    };', '    inline constexpr Square kSquares[] = {'] + sq + ['    };', '    inline constexpr NeedleTri kNeedleTris[] = {'] + nt + ['    };', '    inline constexpr Car kCars[] = {'] + rows + ['    };', '}', '']
    open(path, 'w', newline='\n').write('\n'.join(lines))


if __name__ == '__main__':
    main()
