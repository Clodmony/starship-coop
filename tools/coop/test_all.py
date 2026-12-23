#!/usr/bin/env python3
"""Every test of this repo in one command, unattended (#147).

    python tools/coop/test_all.py --base-exe <file>                    # Debug in build-cmake; prints a short summary
    python tools/coop/test_all.py --config Release --base-exe <file>   # the same on a Release build, in build-release
    python tools/coop/test_all.py --mixed --base-exe <file>            # frame-counting steps on Release, the rest on Debug
    python tools/coop/test_all.py --mixed --base-ref origin/coop       # coop-off builds the base itself
    python tools/coop/test_all.py --no-build --only rails-2,views      # just those, on what is built
    python tools/coop/test_all.py --list
    python tools/coop/test_all.py --dry-run [options]                  # what each step would run, and stop

It builds first (build.py, with its checks), builds the test programs of the loopback tools once, then runs the steps
in lanes. The tools are given --no-build, so no two of them run cmake in one build folder:

  pure    one step at a time: checks, unit tests and loopback tools that start no game.
  serial  one step at a time: the tools that play a few games over sockets and whose scenarios are on the clock
          (menu, input, join, lockstep).
  game    --lanes steps at a time: tools that only start the game, each game in a run folder of its own. Longest first.
  mutants one step at a time, in a second checkout (mutation_tree.py): the mutation checks change a source file while
          they run.
  base    with --base-ref: base-setup builds that commit in a checkout of its own (mutation_tree.py --ref, at a low
          priority, BASE_JOBS jobs), then coop-off plays on it. The checkout is removed at the end, also after a stop.

The lanes run beside each other. With --mutants-in-tree, and on Windows, pure and serial are one lane, as they were
before #290, and the mutation checks come last in it. Nothing goes to the screen while it runs. Each step's whole output is
<name>.log in a stamped folder local/test-all-<date>-<time>/, and SUMMARY.txt there gets one line per step as it ends.
At the end it prints the failures, the longest step and one RESULT line. A step that outlives --timeout is stopped, with
what it started, and counts as failed. When all steps pass, the run folders they left in local/ are deleted (--keep
keeps them); a failure keeps them for reading. Two runs in one checkout delete only what their own steps made (#283),
and a run leaves the folders of a tool started by hand beside it (run_folder.py's HAND, #317).

A build that is not Debug leaves out what only Debug can do: OPTIMISED below, printed at the end of a run. --mixed
leaves nothing out: it builds Debug and Release (the checks only in Debug's build) and plays every step that
starts the game on the Release build, which needs about 3 times less CPU per game, except the ones that need Debug's
symbols (OPTIMISED), builds and coop-off. There `lockstep` plays at no frame limit (lockstep_test.py --speed max, as
with --config Release; #305, #316); on Debug it stays at the limit of 8. The unit tests, the loopback tools, their
AddressSanitizer runs and the mutation suites run as always.

Two steps need a second build, and without one they do not run: coop-off plays co-op off on this build and the build
before your change, which is --base-exe or a build of --base-ref that the run makes itself (the base gets copies of
this build's game archives), and builds plays this build against the other config of the same commit, found by itself
in the other default folder. The last step checks that no tracked file changed during the run.

Exit code 0 when every step ran and passed, 1 when one failed, 2 when all that ran passed and a step could not run.
--only and --skip are a choice, so what they leave out does not count as not run.

On a machine shared with other work, --game-wrap, --net-wrap and --build-wrap each take a command that waits for a free
slot and then runs what it is given: they go in front of steps that start games, loopback tests and the build.

The lanes come from measurements, see docs/coop/NOTES.md (#147): GAME_LANES below. Serial steps that start
games want a slot too, so on a machine with five slots four lanes leave them one.
"""
import argparse
import json
import os
import platform
import queue
import shlex
import shutil
import signal
import subprocess
import sys
import threading
import time
from collections import namedtuple
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import replay as replay_tool  # noqa: E402
from run_folder import HAND, OWNED_ENV, make_run_folder  # noqa: E402

