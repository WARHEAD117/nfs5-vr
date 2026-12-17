"""Offline: a VR eye point for every NFS5 cockpit, as a correction to the game's cockpit camera offset.

usage: python eye_points_table.py [GameData\\CarModel dir] [output .hpp] [--report]

Where the game's cockpit camera comes from (nfs5.exe, static):
  The car loader 0x441B00 reads the car's GameData\\CarModel\\<car>.tpg [header]: 'drivercampos' (x,y,z) and
  'drivercamrot' (pitch,yaw,roll degrees), then 'drivercamposstyle%d'/'drivercamrotstyle%d' with the body style
  index car+0x568 (style s = tpg section [style<s+1>]) override them, into car+0x10E8 / car+0x10F4 (x and pitch
  negated when [0x65742C] > 0). 0x464268 copies them to the camera table: offset 0x5CF620 (entry 1 of the
  16-byte per-view table 0x5CF610), angles 0x627ECC. 0x4618B0 places the cockpit camera at car pos (+0x330) +
  C^T * offset (C = car rotation +0x364): the offset is in the car frame, x right, y up, z FORWARD, metres.
Car frame vs CRP model frame:
  CRP models have x to the car's left, y up from the ground, z backward (front wheels at -z). The car frame is the
  CRP turned 180 degrees about y and lowered by H: car = (-x, y - H, -z). H = half the height of the bounding box of
  the car's LOD 5 model, origin included (0x445090: half extents (max - min)/2 of LOD object [vec+0x10] for cars
  without flag 0x10 in car+0x52C, i.e. player and opponents; GetBounds 0x43DE90 starts min/max at 0, over the
  active articles' 'vt' arrays of that LOD). Articles are active when car[0x56C + 4*var] == value (Base +0x44 var,
  +0x45 value; the style section's geometryN/typeN set vars, all others 0; 0x43AE50 then picks the driver body
  var 9 from a driver index, table 0x5CD5C4 = bodies 2,3,4,5,10,8,9,7,1).
  Check: the driver logged the 356_1 mirror glass centre in camera space (level camera) at (0.294, 0.004, 0.500);
  the CRP glass centre is (0, 1.0055, -0.282), so the camera sits at CRP (0.294, 1.0015, 0.218); drivercampos
  (-0.2934, 0.3886, -0.2193) with H = 0.6135 (LOD 5 roof top 1.227) gives (0.2934, 1.0021, 0.2193).
Rule (all positions in CRP, per car and body style):
  height    eye = mean driver-model head centre (LOD 1, the bodies the game picks) + K_UP; K_UP from the 356_1
            ('the 356 feels right'), so the eye keeps the 356's place in the driver's head on every car.
  fore/aft  eye = steering wheel hub (Steer 'tr') + K_BACK behind it; K_BACK from the 356_1.
  open      a cockpit with nothing above the eye whose windscreen top is less than OPEN_LOW above that eye (the
            550 Spyder's aero screen cuts the view at eye level) gets the eye OPEN_MARGIN above the screen top;
            OPEN_MARGIN from the user's 550 seat (+0.150 up). Driver geometry alone puts the 550 only ~2 cm higher
            than the stock camera (head, seat cushion and shoulders agree), so the 550's +0.15 is not a body effect.
  roof      the eye stays at least ROOF_MIN below the lowest inner roof surface within ROOF_DISC of it.
  lateral   not changed (the stock x is the steering column on every car within 1 cm, the 959 4 cm).
Runtime key: the base offset triple the observer reads at 0x5CF620 (|x|, y, z), tolerance 5e-4. Styles and cars
with one triple share an entry: the mean if they agree within 1.5 cm, else civilian cars win over cop cars (cop
light bars raise H, so the same offset sits 6-7 cm higher in a cop car).
"""
import sys, os, glob, re
from paths import CAR_MODEL
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from mirror_glass_table import unrefpack, articles, prims

