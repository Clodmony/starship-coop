# Starship Co-op

**Star Fox 64 campaign co-op for [Starship](https://github.com/HarbourMasters/Starship), the native PC port of the
Star Fox 64 decompilation.** Fly the Lylat System online with friends, each player in their own Arwing on their own
PC.

> **Status: pre-alpha.** The latest pre-release package, `v0.1.0-coop-alpha2` for Windows and Linux, is on this fork's
> [Releases page](https://github.com/Miru676/starship-coop/releases). Scripts test it; nobody has played this build by
> hand yet. Two people have played the whole campaign on two PCs with a build made from source, see
> [How to play](#how-to-play). This repository is the shared workspace where the co-op layer is being built. See the
> [roadmap](docs/coop/ROADMAP.md) for what is planned and what is being worked on.

Starship Co-op is a fork of Starship. It contains no copyrighted assets: like Starship, it builds its game data from
your own US 1.0 or US 1.1 Star Fox 64 ROM on first launch.

## How to play

For two to four players, each on their own PC, each with their own Star Fox 64 ROM. This section describes the build
this README comes with: the combined test build 6 of 2026-11-16 (the branch `issue/combined-test-6`, pull request
[#285](https://github.com/Clodmony/starship-coop/pull/285)). Three words say how much stands behind a sentence:
**observed** means a person played it, **scripted** means real games played it on one Linux PC, driven by test scripts
and compared frame by frame, and **from the code** or **from the record** means neither. Nobody has played this build
by hand; what people played is the build of 2026-11-09 and 2026-11-10, see
[What a real run showed](#what-a-real-run-showed-observed).

### What you need

- **The game's ROM, US 1.0 or 1.1, for each player.** All players need the same version. It is never in this
  repository and must stay out of it. Starship builds its game data from your ROM. A packaged game asks for the ROM on
  its first start and accepts `.z64`, `.n64` or `.v64` files. A source build needs it as `baserom.z64` in the
  repository folder, in z64 byte order (dumps in v64 or n64 order must be swapped first; the ROM hashes it accepts are
  the entries of [`config.yml`](config.yml), and [CONTRIBUTING.md](CONTRIBUTING.md) has the build steps).
- **The same build on every PC.** The pre-release packages are on this fork's
  [Releases page](https://github.com/Miru676/starship-coop/releases): `v0.1.0-coop-alpha2` is the latest, for Windows and
  Linux. The tag's release workflow builds both packages and makes a draft release that the owner publishes; the alpha1
  tag was not published because its Linux build failed ([docs/coop/MAINTAINING.md](docs/coop/MAINTAINING.md),
  "Releases"). The release notes and the updater are built and tested
  ([#358](https://github.com/Clodmony/starship-coop/issues/358)); the updater reads the upstream repository
  `Clodmony/starship-coop`, which has no releases, so it does not find the packages on this fork. Each player can also
  build the same commit from source, `python tools/coop/build.py --config Release --assets` (steps and gotchas in
  [docs/BUILDING.md](docs/BUILDING.md)), or one player makes a package with `python tools/coop/package.py --config
  Release` and gives it to the others. A package holds the game and its settings, never game data.
- **Linux package:** it needs the shared libraries of Ubuntu 24.04 (`libzip.so.4`, `libcurl.so.4`,
  `libtinyxml2.so.10`, `libspdlog.so.1.12`, `libfmt.so.9`) and does not start on a newer distribution
  ([#121](https://github.com/Clodmony/starship-coop/issues/121)). A source build has no such limit.
- **A way through the network.** Easiest is a **relay server**, which needs no port forwarding: one player or a helper
  runs `tools/coop/relay_server.py` (Python 3, no extra packages) on a computer or VPS that all players can reach on one
  UDP port (default 46464; open it in that server's firewall), or runs it in Docker with
  `docker build -f tools/coop/relay.Dockerfile -t starship-relay .` and
  `docker run -d -p 46464:46464/udp --restart unless-stopped starship-relay`. There is no public relay in this repository. Direct still
  works: the host's UDP port 46464 (the menu's default) must be reachable, which means the same home network, a port
  forwarded on the host's router, or all players on one virtual private network (observed: the campaign run used a direct
  connection over a VPN). Allow the game through a firewall when it asks. **Steam** is also built into the Co-op window,
  on by default with networking: on the **Steam** tab the host clicks **Host on Steam** (the window shows your Steam
  name), and the other player types that Steam name in **Host's Steam name** and clicks **Join with Steam name**; a
  17-digit Steam ID works in the same field (**Copy Steam ID** copies it, and **Copy invite** copies a ready message
  with your Steam name and ID). The connecting line names the host by Steam name when Steam has one. Steam friends do
  not need the name: **Invite friends** opens Steam's invite window, and a friend who plays
  sees **Join game** in the Steam friends list. While a Steam session is open, friends see the session in their Steam
  friends list with the player count and the game version (for example `Hosting on Steam, 1 of 4 players -
  v0.2.0-a2`), and the game's Steam lobby carries the same player count and version. The Steam tab's **Public games** list shows the open Steam Co-op lobbies and the Open Net public rooms published on Steam, with the host's Steam name, player count and version on each row and **Join** and **Block** buttons; the list refreshes itself while the tab stays open, **Refresh public games** asks again, and **Friends only** hosts a friends-only lobby that is in no list. The game need not be running first: Steam starts it with the lobby's
  ID (`+connect_lobby`), and it joins the lobby when it starts. A game that is already running asks Steam when it
  starts, so the Co-op window comes up by itself when a friend asks to play. It needs Steam running and logged in on
  both PCs, and a 64-bit Steam library next to `Starship.exe` (`steam_api64.dll` on Windows, `libsteam_api.so` on
  Linux; copy it from a Steam game that has a current Steamworks library, or from the Steamworks SDK; a library that is too old shows "the Steam library is too old: it has no SteamAPI_InitFlat" on the Steam tab, so use a newer one, for example the Steamworks SDK 1.65 redistributable): the game loads
  it at run time and needs no SDK to build. Started from Steam it runs as the game's own Steam app ID; started any
  other way it runs as Spacewar (app 480). The `gCoopSteamAppId` entry under `CVars` in `starship.cfg.json` (0, the
  default, is automatic) makes it run as that app ID on every launch, a Steam launch too.
  When the library is missing or Steam is not running, the Steam tab of the window says so. It is tested on a fake
  Steam and in the real window without the library; the real backend opens, overlaps, creates a lobby and calls the
  invite window on real Steam; the two-PC run over Steam is still open
  ([#24](https://github.com/Clodmony/starship-coop/issues/24)).
- **Equal game settings.** Settings that change the game, such as cheats, must match, and must stay as they are
  while a session runs: a player whose game drops and comes back with such a setting changed is refused, and their
  session ends (scripted, with a test's own cheat: NOTES.md, 2026-11-16, #262).

### Download and update

Download the package for your system from this fork's [Releases page](https://github.com/Miru676/starship-coop/releases) and
unpack it in a folder. The in-game **Check for updates**, `update.py` and the Co-op window's releases buttons read the
upstream repository `Clodmony/starship-coop`, which has no releases, so they do not find these packages yet: download a new
package by hand.

- Windows: `starship-coop-<id>-windows-x64.zip`
- Linux: `starship-coop-<id>-linux-x64.tar.gz` (keeps the executable flag)
- `SHA256SUMS.txt` holds the SHA256 of both archives; check it with `sha256sum -c SHA256SUMS.txt` on Linux, or with
  `certutil -hashfile <file> SHA256` on Windows.

Every package holds `update.py` (needs Python 3), `version.txt` (build id, release tag and platform), `README.txt`, and
for a release `RELEASE-NOTES.txt`. To check for and install a newer release inside the game, open the **Co-op window**
(press **F1**, then **Co-op**) and click **Check for updates**. The window shows the new version and its release notes,
then offers **Download and install**. After the download is checked it offers **Restart and install**: the game closes,
a small helper replaces the game files and starts the game again. The update center reads the Releases page, picks the
newest release for your system, checks `SHA256SUMS.txt`, refuses unsafe archive paths and keeps `sf64.o2r`, your
settings and your saves; a failed write puts replaced files back. It works on Windows and Linux x64. Updates are off while a Co-op session is open: leave the session before you check, download or install.

You can also close the game and run `update.py` from the game's folder:

```sh
py -3 update.py          # Windows
python3 update.py        # Linux
```

Add `--check` to check only. A final release package skips alpha, beta and rc releases; a pre-release package can move
to newer pre-releases and releases. `update.py` needs `--force` to install a release over a test build; the in-game
window offers the release to a test build directly. You can also download a package by hand and unpack it in a new
folder; copy `sf64.o2r`, settings and saves from the old folder. The in-game update center and `update.py` are tested
against local test servers (`tools/coop/update_center_test.py`, `tools/coop/update_test.py`), not yet against a
published release. Release notes live in [`docs/coop/releases/`](docs/coop/releases/README.md) and in
`RELEASE-NOTES.txt` in each release package. The Co-op window also shows the build line and has buttons to copy the
releases link and open the Releases page.

### Every player runs the same build

Press **F1** to open the menu bar. Its right end shows `Co-op <build id>` for a test build: the first 8 characters of the
build id, and `-dirty` after them for a build made from uncommitted changes (in a bar with no room for all of it, as in the
default window, only `<8 characters>-dirty`). A clean release build shows the release tag in compact form, such as
`Co-op v0.1.0-a1` (`v0.1.0-a1` in a narrow bar); beta and rc tags use `-bN` and `-rcN`, and a final release uses
`Co-op vX.Y.Z`. A dirty build never shows a release tag.

The Co-op window always shows a version line: `Release <tag>, build <id>` for a clean release,
`Build <id> (dirty build of <tag>, not a release)` for a dirty build with a release tag, and
`Build <id> (test build, not a release)` otherwise. Every player must see the same text, without `-dirty`: build from a
clean checkout of the same commit, or use the same release. The handshake compares the whole build id, not only what the
label shows. A joining player whose build differs is **refused**: the join fails and the Co-op window prints
`Different game builds: host <id>, joining player <id>. Both need the same Starship Co-op build.` (`src/port/coop/session/identity.c`).
A different ROM version or a different game setting is refused the same way and names what differs. A different
platform (Windows against Linux) is **not** refused: the players see a warning that names the two platforms, and the
desync check below decides ([decision 0010](docs/coop/decisions/0010-cross-platform-sessions.md)).

### Host and join

1. Every player starts the game, presses F1, opens **Co-op** in the menu bar and there the **Co-op window**. With no
   session open, the window has six tabs: **Play** (direct host or join), **Steam**, **Relay**, **Open Net**, **Split**
   (local split screen on one PC) and **Settings** (your name, picture, voice chat and updates). The status and version
   lines stay above the tabs, and the message stays below them. With a session open, the window shows its players and
   controls without tabs.
2. **Your name** (optional, on the **Settings** tab): up to 8 letters, digits, spaces and `- . ! :`. The other players see it over your ship
   and in the list of players ([#258](https://github.com/Clodmony/starship-coop/issues/258), scripted). **Your picture**
   (optional, on the same tab): a PNG, JPG, BMP or GIF file; it shows above your name over your ship, and in place of
   your character's face in the hits list. **Webcam picture** (optional, on the same tab): tick **Use webcam as my
   picture** and your camera replaces your picture file with a live 48 x 48 picture of you, mirrored left to right and
   refreshed 4 times a second by default (the slider sets 1 to 10). The others see it move above your ship, in the
   radio box, the team status and the lobby while your camera is on; the controls show a small live preview and a
   line that says which camera is on, or why it is not. Untick the box to go back to your picture file. A camera that
   cannot be opened, or stops, is not tried again until you tick the box off and on or pick another camera. Webcam
   capture is built for Windows in this build; other systems show a short note in place of the controls. **Talking pictures** (on by default, on the same tab): while your radio line is on screen
   or voice chat hears you, your picture (file or webcam) flips between itself and a slightly squashed, moved copy, as
   Fox's radio portrait moves when he talks; this happens on your screen for every player's picture. Untick
   **Pictures move when players talk** to keep the pictures still. Your own picture flips in your radio box while your
   line is on screen, and the other players see your picture flip above your ship while voice chat hears you; the
   pictures of the other players flip on your screen the same way. **Voice chat** (optional, on the same tab): tick **Voice chat (proximity)**,
   then pick your microphone under **Microphone** (**System default** or a device the system reports). Leave **Radio
   voice filter** ticked for a radio sound like the game's radio, and set **Voice volume**. Voices play when ships are
   close in a level. If the chosen microphone is gone at the next session, the game uses the default microphone and
   says so.
3. **Host:** on the **Play** tab, leave **Port** at 46464 and click **Host a game**. The status line says `Hosting on port 46464, 1 of 4
   players.` Tell the others your address (`<host address>`: your local IP on a home network, your public IP across
   the internet, or your VPN address).
4. **Joining players:** on the **Play** tab, type `<host address>` into **Host's address**, the port the host shows into **Port**, and
   click **Join a game**. The window lists every player with their character and a ping. The window remembers the last
   direct host address and port in the game's settings, so the next game starts with them in the fields. A host uses the
   saved port and a client uses the saved address and port; the address stays local to that game.

**Without port forwarding (relay):** start `python3 tools/coop/relay_server.py` on a server with a public address, or
use a relay someone already runs (it needs Python 3 only; UDP port 46464 by default, or `--port N`). On a server with
Docker, one command builds and runs it: `docker build -f tools/coop/relay.Dockerfile -t starship-relay .` then
`docker run -d -p 46464:46464/udp --restart unless-stopped starship-relay`. Then:
- **Host:** on the **Relay** tab, type the relay address into **Relay server** (`relay.example.com` or `relay.example.com:46464`) and click
  **Host with relay** (or **Host this room** to reopen the room code already in the field). The window shows a room code
  such as `K7Q2-M9XD` (as `Room code: K7Q2-M9XD`). Click **Copy room code** or **Copy invite** to copy it with the relay
  address, and tell the others the relay address and that code.
- **Joining players:** on the **Relay** tab, type the same relay address into **Relay server**, the room code into **Room code** (dashes and
  spaces are ignored, case does not matter), and click **Join with relay**. **Check relay** asks the relay server whether
  it is up and whether the room is open, full or not there. A wrong room code or a full room is named at once; a server
  that does not answer is named after a few seconds. Then choose characters and start as above.
  Only the relay server needs an open UDP port; the players' routers need no port forwarding. The relay stores nothing
  and forwards game datagrams unchanged, with no encryption. A host shows `Waiting for the relay server ...` until the
  relay answers.
- **If the host leaves:** the relay closes the room at once. A client sees `The host closed room ...` and keeps the room
  code in the field. Click **Host this room** to open the same room code again and invite the others back; they click
  **Join with relay** with the same code. A live level is not moved to another host. If a client loses its host during
  a level, it tries to come back for 30 seconds and shows the time left.
- **Relay admin (optional):** start the relay with `--admin-port 8787` (local only by default). `GET /status` shows
  rooms, clients, blocked codes and counters; `POST /rooms/XXXX-XXXX/close` closes a room and blocks its code for
  30 seconds (`?seconds=0` leaves it free; `POST /rooms/XXXX-XXXX/unblock` lifts the block). Add `--admin-token TOKEN`
  (or set `STARSHIP_RELAY_ADMIN_TOKEN`) when the admin port is reachable by others; send it as
  `Authorization: Bearer TOKEN`.

The relay is scripted on one PC through loopback (`tools/coop/menu_test.py` scenario `relay`); nobody has yet played
through it over the internet.

**Open Net (optional room kit transport):** beside the direct, relay and Steam methods, the **Open Net** tab can host or
join through an [undecuple/open-net](https://github.com/undecuple/open-net) server with its room kit. The client files
are vendored under `src/port/coop/net/open_net/` (MIT); the open-net server is a separate program (AGPL-3.0) and must
be a version with the room kit, started with `-relay` when relay fallback is wanted. On the **Open Net** tab, type the
server address into **Open Net server** (`open.example.com` or `open.example.com:36100`; the default port is 36100) and
click **Host on Open Net**. The server creates an invite-only room and the window shows its 8-character code; **Copy
room code** and **Copy invite** work as on the Relay tab. Joining players type the same server and the room code
(dashes, spaces and case are ignored; `O` reads as `0`, `I` and `L` as `1`) and click **Join Open Net**. The room kit
punches direct UDP paths and falls back to the server's relay per link. Our own session handshake, lockstep and checks
are unchanged: the room kit's compatibility key is left neutral so the game's handshake names a build, ROM or setting
mismatch. The current Relay tab and relay server remain unchanged; Open Net is another optional way to play. The Open
Net controls and rejoin are tested with a simulated backend in `coop_menu_test sim`, and the real transport is tested
on one PC through loopback against an open-net server with the room kit (`python tools/coop/open_net_test.py --server
<open-net>`): host, join by room code, datagrams, leave and rejoin. A two-PC or internet run, NAT traversal and the
relay fallback path are not yet tested.

To start a server for the **Open Net** tab on your own PC or a server, run `python tools/coop/open_net_server.py` (in a
package: `py -3 open-net-server.py` or `python3 open-net-server.py`). It uses an `open-net` or `open-net.exe` that you
name with `--server`, set in `OPEN_NET_SERVER`, put next to the script, or have on `PATH`; with none it downloads the
source of the same pinned commit as the vendored room kit and builds the server with Go 1.22 or newer, then keeps it in
your user cache (`--check` shows what would run). It listens on TCP and UDP port 36100 (change it with `--port`) and
turns the relay on; allow that port in the firewall for players on other computers. Add `--local` to listen on
127.0.0.1 only, for games on this computer. Type the address it prints into **Open Net server** in the Co-op window.
`python tools/coop/open_net_server_test.py` tests the helper without a network; a server started by the helper has not
yet been tried with players on other computers.

**Open Net player accounts (optional):** at the top of the **Open Net** tab, the **Account** box signs in to an account
server (or creates an account there). An account keeps your profile — lobby name, picture, ship colors (not the ship
model) and preferred wingman — so the same profile follows you to another PC. Type the account server address into **Account server**
(`http://...` or `https://...`; leave it empty to use `https://` with the Open Net server's name), your username and
password, then click **Sign in** or **Create account**. The box says "Signed in as <name>." and the account's profile
is applied (name, picture, ship colors of the first local seat, preferred wingman). After you change any of those,
click **Sync profile to account** to save them to the account; **Sign out** ends the sign-in. The username, server and
sign-in token stay in your config (`gCoopAccountServer`, `gCoopAccountUser`, `gCoopAccountToken`), and the next start
checks the saved sign-in by itself and applies the account's profile. The password is never saved. To start an account
server on your own PC, run `python tools/coop/accounts_server.py` (in a package: `py -3 accounts-server.py` or
`python3 accounts-server.py`): it needs Python 3.8 or newer and nothing outside the standard library, listens on TCP
port 36101 (`--local` for this computer only, `--port N`, `--db PATH`, `--no-register` to close new sign-ups,
`--check` shows what would run), and keeps accounts in `accounts.sqlite` in its folder. Use it on localhost or a
trusted network, or put it behind HTTPS (for example Caddy); without HTTPS the password travels in clear text. Each
account has one sign-in at a time (a new sign-in ends the old one), a sign-in lasts 30 days, and there is no email or
password recovery yet. An account server is not needed to play. Checked with `accounts_server_test.py` (93 checks),
`account_test.py` (1,662 checks) and the scripted `game_account` run against the real server on 127.0.0.1. On
2026-12-22 the game and a Linux PC (a virtual machine) signed in and synced a profile through the server behind HTTPS
(Caddy, with a test certificate); a certificate from a public CA and a server on the internet were not tried.

**In the game (co-op lobby):** while a session is open and no level has started, the title screen shows a waiting room
drawn by the game itself (`src/port/coop/ui/lobby.c`, `lobby_game.c`, `lobby_rml.cpp`) in a Star Fox-like navy and gold
frame. It lists every player with name, character, ship model, ship color and ping, offers the wingmen to a client,
**Ship** to everyone (9 choices: Arwing, Wolfen, Upgraded Wolfen, Venom Fighter 1, Venom Fighter 2, Attacker 1, Bill's
ship, Katt's ship and Versus Arwing), **Ship color** to everyone (9 choices: Standard, Crimson, Gold, Emerald, Azure,
Violet, Teal, Rose and Custom), **Start the level** to the host when every player has a character, and **Leave the
session** to everyone. Up and Down (D-pad, stick or arrow keys) moves, Left and Right on the **Ship** or **Ship color**
row change the choice (A also moves to the next one), A chooses, and Start on the host starts the level when it can. A
chosen ship is drawn in place of that player's Arwing in a level with its own textures; the ship color paints only the
Arwing. The Co-op window still does the rest: host, join, name, picture and settings;
the lobby reads the local player's pad while the Co-op window is closed or not being navigated. In a level, the blue
parts of each Arwing, Landmaster and Blue Marine take the owner's ship color on every screen (Standard is the original
blue); this is display only and changes no game state. A host who wants to go through the game's own menus to the map does so before hosting; with
a session open, the title screen belongs to the lobby (driven with the test pad in windowed runs and looked at on
screen; not yet played by hand; see docs/coop/QA.md).
The lobby's bottom line shows the build (or release tag) and an update hint: **Updates: Co-op window - F1**.

**Game modes:** the host picks one in the Co-op window's Play tab, or in the Split tab for local split screen. **Campaign** is the normal game from the picked level. **Endless survival** starts Training in the all-range arena, with no tutorial radio and only the team's lives as the limit. **Boss Rush** runs four boss stages without the map: Meteo, Sector X, Katina's Saucerer and Andross. **Arcade** runs eight stages without the map: Corneria, Meteo, Sector Y, Fortuna, Katina, Aquas, Solar and Venom. The mode travels in the level start to every game; a mode other than Campaign hides the campaign level dropdown. Split screen uses the same modes and starts at the mode's first stage.

**While the game waits:** a small bar at the top of the screen says why: `Paused by player 2` while a player has paused
(in a session or in split screen), `Waiting for player 3 - 4 s` while the game waits for a player, `Waiting for the host
- 5 s left` while a client tries to come back after a lost connection, or `Waiting for the level to start again` while
a level starts again. Nothing shows while the game runs on. The game frame does not run while the game waits for a
player or for the host to come back, so the bar is drawn into the frame that is pushed again (`status_game.c`,
`CoopStatusGame_PushHeldFrame`). Looked at on screen in drawn windowed runs: `Paused by player 1` over the split pause
screen, `Waiting for player 2 - 2 s` and `Waiting for player 2 - 4 s` on the host while the client was frozen, and
`Waiting for the host - 28 s left` and `Waiting for the host - 21 s left` on the client while the host was frozen; the
Co-op window opens by itself and covers the left part of the bar. Text and menu view in `coop_menu_test`; see
docs/coop/QA.md.

**Text chat:** with a session open, the Co-op window has a **Text chat** field above **Leave**, and **Help!**, **Nice
shot!** and **Thanks!** quick-message buttons. Press **Enter** with the Co-op window closed to open it and put the
cursor in the field; type up to 48 letters, digits, spaces, signs and accented letters (lower case and capitals) and
press Enter or click **Send**. Every player's Co-op window shows the line with its time and the speaker's name in that
player's color. Tab, the arrow keys and Enter move through the window, and on the title screen a gamepad can use the
D-pad and A too. In a level the gamepad always stays with the game (the ship, or both players in split screen), host or
client, with the Co-op window closed, open or docked and with the F1 menu bar open or not. While the window takes the
keyboard's navigation (Tab or the arrow keys) or a text field is active, all game input is blocked. The lobby's own
pad picks still work while the window is open and not being navigated.
In a level, one press on the gamepad's D-pad sends a quick message: **Left** is
**Help!**, **Up** is **Nice shot!** and **Right** is **Thanks!**. The message goes to every player and shows on the
level's screen like the other chat lines.
While a level runs, the game also draws the last two messages on its screen for 10 seconds each, with the
speaker's name in the player's color; nobody has to open the Co-op window to read them (`src/port/coop/chat/`,
`ui/chat_game.c`). It is display only: it changes nothing in the game or the desync check. Scripted with two real games
(`game_chat` in `tools/coop/menu_test.py`, `chat` in `coop_menu_test`); see docs/coop/QA.md.

**Gamepad in a level:** the gamepad always drives the game, host or client, with the Co-op window closed, open or
docked and with the F1 menu bar open or not; the window and the menu bar keep the mouse and the keyboard there. If a
gamepad does nothing on the title screen, turn **Menubar Controller Navigation** off in the F1 menu's Controller
menu (that setting stops gamepads from playing while the F1 menu bar is open), or click **Reset controller
settings** in the Co-op window's Settings tab: it puts player 1 and player 2's controls back to the default keyboard,
mouse and gamepad mappings and turns **Menubar Controller Navigation** off.

5. **Characters** (from the record, [decision 0005](docs/coop/decisions/0005-players-and-characters.md)): the host
   always flies Fox; each other player picks Falco, Peppy or Slippy under **Your character**, and a wingman already
   taken cannot be chosen. A wingman nobody chose stays a computer wingman.
6. **Host only:** **Start at** picks the level to begin with (Corneria unless you change it). A level
   started this way carries none of the route a campaign builds on the way. Then **Start the level**, once every player
   has chosen. All games go to the level together.
7. Fly. **Any player's Start pauses every game**; the pause menu's cursor, retry and quit belong to the host. At the
   end of a level the results stay up until every player has pressed A, 30 seconds at most
   ([#252](https://github.com/Clodmony/starship-coop/issues/252), scripted). After the level the host steers the map
   and the games go on into the next level together.
8. **Leave** ends the session for the one who leaves, and for both in a session of two; with three or four players
   the level starts again for those who stay.

### Alone on one PC: play with a bot

`python tools/coop/play_with_bot.py` starts a second game, the bot, with no window and its own folder under
`local/test-bot-<stamp>/`, and prints what to click: host from your own game's Co-op window (port 46464), the bot joins
as player 2 (`BOT`, Falco) and marks itself ready. With the host's Require ready check on by default, the level starts
by itself about 3 s after the bot is ready, so choose **Start at** right after you click **Host a game**. To choose the
level and start it yourself, turn **Require ready check** off first, then click **Start the level** when the bot is
ready. In a level the test pilot flies it; in menus, on the map and in cutscenes it presses nothing. Run the bot from
the same build as your game; if your game's settings differ from a fresh config, the handshake refuses the bot and
names the setting: pass `--settings-from <the starship.cfg.json your game uses>` (read only). The pilot knows Corneria
best and does not beat every boss. See `tools/coop/README.md` (#370).


| What | Rule | Where it stands |
|---|---|---|
| Players | Two to four. The host is player 1 and flies Fox. | Two: observed (the campaign run below). Three and four: scripted only, the campaign's levels once each with test pilots ([#322](https://github.com/Clodmony/starship-coop/issues/322)); nobody has played with more than two. |
| Lives | One shared pool of lives for the team ([decision 0007](docs/coop/decisions/0007-lives-and-respawn.md)). | The pool is the game's own life count; any life anyone collects goes into it. It starts at 2 plus 1 for each player after the first: 3 for two players, 4 for three, 5 for four, read in scripted sessions of two, three and four clients ([#14](https://github.com/Clodmony/starship-coop/issues/14)); not yet played by hand. Every level start sets this pool, also after the host flew a level alone before it hosted ([#343](https://github.com/Clodmony/starship-coop/issues/343)); scripted (`pool_start`). A player who joins or leaves between two levels does not change it. Every player's HUD shows the pool ([#335](https://github.com/Clodmony/starship-coop/issues/335)). |
| A player other than Fox goes down | They leave the level, and 150 game frames (about 5 seconds) later come back beside Fox, at full shields, for one life from the pool. At pool 0 they wait for a life or the next level. | Scripted, on Corneria ([#14](https://github.com/Clodmony/starship-coop/issues/14), NOTES.md, 2026-11-09); nobody has reported it from a hand-played run. |
| Fox (the host) goes down | Fox is refilled in place for one life from the pool (rule 12), on 16 levels; with no life left the original rule holds, game over. Macbeth's ram at the end of the track ends the try as in the original. | Scripted on every one of the 16 levels (NOTES.md, 2026-11-11, "Fox goes down"); nobody has seen it in play. |
| Shields between levels | Every player's shields carry over and heal by 64 at each level load. | Scripted, not hand-checked. |
| Who steers (the path owner) | The host: at a path split the side comes from the host's position, and on the map only the host's input decides go on, change path and retry ([decision 0008](docs/coop/decisions/0008-routes-and-score.md)). Any player can earn a route or a warp. Boost and brake of **any** player change the level's speed. | Boost: [#194](https://github.com/Clodmony/starship-coop/issues/194). The rest is the original game's path handling plus the record. |
| Score | Hits by any player count for the team; medals keep the original check, so a player who is down at the clear costs a medal. The results and the pause screen also show each player's own hits, with names. | The team total: from the record. The per-player numbers: scripted ([#252](https://github.com/Clodmony/starship-coop/issues/252)). |
| Other players on your screen | Each other player is a ship with a shield bar and, over it, their name or the letter of their character. The tag of each ship stays inside the screen, off the top HUD, the radar and the other tags; a tag that would cover another moves up first. Camera, HUD and sound follow your own ship. | Scripted ([#257](https://github.com/Clodmony/starship-coop/issues/257), [#258](https://github.com/Clodmony/starship-coop/issues/258), [#332](https://github.com/Clodmony/starship-coop/issues/332), [#7](https://github.com/Clodmony/starship-coop/issues/7)); with three other ships nobody has looked at it on a screen. |
| The level intro | If the host's save has the level cleared, any player's Start skips it on every game; otherwise Start does nothing there. The host's save decides, not the joining player's. | Scripted ([#191](https://github.com/Clodmony/starship-coop/issues/191)). |
| Items | A laser, crate or wing repair works for the player who takes it. Gold rings, 1-ups and the kills that drop lasers count for the team. Each player keeps its own laser upgrade from level to level; a player that goes down comes back on a single laser, and a new game, the team's restart or a retry sets everyone back to one ([decision 0007](docs/coop/decisions/0007-lives-and-respawn.md), rule 14). Bombs are each player's own the same way: a player that joins or comes back has 3 (rule 15). | Scripted ([#201](https://github.com/Clodmony/starship-coop/issues/201), [#210](https://github.com/Clodmony/starship-coop/issues/210), [#380](https://github.com/Clodmony/starship-coop/issues/380), [#384](https://github.com/Clodmony/starship-coop/issues/384)). |
| The guided shot (lock-on) | Each player's lock-on mark shows on its own screen. A lock-on ends when its target comes close to the camera of the player that holds it or passes it, for every player as for Fox ([decision 0007](docs/coop/decisions/0007-lives-and-respawn.md), rule 16). | Scripted with two players on Corneria's rails and on Katina ([#379](https://github.com/Clodmony/starship-coop/issues/379), [#382](https://github.com/Clodmony/starship-coop/issues/382)); nobody has looked at it on a screen. In all-range a target that leaves the screen to the side stays locked, for every player (NOTES.md, 2026-11-18, #382). |
| Enemies' and bosses' aim | Aimed enemy shots go at the nearest flying human player, not always at Fox, and so do the bosses: Corneria's Granga, Sector Y's Shogun and robots, Meteo's Crusher rings and missiles, Zoness's Sarumarine, Aquas's Bacoon, Sector X's Spyborg, Solar's Vulkain, Titania's Goras, Macbeth's train (its end, bombs, beams, turrets and the blast of car 7), Bolse's laser cannons, Area 6's Gorgon, and Andross with the explosions of his escape. A parked or downed human's body is not a target. | Scripted, each with a scenario of its own, most also with three and four clients ([#193](https://github.com/Clodmony/starship-coop/issues/193), [#213](https://github.com/Clodmony/starship-coop/issues/213), [#329](https://github.com/Clodmony/starship-coop/issues/329), [#220](https://github.com/Clodmony/starship-coop/issues/220)); `other_bosses` runs the ten bosses named there (2026-12-19). |
| Vehicles | Each player gets the level's Landmaster (Titania, Macbeth) or Blue Marine (Aquas). | Observed in Macbeth with a second player in the campaign run. Titania and Aquas: scripted only, flown to level complete by test pilots. |
| Save | Every game plays on the host's progress, which the host sends once just before the level starts; each game keeps its own sound settings, and no game writes its real save during a session, the host's included ([decision 0009](docs/coop/decisions/0009-vehicles-cutscenes-save.md), item 8). **When the session ends, every player keeps the planet flags it earned** (played, clear, medal): each game adds them to its own save and writes it once, and the co-op window names the planets ([decision 0017](docs/coop/decisions/0017-what-a-session-earns.md), K2, [#373](https://github.com/Clodmony/starship-coop/issues/373)). Earned means new in the session's copy of the host's progress, or a planet event the game's save hooks note for the session's play (played, clear and medal from the map, Bolse and Area 6, and the Venom 1 and Venom 2 endings); so a planet the host had cleared before is earned by every player who plays it, and the host's other progress is not kept. Rankings are not kept, and a game that crashes or is killed in a session keeps nothing. | **Observed** for the shared progress: a Windows host and a Linux joining player went through Corneria, two maps, Sector Y and Aquas with different saves on the evening of 2026-11-10; scripted too (`map_saves`). **Scripted only** for what is kept, on one Linux PC (2026-11-17: `save_kept`, `save_merge_test.py`) and on one Windows PC with a Release build (2026-12-19: `save_kept_host_had`, `map_saves_host_full`); nobody has played it by hand. |
| Cutscenes and radio | Follow the host's timing; a player waits out a cutscene. A wingman a human flies has its radio lines kept and the calls for help dropped in all-range ([decision 0006](docs/coop/decisions/0006-human-flown-wingman.md)); a scene that would show that wingman goes to a free computer wingman, else to Katt or Bill ([decision 0012](docs/coop/decisions/0012-taken-wingman-scenes.md)). | From the records; scripted in part. |

### If something goes wrong

The session is built to cost as little as it can when a connection drops or the games stop agreeing. All of this is
**scripted on one Linux PC only**: nobody has cut a real connection between two PCs, and the rules of
[decision 0014](docs/coop/decisions/0014-the-session-survives.md) and
[decision 0016](docs/coop/decisions/0016-resume-and-repair.md) are Proposed, waiting for the owner.

- **A connection drops, or a player sends nothing for 10 seconds.** Every game stops where it is. The host's Co-op
  window says `Player 2 lost the connection. Waiting for it to come back (30 s).` The lost player's game comes back by
  itself. If it returns within 30 seconds, the level goes on where it stood (`Player 2 is back. The level goes on.`),
  on the map as in a level. If it does not, or its game cannot go on from where it was, the level starts again for
  everyone who is there, at the last checkpoint or from its start, with no life taken; with nobody else left the
  session ends and each game plays on alone.
- **The games stop agreeing (a desync).** Every game hashes its state each frame and the games compare. On a
  difference the Co-op window says `The games parted at frame N. Syncing them again at frame M.`, every game holds at
  that frame for a moment, the host's state is written over the others', and play goes on (`The games are in step
  again.`). If that cannot be done, the level starts again from the host's state (`The games parted. Starting the level
  again together.`). If the games part again at once after a level start, twice in a row, the session ends.
- **What to send back.** After a desync each game writes `coop-desync-<frame>-player<n>.txt` into its own folder, next
  to the co-op logs `coop-log-*`, which name the first value that differed. What to send:
  [docs/coop/TWO_PC_TEST.md](docs/coop/TWO_PC_TEST.md), "What to send back". The reports and logs can hold your user
  name in file paths: do not post them in a public issue unchecked.

### What a real run showed (observed)

On 2026-11-09 and 2026-11-10 two people played the whole campaign on two PCs, a Windows host and a Linux joining
player, over a direct connection with a VPN ([#2](https://github.com/Clodmony/starship-coop/issues/2)): Corneria, Meteo,
Fortuna, Solar, Macbeth, Area 6, Venom 2, Venom with Andross, Venom 2 again, then the ending, 66 minutes by the log.
The test build of that day had 0 desync lines, 0 errors and 0 warnings; ping median 33 ms, 95th percentile 52 ms,
worst 90 ms; the games waited for the other player 31 times, 8 seconds in all. Two earlier builds had parted on the way
(fixed since). Sessions on the evening of 2026-11-10 parted on the map and at the Aquas boss (both fixed since). That is
all anyone has played: the build this README comes with is more than 400 commits newer and has been flown by scripts
only.

### Known issues

**Not tried by anyone**

- This build, by hand, on two PCs. A real connection that drops. A desync repaired between a Windows and a Linux game.
  A Release build through a campaign. Three or four people. A session over Steam (two PCs, two Steam accounts).
- Windows and Linux: nobody has shown that two builds compute the same game beyond the one campaign run above
  ([decision 0010](docs/coop/decisions/0010-cross-platform-sessions.md)); the Windows Release check is open
  ([#145](https://github.com/Clodmony/starship-coop/issues/145)).
- The campaign run above did not go through Sector X, Sector Y, Sector Z, Katina, Bolse, Zoness, Titania, Aquas or
  Venom 1. Scripts fly all 17 levels with two clients, equal on every frame; people have not.

**From the open issues (from the code or the tracker, not re-played)**

- A level started with **Start at** carries no route. The scripts that start a level this way stop when its map comes
  up ([docs/coop/QA.md](docs/coop/QA.md), `campaign.py`), so the map after such a level is not covered.
- The Linux package needs Ubuntu 24.04's libraries; there is no macOS build
  ([WP-01](https://github.com/Clodmony/starship-coop/issues/1)).
- Local split screen (two players on one PC) starts a level from the Co-op window and goes on through the map into
  the next level with both players; **Stop split screen** or the title screen ends it
  ([WP-13](https://github.com/Clodmony/starship-coop/issues/11), [WP-15](https://github.com/Clodmony/starship-coop/issues/13)).
  With one gamepad, the Split tab's **One gamepad drives** choice picks player 1 or player 2 for it; the other player
  uses the keyboard and mouse. It is tested by scripts on Windows only and has not been played by hand.

No dates are promised for any of this.

### Follow-up features (2026-12-19)

- **Steam friends list (item 2):** the Steam tab lists Steam friends with their online state and whether they host a game or a public Open Net room, with **Refresh friends**, **Invite** and **Join**. **Public games** lists the open Steam Co-op lobbies and Open Net public rooms published on Steam, with the host's name, player count and version and **Join** and **Block** buttons on each row; the list updates itself while the tab stays open, **Refresh public games** asks again, **Friends only** hosts a friends-only lobby, and the Blocked players list unblocks a host. A Steam invite from a public Open Net host carries the Open Net server, port and room ID in Steam presence and lobby data, and the friend's game joins that public room through the handoff.
- **Saved Open Net friends and public rooms (item 6):** the Open Net tab has **Host public room** (no password; listed by the server), **Refresh public rooms** (lists the server's public rooms and marks saved friend names with `[FRIEND]`), one-click **Join** per listed room, **Join Open Net** by room ID as well as invite code, and a locally saved friend-name list (`gCoopOpenNetFriends`).
- **Voice controls (item 8):** Settings has **Push to talk (hold V)** (`gCoopVoicePushToTalk`), **Mute P1** to **P4** (`gCoopVoiceMute` bit mask) and **P1 volume** to **P4 volume** (`gCoopVoiceVolumeP1` to `gCoopVoiceVolumeP4`). The Co-op window player line shows `[SPEAKING]` and a level draws `P<n> SPEAKING` for players whose voice is heard now. Audio was not listened to.
- **Quick radio commands (item 11):** **Watch out!** joins the quick messages (D-pad Down). In a level, holding **Q** shows a small quick radio panel and keys **1** to **4** send Help!, Nice shot!, Thanks! and Watch out!; the messages show on the game screen like other chat lines.
- **Host balance choice (item 10):** the host's level-start controls have a **Balance** choice: **Original** keeps the game's own enemy health and medal hit targets; **Co-op balance** scales enemy and boss health (including enemy and boss parts spawned by an init function) and medal hit targets by 1.5x for 2 players, 2x for 3 and 2.5x for 4. The choice travels in the level start to every game (protocol version 16; state hash matches). The menu state is tested in `coop_menu_test`; the real window widgets were clicked by the test driver (`game_start_level`, `game_voice_settings`, `game_steam`, `game_chat`), but nobody looked at them on a screen here.

### Follow-up features (2026-12-20)

- **Saved profiles and remembered ship colors:** the Settings tab has four profile slots that save each local player's name, picture, ship scheme, accent, custom RGB and preferred wingman, and load them back later; ship colors are also remembered across starts without starting a level. A profile's preferred wingman (None, Falco, Slippy or Peppy) is asked for when joining a room if that wingman is free.
- **Custom colors and palettes:** each seat can pick the 8 preset colors or Custom with a full RGB color picker and sliders, and each accent can be Match, a preset or Custom RGB. A palette code (`STARSHIP-COLOR-1|primary|accent|RRGGBB|RRGGBB`) can be copied and imported; palette import applies the scheme, accent and both RGB values. Protocol version 24 sends 9 bytes for a client's choice (player, scheme, accent, primary RGB, accent RGB) and 32 bytes for the host's list, with schemes 0 to 8 and accents 0 to 9.
- **Readable room presets:** presets save the name, balance, shared lives, friendly-fire strength, max players, late join, ready check, mode, start level and lives count, and have readable share codes (`STARSHIP-ROOM-1|name|balance|shared|friendly|max|late|ready|mode|level|lives`) with Copy code and Import code. The Share panel renames, deletes and copies presets. The last room settings are restored at the next start.
- **Team preview, clash and lives/friendly fire:** the window lists every player's ship preview, name, hero and color; a color clash names the players, and **Unused color** picks a preset no one else uses. The host can set a life count from 1 to 9 and friendly-fire strength Off, Half damage or Full damage; both travel in the level start (values 174 and 175; the level start has 187 values now).
- **Forced friendly-fire tests:** `menu_test.py --game --only game_friendly_fire` forces a real host laser shot onto the client's ship on rails, `game_friendly_fire_all_range` does the same in the all-range Training arena (Endless survival), and `game_friendly_fire_bomb` forces a real host bomb blast on Corneria. Each checks off, half and full strength with Original balance: shields drop by 0, 10 and 20 for the laser and 0, 40 and 80 for the bomb in both games with equal state hashes. All of these features are tested by scripts only; the RGB picker wheel was not dragged by hand, on-foot and 3-4 player friendly hits were not forced, and the visuals were not viewed on screen. Two PCs, Linux and hand-play remain open.

### Follow-up features (2026-12-21)

- **Open Net accounts (smallest version):** the **Account** box at the top of the **Open Net** tab signs in to a small
  Python + SQLite account server (`tools/coop/accounts_server.py`, in a package `accounts-server.py`), creates an
  account there, and syncs your profile (lobby name, picture, ship colors, preferred wingman) to it and back. Sign in,
  Create account, Sync profile to account and Sign out; a saved sign-in is checked on the next start and applies the
  account's profile. Rules in `src/port/coop/net/account.c`, HTTP with libcurl's multi interface in `account_http.cpp`
  (no thread, no freeze). Checked with `accounts_server_test.py` (93 checks), `account_test.py` (1,662 checks),
  `game_account` in `menu_test.py --game`, and on 2026-12-22 over HTTPS behind Caddy with a Linux virtual machine as
  the second PC (an account and profile from one computer to the other); a public CA certificate and the internet
  were not tried. See DESIGN.md §14. The dirty test zip on the Desktop is rebuilt with it: unzip it over your old `starship-coop-0186a9099dc7-dirty-windows-x64` folder (same folder name; it keeps your `sf64.o2r`). The build id is still `0186a9099dc7-dirty`, so every PC in the game needs the new zip; the old zip has no Open Net accounts.
- **In-game lobby:** the lobby now shows the room rules, each player's picture, an animated starfield, a slowly pulsing selected row and a larger ship preview. The footer shows one notice line (event line, else radio, else the build line with F1: UPDATES) and the newest chat or emote message. The host can change the Mode and Start level in the lobby with Left/Right or A. Start (pad A on the Start row, a click on the START row, or the window's Start button) begins a 3-2-1 countdown shown on every screen; any other row click or pad move cancels it. With the ready check on and at least one other player in the room, the countdown also begins by itself when every player is ready; a player who unreadies or leaves cancels it, and it starts again only after the room is not ready and becomes ready again. Clients with the ready check on get a Ready row and READY / NOT READY on their player line; keyboard B, Z and R (and X, LB and RB on an Xbox-style gamepad) send "Hi!", "Good luck!" and "Ready?", and the Co-op window's lobby help names these controls. The host's room info travels in `SESSION_ROOM` (0x001F, protocol version 25; display only; the level start still carries the rules). A layout check in `coop_lobby_rml_test` keeps every block inside the 320 x 240 screen. Checked in `coop_menu_test sim`, `coop_lobby_rml_test` and the menu game scenarios; the lobby was viewed in windowed Release games at 1024x768, and two PCs, Linux and hand-play remain open.
- **Webcam picture:** tick **Use webcam as my picture** on the Settings tab to use a live, left-right mirrored webcam picture as your player picture; pick the camera and the rate (1 to 10 pictures a second, default 4) and see a small live preview and a status line. It goes through the same avatar path as a picture file (display only, no protocol change) and shows in the lobby, the radio box, the team status and above the ship. A camera that fails to open or stops is not retried until the box is ticked off and on again or another device is picked. CVars: `gCoopWebcam`, `gCoopWebcamDevice`, `gCoopWebcamFps`. Windows capture uses Media Foundation; other systems answer with a short note. Checked with a fake-backend unit test (84 checks), a real-camera smoke test on one Windows PC (`webcam AC310`, 1920 x 1080, 8 to 9 pictures in 3 s) and a scripted two-game run where the client's view trace showed the host's live picture above the ship; the settings window on screen, two PCs, a second camera and Linux remain open.
- **Talking pictures:** a player's picture flips with a slightly squashed, moved copy while a radio line of that player is on screen or voice chat hears that player, as Fox's radio portrait moves when he talks: the normal picture for 2 frames, then the copy for 2 frames (15 flips a second at 60 frames a second). The copy squeezes the whole picture into its top 42 rows (its bottom row 6 pixels higher) and repeats the last row in the bottom 6 rows. It shows wherever the picture draws: the radio box, the tag over the ship, team status and the pause and level-clear hits list. The Settings tab (before you join a session) has a new checkbox, **Pictures move when players talk** (CVar `gCoopPictureTalk`, default 1), to keep the pictures still on your PC; display only, no protocol or hash change. Checked with a unit test (38 checks) and the scripted `game_picture_talk` run (two players with pictures, forced voice chat on both PCs, the checkbox unticked through the Settings tab, and Corneria's opening Fox radio line), 17 s; the motion viewed on screen, two PCs, a real microphone and Linux remain open. The dirty test zip on the Desktop is rebuilt with it: unzip it over your old `starship-coop-0186a9099dc7-dirty-windows-x64` folder (same folder name; it keeps your `sf64.o2r`). The build id is still `0186a9099dc7-dirty`, so every PC in the game needs the new zip; the old zip has no talking pictures.

### Synced ship picker: the game's own ships (2026-12-22)

Each local seat can pick one of the game's own ships in place of its Arwing: Arwing (the default), Wolfen, Upgraded
Wolfen, Venom Fighter 1, Venom Fighter 2, Attacker 1, Bill's ship, Katt's ship or Versus Arwing. Pick it in the Co-op
window's lobby section (**Ship model**, and **2nd player ship model** for a split-screen pair) or on the title lobby's
**Ship** row (that pad row sets the first local seat; with split screen on the title lobby it shows a **P1 Ship** row
and a **P2 Ship** row, one per local seat). Every player's ship model shows in the lobby player line, and the event
line names a change (for example `P1 CHANGED SHIP TO WOLFEN`). The choice travels in `SESSION_SHIP` (protocol
version 26: a 10-byte client choice and a 36-byte host list, ship model ids 0 to 8; display only, no state hash or
lockstep change), is saved in `gCoopShip1` and `gCoopShip2` and in player profiles as a ninth value (old 8-value
choices and profile lines load as the Arwing), and an account profile carries no ship model.

Ships on the lobby and team previews: the title lobby shows a small top-view picture of the chosen ship (a 13 x 9
pixel picture in the ship's own colors, built from the same placed triangles that `ship_swap.py` swaps in) in the
Ship row, and the Ship color row under it becomes one short plain line; the Arwing keeps its painted color picture
in the tall Ship color row and a plain Ship row. The Co-op window's Team preview shows the same picture beside every
player, and the window's player line and team preview text add the model name at the end (`Player 1 (you): Fox -
Gold - Wolfen`, `P2 Sam - Falco - Azure - Venom Fighter 2`); an Arwing line stays as before. The window also says
that a chosen ship uses its own textures, that a local ship mod changes only the Arwing and a chosen ship keeps the
game's own model, and that an account keeps name, picture, ship colors and wingman but not the ship model. A chosen
ship uses its own textures: the ship color and accent paint only the Arwing, and the hit flash, shadow, engine glow,
contrails and lasers still draw. Damage cues on a chosen ship follow the Arwing wings: red hit flash (same flash and
prim color setup as the wings), blue repair flash and a steady dark red tint while a wing is broken
(`CoopShipModel_DamageCue`). The picker changes player Arwings only: wingmen, team Arwings, the Landmaster and the
Blue Marine keep their own draws (ship colors still paint them). Custom ship models remain local mod files (next
section).

Checked with `coop_menu_test sim` (57 scenarios), `coop_lobby_rml_test` (including the preview picture rows and the
8-row split-screen lobby layout), `coop_session_test sim`, the real-game runs `game_ship_model` (four rounds, ids 1
to 8 drawn; the last run, after the audit fixes below, had equal hashes on 1795, 1722, 1722 and 1706 frames) and
`game_profiles_presets`, and `game_account`
(account note). The eight ships were viewed on screen in drawn windowed Corneria runs at 1024 x 768, one per model,
each at the player's spot in place of the Arwing and at a similar size; the lobby ship picture, the window Team
preview pictures, the model names and the window notes were viewed in a windowed host-and-client lobby. The damage
tints, the split-screen P2 Ship row in a live lobby and the account note were not viewed on screen (unit, trace and
layout tests only); two PCs, Linux and hand-play remain open. See DESIGN.md §16 and `docs/coop/QA.md`.

### Ship models: swap the Arwing for another ship (mods)

A mod is a small `.o2r` archive in a `mods` folder next to `Starship.exe`. The game loads every `.o2r` in that folder
after `sf64.o2r` and `starship.o2r`, and a file in a mod replaces the game file with the same name. A mod changes
only what you see on your PC: no protocol, state hash or save change, and every PC needs the mod itself. A local
ship mod changes only the Arwing draw: a ship chosen with the picker above keeps the game's own model, and the Co-op
window's ship section says so.

`tools/coop/ship_swap.py` builds one such mod, `mods/ship-swap.o2r`, that draws another ship in place of the player
Arwing (or, with `--slot`, the wingmen's ships, the Landmaster or the Blue Marine). It needs your `sf64.o2r` and
Python 3 (no build). From the game folder:

- `python tools/coop/ship_swap.py --list`: list the ships and say which ones your `sf64.o2r` has.
- `python tools/coop/ship_swap.py --ship NAME`: write `mods/ship-swap.o2r` next to the `sf64.o2r` it finds (`--o2r`
  and `--out` pick other files).
- `python tools/coop/ship_swap.py --model FILE`: use your own ship model in place of the Arwing (`--model-dl NAME`,
  `--scale` and `--offset X,Y,Z` adjust it). FILE is a model archive or folder in the mod format below, or a model
  file: `.obj`, `.gltf` or `.glb`, with PNG textures.
- `--slot NAME` (with `--model`): what the model takes the place of: `arwing` (default), `wingmen` (Bill's and
  Katt's ships), `landmaster` or `bluemarine`.
- `python tools/coop/ship_swap.py --model FILE --preview ship.png`: also write a PNG picture (left: side view, z
  right, y up; right: top view, z right, x down) of the placed model (blue) and the Arwing body box (green). It works
  with `--ship` too; with `--info` it draws the picture and still writes no mod.
- `python tools/coop/ship_swap.py --remove`: delete the mod.

Ships: `starwolf` (Star Wolf's standard Wolfen), `starwolf-upgraded`, `venom-fighter`, `venom-fighter2`, `attacker`
(Andross's ship), `bill`, `katt` and `versus-arwing`. Start the game or the level again after a change.

The tool copies the chosen ship's body display list under `ast_arwing/aAwBodyDL`, moves its vertex lists (scale and
offset turn the model into the Arwing's model space: +Z nose, +Y up), clears the display lists of the limbs that drew
the Arwing's wings and guns, and replaces the two damaged-wing lists with lists that draw nothing. The Arwing skeleton
keeps its animation and only the chosen ship's body shows: the shadow, the cockpit view, the wingmen, the Landmaster
and the Blue Marine stay as they are. Checked with `tools/coop/ship_swap_test.py` and in drawn Corneria runs.

**Your own model (`--model FILE`):** give your model in the mod format: an `.o2r`, `.otr` or `.zip` archive, or a
folder with one file per resource named by its game path (for example `myship/ship_dl`, `myship/ship_vtx`,
`myship/ship_tex`). The model is one F3DEX display list, in the game's binary resource format (as Torch writes it) or
as XML text (`<DisplayList Version="0"> ... </DisplayList>`, the game's custom asset form), built nose +Z, up +Y, x
right, with its vertex lists (binary, or XML text: `<Vertex Version="0"> ... </Vertex>`), plus the textures and light
sets the display list names (in the model or already in `sf64.o2r`). Use `--model-dl NAME` when the model has more than one display list, and `--scale`
(default 1.0) and `--offset X,Y,Z` (default 0,0,0) to place it, or `--auto-fit` to let the tool size and centre the
model where the Arwing body sits (width into 96, length into 133). `--info` prints the model's box, the placement and
every referenced resource (and says which ones are missing), and writes nothing. `--preview FILE` writes a PNG
picture of the placed model (blue) and the Arwing body box (green), from the side and from above at the same scale,
so you can check the placement without starting the game: the model's triangles are filled, or its vertices are dots
when it has no triangle commands. Example: `python tools/coop/ship_swap.py --model myship.o2r --auto-fit --preview
ship.png`.

**Model files (`.obj`, `.gltf`, `.glb`):** `--model` takes a Wavefront OBJ file (with `vt` texture coordinates,
`usemtl` and an `mtllib` MTL for `Kd` colour and `map_Kd` PNG), a glTF 2.0 `.gltf` file (its `.bin` and PNG pictures
next to it, or data URIs) or a `.glb` file (pictures inside the binary). The tool reads the triangles, UVs and vertex
colours, scales the longest side of the model to 100 game units, and writes one display list and its vertex lists
under `shipswap_model/*`. Each PNG becomes a texture the game uploads as RGBA32 pixels, bound with the F3DEX tile
commands; a group without a texture gets a white 4x4 texture. PNG pictures may be grey, RGB, grey and alpha, palette
or RGBA, 8 or 16 bit; their sides must be powers of two, from 1 to 1024. Example: `python tools/coop/ship_swap.py
--model ship.obj --auto-fit`.

**Other slots (`--slot`):** `--slot wingmen` puts the model on Bill's and Katt's ships, `--slot landmaster` on the
Landmaster (its cannon is removed), `--slot bluemarine` on the Blue Marine (its fins are removed). The enemy ship
slots are `venom-fighter`, `venom-fighter2`, `venom-fighter3`, `attacker`, `attacker2`, `attacker3`, `starwolf` and
`starwolf-upgraded`. The boss slots are `boss-crusher` (the Meteo Crusher, Meteo), `boss-katina-base` (the Katina
Frontline Base, Katina), `boss-fortuna-base` (the Fortuna Base, Fortuna) and `boss-bolse-base` (the Bolse Base,
Bolse). The default is `--slot arwing`. `--ship` is only for the Arwing slot; with another slot, the model's
coordinates are used as they are (no Arwing pose) and `--auto-fit` fits that slot's body box.

On an enemy ship or boss slot the model's display list takes the place of the slot's body list; the slot's other
lists are emptied to a marker and an end (`aKaFLBaseDestroyedDL` for the Katina base, `aFoBaseDL1` the core for the
Fortuna base, the six `D_BO_600BF30` pieces for the Bolse base). The box of an enemy ship is the ship's own vertex
box; the box of a boss is its size in the level. The Katina base body list `aKaFLBaseDL` is also the scenery list
`OBJ_SCENERY_KA_FLBASE` of Katina, so the model takes that place too. Bosses drawn by a skeleton (Granga, the Attack
Carrier, Shogun, Bacoon, Sarumarine, Mechbeth, Goras, Spyborg, Gorgon, Vulcain, Saucerer, Golemech and Andross) have
no slot. The Arwing, Landmaster, Blue Marine, enemy ship and boss slots were seen in drawn game runs; the wingmen
slot was checked on archives and in the unit test only.

Display lists the model calls are copied into the mod under `ast_arwing/shipswap_*` names, with the calls renamed.
Modelview matrix commands (push, load, multiply) and pops are applied to the vertices that follow and replaced by
no-ops, so the model's parts can be built in sub-lists with their own matrices. A matrix entry must be 16 floats (128
bytes with its header). An XML display list names its resources by file path (`LoadVertices`, `SetTextureImage`,
`CallDisplayList`, `Matrix Path="..."`): the tool looks each path up in the model archive first, then in `sf64.o2r`.
Such a list stays XML in the mod (its paths renamed, its `Matrix` elements removed, an `EndDisplayList` added when
missing), and its XML vertex lists are written as binary vertex lists. `LoadTextureBlock Path=` names a texture like
`SetTextureImage`; `LightColor` (light number 1 to 8, a number in `Col`) and the other elements the game's XML
reader knows stay as they are; an element it does not know is kept and the run prints a note; a model entry nothing
uses is named in a note. A binary display list must name resources by hash (not by file path). A branch display list
call, a projection matrix, a loop, a pop without a push, a segmented address (`>0x...`), a binary list naming a
resource by file path, a call to a list of `sf64.o2r` under a matrix and `CullDisplayList` are refused with one line.

The tool copies the model's display list under `ast_arwing/aAwBodyDL`, moves its vertex lists into the Arwing's model
space (with the display lists' matrices, then the inverse of the Arwing body pose, with your scale and offset), copies
the textures and light sets that are in the model under the model's own names, and hides the Arwing's own wings and
guns as for a built-in ship. With `--slot`, the list goes to that slot's draw entry instead (both wingmen entries get
a copy, each with its own marker), the Landmaster's cannon or the Blue Marine's fins are emptied, and the model's
vertices are used in the slot's own space.

## Current state

Last updated 2026-11-12. For the live list see the [open issues](https://github.com/Clodmony/starship-coop/issues) and
the [roadmap](docs/coop/ROADMAP.md).

**Two real games stay in step through all of Corneria on one PC, and two people have played the whole campaign on two
PCs.** On 2026-11-09 and 2026-11-10 a Windows host and a Linux joining player flew from Corneria to the ending with no
desync, on a test build that is `coop` plus the open pull requests below (observed, [#2](https://github.com/Clodmony/starship-coop/issues/2)).
That build is merged into `coop` (2026-11-11), which fixes the first Windows against Linux fault
([#186](https://github.com/Clodmony/starship-coop/issues/186)); the stacked pull requests it was made of are closed with a note.
Sessions on the evening of 2026-11-10 (a Windows host and a Linux joining player, up to three levels and two maps) found
and fixed two more faults: the map reading each PC's own save, and an Aquas eel reading its smoke position from outside an array. The first public release still waits for a Windows Release check
([#145](https://github.com/Clodmony/starship-coop/issues/145)) and for the open issues below.

**Added on 2026-11-11, tested by scripts on one Linux PC and not yet played by hand:** a lost player or a desync starts
the level again from the host's state instead of ending the session ([decision 0014](docs/coop/decisions/0014-the-session-survives.md)),
Fox is refilled in place for a life ([decision 0007](docs/coop/decisions/0007-lives-and-respawn.md), rule 12, on 16
levels), a player's name shows over the other ships ([#257](https://github.com/Clodmony/starship-coop/issues/257),
[#258](https://github.com/Clodmony/starship-coop/issues/258)), and the test pilot finishes all 17 levels with two clients,
equal on every frame, while Sector X's Spyborg and Titania's Goras go after the nearest human
([#220](https://github.com/Clodmony/starship-coop/issues/220)). A real connection drop and Windows are not tried. **Added on 2026-11-14, tested by scripts on one Linux PC:** the test pilots fly the campaign with three and four real clients ([#322](https://github.com/Clodmony/starship-coop/issues/322)): all 18 entries of the route with four, five levels with three, each once, equal on every frame; which levels, how many frames and what was not looked at (the picture, single rules with a third or fourth player) is in [docs/coop/QA.md](docs/coop/QA.md). The rules for a hit and an aim that have a scenario of their own (enemies' shots, Macbeth's bombs, beams, turrets and car blast, Sector Y's robots, the Granga's plasma, the explosions of Andross' escape) were then run with three and four clients and held for the third and the fourth player ([#329](https://github.com/Clodmony/starship-coop/issues/329)); what those runs could not show is in the same file.

**Added on 2026-11-12, tested by scripts on one Linux PC and not yet played by hand:** Macbeth's train end goes after the nearest tank, and its bomb fire and beams hurt every tank, not player 0 only ([#220](https://github.com/Clodmony/starship-coop/issues/220), [#272](https://github.com/Clodmony/starship-coop/issues/272)); Sector Y's robots spread their shots around the human they aim at ([#273](https://github.com/Clodmony/starship-coop/issues/273)); the level clear screen waits for every human's A (30 s at most) ([#252](https://github.com/Clodmony/starship-coop/issues/252)); a restarted session is tested beyond Corneria (the map, the levels' own checkpoints, four players) ([#267](https://github.com/Clodmony/starship-coop/issues/267)); five stray reads and one write that a sanitizer sweep of every campaign level found are fixed ([#262](https://github.com/Clodmony/starship-coop/issues/262)). The test pilots now fly Andross' escape and the campaign runs Venom 2 through the brain and the escape to the ending, equal on every frame ([#275](https://github.com/Clodmony/starship-coop/issues/275)). **Added on 2026-11-13, tested by scripts on one Linux PC:** the explosions of Andross' escape hit every human, not player 0 only: a second player caught in one goes down and comes back beside player 0 for a life of the pool; the exit stays player 0's ([#282](https://github.com/Clodmony/starship-coop/issues/282)).

**Added on 2026-11-13, tested by scripts on one Linux PC and not yet played by hand:** in Macbeth a train car's turret shots and the blast of train car 7 hurt every tank, not player 0 only ([#280](https://github.com/Clodmony/starship-coop/issues/280)); Sector Y's robots turn head and gun to the human they shoot at, and the Granga's plasma spread stays around the human it aims at ([#281](https://github.com/Clodmony/starship-coop/issues/281)).

**Added on 2026-11-17, tested by scripts on one Linux PC and not yet played by hand:** when a session ends, every player keeps the planet flags it earned (played, clear, medal) in their own save, and the co-op window names the planets ([decision 0017](docs/coop/decisions/0017-what-a-session-earns.md), [#373](https://github.com/Clodmony/starship-coop/issues/373)). A planet the host had cleared before is earned by nobody, which is open for the owner; rankings are not kept. **Also on 2026-12-17, tested by scripts on one Windows PC with a Release build:** a level start sets the shared pool even when the host flew alone before hosting ([#343](https://github.com/Clodmony/starship-coop/issues/343)); in Macbeth a tank's bump moves only that tank back along the track ([#346](https://github.com/Clodmony/starship-coop/issues/346)); Bolse's laser cannons aim at the nearest flying human or wingman and skip a parked human's body ([#220](https://github.com/Clodmony/starship-coop/issues/220)); with three other ships the tags stay inside the screen, off the HUD, the radar and each other ([#7](https://github.com/Clodmony/starship-coop/issues/7)). Nobody has looked at the picture of those tags on a screen.

**Also on 2026-12-19, tested by scripts on one Windows PC with a Release build:** the in-game lobby shows a small Arwing
in the player's chosen ship color beside the color name; the Settings tab has a microphone picker and a radio voice
filter for proximity chat; a planet the host had already cleared still counts as earned when players play it in a
session; and the ten bosses of `other_bosses` aim at the nearest flying human. Nobody has looked at the lobby preview or
the new Settings widgets on a screen, and nobody has listened to the radio voice filter by hand.

**Also on 2026-12-17, tested by scripts on one Windows PC with a Release build and pictures of the screen looked at:** local split screen for two players on one PC ([WP-13](https://github.com/Clodmony/starship-coop/issues/11), [WP-15](https://github.com/Clodmony/starship-coop/issues/13)): two stacked views, a HUD in each, the other player's name tag and shield bar, pause once over both views, and Stop back to the title. It starts one level at a time from the Co-op window; a session and split screen do not run together. A scripted split campaign run: Sector Z ends by itself, the map follows, Bolse keeps both players and two views, Stop split screen goes to the title and the title menus start Corneria with one player and one view. Not checked: a person at real pads, a real gamepad on port 1, and Linux.

### What works

Everything here is tested by scripts, on Linux; determinism also on Windows (Release and Debug). Two PCs (Windows host, Linux client) have played by hand since 2026-11-08: the first runs parted in Corneria (fixed), the campaign run of 2026-11-09 did not part.

| Area | State |
|---|---|
| Players | Up to 4 players, started from the co-op menu; with 3 and 4 tested by scripts only (the campaign's levels once each with four test pilots, #322), not played by hand. Up to 4 Arwings fly Corneria on rails and in all-range. Titania and Macbeth with a Landmaster per player, Aquas with a Blue Marine per player; all three run by test pilots to level complete, bosses included (one PC) |
| Input | Each player has their own input source: a controller, a replay or the network |
| View | Camera, HUD and sound follow your own player, and the other player is an Arwing with a shield bar |
| Network | UDP transport with its own reliability, session handshake that refuses a different build, ROM or game setting and warns about a different platform, character choice |
| Menu | Co-op menu with host, join, characters, status and ping, and starting a level for everyone together |
| Customization | Colors on tags, HUD bars, team health, status names, radio names and player lines; two-color Arwing, Landmaster and Blue Marine with 8 presets, Custom RGB, a full color picker and shareable palette codes; one of the game's 9 own ships per player in place of the Arwing (protocol version 26, display only); four saved player profiles (names, pictures, ship colors, ship model, preferred wingman) and remembered ship colors; four saved room presets with readable share codes, copy, rename, delete and last room restore; full team preview, color-clash warning and Unused color helper; shared or separate lives with a life count 1 to 9 and friendly-fire strength (off, half, full); name tag and team health display scaling (50 to 150 percent); stacked or side-by-side split-screen layout with view swap. Tested by scripts and viewed in windowed screenshots of the lobby and eight solo Corneria runs, not played by hand; the damage tints and split pair lobby were not viewed on screen |
| Steam relay | In the Co-op window: Host on Steam, Join with Steam name (or a 17-digit Steam ID in the same field), your Steam name shown (Steam ID when Steam has none) and Copy Steam ID, Invite friends (Steam's invite window), Join game from the Steam friends list, Steam friend names in the Steam section and join lines, a public Steam lobby while hosting with lobby data (player count, game version, the host's Steam name) and rich presence so Steam friends see the player count and game version, the game's own Steam app ID or the `gCoopSteamAppId` setting (`CVars` in `starship.cfg.json`), clear lines when Steam is not running or its library is missing, and the Public games list in the Steam tab (open Steam Co-op lobbies and Open Net public rooms published on Steam, with the host's name, player count and version, each with Join and Block, Refresh public games, a friends-only host choice, live updates of the list and a blocked players list). On by default with networking (`USE_STEAM_RELAY`). Tested with a fake Steam backend in the menu tests, in the real window without the library, and in the real window with a real library on one PC (Steam name shown, Host on Steam, copy buttons, Invite friends clicked, own ID refused); the real backend opens, overlaps, creates a lobby, calls the invite window, sets the rich presence and lobby data, finds the host's public lobby by Steam name and joins it on real Steam, and lists the public games (a Steam Co-op lobby and an Open Net room, a live update through the watch, a full lobby left out by the watch, a friends-only lobby left out) on real Steam; the two-PC run over Steam is open |
| Determinism | Two runs of one build match on every frame through all of Corneria, and Release, Debug and frame rates from 30 to 360 match too. Two clients that draw different cameras, booted at different times and render different audio sample counts match on 15 Arwing levels (the first 80 seconds of each) |
| Lockstep | [Decision 0002](docs/coop/decisions/0002-sync-model.md) is built: inputs go over the network, every frame waits for every player, any player can pause, and a lost player or a desync starts the level again for the others ([decision 0014](docs/coop/decisions/0014-the-session-survives.md)); the session ends only when nobody is left or the games part twice in a row |
| Desync check | Every client hashes its state on every frame and the clients compare. A desync names its frame, level, players and regions in the game, each game writes a report into its own folder, and the level starts again from the host's state (a second desync right after ends the session). A tool compares two reports and names the first value that differs |
| Co-op log | Every game writes a log of the session into its own folder (session, transport, lockstep, desync check, game state, a state line per player each second, the game's own warnings) and streams it to the other players, so every folder holds every player's log, with the home folder and user name taken out. `python tools/coop/coop_log.py merge` makes one timeline of them |
| Tests | One command runs everything (`python tools/coop/test_all.py`): replays, a state hash per frame, deliberate-break tests, and uncapped, silent test games that can skip the drawing and start straight in a level. See [tools/coop](tools/coop/README.md) |

### In progress

Nothing waits in a pull request (the work of 2026-11-12 above is in `coop` with the combined test build 6, which nobody has played by hand). The next step is the same two-PC campaign again on the build that is on `coop` now: see [TWO_PC_TEST.md](docs/coop/TWO_PC_TEST.md). The player-facing text above was written for the test build and has had only the corrections this merge needs; a full pass is still open ([WP-31](https://github.com/Clodmony/starship-coop/issues/27)).

### What is open

| What | Where |
|---|---|
| What a session does after a desync or a lost player: the level starts again from the host's state, proven with real games on one PC only; the text of the rules waits for the owner | [decision 0014](docs/coop/decisions/0014-the-session-survives.md), [WP-23](https://github.com/Clodmony/starship-coop/issues/21) |
| A run on two PCs | [#2](https://github.com/Clodmony/starship-coop/issues/2): needed before a first public release. Windows Release matches itself, Debug and every rate ([#145](https://github.com/Clodmony/starship-coop/issues/145)); Windows against Linux parted at frame 22 on the first try ([#186](https://github.com/Clodmony/starship-coop/issues/186), [#187](https://github.com/Clodmony/starship-coop/issues/187)) |
| Real Steam test | [WP-26](https://github.com/Clodmony/starship-coop/issues/24): needs two PCs and two Steam accounts |
| Lag and loss testing | [WP-27](https://github.com/Clodmony/starship-coop/issues/25) |
| Game rules: lives, respawn, routes, score | Decisions [0006](docs/coop/decisions/0006-human-flown-wingman.md), [0007](docs/coop/decisions/0007-lives-and-respawn.md) [0008](docs/coop/decisions/0008-routes-and-score.md) and [0012](docs/coop/decisions/0012-taken-wingman-scenes.md) are Accepted, [0009](docs/coop/decisions/0009-vehicles-cutscenes-save.md) is Proposed (item 6, vehicles, is Accepted), then [WP-16](https://github.com/Clodmony/starship-coop/issues/14) and [WP-17](https://github.com/Clodmony/starship-coop/issues/15) |
| Other levels, bosses and cutscenes | [WP-19](https://github.com/Clodmony/starship-coop/issues/17), [#136](https://github.com/Clodmony/starship-coop/issues/136) |
| macOS build | [WP-01](https://github.com/Clodmony/starship-coop/issues/1) |
| Local split screen | Built ([WP-13](https://github.com/Clodmony/starship-coop/issues/11), [WP-15](https://github.com/Clodmony/starship-coop/issues/13)): two players on one PC, two stacked views with a HUD each, a campaign route from the Co-op window through the map into the next level; with one gamepad, the Split tab picks player 1 or player 2 for it and the other player uses the keyboard and mouse. Tested by scripts on Windows only, not played by hand; what ran is in [QA.md](docs/coop/QA.md) |
| A published downloadable build, the full campaign run with scripts, and the rest of the player docs | [WP-31](https://github.com/Clodmony/starship-coop/issues/27) (the "How to play" section above is written; the release and update path is built and `v0.1.0-coop-alpha2` is published on the fork's Releases page), [WP-32](https://github.com/Clodmony/starship-coop/issues/28) |

## Goal

| | Planned |
|---|---|
| Players | 2 (later up to 4, the number versus mode already supports) |
| Modes | Online: each player on their own PC. Local split screen comes later |
| What is shared | The whole level: enemies, bosses, items, wingmen, route choices, the story |
| Save | The host's progress goes to every game once at the start; no game writes a real save in a session |

This is the plan, not the current state. The open design questions are in [docs/coop/DESIGN.md](docs/coop/DESIGN.md). The sync model is
deterministic lockstep, see [decision 0002](docs/coop/decisions/0002-sync-model.md).

## Building

Same as upstream Starship, see [docs/BUILDING.md](docs/BUILDING.md). Clone with submodules:

```sh
git clone --recursive https://github.com/Clodmony/starship-coop.git
# or, after a plain clone:
git submodule update --init --recursive
```

The co-op code builds as part of the normal Starship build; there is no separate project.

## Contributing

Many people (and their coding agents) work on this at the same time, so the workflow matters:

1. Read [CONTRIBUTING.md](CONTRIBUTING.md). Agents start at [AGENTS.md](AGENTS.md).
2. Pick an open work package from the [roadmap](docs/coop/ROADMAP.md) or the issue tracker and claim it on its issue.
3. One issue per branch (`issue/<issue>-<slug>`, from `coop`), one branch per pull request, draft first. `coop` is
   the default branch with all co-op work; `main` mirrors upstream Starship unchanged.

Design documents live in [docs/coop/](docs/coop/):

| Document | What it holds |
|---|---|
| [DESIGN.md](docs/coop/DESIGN.md) | Architecture, what the decomp tells us, open questions, where code goes |
| [ROADMAP.md](docs/coop/ROADMAP.md) | Milestones and work packages (one GitHub issue each) |
| [PROTOCOL.md](docs/coop/PROTOCOL.md) | Wire protocol rules and the message-id registry |
| [QA.md](docs/coop/QA.md) | QA levels, test harness plan, how to report results |
| [NOTES.md](docs/coop/NOTES.md) | Shared lab notebook: findings with sources |
| [decisions/](docs/coop/decisions/) | Architecture decision records |
| [MAINTAINING.md](docs/coop/MAINTAINING.md) | Upstream sync, GitHub settings, releases |

## Credits

- [Starship](https://github.com/HarbourMasters/Starship) by the HarbourMasters team (lead developers SonicDcer and
  Lywx) and its contributors: the PC port this project is built on. The upstream README is at
  [HarbourMasters/Starship](https://github.com/HarbourMasters/Starship#readme).
- The [Star Fox 64 decompilation](https://github.com/sonicdcer/sf64) and its contributors.
- [libultraship](https://github.com/Kenix3/libultraship) and [Torch](https://github.com/HarbourMasters/Torch).
- [Co-op Anything](https://github.com/cranebeaker/coop-anything): the playbook and agent workflow this project
  follows (MIT, see [LICENSES/coop-anything-MIT.txt](LICENSES/coop-anything-MIT.txt)).

## License

Code in this repository is released under CC0 1.0, the same as upstream Starship ([LICENSE.md](LICENSE.md)), so co-op
fixes can flow back upstream. Star Fox 64 is a trademark of Nintendo; this project is not affiliated with Nintendo.
Please don't ask for or share ROMs.
