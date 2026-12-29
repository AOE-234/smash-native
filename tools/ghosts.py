"""Pieces drawn where they never were: tools/ghosts.py <folder> <name> [most] -> exit 1 when an in-between picture has any, or too few could be judged

Consecutive pictures <name>-001.png ... are in turn in-between and true ones (the run's log says which, and of which frame of the game). A picture halfway between its neighbours holds nothing new: every pixel's colour is found close by (within 12 of 1920 pixels) in the
picture before or the one after. A pixel that is not, in either, is stray. True pictures have some of those too (they are not between anything), so the measure is a picture's largest stray patch.

Only a picture whose neighbours are the ones that were drawn right before and after it can be judged: while a picture is being saved, repeats of it or later ones can take the next numbers. Fewer than half of
the in-between ones there can be is no answer, and a failure; so is a run in which nothing moves. A patch that stays in one place for three pictures or more is not found."""
import re
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image
from scipy import ndimage

REACH, TOL = 12, 28


def small(f: Path) -> np.ndarray:
    im = Image.open(f).convert('RGB')
    return np.asarray(im.resize((960, 540), Image.Resampling.BOX), dtype=np.int16)


def is_twin(a: np.ndarray, b: np.ndarray) -> bool:
    return bool((np.abs(a - b).max(axis=2) > 2).mean() < 1e-5)


def stray(triple: tuple[np.ndarray, np.ndarray, np.ndarray]) -> tuple[int, int, int, int]:
    before, now, after = triple
    n = REACH + 1
    miss = np.zeros((2, *now.shape[:2]), bool)
    for i, o in enumerate((before, after)):
        ok = np.ones(now.shape[:2], bool)
        for c in range(3):
            ok &= (now[..., c] >= ndimage.minimum_filter(o[..., c], n) - TOL) & (now[..., c] <= ndimage.maximum_filter(o[..., c], n) + TOL)
        miss[i] = ~ok
    bad = ndimage.binary_opening(miss.all(0), np.ones((2, 2)))
    lab, k = ndimage.label(bad)
    if not k:
        return 0, 0, 0, 0
    sizes = ndimage.sum_labels(bad, lab, range(1, k + 1))
    y, x = ndimage.center_of_mass(bad, lab, int(np.argmax(sizes)) + 1)
    return int(sizes.max()), int(bad.sum()), int(x * 2), int(y * 2)


def main() -> int:
    d, name = Path(sys.argv[1]), sys.argv[2]
    most = int(sys.argv[3]) if len(sys.argv) > 3 else 40
    files = sorted(d.glob(f'{name}-*.png'))
    saved = len(files)
    log = (d.parent / 'host.log').read_text(errors='replace')
    kind, place = {}, {}
    for k, p, frame in re.findall(r'picture (in-between|true): (.+?\.png) of game frame (\d+)', log):
        kind[Path(p).stem], place[Path(p).stem] = k, 2 * int(frame) + (k == 'true')   # the halfway picture of a frame, then the true one
    # a picture saved twice (macOS showed it twice while pictures were being saved) would be compared with itself. It is known by its number in the log, not by its look: a still screen looks alike too
    files = [f for i, f in enumerate(files) if i == 0 or place.get(f.stem) is None or place.get(f.stem) != place.get(files[i - 1].stem)]
    with ThreadPoolExecutor(8) as ex:
        imgs = list(ex.map(small, files))   # decode and shrink each PNG once instead of 5x
        moved = not all(ex.map(is_twin, imgs, imgs[1:]))
        out = list(ex.map(stray, zip(imgs, imgs[1:], imgs[2:])))
    at = [place.get(f.stem, -9) for f in files]
    row = [at[i] >= 0 and at[i] - 1 == at[i - 1] and at[i] + 1 == at[i + 1] for i in range(1, len(at) - 1)]
    least = max(1, (saved - 2) // 4)
    bad = 0
    for k in ('in-between', 'true'):
        half = [(b, t, x, y, files[i + 1].stem) for i, (b, t, x, y) in enumerate(out) if row[i] and kind[files[i + 1].stem] == k]
        over = sum(b > most for b, *_ in half)
        print(f'{saved} saved, {len(files)} not repeated, {len(half)} {k} pictures judged: {over} with a stray patch over {most}; worst', [(n, b, f'at {x},{y}') for b, _, x, y, n in sorted(half, reverse=True)[:4]])
        if k == 'in-between':
            bad = over > 0 or len(half) < least
            if len(half) < least:
                print(f'too few to say anything: at least {least} in-between pictures have to stand between their own neighbours')
    if not moved:
        print('nothing moves in these pictures: they say nothing')
        bad = True
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