CALIB_REF = ('356_1', 0)                 # quick race 356: stock camera feels right
CALIB_550 = ('550', 0, 0.150, 0.016)     # user's seat for the 550 Spyder: up, forward (metres)
OPEN_LOW = 0.05       # windscreen top less than this above the eye: the screen frame crosses the view
ROOF_MIN = 0.10       # eye at least this far below the inner roof
ROOF_DISC = 0.08      # roof searched within this radius around the eye (head size)
OPEN_RAY = 0.60       # no surface within this height above the eye: open cockpit
GROUP_TOL = 0.015
BODIES = (1, 2, 3, 4, 5, 7, 8, 9, 10)  # var 9 values 0x43AE50 can pick (table 0x5CD5C4)
NOT_CABIN = ('DriverBody', 'LeftArm', 'RightArm', 'LeftHand', 'RightHand', 'Legs', 'LODDriver', 'Steer', 'Needle', 'Glare', 'Wheel', 'Tread')


def tpg(cm, car):
    sec, out = None, {}
    for line in open(os.path.join(cm, car + '.tpg'), encoding='latin1'):
        line = line.strip()
        if line.startswith('['): sec = line[1:-1]; out.setdefault(sec, {}); continue
        if '=' in line and sec: k, v = line.split('=', 1); out[sec][k.strip()] = v.strip()
    return out


def styles(cm, car):
    t = tpg(cm, car); h = t.get('header', {}); out = []
    for s in range(int(h.get('numstyles', '1'))):
        st = t.get('style%d' % (s + 1), {}); var = {}
        for k, v in st.items():
            m = re.match(r'geometry(\d+)$', k)
            if m: var[int(v)] = int(st.get('type' + m.group(1), '0'))
        key = h.get('drivercamposstyle%d' % s, h.get('drivercampos', '0,0,0'))
        out.append(dict(style=s, name=st.get('name', '-'), var=var, key=tuple(float(x) for x in key.split(','))))
    return out


def base_var(d, a):
    b = next(p for p in a['parts'] if p['typ'] == 'Base'); return d[b['data'] + 0x44], d[b['data'] + 0x45]


def transform(d, a, lvl):
    tr = [p for p in a['parts'] if p['typ'] == 'tr' and p['lvl'] == lvl]
    return np.frombuffer(d[tr[0]['data']:tr[0]['data'] + 64], np.float32).reshape(4, 4).astype(float) if tr else None


def lod_vertices(d, a, lod):
    vt = [p for p in a['parts'] if p['typ'] == 'vt' and p['lvl'] == lod]
    if not vt: return None
    V = np.frombuffer(d[vt[0]['data']:vt[0]['data'] + 16 * vt[0]['cnt']], np.float32).reshape(-1, 4)[:, :3].astype(float)
    M = transform(d, a, lod)
    return V if M is None else V @ M[:3, :3] + M[3, :3]


def triangles(d, a, lod=1):
    M = transform(d, a, lod); out = []
    for pr in prims(d, a):
        if pr['lvl'] >> 12 != lod or not pr['tris']: continue
        T = np.array([[c[0] for c in t] for t in pr['tris']], float)
        out.append(T if M is None else T @ M[:3, :3] + M[3, :3])
    return np.concatenate(out) if out else np.zeros((0, 3, 3))


def vertical_hits(T, x, z):
    """heights where the vertical line through (x, z) crosses the triangles"""
    if not len(T): return np.zeros(0)
    a, b, c = T[:, 0], T[:, 1], T[:, 2]
    side = lambda p, q: (q[:, 0] - p[:, 0]) * (z - p[:, 2]) - (q[:, 2] - p[:, 2]) * (x - p[:, 0])
    s1, s2, s3 = side(a, b), side(b, c), side(c, a)
    n = np.cross(b - a, c - a)
    ok = (((s1 >= 0) & (s2 >= 0) & (s3 >= 0)) | ((s1 <= 0) & (s2 <= 0) & (s3 <= 0))) & (np.abs(n[:, 1]) > 1e-9)
    y = a[:, 1] - (n[:, 0] * (x - a[:, 0]) + n[:, 2] * (z - a[:, 2])) / np.where(ok, n[:, 1], 1)
    return np.sort(y[ok])


