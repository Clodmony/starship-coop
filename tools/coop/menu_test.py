#!/usr/bin/env python3
"""Tests for the co-op menu (WP-25): the menu layer without a game, then the real menu in real games.

    python tools/coop/menu_test.py                  # build coop_menu_test, run sim, udp and relay; no ROM needed
    python tools/coop/menu_test.py --game           # and the real games, every game_ scenario
    python tools/coop/menu_test.py --only game_level --no-build --exe <file>
    python tools/coop/menu_test.py --asan           # sim and udp under AddressSanitizer and UBSan; not on Windows
    python tools/coop/menu_test.py --list

sim runs src/port/coop/ui/menu.c on the real session and transport core in a virtual network: that is where the exact
checks are, of what can be chosen, of status and of ping against the transport's own numbers. udp does a shorter run over
real sockets. relay starts tools/coop/relay_server.py and does the same run through it with a room code. game starts real games with SF64_COOP_TEST_MENU (src/port/coop/test/menu_driver.h), clicks the real ImGui
widgets through ImGui's input queue and reads back what the window holds. game_level does the same up to the level
start and then compares the state hash logs frame by frame, as join_test.py does; game_level_map has a host that went
through the menus to the map first. Their games play a replay with no input after that, so no controller reaches them,
each from other seeds, and report the level through SF64_COOP_JOIN_WATCH. game_platform reads what a real menu shows for
a platform warning (decision 0010), on the host's side and the joining player's. Two games on one PC never differ in
platform, so the other side there is coop_session_test, which says what it is told to. game_leave
has player 2 leave during the level, which ends the session for everyone under lockstep (#160) while every game keeps
running, then the same games hold a second session, start again and keep every player past the time-out (#132).
game_level and game_leave print the longest gap between two session ticks (menu-stall.txt). game_names types the
players' names into the window (#258) and reads them back from both windows and from each game's own config.
game_relay runs the real windows through tools/coop/relay_server.py with a room code and no host port.
game_steam opens the real Co-op window with no Steam library next to the game: opening the window asks Steam by itself
and the section says the library is missing, a bad host Steam name is refused, and Host on Steam and Join with Steam
name report the missing library; a 17-digit Steam ID still joins as before (no Steam account is needed; the Steam
transport itself runs on a fake in steam_test.py).
game_steam_lobby starts the real game with Steam's "+connect_lobby <id>" argument and no Steam library: the Co-op
window comes up by itself with the missing-library line and stays closed after it is closed; a bad lobby ID leaves
the window closed.
game_update runs the real Co-op window against a local release server: Check for updates opens the update dialog with
release notes, an active Co-op session blocks updates, Download and install stages a package, and Restart and install
closes the game while a helper copy of the executable applies the package, keeps sf64.o2r/settings, writes
update-result.txt and exits (no restart in the test). game_remember checks that the window saves and restores the last
direct host address and port. game_lobby plays the in-game lobby with three players and the test pad: a client picks Slippy with the D-pad and turns its ship color to Crimson with D-pad right, another picks Peppy with C-down and turns its ship color to Rose with stick left, and the host starts the level with Start. game_endless, game_boss_rush and
game_arcade pick the game mode in the lobby with the mouse and start it; game_endless also checks the all-range arena in
the host's player trace. game_boss_rush_route and game_arcade_route clear every stage, including the last one, with SF64_COOP_LOCKSTEP_CLEAR
(lockstep_driver.h), check that every game stays equal through the map and the next level, read each stage advance
in the host's co-op log, and check that after the last clear both games go to the map at Venom (Andross), stay there
and start no next stage. game_split_mode picks Boss Rush in the Split tab, starts split screen, checks Meteo in
the player trace, stops it and checks the mode is Campaign again. game_split_pad starts split screen with a virtual
gamepad (SF64_COOP_TEST_VPAD): the status line names the player with the one pad, the pad's A press reaches only that
player's port in the player trace, and a live pick of the other player moves it to the other port. game_mode_reset ends an Endless session from player
2 in the level and checks the host's player trace shows the mode back at 0 (Campaign). game_avatar_name loads a picture
and a custom name in Settings, starts a session and checks the view trace: the other game draws the custom name with
`pics=` above it, while a player with no picture shows its character name alone. game_ship_color picks a preset ship
color for the host and a client in the Co-op window, starts the level and checks both view traces draw every ship
with its player's scheme while the state hashes stay equal; game_ship_model picks every game ship (ids 1 to 8) for
the host and the client in four rounds (the first also Gold and a hit flash) and checks both view traces draw each
player's model with no ship color draw; game_ship_color_solo picks Gold for a host alone in a
session and checks its view trace draws ship 0:2; game_ship_color_landmaster and game_ship_color_bluemarine pick Gold
for a host alone and start Macbeth and Aquas: the view trace shows each vehicle drawn with scheme 0:2;
game_ship_color_bluemarine_pair has host Gold and client Azure in Aquas and checks ships=0:2,1:4 and equal hashes.
game_radio_box checks the radio box and its switches in
Corneria's opening lines (human Fox with picture and typed name, human wingman with a name and no picture, a CPU
wingman, a client with pictures off and a client with names off); game_radio_box_solo checks the same Fox line for a
host alone in the session; game_radio_box_campaign checks it in single-player Campaign outside a session, with the CPU
wingmen still classic in both; game_radio_box_boss checks the Andross boss radio line keeps the classic portrait and
has no player label.

Prints one line per scenario and a RESULT line, keeps logs in local/test-menu/<stamp>/ (each game_ scenario's in a
folder of its name, #293), exits 0 only when everything passed. Each game gets its own folder under local/ with its own SHIP_HOME, removed when the run passed.
A wait on a game whose session ended, while the scenario expected it to go on, stops at the first look and prints the
last lines of that game's own co-op log (#306); a scenario that ends a session on purpose says so (Game.session_ends).
"""
import argparse
import functools
import hashlib
import io
import json
import os
import platform
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
import zipfile
import zlib
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
IS_WINDOWS = platform.system() == "Windows"
sys.path.insert(0, str(Path(__file__).resolve().parent))
import hash_check  # noqa: E402
import join_test  # noqa: E402
import net_test  # noqa: E402
import replay  # noqa: E402
import session_test  # noqa: E402

BOOT_SECONDS = 180  # three games with software rendering on a busy machine
STEP_SECONDS = 60
WINDOW_SECONDS = 15  # one click on the menu bar entry or its item: 2-3 s at 8 frames a second, more on a busy machine
WINDOW_TRIES = 2  # clicks of one toggle_window: one more when the first is lost
TIMEOUT_MS = 10000  # COOP_MENU_TIMEOUT_MS, src/port/coop/ui/menu.h
# Sets a CVar the handshake compares (src/port/coop/session/sim_cvars.c), and the name the player reads for it.
ODD_CVAR, ODD_CVAR_NAME = "gInvincible", "Invincible"
OTHER_PLATFORM = "Other platform"
PLATFORM_TEXT = rf"Different platforms: host .+, joining player {OTHER_PLATFORM}\."
LEVEL_SECONDS = 600  # from the click to enough frames in the level, three games on a busy machine
GSTATE_MAP = 4  # include/sf64thread.h
# Longer than any run: the menu takes as many frames as the machine draws while the clicks go by. Nothing here reads the
# end of the replay, the games stop once the level has run long enough.
LEVEL_REPLAY_FRAMES = 30000
# The window's status line (src/port/coop/ui/menu.c, CoopMenu_View): in a session, and in none.
IN_SESSION = re.compile(r"^(?:Hosting (?:on port \d+|on Steam|room \S+ via relay \S+)|In the session (?:at \S+|via Steam|via relay \S+) as player (\d+))")
NO_SESSION = "Not in a session."
LOG_TAIL = 12  # lines of a game's own co-op log in a failure for a session that ended (#306)


class Fail(Exception):
    pass


def expect(cond, what):
    if not cond:
        raise Fail(what)


class Game(join_test.LevelLog):
    """One real game with the menu driver on, in its own folder. With seeds it starts from them, gets no input and logs
    what join_test.py compares; press_until as in join_test.write_replay.

    in_session is what the scenario last saw (#306): the game was in a session at the end of its last wait that held,
    and the scenario has not ended that session on purpose since (a Leave click of this game, or session_ends() for an
    end another game's action brings). A wait that then sees "Not in a session." stops at once."""

    in_session = False
    player = None  # its own player number, from the status line

    def __init__(self, exe, name, out, cvars=None, seeds=None, press_until=0, env_extra=None, args=None):
        self.name = name
        self.run = replay.make_run_dir(exe, f"menu-{name}")
        self.commands = self.run / "menu-commands.txt"
        self.state = self.run / "menu-state.txt"
        self.report_path = self.run / "join-report.txt"
        self.offset = 0
        self.items = {}
        self.texts = {}
        self.focus = None
        config = {"CVars": {"gOpenMenuBar": 1, **(cvars or {})}, "Window": {"Width": 1024, "Height": 768}}
        (self.run / "starship.cfg.json").write_text(json.dumps(config, indent=4), encoding="utf-8")
        env = replay.game_env(self.run)
        env["SF64_COOP_TEST_MENU"] = str(self.run)
        # See join_test.py: on a quiet machine a Release game with no limit never showed a client's ping (#147).
        env["SF64_COOP_TEST_SPEED"] = replay.MEETING_SPEED
        env.update(env_extra or {})
        if seeds is not None:
            join_test.write_replay(self.run / "input.sfcr", LEVEL_REPLAY_FRAMES, seeds, press_until)
            env.update({"SF64_COOP_REPLAY_PLAY": str(self.run / "input.sfcr"),
                        "SF64_COOP_REPLAY_REPORT": str(self.run / "replay-report.txt"),
                        "SF64_COOP_HASH_LOG": str(self.run / "state-hash.txt"),
                        "SF64_COOP_JOIN_WATCH": "1", "SF64_COOP_JOIN_REPORT": str(self.report_path),
                        "SF64_COOP_LOCKSTEP_REPORT": str(self.run / "lockstep-report.txt")})
        if platform.system() == "Linux":
            for key, value in (("SDL_VIDEODRIVER", "offscreen"), ("SDL_AUDIODRIVER", "dummy"),
                               ("LIBGL_ALWAYS_SOFTWARE", "1"), ("GALLIUM_DRIVER", "llvmpipe")):
                env.setdefault(key, value)
        self.log = open(out / f"game-{name}.log", "wb")
        self.proc = subprocess.Popen([str(exe), *(args or [])], cwd=self.run, env=env, stdout=self.log,
                                     stderr=subprocess.STDOUT)

    def read(self):
        """Take in what the game wrote since the last look; only whole blocks count."""
        if not self.state.exists():
            return
        with open(self.state, "rb") as f:
            f.seek(self.offset)
            data = f.read()
        whole = data.rfind(b"\n") + 1
        items, texts, focus, in_block = {}, {}, None, False
        consumed = 0
        at = 0
        for line in data[:whole].decode("utf-8", "replace").split("\n")[:-1]:
            at += len(line.encode("utf-8", "replace")) + 1
            # The driver writes in text mode, so a Windows game ends each line with CR LF.
            line = line.removesuffix("\r")
            if line.startswith("error "):
                raise Fail(f"{self.name}: the driver says: {line[6:]}")
            if line.startswith("frame "):
                items, texts, focus, in_block = {}, {}, None, True
            elif line == "end" and in_block:
                self.items, self.texts, self.focus, in_block = items, texts, focus, False
                consumed = at
            elif line.startswith("item "):
                _, item, enabled, label = line.split(" ", 3)
                items[item] = (enabled == "1", label)
            elif line.startswith("text "):
                parts = line.split(" ", 2)
                texts[parts[1]] = parts[2] if len(parts) > 2 else ""
            elif line.startswith("focus "):
                focus = line.split(" ", 1)[1]
        self.offset += consumed

    def send(self, line):
        with open(self.commands, "a", encoding="utf-8") as f:
            f.write(line + "\n")

    def wait(self, test, what, seconds=STEP_SECONDS, every=0.1):
        end = time.monotonic() + seconds
        while True:
            self.read()
            result = test()
            if result:
                self.seen()
                return result
            if self.proc.poll() is not None:
                raise Fail(f"{self.name}: the game ended with code {self.proc.returncode} while waiting for {what}")
            if self.in_session and self.texts.get("status") == NO_SESSION:
                # A game in no session shows no session widgets: waiting longer could only end in the time-out (#306).
                raise Fail(f"{self.name}: the session ended while waiting for {what}; texts {self.texts}\n"
                           f"{self.log_tail()}")
            if time.monotonic() > end:
                raise Fail(f"{self.name}: no {what} after {seconds} s; texts {self.texts}, items {sorted(self.items)}")
            time.sleep(every)

    def seen(self):
        """After a wait that held: whether the game is in a session now. A closed window shows no status: no news."""
        status = self.texts.get("status")
        if status is not None:
            found = IN_SESSION.match(status)
            self.in_session = found is not None
            if found:
                self.player = int(found.group(1) or 1)

    def session_ends(self):
        """The scenario ends this game's session on purpose from here on, so a wait may see it go."""
        self.in_session = False

    def log_tail(self, lines=LOG_TAIL):
        """The last lines of the game's own co-op log of its newest session (src/port/coop/log/coop_log.h: the file
        named after its player), or of the newest one when the player is not known."""
        own = sorted(self.run.glob(f"coop-log-*-player{self.player}.txt")) if self.player else []
        logs = own or sorted(self.run.glob("coop-log-*.txt"))
        if not logs:
            return f"no co-op log in {self.run}"
        text = logs[-1].read_text(encoding="utf-8", errors="replace").splitlines()
        return f"last {min(lines, len(text))} lines of {logs[-1].name}:\n  " + "\n  ".join(text[-lines:])

    def wait_item(self, item, enabled=None, label=None, seconds=STEP_SECONDS):
        def test():
            found = self.items.get(item)
            return (found is not None and (enabled is None or found[0] == enabled) and
                    (label is None or label in found[1]))
        self.wait(test, f"widget {item} (enabled {enabled}, label {label})", seconds)

    def wait_text(self, text, pattern, seconds=STEP_SECONDS):
        return self.wait(lambda: re.search(pattern, self.texts.get(text, "")), f"text {text} matching {pattern}",
                         seconds)

    def click(self, item):
        self.wait_item(item)
        self.send(f"click {item}")
        if item == "leave":
            self.session_ends()

    def wait_focus(self, item, seconds=STEP_SECONDS):
        self.wait(lambda: self.focus == item, f"focus {item}", seconds)

    def type(self, item, text):
        self.wait_item(item)
        self.send(f"type {item} {text}")

    def key(self, name):
        self.send(f"key {name}")

    def pad(self, name):
        self.send(f"pad {name}")

    def gamepad(self, name):
        self.send(f"gamepad {name}")

    def stop(self):
        if self.proc.poll() is None:
            # Only the process this script started.
            self.proc.terminate()
            try:
                self.proc.wait(timeout=20)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        self.log.close()


def toggle_window(game):
    """Through the menu bar, as a player does. The entry has to close by itself: while it is open, it blocks the mouse
    in the window it just opened. A click is now and then lost while the game is busy: the menu bar entry does not
    open its menu, or the entry in it leaves the menu open (menu_test's game_names saw the second in a gate run).
    The click is sent once more after WINDOW_SECONDS when nothing came of it (WINDOW_TRIES is 2); a game that loses
    both fails. The frozen frames of the lockstep menu and leave scenarios at no frame limit on Windows were not a
    lost click: the DXGI backend dropped every frame (gfx_dxgi.cpp, IsFrameReady)."""
    game.wait_item("menu", seconds=BOOT_SECONDS)
    for _ in range(WINDOW_TRIES):
        game.read()
        if "open" not in game.items:
            game.send("click menu")
            try:
                game.wait(lambda g=game: "open" in g.items, "the Co-op entry in the menu bar", WINDOW_SECONDS)
            except Fail:
                if game.proc.poll() is not None:
                    raise
                continue
        game.send("click open")
        try:
            game.wait(lambda g=game: "open" not in g.items, "the Co-op entry closing", WINDOW_SECONDS)
            return
        except Fail:
            if game.proc.poll() is not None:
                raise
            continue
    raise Fail(f"{game.name}: the Co-op entry did not close after {WINDOW_TRIES} clicks; texts {game.texts}, "
               f"items {sorted(game.items)}\n{game.log_tail()}")


def join(game, port, player):
    game.click("tab-play")
    game.type("address", "127.0.0.1")
    game.type("port", port)
    game.click("join")
    game.wait_text("status", rf"In the session at 127\.0\.0\.1:{port} as player {player}\.")


def ping_of(game, row):
    return int(game.wait_text(row, r"ping (\d+) ms").group(1))


def scenario_game(args, exe, out):
    games = []

    def start(name, cvars=None):
        games.append(Game(exe, name, out, cvars))
        return games[-1]

    try:
        host, a, b = start("host"), start("a"), start("b")

        # With no session the only thing in the game is the entry: no window until a player opens it.
        for game in (host, a, b):
            game.wait(lambda g=game: "menu" in g.items, "Co-op entry in the menu bar", BOOT_SECONDS)
            expect("status" not in game.texts, f"{game.name}: the window was open at the start")
            toggle_window(game)
            game.wait_text("status", r"Not in a session\.")

        # Host and join with nothing but the widgets.
        host.type("port", "0")
        host.click("host")
        port = host.wait_text("status", r"Hosting on port (\d+), 1 of 4 players\.").group(1)
        host.wait_text("player1", r"^Player 1 \(you\): Fox(, ready)?$")
        expect("pick-falco" not in host.items, "the host is offered characters")
        join(a, port, 2)
        join(b, port, 3)
        host.wait_text("status", r", 3 of 4 players\.")
        host.wait_text("player2", r"^Player 2: no character yet")
        b.wait_text("player2", r"^Player 2: no character yet(, (?:not )?ready)?$")
        b.wait_text("player3", r"^Player 3 \(you\): no character yet(, (?:not )?ready)?$")

        # A taken character cannot be chosen: player 2 takes Falco, player 3 clicks the greyed out button.
        a.wait_item("pick-falco", enabled=True, label="Falco")
        b.wait_item("pick-falco", enabled=True, label="Falco")
        a.click("pick-falco")
        a.wait_item("pick-falco", enabled=False, label="Falco (you)")
        host.wait_text("player2", r"^Player 2: Falco")
        b.wait_text("player2", r"^Player 2: Falco(, (?:not )?ready)?$")
        b.wait_item("pick-falco", enabled=False, label="Falco (player 2)")
        b.wait_item("pick-slippy", enabled=True)
        b.click("pick-falco")
        time.sleep(2)  # a pick that went out would be answered well within this, the sim run shows how
        for game in (host, a, b):
            game.read()
        expect(re.search(r"^Player 3 \(you\): no character yet(, (?:not )?ready)?$", b.texts["player3"]),
               "a taken character was chosen")
        expect("asking" not in b.items["pick-falco"][1], "a click on a taken character asked the host")
        expect("taken" not in host.texts.get("message", ""), "a click on a taken character reached the host")
        b.click("pick-slippy")
        b.wait_item("pick-slippy", enabled=False, label="Slippy (you)")
        a.wait_item("pick-slippy", enabled=False, label="Slippy (player 3)")
        host.wait_text("player3", r"^Player 3: Slippy")

        # Ping: the host has one for each client, a client one for the host.
        pings = [ping_of(host, "player2"), ping_of(host, "player3"), ping_of(a, "player1"), ping_of(b, "player1")]
        expect(all(0 < ms < TIMEOUT_MS for ms in pings), f"pings out of range: {pings}")
        expect(" ms" not in a.texts["player3"], "a client shows a ping to another client")

        # The session goes on with the window closed: longer than the time-out, and nobody drops.
        toggle_window(host)
        host.wait(lambda: "status" not in host.texts, "the window closing")
        time.sleep(TIMEOUT_MS / 1000 + 2)
        a.read()
        expect("player3" in a.texts and "as player 2" in a.texts["status"], "a client dropped with the window closed")
        toggle_window(host)
        host.wait_text("status", r", 3 of 4 players\.")

        # Leaving frees the character.
        a.click("leave")
        a.wait_text("status", r"Not in a session\.")
        host.wait_text("status", r", 2 of 4 players\.")
        host.wait_text("message", r"Player 2 left")
        b.wait_item("pick-falco", enabled=True, label="Falco")
        b.click("pick-falco")
        host.wait_text("player3", r"^Player 3: Falco")

        # A game with another CVar is refused, and the text says what differs: the identity comes from the running game.
        a.stop()
        odd = start("odd", {ODD_CVAR: 1})
        odd.wait(lambda: "menu" in odd.items, "Co-op entry in the menu bar", BOOT_SECONDS)
        toggle_window(odd)
        odd.type("address", "127.0.0.1")
        odd.type("port", port)
        odd.click("join")
        refusal = odd.wait_text("message", ODD_CVAR_NAME).string
        odd.wait_text("status", r"Not in a session\.")
        host.wait_text("message", ODD_CVAR_NAME)
        host.wait_text("status", r", 2 of 4 players\.")

        # The host goes: the client is told, and is back at the start.
        b.session_ends()
        host.click("leave")
        host.wait_text("status", r"Not in a session\.")
        b.wait_text("status", r"Not in a session\.")
        b.wait_text("message", r"closed the connection")
        b.wait_item("join", enabled=True)
    except Fail:
        args.keep = True
        raise
    finally:
        for game in games:
            game.stop()
        if not args.keep:
            for game in games:
                shutil.rmtree(game.run, ignore_errors=True)
    return f"3 games: host, join, Falco taken and a click on it sent nothing, pings {pings} ms, refused: {refusal[:60]}"


def host_rom_options(game, seconds=5):
    """The --rom options for a probe that has to match the host's ROMs: the host's co-op log line on its identity
    (src/port/coop/session/session.c, Log_Identity) names each loaded archive as '<name> (<8 hex digits>)'. Without
    them a probe reports US 1.0 (tools/coop/sessiontest/coop_session_test.c, Id_Default), so on a PC whose archive is
    another version (US 1.1) the probe differs in the ROMs before the build or the platform the scenario checks."""
    end = time.monotonic() + seconds
    while True:
        logs = sorted(game.run.glob("coop-log-*-player1.txt")) or sorted(game.run.glob("coop-log-*.txt"))
        for path in logs:
            said = re.search(r"hosting a session; this game: .*?ROM (.*?), \d+ sim CVars",
                             path.read_text(encoding="utf-8", errors="replace"))
            if said is not None:
                roms = re.findall(r"\(([0-9A-Fa-f]{8})\)", said.group(1))
                if roms:
                    return [arg for rom in roms for arg in ("--rom", rom)]
                raise Fail(f"{game.name}: its co-op log reports no ROM data ({said.group(0)}), so a probe cannot "
                           f"match it; {game.log_tail()}")
        if time.monotonic() > end:
            raise Fail(f"{game.name}: no identity line in its co-op log; {game.log_tail()}")
        time.sleep(0.05)


def scenario_game_platform(args, exe, out):
    run = net_test.Run(args.session_program, out)
    games = []

    def start(name, env_extra=None):
        games.append(Game(exe, name, out, env_extra=env_extra))
        return games[-1]

    def bot_client(name, port, *options):
        """A client that stays until --max-seconds or the end of its session. Returns its process and result file."""
        return run.client(port, "--max-seconds", 10, *options, name=name)

    try:
        plain = start("plain")
        plain.wait(lambda: "menu" in plain.items, "Co-op entry in the menu bar", BOOT_SECONDS)
        toggle_window(plain)
        plain.wait_text("status", r"Not in a session\.")
        plain.type("port", "0")
        plain.click("host")
        port = plain.wait_text("status", r"Hosting on port (\d+), 1 of 4 players\.").group(1)
        rom = host_rom_options(plain)

        # Only the build may differ here: a bot with this game's build and ROMs differs in the platform alone.
        probe, result = bot_client("probe", port, "--build", "probe", *rom)
        run.wait(probe, STEP_SECONDS, "the probe")
        said = session_test.events(net_test.read(result), "refused")
        expect(len(said) == 1 and said[0]["diff"] == session_test.DIFF_BUILD, f"the probe got {said}")
        build = re.search(r"host (\S+), joining player probe", said[0]["text"]).group(1)
        other = ["--build", build, "--platform", OTHER_PLATFORM, *rom]

        # What the host's window shows: the client gets in, and the window says what differs.
        client, result = bot_client("client", port, *other)
        plain.wait_text("status", r", 2 of 4 players\.")
        host_view = plain.wait_text("message", rf"^Player 2 joined\. \| {PLATFORM_TEXT}").string
        client.wait(timeout=STEP_SECONDS)  # it runs out of time and exits with 1: a real host sends it no game message
        said = session_test.events(net_test.read(result), "joined")
        expect(len(said) == 1 and said[0]["diff"] == session_test.DIFF_PLATFORM, f"the client got {said}")
        plain.wait_text("status", r", 1 of 4 players\.")

        # What the joining player's window shows: in the session, with the same warning.
        plain.click("leave")
        plain.wait_text("status", r"Not in a session\.")
        bot, bot_port, _ = run.host("--max-seconds", STEP_SECONDS, *other, name="host")
        plain.type("address", "127.0.0.1")
        plain.type("port", bot_port)
        plain.click("join")
        joiner_view = plain.wait_text("message", r"^Different platforms: host Other platform, joining player ").string
        plain.wait_text("status", r"as player 2")
        plain.click("leave")
        plain.wait_text("status", r"Not in a session\.")
        run.wait(bot, STEP_SECONDS + 10, "the bot host")
    except (Fail, net_test.Fail):
        args.keep = True
        raise
    finally:
        run.stop_all()
        for game in games:
            game.stop()
        if not args.keep:
            for game in games:
                shutil.rmtree(game.run, ignore_errors=True)
    return f"1 game and bots: as host it read '{host_view}'; as joining player '{joiner_view}'; both sessions ran"


