#!/usr/bin/env python3
"""The wait line of a held frame, in two real games of one session.

    python tools/coop/wait_bar_test.py [--exe PATH]

The game frame does not run while the game waits for a player or for the host to come back: the last frame is pushed
again, and CoopStatusGame_PushHeldFrame (src/port/coop/ui/status_game.c) draws the wait line into it. That line was lost
once and came back without a test; this is the test.

It starts two games with no drawing (SF64_COOP_TEST_NO_DRAW, through menu_test.py's Game): the host hosts, the client
joins as player 2 on Falco, the host clicks Start and both enter Corneria. Then each game's process is frozen in turn
(NtSuspendProcess on Windows, SIGSTOP elsewhere), as a machine that stopped answering would:

  1. the client frozen: the host waits for player 2, for CLIENT_FROZEN seconds
  2. the host frozen: the client waits for player 1, then (after the 10 s time-out) for the host to come back, for
     HOST_FROZEN seconds

Each game writes a wait trace (src/port/coop/test/wait_trace.h, SF64_COOP_WAIT_TRACE): for held frames, the small-font
text its pushed display list draws, decoded from the list itself. The pushed list is the last frame drawn, so it can
also hold that frame's own small text (from the HUD). The test reads what the held frames drew, line by line, with
spaces as _. It does not read what the game meant to draw.

Rules:
  host-wait       every held frame of the host, once the wait line shows, draws "WAITING FOR PLAYER 2 - N S", and more
                  than one N shows: the line is drawn again as the wait goes on, not a frozen copy
  host-no-drop    no held frame of the host loses the wait line once it has shown in its hold: that is the failure
                  this test is for. Held frames of one hold share the lockstep frame (lock in the trace); a new
                  lockstep frame starts a new hold. Before the line first shows in a hold, a held frame holds the
                  last frame drawn, with its own small text (the HUD's) or none (text=-): the menu shows the wait
                  line for a wait of 1 s and more
  client-wait     every held frame of the client, once the wait line shows, draws "WAITING FOR PLAYER 1 - N S" and then
                  "WAITING FOR THE HOST - N S LEFT", in that order with no gap, and more than one count shows in both
  client-no-drop  the same as host-no-drop for the client

A failure line names the rule it breaks, after wait_bar: FAIL:. Exit code 0 on PASS, 1 otherwise. Logs stay in
local/test-waitbar-<stamp>/; the games' folders are removed when the test passes.
"""
import argparse
import ctypes
import os
import platform
import re
import shutil
import signal
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LOCAL = ROOT / "local"
IS_WINDOWS = platform.system() == "Windows"
sys.path.insert(0, str(Path(__file__).resolve().parent))
import menu_test  # noqa: E402
import replay as replay_tool  # noqa: E402
from run_folder import make_run_folder  # noqa: E402

WAIT_TRACE = "wait-trace.txt"  # in each game's run folder
SETTLE = 2.0  # seconds in the level before the client is frozen
CLIENT_FROZEN = 5.0  # the host shows "WAITING FOR PLAYER 2 - 1 S" to "- 4 S"
THAW_SETTLE = 1.5  # seconds after the client goes on, before the host is frozen
HOST_FROZEN = 14.5  # the client shows player 1 for 1 to 9 S, then "WAITING FOR THE HOST - 30 S LEFT" down
LOST_SHOWN = 3  # lines of held frames without the wait line named in a failure; the rest are counted

HOST_PHASES = [("WAITING FOR PLAYER 2 - N S", re.compile(r"WAITING_FOR_PLAYER_2_-_(\d+)_S"))]
CLIENT_PHASES = [("WAITING FOR PLAYER 1 - N S", re.compile(r"WAITING_FOR_PLAYER_1_-_(\d+)_S")),
                 ("WAITING FOR THE HOST - N S LEFT", re.compile(r"WAITING_FOR_THE_HOST_-_(\d+)_S_LEFT"))]

