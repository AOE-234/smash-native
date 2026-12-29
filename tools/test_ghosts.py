"""tools/ghosts.py on made-up pictures, in the order two real runs of 23 Dec 2026 saved theirs: tools/test_ghosts.py [folder with ghosts.py] -> exit 1 when it judges one wrongly

A square slides over a still background, so a halfway picture between its own neighbours has nothing stray. Where it rests, pictures of different frames look alike."""
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image

FIRST = 7839   # the true picture of frame 3919: its frame twice, and one more
IN_A_ROW = list(range(60))   # lat-flicker-exact, "move": without the display link
REPEATS = [0] * 3 + [83] + [84] * 19 + list(range(579, 589)) + [589] * 20 + list(range(1085, 1092))   # lat-flicker-consec, "move": with it
STARTS = [max(0, i - 28) for i in range(60)]   # where the square is: still for 29 pictures, picture 30 is the first halfway one of the movement
RESTS = [min(i, 19) for i in range(60)]   # it slides for 20 pictures, then stays


def judged(tools: Path, top: Path, name: str, order: list[int], ghost: bool, places: list[int] | None = None) -> tuple[int, str]:
    d = top / name
    (d / "shots").mkdir(parents=True)
    ground = np.random.default_rng(1).integers(90, 110, (540, 960, 3), dtype=np.uint8)
    lines = []
    for i, step in enumerate(order, 1):
        now = FIRST + step
        a = ground.copy()
        x = 40 + 4 * ((places[i - 1] if places else step) % 200)
        a[200:260, x : x + 60] = (250, 40, 40)
        if ghost and i == 30:
            a[400:430, 700:730] = (40, 250, 40)
        file = d / f"shots/move-{i:03}.png"
        Image.fromarray(a).save(file, compress_level=1)
        lines.append(f"picture {'true' if now % 2 else 'in-between'}: {file} of game frame {now // 2}\n")
    (d / "host.log").write_text("".join(lines))
    r = subprocess.run([sys.executable, "-B", str(tools / "ghosts.py"), str(d / "shots"), "move"], capture_output=True, text=True, check=False)
    return r.returncode, (r.stdout + r.stderr).strip()


def main() -> int:
    tools = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).parent
    cases = (("in a row", IN_A_ROW, False, 0), ("in a row, one with a stray patch", IN_A_ROW, True, 1), ("used up by repeats", REPEATS, False, 1),
             ("a stray patch as movement begins", IN_A_ROW, True, 1, STARTS), ("a clean slide that comes to rest", IN_A_ROW, False, 0, RESTS))
    bad = 0
    with tempfile.TemporaryDirectory() as t:
        for name, order, ghost, want, *places in cases:
            code, said = judged(tools, Path(t), name, order, ghost, *places)
            if code != want:
                bad += 1
                print(f"FAIL ghosts: {name}: exit {code}, expected {want}\n{said}")
    if not bad:
        print(f"PASS ghosts: {len(cases)} made-up runs judged rightly")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
