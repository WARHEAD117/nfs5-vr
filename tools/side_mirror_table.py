"""Offline: the side (door) mirror glasses of every NFS5 car and body style, from the car model files.

usage: python side_mirror_table.py [GameData\\CarModel dir] [output .hpp] [--report]

Side mirrors are exterior articles (SideMirror, SideMirrorLeft: the early cars have the driver's only, GtMirror: the
GT1's two in one; the 356 A Speedster's and the 550 Spyder's, on the front wing, are part of their Decal article, of which
only the mirror sub-images count), drawn with the exterior page (CRP 'sf' 0, tools/fsh.py; materials CarExt*: an interior
decal on the interior page can sit on the same texture coordinates). Glass and housing share it: the glass is
the triangles on one sub-image ('mis ' on most cars, 'mis1' on the 901 and 964), told apart from the housing's by
geometry: per sub-image, article and side, the group that is flattest (largest distance from its fitted plane against its
size) and faces back toward the driver. Per body style (the articles its geometry/type vars activate, as
tools/eye_points_table.py) and side (L: CRP +x, the left of the car), at the detail level the game draws from the seat:
level 2 (the 993's glass in a cockpit frame is its level 2, not 1; the 944's SideMirror repeats its level 1 at 2), else
level 1 for an article without one:
  corners  TL, TR, BL, BR (as the driver sees them, CRP x to the left) of the glass's rectangle in its fitted plane
           (s along the car's x axis, t down), CRP coordinates (x left, y up from the ground, z backward)
  outline  the glass (convex hull) in that rectangle's (s, t), 0..1, at most 8 points; the glasses are ovals
  normal   the fitted plane's normal toward the driver
  mesh     the glass triangles themselves (CRP) with their (s, t) in that rectangle (taken straight onto its plane): the
           image goes on them, not on the rectangle under the outline (the glasses are neither flat nor convex: on the
           944 the hull reached over a fold of the housing). All the side's articles that are on: the 944 draws two
           mirrors at once (SideMirror and SideMirrorLeft's coarser one, each in front in places: the stripes there are the game's)
  mask     where on that rectangle the image goes (glass_mask.py): the glass the game paints, inside the frame it paints;
           black to the edge, a frame as wide as the one it paints on the 928 and the 944
Named by the car's name (tools/car_list.py) with the half height of mirror_points_table.py for the cop cars.
"""
import sys, os, glob
from paths import CAR_MODEL
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mirror_glass_table as mg
import eye_points_table as ep
import fsh
from glass_mask import DOOR, MASK, glass_mask

MASKS = {}  # those made already: most body styles share their mirrors
ARTICLES = ('SideMirror', 'GtMirror')
DECAL, DECAL_MIRROR = 'Decal', ('mis', 'mis1')  # the wing mirrors in a Decal article: glass and housing sub-images only
MAX_MESH = 16


# The 964's model also holds a copy of its mirrors at the model's origin, left unplaced (x 0.01..0.19 m, 0.1..0.2 m above the
# ground): flatter than the placed ones, it won, and the 964s and 965s had no picture in their door mirrors. A mirror is
# outside the car: the innermost one (metres from the middle) sits at about 0.6.
INSIDE = 0.35


