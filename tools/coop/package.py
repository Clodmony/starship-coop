#!/usr/bin/env python3
"""Puts a built game into a folder named for its co-op build, for CI to upload (#26).

    python tools/coop/package.py --config Release    # after build.py; prints package: OK <name>
    python tools/coop/package.py --scan <folder>     # only the scan, for example on a downloaded artifact
    python tools/coop/package.py --config Release --release-tag v0.1.0-coop-alpha1   # a release package (#358)

The name is starship-coop-<id>-<os>-x64 in <build dir>/package/. <id> comes from coop/coop_build_id.h in the build
folder, the id the game shows and the handshake compares (tools/coop/cmake/coop_build_id.cmake), so a name and a game
cannot disagree. A release build has the tag in the same header (`build.py --release-tag`), and this script refuses a
package whose tag and header disagree or a dirty release build. The package holds version.txt (build id, release tag
and platform, read by the in-game update center and update.py), update.py (the command-line updater), and on a release
RELEASE-NOTES.txt (the release notes).
In GitHub Actions the name and the folder also go to the step outputs name and path.

Game data must never leave in an artifact: the repository is public, and so are its artifacts. So only the files listed
here are copied, never a whole build folder (a developer's holds sf64.o2r and starship.o2r), and the result is scanned
before anything is uploaded: it fails on a file outside the list, a ROM or asset archive by name, a file that starts like
one whatever its name, or a ROM header anywhere inside a file. python tools/coop/package_test.py tests this.

One archive is allowed, because the game cannot start without it: starship.o2r, the port's shaders and HUD textures.
This script packs it from the tracked files under port/, with no Torch build, as a zip without compression and with
fixed dates, so that the same files always give the same bytes. The scan then asks for exactly those bytes, which also
catches what a list of its entries would miss, such as data before or after the zip. The owner accepted these files
knowing the source of the textures is unknown (docs/coop/NOTES.md, 2026-11-06, #26): their names are pinned below, so a
new file under port/ stops the package until someone has looked at it.

Exit code 0 on OK, 1 otherwise.
"""
import argparse
import os
import platform
import re
import shutil
import subprocess
import sys
import zipfile
from io import BytesIO
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
from check import GAME_DATA  # noqa: E402

PORT_ARCHIVE = "starship.o2r"
PORT_FILES = (
    *(f"assets/textures/hud/sBoostGaugeArrow{frame}" for frame in range(9)),
    "shaders/directx/default.shader.hlsl",
    "shaders/metal/default.shader.metal",
    "shaders/opengl/default.shader.fs",
    "shaders/opengl/default.shader.vs",
)
ALLOWED_NAMES = {"Starship", "Starship.exe", "config.yml", "gamecontrollerdb.txt", "README.txt", "relay-server.py",
                 "open-net-server.py", "accounts-server.py", "update.py", "version.txt", "RELEASE-NOTES.txt"}
ALLOWED_IN_ASSETS = re.compile(r"\.ya?ml$", re.IGNORECASE)
RELEASE_TAG = re.compile(r"^v[0-9]{1,6}\.[0-9]{1,6}\.[0-9]{1,6}-coop(?:-(?:alpha|beta|rc)[0-9]{1,6})?$")


def swapped(data, width):
    """data with every group of width bytes reversed: how .v64 (2) and .n64 (4) dumps differ from .z64 (1)."""
    return b"".join(data[i:i + width][::-1] for i in range(0, len(data), width))


# An N64 ROM starts with these four bytes; 0x20 in comes the game's name, padded with spaces.
ROM_START = b"\x80\x37\x12\x40"
ROM_NAME = b"STARFOX64   "
ROM_ORDERS = (1, 2, 4)
ROM_HEADERS = [re.compile(re.escape(swapped(ROM_START, order)) + b".{28}" + re.escape(swapped(ROM_NAME, order)), re.DOTALL)
               for order in ROM_ORDERS]
# .o2r is a zip, .otr an MPQ.
BAD_START = (b"PK\x03\x04", b"MPQ\x1a", *(swapped(ROM_START, order) for order in ROM_ORDERS))

