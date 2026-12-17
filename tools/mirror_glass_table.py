"""Offline: find the cockpit rear-view mirror glass of every NFS5 car and emit the driver's table.

usage: python mirror_glass_table.py [GameData\\CarModel dir] [output .hpp]

Car models are GameData\\CarModel\\<car>.crp (EA RefPack compressed). CRP layout as used here:
  header  'Car ' u32, u32 info (articles = info >> 5), u32 misc count, u32
  entries 16 bytes each: id, info (size << 8 | flags), count, offset. Offsets are relative to the
          entry itself; article part tables at entry + offset * 16.
  parts   'vt' vertices (x,y,z,w floats), 'uv' (u,v floats, exactly what the game submits as TL
          u0/v0: the interior atlas tpage 3 is baked in), 'pr' draw primitives (header 0x28 bytes:
          u32 kind, u32 0x8000|material, bounding sphere; then u32 nref, u32 nindex, nref 16-byte
          refs {type 7 vt / 8 uv / 1 '$n' / 9 nm, byte offset, len, lod}, nindex {'vI'/'uI', offset}
          index lists of cnt u8/u16 entries). Part level 0x1nnn = LOD 1 (cockpit), 0x2nnn LOD 2.
  misc    'mt' materials (name at +0x10, e.g. CarInt), 'sf' embedded FSH (file index + 1 as in the
          .tpg [header] fileN list; file2 = interior.fsh, tpage 3, 256x256 on every car).
Glass: a coplanar face near the top centre of the cabin facing the driver (winding normal -z, as
on the 356 whose glass u 0.9933/0.8817, v 0.0020/0.0605 was measured in game), with a mirror back
facing +z within 5 cm. Frame strips beside a rectangular glass are dropped (largest rectangle of
two triangles); polygon glasses (930, 996, Boxster) keep every triangle; the 993 family glass is
faceted and is taken by box. Per vertex: (u, v) and (s, t) = place in the glass bounding
rectangle in the glass plane (s along the car's x axis, t down), width/height in metres.
"""
import sys, os, glob, struct
from paths import CAR_MODEL
import numpy as np

def unrefpack(d):
    if len(d) < 2 or d[1] != 0xFB: return d
    flags, p = d[0], 2
    if flags & 0x80: p += 4 + (4 if flags & 1 else 0)
    else: p += 3 + (3 if flags & 1 else 0)
    out = bytearray(); n = len(d)
    while p < n:
        b0 = d[p]
        if b0 < 0x80:
            b1 = d[p+1]; p += 2; lit = b0 & 3; out += d[p:p+lit]; p += lit
            cnt = ((b0 >> 2) & 7) + 3; off = ((b0 & 0x60) << 3) + b1 + 1
        elif b0 < 0xC0:
            b1, b2 = d[p+1], d[p+2]; p += 3; lit = b1 >> 6; out += d[p:p+lit]; p += lit
            cnt = (b0 & 0x3F) + 4; off = ((b1 & 0x3F) << 8) + b2 + 1
        elif b0 < 0xE0:
            b1, b2, b3 = d[p+1], d[p+2], d[p+3]; p += 4; lit = b0 & 3; out += d[p:p+lit]; p += lit
            cnt = ((b0 & 0x0C) << 6) + b3 + 5; off = ((b0 & 0x10) << 12) + (b1 << 8) + b2 + 1
        elif b0 < 0xFC:
            p += 1; lit = ((b0 & 0x1F) << 2) + 4; out += d[p:p+lit]; p += lit; continue
        else:
            p += 1; lit = b0 & 3; out += d[p:p+lit]; break
        s = len(out) - off
        for i in range(cnt): out.append(out[s+i])
    return bytes(out)

def misc(d):
    na, nm = struct.unpack_from('<I', d, 4)[0] >> 5, struct.unpack_from('<I', d, 8)[0]
    out = []
    for i in range(na, na + nm):
        at = 16 + 16 * i; raw, info, cnt, off = struct.unpack_from('<4sIII', d, at)
        out.append(dict(idx=struct.unpack_from('<H', raw)[0], typ=raw[2:4][::-1].decode('latin1'), data=at + off))
    return out

