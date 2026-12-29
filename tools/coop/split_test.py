#!/usr/bin/env python3
"""Local split screen is a campaign: it goes on through the map into the next level, and ends at Stop or title.

    python tools/coop/split_test.py [--exe PATH] [--timeout SECONDS]

Starts one game with the split test switch (SF64_COOP_TEST_SPLIT=18, Sector Z; src/port/coop/test/switches.h) and the
test pad (SF64_COOP_TEST_PAD, src/port/coop/test/test_pad.h) on ports 0 and 1. Nobody flies in the level: a missile
hits the Great Fox at about level frame 4400 and Sector Z ends by itself (src/overlays/ovl_i4/fox_sz.c), then the
cutscene and the map follow (about frame 7355 in the runs). On the map the test pad presses A on port 1 three times
and then A on port 0, which starts the next level (Bolse, 17). Split screen stays on: both players fly in level 17.
Then the Co-op window's Stop button (clicked through the menu driver, SF64_COOP_TEST_MENU) ends split screen and the
game goes to the title screen; the test pad's A presses on port 0 go through the game's own menus into Corneria
(level 0), where the game is one player again. The game runs at test speed with no drawing, as the other tools' games
do (replay.py, game_env), and writes the state hash, the player trace and the view trace into its run folder under
local/test-split-.

Rules:
  split-level      level 18: every player-trace row says players=2 and holds p0 and p1; both players fly (ACTIVE, not
                   parked) on at least SPLIT_ACTIVE_MIN frames
  split-view       level 18: every view-trace row holds both players, and on the frames both fly the look-at point
                   the camera records is nearer player 1's ship than player 0's (seen from above, x and z): split
                   screen draws player 0's view first and player 1's last, and the trace takes the last. The bottom
                   view draws player 0's name tag over its ship on at least TAG_MIN of those frames (#257, #258)
  level-end        level 18 ends by itself: player 0 reaches PLAYERSTATE_LEVEL_COMPLETE (7) in the player trace
  map              the state hash goes from GSTATE_PLAY level 18 to GSTATE_MAP for at least MAP_MIN frames, then to
                   GSTATE_PLAY level 17
  pad-map          port 1's A presses on the map do nothing: every hash row from the first press to the port 0 press
                   is GSTATE_MAP
  pad-start        port 0's A on the map starts level 17: GSTATE_PLAY level 17 comes within PAD_START_MAX frames
  split-next       level 17: every player-trace row says players=2 and holds p0 and p1; both players fly on at least
                   NEXT_ACTIVE_MIN frames
  split-next-view  level 17: every view-trace row holds both players; on the frames both fly player 0's name tag is
                   drawn on at least TAG_MIN, and on the frames both fly with the ships apart (seen from above, the
                   look-at point is nearer one ship by more than CLEAR_DIST) the look-at point is player 1's on at
                   least CAMERA_NEAR of them: the last view drawn is player 1's
  split-stop       Stop split screen in the Co-op window: the state hash goes from GSTATE_PLAY level 17 to
                   GSTATE_TITLE within STOP_MAX frames, and the window's button says Start split screen again
  one-player       level 0 (Corneria, from the title screen's own menus): every player-trace row says players=1 and
                   holds p0 only; player 0 flies on at least SINGLE_ACTIVE_MIN frames
  one-view         level 0: the view trace holds p0 only, with no shield bar (bars=-) and no name tag (tags=-) and
                   view=0 on every row of the level

Exit code 0 when every rule holds. Logs stay in local/test-split-<stamp>/; test_all.py deletes them when its steps pass.
"""
import argparse
import json
import math
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "coop"))
import replay as replay_tool  # noqa: E402
from run_folder import make_run_folder  # noqa: E402

