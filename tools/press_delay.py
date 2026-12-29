"""tools/press_delay.py <run> [<run> ...]: from a press of the button to the screen. A run holds <run>/taps.tsv (the moment of each jump press), <run>/fight.tsv (the step in which the fighter first does
something else) and <run>-presents.tsv (when that step's pictures reached the screen). Prints the delay to the first picture that shows the press; with two runs, the second must not be longer, nor answer fewer
presses than the first (two may be chance). Exit code: 0 so it is; 1 not, or a run answered none; 2 no run named."""
import bisect
import sys
from pathlib import Path

RUNS = Path(__file__).resolve().parents[1] / 'build/runs'


def one(run: str) -> list[float]:
    taps = [float(x) for x in (RUNS / run / 'taps.tsv').read_text().split()]
    pics: dict[int, list[tuple[float, float]]] = {}
    for line in open(RUNS / f'{run}-presents.tsv'):
        p = line.split('\t')
        if len(p) == 9 and p[0] != 'ticket' and p[2] in '01' and float(p[6]) > 0:
            pics.setdefault(int(p[1]), []).append((float(p[3]), float(p[6])))
    steps = []
    for line in open(RUNS / run / 'fight.tsv'):
        p = line.rstrip('\n').split('\t')
        if len(p) > 3 and p[0].isdigit() and int(p[1]) in pics:
            steps.append((min(q for q, _ in pics[int(p[1])]), int(p[1]), p[3].split(' does ')[1].split()[0]))
    steps.sort()
    at = [s[0] for s in steps]
    first, last = [], []
    for t in taps:
        i = bisect.bisect_left(at, t)
        for j in range(max(i, 1), min(i + 12, len(steps))):
            if steps[j][2] != steps[j - 1][2]:
                shown = sorted(s for _, s in pics[steps[j][1]])
                first.append((shown[0] - t) * 1e3)
                last.append((shown[-1] - t) * 1e3)
                break
    first.sort()
    last.sort()
    n = len(first)
    if not n:
        print(f'{run}: 0 of {len(taps)} presses answered: FAIL')
        sys.exit(1)
    print(f'{run}: {n} of {len(taps)} presses answered; to the first picture that shows it: mean {sum(first) / n:.1f} ms, middle {first[n // 2]:.1f}, least {first[0]:.1f}, most {first[-1]:.1f};'
          f' to the step\'s own picture: mean {sum(last) / n:.1f}')
    return first


def main() -> None:
    if not sys.argv[1:]:
        print('usage: tools/press_delay.py <run> [<run> ...]')
        sys.exit(2)
    r = [one(x) for x in sys.argv[1:]]
    if len(r) == 2:
        a, b = (sum(x) / len(x) for x in r)
        se = (sum((x - a) ** 2 for x in r[0]) / len(r[0]) ** 2 + sum((x - b) ** 2 for x in r[1]) / len(r[1]) ** 2) ** 0.5
        lost = len(r[0]) - len(r[1])
        ok = b <= a + 2 * se and lost <= 2
        print(f'the second is {b - a:+.1f} ms (chance alone: about {se:.1f} ms)' + (f' and lost {lost} presses' if lost > 0 else '') + f': {"PASS" if ok else "FAIL"}')
        sys.exit(0 if ok else 1)


main()
