"""Offline: the cockpit rear-view mirror glass of every NFS5 car and body style, from the car model files.

usage: python mirror_points_table.py [GameData\\CarModel dir] [output .hpp] [--report]

The glass is placed from the car model files, never from what the game draws: per body style (tpg [style<n>],
the articles its geometry/type vars activate, as tools/eye_points_table.py) the glass face of mirror_glass_table.py's
search among the active articles, at LOD 2 when the article has it (the cockpit draws LOD 2: the 914, 930, 993 and
996 glasses the driver matched in game were all LOD 2), else LOD 1. Its rectangle in the glass plane (s along the
car's x axis, t down) is stored as four CRP corners (x left, y up from the ground, z backward). The 993's LOD 2
glass is one textured rectangle with its housing: it is cut to the part whose texture is the LOD 1 glass.
At runtime the observer turns them into the car frame of eye_points_table.py with the game's own half height H of
the car (car+0x3AC, written by 0x445090): car = (-x, y - H, -z). H depends on which roof parts the game counts (the
356 A Cabrio's soft top has no LOD 5 and still counts, the Speedster's does not), so it is read, not rebuilt here.
Runtime key: the base cockpit camera offset (|x|, y, z) as eye_points.hpp; styles sharing a key and a glass share
an entry. Different glasses on one key (959 and 993) are told apart by the car's half width and length
(car+0x3A8, +0x3B0; here the active LOD 5 articles' bounds with the origin, as 0x43DE90): the nearest wins.
Checked in game with [Dx11] VrCarMirrorCheck=1 (the glass matched in the game's TL against this one, per frame).
Visible glass (glass_mask.py): the mirror image goes on all the glass's triangles (`mesh`; `visible` is the rectangle round
them), but only where the game paints the glass (interior page, CRP 'sf' 1, tools/fsh.py: black, inside a light frame or a
transparent one that shows the housing: 901, 930, 959, 964, 993, 996, ...) and a narrow frame inside its edge (`mask`).
(Before: the two big triangles of a rectangular glass left its ends black on the 901, 959, 964 and 356 A Speedster, and the
930's, 993's and Boxster's image had next to no frame.) The 993 and GT2 are not flat (10 mm from front to back): a flat
picture went through the glass.
"""
import sys, os, glob
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mirror_glass_table as mg
import eye_points_table as ep
import fsh
from glass_mask import INSIDE, MASK, glass_mask
from paths import CAR_MODEL

SAME_GLASS = 0.001
_masks = {}  # those made already
_pages = {}


def rectangle(tris):
    """corners TL, TR, BL, BR (as the driver sees them: CRP x is to the left) of the glass rectangle, CRP"""
    P = np.array([c[0] for t, _, _ in tris for c in t], float)
    N = np.mean([n for _, n, _ in tris], 0); N /= np.linalg.norm(N)
    es = np.array([-1.0, 0, 0]) + N[0] * N; es /= np.linalg.norm(es)  # toward the driver's right
    et = np.cross(N, es)
    if et[1] > 0: et = -et  # down
    c = P.mean(0); s, t = (P - c) @ es, (P - c) @ et
    o = c + s.min() * es + t.min() * et; a = (s.max() - s.min()) * es; b = (t.max() - t.min()) * et
    return np.array([o, o + a, o + b, o + a + b])


def cropped(tris, uvbox):
    """corners of the part of a textured rectangle whose texture is uvbox (u0, u1, v0, v1), CRP"""
    P = np.array([c[0] for t, _, _ in tris for c in t], float); UV = np.array([[c[1][0], c[1][1], 1.0] for t, _, _ in tris for c in t])
    A = np.linalg.lstsq(UV, P, rcond=None)[0]
    u0, u1, v0, v1 = uvbox
    Q = np.array([[u, v, 1.0] for v in (v0, v1) for u in (u0, u1)]) @ A
    top = sorted(Q, key=lambda p: -p[1])[:2]; bottom = sorted(Q, key=lambda p: -p[1])[2:]
    return np.array(sorted(top, key=lambda p: -p[0]) + sorted(bottom, key=lambda p: -p[0]))  # left (CRP +x) first


def interior_page(d):
    """the interior texture page (tpage 3, file2 = interior.fsh, CRP 'sf' 1), RGBA 256x256, or None"""
    # Keyed by the file's contents, not id(d): ids of freed files are reused, and a car got another car's texture page
    # (which entries came out depended on memory layout: the 930's and 996's glasses changed with unrelated edits).
    key = hash(bytes(d))
    if key not in _pages:
        sf = [m for m in mg.misc(d) if m['typ'] == 'sf' and m['idx'] == 1]
        _pages[key] = fsh.page(d[sf[0]['data']:]) if sf else None
    return _pages[key]


