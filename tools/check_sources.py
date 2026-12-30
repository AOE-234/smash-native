#!/usr/bin/env python3
"""Is any file the app's program was made from newer than the program? check_sources.py [<engine folder>] [<program>] -> exit 1 when one is.

Past fault: the gate passed an old program (80ee557), and its own list of folders later left out hle_vi.c and hle_nv.c (T1-2) and all of third_party. So the first list is the
compiler's own: it wrote down every file it read, beside each object (gen/<game>/obj/**/*.d). Added to those: the folders the Makefile takes whole (a new file there has no note yet, and the player's
own shaders never get one), the build switches (the Makefile and what it includes), the film and sound libraries, which are built without such notes, and the two files the game's own code is made with.
Takes the place of the "find ... -newer" at the end of check_app.sh. Nothing is built; some 0.2 s."""

import os
import re
import sys
from pathlib import Path

GAME = "01006A800016E000"
WHOLE = ("dm/host", "dm/gfx/nvn", "dm/gfx/tex", "dm/gfx/msl")


def read_by_compiler(host: Path) -> set[Path]:
    found: set[Path] = set()
    for note in (host / "gen" / GAME / "obj").rglob("*.d"):
        first = note.read_text().replace("\\\n", " ").split("\n", 1)[0]
        words = re.findall(r"(?:\\ |\S)+", first.split(": ", 1)[-1])
        found |= {(host / w.replace("\\ ", " ")).resolve() for w in words if not w.startswith("/")}
    return found


def main() -> int:
    engine = Path(sys.argv[1] if len(sys.argv) > 1 else "engine").resolve()
    host = engine / "dm/host"
    program = Path(sys.argv[2]) if len(sys.argv) > 2 else host / "gen" / GAME / "native"
    # Shared controller headers live beside the engine in tools/pair_helper.
    files = {p for p in read_by_compiler(host) if "gen" not in Path(os.path.relpath(p, engine)).parts
             and (p.is_file() or p.parent == engine.parent / "tools/pair_helper")}
    if len(files) < 200 or not program.is_file():
        print(f"FAIL sources: {len(files)} files in the compiler's notes, program {'there' if program.is_file() else 'missing'}: nothing is shown")
        return 1
    files |= {p for d in WHOLE for p in (engine / d).rglob("*") if p.suffix in (".c", ".h", ".m", ".S", ".inc", ".metal") and not {"gen", "tests"} & set(p.relative_to(engine).parts)}
    for lib in ("libvpx", "opus", "stb_vorbis"):
        files |= {p for p in (engine / "dm/third_party" / lib).rglob("*") if p.suffix in (".c", ".h")}
    files |= {engine / "dm/games" / GAME / n for n in ("patches.py", "game.tsv")}
    files |= {host / "Makefile", engine / "dm/mac/min_os.mk"}
    gone = sorted(p.name for p in files if not p.is_file())
    if gone:
        print(f"FAIL sources: named here and not there: {', '.join(gone)}")
        return 1
    built = program.stat().st_mtime
    new = sorted(os.path.relpath(p, engine) for p in files if p.stat().st_mtime > built)
    if new:
        print(f"FAIL sources: {len(new)} newer than the program, which has to be built again: {', '.join(new[:6])}{' ...' if len(new) > 6 else ''}")
        return 1
    print(f"PASS sources: none of the {len(files)} files the program was made from is newer than it")
    return 0


if __name__ == "__main__":
    sys.exit(main())
