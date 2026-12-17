# check_models.py: structural check of the game's (aliased) car models: per article, headers sorted by id, every part's
# data inside the file, every primitive's references found at their level and its indices inside the referenced parts.
# The unmodified models (CarModel.orig) already report 277 'uv ... beyond' notes: compare against those counts.
import sys, glob, os, struct
from paths import CAR_MODEL
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import mirror_glass_table as mg
bad = 0; tot = dict(files=0, articles=0, prims=0, tris=0)
DIR = sys.argv[1] if len(sys.argv) > 1 else CAR_MODEL
for fn in sorted(glob.glob(os.path.join(DIR, '*.crp'))):
    d = mg.unrefpack(open(fn, 'rb').read()); name = os.path.basename(fn); tot['files'] += 1
    na = struct.unpack_from('<I', d, 4)[0] >> 5
    for i in range(na):
        o = 16 + 16 * i; _, _, npart, off = struct.unpack_from('<4sIII', d, o)
        ids = [struct.unpack_from('<I', d, o + off * 16 + 16 * j)[0] for j in range(npart)]
        if ids != sorted(ids): print(name, 'article', i, 'headers not sorted'); bad += 1
    for ai, a in enumerate(mg.articles(d)):
        tot['articles'] += 1
        for p in a['parts']:
            if p['data'] + p['size'] > len(d): print(name, a['name'], p['typ'], hex(p['lvl']), 'data outside the file'); bad += 1
        for p in a['parts']:
            if p['typ'] != 'pr': continue
            b = p['data']; nref, nidx = struct.unpack_from('<II', d, b + 0x28); tot['prims'] += 1
            refs = {}
            for k in range(nref):
                t, roff, _, _, lv, _ = struct.unpack_from('<IIHHHH', d, b + 0x30 + 16 * k); refs[t] = (roff, lv)
            ib = b + 0x30 + 16 * nref; idx = {}
            for k in range(nidx):
                raw, ioff = struct.unpack_from('<4sI', d, ib + 8 * k); idx[raw[2:4]] = ioff
            db = ib + 8 * nidx; n = p['cnt']; tot['tris'] += n // 3
            if not n or not idx: continue
            isz = (p['size'] - (db - b)) // (len(idx) * n)
            for t, (roff, lv) in refs.items():
                typ = {7: 'vt', 19: 'vt', 8: 'uv', 20: 'uv'}.get(t)
                if not typ: continue
                part = [q for q in a['parts'] if q['typ'] == typ and q['lvl'] == lv]
                if not part: print(name, a['name'], 'pr', hex(p['lvl']), 'missing', typ, hex(lv)); bad += 1; continue
                q = part[0]; stride = 16 if typ == 'vt' else 8
                key = b'vI' if typ == 'vt' else (b'uI' if b'uI' in idx else b'vI')
                if key not in idx: continue
                ind = struct.unpack_from('<%d%s' % (n, 'H' if isz == 2 else 'B'), d, db + idx[key] * isz)
                if roff + stride * (max(ind) + 1) > q['size'] + 64 and roff // stride + max(ind) >= q['cnt']:
                    print(name, a['name'], 'pr', hex(p['lvl']), typ, hex(lv), 'index', max(ind), 'beyond', q['cnt'] - roff // stride); bad += 1
print(tot, 'problems', bad)
