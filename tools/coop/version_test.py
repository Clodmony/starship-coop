#!/usr/bin/env python3
"""Tests that the game shows which co-op build it is (#26). Linux only, except --only text (any OS with a C compiler).

    python tools/coop/version_test.py                # unattended; prints PASS or FAIL
    python tools/coop/version_test.py --exe <file>   # that build; its id comes from coop/coop_build_id.h next to it
    python tools/coop/version_test.py --list
    python tools/coop/version_test.py --only label   # just that one
    python tools/coop/version_test.py --only text    # the label's text alone: no game, about a second

  text    The label and window build line (src/port/coop/ui/version_text.c, compiled alone with a driver):
          "Co-op <8>" for a clean test build, "Co-op <8>-dirty" and its short form "<8>-dirty" for a dirty test build,
          and "Co-op v0.1.0-a1" / "v0.1.0-a1" for a clean release build with its tag (#232, #358). A dirty build with
          a release tag never shows the release tag. The Co-op window line shows the full tag and build id. No game.

The other scenarios start one game with the menu bar open, in its own folder, without a window and off the GPU, and
capture one shown frame with versiontest/frame_shot.c. The check reads the pixels of that frame, so it sees what a
player sees:

  label   The game drew, as a player sees it (#147). The right end of the menu bar shows the text of scenario text for
          the id the handshake compares: "Co-op <8>", with <8> its first 8 characters, and for a dirty build
          "Co-op <8>-dirty" or, where that does not fit (the default window of 640), "<8>-dirty". The menu font has
          fixed-width cells, and a character looks the same in every cell, so the cells of the label must repeat exactly
          as the characters of the text do. The same frame must not pass for an id with another pattern. This is not
          OCR: it tells a right id from a wrong one, it does not spell one out.
  narrow  In a window with no room for the label, the menu bar shows only the menus: up to where label starts it equals
          the bar of label, pixel for pixel, and after that it is empty.
  packaged  A package from package.py starts as a player would start it: from its own folder, with only sf64.o2r in a
          fresh config folder. It must read the starship.o2r next to it and show the label. The same package without
          that file must stop at its first shader, which shows the file is what lets it start.

Needs a build with assets (python tools/coop/build.py --assets) or --exe, and a C compiler; text needs only the
compiler. Exit code 0 when every scenario holds, 1 otherwise. Everything lands under local/test-version-*, one folder a
run: deleted when all hold, kept for reading when one fails.
"""
import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import package as package_tool  # noqa: E402
import replay as replay_tool  # noqa: E402
from run_folder import make_run_folder  # noqa: E402

ROOT = replay_tool.ROOT
WORK = None  # this run's folder, from main: replay_test.py runs this tool beside test_all.py's own run of it
SHOT_SWAP = 240     # the boot logo is over and the menu bar is drawn
RECORD_FRAMES = 300  # the game stops after the capture: recorded frames start later than swaps
TIMEOUT = 180
BAR_ROWS = 24       # the menu bar is opaque for these rows at the default font
BAR_EDGE = 2        # rows under it that can still be its border
LABEL_ID = 8        # characters of the id the label shows (src/port/coop/ui/version_text.c)
CELL = 7            # width of a character of the menu font
LABEL_PREFIX = "Co-op "  # src/port/coop/ui/version_text.c
DIRTY = "-dirty"    # the ending of an id built from uncommitted changes (tools/coop/cmake/coop_build_id.cmake)
WIDE = 640
NARROW = 500        # the menus end before this and the label does not fit after them
NO_SHADER = "Failed to load default fragment shader"  # libultraship, gfx_opengl.cpp


RELEASE_TAG = re.compile(r"^v([0-9]{1,6})\.([0-9]{1,6})\.([0-9]{1,6})-coop(?:-(alpha|beta|rc)([0-9]{1,6}))?$")


def compact_tag(tag):
    """The compact version shown in the menu bar, as version_text.c makes it, or None for a wrong tag."""
    found = RELEASE_TAG.match(tag)
    if not found:
        return None
    major, minor, patch, stage, number = found.groups()
    suffix = {"alpha": "a", "beta": "b", "rc": "rc"}.get(stage, "") + (number or "")
    return f"v{major}.{minor}.{patch}" + (f"-{suffix}" if suffix else "")