README = """Starship Co-op, build {build_id}, {system} x64
{kind}

To play together, everyone needs the same build id. The game shows it at the right end of the menu bar (press F1); a
player whose build differs is refused with a message.

There is no ROM and no sf64.o2r in this folder. starship.o2r holds the port's shaders and HUD textures, packed from the
repository's port/ folder; keep it next to the game, which does not start without it. You need:

- Your own Star Fox 64 ROM, US 1.0 or 1.1, the same version as the other player, as a .z64, .n64 or .v64 file. On the
  first start, start Starship and click Yes when it asks for your ROM. Pick your ROM in the file dialog. Starship makes
  sf64.o2r in this folder (about 2 minutes). Later starts use that file and do not ask again.
- A way through the network. Easiest without port forwarding: a relay server. One player runs `relay-server.py` (in this
  folder; needs Python 3) on a computer with a public address and opens UDP port 46464 there (or passes `--port N`). In
  the Co-op window's Relay tab the host types that server's address in Relay server and clicks Host with relay; the others type the
  same address and the room code the host's window shows and click Join with relay. Direct also works: the host's UDP
  port 46464 must be reachable (the same network, a forwarded port, or a virtual private network). The window remembers
  the last direct host address and port for the next game. Steam also needs no port forwarding: it needs Steam running
  and logged in on both PCs, and a 64-bit Steam library next to Starship.exe (steam_api64.dll on Windows,
  libsteam_api.so on Linux; copy it from a Steam game that has a current Steamworks library, or from the Steamworks
  SDK; a library that is too old shows "the Steam library is too old: it has no SteamAPI_InitFlat" on the Steam tab, so use a newer one, for example the Steamworks SDK 1.65 redistributable). On the Co-op window's Steam tab the host clicks Host on Steam and either clicks Invite friends (Steam's invite window; a
  friend who plays sees Join game in the Steam friends list) or tells the other player the Steam name the window
  shows; the other accepts the invite, or types that name in Host's Steam name and clicks Join with Steam name (a
  17-digit Steam ID works in the same field too). A friend's join or
  invite opens that player's Co-op window by itself; the game need not be running first (Steam starts it with the
  lobby's ID and it joins on startup). Started from Steam
  the game runs as its own Steam app; started directly it runs as Spacewar (app 480); the gCoopSteamAppId entry under
  CVars in starship.cfg.json makes it run as that app ID on every launch. The Steam tab of the window says so when
  the library is missing or Steam is not running. The Public games list under the Steam controls shows the open Steam Co-op lobbies and the Open Net public rooms published on Steam, with the host's Steam name, player count and version on each row and Join and Block buttons; the list keeps itself up to date while the tab stays open, Refresh public games asks again, and Friends only hosts a friends-only lobby. See the README of the project, "Host and join".
- Open Net (optional): this folder also holds `open-net-server.py`, which starts an Open Net server for the Co-op
  window's Open Net tab. Run `py -3 open-net-server.py` on Windows or `python3 open-net-server.py` on Linux. It uses an
  `open-net.exe` / `open-net` beside it or on PATH, or with none it needs Go 1.22 or newer and internet access once to
  build the pinned server (kept in your user cache; `--check` shows what would run). It listens on TCP and UDP port 36100
  (allow that port in the firewall for players on other PCs) and turns the relay on. Add `--local` for games on this
  computer only, or `--server PATH` for a server binary you already have.
- Open Net accounts (optional): this folder also holds `accounts-server.py`, which starts an account server for the
  Account box at the top of the Co-op window's Open Net tab (sign in or create an account, and sync your profile:
  name, picture, ship colors and preferred wingman). Run `py -3 accounts-server.py` on Windows or
  `python3 accounts-server.py` on Linux. It listens on TCP port 36101 and keeps its accounts in `accounts.sqlite` in
  this folder (`--local` for games on this computer only, `--port N`, `--db PATH`, `--no-register` to close new
  sign-ups, `--check` shows what would run). Use it on localhost or a trusted network, or put it behind HTTPS: without
  HTTPS the password travels in clear text. It needs Python 3.8 or newer and nothing outside the standard library.

Updates and release notes:
- Release notes and packages for Windows and Linux: https://github.com/Clodmony/starship-coop/releases
- In the game, open the Co-op window (F1, then Co-op), open the **Settings** tab and click `Check for updates`. The window shows the release notes
  and offers `Download and install`; after the download is checked it offers `Restart and install`. The game closes, a
  small helper replaces the game files and starts the game again. The update center reads the Releases page, downloads
  the package for this system, checks SHA256SUMS.txt and keeps sf64.o2r, your settings and your saves. Windows and
  Linux x64 only. Updates are off while a Co-op session is open: leave the session first.
- Or close the game and run `update.py` from here (needs Python 3):
    Windows: py -3 update.py      Linux: python3 update.py
  Add `--check` to check only. Close the game first: Windows keeps Starship.exe locked while it runs. A package whose
  README does not name a release needs `--force` to install a release over it: for example `py -3 update.py --force`.
- You can also download a package by hand from the Releases page and unpack it in a new folder. Copy sf64.o2r and your
  settings or saves from the old folder if you want to keep them. All players need the same build id.
{extra}"""
KIND_TEST = "A test build from the project's CI, not a release."
KIND_RELEASE = (
    "Release {tag}. It is cut from the project's tested branch; the release page says which tests it passed and what is\n"
    "known not to work. RELEASE-NOTES.txt in this folder is the same release note. A tag with alpha, beta or rc in its\n"
    "name is a pre-release."
)
EXTRA = {
    "linux": """- chmod +x Starship if it will not start: an artifact download from Actions loses the executable flag (the
  release's .tar.gz keeps it).
- The libraries of Ubuntu 24.04: this build is linked against them. See .github/workflows/coop-build.yml for the list.
""",
    "windows": "",
}


