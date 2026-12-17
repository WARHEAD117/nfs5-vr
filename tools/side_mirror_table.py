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
           cut to the black glass inside the light frame the sub-image paints round it (its dark texels' box mapped
           onto the glass: the texture coordinates are affine on it)
  outline  the glass (convex hull) in that rectangle's (s, t), 0..1, at most 8 points; the glasses are ovals
  normal   the fitted plane's normal toward the driver
  mesh     the glass triangles themselves (CRP) with their (s, t) in that rectangle (taken straight onto its plane): the
           image goes on them, not on the rectangle under the outline (the glasses are neither flat nor convex: on the
           944 the hull reached over a fold of the housing). All the side's articles that are on: the 944 draws two
           mirrors at once (SideMirror and SideMirrorLeft's coarser one, each in front in places). Where the rim is folded at both ends (944, 935: 10..15
           degrees off the glass), its inner end, toward the car, is left to the game: the flat game shows the frame's
           texels there past a dark fold of the housing, and with the image on it it stood out as a strip
Named by the car's name (tools/car_list.py) with the half height of mirror_points_table.py for the cop cars.
"""
import sys, os, glob
from paths import CAR_MODEL
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mirror_glass_table as mg
import eye_points_table as ep
import mirror_points_table as mp
import fsh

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
        box = (g['UV'][:, 0].min(), g['UV'][:, 0].max(), g['UV'][:, 1].min(), g['UV'][:, 1].max())
        dark = mp.opaque_box(page, box)
        K = np.c_[g['UV'], np.ones(len(s))]; Ms = np.linalg.lstsq(K, np.c_[s, t], rcond=None)[0]  # s, t affine on u, v
        # The black glass as the game paints it (356, 901: a round one in a chrome ring; 996, Boxster: a black disc the shape
        # of the oval glass; 964, 993: a square): a mask over the whole glass, the image only on its black texels.
        # Where the texture is stretched over the glass (993, 964, 996, 935, ...: a square one over a drop: off the affine map by
        # up to 38 mm) each sample takes its place on the texture from the triangle it lies in, as the game draws it.
        stretched = np.linalg.norm(K @ Ms - np.c_[s, t], axis=1).max() > STRETCH
        mask = glass_mask(page, box, Ms, s.min(), s.max(), t.min(), t.max(), np.c_[s, t].reshape(-1, 3, 2) if stretched else None, g['UV'].reshape(-1, 3, 2), dark) if dark != box else None
        if mask is None and dark != box:  # a painted light glass: the inside of its dark rim, with a frame (928, 944, 550)
            mask = glass_mask(page, box, Ms, s.min(), s.max(), t.min(), t.max(), np.c_[s, t].reshape(-1, 3, 2), g['UV'].reshape(-1, 3, 2), dark)
        if dark == box:  # black up to its edge (914, 930, 959): the image fills it but for an even black frame, or its edge is lost against the road
            g0, g1 = np.meshgrid(s.min() + (np.arange(MASK) + 0.5) / MASK * np.ptp(s), t.min() + (np.arange(MASK) + 0.5) / MASK * np.ptp(t))
            mask = np.round(frame(np.c_[g0.ravel(), g1.ravel()], np.c_[s, t].reshape(-1, 3, 2), np.ptp(s) / MASK).reshape(MASK, MASK) * 255).astype(np.uint8)
            if mask.min() == 255: mask = None
        if mask is not None: s0, s1, t0, t1 = s.min(), s.max(), t.min(), t.max()
        else: s0, s1, t0, t1 = s.min(), s.max(), t.min(), t.max()
        o = g['c'] + s0 * es + t0 * et; W, H = s1 - s0, t1 - t0
        g['corners'] = np.array([o, o + W * es, o + H * et, o + W * es + H * et]); g['cut'] = dark != box; g['mask'] = mask
        st_ = np.stack([(s - s0) / W, (t - t0) / H], 1)
        g['outline'] = hull8(st_)
        g['size'] = (W, H)
        # A rim folded at both ends (944, 935: 10..15 degrees off the glass): the inner end, toward the car, shows the
        # frame's texels past the coarse copy's dark fold in the flat game, and with the image on it stood out as a strip.
        seen, mesh = set(), []
        for P_, u in glass[(side, g['sub'])]:  # every article's glass on this side (one article can be on twice: 993)
            k = tuple(sorted(tuple(np.round(v, 4)) for v in P_))
            if k not in seen: seen.add(k); mesh.append((P_, u))
        N = np.array([np.cross(p[1] - p[0], p[2] - p[0]) for p, u in mesh]); A_ = np.linalg.norm(N, axis=1); Nu = N / A_[:, None]
        Nu = Nu * np.sign(Nu @ n)[:, None]; flat = np.ones(len(Nu), bool)
        for _ in range(3):
            m_ = (Nu[flat] * A_[flat, None]).sum(0); m_ /= np.linalg.norm(m_); flat = Nu @ m_ > np.cos(np.radians(9.5))
        inner = np.array([abs(p.mean(0)[0]) < abs(g['c'][0]) for p, u in mesh])
        rim = (~flat & inner).any() and (~flat & ~inner).any()
        g['mesh'] = [(P_, np.stack([((P_ - g['c']) @ es - s0) / W, ((P_ - g['c']) @ et - t0) / H], 1)) for (P_, u), f, i in zip(mesh, flat, inner) if not (rim and not f and i)]
    return out


MASK = 64  # mask samples per side of the glass rectangle
RIM = 0.0035  # metres of the glass's edge a stretched texture's mask leaves to the game (its painted frame, thinner than a sample in places)
STRETCH = 0.005  # metres the texture may be off an affine map of the glass and still count as one


def on_triangles(P, st, uv):
    """texture coordinates of the points P (n, 2) of the glass plane: each from the triangle of st (m, 3, 2) it lies in (or is
    least outside of, carried on past its edge)"""
    a, e1, e2 = st[:, 0], st[:, 1] - st[:, 0], st[:, 2] - st[:, 0]; area = e1[:, 0] * e2[:, 1] - e1[:, 1] * e2[:, 0]; ok = np.abs(area) > 1e-9
    a, e1, e2, area, uv = a[ok], e1[ok], e2[ok], area[ok], uv[ok]; d = P[:, None] - a[None]
    v = (d[..., 0] * e2[:, 1] - d[..., 1] * e2[:, 0]) / area; w = (e1[:, 0] * d[..., 1] - e1[:, 1] * d[..., 0]) / area; u = 1 - v - w
    # how far outside, in metres: the smallest barycentric weight times the height over that edge
    e3 = e2 - e1; height = np.abs(area)[:, None] / np.stack([np.linalg.norm(e3, axis=1), np.linalg.norm(e2, axis=1), np.linalg.norm(e1, axis=1)], 1)
    k = (np.stack([u, v, w], 2) * height[None]).min(2).argmax(1); i = np.arange(len(P))
    return u[i, k, None] * uv[k, 0] + v[i, k, None] * uv[k, 1] + w[i, k, None] * uv[k, 2]


def glass_mask(page, uvbox, Ms, s0, s1, t0, t1, st=None, uv=None, darkbox=None):
    """MASK x MASK coverage (0..255, rows down t, columns along s) of the glass rectangle s0..s1, t0..t1 by its black
    glass: the largest 4-connected group of black opaque texels (luminance < 40) in the glass's uv box, as darkness,
    sampled bilinearly (the image is cut where it crosses half). None when that group fills less than 0.6 of its own box (a painted light glass whose rim is black).
    st, uv: the triangles (glass plane, texture) of a glass its texture is stretched over; a painted light one of those gets the
    inside of its rim's box (darkbox) there."""
    S = page.shape[0]; u0, u1, v0, v1 = uvbox
    x0, x1 = max(int(np.floor(u0 * S)) - 1, 0), min(int(np.ceil(u1 * S)) + 1, S); y0, y1 = max(int(np.floor(v0 * S)) - 1, 0), min(int(np.ceil(v1 * S)) + 1, S)
    # Black (luminance < 40): at 70 the 356's glass joined the shadow past its chrome ring through one texel of 67.
    c = page[y0:y1, x0:x1].astype(int); dark = (c[..., 3] >= 128) & (c[..., :3].mean(2) < 40)
    label = np.zeros(dark.shape, int); best, size = 0, 0
    for i0, j0 in zip(*np.nonzero(dark)):
        if label[i0, j0]: continue
        n = label.max() + 1; stack = [(i0, j0)]; label[i0, j0] = n; count = 0
        while stack:
            i, j = stack.pop(); count += 1
            for a, b in ((i + 1, j), (i - 1, j), (i, j + 1), (i, j - 1)):
                if 0 <= a < dark.shape[0] and 0 <= b < dark.shape[1] and dark[a, b] and not label[a, b]: label[a, b] = n; stack.append((a, b))
        if count > size: best, size = n, count
    if not size: return None
    ys, xs = np.nonzero(label == best)
    light = size < 0.6 * (np.ptp(ys) + 1) * (np.ptp(xs) + 1)
    if light and st is None: return None
    # Darkness rather than the group itself (a 10 texel disc would show its texel steps): 1 black .. 0 at luminance 150,
    # within the group grown by one texel (its edge texels, not the dark shadow past the 356's chrome ring).
    G = label == best; grown = G.copy(); grown[1:] |= G[:-1]; grown[:-1] |= G[1:]; grown[:, 1:] |= G[:, :-1]; grown[:, :-1] |= G[:, 1:]
    B = np.clip((150 - c[..., :3].mean(2)) / 100, 0, 1) * (c[..., 3] >= 128) * grown
    if light:  # inside the rim's box, half at its edge
        gy, gx = np.mgrid[0:B.shape[0], 0:B.shape[1]]; gx = gx + x0 + 0.5; gy = gy + y0 + 0.5
        B = np.clip(0.5 + np.min([gx - darkbox[0] * S, darkbox[1] * S - gx, gy - darkbox[2] * S, darkbox[3] * S - gy], 0), 0, 1)
    Mu = np.linalg.inv(np.c_[Ms, [0, 0, 1]])  # (u, v, 1) @ [Ms | e3] = (s, t, 1): its inverse takes s, t to u, v
    ss, tt = np.meshgrid(s0 + (np.arange(MASK) + 0.5) / MASK * (s1 - s0), t0 + (np.arange(MASK) + 0.5) / MASK * (t1 - t0))
    Q = np.c_[ss.ravel(), tt.ravel(), np.ones(MASK * MASK)] @ Mu if st is None else on_triangles(np.c_[ss.ravel(), tt.ravel()], st, uv)
    x = Q[:, 0] * S - 0.5 - x0; y = Q[:, 1] * S - 0.5 - y0
    xi = np.clip(np.floor(x).astype(int), 0, B.shape[1] - 2); yi = np.clip(np.floor(y).astype(int), 0, B.shape[0] - 2)
    fx = np.clip(x - xi, 0, 1); fy = np.clip(y - yi, 0, 1)
    m = B[yi, xi] * (1 - fx) * (1 - fy) + B[yi, xi + 1] * fx * (1 - fy) + B[yi + 1, xi] * (1 - fx) * fy + B[yi + 1, xi + 1] * fx * fy
    if st is None and size < 0.85 * (np.ptp(ys) + 1) * (np.ptp(xs) + 1):
        # A disc (a uniform one fills pi/4 of its box): ten texels across show steps, so the ellipse of its moments on the
        # glass plane (semi-axes 2 sigma, plus half a texel for its edge texels), soft over one sample.
        gy, gx = np.nonzero(grown); k = B[gy, gx]  # every texel of the disc weighted by its darkness (its edge texels in part)
        P = np.c_[(gx + x0 + 0.5) / S, (gy + y0 + 0.5) / S, np.ones(len(gx))] @ Ms
        mu = (P * k[:, None]).sum(0) / k.sum(); D_ = P[:, :2] - mu[:2]; C = (D_ * k[:, None]).T @ D_ / k.sum(); w, V = np.linalg.eigh(C)
        mu = mu[:2]; R = 2 * np.sqrt(np.maximum(w, 1e-12))
        D = np.c_[ss.ravel(), tt.ravel()] - mu; r = np.sqrt((((D @ V) / R) ** 2).sum(1))
        m = np.clip(0.5 + (1 - r) * R.min() / ((s1 - s0) / MASK), 0, 1)
    elif st is not None and not light and size < 0.85 * (np.ptp(ys) + 1) * (np.ptp(xs) + 1):
        # The same disc on a stretched texture (996, Boxster, GT3): its ellipse on the texture, soft over one texel.
        gy, gx = np.nonzero(grown); k = B[gy, gx]; P = np.c_[gx, gy].astype(float); mu = (P * k[:, None]).sum(0) / k.sum(); D_ = P - mu
        w, V = np.linalg.eigh((D_ * k[:, None]).T @ D_ / k.sum()); R = 2 * np.sqrt(np.maximum(w, 1e-12))
        m = np.clip(0.5 + (1 - np.sqrt((((np.c_[x, y] - mu) @ V / R) ** 2).sum(1))) * R.min(), 0, 1)
        # On the glass it has a kink at every edge of the triangles: where an ellipse there is all but the same (Boxster), that.
        P = np.c_[ss.ravel(), tt.ravel()]; mu = (P * m[:, None]).sum(0) / m.sum(); D_ = P - mu; w, V = np.linalg.eigh((D_ * m[:, None]).T @ D_ / m.sum()); R = 2 * np.sqrt(w)
        e = np.clip(0.5 + (1 - np.sqrt(((D_ @ V / R) ** 2).sum(1))) * R.min() / ((s1 - s0) / MASK), 0, 1); within = on_glass(P, st)
        if np.abs(e - m)[within].sum() < 0.07 * m[within].sum(): m = e
    if st is not None: m = np.minimum(m, frame(np.c_[ss.ravel(), tt.ravel()], st, (s1 - s0) / MASK))
    return np.round(m.reshape(MASK, MASK) * 255).astype(np.uint8)


