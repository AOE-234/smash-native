#!/usr/bin/env python3
"""Does the sweep stop for the player, and end the game it has just asked for? test_sweep.py [<tools folder>] -> exit 1 when it does not. No game: "app_run.sh", "ps" and the game are stand-ins, all in a temporary folder.
tools/test_guards.sh calls it; some seconds."""

import contextlib
import importlib.util
import os
import signal
import subprocess
import sys
import tempfile
import time
from argparse import Namespace
from pathlib import Path
from types import SimpleNamespace
from typing import Any

HERE = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).parent).resolve()
APP_RUN = """#!/bin/zsh
# a game that is asked for, and comes a second later: what cuts this off has to end it, as app_run.sh does
sleep 1000 & game=$!; echo $game > "{0}/game"
trap 'kill $game; exit 130' INT TERM HUP
for i in {{1..20}}; do sleep 0.1; done; mkdir -p "$2"; echo $game > "$2/pid"
"""
PS = """#!/bin/zsh
[ "$1" = -Axww ] || exec /bin/ps "$@"
echo "77 /usr/bin/other"; n=$(cat "{0}/looks" 2> /dev/null); echo $((n + 1)) > "{0}/looks"; [ -e "{0}/player" ] && echo "4711 /Users/x/Desktop/Games/Super Smash Bros. Ultimate.app/Contents/MacOS/Smash"; exit 0
"""


def load(tmp: Path) -> Any:
    spec = importlib.util.spec_from_file_location("sweep", HERE / "sweep_roster_stages.py")
    assert spec and spec.loader
    m: Any = importlib.util.module_from_spec(spec)
    sys.modules["sweep"] = m
    spec.loader.exec_module(m)
    m.TOOLS, m.RESULTS, m.TABLE, m.RUNS, m.REPORTS = tmp / "tools", tmp / "results", tmp / "results/results.tsv", tmp / "runs", tmp / "none"
    m.tempfile = SimpleNamespace(gettempdir=lambda: str(tmp / "games"))
    m.say, m.MIN_FREE_GB = lambda _text: None, 0.0
    return m


def main() -> int:
    bad: list[str] = []
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t).resolve()
        for d in ("tools", "bin", "runs", "results", "games"):
            (tmp / d).mkdir()
        (tmp / "tools/run_guard.sh").write_text((HERE / "run_guard.sh").read_text())
        for f, text in ((tmp / "tools/app_run.sh", APP_RUN), (tmp / "bin/ps", PS), (tmp / "bin/pmset", "#!/bin/zsh\necho none\n"), (tmp / "bin/pgrep", "#!/bin/zsh\nexit 1\n")):
            f.write_text(text.format(tmp))
            f.chmod(0o755)
        os.environ["PATH"] = f"{tmp}/bin:{os.environ['PATH']}"
        m = load(tmp)
        player = tmp / "player"

        # he opens his game during the first of three launches: the second must not come
        starts: list[str] = []

        class Played(m.Launch):
            def start(self) -> None:
                starts.append(self.name)
                player.touch()

            def to_first_fight(self) -> int:
                return 0

            def check_places(self, start: int) -> None:
                pass

        real, m.Launch, m.play, end = m.Launch, Played, lambda _l, x, *_: m.Result(x, "PASS"), m.judge_end
        m.judge_end = lambda *_: True
        try:
            m.sweep(m.plan()[:3], Namespace(per_match=True, per_launch=1, boot=0, seconds=5))
        except m.NotNow:
            pass
        if len(starts) != 1:
            bad.append(f"{len(starts)} launches although his game was open after the first")
        m.Launch, m.judge_end = real, end

        # he opens it while the presses go in, and while the log is waited for
        game = real("look", m.plan()[:1], True, 0)
        game.alive = lambda: True
        (game.dir).mkdir(parents=True)
        for what, do in (("the presses", lambda: game.walk(["A", "A"], "")), ("the wait for the log", lambda: game.wait(m.GO, 0, 0.5, "", False))):
            game.sample = 0.0
            try:
                do()
                bad.append(f"{what} went on over his game")
            except m.NotNow:
                pass
            except m.LaunchEnded:
                bad.append(f"{what} went on over his game")
        player.unlink()

        # stopped after 0.7 s, while app_run.sh waits for the game it has asked for
        def cut(*_: object) -> None:
            raise KeyboardInterrupt

        signal.signal(signal.SIGALRM, cut)
        late = real("late", m.plan()[:1], True, 0)
        signal.setitimer(signal.ITIMER_REAL, 0.7)
        with contextlib.suppress(KeyboardInterrupt):
            late.start()
        late.stop()
        late.clean()
        time.sleep(0.2)
        pid = (tmp / "game").read_text().strip()
        if subprocess.run(["/bin/ps", "-p", pid], check=False, capture_output=True).returncode == 0:
            os.kill(int(pid), signal.SIGKILL)
            bad.append("the game that was opening when the sweep was stopped runs on")

        # a red line between two matches belongs to the one before it; one that its match has counted, and a menu that missed a press, count no further
        two = real("red", m.plan()[:2], True, 0)
        two.dir.mkdir(parents=True)
        text = "start\n[RED] seen\nGO\nover\n[RED] sound 209 ms\n"
        rows = [m.Result(x, "PASS") for x in m.plan()[:2]]
        rows[0].why.append("[RED] seen")
        if hasattr(rows[1], "place"):
            rows[1].place = len(text)
        (two.dir / "last run.log").write_text(text + "[RED] player 3 (NOBODY)\nsecond\nmissing at a draw: 0 x; 0 compiles refused\n")
        m.judge_end(two, rows)
        if [r.status for r in rows] != ["FAIL", "PASS"] or "sound 209 ms" not in "; ".join(rows[0].why):
            bad.append(f"a red line between two matches: {[r.status for r in rows]}")
    for b in bad:
        print("FAILED: the sweep: " + b)
    return int(bool(bad))


if __name__ == "__main__":
    sys.exit(main())