def roof_above(T, eye, radius):
    """lowest surface above the eye on a disc of the given radius (centre, ring of 8, ring of 16)"""
    best = None
    for r, k in ((0, 1), (radius / 2, 8), (radius, 16)):
        for i in range(k):
            x, z = eye[0] + r * np.cos(2 * np.pi * i / k), eye[2] + r * np.sin(2 * np.pi * i / k)
            y = vertical_hits(T, x, z); y = y[y > eye[1] - 0.02]
            if len(y) and (best is None or y[0] < best): best = float(y[0])
    return best


def measure(d, A, st):
    """stock camera, driver head, wheel hub, roof and windscreen of one body style, all in CRP coordinates"""
    var = st['var']; on = lambda a: var.get(base_var(d, a)[0], 0) == base_var(d, a)[1]
    P = np.concatenate([v for a in A if on(a) for v in [lod_vertices(d, a, 5)] if v is not None])
    H = (max(P[:, 1].max(), 0) - min(P[:, 1].min(), 0)) / 2
    x, y, z = st['key']; cam = np.array([-x, y + H, -z])
    heads = []
    for b in BODIES:
        for a in A:
            if a['name'] != 'DriverBody%d' % b: continue
            top = None
            for pr in prims(d, a):  # the head is the body's highest primitive part
                if pr['lvl'] >> 12 != 1 or not pr['tris']: continue
                V = np.array([c[0] for t in pr['tris'] for c in t])
                if top is None or V[:, 1].max() > top[:, 1].max(): top = V
            if top is not None: heads.append((top.min(0) + top.max(0)) / 2)
    steer = [a for a in A if on(a) and a['name'].startswith('Steer') and not a['name'].startswith('SteerLogo') and transform(d, a, 1) is not None]
    cabin = np.concatenate([triangles(d, a) for a in A if on(a) and not a['name'].startswith(NOT_CABIN)])
    glass = [triangles(d, a).reshape(-1, 3) for a in A if on(a) and a['name'].startswith('InteriorGlass')]
    glass = np.concatenate(glass) if glass else np.zeros((0, 3))
    glass = glass[np.abs(glass[:, 0] - cam[0]) < 0.2]
    return dict(H=H, cam=cam, head=np.mean(heads, 0) if heads else None, hub=transform(d, steer[0], 1)[3, :3] if steer else None,
                cabin=cabin, screen=float(glass[:, 1].max()) if len(glass) else None)


def eye_point(m, k_up, k_back, open_margin):
    cam = m['cam']; eye = cam.copy(); notes = []
    if m['head'] is not None: eye[1] = m['head'][1] + k_up
    else: notes.append('no driver model: height kept')
    if m['hub'] is not None: eye[2] = m['hub'][2] + k_back
    else: notes.append('no wheel hub: fore/aft kept')
    over = roof_above(m['cabin'], eye, 0)
    m['open'] = over is None or over - eye[1] > OPEN_RAY
    if m['open'] and m['screen'] is not None and open_margin is not None and m['screen'] - eye[1] < OPEN_LOW:
        eye[1] = max(eye[1], m['screen'] + open_margin); notes.append('open: over the screen')
    roof = None if m['open'] else roof_above(m['cabin'], eye, ROOF_DISC)
    if roof is not None and roof - eye[1] < ROOF_MIN: eye[1] = roof - ROOF_MIN; notes.append('roof limit')
    m['roof'] = roof; m['eye'] = eye; m['notes'] = notes
    return float(eye[1] - cam[1]), float(cam[2] - eye[2])  # up, forward (CRP z points backward)


