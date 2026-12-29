#!/usr/bin/env python3
"""run_capped.py [--small] [--gb N] <command ...>: one build or test, without getting in the way of the Mac.

It waits until the Mac is calm (5-minute load under 40), wants mains power and 100 GB of free disk, waits its turn in the build lock
(the line of heavy jobs; --small for what runs on one core), and ends the command with all it started once they use more than N GB
together (6 unless told otherwise; compressed memory counts, as in Activity Monitor). It prints the most that was used.
Exit code: the command's own; 8 when it was ended for its memory, 9 when it never started."""
import argparse
import ctypes
import os
import shutil
import signal
import subprocess
import sys
import time

LOCK = os.path.expanduser("~/bin/build-lock.zsh")
LIB = ctypes.CDLL("/usr/lib/libproc.dylib")


def memory(pid: int) -> int:
    info = (ctypes.c_uint64 * 64)()   # rusage_info_v2: 16 bytes of uuid, then ri_phys_footprint as the 8th number
    return int(info[2 + 7]) if LIB.proc_pid_rusage(pid, 2, ctypes.byref(info)) == 0 else 0


def family(root: int) -> list[int]:   # a process and all below it
    children: dict[int, list[int]] = {}
    for line in subprocess.run(["ps", "-Ao", "pid=,ppid="], capture_output=True, text=True, check=True).stdout.splitlines():
        pid, parent = map(int, line.split())
        children.setdefault(parent, []).append(pid)
    out, todo = [], [root]
    while todo:
        pid = todo.pop()
        out.append(pid)
        todo += children.get(pid, [])
    return out


def capped(command: list[str], limit: float) -> int:
    job = subprocess.Popen(command)
    most = 0.0
    while job.poll() is None:
        pids = family(job.pid)
        now = sum(map(memory, pids)) / 1e9
        most = max(most, now)
        if now > limit:
            print(f"run_capped: {now:.2f} GB, more than {limit:g}: ended", flush=True)
            for sig in (signal.SIGTERM, signal.SIGKILL):
                for pid in pids:
                    try:
                        os.kill(pid, sig)
                    except ProcessLookupError:
                        pass
                time.sleep(1)
            job.wait()
            return 8
        time.sleep(0.25)
    print(f"run_capped: at most {most:.2f} GB", flush=True)
    return job.returncode if job.returncode >= 0 else 128 - job.returncode


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--small", action="store_true")
    ap.add_argument("--gb", type=float, default=6)
    ap.add_argument("--now", action="store_true", help=argparse.SUPPRESS)   # inside the lock already
    ap.add_argument("command", nargs=argparse.REMAINDER)
    a = ap.parse_args()
    if not a.command:
        ap.error("no command")
    if a.now:
        return capped(a.command, a.gb)
    for _ in range(360):
        if os.getloadavg()[1] < 40:
            break
        time.sleep(10)
    else:
        print("run_capped: the Mac was busy for an hour, not started")
        return 9
    if "AC Power" not in subprocess.run(["pmset", "-g", "batt"], capture_output=True, text=True, check=True).stdout:
        print("run_capped: on battery, not started")
        return 9
    if shutil.disk_usage("/private/tmp").free < 100e9:
        print("run_capped: under 100 GB of free disk, not started")
        return 9
    env, line, nice = dict(os.environ), ["--slot"], []
    if a.small:
        env["COVE_BUILD_LOCK_DIR"] = "/private/tmp/mac-light-locks"
        line, nice = ["--slot", "--max", "4", "--jobs", "1"], ["nice", "-n", "10"]
    again = [sys.executable, os.path.abspath(__file__), "--now", "--gb", str(a.gb), *a.command]
    return subprocess.run([LOCK, *line, "--wait", "3600", "--", *nice, *again], env=env, check=False).returncode


if __name__ == "__main__":
    sys.exit(main())