def label_texts(build_id, release_tag=""):
    """The texts the label may show, the full one first: a release tag when clean, else the build id (#232, #358)."""
    ending = DIRTY if build_id.endswith(DIRTY) else ""
    compact = compact_tag(release_tag) if release_tag and not ending else None
    if compact:
        return [LABEL_PREFIX + compact, compact]
    full = LABEL_PREFIX + build_id[:LABEL_ID] + ending
    return [full, build_id[:LABEL_ID] + ending] if ending else [full]


# What scenario text asks of version_text.c: (build id, release tag) -> (full label, short label or None, window line).
TEXT_CASES = {
    ("f3eadf7a96fa", ""): ("Co-op f3eadf7a", None, "Build f3eadf7a96fa (test build, not a release)"),
    ("f3eadf7a96fa-dirty", ""): ("Co-op f3eadf7a-dirty", "f3eadf7a-dirty",
                                    "Build f3eadf7a96fa-dirty (test build, not a release)"),
    ("unknown", ""): ("Co-op unknown", None, "Build unknown (test build, not a release)"),
    ("0123456789ab-dirty", ""): ("Co-op 01234567-dirty", "01234567-dirty",
                                    "Build 0123456789ab-dirty (test build, not a release)"),
    ("f3eadf7a96fa", "v0.1.0-coop-alpha1"): ("Co-op v0.1.0-a1", "v0.1.0-a1",
                                             "Release v0.1.0-coop-alpha1, build f3eadf7a96fa"),
    ("f3eadf7a96fa", "v1.2.3-coop"): ("Co-op v1.2.3", "v1.2.3", "Release v1.2.3-coop, build f3eadf7a96fa"),
    ("f3eadf7a96fa", "v0.4.0-coop-beta2"): ("Co-op v0.4.0-b2", "v0.4.0-b2",
                                            "Release v0.4.0-coop-beta2, build f3eadf7a96fa"),
    ("f3eadf7a96fa", "v0.4.0-coop-rc3"): ("Co-op v0.4.0-rc3", "v0.4.0-rc3",
                                           "Release v0.4.0-coop-rc3, build f3eadf7a96fa"),
    ("f3eadf7a96fa-dirty", "v0.1.0-coop-alpha1"): (
        "Co-op f3eadf7a-dirty", "f3eadf7a-dirty",
        "Build f3eadf7a96fa-dirty (dirty build of v0.1.0-coop-alpha1, not a release)"),
    ("f3eadf7a96fa", "not-a-release"): ("Co-op f3eadf7a", None,
                                         "Build f3eadf7a96fa (test build, not a release)"),
    ("f3eadf7a96fa", "v1234567.0.0-coop"): ("Co-op f3eadf7a", None,
                                             "Build f3eadf7a96fa (test build, not a release)"),
}

TEXT_DRIVER = r"""
#include <stdio.h>
#include "port/coop/ui/version_text.h"

int main(int argc, char** argv) {
    char text[64];
    char line[192];
    int i;

    for (i = 1; i + 1 < argc; i += 2) {
        const char* build = argv[i];
        const char* tag = argv[i + 1];
        bool full = CoopUi_VersionLabelText(build, tag, false, text, sizeof(text));
        printf("%s\t%s\t%d\t%s", build, tag, full, text);
        bool brief = CoopUi_VersionLabelText(build, tag, true, text, sizeof(text));
        printf("\t%d\t%s", brief, text);
        CoopUi_VersionLine(build, tag, line, sizeof(line));
        printf("\t%s\n", line);
    }
    return 0;
}
"""


