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
Visible glass: most glass textures (interior page, CRP 'sf' 1, tools/fsh.py) paint a light frame or leave a
transparent one round the black glass (901, 930, 959, 964, 993, ...), so the mirror image is drawn on the glass only:
the bounding box of its dark opaque texels inside the glass's texture rectangle (else the opaque ones), mapped onto the glass
(texture coordinates are affine on it), as `visible` corners. The model `corners` stay for the check.
Glasses of more than four corners carry the picture on their own triangles (`mesh`), each cut to the black part of its
texture; `visible` is the rectangle round them. The 993 and GT2 are not flat (10 mm from front to back): a flat picture
went through the glass, its upper corners stood in front as black wedges and the picture's own corners looked out beside
the housing. The 996 and GT3 spread a square texture over an oval: the rectangle left black strips above and below it.
(Before: a rectangle cut to an outline of at most 8 points in its (s, t); the fields stay, unused.)
"""
import sys, os, glob
from paths import CAR_MODEL
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mirror_glass_table as mg
import eye_points_table as ep
import fsh

SAME_GLASS = 0.001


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


def within(V, C):
    """visible corners V kept on the glass rectangle C and square with it: the box their corners leave inside in C's
    (s, t), cut to 0..1. The texture of some glasses is not an affine map of the glass (the 901's: its uv fit came out
    sheared 1.1 cm and wider than the glass, so the mirror image leaned out of its housing)."""
    o, a, b = C[0], C[1] - C[0], C[2] - C[0]
    st = np.linalg.lstsq(np.stack([a, b], 1), (V - o).T, rcond=None)[0].T  # TL, TR, BL, BR
    # Within 3 mm of the glass and of square: kept as found (the 930's polygon outline is cut against it).
    ms, mt = 0.003 / np.linalg.norm(a), 0.003 / np.linalg.norm(b)
    if (st[:, 0] >= -ms).all() and (st[:, 0] <= 1 + ms).all() and (st[:, 1] >= -mt).all() and (st[:, 1] <= 1 + mt).all() and \
       abs(st[0, 0] - st[2, 0]) <= ms and abs(st[1, 0] - st[3, 0]) <= ms and abs(st[0, 1] - st[1, 1]) <= mt and abs(st[2, 1] - st[3, 1]) <= mt:
        return V
    s0, s1 = max(0.0, st[0, 0], st[2, 0]), min(1.0, st[1, 0], st[3, 0])
    t0, t1 = max(0.0, st[0, 1], st[1, 1]), min(1.0, st[2, 1], st[3, 1])
    if s1 - s0 < 0.2 or t1 - t0 < 0.2: return C
    return np.array([o + s * a + t * b for t in (t0, t1) for s in (s0, s1)])


_pages = {}
def interior_page(d):
    """the interior texture page (tpage 3, file2 = interior.fsh, CRP 'sf' 1), RGBA 256x256, or None"""
    # Keyed by the file's contents, not id(d): ids of freed files are reused, and a car got another car's texture page
    # (which entries came out depended on memory layout: the 930's and 996's glasses changed with unrelated edits).
    key = hash(bytes(d))
    if key not in _pages:
        sf = [m for m in mg.misc(d) if m['typ'] == 'sf' and m['idx'] == 1]
        _pages[key] = fsh.page(d[sf[0]['data']:]) if sf else None
    return _pages[key]


def opaque_box(page, uvbox):
    """the mirror's own part of the glass texture inside uvbox (u0, u1, v0, v1) as a uv box: its dark opaque texels
    (luminance < 60, alpha >= 128: the black glass, inside the light frame most textures paint round it), else its
    opaque ones, else uvbox (all or none of them)"""
    if page is None: return uvbox
    u0, u1, v0, v1 = uvbox; S = page.shape[0]
    x0, x1 = int(np.floor(u0 * S + 0.5)), int(np.ceil(u1 * S - 0.5)); y0, y1 = int(np.floor(v0 * S + 0.5)), int(np.ceil(v1 * S - 0.5))
    c = page[max(y0, 0):y1, max(x0, 0):x1].astype(int)
    a = (c[..., 3] >= 128) & (c[..., :3].mean(2) < 60)
    if not a.any() or a.all(): a = c[..., 3] >= 128
    if not a.any() or a.all(): return uvbox
    ys, xs = np.nonzero(a)
    return (max(u0, (x0 + xs.min()) / S), min(u1, (x0 + xs.max() + 1) / S), max(v0, (y0 + ys.min()) / S), min(v1, (y0 + ys.max() + 1) / S))


def facets(tris, uvbox):
    """(triangles [3 CRP points, 3 (s, t)], the rectangle V round them) of a faceted glass: what lies in uvbox (u0, u1, v0, v1)
    of its texture, (s, t) in V straight across its plane"""
    polygons = []
    for t, _, _ in tris:
        poly = [np.array([*c[0], *c[1]], float) for c in t]
        for k, sign, value in ((3, 1, uvbox[0]), (3, -1, uvbox[1]), (4, 1, uvbox[2]), (4, -1, uvbox[3])):
            out = []
            for i in range(len(poly)):
                a, b = poly[i], poly[(i + 1) % len(poly)]
                da, db = sign * (a[k] - value), sign * (b[k] - value)
                if da >= 0: out.append(a)
                if (da >= 0) != (db >= 0): out.append(a + da / (da - db) * (b - a))
            poly = out
            if not poly: break
        if len(poly) >= 3: polygons.append([p[:3] for p in poly])
    flat = [(tuple((tuple(p), (0, 0)) for p in (q[0], q[i], q[i + 1])), np.cross(q[i] - q[0], q[i + 1] - q[0]), 0) for q in polygons for i in range(1, len(q) - 1)]
    flat = [f for f in flat if np.linalg.norm(f[1]) > 2e-7]   # no slivers (0.1 mm2)
    if sum(f[1] for f in flat) @ np.array([0, 0, -1.0]) < 0: flat = [(t, -n, m) for t, n, m in flat]
    V = rectangle(flat)   # rectangle() takes the mean of the normals: here of the areas
    a, b = V[1] - V[0], V[2] - V[0]
    st = lambda p: ((np.array(p) - V[0]) @ a / (a @ a), (np.array(p) - V[0]) @ b / (b @ b))
    return [(np.array([c[0] for c in t]), np.array([st(c[0]) for c in t])) for t, _, _ in flat], V


def outline(tris, V):
    """the glass polygon (convex hull of its vertices) in (s, t) of the visible corners V, cut to 0..1; [] when it fills them"""
    P = np.array([c[0] for t, _, _ in tris for c in t], float)
    M = np.stack([V[1] - V[0], V[2] - V[0]], 1)
    st = np.linalg.lstsq(M, (P - V[0]).T, rcond=None)[0].T
    pts = sorted({(round(float(a), 4), round(float(b), 4)) for a, b in st})
    def cross(o, a, b): return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0])
    hull = []
    for seq in (pts, pts[::-1]):  # monotone chain
        h = []
        for p in seq:
            while len(h) >= 2 and cross(h[-2], h[-1], p) <= 1e-9: h.pop()
            h.append(p)
        hull += h[:-1]
    for k, sgn, val in ((0, 1, 0.0), (0, -1, 1.0), (1, 1, 0.0), (1, -1, 1.0)):  # clip to the unit square
        out = []
        for i in range(len(hull)):
            a, b = hull[i], hull[(i + 1) % len(hull)]
            ina, inb = sgn * (a[k] - val) >= 0, sgn * (b[k] - val) >= 0
            if ina: out.append(a)
            if ina != inb:
                f = (val - a[k]) / (b[k] - a[k]); out.append((a[0] + f * (b[0] - a[0]), a[1] + f * (b[1] - a[1])))
        hull = out
        if not hull: return []
    area = 0.5 * abs(sum(hull[i][0] * hull[(i + 1) % len(hull)][1] - hull[(i + 1) % len(hull)][0] * hull[i][1] for i in range(len(hull))))
    if area > 0.98: return []
    while len(hull) > 8:  # drop the vertex whose removal loses the least area
        i = min(range(len(hull)), key=lambda i: abs(cross(hull[i - 1], hull[i], hull[(i + 1) % len(hull)])))
        hull.pop(i)
    return [(float(a), float(b)) for a, b in hull]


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
    shown = opaque_box(interior_page(d), box)
    V = within(cropped(tris, shown), C) if shown != box or mode == 'faceted' else C
    mesh = None
    if mode != 'rectangle': mesh, V = facets(by[1][0][2] if 1 in by else tris, shown)
    shape = outline(tris, V) if mode != 'rectangle' and not mesh else []
    gap = float(np.linalg.norm(rectangle(by[1][0][2]).mean(0) - C.mean(0))) if lod == 2 and 1 in by else None
    return dict(art=art, mode=mode, lod=lod, ext=ext, crp=C, visible=V, shape=shape, mesh=mesh, cut=shown != box, lod_gap=gap)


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
            if g is None: glasses.append(dict(crp=r['glass']['crp'], visible=r['glass']['visible'], shape=r['glass']['shape'], mesh=r['glass']['mesh'], rows=[r]))
            else: g['rows'].append(r)
        for g in glasses:
            E = np.array([r['glass']['ext'] for r in g['rows']])
            table.append(dict(key=key, crp=g['crp'], visible=g['visible'], shape=g['shape'], mesh=g['mesh'], ext=E.mean(0), rows=g['rows'], shared=len(glasses) > 1))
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
        out.append(dict(name=c['name'], model=c['model'], style=c['style'], style_name=r['name'], H=float(g['ext'][1]), crp=g['crp'], visible=g['visible'], shape=g['shape'], mesh=g['mesh']))
    return out


def mesh_index(meshes, mesh):
    """the place of a glass mesh in kMeshes (added when new), -1: flat glass"""
    if mesh is None: return -1
    flat = np.concatenate([np.concatenate([P.reshape(-1) for P, _ in mesh]), np.concatenate([st.reshape(-1) for _, st in mesh])])
    for i, m in enumerate(meshes):
        if len(m) == len(flat) and np.abs(m - flat).max() < 5e-5: return i
    meshes.append(flat)
    return len(meshes) - 1


def tail(t, meshes):
    """visible corners, outline (8 s/t pairs), its point count and the glass mesh, as C initialisers"""
    sh = list(t['shape']) + [(0.0, 0.0)] * (8 - len(t['shape']))
    return '{%s}, {%s}, %d, %d' % (', '.join('%.4ff' % v for v in t['visible'].reshape(-1)), ', '.join('%.3ff, %.3ff' % p for p in sh), len(t['shape']), mesh_index(meshes, t['mesh']))


def header(table, named=()):
    lines = ['// Generated by tools/mirror_points_table.py from GameData\\CarModel\\*.crp + *.tpg, do not edit.',
             '// Cockpit mirror glass per cockpit: corners TL, TR, BL, BR (as the driver sees them) in CRP model coordinates',
             '// (x left, y up from the ground, z backward, metres); car frame (x right, y up, z forward, the frame of the',
             "// game's cockpit camera offset 0x5CF620) = (-x, y - H, -z) with the game's half height H of the car at car+0x3AC.",
             '// Keyed by that offset (|x|, y, z; x is negated in mirror mode); several glasses on one key (959 and 993) are',
             "// told apart by the car's half width and length (car+0x3A8, +0x3B0): the nearest wins. Cars without an",
             '// interior mirror (550, 928, GT1) have no entry. visible: the corners of the opaque part of the glass texture (the',
             '// mirror image goes there; its transparent frame shows the housing); outline: a polygon glass in visible\'s (s, t),',
             '// 0..1 (s toward TR, t toward BL), convex, outlineCount points (0: the whole rectangle). mesh: index in kMeshes of a',
             '// glass of more than four corners (its triangles, 9 coordinates each, then their (s, t), 6 each; the image goes on them), -1: flat.',
             '#pragma once', '', '#include <cmath>', '#include <cstring>', '', 'namespace mirror_points', '{',
             '    struct Entry { float x, y, z, halfWidth, halfLength; float corners[12]; float visible[12]; float outline[16]; int outlineCount; int mesh; };',
             '    inline constexpr Entry kEntries[] = {']
    meshes = []
    for t in table:
        x, y, z = t['rows'][0]['key']
        cs = ', '.join('%.4ff' % v for v in t['crp'].reshape(-1))
        lines.append('        {%.6ff, %.6ff, %.6ff, %.3ff, %.3ff, {%s}, %s}, // %s' % (abs(x), y, z, t['ext'][0], t['ext'][2], cs, tail(t, meshes), ep.label(t['rows'])))
    lines += ['    };',
              "    // By the car's name (car+0x760, the .sim name; tools/car_list.py): each car and body style its own glass. Cop cars share",
              "    // their civilian car's name: the entry whose half height (this table's estimate) is nearest the game's (car+0x3AC) wins.",
              '    struct Named { const char * name; float halfHeight; float corners[12]; float visible[12]; float outline[16]; int outlineCount; int mesh; };',
              '    inline constexpr Named kNamed[] = {']
    for n in named:
        cs = ', '.join('%.4ff' % v for v in n['crp'].reshape(-1))
        lines.append('        {"%s", %.3ff, {%s}, %s}, // %s style %d (%s)' % (n['name'], n['H'], cs, tail(n, meshes), n['model'], n['style'], n['style_name']))
    lines += ['    };', '    constexpr int MaxMesh = %d;' % max([len(m) // 15 for m in meshes] or [1]),
              '    struct Mesh { int count; float data[MaxMesh * 15]; };', '    inline constexpr Mesh kMeshes[] = {']
    lines += ['        {%d, {%s}},' % (len(m) // 15, ', '.join('%.4ff' % v for v in m)) for m in meshes] or ['        {},']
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
