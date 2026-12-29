#!/usr/bin/env python3
"""Test local nn::ssl certificate contexts offline.

The keys live in a private temporary folder and are deleted after the run; nothing reaches the keychain or the system trust settings.
"""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def command(args, folder):
    subprocess.run(args, cwd=folder, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("executable", type=Path)
    args = parser.parse_args()
    executable = args.executable.resolve()
    with tempfile.TemporaryDirectory(prefix="t_ssl-") as folder:
        root = Path(folder)
        os.chmod(root, 0o700)
        command(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", "ca.key", "-out", "ca.pem", "-days", "1", "-subj", "/CN=nxnative ephemeral test CA"], folder)
        command(["openssl", "pkcs12", "-export", "-in", "ca.pem", "-inkey", "ca.key", "-out", "client.p12", "-passout", "pass:nxnative-test"], folder)
        for key in root.glob("*.key"):
            key.chmod(0o600)
        return subprocess.run([str(executable), str(root / "ca.pem"), str(root / "client.p12")], timeout=15).returncode


if __name__ == "__main__":
    raise SystemExit(main())