def build(cm):
    cars = {}
    for fn in sorted(glob.glob(os.path.join(cm, '*.crp'))):
        car = os.path.basename(fn)[:-4]
        if car.startswith(('eas', 'eden', 'postship')): continue  # traffic cars and the transporter: never driven
        d = unrefpack(open(fn, 'rb').read()); A = articles(d)
        cars[car] = [dict(st, **measure(d, A, st)) for st in styles(cm, car)]
    ref = cars[CALIB_REF[0]][CALIB_REF[1]]
    k_up, k_back = ref['cam'][1] - ref['head'][1], ref['cam'][2] - ref['hub'][2]
    c550 = cars[CALIB_550[0]][CALIB_550[1]]
    eye_point(c550, k_up, k_back, None)  # body rule only, then the margin that gives the user's height
    open_margin = c550['cam'][1] + CALIB_550[2] - c550['screen']
    rows = []
    for car, sts in cars.items():
        for m in sts:
            body = eye_point(dict(m), k_up, k_back, None)
            up, fwd = eye_point(m, k_up, k_back, open_margin)
            rows.append(dict(m, car=car, up=up, fwd=fwd, body_up=body[0], body_fwd=body[1]))
    return rows, dict(k_up=k_up, k_back=k_back, open_margin=open_margin)


def groups(rows):
    out = {}
    for r in rows:
        x, y, z = r['key']; out.setdefault((round(abs(x), 4), round(y, 4), round(z, 4)), []).append(r)
    table = []
    for key, rs in sorted(out.items(), key=lambda kv: (kv[1][0]['car'], kv[1][0]['style'])):
        use = rs
        if max(r['up'] for r in rs) - min(r['up'] for r in rs) > GROUP_TOL or max(r['fwd'] for r in rs) - min(r['fwd'] for r in rs) > GROUP_TOL:
            civil = [r for r in rs if not r['car'].startswith('cop')]
            use = civil or rs
        spread = max(max(r['up'] for r in use) - min(r['up'] for r in use), max(r['fwd'] for r in use) - min(r['fwd'] for r in use))
        t = dict(key=key, up=float(np.mean([r['up'] for r in use])), fwd=float(np.mean([r['fwd'] for r in use])), rows=rs, used=use, spread=spread, limited=False)
        # The entry moves every style that shares the offset: each keeps ROOF_MIN under its own roof.
        for r in use:
            eye = r['cam'] + np.array([0, t['up'], -t['fwd']])
            roof = None if r['open'] else roof_above(r['cabin'], eye, ROOF_DISC)
            if roof is not None and roof - eye[1] < ROOF_MIN: t['up'] -= ROOF_MIN - (roof - eye[1]); t['limited'] = True
        for r in rs:
            r['final'] = r['cam'] + np.array([0, t['up'], -t['fwd']])
            r['clear'] = None if r['open'] else roof_above(r['cabin'], r['final'], ROOF_DISC)
            r['stock_clear'] = None if r['open'] else roof_above(r['cabin'], r['cam'], ROOF_DISC)
        table.append(t)
    return table


def label(rs):
    by = {}
    for r in rs: by.setdefault(r['car'], []).append(r['name'] if r['name'] != '-' else 's%d' % r['style'])
    return '; '.join('%s %s' % (c, '/'.join(n)) for c, n in by.items())


def named_entries(rows, cm):
    """one eye point per car of the game's car list (tools/car_list.py), from its own body style's rule row"""
    import car_list
    by = {(r['car'], r['style']): r for r in rows}
    out, seen = [], set()
    for c in car_list.cars(sim_dir=os.path.join(os.path.dirname(cm.rstrip('\\/')), 'Simulation', 'CarData')):
        r = by.get((c['model'], c['style']))
        if r is None: continue
        sig = (c['name'], round(r['H'], 3), round(r['eye'][1], 4), round(r['eye'][2], 4))
        if sig in seen: continue  # the F cars are their factory car
        seen.add(sig)
        out.append(dict(name=c['name'], model=c['model'], style=c['style'], style_name=r['name'], H=r['H'], eye=r['eye'], up=r['up'], fwd=r['fwd']))
    return out


