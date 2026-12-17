"""The cars at their finest detail in the race: every article's detail level 2 made level 1.

usage: python carmodel_hilod.py <original CarModel dir> <output dir> [--report]      (prepare_game.py does this for a game copy)

An article of a car model (.crp) keeps per detail level its draw primitives ('pr', id low half 0x1000 (finest) ..
0x7000, the low 12 bits a material group) and its vertices, coordinates, normals and the rest ('vt', 'uv', 'nm', '$n',
'dz', 'tr': the low 4 bits the level, above them an animation frame (the driver's hands: 0x11 .. 0x91), vt's second set
with 0x8000). Near the car (cockpit, close chase) the game draws level 2 whatever the car detail option (3 here); level
1 shows only in the showroom (a cockpit frame of the 993: the steering wheel at level 1, the dash, door, interior and
the driver's hands, half as fine, at level 2). So in every article with both, level 2's parts become level 1's: each
level 2 header points at the data of its level 1 twin (two headers may share it), level 1 parts without a twin get a
level 2 header (level 1's extra material groups: the hands' 4 against 2, 20 exterior articles), and level 2 primitive
groups level 1 lacks go. The game picks a level's vertices by the level it draws (only the primitives repointed drew
the fine triangles on the coarse vertices), finds parts by binary search over the article's headers, sorted by id
(article flag 8), and adds a part's offset to its header's address (32 bits: a block placed after the data works). An
article whose header count grows gets its block at the end of the file. The showroom keeps level 1.
Output is refpack with literal blocks only (the game's loader takes the stream as is); files with nothing to change are
copied as they are. The originals stay in CarModel.orig; the offline tables read the game's files (their level 2 is
level 1).
"""
import sys, os, glob, shutil, struct
import mirror_glass_table as mg

LEVELLED = (b'vt', b'uv', b'nm', b'$n', b'dz', b'tr')  # two-letter types tagged by level in the low 4 bits


def exterior(d, b):
    nref = struct.unpack_from('<I', d, b + 0x28)[0]
    return any(struct.unpack_from('<I', d, b + 0x30 + 16 * k)[0] in (19, 20) for k in range(nref))


def kind(pid):
    """'pr', a levelled type or None, from a part id (two type letters reversed in the high half)"""
    t = struct.pack('<I', pid)[2:4][::-1]
    return 'pr' if t == b'pr' else ('lv' if t in LEVELLED else None)


def level(pid):
    low = pid & 0xFFFF
    return low >> 12 if kind(pid) == 'pr' else low & 0xF


def twin(pid, lv):
    """the id of the same part at level lv"""
    return (pid & 0xFFFF0FFF) | (lv << 12) if kind(pid) == 'pr' else (pid & 0xFFFFFFF0) | lv


def alias(d, stats):
    """d: the unpacked model (bytearray); returns it changed (grown when header blocks move to its end)"""
    na = struct.unpack_from('<I', d, 4)[0] >> 5
    for i in range(na):
        o = 16 + 16 * i; magic, b, npart, off = struct.unpack_from('<4sIII', d, o)
        base = o + off * 16
        heads = {}
        for j in range(npart):
            po = base + 16 * j; pid, pinfo, cnt, poff = struct.unpack_from('<IIII', d, po)
            heads[pid] = [pinfo, cnt, (po + poff) & 0xFFFFFFFF]
        prs = [k for k in heads if kind(k) == 'pr']
        if not ({level(k) for k in prs} >= {1, 2}): continue
        new = dict(heads); changed = 0
        for k in list(heads):
            if kind(k) is None or level(k) != 1: continue
            k2 = twin(k, 2)
            if new.get(k2) != heads[k]:
                stats['added' if k2 not in new else 'repointed'] += 1; new[k2] = list(heads[k]); changed += 1
        for k in list(new):
            if kind(k) == 'pr' and level(k) == 2 and twin(k, 1) not in heads:
                del new[k]; stats['dropped'] += 1; changed += 1
        if not changed: continue
        stats['articles'] += 1
        stats['exterior' if all(exterior(d, heads[k][2]) for k in prs) else 'interior'] += 1
        if len(new) > npart:
            while len(d) % 16: d.append(0)
            base = len(d); d.extend(bytes(16 * len(new))); stats['moved'] += 1
            struct.pack_into('<II', d, o + 8, len(new), (base - o) // 16)
        else:
            struct.pack_into('<I', d, o + 8, len(new))
        for j, (pid, (pinfo, cnt, data)) in enumerate(sorted(new.items())):
            po = base + 16 * j; struct.pack_into('<IIII', d, po, pid, pinfo, cnt, (data - po) & 0xFFFFFFFF)
    return d


def refpack_literal(d):
    out = bytearray([0x10, 0xFB]) + len(d).to_bytes(3, 'big')
    p = 0
    while len(d) - p >= 4:
        k = min(112, (len(d) - p) & ~3)
        out.append(0xE0 + (k >> 2) - 1); out += d[p:p + k]; p += k
    out.append(0xFC + (len(d) - p)); out += d[p:]
    return bytes(out)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    if len(args) < 2: sys.exit(__doc__.split('\n\n')[1])
    convert(args[0], args[1], '--report' in sys.argv)


def convert(src, dst, report=False):
    """writes the .crp files of src, level 2 made level 1, to dst; returns the totals (articles 0: nothing left to convert)"""
    if not report: os.makedirs(dst, exist_ok=True)
    total = {}
    for fn in sorted(glob.glob(os.path.join(src, '*.crp'))):
        name = os.path.basename(fn); out = os.path.join(dst, name)
        stats = dict(articles=0, exterior=0, interior=0, repointed=0, added=0, dropped=0, moved=0)
        d = bytearray(mg.unrefpack(open(fn, 'rb').read()))
        if not name.startswith(('eas', 'eden', 'postship')): d = alias(d, stats)  # not cars (as the tables)
        if stats['articles']:
            packed = refpack_literal(bytes(d))
            assert mg.unrefpack(packed) == bytes(d)
            if not report: open(out, 'wb').write(packed)
        elif not report: shutil.copyfile(fn, out)
        for k, v in stats.items(): total[k] = total.get(k, 0) + v
        print('%-18s %s' % (name, ' '.join('%s %d' % kv for kv in stats.items())))
    print('total', total)
    return total


if __name__ == '__main__':
    main()
