#!/usr/bin/env python3
"""Repository checks for Starship Co-op. CI runs this on every pull request; run it before you push.

    python tools/coop/check.py

Prints "co-op checks: ALL OK" and exits 0, or lists every failure and exits 1.
"""
import filecmp
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GAME_DATA = re.compile(r"\.(z64|n64|v64|u64|o2r|otr)$", re.IGNORECASE)
# The Steamworks SDK sits behind an agreement: its headers and libraries stay out, the transport loads the player's own.
STEAM_SDK = re.compile(r"(^|/)((lib)?steam_api(64)?\.(dll|lib|so|dylib)|sdkencryptedappticket\w*\.\w+|"
                       r"steam_api\w*\.(h|json)|isteam\w+\.h|steamnetworkingtypes\.h|steam_appid\.txt)$",
                       re.IGNORECASE)
MAX_BYTES = 5 * 1024 * 1024


def git(*args):
    return subprocess.run(["git", *args], cwd=ROOT, capture_output=True, text=True, encoding="utf-8")


def run_tool(name, *args):
    return subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "coop" / name), *args],
                          cwd=ROOT, capture_output=True, text=True, encoding="utf-8")


def dirs_differ(a: Path, b: Path):
    if not a.is_dir() or not b.is_dir():
        return True
    cmp = filecmp.dircmp(a, b)
    if cmp.left_only or cmp.right_only or cmp.funny_files:
        return True
    _, mismatch, errors = filecmp.cmpfiles(a, b, cmp.common_files, shallow=False)
    if mismatch or errors:
        return True
    return any(dirs_differ(a / d, b / d) for d in cmp.common_dirs)


