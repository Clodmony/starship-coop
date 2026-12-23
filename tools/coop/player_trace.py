#!/usr/bin/env python3
"""Run a replay with several co-op players and check what each player did, from the per-frame player trace.

    python tools/coop/player_trace.py rails --players 2                                # input by rule, 1 and N players
    python tools/coop/player_trace.py lowhealth --players 2                            # low-health radio timer (#87)
    python tools/coop/player_trace.py run   local/replays/corneria.sfcr --players 2   # play it, then check
    python tools/coop/player_trace.py check local/test-trace-<time>/trace.txt          # check an existing trace
    python tools/coop/player_trace.py shots --players 2                                # input by rule, who fired what
    python tools/coop/player_trace.py effects --players 2                              # who an enemy effect can hit

`run` makes a fresh folder under local/ (data files copied in, a config with only gCoopDebugPlayerCount set), then
starts the game with SF64_COOP_REPLAY_PLAY (input replay, WP-03) and SF64_COOP_TRACE
(src/port/coop/test/player_trace.h). The owner's own config, saves and mods are never used. The end of a replay does
not close the game, so `run` stops it once the replay report is written. The run fails when the game exits first or
no report comes before --timeout. Two or more players leave the recording on purpose, so FAIL_MISMATCH is fine there;
one player must PASS (a replay by rule holds no checkpoints, so `rails` takes FAIL_MISMATCH from one player too).

`check` reads the trace and prints, per player, its state changes and how long it was active. It then checks these
rules and exits 0 when all hold:

  - the trace holds --players players (nothing more is checked with one),
  - players 1 and up are parked (PLAYERSTATE_INIT) until player 0 first flies,
  - on rails in an Arwing, each of them becomes active on the frame player 0 does (WP-12), and has player 0's path
    (zPath, xPath, yPath) on every frame it flies there, while gPathProgress stays player 0's. Other forms stay parked
    on rails (WP-18),
  - in all-range mode, each of them becomes active on the frame player 0 does (WP-11),
  - and then flies: at least --min-active frames, always drawn, on average more than --min-move per frame, and never
    still for more than --max-still frames in a row while player 0 moves,
  - it is parked within a frame of player 0 no longer flying (level complete, down, the cut from rails to all-range). A
    frame, because player 0's state can change after the player loop (objects, hooks), and this player only sees that
    on the next loop,
  - a parked player is hidden. One frame is allowed: Player_Update draws a player again on the frame it goes down,
  - after every restart it is parked, or flying on the frame player 0 is.

Each test by rule below starts its game straight in Corneria (replay.py, Start): `rails` before the intro, the others
past it. `run` plays a file from where it was made.

`rails` is the test for WP-12 and for the team's speed on the rails (#194, #214). It plays input by rule (see
write_rail_replay: pad 0 fires, boosts and brakes, the other pads fly stick sweeps) three times at once: with one
player, with --players whose extra players never boost or brake (rail_quiet_pad), and with --players whose extra
players boost, brake and loop, also while player 0 boosts or brakes (rail_team_pad). It checks both co-op traces as above, then on
every frame player 0 flies Corneria's rail section:
  - quiet: gPathProgress, gPathVelZ and gPathTexScroll must match single player and the section must end on the same
    frame, so a player who does not boost or brake changes nothing along the path (with one player, co-op is off and
    the path takes player 0's boostSpeed alone, as upstream's);
  - team: the speed along the path must follow the rule of #194 (team_speed: the highest boostSpeed of the players
    that fly if above 0, else the lowest, the others as of the previous frame and not when they followed player 0
    there): gPathVelZ less that must be single player's gPathVelZ less its own, on every frame. Each branch of the rule
    must be flown, and players 1 and up must set the speed on --min-team frames, so the rule of player 0 alone fails
    here, and so does a rule that lets a brake beat a boost or adds two boosts.
Each extra player must have covered --min-sweep units of x and stayed in the flight box; the ones of the team run also
boosted and braked (their camDist) and looped. Quiet players still get the boost a section starts with, as every flying
player does: the rule leaves out a player that follows player 0 (#214), so they change nothing. All runs set
gInvincible: flying by rule, player 0 is shot down half way through the section.

`shots` is the test for #86. It plays one replay by rule into Corneria's all-range section (see write_shot_replay: pad 0
does not fire, the other pads sweep and fire) with gHyperLaser, which is player 0's, and with hyper lasers given to
every other player before it joins (SF64_COOP_VIEW_POKE: since #380 a player joins with its own laser strength, not
with a copy of player 0's), so every player starts with upgraded lasers, and with SF64_COOP_TRACE_STEER, because a
replay cannot aim at a wingman. Then it checks the trace:

  - at least --min-hits shots of players 1 and up hit a wingman while the radio was free; none of those hits holds an
    enemy's dmgSource or starts an enemy-hit line,
  - hits on wingmen by a boss's missiles are the control: at least --min-enemy of them start their enemy-hit line. A
    script line can take the radio on the same frame, so not every one does,
  - a ground hit of upgraded lasers leaves two marks: at least --min-ground frames have two while a player 1 and up
    has them, and none has two once those players are back on single lasers. Player 0 keeps gHyperLaser and does not
    fire, so a shot that read player 0's lasers would show there.

`lowhealth` is the test for #87: gTeamLowHealthMsgTimer is one timer, stepped by Player_LowHealthMsg. It plays one
replay by rule (--section rails or all-range) four times, one after the other, with gInvincible and with shields held by
SF64_COOP_TRACE_SHIELDS (src/port/coop/test/player_trace.h):

  solo   one player, low: what the timer does in single player.
  low0   N players, only player 0 low.
  again  the same again.
  low1   N players, all but player 0 low.

In every run the timer must step once on a frame player 0 goes into active and on no other frame: that is the original
rate, and solo shows it. For as long as player 0 flies as in solo, low0 and low1 must also equal solo's timer and
limits; late in all-range they may part, as a U-turn stops the timer and can come a little sooner or later. low0 must
play a line at every limit that finds the radio free, and low1 none: player 0's shields decide, which is a choice no
record covers yet (NOTES.md, 2026-11-06, #87). Only a free limit counts, and each run needs one: a busy radio can refuse
the line, and what else it plays changes with a second player, so a silent limit proves nothing there. low0 and again
must have equal state hashes on every frame, RNG included, so the draws behind a line repeat. Each run is one game: this
says nothing about two clients.

`effects` is the test for #100 and #136. It flies input by rule into Corneria, on rails or with --all-range in all-range, with
SF64_COOP_EFFECT_PROBE (src/port/coop/test/effect_probe.h): each case of EFFECT_CASES places an effect on one player
and the game runs it. Each case must hit the target and nobody else, or do what EFFECT_CASES says. Player 0 is the
control: a case that does not hit it says nothing about the others. Only the spawn is forced, so this shows Corneria
running the effects of other levels, not those levels. Three cases are not effects (#136): `texline` places a textured
line and runs TexturedLine_Update; `bo-beam` and `and-reach` call the co-op test of the Bolse base's beam and of
Andross alone, for want of their boss, so they cannot hit player 0.

Stopping the game can cut the last line of the trace; only that line may be cut.
"""
import argparse
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import time
from collections import namedtuple
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "coop"))
from hash_check import GENERATED_L, describe, first_difference, read_log, write_generated_replay  # noqa: E402
from replay import FLYING as PAST_INTRO, LEVEL, MENUS, check_start, crashed, game_env, read_report, recorded_start  # noqa: E402,E501
from replay import stop_game  # noqa: E402
from run_folder import make_run_folder  # noqa: E402
EXE_CANDIDATES = [
    "build/x64/Release/Starship.exe",
    "build/x64/RelWithDebInfo/Starship.exe",
    "build/x64/Debug/Starship.exe",
    "build-cmake/Starship",
    "build-cmake/Starship.app/Contents/MacOS/Starship",
]
DATA_FILES = ["sf64.o2r", "starship.o2r", "gamecontrollerdb.txt"]

