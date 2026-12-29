#!/usr/bin/env python3
"""Does check_no_keys.py find a key in every form it names, and never print one? test_no_keys.py [<tools folder>] -> exit 1 when it does not. Only with a key invented here; the real ones are never opened.
Everything lies in a temporary folder. tools/test_guards.sh calls it; some seconds."""

import base64
import bz2
import gzip
import hashlib
import io
import lzma
import os
import random
import subprocess
import sys
import tarfile
import tempfile
import zipfile
import zlib
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

HERE = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).parent).resolve()
RAW = hashlib.sha256(b"an invented key, for this test alone").digest()[:16]
KEY = RAW.hex()
ASK = "import sys; sys.path.insert(0, sys.argv[1]); import check_no_keys as c; from pathlib import Path; c.KEYS = Path(sys.argv[2]); sys.argv = ['c', *sys.argv[3:]]\nif __name__ == '__main__': sys.exit(c.main())"


def tarred(data: bytes, name: str = "inside") -> bytes:
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w") as t:
        i = tarfile.TarInfo(name)
        i.size = len(data)
        t.addfile(i, io.BytesIO(data))
    return out.getvalue()


def zipped(data: bytes, name: str = "inside.txt") -> bytes:
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr(name, data)
    return out.getvalue()


def png(note: bytes) -> bytes:
    def chunk(name: bytes, body: bytes) -> bytes:
        return len(body).to_bytes(4, "big") + name + body + zlib.crc32(name + body).to_bytes(4, "big")

    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", bytes(13)) + chunk(b"zTXt", b"note\0\0" + zlib.compress(note)) + chunk(b"IEND", b"")


def main() -> int:
    bad: list[str] = []
    text = b"some words\nkey = " + KEY.encode() + b"\nmore words\n"
    pairs = [KEY[i : i + 2] for i in range(0, 32, 2)]
    forms = {
        "plain": text,
        "capitals": text.upper(),
        "raw": b"\1\2\3" + RAW + b"\4",
        "with colons": ":".join(pairs).encode(),
        "as in C": ", ".join("0x" + p.upper() for p in pairs).encode(),
        "with backslashes": "".join("\\x" + p for p in pairs).encode(),
        "two-byte text": text.decode().encode("utf-16-le"),
        "two-byte text with the high byte first, to the end of the file": f"key = {KEY}".encode("utf-16-be"),
        "base64 of a whole text": b"data:" + base64.b64encode(text),
        "gzip in a tar": tarred(gzip.compress(text)),
        "gzip in a tar in a gzip": gzip.compress(tarred(gzip.compress(text))),
        "the name of a file in a zip": zipped(b"nothing", KEY),
        "the name of a file in a tar": tarred(b"nothing", KEY),
        **{f"base64, place {n}": b"token " + base64.b64encode(b"\xfb" * n + RAW + b"\xff" * 5) for n in range(3)},
        "base64 for the web": base64.urlsafe_b64encode(b"\xfb\xef" + RAW + b"\xfb"),
        "gzip": gzip.compress(text),
        "zip": zipped(text),
        "xz": lzma.compress(text),
        "bzip2": bz2.compress(text),
        "gzip in a zip": zipped(gzip.compress(text)),
        "a note in a PNG": png(text),
        "on the seam of two pieces": b"x" * ((64 << 20) - 17) + b" " + KEY.encode() + b" " + b"x" * 5000,
    }
    noise = random.Random(7).randbytes(2 << 20)
    clean = {"noise": noise, "noise as base64": base64.b64encode(noise), "noise as hex": noise.hex().encode(), "noise in pairs": noise[:300000].hex(" ").encode(), "zip": zipped(noise), "tar": tarred(zipped(noise))}
    with tempfile.TemporaryDirectory() as t, ThreadPoolExecutor(6) as pool:
        top = Path(t)
        (top / "keys").write_text(f"header_key = {KEY}\nweak = {'0' * 32}\n")

        def ask(*args: object) -> tuple[int, str]:
            p = subprocess.run([sys.executable, "-c", ASK, str(HERE), str(top / "keys"), *map(str, args)], check=False, capture_output=True, text=True, timeout=120)
            return p.returncode, p.stdout + p.stderr

        def file(name: str, data: bytes) -> Path:
            d = top / name.replace(" ", "-").replace(",", "")
            d.mkdir()
            (d / "file").write_bytes(data)
            return d

        repo = top / "repo"
        repo.mkdir()

        def git(*args: str) -> str:
            return subprocess.run(["git", "-C", str(repo), "-c", "user.name=t", "-c", "user.email=t@t", *args], check=True, capture_output=True, text=True).stdout.strip()

        git("init", "-q")
        for n, data in (("a.txt", b"nothing"), ("deleted.txt", text), ("b.txt.gz", gzip.compress(text))):
            (repo / n).write_bytes(data)
            git("add", n)
            git("commit", "-qm", n)
        git("rm", "-q", "deleted.txt", "b.txt.gz")
        git("commit", "-qm", "gone")
        last = git("rev-parse", "HEAD")
        (repo / "c.txt").write_bytes(b"later")
        git("add", "c.txt")
        git("commit", "-qm", "later")
        # a folder that nobody may read, beside a file without a key
        shut = file("shut", b"nothing") / "closed"
        shut.mkdir()
        (shut / "x").write_bytes(text)
        shut.chmod(0)
        jobs = {f"{n}: {w}": (want, pool.submit(ask, file(f"{w} {n}", d))) for w, want, some in (("holds one", 1, forms), ("clean", 0, clean)) for n, d in some.items()}
        named = file("named", b"nothing")
        (named / f"{KEY}.txt").write_bytes(b"nothing")
        jobs["a key as the name of a file"] = (1, pool.submit(ask, named))
        jobs["a folder that nobody may read"] = (2, pool.submit(ask, top / "shut"))
        jobs["a deleted file in a Git history"] = (1, pool.submit(ask, "--git", repo))
        jobs["a Git history without the commits before"] = (0, pool.submit(ask, "--git", repo, "--not", last))
        jobs["no such path"] = (2, pool.submit(ask, top / "nowhere"))
        for n, (want, job) in jobs.items():
            code, said = job.result()
            if code != want:
                bad.append(f"{n}: exit code {code}, not {want} ({said.strip().splitlines()[-1][:120] if said.strip() else 'it said nothing'})")
            if any(x in said.lower() for x in (KEY, KEY[:12], ":".join(pairs))) or base64.b64encode(RAW).decode()[:12] in said:
                bad.append(f"{n}: IT PRINTED THE KEY")
            if n.startswith("a deleted") and not ("deleted.txt" in said and "b.txt.gz" in said):
                bad.append(f"{n}: the two files are not named")
        os.chmod(shut, 0o700)
    for b in bad:
        print("FAILED: the search for keys: " + b)
    print(f"{len(jobs)} questions, {len(bad)} answered wrongly")
    return int(bool(bad))


if __name__ == "__main__":
    sys.exit(main())
