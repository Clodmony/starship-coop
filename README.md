# Starship Co-op

**Star Fox 64 campaign co-op for [Starship](https://github.com/HarbourMasters/Starship), the native PC port of the
Star Fox 64 decompilation.** Fly the Lylat System online with friends, each player in their own Arwing on their own
PC.

> **Status: pre-alpha.** There is no downloadable build yet: two people have played the whole campaign on two PCs
> with a build made from source, see [How to play](#how-to-play). This repository is the shared workspace where the
> co-op layer is being built. See the [roadmap](docs/coop/ROADMAP.md) for what is planned and what is being worked on.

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
- **The same build on every PC.** There is **no published download yet**: the repository has no release
  ([Releases](https://github.com/Clodmony/starship-coop/releases) is empty). The release workflow, the release notes and
  the updater are built and tested without a release; they have not run on GitHub
  ([#358](https://github.com/Clodmony/starship-coop/issues/358), [docs/coop/MAINTAINING.md](docs/coop/MAINTAINING.md),
  "Releases"); GitHub CI has been off since 2026-11-07. Until a release exists each player builds the same commit from
  source, `python tools/coop/build.py --config Release --assets` (steps and gotchas in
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
  on by default with networking: on the **Steam** tab the host clicks **Host on Steam**, **Copy Steam ID** copies its Steam ID (the window
  shows your Steam name) and **Copy invite** copies a ready message with both, and the other player types that ID in
  **Host's Steam ID** and clicks **Join with Steam ID**; the connecting line names the host by Steam name when Steam
  has one. Steam friends do not need the ID: **Invite friends** opens Steam's invite window, and a friend who plays
  sees **Join game** in the Steam friends list. While a Steam session is open, friends see the session in their Steam
  friends list with the player count and the game version (for example `Hosting on Steam, 1 of 4 players -
  v0.2.0-a2`), and the game's Steam lobby carries the same player count and version. The game need not be running first: Steam starts it with the lobby's
  ID (`+connect_lobby`), and it joins the lobby when it starts. A game that is already running asks Steam when it
  starts, so the Co-op window comes up by itself when a friend asks to play. It needs Steam running and logged in on
  both PCs, and a 64-bit Steam library next to `Starship.exe` (`steam_api64.dll` on Windows, `libsteam_api.so` on
  Linux; copy it from a Steam game that has a current Steamworks library, or from the Steamworks SDK): the game loads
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

When a release is published on the [Releases page](https://github.com/Clodmony/starship-coop/releases), download the package
for your system and unpack it in a folder:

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
   your character's face in the hits list. **Voice chat** (optional, on the same tab): tick **Voice chat (proximity)**,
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

**In the game (co-op lobby):** while a session is open and no level has started, the title screen shows a waiting room
drawn by the game itself (`src/port/coop/ui/lobby.c`, `lobby_game.c`, `lobby_rml.cpp`) in a Star Fox-like navy and gold
frame. It lists every player with name, character, ship color and ping, offers the wingmen to a client, **Ship color**
to everyone (8 presets: Standard, Crimson, Gold, Emerald, Azure, Violet, Teal, Rose), **Start the level** to the host
when every player has a character, and **Leave the session** to everyone. Up and Down (D-pad, stick or arrow keys)
moves, Left and Right on the **Ship color** row change the preset (A also moves to the next one), A chooses, and Start
on the host starts the level when it can. The Co-op window still does the rest: host, join, name, picture and settings;
the lobby reads the local player's pad while the Co-op window is closed or not being navigated. In a level, the blue
parts of each Arwing take the owner's ship color on every screen (Standard is the original blue); this is display only
and changes no game state. A host who wants to go through the game's own menus to the map does so before hosting; with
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
player's color. Tab, the arrow keys and Enter move through the window, and a gamepad can use the D-pad and A too.
In a level, while the Co-op window is open, gamepad input does not reach the game (so D-pad and A on a quick message
cannot also steer and fire); close the window to fly with a gamepad. While the window takes keys or a gamepad, or a
text field is active, all game input is blocked. The lobby's own pad picks still work while the window is open and not
being navigated.
In a level with the Co-op window closed, one press on the gamepad's D-pad sends a quick message: **Left** is
**Help!**, **Up** is **Nice shot!** and **Right** is **Thanks!**. The message goes to every player and shows on the
level's screen like the other chat lines.
While a level runs, the game also draws the last two messages on its screen for 10 seconds each, with the
speaker's name in the player's color; nobody has to open the Co-op window to read them (`src/port/coop/chat/`,
`ui/chat_game.c`). It is display only: it changes nothing in the game or the desync check. Scripted with two real games
(`game_chat` in `tools/coop/menu_test.py`, `chat` in `coop_menu_test`); see docs/coop/QA.md.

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
as player 2 (`BOT`, Falco), you click **Start the level**. In a level the test pilot flies it; in menus, on the map and
in cutscenes it presses nothing. Run the bot from the same build as your game; if your game's settings differ from a fresh
config, the handshake refuses the bot and names the setting: pass `--settings-from <the starship.cfg.json your game
uses>` (read only). The pilot knows Corneria best and does not beat every boss. See `tools/coop/README.md` (#370).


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
  ([WP-13](https://github.com/Clodmony/starship-coop/issues/11), [WP-15](https://github.com/Clodmony/starship-coop/issues/13));
  it is tested by scripts on Windows only and has not been played by hand.

No dates are promised for any of this.

### Follow-up features (2026-12-19)

- **Steam friends list (item 2):** the Steam tab lists Steam friends with their online state and whether they host a game or a public Open Net room, with **Refresh friends**, **Invite** and **Join**. A Steam invite from a public Open Net host carries the Open Net server, port and room ID in Steam presence and lobby data, and the friend's game joins that public room through the handoff.
- **Saved Open Net friends and public rooms (item 6):** the Open Net tab has **Host public room** (no password; listed by the server), **Refresh public rooms** (lists the server's public rooms and marks saved friend names with `[FRIEND]`), one-click **Join** per listed room, **Join Open Net** by room ID as well as invite code, and a locally saved friend-name list (`gCoopOpenNetFriends`).
- **Voice controls (item 8):** Settings has **Push to talk (hold V)** (`gCoopVoicePushToTalk`), **Mute P1** to **P4** (`gCoopVoiceMute` bit mask) and **P1 volume** to **P4 volume** (`gCoopVoiceVolumeP1` to `gCoopVoiceVolumeP4`). The Co-op window player line shows `[SPEAKING]` and a level draws `P<n> SPEAKING` for players whose voice is heard now. Audio was not listened to.
- **Quick radio commands (item 11):** **Watch out!** joins the quick messages (D-pad Down). In a level, holding **Q** shows a small quick radio panel and keys **1** to **4** send Help!, Nice shot!, Thanks! and Watch out!; the messages show on the game screen like other chat lines.
- **Host balance choice (item 10):** the host's level-start controls have a **Balance** choice: **Original** keeps the game's own enemy health and medal hit targets; **Co-op balance** scales enemy and boss health (including enemy and boss parts spawned by an init function) and medal hit targets by 1.5x for 2 players, 2x for 3 and 2.5x for 4. The choice travels in the level start to every game (protocol version 16; state hash matches). The menu state is tested in `coop_menu_test`; the real window widgets were clicked by the test driver (`game_start_level`, `game_voice_settings`, `game_steam`, `game_chat`), but nobody looked at them on a screen here.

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
| Steam relay | In the Co-op window: Host on Steam, Join with Steam ID, your Steam name shown (Steam ID when Steam has none) and Copy Steam ID, Invite friends (Steam's invite window), Join game from the Steam friends list, Steam friend names in the Steam section and join lines, a friends-only Steam lobby while hosting with lobby data (player count, game version) and rich presence so Steam friends see the player count and game version, the game's own Steam app ID or the `gCoopSteamAppId` setting (`CVars` in `starship.cfg.json`), and clear lines when Steam is not running or its library is missing. On by default with networking (`USE_STEAM_RELAY`). Tested with a fake Steam backend in the menu tests, in the real window without the library, and in the real window with a real library on one PC (Steam name shown, Host on Steam, copy buttons, Invite friends clicked, own ID refused); the real backend opens, overlaps, creates a lobby, calls the invite window and sets the rich presence and lobby data on real Steam; the two-PC run over Steam is open |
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
| Local split screen | Built ([WP-13](https://github.com/Clodmony/starship-coop/issues/11), [WP-15](https://github.com/Clodmony/starship-coop/issues/13)): two players on one PC, two stacked views with a HUD each, a campaign route from the Co-op window through the map into the next level. Tested by scripts on Windows only, not played by hand; what ran is in [QA.md](docs/coop/QA.md) |
| A published downloadable build, the full campaign run with scripts, and the rest of the player docs | [WP-31](https://github.com/Clodmony/starship-coop/issues/27) (the "How to play" section above is written; the release and update path is built but no release is published yet), [WP-32](https://github.com/Clodmony/starship-coop/issues/28) |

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
