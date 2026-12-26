#!/usr/bin/env python3
"""What each client of one session shows and hears, on Corneria (#30).

    python tools/coop/view_check.py                     # unattended; prints PASS or FAIL
    python tools/coop/view_check.py --section rails     # or all-range; default both

Plays one replay per section twice, with SF64_COOP_TEST_LOCAL_INDEX 0 and 1: two clients of one session. Each game
starts straight in Corneria, before its intro (replay.py, Start). Input by rule flies both players (player_trace.py),
and buttons and pokes give them different numbers, so a client that shows the wrong player shows the wrong number. Each
game writes a view trace (src/port/coop/test/view_trace.h) and a state hash log. The trace says what the client holds to
show, not what reached the screen: the boost gauge and the look of everything are for a picture, see docs/coop/QA.md.
The lives number is the one HUD number the trace takes from the draw itself (hudlives, #335); lockstep_test.py's
hud_lives checks it.

Rules, on the frames they talk about:

  camera-parked   while a client's own player is parked it looks through player 0: the same eye as client 0
  camera-own      while it flies, the client looks through it, and the two clients draw different cameras
  local-index     who a client is does not change while it looks through player 0: its controller steers by this
  hud-shield      the shield gauge holds the shields of the client's own player
  hud-bombs       the bomb counter reaches the bombs of the client's own player; it may trail for the few frames of
                  its own step (HUD_BombCounter_Draw)
  cockpit         only the client of a player in cockpit view draws the glass
  flash           a hit turns the screen red on the client of the player hit, and on no other
  shield-bar      the other player, never the own one, has a bar with its shields, and a parked player has none. In
                  all-range the bar shows exactly when the other player is ahead of the camera
  sound-own       the view change and shield alarm of a player are heard on its own client only
  sound-engine    a player who joins starts its engine, each join after leaving starts it again, and it is off while
                  the player is parked
  sound-source    all-range: a client's own player sounds from in front of its camera
  player-down     all-range: when player 1 goes down its client looks through player 0, and its engine is off, until
                  it comes back (lockstep_test.py return checks the return)
  guns            the pokes of player 1's laser guns did what they are there for: its guns moved on both clients,
                  first while it was in cockpit view on its own client, then while client 0 had it out of view; the
                  hash rule then shows that the clients stayed one game through it (#192)
  pause           pause is part of the shared game, and any player can: player 1's Start pauses both clients on the
                  same frames and player 0's resumes, then player 0's Start pauses, player 1's B does nothing, as the
                  pause menu stays player 0's, and its B resumes
  names_shown     a client marks the other player with its name wherever it draws that player's shield bar, never its
                  own (#257, #258; the owner chose the name alone as the mark). Client 1 typed CAPTAIN in the menu's
                  name box (CVar gCoopName, the name a game with no session hands to player 0) and shows player 0's;
                  client 0 has none and shows FALCO, the character's name (player 1 is the Falco of the debug player
                  count). The hash rule then shows that names on one client and none on the other, and other names
                  drawn, are one game
  speaking_mark   the speaking mark beside the name follows SF64_COOP_TEST_SPEAKING (mask 2: player 1 speaks): client 0
                  marks player 1's tag, client 1 marks none (player 0 is not speaking); a mark never appears without a
                  tag or for a slot the mask does not mark
  reticle_own     R in the pause menu (#140): player 1's R hides and shows player 1's reticle on both clients and is
                  heard on client 1 only, player 0's the same for player 0; neither touches the other's
  billboards_own  Corneria's poles, trees and facades face the eye a client draws (#140): client 0, which looks through
                  player 0, never turns one; client 1 turns some while it flies and none while it looks through player
                  0. What the game holds stays player 0's, which the hash rule shows
  hash            both clients played one game, pokes and all

Exit code 0 on PASS, 1 otherwise.
"""
import argparse
import math
import sys
from collections import namedtuple
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import hash_check  # noqa: E402
import player_trace  # noqa: E402
import replay as replay_tool  # noqa: E402
from run_folder import make_run_folder  # noqa: E402

BUTTON_B = 0x4000
BUTTON_START = 0x1000
BUTTON_C_UP = 0x0008  # U_CBUTTONS
BUTTON_R = 0x0010  # R_TRIG

