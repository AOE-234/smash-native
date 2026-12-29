#!/usr/bin/env python3
"""Mistakes made once in our own code that a search can find: check_rules.py [<engine folder>] [<tools folder>] -> exit 1 when one is back.

  callback   IOKit takes a report callback back only by its context: with NULL it stays, and writes into freed memory after a controller has gone (a5260ac81, and again 556211b7b)
  press      a press is stored after the stick it was made with, or a smash attack comes out as a jab (7f1107856)
  families   whoever asks three kinds of controllers in front_mac.m asks all five: the quit question once left out those read by USB (2bbcac09d, D-pad and A dead at "Quit?")
  advice     no text for the player names a script: the app holds none (dfd83febe)
  paths      no script in tools/ names the project's folder: a second working copy would build over the first (117080b)
  ends       nothing but run_guard.sh, which first makes sure whose it is, ends programs by name or by parent (df55c98: a run script could have ended the player's own game; c9bf367: a trace ended another one's recorder)
  memory     the game's own memory holds the 4K pictures: 0xED500000 at least (a761f1e9b: six line-ups of eight ran out of it)
  join       a film that ends waits for its threads with dm_host_thread_join, which lets the game's other threads go on meanwhile (808c72a2c)
  off        the app does not switch on the two picture shortcuts that made its picture flicker on 23 Dec (DM_PRESENT_NOSYNC, DM_LATE_SKIP), and both wait for a switch
  settle     every wait for buttons to be let go has an end: one stuck button would lock everybody out (83688e11c, f330c6db3)
  docs       the project's three documents (AGENTS.md, docs/verify.md, docs/ARCHITECTURE.md) name no file of tools/ or engine/ that is gone and no switch that nothing reads

Only text is read; some 0.1 s."""

import re
import sys
from pathlib import Path

FAMILY = {
    "GameController": r"GCController\.controllers|\bg_gcpads\b|\bgcpad_gate\(",
    "HID": r"\bg_hidpads\b",
    "Xbox by cable": r"\bg_gippads\b",
    "Switch 2": r"\bdm_switch2_pads\(\)",
    "Joy-Con": r"\bg_jc1_pads\b",
}
FAMILY_FINE = {
    "pad_was_there": "Switch 2 controllers and Joy-Cons join at their first press: nothing to ask (said there)",
}


OFF = ("DM_PRESENT_NOSYNC", "DM_LATE_SKIP")
MEMORY = 0xED500000


def code(line: str) -> str:
    return line.split("//", 1)[0]


def lines(top: Path, *globs: str) -> list[tuple[Path, int, str]]:
    return [(p, i, x) for g in globs for p in sorted(top.glob(g)) for i, x in enumerate(p.read_text(errors="replace").split("\n"), 1)]


def families(front: Path) -> list[str]:
    seen: dict[tuple[str, int], set[str]] = {}
    now: tuple[str, int] | None = None
    for i, x in enumerate(front.read_text(errors="replace").split("\n"), 1):
        head = re.match(r"^(?:static |void |int |BOOL |uint\w+ |- \()[^;=]*?(\w+)\s*\(", code(x))
        if head and not code(x).rstrip().endswith(";"):
            now = (head[1], i)
        if now:
            seen.setdefault(now, set()).update(k for k, p in FAMILY.items() if re.search(p, code(x)))
    return [f"families {front.name}:{i} {name} leaves out: {', '.join(sorted(set(FAMILY) - has))}" for (name, i), has in seen.items() if 3 <= len(has) < 5 and name not in FAMILY_FINE]


def docs(engine: Path, tools: Path) -> list[str]:
    top = tools.parent
    code_of = ("dm/host/*.[chm]", "dm/gfx/nvn/*.[chm]", "dm/gfx/nvn/*.inc", "dm/gfx/tools/*.py", "dm/tools/*.py", "dm/games/*.py", "dm/host/Makefile")
    text = "".join(p.read_text(errors="replace") for p in [p for g in code_of for p in engine.glob(g)] + list(tools.glob("*.[sp][hy]")))
    bad: list[str] = []
    for doc in (top / "AGENTS.md", top / "docs/verify.md", top / "docs/ARCHITECTURE.md"):
        if not doc.is_file():   # a made-up project has none
            continue
        t = doc.read_text()
        for f in sorted(set(re.findall(r"(?<![\w./-])(?:\./)?((?:tools|engine/dm|engine/scripts)/[\w./-]*\w\.\w+)", t))):
            if "/gen/" not in f and not (top / f).exists():
                bad.append(f"docs {doc.name}: {f} is not there")
        bad += [f"docs {doc.name}: nothing reads {s}" for s in sorted(set(re.findall(r"\bDM_[A-Z0-9_]*[A-Z0-9]\b", t))) if s not in text]
    return bad


