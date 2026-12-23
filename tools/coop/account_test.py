#!/usr/bin/env python3
"""Tests the Open Net account rules without a game and without a network: the real src/port/coop/net/account.c (the
checks on server address, username, password, token and profile; base64; the JSON of every request and reply; the
sign-in state machine and its status lines) through tools/coop/accounttest/coop_account_test.c.

    python tools/coop/account_test.py

Compiles with the platform's own compiler, with AddressSanitizer and UBSan where it has them.
No build, no SDL, no ROM, no libcurl (account_http.cpp is the game's HTTP glue and is not part of this test), seconds.
The folder local/test-account/ is deleted when all checks pass and kept for reading when one fails. Step
`account-test` of test_all.py.
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
NET = ROOT / "src" / "port" / "coop" / "net"
DRIVER = ROOT / "tools" / "coop" / "accounttest" / "coop_account_test.c"
WORK = ROOT / "local" / "test-account"
SOURCES = [DRIVER, NET / "account.c"]
INCLUDES = [ROOT / "src"]


def find_compiler():
    for name in (os.environ.get("CC"), "cc", "gcc", "clang", "cl"):
        if name and shutil.which(name):
            return name
    sys.exit("account_test: no C compiler found (set CC)")


def build(cc, folder, name, sources, includes):
    """Builds the test binary. Returns (exe, how) or (None, errors)."""
    folder.mkdir(parents=True, exist_ok=True)
    exe = folder / (name + (".exe" if sys.platform == "win32" else ""))
    source_args = [str(source) for source in sources]
    if Path(cc).stem.lower() == "cl":
        tries = [([cc, "/nologo", "/W3", "/Od", "/D_CRT_SECURE_NO_WARNINGS",
                   *[f"/I{include}" for include in includes], *source_args, f"/Fe:{exe}"], "cl")]
    else:
        base = [cc, "-std=gnu11", "-g", "-O1", "-Wall", "-Wextra", "-Werror"]
        for include in includes:
            base += ["-I", str(include)]
        base += [*source_args, "-o", str(exe)]
        tries = [(base + ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"], "with ASan and UBSan"),
                 (base, "without sanitizers")]
    errors = ""
    for cmd, how in tries:
        done = subprocess.run(cmd, cwd=folder, capture_output=True, text=True)
        if done.returncode == 0:
            return exe, how
        errors = (done.stdout + done.stderr)[-2500:]
    return None, errors


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    for path in SOURCES:
        if not path.exists():
            print(f"account_test: FAIL, {path.relative_to(ROOT)} does not exist")
            return 1
    cc = find_compiler()
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:abort_on_error=0", UBSAN_OPTIONS="print_stacktrace=1")
    exe, how = build(cc, WORK / "build", "account_test", SOURCES, INCLUDES)
    if exe is None:
        print("account_test: FAIL, the test does not build:\n" + how)
        print("account_test: kept " + str(WORK.relative_to(ROOT)))
        return 1
    done = subprocess.run([str(exe)], capture_output=True, text=True, cwd=WORK / "build", env=env, timeout=90)
    text = (done.stdout + done.stderr).strip()
    if text:
        print("account_test: " + text.replace("\n", "\naccount_test: "))
    lines = done.stdout.strip().splitlines()
    last = lines[-1] if lines else ""
    if done.returncode != 0 or not last.startswith("PASS"):
        print(f"account_test: FAIL the run (exit {done.returncode}); kept {WORK.relative_to(ROOT)}")
        return 1
    if os.environ.get("SF64_COOP_KEEP_ACCOUNT_TEST") != "1":
        shutil.rmtree(WORK, ignore_errors=True)
    print(f"account_test: built {how}")
    print(f"account_test: PASS {last.split()[1]} checks, 0 failed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