def in_level(game):
    """The driver's line for the first frame after Play_Init, None before that."""
    running = join_test.said(game.report(), "level_running")
    return running[0] if running else None


def frames_logged(game):
    with open(game.run / "state-hash.txt", "rb") as f:
        return sum(1 for line in f if not line.startswith(b"#"))  # the log holds notes too, such as "# draws"


def longest_stall(game):
    """The longest gap between two session ticks with a session open, in ms (src/port/coop/test/menu_driver.h)."""
    path = game.run / "menu-stall.txt"
    lines = path.read_text(encoding="utf-8").split() if path.exists() else []
    return int(lines[-3]) if lines else 0


def open_windows(games):
    for game in games:
        game.wait(lambda g=game: "menu" in g.items, "Co-op entry in the menu bar", BOOT_SECONDS)
        toggle_window(game)
        game.wait_text("status", r"Not in a session\.")


def host_session(host):
    host.click("tab-play")
    host.type("port", "0")
    host.click("host")
    return host.wait_text("status", r"Hosting on port (\d+), .* players\.").group(1)


def check_level(games, characters, level=join_test.LEVEL_CORNERIA, phase=0):
    """After the click: every game goes to the level and stays in the session, and the logs say it is the same level.
    Returns the frames compared and the host's report of the level."""
    host, *clients = games
    for game in games:
        game.wait_text("level", r"The level has started", LEVEL_SECONDS)
    for game in games:
        game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
    expect("start" not in host.items, "the host can start a level twice")
    for game in clients:
        expect("pick-peppy" not in game.items, "a client is offered characters in the level")

    for game in games:
        first = int(in_level(game)["frame"])
        game.wait(lambda g=game, f=first: frames_logged(g) > f + join_test.FOUND_IN_LEVEL + 20,
                  "frames enough in the level", LEVEL_SECONDS, every=2)
    host.wait_text("status", rf", {len(games)} of 4 players\.")
    for player, game in enumerate(clients, 2):
        game.wait_text("status", rf" as player {player}\.")

    for game in games:
        game.stop()
    running = in_level(host)
    for game in clients:
        join_test.check_running(game, running)
    expect(running["level"] == str(level), f"the host went to level {running['level']}, want {level}")
    expect(running["phase"] == str(phase), f"the host went to phase {running['phase']}, want {phase}")
    expect(running["players"] == str(len(games)), f"{running['players']} players in the level")
    expect(running["characters"] == characters, f"the game holds {running['characters']}")
    return join_test.check_same_level(host, clients), running


def level_run(args, games, body):
    """body with the games running; they are stopped whatever it does, and their folders go if it passed."""
    try:
        return body()
    except (Fail, join_test.Fail):
        args.keep = True
        raise
    finally:
        for game in games:
            game.stop()
        if not args.keep:
            for game in games:
                shutil.rmtree(game.run, ignore_errors=True)


def scenario_game_level(args, exe, out):
    """Host, join and pick with nothing but the widgets, then the Start button into a level on every game."""
    host, a, b = games = [Game(exe, name, out, seeds=join_test.SEEDS[seeds])
                          for name, seeds in (("host", "host"), ("a", "client0"), ("b", "client1"))]

    def body():
        open_windows(games)
        port = host_session(host)
        host.wait_item("start", enabled=True)
        join(a, port, 2)
        join(b, port, 3)
        host.wait_text("status", r", 3 of 4 players\.")

        # Only the host has a Start button, and it stays grey while anyone who joined holds nothing.
        host.wait_item("start", enabled=False)
        a.wait_text("level", r"Waiting for the host")
        expect("start" not in a.items and "start" not in b.items, "a client has a Start button")
        host.click("start")
        time.sleep(2)  # a level start that went out would be here well within this, the sim run shows how
        for game in games:
            game.read()
        expect(re.search(r"Waiting for the host", a.texts["level"]), "a click on the grey button reached a client")
        expect("level" not in host.texts and "start" in host.items, "a click on the grey button started the level")
        a.click("pick-falco")
        host.wait_text("player2", r"^Player 2: Falco")
        a.click("ready")
        time.sleep(1)
        host.read()
        expect(not host.items["start"][0], "Start lit up with player 3 holding nothing")
        b.wait_item("pick-slippy", enabled=True)
        b.click("pick-slippy")
        host.wait_text("player3", r"^Player 3: Slippy")
        b.click("ready")
        host.wait_item("start", enabled=True)

        host.click("start")
        frames, running = check_level(games, "Fox,Falco,Slippy,-")
        stall = max(longest_stall(game) for game in games)
        return (f"3 games from Start: same hash on {frames} frames, {running['characters']}, seeds {running['seeds']}, "
                f"longest stall {stall} ms")

    return level_run(args, games, body)


LEVEL_METEO = 1  # include/sf64level.h
METEO_CHOICE = 1  # its place in the lobby's list, src/port/coop/ui/menu_game.c: sStartLevels


def scenario_game_start_level(args, exe, out):
    """The host picks the level in the lobby's dropdown (#211) with the mouse, then Start: every game goes there."""
    host, a = games = [Game(exe, name, out, seeds=join_test.SEEDS[seeds])
                       for name, seeds in (("host", "host"), ("a", "client0"))]

    def body():
        open_windows(games)
        port = host_session(host)
        host.wait_item("start", enabled=True)
        join(a, port, 2)
        host.wait_text("status", r", 2 of 4 players\.")
        host.wait_item("start-level", label="Corneria")
        expect("start-level" not in a.items, "a client is offered the dropdown of the level to start at")
        # Balance: the host picks original or co-op balance; a client has no such control.
        host.wait_item("balance", enabled=True, label="Original")
        expect("balance" not in a.items, "a client is offered the balance choice")
        host.click("balance")
        host.click("balance-1")
        host.wait_item("balance", enabled=True, label="Co-op balance")
        host.click("balance")
        host.click("balance-0")
        host.wait_item("balance", enabled=True, label="Original")

        host.click("start-level")
        host.click(f"start-level-{METEO_CHOICE}")
        host.wait_item("start-level", label="Meteo")
        a.click("pick-falco")
        host.wait_text("player2", r"^Player 2: Falco")
        a.click("ready")
        host.wait_text("player2", r"^Player 2: Falco, ping [^,]+, ready$")
        host.wait_item("start", enabled=True)

        host.click("start")
        frames, running = check_level(games, "Fox,Falco,-,-", LEVEL_METEO)
        return f"2 games from Start at Meteo: same hash on {frames} frames, {running['characters']}"

    return level_run(args, games, body)


TRAINING = 10  # include/sf64level.h


def start_mode_lobby(host, a, port, mode_name, mode_choice):
    """The host joins a client, picks the mode with the mouse and clicks Start."""
    host.wait_item("start", enabled=True)
    join(a, port, 2)
    host.wait_text("status", r", 2 of 4 players\.")
    host.wait_item("mode", label="Campaign")
    host.click("mode")
    host.click(f"mode-{mode_choice}")
    host.wait_item("mode", label=mode_name)
    expect("start-level" not in host.items, f"the campaign level dropdown is offered in {mode_name}")
    a.click("pick-falco")
    a.wait_item("pick-falco", enabled=False)
    a.click("ready")
    host.wait_text("player2", r"^Player 2: Falco, ping [^,]+, ready$")
    host.wait_item("start", enabled=True)
    host.click("start")


def scenario_game_mode(args, exe, out, mode_name, mode_choice, level, phase=0, trace_all_range=False):
    """The host picks a game mode in the lobby with the mouse, then Start: every game goes there and runs the mode."""
    trace = {"SF64_COOP_TRACE": "game-trace.txt"} if trace_all_range else None
    host, a = games = [Game(exe, name, out, seeds=join_test.SEEDS[seeds], env_extra=trace if name == "host" else None)
                       for name, seeds in (("host", "host"), ("a", "client0"))]

    def body():
        open_windows(games)
        port = host_session(host)
        start_mode_lobby(host, a, port, mode_name, mode_choice)
        frames, running = check_level(games, "Fox,Falco,-,-", level, phase)
        expect(running["seeds"] != "", "the level start carried no seeds")
        if trace_all_range:
            lines = (host.run / trace["SF64_COOP_TRACE"]).read_text(encoding="utf-8", errors="replace").splitlines()
            rows = [line for line in lines if line.startswith("frame=") and f"level={level} " in line]
            expect(any(" mode=1 " in line for line in rows), f"{mode_name} never entered the level's all-range arena")
        return f"2 games in {mode_name}: same hash on {frames} frames, level {running['level']}, phase {running['phase']}"

    return level_run(args, games, body)


# Boss Rush and Arcade stages are cleared by the lockstep driver (SF64_COOP_LOCKSTEP_CLEAR, lockstep_driver.h): after
# this many frames active in a stage, on every game on the same lockstep frame, player 0 takes the level's own fadeout
# to the map. What the mode does with the map is the check.
CLEAR_ACTIVE_FRAMES = 120
MAP_AFTER_CLEAR_FRAMES = 300


def mode_route(args, exe, out, mode_name, mode_choice, stages, transitions):
    """A mode's whole route, last stage included: hashes stay equal, the log shows each step, then both games sit
    on the map at the last stage's level with no next stage."""
    final_level = stages[-1][0]
    host, a = games = [Game(exe, name, out, seeds=join_test.SEEDS[seeds],
                           env_extra={"SF64_COOP_LOCKSTEP_CLEAR": str(CLEAR_ACTIVE_FRAMES),
                                     "SF64_COOP_LOCKSTEP_ROUTE": "1"})
                       for name, seeds in (("host", "host"), ("a", "client0"))]

    def lock_report(game):
        return join_test.read_report(game.run / "lockstep-report.txt")

    def cleared(game):
        return [(int(r["frame"]), int(r["level"])) for word, r, _ in lock_report(game)
                if word == "clear" and "frame" in r and "level" in r]

    def state_rows(game):
        try:
            return hash_check.read_log(game.run / "state-hash.txt")[1]
        except OSError:
            return []

    def on_final_map(game):
        rows = state_rows(game)
        tail = rows[-MAP_AFTER_CLEAR_FRAMES:]
        if (len(tail) != MAP_AFTER_CLEAR_FRAMES or
                not all(row[1] == GSTATE_MAP and row[2] == final_level for row in tail)):
            return False
        # join_test.check_same_level needs this many frames from the first level frame, which a short mode reaches
        # only after more frames on the map.
        try:
            first = int(in_level(game)["frame"])
            logged = frames_logged(game)
        except (Fail, KeyError, TypeError, ValueError, OSError):
            return False
        return logged >= first + join_test.FOUND_IN_LEVEL

    def body():
        open_windows(games)
        port = host_session(host)
        start_mode_lobby(host, a, port, mode_name, mode_choice)
        for game in games:
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
            game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
        clears_by_game = {}
        for game in games:
            game.wait(lambda g=game: len(cleared(g)) >= len(stages),
                      f"{len(stages)} stage clears including the last in {mode_name}", LEVEL_SECONDS, every=0.2)
            got = cleared(game)
            expect(len(got) == len(stages), f"{game.name}: {len(got)} stage clears, want {len(stages)}: {got}")
            want_levels = [level for level, _ in stages]
            expect([level for _, level in got] == want_levels,
                   f"{game.name}: cleared levels {[level for _, level in got]}, want {want_levels}")
            clears_by_game[game.name] = got
        expect(len({tuple(got) for got in clears_by_game.values()}) == 1,
               f"games cleared different stages or frames: {clears_by_game}")
        for game in games:
            game.wait(lambda g=game: on_final_map(g),
                      f"{MAP_AFTER_CLEAR_FRAMES} map frames at level {final_level} after the last clear and enough "
                      f"frames for the hash check", LEVEL_SECONDS, every=0.5)
        host.wait_text("status", r", 2 of 4 players\.")
        a.wait_text("status", r" as player 2\.")
        for game in games:
            game.stop()
        running = in_level(host)
        for game in games[1:]:
            join_test.check_running(game, running)
        frames = join_test.check_same_level(host, games[1:])
        logs = sorted(host.run.glob("coop-log-*-player1.txt"))
        text = logs[-1].read_text(encoding="utf-8", errors="replace") if logs else ""
        got = []
        for line in text.splitlines():
            found = re.search(r"stage clear, next level (\d+) phase (\d+)", line)
            if found:
                got.append((int(found.group(1)), int(found.group(2))))
        expect(len(got) == transitions, f"{len(got)} stage transitions in the log, want {transitions}: {got}")
        expect(got == stages[1:], f"stage transitions {got}, want {stages[1:]}")
        expected_places = [place for index in range(1, len(stages) + 1) for place in (f"L{index}", f"M{index}")]
        host_routes = [r for word, r, _ in lock_report(host) if word == "route"]
        expect([r.get("place") for r in host_routes] == expected_places,
               f"{host.name}: route places {[r.get('place') for r in host_routes]}, want {expected_places}")
        final_route = host_routes[-1]
        expect(final_route.get("state") == str(GSTATE_MAP), f"host: map route state {final_route.get('state')}")
        expect(final_route.get("level") == str(final_level), f"host: map route level {final_route.get('level')}")
        expect(final_route.get("phase") == str(stages[-1][1]), f"host: map route phase {final_route.get('phase')}")
        for game in games[1:]:
            routes = [r for word, r, _ in lock_report(game) if word == "route"]
            expect([r.get("place") for r in routes] == expected_places,
                   f"{game.name}: route places {[r.get('place') for r in routes]}, want {expected_places}")
            for ours, theirs in zip(host_routes, routes):
                expect({k: v for k, v in ours.items() if k != "frame"} ==
                       {k: v for k, v in theirs.items() if k != "frame"},
                       f"{game.name}: route at {ours.get('place')} differs from host: {theirs} against {ours}")
        return (f"2 games through {mode_name}: {len(stages)} stage clears including level {final_level}, "
                f"{transitions} stage transitions, then the map at level {final_level} for at least "
                f"{MAP_AFTER_CLEAR_FRAMES} frames with no next stage; same hash on {frames} frames")

    return level_run(args, games, body)


def scenario_game_boss_rush_route(args, exe, out):
    return mode_route(args, exe, out, "Boss Rush", 2,
                      [(1, 1), (2, 1), (16, 0), (9, 1)], 3)


def scenario_game_arcade_route(args, exe, out):
    return mode_route(args, exe, out, "Arcade", 3,
                      [(0, 0), (1, 0), (5, 0), (14, 0), (16, 0), (13, 0), (7, 0), (9, 0)], 7)


def scenario_game_endless(args, exe, out):
    return scenario_game_mode(args, exe, out, "Endless survival", 1, TRAINING, 0, trace_all_range=True)


def scenario_game_boss_rush(args, exe, out):
    return scenario_game_mode(args, exe, out, "Boss Rush", 2, LEVEL_METEO, 1)


def scenario_game_arcade(args, exe, out):
    return scenario_game_mode(args, exe, out, "Arcade", 3, join_test.LEVEL_CORNERIA, 0)


def scenario_game_mode_reset(args, exe, out):
    """Endless: player 2 leaves in the level, the session ends and the host alone goes back to Campaign."""
    host = Game(exe, "host", out, seeds=join_test.SEEDS["host"], env_extra={"SF64_COOP_TRACE": "game-trace.txt"})
    a = Game(exe, "a", out, seeds=join_test.SEEDS["client0"])
    games = [host, a]

    def trace_modes():
        try:
            text = (host.run / "game-trace.txt").read_text(encoding="utf-8", errors="replace")
        except OSError:
            return None
        rows = [line for line in text.splitlines() if line.startswith("frame=") and " level=10 " in line]
        return [re.search(r" game_mode=(\d+) ", line).group(1) for line in rows if " game_mode=" in line]

    def body():
        open_windows(games)
        port = host_session(host)
        start_mode_lobby(host, a, port, "Endless survival", 1)
        for game in games:
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
            game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
        host.wait(lambda: trace_modes() and any(m == "1" for m in trace_modes()),
                  "game mode 1 in Training in the player trace", LEVEL_SECONDS, every=0.2)
        a.click("leave")
        a.wait_text("status", r"Not in a session\.")
        host.wait_text("message", r"Player 2 left, so the session is over")
        host.wait_text("status", r"Not in a session\.")
        host.wait(lambda: trace_modes() and trace_modes()[-1] == "0",
                  "game mode 0 in the host's trace after the session ended", LEVEL_SECONDS, every=0.2)
        return "host alone after an Endless session ended: game_mode went from 1 to 0 (Campaign) in the player trace"

    return level_run(args, games, body)


