"""tools/gpu_time.py <run> <from s> <to s>: how long the graphics chip worked on each frame (both of its pictures) between two moments of the run, from <run>-frames.tsv and <run>-presents.tsv.
Exit code 1 when nothing was recorded."""

import sys
from pathlib import Path

RUNS = Path(__file__).resolve().parent.parent / "build" / "runs"


def main() -> int:
    """Prints the middle, the 99th percentile and the most, and the share above what 120 pictures a second leave."""
    run, a, b = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
    start = None
    frames: set[int] = set()
    for line in (RUNS / f"{run}-presents.tsv").open():
        p = line.rstrip("\n").split("\t")
        if len(p) < 9 or not p[0].isdigit():  # the last line may be half written
            continue
        if start is None:
            start = float(p[6]) if float(p[6]) > 0 else float(p[3])
        if a <= float(p[4]) - start <= b:
            frames.add(int(p[1]))
    ms = sorted(float(p[2]) for p in (x.rstrip("\n").split("\t") for x in (RUNS / f"{run}-frames.tsv").open()) if len(p) == 3 and p[1] == "@gpu_ms" and int(p[0]) in frames)
    if not ms:
        print("graphics time: nothing recorded")
        return 1
    over = sum(m > 16.6 for m in ms)
    print(f"graphics time a frame (two pictures): middle {ms[len(ms) // 2]:.1f} ms, 99% {ms[int(len(ms) * 0.99)]:.1f}, most {ms[-1]:.1f}; {over} of {len(ms)} over 16.6 ms")
    return 0


sys.exit(main())
