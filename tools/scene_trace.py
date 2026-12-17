"""Read the scenery trace of a race_test run: what the game decided about every piece of scenery in a snapshot's frame.

  scene_trace.py RUN_FOLDER            one line per snapshot (the main view)
  scene_trace.py RUN_FOLDER --snap N   that snapshot in detail

The trace (occlusion_trace.csv in the run folder) is written by the observer at every test snapshot when the run has
--ini preview:Test:OcclusionTrace=1 (race_test.py --snap-every / --snap-dense / --pause-at take the snapshots):
  P  a view's gather (0x47F890): camera, view distance, rotation       W  the track's occlusion walls as that view uses them
  O  an object the gather asked about: sphere, flags, hidden by a wall  L  a bundle drawn: squared distance, the detail
  Q  a part handed to one of the view's four queues                        record the game would take and the one taken
The game's rules, as read from nfs5.exe: an object is dropped when the line from the camera to its centre crosses a
wall in the top view; an ordinary object is drawn while its edge (centre distance - radius) is within the view
distance; objects flagged 0x400000 while their centre is within 600 m and 0x20 within 700 m, whatever the view distance.
"""
import collections, json, math, struct, sys
from pathlib import Path


def crude(v):
    """The game's quick square root (float bits >> 1, + 0x1fc00000)."""
    b = struct.unpack('<i', struct.pack('<f', v))[0]
    return struct.unpack('<f', struct.pack('<i', (b >> 1) + 0x1fc00000))[0]


def load(path):
    """{snapshot: [views]}, a view = {'cam', 'dist', 'rule', 'walls', 'objects', 'bundles', 'parts'} in file order."""
    snaps = collections.OrderedDict()
    view = None
    for line in open(path, encoding='latin1'):
        f = line.rstrip('\n').split(',')
        try:
            if f[0] == 'P':
                view = {'flip': int(f[3]), 'cam': tuple(float(v) for v in f[6:9]), 'dist': float(f[9]), 'rule': int(f[11]),
                        'rot': tuple(float(v) for v in f[12:21]), 'walls': [], 'objects': [], 'bundles': [], 'parts': []}
                snaps.setdefault(int(f[1]), []).append(view)
            elif view is None:
                continue
            elif f[0] == 'W':
                view['walls'].append({'kind': int(f[4]), 'unused': int(f[5]), 'x': float(f[6]), 'z': float(f[7]), 'dx': float(f[8]), 'dz': float(f[9])})
            elif f[0] == 'O':
                o = {'set': f[3], 'index': int(f[4]), 'flags': int(f[5], 16), 'c': (float(f[6]), float(f[7]), float(f[8])), 'r': float(f[9]),
                     'hidden': int(f[10]), 'dropped': int(f[11]), 'wall': int(f[12])}
                d2 = sum((a - b) ** 2 for a, b in zip(o['c'], view['cam']))
                o['centre'], o['edge'] = math.sqrt(d2), max(crude(d2) - o['r'], 0.0)
                o['ordinary'] = o['edge'] < view['dist']                         # what the ordinary rule says
                o['limit'] = 600 if o['flags'] & 0x400000 else 700 if o['flags'] & 0x20 else 0
                o['within'] = o['centre'] < o['limit'] if o['limit'] else o['ordinary']   # what the game's rule says
                view['objects'].append(o)
            elif f[0] == 'L':
                view['bundles'].append({'animated': int(f[2]), 'bundle': f[3], 'distance': math.sqrt(float(f[4])), 'game': int(f[10]), 'now': int(f[11]),
                                        'switch': tuple(int(v) for v in f[12:])})
            elif f[0] == 'Q':
                view['parts'].append({'queue': int(f[2]), 'bundle': f[3], 'part': f[4], 'flags': f[5], 'at': (float(f[7]), float(f[8]), float(f[9]))})
        except (ValueError, IndexError):
            continue   # a line cut off when the run ended
    return snaps


def main():
    run = Path(sys.argv[1])
    snaps = load(run / 'occlusion_trace.csv' if run.is_dir() else run)
    log = []
    if run.is_dir() and (run / 'result.json').exists():
        log = json.loads((run / 'result.json').read_text(encoding='utf-8')).get('snap_log', [])
    detail = int(sys.argv[sys.argv.index('--snap') + 1]) if '--snap' in sys.argv else None
    for n, views in snaps.items():
        v = views[0]   # the frame's first gather is the main view; mirrors and reflection sides follow
        ob = v['objects']
        walls = [o for o in ob if o['hidden']]
        late = [o for o in ob if o['limit'] == 600 and not o['hidden'] and not o['within'] and o['ordinary']]
        none = sum(1 for b in v['bundles'] if b['now'] < 0)
        other = sum(1 for b in v['bundles'] if b['now'] != b['game'])
        when = f" race {log[n - 1][5]:.1f} s" if n - 1 < len(log) and len(log[n - 1]) > 5 and isinstance(log[n - 1][5], (int, float)) else ''
        if detail is None or detail == n:
            print(f"snapshot {n}{when}: camera ({v['cam'][0]:.0f}, {v['cam'][1]:.0f}, {v['cam'][2]:.0f}), view distance {v['dist']:.0f} m, walls used "
                  f"{sum(1 for w in v['walls'] if not w['unused'])} of {len(v['walls'])}; objects {len(ob)}: hidden by walls {len(walls)} "
                  f"({sum(1 for o in walls if o['within'])} of them inside their distance), 600 m objects left out though the ordinary rule draws them {len(late)}; "
                  f"bundles {len(v['bundles'])}: no record {none}, another record than the game alone {other}; parts queued {len(v['parts'])}")
        if detail == n:
            for o in late:
                print(f"   600 m object {o['set']} {o['index']}: centre {o['centre']:.0f} m, radius {o['r']:.0f}, edge {o['edge']:.0f} m at ({o['c'][0]:.0f}, {o['c'][1]:.0f}, {o['c'][2]:.0f})")
            for o in sorted((o for o in walls if o['within']), key=lambda o: o['edge'])[:20]:
                print(f"   behind wall {o['wall']}: {o['set']} {o['index']} flags {o['flags']:08x} centre {o['centre']:.0f} m, radius {o['r']:.0f}, top {o['c'][1] + o['r'] - v['cam'][1]:+.0f} m against the camera")
            for b in v['bundles']:
                if b['now'] != b['game']:
                    print(f"   bundle {b['bundle']}: {b['distance']:.0f} m, switch distances {b['switch']}, record {b['now']} (the game alone: {b['game']})")


if __name__ == '__main__':
    main()