SPLIT_LEVEL = 18  # Sector Z: ends by itself when a missile hits the Great Fox (fox_sz.c)
NEXT_LEVEL = 17  # Bolse: the map's next level after Sector Z
SINGLE_LEVEL = 0  # Corneria: the level the title screen's own menus start
GS_TITLE, GS_MAP, GS_PLAY = 2, 4, 7  # include/sf64thread.h
ACTIVE, LEVEL_COMPLETE = 3, 7  # include/sf64player.h
BUTTON_A = 0x8000
SPLIT_ACTIVE_MIN = 1000  # frames both players fly in split: about 2800 in the runs
NEXT_ACTIVE_MIN = 200  # frames both players fly in level 17: about 490 before the first hit
TAG_MIN = 100  # frames the bottom view draws player 0's name tag: about 2000 in the runs
CAMERA_NEAR = 0.95  # of the frames both fly, the view-trace camera must be player 1's: all of them in the runs
CLEAR_DIST = 30  # look-at distance to the two players (from above) differs by more than this: the camera is clearly
# one player's (level 17: in all-range mode the two ships fly side by side, so often the look-at point is near both)
SPLIT_SPEED = "16"  # times real time: the Co-op window draws on the game's frame, so the menu clicks need frames;
# at no limit the window gets almost none
MAP_MIN = 60  # frames of GSTATE_MAP between the two levels: some thousands while nobody presses A
SINGLE_ACTIVE_MIN = 200  # frames player 0 flies in level 0: about 490 before the first hit
STOP_MAX = 120  # frames from the last GSTATE_PLAY of level 17 to GSTATE_TITLE after the Stop click
# Test pad frames count like the game's own frames from GSTATE_START. Sector Z ends at about pad frame 4437 and the
# map arrives at about frame 7355 and stays until a pad presses A, so both presses are well inside the map.
PAD1_AT = 7600
PAD1_GAP = 50
PAD1_PRESSES = 3
PAD1_HOLD = 5
PAD0_AT = 7900
PAD0_HOLD = 8  # port 0 is the virtual gamepad, two frames late; port 1 is written straight to the game's pad
PAD_START_MAX = 700  # frames from port 0's A on the map to the next level: the map zooms for about 480
# After Stop the game is at the title screen; A every 30 frames goes through the game's own menus into Corneria, as
# join_test.py's replay does. The presses start late enough to be after the Stop click, and go on while the level runs
# (A fires the laser there, which does no harm).
TITLE_A_AT = 9500
TITLE_A_GAP = 30
TITLE_A_PRESSES = 200
TITLE_A_HOLD = 3
TIMEOUT = 600  # seconds to wait for the game


def write_pad(path):
    """The SF64_COOP_TEST_PAD file: port 1 A three times, port 0 A, then port 0 A every 30 frames for the title menus."""
    steps = []
    for k in range(PAD1_PRESSES):
        at = PAD1_AT + k * PAD1_GAP
        steps.append((at, 1, BUTTON_A, 0, 0))
        steps.append((at + PAD1_HOLD, 1, 0, 0, 0))
    steps.append((PAD0_AT, 0, BUTTON_A, 0, 0))
    steps.append((PAD0_AT + PAD0_HOLD, 0, 0, 0, 0))
    for k in range(TITLE_A_PRESSES):
        at = TITLE_A_AT + k * TITLE_A_GAP
        steps.append((at, 0, BUTTON_A, 0, 0))
        steps.append((at + TITLE_A_HOLD, 0, 0, 0, 0))
    steps.sort(key=lambda s: (s[0], s[1]))
    path.write_text("\n".join(f"{f} {p} {b:x} {x} {y}" for f, p, b, x, y in steps) + "\n", encoding="utf-8")


def fields(line):
    return dict(kv.split("=", 1) for kv in line.split())


def lines_of(path):
    if not path.exists():
        return []
    return [line for line in path.read_text(encoding="utf-8", errors="replace").splitlines() if line.strip()]


def read_hash(path):
    """(frame, gamestate, level) of each data line of the state hash log (src/port/coop/sync/state_hash.c)."""
    rows = []
    for line in lines_of(path):
        if line.startswith("#"):
            continue
        parts = line.split()
        try:
            rows.append((int(parts[0]), int(parts[1]), int(parts[2])))
        except (ValueError, IndexError):
            continue  # a line cut by the stop
    return rows


def read_trace(path):
    """Player trace rows (src/port/coop/test/player_trace.h): (frame, level, players, [(state, parked) per player])."""
    rows = []
    lines = lines_of(path)
    for n, line in enumerate(lines):
        try:
            f = fields(line)
            players = int(f["players"])
            slots = []
            for i in range(players):
                s = f[f"p{i}"].split(",")
                slots.append((int(s[0]), int(s[5]) != 0))
            rows.append((int(f["frame"]), int(f["level"]), players, slots))
        except (KeyError, ValueError, IndexError):
            if n != len(lines) - 1:
                raise
    return rows