def side_glasses(d, A, st):
    on = lambda a: st['var'].get(ep.base_var(d, a)[0], 0) == ep.base_var(d, a)[1]
    sf = [m for m in mg.misc(d) if m['typ'] == 'sf' and m['idx'] == 0]
    if not sf: return {}
    subs = [(n, x, y, w, h) for n, t, w, h, x, y, im in fsh.images(d[sf[0]['data']:])]
    page = fsh.page(d[sf[0]['data']:])
    groups = {}
    for a in A:
        decal = a['name'] == DECAL or (a['name'].startswith(DECAL) and a['name'][len(DECAL):].isdigit())  # Decal, Decal5
        if not (a['name'].startswith(ARTICLES) or decal) or not on(a): continue
        M = ep.transform(d, a, 1)
        prims = list(mg.prims(d, a, exterior=True))
        level = 2 if any(pr['lvl'] >> 12 == 2 for pr in prims) else 1
        for pr in prims:
            if pr['lvl'] >> 12 != level or not pr['mat'].startswith('CarExt'): continue
            for t in pr['tris']:
                P = np.array([c[0] for c in t], float)
                if M is not None: P = P @ M[:3, :3] + M[3, :3]
                if abs(P[:, 0].mean()) < INSIDE: continue
                c = np.mean([cc[1] for cc in t], 0) * 256
                name = next((s[0] for s in subs if s[1] <= c[0] < s[1] + s[3] and s[2] <= c[1] < s[2] + s[4]), None)
                if name is None or (decal and name.strip() not in DECAL_MIRROR): continue
                groups.setdefault(('L' if P[:, 0].mean() > 0 else 'R', name, a['name']), []).append((P, np.array([cc[1] for cc in t], float)))
    out, glass = {}, {}
    for (side, name, art), tris in groups.items():  # per article: the 944 has two mirror articles on, glasses not quite on one plane
        # The sub-image also covers some of the housing's side wall (944: a thin strip beside the glass): only the triangles
        # facing the way of the glass (the area-weighted mean normal) within 25 degrees are the glass.
        def normal(p):
            n = np.cross(p[1] - p[0], p[2] - p[0]); return n, np.linalg.norm(n)
        N = np.array([normal(p)[0] for p, u in tris]); A_ = np.linalg.norm(N, axis=1); keep = A_ > 1e-12
        if keep.sum() < 2: continue
        Nu = N[keep] / A_[keep, None]; ref = Nu[np.argmax(A_[keep])]; Nu = Nu * np.sign(Nu @ ref)[:, None]
        mean = (Nu * A_[keep, None]).sum(0); mean /= np.linalg.norm(mean)
        tris = [t for t, k, nu in zip([t for t, k in zip(tris, keep) if k], range(keep.sum()), Nu) if nu @ mean > np.cos(np.radians(25))]
        if len(tris) < 2: continue
        P = np.concatenate([p for p, u in tris]); UV = np.concatenate([u for p, u in tris]); c = P.mean(0)
        _, sv, vt = np.linalg.svd(P - c); n = vt[2]
        if n[2] < 0: n = -n  # toward the back of the car, where the driver is
        flat = np.abs((P - c) @ n).max() / max(sv[0] / np.sqrt(len(P)), 1e-6)
        if n[2] < 0.3: continue
        glass.setdefault((side, name), []).extend(tris)
        if side not in out or flat < out[side]['flat']:
            out[side] = dict(sub=name, art=art, tris=tris, P=P, UV=UV, c=c, n=n, flat=flat)
    for side, g in out.items():
        n = g['n']; es = np.array([-1.0, 0, 0]) + n[0] * n; es /= np.linalg.norm(es)  # toward the driver's right
        et = np.cross(n, es)
        if et[1] > 0: et = -et  # down
        s, t = (g['P'] - g['c']) @ es, (g['P'] - g['c']) @ et
        seen, mesh = set(), []
        for P_, u in glass[(side, g['sub'])]:  # every article's glass on this side (one article can be on twice: 993)
            k = tuple(sorted(tuple(np.round(v, 4)) for v in P_))
            if k not in seen: seen.add(k); mesh.append((P_, u))
        plane = lambda P_: np.stack([(P_ - g['c']) @ es, (P_ - g['c']) @ et], -1)
        tri, every = np.array([plane(P_) for P_, u in g['tris']]), np.array([plane(P_) for P_, u in mesh])
        (s0, t0), (s1, t1) = every.reshape(-1, 2).min(0), every.reshape(-1, 2).max(0)
        uv = np.array([u for P_, u in g['tris']]); sub = next(q for q in subs if q[0] == g['sub'])
        key = (page[sub[2]:sub[2] + sub[4], sub[1]:sub[1] + sub[3]].tobytes(), sub[1:], np.round(tri, 5).tobytes(), np.round(uv, 5).tobytes(), np.round(every, 5).tobytes())
        if key not in MASKS: MASKS[key] = glass_mask(page, tri, uv, every, (s0, s1, t0, t1), sub, **DOOR)
        g['mask'], g['kind'] = MASKS[key]
        o = g['c'] + s0 * es + t0 * et; W, H = s1 - s0, t1 - t0
        g['corners'] = np.array([o, o + W * es, o + H * et, o + W * es + H * et])
        st_ = np.stack([(s - s0) / W, (t - t0) / H], 1)
        g['outline'] = hull8(st_)
        g['size'] = (W, H)
        g['mesh'] = [(P_, (plane(P_) - (s0, t0)) / (W, H)) for P_, u in mesh]
    return out