# include/sf64player.h
STATES = {0: "STANDBY", 1: "INIT", 2: "LEVEL_INTRO", 3: "ACTIVE", 4: "DOWN", 5: "U_TURN", 6: "NEXT",
          7: "LEVEL_COMPLETE", 8: "ENTER_WARP_ZONE", 9: "START_360", 10: "GFOX_REPAIR", 11: "ANDROSS_MOUTH",
          12: "UNK_12", 13: "VS_STANDBY"}
INIT, ACTIVE, U_TURN = 1, 3, 5
FLYING = (ACTIVE, U_TURN)
ON_RAILS, ALL_RANGE = 0, 1
ARWING = 0

# One player on one frame and one whole frame, as player_trace.c writes them.
Slot = namedtuple("Slot", "state cs x y z parked draw zpath camdist xpath ypath width shields somersault form")
Row = namedtuple("Row", "frame level mode players path pathvel scroll lowmsg radio_state radio_id lasers hits marks boost "
                 "bombs", defaults=((), ()))
Hit = namedtuple("Hit", "actor ai type source shooter")

# OSContPad.button
BUTTON_A = 0x8000
BUTTON_C_LEFT = 0x0002  # gBoostButton, src/engine/fox_game.c
BUTTON_C_DOWN = 0x0004  # gBrakeButton
BUTTON_L = 0x0020

# Input by rule counts from when player 0 flies, and each test here says where its game starts (replay.py, Start): rails
# through the intro, as the players who wait out of it are what it tests, and shots, lowhealth and effects past it.
#
# Input by rule for `rails`. Pad 0 presses A as Start.fires says, and from RAIL_INPUT_START all pads repeat RAIL_CYCLE
# frames: rail_lead on pad 0, rail_pad on the others.
RAIL_INPUT_START = 25
RAIL_CYCLE = 600
RAIL_FLIGHT = 5725  # the rail section and into all-range
RAIL_REPLAY_HEADER = 40  # ReplayHeader in src/port/coop/test/replay.c
RAIL_SETTLE = 100  # frames of the section left out of the speed check: the level starts with its own boost

# Input by rule for `shots`: pad 0 stops firing before player 0 flies and presses L for all-range (CVar
# gDebugJumpToAllRange), the other pads fire from SHOT_INPUT_START on.
SHOT_LEAD_STOP = -75
SHOT_L_AT = 65
SHOT_INPUT_START = 225
SHOT_FLIGHT = 4225
BUTTON_L = 0x0020

# dmgSource and radio lines of ActorTeamBoss_HandleDamage, src/engine/fox_hud.c
DMG_ENEMY = (2, 100)  # DMG_SRC_2, DMG_SRC_100
ENEMY_LINES = (20030, 20040, 20050)

# `lowhealth`. Player_LowHealthMsg (src/engine/fox_play.c) plays a line under 64 shields, at most every 961 frames:
# 3225 frames of flight hold three limits at the original rate. All-range needs more: flying straight ends in a U-turn
# every 500 frames or so, the timer stands still for its 111 frames, and the first limit that finds the radio free with
# two players comes late.
LOW_FLIGHT = {"rails": 3225, "all-range": 5425}
LOW_SHIELDS = 40
FULL_SHIELDS = 200
LOW_LINES = range(20304, 20310)  # gMsg_ID_20304 to gMsg_ID_20309, as gRadioMsgId holds them

# `effects`: what each case of sCases in src/port/coop/test/effect_probe.c must do to its target. "hit" is hit and no
# deflection; "deflect" is deflected and not hit; "both" is both, as a barrel roll does not stop the second test in
# Effect_Effect398_Update; "none" is neither; "hit-unless-p0" is none for player 0, hit for the others.
EFFECT_CASES = {
    "laser": "hit", "laser-roll": "deflect", "shot398": "hit", "shot398-roll": "both", "e347": "hit", "e376": "hit",
    "e395": "hit", "e399": "hit", "me369": "hit", "me370": "hit", "me371": "hit", "bo397": "hit", "bo397-roll": "none",
    "bo397-p0-roll": "hit-unless-p0", "zo374": "hit", "gorgon-beam": "hit", "texline": "hit",
    "bo-beam": "hit-unless-p0", "and-reach": "hit-unless-p0", "out": "none",
}
EFFECT_ONE_TARGET = ("out",)  # the last player only
EFFECT_FLIGHT = 3125  # 20 cases, 2 players, 40 frames each, from all-range (325 in) and with U-turns in between


def find_exe(given):
    if given:
        return Path(given).resolve()
    found = [ROOT / c for c in EXE_CANDIDATES if (ROOT / c).exists()]
    if not found:
        sys.exit("player_trace: no Starship build found; run python tools/coop/build.py --assets first, or pass --exe")
    return max(found, key=lambda p: p.stat().st_mtime)


def parse_cvar(text):
    name, _, value = text.partition("=")
    return name, int(value or 1)


def play(args):
    """Play args.replay with args.players players. Returns the trace file, or None when the run failed."""
    exe = find_exe(args.exe)
    replay = Path(args.replay).resolve()
    run_dir = make_run_folder(ROOT / "local", f"test-trace-{args.players}p-")
    for name in DATA_FILES:
        for d in (exe.parent, exe.parent.parent, ROOT / "build/x64", ROOT / "build-cmake", ROOT):
            if (d / name).exists():
                shutil.copy2(d / name, run_dir / name)
                break
        else:
            if name.endswith(".o2r"):
                sys.exit(f"player_trace: {name} not found; run python tools/coop/build.py --assets first")
    cvars = {"gCoopDebugPlayerCount": args.players, **dict(parse_cvar(c) for c in args.cvar)}
    (run_dir / "starship.cfg.json").write_text(json.dumps({"CVars": cvars}))

    report_path = run_dir / "replay-report.txt"
    start_at = getattr(args, "start", None) or recorded_start(replay)
    env = game_env(run_dir)
    env.update(start_at.env)
    env["SF64_COOP_REPLAY_PLAY"] = str(replay)
    env["SF64_COOP_REPLAY_REPORT"] = str(report_path)
    env["SF64_COOP_TRACE"] = str(run_dir / "trace.txt")
    if getattr(args, "steer", 0):
        env["SF64_COOP_TRACE_STEER"] = str(args.steer)
    if getattr(args, "shields", None):
        env["SF64_COOP_TRACE_SHIELDS"] = args.shields
        env["SF64_COOP_HASH_LOG"] = str(run_dir / "state-hash.txt")
    if getattr(args, "effect_probe", False):
        env["SF64_COOP_EFFECT_PROBE"] = str(run_dir / "effects.txt")
    if getattr(args, "pokes", None):
        env["SF64_COOP_VIEW_TRACE"] = str(run_dir / "view-trace.txt")  # the pokes come with the view trace
        env["SF64_COOP_VIEW_POKE"] = args.pokes
    print(f"player_trace: run folder {run_dir}")
    start = time.monotonic()
    proc = subprocess.Popen([str(exe)], cwd=run_dir, env=env)
    report = None
    ended_itself = True
    try:
        while report is None and proc.poll() is None and time.monotonic() - start < args.timeout:
            time.sleep(1)
            report = read_report(report_path)
    finally:
        ended_itself = stop_game(proc)
    elapsed = time.monotonic() - start
    report = report or read_report(report_path)
    if report is None:
        print(f"player_trace: FAIL, no replay report after {elapsed:.0f}s (exit code {proc.returncode}); "
              f"the game crashed, hung or does not have the replay code")
        return None
    if crashed(proc, ended_itself):
        print(f"player_trace: FAIL, CRASH: the game ended on its own with exit code {proc.returncode}, after its "
              f"report said {report['result']}")
        return None
    check_start(report, start_at)
    result = report["result"]
    print(f"player_trace: replay finished after {elapsed:.0f}s: {result}")
    if result != "PASS" and not (result == "FAIL_MISMATCH" and (args.players > 1 or args.no_checkpoints)):
        print("player_trace: FAIL, the replay did not play through")
        return None
    trace = run_dir / "trace.txt"
    if not trace.exists():
        print("player_trace: FAIL, no trace written (is the trace code in this build?)")
        return None
    return trace