def main() -> int:
    engine = Path(sys.argv[1] if len(sys.argv) > 1 else "engine").resolve()
    tools = Path(sys.argv[2] if len(sys.argv) > 2 else "tools").resolve()
    host = engine / "dm/host"
    bad: list[str] = []
    source = lines(host, "*.c", "*.h", "*.m")
    before = ""
    for p, i, x in source:
        if re.search(r"IOHIDDeviceRegisterInputReport(WithTimeStamp)?Callback\([^;]*NULL, NULL\)", code(x)):
            bad.append(f"callback {p.name}:{i} a callback is taken back without its context")
        if p.suffix == ".m" and re.search(r'"[^"]*\bscripts/\w+\.(py|sh)', code(x)):
            bad.append(f"advice {p.name}:{i} a text names a script the app does not hold")
        if p.name == "hle_movie.c" and re.search(r"(?<!\w)pthread_join\(", code(x)):
            bad.append(f"join hle_movie.c:{i} the end of a film holds the game's other threads up")
        if re.search(r"case \w+_SETTLE:|== \w+_SETTLE\b", before + code(x)) and re.search(r"phase = \w+_IDLE", code(x)) and not re.search(r"settled\(|_SETTLE_S", code(x)):
            bad.append(f"settle {p.name}:{i} a wait for buttons to be let go that has no end")
        before = code(x)
    hid = [x for p, _, x in source if p.name == "hle_hid.c"]
    for n, x in enumerate(hid):
        press = re.search(r"atomic_exchange\(&g_(\w*?)btn(?:\[[^=]*?\])*, buttons\)", code(x))
        if press and not re.search(rf"atomic_store\(&g_{press[1]}axes", "\n".join([*hid[max(0, n - 4) : n], code(x)[: press.start()]])):
            bad.append(f"press hle_hid.c:{n + 1} the press is stored before its stick")
    bad += families(host / "front_mac.m")
    pool = re.search(r"^app_pool\t(0x[0-9A-Fa-f]+)$", (engine / "dm/games/01006A800016E000/game.tsv").read_text(), re.MULTILINE)
    if not pool or int(pool[1], 16) < MEMORY:
        bad.append(f"memory game.tsv: app_pool is {pool[1] if pool else 'not there'}, less than {MEMORY:#x}")
    drawn = (engine / "dm/gfx/nvn/nvn_mtl.m").read_text(errors="replace")
    for name in OFF:
        bad += [f"off native_app.m:{i} the app sets {name}" for p, i, x in source if p.name == "native_app.m" and name in code(x)]
        if name in drawn and not re.search(rf'getenv\("{name}"\); (\w+) = e && atoi\(e\) > 0;', drawn):
            bad.append(f"off nvn_mtl.m: {name} is no longer off unless it is asked for")
    for p, i, x in lines(tools, "*.sh", "*.py", "*.sb", "*/*.py"):
        if p.name == "check_rules.py":
            continue
        if "Projects/Smash Native" in x:
            bad.append(f"paths {p.name}:{i} names the project's folder")
        if re.search(r"\b(pkill|killall)\b", x) and not x.lstrip().startswith("#"):
            bad.append(f"ends {p.name}:{i} ends programs without looking whose they are")
    bad += docs(engine, tools)
    if not source or not hid:
        bad.append("nothing was read")
    for b in bad:
        print(f"FAIL rules: {b}")
    if not bad:
        print(f"PASS rules: 14 rules over {len(source)} lines of the player's own code, every script and the three documents")
    return bool(bad)


if __name__ == "__main__":
    sys.exit(main())