def scenario_text():
    """Compiles version_text.c with a driver and checks the label text of a clean and a dirty id."""
    driver = WORK / "text_driver.c"
    driver.write_text(TEXT_DRIVER, encoding="utf-8")
    program = WORK / "text_driver"
    made = subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Werror", "-I", str(ROOT / "src"),
                           "-o", str(program), str(driver), str(ROOT / "src" / "port" / "coop" / "ui" / "version_text.c")],
                          capture_output=True, text=True, encoding="utf-8")
    if made.returncode != 0:
        return False, f"version_text.c does not compile alone: {(made.stdout + made.stderr).strip()}"
    args = [value for case in TEXT_CASES for value in case]
    ran = subprocess.run([str(program), *args], capture_output=True, text=True, encoding="utf-8")
    wrong = []
    for line in ran.stdout.splitlines():
        build_id, tag, full_ok, full, short_ok, short, version_line = line.split("\t")
        want_full, want_short, want_line = TEXT_CASES[(build_id, tag)]
        if (full_ok, full) != ("1", want_full):
            wrong.append(f"{build_id} / {tag}: full \"{full}\", wants \"{want_full}\"")
        if (short_ok, short) != (("1", want_short) if want_short else ("0", "")):
            wrong.append(f"{build_id} / {tag}: short \"{short}\" ({short_ok}), wants " +
                         (f"\"{want_short}\"" if want_short else "none"))
        if version_line != want_line:
            wrong.append(f"{build_id} / {tag}: line \"{version_line}\", wants \"{want_line}\"")
        if [want_full] + ([want_short] if want_short else []) != label_texts(build_id, tag):
            wrong.append(f"{build_id} / {tag}: label_texts of this tool disagrees with the cases")
    if len(ran.stdout.splitlines()) != len(TEXT_CASES):
        wrong.append(f"the driver printed {len(ran.stdout.splitlines())} lines for {len(TEXT_CASES)} cases")
    if wrong:
        return False, "; ".join(wrong)
    return True, f"{len(TEXT_CASES)} cases: test and release labels, short forms and Co-op window build lines"


def shot_env(shot):
    # Real time: SHOT_SWAP counts swaps, and the boot logo that must be over by then waits on the clock. It draws too
    # (REAL_TIME, #147): the frame has to be what a player sees, and game_drawn fails it if it is not.
    return {
        **replay_tool.REAL_TIME,
        "SDL_VIDEODRIVER": "offscreen", "SDL_AUDIODRIVER": "dummy", "LIBGL_ALWAYS_SOFTWARE": "1",
        "GALLIUM_DRIVER": "llvmpipe", "LD_PRELOAD": str(WORK / "frame_shot.so"),
        "SF64_COOP_SHOT_FRAME": str(SHOT_SWAP), "SF64_COOP_SHOT_FILE": str(shot),
    }


def game_config(width):
    return {"CVars": {"gOpenMenuBar": 1}, "Window": {"Width": width, "Height": 480}}


def game_frame(exe, name, width):
    """Runs one game and returns (width, height, rgb bytes) of the captured frame, or None."""
    shot = WORK / f"{name}.ppm"
    shot.unlink(missing_ok=True)
    replay = WORK / f"{name}.sfcr"
    replay.unlink(missing_ok=True)
    _, run, _ = replay_tool.run_game("record", replay, exe, TIMEOUT, tag=f"version-{name}", env_extra=shot_env(shot),
                                     config=game_config(width), frames=RECORD_FRAMES)
    runs.append(run)
    return read_frame(shot)


def read_frame(shot):
    if not shot.exists():
        return None
    data = shot.read_bytes()
    magic, size, depth, pixels = data.split(b"\n", 3)
    w, h = (int(v) for v in size.split())
    return (w, h, pixels) if magic == b"P6" and depth == b"255" else None


def game_drawn(frame):
    """True when the game reached the frame: with no drawing (#147) all under the menu bar is one colour."""
    w, _, pixels = frame
    below = pixels[(BAR_ROWS + BAR_EDGE) * w * 3:]
    return len({below[i:i + 3] for i in range(0, len(below), 3)}) > 1


def bar_rows(frame):
    """The menu bar as one bytes object per row of pixels."""
    w, _, pixels = frame
    return [pixels[y * w * 3:(y + 1) * w * 3] for y in range(BAR_ROWS)]


def text_columns(rows, width):
    """Columns of the bar with any pixel that is not the bar's own colour."""
    background = rows[0][:3]
    return [x for x in range(width) if any(row[x * 3:x * 3 + 3] != background for row in rows)]


def cell(rows, x):
    return tuple(row[x * 3:(x + CELL) * 3] for row in rows)


def cells_match(rows, start, text):
    """True when the cells from x = start repeat as the characters of text do, and a space is empty."""
    seen = {}
    background = rows[0][:3] * CELL
    for i, char in enumerate(text):
        pixels = cell(rows, start + i * CELL)
        if (char == " ") != all(row == background for row in pixels):
            return False
        seen.setdefault(char, pixels)
        if seen[char] != pixels:
            return False
    return len(set(seen.values())) == len(seen)


def label_start(rows, width, text):
    """Where text sits at the right end of the bar: a character's pixels can stop short of the end of its cell."""
    columns = text_columns(rows, width)
    if not columns:
        return None
    for slack in range(CELL):
        start = columns[-1] + 1 + slack - len(text) * CELL
        if start >= 0 and cells_match(rows, start, text):
            return start
    return None