def scenario_game_avatar_name(args, exe, out):
    """A player's picture draws above the custom name over the ship, while a player without one keeps the name alone."""
    def write_png(path):
        def chunk(kind, data):
            return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)

        width = height = 4
        raw = b"".join(b"\x00" + bytes((255, 0, 0)) * width for _ in range(height))
        path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
                         chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))

    picture = out / "avatar-test.png"
    write_png(picture)
    host = Game(exe, "host", out, seeds=join_test.SEEDS["host"],
                env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt"})
    a = Game(exe, "a", out, seeds=join_test.SEEDS["client0"],
             env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt"})
    games = [host, a]

    def trace_tags(game):
        try:
            text = (game.run / "view-trace.txt").read_text(encoding="utf-8", errors="replace")
        except OSError:
            return []
        rows = []
        for line in text.splitlines():
            fields = dict(kv.split("=", 1) for kv in line.split() if "=" in kv)
            if "tags" in fields:
                rows.append((fields.get("tags", "-"), fields.get("pics", "-"), fields.get("tagbox", "-")))
        return rows

    def has_tag(game, player, want_name, want_pic):
        for tags, pics, tagbox in trace_tags(game):
            names = {} if tags == "-" else dict(
                (int(item.split(":", 1)[0]), item.split(":", 1)[1]) for item in tags.split(","))
            avatars = [] if pics == "-" else [int(v) for v in pics.split(",")]
            boxes = {} if tagbox == "-" else {
                int(item.split(":", 1)[0]): [float(v) for v in item.split(":", 1)[1].split("/")]
                for item in tagbox.split(",")}
            box = boxes.get(player)
            if names.get(player) != want_name or (player in avatars) != want_pic or box is None or len(box) < 8:
                continue
            # The tag box holds the name and the picture together: the picture alone was 160 units tall and made a
            # square box (2/3 of the bar's width); with the name under it the box is about as tall as the bar is wide.
            stacked = (box[3] - box[1]) > 0.8 * (box[6] - box[4])
            if stacked == want_pic:
                return True
        return False

    def body():
        open_windows(games)
        host.click("tab-settings")
        host.type("name", "Captain")
        host.type("picture", str(picture))
        host.click("picture-use")
        host.wait_text("picture-message", r"Picture loaded\.")
        port = host_session(host)
        join(a, port, 2)
        a.click("pick-falco")
        a.wait_item("pick-falco", enabled=False)
        host.wait_text("player2", r"^Player 2: Falco")
        a.click("ready")
        host.wait_item("start", enabled=True)
        host.click("start")
        for game in games:
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
            game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
        host.wait(lambda: has_tag(host, 1, "FALCO", False),
                  "host trace: player 1 named FALCO without a picture", LEVEL_SECONDS, every=0.2)
        a.wait(lambda: has_tag(a, 0, "CAPTAIN", True),
               "client trace: player 0 named CAPTAIN with its picture on the tag", LEVEL_SECONDS, every=0.2)
        return "client sees CAPTAIN with its picture above the tag; host sees FALCO with no picture"

    return level_run(args, games, body)


def radio_png(path):
    """A small red PNG for the radio picture checks."""
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)

    width = height = 4
    raw = b"".join(b"\x00" + bytes((255, 0, 0)) * width for _ in range(height))
    path.write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def radio_rows(game):
    """The radio lines in a game's view trace: (speaker, portrait, text_changed, label)."""
    try:
        text = (game.run / "view-trace.txt").read_text(encoding="utf-8", errors="replace")
    except OSError:
        return []
    rows = []
    for line in text.splitlines():
        fields = dict(kv.split("=", 1) for kv in line.split() if "=" in kv)
        value = fields.get("radio", "-")
        parts = value.split(":")
        if len(parts) != 4:
            continue
        try:
            rows.append((int(parts[0]), int(parts[1]), int(parts[2]), parts[3]))
        except ValueError:
            continue
    return rows


def has_radio(game, speaker, portrait, label, text_changed=None):
    for sp, po, tx, la in radio_rows(game):
        if sp == speaker and po == portrait and la == label and (text_changed is None or tx == text_changed):
            return True
    return False


def scenario_game_radio_box(args, exe, out):
    """Radio box look (follow-ups 2-6): in Corneria's opening radio lines the view trace shows the human Fox with its
    picture and typed name, human wingmen with a picture or a missing picture, a CPU wingman with the classic portrait
    and name, and the player switches: a client with pictures off keeps the character portraits and typed names, and a
    client with names off keeps its picture and the classic labels with no player name in the message text."""
    picture = (out / "radio-avatar.png").resolve()
    radio_png(picture)
    games = [Game(exe, name, out, seeds=join_test.SEEDS[seeds], env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt"})
             for name, seeds in (("host", "host"), ("a", "client0"), ("b", "client1"))]
    host, a, b = games

    def body():
        open_windows(games)
        host.click("tab-settings")
        host.type("name", "Captain")
        host.type("picture", str(picture))
        host.click("picture-use")
        host.wait_text("picture-message", r"Picture loaded\.")
        # a flies Falco with a typed name and no picture; pictures are off, names stay on.
        a.click("tab-settings")
        a.type("name", "Wing")
        a.click("player-pictures")
        # b flies Slippy with a picture and no typed name; names are off, pictures stay on.
        b.click("tab-settings")
        b.type("picture", str(picture))
        b.click("picture-use")
        b.wait_text("picture-message", r"Picture loaded\.")
        b.click("player-names")
        port = host_session(host)
        join(a, port, 2)
        a.wait_item("pick-falco", enabled=True)
        a.click("pick-falco")
        a.wait_item("pick-falco", enabled=False)
        a.click("ready")
        join(b, port, 3)
        b.wait_item("pick-slippy", enabled=True)
        b.click("pick-slippy")
        b.wait_item("pick-slippy", enabled=False)
        b.click("ready")
        host.wait_text("player2", r"^Player 2: WING, Falco, ping [^,]+, ready")
        host.wait_text("player3", r"^Player 3: Slippy, ping [^,]+, ready")
        host.wait_item("start", enabled=True)
        host.click("start")
        for game in games:
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
            game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
        # Host: both switches on. Fox (RCID_FOX 0) has CAPTAIN's picture and name, Falco (10) has WING's name and no
        # picture, Slippy (20) is human with its picture and classic label, Peppy (30) is CPU with the classic look.
        host.wait(lambda: has_radio(host, 0, 0, "CAPTAIN", 0),
                  "host trace: Fox radio line with CAPTAIN's picture and name", LEVEL_SECONDS, every=0.2)
        host.wait(lambda: has_radio(host, 10, -1, "WING", 1),
                  "host trace: Falco radio line with WING's name in the text and no picture", LEVEL_SECONDS, every=0.2)
        host.wait(lambda: has_radio(host, 20, 2, "SLIPPY", 0),
                  "host trace: Slippy radio line with Slippy's picture and label", LEVEL_SECONDS, every=0.2)
        host.wait(lambda: has_radio(host, 30, -1, "-", 0),
                  "host trace: CPU Peppy radio line with the classic look", LEVEL_SECONDS, every=0.2)
        # a: pictures off, names on. Fox keeps the character portrait with CAPTAIN's name; Falco's line text changes.
        a.wait(lambda: has_radio(a, 0, -1, "CAPTAIN", 0),
               "client a trace: Fox radio line with classic portrait and CAPTAIN's name", LEVEL_SECONDS, every=0.2)
        a.wait(lambda: has_radio(a, 10, -1, "WING", 1),
               "client a trace: Falco radio line with WING's name in the text", LEVEL_SECONDS, every=0.2)
        # b: pictures on, names off. Fox keeps its picture with the classic label; no player name in the text.
        b.wait(lambda: has_radio(b, 0, 0, "-", 0),
               "client b trace: Fox radio line with its picture, classic label and no text change",
               LEVEL_SECONDS, every=0.2)
        b.wait(lambda: has_radio(b, 20, 2, "-", 0),
               "client b trace: Slippy radio line with its picture, classic label and no text change",
               LEVEL_SECONDS, every=0.2)
        return ("radio box: host sees picture/name for Fox, name only for Falco, picture for Slippy and classic Peppy; "
                "pictures-off client keeps classic portrait with custom name; names-off client keeps picture and classic "
                "label with no name in the text")

    return level_run(args, games, body)


def scenario_game_radio_box_solo(args, exe, out):
    """Radio box in a session with one human (the host alone): in Corneria's opening Fox line the host's own picture
    and typed name show, though the game has one player, and the CPU wingmen keep the classic portrait and label."""
    picture = (out / "radio-avatar.png").resolve()
    radio_png(picture)
    host = Game(exe, "host", out, seeds=join_test.SEEDS["host"],
                env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt"})

    def body():
        open_windows([host])
        host.click("tab-settings")
        host.type("name", "Captain")
        host.type("picture", str(picture))
        host.click("picture-use")
        host.wait_text("picture-message", r"Picture loaded\.")
        host_session(host)
        host.wait_item("start", enabled=True)
        host.click("start")
        host.wait_text("level", r"The level has started", LEVEL_SECONDS)
        host.wait(lambda: in_level(host), "frame in the level", LEVEL_SECONDS)
        host.wait(lambda: has_radio(host, 0, 0, "CAPTAIN", 0),
                  "solo trace: Fox radio line with the host's picture and CAPTAIN's name", LEVEL_SECONDS, every=0.2)
        for speaker, name in ((10, "Falco"), (20, "Slippy"), (30, "Peppy")):
            host.wait(lambda sp=speaker: has_radio(host, sp, -1, "-", 0),
                      f"solo trace: {name} radio line keeps the classic look", LEVEL_SECONDS, every=0.2)
        return ("radio box solo: host alone sees its own picture and CAPTAIN in the opening Fox line; "
                "CPU Falco, Slippy and Peppy keep the classic portrait and label")

    return level_run(args, [host], body)


def scenario_game_radio_box_campaign(args, exe, out):
    """Radio box in a single-player Campaign outside a Co-op session (SF64_COOP_TEST_START_LEVEL): the picture and
    typed name chosen in Settings show on Corneria's opening Fox line, and the CPU wingmen keep the classic look."""
    picture = (out / "radio-avatar.png").resolve()
    radio_png(picture)
    host = Game(exe, "campaign", out, cvars={"gCoopName": "Captain", "gCoopPicture": str(picture)},
                env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_TEST_START_LEVEL": "0"})

    def body():
        host.wait(lambda: has_radio(host, 0, 0, "CAPTAIN", 0),
                  "campaign trace: Fox radio line with the chosen picture and CAPTAIN's name", LEVEL_SECONDS, every=0.2)
        for speaker, name in ((10, "Falco"), (20, "Slippy"), (30, "Peppy")):
            host.wait(lambda sp=speaker: has_radio(host, sp, -1, "-", 0),
                      f"campaign trace: {name} radio line keeps the classic look", LEVEL_SECONDS, every=0.2)
        return ("radio box campaign: single-player Campaign outside a session shows the chosen picture and CAPTAIN "
                "in the opening Fox line; CPU Falco, Slippy and Peppy keep the classic portrait and label")

    return level_run(args, [host], body)


def scenario_game_radio_box_boss(args, exe, out):
    """Radio box boss look (follow-up 4): in Boss Rush the Andross boss radio line (RCID_ANDROSS_RED 55) uses the
    classic boss portrait and has no player label. The lockstep clear moves past the first three stages quickly."""
    games = [Game(exe, name, out, seeds=join_test.SEEDS[seeds],
                  env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_LOCKSTEP_CLEAR": "500"})
             for name, seeds in (("host", "host"), ("a", "client0"))]
    host, a = games

    def boss_line(game):
        return (55, -1, 0, "-") in radio_rows(game)

    def body():
        open_windows(games)
        port = host_session(host)
        host.wait_item("start", enabled=True)
        join(a, port, 2)
        host.wait_text("status", r", 2 of 4 players\.")
        host.wait_item("mode", label="Campaign")
        host.click("mode")
        host.click("mode-2")
        host.wait_item("mode", label="Boss Rush")
        a.wait_item("pick-falco", enabled=True)
        a.click("pick-falco")
        a.wait_item("pick-falco", enabled=False)
        a.click("ready")
        host.wait_text("player2", r"^Player 2: Falco, ping [^,]+, ready")
        host.wait_item("start", enabled=True)
        host.click("start")
        for game in games:
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
            game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
        host.wait(lambda: boss_line(host), "host trace: Andross boss radio line with the classic portrait and no label",
                  LEVEL_SECONDS, every=0.2)
        return "radio box boss: Andross boss line (RCID_ANDROSS_RED 55) draws the classic portrait and has no player label"

    return level_run(args, games, body)


def talk_rows(game):
    """The view trace rows of a game that have the talking picture fields:
    frame -> (talk, talkdraw, radio, pics)."""
    try:
        text = (game.run / "view-trace.txt").read_text(encoding="utf-8", errors="replace")
    except OSError:
        return {}
    rows = {}
    for line in text.splitlines():
        fields = dict(kv.split("=", 1) for kv in line.split() if "=" in kv)
        if "talk" in fields and "frame" in fields:
            try:
                rows[int(fields["frame"])] = (fields["talk"], fields.get("talkdraw", "-"),
                                              fields.get("radio", "-"), fields.get("pics", "-"))
            except ValueError:
                continue
    return rows


def talk_players(talk):
    return [] if talk == "-" else [int(p) for p in talk.split(",")]


def scenario_game_picture_talk(args, exe, out):
    """Talking pictures: a player's picture flips with a squashed, moved copy every other 2 frames while voice chat
    hears that player (Endless survival, no radio lines, the speaking mask forced with SF64_COOP_TEST_SPEAKING on both
    PCs) or while that player's radio line is on screen (Corneria's opening Fox line, the host's own picture in the
    radio box); the copy draws where the picture draws (the tag over the ship, the radio box), and the setting
    Pictures move when players talk off keeps the pictures still."""
    picture = (out / "talk-avatar.png").resolve()
    radio_png(picture)
    trace = {"SF64_COOP_VIEW_TRACE": "view-trace.txt"}
    all_games = []

    def new_game(name, seed, env=None):
        game = Game(exe, name, out, seeds=join_test.SEEDS[seed], env_extra=dict(trace, **(env or {})))
        all_games.append(game)
        return game

    def stage(game, name):
        """The Settings tab: a name and the red picture."""
        game.click("tab-settings")
        game.type("name", name)
        game.type("picture", str(picture))
        game.click("picture-use")
        game.wait_text("picture-message", r"Picture loaded\.")

    def start_endless(games):
        """Host (Captain, Fox) and client (WING, Falco) into Endless survival, then 120 trace rows of it."""
        host, a = games
        port = host_session(host)
        join(a, port, 2)
        host.wait_text("status", r", 2 of 4 players\.")
        host.wait_item("mode", label="Campaign")
        host.click("mode")
        host.click("mode-1")
        host.wait_item("mode", label="Endless survival")
        a.wait_item("pick-falco", enabled=True)
        a.click("pick-falco")
        a.wait_item("pick-falco", enabled=False)
        a.click("ready")
        host.wait_text("player2", r"^Player 2: WING, Falco, ping [^,]+, ready( \[SPEAKING\])?$")
        host.wait_item("start", enabled=True)
        host.click("start")
        for game in games:
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
            game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
            game.wait(lambda g=game: len(talk_rows(g)) >= 120, "view trace rows in the level", LEVEL_SECONDS, every=0.2)

    def talk_pattern(rows, label):
        """Both players (0 and 1) speak the whole time: the copy shows on every frame of the flip's phase, none else."""
        expect(rows, f"{label}: no view trace rows with talk")
        wrong = sorted(f for f, (talk, _, _, _) in rows.items() if (talk == "0,1") != (((f // 2) & 1) == 1))
        expect(not wrong, f"{label}: {len(wrong)} frames out of step with the 2-frame flip, e.g. "
                          f"{[(f, rows[f][0]) for f in wrong[:5]]}")
        expect(any(talk == "0,1" for talk, _, _, _ in rows.values()), f"{label}: the talking copy never showed")

    def drawn_on_tag(rows, label, player):
        """The copy was drawn (talkdraw) exactly on the copy frames where that player's picture drew on the tag (pics):
        the draw call asked for the talking copy texture and drew it."""
        tag = {f for f, (_, _, _, pics) in rows.items() if player in talk_players(pics)}
        expect(tag, f"{label}: player {player}'s picture never drew on the tag (pics=)")
        want = {f for f in tag if ((f // 2) & 1) == 1}
        got = {f for f, (_, draw, _, _) in rows.items() if player in talk_players(draw)}
        missed = sorted(want - got)
        extra = sorted(got - want)
        expect(not missed and not extra, f"{label}: player {player}'s talking copy should draw on the tag's copy "
                                         f"frames: missed {missed[:5]}, extra {extra[:5]}")
        return len(got)

    def body():
        # 1. Voice chat hears both players (SF64_COOP_TEST_SPEAKING=3) in Endless survival (Training, no radio lines),
        #    and both have a picture. Each PC's screen draws the other player's picture on its tag over the ship; the
        #    local player's own picture is not drawn on its own screen while flying.
        host = new_game("voice-host", "host", {"SF64_COOP_TEST_SPEAKING": "3"})
        a = new_game("voice-a", "client0", {"SF64_COOP_TEST_SPEAKING": "3"})
        games = [host, a]
        open_windows(games)
        stage(host, "Captain")
        stage(a, "Wing")
        start_endless(games)
        host_rows = talk_rows(host)
        a_rows = talk_rows(a)
        talk_pattern(host_rows, "host (voice)")
        talk_pattern(a_rows, "client (voice)")
        expect(all(radio == "-" for _, _, radio, _ in host_rows.values()),
               "host (voice): a radio line ran in Training, so voice chat is not shown to be the trigger")
        host_drawn = drawn_on_tag(host_rows, "host (voice)", 1)
        client_drawn = drawn_on_tag(a_rows, "client (voice)", 0)
        for game in games:
            game.stop()

        # 2. The setting off, unticked on both PCs' Settings tab: the same forced voice chat, no flip, no copy drawn.
        host = new_game("off-host", "host", {"SF64_COOP_TEST_SPEAKING": "3"})
        a = new_game("off-a", "client0", {"SF64_COOP_TEST_SPEAKING": "3"})
        games = [host, a]
        open_windows(games)
        stage(host, "Captain")
        stage(a, "Wing")
        for game in games:
            game.wait_item("picture-talk", enabled=True, label="Pictures move when players talk")
            game.click("picture-talk")
        start_endless(games)
        for game, label, player in ((host, "host (setting off)", 1), (a, "client (setting off)", 0)):
            rows = talk_rows(game)
            shown = sorted(f for f, (talk, draw, _, _) in rows.items() if talk != "-" or draw != "-")
            expect(rows and not shown, f"{label}: talk shows {[(f, rows[f][0], rows[f][1]) for f in shown[:5]]} "
                                        f"with the setting off")
            expect(any(player in talk_players(pics) for _, _, _, pics in rows.values()),
                   f"{label}: player {player}'s picture never drew on the tag to show it still")
        for game in games:
            game.stop()

        # 3. A radio line on screen: the host alone in Corneria (no voice chat, no forced speaking mask). The opening
        #    Fox line draws the host's own picture in the radio box; the trace's radio= field names the picture drawn
        #    with the line, and the copy shows and draws on the alternate 2-frame phase of exactly those frames.
        host = new_game("radio-host", "host")
        open_windows([host])
        stage(host, "Captain")
        host_session(host)
        host.wait_item("start", enabled=True)
        host.click("start")
        host.wait_text("level", r"The level has started", LEVEL_SECONDS)
        host.wait(lambda: in_level(host), "frame in the level", LEVEL_SECONDS)

        def fox_frames():
            return {f for f, (_, _, radio, _) in talk_rows(host).items() if radio.startswith("0:0:")}

        host.wait(lambda: has_radio(host, 0, 0, "CAPTAIN", 0),
                  "solo trace: Fox radio line with the host's picture and CAPTAIN's name", LEVEL_SECONDS, every=0.2)
        # The trace is flushed every 60 frames: wait for the opening of the line (10 frames) and the steady frames
        # after it, so the copy's frames at both phases are in the file.
        host.wait(lambda: len(fox_frames()) >= 30, "solo trace: 30 frames with the Fox radio line on screen",
                  LEVEL_SECONDS, every=0.2)
        rows = talk_rows(host)
        fox = fox_frames()
        talk0 = {f for f, (talk, _, _, _) in rows.items() if 0 in talk_players(talk)}
        drawn0 = {f for f, (_, draw, _, _) in rows.items() if 0 in talk_players(draw)}
        want = {f for f in fox if ((f // 2) & 1) == 1}
        missed = sorted(want - talk0)
        extra = sorted(talk0 - want)
        expect(not missed and not extra, "solo radio: the copy should show on every other frame of the Fox line: "
                                         f"missed {missed[:5]}, extra {extra[:5]}")
        expect(talk0, "solo radio: the talking copy never showed during the Fox line")
        missed = sorted(want - drawn0)
        extra = sorted(drawn0 - want)
        expect(not missed and not extra, "solo radio: the radio box should draw the host's picture as the copy on "
                                         f"the same frames: missed {missed[:5]}, extra {extra[:5]}")
        others = sorted(f for f, (talk, _, _, _) in rows.items() if talk not in ("-", "0"))
        expect(not others, f"solo radio: talk names players other than 0: {[(f, rows[f][0]) for f in others[:5]]}")
        return (f"talking pictures: voice flips both players' pictures and draws the copy on the other's tag (host "
                f"{host_drawn}, client {client_drawn} copy frames), nothing with the setting off, and the Fox radio "
                f"line shows and draws the copy on its frames ({len(want)} copy frames in {len(fox)} line frames)")

    return level_run(args, all_games, body)


def account_http(url, method, path, body=None, token=None):
    """Calls the account server under test on 127.0.0.1 (tools/coop/accounts_server.py). Returns (status, JSON)."""
    data = json.dumps(body).encode("utf-8") if body is not None else None
    request = urllib.request.Request(url + path, data=data, method=method)
    if data is not None:
        request.add_header("Content-Type", "application/json")
    if token is not None:
        request.add_header("Authorization", "Bearer " + token)
    try:
        with urllib.request.urlopen(request, timeout=10) as reply:
            return reply.status, json.loads(reply.read().decode("utf-8"))
    except urllib.error.HTTPError as error:
        return error.code, json.loads(error.read().decode("utf-8") or "{}")


def account_server_start(out):
    """Starts tools/coop/accounts_server.py --local on a free loopback port, database in out. Returns (process, log, url)."""
    server_script = ROOT / "tools" / "coop" / "accounts_server.py"
    expect(server_script.is_file(), f"{server_script} is missing")
    db = out / "accounts.sqlite"
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    log_path = out / "accounts-server.log"
    log = open(log_path, "w", encoding="utf-8")
    server = subprocess.Popen([sys.executable, "-I", str(server_script), "--local", "--port", str(port), "--db", str(db)],
                              stdout=log, stderr=subprocess.STDOUT)
    url = f"http://127.0.0.1:{port}"
    try:
        deadline = time.monotonic() + 10
        while True:
            if server.poll() is not None:
                log.flush()
                detail = log_path.read_text(encoding="utf-8", errors="replace")[-400:]
                raise Fail(f"account server exited with {server.returncode}: {detail}")
            try:
                with urllib.request.urlopen(url + "/", timeout=2) as reply:
                    if json.loads(reply.read().decode("utf-8")).get("service") == "starship-coop-accounts":
                        return server, log, url
            except OSError:
                pass
            expect(time.monotonic() < deadline, f"the account server did not answer on {url}")
            time.sleep(0.1)
    except BaseException:
        account_server_stop(server, log)
        raise


def account_server_stop(server, log):
    server.terminate()
    try:
        server.wait(timeout=5)
    except subprocess.TimeoutExpired:
        server.kill()
        server.wait()
    log.close()


def scenario_game_account(args, exe, out):
    """Open Net player accounts in the real Co-op window against tools/coop/accounts_server.py on 127.0.0.1. Create
    account on the Open Net tab signs in as ana_01, saves the token and puts the profile (name ANA) on the server; Sign
    out ends the token there; a wrong password says so; Sign in and Sync profile to account save the changed name
    FOX-1; and a second game started with the saved token signs in by itself and takes the account's name FOX-1 over
    the local name LOCAL. The server test and the pure C test cover the rest of the rules."""
    server, server_log, url = account_server_start(out)
    games = []

    def body():
        host = Game(exe, "host", out)
        games.append(host)
        host.wait(lambda g=host: "menu" in g.items, "Co-op entry in the menu bar", BOOT_SECONDS)
        toggle_window(host)
        host.wait_text("status", r"Not in a session\.")
        # The name is typed on the Settings tab; the Account box is at the top of the Open Net tab.
        host.click("tab-settings")
        host.type("name", "ANA")
        host.click("tab-open-net")
        host.wait_text("account-status", r"Not signed in\.")
        host.wait_text("account-model-note", r"It does not keep the ship model\.")
        for item, label in (("account-server", "Account server"), ("account-user", "Username"),
                            ("account-pass", "Password"), ("account-sign-in", "Sign in"),
                            ("account-create", "Create account")):
            host.wait_item(item, enabled=True, label=label)

        # Create account: signed in, the user, server and token are saved, and the server has the profile with name ANA.
        host.type("account-server", url)
        host.type("account-user", "Ana_01")
        host.type("account-pass", "secret123")
        host.click("account-create")
        host.wait_text("account-status", r"Signed in as ana_01\.", seconds=15)
        expect("account-name" not in host.items, "the signed-in line is shown twice")
        token = saved_cvar(host, "gCoopAccountToken")
        expect(token is not None and re.fullmatch(r"[0-9a-f]{64}", token) is not None, f"token CVar is {token!r}")
        expect(saved_cvar(host, "gCoopAccountUser") == "ana_01", f"user CVar is {saved_cvar(host, 'gCoopAccountUser')!r}")
        expect(saved_cvar(host, "gCoopAccountServer") == url, f"server CVar is {saved_cvar(host, 'gCoopAccountServer')!r}")
        expect(saved_cvar(host, "gCoopName") == "ANA", f"name CVar is {saved_cvar(host, 'gCoopName')!r}")
        status, reply = account_http(url, "GET", "/v1/profile", token=token)
        expect(status == 200 and reply.get("profile", {}).get("name") == "ANA",
               f"server profile after create: {status} {reply}")
        expect(reply["profile"].get("picture") == "" and reply["profile"].get("wingman") == 0,
               f"server profile picture and wingman: {reply['profile']}")
        for item, label in (("account-push", "Sync profile to account"), ("account-sign-out", "Sign out")):
            host.wait_item(item, enabled=True, label=label)
        expect("account-sign-in" not in host.items, "the sign-in field is still shown while signed in")

        # Sign out: the token CVar goes and the server no longer takes the token.
        host.click("account-sign-out")
        host.wait_text("account-status", r"Signed out\.", seconds=15)
        host.wait_item("account-sign-in", enabled=True, label="Sign in")
        expect((saved_cvar(host, "gCoopAccountToken") or "") == "", "token CVar not cleared on sign-out")
        status, reply = account_http(url, "GET", "/v1/profile", token=token)
        expect(status == 401, f"the server still takes the old token: {status} {reply}")

        # A wrong password: the same box says so, still signed out.
        host.type("account-user", "ana_01")
        host.type("account-pass", "wrongpass1")
        host.click("account-sign-in")
        host.wait_text("account-status", r"Wrong username or password\.", seconds=15)
        host.wait_item("account-sign-in", enabled=True, label="Sign in")

        # Sign in: a new token; change the name; sync the profile to the account.
        host.type("account-pass", "secret123")
        host.click("account-sign-in")
        host.wait_text("account-status", r"Signed in as ana_01\.", seconds=15)
        token = saved_cvar(host, "gCoopAccountToken")
        expect(token is not None and re.fullmatch(r"[0-9a-f]{64}", token) is not None, f"token CVar is {token!r}")
        expect(saved_cvar(host, "gCoopName") == "ANA", "signing in changed the local name")
        host.click("tab-settings")
        host.type("name", "FOX-1")
        host.click("tab-open-net")
        host.click("account-push")
        host.wait_text("account-status", r"Profile saved to account\.", seconds=15)
        host.wait_text("account-name", r"^Signed in as ana_01\.$")
        status, reply = account_http(url, "GET", "/v1/profile", token=token)
        expect(status == 200 and reply.get("profile", {}).get("name") == "FOX-1",
               f"server profile after sync: {status} {reply}")
        host.stop()

        # A second game with the saved server, user and token and a local name: it checks the saved sign-in at start
        # and the account's profile (name FOX-1) replaces the local name.
        second = Game(exe, "restore", out, cvars={"gCoopAccountServer": url, "gCoopAccountUser": "ana_01",
                                                  "gCoopAccountToken": token, "gCoopName": "LOCAL"})
        games.append(second)
        second.wait(lambda g=second: saved_cvar(g, "gCoopName") == "FOX-1",
                    "the restored account name FOX-1 in the config", 30)
        second.wait(lambda g=second: "menu" in g.items, "Co-op entry in the menu bar", BOOT_SECONDS)
        toggle_window(second)
        second.wait_text("status", r"Not in a session\.")
        second.click("tab-open-net")
        second.wait_text("account-status", r"Signed in as ana_01\.", seconds=15)
        expect("account-name" not in second.items, "the signed-in line is shown twice (second game)")
        expect(saved_cvar(second, "gCoopAccountToken") == token, "the saved token changed on restore")
        second.click("account-sign-out")
        second.wait_text("account-status", r"Signed out\.", seconds=15)
        expect((saved_cvar(second, "gCoopAccountToken") or "") == "", "token CVar not cleared on sign-out (second game)")
        status, reply = account_http(url, "GET", "/v1/profile", token=token)
        expect(status == 401, f"the server still takes the token after sign-out: {status} {reply}")
        return ("1 account server and 2 games: Create account signed in as ana_01 with the profile on the server; Sign "
                "out ended the token; a wrong password said so; Sign in and Sync profile to account saved FOX-1; a "
                "second game with the saved token signed in by itself and took the account's name FOX-1 over LOCAL")

    try:
        return body()
    except (Fail, join_test.Fail):
        args.keep = True
        raise
    finally:
        for game in games:
            game.stop()
        account_server_stop(server, server_log)
        if not args.keep:
            for game in games:
                shutil.rmtree(game.run, ignore_errors=True)


def teamhud_rows(game, active_only=False):
    """The always-on team health bars in a game's view trace: one tuple of (team, shields, label) per frame, [] for none."""
    try:
        text = (game.run / "view-trace.txt").read_text(encoding="utf-8", errors="replace")
    except OSError:
        return []
    rows = []
    for line in text.splitlines():
        if active_only and " p0=3," not in line:
            continue
        fields = dict(kv.split("=", 1) for kv in line.split() if "=" in kv)
        value = fields.get("teamhud", "-")
        if value == "-":
            continue
        parsed = []
        for item in value.split(","):
            parts = item.split(":")
            if len(parts) != 3:
                parsed = []
                break
            parsed.append((int(parts[0]), int(parts[1]), parts[2]))
        if parsed:
            rows.append(tuple(parsed))
    return rows


def has_teamhud(game, rows, active_only=False):
    return tuple(rows) in teamhud_rows(game, active_only)


def trace_active_frames(game):
    """How many view-trace lines show player 0 flying and not paused."""
    try:
        text = (game.run / "view-trace.txt").read_text(encoding="utf-8", errors="replace")
    except OSError:
        return 0
    return sum(1 for line in text.splitlines() if " p0=3," in line and " pause=0" in line)


def scenario_game_team_health(args, exe, out):
    """Team health bars during play: the Settings switch is there and saves, bars show Falco, Slippy and Peppy at the
    right during flight with a human wingman's name (or its classic name when that client turned names off), and are
    hidden when the switch is off."""
    games = [Game(exe, name, out, seeds=join_test.SEEDS[seeds],
                  env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt"})
             for name, seeds in (("host", "host"), ("a", "client0"))]
    host, a = games
    off = Game(exe, "off", out, cvars={"gCoopTeamHealth": 0},
               env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_TEST_START_LEVEL": "0"})
    split = Game(exe, "split", out,
                 env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_TEST_SPLIT": "0"})
    games += [off, split]

    def body():
        open_windows([host, a])
        host.click("tab-settings")
        host.wait_item("team-health", enabled=True, label="Team health bars during play")
        host.click("team-health")
        host.wait(lambda g=host: saved_cvar(g, "gCoopTeamHealth") == "0", "team health switch saved off")
        host.click("team-health")
        host.wait(lambda g=host: saved_cvar(g, "gCoopTeamHealth") == "1", "team health switch saved on")
        a.click("tab-settings")
        a.type("name", "Wing")
        a.click("player-names")
        a.wait(lambda g=a: saved_cvar(g, "gCoopPlayerNames") == "0", "client names switch saved off")
        port = host_session(host)
        join(a, port, 2)
        a.wait_item("pick-falco", enabled=True)
        a.click("pick-falco")
        a.wait_item("pick-falco", enabled=False)
        a.click("ready")
        host.wait_text("player2", r"^Player 2: WING, Falco, ping [^,]+, ready")
        host.wait_item("start", enabled=True)
        host.click("start")
        for game in (host, a):
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
            game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
        host.wait(lambda: has_teamhud(host, ((1, 255, "WING"), (2, 255, "SLIPPY"), (3, 255, "PEPPY")), True),
                  "host trace: team health bars with WING, SLIPPY and PEPPY on an active frame", LEVEL_SECONDS, every=0.2)
        a.wait(lambda: has_teamhud(a, ((1, 255, "FALCO"), (2, 255, "SLIPPY"), (3, 255, "PEPPY")), True),
               "client trace: team health bars with classic FALCO, SLIPPY and PEPPY on an active frame",
               LEVEL_SECONDS, every=0.2)
        split.wait(lambda: has_teamhud(split, ((1, 255, "FALCO"), (2, 255, "SLIPPY"), (3, 255, "PEPPY")), True),
                   "split trace: team health bars on an active frame", LEVEL_SECONDS, every=0.2)
        off.wait(lambda: trace_active_frames(off) > 120, "active frames in the off game's level", LEVEL_SECONDS,
                 every=0.5)
        expect(teamhud_rows(off) == [], "off trace: team health bars stay hidden with gCoopTeamHealth=0")
        return ("team health: the Settings switch saves off and on; host and client see all three bars during play, "
                "with the human wingman's name WING on the host and classic FALCO with names off on the client; "
                "split screen draws them on an active frame; the bars stay hidden when the switch is off")

    return level_run(args, games, body)


def scenario_game_customization(args, exe, out):
    """Co-op customization: split layout controls, display sliders, two-color pickers, room rules and a saved preset
    all work through the window; the rules and accent cross to the client and the split game draws side by side."""
    host = Game(exe, "host", out, seeds=join_test.SEEDS["host"],
                cvars={"gCoopTagScale": 150, "gCoopTeamHealthScale": 150},
                env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_TEST_NO_DRAW": "0"})
    a = Game(exe, "a", out, seeds=join_test.SEEDS["client0"],
             env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_TEST_NO_DRAW": "0"})
    # The tag boxes of the two split games are compared frame by frame, and a tag's size on the screen changes with
    # its ship's distance: both fly the same seeds and the same replay (no input) so they stay on the same flight.
    # With the clock seeds they used to get, one took a hit the other did not and the boxes drifted apart.
    split = Game(exe, "split", out, seeds=join_test.SEEDS["host"],
                 cvars={"gCoopSplitLayout": 1, "gCoopSplitSwap": 1},
                 env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_TEST_SPLIT": "0",
                            "SF64_COOP_TEST_NO_DRAW": "0"})
    split_hi = Game(exe, "split-hi", out, seeds=join_test.SEEDS["host"],
                    cvars={"gCoopSplitLayout": 1, "gCoopSplitSwap": 1, "gCoopTagScale": 150},
                    env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_TEST_SPLIT": "0",
                               "SF64_COOP_TEST_NO_DRAW": "0"})
    games = [host, a, split, split_hi]

    def trace_fields(game):
        rows = []
        try:
            text = (game.run / "view-trace.txt").read_text(encoding="utf-8", errors="replace")
        except OSError:
            return rows
        for line in text.splitlines():
            if line.startswith("frame="):
                rows.append(dict(kv.split("=", 1) for kv in line.split() if "=" in kv))
        return rows

    def tag_widths(game):
        """The first tag's box width and height per frame in a split game's trace, by frame."""
        boxes = {}
        for row in trace_fields(game):
            tagbox = row.get("tagbox", "-")
            if tagbox == "-":
                continue
            first = tagbox.split(",")[0]
            try:
                values = [float(v) for v in first.split(":", 1)[1].split("/")]
            except (IndexError, ValueError):
                continue
            if len(values) >= 8:
                boxes[int(row["frame"])] = (values[2] - values[0], values[3] - values[1])
        return boxes

    def body():
        open_windows([host, a])
        host.click("tab-split")
        host.wait_item("split-layout", label="Stacked (top and bottom)")
        host.click("split-layout")
        host.click("split-layout-1")
        host.wait_item("split-layout", label="Side by side (left and right)")
        host.click("split-swap")
        host.wait(lambda g=host: saved_cvar(g, "gCoopSplitLayout") == "1" and saved_cvar(g, "gCoopSplitSwap") == "1",
                  "split layout and swap saved")
        host.click("tab-settings")
        host.wait_item("tag-scale", label="Name tag and shield bar scale (%)")
        host.wait_item("team-health-scale", label="Team health scale (%)")
        host.click("tab-play")
        port = host_session(host)
        host.wait_item("ship-color", label="Standard")
        host.click("ship-color")
        host.click("ship-color-2")
        host.wait_item("ship-color", label="Gold")
        host.click("ship-accent")
        host.click("ship-accent-6")
        host.wait_item("ship-accent", label="Violet")
        host.wait_text("player1", r"^Player 1 \(you\): Fox - Gold/Violet(, ready)?$")
        host.wait_item("shared-lives", label="Shared lives")
        host.wait_item("friendly-fire", label="Off")
        host.click("lives")
        host.click("lives-3")
        host.wait_item("lives", label="3")
        host.click("shared-lives")
        host.click("friendly-fire")
        host.click("friendly-fire-2")
        host.wait_item("friendly-fire", label="Full")
        host.click("preset-share")
        host.wait_item("preset-name", label="Preset name")
        host.type("preset-name", "Night Run")
        host.click("preset-save")
        host.wait(lambda g=host: (saved_cvar(g, "gCoopRoomPreset1") or "").startswith("Night Run|"), "room preset saved")
        host.click("preset-share-close")
        preset_fields = saved_cvar(host, "gCoopRoomPreset1").split("|")
        expect(preset_fields[1:4] == ["0", "0", "2"] and preset_fields[9] == "3",
               f"preset rules wrong: {saved_cvar(host, 'gCoopRoomPreset1')}")
        host.wait_item("preset-load", enabled=True)
        host.click("shared-lives")
        host.click("friendly-fire")
        host.click("friendly-fire-0")
        host.wait_item("friendly-fire", label="Off")
        host.click("preset-load")
        join(a, port, 2)
        a.wait_item("pick-falco", enabled=True)
        a.click("pick-falco")
        a.wait_item("pick-falco", enabled=False)
        a.click("ready")
        host.wait_item("start", enabled=True)
        host.click("start")
        for game in (host, a):
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
            game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
        for game in (host, a):
            def customized(g=game):
                rows = trace_fields(g)
                for row in rows:
                    if (row.get("rules") == "0,2" and "0:6" in row.get("accents", "") and
                            "0:2" in row.get("ships", "") and row.get("pause") == "0" and
                            row.get("p0", "").startswith("3,")):
                        p1 = row.get("p1", "").split(",")
                        if len(p1) > 4 and p1[4] == "3":
                            return True
                return False
            game.wait(customized, f"{game.name} active trace: rules 0,2, accent 0:6, ships 0:2, player 2 has 3 separate lives",
                      LEVEL_SECONDS, every=0.2)
        host.wait(lambda: any(r.get("display") == "150,150" for r in trace_fields(host)),
                  "host trace: display scale 150,150", LEVEL_SECONDS, every=0.2)
        a.wait(lambda: any(r.get("display") == "100,100" for r in trace_fields(a)),
               "client trace: display scale 100,100", LEVEL_SECONDS, every=0.2)
        expect(any("ships=0:2" in line for line in
                   (host.run / "view-trace.txt").read_text(encoding="utf-8", errors="replace").splitlines()),
               "host trace: Gold ship 0:2 not drawn")
        split.wait(lambda: trace_active_frames(split) > 60, "active frames in the side-by-side split game",
                   LEVEL_SECONDS, every=0.2)
        split_hi.wait(lambda: trace_active_frames(split_hi) > 60, "active frames in the scaled split game",
                      LEVEL_SECONDS, every=0.2)
        low_boxes = tag_widths(split)
        high_boxes = tag_widths(split_hi)
        ratios = [high_boxes[f][0] / low_boxes[f][0] for f in sorted(low_boxes.keys() & high_boxes.keys())
                  if abs(low_boxes[f][0]) > 1.0]
        expect(len(ratios) >= 20, f"split tag boxes missing for scaling check: {len(ratios)} frames")
        expect(all(1.3 <= r <= 1.7 for r in ratios),
               f"split tag scale 150 drew widths not about 1.5x of 100: {ratios[:8]}")
        return ("customization: split layout and swap saved, display sliders present, Gold/Violet ship picked, "
                "host rules shared off, friendly fire full and 3 lives restored from a saved preset, both games drew "
                "accent 0:6 with separate lives 3 and heard rules=0,2, split games drew active frames, and tag scale 150 "
                "made the split tag boxes about 1.5 times wider")

    return level_run(args, games, body)


def trace_draws(game, field):
    """The `<field>=` draw records in a game's view trace as {player: value} dicts, one per frame that had one."""
    try:
        text = (game.run / "view-trace.txt").read_text(encoding="utf-8", errors="replace")
    except OSError:
        return []
    rows = []
    for line in text.splitlines():
        fields = dict(kv.split("=", 1) for kv in line.split() if "=" in kv)
        draws = fields.get(field, "-")
        if draws == "-":
            continue
        try:
            rows.append(dict(item.split(":", 1) for item in draws.split(",")))
        except ValueError:
            continue
    return rows


def ship_schemes(game):
    """The `ships=` draw records in a game's view trace as {player: scheme} dicts, one per frame that registered one."""
    return trace_draws(game, "ships")


def ship_models(game):
    """The `models=` draw records in a game's view trace as {player: model} dicts, one per frame that drew a player."""
    return trace_draws(game, "models")


def drew_ship(game, want):
    return any(row.get("0") == want for row in ship_schemes(game))


def scenario_game_ship_color(args, exe, out):
    """Host and client pick preset ship colors; every game draws both ships tinted and the hashes stay equal."""
    # Drawn on purpose: the Arwing recolor registers texture overrides in the display list, and the Fast3D interpreter
    # must run that list without an unknown opcode (a slot bug passed every no-draw run and crashed the real game).
    host, a = games = [Game(exe, name, out, seeds=join_test.SEEDS[seeds],
                           env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_TEST_NO_DRAW": "0"})
                       for name, seeds in (("host", "host"), ("a", "client0"))]

    def drew_ships(game):
        return [row for row in ship_schemes(game) if row.get("0") == "2" and row.get("1") == "4"]

    def body():
        open_windows(games)
        port = host_session(host)
        join(a, port, 2)
        host.wait_text("status", r", 2 of 4 players\.")
        host.wait_item("ship-color", label="Standard")
        host.click("ship-color")
        host.click("ship-color-2")
        host.wait_item("ship-color", label="Gold")
        a.wait_item("ship-color", label="Standard")
        a.click("ship-color")
        a.click("ship-color-4")
        a.wait_item("ship-color", label="Azure")
        host.wait_text("player1", r"^Player 1 \(you\): Fox - Gold(, ready)?$")
        a.wait_text("player1", r"^Player 1: Fox - Gold(, ping .*)?$")
        host.wait_text("player2", r"^Player 2: no character yet - Azure(, ping .*)?$")
        a.wait_text("player2", r"^Player 2 \(you\): no character yet - Azure(, (?:not )?ready)?$")
        a.click("pick-falco")
        a.wait_item("pick-falco", enabled=False)
        a.click("ready")
        host.wait_text("player2", r"^Player 2: Falco - Azure")
        host.wait_item("start", enabled=True)
        host.click("start")
        for game in games:
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
            game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
        for game in games:
            first = int(in_level(game)["frame"])
            game.wait(lambda g=game, f=first: frames_logged(g) > f + join_test.FOUND_IN_LEVEL + 20,
                      "frames enough in the level", LEVEL_SECONDS, every=2)
        host.wait_text("status", r", 2 of 4 players\.")
        a.wait_text("status", r" as player 2\.")
        for game in games:
            game.wait(lambda g=game: len(drew_ships(g)) >= 3,
                      f"{game.name} view trace: ships=0:2,1:4", LEVEL_SECONDS, every=0.2)
        frames = join_test.check_same_level(host, [a])
        return (f"2 games with host Gold and client Azure: both view traces draw ships 0:2,1:4, "
                f"same hash on {frames} frames")

    return level_run(args, games, body)


SHIP_MODEL_NAMES = ("Arwing", "Wolfen", "Upgraded Wolfen", "Venom Fighter 1", "Venom Fighter 2", "Attacker 1",
                    "Bill's ship", "Katt's ship", "Versus Arwing")  # src/port/coop/game/ship_model.c


def scenario_game_ship_model(args, exe, out):
    """Host and client pick every game ship model in four rounds (two per round): both games draw each player's chosen
    model in place of the Arwing with no error, the state hashes stay equal, and no Arwing color is painted over a
    model (the first round also picks Gold for the host and checks the hit flash over a model draw)."""
    # Drawn on purpose: the chosen ships' display lists come from the game archive and the Fast3D interpreter runs them.
    games = []

    def trace_rows(game):
        try:
            text = (game.run / "view-trace.txt").read_text(encoding="utf-8", errors="replace")
        except OSError:
            return []
        return [dict(kv.split("=", 1) for kv in line.split() if "=" in kv) for line in text.splitlines()]

    def flashed_model(game, host_model):
        own = f"0:{host_model}"
        return next((row for row in trace_rows(game)
                     if row.get("flash", "0") != "0" and own in row.get("models", "-").split(",")), None)

    def body():
        drawn_ids = set()
        summaries = []
        for host_model, client_model, extra in ((1, 7, True), (2, 3, False), (4, 5, False), (6, 8, False)):
            tag = f"m{host_model}{client_model}"
            env = {"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_TEST_NO_DRAW": "0"}
            if extra:
                env["SF64_COOP_VIEW_POKE"] = "1690:0:hit:1@0"
            host, a = pair = [Game(exe, f"{tag}-{name}", out, seeds=join_test.SEEDS[seeds], env_extra=env)
                              for name, seeds in (("host", "host"), ("a", "client0"))]
            games.extend(pair)
            open_windows(pair)
            port = host_session(host)
            join(a, port, 2)
            host.wait_text("status", r", 2 of 4 players\.")
            host.wait_item("ship-model", label="Arwing")
            host.click("ship-model")
            host.wait_item(f"ship-model-{host_model}")
            host.click(f"ship-model-{host_model}")
            host.wait_item("ship-model", label=SHIP_MODEL_NAMES[host_model])
            host.wait_text("ship-mod-note", r"changes only the Arwing")
            if extra:
                host.wait_item("ship-color", label="Standard")
                host.click("ship-color")
                host.click("ship-color-2")
                host.wait_item("ship-color", label="Gold")
            # Follow-up 8: the player line and the team preview name a chosen ship model, the Arwing line stays short.
            host.wait_text("player1", "^Player 1 \\(you\\): Fox - " + ("Gold - " if extra else "") +
                           re.escape(SHIP_MODEL_NAMES[host_model]) + "(, ready)?$")
            host.wait_text("team-preview-0", r"P1 .*Fox - " + ("Gold" if extra else "Standard") + " - " +
                           re.escape(SHIP_MODEL_NAMES[host_model]))
            a.wait_item("ship-model", label="Arwing")
            a.click("ship-model")
            a.wait_item(f"ship-model-{client_model}")
            a.click(f"ship-model-{client_model}")
            a.wait_item("ship-model", label=SHIP_MODEL_NAMES[client_model])
            host.wait_text("player2", r"^Player 2: no character yet - " + re.escape(SHIP_MODEL_NAMES[client_model]))
            host.wait_text("team-preview-1", r"P2 .*no character - Standard - " + re.escape(SHIP_MODEL_NAMES[client_model]))
            a.click("pick-falco")
            a.wait_item("pick-falco", enabled=False)
            a.click("ready")
            host.wait_text("player2", r"^Player 2: Falco - " + re.escape(SHIP_MODEL_NAMES[client_model]))
            host.wait_text("team-preview-1", r"P2 Falco - Standard - " + re.escape(SHIP_MODEL_NAMES[client_model]) + r"$")
            host.wait_item("start", enabled=True)
            host.click("start")
            for game in pair:
                game.wait_text("level", r"The level has started", LEVEL_SECONDS)
                game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
            for game in pair:
                first = int(in_level(game)["frame"])
                game.wait(lambda g=game, f=first: frames_logged(g) > f + join_test.FOUND_IN_LEVEL + 20,
                          "frames enough in the level", LEVEL_SECONDS, every=2)
            for game in pair:
                def drew(g=game):
                    rows = ship_models(g)
                    if sum(1 for row in rows if row.get("0") == str(host_model) and
                           row.get("1") == str(client_model)) < 3:
                        return None
                    return rows

                # A short wait: if a chosen model is picked but not drawn, the round fails in seconds, not ten minutes.
                rows = game.wait(drew, f"{game.name} view trace: models=0:{host_model},1:{client_model}", 60, every=0.2)
                bad = [row for row in rows
                       if row.get("0") not in (None, str(host_model)) or
                       row.get("1") not in (None, str(client_model))]
                expect(not bad, f"{game.name} view trace drew an unexpected ship model: {bad[:3]}")
                lines = (game.run / "view-trace.txt").read_text(encoding="utf-8", errors="replace").splitlines()
                colored = [line for line in lines
                           if "models=" in line and "models=-" not in line and "ships=-" not in line]
                expect(not colored, f"{game.name}: ship color painted with a chosen model: {colored[:1]}")
            if extra:
                host.wait(lambda g=host: flashed_model(g, host_model) is not None,
                          "host trace: hit flash frame with the host's Wolfen drawn", LEVEL_SECONDS, every=0.2)
                rows = trace_rows(host)
                own = f"0:{host_model}"
                first_flash = next(i for i, row in enumerate(rows)
                                   if row.get("flash", "0") != "0" and own in row.get("models", "-").split(","))
                before = rows[first_flash - 1] if first_flash > 0 else {}
                before_shields = int(before["p0"].split(",")[2]) if "p0" in before else 0
                hit_shields = [int(row["p0"].split(",")[2]) for row in rows[first_flash:]
                               if row.get("flash", "0") != "0" and own in row.get("models", "-").split(",") and "p0" in row]
                expect(before_shields > 0 and any(s < before_shields for s in hit_shields),
                       f"host trace: hit flash frames did not lower player 0 shields from {before_shields}: {hit_shields}")
            frames = join_test.check_same_level(host, [a])
            drawn_ids.update((host_model, client_model))
            summaries.append(f"host {host_model} / client {client_model}: same hash on {frames} frames")
            for game in pair:
                game.stop()
        expect(drawn_ids == set(range(1, 9)), f"ship models drawn in a real game: {sorted(drawn_ids)}")
        return ("4 two-game rounds drew every ship model id 1 to 8 in both view traces in place of the Arwing, no Arwing "
                "ship color over a model, the hit flash covered the Wolfen; " + "; ".join(summaries))

    return level_run(args, games, body)


def scenario_game_custom_ship_color(args, exe, out):
    """Item 4: a custom palette imported from a code reaches the real level and both games draw the custom RGB."""
    host, a = games = [Game(exe, name, out, seeds=join_test.SEEDS[seeds],
                           env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_TEST_NO_DRAW": "0"})
                       for name, seeds in (("host", "host"), ("a", "client0"))]

    def body():
        open_windows(games)
        port = host_session(host)
        # Ready check off: with it on, every player ready starts the 3 s countdown by itself while the palette is picked.
        host.click("ready-check")
        join(a, port, 2)
        host.wait_text("status", r", 2 of 4 players\.")
        a.wait_item("pick-falco", enabled=True)
        a.click("pick-falco")
        a.wait_item("pick-falco", enabled=False)
        a.click("ready")
        host.wait_text("player2", r"^Player 2: Falco")
        host.click("ship-color")
        host.wait_item("ship-color-8")
        host.click("ship-color-8")
        host.wait_item("ship-color", label="Custom")
        host.click("palette-share")
        host.wait_item("palette-code")
        host.type("palette-code", "STARSHIP-COLOR-1|Custom|Custom|112233|445566")
        host.click("palette-import")
        host.wait_text("palette-message", r"Palette imported\.")
        host.click("palette-close")
        host.wait_text("player1", r"^Player 1 \(you\): Fox - Custom/Custom(, ready)?$")
        host.wait_item("start", enabled=True)
        host.click("start")
        for game in games:
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
            game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
        for game in games:
            first = int(in_level(game)["frame"])
            game.wait(lambda g=game, f=first: frames_logged(g) > f + join_test.FOUND_IN_LEVEL + 20,
                      "frames enough in the level", LEVEL_SECONDS, every=2)
        for game in games:
            game.wait(lambda g=game: any(row.get("0") == "8" for row in ship_schemes(g)),
                      f"{game.name} view trace: custom ship scheme 0:8", LEVEL_SECONDS, every=0.2)
        host.wait(lambda: any(("looks=" in line and "0:112233" in line) and ("accents=" in line and "0:9" in line)
                              for line in (host.run / "view-trace.txt").read_text(encoding="utf-8", errors="replace").splitlines()),
                  "host trace: custom RGB 112233 and accent 9 drawn", LEVEL_SECONDS, every=0.2)
        a.wait(lambda: any(("looks=" in line and "0:112233" in line)
                           for line in (a.run / "view-trace.txt").read_text(encoding="utf-8", errors="replace").splitlines()),
               "client trace: host's custom RGB 112233 drawn", LEVEL_SECONDS, every=0.2)
        frames = join_test.check_same_level(host, [a])
        return f"custom palette imported by code drew scheme 0:8, accent 0:9 and RGB 112233 in both games; same hash on {frames} frames"

    return level_run(args, games, body)


def scenario_game_ship_color_solo(args, exe, out):
    """A host alone in a session picks Gold and starts Corneria: its Arwing still gets the Gold recolor."""
    host = Game(exe, "host", out, seeds=join_test.SEEDS["host"],
                env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_TEST_NO_DRAW": "0"})

    def body():
        open_windows([host])
        host_session(host)
        host.wait_item("ship-color", label="Standard")
        host.click("ship-color")
        host.click("ship-color-2")
        host.wait_item("ship-color", label="Gold")
        host.wait_text("player1", r"^Player 1 \(you\): Fox - Gold(, ready)?$")
        host.wait_item("start", enabled=True)
        host.click("start")
        host.wait_text("level", r"The level has started", LEVEL_SECONDS)
        host.wait(lambda: in_level(host), "frame in the level", LEVEL_SECONDS)
        host.wait(lambda: drew_ship(host, "2"), "solo trace: ships=0:2", LEVEL_SECONDS, every=0.2)
        return "solo host with Gold draws ship 0:2 with the Gold recolor"

    return level_run(args, [host], body)


def vehicle_ship_color(args, exe, out, level_name, level_choice, level):
    """A host alone in a session picks Gold, starts a vehicle level: its Landmaster or Blue Marine gets the recolor."""
    host = Game(exe, "host", out, seeds=join_test.SEEDS["host"],
                env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_TEST_NO_DRAW": "0"})

    def body():
        open_windows([host])
        host_session(host)
        host.wait_item("ship-color", label="Standard")
        host.click("ship-color")
        host.click("ship-color-2")
        host.wait_item("ship-color", label="Gold")
        host.wait_text("player1", r"^Player 1 \(you\): Fox - Gold(, ready)?$")
        host.click("start-level")
        host.wait_item(f"start-level-{level_choice}")
        if level_choice < 8:  # the combo shows its first 8 rows; later rows need keyboard navigation
            host.click(f"start-level-{level_choice}")
        else:
            # Keyboard navigation: wait for each Down to land before sending the next, so a key still in flight is not
            # counted twice on a slow frame.
            host.wait_focus("start-level-0", 10)
            for index in range(1, level_choice + 1):
                before = host.focus
                host.key("down")
                host.wait(lambda b=before: host.focus not in (None, b), f"focus moving on Down (was {before})", 10)
                expect(host.focus == f"start-level-{index}",
                       f"Down {index} moved the focus to {host.focus}, want start-level-{index}")
            host.key("enter")
        host.wait_item("start-level", label=level_name)
        host.wait_item("start", enabled=True)
        host.click("start")
        host.wait_text("level", r"The level has started", LEVEL_SECONDS)
        host.wait(lambda: in_level(host), "frame in the level", LEVEL_SECONDS)
        running = in_level(host)
        expect(running["level"] == str(level), f"host went to level {running['level']}, want {level} ({level_name})")
        host.wait(lambda: drew_ship(host, "2"), f"{level_name} trace: ships=0:2", LEVEL_SECONDS, every=0.2)
        return f"solo host with Gold starts {level_name} (level {level}): view trace draws ship 0:2 with the Gold recolor"

    return level_run(args, [host], body)


def scenario_game_ship_color_landmaster(args, exe, out):
    """Macbeth: the host alone with Gold draws the Landmaster with scheme 0:2."""
    return vehicle_ship_color(args, exe, out, "Macbeth", 10, 11)  # menu_game.c sStartLevels, include/sf64level.h


def scenario_game_ship_color_bluemarine(args, exe, out):
    """Aquas: the host alone with Gold draws the Blue Marine with scheme 0:2."""
    return vehicle_ship_color(args, exe, out, "Aquas", 5, 13)


def scenario_game_ship_color_bluemarine_pair(args, exe, out):
    """Aquas with host Gold and client Azure: both Blue Marines draw 0:2,1:4 and the hashes stay equal."""
    host, a = games = [Game(exe, name, out, seeds=join_test.SEEDS[seeds],
                           env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_TEST_NO_DRAW": "0"})
                       for name, seeds in (("host", "host"), ("a", "client0"))]

    def drew_ships(game):
        return [row for row in ship_schemes(game) if row.get("0") == "2" and row.get("1") == "4"]

    def body():
        open_windows(games)
        port = host_session(host)
        join(a, port, 2)
        host.wait_text("status", r", 2 of 4 players\.")
        host.wait_item("ship-color", label="Standard")
        host.click("ship-color")
        host.click("ship-color-2")
        host.wait_item("ship-color", label="Gold")
        a.wait_item("ship-color", label="Standard")
        a.click("ship-color")
        a.click("ship-color-4")
        a.wait_item("ship-color", label="Azure")
        host.wait_text("player1", r"^Player 1 \(you\): Fox - Gold(, ready)?$")
        a.click("pick-falco")
        a.wait_item("pick-falco", enabled=False)
        a.click("ready")
        host.wait_text("player2", r"^Player 2: Falco - Azure")
        host.click("start-level")
        host.click("start-level-5")
        host.wait_item("start-level", label="Aquas")
        host.wait_item("start", enabled=True)
        host.click("start")
        for game in games:
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
            game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
            expect(in_level(game)["level"] == "13",
                   f"{game.name} went to level {in_level(game)['level']}, want 13 (Aquas)")
        for game in games:
            first = int(in_level(game)["frame"])
            game.wait(lambda g=game, f=first: frames_logged(g) > f + join_test.FOUND_IN_LEVEL + 20,
                      "frames enough in the level", LEVEL_SECONDS, every=2)
        host.wait_text("status", r", 2 of 4 players\.")
        a.wait_text("status", r" as player 2\.")
        for game in games:
            game.wait(lambda g=game: len(drew_ships(g)) >= 3,
                      f"{game.name} view trace: ships=0:2,1:4", LEVEL_SECONDS, every=0.2)
        frames = join_test.check_same_level(host, [a])
        return (f"2 games in Aquas with host Gold and client Azure: both view traces draw ships 0:2,1:4, "
                f"same hash on {frames} frames")

    return level_run(args, games, body)


def scenario_game_split_mode(args, exe, out):
    """Split tab: the one-gamepad player picked (Player 1, saved), Boss Rush picked with the mouse, Start split screen
    runs Meteo, Stop ends it and Campaign is back."""
    game = Game(exe, "split", out, env_extra={"SF64_COOP_TRACE": "game-trace.txt"})

    def body():
        open_windows([game])
        game.click("tab-split")
        game.wait_item("split-toggle", label="Start split screen")
        game.wait_item("split-mode", label="Campaign")
        game.wait_item("split-pad", label="Player 2")
        game.click("split-pad")
        game.click("split-pad-0")
        game.wait_item("split-pad", label="Player 1")
        game.wait(lambda: saved_cvar(game, "gCoopSplitPadPlayer") == "1", "cvar gCoopSplitPadPlayer saved as 1")
        game.wait_item("start-level")
        game.click("split-mode")
        game.click("split-mode-2")
        game.wait_item("split-mode", label="Boss Rush")
        expect("start-level" not in game.items, "the split tab offers the level dropdown in Boss Rush")
        game.click("split-toggle")
        game.wait_item("split-toggle", label="Stop split screen")

        def meteo_rows():
            try:
                text = (game.run / "game-trace.txt").read_text(encoding="utf-8", errors="replace")
            except OSError:
                return []
            return [line for line in text.splitlines() if line.startswith("frame=") and " level=1 " in line]

        game.wait(meteo_rows, "Meteo in the split run's player trace", LEVEL_SECONDS, every=0.2)
        game.click("split-toggle")
        game.wait_item("split-toggle", label="Start split screen")
        game.wait_item("split-mode", label="Campaign")
        return ("split tab: one-gamepad player saved as Player 1, Boss Rush started Meteo in split screen, Stop "
                "ended it and the mode went back to Campaign")

    return level_run(args, [game], body)


def scenario_game_split_pad(args, exe, out):
    """Split tab with one gamepad (SF64_COOP_TEST_VPAD, a virtual SDL gamepad the split pads hand out): Player 1 picked
    gets the pad's A press on port 0 only with the Co-op window open in the level and again after it closes, a live
    pick of Player 2 while split runs moves it to port 1 only (port 0 quiet), and the status line names the player
    with the pad."""
    A_BUTTON = 0x8000
    game = Game(exe, "splitpad", out, env_extra={"SF64_COOP_TRACE": "game-trace.txt", "SF64_COOP_TEST_VPAD": "1"})

    def trace_rows():
        try:
            text = (game.run / "game-trace.txt").read_text(encoding="utf-8", errors="replace")
        except OSError:
            return []
        return [line for line in text.splitlines() if line.startswith("frame=") and " pad0=" in line]

    def pad_button(row, port):
        found = re.search(rf"\bpad{port}=(-?\d+),", row)
        return int(found.group(1)) if found else 0

    def rows_since(mark, least):
        new = trace_rows()[mark:]
        return new if len(new) >= least else None

    def body():
        open_windows([game])
        game.click("tab-split")
        game.wait_item("split-toggle", label="Start split screen")
        game.wait_item("split-pad", label="Player 2")
        game.click("split-mode")
        game.click("split-mode-2")
        game.wait_item("split-mode", label="Boss Rush")
        game.click("split-pad")
        game.click("split-pad-0")
        game.wait_item("split-pad", label="Player 1")
        game.click("split-toggle")
        game.wait_item("split-toggle", label="Stop split screen")
        game.wait_text("split-pads", r"^One gamepad: P1 uses the gamepad; P2 uses keyboard and mouse \(plug in a "
                                      r"second at any time\)\.$")
        game.wait(lambda: len(trace_rows()) >= 120, "frames in the split level", LEVEL_SECONDS, every=0.2)

        # The Co-op window stays open in the split level and the pad still drives player 1: its A press reaches
        # port 0 only. The trace flushes every 60 game frames: 180 rows cover the 6-frame press.
        mark = len(trace_rows())
        game.gamepad("a")
        game.wait(lambda: rows_since(mark, 180),
                  "180 player trace rows after the pad press with the Co-op window open", 60, every=0.2)
        rows = trace_rows()[mark:]
        expect(any(pad_button(row, 0) & A_BUTTON for row in rows),
               "the one gamepad's A press never reached player 1's port 0 with the Co-op window open")
        expect(all(pad_button(row, 1) == 0 for row in rows),
               "the one gamepad's A press reached player 2's port 1 as well while player 1 had it")

        # Closed, the window changes nothing for the pad: the A press still reaches player 1's port 0 only.
        toggle_window(game)
        game.wait(lambda: "open" not in game.items, "the Co-op window closing")
        mark = len(trace_rows())
        game.gamepad("a")
        game.wait(lambda: rows_since(mark, 180),
                  "180 player trace rows after the pad press with the Co-op window closed", 60, every=0.2)
        rows = trace_rows()[mark:]
        expect(any(pad_button(row, 0) & A_BUTTON for row in rows),
               "the one gamepad's A press never reached player 1's port 0 with the Co-op window closed")
        expect(all(pad_button(row, 1) == 0 for row in rows),
               "the one gamepad's A press reached player 2's port 1 as well while player 1 had it")

        # Pick Player 2 while split runs: no restart, the pad moves to port 1 and the status line says so.
        toggle_window(game)
        game.click("tab-split")
        game.wait_item("split-toggle", label="Stop split screen")
        game.click("split-pad")
        game.click("split-pad-1")
        game.wait_item("split-pad", label="Player 2")
        game.wait_text("split-pads", r"^One gamepad: P1 uses keyboard and mouse; P2 uses the gamepad \(plug in a "
                                      r"second at any time\)\.$")
        toggle_window(game)
        game.wait(lambda: "open" not in game.items, "the Co-op window closing again")
        mark = len(trace_rows())
        game.gamepad("a")
        game.wait(lambda: rows_since(mark, 180), "180 player trace rows after the second pad press", 60, every=0.2)
        rows = trace_rows()[mark:]
        expect(any(pad_button(row, 1) & A_BUTTON for row in rows),
               "the one gamepad's A press never reached player 2's port 1 after the switch")
        expect(all(pad_button(row, 0) == 0 for row in rows),
               "port 0 still read the one gamepad after the switch to player 2")

        toggle_window(game)
        game.click("tab-split")
        game.wait_item("split-toggle", label="Stop split screen")
        game.click("split-toggle")
        game.wait_item("split-toggle", label="Start split screen")
        return ("split pad: one virtual gamepad: the Player 1 pick sent its A press to port 0 only with the Co-op "
                "window open in the split level and again after it closed, the live Player 2 pick sent it to port 1 "
                "only (port 0 quiet), the status line named the pad player, Stop ended split")

    return level_run(args, [game], body)


def scenario_game_pad(args, exe, out):
    """A controller must work in a level with the Co-op window open, whatever the window and menu bar settings: the
    user's setup (Menubar Controller Navigation on, the F1 menu bar pinned open by gOpenMenuBar, the Co-op window left
    open in the level) and the friend's (default config, the Co-op window left open after joining). Also the Settings
    tab's Reset controller settings: one click saves the default keyboard, mouse and gamepad mappings for player 1 and 2
    and turns Menubar Controller Navigation off, and the client's next A press reaches its player slot with the Co-op
    window open in the level."""
    host = Game(exe, "host", out, cvars={"gControlNav": 1},
                env_extra={"SF64_COOP_TRACE": "game-trace.txt"})
    client = Game(exe, "client", out, cvars={"gControlNav": 1, "gControllers": {"Port1": {"HasConfig": 1}}},
                  env_extra={"SF64_COOP_TRACE": "game-trace.txt"})
    games = [host, client]

    def rows_of(game):
        try:
            text = (game.run / "game-trace.txt").read_text(encoding="utf-8", errors="replace")
        except OSError:
            return []
        return [line for line in text.splitlines() if line.startswith("frame=") and " pad0=" in line]

    def pad_button(row, port):
        found = re.search(rf"\bpad{port}=(-?\d+),", row)
        return int(found.group(1)) if found else 0

    def press_bits(game, port, what):
        mark = len(rows_of(game))
        game.gamepad("a")
        new = game.wait(lambda: rows_of(game)[mark:] if len(rows_of(game)) >= mark + 180 else None,
                        f"180 player trace rows after the pad press ({what})", 40, every=0.2)
        bits = 0
        for row in new:
            bits |= pad_button(row, port)
        return bits

    def defaults_saved(game):
        try:
            cvars = json.loads((game.run / "starship.cfg.json").read_text(encoding="utf-8")).get("CVars", {})
        except (OSError, ValueError):
            return False
        controls = cvars.get("gControllers", {})
        ids = controls.get("ButtonMappings", {})
        buttons = controls.get("Port1", {}).get("Buttons", {})
        return ("P0-B32768-SDLB0" in ids and "P0-B32768-KB45" in ids and
                "P0-B32768-SDLB0" in buttons.get("AButtonMappingIds", "") and
                "P0-B32768-KB45" in buttons.get("AButtonMappingIds", "") and
                controls.get("Port2", {}).get("HasConfig") == 1)

    def body():
        open_windows(games)
        # The client starts with broken controls (port 0 has no mappings) and Menubar Controller Navigation on.
        expect(not defaults_saved(client), "the client's test config has the default mappings before the reset")

        # Reset controller settings in the Settings tab (the window is idle on the title screen): the message shows,
        # the defaults are saved for player 1 and 2, and Menubar Controller Navigation is saved off.
        client.click("tab-settings")
        client.click("controls-reset")
        client.wait_text("controls-message", r"^Controller settings reset: player 1 and player 2 use the default "
                                              r"keyboard, mouse and gamepad controls, and Menubar Controller "
                                              r"Navigation is off\.$")
        client.wait(lambda g=client: saved_cvar(g, "gControlNav") == "0", "Menubar Controller Navigation saved off")
        client.wait(lambda: defaults_saved(client), "the default keyboard and gamepad A mappings saved in the config")

        # A session and a level, with the Co-op window left open on both games.
        port = host_session(host)
        join(client, port, 2)
        client.wait_item("pick-falco", enabled=True)
        client.click("pick-falco")
        client.wait_item("pick-falco", enabled=False)
        client.click("ready")
        host.wait_item("start", enabled=True)
        host.click("start")
        for game in games:
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
            game.wait(lambda g=game: len(rows_of(g)) >= 120, "rows in the level", LEVEL_SECONDS, every=0.2)

        # Host: Menubar Controller Navigation on, the F1 menu bar pinned open and the Co-op window open in the level.
        # The pad's A press reaches pad0 (0x8000): a level keeps the gamepad for the game.
        bits = press_bits(host, 0, "host: controller navigation on, menu bar open, Co-op window open")
        expect(bits & 0x8000,
               f"the pad did not reach host pad0 in a level with Menubar Controller Navigation and the menu bar: {bits:#x}")

        # Client: the reset controls (default keyboard, mouse and gamepad mappings, Menubar Controller Navigation
        # off) and the Co-op window open in the level: the pad's A press reaches the local player's slot (pad1, 0x8000).
        bits = press_bits(client, 1, "client after Reset controller settings, Co-op window open")
        expect(bits & 0x8000, f"the pad did not reach the client's player slot after Reset controller settings: {bits:#x}")
        return ("pad in a level with the Co-op window open: host (Menubar Controller Navigation on, F1 menu bar open) "
                "sent A to pad0 0x8000; Reset controller settings showed \"Controller settings reset\", saved "
                "gControlNav 0 and the default keyboard and gamepad mappings for ports 1 and 2; the client's A press "
                "then reached its player slot (pad1 0x8000) with the Co-op window open")

    return level_run(args, games, body)


def scenario_game_level_map(args, exe, out):
    """A host that pressed A through the menus, a client still on the title screen."""
    host = Game(exe, "host", out, seeds=join_test.SEEDS["host"], press_until=join_test.MENU_START_FRAME - 60)
    a = Game(exe, "a", out, seeds=join_test.SEEDS["client0"])
    games = [host, a]

    def body():
        open_windows(games)
        # The map first, then host: with a session open, the title screen shows the in-game lobby and keeps its A
        # presses (src/port/coop/ui/lobby_game.c). A host who wants to go through the menus goes there first.
        host.wait(lambda: frames_logged(host) > join_test.MENU_START_FRAME, "frames enough to reach the map",
                  LEVEL_SECONDS, every=2)
        port = host_session(host)
        join(a, port, 2)
        a.click("pick-peppy")
        host.wait_text("player2", r"^Player 2: Peppy")
        a.click("ready")
        host.wait_item("start", enabled=True)
        host.click("start")
        frames, _ = check_level(games, "Fox,Peppy,-,-")
        _, before, _ = host.rows()
        states = {row[1] for row in before[-30:]}
        expect(states != {join_test.GSTATE_TITLE}, f"the host was still on the title screen: game state {states}")
        return f"host came from game state {sorted(states)}, client from the title screen: same hash on {frames} frames"

    return level_run(args, games, body)


def start_three(games, port):
    """Players 2 and 3 join and pick Falco and Slippy, the host clicks Start, and every game gets to the level."""
    host, a, b = games
    join(a, port, 2)
    join(b, port, 3)
    a.wait_item("pick-falco", enabled=True)
    a.click("pick-falco")
    host.wait_text("player2", r"^Player 2: Falco")
    a.click("ready")
    b.wait_item("pick-slippy", enabled=True)
    b.click("pick-slippy")
    host.wait_text("player3", r"^Player 3: Slippy")
    b.click("ready")
    host.wait_item("start", enabled=True)
    host.click("start")
    for game in games:
        game.wait_text("level", r"The level has started", LEVEL_SECONDS)


def scenario_game_leave(args, exe, out):
    """A player leaves during a level, then the same three games hold a second session and start a level again (#132)."""
    host, a, b = games = [Game(exe, name, out, seeds=join_test.SEEDS[seeds])
                          for name, seeds in (("host", "host"), ("a", "client0"), ("b", "client1"))]

    def body():
        open_windows(games)
        start_three(games, host_session(host))
        for game in games:
            game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)

        # Player 2 leaves in the level. Every frame needs every player, so the level cannot go on as it is; with
        # another player still there the session survives: the host starts the level again for the two who stay, and
        # both read one line about it (docs/coop/PROTOCOL.md, Recovery). The one who left goes on alone in its level.
        frames = {game.name: frames_logged(game) for game in games}
        a.click("leave")
        a.wait_text("status", r"Not in a session\.")
        host.wait_text("message", r"Player 2 left\. Starting the level again together\.")
        b.wait_text("message", r"Player 2 left\. Starting the level again together\.")
        host.wait_text("status", r", 2 of 4 players\.")
        b.wait_text("status", r" as player 3\.")
        for game in (host, b):
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
        for game in games:
            game.wait(lambda g=game: frames_logged(g) > frames[g.name] + 60, "frames after the leave", STEP_SECONDS,
                      every=1)
        a.wait(lambda: "level" not in a.texts, "the level line gone after the session")

        # Player 3 leaves too. Nobody is left to start the level again with, so the session ends as it always did
        # (#160): the host says who left, and every game goes on alone in its level.
        frames = {game.name: frames_logged(game) for game in games}
        host.session_ends()
        b.click("leave")
        b.wait_text("status", r"Not in a session\.")
        host.wait_text("message", r"Player 3 left, so the session is over")
        host.wait_text("status", r"Not in a session\.")
        for game in games:
            game.wait(lambda g=game: frames_logged(g) > frames[g.name] + 60, "frames after the second leave",
                      STEP_SECONDS, every=1)
        for game in games:
            game.wait(lambda g=game: "level" not in g.texts, "the level line gone after the session")

        # The same games hold a second session, in the level they are in, and start again. The join watch reports
        # level_running once per run, so the second start is checked from the menu and the frames: every game says it
        # started, keeps going and keeps all three players past the time-out.
        start_three(games, host_session(host))
        frames = {game.name: frames_logged(game) for game in games}
        time.sleep(TIMEOUT_MS / 1000 + 2)  # longer than the time-out: a player kept in by mistake would drop now
        for game in games:
            game.wait(lambda g=game: frames_logged(g) > frames[g.name] + 60, "frames after the second start",
                      STEP_SECONDS, every=1)
        host.wait_text("status", r", 3 of 4 players\.")
        a.wait_text("status", r" as player 2\.")
        b.wait_text("status", r" as player 3\.")
        stall = max(longest_stall(game) for game in games)
        return f"3 games: player 2 left in the level and the level started again for the two who stayed, player 3 " \
               f"left and the session ended, then a second session and level held past the time-out; longest stall " \
               f"{stall} ms"

    return level_run(args, games, body)


def target(asan):
    return "coop_menu_test_asan" if asan else "coop_menu_test"


def find_exe(build_dir, config, asan=False):
    name = target(asan) + (".exe" if IS_WINDOWS else "")
    for path in (build_dir / "coop-menu-test" / name, build_dir / "coop-menu-test" / config / name):
        if path.exists():
            return path
    return None


def scenario_program(mode):
    def run(args, exe, out):
        result = subprocess.run([str(exe), mode], capture_output=True, text=True, timeout=120, encoding="utf-8",
                                errors="replace")
        (out / f"{mode}.log").write_text(result.stdout + result.stderr, encoding="utf-8")
        line = (result.stdout.strip().splitlines() or [f"no output, exit code {result.returncode}"])[-1]
        expect(result.returncode == 0 and line.startswith("PASS"), line)
        return line
    return run


def relay_server_start(out, name="relay"):
    """Starts tools/coop/relay_server.py on a free loopback port. Returns (process, log file, port)."""
    info = out / f"{name}-info.json"
    log_path = out / f"{name}-server.log"
    server_script = ROOT / "tools" / "coop" / "relay_server.py"
    log = open(log_path, "w", encoding="utf-8")
    server = subprocess.Popen([sys.executable, "-u", str(server_script), "--bind", "127.0.0.1", "--port", "0",
                               "--info-file", str(info), "--verbose"], stdout=log, stderr=subprocess.STDOUT)
    try:
        deadline = time.monotonic() + 10
        port = None
        while time.monotonic() < deadline:
            if server.poll() is not None:
                log.flush()
                detail = log_path.read_text(encoding="utf-8", errors="replace")[-400:]
                raise Fail(f"relay server exited with {server.returncode}: {detail}")
            try:
                port = json.loads(info.read_text(encoding="utf-8"))["port"]
                break
            except (OSError, ValueError, KeyError):
                time.sleep(0.05)
        expect(port is not None, "relay server did not write its port")
        return server, log, port
    except BaseException:
        relay_server_stop(server, log)
        raise


def relay_server_stop(server, log):
    server.terminate()
    try:
        server.wait(timeout=5)
    except subprocess.TimeoutExpired:
        server.kill()
        server.wait()
    log.close()


def scenario_relay(args, exe, out):
    """tools/coop/relay_server.py plus coop_menu_test relay: a host and two clients join with a room code over UDP
    through the relay server, with no direct address or port for the host."""
    server, log, port = relay_server_start(out)
    try:
        result = subprocess.run([str(exe), "relay", f"127.0.0.1:{port}"], capture_output=True, text=True,
                                timeout=120, encoding="utf-8", errors="replace")
        (out / "relay.log").write_text(result.stdout + result.stderr, encoding="utf-8")
        line = (result.stdout.strip().splitlines() or [f"no output, exit code {result.returncode}"])[-1]
        expect(result.returncode == 0 and line.startswith("PASS"), line)
        return line
    finally:
        relay_server_stop(server, log)


NAME_CVAR_258 = "gCoopName"  # src/port/coop/ui/menu_window.cpp: where the window keeps the name


def saved_cvar(game, name):
    """What the game's own config holds for a CVar, None if nothing (yet)."""
    try:
        cvars = json.loads((game.run / "starship.cfg.json").read_text(encoding="utf-8")).get("CVars", {})
    except (OSError, ValueError):
        return None
    value = cvars.get(name)
    return None if value is None else str(value)


def saved_name_258(game):
    """What the game's own config holds for the player's name, None if nothing (yet)."""
    return saved_cvar(game, NAME_CVAR_258)


def scenario_game_names_258(args, exe, out):
    """#258: each player types a name in the window before hosting or joining. The field takes what the game's font
    draws, upper case, at most 8 characters; both windows show both names; each game keeps its own in its own config,
    and a game that starts with that config hosts under it without typing."""
    games = []

    def body():
        host, a = games[0], games[1]
        open_windows(games)
        host.click("tab-settings")
        a.click("tab-settings")
        host.type("name", "Captain Fox")  # 8 at most: CAPTAIN and a space, which the session drops
        a.type("name", "sam_ok,!")  # _ and , are not in the font
        port = host_session(host)
        host.wait_text("player1", r"^Player 1 \(you\): CAPTAIN, Fox(, ready)?$")
        join(a, port, 2)
        a.wait_text("player1", r"^Player 1: CAPTAIN, Fox")
        a.wait_text("player2", r"^Player 2 \(you\): SAMOK!, no character yet(, (?:not )?ready)?$")
        host.wait_text("player2", r"^Player 2: SAMOK!, no character yet")
        for game, want in ((host, "CAPTAIN"), (a, "SAMOK!")):
            game.wait(lambda g=game, w=want: saved_name_258(g) == w, f"{want} in the game's own config")
        a.session_ends()
        host.click("leave")
        a.wait_text("status", r"Not in a session\.")
        for game in (host, a):
            game.stop()

        again = Game(exe, "again", out, {NAME_CVAR_258: "CAPTAIN"})
        games.append(again)
        open_windows([again])
        host_session(again)
        again.wait_text("player1", r"^Player 1 \(you\): CAPTAIN, Fox(, ready)?$")
        return "typed Captain Fox and sam_ok,!: both windows show CAPTAIN and SAMOK!, both saved; a new game hosts as CAPTAIN"

    games.extend([Game(exe, "host", out), Game(exe, "a", out)])
    return level_run(args, games, body)


def scenario_game_chat(args, exe, out):
    """Text chat: a message typed in the Co-op window shows there on every game, and in a level the game draws it on
    the screen (host's chat trace, state 7). In a level the gamepad drives the game with the Co-op window open on host
    and client (player traces, SF64_COOP_TRACE: A and D-pad on pad0, and the D-pad still sends its quick message);
    while the window shows its keyboard navigation cursor (Tab), all game input is blocked and the pad does not move
    through the window either; keys move through the window and a mouse click still sends a quick message. With the
    window closed, one D-pad press on the pad sends each quick message (Left Help!, Up Nice shot!, Right Thanks!)."""
    pad = out / "pad-chat-host.txt"
    pad.write_text("", encoding="utf-8")
    pad_a = out / "pad-chat-a.txt"
    pad_a.write_text("", encoding="utf-8")
    host = Game(exe, "host", out, env_extra={"SF64_COOP_CHAT_TRACE": "chat-trace.txt",
                                              "SF64_COOP_TRACE": "game-trace.txt",
                                              "SF64_COOP_TEST_PAD": str(pad)})
    a = Game(exe, "a", out, env_extra={"SF64_COOP_TEST_PAD": str(pad_a), "SF64_COOP_TRACE": "game-trace.txt"})
    games = [host, a]

    def trace_text():
        try:
            return (host.run / "chat-trace.txt").read_text(encoding="utf-8", errors="replace")
        except OSError:
            return ""

    def trace_mark():
        return len(trace_text().splitlines())

    def trace_since(mark, text):
        return any(("state=7" in line) and (text in line) for line in trace_text().splitlines()[mark:])

    def pad_rows_of(game):
        try:
            text = (game.run / "game-trace.txt").read_text(encoding="utf-8", errors="replace")
        except OSError:
            return []
        return [line for line in text.splitlines() if line.startswith("frame=") and " pad0=" in line]

    def pad_rows():
        return pad_rows_of(host)

    def client_rows_since(mark, least=180):
        new = pad_rows_of(a)[mark:]
        return new if len(new) >= least else None

    def pad0_button(row):
        found = re.search(r"\bpad0=(-?\d+),", row)
        return int(found.group(1)) if found else 0

    def pad1_button(row):
        found = re.search(r"\bpad1=(-?\d+),", row)
        return int(found.group(1)) if found else 0

    def pad_rows_since(mark, least=1):
        new = pad_rows()[mark:]
        return new if len(new) >= least else None

    def pad_bits_since(mark):
        bits = 0
        for row in pad_rows()[mark:]:
            bits |= pad0_button(row)
        return bits

    def body():
        open_windows(games)
        host.click("tab-settings")
        a.click("tab-settings")
        host.type("name", "Captain Fox")
        a.type("name", "sam!")
        port = host_session(host)
        host.wait_text("player1", r"^Player 1 \(you\): CAPTAIN, Fox(, ready)?$")
        join(a, port, 2)
        a.wait_text("player2", r"^Player 2 \(you\): SAM!, no character yet(, (?:not )?ready)?$")
        host.wait_text("status", r", 2 of 4 players\.")

        # The window: both games show the line with its speaker's name and time; lower case, punctuation and accents
        # stay as typed.
        host.type("chat-input", "Hello, Sam! How's it going?")
        host.wait_item("chat-send", enabled=True)
        host.click("chat-send")
        host.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Hello, Sam! How's it going\?")
        a.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Hello, Sam! How's it going\?")
        a.type("chat-input", "Hi host, café señor. ¿Listo?")
        a.wait_item("chat-send", enabled=True)
        a.click("chat-send")
        a.wait_text("chat-log", r"\d\d:\d\d SAM!: Hi host, café señor\. ¿Listo\?")
        host.wait_text("chat-log", r"\d\d:\d\d SAM!: Hi host, café señor\. ¿Listo\?")

        # Quick messages: one click on Help! sends it to everyone; item 11 adds Watch out!.
        a.click("chat-quick-help")
        a.wait_text("chat-log", r"\d\d:\d\d SAM!: Help!")
        host.wait_text("chat-log", r"\d\d:\d\d SAM!: Help!")
        a.wait_item("chat-quick-watch-out", enabled=True, label="Watch out!")
        a.click("chat-quick-watch-out")
        a.wait_text("chat-log", r"\d\d:\d\d SAM!: Watch out!")
        host.wait_text("chat-log", r"\d\d:\d\d SAM!: Watch out!")

        # Enter, with the window closed, opens the window and focuses the chat field; Enter in the field sends.
        toggle_window(host)
        host.wait(lambda g=host: "chat-input" not in g.items, "the Co-op window closing")
        host.key("enter")
        host.wait_focus("chat-input")
        host.type("chat-input", "sent with enter")
        host.key("enter")
        host.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: sent with enter")
        a.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: sent with enter")

        # The field keeps at most 48 characters: 60 typed digits send the first 48.
        digits = "123456789012345678901234567890123456789012345678901234567890"
        host.type("chat-input", digits)
        host.click("chat-send")
        host.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: 123456789012345678901234567890123456789012345678(?: \||$)")
        a.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: 123456789012345678901234567890123456789012345678(?: \||$)")

        # Tab moves through the window, the D-pad moves between the quick buttons and A or Enter activates one.
        # Enter with the window already open and no item focused focuses the chat field too.
        toggle_window(host)
        host.wait(lambda g=host: "chat-input" not in g.items, "the Co-op window closing")
        toggle_window(host)
        host.wait_item("chat-input")
        host.key("enter")
        host.wait_focus("chat-input", 10)
        for _ in range(60):
            host.read()
            if host.focus == "chat-quick-help":
                break
            before = host.focus
            host.key("tab")
            host.wait(lambda b=before: host.focus is not None if b is None else host.focus not in (None, b),
                      "focus moving on Tab", 10)
        expect(host.focus == "chat-quick-help", f"Tab did not reach the quick messages, focus {host.focus}")
        host.pad("right")
        host.wait_focus("chat-quick-nice", 10)
        host.pad("a")
        host.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Nice shot!")
        a.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Nice shot!")
        host.pad("right")
        host.wait_focus("chat-quick-thanks", 10)
        host.key("enter")
        host.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Thanks!")
        a.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Thanks!")

        # In the level: a message sent there is in the windows and drawn on the host's game screen.
        a.wait_item("pick-falco", enabled=True)
        a.click("pick-falco")
        host.wait_text("player2", r"^Player 2: SAM!, Falco")
        a.click("ready")
        host.wait_item("start", enabled=True)
        host.click("start")
        for game in games:
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
        a.type("chat-input", "In the level, café!")
        a.wait_item("chat-send", enabled=True)
        a.click("chat-send")
        host.wait_text("chat-log", r"\d\d:\d\d SAM!: In the level, café!")
        host.wait(lambda: any("state=7" in line and "SAM!:_In_the_level,_café!" in line
                              for line in trace_text().splitlines()),
                  "the chat line on the game's screen", LEVEL_SECONDS)
        chat_rows = [line for line in trace_text().splitlines() if "In_the_level" in line]

        # In the level the Co-op window is still open on both games and the gamepad still drives the game: the SDL
        # test pad's A and D-pad right reach the host's pad0 (bits 0x8000 and 0x0100 in the player trace) and right
        # sends the Thanks! quick message on the game's screen. The trace flushes every 60 game frames, so wait for 180
        # new rows: that covers both 6-frame presses even when rows written before them are still in the game's buffer.
        mark = len(pad_rows())
        chat_mark = trace_mark()
        host.gamepad("a")
        host.gamepad("right")
        traced = host.wait(lambda: pad_rows_since(mark, 180),
                           "player trace rows after gamepad presses with the window open in the level", 30)
        bits = 0
        for row in traced:
            bits |= pad0_button(row)
        expect((bits & 0x8100) == 0x8100,
               f"a gamepad press did not reach the game with the Co-op window open: pad0 {bits:#x}")
        host.wait(lambda: trace_since(chat_mark, "CAPTAIN:_Thanks!"),
                  "Thanks! from the gamepad on the game's screen with the window open", 30)
        a.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Thanks!")

        # The client's local pad reaches player 2's slot with its own Co-op window open too: the routed slot 1 shows
        # D-pad left (0x0200) in the client's player trace and sends player 2's Help! to the host.
        mark = len(pad_rows_of(a))
        chat_mark = trace_mark()
        a.gamepad("left")
        client_rows = a.wait(lambda: client_rows_since(mark),
                             "the client's player trace rows after its gamepad press with the window open", 30)
        client_bits = 0
        for row in client_rows:
            client_bits |= pad1_button(row)
        expect(client_bits & 0x0200,
               f"the client's gamepad press did not reach its player slot with the Co-op window open: pad1 {client_bits:#x}")
        host.wait(lambda: trace_since(chat_mark, "SAM!:_Help!"),
                  "player 2's Help! from the gamepad on the host's screen with the client's window open", 30)

        # Tab shows the window's keyboard navigation cursor on the quick messages; while it is there, all game input
        # is blocked and the pad does not move through the Co-op window either.
        for _ in range(60):
            host.read()
            if host.focus == "chat-quick-help":
                break
            before = host.focus
            host.key("tab")
            host.wait(lambda b=before: host.focus is not None if b is None else host.focus not in (None, b),
                      "focus moving on Tab", 10)
        expect(host.focus == "chat-quick-help", f"Tab did not reach chat-quick-help, focus {host.focus}")
        mark = len(pad_rows())
        a.read()
        client_log = a.texts.get("chat-log", "")
        host.gamepad("a")
        host.gamepad("right")
        traced = host.wait(lambda: pad_rows_since(mark, 180),
                           "player trace rows after gamepad presses on the quick messages", 30)
        buttons = sorted({pad0_button(row) for row in traced})
        expect(buttons == [0], f"a gamepad press reached the game while navigating quick messages: pad0 {buttons}")
        a.read()
        expect(a.texts.get("chat-log", "") == client_log,
               "a gamepad D-pad press sent a quick message while the window was navigating")

        # In a level the pad does not drive the Co-op window: D-pad right leaves the focus on Help! and A sends
        # nothing. The arrow keys and Enter still move through the window and activate a quick message.
        host.pad("right")
        time.sleep(0.4)
        host.read()
        expect(host.focus == "chat-quick-help",
               f"a pad press moved through the Co-op window in the level, focus {host.focus}")
        host.pad("a")
        time.sleep(0.4)
        a.read()
        expect(a.texts.get("chat-log", "") == client_log,
               "a pad A press on the Co-op window in the level sent a message")
        host.key("right")
        host.wait_focus("chat-quick-nice", 10)
        host.key("enter")
        host.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Nice shot!")
        a.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Nice shot!")
        host.key("right")
        host.wait_focus("chat-quick-thanks", 10)
        host.key("enter")
        host.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Thanks!")
        a.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Thanks!")

        # A click on a quick message still sends it through the window. Closing the Co-op window in the level gives
        # the window back to the mouse and keys; the same test pad's A and D-pad right still reach the game's pad0.
        host.click("chat-quick-nice")
        host.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Nice shot!")
        toggle_window(host)
        host.wait(lambda g=host: "chat-input" not in g.items, "the Co-op window closing in the level")

        # With the Co-op window closed in the level, one D-pad press on the gamepad sends each quick message. The
        # host's chat trace shows the last two on the game's screen; the client's open window lists all three.
        mark = trace_mark()
        host.gamepad("left")
        host.wait(lambda: trace_since(mark, "CAPTAIN:_Help!"), "Help! from the gamepad on the game's screen", 30)
        mark = trace_mark()
        host.gamepad("up")
        host.wait(lambda: trace_since(mark, "CAPTAIN:_Help!|CAPTAIN:_Nice_shot!"),
                  "Nice shot! from the gamepad on the game's screen", 30)
        mark = trace_mark()
        host.gamepad("right")
        host.wait(lambda: trace_since(mark, "CAPTAIN:_Nice_shot!|CAPTAIN:_Thanks!"),
                  "Thanks! from the gamepad on the game's screen", 30)
        a.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Help! \| \d\d:\d\d CAPTAIN: Nice shot! \| \d\d:\d\d CAPTAIN: "
                                r"Thanks!")
        mark = trace_mark()
        host.gamepad("down")
        host.wait(lambda: trace_since(mark, "CAPTAIN:_Thanks!|CAPTAIN:_Watch_out!"),
                  "Watch out! from the gamepad on the game's screen", 30)
        a.wait_text("chat-log", r"\d\d:\d\d CAPTAIN: Watch out!")
        expect("chat-input" not in host.items, "the Co-op window opened for a gamepad quick message")

        # The same pad also reaches the game: A and D-pad right show pad0 bits 0x8000 and 0x0100.
        mark = len(pad_rows())
        host.gamepad("a")
        host.gamepad("right")
        host.wait(lambda: (pad_bits_since(mark) & 0x8100) == 0x8100,
                  "the test pad's A and D-pad right reaching the game after the Co-op window closed", 30)
        return (f"chat both ways in the window with accents; Enter, Tab, keys, D-pad and quick messages; in the "
                f"level the gamepad drove the game with the Co-op window open on host and client (pad0 0x8100 on the "
                f"host, pad1 0x0200 on the client, Thanks! and player 2's Help! on the game screen), while navigating all "
                f"game input stopped and the pad left the window alone, and with the window closed Left, Up, Right "
                f"and Down sent Help!, Nice shot!, Thanks! and Watch out!; on the game screen: {chat_rows[-1][:100]}")

    return level_run(args, games, body)


LAST_ADDRESS_CVAR = "gCoopLastAddress"
LAST_PORT_CVAR = "gCoopLastPort"
SPLIT_LEVEL_CVAR = "gCoopSplitLevel"
SPLIT_WINGMAN_CVAR = "gCoopSplitWingman"


def scenario_game_profiles_presets(args, exe, out):
    """Follow-up items 3, 4, 5, 7, 8: saved profiles, remembered ship colors, full color picker and palette codes,
    editable and shareable room presets, team preview/clash helper, preferred wingman and restore last room."""
    picture = (out / "profile-avatar.png").resolve()
    radio_png(picture)
    games = []

    def body():
        host = Game(exe, "profiles-host", out)
        games.append(host)
        open_windows([host])

        # --- Item 3: profile saves and restores name, picture, ship colors and preferred wingman. ---
        host.click("tab-settings")
        host.type("name", "Alice")
        host.wait(lambda g=host: saved_cvar(g, "gCoopName") == "ALICE", "name saved")
        host.type("picture", str(picture))
        host.click("picture-use")
        host.wait_text("picture-message", r"Picture loaded\.")
        host.click("preferred-wingman")
        host.wait_item("preferred-wingman-3")
        host.click("preferred-wingman-3")
        host.wait_item("preferred-wingman", label="Falco")
        host.type("profile-name", "Main")
        host.click("profile-save")
        host.wait_text("profile-message", r"Saved profile in slot 1\.")
        expect((saved_cvar(host, "gCoopProfile1") or "").startswith("Main|"),
               f"profile not saved: {saved_cvar(host, 'gCoopProfile1')}")
        host.type("name", "Bob")
        host.wait(lambda g=host: saved_cvar(g, "gCoopName") == "BOB", "name changed")
        host.click("picture-clear")
        host.wait(lambda g=host: saved_cvar(g, "gCoopPicture") == "", "picture cleared")
        host.click("preferred-wingman")
        host.wait_item("preferred-wingman-0")
        host.click("preferred-wingman-0")
        host.wait_item("preferred-wingman", label="None")
        host.click("profile-load")
        host.wait_text("profile-message", r"Loaded profile from slot 1\.")
        host.wait(lambda g=host: saved_cvar(g, "gCoopName") == "ALICE" and
                    saved_cvar(g, "gCoopPicture") == str(picture) and
                    saved_cvar(g, "gCoopPreferredPick") == "3",
                   "profile restores name, picture and preferred wingman")
        host.wait_item("preferred-wingman", label="Falco")

        # --- Item 3/4: ship colors remember without a level, then the color picker and palette import. ---
        host.click("tab-play")
        port = host_session(host)
        host.wait_item("ship-color", label="Standard")
        host.wait_item("ship-model", label="Arwing")
        host.click("ship-model")
        host.wait_item("ship-model-3")
        host.click("ship-model-3")
        host.wait_item("ship-model", label="Venom Fighter 1")
        host.wait_text("ship-mod-note", r"changes only the Arwing")
        host.wait(lambda g=host: (saved_cvar(g, "gCoopShip1") or "").endswith(",3"),
                   "Venom Fighter 1 saved to the config without a level start")
        host.wait_text("team-preview-0", r"P1 .*Fox - Standard - Venom Fighter 1")
        host.click("ship-color")
        host.click("ship-color-2")
        host.wait_item("ship-color", label="Gold")
        host.click("ship-accent")
        host.click("ship-accent-6")
        host.wait_item("ship-accent", label="Violet")
        host.wait(lambda g=host: (saved_cvar(g, "gCoopShip1") or "").startswith("2,6,"),
                   "Gold/Violet saved to the config without a level start")

        client = Game(exe, "profiles-client", out)
        games.append(client)
        open_windows([client])
        join(client, port, 2)
        host.wait_text("status", r", 2 of 4 players\.")
        host.wait_text("team-preview-0", r"P1 .*Fox - Gold/Violet")
        host.wait_text("team-preview-1", r"P2 .*no character - Standard")
        expect("color-clash" not in host.texts, "clash warning with different colors")
        expect(not host.items["auto-color"][0], "auto-color enabled without a clash")

        # --- Item 7: the same primary color shows the clash warning and Unused color fixes it. ---
        client.wait_item("ship-color", label="Standard")
        client.click("ship-color")
        client.click("ship-color-2")
        client.wait_item("ship-color", label="Gold")
        host.wait_text("player2", r"^Player 2: no character yet - Gold")
        host.wait_text("color-clash", r"Color clash: P1 and P2 share the same ship color")
        host.wait_item("auto-color", enabled=True)
        host.click("auto-color")
        host.wait_item("ship-color", label="Crimson")
        host.wait_text("team-preview-0", r"P1 .*Fox - Crimson/Violet")
        host.wait(lambda g=host: "color-clash" not in g.texts, "clash warning cleared")
        host.wait_item("auto-color", enabled=False)

        # --- Item 4: Custom shows the full picker and RGB sliders; a palette code imports custom RGB. ---
        host.click("ship-color")
        host.wait_item("ship-color-8")
        host.click("ship-color-8")
        host.wait_item("ship-color", label="Custom")
        host.wait_item("ship-custom-picker")
        for channel in ("r", "g", "b"):
            host.wait_item(f"ship-custom-{channel}")
        host.click("palette-share")
        host.wait_item("palette-code")
        host.type("palette-code", "STARSHIP-COLOR-1|Custom|Custom|112233|445566")
        host.click("palette-import")
        host.wait_text("palette-message", r"Palette imported\.")
        host.wait(lambda g=host: saved_cvar(g, "gCoopShip1") == "8,9,17,34,51,68,85,102,3",
                   "custom RGB saved as scheme 8, accent 9 with 112233 and 445566, ship model 3")
        host.wait_text("player1", r"^Player 1 \(you\): ALICE, Fox - Custom/Custom - Venom Fighter 1(, ready)?$")
        host.wait_item("ship-accent-picker")
        host.click("palette-copy")
        host.wait_text("palette-message", r"Palette copied\.|Could not copy.")
        host.click("palette-close")
        host.wait(lambda g=host: "palette-code" not in g.items, "palette panel closed")

        # --- Items 5 and 8: presets save rules, rename, copy, delete and import a shared code. ---
        host.click("max-players")
        host.wait_item("max-players-3")
        host.click("max-players-3")
        host.wait_item("max-players", label="3 players")
        host.click("lives")
        host.wait_item("lives-5")
        host.click("lives-5")
        host.wait_item("lives", label="5")
        host.click("shared-lives")
        host.click("friendly-fire")
        host.wait_item("friendly-fire-1")
        host.click("friendly-fire-1")
        host.wait_item("friendly-fire", label="Half damage")
        host.click("late-join")
        host.click("preset-share")
        host.wait_item("preset-name", label="Preset name")
        host.type("preset-name", "Boss Night")
        host.click("preset-save")
        host.wait(lambda g=host: (saved_cvar(g, "gCoopRoomPreset1") or "").startswith("Boss Night|"),
                   "room preset saved")
        expect(saved_cvar(host, "gCoopRoomPreset1") == "Boss Night|0|0|1|3|0|1|0|0|5",
               f"preset fields wrong: {saved_cvar(host, 'gCoopRoomPreset1')}")
        host.type("preset-name", "Weekly")
        host.click("preset-rename")
        host.wait(lambda g=host: (saved_cvar(g, "gCoopRoomPreset1") or "").startswith("Weekly|"),
                   "preset renamed")
        host.wait_text("preset-message", r"Renamed in slot 1\.")
        host.click("preset-duplicate")
        host.wait(lambda g=host: (saved_cvar(g, "gCoopRoomPreset2") or "").startswith("Weekly copy|"),
                   "preset copied")
        host.wait_text("preset-message", r"Copied to slot 2\.")
        host.click("room-preset")
        host.wait_item("room-preset-2")
        host.click("room-preset-2")
        host.wait_item("room-preset", label="2: Weekly copy")
        host.click("preset-delete")
        host.wait(lambda g=host: saved_cvar(g, "gCoopRoomPreset2") == "", "preset slot 2 deleted")
        host.click("room-preset")
        host.wait_item("room-preset-3")
        host.click("room-preset-3")
        host.wait_item("room-preset", label="3: (empty)")
        host.type("preset-code", "STARSHIP-ROOM-1|Boss Rush|1|0|1|3|0|1|0|0|5")
        host.click("preset-import-code")
        host.wait_text("preset-message", r"Imported into slot 3\.")
        expect(saved_cvar(host, "gCoopRoomPreset3") == "Boss Rush|1|0|1|3|0|1|0|0|5",
               f"imported preset wrong: {saved_cvar(host, 'gCoopRoomPreset3')}")
        host.wait_item("friendly-fire", label="Half damage")
        host.wait_item("lives", label="5")
        host.wait_item("max-players", label="3 players")
        host.click("preset-share-close")
        host.wait(lambda g=host: "preset-code" not in g.items, "preset share panel closed")

        # Save the profile again now that it holds the custom palette, then leave so the last room is remembered.
        host.click("leave")
        host.wait_text("status", r"Not in a session\.")
        last_room = saved_cvar(host, "gCoopLastRoom")
        expect(last_room == "STARSHIP-ROOM-1|Last room|1|0|1|3|0|1|0|0|5",
               f"last room code wrong: {last_room}")
        host.click("tab-settings")
        host.click("profile-save")
        host.wait_text("profile-message", r"Saved profile in slot 1\.")
        profile_text = saved_cvar(host, "gCoopProfile1")
        expect(profile_text is not None and "8,9,17,34,51,68,85,102,3" in profile_text,
               f"profile lacks the custom palette or ship model: {profile_text}")
        host.stop()

        # --- Restart: the saved last room and profile come back and the profile's wingman is asked for on join. ---
        host2 = Game(exe, "profiles-host2", out,
                     {LAST_PORT_CVAR: "0", "gCoopLastRoom": last_room, "gCoopRestoreRoom": 1,
                      "gCoopProfile1": profile_text, "gCoopName": "NOBODY"})
        games.append(host2)
        open_windows([host2])
        host2.click("tab-settings")
        host2.wait_item("profile-slot", label="1: Main")
        host2.click("profile-load")
        host2.wait_text("profile-message", r"Loaded profile from slot 1\.")
        host2.wait(lambda g=host2: saved_cvar(g, "gCoopName") == "ALICE" and
                     saved_cvar(g, "gCoopShip1") == "8,9,17,34,51,68,85,102,3" and
                     saved_cvar(g, "gCoopPreferredPick") == "3",
                    "profile restores name, custom ship colors, ship model and preferred wingman after a restart")
        port = host_session(host2)
        host2.wait_item("ship-model", label="Venom Fighter 1")
        host2.wait_item("friendly-fire", label="Half damage")
        host2.wait_item("lives", label="5")
        host2.wait_item("max-players", label="3 players")
        host2.wait_item("balance", label="Co-op balance")
        host2.wait_text("player1", r"^Player 1 \(you\): ALICE, Fox - Custom/Custom - Venom Fighter 1(, ready)?$")

        preferred = Game(exe, "profiles-preferred", out, {"gCoopProfile1": profile_text})
        games.append(preferred)
        open_windows([preferred])
        preferred.click("tab-settings")
        preferred.click("profile-load")
        preferred.wait(lambda g=preferred: saved_cvar(g, "gCoopPreferredPick") == "3",
                       "preferred wingman loaded from the profile")
        join(preferred, port, 2)
        host2.wait_text("player2", r"^Player 2: ALICE, Falco")
        preferred.wait_text("player2", r"^Player 2 \(you\): ALICE, Falco")

        # Old 8-value ship choices (no model) and an old profile line load as the Arwing (0).
        parts = profile_text.split("|")
        old_seats = [part.rsplit(",", 1)[0] for part in parts[5:7]]
        old_profile = "|".join(parts[:5] + old_seats + parts[7:])
        old = Game(exe, "profiles-old", out,
                   {"gCoopShip1": "8,9,17,34,51,68,85,102", "gCoopProfile1": old_profile})
        games.append(old)
        open_windows([old])
        old.wait(lambda g=old: saved_cvar(g, "gCoopShip1") == "8,9,17,34,51,68,85,102,0",
                 "old 8-value ship choice loads as the Arwing")
        host_session(old)
        old.wait_item("ship-model", label="Arwing")
        old.wait_item("ship-color", label="Custom")
        old.click("profile-load")
        old.wait_text("profile-message", r"Loaded profile from slot 1\.")
        old.wait(lambda g=old: saved_cvar(g, "gCoopName") == "ALICE" and
                   saved_cvar(g, "gCoopShip1") == "8,9,17,34,51,68,85,102,0",
                 "old profile with 8-value ship choices loads as the Arwing")
        old.wait_item("ship-model", label="Arwing")

        return ("profiles saved and restored name, picture, custom ship colors, ship model and preferred wingman "
                "across a restart; the ship choice saved without a level; old 8-value ship choice text and an old "
                "profile line loaded as the Arwing; team preview showed both players, warned on a color clash and "
                "Unused color fixed it; Custom showed the picker and RGB sliders, a palette code imported custom "
                "RGB, palette copy filled the field; presets saved rules, renamed, copied, deleted and imported a "
                "shared code; last room restored after restart; the profile's preferred wingman was picked "
                "automatically on join")

    return level_run(args, games, body)


def friendly_fire_scenario(args, exe, out, kind):
    """Forced friendly-fire hit: a real host shot is forced onto the client's ship at off, half and full strength with
    Original balance; both games must show the expected shield drop and stay equal. kind is laser (on-rails single
    laser, 20 base), all_range (single laser in the Endless survival Training arena, all-range, 20 base) or bomb
    (one-frame-fuse bomb that explodes at the target and applies one blast frame, 80 base)."""
    if kind == "bomb":
        cases = (("off", 0, 0, "Off"), ("half", 1, 40, "Half damage"), ("full", 2, 80, "Full damage"))
        poke = "0:0:friendlybomb:1@0"
        settle = 60
        title = "friendly-fire bomb blast"
        endless = False
        prefix = "ffb"
        want_mode, want_level = "0", "0"
    elif kind == "all_range":
        cases = (("off", 0, 0, "Off"), ("half", 1, 10, "Half damage"), ("full", 2, 20, "Full damage"))
        poke = f"0:0:friendly:1@{TRAINING}"
        settle = 30
        title = "friendly-fire all-range laser hit"
        endless = True
        prefix = "ffa"
        want_mode, want_level = "1", str(TRAINING)
    else:
        cases = (("off", 0, 0, "Off"), ("half", 1, 10, "Half damage"), ("full", 2, 20, "Full damage"))
        poke = "0:0:friendly:1@0"
        settle = 30
        title = "friendly-fire laser hit"
        endless = False
        prefix = "ff"
        want_mode, want_level = "0", "0"
    games = []

    def view_rows(game):
        try:
            text = (game.run / "view-trace.txt").read_text(encoding="utf-8", errors="replace")
        except OSError:
            return []
        rows = []
        for line in text.splitlines():
            if line.startswith("frame="):
                rows.append(dict(kv.split("=", 1) for kv in line.split() if "=" in kv))
        return rows

    def body():
        summary = []
        for name, level, expected, label in cases:
            host, a = pair = [Game(exe, f"{prefix}-{name}-{who}", out, seeds=join_test.SEEDS[seeds],
                                   env_extra={"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_VIEW_POKE": poke})
                              for who, seeds in (("host", "host"), ("a", "client0"))]
            games.extend(pair)
            open_windows(pair)
            host.click("tab-play")
            port = host_session(host)
            host.wait_item("balance", label="Original")
            host.wait_item("friendly-fire", label="Off")
            if level > 0:
                host.click("friendly-fire")
                host.wait_item(f"friendly-fire-{level}", enabled=True)
                host.click(f"friendly-fire-{level}")
                host.wait_item("friendly-fire", label=label)
            if endless:
                host.wait_item("mode", label="Campaign")
                host.click("mode")
                host.click("mode-1")
                host.wait_item("mode", label="Endless survival")
            join(a, port, 2)
            a.wait_item("pick-falco", enabled=True)
            a.click("pick-falco")
            a.wait_item("pick-falco", enabled=False)
            a.click("ready")
            host.wait_text("player2", r"^Player 2: Falco, ping [^,]+, ready$")
            host.wait_item("start", enabled=True)
            host.click("start")
            for game in pair:
                game.wait_text("level", r"The level has started", LEVEL_SECONDS)
                game.wait(lambda g=game: in_level(g), "frame in the level", LEVEL_SECONDS)
            results = {}
            for game in pair:
                def settled(g=game):
                    rows = view_rows(g)
                    marker = next((row for row in rows if row.get("ffhit", "").startswith("0:1:")), None)
                    if marker is None:
                        return False
                    frame = int(marker["ffhit"].split(":")[2])
                    after = next((row for row in rows if int(row.get("frame", "-1")) >= frame + settle), None)
                    if after is None:
                        return False
                    results[g.name] = (marker, after)
                    return True

                game.wait(settled, f"{game.name}: {name} friendly shot fired and shields settled",
                          LEVEL_SECONDS, every=0.2)
            for game in pair:
                marker, after = results[game.name]
                rules = marker.get("rules")
                expect(rules == f"1,{level}", f"{game.name} {name}: trace rules {rules}, want 1,{level}")
                expect(marker.get("mode") == want_mode,
                       f"{game.name} {name}: trace mode {marker.get('mode')}, want {want_mode}")
                expect(marker.get("level") == want_level,
                       f"{game.name} {name}: trace level {marker.get('level')}, want {want_level}")

                def shield(row):
                    values = row.get("p1", "0,0,0").split(",")
                    return int(values[2]) if len(values) > 2 else -1

                before = shield(marker)
                after_shields = shield(after)
                expect(before - after_shields == expected,
                       f"{game.name} {name}: player 2 shields {before} -> {after_shields}, want drop {expected}")
            for game in pair:
                first = int(in_level(game)["frame"])
                game.wait(lambda g=game, f=first: frames_logged(g) > f + join_test.FOUND_IN_LEVEL + 20,
                          "frames enough in the level", LEVEL_SECONDS, every=1)
            frames = join_test.check_same_level(host, [a])
            summary.append(f"{name} drop {expected} ({frames} equal frames)")
            for game in pair:
                game.stop()
        return title + ": " + "; ".join(summary)

    return level_run(args, games, body)


def scenario_game_friendly_fire(args, exe, out):
    """Friendly-fire on-rails laser hit (follow-up item 3), at off, half and full strength."""
    return friendly_fire_scenario(args, exe, out, "laser")


def scenario_game_friendly_fire_all_range(args, exe, out):
    """Friendly-fire all-range laser hit, at off, half and full strength in the Endless survival arena."""
    return friendly_fire_scenario(args, exe, out, "all_range")


def scenario_game_friendly_fire_bomb(args, exe, out):
    """Friendly-fire bomb blast, at off, half and full strength."""
    return friendly_fire_scenario(args, exe, out, "bomb")


def scenario_game_remember(args, exe, out):
    """The window saves the last direct host address and port in the game's config, and a new game starts with them
    filled in: a host uses the saved port, a client joins the saved address and port, and a manual join saves both.
    The split screen's last level and wingman are saved too, and a new game shows them."""
    games = []

    def body():
        host = games[0]
        open_windows([host])
        port = host_session(host)
        host.wait(lambda g=host: saved_cvar(g, LAST_PORT_CVAR) == port, "saved port in the game's own config")
        host.click("leave")
        host.wait_text("status", r"Not in a session\.")
        host.stop()

        host2 = Game(exe, "remember-host2", out, {LAST_PORT_CVAR: port})
        games.append(host2)
        open_windows([host2])
        host2.click("host")
        host2.wait_text("status", rf"Hosting on port {port}, 1 of 4 players\.")

        client = Game(exe, "remember-client", out, {LAST_ADDRESS_CVAR: "127.0.0.1", LAST_PORT_CVAR: port})
        games.append(client)
        open_windows([client])
        client.click("join")
        client.wait_text("status", rf"In the session at 127\.0\.0\.1:{port} as player 2\.")
        host2.wait_text("status", r", 2 of 4 players\.")

        manual = Game(exe, "remember-manual", out)
        games.append(manual)
        open_windows([manual])
        join(manual, port, 3)
        manual.wait(lambda g=manual: saved_cvar(g, LAST_ADDRESS_CVAR) == "127.0.0.1" and
                    saved_cvar(g, LAST_PORT_CVAR) == port, "saved address and port in the game's own config")

        # Split screen remembers its last level and wingman too: Meteo (index 1) and Peppy (index 2).
        split1 = Game(exe, "remember-split", out)
        games.append(split1)
        open_windows([split1])
        split1.click("tab-split")
        split1.click("split-wingman")
        split1.click("split-wingman-2")
        split1.click("start-level")
        split1.click("start-level-1")
        split1.wait(lambda g=split1: saved_cvar(g, SPLIT_WINGMAN_CVAR) == "2" and
                    saved_cvar(g, SPLIT_LEVEL_CVAR) == "1", "saved split level and wingman in the game's own config")
        split1.stop()

        split2 = Game(exe, "remember-split2", out, {SPLIT_WINGMAN_CVAR: 2, SPLIT_LEVEL_CVAR: 1})
        games.append(split2)
        open_windows([split2])
        split2.click("tab-split")
        split2.wait_item("split-wingman", label="Peppy")
        split2.wait_item("start-level", label="Meteo")
        return (f"host saved port {port}; a new host used it; a client joined 127.0.0.1:{port} from saved fields; "
                f"a manual join saved both; split screen saved Meteo and Peppy and a new game showed both")

    games.append(Game(exe, "remember-host", out))
    return level_run(args, games, body)


def scenario_game_voice_settings(args, exe, out):
    """Settings tab, voice chat on: microphone picker and in-game comms voice filter. The game starts with a microphone name that is
    not found, so the picker shows it as not found; System default puts the CVar back to empty. The comms filter is on
    by default: the first click turns it off (saved 0), the second on (saved 1). The voice status line shows and the
    volume slider and microphone combo are there. No sound is played or heard."""
    game = Game(exe, "voice", out, {"gCoopVoiceInput": "Missing Mic"})

    def body():
        open_windows([game])
        game.click("tab-settings")
        game.wait_item("voice")
        game.click("voice")
        game.wait(lambda g=game: saved_cvar(g, "gCoopVoice") == "1", "voice chat saved on")
        game.wait_item("voice-input", enabled=True, label="Missing Mic (not found)")
        game.wait_item("voice-radio", enabled=True, label="In-game comms voice filter")
        game.wait_item("voice-volume", enabled=True, label="Voice volume")
        game.wait_text("voice-status", r"^Voice chat ")
        # Item 8: push-to-talk, per-player mute and per-player volume.
        game.wait_item("voice-ptt", enabled=True, label="Push to talk (hold V)")
        game.click("voice-ptt")
        game.wait(lambda g=game: saved_cvar(g, "gCoopVoicePushToTalk") == "1", "push-to-talk saved on")
        game.click("voice-ptt")
        game.wait(lambda g=game: saved_cvar(g, "gCoopVoicePushToTalk") == "0", "push-to-talk saved off")
        game.wait_item("voice-mute-1", enabled=True, label="Mute P1")
        game.click("voice-mute-1")
        game.wait(lambda g=game: saved_cvar(g, "gCoopVoiceMute") == "1", "mute P1 saved")
        game.click("voice-mute-1")
        game.wait(lambda g=game: saved_cvar(g, "gCoopVoiceMute") == "0", "unmute P1 saved")
        game.wait_item("voice-player-volume-1", enabled=True, label="P1 volume")
        game.click("voice-input")
        game.wait_item("voice-input-0", enabled=True, label="System default")
        game.click("voice-input-0")
        game.wait_item("voice-input", enabled=True, label="System default")
        game.wait(lambda g=game: saved_cvar(g, "gCoopVoiceInput") == "", "microphone saved as System default")
        game.click("voice-radio")
        game.wait(lambda g=game: saved_cvar(g, "gCoopVoiceRadio") == "0", "radio filter saved off")
        game.click("voice-radio")
        game.wait(lambda g=game: saved_cvar(g, "gCoopVoiceRadio") == "1", "radio filter saved on")
        return ("Settings, voice: microphone picker shows an unknown saved device as not found and System default "
                "clears it; radio filter defaults on, saves off then on; volume slider and status line are shown")

    return level_run(args, [game], body)


def scenario_game_lobby(args, exe, out):
    """The in-game lobby with three players, driven by the test pad (SF64_COOP_TEST_PAD): a client picks Slippy with
    the D-pad and changes its ship color with D-pad right, another picks Peppy with the C-down button and changes its
    ship color with the stick left, the host sends the three gamepad emotes (X Hi!, LB Good luck!, RB Ready?, through
    the pad's B, Z and R) and then starts the level with Start (the host turned the ready check off for that round).
    The lobby reads the pad on the title screen; the picks, colors, emotes and start reach the session as the window's
    clicks do. The Co-op window shows the emote help (`lobby-emotes`) while the lobby is up. Then a second pair of
    games plays the ready-check round: the host leaves Require ready check on, the client picks and marks Ready, and
    the 3 s countdown begins by itself (no Start click or pad press); the client unreadying cancels it (no level for
    4 s), and readying again starts the countdown and the level on both games."""
    pads = {
                # B, Z, R on the virtual gamepad (X, LB, RB): Hi!, Good luck!, Ready?; then Start at frame 6000, well after
        # the clients' picks at 2500 to 2700 (whose games boot later than the host's)
        "host": [(2700, 0x4000, 0, 4), (2760, 0x2000, 0, 4), (2820, 0x10, 0, 4), (6000, 0x1000, 0, 4)],
        # D-pad down, A: Slippy; past Peppy and the SHIP row (ship model) with three D-pad downs to Ship color; then
        # D-pad right: Crimson
        "a": [(2500, 0x400, 0, 4), (2540, 0x8000, 0, 4), (2580, 0x400, 0, 4), (2620, 0x400, 0, 4),
              (2660, 0x400, 0, 4), (2700, 0x100, 0, 4)],
        # C-down twice, A: Peppy; past the SHIP row (ship model) with two D-pad downs to Ship color; then stick left: Rose
        "b": [(2500, 0x4, 0, 4), (2540, 0x4, 0, 4), (2580, 0x8000, 0, 4), (2620, 0x400, 0, 4),
              (2660, 0x400, 0, 4), (2700, 0, -80, 4)],
    }
    games = []
    for name in ("host", "a", "b"):
        pad = out / f"pad-{name}.txt"
        steps = []
        for at, button, stick_x, hold in pads[name]:
            steps.append(f"{at} 0 {button:x} {stick_x} 0")
            steps.append(f"{at + hold} 0 0 0 0")
        pad.write_text("\n".join(steps) + "\n", encoding="utf-8")
        games.append(Game(exe, f"lobby-{name}", out, env_extra={"SF64_COOP_TEST_PAD": str(pad)}))
    host, a, b = games

    def body():
        open_windows(games)
        port = host_session(host)
        # Ready check off for this round, so the host's pad Start is what starts the level.
        host.click("ready-check")
        host.wait_text("player1", r"^Player 1 \(you\): Fox$")
        join(a, port, 2)
        join(b, port, 3)
        host.wait_text("status", r", 3 of 4 players\.")
        # The picks and ship colors come from the lobby's own pad handling on the title screen, not a window click.
        host.wait_text("player2", r"^Player 2: Slippy - Crimson")
        host.wait_text("player3", r"^Player 3: Peppy - Rose")
        # The Co-op window names the emote controls while the lobby is up, and the host's gamepad emotes reach every
        # window's chat history.
        emotes = (r"^Lobby emotes on the title screen: keyboard B sends Hi!, Z sends Good luck!, R sends Ready!\. "
                  r"On an Xbox-style gamepad: X sends Hi!, LB sends Good luck!, RB sends Ready!\.$")
        chat = r"\d\d:\d\d P1: Hi! \| \d\d:\d\d P1: Good luck! \| \d\d:\d\d P1: Ready\?"
        for game in games:
            game.wait_text("lobby-emotes", emotes)
            game.wait_text("chat-log", chat)
        host.wait_item("start", enabled=True)
        # Start on the host's pad starts the level on every game, as the window's Start button does.
        for game in games:
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
        host.wait_text("status", r", 3 of 4 players\.")
        a.wait_text("status", r" as player 2\.")
        b.wait_text("status", r" as player 3\.")
        time.sleep(3)  # the level runs a moment: a game that did not enter would leave the others waiting
        for game in games:
            game.read()
        for game in games:
            expect(re.search(r"The level has started", game.texts.get("level", "")),
                   f"{game.name}: the level did not go on: {game.texts.get('level')}")
        expect(re.search(r", 3 of 4 players\.", host.texts.get("status", "")), "the host lost a player in the level")
        # Round 2: ready check on (the default). The client marks Ready and the countdown begins by itself: no Start
        # click and no pad press.
        for game in (host, a, b):
            game.stop()
        host2, a2 = [Game(exe, name, out) for name in ("auto-host", "auto-a")]
        games.extend([host2, a2])
        open_windows([host2, a2])
        port = host_session(host2)
        join(a2, port, 2)
        a2.wait_item("pick-falco")
        a2.click("pick-falco")
        host2.wait_text("player2", r"^Player 2: Falco")
        host2.wait_item("start", enabled=False)
        a2.click("ready")
        host2.wait_item("start", enabled=True)
        # The automatic countdown cancels when the client unreadies: no Start, no level for 4 s and the Start row goes
        # disabled; readying again begins a fresh countdown that starts the level.
        a2.click("ready")
        host2.wait_item("start", enabled=False)
        time.sleep(4.0)
        for game in (host2, a2):
            game.read()
            expect(not re.search(r"The level has started", game.texts.get("level", "")),
                   f"{game.name}: the level started after the client unreadied during the automatic countdown")
        a2.click("ready")
        host2.wait_item("start", enabled=True)
        for game in (host2, a2):
            game.wait_text("level", r"The level has started", LEVEL_SECONDS)
        host2.wait_text("status", r", 2 of 4 players\.")
        a2.wait_text("status", r" as player 2\.")
        time.sleep(2)
        for game in (host2, a2):
            game.read()
            expect(re.search(r"The level has started", game.texts.get("level", "")),
                   f"{game.name}: the auto-started level did not go on: {game.texts.get('level')}")
        expect(re.search(r", 2 of 4 players\.", host2.texts.get("status", "")), "the host lost a player in the auto-started level")
        return ("3 players in the lobby: D-pad and C-down picks, D-pad right and stick left ship colors reached the host, "
                "the emote help showed in the window, gamepad X, LB and RB sent Hi!, Good luck! and Ready? to every "
                "window, and Start on the pad started the level on every game; then with the ready check on the "
                "countdown started by itself when the client marked Ready, cancelled when the client unreadied (no "
                "level for 4 s) and started the level on both games after the client marked Ready again")

    return level_run(args, games, body)


def scenario_game_relay(args, exe, out):
    """The real Co-op window through a relay server: the host opens a room, copies the invite and room code; a client
    checks the relay and a missing room, gets a clear join error, then checks the real room and joins with the code in
    lower case with a space. After the client leaves and the host leaves, the client takes the same room code over as
    host and the old host joins it. No direct port of the host is used or shown."""
    games = []
    server = None
    log = None

    def start(name):
        # The test driver puts its mouse over the widgets before each frame, also when Windows gives the real cursor
        # back (menu_driver.h, CoopMenuDriver_ApplyCursor).
        games.append(Game(exe, name, out))
        return games[-1]

    try:
        server, log, port = relay_server_start(out, "game-relay")
        server_addr = f"127.0.0.1:{port}"
        # The host opens the room first, as a player would; the client starts once the room code is shown.
        host = start("host")
        host.wait(lambda: "menu" in host.items, "Co-op entry in the menu bar", BOOT_SECONDS)
        toggle_window(host)
        host.wait_text("status", r"Not in a session\.")
        host.wait_text("version", r"^Build .+ \(test build, not a release\)$")
        host.click("tab-settings")
        host.wait_item("check-updates", enabled=True, label="Check for updates")
        host.wait_item("copy-releases-link", enabled=True, label="Copy link")
        host.wait_item("open-releases", enabled=True, label="Open releases")
        host.wait_text("update-status", r"^Check for updates to get the newest release and its notes\.$")
        host.click("copy-releases-link")
        host.wait_text("update-status", r"^Releases link copied\.$")
        host.click("tab-relay")
        for item in ("relay-server", "relay-check", "host-relay", "room-code", "join-relay"):
            host.wait_item(item, enabled=True)
        host.wait_item("host-room", enabled=False, label="Host this room")
        host.type("relay-server", server_addr)
        host.click("host-relay")
        room_line = host.wait_text("room", r"^Room code: ([A-Z0-9]{4}-[A-Z0-9]{4})$").group(1)
        host.wait_text("status", rf"Hosting room {room_line} via relay {re.escape(server_addr)}, 1 of 4 players\.")
        host.wait_text("player1", r"^Player 1 \(you\): Fox(, ready)?$")
        host.click("copy-invite")
        host.wait_text("copy-message", r"^Invite copied\.$")
        host.click("copy-room-code")
        host.wait_text("copy-message", r"^Room code copied\.$")
        a = start("a")
        a.wait(lambda: "menu" in a.items, "Co-op entry in the menu bar", BOOT_SECONDS)
        toggle_window(a)
        a.wait_text("status", r"Not in a session\.")
        a.click("tab-relay")
        typed_code = f"{room_line[:4].lower()} {room_line[5:].lower()}"
        a.type("relay-server", server_addr)
        a.click("relay-check")
        a.wait_text("relay-check-result", rf"^Relay {re.escape(server_addr)} is up\.$")
        a.type("room-code", "ZZZZ-ZZZZ")
        a.click("relay-check")
        a.wait_text("relay-check-result",
                    rf"^Relay {re.escape(server_addr)} is up\. Room ZZZZ-ZZZZ was not found\.")
        a.click("join-relay")
        a.wait_text("message", rf"^Room ZZZZ-ZZZZ was not found on relay {re.escape(server_addr)}\. Check the room "
                               rf"code, or ask the host to open the room\.$")
        a.wait_text("status", r"Not in a session\.")
        a.type("room-code", typed_code)
        a.click("relay-check")
        a.wait_text("relay-check-result",
                    rf"^Relay {re.escape(server_addr)} is up\. Room {room_line} is open \(1 player\)\.$")
        a.click("join-relay")
        a.wait_text("status", rf"In the session via relay {re.escape(server_addr)} as player 2 \(room {room_line}\)\.")
        a.wait_text("room", rf"^Room code: {room_line}$")
        host.wait_text("status", rf"Hosting room {room_line} via relay {re.escape(server_addr)}, 2 of 4 players\.")
        host.wait_text("player2", r"^Player 2: no character yet")
        pings = [ping_of(host, "player2"), ping_of(a, "player1")]
        expect(all(0 < ms < TIMEOUT_MS for ms in pings), f"relay pings out of range: {pings}")
        a.wait_item("pick-falco", enabled=True, label="Falco")
        a.click("pick-falco")
        host.wait_text("player2", r"^Player 2: Falco")
        a.click("leave")
        a.wait_text("status", r"Not in a session\.")
        expect("room" not in a.texts, "the room line stayed after leaving")
        host.wait_text("status", rf"Hosting room {room_line} via relay {re.escape(server_addr)}, 1 of 4 players\.")
        host.click("leave")
        host.wait_text("status", r"Not in a session\.")
        # The host released the room when it left. Let the relay take that packet, then the client takes the room over.
        time.sleep(0.3)
        a.wait_item("host-room", enabled=True)
        a.click("host-room")
        a.wait_text("status", rf"Hosting room {room_line} via relay {re.escape(server_addr)}, 1 of 4 players\.")
        a.wait_text("room", rf"^Room code: {room_line}$")
        host.click("join-relay")
        host.wait_text("status", rf"In the session via relay {re.escape(server_addr)} as player 2 \(room {room_line}\)\.")
        a.wait_text("status", rf"Hosting room {room_line} via relay {re.escape(server_addr)}, 2 of 4 players\.")
        a.wait_text("player2", r"^Player 2: no character yet")
        host.click("leave")
        host.wait_text("status", r"Not in a session\.")
        a.click("leave")
        a.wait_text("status", r"Not in a session\.")
        return (f"2 games: room {room_line} via relay {server_addr}, version line, releases link copy, invite and code "
                f"copy, relay check, missing-room error, join, pings {pings} ms, Falco pick, host takeover and rejoin")
    except Fail:
        args.keep = True
        raise
    finally:
        for game in games:
            game.stop()
        if server is not None:
            relay_server_stop(server, log)
        if not args.keep:
            for game in games:
                shutil.rmtree(game.run, ignore_errors=True)


# The Steam line (menu.c, Steam_Text): the library is not next to Starship.exe. The real Steam backend loads the
# library from next to the program or the system's search path; the build folder has none.
STEAM_LIBRARY_MISSING = (r"^No Steam library found\. Put steam_api64\.dll \(Windows\) or libsteam_api\.so \(Linux\) in "
                         r"the game's folder, then try again\.$")


def scenario_game_steam(args, exe, out):
    """The real Co-op window's Steam section on a PC with no Steam library next to the game: the window asks Steam by
    itself the first time it opens and says the library is missing; Check Steam asks again; a bad host
    Steam name is refused before Steam is asked; Host on Steam, and Join with Steam name with a name (or with a
    17-digit Steam ID), report the missing library in the same clear words. No Steam account and no second PC: the
    Steam transport itself is tested on a fake Steam (steam_test.py)."""
    # This scenario checks the window with no Steam library for the game. A library next to the exe gives the OK line
    # instead: say so instead of waiting for the missing-library line.
    library = exe.parent / ("steam_api64.dll" if platform.system() == "Windows" else "libsteam_api.so")
    if library.exists():
        raise Fail(f"game_steam needs no Steam library next to the game, but {library} is there; move it away and run "
                   f"the scenario again")
    games = []

    def start(name, cvars=None):
        games.append(Game(exe, name, out, cvars=cvars))
        return games[-1]

    try:
        # Two blocked players come from the config: the Steam tab shows them and can unblock one.
        host = start("host", cvars={"gCoopSteamBlocked": "76561190000000002,76561190000000003"})
        host.wait(lambda: "menu" in host.items, "Co-op entry in the menu bar", BOOT_SECONDS)
        toggle_window(host)
        host.wait_text("status", r"Not in a session\.")
        host.click("tab-steam")
        # Opening the window asked Steam by itself: there is no steam_api64.dll (or libsteam_api.so) next to
        # Starship.exe.
        host.wait_text("steam-status", STEAM_LIBRARY_MISSING)
        for item in ("steam-check", "steam-host-name", "host-steam", "join-steam"):
            host.wait_item(item, enabled=True)
        # Friends only: a checkbox of the Steam section, off by default, saved in the config when clicked.
        host.wait_item("steam-friends-only", enabled=True)
        host.click("steam-friends-only")
        host.wait(lambda g=host: saved_cvar(g, "gCoopSteamFriendsOnly") == "1", "saved friends-only choice")
        host.click("steam-friends-only")
        host.wait(lambda g=host: saved_cvar(g, "gCoopSteamFriendsOnly") == "0", "saved public Steam host choice")
        # An empty name is refused before Steam is asked.
        host.click("join-steam")
        host.wait_text("message", r"^Enter the host's Steam name\.$")
        host.wait_text("status", r"Not in a session\.")
        # Host on Steam: the library is missing, and the message says so.
        host.click("host-steam")
        host.wait_text("message", STEAM_LIBRARY_MISSING)
        host.wait_text("status", r"Not in a session\.")
        # Join with Steam name: spaces only are refused; a name reaches Steam, which reports the missing library;
        # so does a 17-digit Steam ID, which still joins directly as before.
        host.type("steam-host-name", "   ")
        host.click("join-steam")
        host.wait_text("message", r"^Enter the host's Steam name\.$")
        host.wait_text("status", r"Not in a session\.")
        host.type("steam-host-name", "Sim Fox")
        host.click("join-steam")
        host.wait_text("message", STEAM_LIBRARY_MISSING)
        host.wait_text("status", r"Not in a session\.")
        host.type("steam-host-name", "76561190000000002")
        host.click("join-steam")
        host.wait_text("message", STEAM_LIBRARY_MISSING)
        host.wait_text("status", r"Not in a session\.")
        # Check Steam again: still the same clear line.
        host.click("steam-check")
        host.wait_text("steam-status", STEAM_LIBRARY_MISSING)
        # Public games: the section holds Refresh public games and, before the list is asked for, its hint line. With
        # no Steam library Refresh public games says so in the list's result line and nothing starts to join.
        host.wait_item("steam-refresh-games", enabled=True)
        host.wait_text("steam-public-games-none", r"^Click Refresh public games to see open Steam Co-op lobbies and "
                                                   r"Open Net rooms\.$")
        host.click("steam-refresh-games")
        host.wait_text("steam-public-games-result", STEAM_LIBRARY_MISSING)
        host.wait_text("status", r"Not in a session\.")
        # Blocked players (seeded in the config): each row shows the Steam ID with an Unblock button; Unblock saves
        # the rest of the list.
        host.wait_text("steam-blocked-0", r"^76561190000000002$")
        host.wait_text("steam-blocked-1", r"^76561190000000003$")
        host.click("steam-blocked-unblock-0")
        host.wait(lambda g=host: saved_cvar(g, "gCoopSteamBlocked") == "76561190000000003", "saved unblock")
        host.wait_text("steam-blocked-0", r"^76561190000000003$")
        host.wait(lambda g=host: "steam-blocked-1" not in g.texts, "the second blocked row to go")
        # Item 6: the Open Net tab shows a public room host, the room browser and saved friend names.
        host.click("tab-open-net")
        for item in ("open-net-server", "host-open-net", "host-open-net-public", "open-net-room", "join-open-net",
                     "open-net-friend", "open-net-add-friend", "open-net-search"):
            host.wait_item(item, enabled=True)
        host.type("open-net-friend", "Alice")
        host.click("open-net-add-friend")
        host.wait(lambda g=host: saved_cvar(g, "gCoopOpenNetFriends") == "Alice", "saved Open Net friend")
        host.wait_text("open-net-friends", r"^Saved friends: Alice$")
        # The one Join Open Net field takes a public room ID: 16 digits go to the room-ID join, so an unreachable
        # server gives the server message and not the room code message.
        host.type("open-net-server", "127.0.0.1:1")
        host.type("open-net-room", "1234567890123456")
        host.click("join-open-net")
        host.wait_text("message", r"^Could not connect to Open Net server 127\.0\.0\.1:1\. Check the server address "
                                    r"and that the open-net server is running\.$", seconds=15)
        host.wait_text("status", r"Not in a session\.")
        return ("1 game: Steam section in the real Co-op window: automatic check, Check Steam, bad Steam name, Host "
                "on Steam and Join with Steam name (by name and by ID) all report the missing Steam library; Friends "
                "only saves its choice in the config; Public games shows Refresh public games and its hint line, and "
                "Refresh with no library reports the missing library; the seeded blocked players show with Unblock "
                "saving the rest of the list; Open Net "
                "tab shows public room, "
                "room browser and saved friend name controls; a 16-digit public room ID in the Join Open Net field "
                "tries the room-ID join (server message, not code message)")
    except Fail:
        args.keep = True
        raise
    finally:
        for game in games:
            game.stop()
        if not args.keep:
            for game in games:
                shutil.rmtree(game.run, ignore_errors=True)


def scenario_game_steam_lobby(args, exe, out):
    """The real Co-op window when Steam starts the game with "+connect_lobby <id>" (a friend's "Join game" while the
    game was not running) and there is no Steam library next to the game: the window comes up by itself and says the
    library is missing; closing it keeps it closed. A bad lobby ID is ignored and the window stays closed."""
    library = exe.parent / ("steam_api64.dll" if platform.system() == "Windows" else "libsteam_api.so")
    if library.exists():
        raise Fail(f"game_steam_lobby needs no Steam library next to the game, but {library} is there; move it away "
                   f"and run the scenario again")
    games = []

    def start(name, extra):
        games.append(Game(exe, name, out, args=extra))
        return games[-1]

    try:
        game = start("lobby", ["+connect_lobby", "109775240917155234"])
        # The window comes up by itself: the first tick asked Steam, which is missing, and the pending lobby brings
        # the window up once to show why.
        game.wait_text("steam-status", STEAM_LIBRARY_MISSING, BOOT_SECONDS)
        game.wait_text("status", r"Not in a session\.")
        # Close the window through the menu bar: it stays closed on later ticks.
        toggle_window(game)
        game.wait(lambda: "status" not in game.texts, "the Co-op window closing")
        time.sleep(1)
        game.read()
        expect("status" not in game.texts, "the Co-op window came up again after it was closed")
        # A bad lobby ID is ignored: the window stays closed at boot.
        bad = start("bad", ["+connect_lobby", "not-a-lobby"])
        bad.wait(lambda: "menu" in bad.items, "Co-op entry in the menu bar", BOOT_SECONDS)
        time.sleep(1)
        bad.read()
        expect("status" not in bad.texts, "the Co-op window came up for a bad +connect_lobby ID")
        return ("2 games: +connect_lobby with no Steam library brought the Co-op window up by itself with the "
                "missing-library line, and it stayed closed after closing; a bad lobby ID left the window closed")
    except Fail:
        args.keep = True
        raise
    finally:
        for game in games:
            game.stop()
        if not args.keep:
            for game in games:
                shutil.rmtree(game.run, ignore_errors=True)


class QuietHandler(SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass


def start_update_server(folder):
    """A local release server for game_update: (server, base URL)."""
    server = ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(QuietHandler, directory=str(folder)))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server, f"http://127.0.0.1:{server.server_address[1]}"


def make_update_package(folder, build_id, platform, tag, marker):
    """A made-up package archive in the release server folder: zip on Windows, tar.gz elsewhere."""
    prefix = f"starship-coop-{build_id}-{platform}"
    system = platform.split("-")[0]
    exe_name = "Starship.exe" if system == "windows" else "Starship"
    files = {
        exe_name: (b"MZ new game" if system == "windows" else b"\x7fELF new game", 0o755),
        "README.txt": (f"Starship Co-op README {marker}\n".encode(), 0o644),
        "update.py": (f"# update script {marker}\n".encode(), 0o644),
        "version.txt": (f"build_id={build_id}\nrelease_tag={tag}\nplatform={platform}\n".encode(), 0o644),
        "RELEASE-NOTES.txt": (f"# Notes for {tag} ({marker})\n".encode(), 0o644),
        "config.yml": (b"new_setting: true\n", 0o644),
        "assets/profile.yaml": (f"profile: {marker}\n".encode(), 0o644),
    }
    out = io.BytesIO()
    if system == "windows":
        with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as archive:
            for relative, (data, mode) in sorted(files.items()):
                info = zipfile.ZipInfo(f"{prefix}/{relative}", date_time=(2020, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                info.external_attr = mode << 16
                archive.writestr(info, data)
        suffix = ".zip"
    else:
        import tarfile
        with tarfile.open(fileobj=out, mode="w:gz") as archive:
            for relative, (data, mode) in sorted(files.items()):
                info = tarfile.TarInfo(f"{prefix}/{relative}")
                info.size = len(data)
                info.mode = 0o755 if relative == exe_name else 0o644
                info.mtime = 0
                archive.addfile(info, io.BytesIO(data))
        suffix = ".tar.gz"
    name = f"{prefix}{suffix}"
    data = out.getvalue()
    (folder / name).write_bytes(data)
    return name, data


def scenario_game_update(args, exe, out):
    """The real Co-op window against a local release server: Check for updates shows the newer release and notes, Download
    and install stages the package, and Restart and install closes the game while a helper applies it. This game folder
    is a made-up package folder; SF64_COOP_UPDATE_INSTALL_DIR points the game at it, and SF64_COOP_UPDATE_NO_RESTART=1
    keeps the helper from starting a second game. The game stays in its own run folder."""
    games = []
    server = None
    helper_pid = None
    tag_old, tag_new = "v0.1.0-coop-alpha1", "v0.2.0-coop-alpha2"
    old_id, new_id = "111122223333", "aaaabbbbcccc"
    platform_name = "windows-x64" if IS_WINDOWS else "linux-x64"
    exe_name = "Starship.exe" if IS_WINDOWS else "Starship"
    served = out / "release-server"
    served.mkdir(parents=True, exist_ok=True)
    install = make_install(f"game-update-{os.getpid()}", out)
    games_install = install
    # The fixture package executable is not run: NO_RESTART=1 keeps the helper from starting it.
    package_name, package_data = make_update_package(served, new_id, platform_name, tag_new, "menu-update")
    (served / "SHA256SUMS.txt").write_text(f"{hashlib.sha256(package_data).hexdigest()}  {package_name}\n",
                                           encoding="utf-8")
    server, base_url = start_update_server(served)
    releases = [{
        "tag_name": tag_new,
        "html_url": f"https://github.com/Clodmony/starship-coop/releases/tag/{tag_new}",
        "draft": False,
        "body": f"# Release notes for {tag_new}\n\n- Marker menu-update\n- Fixed relay\n",
        "assets": [
            {"name": package_name, "browser_download_url": f"{base_url}/{package_name}"},
            {"name": "SHA256SUMS.txt", "browser_download_url": f"{base_url}/SHA256SUMS.txt"},
        ],
    }]
    (served / "releases.json").write_text(json.dumps(releases), encoding="utf-8")
    env = {"SF64_COOP_UPDATE_API": f"{base_url}/releases.json", "SF64_COOP_UPDATE_INSTALL_DIR": str(install),
           "SF64_COOP_UPDATE_NO_RESTART": "1"}
    try:
        game = Game(exe, "host", out, env_extra=env)
        games.append(game)
        helper_pid = game.proc.pid
        game.wait(lambda: "menu" in game.items, "Co-op entry in the menu bar", BOOT_SECONDS)
        toggle_window(game)
        game.wait_text("status", r"Not in a session\.")
        game.click("tab-settings")
        game.wait_item("check-updates", enabled=True, label="Check for updates")
        game.wait_text("update-status", r"^Check for updates to get the newest release and its notes\.$")
        game.click("check-updates")
        game.wait_item("update-download", enabled=True, label="Download and install", seconds=STEP_SECONDS)
        game.wait_text("update-current", rf"^Current: {re.escape(tag_old)}$")
        game.wait_text("update-latest", rf"^Newest release: {re.escape(tag_new)}$")
        game.wait_text("update-notes", r"Marker menu-update")
        game.wait_text("update-status", rf"^Update {re.escape(tag_new)} is available\.$")
        # Updates are off during a Co-op session: close the dialog, host, see the note, then leave and reopen it.
        game.click("update-close")
        game.click("tab-play")
        game.type("port", "0")
        game.click("host")
        game.wait_text("status", r"Hosting on port \d+, 1 of 4 players\.")
        game.wait_text("update-session-note", r"Leave the session first\.")
        expect("check-updates" not in game.items, "the update button is shown in a session")
        game.click("leave")
        game.wait_text("status", r"Not in a session\.")
        game.click("tab-settings")
        game.wait_item("check-updates", enabled=True, label="Show update")
        game.click("check-updates")
        game.wait_item("update-download", enabled=True, label="Download and install", seconds=STEP_SECONDS)
        game.click("update-download")
        game.wait_item("update-install", enabled=True, label="Restart and install", seconds=STEP_SECONDS)
        game.wait_text("update-detail", rf"^Update {re.escape(tag_new)} is ready to install\.$")
        game.wait_text("update-install-hint", r"sf64\.o2r, your settings and your saves stay")
        game.click("update-install")
        deadline = time.monotonic() + STEP_SECONDS
        while game.proc.poll() is None and time.monotonic() < deadline:
            time.sleep(0.1)
        expect(game.proc.poll() is not None, "the game did not close after Restart and install")
        expect(game.proc.returncode == 0, f"the game exited with code {game.proc.returncode}")
        result_path = install / "update-result.txt"
        deadline = time.monotonic() + STEP_SECONDS
        result = ""
        while time.monotonic() < deadline:
            if result_path.is_file():
                result = result_path.read_text(encoding="utf-8").strip()
                if result:
                    break
            time.sleep(0.1)
        expect(result == f"ok {tag_new}", f"helper result was {result!r}")
        expect((install / exe_name).read_bytes() in (b"MZ new game", b"\x7fELF new game"), "game files not replaced")
        expect((install / "README.txt").read_text(encoding="utf-8") == "Starship Co-op README menu-update\n",
               "README not replaced")
        expect((install / "version.txt").read_text(encoding="utf-8") ==
               f"build_id={new_id}\nrelease_tag={tag_new}\nplatform={platform_name}\n", "version.txt wrong")
        expect((install / "config.yml").read_text(encoding="utf-8") == "new_setting: true\n", "config not replaced")
        expect((install / "assets" / "profile.yaml").read_text(encoding="utf-8") == "profile: menu-update\n",
               "asset not replaced")
        expect((install / "sf64.o2r").is_file() and (install / "settings.json").is_file(), "user files were lost")
        return (f"check showed {tag_new} with release notes, session guard blocked updates, download staged it, restart "
                f"button closed the game and the helper installed it, kept sf64.o2r/settings and wrote update-result.txt")
    except Fail:
        args.keep = True
        raise
    finally:
        for game in games:
            game.stop()
        if server is not None:
            server.shutdown()
            server.server_close()
        if games_install is not None:
            shutil.rmtree(games_install, ignore_errors=True)
        if helper_pid is not None:
            temp = Path(tempfile.gettempdir())
            for helper_dir in temp.glob(f"starship-coop-helper-{helper_pid}-*"):
                shutil.rmtree(helper_dir, ignore_errors=True)


def make_install(name, out):
    """A made-up game folder for game_update, with the old release tag and user files that must stay."""
    folder = out / name
    shutil.rmtree(folder, ignore_errors=True)
    folder.mkdir(parents=True)
    platform_name = "windows-x64" if IS_WINDOWS else "linux-x64"
    exe_name = "Starship.exe" if IS_WINDOWS else "Starship"
    (folder / exe_name).write_bytes(b"old game")
    (folder / "README.txt").write_text("old readme\n", encoding="utf-8")
    (folder / "version.txt").write_text(f"build_id=111122223333\nrelease_tag=v0.1.0-coop-alpha1\n"
                                         f"platform={platform_name}\n", encoding="utf-8")
    (folder / "config.yml").write_text("old_setting: true\n", encoding="utf-8")
    (folder / "assets").mkdir()
    (folder / "assets" / "profile.yaml").write_text("profile: old\n", encoding="utf-8")
    (folder / "sf64.o2r").write_bytes(b"user rom archive")
    (folder / "settings.json").write_text('{"keys": "mine"}\n', encoding="utf-8")
    return folder


GAME_SCENARIOS = {"game": scenario_game, "game_level": scenario_game_level, "game_start_level": scenario_game_start_level,
                  "game_endless": scenario_game_endless, "game_boss_rush": scenario_game_boss_rush,
                  "game_arcade": scenario_game_arcade, "game_boss_rush_route": scenario_game_boss_rush_route,
                  "game_arcade_route": scenario_game_arcade_route, "game_mode_reset": scenario_game_mode_reset,
                  "game_split_mode": scenario_game_split_mode,                   "game_split_pad": scenario_game_split_pad,
                  "game_pad": scenario_game_pad,
                  "game_avatar_name": scenario_game_avatar_name,
                  "game_picture_talk": scenario_game_picture_talk,
                  "game_account": scenario_game_account,

                  "game_radio_box": scenario_game_radio_box, "game_radio_box_solo": scenario_game_radio_box_solo,
                  "game_radio_box_campaign": scenario_game_radio_box_campaign,
                  "game_radio_box_boss": scenario_game_radio_box_boss,
                  "game_team_health": scenario_game_team_health,
                  "game_customization": scenario_game_customization,
                  "game_ship_color": scenario_game_ship_color,
                  "game_ship_model": scenario_game_ship_model,
                  "game_custom_ship_color": scenario_game_custom_ship_color,
                  "game_ship_color_solo": scenario_game_ship_color_solo,
                  "game_ship_color_landmaster": scenario_game_ship_color_landmaster,
                  "game_ship_color_bluemarine": scenario_game_ship_color_bluemarine,
                  "game_ship_color_bluemarine_pair": scenario_game_ship_color_bluemarine_pair,
                  "game_level_map": scenario_game_level_map,
                  "game_platform": scenario_game_platform, "game_leave": scenario_game_leave,
                  "game_names": scenario_game_names_258, "game_chat": scenario_game_chat,
                  "game_remember": scenario_game_remember,
                  "game_profiles_presets": scenario_game_profiles_presets,
                  "game_friendly_fire": scenario_game_friendly_fire,
                  "game_friendly_fire_all_range": scenario_game_friendly_fire_all_range,
                  "game_friendly_fire_bomb": scenario_game_friendly_fire_bomb,
                  "game_voice_settings": scenario_game_voice_settings,
                  "game_lobby": scenario_game_lobby, "game_relay": scenario_game_relay,
                  "game_steam": scenario_game_steam, "game_steam_lobby": scenario_game_steam_lobby,
                  "game_update": scenario_game_update}
SCENARIOS = {"sim": scenario_program("sim"), "udp": scenario_program("udp"), "relay": scenario_relay,
             **GAME_SCENARIOS}


def scenario_out(out, name):
    """Where a scenario keeps its logs: one with games in a folder of its own, as several of them start a game called
    host, a or b, and the log of a scenario that failed has to be there to read after the later ones ran (#293)."""
    folder = out / name if name in GAME_SCENARIOS else out
    folder.mkdir(parents=True, exist_ok=True)
    return folder


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--only", help="comma separated scenario names")
    ap.add_argument("--list", action="store_true", help="print the scenario names and stop")
    ap.add_argument("--game", action="store_true", help="also run the real games")
    ap.add_argument("--exe", help="the game, for the real games; default: the newest build")
    ap.add_argument("--build-dir", type=Path, help="default: build/x64 on Windows, build-cmake elsewhere")
    ap.add_argument("--config", default="Debug", choices=["Debug", "Release", "RelWithDebInfo"])
    ap.add_argument("--no-build", action="store_true", help="use the coop_menu_test already built")
    ap.add_argument("--asan", action="store_true", help="use coop_menu_test_asan: AddressSanitizer and UBSan")
    ap.add_argument("--keep", action="store_true", help="keep the games' folders after a run that passed")
    ap.add_argument("--out", type=Path, help="log folder, default local/test-menu/<stamp>")
    args = ap.parse_args()

    if args.list:
        print("\n".join(SCENARIOS))
        return 0
    if args.asan and IS_WINDOWS:
        print("RESULT: FAILED, --asan needs GCC or Clang; MSVC has no UBSan")
        return 2
    names = args.only.split(",") if args.only else ["sim", "udp", "relay"] + (list(GAME_SCENARIOS) if args.game else [])
    unknown = [n for n in names if n not in SCENARIOS]
    if unknown:
        print(f"RESULT: FAILED, unknown scenario {', '.join(unknown)}; --list shows them")
        return 2

    build_dir = args.build_dir or (Path("build/x64") if IS_WINDOWS else Path("build-cmake"))
    build_dir = build_dir if build_dir.is_absolute() else ROOT / build_dir
    out = args.out or ROOT / "local" / "test-menu" / time.strftime("%Y%m%d-%H%M%S")
    out.mkdir(parents=True, exist_ok=True)

    program = None
    targets = []
    if any(n not in GAME_SCENARIOS for n in names):
        targets.append(target(args.asan))
    if "game_platform" in names:
        targets.append(session_test.target(False))
    if targets and not args.no_build:
        if shutil.which("cmake") is None:
            print("RESULT: FAILED, cmake not found")
            return 1
        build_log = out / "build.log"
        with open(build_log, "w", encoding="utf-8") as log:
            code = subprocess.run(["cmake", "--build", str(build_dir), "--config", args.config, "--target", *targets],
                                  stdout=log, stderr=subprocess.STDOUT).returncode
        if code != 0:
            tail = build_log.read_text(encoding="utf-8", errors="replace").strip().splitlines()[-8:]
            print("\n".join(tail))
            print(f"RESULT: FAILED, {' '.join(targets)} did not build (log: {build_log})")
            return 1
    if any(n not in GAME_SCENARIOS for n in names):
        program = find_exe(build_dir, args.config, args.asan)
        if program is None:
            print(f"RESULT: FAILED, no {target(args.asan)} in {build_dir}")
            return 1
    if "game_platform" in names:
        args.session_program = session_test.find_exe(build_dir, args.config)
        if args.session_program is None:
            print(f"RESULT: FAILED, no {session_test.target(False)} in {build_dir}")
            return 1

    lines = []
    failed = []
    for name in names:
        started = time.monotonic()
        exe = replay.find_exe(args.exe) if name in GAME_SCENARIOS else program
        try:
            line = f"ok      {name}: {SCENARIOS[name](args, exe, scenario_out(out, name))}"
        except (Fail, join_test.Fail, net_test.Fail) as e:
            line = f"FAILED  {name}: {e}"
            failed.append(name)
        except Exception as e:  # a broken test must not read as a pass
            line = f"FAILED  {name}: {type(e).__name__}: {e}"
            failed.append(name)
        line += f" ({time.monotonic() - started:.1f} s)"
        print(line, flush=True)
        lines.append(line)

    result = f"RESULT: {len(names) - len(failed)}/{len(names)} scenarios passed"
    print(result)
    print(f"logs: {out}")
    (out / "summary.txt").write_text("\n".join(lines + [result]) + "\n", encoding="utf-8")
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main())