if IS_WINDOWS:
    from ctypes import wintypes

    _kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    _kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    _kernel32.OpenProcess.restype = wintypes.HANDLE
    _kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    _kernel32.CloseHandle.restype = wintypes.BOOL
    _ntdll = ctypes.WinDLL("ntdll")
    _ntdll.NtSuspendProcess.argtypes = [wintypes.HANDLE]
    _ntdll.NtSuspendProcess.restype = wintypes.LONG
    _ntdll.NtResumeProcess.argtypes = [wintypes.HANDLE]
    _ntdll.NtResumeProcess.restype = wintypes.LONG
    PROCESS_SUSPEND_RESUME = 0x0800


def suspend(pid, on):
    """Stops (on True) or continues (on False) every thread of a process, as a machine that stops answering does."""
    if IS_WINDOWS:
        handle = _kernel32.OpenProcess(PROCESS_SUSPEND_RESUME, False, pid)
        if not handle:
            raise OSError(ctypes.get_last_error(), f"OpenProcess({pid})")
        try:
            status = (_ntdll.NtSuspendProcess if on else _ntdll.NtResumeProcess)(handle)
            if status != 0:
                raise OSError(f"Nt{'Suspend' if on else 'Resume'}Process({pid}): status {status:#x}")
        finally:
            _kernel32.CloseHandle(handle)
    else:
        os.kill(pid, signal.SIGSTOP if on else signal.SIGCONT)


def freeze(game):
    """Stops a game's process: it answers nothing and sends nothing until thaw()."""
    suspend(game.proc.pid, True)
    game.frozen = True


def thaw(game):
    """Continues a game's process after freeze(); nothing for a game that is not frozen or has ended."""
    if getattr(game, "frozen", False):
        game.frozen = False
        if game.proc.poll() is None:
            suspend(game.proc.pid, False)


def read_trace(path):
    """The lines of a wait trace (src/port/coop/test/wait_trace.h): (ms, sys frame, lockstep frame, text) per line.
    The file is read while the game may be writing to it, so a last line without its newline yet is left out."""
    path = Path(path)
    if not path.exists():
        return []
    data = path.read_bytes()
    complete = data[: data.rfind(b"\n") + 1]
    rows = []
    for line in complete.decode("utf-8", "replace").splitlines():
        fields = dict(kv.split("=", 1) for kv in line.split() if "=" in kv)
        rows.append((int(fields["ms"]), int(fields["sys"]), int(fields["lock"]), fields["text"]))
    return rows


def check_rows(who, rows, phases):
    """Rules on one game's held frames. phases is [(name, the pattern of its wait line, its count as group 1)] in the
    order the waits come. The lockstep frame (lock) stays the same through a hold, and a new value starts a new hold:
    a held frame before the first wait line shows in a hold holds the last frame drawn and its own text (text=- when it
    has none), so those lines are the preamble of that hold and are skipped. From the first wait line on, every held
    frame must draw the wait line of its wait, and no other. Returns (failures, detail)."""
    failures = []
    notes = []
    phase = 0
    shown = 0
    episode = None
    preamble = 0
    lost = []
    values = [[] for _ in phases]
    for n, (ms, _sys, lock, text) in enumerate(rows):
        if lock != episode:
            episode = lock
            shown = 0
        found = None
        for p in range(phase, len(phases)):
            m = phases[p][1].search(text)
            if m is not None:
                found = (p, int(m.group(1)))
                break
        if found is None:
            if shown == 0:
                preamble += 1
            else:
                lost.append((ms, n, text, phases[phase][0]))
            continue
        phase, value = found
        shown += 1
        values[phase].append(value)
    if not rows:
        failures.append(f"{who}-wait: no held frames in the wait trace (was SF64_COOP_WAIT_TRACE read by the game?)")
    for ms, n, text, name in lost[:LOST_SHOWN]:
        failures.append(f"{who}-no-drop: held frame at ms {ms} (line {n}) draws {text!r}, not the wait line {name}: "
                        f"the line stopped being drawn while the game waited")
    if len(lost) > LOST_SHOWN:
        failures.append(f"{who}-no-drop: and {len(lost) - LOST_SHOWN} more held frames do not draw the wait line")
    notes.append(f"{preamble} held frames before the line")
    for p, (name, _pattern) in enumerate(phases):
        vals = values[p]
        if not vals:
            failures.append(f"{who}-wait: no held frame draws {name}")
            notes.append(f"{name}: none")
            continue
        distinct = sorted(set(vals))
        notes.append(f"{name}: {len(vals)} held frames, {distinct[0]} to {distinct[-1]}")
        if len(distinct) < 2:
            failures.append(f"{who}-wait: {name} shows {distinct[0]} only, in {len(vals)} held frames: "
                            f"the line was not drawn again as the wait went on")
    return failures, "; ".join(notes)


