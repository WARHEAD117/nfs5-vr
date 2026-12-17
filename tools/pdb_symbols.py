# Public symbols of a PDB (MSF 7.0) as (rva, name), for sample_profile.py output: the DBI stream names the symbol
# record stream; S_PUB32 records hold section:offset, turned into RVAs with the DLL's section table.
#   python pdb_symbols.py dx11z_live_native.pdb dx11z_live_native.dll prof.json   (prof.json from sample_profile.py)
import struct, sys, json, bisect
import pefile

def streams(path):
    d = open(path, 'rb').read()
    assert d.startswith(b'Microsoft C/C++ MSF 7.00\r\n\x1aDS\0\0\0'), 'not an MSF 7.0 PDB'
    block, _, _, dirbytes, _, dirmap = struct.unpack_from('<6I', d, 32)
    nblocks = (dirbytes + block - 1) // block
    dirblocks = struct.unpack_from('<%dI' % nblocks, d, dirmap * block)
    dirdata = b''.join(d[b * block:(b + 1) * block] for b in dirblocks)[:dirbytes]
    count = struct.unpack_from('<I', dirdata)[0]
    sizes = struct.unpack_from('<%dI' % count, dirdata, 4)
    pos, out = 4 + 4 * count, []
    for s in sizes:
        if s == 0xFFFFFFFF: s = 0
        n = (s + block - 1) // block
        blocks = struct.unpack_from('<%dI' % n, dirdata, pos); pos += 4 * n
        out.append(b''.join(d[b * block:(b + 1) * block] for b in blocks)[:s])
    return out

def publics(pdb, dll):
    st = streams(pdb)
    dbi = st[3]
    symrec = struct.unpack_from('<H', dbi, 20)[0]   # DBI header: SymRecordStream index
    pe = pefile.PE(dll, fast_load=True)
    secs = [s.VirtualAddress for s in pe.sections]
    data, pos, out = st[symrec], 0, []
    while pos + 4 <= len(data):
        length, kind = struct.unpack_from('<HH', data, pos)
        if kind == 0x110E:   # S_PUB32: flags, offset, segment, name
            _, off, seg = struct.unpack_from('<IIH', data, pos + 4)
            name = data[pos + 14:data.index(b'\0', pos + 14)].decode('utf-8', 'replace')
            if 1 <= seg <= len(secs): out.append((secs[seg - 1] + off, name))
        pos += 2 + length
    return sorted(out)

def procedures(pdb, dll):
    """every function (S_GPROC32 / S_LPROC32 of the module streams, static and inlined-out ones too) as (rva, size, name),
    sorted: finer than the publics, which leave a static function to the public before it"""
    st = streams(pdb)
    dbi = st[3]
    modsize = struct.unpack_from('<I', dbi, 24)[0]
    pe = pefile.PE(dll, fast_load=True)
    secs = [s.VirtualAddress for s in pe.sections]
    out, pos, end = [], 64, 64 + modsize
    while pos < end:
        stream = struct.unpack_from('<H', dbi, pos + 34)[0]; symbytes = struct.unpack_from('<I', dbi, pos + 36)[0]
        p = pos + 64
        p = dbi.index(b'\0', p) + 1; p = dbi.index(b'\0', p) + 1  # module and object names
        pos = (p + 3) & ~3
        if stream == 0xFFFF or stream >= len(st): continue
        data, q = st[stream], 4
        while q + 4 <= min(symbytes, len(data)):
            length, kind = struct.unpack_from('<HH', data, q)
            if kind in (0x1110, 0x110F):
                size, off, seg = struct.unpack_from('<I', data, q + 16)[0], struct.unpack_from('<I', data, q + 32)[0], struct.unpack_from('<H', data, q + 36)[0]
                name = data[q + 39:data.index(b'\0', q + 39)].decode('utf-8', 'replace')
                if 1 <= seg <= len(secs): out.append((secs[seg - 1] + off, size, name))
            if length < 2: break
            q += 2 + length
    return sorted(out)


def by_function(pdb, dll, prof, module='dx7z.dll', key='raw'):
    """sample_profile.py's exact addresses of one module summed per function (procedures), percent of all samples"""
    procs = procedures(pdb, dll); starts = [a for a, _, _ in procs]; total = max(prof['samples'], 1)
    out = {}
    for k, v in prof.get(key, {}).items():
        m, o = k.split('+'); 
        if m != module: continue
        o = int(o, 16); i = bisect.bisect_right(starts, o) - 1
        name = procs[i][2] if i >= 0 and o < procs[i][0] + procs[i][1] else '?%x' % o
        out[name] = out.get(name, 0) + v
    return sorted(((n, 100.0 * v / total) for n, v in out.items()), key=lambda x: -x[1])


if __name__ == '__main__' and len(sys.argv) > 4 and sys.argv[4] == '--functions':
    for n, pct in by_function(sys.argv[1], sys.argv[2], json.load(open(sys.argv[3])))[:40]: print('%5.1f%%  %s' % (pct, n[:120]))
    sys.exit(0)

if __name__ == '__main__':
    syms = publics(sys.argv[1], sys.argv[2])
    rvas = [r for r, _ in syms]
    prof = json.load(open(sys.argv[3]))
    module = sys.argv[4] if len(sys.argv) > 4 else 'dx7z.dll'
    # sample_profile.py reports 256-byte buckets; the symbols overlapping each bucket
    for bucket, pct in prof['functions']:
        if not bucket.startswith(module + '+'): continue
        rva = int(bucket.split('+')[1], 16)
        i = bisect.bisect_right(rvas, rva) - 1
        names = []
        while i < len(syms) and (i < 0 or syms[i][0] < rva + 256):
            if i >= 0: names.append(syms[i][1][:90])
            i += 1
        print('%5.1f%%  %s  %s' % (pct, bucket, ' | '.join(names[:3])))