def header(table, k, named=()):
    lines = ['// Generated by tools/eye_points_table.py from GameData\\CarModel\\*.crp + *.tpg, do not edit.',
             '// VR eye point per cockpit: correction (up, forward metres, the [VR] Seat... units) to the game\'s cockpit camera',
             '// offset (0x5CF620, car frame x right y up z forward), keyed by that offset (|x|, y, z; x is negated in mirror mode).',
             '// Rule: eye at the 356_1\'s place in the driver model\'s head (height %+.3f m from the mean head centre) and %.3f m' % (k['k_up'], k['k_back']),
             '// behind the wheel hub; open cockpits whose screen top is under %.2f m above that eye get the eye %.3f m over the screen' % (OPEN_LOW, k['open_margin']),
             '// (550 seat); at least %.2f m below the inner roof.' % ROOF_MIN,
             '#pragma once', '', '#include <cmath>', '#include <cstring>', '', 'namespace eye_points', '{',
             '    struct Entry { float x, y, z, up, forward; };',
             '    inline constexpr Entry kEntries[] = {']
    for t in table:
        x, y, z = t['used'][0]['key']  # the tpg's own digits
        lines.append('        {%.6ff, %.6ff, %.6ff, %+.3ff, %+.3ff}, // %s' % (abs(x), y, z, t['up'], t['fwd'], label(t['used'])))
    lines += ['    };',
              '    // By the car\'s name (car+0x760, the .sim name; tools/car_list.py): each car and body style its own eye point, from its own',
              '    // rule row, as the eye in CRP (y up from the ground, z backward). The camera is at CRP (-x, y + H, -z) of the base offset',
              '    // with the game\'s own half height H of the car (car+0x3AC), so up = eyeY - (y + H), forward = -z - eyeZ. Cop cars share',
              '    // their civilian car\'s name: the entry whose half height (this table\'s estimate) is nearest the game\'s wins.',
              '    struct Named { const char * name; float halfHeight, eyeY, eyeZ; };',
              '    inline constexpr Named kNamed[] = {']
    for n in named:
        lines.append('        {"%s", %.3ff, %.4ff, %.4ff}, // %s style %d (%s): up %+.3f fwd %+.3f with this H' % (n['name'], n['H'], n['eye'][1], n['eye'][2], n['model'], n['style'], n['style_name'], n['up'], n['fwd']))
    lines += ['    };',
              '    // Named entry for the car\'s name and the game\'s half height of the car (car+0x3AC), or nullptr.',
              '    inline const Named * FindNamed( const char * name, float halfHeight )',
              '    {',
              '        const Named * best = nullptr;',
              '        for (const auto & e : kNamed)',
              '            if (std::strcmp( name, e.name ) == 0 && (!best || std::fabs( halfHeight - e.halfHeight ) < std::fabs( halfHeight - best->halfHeight ))) best = &e;',
              '        return best;',
              '    }',
              '    // Seat correction (up, forward) of a named entry for the game\'s base offset and half height.',
              '    inline void NamedSeat( const Named & e, const float offset[3], float halfHeight, float & up, float & forward )',
              '    {',
              '        up = e.eyeY - (offset[1] + halfHeight); forward = -offset[2] - e.eyeZ;',
              '    }',
              '    // Table entry for the game\'s base cockpit offset, or nullptr.',
              '    inline const Entry * Find( const float offset[3] )',
              '    {',
              '        const auto same = []( float a, float b ) { return a - b < 5e-4f && b - a < 5e-4f; };',
              '        for (const auto & e : kEntries)',
              '            if (same( offset[0] < 0 ? -offset[0] : offset[0], e.x ) && same( offset[1], e.y ) && same( offset[2], e.z )) return &e;',
              '        return nullptr;',
              '    }', '}', '']
    return '\n'.join(lines)