def play(host, client):
    """The two games through the two freezes. Returns the host's and the client's wait-trace lines."""
    menu_test.open_windows([host, client])
    port = menu_test.host_session(host)
    # Ready check off: the host starts the level by hand once the client has picked Falco (no 3 s all-ready countdown).
    host.click("ready-check")
    menu_test.join(client, port, 2)
    client.wait_item("pick-falco", enabled=True)
    client.click("pick-falco")
    host.wait_text("player2", r"^Player 2: Falco")
    host.wait_item("start", enabled=True)
    host.click("start")
    for game in (host, client):
        game.wait_text("level", r"The level has started", menu_test.LEVEL_SECONDS)
    time.sleep(SETTLE)

    # 1. The client stops answering: the host holds its frame and draws the wait line for player 2.
    freeze(client)
    try:
        time.sleep(CLIENT_FROZEN)
    finally:
        thaw(client)
    host.wait_text("level", r"The level has started", menu_test.LEVEL_SECONDS)
    time.sleep(THAW_SETTLE)
    host_rows = read_trace(host.run / WAIT_TRACE)

    # 2. The host stops answering: the client holds its frame, first for player 1, then for the host to come back. Read
    #    the client's trace while the host is still frozen: only this wait's lines are in it then.
    freeze(host)
    try:
        time.sleep(HOST_FROZEN)
        client_rows = read_trace(client.run / WAIT_TRACE)
    finally:
        thaw(host)
    return host_rows, client_rows


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--exe", help="Starship executable (default: newest build found)")
    args = parser.parse_args()
    exe = replay_tool.find_exe(args.exe)

    out = make_run_folder(LOCAL, "test-waitbar-")
    games = []
    failures = []
    lines = []
    try:
        host = menu_test.Game(exe, "host", out, env_extra={"SF64_COOP_WAIT_TRACE": WAIT_TRACE})
        games.append(host)
        client = menu_test.Game(exe, "client", out, env_extra={"SF64_COOP_WAIT_TRACE": WAIT_TRACE})
        games.append(client)
        try:
            host_rows, client_rows = play(host, client)
        except (menu_test.Fail, OSError) as e:
            failures.append(str(e))
            host_rows, client_rows = [], []
        if not failures:
            for who, rows, phases in (("host", host_rows, HOST_PHASES), ("client", client_rows, CLIENT_PHASES)):
                found, detail = check_rows(who, rows, phases)
                lines.append(f"wait_bar: {who}: {'FAIL' if found else 'ok'}: {detail}")
                failures += found
        lines += [f"wait_bar: FAIL: {failure}" for failure in failures]
    finally:
        for game in games:
            try:
                thaw(game)
            except OSError:
                pass
            game.stop()
        if not failures and len(games) == 2:
            for game in games:
                shutil.rmtree(game.run, ignore_errors=True)
    lines.append("wait_bar: FAIL" if failures else "wait_bar: PASS")
    for line in lines:
        print(line)
    print(f"logs: {out}")
    (out / "summary.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