ROOT = replay_tool.ROOT
TOOLS = ROOT / "tools" / "coop"
LOCAL = ROOT / "local"
IS_LINUX = platform.system() == "Linux"
IS_WINDOWS = platform.system() == "Windows"
RUNNING = "running.lock"  # in a run's folder, locked while the run runs (#283)
OWNED = "owned"  # in a run's folder, a file for each run folder its steps made (run_folder.py, #283)
GAME_LANES = 4  # 2, 3, 4 and 5 took 7m53s, 5m36s, 4m56s and 5m41s: see docs/coop/NOTES.md (#147)
RATES_JOBS = 5  # games at a time in a rates step: all 5 rates at once, 10m31s for rails against 21 minutes at 3 (#290)
LOCKSTEP_JOBS = 4  # scenarios of the lockstep step at a time: 14 min one after the other, 4m48s with 4 (#290)
EXIT_JOBS = 4  # games of the exit-test step at a time: 376 s one after the other, 103 s with 4, 56 s with 8 (#290)
STEP_TIMEOUT = 3600  # seconds; all of rates took 2500 at load 43, so it is two steps now
STOP_WAIT = 15  # seconds a stopped step has before it is killed
PURE, SERIAL, GAME, MUTANTS, BASE = "pure", "serial", "game", "mutants", "base"
MUT_TREE = LOCAL / "mutation-tree"  # the second checkout of the mutation suites (mutation_tree.py, #290)
BASE_TREE = LOCAL / "base-tree"  # the checkout of --base-ref, built for coop-off (mutation_tree.py --ref, #290)
BASE_JOBS = max(2, (os.cpu_count() or 4) // 4)  # jobs of that build, which runs beside the tests: see NOTES.md (#290)
FOLDERS = {"Debug": "build-cmake", "Release": "build-release", "RelWithDebInfo": "build-relwithdebinfo"}
CONFIG_PAIR = {"Debug": "Release", "Release": "Debug"}

# What a build without Debug's symbols cannot do, and that a Debug run covers: step -> (its tool and arguments there,
# what that leaves out). push_frame is inlined and gdb has no lines to stop on. (steam-mutants left out
# message_released_too_early here until #158: the fake's poison of a released message was a memset before free, which
# -O2 drops.)
OPTIMISED = {
    "exit-test": (["exit_test.py", "--jobs", str(EXIT_JOBS), "--skip", "fault-main,fault-stuck"],
                  "exit-test fault-main, fault-stuck"),
    "wingman": (["wingman_check.py", "run", "chain"], "wingman alive, down, sitout"),
}

# The test programs a step's tool builds before it runs (target() in the tools). test_all builds them once, in one cmake
# run, and gives the tools --no-build: two tools that each run cmake in one build folder at the same time could clash
# (#290). The mutation suites build in their own checkout and are not here.
PROGRAMS = {
    "net": ["coop_net_test"], "net-asan": ["coop_net_test_asan"],
    "session": ["coop_session_test"], "session-asan": ["coop_session_test_asan"],
    "steam": ["coop_steam_test"], "steam-asan": ["coop_steam_test_asan"],
    "menu": ["coop_menu_test", "coop_session_test"], "menu-asan": ["coop_menu_test_asan"],
    "input": ["coop_input_test"],
    "lockstep": ["coop_lockstep_test", "coop_desync_test"],
    "update-center": ["coop_update_test"],
}

# name, lane, the tool and its arguments, what it takes (see command_of), what goes in front of it, Linux only
Step = namedtuple("Step", "name lane command takes wrap linux", defaults=(None, None, False))


def all_steps():
    """Every step, in the order its lane takes them. The mutation checks break a source file while they run, which
    check.py would read and version_test.py would show as a dirty tree, so they run in a second checkout beside the
    other lanes (mutation_tree.py, #290); with --mutants-in-tree they come last in the serial lane."""
    steps = [
        Step("checks", PURE, ["check.py"]),
        Step("package", PURE, ["package_test.py"]),
        Step("injection-scan", PURE, ["injection_scan_test.py"]),
        Step("release-check", PURE, ["release_check_test.py"]),
        Step("release-bundle", PURE, ["release_bundle_test.py"]),
        Step("update", PURE, ["update_test.py"]),
        Step("update-center", PURE, ["update_center_test.py"], "build", "update-center"),
        Step("math", PURE, ["math_test.py"]),
        Step("rand_order", PURE, ["rand_order_test.py"]),
        Step("handover", PURE, ["handover_test.py"]),
        Step("desync_dump", PURE, ["desync_dump_test.py"]),
        Step("save-merge", PURE, ["save_merge_test.py"]),
        Step("voice-test", PURE, ["voice_test.py"]),
        Step("webcam-test", PURE, ["webcam_test.py"]),
        Step("picture-talk", PURE, ["picture_talk_test.py"]),
        Step("accounts-server", PURE, ["accounts_server_test.py"]),
        Step("account-test", PURE, ["account_test.py"]),
        Step("mouse-aim", PURE, ["mouse_aim_test.py"]),
        Step("radio-text", PURE, ["radio_text_test.py"]),
        Step("net", PURE, ["net_test.py"], "build", "net"),
        Step("session", PURE, ["session_test.py"], "build", "net"),
        Step("steam", PURE, ["steam_test.py"], "build", "net"),
        Step("menu", SERIAL, ["menu_test.py", "--game"], "both", "game"),
        Step("input", SERIAL, ["input_test.py"], "both", "game"),
        Step("join", SERIAL, ["join_test.py"], "exe", "game"),
        Step("lockstep", SERIAL, ["lockstep_test.py", "--jobs", str(LOCKSTEP_JOBS)], "both", "game"),
        Step("lockstep-full", SERIAL, ["lockstep_test.py", "--only", "full"], "both", "game"),
        Step("version", PURE, ["version_test.py"], "exe", "game", True),
        Step("net-asan", PURE, ["net_test.py", "--asan"], "build", "net", True),
        Step("session-asan", PURE, ["session_test.py", "--asan"], "build", "net", True),
        Step("steam-asan", PURE, ["steam_test.py", "--asan"], "build", "net", True),
        Step("menu-asan", PURE, ["menu_test.py", "--asan"], "build", "net", True),
        Step("session-mutants", MUTANTS, ["session_mutants.py"], "build", "net"),
        Step("session-mutants-asan", MUTANTS, ["session_mutants.py", "--asan"], "build", "net", True),
        Step("net-mutants", MUTANTS, ["net_mutants.py"], "build", "net"),
        Step("net-mutants-asan", MUTANTS, ["net_mutants.py", "--asan"], "build", "net", True),
        Step("lockstep-mutants", MUTANTS, ["lockstep_mutants.py"], "build", "net"),
        Step("desync-mutants", MUTANTS, ["desync_mutants.py"], "build", "net"),
        Step("steam-mutants", MUTANTS, ["steam_mutants.py"], "build", "net"),
    ]
    # Longest first, so no lane is left with a long one at the end. exit-test (6 minutes one game at a time, mostly
    # waiting on the clock; under 2 with EXIT_JOBS) comes right after the four longest, when the load drops: it used to
    # be last, and with the serial lane no longer the clock it ended the run alone, 5 of 22 minutes (#290). Under load a
    # game can hang in its crash handler (docs/coop/NOTES.md), so it does not go first.
    game = [
        ("rates-rails", ["hash_check.py", "rates", "--section", "rails", "--jobs", str(RATES_JOBS)], "exe", False),
        ("rates-all-range", ["hash_check.py", "rates", "--section", "all-range", "--jobs", str(RATES_JOBS)], "exe",
         False),
        ("builds", ["hash_check.py", "builds"], "other", False),
        ("determinism", ["determinism.py"], "exe", False),
        ("exit-test", ["exit_test.py", "--jobs", str(EXIT_JOBS)], "exe", True),
        ("view-check", ["view_check.py"], "exe", False),
        ("solar-heat", ["solar_check.py"], "exe", False),
        ("split", ["split_test.py"], "exe", False),
        ("wingman", ["wingman_check.py", "all"], "exe", True),
        ("full-level", ["full_level.py"], "exe", False),
        ("campaign-4", ["campaign.py", "--players", "4", "--levels", "fortuna"], "exe", False),  # 38 s, four clients (#322)
        ("wait-bar", ["wait_bar_test.py"], "exe", False),  # 30 s, two games: the wait line of a held frame
        ("lowhealth-allrange", ["player_trace.py", "lowhealth", "--players", "2", "--section", "all-range"], "exe",
         False),
        ("lowhealth-rails", ["player_trace.py", "lowhealth", "--players", "2"], "exe", False),
        ("views", ["hash_check.py", "views"], "exe", False),
        ("draw", ["hash_check.py", "draw"], "exe", False),
        ("replay-test", ["replay_test.py", "--jobs", "2"], "exe", False),
        ("rails-2", ["player_trace.py", "rails", "--players", "2"], "exe", False),
        ("rails-4", ["player_trace.py", "rails", "--players", "4"], "exe", False),
        ("shots", ["player_trace.py", "shots", "--players", "2"], "exe", False),
        ("coop-off", ["hash_check.py", "base"], "base", False),
        ("hash-run-2", ["hash_check.py", "run", "--players", "2", "--poke-player", "1"], "exe", False),
        ("hash-run-1", ["hash_check.py", "run"], "exe", False),
        ("effects", ["player_trace.py", "effects", "--players", "2"], "exe", False),
        ("effects-allrange", ["player_trace.py", "effects", "--players", "2", "--all-range"], "exe", False),
        ("hash-start-2", ["hash_check.py", "start", "--players", "2"], "exe", False),
        ("hash-start-1", ["hash_check.py", "start", "--players", "1"], "exe", False),
        ("hash-probe-2", ["hash_check.py", "probe", "--players", "2"], "exe", False),
        ("hash-probe-1", ["hash_check.py", "probe", "--players", "1"], "exe", False),
    ]
    return steps + [Step(name, GAME, command, takes, "game", only_linux) for name, command, takes, only_linux in game]


def main_exe(build_dir, config):
    if IS_WINDOWS:
        return build_dir / config / "Starship.exe"
    return build_dir / "Starship"


def game_exe(args):
    return Path(args.exe).resolve() if args.exe else main_exe(args.build_dir, args.config)


def other_build(args):
    """The other config's executable of the same commit, or (None, why not)."""
    config = CONFIG_PAIR.get(args.config)
    if config is None:
        return None, f"builds compares Debug and Release, not {args.config}"
    folder = args.build_dir if IS_WINDOWS else ROOT / FOLDERS[config]
    exe = main_exe(folder, config)
    if not exe.exists():
        return None, f"no {config} build in {folder.name}"
    if read_id(folder) != read_id(args.build_dir):
        return None, f"the {config} build in {folder.name} is of another commit"
    return exe, None


def read_id(folder):
    header = Path(folder) / "coop" / "coop_build_id.h"
    return header.read_text(encoding="utf-8") if header.exists() else None


def command_of(step, args, exe, other, root=ROOT):
    """What to run for a step, or (None, why it cannot run). takes says which of the builds a tool gets, and how. root
    is the checkout the tool is run from: the mutation suites run from their own (MUT_TREE)."""
    tool = OPTIMISED[step.name][0] if args.config != "Debug" and step.name in OPTIMISED else step.command
    command = [sys.executable, "-u", str(root / "tools" / "coop" / tool[0]), *tool[1:]]
    build_dir = args.build_dir if root == ROOT else root / FOLDERS[args.config]
    if step.takes in ("exe", "both"):
        command += ["--exe", str(exe)]
    if step.takes in ("build", "both"):
        command += ["--build-dir", str(build_dir), "--config", args.config]
        if step.lane != MUTANTS:
            command += ["--no-build"]  # the programs were built once, by run_programs (#290)
    if step.takes == "base":
        if args.base_exe is None:
            return None, "no --base-exe or --base-ref"
        command += ["--base", str(args.base_exe), "--exe", str(exe)]
    if step.takes == "other":
        if other is None:
            return None, args.other_why
        debug, release = (exe, other) if args.config == "Debug" else (other, exe)
        command += ["--debug", str(debug), "--release", str(release)]
    return [*wrap_of(step.wrap, args), *command], None


def wrap_of(wrap, args):
    return shlex.split({"game": args.game_wrap, "net": args.net_wrap, "build": args.build_wrap, None: ""}[wrap] or "")


class Run:
    """One run of test_all: what is running, how it went, and the summary file."""

    def __init__(self, folder, timeout):
        self.folder = folder
        self.timeout = timeout
        self.lock = threading.RLock()  # the signal handler takes it too, on the main thread
        self.results = []  # (name, ok, seconds, line)
        self.running = {}
        self.stopping = threading.Event()
        self.summary = folder / "SUMMARY.txt"
        self.top_load = 0.0

    def write(self, line):
        with self.lock, open(self.summary, "a", encoding="utf-8") as out:
            out.write(line + "\n")

    def note_load(self):
        if hasattr(os, "getloadavg"):
            self.top_load = max(self.top_load, os.getloadavg()[0])

    def run(self, name, command, cwd=None):
        """Run one step in a process group of its own, in cwd (this checkout by default). True if it passed."""
        log = self.folder / f"{name}.log"
        started = time.monotonic()
        with open(log, "wb") as out:
            proc = subprocess.Popen(command, cwd=cwd or ROOT, stdin=subprocess.DEVNULL, stdout=out,
                                    stderr=subprocess.STDOUT,
                                    env={**step_env(), OWNED_ENV: str(self.folder / OWNED)},
                                    start_new_session=not IS_WINDOWS)
            with self.lock:
                self.running[name] = proc
            try:
                code = proc.wait(timeout=self.timeout)
            except subprocess.TimeoutExpired:
                stop_group(proc)
                code = "timeout"
            with self.lock:
                self.running.pop(name, None)
        seconds = time.monotonic() - started
        self.note_load()
        self.finish(name, code == 0, seconds, f"rc={code}", last_line(log))
        return code == 0

    def finish(self, name, passed, seconds, status, line):
        self.write(f"{'ok    ' if passed else 'FAILED'} {name} ({seconds:.0f}s"
                   f"{'' if passed else ', ' + status}): {line}")
        with self.lock:
            self.results.append((name, passed, seconds, line))

    def stop_all(self):
        self.stopping.set()
        with self.lock:
            running = list(self.running.values())
        for proc in running:
            stop_group(proc)


def step_env():
    env = {key: value for key, value in os.environ.items() if not key.startswith("SF64_COOP_") and key != "SHIP_HOME"}
    # What game_env gives a test game, for the few tools that start one by other means.
    env.setdefault("SDL_AUDIODRIVER", "dummy")
    if IS_LINUX:
        env.setdefault("SDL_VIDEODRIVER", "offscreen")
        env.setdefault("LIBGL_ALWAYS_SOFTWARE", "1")
        env.setdefault("GALLIUM_DRIVER", "llvmpipe")
    return env


def stop_group(proc):
    """Stop a step and what it started: only that, as it has a process group of its own. Games hang on SIGTERM (#71),
    so anything still there after STOP_WAIT seconds is killed."""
    if IS_WINDOWS:
        proc.kill()
        return
    try:
        os.killpg(proc.pid, signal.SIGTERM)
    except ProcessLookupError:
        return
    try:
        proc.wait(timeout=STOP_WAIT)
    except subprocess.TimeoutExpired:
        pass
    try:
        os.killpg(proc.pid, signal.SIGKILL)
    except ProcessLookupError:
        pass
    proc.wait()


def last_line(log):
    data = log.read_bytes()[-4096:].decode("utf-8", "replace") if log.exists() else ""
    lines = [line.strip() for line in data.splitlines() if line.strip()]
    return lines[-1][:110] if lines else "(no output)"


def lane(run, steps):
    """One worker of a lane: take steps until none are left."""
    while not run.stopping.is_set():
        try:
            name, command, *where = steps.get_nowait()
        except queue.Empty:
            return
        run.run(name, command, *where)


def setup_lane(run, steps):
    """A lane whose first step makes what the rest need, one step after the other: the mutation suites' checkout, or
    the build of --base-ref for coop-off. When that setup fails, the rest fail with it, each saying why."""
    while not run.stopping.is_set():
        try:
            name, command, *where = steps.get_nowait()
        except queue.Empty:
            return
        if not run.run(name, command, *where) and name.endswith("-setup"):
            setup = name
            while True:
                try:
                    name = steps.get_nowait()[0]
                except queue.Empty:
                    return
                run.finish(name, False, 0, "no setup", f"{setup} failed")


def run_steps(run, lanes, game_lanes):
    """lanes maps a lane name to a list of (name, command) or (name, command, folder to run in). The lanes run beside
    each other; the game lane has game_lanes workers, the others one."""
    workers = []
    queues = [(lanes.get(PURE, ()), 1, lane), (lanes.get(SERIAL, ()), 1, lane), (lanes.get(GAME, ()), game_lanes, lane),
              (lanes.get(MUTANTS, ()), 1, setup_lane), (lanes.get(BASE, ()), 1, setup_lane)]
    for steps, count, work in queues:
        waiting = queue.Queue()
        for step in steps:
            waiting.put(step)
        workers += [threading.Thread(target=work, args=(run, waiting), daemon=True) for _ in range(count if steps else 0)]
    for worker in workers:
        worker.start()
    for worker in workers:
        while worker.is_alive():
            worker.join(1)


def tracked_changes():
    done = subprocess.run(["git", "status", "--porcelain", "--untracked-files=no"], cwd=ROOT, capture_output=True,
                          text=True)
    return done.stdout


def duration(seconds):
    return f"{int(seconds) // 60}m{int(seconds) % 60:02d}s"


def load_plan(path):
    """A list of steps from a file, in place of the real ones: test_all_test.py runs this tool on made-up steps."""
    return json.loads(Path(path).read_text(encoding="utf-8"))


def chosen_steps(args):
    """The steps --only and --skip leave. A typing error stops here, not after the build."""
    steps = [s for s in all_steps() if IS_LINUX or not s.linux]
    known = {s.name for s in steps}
    only = [n.strip() for n in args.only.split(",") if n.strip()] if args.only else None
    skip = [n.strip() for n in args.skip.split(",") if n.strip()] if args.skip else []
    unknown = [n for n in [*(only or []), *skip] if n not in known]
    if unknown:
        sys.exit(f"test_all: unknown step(s) {', '.join(unknown)}; known: {', '.join(sorted(known))}")
    return [s for s in steps if (only is None or s.name in only) and s.name not in skip]


def on_release(step, args):
    """--mixed: every step that plays the game plays it on the Release build, which takes about 3 times less CPU per
    game, except the ones that need Debug's symbols (OPTIMISED), builds (it plays both) and coop-off (it plays the base
    build against this one). A tool that takes the build folder too (menu, input, lockstep) gets Debug's for its test
    programs, which do not depend on the game."""
    return args.mixed and step.lane in (GAME, SERIAL) and step.takes in ("exe", "both") and step.name not in OPTIMISED


def program_targets(chosen):
    """The test programs the chosen steps need, each once, in the order of the steps."""
    targets = []
    for step in chosen:
        if step.lane != MUTANTS:
            targets += [t for t in PROGRAMS.get(step.name, ()) if t not in targets]
    return targets


def make_plan(args, chosen):
    """Returns (lanes: lane name -> steps, steps that cannot run as (name, why))."""
    lanes = {PURE: [], SERIAL: [], GAME: [], MUTANTS: [], BASE: []}
    if args.plan:
        plan = load_plan(args.plan)
        for lane_name in lanes:
            lanes[lane_name] = [(s["name"], s["command"]) for s in plan if s["lane"] == lane_name]
        return lanes, [(s["name"], s["why"]) for s in plan if s["lane"] == "none"]

    other, args.other_why = other_build(args)
    exe = game_exe(args)
    beside = not (args.mutants_in_tree or IS_WINDOWS)  # a second checkout needs symbolic links
    missing = []
    for step in chosen:
        in_tree = step.lane == MUTANTS and beside
        release = on_release(step, args)
        if release and other is None:
            missing.append((step.name, args.other_why))
            continue
        command, why = command_of(step, args, other if release else exe, other, MUT_TREE if in_tree else ROOT)
        if command and step.name == "lockstep" and (release or args.config == "Release"):
            command += ["--speed", "max"]  # Release plays it at no frame limit: 2m35s, not 4m48s at 8 (#305, #316)
        if step.takes == "base" and args.base_ref and IS_WINDOWS:
            missing.append((step.name, "--base-ref needs symbolic links; give --base-exe"))
        elif command is None:
            missing.append((step.name, why))
        elif in_tree:
            lanes[MUTANTS].append((step.name, command, MUT_TREE))
        elif step.takes == "base" and args.base_ref:
            lanes[BASE].append((step.name, command))  # after the build of the base, in a lane of its own
        else:
            # Without a second checkout the pure and the serial steps are one lane again, and the mutation suites
            # come last in it, as before #290.
            lanes[GAME if step.lane == GAME else PURE if step.lane == PURE and beside else SERIAL].append(
                (step.name, command))
    if lanes[MUTANTS]:
        setup = [sys.executable, "-u", str(TOOLS / "mutation_tree.py"), "make", "--path", str(MUT_TREE), "--config",
                 args.config, "--build-dir", FOLDERS[args.config]]
        lanes[MUTANTS].insert(0, ("mutants-setup", setup, ROOT))
    if lanes[BASE]:
        archives = (replay_tool.find_data(exe, "sf64.o2r") or exe).parent  # the base gets copies of this build's
        setup = [*wrap_of("build", args), sys.executable, "-u", str(TOOLS / "mutation_tree.py"), "make", "--path",
                 str(BASE_TREE), "--ref", args.base_ref, "--build", "--jobs", str(BASE_JOBS), "--config", args.config,
                 "--build-dir", FOLDERS[args.config], "--assets-from", str(archives)]
        lanes[BASE].insert(0, ("base-setup", setup, ROOT))
    return lanes, missing


def parse_args():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--config", default="Debug", choices=sorted(FOLDERS), help="default: Debug")
    p.add_argument("--build-dir", type=Path, help="default: build-cmake for Debug, build-release for Release, "
                                                  "build/x64 on Windows")
    p.add_argument("--exe", help="Starship executable (default: the one in the build folder)")
    p.add_argument("--base-exe", help="Starship executable of the build before your change, for coop-off")
    p.add_argument("--base-ref", help="git ref of the commit before your change: coop-off builds it itself, in "
                                      f"{BASE_TREE.relative_to(ROOT)}, beside the other steps (even with --no-build)")
    p.add_argument("--lanes", type=int, default=GAME_LANES, help=f"game steps at a time (default {GAME_LANES})")
    p.add_argument("--no-build", action="store_true", help="test what is built")
    p.add_argument("--only", help="comma-separated steps (default: all)")
    p.add_argument("--skip", help="comma-separated steps to leave out")
    p.add_argument("--list", action="store_true", help="print the steps and stop")
    p.add_argument("--keep", action="store_true", help="keep the run folders of a run that passed")
    p.add_argument("--timeout", type=float, default=STEP_TIMEOUT, help=f"seconds a step may take ({STEP_TIMEOUT})")
    p.add_argument("--game-wrap", help="command in front of each step that starts games (see the top of this file)")
    p.add_argument("--net-wrap", help="command in front of each loopback test and mutation check")
    p.add_argument("--build-wrap", help="command in front of the build")
    p.add_argument("--mutants-in-tree", action="store_true",
                   help="run the mutation suites last in the serial lane of this checkout, not beside the rest in a "
                        "second one")
    p.add_argument("--mixed", action="store_true",
                   help="build Debug and Release; the steps that start the game play it on Release, except the ones "
                        "that need Debug's symbols")
    p.add_argument("--dry-run", action="store_true", help="print the lane, the build and the command of each step, and stop")
    p.add_argument("--plan", help=argparse.SUPPRESS)
    args = p.parse_args()
    if args.mixed and args.config != "Debug":
        p.error("--mixed plays on Debug and Release: use it with --config Debug")
    folder = "build/x64" if IS_WINDOWS else FOLDERS[args.config]
    build_dir = args.build_dir or Path(folder)
    args.build_dir = build_dir if build_dir.is_absolute() else ROOT / build_dir
    args.base_exe = Path(args.base_exe).resolve() if args.base_exe else None
    if args.base_ref:
        if args.base_exe:
            p.error("--base-exe or --base-ref, not both")
        found = subprocess.run(["git", "rev-parse", "--verify", "--quiet", f"{args.base_ref}^{{commit}}"], cwd=ROOT,
                               capture_output=True, text=True)
        if found.returncode != 0:
            p.error(f"--base-ref {args.base_ref}: no such commit")
        args.base_ref = found.stdout.strip()  # this commit even if the ref moves during the run
        args.base_exe = main_exe(BASE_TREE / FOLDERS[args.config], args.config)
    return args


def print_list():
    for step in all_steps():
        print(f"{step.name}: {step.lane}, {' '.join(step.command)}" + (", Linux only" if step.linux else ""))


def build_commands(args):
    """The build step: (name, command) for each build, one after the other. --mixed builds Release after Debug, without
    the repository checks: check.py does not depend on the config, and Debug's build ran it. After a change to the
    co-op sources the step took 93 s with check.py twice and takes 65 s so; the two builds at the same time with half
    the jobs each took 62 s, not worth running them beside each other (#290)."""
    commands = []
    for config in [args.config, *(["Release"] if args.mixed else [])]:
        folder = args.build_dir if config == args.config or IS_WINDOWS else ROOT / FOLDERS[config]
        command = [*wrap_of("build", args), sys.executable, "-u", str(TOOLS / "build.py"), "--quiet", "--config", config,
                   "--build-dir", str(folder), *([] if config == args.config else ["--no-check"])]
        commands.append(("build" if config == args.config else f"build-{config.lower()}", command))
    return commands


def run_builds(run, args):
    """True when every build of the build step passed; it stops at the first that fails."""
    return all(run.run(name, command) for name, command in build_commands(args))


def run_programs(run, args, targets):
    """The test programs of the loopback tools, built in one cmake run: the tools are given --no-build, so that none
    of them runs cmake in this build folder while another one runs a test (#290). A failure shows as the step
    "programs"; the steps that need a program that is not there say so themselves."""
    if shutil.which("cmake") is None:
        run.finish("programs", False, 0, "no cmake", "cmake not found")
        return False
    command = [*wrap_of("build", args), "cmake", "--build", str(args.build_dir), "--config", args.config, "--target",
               *targets]
    return run.run("programs", command)


def print_plan(args, chosen):
    """--dry-run: what would run, in which lane, and what would not."""
    lanes, missing = make_plan(args, chosen)
    if not args.no_build:
        for name, command in build_commands(args):
            print(f"build: {name}: {shlex.join(str(part) for part in command)}")
    targets = program_targets(chosen)
    if targets:
        print(f"programs: cmake --build {args.build_dir} --config {args.config} --target {' '.join(targets)}")
    for lane_name, steps in lanes.items():
        for name, command, *_ in steps:
            print(f"{lane_name}: {name}: {shlex.join(str(part) for part in command)}")
    for name, why in missing:
        print(f"NOT RUN {name}: {why}")
    return 0


def usable_game(run, args):
    """False, with the reason in the results, when no game step could start. Only then: each step checks the rest."""
    exe = game_exe(args)
    why = (f"no game at {exe}" if not exe.exists() else
           "no sf64.o2r; run python tools/coop/build.py --assets" if replay_tool.find_data(exe, "sf64.o2r") is None
           else None)
    if why is not None:
        run.finish("setup", False, 0, "stopped", why)
    return why is None


def lock_file(handle):
    """Takes the lock on an open file without waiting; OSError when another process holds it."""
    if IS_WINDOWS:
        import msvcrt

        msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
    else:
        import fcntl

        fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)


