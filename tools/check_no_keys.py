"""tools/check_no_keys.py [<file or folder> ...] [--git <repository> [--not <commit>] ...]: does anything hold one of the console keys? The keys are read in place and never printed, nor is any text that holds one:
only counts, file names and the first 12 digits of a Git object are.
Forms: hex digits in a row, also as two-byte text; hex pairs with marks between ("12:34", "0x12, 0x34", "\\x12"); base64 at each of its three positions, also in the spelling for web addresses; the raw bytes in
a small file. Files of any size are read whole, in pieces and by several processes at once. gzip, zip, xz, bzip2 and zstd (.venv/bin/python has it) are unpacked, also inside one another or in a tar, and the notes in a PNG.
Also base64 of a longer text that holds a key, and the names of files and folders (a name that holds one is not printed).
--git: every object that any branch, tag, snapshot or the reflog leads to, deleted files too; --not: without what that commit already had.
It does not see: a key cut in two, encrypted, in the pixels of a picture, in base64 broken by a line end inside the key, or in base64 of something packed; and it knows only the keys of prod.keys, not a game's own title key.
Exit code: 0 no file holds one; 1 at least one does; 2 not checked: a path or the keys are missing, there was no file, or a file or folder could not be read to its end. The last line names what was not looked into."""
import base64
import bz2
import contextlib
import gzip
import io
import lzma
import os
import re
import struct
import subprocess
import sys
import tarfile
import zipfile
import zlib
from collections import Counter
from collections.abc import Iterable
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path
from typing import IO, Any, NamedTuple, cast

try:
    import zstandard
except ImportError:
    zstandard = None

KEYS = Path.home() / '.switch/prod.keys'
PIECE = 64 << 20
SMALL = 4 << 20
MOST = 1 << 30   # unpacked, for one file
WIDE = re.compile(rb'(?:[0-9a-fA-F]\0){31,}[0-9a-fA-F]')   # (with the high byte first the last digit has no zero after it)
PAIRS = re.compile(rb'[0-9a-fA-F]{2}(?:[\s:,;\\x-]{1,4}(?:0x)?[0-9a-fA-F]{2}){15,}')
PACKED = {b'\x1f\x8b': 'gz', b'PK\3\4': 'zip', b'\xfd7zXZ\0': 'xz', b'BZh': 'bz2', b'\x28\xb5\x2f\xfd': 'zst', b'\x89PNG': 'png'}
UNKNOWN = {b'7z\xbc\xaf': '7z', b'Rar!': 'rar', b'\x04\x22\x4d\x18': 'lz4', b'xar!': 'xar', b'bvx': 'lzfse', b'AA01': 'Apple Archive', b'%PDF': 'PDF (its packed parts)'}
BLOCK = 1 << 16
HEAD = 512   # enough to know what a file is (a tar says it at place 257)
IS_HEX = bytes(104 if chr(i) in '0123456789abcdefABCDEF' else 122 if i == 0 else 46 for i in range(256))   # h, z for a zero byte, a point for the rest
TO_B64 = bytes.maketrans(b'-_', b'+/')
IS_B64 = bytes(98 if re.match(rb'[A-Za-z0-9+/_-]', bytes([i])) else 46 for i in range(256))
MARKS = b' \t\r\n\v\f:,;\\x-'
STEP, PART = 10, 11   # of a run of base64 letters every 10th place is looked up, 11 letters each: a key's own letters are 20 or more, so one of these lies inside them


class Looked(NamedTuple):
    vals: frozenset[str]   # the keys, 32 hex digits or more each
    sizes: tuple[int, ...]
    parts: frozenset[str]   # 16 digits in a row from each of a key's first 16 places: wherever a key lies, one of them starts at a multiple of 16
    raw: tuple[bytes, ...]
    b64: tuple[bytes, ...]
    b64_parts: frozenset[bytes]
    before: int   # so much of the piece before is read again, so that a key on the seam is seen


looked: Looked


class TooMuch(Exception):
    pass


