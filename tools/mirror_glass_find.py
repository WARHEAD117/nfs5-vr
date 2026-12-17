"""Find the cockpit rear-view mirror glass in one game frame, by geometry rather than texture coordinates.

usage: python mirror_glass_find.py <tl_frame.bin> <dx7z.log>

tl_frame.bin is the driver's raw dump of the first TL dump frame (F5 with VrTlEyes): per batch a header (magic, vertex
count, index count, primitive, render flags, texture), the TL vertices and the indices. The pinhole comes from the
log's "TL dump frame ... pinhole" line. Depth-writing triangles within a metre of the camera are unprojected
(x = (px - cx) / fx * z, y = (cy - py) / fy * z, z = 1 / rhw), grouped into coplanar edge-connected faces, and the
faces that look like a mirror glass are listed with their texture coordinates: facing the camera, ahead and above
the line of sight, 8..35 cm wide and 2.5..12 cm high. Compare their coordinates with mirror_glass_table.hpp.
"""
import re, sys, struct
import numpy as np


def batches(path):
    d = open(path, 'rb').read(); o = 0
    while o + 32 <= len(d):
        magic, nv, ni, prim, flags, tex, _, _ = struct.unpack_from('<8I', d, o); o += 32
        if magic != 0x31424C54 or o + nv * 40 + ni * 2 > len(d): break
        v = np.frombuffer(d, np.float32, nv * 10, o).reshape(nv, 10); o += nv * 40
        i = np.frombuffer(d, np.uint16, ni, o); o += ni * 2
        yield dict(v=v, i=i, prim=prim, zw=flags & 15, ab=(flags >> 8) & 15, tex=tex)


def pinhole(log):
    for line in open(log, encoding='utf-8', errors='replace'):
        m = re.search(r'TL dump frame \d+ pinhole 1 ([\d.]+) ([\d.]+) ([\d.]+) ([\d.]+)', line)
        if m: return tuple(map(float, m.groups()))
    raise SystemExit('no pinhole line in the log')


def main():
    fx, fy, cx, cy = pinhole(sys.argv[2])
    found = []
    for b, r in enumerate(batches(sys.argv[1])):
        if r['prim'] != 1 or r['zw'] != 1 or len(r['i']) < 3: continue
        v = r['v']
        tris = r['i'][:len(r['i']) // 3 * 3].reshape(-1, 3)
        T = []
        for t in tris:
            q = v[t]
            if (q[:, 3] < 1.0).any(): continue  # within a metre
            z = 1.0 / q[:, 3]
            P = np.stack([(q[:, 0] - cx) / fx * z, (cy - q[:, 1]) / fy * z, z], 1)
            n = np.cross(P[1] - P[0], P[2] - P[0]); ln = np.linalg.norm(n)
            if ln < 1e-9: continue
            T.append((t, n / ln, P))
        par = list(range(len(T)))
        def root(i):
            while par[i] != i: par[i] = par[par[i]]; i = par[i]
            return i
        keys = [{tuple(np.round(p, 4)) for p in x[2]} for x in T]
        for i in range(len(T)):
            for j in range(i + 1, len(T)):
                if len(keys[i] & keys[j]) >= 2 and abs(T[i][1] @ T[j][1]) > 0.99: par[root(i)] = root(j)
        groups = {}
        for i in range(len(T)): groups.setdefault(root(i), []).append(T[i])
        for g in groups.values():
            P = np.concatenate([x[2] for x in g]); c = P.mean(0); n = g[0][1]
            if n @ c > 0: n = -n  # toward the camera
            if abs(n[2]) < 0.6 or not (0.12 < c[2] < 0.9) or abs(c[0]) > 0.4 or not (-0.05 < c[1] < 0.45): continue
            ex = np.cross([0, 1, 0], n); ex /= np.linalg.norm(ex); ey = np.cross(n, ex)
            w = np.ptp((P - c) @ ex); h = np.ptp((P - c) @ ey)
            if not (0.08 < w < 0.35 and 0.025 < h < 0.12): continue
            idx = sorted({int(k) for x in g for k in x[0]})
            uv = v[idx][:, 6:8]
            found.append((b, r['tex'], len(g), c, w, h, n, uv))
    for b, tex, nt, c, w, h, n, uv in found:
        print('batch %d tex %08X: %d triangles, centre %+.3f %+.3f %.3f, %.3f x %.3f m, normal %+.2f %+.2f %+.2f, uv %.5f..%.5f %.5f..%.5f' % (
            b, tex, nt, *c, w, h, *n, uv[:, 0].min(), uv[:, 0].max(), uv[:, 1].min(), uv[:, 1].max()))
        print('    ' + ' '.join('(%.5f %.5f)' % tuple(x) for x in np.unique(np.round(uv, 5), axis=0)))
    if not found: print('no mirror-like face')


if __name__ == '__main__':
    main()