def style_glass(car, d, A, st):
    on = lambda a: st['var'].get(ep.base_var(d, a)[0], 0) == ep.base_var(d, a)[1]
    active = {a['name'] for a in A if on(a)}
    P = np.concatenate([v for a in A if on(a) for v in [ep.lod_vertices(d, a, 5)] if v is not None])
    ext = (np.maximum(P.max(0), 0) - np.minimum(P.min(0), 0)) / 2  # half extents with the origin, x y z
    found = [g for g in mg.glass_triangles(car, d) if g[0] in active]
    if not found: return None
    by = {}
    for art, mode, tris, lod in found: by.setdefault(lod, []).append((art, mode, tris))
    lod = 2 if 2 in by else 1
    art, mode, tris = by[lod][0]
    if mode == 'faceted' and lod == 2 and 1 in by:
        uv = np.array([c[1] for t, _, _ in by[1][0][2] for c in t])
        box = (uv[:, 0].min(), uv[:, 0].max(), uv[:, 1].min(), uv[:, 1].max())
        C = cropped(tris, box)
    else:
        uv = np.array([c[1] for t, _, _ in tris for c in t]); box = (uv[:, 0].min(), uv[:, 0].max(), uv[:, 1].min(), uv[:, 1].max())
        C = rectangle(tris)
    if mode != 'faceted':  # the whole face: the two big triangles of a rectangle leave out its ends (901, 959, 964, 914, 935, 356 A Speedster)
        have = {tuple(np.round(p, 5)) for p in tris[0][2]}
        tris = next(f for f in mg.faces(d) if f['art'] == art and f['lvl'] >> 12 == lod and any({tuple(np.round(p, 5)) for p in t[2]} == have for t in f['tris']))['tris']
    elif 1 in by: tris = by[1][0][2]
    V = rectangle(tris); a, b = V[1] - V[0], V[2] - V[0]; W, H = np.linalg.norm(a), np.linalg.norm(b)
    P = np.array([[c[0] for c in t] for t, _, _ in tris], float); uv = np.array([[c[1] for c in t] for t, _, _ in tris], float)
    st = np.stack([(P - V[0]) @ a / W, (P - V[0]) @ b / H], -1); page = interior_page(d); key = (page.tobytes(), np.round(st, 5).tobytes(), np.round(uv, 5).tobytes())
    if key not in _masks: _masks[key] = glass_mask(page, st, uv, st, (0.0, W, 0.0, H), None, **INSIDE)
    mask, paint = _masks[key]; mesh = [(p, q / (W, H)) for p, q in zip(P, st)]
    gap = float(np.linalg.norm(rectangle(by[1][0][2]).mean(0) - C.mean(0))) if lod == 2 and 1 in by else None
    return dict(art=art, mode=mode, lod=lod, ext=ext, crp=C, visible=V, shape=[], mesh=mesh, mask=mask, paint=paint, lod_gap=gap)


def build(cm):
    rows = []
    for fn in sorted(glob.glob(os.path.join(cm, '*.crp'))):
        car = os.path.basename(fn)[:-4]
        if car.startswith(('eas', 'eden', 'postship')): continue
        d = mg.unrefpack(open(fn, 'rb').read()); A = mg.articles(d)
        for st in ep.styles(cm, car):
            rows.append(dict(car=car, style=st['style'], name=st['name'], key=st['key'], glass=style_glass(car, d, A, st)))
    return rows


def groups(rows):
    """per key, one entry per distinct CRP glass (within SAME_GLASS)"""
    out = {}
    for r in rows:
        if r['glass'] is None: continue
        x, y, z = r['key']; out.setdefault((round(abs(x), 4), round(y, 4), round(z, 4)), []).append(r)
    table = []
    for key, rs in sorted(out.items(), key=lambda kv: (kv[1][0]['car'], kv[1][0]['style'])):
        glasses = []
        for r in rs:
            g = next((g for g in glasses if np.abs(g['crp'] - r['glass']['crp']).max() < SAME_GLASS), None)
            if g is None: glasses.append(dict(crp=r['glass']['crp'], visible=r['glass']['visible'], shape=r['glass']['shape'], mesh=r['glass']['mesh'], mask=r['glass']['mask'], rows=[r]))
            else: g['rows'].append(r)
        for g in glasses:
            E = np.array([r['glass']['ext'] for r in g['rows']])
            table.append(dict(key=key, crp=g['crp'], visible=g['visible'], shape=g['shape'], mesh=g['mesh'], mask=g['mask'], ext=E.mean(0), rows=g['rows'], shared=len(glasses) > 1))
    return table