def b64_forms(raw: bytes) -> set[bytes]:   # the letters that depend on the key alone, for each of the three places it can start at
    out = set()
    for lead in range(3):
        n = lead + len(raw)
        out.add(base64.b64encode(b'\0' * lead + raw)[-(-lead * 8 // 6):n * 8 // 6])
    return out


def begin(vals: frozenset[str]) -> None:   # once in every process (the keys come through a pipe, not on a command line)
    global looked
    sizes = tuple({len(v) for v in vals})
    raw = tuple(bytes.fromhex(v) for v in vals if len(v) % 2 == 0)
    b64 = tuple(f for r in raw for f in b64_forms(r))
    looked = Looked(vals, sizes, frozenset(v[i:i + 16] for v in vals for i in range(16)), raw, b64, frozenset(f[i:i + PART] for f in b64 for i in range(STEP)), max(1024, *(4 * s for s in sizes)))


def in_hex(run: bytes) -> bool:
    t = run.lower().decode()
    return any(t[j:j + 16] in looked.parts for j in range(0, len(t) - 15, 16)) and any(t[i:i + k] in looked.vals for k in looked.sizes for i in range(len(t) - k + 1))


def runs(kinds: bytes, one: bytes, least: int) -> Iterable[tuple[int, int]]:   # where `least` or more of the same kind of byte stand in a row
    at, other = 0, re.compile(b'[^' + one + b']')
    while (at := kinds.find(one * least, at)) >= 0:
        m = other.search(kinds, at)
        end = m.start() if m else len(kinds)
        yield at, end
        at = end


def holds(data: bytes, small: bool) -> bool:   # as raw bytes in files small enough to be logs or settings (keys written raw into a 16 GB game image are not what a log leak is)
    if small and any(r in data for r in looked.raw): return True
    kinds = data.translate(IS_HEX)   # (first the kinds of bytes, then the bytes themselves where they could be a key: as fast as one plain search over everything)
    if any(in_hex(data[a:b]) for a, b in runs(kinds, b'h', 32)): return True
    if b'hz' * 31 + b'h' in kinds and any(in_hex(m[0][::2]) for m in WIDE.finditer(data)): return True
    for at in range(0, len(data), BLOCK):
        d = data[at:at + BLOCK + looked.before]
        if b'h' * 32 in d.translate(IS_HEX, MARKS) and any(in_hex(re.sub(rb'[^0-9a-fA-F]', b'', m[0].replace(b'0x', b''))) for m in PAIRS.finditer(d)): return True
    for a, b in runs(data.translate(IS_B64), b'b', 20):
        t = data[a:b].translate(TO_B64)
        if any(t[j:j + PART] in looked.b64_parts for j in range(0, len(t) - PART + 1, STEP)) and any(f in t for f in looked.b64): return True
        for lead in range(4 if len(t) >= 43 else 0):   # (32 digits are 43 letters)
            d = base64.b64decode(t[lead:lead + (len(t) - lead) // 4 * 4])
            if any(in_hex(d[x:y]) for x, y in runs(d.translate(IS_HEX), b'h', 32)): return True
    return False


def kind(head: bytes) -> str:
    return next((k for m, k in PACKED.items() if head.startswith(m)), 'tar' if head[257:262] == b'ustar' else '')


def unknown(head: bytes) -> str:
    return next((k for m, k in UNKNOWN.items() if head.startswith(m)), 'zstd, as this Python has no zstandard' if kind(head) == 'zst' and not zstandard else '')


def notes(png: bytes) -> bytes:   # the packed texts of a PNG
    out, at = b'', 8
    while at + 8 <= len(png):
        size, name = struct.unpack('>I4s', png[at:at + 8])
        body = png[at + 8:at + 8 + size]
        if name in (b'zTXt', b'iTXt', b'iCCP'):
            for m in re.finditer(rb'\x78[\x01\x5e\x9c\xda]', body):
                with contextlib.suppress(zlib.error):
                    out += zlib.decompressobj().decompress(body[m.start():], SMALL) + b'\n'
        at += 12 + size
    return out


def scan(src: IO[bytes], size: int, left: list[int], depth: int = 0) -> tuple[bool, set[str]]:
    """A whole stream, unpacked as deep as it goes: does it hold a key; what in it was not looked into. left: how many bytes may still be unpacked"""
    head = src.read(PIECE)
    k, other = kind(head), unknown(head)
    names = {other} if other else set()
    if k in ('gz', 'xz', 'bz2', 'zst', 'zip') and not other:
        if depth == 3: return False, {'packed more than three times'}
        whole = src if depth == 0 else io.BytesIO(head + src.read(PIECE))   # (a packed file inside another one, held in memory: up to twice a piece)
        if depth and src.read(1): return False, {'a packed file of over 128 MB inside another'}
        whole.seek(0)
        if k == 'zip':
            with zipfile.ZipFile(whole) as z:
                for i in z.infolist():
                    if holds(i.filename.encode(), True): return True, names
                    if i.flag_bits & 1:
                        names.add('a locked zip')
                        continue
                    with z.open(i) as f:
                        hit, more = scan(f, i.file_size, left, depth + 1)
                    names |= more
                    if hit: return True, names
            return False, names
        opened: Any = {'gz': gzip.open, 'xz': lzma.open, 'bz2': bz2.open}[k](whole, 'rb') if k != 'zst' else cast('Any', zstandard).ZstdDecompressor().stream_reader(whole, read_across_frames=True)
        hit, more = scan(opened, SMALL if depth else size, left, depth + 1)
        return hit, names | more
    if k == 'png' and holds(notes(head), True): return True, names
    tail, piece = b'', head
    while piece:
        if depth:
            left[0] -= len(piece)
            if left[0] < 0: raise TooMuch
        if holds(tail + piece, size < SMALL): return True, names
        tail = (tail + piece)[-looked.before:]
        piece = src.read(PIECE)
    if k == 'tar':   # all of it was looked through above; what is packed in there is unpacked now
        if not src.seekable(): return False, names | {'packed files of a tar inside zstd'}
        src.seek(0)
        with tarfile.open(fileobj=src, mode='r:') as t:
            for m in t:
                f = t.extractfile(m) if m.isfile() else None
                if f is None or not kind(f.read(HEAD)): continue
                f.seek(0)
                hit, more = scan(f, m.size, left, max(depth, 1))
                names |= more
                if hit: return True, names
    return False, names


Found = tuple[list[str], dict[str, str], Counter[str]]   # what holds a key; what could not be read, and why; what was not looked into
ERRORS = (OSError, EOFError, ValueError, RuntimeError, NotImplementedError, zlib.error, lzma.LZMAError, zipfile.BadZipFile, tarfile.TarError, TooMuch, *((zstandard.ZstdError,) if zstandard else ()))


def reason(e: BaseException) -> str:   # never the message of an error: it could quote what was read
    return f'more than {MOST >> 30} GB unpacked' if isinstance(e, TooMuch) else f'{type(e).__name__}{": " + e.strerror if isinstance(e, OSError) and e.strerror else ""}'


def look(job: tuple[Path, int, int]) -> Found:   # <file, from, size>
    f, at, size = job
    if at == 0 and holds(str(f).encode(errors='surrogateescape'), True): return [str(f)], {}, Counter()
    try:
        with f.open('rb') as src:
            head = src.read(HEAD)
            if (kind(head) and at == 0) or size <= PIECE:
                src.seek(0)
                hit, names = scan(src, size, [MOST])
                return [str(f)] if hit else [], {}, Counter(names)
            src.seek(max(0, at - looked.before))
            want = min(size, at + PIECE) - max(0, at - looked.before)
            data = src.read(want)
            if len(data) != want: return [], {str(f): 'it became shorter while it was read'}, Counter()
            return [str(f)] if holds(data, size < SMALL) else [], {}, Counter({unknown(head)} if at == 0 and unknown(head) else ())
    except ERRORS as e:
        return [], {str(f): reason(e)}, Counter()


def look_git(job: tuple[str, list[tuple[str, str]]]) -> Found:   # <repository, its objects with their paths>: contents come through a pipe, nothing is unpacked onto the disk
    repo, objects = job
    hits, unread, names = [], {}, Counter()
    with subprocess.Popen(['git', '-C', repo, 'cat-file', '--batch'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL) as p:
        assert p.stdin and p.stdout
        for oid, path in objects:
            what = f'{repo}: {path or "(a commit or a folder)"} ({oid[:12]})'
            try:
                p.stdin.write(oid.encode() + b'\n')
                p.stdin.flush()
                line = p.stdout.readline().split()
                size = int(line[2])
                data = p.stdout.read(size)
                p.stdout.read(1)
                if len(data) != size: raise EOFError
            except (OSError, EOFError, ValueError, IndexError):
                unread[what] = 'Git does not hand it out'
                break
            try:
                hit, more = scan(io.BytesIO(data), size, [MOST])
                hit = hit or holds(path.encode(), True)
                names.update(more)
                if hit: hits.append(what)
            except ERRORS as e:
                unread[what] = reason(e)
        p.stdin.close()
    return hits, unread, names


def shown(name: str) -> str:   # a name can be the key itself
    def bad(p: object) -> bool:
        return holds(str(p).encode(errors='surrogateescape'), True)

    return name if not bad(name) else next((f'{p}/ (the name of something in there is one)' for p in Path(name).parents if not bad(p)), '(not shown)')


def work(job: Any) -> Found:
    return look_git(job) if isinstance(job[0], str) else look(job)


def walk(top: Path, unread: dict[str, str], names: Counter[str]) -> Iterable[Path]:
    def shut(e: OSError) -> None:
        unread[str(e.filename)] = reason(e)

    for d, folders, files in os.walk(top, onerror=shut):
        folders.sort()
        for n in [x for x in folders if (Path(d) / x).is_symlink()]: names['links'] += 1
        if '.git' in folders:
            folders.remove('.git')
            names['Git histories (--git looks into them)'] += 1
        for n in sorted(files):
            p = Path(d) / n
            if p.is_symlink(): names['links'] += 1
            elif p.is_file(): yield p
            elif not p.exists(): unread[str(p)] = 'gone, or not to be reached'
            else: names['pipes and the like'] += 1


def main() -> int:
    args, paths, repos = sys.argv[1:], [], []
    while args:
        a = args.pop(0)
        if a == '--git' and args: repos.append([args.pop(0)])
        elif a == '--not' and args and repos: repos[-1].append(args.pop(0))
        elif a.startswith('-'): paths = repos = []; break
        else: paths.append(a)
    if not paths and not repos:
        print('usage: tools/check_no_keys.py [<file or folder> ...] [--git <repository> [--not <commit>] ...]', file=sys.stderr)
        return 2
    if not KEYS.is_file():
        print(f'ERROR: keys file not found: {KEYS}', file=sys.stderr)
        return 2
    vals = set()
    for line in KEYS.read_text(errors='replace').splitlines():
        m = re.match(r'\s*\w+\s*=\s*([0-9a-fA-F]{32,})\s*$', line)
        if m and len(set(m[1].lower())) > 4: vals.add(m[1].lower())
    if not vals:
        print('ERROR: 0 keys parsed from keys file', file=sys.stderr)
        return 2
    files: list[Path] = []
    unread: dict[str, str] = {}
    names: Counter[str] = Counter()
    jobs: list[Any] = []
    for a in paths:
        p = Path(a)
        if not p.exists():
            print(f'ERROR: path does not exist: {a}', file=sys.stderr)
            return 2
        files += [p] if p.is_file() else walk(p, unread, names)
    for f in files:
        try:
            size = f.stat().st_size
            with f.open('rb') as src:
                whole = kind(src.read(HEAD)) and size > PIECE   # (what is packed is unpacked from its beginning by one process)
            jobs += [(f, at, size) for at in (range(0, size, PIECE) if size and not whole else (0,))]
        except OSError as e:
            unread[str(f)] = reason(e)
    objects = 0
    for repo, *no in repos:
        r = subprocess.run(['git', '-C', repo, 'rev-list', '--objects', '--all', '--reflog', *(x for n in no for x in ('--not', n))], check=False, capture_output=True, text=True)
        have = [(ln[:40], ln[41:]) for ln in r.stdout.splitlines()]
        if r.returncode or not have:
            print(f'ERROR: no Git history to look into: {repo}', file=sys.stderr)
            return 2
        objects += len(have)
        jobs += [(repo, have[i::max(1, len(have) // 500)]) for i in range(max(1, len(have) // 500))]
    if not jobs:
        print('ERROR: 0 files scanned', file=sys.stderr)
        return 2
    with ProcessPoolExecutor(min(12, os.cpu_count() or 1, len(jobs)), initializer=begin, initargs=(frozenset(vals),)) as pool:
        found = list(pool.map(work, jobs, chunksize=max(1, min(16, len(jobs) // 200))))
    hit = dict.fromkeys(h for hits, _, _ in found for h in hits)
    for _, bad, more in found:
        unread |= bad
        names.update(more)
    begin(frozenset(vals))
    for h in hit: print(f'HOLDS A KEY: {shown(h)}')
    for f, why in unread.items(): print(f'ERROR: not read to its end: {shown(f)}: {why}', file=sys.stderr)
    print(f'{len(vals)} keys looked for in {len(files)} files' + (f' and {objects} Git objects' if repos else '') + f': {len(hit)} hold one' + (f'; {len(unread)} NOT READ' if unread else '')
          + (f'; not looked into: {", ".join(f"{n} {k}" for k, n in sorted(names.items()))}' if names else ''))
    return 1 if hit else 2 if unread else 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except Exception as e:  # noqa: BLE001  (an error that nobody thought of would end with 1, which means "holds a key", and might quote one)
        print(f'NOT CHECKED: {type(e).__name__}', file=sys.stderr)
        sys.exit(2)
