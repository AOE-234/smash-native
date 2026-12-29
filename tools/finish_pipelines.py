"""Every pipeline of a list, finished: compiled with its whole state for this Mac's GPU, so the app only takes it from an archive.

tools/finish_pipelines.py <list of R / C rows (.tsv or .tsv.gz)> <work folder> <output folder>

1. The player itself (DM_PSO_PREBUILD=export) says, for each row, exactly which pipeline it would ask for at a draw, and which shaders need their switches written in.
2. bake_shaders.py makes those shaders.
3. The player says it again with them, and Apple's offline compiler (metal-tt) compiles the pipelines in groups. A finished group is kept under a name made from its contents, so a stopped
   run goes on where it was and a changed list compiles only what is new.
The output folder is the app's: applegpu_*-prewarm-NN.mtl4a with .keys, baked.bin, and finished.tsv (what was asked for, what was finished, what could not be).

macOS takes finished pipelines only when they were made for its own big version: they are made for the macOS this runs on (27.0 on any 27.x), or for OSMIN=<version> in the environment.
Neither folder may lie in build/final, the set of the app in use: a new one goes beside it (docs/verify.md, "A new big macOS")."""
import json
import os
import shutil
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / 'engine/dm/gfx/tools'), str(ROOT / 'engine/dm/tools')]
import pso_offline as po  # noqa: E402

STEP1 = ROOT / 'build/step1'
HOST = ROOT / 'engine/dm/host/gen/01006A800016E000/dmhost'
IMAGE = STEP1 / 'shader/cache/b-14a987267e99.img'
OSMIN = os.environ.get('OSMIN') or po.os_min_default('macos')
GROUP = 1000
AT_ONCE = int(os.environ.get('JOBS', '5'))
LINES = 'cc1004d34152d6a1_b'   # the vertex shader the game draws lines with (Stage Builder): Metal's own lines are one pixel wide, so its pipelines are also finished in the player's way for wider ones


def export(rows: Path, out: Path, **env: str) -> dict:
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    log = out / 'export.log'
    e = dict(os.environ, DM_ROOT=str(out), DM_SAVE=str(out), DM_MSL_DIR=str(IMAGE.parent), DM_NVN_SHMAP=str(STEP1 / 'profile/01006A800016E000/shader_map.tsv'), DM_PSO_PREBUILD='export',
             DM_PSO_PREBUILD_OUT=str(out), DM_PSO_PREBUILD_DEPTH='zero', DM_PSO_MANIFEST=str(rows), DM_PSO_FINAL='1', DM_PSO_WIDE=LINES, **env)
    with log.open('w') as f:
        subprocess.run([str(HOST), str(STEP1 / 'patched_v2031616')], env=e, stdout=f, stderr=subprocess.STDOUT, check=False)
    text = log.read_text(errors='replace')
    print(*[ln.split('] ', 2)[-1] for ln in text.splitlines() if 'exported' in ln or '[RED]' in ln][:12], sep='\n', flush=True)
    return json.loads((out / 'prewarm_export.json').read_text())


def main() -> int:
    rows, work, out = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(sys.argv[3]).resolve()
    if any(p.is_relative_to(ROOT / 'build/final') for p in (work, out)):
        print('build/final holds the set of the app in use: name new folders')
        return 2
    print(f'for macOS {OSMIN}', flush=True)
    baked, pack, t0 = work / 'baked', work / 'baked.bin', time.time()
    work.mkdir(parents=True, exist_ok=True)
    out.mkdir(parents=True, exist_ok=True)
    export(rows, work / 'export-1', DM_BAKE_LIST=str(work / 'bake.tsv'))
    subprocess.run([sys.executable, str(ROOT / 'tools/bake_shaders.py'), str(work / 'bake.tsv'), str(IMAGE), str(baked), str(pack)], check=True)
    doc = export(rows, work / 'export-2', DM_BAKED=str(pack))
    for lib in doc['libraries']:
        p = baked / lib['path']
        if p.is_file():
            lib['path'] = str(p)
    left = [s for s in doc['function_descriptors'].get('specialized_function_descriptors', [])]
    if left:
        print(f'[RED] {len(left)} functions still have switches')
        return 1
    arch = 'applegpu_g17s'
    tool = po.tool_version('macos')
    maps = po.prewarm_maps(doc)
    entries = doc['pipelines']
    folder = work / arch
    folder.mkdir(exist_ok=True)
    # Groups by a pipeline's own name, not by its place in the list: one more row changes one group, not all behind it
    # The pipelines for wide lines are a group of their own, the last
    wide = [e for e in entries if json.dumps(e['desc'].get('vertex_function_descriptor', '')).rstrip('"').endswith('_wl')]
    own = {e['key'] for e in wide}
    rest = [e for e in entries if e['key'] not in own]
    n = max(1, round(len(rest) / GROUP))
    groups: list[list[dict]] = [[] for _ in range(n)]
    for e in sorted(rest, key=lambda e: e['key']):
        groups[int(e['key'], 16) * n >> 64].append(e)
    if wide:
        groups.append(sorted(wide, key=lambda e: e['key']))
        n += 1
        print(f'{len(wide)} pipelines for lines wider than a pixel')
    print(f'{len(entries)} pipelines in {n} groups, {time.time() - t0:.0f} s so far', flush=True)

    def group(i: int) -> tuple[Path, list[str]]:
        cfg = po.prewarm_batch_script(*maps, groups[i])
        key = po.prewarm_batch_key(cfg, arch, 'macos', OSMIN, tool)[:24]
        arc, failed = folder / f'{key}.mtl4a', folder / f'{key}.failed'
        if not (arc.is_file() and failed.is_file()):
            t = time.time()
            bad = po.compile_prewarm_batch(cfg, groups[i], arc, folder / f'{key}.work', arch, 'macos', OSMIN, IMAGE)
            failed.write_text(''.join(f'{at}\t{kind}\t{why}\n' for at, kind, why in bad))
            print(f'group {i + 1} of {n}: {len(groups[i])} pipelines in {time.time() - t:.0f} s, {arc.stat().st_size / 2**20:.0f} MB', flush=True)
        gone = {(int(x[0]), x[1]) for x in (ln.split('\t') for ln in failed.read_text().splitlines())}
        return arc, [e['key'] for at, e in po.prewarm_positions(groups[i]) if (at, e['kind']) not in gone]

    with ThreadPoolExecutor(AT_ONCE) as ex:
        made = list(ex.map(group, range(n)))
    if (done := sum(len(keys) for _, keys in made)) != len(entries):   # the good set stays; what is finished is kept in the work folder
        print(f'{done} of {len(entries)} pipelines finished: {out} is as it was')
        return 1
    for old in out.glob('*-prewarm-*'):
        old.unlink()
    for i, (arc, keys) in enumerate(made):
        os.link(arc, out / f'{arch}-prewarm-{i:02d}.mtl4a')
        po.update_prewarm_keys(out / f'{arch}-prewarm-{i:02d}.keys', [{'key': k} for k in keys])
    (out / 'baked.bin').unlink(missing_ok=True)
    os.link(pack, out / 'baked.bin')
    (out / 'finished.tsv').write_text(f'asked\t{len(entries)}\nfinished\t{done}\nshaders baked\t{len((work / "bake.tsv").read_text().splitlines())}\ntool\t{tool}\nmacos\t{OSMIN}\n')
    size = sum(p.stat().st_size for p in out.iterdir())
    print(f'{done} of {len(entries)} pipelines finished, {size / 2**30:.2f} GB, {time.time() - t0:.0f} s')
    return 0


if __name__ == '__main__':
    sys.exit(main())