def hold_running(folder):
    """Marks this run as running, for another run's clean_run_folders: a lock on a file of its folder, which the system
    lets go when the process ends, however it ends. Returns the open file, to keep open until then."""
    handle = open(folder / RUNNING, "a+b")
    lock_file(handle)
    return handle


def is_running(folder):
    """Whether the test_all run of this folder is still running: its lock is held."""
    if not (folder / RUNNING).exists():
        return False
    try:
        with open(folder / RUNNING, "a+b") as handle:
            lock_file(handle)  # let go when the file closes
        return False
    except OSError:
        return True


def clean_run_folders(before, folder):
    """Delete what the steps left in local/: folders named test-* that are new since this run started, and not a run
    folder of test_all. Two runs in one checkout (#283): a folder that another run's steps made (in that run's OWNED) is
    that run's to delete or to keep, and while another run is running, a folder no run noted (a tool that names its own)
    stays too, as it may be that run's. A folder that a tool started by hand made (noted in HAND, run_folder.py) is that
    person's (#317); the notes of folders that are gone are deleted."""
    others = [path for path in LOCAL.glob("test-all-*") if path != folder and path.is_dir()]
    theirs = {note.name for other in others for note in (other / OWNED).glob("*")}
    mine = {note.name for note in (folder / OWNED).glob("*")}
    running = any(is_running(other) for other in others)
    for path in LOCAL.glob("test-*"):
        if path.name in before or path.name.startswith("test-all-") or not path.is_dir() or path == HAND:
            continue
        if path.name in theirs or (running and path.name not in mine) or (HAND / path.name).exists():
            continue
        shutil.rmtree(path, ignore_errors=True)
    for note in HAND.glob("*"):  # a note is written after its folder, so one whose folder is missing is done with
        if not (LOCAL / note.name).is_dir():
            note.unlink(missing_ok=True)