def on_glass(P, st):
    """which of the points P (n, 2) lie on one of the triangles st"""
    out = np.zeros(len(P), bool)
    for q in st:
        c = [(q[(i + 1) % 3][0] - q[i][0]) * (P[:, 1] - q[i][1]) - (q[(i + 1) % 3][1] - q[i][1]) * (P[:, 0] - q[i][0]) for i in range(3)]; out |= (np.min(c, 0) >= 0) | (np.max(c, 0) <= 0)
    return out


def frame(P, st, soft):
    """coverage of an image that ends RIM inside the edge of a convex glass, all round (a distance: no steps); 1 for one that is not"""
    H = convex(st.reshape(-1, 2)); e = np.roll(H, -1, 0) - H; L = np.linalg.norm(e, axis=1); area = lambda Q: abs((Q[:, 0] * np.roll(Q[:, 1], -1) - Q[:, 1] * np.roll(Q[:, 0], -1)).sum()) / 2
    if area(H) >= 1.06 * sum(area(q) for q in st): return np.ones(len(P))
    d = P[:, None] - H[None]; inside = ((e[None, :, 0] * d[..., 1] - e[None, :, 1] * d[..., 0]) / L).min(1)
    return np.clip(0.5 + (inside - RIM) / soft, 0, 1)