# include/sfx.h
SFX_ENGINE = 0x0100F005  # NA_SE_ARWING_ENGIN_GRD
SFX_VIEW_IN = 0x4900002C  # NA_SE_VIEW_MOVE_IN
SFX_SHIELD_WARNING = 0x49008010  # NA_SE_SHIELD_WARNING0
SFX_RETICLE_ON, SFX_RETICLE_OFF = 0x49000019, 0x4900101A  # NA_SE_MAP_WINDOW_OPEN, _CLOSE
FORM_NONE = 255  # include/sf64player.h, what sPlayerNoise holds while a player has no engine sound

# Through the intro, not past it: what a client looks through while its player waits is part of what this checks.
START = replay_tool.LEVEL
ACTIVE = 1680  # level frame by which player 0 flies Corneria's rails

# The level frames things happen on. Pads press on the frame given; pokes land after it.
POKE_NUMBERS = ACTIVE + 60
PRESS_P1_VIEW = (ACTIVE + 200, ACTIVE + 320)
PRESS_P0_VIEW = (ACTIVE + 420, ACTIVE + 540)
# Player 0's laser guns slide out while he is in cockpit view: the game that looks through him does not draw his wings,
# the other does, and what the draw writes into the player must not part their hashes (#192).
GUNS_OUT = ACTIVE + 450
# Player 1's laser guns slide out a step a frame, one poke each, and Player_Shoot moves them back by 0.5 a frame after
# that (#192). First while player 1 is in cockpit view: its own client draws the cockpit, not the wings. Then while
# player 0 is, with player 1 far to its left: client 0 does not see player 1 at all, and Display_Player_Update skips
# drawing it (Display_CheckPlayerVisible), as in the Corneria desync of the second Windows and Linux session. What the
# draw writes into a player must not part the hashes either way.
GUNS_P1 = (ACTIVE + 250, ACTIVE + 440)
GUNS_P1_STEPS = (-8.0, -8.5, -9.0, -9.5, -10.0)
HIT_P1 = ACTIVE + 640
HIT_P0 = ACTIVE + 700
LOW_SHIELDS = ACTIVE + 760
HIT_LOW = ACTIVE + 770
FLASH_FRAMES = 20
BOMB_STEP_FRAMES = 3
BESIDE_CAMERA = 0.05
PRESS_P1_START = ACTIVE + 800  # pauses both clients
PRESS_P0_START = ACTIVE + 830  # resumes: Start works for any player, both ways
PRESS_P0_PAUSE = ACTIVE + 845
PRESS_P1_MENU = ACTIVE + 855  # B, in the pause menu: must do nothing
PRESS_P0_RESUME = ACTIVE + 870  # B, in the pause menu
PAUSE_SPANS = 2
# R while paused (#140): player 1 hides its reticle, player 0 hides its, then each shows it again, in that order.
PRESS_R_140 = ((ACTIVE + 806, 1), (ACTIVE + 811, 0), (ACTIVE + 816, 1), (ACTIVE + 821, 0))
# #257, #258: client 1 has a typed name (player 0 is CAPTAIN, player 1 none, as a game that typed nothing holds), client 0 none.
NAMES_258 = {1: "CAPTAIN"}
NAMES_SHOWN_258 = {0: {1: "FALCO"}, 1: {0: "CAPTAIN"}}  # by client, then by player marked
# The speaking mask forced for the view trace: bit 1 (player 1) speaks, player 0 does not.
SPEAKING_TEST_MASK = 2
PAUSE_MIN_ROWS = 15
ALL_RANGE_NUMBERS = 2300  # both players fly all-range by then
ALL_RANGE_DOWN = 3060  # player 1 is ACTIVE here; a U-turn has no down check
RETURN_FRAMES = 150  # a downed player 2-4 is out this long (src/port/coop/game/players.c, COOP_RETURN_FRAMES)

SHIELDS_P0, SHIELDS_P1 = 200, 120
BOMBS_P0, BOMBS_P1 = 5, 7

