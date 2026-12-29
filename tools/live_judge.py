"""What the recordings of a live run say (tools/live_check.sh): tools/live_judge.py <question> <files>

step <fight.tsv>                    the last whole step of the fight and player 1's place: "<step> <x>"; -1 0 when there is none
loud <sound file>                   the loudest sample of the last fifth of a second the game handed over (16 bit; 0 is silence)
pictures <presents.tsv> <times>     <times>: "<seconds>\t<what>" a line, each a moment the game was called back. Every one needs a new picture within 2 s and at least 50 in the second after it -> exit 1
played <sound file> <from> <seconds>  what was handed over after byte <from>: it has to fill 9 of 10 of those seconds, and 8 of 10 of them must not be silent -> exit 1
busy <log>                          how often the sound watcher (AudioDeviceChange) stands among the busiest threads in the last three counts -> exit 1 when it does, 2 when there are no counts"""

import re
import sys
from array import array
from pathlib import Path


def table(path: str) -> list[list[str]]:
    with Path(path).open(errors="replace") as h:
        return [line.rstrip("\n").split("\t") for line in h if line.strip()]


def shown(path: str) -> list[float]:
    """When each new picture reached the screen, in order. (One without a time of queueing is the last one shown again.)"""
    return sorted(float(r[6]) for r in table(path) if len(r) == 9 and all(r) and r[0] != "ticket" and float(r[3]) > 0 and float(r[6]) > 0)


def step(path: str) -> int:
    f = Path(path)
    if not f.is_file():
        print("-1 0")
        return 0
    with f.open("rb") as h:
        h.seek(max(0, f.stat().st_size - 8192))
        lines = h.read().split(b"\n")[:-1]
    m = re.match(rb"(-?\d+)\t.*?\t1 stock \d+ damage \S+ at (\S+) ", lines[-1]) if lines else None
    print(f"{int(m[1])} {float(m[2]):.2f}" if m else "-1 0")
    return 0


def loud(path: str) -> int:
    f = Path(path)
    if not f.is_file():
        print(0)
        return 0
    with f.open("rb") as h:
        size = f.stat().st_size // 4 * 4
        h.seek(max(0, size - 38_400))
        data = h.read(38_400)
    print(max(map(abs, array("h", data[: len(data) // 2 * 2])), default=0))
    return 0


def pictures(path: str, times: str) -> int:
    at, bad, worst = shown(path), 0, 0.0
    moments = table(times)
    for t, what in ((float(a), b) for a, b in moments):
        first = next((x for x in at if x > t), None)
        n = sum(first <= x < first + 1 for x in at) if first else 0
        if first is None or first - t > 2 or n < 50:
            bad += 1
            print(f"{what}: " + (f"new picture after {first - t:.2f} s, {n} in the next second" if first else "no new picture"))
        else:
            worst = max(worst, first - t)
    print(f"{len(moments) - bad} of {len(moments)} times the picture came back, at the latest after {worst:.2f} s")
    return 1 if bad or not moments else 0


def played(path: str, start: str, seconds: str) -> int:
    second, want = 48_000 * 4, float(seconds)
    with Path(path).open("rb") as h:
        h.seek(int(start) // 4 * 4)
        new = h.read()
    peaks = [max(map(abs, array("h", new[i : i + second]))) for i in range(0, len(new) // second * second, second)]
    heard = sum(p > 20 for p in peaks)
    print(f"{len(new) / second:.1f} s of {want:.0f} s recorded, {heard} s of them not silent")
    return 0 if len(new) / second >= 0.9 * want and heard >= 0.8 * want else 1


def busy(path: str) -> int:
    counts = [row for row in table(path) if "threads up to frame" in row[0]][-3:]
    n = sum("AudioDeviceChange" in "".join(row) for row in counts)
    print(f"the sound watcher among the busiest threads: {n} of the last {len(counts)} counts")
    return 2 if not counts else 1 if n else 0


if __name__ == "__main__":
    asks = {"step": step, "loud": loud, "pictures": pictures, "played": played, "busy": busy}
    if len(sys.argv) < 3 or sys.argv[1] not in asks:
        sys.exit(__doc__)
    try:
        sys.exit(asks[sys.argv[1]](*sys.argv[2:]))
    except (OSError, ValueError, TypeError) as e:
        print(f"could not be judged: {e}")
        sys.exit(2)
