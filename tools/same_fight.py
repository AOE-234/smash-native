"""Whether two runs of the same presses played the same fight: tools/same_fight.py <fight.tsv> <fight.tsv> [steps]

Compares, at every step of the game from GO, each fighter's stocks, damage, exact place, state and motion (DM_FIGHT). With [steps] both runs must have played that far; without it they are compared as
far as both go. Exit code:
  0  the same fight
  1  they differ, at a step both have
  2  nothing can be said: a file is missing or broken, a run is shorter than asked for (it crashed, or never came to GO), a step is missing, or too little happened to compare (no damage, nobody moved)"""
import sys


def load(path: str) -> dict[int, list[str]]:
    out = {}
    with open(path) as f:
        for line in f:
            c = line.rstrip('\n').split('\t')
            if len(c) >= 5 and line.endswith('\n') and int(c[0]) >= 0:
                out[int(c[0])] = c[3:]
    return out


def number(fighter: str, word: str) -> float:
    w = fighter.split()
    return float(w[w.index(word) + 1])


def judge(paths: list[str], asked: int | None) -> int:
    a, b = (load(p) for p in paths)
    ends = max(a, default=-1), max(b, default=-1)
    last = min(ends) if asked is None else asked
    if min(ends) < max(last, 0):
        print(f'NOT JUDGED: the runs go to step {ends[0]} and {ends[1]}' + (f', and {asked} were asked for' if asked is not None else ''))
        return 2
    steps = range(last + 1)
    missing = [s for s in steps if s not in a or s not in b]
    differ = [s for s in steps if s in a and s in b and a[s] != b[s]]
    seen = [a[s] for s in steps if s in a]
    damage = max((number(f, 'damage') for r in seen for f in r), default=0)
    lost = max((number(x, 'stock') - number(y, 'stock') for r in seen for x, y in zip(seen[0], r, strict=False)), default=0)
    places = len({f.split(' at ')[1].split(' does')[0] for r in seen for f in r})
    print(f'{last + 1} steps compared ({last / 60:.0f} s from GO): {len(differ)} differ, {len(missing)} missing; in them {places} different places, up to {damage:.1f} % damage, {lost:.0f} stocks lost')
    if differ:
        s = differ[0]
        print(f'first difference at step {s}:')
        for x, y in zip(a[s], b[s], strict=False):
            if x != y:
                print('  ', x, '\n  ', y)
    if missing or damage < 1 or places < last / 4:
        print('NOT JUDGED: ' + (f'steps are missing, the first is {missing[0]}' if missing else 'too little happened in this fight'))
        return 2
    return 1 if differ else 0


def main() -> int:
    if len(sys.argv) not in (3, 4):
        print(__doc__)
        return 2
    try:
        return judge(sys.argv[1:3], int(sys.argv[3]) if len(sys.argv) > 3 else None)
    except (OSError, ValueError, IndexError) as e:   # Python's own way out is 1, which here means "they differ"
        print(f'NOT JUDGED: {type(e).__name__}: {e}')
        return 2


if __name__ == '__main__':
    sys.exit(main())
