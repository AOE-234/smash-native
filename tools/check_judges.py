#!/usr/bin/env python3
"""Does any of our judges say yes to a recording that shows nothing? check_judges.py [<tools folder>] -> exit 1 when one does.

Past fault: "the judges passed what they had not judged" (c2a11d9, 60cb8f8, 21d5935, G10-1, T1-11). Every judge is given recordings that prove nothing: files that are missing, files that are
empty, files that hold one broken line, and for the judge of pictures six times the same picture (a frozen game). Each must end with an exit code other than 0. Then made-up fights: a good one, which has to pass, and others with one fault each (KNOWN). A judge that is added to tools/ and prints PASS or sets an exit code has to be added to JUDGES, or be
named in NOT_HERE with the reason. Nothing is built or started, no app is opened; some 2 s, side by side."""

import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from PIL import Image

# Made-up fights of ten seconds, a picture each refresh: the good one has to pass, and each of the others has one fault its judge must not miss (all of these were passed once)
KNOWN = {
    "double_steps.py good": (["{}/good/fight.tsv"], 0),
    "double_steps.py two steps for one picture": (["{}/double/fight.tsv"], 1),
    "every_refresh.py good": (["{}/good", "fight"], 0),
    "every_refresh.py one picture shown twice": (["{}/twice", "fight"], 1),
    "every_refresh.py one picture never shown": (["{}/lost", "fight"], 1),
    "every_refresh.py the pictures end a second early": (["{}/ends", "fight"], 1),
    "same_fight.py good": (["{}/good/fight.tsv", "{}/again/fight.tsv", "599"], 0),
    "same_fight.py one game died before the end": (["{}/good/fight.tsv", "{}/died/fight.tsv", "599"], 2),
    "press_delay.py good": (["{}/good", "{}/again"], 0),
    "press_delay.py five of nine presses lost": (["{}/good", "{}/presses"], 1),
    "press_delay.py each press a refresh later": (["{}/good", "{}/later"], 1),
}

# {}: the folder of the made-up recording
JUDGES = {
    "double_steps.py": ["{}/fight.tsv"],
    "every_refresh.py": ["{}/run", "fight"],
    "ghosts.py": ["{}/shots", "shot"],
    "gpu_time.py": ["{}/run", "0", "9"],
    "layers.py": ["{}/dump"],
    "live_judge.py pictures": ["{}/presents.tsv", "{}/times.tsv"],
    "live_judge.py played": ["{}/sound", "0", "5"],
    "live_judge.py busy": ["{}/last run.log"],
    "press_delay.py": ["{}/run"],
    "same_fight.py": ["{}/fight.tsv", "{}/fight2.tsv"],
    "same_files.py": ["words", "{}/app", "{}/source"],
    "same_shaders.py": ["{}/a.img", "{}/b.img", "{}/pso"],
    "trace_compiles.py": ["{}/compiling.xml"],
    "compare_eight.py": ["{}/run", "{}/run2"],
    "check_code.py": ["{}/Smash.app", "{}/native", "{}/embed", "{}/pso", "83", "81790"],
    "check_made.py code": ["{}/pso", "{}/embed", "{}/a.img"],
    "check_made.py pipelines": ["{}/pso"],
    "check_made.py shaders": ["{}/a.img", "{}/fight.tsv"],
    "check_made.py every-shader": ["{}/a.img", "{}/fight.tsv"],
    "check_made.py texts": ["{}/a.img"],
    "check_modules.py": ["{}/a.img", "{}/pso", "{}/run"],
    "check_numbers.py": ["{}/Smash.app"],
    "check_calls.py": ["{}/run", "{}/native"],
    "check_rules.py": ["{}/run", "{}/shots"],
    "check_sources.py": ["{}/run"],
    "check_tests.py": ["{}/run"],
}
NOT_HERE = {
    "run_capped.py": "runs any command and hands its exit code on; it judges nothing itself",
    "check_judges.py": "this one",
    "sweep_roster_stages.py": "plays the game itself; what it says of a match is every_refresh.py's and the log's",
    "joints.py": "compiles the player's code first; its own exit code 2 is for this case",
    "check_no_keys.py": "looks for the keys, which no test may read; ends with 2 on a path that is not there",
}
FILES = ("fight.tsv", "fight2.tsv", "run/fight.tsv", "run/taps.tsv", "run/host.log", "run2/fight.tsv", "run2/host.log", "run-presents.tsv", "run-pictures.tsv", "run-frames.tsv", "presents.tsv", "times.tsv",
         "dump", "sound", "last run.log", "host.log", "shots/shot-001.png", "a.img", "b.img", "compiling.xml", "native")  # fmt: skip


