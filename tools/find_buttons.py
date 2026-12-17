"""Locate NFS5's red menu buttons in a screenshot and print their centres, top to bottom.

Usage: find_buttons.py <screenshot.png> [index] [expected count]
With index, prints only that button's "x y" (0-based, top to bottom); exit 1 if absent
or if the number of buttons found differs from the expected count.
The pause/exit/confirm dialogs draw their choices as saturated red bars of similar width;
positions vary between runs (HUD scaling), so menus are clicked by order, not coordinates.
"""
import sys
import numpy as np
from PIL import Image


def buttons(path):
    a = np.asarray(Image.open(path).convert('RGB')).astype(int)
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    red = (r > 110) & (g < 90) & (b < 90) & (r > 1.8 * g + 20) & (r > 1.8 * b + 20)
    h, w = red.shape
    # Whole width: in-race dialogs may be centred or anchored bottom-right (layout varies).
    left = 0
    band = red
    rows = band.sum(axis=1) > w * .04
    found, y = [], 0
    while y < h:
        if not rows[y]:
            y += 1
            continue
        top = y
        while y < h and rows[y]:
            y += 1
        if y - top < 3:
            continue
        cols = np.where(band[top:y].sum(axis=0) > (y - top) // 2)[0]
        if len(cols) == 0:
            continue
        x = left + (cols[0] + cols[-1]) // 2
        found.append((x, (top + y) // 2, cols[-1] - cols[0]))
    return found


def main():
    found = buttons(sys.argv[1])
    if len(sys.argv) > 2:
        i = int(sys.argv[2])
        if i >= len(found) or (len(sys.argv) > 3 and len(found) != int(sys.argv[3])):
            sys.exit(1)
        print(found[i][0], found[i][1])
    else:
        for x, y, width in found:
            print(x, y, width)


if __name__ == '__main__':
    main()
