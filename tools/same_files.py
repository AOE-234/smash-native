"""Whether files of the app are the ones it was made from, byte for byte: tools/same_files.py <words> <folder in the app> <source> ... (tools/check_app.sh calls it) -> exit 1 when they are not

Each source is a file, or a folder (then everything in it, subfolders too, under the folder's own name). The folder in the app has to hold exactly those: one that is missing, extra, a link, or different
in one byte fails. Big files are read in pieces side by side (every byte of both, nothing is taken from size, date or signature)."""

import os
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

PIECE = 8 << 20


def files(top: Path) -> dict[str, Path]:
    """name below top -> the file, for everything in it that is not a folder"""
    return {str(p.relative_to(top)): p for p in top.rglob("*") if p.is_symlink() or not p.is_dir()}


def same(job: tuple[Path, Path, int]) -> bool:
    one, two, at = job
    with one.open("rb", 0) as a, two.open("rb", 0) as b:
        return os.pread(a.fileno(), PIECE, at) == os.pread(b.fileno(), PIECE, at)


def main() -> int:
    words, app, sources = sys.argv[1], Path(sys.argv[2]), [Path(a) for a in sys.argv[3:]]
    if app.is_symlink():
        print(f"FAIL {words}: its folder in the app is a link")
        return 1
    want: dict[str, Path] = {}
    for s in sources:
        want |= {f"{s.name}/{n}": p for n, p in files(s).items()} if s.is_dir() else {s.name: s}
    have = files(app)
    wrong = [f"{n} is missing" for n in want if n not in have] + [f"{n} does not belong there" for n in have if n not in want]
    wrong += [f"the source of {n} is missing" for n, p in want.items() if not p.is_file()] + [f"{n} is a link" for n, p in have.items() if p.is_symlink()]
    if not want or wrong:
        print(f"FAIL {words}: {'; '.join(wrong[:4]) or 'nothing to compare with'}")
        return 1
    sizes = {n: p.stat().st_size for n, p in want.items()}
    wrong = [f"{n} has another size" for n in want if have[n].stat().st_size != sizes[n]]
    jobs = [(n, (p, have[n], at)) for n, p in want.items() for at in range(0, sizes[n], PIECE)] if not wrong else []
    with ThreadPoolExecutor(8) as pool:
        for (n, job), ok in zip(jobs, pool.map(same, [j for _, j in jobs]), strict=True):
            if not ok:
                wrong.append(f"{n} differs near byte {job[2]:,}")
    if wrong:
        print(f"FAIL {words}: {'; '.join(wrong[:4])}")
        return 1
    print(f"PASS {words}: all {len(want)} files as in their source, {sum(sizes.values()):,} bytes compared")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, IndexError) as e:
        print(f"FAIL {' '.join(sys.argv[1:2])}: could not be compared: {e}")
        sys.exit(1)