def read_build_info(build_dir):
    """(build_id, release_tag) from coop/coop_build_id.h. An old header without a tag reads as ""."""
    header = Path(build_dir) / "coop" / "coop_build_id.h"
    if not header.exists():
        sys.exit(f"package: {header} not found; run python tools/coop/build.py first")
    text = header.read_text(encoding="utf-8")
    found = re.search(r'#define COOP_BUILD_ID "([^"]+)"', text)
    if not found:
        sys.exit(f"package: no COOP_BUILD_ID in {header}")
    tag = re.search(r'#define COOP_RELEASE_TAG "([^"]*)"', text)
    return found.group(1), (tag.group(1) if tag else "")


def read_build_id(build_dir):
    return read_build_info(build_dir)[0]


def git(*args):
    done = subprocess.run(["git", *args], cwd=ROOT, capture_output=True)
    if done.returncode != 0:
        sys.exit(f"package: git {args[0]} failed; packing {PORT_ARCHIVE} needs a git checkout")
    return done.stdout


def port_archive():
    """The bytes of starship.o2r. Files come from git, not the working tree: a Windows checkout changes line endings."""
    tracked = git("ls-tree", "-r", "--name-only", "HEAD", "port").decode("utf-8").split()
    tracked = sorted(name[len("port/"):] for name in tracked)
    if tracked != sorted(PORT_FILES):
        different = sorted(set(tracked) ^ set(PORT_FILES))
        sys.exit(f"package: port/ is not the accepted list of files, see PORT_FILES: {', '.join(different)}")
    out = BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_STORED) as archive:
        for name in tracked:
            info = zipfile.ZipInfo(name)  # dated 1980, whatever the clock says
            info.create_system = 0  # otherwise it says which OS made it
            archive.writestr(info, git("cat-file", "blob", f"HEAD:port/{name}"))
    return out.getvalue()


