"""Where the game took more than one step for one picture (it catches up when it thinks it is late): tools/double_steps.py <fight.tsv> ...

Told from the fighters' motion frames, which move on by the motion's own rate at each step: a jump of twice that rate between two pictures, for every fighter whose motion goes on.
It finds about nine in ten single ones (89 to 92 of 100, tried on three kept fights), as a motion that changes its own speed just then hides one; and none at all in a game that takes two steps for every picture all along.
Exit code: 0 none in any file; 1 at least one, or a file with fewer than three steps, which shows nothing; 2 no file named."""
import sys


def frames(path: str) -> list[tuple[int, list[tuple[str, float]]]]:
    out = []
    with open(path) as f:
        for line in f:
            c = line.rstrip('\n').split('\t')
            if len(c) >= 5 and line.endswith('\n') and int(c[0]) >= 0:
                out.append((int(c[0]), [(w[w.index('does') + 1], float(w[-1])) for w in (x.split() for x in c[3:])]))
    return out


def doubles(path: str) -> list[int]:
    rows, out = frames(path), []
    for (_, a), (_, b), (s, c) in zip(rows, rows[1:], rows[2:]):
        ups = [(b[i][1] - a[i][1], c[i][1] - b[i][1]) for i in range(min(len(a), len(b), len(c))) if a[i][0] == b[i][0] == c[i][0]]
        ups = [(p, q) for p, q in ups if p > 0 and q > 0]
        if ups and all(abs(q - 2 * p) < 0.01 for p, q in ups):
            out.append(s)
    return out


if __name__ == '__main__':
    if len(sys.argv) < 2:
        print('usage: tools/double_steps.py <fight.tsv> ...')
        sys.exit(2)
    bad = 0
    for p in sys.argv[1:]:
        d, n = doubles(p), len(frames(p))
        print(f'{p}: {len(d)} double steps in {n}: {d[:20]}' + ('' if n > 2 else ' NOTHING TO JUDGE'))
        bad |= bool(d) or n < 3
    sys.exit(bad)
