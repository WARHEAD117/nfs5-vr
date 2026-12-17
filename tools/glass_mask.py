"""The part of a car's mirror glass the reflection goes on, as the game paints it (side_mirror_table.py: the door mirrors,
mirror_points_table.py: the one inside)."""
import numpy as np

MASK = 64       # mask samples per side of the glass rectangle
CELL = 0.001    # metres of a cell of the raster the glass is measured on
REACH = 0.012   # metres: the mask holds the distance to the image's edge, half at the edge, 0 and 1 this far outside and inside
# A door mirror. frame: metres of the edge left to the game all round: the black frame it paints on the 928 and the 944
# (8..10 mm). edge: metres of black left at a painted black glass's edge, where that lies further in than frame (993: a pale
# strip). smooth: metres (sigma) the shape is smoothed by: a texel is 10..20 mm on it, and the triangles bend it.
DOOR = dict(frame=0.008, edge=0.001, smooth=0.006)
# The mirror inside: texels of 3..6 mm, painted frames of 3..8 mm (356, 901, 944, 996).
INSIDE = dict(frame=0.004, edge=0.0, smooth=0.003)
# The 550's glass fades into its black frame on one side: its box on the sub-image, read from the picture (texels, x0 y0 x1 y1).
BOXES = {(24, 16): (3.0, 2.7, 22.0, 12.5)}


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


def painted(page, uvbox, sub):
    """(field, x0, y0, kind): the glass the game paints on the texels of the uv box, as a field over them that is 0 at its
    edge and above 0 on it (bilinear between texel centres). kind: 'light' a light glass in a black frame (928, 944, 550),
    'black' a black one in another colour (356, 901: a chrome ring; 930: grey; 964, 993, 996, Boxster, GT1), 'all' one
    without a frame (the door mirrors of the 914 and 959, black to the edge; inside: the 914's, see-through, the 935's, silver, the Boxster's)"""
    S = page.shape[0]; u0, u1, v0, v1 = uvbox
    x0, x1 = max(int(np.floor(u0 * S)) - 1, 0), min(int(np.ceil(u1 * S)) + 1, S); y0, y1 = max(int(np.floor(v0 * S)) - 1, 0), min(int(np.ceil(v1 * S)) + 1, S)
    c = page[y0:y1, x0:x1].astype(float); light = c[..., :3].max(2); light[c[..., 3] < 128] = 255
    if sub and (sub[3], sub[4]) in BOXES:
        bx0, by0, bx1, by1 = BOXES[(sub[3], sub[4])]; gy, gx = np.mgrid[0:light.shape[0], 0:light.shape[1]]; gx = gx + x0 + 0.5 - sub[1]; gy = gy + y0 + 0.5 - sub[2]
        return np.min([gx - bx0, bx1 - gx, gy - by0, by1 - gy], 0), x0, y0, 'light'
    h, w = light.shape; core = np.median(light[int(h * .35):int(np.ceil(h * .65)), int(w * .3):int(np.ceil(w * .7))])
    if core > 60:
        dark = np.percentile(light, 5)
        if dark > core / 2: return np.ones_like(light), x0, y0, 'all'
        field = light - (core + dark) / 2; kind = 'light'
    else:
        edge = np.percentile(np.concatenate([light[1], light[-2], light[:, 1], light[:, -2]]), 85)
        if edge - core < 30: return np.ones_like(light), x0, y0, 'all'
        field = core + min((edge - core) / 2, 50) - light; kind = 'black'  # (50: the chrome frames' shadows are 90..120)
    # only the piece round the middle (not the light housing past the 928's black frame, not the shadow past the 356's chrome ring)
    on = field > 0; grown = np.zeros(on.shape, bool); stack = [min(zip(*np.nonzero(on)), key=lambda q: abs(q[0] - h / 2) + abs(q[1] - w / 2))]
    while stack:
        i, j = stack.pop()
        if not (0 <= i < h and 0 <= j < w) or grown[i, j] or not on[i, j]: continue
        grown[i, j] = True; stack += [(i + 1, j), (i - 1, j), (i, j + 1), (i, j - 1)]
    return np.where(on & ~grown, -np.abs(field), field), x0, y0, kind


def blur(A, sigma):
    """A smoothed by a Gaussian (cells), 0 outside"""
    n = int(np.ceil(3 * sigma)); k = np.exp(-0.5 * (np.arange(-n, n + 1) / sigma) ** 2); k /= k.sum()
    for axis in (0, 1): A = np.apply_along_axis(lambda q: np.convolve(q, k, 'same'), axis, A)
    return A


def contour(F):
    """the convex polygon (n, 2: column, row) round the part of the field F above a half, its edge between the cells"""
    a, b = F[:, :-1], F[:, 1:]; i, j = np.nonzero((a > .5) != (b > .5)); P = [np.c_[j + (.5 - a[i, j]) / (b[i, j] - a[i, j]), i]]
    a, b = F[:-1], F[1:]; i, j = np.nonzero((a > .5) != (b > .5)); P += [np.c_[j, i + (.5 - a[i, j]) / (b[i, j] - a[i, j])]]
    P = sorted(map(tuple, np.concatenate(P))); hull = []
    for seq in (P, P[::-1]):
        h = []
        for p in seq:
            while len(h) >= 2 and (h[-1][0] - h[-2][0]) * (p[1] - h[-2][1]) - (h[-1][1] - h[-2][1]) * (p[0] - h[-2][0]) <= 0: h.pop()
            h.append(p)
        hull += h[:-1]
    return np.array(hull)


