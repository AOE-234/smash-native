"""The game's code, made ready to be part of the app's own signed program.

tools/embed_code.py <rewritten code folder> <output folder>

Writes <output>/code (the loader's tables for each module, without the code itself), <output>/embed.S (every module's code and data as sections of the program: engine/dm/ios/tools/gen_embed.py) and
<output>/link.flags, and <output>/build_src.sha256, the sums of the rewriter and its patches. The rewriter marks a few places in the SDK that it changed only to fit an iPhone's small address space (ALIAS_CUT) and that the loader puts back on a Mac as it loads; signed code
cannot be changed while it runs, so they are put back here."""
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TABLES = ('.fixups.tsv', '.gates.tsv', '.obs.tsv', '.cuts.tsv', '.changed.tsv')


def main() -> int:
    src, out = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    work, code = out / 'embed', out / 'code'
    for d in (work, code):
        shutil.rmtree(d, ignore_errors=True)
        d.mkdir(parents=True)
    for f in sorted(src.iterdir()):
        if f.name.endswith('.patched.bin'):
            (work / f.name).hardlink_to(f)
        elif f.name.endswith(TABLES) or f.name == 'nro.tsv':
            shutil.copy(f, work / f.name)
    undone = 0
    for f in sorted(work.glob('*.fixups.tsv')):
        lines = f.read_text().splitlines()
        cuts = [ln.split('\t') for ln in lines if ln.startswith('# ALIAS_CUT')]
        if not cuts:
            continue
        name = f.name.removesuffix('.fixups.tsv')
        image = work / f'{name}.patched.bin'
        data = bytearray(image.read_bytes())
        for _, at, was, cut in cuts:
            a, own, cut_to = int(at, 16), bytes.fromhex(was), bytes.fromhex(cut)
            if bytes(data[a:a + len(cut_to)]) != cut_to or len(own) != len(cut_to):
                print(f'[RED] {name}+{a:#x} does not hold {cut}')
                return 1
            data[a:a + len(own)] = own
            undone += 1
        image.unlink()
        image.write_bytes(data)
        f.write_text('\n'.join(ln for ln in lines if not ln.startswith('# ALIAS_CUT')) + '\n')
    names = [f.name.removesuffix('.patched.bin') for f in sorted(work.glob('*.patched.bin')) if not f.name.startswith('nro')]
    r = subprocess.run([sys.executable, str(ROOT / 'engine/dm/ios/tools/gen_embed.py'), str(work), str(out / 'embed.S'), *names], check=True, capture_output=True, text=True)
    (out / 'link.flags').write_text(r.stdout.strip() + '\n')
    for f in work.iterdir():
        if not f.name.endswith('.patched.bin'):
            shutil.copy(f, code / f.name)
    shutil.copy2(src / 'build_src.sha256', out / 'build_src.sha256')   # what the code was rewritten with, for tools/check_app.sh
    size = sum(f.stat().st_size for f in work.glob('*.patched.bin'))
    print(f'{len(names)} modules ({" ".join(names)}) and {len(list(work.glob("nro*.patched.bin")))} fighter modules, {size / 2**20:.0f} MB; {undone} places put back')
    return 0


if __name__ == '__main__':
    sys.exit(main())