# Section -> (replay frames, when L goes into all-range, from when player 0 flies). All-range ends up with both players
# flying again.
# Corneria's first poles, trees and facades come at level frame 2708 (#140), so the rails run goes on past them.
SECTIONS = {"rails": (START.level + ACTIVE + 1130, None), "all-range": (START.frame(1525), hash_check.GENERATED_L)}
TIMEOUT = 1500

Client = namedtuple("Client", "index rows by_frame")
Slot = namedtuple("Slot", "state parked shields bombs lives alternate sfx pos")
Row = namedtuple("Row", "frame mode local view eye at shield bombs cockpit fill flash bars players noise paused sfx "
                       "seen guns tags reticles turned heat hudlives speaks")


def floats(text):
    return tuple(float(v) for v in text.split(","))


def parse_row(line):
    f = dict(kv.split("=", 1) for kv in line.split())
    players = []
    i = 0
    while f"p{i}" in f:
        s = f[f"p{i}"].split(",")
        players.append(Slot(int(s[0]), int(s[1]) != 0, int(s[2]), int(s[3]), int(s[4]), int(s[5]) != 0,
                            tuple(float(v) for v in s[6:9]), tuple(float(v) for v in s[9:12])))
        i += 1
    bars = {} if f["bars"] == "-" else {int(b.split(":")[0]): float(b.split(":")[1]) for b in f["bars"].split(",")}
    sfx = [] if f["sfx"] == "-" else [(int(s.split("@")[0], 16), s.split("@")[1]) for s in f["sfx"].split(",")]
    guns = tuple(tuple(float(v) for v in g.split("/")) for g in f["guns"].split(","))
    # #257, #258 and #140; a build before them writes none of these, and the rules that read them fail on None.
    tags = None if "tags" not in f else {} if f["tags"] == "-" else {
        int(g.split(":", 1)[0]): g.split(":", 1)[1].replace("_", " ") for g in f["tags"].split(",")}
    reticles = tuple(int(v) != 0 for v in f["reticles"].split(",")) if "reticles" in f else None
    turned = tuple(int(v) for v in f["turned"].split("/")) if "turned" in f else None
    heat = None if "heat" not in f else () if f["heat"] == "-" else tuple(int(v) for v in f["heat"].split(","))
    # #335: the lives number the HUD drew, -1 for none drawn; None from a build before it.
    hudlives = None if "hudlives" not in f else -1 if f["hudlives"] == "-" else int(f["hudlives"])
    speaks = None if "speaks" not in f else frozenset() if f["speaks"] == "-" else {
        int(v) for v in f["speaks"].split(",")}
    return Row(int(f["frame"]), int(f["mode"]), int(f["local"]), int(f["view"]), floats(f["eye"]), floats(f["at"]), float(f["shield"]),
               int(f["bombs"]), int(f["cockpit"]) != 0, tuple(int(v) for v in f["fill"].split(",")), int(f["flash"]),
               bars, players, tuple(int(v) for v in f["noise"].split(",")), int(f["pause"]) != 0, sfx,
               tuple(int(v) != 0 for v in f["seen"].split(",")), guns, tags, reticles, turned, heat, hudlives, speaks)


def read_trace(index, path):
    rows = []
    lines = Path(path).read_text(encoding="utf-8", errors="replace").splitlines()
    for n, line in enumerate(lines):
        try:
            rows.append(parse_row(line))
        except (KeyError, ValueError, IndexError):
            if n != len(lines) - 1:  # stopping the game can cut the last line
                raise
    return Client(index, rows, {row.frame: row for row in rows})


def pairs(clients):
    """(row of client 0, row of client 1) of every frame both logged, in order."""
    a, b = clients
    return [(row, b.by_frame[row.frame]) for row in a.rows if row.frame in b.by_frame]


def joined(row, i=1):
    """Player i is flying, not parked."""
    return len(row.players) > i and not row.players[i].parked


def red(row):
    """A red the screen shows on this frame, from either source."""
    return row.flash > 0 or (row.fill[0] == 255 and row.fill[1] == 0 and row.fill[2] == 0 and row.fill[3] > 0)


def rule_camera_parked(clients):
    frames = [(a, b) for a, b in pairs(clients) if not joined(b)]
    wrong = [b.frame for a, b in frames if b.view != 0 or a.eye != b.eye]
    if not frames:
        return False, "player 1 was never parked"
    return not wrong, f"{len(frames) - len(wrong)} of {len(frames)} parked frames look through player 0" + \
        (f", first wrong {wrong[0]}" if wrong else "")


