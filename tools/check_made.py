"""Whether the parts of the app that are made once are whole (exit code 1: not)

  check_made.py code <rewritten code> <embedded code> <the game's RomFS.img>
                                                           the 101 modules: each fits its own tables, the numbers of what was rewritten are the known ones, and the 98 fighters and stages are
                                                           those the game itself registers (one that is not found while unpacking is dropped without a word)
  check_made.py pipelines <folder>                         each archive holds as many pipelines as the list beside it names
  check_made.py shaders <library> <shader map>             every shader of the map is there with its description, and none else; and they were made by the locked files as they are now (FILES in dmsh_chain.py: even a changed comment
                                                           there means all 35,012 shaders and 81,790 pipelines again)
  check_made.py every-shader <library> <shader map>        the same, and every description is read: none lost a part, none carries a warning of the translator
  check_made.py texts <store> [<older store>]              the shaders' Metal texts (cas-<version>.db beside the library), letter for letter the known ones; with an older store it says which differ. For the
                                                           day the shaders are made again (macOS 28): the translator is the same program, so its texts have to be the same
The numbers are written down here on purpose: after a rewriting that changes them, look at why, then change them here."""

import hashlib
import json
import mmap
import re
import sqlite3
import struct
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "engine/dm/tools"))
import romfs  # type: ignore

sys.path.insert(0, str(ROOT / "engine/dm/gfx/tools"))
import dmsh_chain  # type: ignore

FIGHTERS, SHADERS, ARCHIVES, PIPELINES = 98, 35012, 83, 81790
DRIVER = 49  # shaders that read the driver's own data; the builder's check of what they read sees pixel shaders only, and these are 41 compute and 8 vertex ones
NOTE = "not in the answer table, queries use defaults"  # the one remark a finished shader may carry (34,958 do); any other is something the translator could not do
TEXTS = (35018, "79cd13581e29a48b")  # the Metal texts of 27 Dec 2026: how many, and the sum over all their sums
CALL = 0xD63F03C0  # blr x30: the call into the player; in the added code it stands before every gate's return address and nowhere else
CODE = {  # rows of each kind, and the length of the added code
    "main": {"x18": 157116, "T": 163, "S": 9, "W": 2, "cuts": 66, "put back": 11, "gates": 12, "obs": 3, "added": 6306064},
    "sdk": {"x18": 11211, "S": 11, "W": 5, "tpidrro_r": 56, "tpidr_r": 2, "tpidr_w": 3, "ctr": 4, "svc": 61, "cntpct": 32, "cuts": 15, "put back": 10, "gates": 109, "obs": 5, "added": 456436},
    "subsdk0": {"x18": 10639, "T": 1, "S": 13, "gates": 13, "added": 427456},
}


def rows(p: Path) -> list[list[str]]:
    return [ln.split("\t") for ln in p.read_text().splitlines() if ln and not ln.startswith("#")]