def read_view(path):
    """View trace rows (src/port/coop/test/view_trace.h): (frame, level, view, eye, at, has_bars, tags, [(state,
    parked, x, y, z) per player]); tags holds the players whose name tag the last view drawn put on screen."""
    rows = []
    lines = lines_of(path)
    for n, line in enumerate(lines):
        try:
            f = fields(line)
            slots = []
            i = 0
            while f"p{i}" in f:
                s = f[f"p{i}"].split(",")
                slots.append((int(s[0]), int(s[1]) != 0, float(s[9]), float(s[10]), float(s[11])))
                i += 1
            bars = f["bars"] != "-"
            tags = set() if f["tags"] == "-" else {int(g.split(":", 1)[0]) for g in f["tags"].split(",")}
            rows.append((int(f["frame"]), int(f["level"]), int(f["view"]),
                         tuple(float(v) for v in f["eye"].split(",")),
                         tuple(float(v) for v in f["at"].split(",")), bars, tags, slots))
        except (KeyError, ValueError, IndexError):
            if n != len(lines) - 1:
                raise
    return rows


def menu_items(path):
    """The items of the last complete block of the menu driver's state file: {id: (enabled, label)}."""
    items, current, in_block = {}, {}, False
    for line in lines_of(path):
        line = line.removesuffix("\r")
        if line.startswith("frame "):
            current, in_block = {}, True
        elif (line == "end") and in_block:
            items, in_block = current, False
        elif line.startswith("item ") and in_block:
            parts = line.split(" ", 3)
            if len(parts) == 4:
                current[parts[1]] = (parts[2] == "1", parts[3])
    return items


def open_and_stop(commands, state, timeout):
    """Open the Co-op window through the menu bar and click Stop split screen, as menu_test.py does with the mouse."""

    def send(line):
        with open(commands, "a", encoding="utf-8") as f:
            f.write(line + "\n")

    def wait(cond, what):
        end = time.monotonic() + timeout
        while time.monotonic() < end:
            if cond(menu_items(state)):
                return True
            time.sleep(0.05)
        return False

    if not wait(lambda items: "menu" in items, "menu bar entry"):
        return False
    send("click menu")
    if not wait(lambda items: "open" in items, "menu entry"):
        return False
    send("click open")
    if not wait(lambda items: ("open" not in items) and ("tab-split" in items), "Co-op window"):
        return False
    send("click tab-split")
    if not wait(lambda items: "split-toggle" in items, "Split tab"):
        return False
    send("click split-toggle")
    return wait(lambda items: items.get("split-toggle", (False, ""))[1] == "Start split screen",
                "Stop split screen")


def first_run(rows):
    """A level's first try: a level that starts again counts its frames from 0 again."""
    kept = []
    for row in rows:
        if kept and row[0] < kept[-1][0]:
            break
        kept.append(row)
    return kept


def flies(slots):
    """True when every slot is a player flying: ACTIVE, not parked (slot 0 is the state, slot 1 parked)."""
    return all(s[0] == ACTIVE and not s[1] for s in slots)


def xz(a, b):
    """Distance between two points seen from above (x and z): the camera looks at a point a little below a ship."""
    return math.hypot(a[0] - b[0], a[2] - b[2])


def flying_trace(rows):
    """Trace rows where every player of the row flies."""
    return [r for r in rows if r[2] > 0 and len(r[3]) == r[2] and flies(r[3])]


def view_first_run(view, level):
    """The view-trace rows of a level's first try, from level frame 0."""
    rows = [r for r in view if r[1] == level]
    first = next((i for i, r in enumerate(rows) if r[0] == 0), None)
    return first_run(rows[first:]) if first is not None else []