def rule_camera_own(clients):
    frames = [(a, b) for a, b in pairs(clients) if joined(b)]
    if not frames:
        return False, "player 1 never joined"
    wrong = [b.frame for a, b in frames if a.view != 0 or b.view != 1]
    # The join copies player 0's camera, so the first frames can be alike.
    apart = sum(1 for a, b in frames if a.eye != b.eye)
    good = apart >= len(frames) * 0.9 and not wrong
    return good, f"view right on {len(frames) - len(wrong)} of {len(frames)} frames, cameras differ on {apart}"


def rule_local_index(clients):
    wrong = [(client.index, row.frame, row.local) for client in clients for row in client.rows
             if row.local != client.index]
    parked = sum(1 for row in clients[1].rows if not joined(row))
    detail = f"client 1 stays player 1 on all its frames, {parked} of them parked"
    return not wrong, detail if not wrong else "first wrong: client {} frame {} says {}".format(*wrong[0])


def rule_hud_shield(clients):
    wrong = []
    checked = 0
    for client in clients:
        for row in client.rows:
            if row.frame <= POKE_NUMBERS + 2 or not joined(row):
                continue
            checked += 1
            shown = row.players[client.index].shields / 255.0
            if abs(row.shield - shown) > 0.01:
                wrong.append((client.index, row.frame, row.shield, shown))
    if not checked:
        return False, "no frame after the poke with both players flying"
    detail = f"{checked - len(wrong)} of {checked} frames right"
    if wrong:
        detail += ", first wrong: client {} frame {} shows {:.3f}, its player has {:.3f}".format(*wrong[0])
    return not wrong, detail


def rule_hud_bombs(clients):
    wrong = []
    checked = 0
    for client in clients:
        trailing = 0
        for row in client.rows:
            if row.frame <= POKE_NUMBERS + 90 or not joined(row):
                continue
            checked += 1
            trailing = trailing + 1 if row.bombs != row.players[client.index].bombs else 0
            if trailing > BOMB_STEP_FRAMES:
                wrong.append((client.index, row.frame, row.bombs, row.players[client.index].bombs))
    if not checked:
        return False, "no frame after the poke with both players flying"
    detail = f"{checked - len(wrong)} of {checked} frames right"
    if wrong:
        detail += ", first wrong: client {} frame {} shows {}, its player has {}".format(*wrong[0])
    return not wrong, detail


def rule_cockpit(clients):
    results = []
    good = True
    for owner in (0, 1):
        other = 1 - owner
        frames = [row.frame for row in clients[owner].rows if joined(row) and row.players[owner].alternate]
        own = sum(1 for f in frames if f in clients[owner].by_frame and clients[owner].by_frame[f].cockpit)
        leak = sum(1 for f in frames if f in clients[other].by_frame and clients[other].by_frame[f].cockpit)
        results.append(f"player {owner} in cockpit view {len(frames)} frames: own client {own}, other client {leak}")
        good = good and own >= 30 and leak == 0
    return good, "; ".join(results)


def rule_flash(clients):
    results = []
    good = True
    for hit, owner in ((HIT_P1, 1), (HIT_P0, 0)):
        window = range(hit, hit + FLASH_FRAMES)
        own = sum(1 for f in window if f in clients[owner].by_frame and red(clients[owner].by_frame[f]))
        other = sum(1 for f in window if f in clients[1 - owner].by_frame and red(clients[1 - owner].by_frame[f]))
        results.append(f"hit on player {owner}: own client {own} red frames, other client {other}")
        good = good and own >= 8 and other == 0
    return good, "; ".join(results)


def ahead_of_camera(row, other):
    """Cosine between where the camera looks and where player `other` is. All-range only: there the world z of a player
    is its trueZpos, on rails it also needs zPath, which the trace does not hold."""
    look = [a - e for a, e in zip(row.at, row.eye)]
    to = [p - e for p, e in zip(row.players[other].pos, row.eye)]
    size = math.sqrt(sum(v * v for v in look) * sum(v * v for v in to))
    return sum(a * b for a, b in zip(look, to)) / size if size else 0.0


