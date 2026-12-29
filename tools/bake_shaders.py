"""Shaders with their switches written in, so that no function is specialized on the player's Mac.

tools/bake_shaders.py <list.tsv> <shader image> <folder> <pack>

Each line of the list (DM_BAKE_LIST, engine/dm/gfx/nvn/nvn_final.inc) is a name (<digest>.<function>.<constants>) and the shader file it is made from. The shader's own Metal source is compiled
once more with those constants as plain values, into a library that holds that one function. Finished files are kept, so a stopped run goes on where it was.
The pack is one file for the app: "DMBAKED1", count, {name hash, offset, size} by hash, the libraries."""
import os
import re
import struct
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'engine/dm/gfx/tools'), str(ROOT / 'engine/dm/tools')]
import dmsh_chain  # noqa: E402
import dmsh_pch  # noqa: E402
import dmsh_side  # noqa: E402
import romfs  # noqa: E402

DECL = re.compile(r'^constant (bool|uint|int) (\w+) \[\[function_constant\((\d+)\)\]\];', re.M)
METAL = [subprocess.run(['xcrun', '-sdk', 'macosx', '-f', 'metal'], capture_output=True, text=True, check=True).stdout.strip(), *dmsh_chain.mac_metal()[4:], '-w']
METALLIB = subprocess.run(['xcrun', '-sdk', 'macosx', '-f', 'metallib'], capture_output=True, text=True, check=True).stdout.strip()


def source(image: str, file: str) -> str:
    stem = file.removesuffix('.metallib')
    base = stem[:-1] if stem.endswith('_bx') else stem
    with romfs.open(f'{image}/{base}.metal', 'rb') as f:
        msl = f.read().decode()
    if not stem.endswith('_bx'):
        return msl
    unit, info = dmsh_side.unit(msl)   # the alpha-test side library is made from the same source
    if unit is None:
        raise ValueError(f'{file}: {info}')
    return unit


def bake(msl: str, consts: str) -> str:
    want = {int(i): v for i, v in (c.split('=') for c in consts.split(','))}
    done = set()

    def put(m: re.Match) -> str:
        kind, name, index = m.group(1), m.group(2), int(m.group(3))
        if index not in want:
            return m.group(0)
        done.add(name)
        v = want[index]
        return f'constant {kind} {name} = {("true" if v[1:] != "0" else "false") if v[0] == "b" else v[1:] + ("u" if v[0] == "u" else "")};'

    out = DECL.sub(put, msl)
    for n in done:
        out = out.replace(f'is_function_constant_defined({n})', 'true')
    return out


def one(image: str, folder: Path, name: str, file: str) -> str:
    _, fn, consts = name.split('.')
    lib = folder / f'{name}.metallib'
    if lib.is_file() and lib.stat().st_size:
        return ''
    tmp = folder / 'tmp'
    msl, air, whole = tmp / f'{name}.metal', tmp / f'{name}.air', tmp / f'{name}.whole'
    try:
        msl.write_text('fragment void dm_nop() {}\n' if fn == 'dm_nop' else bake(source(image, file), consts))
        dmsh_pch.compile(METAL, str(msl), str(air))
        subprocess.run([METALLIB, str(air), '-o', str(whole)], check=True, capture_output=True)
        part = tmp / f'{name}.part'
        part.write_bytes(dmsh_side.cut(whole.read_bytes(), {fn})[1])
        os.replace(part, lib)
    except (subprocess.CalledProcessError, OSError, ValueError, IndexError, KeyError) as e:
        return f'{name}: {type(e).__name__} {str(e)[:200]}'
    finally:
        for p in (msl, air, whole):
            p.unlink(missing_ok=True)
    return ''


def fnv(s: str) -> int:
    h = 0xCBF29CE484222325
    for c in s.encode():
        h = (h ^ c) * 0x100000001B3 & 0xFFFFFFFFFFFFFFFF
    return h


def pack(folder: Path, names: list[str], out: Path) -> None:
    ents = sorted((fnv(n), n) for n in names)
    assert len({h for h, _ in ents}) == len(ents), 'two names with one hash'
    at = (16 + 24 * len(ents) + 16383) // 16384 * 16384
    head, body = [struct.pack('<8sQ', b'DMBAKED1', len(ents))], []
    for h, n in ents:
        size = (folder / f'{n}.metallib').stat().st_size
        head.append(struct.pack('<3Q', h, at, size))
        body.append((at, n))
        at = (at + size + 255) // 256 * 256
    part = out.with_suffix('.part')
    with open(part, 'wb') as f:
        f.write(b''.join(head))
        for o, n in body:
            f.seek(o)
            f.write((folder / f'{n}.metallib').read_bytes())
    os.replace(part, out)


def main() -> int:
    lst, image, folder, out = sys.argv[1], sys.argv[2], Path(sys.argv[3]), Path(sys.argv[4])
    (folder / 'tmp').mkdir(parents=True, exist_ok=True)
    rows = [ln.split('\t') for ln in dict.fromkeys(Path(lst).read_text().splitlines()) if ln.count('\t') == 1]
    bad = []
    with ThreadPoolExecutor(int(os.environ.get('JOBS', (os.cpu_count() or 8) - 2))) as ex:
        for i, why in enumerate(ex.map(lambda r: one(image, folder, *r), rows), 1):
            if why:
                bad.append(why)
            if not i % 1000:
                print(f'{i} of {len(rows)}', flush=True)
    for b in bad[:20]:
        print('[RED]', b)
    names = [n for n in (r[0] for r in rows) if (folder / f'{n}.metallib').is_file()]
    pack(folder, names, out)
    print(f'{len(names)} of {len(rows)} shaders baked, {out.stat().st_size / 2**20:.0f} MB')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