def main():
    args = parse_args()
    if args.list:
        print_list()
        return 0

    chosen = chosen_steps(args)
    if args.dry_run:
        return print_plan(args, chosen)
    before = {path.name for path in LOCAL.glob("test-*")} if LOCAL.exists() else set()
    folder = make_run_folder(LOCAL, "test-all-")
    running = hold_running(folder)  # noqa: F841 (held until the process ends)
    run = Run(folder, args.timeout)
    signal.signal(signal.SIGTERM, lambda *_: run.stop_all())
    signal.signal(signal.SIGINT, lambda *_: run.stop_all())
    started = time.monotonic()
    head = subprocess.run(["git", "rev-parse", "--short", "HEAD"], cwd=ROOT, capture_output=True,
                          text=True).stdout.strip()
    tree = tracked_changes()
    load = f"{os.getloadavg()[0]:.0f}" if hasattr(os, "getloadavg") else "unknown"
    run.write(f"tree {head}, {args.config}{' and Release (mixed)' if args.mixed else ''}, {args.lanes} lanes, "
              f"load {load}, started {time.strftime('%H:%M:%S')}")

    built = args.no_build or args.plan or run_builds(run, args)
    lanes, missing = make_plan(args, chosen) if built else ({}, [])
    if built and not args.plan and not usable_game(run, args):
        built = False
    if built and not args.plan:
        targets = program_targets(chosen)
        if targets:
            run_programs(run, args, targets)
    if built:
        try:
            run_steps(run, lanes, args.lanes)
        finally:
            for lane_name, checkout in ((MUTANTS, MUT_TREE), (BASE, BASE_TREE)):
                if lanes.get(lane_name):
                    subprocess.run([sys.executable, str(TOOLS / "mutation_tree.py"), "remove", "--path", str(checkout)],
                                   cwd=ROOT, capture_output=True)
        same = tree == tracked_changes()
        run.finish("tree", same, 0, "changed", "no tracked file changed" if same else "a tracked file changed")

    for name, why in missing:
        run.write(f"NOT RUN {name}: {why}")
    failed = [r for r in run.results if not r[1]]
    stopped = run.stopping.is_set()
    took = duration(time.monotonic() - started)
    longest = max(run.results, key=lambda r: r[2], default=None)
    passed = len(run.results) - len(failed)
    logs = folder.relative_to(ROOT) if folder.is_relative_to(ROOT) else folder

    lines = [f"test_all: {head}, {args.config}, {args.lanes} lanes, load {load} to {run.top_load:.0f}, {took}"]
    if longest is not None:
        lines.append(f"test_all: longest step {longest[0]}, {duration(longest[2])}")
    lines += [f"FAILED {name} ({seconds:.0f}s): {line}" for name, _, seconds, line in failed]
    lines += [f"NOT RUN {name}: {why}" for name, why in missing]
    left_out = [OPTIMISED[s.name][1] for s in chosen if s.name in OPTIMISED] if args.config != "Debug" else []
    if left_out:
        lines.append(f"test_all: left out on {args.config}, as a Debug run covers them: {'; '.join(left_out)}")
    if failed or stopped:
        verdict, code = "FAILED", 1
    elif missing:
        verdict, code = "INCOMPLETE", 2
    else:
        verdict, code = "PASS", 0
    note = ", stopped before the end" if stopped else f", {len(missing)} not run" if missing else ""
    lines.append(f"RESULT: {verdict}, {passed}/{len(run.results)} steps ok{note}, {took} (logs: {logs})")
    for line in lines:
        print(line)
    run.write("\n".join(lines))
    if code == 0 and not args.keep:
        clean_run_folders(before, folder)
    return code


if __name__ == "__main__":
    sys.exit(main())