def articles(d):
    na = struct.unpack_from('<I', d, 4)[0] >> 5; arts = []
    for i in range(na):
        o = 16 + 16 * i; _, _, npart, off = struct.unpack_from('<4sIII', d, o); parts = []
        for j in range(npart):
            po = o + off * 16 + 16 * j; raw, pinfo, cnt, poff = struct.unpack_from('<4sIII', d, po)
            r = raw[::-1].decode('latin1')
            typ, lvl = (r, 0) if r.isalpha() and r[0].isupper() else (raw[2:4][::-1].decode('latin1'), struct.unpack_from('<H', raw)[0])
            parts.append(dict(lvl=lvl, typ=typ, cnt=cnt, data=(po + poff) & 0xFFFFFFFF, size=pinfo >> 8))  # 32-bit sum (carmodel_hilod moves header blocks after the data)
        name = ''.join(d[p['data']:p['data'] + p['size']].split(b'\0')[0].decode('latin1') for p in parts if p['typ'] == 'Name')
        arts.append(dict(parts=parts, name=name))
    return arts

def material(d, index):
    for m in misc(d):
        if m['typ'] == 'mt' and m['idx'] == index: return d[m['data'] + 0x10:m['data'] + 0x20].split(b'\0')[0].decode('latin1')
    return '?'