def module(src: Path, embed: Path, m: str) -> list[str]:
    head, back = {}, {}
    for f in (ln[2:].split("\t") for ln in (src / f"{m}.fixups.tsv").read_text().splitlines() if ln.startswith("# ")):
        if f[0] == "ALIAS_CUT":
            back[int(f[1], 16)] = bytes.fromhex(f[2])
        else:
            head[f[0]] = f[1]
    b, bad = (src / f"{m}.patched.bin").read_bytes(), []
    patch = int(head["PATCH_OFF"], 16)
    at = int(head["FILE_IMAGE_LEN"], 16) if patch < 0 else patch
    added = len(b) - at
    if added < 0:
        return [f"{m}: the file is shorter than its own tables say"]
    n = Counter({"added": added, "put back": len(back)})
    for a, kind, *_ in rows(src / f"{m}.sites.tsv"):
        n[kind] += 1
        w = struct.unpack_from("<I", b, int(a, 16))[0]
        if w >> 26 == 5 and kind not in "SW":  # a jump: it has to lead into the added code, to something
            to = int(a, 16) + 4 * (((w & 0x3FFFFFF) ^ 0x2000000) - 0x2000000) - patch
            if not 0 <= to <= added - 4 or not any(b[at + to : at + to + 4]):
                bad.append(f"{m}+{a} leads nowhere")
    for a, _, new, *_ in rows(src / f"{m}.cuts.tsv"):
        n["cuts"] += 1
        if b[int(a, 16) : int(a, 16) + len(new) // 2] != bytes.fromhex(new):
            bad.append(f"{m}+{a} does not hold its cut")
    gates = {int(r[0], 16) - patch for r in rows(src / f"{m}.gates.tsv")}
    n["gates"], n["obs"] = len(gates), len(rows(src / f"{m}.obs.tsv"))
    calls = {4 * i + 4 for i, (w,) in enumerate(struct.iter_unpack("<I", b[at : at + added // 4 * 4])) if w == CALL}
    if calls != gates:
        bad.append(f"{m}: its table of gates is not that of this code ({len(calls ^ gates)} differ)")
    want = Counter(CODE.get(m, {}))
    bad += [f"{m}: {k} {n[k]}, not {want[k]}" for k in sorted(n.keys() | want.keys()) if n[k] != want[k]]
    mine, theirs = src / f"{m}.patched.bin", embed / f"{m}.patched.bin"
    if not theirs.is_file():
        bad.append(f"{m} is not in the embedded code")
    elif not mine.samefile(theirs):
        own = bytearray(b)
        for a, was in back.items():
            own[a : a + len(was)] = was
        if own != theirs.read_bytes():
            bad.append(f"{m}: the embedded code is not this one")
    return bad


def registered(game: Path) -> set[str]:
    """The sums of the modules the game's newest release loads: the last list in .nrr (cross2_130004.nrr)."""
    img = romfs.Image(game)
    lists = {(n.decode() if isinstance(n, bytes) else n): k for n, k in img.children(img.find(".nrr"))}
    at, size = img.entry(lists[max(lists)])[:2]
    with game.open("rb") as f:
        f.seek(at)
        b = f.read(size)
    first, count = struct.unpack_from("<2I", b, 0x340)
    return {b[first + 32 * i : first + 32 * i + 32].hex() for i in range(count)} if b[:4] == b"NRR0" else set()


def code(src: Path, embed: Path, game: Path) -> str:
    table = rows(src / "nro.tsv")
    fighters = {r[0] for r in table}
    there = {p.name.removesuffix(".patched.bin") for p in src.glob("*.patched.bin")}
    bad = [] if len(fighters) == FIGHTERS and there == fighters | CODE.keys() else [f"{len(there)} modules, {len(fighters)} fighters in nro.tsv"]
    if wrong := registered(game) ^ {r[1] for r in table}:
        bad.append(f"{len(wrong)} modules that only the game or only nro.tsv names")
    for m in sorted(there):
        bad += module(src, embed, m)
    if bad:
        raise ValueError(f"{len(bad)} wrong: {'; '.join(bad[:4])}")
    return f"{len(there)} modules, each as its tables say, with the known numbers; the 98 fighters and stages are the ones the game registers"


def pipelines(folder: Path) -> str:
    total, bad = 0, []
    arcs = sorted(folder.glob("*.mtl4a"))
    for p in arcs:
        with p.open("rb") as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as b:
            magic, _, _, _, count = struct.unpack_from("<5I", b, 0)
            at, held = 32, 0
            for _ in range(count if magic == 0xFEEDFACF else 0):
                kind, size = struct.unpack_from("<2I", b, at)
                if kind == 0x31 and b[at + 8 : at + 24].rstrip(b"\0") == b"AIR_PIPELINE":
                    held += struct.unpack_from("<2Q", b, struct.unpack_from("<Q", b, at + 24)[0])[1]
                at += size
        named = struct.unpack_from("<I", p.with_suffix(".keys").read_bytes(), 12)[0]
        total += held
        if held != named:
            bad.append(f"{p.name} holds {held}, its list names {named}")
    if bad or len(arcs) != ARCHIVES or total != PIPELINES:
        raise ValueError(f"{total} pipelines in {len(arcs)} archives, not {PIPELINES} in {ARCHIVES}; {'; '.join(bad[:4])}")
    return f"{total:,} are really in the {len(arcs)} archives, as many in each as its list names"


def shaders(image: Path, table: Path, every: bool) -> str:
    img = romfs.Image(image)
    files = {(n.decode() if isinstance(n, bytes) else n): img.entry(k)[:2] for n, k in img.children(0)}
    kinds = {r[3]: r[2] for r in rows(table)[1:]}
    libs, texts = ({n[:16] for n in files if n[16:] == s} for s in ("_b.metallib", "_b.json"))
    if len(kinds) != SHADERS or libs != kinds.keys() or texts != kinds.keys():
        raise ValueError(f"the map names {len(kinds)}, the library holds {len(libs)} with {len(texts)} descriptions, not {SHADERS} of each")
    if not (lines := re.search(r"^LINES = '([0-9a-f]{16})_b'", (ROOT / "tools/finish_pipelines.py").read_text(), re.MULTILINE)):  # the one vertex shader whose stand-in (_bp) the app keeps (tools/same_shaders.py)
        raise ValueError("tools/finish_pipelines.py does not name the shader of the thick lines (LINES)")
    if f'#define LINES_SHADER "{lines[1]}_b"\n' not in (ROOT / "engine/dm/gfx/nvn/nvn_mtl.m").read_text():
        raise ValueError(f"the player asks for another stand-in than the one that is packed, {lines[1]} (LINES_SHADER in nvn_mtl.m)")
    now = dmsh_chain.version()
    if not every:
        kinds = dict(list(kinds.items())[:1])  # one description says which version made it
    said: Counter[str] = Counter()
    stage, bad, made, driver = {"vs": "vertex", "ps": "pixel", "cs": "compute", "gs": "geometry"}, [], set(), 0
    with image.open("rb") as f:
        for key, kind in kinds.items():
            f.seek(files[f"{key}_b.json"][0])
            d = json.loads(f.read(files[f"{key}_b.json"][1]))
            said.update(n for n in d["notes"] if n != NOTE)
            made.add((d["chain"], d["chain_compiler"]))
            driver += any("drv" in str(b.get("kind")) for b in d["bindings"])
            want = [s for s, has in (("_bp", key == lines[1]), ("_bd", d.get("bias_depth")), ("_bx", d.get("entry_u_side")), ("_bf", d.get("fetch")), ("_bv", d.get("vin"))) if has]
            if stage.get(d["stage"]) != kind or d.get("entries_lost") or d["drv_unfillable"] or any(f"{key}{s}.metallib" not in files for s in want):
                bad.append(key)
    if other := {v for v, _ in made} - {now}:
        raise ValueError(f"the shaders are of version {', '.join(sorted(other))}, and the locked files are {now} now: one of them was changed (FILES in dmsh_chain.py)")
    if not every:
        return f"{len(libs):,} of {SHADERS:,}, each with its description, made by the locked files as they are now ({now})"
    if bad or len(made) != 1 or driver != DRIVER:
        raise ValueError(f"{len(bad)} wrong ({', '.join(bad[:4])}), made by {len(made)} compilers or versions, {driver} read the driver's data, not {DRIVER}")
    if said:
        raise ValueError(f"{said.total()} remarks of the translator that a finished shader must not carry: {'; '.join(n[:100] for n, _ in said.most_common(3))}")
    return f"{len(libs):,} of {SHADERS:,}, every description read, none with a warning, each extra library there, all made by one version ({next(iter(made))[0]})"


def texts(store: Path, old: Path | None = None) -> str:
    def read(p: Path) -> dict[str, str]:
        if (wal := Path(f"{p}-wal")).exists() and wal.stat().st_size:
            raise ValueError(f"{p.name} is still being written")
        db = sqlite3.connect(f"{p.resolve().as_uri()}?mode=ro&immutable=1", uri=True)
        q = "SELECT e.name, b.hash FROM entry e JOIN blob b ON b.id = e.blob WHERE e.name LIKE 'shader/%/mac/%.metal'"
        got = sorted((n.rsplit("/", 1)[1], h.hex()) for n, h in db.execute(q))
        db.close()
        if len(got) != len(dict(got)):
            raise ValueError(f"{p.name} holds two texts of one name")
        return dict(got)

    new = read(store)
    seen = (len(new), hashlib.sha256("".join(f"{n} {h}\n" for n, h in new.items()).encode()).hexdigest()[:16])
    if seen != TEXTS:
        was = read(old) if old else {}
        other = sorted(n for n in new.keys() | was.keys() if new.get(n) != was.get(n)) if old else []
        raise ValueError(f"{seen[0]} texts ({seen[1]}), not the known {TEXTS[0]} ({TEXTS[1]}){f'; {len(other)} differ from the old ones: ' + ', '.join(other[:8]) if old else ''}")
    return f"{seen[0]:,} shader texts, letter for letter the known ones"


def main() -> int:
    what, *rest = sys.argv[1:] or [""]
    checks = {"code": (code, (3,)), "pipelines": (pipelines, (1,)), "shaders": (lambda i, t: shaders(i, t, False), (2,)), "every-shader": (lambda i, t: shaders(i, t, True), (2,)), "texts": (texts, (1, 2))}
    if what not in checks or len(rest) not in checks[what][1]:
        print(__doc__)
        return 2
    try:
        print(f"PASS made {what}: {checks[what][0](*map(Path, rest))}")
    except (OSError, ValueError, KeyError, IndexError, struct.error, sqlite3.Error) as e:  # one that cannot be judged has failed
        print(f"FAIL made {what}: {e if isinstance(e, ValueError) else f'{type(e).__name__}: {e}'}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