def check(hash_rows, trace, view, menu_label, stop_failure=None):
    """Print every rule and return the names of those that failed."""
    failures = []

    def rule(name, ok, detail):
        print(f"split_test: {name}: {'ok' if ok else 'FAIL'}: {detail}")
        if not ok:
            failures.append(name)

    # Level 18: split screen, two players flying.
    t18 = [r for r in trace if r[1] == SPLIT_LEVEL]
    two = [r for r in t18 if r[2] == 2 and len(r[3]) == 2]
    fly18 = flying_trace(two)
    rule("split-level", bool(t18) and len(two) == len(t18) and len(fly18) >= SPLIT_ACTIVE_MIN,
         f"level {SPLIT_LEVEL}: {len(t18)} trace rows, players=2 with p0 and p1 on {len(two)}, both flying on "
         f"{len(fly18)} frames ({SPLIT_ACTIVE_MIN} or more)")

    v18 = [r for r in view if r[1] == SPLIT_LEVEL]
    both = [r for r in v18 if len(r[7]) == 2]
    flyv = [r for r in both if flies(r[7])]
    near = [r for r in flyv if xz(r[4], r[7][1][2:]) < xz(r[4], r[7][0][2:])]
    tagged = [r for r in flyv if 0 in r[6]]
    ok = (bool(v18) and len(both) == len(v18) and len(flyv) >= SPLIT_ACTIVE_MIN
          and len(near) >= CAMERA_NEAR * len(flyv) and len(tagged) >= TAG_MIN)
    rule("split-view", ok,
         f"level {SPLIT_LEVEL}: {len(v18)} view rows, both players on {len(both)}; both fly on {len(flyv)} frames, "
         f"camera player 1's on {len(near)} ({CAMERA_NEAR:.0%} or more), player 0's tag on {len(tagged)} "
         f"({TAG_MIN} or more)")

    # The level ends by itself.
    done = [r for r in t18 if r[3][0][0] == LEVEL_COMPLETE]
    if done:
        end_detail = (f"player 0 reaches PLAYERSTATE_LEVEL_COMPLETE at level frame {done[0][0]}; level {SPLIT_LEVEL} "
                      f"trace ends at frame {t18[-1][0]}")
    else:
        end_detail = f"player 0 never reaches PLAYERSTATE_LEVEL_COMPLETE in {len(t18)} rows of level {SPLIT_LEVEL}"
    rule("level-end", bool(done), end_detail)

    # The map takes over from level 18, and level 17 follows it.
    play18 = [i for i, r in enumerate(hash_rows) if r[1] == GS_PLAY and r[2] == SPLIT_LEVEL]
    map_rows, after_map = [], None
    if play18:
        i = play18[-1] + 1
        while i < len(hash_rows) and hash_rows[i][1] == GS_MAP:
            map_rows.append(hash_rows[i])
            i += 1
        after_map = hash_rows[i] if i < len(hash_rows) else None
    found_map = bool(map_rows) and len(map_rows) >= MAP_MIN and after_map is not None \
        and after_map[1] == GS_PLAY and after_map[2] == NEXT_LEVEL
    if found_map:
        map_detail = (f"GSTATE_MAP on {len(map_rows)} frames ({map_rows[0][0]} to {map_rows[-1][0]}), then "
                      f"GSTATE_PLAY level {after_map[2]} at frame {after_map[0]}")
    else:
        map_detail = (f"after the last GSTATE_PLAY of level {SPLIT_LEVEL}: {len(map_rows)} frames of GSTATE_MAP "
                      f"({MAP_MIN} or more), then {after_map}")
    rule("map", found_map, map_detail)

    # The test pad on the map after split screen ended.
    during = [r for r in hash_rows if PAD1_AT <= r[0] < PAD0_AT]
    on_map = sum(1 for r in during if r[1] == GS_MAP)
    expected = PAD0_AT - PAD1_AT  # one hash row a frame
    rule("pad-map", len(during) >= expected - 5 and on_map == len(during),
         f"port 1's {PAD1_PRESSES} A presses at frames {PAD1_AT}, {PAD1_AT + PAD1_GAP}, "
         f"{PAD1_AT + 2 * PAD1_GAP}: GSTATE_MAP on {on_map} of {len(during)} hash rows to frame {PAD0_AT - 1}")

    after = [r for r in hash_rows if r[0] >= PAD0_AT]
    play = next((r for r in after if r[1] == GS_PLAY), None)
    still_map = [r for r in after if play is not None and r[0] < play[0]]
    ok = (play is not None and play[2] == NEXT_LEVEL and play[0] <= PAD0_AT + PAD_START_MAX
          and bool(still_map) and all(r[1] == GS_MAP for r in still_map))
    if play is None:
        start_detail = f"no GSTATE_PLAY after port 0's A at frame {PAD0_AT}"
    else:
        start_detail = (f"port 0's A at frame {PAD0_AT}: GSTATE_MAP on {len(still_map)} more frames, GSTATE_PLAY level "
                        f"{play[2]} at frame {play[0]} (+{play[0] - PAD0_AT}, at most {PAD_START_MAX})")
    rule("pad-start", ok, start_detail)

    # Level 17: split screen goes on, two players flying.
    t17 = first_run([r for r in trace if r[1] == NEXT_LEVEL])
    two17 = [r for r in t17 if r[2] == 2 and len(r[3]) == 2]
    fly17 = flying_trace(two17)
    rule("split-next", bool(t17) and len(two17) == len(t17) and len(fly17) >= NEXT_ACTIVE_MIN,
         f"level {NEXT_LEVEL}: {len(t17)} trace rows, players=2 with p0 and p1 on {len(two17)}, both flying on "
         f"{len(fly17)} frames ({NEXT_ACTIVE_MIN} or more)")

    v17 = view_first_run(view, NEXT_LEVEL)
    both17 = [r for r in v17 if len(r[7]) == 2]
    flyv17 = [r for r in both17 if flies(r[7])]
    clear17 = [r for r in flyv17 if abs(xz(r[4], r[7][1][2:]) - xz(r[4], r[7][0][2:])) > CLEAR_DIST]
    near17 = [r for r in clear17 if xz(r[4], r[7][1][2:]) < xz(r[4], r[7][0][2:])]
    tagged17 = [r for r in flyv17 if 0 in r[6]]
    ok = (bool(v17) and len(both17) == len(v17) and len(flyv17) >= NEXT_ACTIVE_MIN and len(clear17) >= TAG_MIN
          and len(near17) >= CAMERA_NEAR * len(clear17) and len(tagged17) >= TAG_MIN)
    rule("split-next-view", ok,
         f"level {NEXT_LEVEL}: {len(v17)} view rows, both players on {len(both17)}; both fly on {len(flyv17)} frames, "
         f"ships apart on {len(clear17)}, look-at point player 1's on {len(near17)} ({CAMERA_NEAR:.0%} or more), "
         f"player 0's tag on {len(tagged17)} ({TAG_MIN} or more)")

    # Stop split screen in the Co-op window: the game goes to the title screen, and the button says Start again.
    play17 = [i for i, r in enumerate(hash_rows) if r[1] == GS_PLAY and r[2] == NEXT_LEVEL]
    stop_row, stop_ok = None, False
    if play17:
        last = hash_rows[play17[-1]]
        stop_row = next((r for r in hash_rows[play17[-1] + 1:] if r[1] != GS_PLAY), None)
        stop_ok = (stop_row is not None and stop_row[1] == GS_TITLE and stop_row[0] - last[0] <= STOP_MAX)
    label_ok = menu_label is not None and menu_label[1] == "Start split screen"
    if stop_failure is not None:
        stop_detail = stop_failure
    elif stop_row is None:
        stop_detail = f"no state after the last GSTATE_PLAY of level {NEXT_LEVEL}"
    else:
        stop_detail = (f"after GSTATE_PLAY level {NEXT_LEVEL} at frame {hash_rows[play17[-1]][0]}: state {stop_row[1]} "
                       f"at frame {stop_row[0]} (+{stop_row[0] - hash_rows[play17[-1]][0]}, at most {STOP_MAX}); "
                       f"window button {menu_label}")
    rule("split-stop", stop_ok and label_ok and stop_failure is None, stop_detail)

    # Level 0 from the title screen's own menus: one player, one view again.
    t0 = first_run([r for r in trace if r[1] == SINGLE_LEVEL])
    one = [r for r in t0 if r[2] == 1 and len(r[3]) == 1]
    fly0 = flying_trace(one)
    rule("one-player", bool(t0) and len(one) == len(t0) and len(fly0) >= SINGLE_ACTIVE_MIN,
         f"level {SINGLE_LEVEL}: {len(t0)} trace rows, players=1 with p0 only on {len(one)}, player 0 flying on "
         f"{len(fly0)} frames ({SINGLE_ACTIVE_MIN} or more)")

    v0 = view_first_run(view, SINGLE_LEVEL)
    single = [r for r in v0 if len(r[7]) == 1 and r[2] == 0 and not r[5] and not r[6]]
    rule("one-view", len(v0) >= SINGLE_ACTIVE_MIN and len(single) == len(v0),
         f"level {SINGLE_LEVEL}: {len(v0)} view rows from level frame 0, p0 only with bars=- tags=- view=0 on "
         f"{len(single)}")
    return failures