def hull8(pts):
    P = sorted({(round(float(a), 4), round(float(b), 4)) for a, b in pts})
    cross = lambda o, a, b: (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])
    hull = []
    for seq in (P, P[::-1]):
        h = []
        for p in seq:
            while len(h) >= 2 and cross(h[-2], h[-1], p) <= 1e-9: h.pop()
            h.append(p)
        hull += h[:-1]
    for k, sgn, val in ((0, 1, 0.0), (0, -1, 1.0), (1, 1, 0.0), (1, -1, 1.0)):  # clip to the unit square
        cut = []
        for i in range(len(hull)):
            a, b = hull[i], hull[(i + 1) % len(hull)]
            ina, inb = sgn * (a[k] - val) >= 0, sgn * (b[k] - val) >= 0
            if ina: cut.append(a)
            if ina != inb:
                f = (val - a[k]) / (b[k] - a[k]); cut.append((a[0] + f * (b[0] - a[0]), a[1] + f * (b[1] - a[1])))
        hull = cut
        if not hull: return []
    while len(hull) > 8:
        i = min(range(len(hull)), key=lambda i: abs(cross(hull[i - 1], hull[i], hull[(i + 1) % len(hull)])))
        hull.pop(i)
    return hull


def build(cm):
    rows = []
    for fn in sorted(glob.glob(os.path.join(cm, '*.crp'))):
        car = os.path.basename(fn)[:-4]
        if car.startswith(('eas', 'eden', 'postship')): continue
        d = mg.unrefpack(open(fn, 'rb').read()); A = mg.articles(d)
        for st in ep.styles(cm, car):
            on = lambda a: st['var'].get(ep.base_var(d, a)[0], 0) == ep.base_var(d, a)[1]
            P = np.concatenate([v for a in A if on(a) for v in [ep.lod_vertices(d, a, 5)] if v is not None])
            H = float((max(P[:, 1].max(), 0) - min(P[:, 1].min(), 0)) / 2)
            rows.append(dict(car=car, style=st['style'], name=st['name'], H=H, glasses=side_glasses(d, A, st)))
    return rows


def named(rows, cm):
    import car_list
    by = {(r['car'], r['style']): r for r in rows}
    out, seen = [], set()
    for c in car_list.cars(sim_dir=os.path.join(os.path.dirname(cm.rstrip('\\/')), 'Simulation', 'CarData')):
        r = by.get((c['model'], c['style']))
        if r is None: continue
        for side, g in sorted(r['glasses'].items()):
            sig = (c['name'], side, round(r['H'], 3), tuple(np.round(g['corners'].reshape(-1), 4)))
            if sig in seen: continue
            seen.add(sig)
            out.append(dict(name=c['name'], side=side, H=r['H'], g=g, model=c['model'], style=c['style'], style_name=r['name']))
    return out