def convex(P):
    """the convex hull of points (n, 2), anticlockwise (x right, y up)"""
    P = sorted({(round(float(a), 5), round(float(b), 5)) for a, b in P}); hull = []
    for seq in (P, P[::-1]):
        h = []
        for p in seq:
            while len(h) >= 2 and (h[-1][0] - h[-2][0]) * (p[1] - h[-2][1]) - (h[-1][1] - h[-2][1]) * (p[0] - h[-2][0]) <= 1e-12: h.pop()
            h.append(p)
        hull += h[:-1]
    return np.array(hull)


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
             '// mesh: the glass triangles (meshCount, CRP, 3 vertices each) and their vertices\' (s, t) in the rectangle (outside 0..1:',
             '// the light frame round the black glass, left as the game draws it). mask: index in kMasks (-1: none), the black glass',
             '// painted on it as coverage of the rectangle (MaskSize x MaskSize, rows down t): the image only where it is.',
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
                print('%-14s %-2d %-16s %s %-5s tris %2d flat %.3f n %s centre %s size %.3f x %.3f cut %d outline %d mask %d' % (r['car'], r['style'], r['name'][:16], side, g['sub'], len(g['tris']), g['flat'],
                      np.round(g['n'], 2), np.round(g['c'], 3), g['size'][0], g['size'][1], g['cut'], len(g['outline']), g['mask'] is not None))
    entries = named(rows, cm)
    if len(args) > 1: open(args[1], 'w', newline='\n').write(header(entries)); print('wrote', args[1], len(entries), 'glasses')


if __name__ == '__main__':
    main()