def distance(H, P):
    """signed distance of the points P (n, 2) to the edge of the convex polygon H, above 0 inside"""
    e = np.roll(H, -1, 0) - H; d = P[:, None] - H[None]; k = np.clip((d * e).sum(2) / (e ** 2).sum(1), 0, 1)
    near = np.sqrt(((d - k[..., None] * e) ** 2).sum(2)).min(1); inside = (e[:, 0] * d[..., 1] - e[:, 1] * d[..., 0] >= 0).all(1)
    return np.where(inside, near, -near)


def glass_mask(page, st, uv, every, rect, sub, frame, edge, smooth):
    """(MASK x MASK bytes, kind): where the image goes on the rectangle rect = (s0, s1, t0, t1) of the glass plane, rows down
    t, columns along s: the distance to its edge (REACH), the edge at half. The image covers the glass the game paints
    (painted; each point takes its texel from the triangle it lies in, as the game draws it: the textures are stretched over
    the glasses by up to 38 mm) but for `frame` along the glass's own edge, its corners rounded.
    st, uv: the triangles (glass plane, metres; texture) the texture is read from; every: all the glass's triangles (the 944 has two copies); sub: the sub-image
    (name, x, y, width, height) or None"""
    s0, s1, t0, t1 = rect; pad = 8; w, h = int(np.ceil((s1 - s0) / CELL)) + 2 * pad, int(np.ceil((t1 - t0) / CELL)) + 2 * pad
    X, Y = np.meshgrid(s0 + (np.arange(w) - pad + 0.5) * CELL, t0 + (np.arange(h) - pad + 0.5) * CELL); P = np.c_[X.ravel(), Y.ravel()]
    whole = on_glass(P, every).reshape(h, w); whole = blur(whole.astype(float), 1.5) > 0.5  # (closes the seams)
    field, x0, y0, kind = painted(page, (uv[..., 0].min(), uv[..., 0].max(), uv[..., 1].min(), uv[..., 1].max()), sub)
    q = on_triangles(P, st, uv) * page.shape[0] - 0.5 - (x0, y0); xi = np.clip(np.floor(q[:, 0]).astype(int), 0, field.shape[1] - 2); yi = np.clip(np.floor(q[:, 1]).astype(int), 0, field.shape[0] - 2)
    fx = np.clip(q[:, 0] - xi, 0, 1); fy = np.clip(q[:, 1] - yi, 0, 1)
    f = field[yi, xi] * (1 - fx) * (1 - fy) + field[yi, xi + 1] * fx * (1 - fy) + field[yi + 1, xi] * (1 - fx) * fy + field[yi + 1, xi + 1] * fx * fy
    cell = np.c_[np.tile(np.arange(w), h), np.repeat(np.arange(h), w)].astype(float); within = lambda H, d: distance(H, cell).reshape(h, w) > d / CELL
    R = within(contour(whole.astype(float)), frame)  # every glass is convex (but for a millimetre or two of the 550's)
    if kind != 'all':
        F = blur((whole & (f.reshape(h, w) > 0)).astype(float), smooth / CELL)
        if round(w / h, 1) in (0.9, 1.0, 1.1): kind = 'round'; G = ellipse(F > 0.5)  # in a chrome ring wider than the frame
        else: R &= within(contour(F), 0 if kind == 'light' else edge)
    if kind != 'round': G = contour(blur(R.astype(float), smooth / CELL))
    S, T = np.meshgrid((np.arange(MASK) + 0.5) / MASK * (s1 - s0) / CELL + pad - 0.5, (np.arange(MASK) + 0.5) / MASK * (t1 - t0) / CELL + pad - 0.5)
    m = 0.5 + distance(G, np.c_[S.ravel(), T.ravel()]) * CELL / (2 * REACH)
    return np.round(np.clip(m, 0, 1).reshape(MASK, MASK) * 255).astype(np.uint8), kind


def ellipse(R):
    """the ellipse (a polygon, as contour) of the region R's moments: the round glasses of the 356 and the 901 are ten texels across"""
    P = np.argwhere(R)[:, ::-1].astype(float); mu = P.mean(0); w, V = np.linalg.eigh(np.cov((P - mu).T)); a = np.linspace(0, 2 * np.pi, 120, endpoint=False)
    H = mu + (np.c_[np.cos(a), np.sin(a)] * 2 * np.sqrt(w)) @ V.T; e = H[1] - H[0]; d = mu - H[0]; return H if e[0] * d[1] - e[1] * d[0] > 0 else H[::-1]


def on_glass(P, st):
    """which of the points P (n, 2) lie on one of the triangles st"""
    out = np.zeros(len(P), bool)
    for q in st:
        c = [(q[(i + 1) % 3][0] - q[i][0]) * (P[:, 1] - q[i][1]) - (q[(i + 1) % 3][1] - q[i][1]) * (P[:, 0] - q[i][0]) for i in range(3)]; out |= (np.min(c, 0) >= 0) | (np.max(c, 0) <= 0)
    return out