def header(entries):
    lines = ['// Generated by tools/side_mirror_table.py from GameData\\CarModel\\*.crp + *.tpg, do not edit.',
             '// Side mirror glasses per car and side (L: the left of the car, CRP +x): corners TL, TR, BL, BR (as the driver sees',
             '// them) of the glass rectangle in CRP model coordinates (x left, y up from the ground, z backward, metres; the car',
             "// frame is (-x, y - H, -z) with the game's half height H at car+0x3AC, as mirror_points_table.hpp), the glass outline",
             "// in that rectangle's (s, t), 0..1 (s toward TR, t toward BL), convex, outlineCount points. Cop cars share their",
             "// civilian car's name: the entry whose half height is nearest the game's wins.",
             '// mesh: the glass triangles (meshCount, CRP, 3 vertices each) and their vertices\' (s, t) in the rectangle. mask: index in',
             '// kMasks: where on the rectangle the image goes, as the distance to its edge (glass_mask.py; MaskSize x MaskSize, rows',
             '// down t, the edge at half): on the glass the game paints, its frame stays the game\'s.',
             '#pragma once', '', '#include <cmath>', '#include <cstring>', '', 'namespace side_mirrors', '{',
             '    inline constexpr int MaxMesh = %d, MaskSize = %d;' % (MAX_MESH, MASK),
             '    struct Named { const char * name; float halfHeight; char side; float corners[12]; float outline[16]; int outlineCount;',
             '                   int meshCount; float mesh[MaxMesh * 9]; float meshSt[MaxMesh * 6]; int mask; };']
    masks = []
    for e in entries:
        m = e['g']['mask']
        if m is None: e['mask'] = -1; continue
        k = next((i for i, x in enumerate(masks) if np.array_equal(x, m)), None)
        if k is None: k = len(masks); masks.append(m)
        e['mask'] = k
    lines.append('    inline constexpr unsigned char kMasks[][MaskSize * MaskSize] = {')
    for m in masks: lines.append('        {%s},' % ','.join(str(int(v)) for v in m.reshape(-1)))
    if not masks: lines.append('        {},')
    lines.append('    };')
    lines.append('    inline constexpr Named kNamed[] = {')
    for e in entries:
        g = e['g']; sh = list(g['outline']) + [(0.0, 0.0)] * (8 - len(g['outline']))
        mesh = sorted(g['mesh'], key=lambda m: -np.linalg.norm(np.cross(m[0][1] - m[0][0], m[0][2] - m[0][0])))[:MAX_MESH]
        lines.append('        {"%s", %.3ff, \'%s\', {%s}, {%s}, %d, // %s style %d (%s), %.3f x %.3f m, sub-image %s' % (
            e['name'], e['H'], e['side'], ', '.join('%.4ff' % v for v in g['corners'].reshape(-1)), ', '.join('%.3ff, %.3ff' % p for p in sh),
            len(g['outline']), e['model'], e['style'], e['style_name'], g['size'][0], g['size'][1], g['sub']))
        lines.append('            %d, {%s},' % (len(mesh), ', '.join('%.4ff' % v for P_, st in mesh for v in P_.reshape(-1))))
        lines.append('            {%s}, %d},' % (', '.join('%.3ff' % v for P_, st in mesh for v in st.reshape(-1)), e['mask']))
    lines += ['    };',
              "    // The car's glass on side 'L' or 'R' for its name and the game's half height of the car, or nullptr.",
              '    inline const Named * Find( const char * name, float halfHeight, char side )',
              '    {',
              '        const Named * best = nullptr;',
              '        for (const auto & e : kNamed)',
              '            if (e.side == side && std::strcmp( name, e.name ) == 0 && (!best || std::fabs( halfHeight - e.halfHeight ) < std::fabs( halfHeight - best->halfHeight ))) best = &e;',
              '        return best;',
              '    }', '}', '']
    return '\n'.join(lines)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    cm = args[0] if args else CAR_MODEL
    rows = build(cm)
    if '--report' in sys.argv:
        for r in rows:
            for side, g in sorted(r['glasses'].items()):
                print('%-14s %-2d %-16s %s %-5s tris %2d flat %.3f n %s centre %s size %.3f x %.3f outline %d %s' % (r['car'], r['style'], r['name'][:16], side, g['sub'], len(g['tris']), g['flat'],
                      np.round(g['n'], 2), np.round(g['c'], 3), g['size'][0], g['size'][1], len(g['outline']), g['kind']))
    entries = named(rows, cm)
    if len(args) > 1: open(args[1], 'w', newline='\n').write(header(entries)); print('wrote', args[1], len(entries), 'glasses')


if __name__ == '__main__':
    main()
