# Starship Co-op vX.Y.Z-coop-alpha1

Gated commit: TODO the 40-digit hash of the commit the full gate ran on
Gate result: PASS TODO N of N steps, date, `python tools/coop/test_all.py --mixed ...` (PASS only; a release is never cut from a failed gate)

TODO One paragraph: what this release is, in plain words. A pre-release (a name with alpha, beta or rc) says so here and says which
of the two release conditions of decision 0002 is not done yet (a run on two real PCs, #2; Windows Release hash checks, #145).

## What you need

- Your own Star Fox 64 ROM, US 1.0 or 1.1, as a `.z64`, `.n64` or `.v64` file. Both players need the same version. The download
  holds no ROM and no `sf64.o2r`; on its first start the game asks for the ROM, opens a file picker, and makes `sf64.o2r` from it.
- The same build on both PCs: the game shows its build id or release tag at the right end of the menu bar (F1), and a player
  whose build differs is refused. The Co-op window shows the full release tag and build id in its version line.
- A way through the network: a relay server (`relay-server.py` is in the package, UDP port 46464 by default), the host's
  UDP port 46464 reachable (the same network, a forwarded port, or a virtual private network), or Steam (see the next
  item). See the README's "Host and join".
- **Steam play needs a file the download does not hold:** a 64-bit Steam library next to the game, `steam_api64.dll` on
  Windows or `libsteam_api.so` on Linux, and Steam running and logged in on each PC. Copy the library from a Steam game
  that has a current Steamworks library, or from the Steamworks SDK; an older library shows `the Steam library is too
  old: it has no SteamAPI_InitFlat` on the Steam tab, so use a newer one (for example the Steamworks SDK 1.65
  redistributable). A relay or direct session needs no Steam library. See Known issues.
- Windows 10 or later (x64), or Linux x64 with the libraries of Ubuntu 24.04. There is no macOS build.
- Python 3 for `relay-server.py` and the optional `update.py`. The in-game update center needs no Python.

## How to play together

TODO Three or four lines: unpack, start, give the ROM, open the Co-op window, one player hosts, the other types the host's address and
joins. Link the README's "Host and join" section.

## Download and update

The download holds no Steam library: for Steam play, put a 64-bit Steam library next to the game (`steam_api64.dll` on
Windows, `libsteam_api.so` on Linux; see What you need) and have Steam running and logged in. A relay or direct session
needs no Steam library.

Files on the [Releases page](https://github.com/Clodmony/starship-coop/releases):

- `starship-coop-<id>-windows-x64.zip` for Windows.
- `starship-coop-<id>-linux-x64.tar.gz` for Linux (keeps the executable flag).
- `SHA256SUMS.txt` with the SHA256 of both archives.
- `RELEASE-NOTES.txt` is this file inside each package. Every package also holds `version.txt` (build id, release tag and
  platform), `update.py`, `README.txt`, `relay-server.py`, `starship.o2r`, `config.yml`, `gamecontrollerdb.txt` and the game assets.

1. Download the package for your system and unpack it in a folder.
2. Optional check: `sha256sum -c SHA256SUMS.txt` in the download folder (Linux). On Windows run
   `certutil -hashfile starship-coop-<id>-windows-x64.zip SHA256` and compare it with the line in `SHA256SUMS.txt`.
3. To update a package later, open the Co-op window (F1, then Co-op) and click `Check for updates`. The window shows the
   newest release and its release notes, and can download and install the package for this system without Python. The game
   closes during the install, a small helper replaces the game files and starts the game again. The update center reads the
   Releases page, checks `SHA256SUMS.txt`, refuses unsafe archive paths and keeps `sf64.o2r`, your settings and your saves. Updates
   are off while a Co-op session is open; leave the session first. A
   final package skips alpha, beta and rc releases; a pre-release or test build can move to the newest pre-release or release.
   You can also close the game and run `update.py` in the game's folder: `py -3 update.py` on Windows, `python3 update.py` on
   Linux; add `--check` to only check. A package without a release tag is a test build: `update.py` needs `--force` to install
   a release over it, while the in-game window offers the release directly.
4. All players need the same build. A clean release shows `Co-op vX.Y.Z-a1` at the end of the menu bar (short form `vX.Y.Z-a1`)
   and `Release vX.Y.Z-coop-alpha1, build <id>` in the Co-op window. The Co-op window also has buttons to check for updates,
   copy the releases link and open the Releases page.

## QA

TODO The QA level (docs/coop/QA.md) and what the gate covered, with the gate's numbers (steps, scenarios, minutes) and the platforms the
tests ran on. Say plainly what has not been run: Windows, two real PCs, a person playing, whatever applies.

## Known issues

TODO Everything known that does not work or is not decided yet, each with its issue number, in the words a player understands.
Windows against Linux (decision 0010: a platform difference warns, the session runs): say what has been tried.

## Not in this release

- Local split screen, the Steam transport (not tested on real Steam accounts), macOS.

---

Checksums: `sha256sum -c SHA256SUMS.txt` next to the downloaded files. Report problems as an issue on the repository, with the build id and
the host's and the joining player's logs.