def named_entries(rows, cm):
    """one glass per car of the game's car list (tools/car_list.py), from its own body style"""
    import car_list
    by = {(r['car'], r['style']): r for r in rows}
    out, seen = [], set()
    for c in car_list.cars(sim_dir=os.path.join(os.path.dirname(cm.rstrip('\\/')), 'Simulation', 'CarData')):
        r = by.get((c['model'], c['style']))
        if r is None or r['glass'] is None: continue
        g = r['glass']; sig = (c['name'], round(float(g['ext'][1]), 3), tuple(np.round(g['crp'].reshape(-1), 4)))
        if sig in seen: continue  # the F cars are their factory car
        seen.add(sig)
        out.append(dict(name=c['name'], model=c['model'], style=c['style'], style_name=r['name'], H=float(g['ext'][1]), crp=g['crp'], visible=g['visible'], shape=g['shape'], mesh=g['mesh'], mask=g['mask']))
    return out


def mesh_index(meshes, mesh):
    """the place of a glass mesh in kMeshes (added when new), -1: flat glass"""
    if mesh is None: return -1
    flat = np.concatenate([np.concatenate([P.reshape(-1) for P, _ in mesh]), np.concatenate([st.reshape(-1) for _, st in mesh])])
    for i, m in enumerate(meshes):
        if len(m) == len(flat) and np.abs(m - flat).max() < 5e-5: return i
    meshes.append(flat)
    return len(meshes) - 1


def mask_index(masks, mask):
    """the place of a mask in kMasks (added when new)"""
    k = next((i for i, m in enumerate(masks) if np.array_equal(m, mask)), None)
    if k is None: k = len(masks); masks.append(mask)
    return k


def tail(t, meshes, masks):
    """visible corners, outline (8 s/t pairs), its point count, the glass mesh and its mask, as C initialisers"""
    sh = list(t['shape']) + [(0.0, 0.0)] * (8 - len(t['shape']))
    return '{%s}, {%s}, %d, %d, %d' % (', '.join('%.4ff' % v for v in t['visible'].reshape(-1)), ', '.join('%.3ff, %.3ff' % p for p in sh), len(t['shape']), mesh_index(meshes, t['mesh']), mask_index(masks, t['mask']))