def rule_shield_bar(clients):
    results = []
    good = True
    for client in clients:
        other = 1 - client.index
        flying = [row for row in client.rows if joined(row)]
        shown = [row for row in flying if other in row.bars]
        own = [row.frame for row in client.rows if client.index in row.bars]
        parked = [row.frame for row in client.rows if not joined(row) and row.bars]
        wrong = [row.frame for row in shown
                 if abs(row.bars[other] - min(row.players[other].shields, 255) / 255.0) > 0.01]
        # Beside the camera the two sums can round either way, so those frames say nothing.
        free_flight = [row for row in flying if row.mode == player_trace.ALL_RANGE
                       and abs(ahead_of_camera(row, other)) >= BESIDE_CAMERA]
        misplaced = [row.frame for row in free_flight if (ahead_of_camera(row, other) > 0.0) != (other in row.bars)]
        results.append(f"client {client.index}: bar on the other player on {len(shown)} of {len(flying)} flying frames,"
                       f" {len(wrong)} wrong, own {len(own)}, while parked {len(parked)},"
                       f" against the camera {len(misplaced)} of {len(free_flight)} wrong")
        enough = free_flight or len(shown) >= len(flying) * 0.5
        good = good and flying and shown and enough and not wrong and not own and not parked and not misplaced
    return bool(good), "; ".join(results)


def count_sfx(client, sfx_id, window):
    return sum(1 for f in window if f in client.by_frame for s, _ in client.by_frame[f].sfx if s == sfx_id)


def rule_sound_own(clients):
    results = []
    good = True
    for frame, owner in ((PRESS_P1_VIEW[0], 1), (PRESS_P0_VIEW[0], 0)):
        window = range(frame - 5, frame + 15)
        own, other = count_sfx(clients[owner], SFX_VIEW_IN, window), count_sfx(clients[1 - owner], SFX_VIEW_IN, window)
        results.append(f"player {owner} view change: own client {own}, other client {other}")
        good = good and own == 1 and other == 0
    window = range(HIT_LOW - 2, HIT_LOW + 10)
    own, other = count_sfx(clients[1], SFX_SHIELD_WARNING, window), count_sfx(clients[0], SFX_SHIELD_WARNING, window)
    results.append(f"player 1 shield alarm: own client {own}, other client {other}")
    return good and own == 1 and other == 0, "; ".join(results)


def joins(client):
    """Frames on which player 1 went from parked to flying."""
    return [b.frame for a, b in zip(client.rows, client.rows[1:]) if not joined(a) and joined(b)]


def rule_sound_engine(clients):
    results = []
    good = True
    for client in clients:
        frames = joins(client)
        heard = [f for f in frames if count_sfx_from(client, SFX_ENGINE, "p1", range(f - 1, f + 3))]
        # Stopping is a frame later than parking: the player parks at the start of the frame's player loop.
        running = [row.frame for prev, row in zip(client.rows, client.rows[1:])
                   if not joined(prev) and not joined(row) and row.noise[1] != FORM_NONE]
        results.append(f"client {client.index}: player 1 joined {len(frames)} times, engine started on {len(heard)},"
                       f" running on {len(running)} parked frames")
        good = good and frames and len(heard) == len(frames) and not running
    return bool(good), "; ".join(results)


def count_sfx_from(client, sfx_id, source, window):
    return sum(1 for f in window if f in client.by_frame for s, src in client.by_frame[f].sfx
               if s == sfx_id and src == source)


def rule_sound_source(clients):
    client = clients[1]
    flying = [row for row in client.rows if joined(row) and row.mode == player_trace.ALL_RANGE and row.view == 1]
    if not flying:
        return False, "player 1 never flew all-range"
    # sfxSource is view space: x to the side, z ahead (negative). Seen from its own chase camera a player is ahead.
    ahead = [row for row in flying if abs(row.players[1].sfx[0]) <= abs(row.players[1].sfx[2]) * 0.5 + 60.0]
    return len(ahead) >= len(flying) * 0.95, f"own player ahead of the camera on {len(ahead)} of {len(flying)} frames"


