#!/usr/bin/env python3
"""Does every past fault still have its test, and is that test in the release gate? check_tests.py [<project folder>] -> exit 1 when not.

Past fault: the tests of six repaired faults were written, passed, and stood in no gate until 26 Dec (36d7b63). past-faults.tsv names for each fault its test and some words of the case in it.
A repair adds its line there. The gate's own lists in tools/check_app.sh are read; the test's words have to be in its source. It does not show that the case is a good one: that it failed before the repair is shown once, when it is written.
Only text is read; some 0.1 s."""

import re
import sys
from pathlib import Path


def in_gate(text: str) -> set[str]:
    """What check_app.sh runs: HOST, GFX, SHIP, the tests on their own, the fake controllers."""
    text = "\n".join(x for x in text.split("\n") if not x.startswith("#"))
    text = re.sub(r"(^|\s)# .*", "", text)
    names: set[str] = set()
    for group in re.findall(r"\b(?:HOST|GFX|SHIP)=\(([^)]*)\)", text):
        names |= {a or b for a, b in re.findall(r'"([^"]+)"|(\bt_\w+)', group)}
    for name, words in re.findall(r'\bgfx_test (t_\w+) "([^"]*)"', text):
        names.add(f"{name} plain" if "plain" in words else name)
    if re.search(r"tools/test_controllers\.sh", text):
        names.add("controllers")
    return names


def main() -> int:
    root = Path(sys.argv[1] if len(sys.argv) > 1 else ".").resolve()
    gate = in_gate((root / "tools/check_app.sh").read_text())
    rows = [r.split("\t") for r in (Path(__file__).resolve().parent / "past-faults.tsv").read_text().splitlines() if r and not r.startswith("#")]
    bad: list[str] = []
    for number, test, words, what in rows:
        if test not in gate:
            bad.append(f"fault {number} ({what}): {test} is not in the gate")
        files = [root / "tools" / f"test_controllers{x}" for x in (".m", "_hid.c")] if test == "controllers" else [root / d / f"{test.split()[0]}{x}" for d in ("engine/dm/host/tests", "engine/dm/gfx/tests") for x in (".c", ".m")]
        if not any(words in f.read_text(errors="replace") for f in files if f.is_file()):
            bad.append(f'fault {number} ({what}): {test} no longer has the case "{words}"')
    if len(rows) < 50 or len(gate) < 30:
        bad.append(f"{len(rows)} faults and {len(gate)} tests read: too few to have looked")
    for b in bad:
        print(f"FAIL past faults: {b}")
    if not bad:
        print(f"PASS past faults: all {len(rows)} have their test, and it is among the {len(gate)} of the gate")
    return bool(bad)


if __name__ == "__main__":
    sys.exit(main())