def main():
    failures = []
    tracked = git("ls-files", "-z").stdout.split("\0")
    tracked = [t for t in tracked if t]

    # 1. No game data: ROM images and asset archives must never be tracked.
    bad = [t for t in tracked if GAME_DATA.search(t)]
    if bad:
        failures.append("game data tracked (ROMs or asset archives):\n  " + "\n  ".join(bad))

    bad = [t for t in tracked if STEAM_SDK.search(t)]
    if bad:
        failures.append("Steamworks SDK files tracked:\n  " + "\n  ".join(bad))

    # 2. No large files (asset dumps, builds, recordings).
    for t in tracked:
        p = ROOT / t
        if p.is_file() and not p.is_symlink() and p.stat().st_size > MAX_BYTES:
            failures.append(f"file over 5 MB: {t} ({p.stat().st_size} bytes)")

    # 3. Skills: .claude/skills must mirror .agents/skills.
    if dirs_differ(ROOT / ".agents" / "skills", ROOT / ".claude" / "skills"):
        failures.append(".claude/skills differs from .agents/skills; run python tools/coop/sync_skills.py")

    # 4. Protocol registry: message ids must be unique.
    protocol = (ROOT / "docs" / "coop" / "PROTOCOL.md").read_text(encoding="utf-8")
    ids = [m[:2].lower() + m[2:].upper() for m in re.findall(r"^\|\s*(0x[0-9A-Fa-f]{4})\s*\|", protocol, re.MULTILINE)]
    dups = sorted({i for i in ids if ids.count(i) > 1})
    if dups:
        failures.append("duplicate message ids in docs/coop/PROTOCOL.md: " + ", ".join(dups))

    # 5. Mutation checks: every break must still match the source it guards (no build, no write).
    for tool in ("net_mutants.py", "session_mutants.py", "steam_mutants.py", "lockstep_mutants.py", "desync_mutants.py"):
        mut = run_tool(tool, "--check")
        if mut.returncode != 0:
            failures.append(f"tools/coop/{tool} --check failed; update the break that guards the code you changed:\n  "
                            + "\n  ".join((mut.stdout + mut.stderr).strip().splitlines()))

    # 6. Script reader: its level and command tables must still match the game source (no build, no ROM).
    reader = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "coop" / "script_reader_test.py")],
                            cwd=ROOT, capture_output=True, text=True, encoding="utf-8")
    if reader.returncode != 0:
        failures.append("tools/coop/script_reader_test.py failed:\n  "
                        + "\n  ".join(reader.stdout.strip().splitlines()))
    # With an sf64.o2r in a build folder: no branch past a script's end beyond the two docs/coop/NOTES.md explains (#112).
    if any((ROOT / folder / "sf64.o2r").is_file() for folder in ("build-cmake", "build/x64", ".")):
        past = run_tool("script_reader.py", "--past-end", "--check")
        if past.returncode != 0:
            failures.append("tools/coop/script_reader.py --past-end --check failed:\n  "
                            + "\n  ".join((past.stdout + past.stderr).strip().splitlines()))

    # 7. Run folders: each test tool gets a folder of its own, however close together runs start, and crash_test.py,
    # which runs after every build, leaves none of them when it passes (#308).
    folders = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "coop" / "run_folder_test.py")],
                             cwd=ROOT, capture_output=True, text=True, encoding="utf-8")
    if folders.returncode != 0:
        failures.append("tools/coop/run_folder_test.py failed:\n  "
                        + "\n  ".join((folders.stdout + folders.stderr).strip().splitlines()))

    # 8. test_all.py: on made-up steps, an exit code of 0 must only ever mean that everything ran and passed.
    runner = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "coop" / "test_all_test.py")],
                            cwd=ROOT, capture_output=True, text=True, encoding="utf-8")
    if runner.returncode != 0:
        failures.append("tools/coop/test_all_test.py failed:\n  "
                        + "\n  ".join((runner.stdout + runner.stderr).strip().splitlines()))

    # 8b. coop_log.py: the merge of the co-op logs must still parse, order and filter (no build, no game).
    logs = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "coop" / "coop_log_test.py")],
                          cwd=ROOT, capture_output=True, text=True, encoding="utf-8")
    if logs.returncode != 0:
        failures.append("tools/coop/coop_log_test.py failed:\n  "
                        + "\n  ".join((logs.stdout + logs.stderr).strip().splitlines()))
    relay = run_tool("relay_server_test.py")
    if relay.returncode != 0:
        failures.append("tools/coop/relay_server_test.py failed:\n  "
                        + "\n  ".join((relay.stdout + relay.stderr).strip().splitlines()))
    helper = run_tool("open_net_server_test.py")
    if helper.returncode != 0:
        failures.append("tools/coop/open_net_server_test.py failed:\n  "
                        + "\n  ".join((helper.stdout + helper.stderr).strip().splitlines()))
    accounts = run_tool("accounts_server_test.py")
    if accounts.returncode != 0:
        failures.append("tools/coop/accounts_server_test.py failed:\n  "
                        + "\n  ".join((accounts.stdout + accounts.stderr).strip().splitlines()))

    # 8c. hash_check.py slots: its rule tells a leak from a burst or a set that ends by itself (#284, no game).
    slots = run_tool("hash_check.py", "slots", "--rule-test")
    if slots.returncode != 0:
        failures.append("tools/coop/hash_check.py slots --rule-test failed:\n  "
                        + "\n  ".join((slots.stdout + slots.stderr).strip().splitlines()))
    # views --pilot flies the levels of its default list and lists the others as not covered: level 4 too (#307).
    pilot = run_tool("hash_check_test.py")
    if pilot.returncode != 0:
        failures.append("tools/coop/hash_check_test.py failed:\n  "
                        + "\n  ".join((pilot.stdout + pilot.stderr).strip().splitlines()))
    # 8d. menu_test.py: each scenario with games keeps their logs in a folder of its own (#293), a wait stops when the
    # game's session ended (#306); session_test.py: a failed level start through the relay says what the relay dropped
    # and what the host saw (#309). No build, no game.
    # lockstep_rules_test.py: the rule checks of lockstep_test.py read every player of a session of three or four,
    # and rows broken for a player after the second fail (#329).
    for name in ("menu_test_test.py", "session_test_test.py", "lockstep_rules_test.py"):
        units = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "coop" / name)],
                               cwd=ROOT, capture_output=True, text=True, encoding="utf-8")
        if units.returncode != 0:
            failures.append(f"tools/coop/{name} failed:\n  "
                            + "\n  ".join((units.stdout + units.stderr).strip().splitlines()))
    # 8e. replay_test.py: person stops its game only once the stop handler is in, and no wait of it is without a limit
    # (#308; a stand-in for the game, no build, no ROM, about 12 s).
    waits = run_tool("replay_test_test.py")
    if waits.returncode != 0:
        failures.append("tools/coop/replay_test_test.py failed:\n  "
                        + "\n  ".join((waits.stdout + waits.stderr).strip().splitlines()))

    # 8f. ship_swap.py: the ship swap mod built from a made-up archive and read back (a stand-in, no build, no ROM).
    swaps = run_tool("ship_swap_test.py")
    if swaps.returncode != 0:
        failures.append("tools/coop/ship_swap_test.py failed:\n  "
                        + "\n  ".join((swaps.stdout + swaps.stderr).strip().splitlines()))

    # 9. Build folders: libultraship's archives belong to one build folder, or a second config shares them.
    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
    if "add_subdirectory(libultraship ${CMAKE_CURRENT_BINARY_DIR}/libultraship)" not in cmake:
        failures.append("CMakeLists.txt: libultraship must build in the build folder, not in the source tree (#147)")

    # 9b. Release pipeline (#358): tag and notes checks, workflow contract, release archives and the updater.
    for tool in ("release_check_test.py", "release_bundle_test.py", "update_test.py"):
        done = run_tool(tool)
        if done.returncode != 0:
            failures.append(f"tools/coop/{tool} failed:\n  "
                            + "\n  ".join((done.stdout + done.stderr).strip().splitlines()))

    # 10. Single-player audit: the list must match the code, and the tool must still pass its own tests.
    for args in (("sp_audit.py", "--check"), ("sp_audit_test.py",)):
        audit = run_tool(*args)
        lines = (audit.stdout + audit.stderr).strip().splitlines()
        if audit.returncode != 0:
            failures.append(f"tools/coop/{' '.join(args)} failed:\n  " + "\n  ".join(lines))
        else:  # the result, and any warning; a passed scenario says nothing new
            print("\n".join(f"info: {line}" for line in lines if not line.endswith(": ok")))

    # 11. Crashes: a crashed game fails the run in every test tool (#116; a stand-in for the game, no build, no ROM).
    crash = run_tool("crash_test.py")
    if crash.returncode != 0:
        failures.append("tools/coop/crash_test.py failed:\n  "
                        + "\n  ".join((crash.stdout + crash.stderr).strip().splitlines()))

    # 12. Random draws whose order the compiler picks (#199): no new ones, and the scanner still passes its own tests.
    for args in (("rand_order.py", "--check"), ("rand_order_test.py", "--no-compiler")):
        order = run_tool(*args)
        if order.returncode != 0:
            failures.append(f"tools/coop/{' '.join(args)} failed:\n  "
                            + "\n  ".join((order.stdout + order.stderr).strip().splitlines()))

    # Info: where the fork diverges from upstream game code.
    grep = git("grep", "-n", "COOP:", "--", "src", "include", ":!src/port/coop")
    markers = len(grep.stdout.splitlines()) if grep.returncode == 0 else 0
    print(f'info: {markers} COOP: markers in upstream code (git grep -n "COOP:" lists them)')

    for f in failures:
        print(f"FAIL: {f}")
    if failures:
        print("co-op checks: FAILED")
        return 1
    print("co-op checks: ALL OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
