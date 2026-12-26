#!/usr/bin/env python3
"""Tests mouse aim's pure stick rules without a game or window: delta to raw stick, the dead zone, sign, small
moves, sensitivity and clamping (src/port/coop/game/mouse_aim.c, tools/coop/mouseaimtest/coop_mouse_aim_test.c).

    python tools/coop/mouse_aim_test.py

Compiles with the platform's C compiler, with AddressSanitizer and UBSan where it has them and without sanitizers when
it cannot link them. No SDL, no build, no ROM, seconds. Step `mouse-aim` of test_all.py.
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GAME = ROOT / "src" / "port" / "coop" / "game"
DRIVER = ROOT / "tools" / "coop" / "mouseaimtest" / "coop_mouse_aim_test.c"
WORK = ROOT / "local" / "test-mouse-aim"


def find_compiler():
    for name in (os.environ.get("CC"), "cc", "gcc", "clang"):
        if name and shutil.which(name):
            return name
    sys.exit("mouse_aim_test: no C compiler found (set CC)")


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    exe = WORK / ("coop_mouse_aim_test.exe" if sys.platform == "win32" else "coop_mouse_aim_test")
    cc = find_compiler()
    base = [cc, "-std=gnu11", "-g", "-O1", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "src"), str(DRIVER),
            str(GAME / "mouse_aim.c"), "-o", str(exe)]
    tries = [(base + ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"], "with ASan and UBSan"),
             (base, "without sanitizers")]
    errors = ""
    built = None
    for cmd, how in tries:
        done = subprocess.run(cmd, cwd=WORK, capture_output=True, text=True)
        if done.returncode == 0:
            built = how
            break
        errors = (done.stdout + done.stderr)[-1500:]
    if built is None:
        print("mouse_aim_test: FAIL, the test does not build:\n" + errors)
        return 1
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:abort_on_error=0", UBSAN_OPTIONS="print_stacktrace=1")
    run = subprocess.run([str(exe)], cwd=WORK, capture_output=True, text=True, env=env, timeout=60)
    text = (run.stdout + run.stderr).strip()
    if text:
        print("mouse_aim_test: " + text.replace("\n", "\nmouse_aim_test: "))
    if run.returncode != 0:
        print("mouse_aim_test: kept " + str(WORK.relative_to(ROOT)))
        return 1
    shutil.rmtree(WORK, ignore_errors=True)
    print(f"mouse_aim_test: built {built}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