def main():
    parser = argparse.ArgumentParser(description="split screen goes on through the map, and ends at Stop or title")
    parser.add_argument("--exe", help="Starship executable (default: newest build found)")
    parser.add_argument("--timeout", type=int, default=TIMEOUT, help=f"seconds to wait for the game (default {TIMEOUT})")
    args = parser.parse_args()
    exe = replay_tool.find_exe(args.exe)

    run = make_run_folder(ROOT / "local", "test-split-")
    for name in replay_tool.DATA_FILES:
        src = replay_tool.find_data(exe, name)
        if src is None:
            if name.endswith(".o2r"):
                sys.exit(f"split_test: {name} not found; run python tools/coop/build.py --assets first")
            continue
        shutil.copy2(src, run / name)
    pad = run / "pad.txt"
    write_pad(pad)
    hashlog, trace, view = run / "state-hash.txt", run / "trace.txt", run / "view-trace.txt"
    commands, state = run / "menu-commands.txt", run / "menu-state.txt"
    config = {"CVars": {"gOpenMenuBar": 1}, "Window": {"Width": 1024, "Height": 768}}
    (run / "starship.cfg.json").write_text(json.dumps(config, indent=4), encoding="utf-8")
    env = replay_tool.game_env(run)
    env.update({
        "SF64_COOP_TEST_SPEED": SPLIT_SPEED,
        "SF64_COOP_TEST_SPLIT": str(SPLIT_LEVEL),
        "SF64_COOP_TEST_PAD": str(pad),
        "SF64_COOP_TEST_MENU": str(run),
        "SF64_COOP_HASH_LOG": str(hashlog),
        "SF64_COOP_TRACE": str(trace),
        "SF64_COOP_VIEW_TRACE": str(view),
    })
    print(f"split_test: exe {exe}")
    print(f"split_test: run folder {run}")
    began = time.monotonic()
    clicked = False
    stop_failure = None
    with open(run / "game-output.txt", "wb") as out:
        proc = subprocess.Popen([str(exe)], cwd=run, env=env, stdout=out, stderr=subprocess.STDOUT)
    try:
        while proc.poll() is None and time.monotonic() - began < args.timeout:
            if not clicked:
                rows = first_run([r for r in read_trace(trace) if r[1] == NEXT_LEVEL])
                if sum(1 for r in rows if r[2] == 2 and len(r[3]) == 2 and flies(r[3])) >= NEXT_ACTIVE_MIN:
                    clicked = True
                    if not open_and_stop(commands, state, 60):
                        stop_failure = "split-stop: the Co-op window did not stop split screen"
                        break
            else:
                rows = first_run([r for r in read_trace(trace) if r[1] == SINGLE_LEVEL])
                if sum(1 for r in rows if r[2] == 1 and len(r[3]) == 1 and flies(r[3])) >= SINGLE_ACTIVE_MIN:
                    break
            time.sleep(0.05)
        if stop_failure is None and not clicked:
            stop_failure = "split-stop: level 17 never had both players flying"
    finally:
        ended_itself = replay_tool.stop_game(proc)
    print(f"split_test: the game ran {time.monotonic() - began:.0f}s")

    failures = []
    if replay_tool.crashed(proc, ended_itself):
        print(f"split_test: FAIL: the game ended on its own with exit code {proc.returncode}; "
              f"see {run / 'game-output.txt'}")
        failures.append("crash")
    failures += check(read_hash(hashlog), read_trace(trace), read_view(view),
                      menu_items(state).get("split-toggle"), stop_failure)
    for name in failures:
        print(f"FAIL: {name}")
    print("split_test: FAIL" if failures else "split_test: PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
