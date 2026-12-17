"""Where the car's mirror shows nothing: mirror_gaps.py RUN_FOLDER [--sheet OUT.png] [--side]

Reads a run's eye snapshots (VRLogs/run_*/preview_owner_*/mirror_0_<eye>_<w>x<h>.rgba; race_test.py --snap-dense) and looks
for glass no scenery was drawn on: corners in exactly the one colour the glass is cleared to (the real sky is drawn over
it; --colour r,g,b where the guess is wrong). --side: the door mirrors (mirror_1, mirror_2) as well.
"""
import argparse
from pathlib import Path

import numpy as np


def empty(a, colour):
    """The part of the glass that kept the colour it was cleared to."""
    return float((a == colour).all(2).mean())


def cleared(pictures):
    """The colour the glasses are cleared to (the sky's, one for a race): the one exact colour that fills corners most often."""
    from collections import Counter
    n = Counter()
    for a in pictures:
        for c in {tuple(int(v) for v in a[y, x]) for y in (0, -1) for x in (0, -1)}:
            part = empty(a, c)
            if part > .002:
                n[c] += part
    return n


def read(run, side=False):
    for d in sorted(Path(run).glob('preview_owner_*'), key=lambda p: int(p.name.split('_')[2])):
        for f in sorted(f for m in ('0', '1', '2')[:3 if side else 1] for f in d.glob(f'mirror_{m}_*')):
            w, h = map(int, f.stem.rsplit('_', 1)[1].split('x'))
            yield d.name, f.name, np.fromfile(f, np.uint8).reshape(h, w, 4)[:, :, :3]


if __name__ == '__main__':
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('run'), ap.add_argument('--sheet'), ap.add_argument('--colour'), ap.add_argument('--side', action='store_true')
    a = ap.parse_args()
    raw = list(read(a.run, a.side))
    colours = cleared([p for _, _, p in raw])
    c = tuple(int(v) for v in a.colour.split(',')) if a.colour else colours.most_common(1)[0][0] if colours else (-1, -1, -1)
    all_ = [(d, f, p, empty(p, c)) for d, f, p in raw]
    for m, name in (('0', 'car'), ('1', 'left'), ('2', 'right')):
        x = [v[3] for v in all_ if v[1].startswith(f'mirror_{m}_')]
        if x:
            print(f'{name}: pictures {len(x)}, with a gap {sum(v > .002 for v in x)}, largest {100 * max(x):.1f} % of the glass; colour {c}')
    if a.sheet and all_:
        from PIL import Image
        w, h = max(x[2].shape[1] for x in all_), max(x[2].shape[0] for x in all_)
        o = Image.new('RGB', (4 * (w + 6), (len(all_) + 3) // 4 * (h + 6)), (0, 160, 0))
        for k, x in enumerate(all_):
            o.paste(Image.fromarray(x[2]), (k % 4 * (w + 6), k // 4 * (h + 6)))
        o.resize((o.width * 3 // 4, o.height * 3 // 4)).save(a.sheet)
