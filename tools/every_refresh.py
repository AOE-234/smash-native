"""Did every refresh of the screen show a new picture?

tools/every_refresh.py <run> [fight | <from s> <to s>] [hz]

Reads what a run in build/runs wrote: <run>-presents.tsv (DM_PRESENT_LOG: each picture and the moment macOS says it reached the screen), <run>-pictures.tsv (DM_PICTURE_LOG, if it is there: 64 x 36
points of each picture) and <run>/fight.tsv (DM_FIGHT: "fight" means from GO to the end of the match). Seconds count from the first picture.

A refresh without a new picture is a miss. With the picture log each miss is called visible, or still when the pictures on both sides of it are the same (a black or motionless screen: nothing to see).
In a fight the log also shows whether neighbouring pictures really differ. The refreshes between either edge of the window and the pictures nearest to it count as well, so a game that stands still
up to the end does not pass. PASS (exit code 0): no visible miss, no picture thrown away in a moving scene and, in a fight, no picture shown twice (which only the
picture log can show: without it a fight does not pass). FAIL: 1. Nothing to judge (no recording, no fight, no picture in the window): 2."""
import sys
from itertools import pairwise
from pathlib import Path
from typing import NoReturn

RUNS = Path(__file__).resolve().parents[1] / 'build/runs'
Row = tuple[int, int, int, float, float, float, float, float, float]   # ticket, frame, half, queued, handed, target, shown, finished, due


def read(path: Path) -> list[Row]:
    out: list[Row] = []
    for line in path.open():
        p = line.rstrip('\n').split('\t')
        if len(p) == 9 and p[0] != 'ticket' and all(p):   # (the last line may be cut short)
            f = [float(x) for x in p[3:]]
            out.append((int(p[0]), int(p[1]), int(p[2]), f[0], f[1], f[2], f[3], f[4], f[5]))
    return sorted(out)


def pictures(path: Path) -> dict[int, bytes]:
    out: dict[int, bytes] = {}
    if path.exists():
        for line in path.open():
            p = line.rstrip('\n').split('\t')
            if len(p) == 3 and len(p[2]) == 64 * 36 * 2:
                out[int(p[0])] = bytes.fromhex(p[2])
    return out


def moved(a: bytes | None, b: bytes | None) -> int:
    """points that differ by more than a grain of film noise"""
    if a is None or b is None:
        return -1
    return 0 if a == b else sum(1 for x, y in zip(a, b) if abs(x - y) > 1)


def nothing(why: str) -> NoReturn:
    print(f'FAIL: {why}: nothing to judge')
    sys.exit(2)