def rule_player_down(clients):
    client = clients[1]
    # Down on the frame after the poke, back RETURN_FRAMES later (decision 0007 rule 4, #14): out until then.
    after = [row for row in client.rows if ALL_RANGE_DOWN + 5 < row.frame <= ALL_RANGE_DOWN + RETURN_FRAMES]
    wrong = [row.frame for row in after if joined(row) or row.view != 0 or row.noise[1] != FORM_NONE]
    good = len(after) >= 20 and not wrong
    return good, f"{len(after) - len(wrong)} of {len(after)} frames after the poke: out, looks through player 0, engine off"


def pause_spans(client):
    """How many rows each pause of a client lasted, in order."""
    spans = []
    last = False
    for row in client.rows:
        if row.paused:
            if not last:
                spans.append(0)
            spans[-1] += 1
        last = row.paused
    return spans


def rule_pause(clients):
    spans = [pause_spans(client) for client in clients]
    early = [sum(1 for row in client.rows if row.paused and row.frame < PRESS_P1_START - 2) for client in clients]
    good = (len(spans[0]) == PAUSE_SPANS and spans[0] == spans[1] and min(spans[0]) >= PAUSE_MIN_ROWS and not any(early))
    return good, f"paused rows per pause on client 0 and 1: {spans[0]}, {spans[1]}; before the first press: {early[0]}, {early[1]}"


def rule_guns(clients):
    # A trace line is written before the pokes of its frame land, so a window shows from the frame after its first poke.
    windows = ((GUNS_P1[0], "in cockpit view on client 1", lambda f: clients[1].by_frame[f].players[1].alternate),
               (GUNS_P1[1], "out of view of client 0", lambda f: not clients[0].by_frame[f].seen[1]))
    results = []
    good = True
    for at, what, holds in windows:
        frames = range(at + 1, at + len(GUNS_P1_STEPS) + 1)
        if not all(f in client.by_frame for client in clients for f in frames):
            results.append(f"frames {frames[0]} to {frames[-1]} not in both traces")
            good = False
            continue
        out = [min(client.by_frame[f].guns[1][0] for f in frames) for client in clients]
        met = sum(1 for f in frames if holds(f))
        results.append(f"frames {frames[0]} to {frames[-1]}: player 1's guns out to {out[0]:g} and {out[1]:g}, "
                       f"{what} on {met} of {len(frames)}")
        good = good and max(out) <= GUNS_P1_STEPS[-1] + 0.5 and met == len(frames)
    return good, "; ".join(results)


def rule_names_shown(clients):
    """#257, #258: see the top of this file."""
    results = []
    good = True
    for client in clients:
        other = 1 - client.index
        if any(row.tags is None for row in client.rows):
            return False, f"client {client.index}: the trace has no tags (a build before #257)"
        tagged = [row for row in client.rows if other in row.tags]
        apart = [row.frame for row in client.rows if set(row.tags) != set(row.bars)]
        want = NAMES_SHOWN_258[client.index][other]
        wrong = sorted({row.tags[other] for row in tagged if row.tags[other] != want})
        own = [row.frame for row in client.rows if client.index in row.tags]
        results.append(f"client {client.index}: player {other} marked {want} on {len(tagged)} frames, apart from its "
                       f"bar on {len(apart)}, other names {wrong or 'none'}, own {len(own)}")
        good = good and len(tagged) > 0 and not apart and not wrong and not own
    return bool(good), "; ".join(results)


def rule_speaking_mark(clients):
    """The speaking mark appears only on a tagged other player whose slot the voice mask marks as speaking."""
    results = []
    good = True
    for client in clients:
        if any(row.tags is None or row.speaks is None for row in client.rows):
            return False, f"client {client.index}: the trace has no tags or speaks (a build before the speaking mark)"
        other = 1 - client.index
        want = bool(SPEAKING_TEST_MASK & (1 << other))
        tagged = [row for row in client.rows if other in row.tags]
        marked = [row for row in tagged if other in row.speaks]
        wrong = [row.frame for row in client.rows if not row.speaks <= set(row.tags) or
                 any((SPEAKING_TEST_MASK & (1 << p)) == 0 for p in row.speaks)]
        if want:
            good = good and len(tagged) > 0 and len(marked) == len(tagged) and not wrong
            detail = f"player {other} marked on {len(marked)} of {len(tagged)} tagged frames"
        else:
            good = good and not marked and not wrong
            detail = f"player {other} marked on {len(marked)} of {len(tagged)} tagged frames, mask says no"
        results.append(f"client {client.index}: {detail}; wrong {len(wrong)}")
    return bool(good), "; ".join(results)