def scan(folder):
    """Returns one line for every file that must not leave in an artifact."""
    problems = []
    for path in sorted(p for p in Path(folder).rglob("*") if p.is_file() or p.is_symlink()):
        name = path.relative_to(folder).as_posix()
        if path.is_symlink():
            problems.append(f"{name}: symbolic link")
            continue
        if name == PORT_ARCHIVE:
            if path.read_bytes() != port_archive():
                problems.append(f"{name}: not the archive of the tracked port/ files")
            continue
        listed = name in ALLOWED_NAMES or (name.startswith("assets/") and ALLOWED_IN_ASSETS.search(name))
        if not listed:
            problems.append(f"{name}: not on the list")
        if GAME_DATA.search(name):
            problems.append(f"{name}: ROM or asset archive by name")
        data = path.read_bytes()
        if data.startswith(BAD_START):
            problems.append(f"{name}: starts like a ROM or asset archive")
        if any(header.search(data) for header in ROM_HEADERS):
            problems.append(f"{name}: holds a ROM header")
    return problems


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--config", default="Debug", choices=["Debug", "Release", "RelWithDebInfo"])
    p.add_argument("--build-dir", type=Path, help="default: build/x64 on Windows, build-cmake elsewhere")
    p.add_argument("--out", type=Path, help="make the package in this folder (default: <build dir>/package)")
    p.add_argument("--scan", type=Path, metavar="FOLDER", help="scan this folder and stop")
    p.add_argument("--release-tag", metavar="TAG", help="the package is release TAG (#358)")
    p.add_argument("--release-notes", type=Path, metavar="FILE",
                   help="release notes for TAG (default: docs/coop/releases/<tag>.md)")
    args = p.parse_args()
    if args.release_tag and not RELEASE_TAG.match(args.release_tag):
        sys.exit(f"package: invalid --release-tag {args.release_tag!r}: use vX.Y.Z-coop or vX.Y.Z-coop-<alpha|beta|rc><n>")

    if args.scan:
        problems = scan(args.scan)
        for problem in problems:
            print(f"package: {problem}")
        print(f"package: FAILED, {len(problems)} problems" if problems else f"package: scan OK ({args.scan.name})")
        return 1 if problems else 0

    system = platform.system().lower()
    if system not in EXTRA:
        sys.exit(f"package: no package for {platform.system()}; CI builds Linux and Windows")
    windows = system == "windows"
    build_dir = args.build_dir or Path("build/x64" if windows else "build-cmake")
    build_dir = build_dir if build_dir.is_absolute() else ROOT / build_dir
    exe = build_dir / args.config / "Starship.exe" if windows else build_dir / "Starship"
    if not exe.exists():
        sys.exit(f"package: {exe} not found; run python tools/coop/build.py first")

    build_id, built_tag = read_build_info(build_dir)
    if args.release_tag:
        if built_tag != args.release_tag:
            sys.exit(f"package: the game build has release tag {built_tag or 'none'!r}, not {args.release_tag!r}; "
                     "rebuild with tools/coop/build.py --release-tag and build again")
        if build_id.endswith("-dirty"):
            sys.exit("package: a release package needs a clean build (the game build id ends in -dirty)")
    elif built_tag:
        sys.exit(f"package: the game was built with release tag {built_tag!r}; pass --release-tag {built_tag}")
    notes = None
    if args.release_tag:
        notes = args.release_notes or (ROOT / "docs" / "coop" / "releases" / f"{args.release_tag}.md")
        if not notes.exists():
            sys.exit(f"package: release notes not found: {notes}")
    name = f"starship-coop-{build_id}-{system}-x64"
    out = args.out or build_dir / "package"
    folder = out / name
    shutil.rmtree(out, ignore_errors=True)
    (folder / "assets").mkdir(parents=True)

    shutil.copy2(exe, folder / exe.name)
    shutil.copy2(ROOT / "config.yml", folder / "config.yml")
    for source in (ROOT / "assets").rglob("*"):
        if source.is_file() and ALLOWED_IN_ASSETS.search(source.name):
            target = folder / source.relative_to(ROOT)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source, target)
    # Fetched while configuring (CMakeLists.txt); controllers work without it, with fewer known mappings.
    if (build_dir / "gamecontrollerdb.txt").exists():
        shutil.copy2(build_dir / "gamecontrollerdb.txt", folder / "gamecontrollerdb.txt")
    (folder / PORT_ARCHIVE).write_bytes(port_archive())
    # Lets a player host a relay server from the package when the routers block direct connections.
    shutil.copy2(ROOT / "tools" / "coop" / "relay_server.py", folder / "relay-server.py")
    # Lets a player start an Open Net server for the Open Net tab without finding the helper in the repository.
    shutil.copy2(ROOT / "tools" / "coop" / "open_net_server.py", folder / "open-net-server.py")
    # Lets a player start an account server for the Account box on the Open Net tab.
    shutil.copy2(ROOT / "tools" / "coop" / "accounts_server.py", folder / "accounts-server.py")
    # Lets a player check for and install a newer release, and tells the updater what this folder is.
    shutil.copy2(ROOT / "tools" / "coop" / "update.py", folder / "update.py")
    (folder / "version.txt").write_text(f"build_id={build_id}\nrelease_tag={built_tag}\nplatform={system}-x64\n",
                                         encoding="utf-8")
    if notes is not None:
        # Always LF, so the Windows and Linux packages hold the same notes bytes (a Windows checkout can make notes CRLF).
        normalized = notes.read_text(encoding="utf-8").replace("\r\n", "\n").replace("\r", "\n")
        (folder / "RELEASE-NOTES.txt").write_bytes(normalized.encode("utf-8"))
    kind = KIND_RELEASE.format(tag=args.release_tag) if args.release_tag else KIND_TEST
    text = README.format(build_id=build_id, system=platform.system(), kind=kind, extra=EXTRA[system])
    (folder / "README.txt").write_text(text, encoding="utf-8")

    problems = scan(folder)
    if problems:
        for problem in problems:
            print(f"package: {problem}")
        print(f"package: FAILED, {len(problems)} problems in {folder}")
        return 1

    files = [p for p in folder.rglob("*") if p.is_file()]
    size = sum(p.stat().st_size for p in files) / 1e6
    if os.environ.get("GITHUB_OUTPUT"):
        with open(os.environ["GITHUB_OUTPUT"], "a", encoding="utf-8") as out:
            out.write(f"name={name}\npath={folder}\n")
    print(f"package: OK {name} ({len(files)} files, {size:.1f} MB)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