def prims(d, art, exterior=False):
    """the article's draw primitives with their triangles (position, uv); exterior: also the exterior parts' primitives,
    which refer to their vertices and coordinates as types 19 and 20 instead of 7 and 8"""
    find = lambda typ, lvl: next(p for p in art['parts'] if p['typ'] == typ and p['lvl'] == lvl)
    for p in art['parts']:
        if p['typ'] != 'pr': continue
        b = p['data']; mat = struct.unpack_from('<I', d, b + 4)[0]; nref, nidx = struct.unpack_from('<II', d, b + 0x28)
        refs = {}
        for k in range(nref):
            t, off, _, _, lv, _ = struct.unpack_from('<IIHHHH', d, b + 0x30 + 16 * k); refs[{19: 7, 20: 8}.get(t, t) if exterior else t] = (off, lv)
        if 7 not in refs or 8 not in refs: continue
        ib = b + 0x30 + 16 * nref; idx = {}
        for k in range(nidx):
            raw, off = struct.unpack_from('<4sI', d, ib + 8 * k); idx[raw[2:4]] = off
        db = ib + 8 * nidx; n = p['cnt']
        isz = (p['size'] - (db - b)) // (len(idx) * n) if n and idx else 1
        ind = lambda key: list(struct.unpack_from('<%d%s' % (n, 'H' if isz == 2 else 'B'), d, db + idx[key] * isz))
        vi = ind(b'vI') if b'vI' in idx else list(range(n)); ui = ind(b'uI') if b'uI' in idx else vi
        vt, uv = find('vt', refs[7][1]), find('uv', refs[8][1])
        V = lambda i: struct.unpack_from('<3f', d, vt['data'] + refs[7][0] + 16 * i)
        U = lambda i: struct.unpack_from('<2f', d, uv['data'] + refs[8][0] + 8 * i)
        tris = [[(V(vi[3*t+k]), U(ui[3*t+k])) for k in range(3)] for t in range(n // 3)]
        yield dict(lvl=p['lvl'], mat=material(d, mat & 0xFFFF), tris=tris)

SKIP = ('Glare', 'LOD', 'Driver', 'Legs', 'LeftArm', 'RightArm', 'Wheel', 'Tread', 'Light', 'Exhaust', 'Bottom', 'Body', 'Roof',
        'Cabrio', 'Hood', 'Trunk', 'Door', 'Wiper', 'Spoiler', 'Windshield', 'Sun', 'InteriorGlass', 'InteriorRoofGlass', 'Ant', 'Seat', 'Steer', 'Engine')
FACETED = {'993', 'cop993', 'cop993_german', 'gt2'}

def faces(d):
    """Coplanar edge-connected triangle groups of every LOD 1 and LOD 2 primitive (interior articles): the
    Speedster's roof part (356a InteriorRoof) is drawn in the cockpit at LOD 2."""
    for a in articles(d):
        if a['name'].startswith(SKIP): continue
        for pr in prims(d, a):
            if pr['lvl'] >> 12 not in (1, 2): continue
            T = []
            for t in pr['tris']:
                P = np.array([c[0] for c in t]); n = np.cross(P[1] - P[0], P[2] - P[0]); ln = np.linalg.norm(n)
                if ln > 1e-9: T.append((t, n / ln, P))
            par = list(range(len(T)))
            def root(i):
                while par[i] != i: par[i] = par[par[i]]; i = par[i]
                return i
            keys = [{tuple(np.round(p, 5)) for p in x[2]} for x in T]
            for i in range(len(T)):
                for j in range(i + 1, len(T)):
                    if len(keys[i] & keys[j]) >= 2 and T[i][1] @ T[j][1] > 0.999 and abs(T[i][1] @ (T[j][2][0] - T[i][2][0])) < 1e-3: par[root(i)] = root(j)
            groups = {}
            for i in range(len(T)): groups.setdefault(root(i), []).append(T[i])
            for g in groups.values():
                P = np.concatenate([x[2] for x in g])
                yield dict(art=a['name'], lvl=pr['lvl'], mat=pr['mat'], n=g[0][1], c=P.mean(0), ext=P.max(0) - P.min(0), tris=g)

def glass_triangles(car, d):
    if car in FACETED:
        out = {}  # per level of detail: each is a glass of its own
        for a in articles(d):
            if a['name'] != 'Interior': continue
            for pr in prims(d, a):
                if pr['lvl'] >> 12 not in (1, 2): continue
                for t in pr['tris']:
                    P = np.array([c[0] for c in t]); n = np.cross(P[1] - P[0], P[2] - P[0]); n /= np.linalg.norm(n) + 1e-12; c = P.mean(0)
                    if n[2] < -0.9 and abs(c[0]) < 0.12 and 1.05 < c[1] < 1.14 and -0.17 < c[2] < -0.12: out.setdefault(pr['lvl'] >> 12, []).append((t, n, P))
        return [('Interior', 'faceted', out[k], k) for k in sorted(out)]
    F = [f for f in faces(d) if abs(f['c'][0]) < 0.15 and f['c'][1] > 0.8 and abs(f['n'][2]) > 0.85 and 0.08 < f['ext'][0] < 0.3 and 0.02 < f['ext'][1] < 0.09]
    found = []
    for f in F:
        if f['n'][2] > -0.85 or len(f['tris']) < 2: continue
        back = any(b['n'][2] > 0.85 and b['art'] == f['art'] and np.linalg.norm(b['c'] - f['c']) < 0.05 for b in F)
        if not back and len(f['tris']) < 12: continue
        tris = f['tris']; area = lambda P: 0.5 * np.linalg.norm(np.cross(P[1] - P[0], P[2] - P[0]))
        order = sorted(range(len(tris)), key=lambda i: -area(tris[i][2])); mode = 'polygon'
        if len(tris) >= 3:
            a, b = tris[order[0]], tris[order[1]]
            pa, pb = {tuple(np.round(p, 5)) for p in a[2]}, {tuple(np.round(p, 5)) for p in b[2]}
            Q = np.array(sorted(pa | pb)); dist = np.linalg.norm(Q - Q.mean(0), axis=1)
            if len(pa & pb) == 2 and len(Q) == 4 and area(a[2]) + area(b[2]) > 0.6 * sum(area(t[2]) for t in tris) and dist.max() - dist.min() < 1e-3 * dist.max() + 1e-4:
                tris, mode = [a, b], 'rectangle'
        found.append((f['art'], mode, tris, f['lvl'] >> 12))
    return found

def entry(tris):
    pts = {}
    for t in tris:
        for pos, uv in t[0]: pts.setdefault((round(uv[0], 5), round(uv[1], 5)), set()).add(tuple(np.round(pos, 5)))
    K = [k for k, v in pts.items() if len(v) == 1]  # a uv on two places of the glass would be ambiguous
    N = np.mean([t[1] for t in tris], 0); N /= np.linalg.norm(N)
    es = np.array([1.0, 0, 0]) - N[0] * N; es /= np.linalg.norm(es); et = np.cross(N, es)
    if et[1] > 0: et = -et
    if len(pts) == 1:  # one coordinate on every vertex (356 B Roadster): the driver boxes all vertices that use it
        P = np.array(sorted(next(iter(pts.values()))))
        k = next(iter(pts))
        return dict(W=float(np.ptp(P @ es)), H=float(np.ptp(P @ et)), keys=[(k[0], k[1], 0.5, 0.5)], planar=0.0)
    if len(K) < 3: return None
    P = np.array([next(iter(pts[k])) for k in K])
    s, t = (P - P[0]) @ es, (P - P[0]) @ et
    W, H = s.max() - s.min(), t.max() - t.min()
    return dict(W=float(W), H=float(H), keys=[(K[i][0], K[i][1], float((s[i] - s.min()) / W), float((t[i] - t.min()) / H)) for i in range(len(K))],
                planar=float(np.abs((P - P.mean(0)) @ N).max()))

def crop(e, uvbox):
    """A glass drawn as one textured rectangle with its frame (993 LOD 2): its keys re-expressed so (s, t) 0..1 is the
    part whose texture is the LOD 1 glass (uvbox u0, u1, v0, v1); the texture is affine on the rectangle."""
    K = np.array([[k[0], k[1], 1.0] for k in e['keys']]); ST = np.array([[k[2], k[3]] for k in e['keys']])
    A = np.linalg.lstsq(K, ST, rcond=None)[0]
    u0, u1, v0, v1 = uvbox
    C = np.array([[u, v, 1.0] for u in (u0, u1) for v in (v0, v1)]) @ A
    s0, s1, t0, t1 = C[:, 0].min(), C[:, 0].max(), C[:, 1].min(), C[:, 1].max()
    keys = [(k[0], k[1], float((k[2] - s0) / (s1 - s0)), float((k[3] - t0) / (t1 - t0))) for k in e['keys']]
    return dict(e, W=float(e['W'] * (s1 - s0)), H=float(e['H'] * (t1 - t0)), keys=keys)

def main():
    cm = sys.argv[1] if len(sys.argv) > 1 else CAR_MODEL
    out = sys.argv[2] if len(sys.argv) > 2 else None
    models = []
    for fn in sorted(glob.glob(os.path.join(cm, '*.crp'))):
        car = os.path.basename(fn)[:-4]
        if car.startswith(('eas', 'eden', 'postship')): continue  # traffic cars and the transporter: never driven
        d = unrefpack(open(fn, 'rb').read()); found = glass_triangles(car, d)
        print('%-14s %s' % (car, ', '.join('%s (%s)' % (art, mode) for art, mode, _, _ in found) or 'no interior mirror glass'))
        glass_uv = None  # faceted: the LOD 1 glass's texture rectangle, to crop the LOD 2 one to
        for art, mode, tris, _ in found:
            e = entry(tris)
            if e is None: continue
            if mode == 'faceted':
                uv = np.array([c[1] for t in tris for c in t[0]])
                if glass_uv is None: glass_uv = (uv[:, 0].min(), uv[:, 0].max(), uv[:, 1].min(), uv[:, 1].max())
                elif len(tris) <= 2: e = crop(e, glass_uv)
            sig = tuple(sorted((k[0], k[1], round(k[2], 3), round(k[3], 3)) for k in e['keys']))
            same = [m for m in models if m['sig'] == sig]
            if not same: models.append(dict(e, sig=sig, cars=[], arts=[], mode='one coordinate' if len(e['keys']) == 1 else mode)); same = models[-1:]
            if car not in same[0]['cars']: same[0]['cars'].append(car)
            if art.rstrip('0123456789') not in same[0]['arts']: same[0]['arts'].append(art.rstrip('0123456789'))
    lines = ['// Generated by tools/mirror_glass_table.py from GameData\\CarModel\\*.crp (LOD 1 interior mesh), do not edit.',
             '// Per glass: texture coordinate of each glass vertex as the game submits it, and its place (s along the',
             '// car\'s x axis, t down) in the glass bounding rectangle of width x height metres in the glass plane.',
             '#pragma once', '', '#include "mirror_glass.hpp"', '', 'namespace dx11z::mirror_glass', '{', '    inline constexpr Key kKeys[] = {']
    first = 0; rows = []
    for m in models:
        ks = sorted(m['keys'], key=lambda k: (k[3], k[2]))
        lines.append('        // %s (%s): %s, %d vertices%s' % (' '.join(m['cars']), ' '.join(m['arts']), m['mode'], len(ks), ', off-plane %.1f mm' % (m['planar'] * 1000) if m['planar'] > 1e-4 else ''))
        for i in range(0, len(ks), 4): lines.append('        ' + ' '.join('{%.5ff, %.5ff, %.3ff, %.3ff},' % k for k in ks[i:i + 4]))
        rows.append('        {"%s (%s)", %.4ff, %.4ff, %d, %d},' % (' '.join(m['cars']), ' '.join(m['arts']), m['W'], m['H'], first, len(ks))); first += len(ks)
    lines += ['    };', '    inline constexpr Model kModels[] = {'] + rows + ['    };', '}', '']
    text = '\n'.join(lines)
    if out: open(out, 'w', newline='\n').write(text)
    else: print(text)

if __name__ == '__main__':
    main()