def reticle_changes_258(client):
    """Every change of gShowReticles in a client's trace, in order: (player, now shown, the sounds of reticles on and off
    heard on that row). A paused game does not count its frames, so this goes by rows."""
    changes = []
    for prev, row in zip(client.rows, client.rows[1:]):
        for player, (was, now) in enumerate(zip(prev.reticles, row.reticles)):
            if was != now:
                heard = sum(1 for s, _ in row.sfx if s in (SFX_RETICLE_ON, SFX_RETICLE_OFF))
                changes.append((player, now, heard))
    return changes


def rule_reticle_own(clients):
    """#140: see the top of this file."""
    if any(row.reticles is None for client in clients for row in client.rows):
        return False, "the trace has no reticles (a build before #140)"
    # The presses of PRESS_R_140, in order: each flips the reticle of the player who pressed, and only its own client
    # hears it.
    want = [[(player, k >= 2, 1 if player == client.index else 0) for k, (_, player) in enumerate(PRESS_R_140)]
            for client in clients]
    got = [reticle_changes_258(client) for client in clients]
    good = got == want
    return good, f"client 0: {got[0]}; client 1: {got[1]} (player, shown, heard)"


def rule_billboards_own(clients):
    """#140: see the top of this file."""
    if any(row.turned is None for client in clients for row in client.rows):
        return False, "the trace has no turned billboards (a build before #140)"
    zero = sum(row.turned[0] for row in clients[0].rows)
    seen = [sum(row.turned[1] for row in client.rows) for client in clients]
    own = [row for row in clients[1].rows if row.view == 1 and row.turned[1] > 0]
    through_0 = sum(row.turned[0] for row in clients[1].rows if row.view == 0)
    turning = sum(1 for row in own if row.turned[0] > 0)
    good = zero == 0 and through_0 == 0 and turning > 0
    return good, (f"billboards drawn {seen[0]} and {seen[1]} times; client 0 turned {zero}; client 1 turned some on "
                  f"{turning} of {len(own)} frames it drew some through player 1, {through_0} while it looked through "
                  f"player 0")


RULES = {
    "rails": {
        "camera-parked": rule_camera_parked,
        "camera-own": rule_camera_own,
        "local-index": rule_local_index,
        "hud-shield": rule_hud_shield,
        "hud-bombs": rule_hud_bombs,
        "cockpit": rule_cockpit,
        "flash": rule_flash,
        "shield-bar": rule_shield_bar,
        "sound-own": rule_sound_own,
        "sound-engine": rule_sound_engine,
        "guns": rule_guns,
        "pause": rule_pause,
        "names_shown": rule_names_shown,
        "speaking_mark": rule_speaking_mark,
        "reticle_own": rule_reticle_own,
        "billboards_own": rule_billboards_own,
    },
    "all-range": {
        "camera-parked": rule_camera_parked,
        "camera-own": rule_camera_own,
        "local-index": rule_local_index,
        "hud-shield": rule_hud_shield,
        "shield-bar": rule_shield_bar,
        "sound-engine": rule_sound_engine,
        "sound-source": rule_sound_source,
        "player-down": rule_player_down,
        "names_shown": rule_names_shown,
        "speaking_mark": rule_speaking_mark,
    },
}


def extra_buttons(flight, pad):
    """The presses of the rails section, on top of the input by rule."""
    level = START.frame(flight) - START.level
    if pad == 1 and level in PRESS_P1_VIEW or pad == 0 and level in PRESS_P0_VIEW:
        return BUTTON_C_UP
    if pad == 1 and level == PRESS_P1_START or pad == 0 and level in (PRESS_P0_START, PRESS_P0_PAUSE):
        return BUTTON_START
    if pad == 0 and level == PRESS_P0_RESUME or pad == 1 and level == PRESS_P1_MENU:
        return BUTTON_B
    if (level, pad) in PRESS_R_140:
        return BUTTON_R
    return 0