def header(table, named=()):
    lines = ['// Generated by tools/mirror_points_table.py from GameData\\CarModel\\*.crp + *.tpg, do not edit.',
             '// Cockpit mirror glass per cockpit: corners TL, TR, BL, BR (as the driver sees them) in CRP model coordinates',
             '// (x left, y up from the ground, z backward, metres); car frame (x right, y up, z forward, the frame of the',
             "// game's cockpit camera offset 0x5CF620) = (-x, y - H, -z) with the game's half height H of the car at car+0x3AC.",
             '// Keyed by that offset (|x|, y, z; x is negated in mirror mode); several glasses on one key (959 and 993) are',
             "// told apart by the car's half width and length (car+0x3A8, +0x3B0): the nearest wins. Cars without an",
             '// interior mirror (550, 928, GT1) have no entry. visible: the corners of the rectangle round the whole glass; outline:',
             '// not used any more (outlineCount 0). mesh: index in kMeshes of the glass\'s triangles (9 coordinates each, then their',
             '// (s, t) in visible, 6 each: s toward TR, t toward BL); the image goes on them where the mask (index in kMasks) is at',
             '// half or above: the glass the game paints (glass_mask.py), rows down t.',
             '#pragma once', '', '#include <cmath>', '#include <cstring>', '', 'namespace mirror_points', '{',
             '    struct Entry { float x, y, z, halfWidth, halfLength; float corners[12]; float visible[12]; float outline[16]; int outlineCount; int mesh; int mask; };',
             '    inline constexpr Entry kEntries[] = {']
    meshes, masks = [], []
    for t in table:
        x, y, z = t['rows'][0]['key']
        cs = ', '.join('%.4ff' % v for v in t['crp'].reshape(-1))
        lines.append('        {%.6ff, %.6ff, %.6ff, %.3ff, %.3ff, {%s}, %s}, // %s' % (abs(x), y, z, t['ext'][0], t['ext'][2], cs, tail(t, meshes, masks), ep.label(t['rows'])))
    lines += ['    };',
              "    // By the car's name (car+0x760, the .sim name; tools/car_list.py): each car and body style its own glass. Cop cars share",
              "    // their civilian car's name: the entry whose half height (this table's estimate) is nearest the game's (car+0x3AC) wins.",
              '    struct Named { const char * name; float halfHeight; float corners[12]; float visible[12]; float outline[16]; int outlineCount; int mesh; int mask; };',
              '    inline constexpr Named kNamed[] = {']
    for n in named:
        cs = ', '.join('%.4ff' % v for v in n['crp'].reshape(-1))
        lines.append('        {"%s", %.3ff, {%s}, %s}, // %s style %d (%s)' % (n['name'], n['H'], cs, tail(n, meshes, masks), n['model'], n['style'], n['style_name']))
    lines += ['    };', '    constexpr int MaxMesh = %d;' % max([len(m) // 15 for m in meshes] or [1]),
              '    struct Mesh { int count; float data[MaxMesh * 15]; };', '    inline constexpr Mesh kMeshes[] = {']
    lines += ['        {%d, {%s}},' % (len(m) // 15, ', '.join('%.4ff' % v for v in m)) for m in meshes] or ['        {},']
    lines += ['    };', '    constexpr int MaskSize = %d;' % MASK, '    inline constexpr unsigned char kMasks[][MaskSize * MaskSize] = {'] + ['        {%s},' % ','.join(str(int(v)) for v in m.reshape(-1)) for m in masks]
    lines += ['    };',
              "    // Named entry for the car's name and the game's half height of the car, or nullptr.",
              '    inline const Named * FindNamed( const char * name, float halfHeight )',
              '    {',
              '        const Named * best = nullptr;',
              '        for (const auto & e : kNamed)',
              '            if (std::strcmp( name, e.name ) == 0 && (!best || std::fabs( halfHeight - e.halfHeight ) < std::fabs( halfHeight - best->halfHeight ))) best = &e;',
              '        return best;',
              '    }',
              "    // Table entry for the game's base cockpit offset and the car's half extents (x, y, z), or nullptr.",
              '    inline const Entry * Find( const float offset[3], const float halfExtents[3] )',
              '    {',
              '        const auto same = []( float a, float b ) { return a - b < 5e-4f && b - a < 5e-4f; };',
              '        const Entry * best = nullptr; float bestError = 0;',
              '        for (const auto & e : kEntries)',
              '        {',
              '            if (!same( offset[0] < 0 ? -offset[0] : offset[0], e.x ) || !same( offset[1], e.y ) || !same( offset[2], e.z )) continue;',
              '            const float dx = halfExtents[0] - e.halfWidth, dz = halfExtents[2] - e.halfLength, error = dx * dx + dz * dz;',
              '            if (!best || error < bestError) { best = &e; bestError = error; }',
              '        }',
              '        return best;',
              '    }', '}', '']
    return '\n'.join(lines)


def report(rows, table):
    print('%-14s %-3s %-16s %-14s %-9s %3s  %-22s %-15s %-17s %s' % ('car', 'st', 'style', 'article', 'mode', 'lod', 'centre (CRP)', 'size', 'half w / h / l', 'LOD1/2 gap'))
    for r in rows:
        g = r['glass']
        if g is None: print('%-14s %-3d %-16s no interior mirror' % (r['car'], r['style'], r['name'][:16])); continue
        C = g['crp']; c = C.mean(0); w = np.linalg.norm(C[1] - C[0]); h = np.linalg.norm(C[2] - C[0])
        print('%-14s %-3d %-16s %-14s %-9s %3d  %+.3f %+.3f %+.3f   %.3f x %.3f   %.3f %.3f %.3f   %s' % (r['car'], r['style'], r['name'][:16], g['art'], g['mode'], g['lod'], *c, w, h, *g['ext'],
              '-' if g['lod_gap'] is None else '%.3f' % g['lod_gap']))
    print('\ntable:')
    for t in table:
        print('  (%.4f, %.4f, %.4f) half width %.3f length %.3f  %s%s' % (*t['key'], t['ext'][0], t['ext'][2], ep.label(t['rows']), '   [one of several glasses on this key]' if t['shared'] else ''))


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    cm = args[0] if args else CAR_MODEL
    rows = build(cm); table = groups(rows)
    if '--report' in sys.argv: report(rows, table)
    named = named_entries(rows, cm)
    text = header(table, named)
    if len(args) > 1: open(args[1], 'w', newline='\n').write(text); print('wrote', args[1], len(table), 'offset entries,', len(named), 'named')
    elif '--report' not in sys.argv: print(text)


if __name__ == '__main__':
    main()