def main() -> None:
    if len(sys.argv) < 2:
        nothing('no run was named')
    run, rest = sys.argv[1], sys.argv[2:]
    log, steps_log = RUNS / f'{run}-presents.tsv', RUNS / run / 'fight.tsv'
    if not log.is_file():
        nothing(f'there is no {log.name}')
    rows = [r for r in read(log) if r[2] < 2]   # 2 = the last picture shown again: nothing new
    if not rows:
        nothing(f'there is no picture in {log.name}')
    pics = pictures(RUNS / f'{run}-pictures.tsv')
    t0 = rows[0][6] if rows[0][6] > 0 else rows[0][3]
    fight = not rest or rest[0] == 'fight'
    unseen = 0
    if fight:
        if not steps_log.is_file():
            nothing(f'there is no {run}/{steps_log.name}')
        with steps_log.open() as f:
            steps = [int(p[1]) for p in (line.split('\t') for line in f) if len(p) > 2 and p[0].isdigit()]
        those = [r for r in rows if steps and steps[0] <= r[1] <= steps[-1]]
        if not any(r[6] > 0 for r in those):
            nothing('there was no fight in this run')
        t = [(r[6] if r[6] > 0 else r[4]) - t0 for r in those]   # a picture that never reached the screen still says that the fight was on
        lo, hi = min(t), max(t)
        unseen = steps[-1] - max(r[1] for r in those)   # steps the game went on for without a picture; the log is written in lots of 64 pictures, so a few are always open when a run is ended
        print(f'the fight, from GO to the end of the match: {lo:.1f} to {hi:.1f} s, {len(steps)} steps of the game')
    else:
        lo, hi = float(rest[0]), float(rest[1])
    hz = float(rest[-1]) if len(rest) in (2, 3) and (fight or len(rest) == 3) and rest[-1] != 'fight' else 120.0
    tick = 1 / hz
    inside = [r for r in rows if lo <= (r[6] if r[6] > 0 else r[4]) - t0 <= hi]
    every = sorted((r for r in rows if r[6] > 0), key=lambda r: r[6])
    shown = [r for r in every if lo <= r[6] - t0 <= hi]
    if len(shown) < 2:
        nothing(f'{len(shown)} pictures reached the screen from {lo:.1f} to {hi:.1f} s ({len(inside)} were handed over)')
    span = shown[-1][6] - shown[0][6]
    dark = [r for r in inside if r[6] <= 0]   # handed over, and macOS never said that it was shown: it does not say so while the window is covered or the screen is locked
    lost = shown[-1][0] - shown[0][0] + 1 - len(shown)
    gaps: list[tuple[Row | None, Row | None, int]] = [(a, b, round((b[6] - a[6]) / tick) - 1) for a, b in pairwise(shown)]
    # The edges: what of the gap that lies across one is inside the window. No picture beyond it at all: the recording is shorter than the window, and all of the rest is missing
    first, last = every.index(shown[0]), len(every) - 1 - every[::-1].index(shown[-1])
    head, tail = round((shown[0][6] - t0 - lo) / tick), round((hi - shown[-1][6] + t0) / tick)
    was, then = every[first - 1] if first else None, every[last + 1] if last + 1 < len(every) else None
    if was:
        head = min(head, round((shown[0][6] - was[6]) / tick) - 1)
    if then:
        tail = min(tail, round((then[6] - shown[-1][6]) / tick) - 1)
    gaps = [(was, shown[0], head), *gaps, (shown[-1], then, tail)]
    refreshes = round(span / tick) + max(head, 0) + max(tail, 0)
    lat = sorted((r[6] - r[3]) * 1e3 for r in shown)
    print(f'{span:.1f} s, {refreshes} refreshes, {len(shown)} pictures shown = {len(shown) / span:.2f} a second ({sum(r[2] for r in shown)} in-between, {sum(1 - r[2] for r in shown)} true); {lost} thrown away')
    print(f'from the game handing a picture over to the screen: middle {lat[len(lat) // 2]:.1f} ms, 95% {lat[int(len(lat) * .95)]:.1f}, most {lat[-1]:.1f}')
    seen = still = 0
    lines = []
    for a, b, n in gaps:
        if n <= 0:
            continue
        m = moved(pics.get(a[0]), pics.get(b[0])) if a and b else -1
        if m == 0:
            still += n
        else:
            seen += n
        due = a[6] + tick if a else t0 + lo
        if not b:
            why = 'no picture after this one: the recording ends before the window does, or the game stood still'
        elif any((not a or a[0] < r[0]) and r[0] < b[0] and r[6] <= 0 for r in inside):
            why = 'macOS did not show one that was handed over in time'
        elif 0 < b[5] < due + tick / 2:
            why = 'macOS showed it later than asked' + (f', finished {(b[7] - b[8]) * 1e3:.1f} ms late' if b[7] > b[8] > 0 else '')
        else:
            why = f'the game was {max(0.0, (b[3] - due) * 1e3 + 3e3 * tick):.0f} ms late'
        at = b or a
        lines.append(f'  {(a[6] if a else due) - t0:7.2f} s, game frame {at[1] if at else 0:5d}: {n:2d} {"missed" if m else "missed, still picture"}{f" ({m} points of 2304 moved)" if m > 0 else ""}: {why}')
    print(f'refreshes without a new picture: {seen} where something moved, {still} on a still or black screen')
    print('\n'.join(lines[:60]))
    if len(dark) > 120:
        print(f'NOT MEASURED WHOLE: for {len(dark)} pictures macOS gave no time, the first {dark[0][4] - t0:.1f} s, the last {dark[-1][4] - t0:.1f} s in')
    if unseen > 60:
        print(f'THE PICTURES END BEFORE THE FIGHT: {unseen} steps of the game came after the last of them')
    twice = 0
    if pics:
        diffs = sorted(moved(pics.get(a[0]), pics.get(b[0])) for a, b in pairwise(shown))
        diffs = [d for d in diffs if d >= 0]
        twice = sum(1 for d in diffs if d == 0)
        if diffs:
            print(f'neighbouring pictures: {twice} of {len(diffs)} pairs are the same; points moved between neighbours: middle {diffs[len(diffs) // 2]}, 1% {diffs[len(diffs) // 100]}')
    if fight and not pics:
        print(f'NOT MEASURED WHOLE: without {run}-pictures.tsv nobody knows whether a picture was shown twice')
    ok = not seen and refreshes > 0 and unseen <= 60 and len(dark) <= 120 and (not fight or (pics and not lost and twice == 0))
    print('PASS' if ok else 'FAIL')
    sys.exit(0 if ok else 1)


main()
