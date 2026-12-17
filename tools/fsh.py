"""EA FSH (SHPI) images as used by NFS5's car models: the textures a CRP embeds ('sf' misc entries, file index - 1 of the
.tpg [header] fileN list) and their places on the texture page the game packs them into.

Each image: header byte type, 3 bytes size, u16 width, height, x centre, y centre, x position, y position (low 10 bits:
the image's place on its texture page, which is what the CRP's texture coordinates address), then the pixels.
Types decoded: 0x7D 32-bit ARGB, 0x78 565, 0x6D 4444, 0x7E 1555, 0x7B 8-bit with a following palette.
"""
import struct
import numpy as np


def _565(v):
    return np.stack([(v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31, np.full_like(v, 255)], -1).astype(np.uint8)


def images(b):
    """[(name, type, width, height, x, y, rgba array or None)] of the first SHPI block in b"""
    o = b.find(b'SHPI')
    if o < 0: return []
    n = struct.unpack_from('<I', b, o + 8)[0]; out = []
    for i in range(n):
        name, off = struct.unpack_from('<4sI', b, o + 16 + 8 * i)
        p = o + off; typ = b[p]; w, h, cx, cy, px, py = struct.unpack_from('<6H', b, p + 4); q = p + 16
        if typ == 0x7D: im = np.frombuffer(b, np.uint8, w * h * 4, q).reshape(h, w, 4)[..., [2, 1, 0, 3]]
        elif typ == 0x78: im = _565(np.frombuffer(b, np.uint16, w * h, q).reshape(h, w).astype(np.uint32))
        elif typ == 0x6D:
            v = np.frombuffer(b, np.uint16, w * h, q).reshape(h, w).astype(np.uint32)
            im = np.stack([((v >> 8) & 15) * 17, ((v >> 4) & 15) * 17, (v & 15) * 17, (v >> 12) * 17], -1).astype(np.uint8)
        elif typ == 0x7E:
            v = np.frombuffer(b, np.uint16, w * h, q).reshape(h, w).astype(np.uint32)
            im = np.stack([((v >> 10) & 31) * 255 // 31, ((v >> 5) & 31) * 255 // 31, (v & 31) * 255 // 31, (v >> 15) * 255], -1).astype(np.uint8)
        elif typ == 0x7B:
            idx = np.frombuffer(b, np.uint8, w * h, q).reshape(h, w); pp = q + w * h
            while pp < len(b) and b[pp] not in (0x2A, 0x24, 0x22, 0x2D): pp += 1
            pt = b[pp]; pw = struct.unpack_from('<H', b, pp + 4)[0]; pq = pp + 16
            if pt == 0x2A: pal = np.frombuffer(b, np.uint8, pw * 4, pq).reshape(pw, 4)[:, [2, 1, 0, 3]]
            elif pt == 0x24: pal = np.concatenate([np.frombuffer(b, np.uint8, pw * 3, pq).reshape(pw, 3)[:, ::-1], np.full((pw, 1), 255, np.uint8)], 1)
            else: pal = _565(np.frombuffer(b, np.uint16, pw, pq).astype(np.uint32))
            im = pal[idx]
        else: im = None
        out.append((name.decode('latin1'), typ, w, h, px & 0x3FF, py & 0x3FF, im))
    return out


def page(b, size=256):
    """the texture page the images of b are packed into (RGBA, size x size)"""
    A = np.zeros((size, size, 4), np.uint8)
    for name, typ, w, h, x, y, im in images(b):
        if im is None or x >= size or y >= size: continue
        A[y:y + h, x:x + w] = im[:min(h, size - y), :min(w, size - x)]
    return A
