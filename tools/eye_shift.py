"""How far a patch sits apart in the two eyes of a snapshot (race_test.py --snaps writes snap_NN.png: left eye, 8 px
gap, right eye). Far things share one shift (the eyes' own offset); the nearer a thing, the larger its shift.

  eye_shift.py snap_07.png sun,335,185,60,55 dial,340,330,170,70 ...     name,x,y,width,height in the LEFT eye

Prints left x minus right x of the best match (sum of absolute differences) for each patch.
"""
import sys
from PIL import Image


def main():
    im = Image.open(sys.argv[1]).convert('L')
    w = (im.width - 8) // 2
    left, right = im.crop((0, 0, w, im.height)).load(), im.crop((w + 8, 0, 2 * w + 8, im.height)).load()

    def sad(x0, y0, pw, ph, dx):
        total = 0
        for y in range(y0, y0 + ph, 2):
            for x in range(x0, x0 + pw, 2):
                if not 0 <= x - dx < w:
                    return float('inf')
                total += abs(left[x, y] - right[x - dx, y])
        return total

    for spec in sys.argv[2:]:
        name, x0, y0, pw, ph = spec.split(',')
        x0, y0, pw, ph = int(x0), int(y0), int(pw), int(ph)
        best = min(range(-40, 200), key=lambda d: sad(x0, y0, pw, ph, d))
        print(f'{name:12} ({x0},{y0},{pw},{ph})  left x - right x = {best} px')


if __name__ == '__main__':
    main()
