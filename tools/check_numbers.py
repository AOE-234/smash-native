"""Does this program ask for the pipelines that are finished?  tools/check_numbers.py <Smash.app> -> exit code 1 when one number differs, 2 when it could not be asked

Every finished pipeline is kept under a number worked out from what is drawn. A program that works it out another way finds none of them: things are missing, or Smash does not start. So the app's own
program says its numbers (DM_PSO_PREBUILD=export: main.c answers and ends, before the game, a window, a sound or a controller), and they are compared with the lists beside the app's archives.
Everything it writes goes into a folder of its own, never into the player's."""
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

PIPELINES = 81_790
# DM_NVN_ROP_F16=1: 113 pipelines that draw into 16-bit numbers are finished twice, with a rounding step and without it. The app measures at each start whether the graphics chip needs the step; with it on, the list
# holds both kinds. (Measured on the M5 Max: not needed, 81,677 asked for, all of them among the 81,790)
LINES = "cc1004d34152d6a1_b"   # as tools/finish_pipelines.py: Stage Builder's lines are finished in a second way too


def finished(folder: Path) -> list[int]:
    numbers = []
    for p in sorted(folder.glob("*.keys")):
        b = p.read_bytes()
        whole, n = struct.unpack_from("<II", b, 8)
        if b[:8] != b"DMPSOIX2" or not whole or len(b) != 16 + 8 * n:
            raise ValueError(f"{p.name} is not a whole list")
        numbers += struct.unpack_from(f"<{n}Q", b, 16)
    return numbers


def asked(app: Path, own: Path) -> tuple[list[int], str]:
    env = {"PATH": "/usr/bin:/bin", "HOME": str(own), "TMPDIR": str(own), "DM_ROOT": str(own), "DM_SAVE": str(own / "save"), "DM_ALBUM_DIR": str(own / "pictures"), "DM_READ_AHEAD": "0", "DM_LOG_HERE": "1",
           "DM_PSO_PREBUILD": "export", "DM_PSO_PREBUILD_OUT": str(own / "out"), "DM_PSO_PREBUILD_DEPTH": "zero", "DM_PSO_WIDE": LINES, "DM_NVN_ROP_F16": "1"}
    r = subprocess.run([str(app / "Contents/MacOS" / app.stem)], env=env, cwd=own, capture_output=True, text=True, errors="replace", timeout=300, check=False)
    said = r.stdout + r.stderr
    file = own / "out/prewarm_export.json"
    if r.returncode or not file.is_file():
        raise ValueError(f"the program ended with {r.returncode} and gave no list: {' | '.join(re.findall(r'.*RED.*', said)[:2])[:300]}")
    return [int(p["key"], 16) for p in json.loads(file.read_bytes())["pipelines"]], said


def main() -> int:
    app = Path(sys.argv[1]).resolve() if len(sys.argv) == 2 else Path()
    try:
        have = finished(app / "Contents/Resources/graphics")
        with tempfile.TemporaryDirectory() as t:
            want, said = asked(app, Path(os.path.realpath(t)))
    except (OSError, ValueError, KeyError, struct.error, subprocess.TimeoutExpired) as e:
        print(f"FAIL numbers: could not be asked: {e}")
        return 2
    lost, extra = set(want) - set(have), set(have) - set(want)
    refused = len(re.findall(r"a compile was asked for", said))
    if lost or extra or len(have) != PIPELINES or len(set(have)) != PIPELINES or refused:
        print(f"FAIL numbers: {len(lost):,} pipelines the program asks for are not finished, {len(extra):,} finished ones it never asks for; {len(have):,} finished, {PIPELINES:,} expected; {refused} compiles asked for")
        return 1
    print(f"PASS numbers: the program asks for exactly the {len(have):,} finished pipelines")
    return 0


if __name__ == "__main__":
    sys.exit(main())