def other_pattern(text):
    """A text of the same length with one character changed, to show the check can tell them apart."""
    chars = list(text)
    for i, char in enumerate(chars):
        if char.isdigit():
            chars[i] = "1" if char != "1" else "2"
            return "".join(chars)
    for i, char in enumerate(chars):
        if char.isalpha():
            chars[i] = "Z" if char.upper() != "Z" else "Y"
            return "".join(chars)
    return text


def scenario_label(exe, build_id, release_tag=""):
    """Returns (passed, detail, frame, where the label starts)."""
    frame = game_frame(exe, "label", WIDE)
    if frame is None:
        return False, "no frame captured", None, None
    if frame[0] != WIDE:
        return False, f"frame is {frame[0]} wide, asked for {WIDE}", None, None
    if not game_drawn(frame):
        return False, "the game did not draw: the frame is one colour under the menu bar", None, None
    rows = bar_rows(frame)
    texts = label_texts(build_id, release_tag)
    columns = text_columns(rows, WIDE)
    found = [(text, label_start(rows, WIDE, text)) for text in texts]
    found = [(text, start) for text, start in found if start is not None]
    if not found:
        last = columns[-1] if columns else "none"
        wanted = " or ".join(f"\"{text}\"" for text in texts)
        return False, f"no {wanted} in the menu bar (last text column {last} of {WIDE})", frame, WIDE
    text, start = found[0]
    wrong = other_pattern(text)
    if label_start(rows, WIDE, wrong) is not None:
        return False, f"the check cannot tell \"{text}\" from \"{wrong}\"", None, None
    detail = f"\"{text}\" at x={start}, ends {WIDE - start - len(text) * CELL} px from the edge; not \"{wrong}\""
    return True, detail, frame, start


def scenario_narrow(exe, wide, label_x):
    frame = game_frame(exe, "narrow", NARROW)
    if frame is None:
        return False, "no frame captured"
    if frame[0] != NARROW:
        return False, f"frame is {frame[0]} wide, asked for {NARROW}"
    rows = bar_rows(frame)
    menus = min(label_x, NARROW)
    differ = [y for y, (a, b) in enumerate(zip(bar_rows(wide), rows)) if a[:menus * 3] != b[:menus * 3]]
    if differ:
        return False, f"the menus differ from the wide bar on {len(differ)} of {BAR_ROWS} rows"
    extra = [x for x in text_columns(rows, NARROW) if x >= menus]
    if extra:
        return False, f"{len(extra)} columns of text after the menus, from x={extra[0]}"
    return True, f"{BAR_ROWS} rows equal to the wide bar up to x={menus}, empty after that"


def start_packaged(exe, name, rom_archive):
    """Starts a packaged game with only sf64.o2r in a fresh config folder, until it shows a frame or stops at a shader.
    Returns (frame or None, what it logged)."""
    run = WORK / f"run-{name}"
    shutil.rmtree(run, ignore_errors=True)
    run.mkdir()
    shutil.copy2(rom_archive, run / "sf64.o2r")
    (run / "starship.cfg.json").write_text(json.dumps(game_config(WIDE)), encoding="utf-8")
    shot = WORK / f"{name}.ppm"
    shot.unlink(missing_ok=True)
    env = replay_tool.game_env(run)
    env.update(shot_env(shot))
    env["SF64_COOP_HASH_LOG"] = str(run / "state-hash.txt")  # a test run: a stop signal ends it (#71)
    log_path = run / "game-output.txt"
    print(f"version: starting {exe}")
    with open(log_path, "wb") as log:
        proc = subprocess.Popen([str(exe)], cwd=run, env=env, stdout=log, stderr=subprocess.STDOUT)
        start = time.monotonic()
        while time.monotonic() - start < TIMEOUT and proc.poll() is None and not shot.exists():
            if NO_SHADER in log_path.read_text(encoding="utf-8", errors="replace"):
                break
            time.sleep(0.5)
        time.sleep(1)  # let a capture finish writing
        # Only the process this script started. After a failed shader it hangs and does not answer a stop signal.
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
    return read_frame(shot), log_path.read_text(encoding="utf-8", errors="replace")