def run(args):
    trace = play(args)
    return 1 if trace is None else check_trace(trace, args)


def parse_row(line):
    f = dict(kv.split("=", 1) for kv in line.split())
    players = []
    for i in range(int(f["players"])):
        s = f[f"p{i}"].split(",")
        players.append(Slot(int(s[0]), int(s[1]), float(s[2]), float(s[3]), float(s[4]), int(s[5]), int(s[6]),
                            float(s[7]), float(s[8]), float(s[9]), float(s[10]), float(s[11]), int(s[12]), int(s[13]),
                            int(s[14])))
    radio = [int(v) for v in f.get("radio", "0,0").split(",")]
    hits = [Hit(*(int(v) for v in h.split(":"))) for h in f["hits"].split(";")] if "hits" in f else []
    lasers = [int(v) for v in f.get("lasers", "0").split(",")]
    boost = tuple(float(v) for v in f["boost"].split(",")) if "boost" in f else ()
    bombs = [int(v) for v in f["bombs"].split(",")] if "bombs" in f else []  # #384
    return Row(int(f["frame"]), int(f["level"]), int(f["mode"]), players, float(f["path"]), float(f["pathvel"]),
               float(f["scroll"]), int(f.get("lowmsg", 0)), radio[0], radio[1], lasers, hits, int(f.get("marks", 0)),
               boost, bombs)


def parse(path):
    lines = path.read_text().splitlines()
    rows = []
    for n, line in enumerate(lines):
        try:
            rows.append(parse_row(line))
        except (KeyError, ValueError, IndexError):
            if n != len(lines) - 1:
                raise
            print(f"player_trace: dropped a cut-off last line: {line[:60]}")
    return rows


def position(slot):
    return slot.x, slot.y, slot.z


def longest_freeze(rows, i):
    """Most frames in a row that player i was flying and did not move while player 0 did (a pause stops both)."""
    longest = current = 0
    for a, b in zip(rows, rows[1:]):
        p, q = a[3][i], b[3][i]
        flying = all(s.state in FLYING and not s.parked for s in (p, q))
        if flying and position(p) == position(q) and position(a[3][0]) != position(b[3][0]):
            current += 1
            longest = max(longest, current)
        else:
            current = 0
    return longest


def longest_shown_parked(rows, i):
    """Most frames in a row that player i was parked and still drawn."""
    longest = current = 0
    for row in rows:
        slot = row[3][i]
        current = current + 1 if slot.parked and slot.draw else 0
        longest = max(longest, current)
    return longest


def frames_flown_on(rows, i):
    """Most frames player i stayed in after player 0 stopped flying. None when player 0 did not stop after the join."""
    joined = False
    longest = None
    current = 0
    for row in rows:
        slot = row.players[i]
        joined = joined or (slot.state == ACTIVE and not slot.parked)
        if not joined or row.players[0].state in FLYING:
            current = 0
            continue
        longest = max(longest or 0, current)
        current = 0 if slot.parked else current + 1
        longest = max(longest, current)
    return longest


def first_attempt(rows):
    """Only the first attempt at the level: the frame count starts over after a restart. It also does when Start ends an
    intro, as a game started past its intro has it do. Nobody has flown then, so what came before is left out."""
    first = []
    for r in rows:
        if first and r.frame < first[-1].frame:
            if any(row.players[0].state in FLYING for row in first):
                break
            first = []
        first.append(r)
    return first


def rail_rows(rows):
    """Frames of the first attempt that player 0 flies on rails in an Arwing."""
    return [r for r in first_attempt(rows) if r.mode == ON_RAILS and r.players[0].state == ACTIVE and
            r.players[0].form == ARWING]


def flying(slot):
    return slot.state == ACTIVE and not slot.parked


def first_active(rows, i, mode):
    return next((r.frame for r in rows if r.mode == mode and flying(r.players[i])), None)


def check_extra_player(rows, i, args):
    """Return the rule results for extra player i: a list of (text, passed)."""
    first = first_attempt(rows)
    restarts = [b for a, b in zip(rows, rows[1:]) if b.frame < a.frame]  # the frame count starts over
    p0_flies = next((r.frame for r in first if r.players[0].state == ACTIVE), None)
    before = [r for r in first if p0_flies is None or r.frame < p0_flies]
    rails = rail_rows(rows)
    joined_rails = [r for r in rails if flying(r.players[i])]
    off_path = sum(1 for r in joined_rails if (r.players[i].zpath, r.players[i].xpath, r.players[i].ypath) !=
                   (r.players[0].zpath, r.players[0].xpath, r.players[0].ypath))
    not_p0 = sum(1 for r in rails if r.path != r.players[0].zpath)
    other_rails = [r for r in first if r.mode == ON_RAILS and r.players[0].form != ARWING]
    p0_360 = next((r.frame for r in first if r.mode == ALL_RANGE and r.players[0].state == ACTIVE), None)
    pi_360 = first_active(first, i, ALL_RANGE)
    p0_rails = rails[0].frame if rails else None
    pi_rails = first_active(rails, i, ON_RAILS)
    active = [r.players[i] for r in first if flying(r.players[i])]
    moves = [math.dist(position(a), position(b)) for a, b in zip(active, active[1:])]
    avg = sum(moves) / len(moves) if moves else 0.0
    freeze = longest_freeze(first, i)
    shown = longest_shown_parked(first, i)
    flown_on = frames_flown_on(first, i)
    left = "player 0 did not stop" if flown_on is None else f"{flown_on} frames after player 0 stopped"
    late = sum(1 for r in restarts if not r.players[i].parked and r.players[0].state != ACTIVE)
    results = [
        (f"player {i} parked until player 0 flies ({len(before)} frames)",
         all(r.players[i].parked and r.players[i].state == INIT for r in before)),
    ]
    if rails:
        results += [
            (f"player {i} active on rails on frame {pi_rails}, player 0 on {p0_rails}", pi_rails == p0_rails),
            (f"player {i} off player 0's path on {off_path} of {len(joined_rails)} rail frames", off_path == 0),
            (f"gPathProgress differs from player 0's zPath on {not_p0} of {len(rails)} rail frames", not_p0 == 0),
        ]
    if other_rails:
        results.append((f"player {i} parked on rails outside an Arwing ({len(other_rails)} frames)",
                        all(r.players[i].parked for r in other_rails)))
    if p0_360 is not None:
        results.append((f"player {i} active in all-range on frame {pi_360}, player 0 on {p0_360}", pi_360 == p0_360))
    results += [
        (f"player {i} flew {len(active)} frames (min {args.min_active})", len(active) >= args.min_active),
        (f"player {i} hidden on {sum(not s.draw for s in active)} of them", all(s.draw for s in active)),
        (f"player {i} moves {avg:.1f} per active frame (min {args.min_move})", avg > args.min_move),
        (f"player {i} still for at most {freeze} frames while player 0 moved (max {args.max_still})",
         freeze <= args.max_still),
        (f"player {i} parked: {left} (max 1)", (flown_on or 0) <= 1),
        (f"player {i} drawn while parked for at most {shown} frame(s) in a row (max 1)", shown <= 1),
        (f"player {i} parked or with player 0 after {len(restarts)} restart(s)", late == 0),
    ]
    return results


