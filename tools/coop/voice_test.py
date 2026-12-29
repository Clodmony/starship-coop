#!/usr/bin/env python3
"""Tests proximity voice chat without SDL or a game: the pure part (src/port/coop/voice/voice_protocol.c, voice_route.c
and voice_filter.c) covers VOICE and VOICE_PRIVATE packet layouts, IMA ADPCM compression, silence gate, beep, private
radio target cycling, fake-session routing and packet sequence continuity, key state (blocked/held keys, level gate,
notice, talk hold, direct keys, gamepad modifier), distance volume, jitter buffer, and radio filter. A second entry
harness compiles voice.c itself with fake SDL/CVar/player/session/transport headers in vfakes/: real CoopVoice_Update,
CoopVoice_Message, CoopVoice_PrivateMessage, speaking masks, radio line, capture gating, L3/D-pad capture suppression,
silence gate, private routing (host/client, forged drops, local playback), and sequence continuity across close/reopen.

    python tools/coop/voice_test.py

Compiles both test files with the platform's own compiler, with AddressSanitizer and UBSan where it has them (as
save_merge_test.py does). No build, no ROM, seconds. The folder local/test-voice/ is deleted when all checks pass and
kept for reading when one fails. Step `voice-test` of test_all.py.
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
VOICE = ROOT / "src" / "port" / "coop" / "voice"
TESTDIR = ROOT / "tools" / "coop" / "voicetest"
DRIVER = TESTDIR / "coop_voice_test.c"
ENTRY_DRIVER = TESTDIR / "voice_entry_test.c"
WORK = ROOT / "local" / "test-voice"
SOURCES = [DRIVER, VOICE / "voice_protocol.c", VOICE / "voice_filter.c", VOICE / "voice_route.c"]
INCLUDES = [ROOT / "src", ROOT / "src" / "port" / "coop" / "voice"]
ENTRY_SOURCES = [ENTRY_DRIVER, VOICE / "voice.c", VOICE / "voice_protocol.c", VOICE / "voice_filter.c",
                 VOICE / "voice_route.c", ROOT / "src" / "port" / "coop" / "game" / "key_state.c"]
ENTRY_INCLUDES = [ROOT / "vfakes", ROOT / "src", ROOT / "src" / "port" / "coop" / "voice"]


def find_compiler():
    for name in (os.environ.get("CC"), "cc", "gcc", "clang", "cl"):
        if name and shutil.which(name):
            return name
    sys.exit("voice_test: no C compiler found (set CC)")


def build(cc, folder, name, sources, includes):
    """Builds one test binary. Returns (exe, how) or (None, errors)."""
    folder.mkdir(parents=True, exist_ok=True)
    exe = folder / (name + (".exe" if sys.platform == "win32" else ""))
    source_args = [str(source) for source in sources]
    if Path(cc).stem.lower() == "cl":
        libs = ["user32.lib"] if sys.platform == "win32" else []
        tries = [([cc, "/nologo", "/W3", "/Od", "/D_CRT_SECURE_NO_WARNINGS", "/DUSE_NETWORKING",
                   *[f"/I{include}" for include in includes], *source_args, f"/Fe:{exe}", *libs], "cl")]
    else:
        base = [cc, "-std=gnu11", "-g", "-O1", "-Wall", "-Wextra", "-Werror", "-DUSE_NETWORKING"]
        for include in includes:
            base += ["-I", str(include)]
        base += [*source_args, "-o", str(exe), "-lm"]
        if sys.platform == "win32":
            base += ["-luser32"]  # key_state.c reads GetAsyncKeyState when the game window is in front
        tries = [(base + ["-fsanitize=address,undefined", "-fno-sanitize-recover=all"], "with ASan and UBSan"),
                 (base, "without sanitizers")]
    errors = ""
    for cmd, how in tries:
        done = subprocess.run(cmd, cwd=folder, capture_output=True, text=True)
        if done.returncode == 0:
            return exe, how
        errors = (done.stdout + done.stderr)[-1500:]
    return None, errors


def run_test(exe, folder, label, env):
    """Runs one test binary. Returns (check_count, error_text)."""
    done = subprocess.run([str(exe)], capture_output=True, text=True, cwd=folder, env=env, timeout=120)
    text = (done.stdout + done.stderr).strip()
    if text:
        print("voice_test: " + text.replace("\n", "\nvoice_test: ") if label == ""
              else f"voice_test: {label}: " + text.replace("\n", f"\nvoice_test: {label}: "))
    else:
        print(f"voice_test: {label + ': ' if label else ''}no output")
    lines = done.stdout.strip().splitlines()
    last = lines[-1] if lines else ""
    if done.returncode != 0 or not last.startswith("PASS"):
        return None, f"{label or 'test'} failed (exit {done.returncode})"
    parts = last.split()
    try:
        return int(parts[1]), None
    except (IndexError, ValueError):
        return None, f"{label or 'test'} gave no check count"


def main():
    shutil.rmtree(WORK, ignore_errors=True)
    WORK.mkdir(parents=True)
    for path in [*SOURCES, *ENTRY_SOURCES]:
        if not path.exists():
            print(f"voice_test: FAIL, {path.relative_to(ROOT)} does not exist")
            return 1
    cc = find_compiler()
    total = 0
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:abort_on_error=0", UBSAN_OPTIONS="print_stacktrace=1")
    # The fake headers are in vfakes at the repo root so deep Windows checkout paths stay under the old
    # 260-character limit for public/bridge/consolevariablebridge.h.
    builds = (("", "coop_voice_test", SOURCES, INCLUDES),
              ("entry", "coop_voice_entry_test", ENTRY_SOURCES, ENTRY_INCLUDES))
    for label, name, sources, includes in builds:
        exe, how = build(cc, WORK / "build", name, sources, includes)
        if exe is None:
            print(f"voice_test: FAIL, the {label or 'pure'} test does not build:\n" + how)
            print(f"voice_test: kept {WORK.relative_to(ROOT)}")
            return 1
        count, error = run_test(exe, WORK / "build", label, env)
        if error is not None:
            print(f"voice_test: FAIL, {error}; kept {WORK.relative_to(ROOT)}")
            return 1
        total += count
        print(f"voice_test: built {label + ' ' if label else ''}{how}")
    if os.environ.get("SF64_COOP_KEEP_VOICE_TEST") != "1":
        shutil.rmtree(WORK, ignore_errors=True)
    print(f"voice_test: PASS {total} checks, 0 failed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