def recording(top: Path, kind: str) -> Path:
    d = top / kind
    for n in ("run", "run2", "shots", "app", "source", "embed", "pso", "Smash.app"):
        (d / n).mkdir(parents=True)
    if kind == "frozen":
        for i in range(1, 7):
            Image.effect_noise((960, 540), 60).save(d / "shots/shot-001.png") if i == 1 else (d / f"shots/shot-{i:03}.png").write_bytes((d / "shots/shot-001.png").read_bytes())
        (d / "host.log").write_text("".join(f"picture {'in-between' if i % 2 else 'true'}: shots/shot-{i:03}.png\n" for i in range(1, 7)))
    elif kind != "missing":
        for n in FILES:
            (d / n).write_text("" if kind == "empty" else "nothing\tof use\n")
    return d


def fight(top: Path, name: str) -> None:
    """600 steps at 60 a second, two pictures each, two players; the first jumps at every 60th."""
    d, run, shown, films = top / name, [], [], []
    d.mkdir()
    steps = 400 if name == "died" else 600
    for s in range(steps):
        jumps = s % 60 < 20 and s >= 60 and not (name == "presses" and s >= 300)
        frame = s + (name == "double" and s >= 300)
        run.append(f"{s}\t{s + 100}\t0\t1 stock 3 damage {s // 60} at {s * 0.1:.1f} 0 0 does {'7.5' if jumps else '6.263'} frame {frame}\t2 stock 3 damage 0 at {-s * 0.1:.1f} 0 0 does 6.263 frame {frame}")
        for half in (1, 0):
            t = 2 * s + 1 - half
            at = 1000 + t / 120 + (1 / 120 if name == "later" else 0)
            if (name == "ends" and s > 540) or (name == "lost" and t == 700):
                at = 0.0
            shown.append(f"{t + 1}\t{s + 100}\t{half}\t{1000 + t / 120 - 0.02:.6f}\t{1000 + t / 120 - 0.018:.6f}\t{1000 + t / 120:.6f}\t{at:.6f}\t{1000 + t / 120 - 0.01:.6f}\t{1000 + t / 120 - 0.009:.6f}")
            films.append(f"{t + 1}\t{s + 100}\t{bytes((k + 9 * (t - (name == 'twice' and t == 700))) % 256 for k in range(2304)).hex()}")
    (d / "fight.tsv").write_text("\n".join(run) + "\n")
    (d / "taps.tsv").write_text("".join(f"{1000 + s / 60 - 0.03:.6f}\n" for s in range(60, 600, 60)))
    (top / f"{name}-presents.tsv").write_text("ticket\tframe\thalf\tqueued\thanded\ttarget\tshown\tfinished\tdue\n" + "\n".join(shown) + "\n")
    (top / f"{name}-pictures.tsv").write_text("\n".join(films) + "\n")


def ask(tools: Path, name: str, args: list[str], d: Path) -> tuple[str, str, int, str]:
    script, *first = name.split()
    r = subprocess.run([sys.executable, "-B", str(tools / script), *first, *(a.replace("{}", str(d)) for a in args)], capture_output=True, text=True, timeout=60, check=False)
    return name, d.name, r.returncode, (r.stdout + r.stderr).strip().split("\n")[-1][:160]


def main() -> int:
    tools = Path(sys.argv[1] if len(sys.argv) > 1 else "tools").resolve()
    known = {n.split()[0] for n in JUDGES} | set(NOT_HERE)
    new = sorted(p.name for p in tools.glob("*.py") if p.name not in known and not p.name.startswith("test_") and re.search(r"\bPASS\b|-> exit 1|[Ee]xit code", p.read_text()))
    with tempfile.TemporaryDirectory() as t, ThreadPoolExecutor(8) as pool:
        made = [recording(Path(t), k) for k in ("missing", "empty", "broken", "frozen")]
        asked = [pool.submit(ask, tools, n, a, d) for n, a in JUDGES.items() if (tools / n.split()[0]).is_file() for d in made if d.name != "frozen" or n == "ghosts.py"]
        fights = Path(t) / "fights"
        fights.mkdir()
        list(pool.map(lambda n: fight(fights, n), ("good", "again", "double", "twice", "lost", "ends", "died", "presses", "later")))
        known_asked = [(n, want, pool.submit(ask, tools, n.split()[0], a, fights)) for n, (a, want) in KNOWN.items() if (tools / n.split()[0]).is_file()]
        said = [a.result() for a in asked]
        wrong = [(n, want, a.result()) for n, want, a in known_asked if (a.result()[2] == 0) != (want == 0)]
    yes = [s for s in said if s[2] == 0]
    for name, kind, _, last in yes:
        print(f"FAIL judges: {name} says yes to a recording that is {kind}: {last}")
    for n, want, s in wrong:
        print(f"FAIL judges: {n}: {'refused' if want == 0 else 'passed'}: {s[3]}")
    for n in new:
        print(f"FAIL judges: {n} judges something and is not in this check's list")
    if not said:
        print(f"FAIL judges: none found in {tools}")
    if yes or wrong or new or not said:
        return 1
    print(f"PASS judges: {len(said)} questions with nothing to see, {len(said)} times no yes; {len(KNOWN)} made-up fights judged rightly")
    return 0


if __name__ == "__main__":
    sys.exit(main())