def scenario_packaged(exe, build_id, release_tag=""):
    rom_archive = replay_tool.find_data(exe, "sf64.o2r")
    if rom_archive is None:
        return False, "sf64.o2r not found; run python tools/coop/build.py --assets first"
    out = WORK / "package"
    pack = [sys.executable, str(Path(__file__).resolve().parent / "package.py"), "--build-dir", str(exe.parent),
            "--out", str(out)]
    if release_tag:
        pack += ["--release-tag", release_tag, "--release-notes", str(ROOT / "docs" / "coop" / "releases" / f"{release_tag}.md")]
    made = subprocess.run(pack, capture_output=True, text=True, encoding="utf-8")
    if made.returncode != 0:
        return False, f"package.py failed: {(made.stdout + made.stderr).strip().splitlines()[-1]}"
    folder = next(out.iterdir())
    packaged = folder / exe.name

    frame, log = start_packaged(packaged, "packaged", rom_archive)
    if frame is None:
        reason = NO_SHADER if NO_SHADER in log else "no frame captured"
        return False, f"the package did not start: {reason}"
    archive = folder / package_tool.PORT_ARCHIVE
    if f"Reading archive: {archive}" not in log:
        return False, f"the game did not read {archive.name} from the package"
    shown = [text for text in label_texts(build_id, release_tag) if label_start(bar_rows(frame), frame[0], text) is not None]
    if not shown:
        return False, f"the package started, but shows no \"{label_texts(build_id, release_tag)[0]}\""
    text = shown[0]

    files = sum(1 for path in folder.rglob("*") if path.is_file())
    archive.unlink()
    frame, log = start_packaged(packaged, "packaged-without", rom_archive)
    if frame is not None or NO_SHADER not in log:
        return False, f"the package started without {archive.name}, so that file is not what it needs"
    return True, f"started from {files} packaged files and sf64.o2r, read {archive.name} from the " \
                 f"package, shows \"{text}\"; without that file it stops at its first shader"


runs = []


def read_release_tag(exe):
    """The release tag of the build or package next to the executable, or "" when it has none."""
    header = exe.parent / "coop" / "coop_build_id.h"
    if header.exists():
        found = re.search(r'#define COOP_RELEASE_TAG "([^"]*)"', header.read_text(encoding="utf-8"))
        if found:
            return found.group(1)
    version = exe.parent / "version.txt"
    if version.exists():
        for line in version.read_text(encoding="utf-8").splitlines():
            if line.startswith("release_tag="):
                return line.split("=", 1)[1].strip()
    return ""


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--exe", help="Starship executable (default: newest build found)")
    p.add_argument("--list", action="store_true", help="print the scenarios and stop")
    p.add_argument("--only", choices=["label", "text"], help="just this scenario (narrow needs the frame of label)")
    args = p.parse_args()
    if args.list:
        print("text\nlabel\nnarrow\npackaged")
        return 0
    if sys.platform != "linux" and args.only != "text":
        sys.exit("version: Linux only (except --only text)")

    global WORK
    WORK = make_run_folder(ROOT / "local", "test-version-")
    results = []
    if args.only in (None, "text"):
        results.append(("text", *scenario_text()))
    if args.only in (None, "label"):
        exe = replay_tool.find_exe(args.exe)
        build_id = package_tool.read_build_id(exe.parent)
        release_tag = read_release_tag(exe)
        source = Path(__file__).resolve().parent / "versiontest" / "frame_shot.c"
        subprocess.run([os.environ.get("CC", "cc"), "-shared", "-fPIC", "-O1", "-o", str(WORK / "frame_shot.so"),
                        str(source), "-ldl"], check=True)
        print(f"version: build id {build_id}, release tag {release_tag or 'none'}, exe {exe}")
        passed, detail, wide, label_x = scenario_label(exe, build_id, release_tag)
        results.append(("label", passed, detail))
    if args.only is None:
        if wide is None:
            results.append(("narrow", False, "needs the frame of label"))
        else:
            results.append(("narrow", *scenario_narrow(exe, wide, label_x)))
        results.append(("packaged", *scenario_packaged(exe, build_id, release_tag)))

    for name, passed, detail in results:
        print(f"version: {name}: {'ok' if passed else 'FAIL'}: {detail}")
    failed = [name for name, passed, _ in results if not passed]
    if failed:
        print(f"version: FAIL ({len(failed)} of {len(results)}), kept {WORK}")
        return 1
    for run in runs:
        shutil.rmtree(run, ignore_errors=True)
    shutil.rmtree(WORK, ignore_errors=True)
    print(f"version: PASS ({len(results)} of {len(results)})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
