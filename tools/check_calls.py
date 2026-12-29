#!/usr/bin/env python3
"""Every call of the game to a part of the console this Mac does not have: does somebody answer it? check_calls.py [<engine folder>] [<list of main's names>] -> exit 1 when a call has no answer.

Past faults: Snapshot saved nothing (155ceedd9), Convert to Video ended the game (562199c70). In both the game's own program names the call, and nothing in dm/host replaced it, so Nintendo's library
went looking for a service that is not there. The list of names is the game's (build/engine/main.syms, made from its own table; address 0: taken from a library); the answers are the HLE_ lines of
dm/host and dm/gfx. A call without an answer has to stand in calls-accepted.tsv beside this file, with the reason. A line there that is no longer needed fails too. Some 0.1 s."""

import re
import sys
from pathlib import Path

# the parts of the library that speak to a service of the console. The others (util, os, mem, mii, time, image, crypto ...) work by themselves
PARTS = "account|album|bcat|codec|ec|err|friends|hid|ldn|nifm|oe|prepo|socket|swkbd|web"
# what only fills in or reads the game's own memory: constructors, destructors, const questions, and the settings of an argument
OWN = re.compile(r"^_ZNK|C[12]E|D[12]E|Arg(WithPlayReport)?\d+Set|MovieParameter\d+Set|KeyboardConfig|InitialText|TextCheckCallback|WorkBufferSize|WorkMemory(Size|Alignment)|StringBufferSize|PlayReport\d+(Add|Set)|Variant[acC]|Inet(Nto|Hto|Pto|Ato)|3ldn\d+Make|TouchScreenStateILm")


def main() -> int:
    here = Path(__file__).resolve().parent
    engine = Path(sys.argv[1] if len(sys.argv) > 1 else "engine").resolve()
    names = Path(sys.argv[2] if len(sys.argv) > 2 else "build/engine/main.syms")
    asked = {w[3] for w in (x.rstrip("\n").split("\t") for x in names.open()) if len(w) == 4 and w[0] == "00000000" and re.match(rf"_ZNK?2nn\d+({PARTS})(?=\d|[A-Z])", w[3])}
    files = [p for g in ("dm/host/*.[chm]", "dm/gfx/*.[chm]", "dm/gfx/nvn/*") for p in engine.glob(g) if p.is_file()]
    answered = {n for p in files for n in re.findall(r'^\s*(?:HLE(?:_FORCE\w*)?|SKF)\("([^"]+)"', p.read_text(errors="replace"), re.MULTILINE)}
    fine = dict(x.split("\t", 1) for x in (here / "calls-accepted.tsv").read_text().split("\n") if x and x[0] != "#")
    if len(asked) < 100 or len(answered) < 500:
        print(f"FAIL calls: only {len(asked)} calls and {len(answered)} answers were found, so nothing is shown")
        return 1
    open_ = sorted(n for n in asked - answered if not OWN.search(n) and n not in fine)
    old = sorted(n for n in fine if n not in asked or n in answered)
    for n in open_:
        print(f"FAIL calls: nobody answers {n}")
    for n in old:
        print(f"FAIL calls: no longer needed in calls-accepted.tsv: {n}")
    if not open_ and not old:
        print(f"PASS calls: {len(asked)} calls to the console's services, each answered, the game's own memory, or accepted with a reason ({len(fine)})")
    return bool(open_ or old)


if __name__ == "__main__":
    sys.exit(main())