def clearance(c):
    return 'open' if c is False else '-' if c is None else '%.3f' % c


def report(rows, table, k):
    print('constants: K_UP %+.4f (eye vs mean head centre), K_BACK %.4f (eye behind hub), OPEN_MARGIN %.4f (eye over screen top)' % (k['k_up'], k['k_back'], k['open_margin']))
    print('CRP coordinates (y up from the ground, z backward); up/fwd = rule for this style, table = entry applied at runtime;')
    print('roof = clearance eye to inner roof within %.2f m (stock -> table eye)\n' % ROOF_DISC)
    print('%-14s %-3s %-16s %5s %6s %6s %6s %6s | %6s %6s | %6s %6s | %6s %6s | %-13s %s' % (
        'car', 'st', 'style', 'H', 'cam y', 'cam z', 'head y', 'hub z', 'up', 'fwd', 'bodyUp', 'bodyFw', 'tabUp', 'tabFw', 'roof', 'notes'))
    entry = {id(r): t for t in table for r in t['rows']}
    for r in rows:
        t = entry[id(r)]
        roof = 'open' if r['open'] else '%s -> %s' % (clearance(r['stock_clear'] - r['cam'][1] if r['stock_clear'] else None), clearance(r['clear'] - r['final'][1] if r['clear'] else None))
        print('%-14s %-3d %-16s %5.3f %6.3f %6.3f %6s %6s | %+6.3f %+6.3f | %+6.3f %+6.3f | %+6.3f %+6.3f | %-13s %s' % (
            r['car'], r['style'], r['name'][:16], r['H'], r['cam'][1], r['cam'][2], '%.3f' % r['head'][1] if r['head'] is not None else '-',
            '%.3f' % r['hub'][2] if r['hub'] is not None else '-', r['up'], r['fwd'], r['body_up'], r['body_fwd'], t['up'], t['fwd'], roof,
            ', '.join(r['notes'] + (['entry of %s' % label(t['used'])] if r not in t['used'] else []))))
    print('\ntable (runtime key = base offset |x|, y, z):')
    for t in table:
        print('  (%.4f, %.4f, %.4f) up %+.3f fwd %+.3f  %s%s%s%s' % (*t['key'], t['up'], t['fwd'], label(t['used']),
              ('   [also: %s]' % label([r for r in t['rows'] if r not in t['used']])) if len(t['used']) < len(t['rows']) else '',
              '   spread %.3f' % t['spread'] if t['spread'] > 0.002 else '', '   roof limited' if t['limited'] else ''))


def calibration(rows, table):
    out = []
    for car, style, up, fwd in ((CALIB_REF[0], CALIB_REF[1], 0.0, 0.0), CALIB_550):
        r = next(r for r in rows if r['car'] == car and r['style'] == style)
        t = next(t for t in table if r in t['rows'])
        out.append((car, up, fwd, t['up'], t['fwd'], r['body_up'], r['body_fwd']))
    return out


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    cm = args[0] if args else CAR_MODEL
    rows, k = build(cm); table = groups(rows)
    if '--report' in sys.argv: report(rows, table, k)
    for car, up, fwd, got_up, got_fwd, b_up, b_fwd in calibration(rows, table):
        print('calibration %-6s wanted up %+.3f fwd %+.3f, table %+.3f %+.3f (residual %+.3f %+.3f); body rule alone %+.3f %+.3f' % (
            car, up, fwd, got_up, got_fwd, got_up - up, got_fwd - fwd, b_up, b_fwd))
    named = named_entries(rows, cm)
    text = header(table, k, named)
    if len(args) > 1: open(args[1], 'w', newline='\n').write(text); print('wrote', args[1], len(table), 'offset entries,', len(named), 'named')
    elif '--report' not in sys.argv: print(text)


if __name__ == '__main__':
    main()