def pokes(section):
    numbers = [f"{POKE_NUMBERS}:0:shields:{SHIELDS_P0}", f"{POKE_NUMBERS}:1:shields:{SHIELDS_P1}",
               f"{POKE_NUMBERS}:0:bombs:{BOMBS_P0}", f"{POKE_NUMBERS}:1:bombs:{BOMBS_P1}"]
    if section == "all-range":
        return ",".join([f"{ALL_RANGE_NUMBERS}:{p.split(':', 1)[1]}" for p in numbers]
                         + [f"{ALL_RANGE_DOWN}:1:down:4"])
    return ",".join(numbers + [f"{HIT_P1 - 1}:1:hit:20", f"{HIT_P0 - 1}:0:hit:20", f"{LOW_SHIELDS}:1:shields:80",
                               f"{HIT_LOW - 1}:1:hit:20", f"{GUNS_OUT}:0:guns:-10"]
                    + [f"{at + k}:1:guns:{y}" for at in GUNS_P1 for k, y in enumerate(GUNS_P1_STEPS)])


def play_section(section, exe, args):
    """Play one section with each local index. Returns a list of failures."""
    frames, l_at = SECTIONS[section]
    # A folder of its own, so that two runs at once do not write one file (#121)
    replay = make_run_folder(replay_tool.ROOT / "local", f"test-view-{section}-") / "input.sfcr"
    player_trace.write_rail_replay(replay, frames, l_at, extra=extra_buttons if section == "rails" else None,
                                   start=START)
    cvars = {"gCoopDebugPlayerCount": 2, "gInvincible": 1}
    if l_at is not None:
        cvars["gDebugJumpToAllRange"] = 1

    with ThreadPoolExecutor(max_workers=2) as pool:
        jobs = [pool.submit(hash_check.play, replay, exe, args.timeout, f"view-{section}-{index}",
                            config={"CVars": {**cvars, **({"gCoopName": NAMES_258[index]} if index in NAMES_258 else {})}},
                            start=START,
                            env_extra={"SF64_COOP_TEST_LOCAL_INDEX": str(index),
                                       "SF64_COOP_VIEW_TRACE": "view-trace.txt",
                                       "SF64_COOP_VIEW_POKE": pokes(section),
                                       "SF64_COOP_TEST_SPEAKING": str(SPEAKING_TEST_MASK)})
                for index in (0, 1)]
        results = [job.result() for job in jobs]

    if any(values is None or rows is None for values, _, rows in results):
        return [f"{section}: a run wrote no report or hash log"]
    failures = [f"{section}: client {i} did not play through: {values.get('result')}"
                for i, (values, _, _) in enumerate(results) if not hash_check.played_through(values)]
    clients = [read_trace(i, Path(values["log"]).parent / "view-trace.txt") for i, (values, _, _) in enumerate(results)]

    for name, rule in RULES[section].items():
        good, detail = rule(clients)
        print(f"view: {section}: {name}: {'ok' if good else 'FAIL'}: {detail}")
        if not good:
            failures.append(f"{section}: {name}")

    (_, names, a_rows), (_, _, b_rows) = results
    diff = hash_check.first_difference(a_rows, b_rows, frames)
    if diff is not None:
        print(f"view: {section}: hash: FAIL: {hash_check.describe(names, diff)}")
        failures.append(f"{section}: hash")
    else:
        print(f"view: {section}: hash: ok: equal on all {min(frames, len(a_rows), len(b_rows))} frames")
    return failures


def main():
    p = argparse.ArgumentParser(description="what each client shows and hears")
    p.add_argument("--section", choices=[*SECTIONS, "both"], default="both")
    p.add_argument("--exe", help="Starship executable (default: newest build found)")
    p.add_argument("--timeout", type=int, default=TIMEOUT, help="per run: give up after this many seconds")
    args = p.parse_args()

    exe = replay_tool.find_exe(args.exe)
    failures = []
    for section in SECTIONS if args.section == "both" else (args.section,):
        failures += play_section(section, exe, args)
    for f in failures:
        print(f"FAIL: {f}")
    print("view: FAIL" if failures else "view: PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