def report_results(results):
    ok = True
    for text, good in results:
        print(f"  {'PASS' if good else 'FAIL'}  {text}")
        ok = ok and good
    return ok


def check_trace(path, args):
    rows = parse(path)
    if not rows:
        print("player_trace: FAIL, empty trace")
        return 1
    count = len(rows[0].players)
    print(f"player_trace: {len(rows)} frames, {count} player(s)")
    for i in range(count):
        prev = None
        print(f"  player {i}:")
        for frame, level, mode, players, *_ in rows:
            slot = players[i]
            key = (mode, slot.state, slot.parked)
            if key != prev:
                note = " parked" if slot.parked else ""
                print(f"    frame {frame:6d} level {level} mode {mode} {STATES.get(slot.state, slot.state):<14} "
                      f"pos ({slot.x:.0f}, {slot.y:.0f}, {slot.z:.0f}){note}")
                prev = key
    if count != args.players:
        print(f"player_trace: FAIL, the trace holds {count} player(s), expected {args.players}")
        return 1
    if count < 2:
        return 0
    ok = True
    for i in range(1, count):
        ok = report_results(check_extra_player(rows, i, args)) and ok
    print(f"player_trace: {'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


def rail_sweep(t, period, reach):
    """A triangle wave from -reach to reach and back."""
    phase = t % period
    half = period // 2
    return reach * (2 * phase - half) // half if phase < half else reach * (3 * half - 2 * phase) // half


def rail_pad(flight, index):
    """(button, stick_x, stick_y) of extra player `index`, `flight` frames after player 0 flies: sweeps both ways, then
    boost, brake and a loop.

    Each player's sweep has its own phase, so no two fly the same line. Player_ArwingBoost starts a loop when the stick
    goes below -50 and boost is pressed within the next few frames (src/engine/fox_play.c, gLoopDownTimers and
    gLoopBoostTimers).
    """
    if flight < RAIL_INPUT_START:
        return 0, 0, 0
    t = (flight - RAIL_INPUT_START) % RAIL_CYCLE
    stick_x = rail_sweep(t + 50 * index, 200, 70)
    stick_y = rail_sweep(t + 30 * index, 300, 40)
    button = BUTTON_A if t % 20 == 0 else 0
    if 100 <= t < 125:  # short enough that the boost meter stays below its cooldown
        button |= BUTTON_C_LEFT
    if 300 <= t < 325:
        button |= BUTTON_C_DOWN
    if 480 <= t < 490:
        stick_x, stick_y = 0, -80
        if t >= 482:
            button |= BUTTON_C_LEFT
    return button, stick_x, stick_y


def rail_quiet_pad(flight, index):
    """rail_pad without boost and brake, so without its loop too: a player who flies the rails and never changes the
    speed along the path."""
    button, stick_x, stick_y = rail_pad(flight, index)
    return button & ~(BUTTON_C_LEFT | BUTTON_C_DOWN), stick_x, stick_y


def rail_team_pad(flight, index):
    """rail_pad, and against player 0's own boost and brake (rail_lead), so that `rails` flies every branch of the
    team's speed (#194): a brake while player 0 boosts (the boost wins) and, every other cycle, a boost that starts
    before player 0's and ends first (the higher of two boosts), and a boost while player 0 brakes (the boost wins).
    rail_pad's own boost, brake and loop come when player 0 does neither."""
    button, stick_x, stick_y = rail_pad(flight, index)
    if flight < RAIL_INPUT_START:
        return button, stick_x, stick_y
    t = (flight - RAIL_INPUT_START) % RAIL_CYCLE
    odd = ((flight - RAIL_INPUT_START) // RAIL_CYCLE) % 2 == 1
    if odd and 190 <= t < 215:
        button |= BUTTON_C_LEFT
    if not odd and 203 <= t < 213:
        button |= BUTTON_C_DOWN
    if 405 <= t < 420:
        button |= BUTTON_C_LEFT
    return button, stick_x, stick_y


def rail_lead(flight):
    """Buttons of player 0, `flight` frames after it flies: a boost and a brake every cycle, so that the speed along the
    path changes and a player who does not follow it shows."""
    t = (flight - RAIL_INPUT_START) % RAIL_CYCLE
    if flight < RAIL_INPUT_START:
        return 0
    if 200 <= t < 225:
        return BUTTON_C_LEFT
    if 400 <= t < 425:
        return BUTTON_C_DOWN
    return 0


def write_pads(path, frames, pad_input, start=MENUS):
    """Write a replay in the layout of ReplayHeader and ReplayFrame in src/port/coop/test/replay.c: no checkpoints, so
    playback reports FAIL_MISMATCH at frame 0 and plays on. pad_input(flight, pad) gives (button, stick_x, stick_y),
    with flight counted from when player 0 flies in a game that starts at start. Hold and press pads get the same stick;
    press holds the buttons that went down on this frame."""
    data = bytearray(b"SFCR" + struct.pack("<III6i", 2, 20, 204, *start.seeds))
    assert len(data) == RAIL_REPLAY_HEADER
    last = [0, 0, 0, 0]
    for frame in range(frames):
        hold = bytearray()
        press = bytearray()
        for pad in range(4):
            button, stick_x, stick_y = pad_input(frame - start.active, pad)
            hold += struct.pack("<Hbb16x", button, stick_x, stick_y)
            press += struct.pack("<Hbb16x", button & ~last[pad], stick_x, stick_y)
            last[pad] = button
        data += struct.pack("<I", frame) + hold + press + bytes(40)
    path.parent.mkdir(parents=True, exist_ok=True)
    # Two runs read the file at once, so it appears complete or not at all.
    temp = path.with_name(f"{path.name}.{os.getpid()}")
    temp.write_bytes(data)
    temp.replace(path)


def rail_input(flight, pad, start):
    if pad == 0:
        return (BUTTON_A if start.fires(flight) else 0) | rail_lead(flight), 0, 0
    return rail_pad(flight, pad)


def write_rail_replay(path, frames, l_at=None, lead=None, pad_rule=rail_pad, extra=None, start=MENUS):
    """Write the input for `rails`, frames long, for a game that starts at start. Everything else counts from when
    player 0 flies. l_at adds one L on pad 0 (with CVar gDebugJumpToAllRange, the jump to all-range). lead(flight), if
    given, is (button, stick_x, stick_y) of pad 0 in place of the rule for `rails`, and pad_rule(flight, pad) the same
    for the other pads. extra(flight, pad) gives buttons to add."""
    def pad_input(flight, pad):
        if pad == 0 and lead is not None:
            button, stick_x, stick_y = lead(flight)
        elif pad == 0:
            button, stick_x, stick_y = rail_input(flight, pad, start)
            if flight == l_at:
                button |= BUTTON_L
        else:
            button, stick_x, stick_y = pad_rule(flight, pad)
        if extra is not None:
            button |= extra(flight, pad)
        return button, stick_x, stick_y

    write_pads(path, frames, pad_input, start)


def compare_path(solo, coop, args):
    """Return the rule results for path progress: `coop` (N players) against `solo` (1 player), frame by frame."""
    solo_rows = {r.frame: r for r in rail_rows(solo)}
    coop_rows = rail_rows(coop)
    both = [(solo_rows[r.frame], r) for r in coop_rows if r.frame in solo_rows]
    first, last = (both[0][1].frame, both[-1][1].frame) if both else (None, None)
    print(f"player_trace: rail section: {len(solo_rows)} frames with 1 player, {len(coop_rows)} with "
          f"{len(coop[0].players)}, {len(both)} in common (frames {first} to {last})")
    results = [(f"rail section compared on {len(both)} frames (min {args.min_rail})", len(both) >= args.min_rail)]
    if not both:
        return results
    results.append((f"rail section ends on frame {coop_rows[-1].frame}, with 1 player on {max(solo_rows)}",
                    coop_rows[-1].frame == max(solo_rows)))
    for name, get in (("gPathProgress", lambda r: r.path), ("gPathVelZ", lambda r: r.pathvel),
                      ("gPathTexScroll", lambda r: r.scroll)):
        worst = max(abs(get(a) - get(b)) for a, b in both)
        same = sum(1 for a, b in both if get(a) == get(b))
        results.append((f"{name} as in single player on {same} of {len(both)} frames, largest difference {worst:.3f} "
                        f"(max {args.max_path_diff})", worst <= args.max_path_diff))
    speeds = [r.pathvel for _, r in both[RAIL_SETTLE:]]
    results.append((f"speed along the path {min(speeds):.1f} to {max(speeds):.1f}: player 0 braked and boosted",
                    bool(speeds) and min(speeds) < 35 and max(speeds) > 45))
    a, b = both[0], both[-1]
    span = len(both) - 1
    if span:
        print(f"player_trace: path progress {a[1].path:.1f} to {b[1].path:.1f}, "
              f"{(b[1].path - a[1].path) / span:.3f} per frame; single player {(b[0].path - a[0].path) / span:.3f}")
    # Not a rule: an extra player changes the RNG and what is left of the enemies, so player 0 can be hit elsewhere.
    apart = max(math.hypot(a.players[0].x - b.players[0].x, a.players[0].y - b.players[0].y) for a, b in both)
    print(f"player_trace: player 0 at most {apart:.1f} from where it was with 1 player, in x and y")
    return results


# What decided the speed along the path on a frame, by the rule of #194 (see team_speed).
TEAM_KINDS = ("another player's boost alone", "another player's brake", "another player's boost over player 0's brake",
              "player 0's boost over another player's brake", "the higher of two boosts")


def team_speed(rows):
    """For each rail frame but the first, (row, the boostSpeed the path flew by, what decided it or None when player 0's
    own did): the rule of #194, CoopPlayers_PathBoostSpeed in src/port/coop/game/players.c. The highest boostSpeed of
    player 0 and of the players that fly (active, not parked) if it is above 0, else the lowest: a boost wins over a
    brake. Player 0 updates first and reads the others as they stood after the previous frame; one whose boostSpeed
    then was player 0's follows player 0 and adds nothing (#214), such as the boost a section starts with."""
    for prev, row in zip(rows, rows[1:]):
        own = row.boost[0]
        values = [own] + [prev.boost[i] for i in range(1, len(row.players))
                          if prev.players[i].state == ACTIVE and not prev.players[i].parked and
                          prev.boost[i] != prev.boost[0]]
        hi, lo = max(values), min(values)
        team = hi if hi > 0 else lo
        kind = None
        if team != own:
            kind = TEAM_KINDS[4 if own > 0 else 2 if (team > 0 and own < 0) else 0 if team > 0 else 1]
        elif own > 0 and lo < 0:
            kind = TEAM_KINDS[3]
        elif sum(1 for v in values if v > 0) > 1 and hi != lo:
            kind = TEAM_KINDS[4]
        yield row, team, kind


def compare_team_path(solo, coop, args):
    """Return the rule results for the speed along the path when players 1 and up boost and brake (#194): on every
    rail frame, gPathVelZ less the team's boostSpeed (team_speed) must be what single player's gPathVelZ less its own
    is on that frame; on Corneria's rails that is baseSpeed, 40. Each branch of the rule must have been flown, and
    other players than player 0 must have set the speed often enough that the rule of player 0 alone fails here."""
    solo_rail, coop_rail = rail_rows(solo), rail_rows(coop)
    if not coop_rail or not coop_rail[0].boost:
        return [("the trace holds each player's boostSpeed (boost=, src/port/coop/test/player_trace.c)", False)]
    solo_base = {row.frame: row.pathvel - team for row, team, _ in team_speed(solo_rail)}
    compared = same = by_others = 0
    worst = 0.0
    kinds = {kind: 0 for kind in TEAM_KINDS}
    for row, team, kind in team_speed(coop_rail):
        if row.frame not in solo_base:
            continue
        compared += 1
        off = abs((row.pathvel - team) - solo_base[row.frame])
        worst = max(worst, off)
        same += off <= 0.001  # the trace writes three decimals
        if kind is not None:
            kinds[kind] += 1
            by_others += team != row.boost[0]
    results = [
        (f"speed along the path by the team's boost (#194) on {same} of {compared} frames: gPathVelZ less it as in "
         f"single player less player 0's, largest difference {worst:.3f}",
         compared >= args.min_rail and same == compared),
        (f"players 1 and up set the speed on {by_others} frames (min {args.min_team})", by_others >= args.min_team),
    ]
    results += [(f"flown: {kind} on {count} frames (min 1)", count >= 1) for kind, count in kinds.items()]
    solo_end = solo_rail[-1].frame if solo_rail else "-"
    print(f"player_trace: rail section ends on frame {coop_rail[-1].frame}, with 1 player on {solo_end}")
    return results


def check_rail_flight(rows, i, args, changes_speed=True):
    """Return the rule results for what extra player i did on rails: its own flight on player 0's path. With
    changes_speed it must also have boosted, braked and looped."""
    flown = [r for r in rail_rows(rows) if flying(r.players[i])]
    if not flown:
        return [(f"player {i} flew on rails", False)]
    slots = [r.players[i] for r in flown]
    sweep = max(s.x for s in slots) - min(s.x for s in slots)
    rise = max(s.y for s in slots) - min(s.y for s in slots)
    apart = sum(abs(s.x - r.players[0].x) for s, r in zip(slots, flown)) / len(slots)
    # Player_PerformLoop has no box, only a floor. The frame a loop ends is still outside; the next one is clamped.
    outside = sum(1 for a, b in zip(slots, slots[1:]) if abs(b.x - b.xpath) > b.width + args.box_slack and
                  not a.somersault and not b.somersault)
    ahead = min(s.camdist for s in slots)
    behind = max(s.camdist for s in slots)
    loops = sum(1 for a, b in zip(slots, slots[1:]) if b.somersault and not a.somersault)
    results = [
        (f"player {i} flew {len(flown)} rail frames, to the end of the section: shields {slots[-1].shields}",
         slots[-1].shields > 0 and len(flown) == len(rail_rows(rows))),
        (f"player {i} swept {sweep:.0f} in x (min {args.min_sweep}), {rise:.0f} in y", sweep >= args.min_sweep),
        (f"player {i} {apart:.0f} from player 0 in x on average (min 100)", apart >= 100),
        (f"player {i} outside the flight box on {outside} frames, loops left out", outside == 0),
    ]
    if not changes_speed:
        return results
    return results + [
        (f"player {i} camDist {ahead:.0f} to {behind:.0f}: boosted (below -100) and braked (above 50)",
         ahead < -100 and behind > 50),
        (f"player {i} looped {loops} time(s) (min 1)", loops >= 1),
    ]


def rails(args):
    # The player count in the names: test_all.py runs rails-2 and rails-4 at the same time, and one run would replace
    # the other's replay under its game.
    team = ROOT / "local" / f"test-trace-rails-{args.players}p.sfcr"
    quiet = ROOT / "local" / f"test-trace-rails-{args.players}p-quiet.sfcr"
    args.start = LEVEL
    args.frames = args.frames or args.start.frame(RAIL_FLIGHT)
    # Pad 0 is the same in both, so single player plays either.
    write_rail_replay(team, args.frames, pad_rule=rail_team_pad, start=args.start)
    write_rail_replay(quiet, args.frames, pad_rule=rail_quiet_pad, start=args.start)
    args.no_checkpoints = True
    args.cvar = args.cvar + ["gInvincible=1"]  # flying by rule, player 0 would not live through the whole section
    runs = {"solo": {"players": 1, "replay": str(team)}, "quiet": {"replay": str(quiet)}, "team": {"replay": str(team)}}
    with ThreadPoolExecutor(max_workers=len(runs)) as pool:
        jobs = {name: pool.submit(play, argparse.Namespace(**{**vars(args), **extra})) for name, extra in runs.items()}
        traces = {name: job.result() for name, job in jobs.items()}
    if any(trace is None for trace in traces.values()):
        print("player_trace: FAIL")
        return 1
    print(f"player_trace: traces {traces['solo']}, {traces['quiet']} and {traces['team']}")
    failed = check_trace(traces["quiet"], args) | check_trace(traces["team"], args)
    solo, quiet_rows, team_rows = (parse(traces[name]) for name in ("solo", "quiet", "team"))
    print("player_trace: players 1 and up never boost or brake, so the path must be single player's:")
    ok = report_results(compare_path(solo, quiet_rows, args))
    for i in range(1, args.players):
        ok = report_results(check_rail_flight(quiet_rows, i, args, changes_speed=False)) and ok
    print("player_trace: players 1 and up boost and brake, so the team's boost sets the speed (#194):")
    ok = report_results(compare_team_path(solo, team_rows, args)) and ok
    for i in range(1, args.players):
        ok = report_results(check_rail_flight(team_rows, i, args)) and ok
    ok = ok and not failed
    print(f"player_trace: rails {'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


def shot_pad(flight, index):
    """(button, stick_x, stick_y) of extra player `index`, `flight` frames after player 0 flies: slow sweeps, a shot
    every 8 frames."""
    if flight < SHOT_INPUT_START:
        return 0, 0, 0
    t = flight - SHOT_INPUT_START
    return (BUTTON_A if t % 8 == 0 else 0), rail_sweep(t + 90 * index, 360, 50), rail_sweep(t + 40 * index, 240, 40)


def write_shot_replay(path, frames, start):
    """Write the input for `shots`."""
    def shot_input(flight, pad):
        if pad == 0:
            return (BUTTON_A if flight < SHOT_LEAD_STOP and start.fires(flight) else 0) | \
                (BUTTON_L if flight == SHOT_L_AT else 0), 0, 0
        return shot_pad(flight, pad)

    write_pads(path, frames, shot_input, start)


def read_hits(rows):
    """(n, hit) for each hit on a wingman on the frame before the wingman reads it: it stays in the trace until then."""
    for n, row in enumerate(rows):
        later = {h.actor for h in rows[n + 1].hits} if n + 1 < len(rows) else set()
        yield from ((n, hit) for hit in row.hits if hit.actor not in later)


def started_line(rows, n):
    """The radio line that started on the frame after rows[n], or None."""
    if n + 1 < len(rows) and rows[n].radio_state == 0 and rows[n + 1].radio_state != 0:
        return rows[n + 1].radio_id
    return None


def check_shots(rows, args):
    """Return (text, good) per rule of `shots`, for report_results."""
    free = [(rows[n].frame, hit, started_line(rows, n)) for n, hit in read_hits(rows) if rows[n].radio_state == 0]
    players = [h for h in free if 0 < h[1].shooter < args.players]
    enemies = [h for h in free if h[1].shooter < 0 and h[1].source in DMG_ENEMY]
    as_enemy = [h for h in players if h[1].source in DMG_ENEMY]
    enemy_line = [h for h in players if h[2] in ENEMY_LINES]
    with_line = [h for h in enemies if h[2] in ENEMY_LINES]
    pairs = [r for r in rows if r.marks >= 2]
    upgraded = [r for r in pairs if any(r.lasers[1:])]
    single = [(r.frame, r.lasers) for r in pairs if not any(r.lasers[1:])]

    def first(found):
        return f", first at frame {found[0][0]}: {found[0][1:]}" if found else ""

    return [
        (f"wingmen hit by players 1 and up, radio free: {len(players)}, need {args.min_hits}",
         len(players) >= args.min_hits),
        (f"of those, with an enemy's dmgSource: {len(as_enemy)}{first(as_enemy)}", not as_enemy),
        (f"of those, starting an enemy-hit line: {len(enemy_line)}{first(enemy_line)}", not enemy_line),
        (f"enemy hits on wingmen, radio free: {len(enemies)}, with their line: {len(with_line)}, need "
         f"{args.min_enemy}", len(with_line) >= args.min_enemy),
        (f"frames with two laser marks, players 1 and up upgraded: {len(upgraded)}, need {args.min_ground}",
         len(upgraded) >= args.min_ground),
        (f"frames with two laser marks, players 1 and up on single lasers: {len(single)}{first(single)}", not single),
    ]


def shots(args):
    replay = ROOT / "local" / "test-trace-shots.sfcr"
    args.start = PAST_INTRO
    args.frames = args.frames or args.start.frame(SHOT_FLIGHT)
    write_shot_replay(replay, args.frames, args.start)
    args.replay = str(replay)
    args.no_checkpoints = True
    args.cvar = args.cvar + ["gDebugJumpToAllRange=1", "gInvincible=1", "gHyperLaser=1"]
    # gHyperLaser is player 0's alone; the others get theirs a second into the level, after the new game's setup has
    # set everyone single, and keep it whether they have joined by then or not.
    args.pokes = ",".join(f"30:{i}:lasers:2" for i in range(1, args.players))
    trace = play(args)
    if trace is None:
        print("player_trace: FAIL")
        return 1
    print(f"player_trace: trace {trace}")
    ok = report_results(check_shots(parse(trace), args))
    print(f"player_trace: shots {'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


def low_limits(rows):
    """Frames on which the timer reached its limit: it goes back to 0 there."""
    return [b.frame for a, b in zip(rows, rows[1:]) if 0 <= b.lowmsg < a.lowmsg]


def low_steps(rows):
    """(frames with every player flying, how far the timer rose on them, the largest rise on one frame)."""
    rises = [b.lowmsg - a.lowmsg for a, b in zip(rows, rows[1:]) if all(flying(p) for p in a.players + b.players) and
             b.lowmsg > a.lowmsg]
    return len(rises), sum(rises), max(rises, default=0)


def low_off_rate(rows):
    """Frames on which the timer did not step as in single player: once if player 0 went into the frame active, not at
    all otherwise. Limits are left out."""
    return [b.frame for a, b in zip(rows, rows[1:]) if 0 <= a.lowmsg <= b.lowmsg and
            b.lowmsg - a.lowmsg != int(a.players[0].state == ACTIVE)]


def same_flight(rows, solo):
    """The frames of rows up to where player 0's state first differs from single player."""
    states = {r.frame: r.players[0].state for r in solo}
    same = []
    for r in rows:
        if states.get(r.frame) != r.players[0].state:
            break
        same.append(r)
    return same


def low_free(rows):
    """Limits that found the radio free: it was idle on the frame before."""
    return [b.frame for a, b in zip(rows, rows[1:]) if 0 <= b.lowmsg < a.lowmsg and a.radio_state == 0]


def low_lines(rows):
    """Frames on which a low-health line started: the radio was idle or on another line, and took one of LOW_LINES. A
    line the radio refuses, as one with a higher priority is playing, does not show: the limit passes in silence."""
    return [b.frame for a, b in zip(rows, rows[1:]) if b.radio_id in LOW_LINES and b.radio_state != 0 and
            (a.radio_state == 0 or a.radio_id != b.radio_id)]


def check_low_timer(name, rows, solo, args):
    """Return the rule results for the timer of one co-op run against the single player run."""
    solo_timer = {r.frame: r.lowmsg for r in solo}
    shared = same_flight(rows, solo)
    same = sum(1 for r in shared if r.lowmsg == solo_timer[r.frame])
    worst = max((abs(r.lowmsg - solo_timer[r.frame]) for r in shared), default=None)
    frames, rise, step = low_steps(rows)
    rate = rise / frames if frames else 0.0
    off = low_off_rate(rows)
    limits = low_limits(shared)
    every_limit = low_limits(rows)
    solo_limits = [f for f in low_limits(solo) if shared and f <= shared[-1].frame]
    return [
        (f"{name}: timer as in single player on {same} of {len(shared)} frames with player 0's flight the same (of "
         f"{len(rows)}), largest difference {worst}", bool(shared) and same == len(shared)),
        (f"{name}: timer rose {rise} on {frames} frames with every player flying, {rate:.2f} per frame, at most {step} "
         f"(max 1)", frames > 0 and step == 1),
        (f"{name}: timer off the original rate on {len(off)} of {len(rows) - 1} frames", not off),
        # Two limits over the whole run: how long player 0's flight stays the same as in single player is not up to the
        # timer. The rule above already holds the timer to the original rate on every frame.
        (f"{name}: limits on frames {limits}, in single player {solo_limits}; in the whole run {every_limit}",
         len(every_limit) >= 2 and limits == solo_limits),
    ]


def low_shields(count, low):
    """The value of SF64_COOP_TRACE_SHIELDS for `count` players, low for those whose index is in `low`."""
    return ",".join(str(LOW_SHIELDS if i in low else FULL_SHIELDS) for i in range(count))


def lowhealth(args):
    replay = ROOT / "local" / f"test-trace-lowhealth-{args.section}.sfcr"
    args.no_checkpoints = True
    args.cvar = args.cvar + ["gInvincible=1"]  # shields stay where SF64_COOP_TRACE_SHIELDS holds them
    args.start = PAST_INTRO
    args.frames = args.frames or args.start.frame(LOW_FLIGHT[args.section])
    if args.section == "all-range":
        write_generated_replay(replay, args.frames, start=args.start)
        args.cvar = args.cvar + ["gDebugJumpToAllRange=1"]
    else:
        write_rail_replay(replay, args.frames, start=args.start)
    args.replay = str(replay)

    extra = set(range(1, args.players))
    runs = {"solo": (1, {0}), "low0": (args.players, {0}), "again": (args.players, {0}),
            "low1": (args.players, extra)}
    traces = {}
    for name, (count, low) in runs.items():
        print(f"player_trace: lowhealth: {name}, {count} player(s), shields {low_shields(count, low)}", flush=True)
        traces[name] = play(argparse.Namespace(**{**vars(args), "players": count, "shields": low_shields(count, low)}))
        if traces[name] is None:
            print("player_trace: lowhealth FAIL")
            return 1
    rows = {name: first_attempt(parse(trace)) for name, trace in traces.items()}
    print("player_trace: traces " + " ".join(str(t) for t in traces.values()))

    solo, low0, low1 = rows["solo"], rows["low0"], rows["low1"]
    solo_limits, solo_lines = low_limits(solo), low_lines(solo)
    off = low_off_rate(solo)
    results = [(f"solo: {len(solo_limits)} limits (min {args.min_limits}), lines on frames {solo_lines}",
                len(solo_limits) >= args.min_limits and bool(solo_lines)),
               (f"solo: timer off the original rate on {len(off)} of {len(solo) - 1} frames", not off)]
    for name, run_rows in (("low0", low0), ("low1", low1)):
        results += check_low_timer(name, run_rows, solo, args)
    free, lines = low_free(low0), low_lines(low0)
    results.append((f"low0: only player 0 low, radio free at limits {free}, lines on frames {lines}",
                    bool(free) and set(free) <= set(lines) <= set(low_limits(low0))))
    free, lines = low_free(low1), low_lines(low1)
    results.append((f"low1: only the others low, radio free at limits {free}, lines on frames {lines} (none allowed)",
                    bool(free) and not lines))

    names, a_rows = read_log(traces["low0"].with_name("state-hash.txt"))
    _, b_rows = read_log(traces["again"].with_name("state-hash.txt"))
    diff = first_difference(a_rows, b_rows)
    common = min(len(a_rows), len(b_rows))
    results.append((f"low0 and again: state hash equal on {common} frames" if diff is None else
                    f"low0 and again: first difference at {describe(names, diff)}",
                    diff is None and common >= args.frames - 100))
    ok = report_results(results)
    print(f"player_trace: lowhealth {'PASS' if ok else 'FAIL'}")
    return 0 if ok else 1


def effect_masks(rule, target):
    """Return (hit, deflect) that `rule` of EFFECT_CASES asks of `target`."""
    bit = 1 << target
    if rule == "hit-unless-p0":
        rule = "none" if target == 0 else "hit"
    return {"hit": (bit, 0), "deflect": (0, bit), "both": (bit, bit), "none": (0, 0)}[rule]


def check_effect_line(fields, count):
    """Return (text, passed) for one line of the probe log."""
    case, target = fields["case"], int(fields["target"])
    hit, deflect = int(fields["hit"]), int(fields["deflect"])
    want_hit, want_deflect = effect_masks(EFFECT_CASES[case], target)
    damage = [int(v) for v in fields["damage"].split(",")]
    shields = [int(v) for v in fields["shields"].split(",")]
    # A hit with damage must come off the shields of that player, unless it was out and does not update.
    took = all(shields[i] < 255 for i in range(count) if hit >> i & 1 and damage[i] > 0)
    return (f"{case:<14} target {target}: hit {hit:04b} (want {want_hit:04b}), deflect {deflect:04b} "
            f"(want {want_deflect:04b}), damage {damage}, shields {shields}",
            hit == want_hit and deflect == want_deflect and took)


def effects(args):
    # effects and effects-allrange run at the same time in test_all.py: a replay file each.
    replay = ROOT / "local" / f"test-trace-effects{'-all-range' if args.all_range else ''}.sfcr"
    args.start = PAST_INTRO
    args.frames = args.frames or args.start.frame(EFFECT_FLIGHT)
    write_generated_replay(replay, frames=args.frames, l_at=GENERATED_L if args.all_range else None, start=args.start)
    args.replay = str(replay)
    args.no_checkpoints = True
    args.effect_probe = True
    if args.all_range:
        args.cvar = args.cvar + ["gDebugJumpToAllRange=1"]
    trace = play(args)
    if trace is None:
        return 1
    log = trace.with_name("effects.txt")
    lines = log.read_text().splitlines() if log.exists() else []
    print(f"player_trace: {log}: {len(lines)} lines")
    results = []
    seen = set()
    for line in lines:
        if line == "effect done":
            continue
        fields = dict(kv.split("=", 1) for kv in line.split()[1:])
        results.append(check_effect_line(fields, args.players))
        seen.add((fields["case"], int(fields["target"])))
    for case in EFFECT_CASES:
        targets = [args.players - 1] if case in EFFECT_ONE_TARGET else range(args.players)
        results += [(f"{case} target {t} did not run", False) for t in targets if (case, t) not in seen]
    results.append(("the probe finished", "effect done" in lines))
    ok = report_results(results)
    extra = [r for r, good in results if not good]
    print(f"player_trace: effects {'PASS' if ok else 'FAIL'}: {len(results) - len(extra)} of {len(results)} lines hold")
    return 0 if ok else 1


def add_check_options(parser):
    parser.add_argument("--players", type=int, default=2, help="players the trace must hold (default 2)")
    parser.add_argument("--min-move", type=float, default=5.0)
    parser.add_argument("--min-active", type=int, default=300, help="frames each extra player must fly (default 300)")
    parser.add_argument("--max-still", type=int, default=30,
                        help="frames an extra player may stay still while player 0 moves (default 30)")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    r = sub.add_parser("run", help="play a replay with N players and check the trace")
    r.add_argument("replay", help="replay file (keep it under local/)")
    r.add_argument("--exe")
    r.add_argument("--timeout", type=int, default=600, help="seconds to wait for the replay report (default 600)")
    r.add_argument("--no-checkpoints", action="store_true",
                   help="the replay is input by rule: FAIL_MISMATCH is fine with one player too")
    r.add_argument("--cvar", action="append", default=[], metavar="NAME[=VALUE]", help="another CVar for the run")
    add_check_options(r)
    c = sub.add_parser("check", help="check an existing trace file")
    c.add_argument("trace")
    add_check_options(c)
    t = sub.add_parser("rails", help="input by rule on Corneria's rails: N players against one player")
    t.add_argument("--exe")
    t.add_argument("--timeout", type=int, default=900, help="seconds to wait for each replay report (default 900)")
    t.add_argument("--frames", type=int, help=f"replay length (default {RAIL_FLIGHT} past when player 0 flies)")
    t.add_argument("--min-rail", type=int, default=4000, help="rail frames both runs must share (default 4000)")
    t.add_argument("--min-sweep", type=float, default=600.0, help="x range each extra player must cover (default 600)")
    t.add_argument("--min-team", type=int, default=100,
                   help="frames players 1 and up must set the speed along the path on (default 100)")
    t.add_argument("--max-path-diff", type=float, default=0.0,
                   help="largest difference from single player on the rail section (default 0)")
    t.add_argument("--box-slack", type=float, default=100.0,
                   help="how far knockback may push past the box (default 100)")
    t.add_argument("--cvar", action="append", default=[], metavar="NAME[=VALUE]", help="another CVar for both runs")
    add_check_options(t)
    h = sub.add_parser("shots", help="input by rule in all-range: what the shots of players 1 and up count as")
    h.add_argument("--exe")
    h.add_argument("--timeout", type=int, default=900, help="seconds to wait for the replay report (default 900)")
    h.add_argument("--frames", type=int, help=f"replay length (default {SHOT_FLIGHT} past when player 0 flies)")
    h.add_argument("--steer", type=int, default=150, help="frames between shots carried to a wingman (default 150)")
    h.add_argument("--min-hits", type=int, default=5, help="wingman hits by players the run must hold (default 5)")
    h.add_argument("--min-enemy", type=int, default=1, help="enemy-hit lines the run must hold (default 1)")
    h.add_argument("--min-ground", type=int, default=5, help="frames with two marks the run must hold (default 5)")
    h.add_argument("--cvar", action="append", default=[], metavar="NAME[=VALUE]", help="another CVar for the run")
    h.add_argument("--players", type=int, default=2, help="players in the run (default 2)")
    w = sub.add_parser("lowhealth", help="the low-health radio timer: N players against one player")
    w.add_argument("--exe")
    w.add_argument("--timeout", type=int, default=900, help="seconds to wait for each replay report (default 900)")
    w.add_argument("--frames", type=int, help="replay length (default 3225 past when player 0 flies on rails, 5425 in "
                                              "all-range)")
    w.add_argument("--section", choices=("rails", "all-range"), default="rails",
                   help="where to fly: Corneria's rails, or all-range with gDebugJumpToAllRange (default rails)")
    w.add_argument("--min-limits", type=int, default=3, help="limits single player must reach (default 3)")
    w.add_argument("--players", type=int, default=2, help="players of the co-op runs (default 2)")
    w.add_argument("--cvar", action="append", default=[], metavar="NAME[=VALUE]", help="another CVar for every run")
    e = sub.add_parser("effects", help="input by rule on Corneria: place each effect on each player, see who it hits")
    e.add_argument("--exe")
    e.add_argument("--timeout", type=int, default=900, help="seconds to wait for the replay report (default 900)")
    e.add_argument("--frames", type=int, help=f"replay length (default {EFFECT_FLIGHT} past when player 0 flies)")
    e.add_argument("--all-range", action="store_true", help="jump to all-range first (gDebugJumpToAllRange)")
    e.add_argument("--cvar", action="append", default=[], metavar="NAME[=VALUE]", help="another CVar for the run")
    add_check_options(e)
    args = ap.parse_args()
    if args.cmd == "shots":
        sys.exit(shots(args))
    if args.cmd == "run":
        sys.exit(run(args))
    if args.cmd == "rails":
        sys.exit(rails(args))
    if args.cmd == "lowhealth":
        sys.exit(lowhealth(args))
    if args.cmd == "effects":
        sys.exit(effects(args))
    sys.exit(check_trace(Path(args.trace), args))


if __name__ == "__main__":
    main()
