# Design

Status: draft. Upstream base: HarbourMasters/Starship `3322643f` (2026-09-15). Everything under "Observed" was read
in this repo at that commit; line numbers drift with upstream syncs, so search for the symbol if a line is off.

## 1. What we are building

Two players (up to four: built in the game layer, tested with three and four only where
[QA.md](QA.md) lists it, #322) play the Star Fox 64 campaign together **online**: each player runs Starship on their
own PC and sees the level from their own Arwing. Every player sees the same level: the same enemies, bosses, items,
wingmen and route. The host's save holds the progress: a session plays on a copy of it on every PC, and no PC writes
its save during a session ([0009](decisions/0009-vehicles-cutscenes-save.md), item 8). When the session ends, every
PC adds the planet flags the session earned to its own save ([0017](decisions/0017-what-a-session-earns.md)).

Local split screen (two players on one PC) is built for two players (WP-13, WP-15): the same co-op player code, with
two stacked views on one PC, one level at a time from the Co-op window. It has run by script only; see QA.md.

## 2. What the decomp tells us

### Observed (with sources)

- **The engine already simulates several players, in versus mode.** `gPlayer` is a pointer to an array of `Player`
  (`src/engine/fox_context.c:373`). `Player_InitializeAll` clears `gCamCount * sizeof(Player)` bytes
  (`src/engine/fox_play.c`, `Player_InitializeAll`). `Player_InitVersus` sets up four players in a loop
  (`src/engine/fox_play.c`, `Player_InitVersus`).
- **Player count is tied to camera count.** Level init sets `gCamCount = 1`, and `gCamCount = 4` only when
  `gCurrentLevel == LEVEL_VERSUS` (`src/engine/fox_play.c`, around line 2931). The draw loop sets `gPlayerNum` to the
  player being drawn before `Display_Update()` (`src/engine/fox_game.c`, around line 289).
- **Many per-player arrays already have four slots:** `gLifeCount[4]` (`include/sf64context.h:228`), the button maps
  `gBoostButton[i]`, `gBrakeButton[i]`, `gShootButton[i]` for `i < 4` (`src/engine/fox_game.c`, `GSTATE_INIT`),
  `gControllerPress[]` indexed by `gPlayerNum` or `gMainController`.
- **Two level modes matter:** `LEVELMODE_ON_RAILS` and `LEVELMODE_ALL_RANGE` (`include/sf64player.h:62`).
- **On rails, path progress is one global fed by each player.** `Player_UpdatePath` copies the player's own `zPath`
  into `gPathProgress` (`src/engine/fox_play.c:3627`); object loading, dynamic-floor collision and object drawing use
  the global, ground scroll sums every player's speed (`gPathTexScroll`, `:3637`; Titania follows the last writer),
  and path turns and the x/y part of culling read `gPlayer[0]` only (`src/engine/fox_enmy.c:630`, `:2550-2591`,
  `:2694-2696`). Details in NOTES.md, 2026-11-05, WP-06.
- **Wingmen are separate from players.** `gTeamShields[6]` (`include/sf64context.h:23`) with ids starting at
  `TEAM_ID_FALCO` (`include/sf64player.h:18`); level init copies them from `gSavedTeamShields`
  (`src/engine/fox_play.c`, after the `gCamCount` lines).
- **World objects live in fixed arrays:** `gScenery[50]`, `gSprites[40]`, `gActors[60]`, `gBosses[4]`,
  `gEffects[100]`, `gItems[20]`, `gPlayerShots[16]` (`include/sf64context.h:232-238`).
- **Level memory is a bump allocator:** `Memory_Allocate` advances a pointer into `sMemoryBuffer`, `Memory_FreeAll`
  resets it (`src/sys/sys_memory.c`).
- **Randomness:** `Rand_ZeroOne` uses three seeds set by `Rand_Init()` from `osGetTime()` (`src/sys/sys_math.c`),
  called at boot (`src/engine/fox_game.c:58`). On Linux and Switch, `Rand_ZeroOne` re-runs `Rand_Init()` when a seed
  is 0 (a workaround marked `LTODO` in the code). That condition checks `sRandSeed2` twice and never `sRandSeed3`.
  What zeroed a seed on GCC builds was frame interpolation (NOTES.md, 2026-11-07, #141).
  In co-op that re-seed is off, as the clock would part the clients (#20). Each game frame also has one audio frame, and
  a frame held for input has none: audio frames on held frames parted the clients (NOTES.md, 2026-11-07, #20).
  A separate seeded generator exists: `Rand_SetSeed` / `Rand_ZeroOneSeeded`.
- **The port has an event system** for hooking game code without editing it: `DEFINE_EVENT` / `CALL_EVENT` in
  `src/port/hooks/impl/EventSystem.h`, events in `src/port/hooks/list/` (`GamePreUpdateEvent`,
  `PlayerPreUpdateEvent`, `PlayerPostUpdateEvent`, `ObjectInitEvent`, `ObjectDestroyEvent`, `ItemDropEvent`,
  `PlayerAction*Event`, HUD draw events).
- **Networking hook in the build:** `USE_NETWORKING` in `CMakeLists.txt` links SDL2_net and defines `USE_NETWORKING`.
  Upstream hard-sets it off; this fork turns it on for desktop builds (WP-20).
- **Render rate is separate from game rate:** the interpolation frame count is derived from `gInterpolationFPS` and
  `gVIsPerFrame` (`src/port/Engine.cpp`, `GetInterpolationFPS` and the function after it). It is local and may differ
  between clients: 30, 60, 120, 144 and 360 fps computed the same game (`hash_check.py rates`, Corneria, Linux Release).
- **Draw code is part of the simulation.** It frees objects, runs game logic and feeds boss AI, and two clients of one
  replay that drew different cameras split one frame after Corneria starts (NOTES.md, 2026-11-06, #96).

### Derived (reasoning, not yet tested)

- Running a second `Player` in the campaign starts with separating "number of players" from "number of cameras",
  because versus mode already updates and draws several players. On rails it also needs one shared path, owned by
  player 0 (NOTES.md, 2026-11-05, WP-06, and 2026-11-06, WP-12).
- Lockstep still holds with one camera per client, because in co-op every client runs all draw code and the camera
  drawn feeds nothing (`src/port/coop/game/view.h`). Shown on Corneria only; other levels are #129. That does not keep
  the simulation apart from rendering, as a stray write on the draw side did reach it: frame interpolation wrote below
  its own matrix stack, onto the RNG seeds of a GCC Release build (NOTES.md, 2026-11-07, #141). A hash on one PC only
  sees such a write when it lands on hashed memory.
- Because world state is in fixed arrays plus one bump-allocated buffer plus globals, a full state snapshot (for
  rollback or for a late join) is plausible in size. The arrays contain pointers, so a snapshot is only valid for the
  same build on the same platform.

### Unknown (each is a research task in the roadmap)

- Whether the simulation is deterministic across machines with the same build, and across OS and compilers. On one PC
  it was, in Corneria, on Windows with MSVC in Debug and on Linux with GCC in Debug and Release: same seeds and same
  inputs gave the same state ([decision 0002](decisions/0002-sync-model.md), table Measured).
- What else reads time or host state inside the simulation (audio timing, `osGetTime` callers, frame pacing).
- What breaks with two players on rails outside Corneria: only Corneria's rail section has been run with a second
  player (NOTES.md, 2026-11-06, WP-12).
- Which code assumes `gPlayer[0]` or a single player: cameras, HUD, radio, cutscenes, level-complete logic, warps.
- How the Landmaster (Titania, Macbeth) and Blue Marine (Aquas) levels handle extra players.
- Which port enhancements (CVars) change the simulation and must match between players. A first list from reading
  the code is in NOTES.md (WP-21) and in the handshake; nothing has tested it against state hashes yet.

## 3. Architecture (proposed)

```
src/port/coop/
  session/   lobby, peers, handshake: build id, ROM version, sim-affecting CVars must match; a platform difference
             only warns (decision 0010)
  net/       transport behind one interface: UDP on SDL2_net first (USE_NETWORKING, decision 0004), Steam relay
             (WP-26, USE_STEAM_RELAY, on by default with networking; the Co-op window hosts and joins over it)
  sync/      deterministic lockstep (decision 0002): input exchange, a state hash on every frame, the desync check
  game/      game glue: player count apart from camera count, player 2+ spawn, input routing, HUD, rules
  ui/        ImGui menu entries: host, join, relay, Steam, status (the menubar is in src/port/ui/ImguiUI.cpp)
  log/       the co-op log of a session, one file per player, streamed between the players (#172)
  test/      replay files, state hashing, harness hooks used by tools/coop/
```

- **Gate:** the co-op session being active (a CVar plus session state). With co-op off, the simulation must be
  unchanged from upstream.
- **Layers talk downward only:** `ui` and `session` use `sync`; `sync` uses `net` and `game`; `game` uses the
  decomp through hooks. Nothing in `src/engine/` includes headers from `net/` or `session/`.
- **Online first, one camera per client.** Each client simulates the level with several `Player` structs but renders
  one camera, following its own player. So the number of players must be separate from `gCamCount` (WP-10), and the
  camera, HUD and sound must follow the client's own player index, for example 0 on the host and 1 on the first
  client (WP-28). Code that hard-codes `gPlayer[0]` as "the player looking at the screen" is the main thing to find (WP-05).
- **Engine work does not wait for the network.** In one process, a second player driven by a replay file (WP-03,
  WP-14) exercises all of `game/` before the transport exists. The network then replaces the replay file as that
  player's input source (lockstep, decision 0002).
- **Two indexes per client:** who it is and what it shows are apart. `CoopPlayers_LocalIndex` is the player its
  controller steers; `CoopPlayers_ViewIndex` is the player its camera, HUD and sound follow: its own while that flies,
  player 0 while it is parked, before it joins, in a cut or after it went down (`src/port/coop/game/players.h`).
- Local split screen reuses the same player code and adds viewports (WP-13, WP-15): `CoopSplit_*`
  (`src/port/coop/game/split.h`) runs both players in one process with `gCamCount` still 1; each view follows its own
  player through `CoopPlayers_IsCurrentView`, and the HUD is drawn once per view with its state stepped once a frame.

## 4. Game rules to decide

Each needs a decision record before code depends on it. Proposals in brackets.

1. Who player 2 is: decided in [0005](decisions/0005-players-and-characters.md). Player 1 is always Fox; players 2-4
   each pick Falco, Peppy or Slippy; unpicked wingmen stay computer wingmen. What a human-flown wingman is, with its
   shields, radio, rail scenes and story events: [0006](decisions/0006-human-flown-wingman.md); who flies a scene that
   would show a human-flown wingman: [0012](decisions/0012-taken-wingman-scenes.md) (the next free computer wingman,
   else Katt, else Bill).
2. Lives: decided in [0007](decisions/0007-lives-and-respawn.md). One shared pool by default, 2 plus 1 per extra
   player; the run ends when the pool is 0 and the last player goes down. The host can set a life count from 1 to 9
   and separate lives per human (section 10).
3. A player goes down: decided in [0007](decisions/0007-lives-and-respawn.md). Players 2-4 return after 5 s for a
   life, at full shields; Fox is refilled on the spot for a life, one level at a time as each is proven (a level not
   yet open keeps the original restart). Fox down at pool 0 ends the run until a spike (#183) shows the lead role can
   pass to a survivor. A player's shot hurts another player in all-range. Each player's laser strength is its own
   and goes along from level to level; a player that joins or returns starts single, and a new game, the team's
   restart and a retry take everyone's (0007 rule 14, #380). The bomb count is each player's own the same way; a
   player that joins or returns has 3, and a new game, the restart and a retry give everyone 3 (0007 rule 15, #384).
   A lock-on is let go by the camera of the player that holds it, on the same frame in every game (0007 rule 16, #382).
4. Route choices and warps: decided in [0008](decisions/0008-routes-and-score.md). Any human player can earn a route or
   a warp. Player 0, the host, steers at a split from its own position and alone decides on the map (go on, change path;
   retry is the host's too, by 0007).
5. Hit count and medals: decided in [0008](decisions/0008-routes-and-score.md). A team total: a kill by any human scores
   as one by player 0 does, thresholds unchanged. A medal keeps the original check (all three wingman slots above 0 at
   the clear, plus the hits), so a human who is down at the clear costs it.
6. Landmaster and Blue Marine levels: decided in [0009](decisions/0009-vehicles-cutscenes-save.md), item 6. Every
   player gets the level's vehicle, on player 0's path; extra players stay parked in a level until it is proven (#16).
7. Cutscenes, radio and level intros: [host's timing; clients follow].
8. Save: decided in [0009](decisions/0009-vehicles-cutscenes-save.md), item 8. The host's progress is the session's
   save: the host sends it once at the session's level start, every game plays on a copy of it in memory with its own
   sound settings, no machine writes a real save during a session, and each reads its own back when the session
   ends. What a session earns: decided in [0017](decisions/0017-what-a-session-earns.md), K2. Every game then adds
   the planet flags the session's copy gained (played, clear, medal) plus the flags the save hooks noted for the
   session's play to its own save and writes it once; rankings and the ending-seen flag are not kept. A planet the
   host had cleared before is earned by every player who plays it (save hooks added 2026-12-19).

## 5. Sync model

Deterministic lockstep, [decision 0002](decisions/0002-sync-model.md), accepted on one-PC evidence. Every client runs
the whole simulation. Only inputs travel, plus a state hash per frame to detect desyncs, so all clients need the same
build, ROM and simulation CVars. A platform difference only warns
([decision 0010](decisions/0010-cross-platform-sessions.md)): nobody has compared two platforms, and the desync check is
what shows whether two compute the same game. Before a first public release: the two-machine run, and
`hash_check.py builds` and
`rates` on Windows Release (#145). A difference that cannot be found and removed reopens the choice through a new record.

## 6. Follow-up features (2026-12-19)

- **Balance choice (item 10).** The host selects Original or Co-op balance before a level start. The choice is the simulation value `gCoopBalance` in the level start values (`src/port/coop/game/balance.h`, value 172), so every game scales the same enemies, bosses and medal hit targets and the state hash matches. Co-op balance multiplies enemy and boss health (including enemy and boss parts an init function sets in `OBJ_INIT` slots, scaled once) and medal hit targets by `1 + 0.5 * (players - 1)` for 2 to 4 players (1.5x, 2x, 2.5x), rounded to nearest for health and up for medal hits. Original leaves all values unchanged. Not scaled in this pass: enemy shot damage/rate.
- **Voice controls and speaking markers (items 3, 8 and follow-ups 2 to 9).** Push-to-talk gates microphone capture on holding V or gamepad L3 (L_TRIG, alone without D-pad); open microphone is the default. The Co-op window or an active ImGui text field blocks ALL capture and radio input, and held keys need a release before they act again. Per-slot mute and volume, `gCoopVoicePrivate`, `gCoopVoicePrivateVolume` and the silence gate `gCoopVoiceGate` apply in playback or capture. Team and private received streams share one stream helper (jitter, radio filter, expiry, mix); the speaking threshold is peak 300 with a 400 ms hold. Team markers are green; private senders heard by the target get a distinct amber `P<n> RADIO -> YOU` line and an amber ship-tag speaker mark. Short local radio beeps sound on private talk open/close and private speech start/end. Markers and beeps are display only; no voice data enters the game state or state hash. The lobby shows `[SPEAKING]`, the game screen shows `P<n> SPEAKING`, and each speaking other player's ship tag draws a small speaker mark beside the name (`view.c`).
- **Private player-to-player radio (protocol version 22).** Works in a level and in the lobby. `T` cycles the local target through the other active players and OFF; holding `T` and pressing 1 to 4 picks a slot directly. Holding `G` talks privately. Gamepad: L3 alone is team talk; L3 + D-pad left/right selects the target, L3 + D-pad down turns it off, L3 + D-pad up holds private talk. `VOICE_PRIVATE` (0x0084, 168 bytes) carries target, sender, sequence, reserved 0 and 164 bytes of IMA ADPCM; `VOICE` uses the same ADPCM body (167 bytes). Host/client routing lives in the pure `voice_route.c` module (transport peers 0 to 2 on a host, peer 0 on a client is the host); the host validates the sender seat and target, sends one copy only to the target's client peer, and plays locally when it is the target. Clients accept private voice only from the host and only for their own seats. All radio input is ignored while the Co-op window is open or an ImGui text field is typing; a held key is not a fresh press. Team and private sequence counters are separate and continue across voice close and reopen. Private frames use separate stream state, full volume (no distance falloff) times `gCoopVoicePrivateVolume`, per-player volume/mute and the radio filter. The HUD and lobby radio line show the target's name and talk buttons, or `RADIO: OFF` for 2 seconds after a change. Target selection is local display state. Nothing enters the game state, state hash or lockstep.
- **Quick radio (item 11).** A fourth quick message `Watch out!` joins the existing three in list order, with D-pad Down. Holding Q in a level opens a small quick radio panel where keys 1 to 4 send the four messages. All quick messages use the existing reliable `CHAT` message.
- **Saved friends, public rooms and Steam handoff (items 2 and 6).** Saved friend names live in the local config CVar `gCoopOpenNetFriends` (display and `[FRIEND]` marking only). Open Net public rooms use the room kit's public room flag, join by room ID, and list by `SEARCH_ROOMS`; they have no password. While hosting a public Open Net room, the menu publishes the server, port and room in Steam rich presence and a public Steam lobby; a friend's Steam join request carries those lobby data keys and the menu hands them to the Open Net public-room join instead of a Steam transport. The Steam tab lists friends from the Steam backend with online and hosting state, and can invite or join one friend directly.

## 7. Follow-ups 2 to 7 (2026-12-19)

- **Late join (item 2).** A host accepts a new player after the level started when the session's `lateJoin` flag is on (default on in the menu, off in a bare session). The host gives the player the first free wingman, refuses when no wingman is free, starts the level again for the players already in it with recovery reason `LATE_JOIN` (5), and sends the new player `SESSION_SAVE` and `SESSION_LEVEL_START` with no `SESSION_RECOVER`. Host and client both have the option in the room window.
- **Room browser (item 3).** The Open Net tab lists joinable rooms in pages (`CoopNetOpenNet_SearchPage`, room list `start/total/fetched/more`), filters rooms that are full, and searches on a worker thread so the menu does not block. Previous and Next move through pages.
- **Room controls (item 4).** The host sets `maxPlayers` from 2 to 4 (default 4), closes and reopens the room to new players, and removes a player from the room. A closed room refuses `SESSION_HELLO` with refusal bit 11; a full room refuses with bit 12; `SESSION_REJOIN` still works. Removing a player sends `SESSION_REMOVE` (0x001D) and the client ends with `COOP_SESSION_END_REMOVED`.
- **Incoming damage balance (item 5).** `CoopBalance_Damage` and `CoopBalance_IncomingDamage` in `src/port/coop/game/balance.c` scale all damage the players receive in `Player_ApplyDamage` when Co-op balance is selected. Enemy fire timers are not scaled.
- **Target callout (item 6).** Quick radio key 5 sends `CALLOUT` (0x0083) with the sender's lock-on actor index. The host relays it, each client shows the mark for 8 seconds in the caller's chat color and the radio shows `Target called!`. A forged sender is dropped.
- **Lobby voice and push-to-talk (item 7).** Voice capture and mixing work in the lobby at full gain while no level is running; levels keep proximity gain. Push-to-talk is a rebindable CVar `gCoopVoicePushToTalkKey` (default `V`), and the settings page has a key picker.
- **Split-screen pair as one client (item 8).** A local split-screen pair joins an online session as one client. Each host peer owns one or two explicit seats (`Peer.seats[2]`, `Peer.seatCount`), given by the first free player slot(s) (and first two free wingmen on a late join); the host refuses a pair with `FULL` when fewer than two seats or wingmen are free. Protocol version 18 adds a pair flag to `SESSION_HELLO`, two seat bytes to `SESSION_WELCOME`, a slot byte to `SESSION_PICK`, and a second character to `SESSION_REJOIN`. Lockstep, input routing, players, split views, menu join/rejoin and level start carry the local seats; the menu shows a second character choice row for the pair.

## 8. Follow-ups 5 to 10 (2026-12-19)

- **Per-seat identity and voice (item 6).** `SESSION_NAME` and `SESSION_AVATAR` accept any slot the peer owns; each
  local seat has its own name and picture (`CoopSession_SetSeatName/SetSeatAvatar`, menu `name2`/`avatar2` and CVars
  `gCoopName2`/`gCoopPicture2`). `SESSION_SHIP` carries each local seat's own scheme (follow-up item 11 below). Voice
  validates a client's sender against any of its owned seats, and a speaking marker is mirrored to the seat's
  split-screen partner. The old single-seat APIs wrap local seat 0.
- **Local seat controls, rumble and hot-plug (item 5).** Rumble uses the local controller port that drives the player
  (`CoopPlayers_RumbleSlot`). Split pads are re-applied when the connected gamepad set changes (`CoopSplitPads_Refresh`
  called each `CoopSplit_Tick`), and the current pad assignment text (`CoopSplitPads_Status`) is shown in the menu.
- **Progress, ending and ranking (item 7).** The ending-seen byte (`padEE[0]`) is kept in the player's own save when the
  ending hook or the session's copy earns it. New co-op ranking rows go to a separate 10-row, 21-byte-per-row file
  `coop_ranking.dat` (magic `SFCRANK1`, version 1) in the app folder instead of the single-player save table; expert
  unlocks still use the normal medals K2 keeps. This supersedes the earlier sentence that rankings and the ending-seen
  flag are not kept.
- **Enemy fire balance (item 8).** Under co-op balance, enemy fire timers scale down by the player factor
  (`CoopBalance_FireTimer`: 1.5x, 2x, 2.5x for 2 to 4 players, rounded, at least 1 frame), and 3 or 4 players get extra
  enemy projectiles per shot (`CoopBalance_ExtraShots`: 1 for 3, 2 for 4). Timer scaling is applied at selected enemy
  shoot sites; scripted or animation-cue bursts get the extra density only.
- **Room flow (item 9).** `SESSION_READY` shares ready flags and split-pair partners; the host's ready check (on by
  default in the menu via `gCoopReadyCheck`, off in bare sessions and menu tests) blocks Start until every player is
  ready. The host sends the room state only when needed and validates a client's ready message against the seats it
  owns; a client validates the host's ready bit and matching partner map.   The menu adds Ready toggles, random pick
  for unpicked local seats (host: unpicked client seats), pair labels `Players X and Y (you)`, ready suffixes, and a
  `may be AFK` hint after 30 s not ready (15 s waited in a level).
- **In-game lobby interactions (protocol version 25).** The lobby on the title screen (`lobby.c`, `lobby_game.c`,
  `lobby_rml.cpp`) shows the room's rules (`#rules`, from the host's menu or the host's `SESSION_ROOM` with the mode and
  start level in front), each player's 10x10 picture (`pic-N`) sampled from the 48x48 session picture, an animated
  starfield, a slowly pulsing selected row (about 2 Hz) and a 2x ship preview (display only). The footer shows one notice line (the event
  line: joined, left, changed color, chose character, 4 s; else the private radio line; else the build line and
  `F1: UPDATES`) and the newest chat or emote message (`#chat`, 5 s, one line, longer text cut with `..`). Host rows
  add Mode and Start level (`CoopLobbyRoomApi`, registered by `menu_game.c`; Left and Right cycle, A moves to the next
  choice), and clients get a Ready row and `READY` / `NOT READY` in their player line when the host's ready check is
  on. On the host, Start (A on the Start row, the START row click or the window's Start button) begins a 3 s countdown;
  its seconds go to clients in `SESSION_ROOM` and show as `STARTING IN N...`; any other row click or pad move cancels
  it, and a client that joins during a countdown gets 0 (no countdown shown). With the ready check on and at least one
  other player in the room, the countdown also begins by itself when every player is ready (the Start row is then
  enabled): `CoopLobby_AutoStart` allows one auto countdown per all-ready state, a player who unreadies or leaves
  during that countdown cancels it (it stays off until the room is no longer ready and becomes ready again), and a
  manual start counts as that one countdown for the same state. The window's Start button during an automatic
  countdown keeps that countdown as it is: its timer is not restarted and it still cancels when a player unreadies or
  leaves; a cancel by a pad move, A on another row or a row click keeps it off for the same all-ready state. `CoopLobbyGame_Tick` publishes the room
  info; the view fill has no side effects. B, Z and R (an Xbox-style pad's X, LB and RB; keyboard Z and R too, by
  default) send "Hi!", "Good luck!" and "Ready?" through the existing `CHAT` message in the lobby, and the keyboard
  letter B sends "Hi!" as well (the default keyboard map puts the pad's B on C, so the lobby reads that letter
  itself while the Co-op window is closed); the footer controls name only the pad keys, and the Co-op window shows
  the emote controls in its lobby help (`lobby-emotes`). The lobby fits the 320x240 screen in the
  worst case (four players, three lines of rules, every row, a two-line message, every footer line), checked by
  `coop_lobby_rml_test`: host rules take two lines, client rules (mode and level in front) up to three, a client's
  three character picks share one row, hint and message share two lines (a longer message hides the hint), and the
  footer notice line shows the event line, else radio, else build. `SESSION_ROOM` (0x001F) is display only.
- **Per-seat ship colors (item 11, protocol version 20).** Each local seat has its own scheme (`ownShip[2]`,
  `sentShip[2]`, `CoopSession_SetSeatShip`, menu `shipScheme2` and `CoopMenu_SetSeatShip`). `SESSION_SHIP` sends one
  changed seat per poll; the host updates only that slot.
- **Session record, replay and spectator (item 10).** With CVar `gCoopRecord` on, the lockstep game writes one
  `coop-record-<ticks>-player<N>.sfcrec` file per session in the app folder: a 16-byte little-endian header
  (`SF64REC1`, version 1, self seat, local seat mask), level-start records (level, phase, run, roster, all 187
  level-start values and the host's save copy) and per-frame inputs for every present player keyed by run and frame.
  A reader can replay a record offline through `CoopLockstep` with delay 0 and no sockets; this is the spectator path.

## 9. Follow-ups 1, 2, 4, 5, 6 and 11 (2026-12-19)

- **Live spectator (item 1).** `CoopSession_JoinSpectator` sets HELLO flag bit 1. The host keeps a peer with
  `spectator = true`, `seatCount = 0`, no roster or wingman use, and `Host_JoinedCount` does not count it. The client's
  welcome is `0, 0`; `CoopSession_IsSpectator`/`PeerIsSpectator` expose the role. `CoopLockstepConfig.spectator`
  makes the local mask 0, sends confirmations only, and `CoopSyncGame_BeginSpectator` skips the desync check and
  repair. `menu_game` marks spectator peers in the host's `spectatorPeers` mask, so their link is open and receives
  every present player's input, while any input block from that link is refused; it skips `CoopSave_Enter` on a
  spectator. The menu has a "Join as spectator" checkbox (`spectatorJoin`, also in the view);
  a spectator does not rejoin after a lost connection. See decision 0018.
- **Host migration (item 2).** Transparent transfer of the host role is impossible with point-to-point transports and
  the relay's current host/client socket model, so migration is a relay re-host: `CoopMenu_TakeOverHost` reopens the
  last relay room on the same server from the idle window (`Host room XXXX-XXXX again`, widget `takeover-host`). The
  old session state is not carried over; players join again and the new host starts the level from its own save.
  See decision 0018.
- **Private rooms with a join code (item 5).** Protocol version 20: HELLO carries an optional 8-byte code.
  `CoopSession_CleanJoinCode`/`SetJoinCode`/`JoinCode` normalize and store it; refusal bit 13 is `JOIN_CODE`. The menu
  has a Join code field (`join-code`) on the Play, Relay and Open Net tabs and shows the active code in session.
- **Mute quick toggle (item 4).** The player list shows `[MUTED]` and a `Mute`/`Unmute` button (`player-mute-N`) per
  remote player, toggling the existing `gCoopVoiceMute` bit mask.
- **Co-op results and ranking screen (item 6).** `CoopMenu_RankLine` formats one 21-byte `CoopSave_CoopRanks` row (3
  name bytes, route, lives, medal popcount); the idle window has a Results tab (`tab-results`) listing the rows from
  `coop_ranking.dat` (or an empty note).
- **Per-seat ship colors (item 11).** `CoopSession_SetSeatShip` stores and sends one ship scheme per local seat; the
  host applies only the sent slot. The lobby shows a second picker (`ship-color2`) for the second seat of a pair.
  `Display_ArwingWings` (`fox_display.c`), `Display_Landmaster` (`fox_display.c`) and `Aquas_BlueMarine_Draw`
  (`fox_aq.c`) apply a chosen scheme in `GSTATE_PLAY` also when the session has one human (a host alone), where
  `CoopPlayers_IsCoop` is false; Standard and play with no session keep the upstream draw. `ship_paint.cpp` holds one
  RGBA16 texture set per vehicle: 4 for the Arwing, 2 for the Landmaster, and 3 for the Blue Marine (the latter's
  hull stripes have a lower saturation floor, and the dark vehicle hulls use a brightness gain so each chosen color
  stays clear of Standard).

## 10. Mouse aim and microphone monitor (2026-12-20)

- **Mouse aim.** `gCoopMouseAim` (default 0), `gCoopMouseAimSensitivity` (X, 10 to 300%, default 100),
  `gCoopMouseAimSensitivityY` (Y, 10 to 300%, default 100), `gCoopMouseAimInvertY` (default 0),
  `gCoopMouseAimAssist` (0 to 100%, default 0: a fine-aim boost for small stick presses that tapers to none at full
  stick), `gCoopMouseAimSeat` (local seat in split screen, 0 or 1, default 0) and `gCoopMouseAimToggleKey` (default
  F8) in the Co-op window's Settings tab. A live test box captures the mouse while held and shows the resulting stick
  values. The toggle key turns mouse aim off and on in a co-op level without opening the menu.
  In a co-op level, `mouse_aim.cpp` reads the window's raw mouse delta, captures the mouse while aim is active
  (releasing it for the Co-op window, typing, menus and fullscreen changes; it drains buffered mouse deltas on
  activation and release so no stale kick is applied), and applies it to the chosen local seat's port through the
  pure `mouse_aim.c` helper. Windows uses raw input while captured, so pointer acceleration is off. The helper uses
  the N64 dead-zone curve (16, limit 60) by encoding the hold stick so small mouse moves still aim, and adds to the
  keyboard/gamepad base stick of that port. This happens in `CoopInput_OnGamePreUpdate` before `CoopInput_RouteSeats`,
  so the routed pad, `CoopInput_Controller` and lockstep carry the same input as a gamepad; co-op off leaves input
  untouched. The game screen shows `MOUSE AIM: LOCAL <n>  [<key>: OFF]` while mouse aim is active in a level. No game
  state, state hash, protocol or lockstep data is added.
- **Microphone monitor.** `gCoopVoiceMonitor` (default 0), `gCoopVoiceMonitorRadio` (default 0: off),
  `gCoopVoiceMonitorVolume` (0 to 100, default 100), `gCoopVoiceMonitorTalkOnly` (default 0) and the per-microphone
  `gCoopVoiceSelfMute` (default 0, toggled by `gCoopVoiceMuteKey`, default M) in the Settings tab. The Settings tab
  also has an input level meter with a clipping mark, an open/closed silence gate line and gate slider, microphone and
  output device pickers that reopen devices without a restart, a speaker-feedback warning, and test buttons for a
  short 660 Hz tone and a one-second record/playback. Captured 16 kHz mono PCM is taken before the voice gate,
  push-to-talk and UI block, optionally passed through the same in-game comms filter (`CoopVoice_RadioFrame`), scaled
  and mixed only into local playback; talk-only mode plays it only while talking or while the gate is open, and self
  mute silences both sending and monitoring. It works with voice chat off, without a session, and while the Co-op
  window is open; the microphone picker is shown whenever voice chat or the monitor is on. Audio devices open when
  either voice chat or the monitor needs them and close when neither does.
  Monitor playback is refilled to a 4-frame (80 ms) target after every game frame and when a slow frame leaves the
  queue lower; a 32-frame monitor ring drops the oldest frame when full instead of overflowing, so slow frames and
  capture bursts no longer make the monitor jitter. The radio voice option now uses the in-game comms filter
  (`voice_filter.h`): 450 Hz to 2.8 kHz band-pass, 1.4 kHz presence boost, soft overdrive for compressed loudness,
  gated static, 8 kHz sample-and-hold and coarse quantisation, matched to the Star Fox 64 comms sound.
  Monitor audio never enters the send path, voice packets, radio keys, speaking marks, game state, state hash or
  lockstep. Incoming voice is ignored for local playback while voice chat is off. No protocol change.

## 11. Radio box player pictures and names (2026-12-20)

- **Player speakers.** `CoopTeam_RadioTeam(radioId)` (`team.c`) maps a radio portrait id for Fox, Falco, Slippy or
  Peppy (both animation frames, their red-alert variants and both frames, plus the Fox expert portrait and its second
  frame) to its team id, and returns -1 for every other speaker. `CoopTeam_RadioPlayer(radioId)` turns that team id into
  the human player slot that flies that character; it returns -1 for a CPU wingman (no human flies that character) and
  for any other speaker such as ROB64, Katt, Bill and the bosses. Fox maps to player 0 when co-op runs with Fox in
  slot 0, in a session with one human, and in a single-player campaign (`gCamCount == 1`); versus keeps -1. When a
  session is open its pictures and names are used; with no session (single-player campaign, local split) the Co-op
  menu's own pictures and names for local seats 0 and 1 are used. If player 0 has no picture or name, the classic Fox
  portrait, label and text stay. The radio path uses `RadioTeam` for the wingman shield gauge and `DOWN` mark, the
  low-shield line guard and the names-off classic label, so red-alert lines (`RCID_*_RED`) get the same normal damage
  display, picture, label and text replacement as normal lines.
- **Portrait.** `func_radio_800BAAE8` (`fox_radio.c`) draws the slot's picked picture (`avatar.h`, 48 x 48 RGBA16,
  each texel stored high byte first as the renderer's big-endian RGBA16 assets are) scaled into the same 44 x 44
  portrait position and animation as the character portrait. `CoopAvatar_Set` (`avatar.c`) writes the two bytes of
  each texel explicitly, as `ship_paint.cpp` does for recolored ship textures. A player without a picture keeps the
  character portrait; every non-player speaker keeps its normal portrait and red-box rule (including the red alert
  variants).
- **Name.** `HUD_RadioCharacterName_Draw` (`fox_hud.c`) draws `CoopNames_Label(slot)` (the player's typed name, else
  their character's name) in the existing small label above the radio box. With names off, the classic label also
  covers red-alert wingmen and expert Fox. Other speakers keep the original names.
- **Names inside radio text (follow-up 2).** `radio_text.c` replaces whole words `FOX`, `FALCO`, `SLIPPY` and `PEPPY`
  (any case) with the typed name of the human who flies that character; a CPU wingman, a player with no typed name and
  every other word stay as they are. `Radio_PlayMessage` and the next-box case 32 of `Radio_Draw` prepare the display
  copy, but `gRadioMsg` stays the original message for `Message_GetWidth`, the typed-character index, the next-box
  check, `Message_IdFromPtr` and the voice, so the radio state machine, state hash and lockstep do not change. Only
  `func_radio_800BB388` draws the copy, using the prefix map from `CoopRadioText_ReplaceNamesMapped` so a longer name
  is typed out over the original word's positions. An 8-character name adds at most 5 columns; `radio_text.c`
  measures each line (`CoopRadioText_MaxLine`, 19 columns in the box) and `CoopRadioText_FitScale` gives a horizontal
  draw scale below 1 when a named line is wider, which `Message_DisplayTextScaled` applies (original text still draws
  at 1.0). So a longer name stays inside the box without clipping or changing the message.
- **Switches (follow-up 6).** `gCoopPlayerPictures` and `gCoopPlayerNames` (both default 1) are checkboxes in the
  Co-op Settings tab. They gate the radio portrait, player label, names in radio text, and team status rows; with one
  or both off the classic character portrait or name stays. `gCoopTeamHealth` (default 1) is the Settings checkbox
  "Team health bars during play". Display only; no protocol or hash change.
- **Picker preview (follow-up 5).** `DrawRadioPreview` in `menu_window.cpp` shows the picked picture at the real
  44 x 44 size on a dark blue radio-box panel with the name in yellow, for both local pictures in Settings.
- **Team health bars during play.** `HUD_TeamHealth_Draw` (`fox_hud.c`, called from `HUD_SinglePlayer` when
  `gCoopTeamHealth` is on) shows three always-on rows at the right of the screen, below the top HUD, while flying:
  team ids 1, 2, 3 (Falco, Slippy, Peppy), each a label right-aligned beside `HUD_TeamShields_Draw` with
  `CoopTeam_DisplayShields`. The layout (x 196..310, y 62..106, `COOP_TEAM_HEALTH_*` in `team.h`) fits the top 120 px
  band that each split-screen view shows, and `view.c` reserves the same rectangle in `sTagHudRects` so the ship tags
  stay clear. Human wingmen follow `gCoopPlayerNames` and fit the 56 px label column; CPU wingmen keep FALCO, SLIPPY
  and PEPPY. A downed wingman gets a grey label and the yellow `DOWN` text inside the bar, as on the status screens (an
  absent wingman, team shield -2, shows an empty bar without `DOWN`). The bars are hidden in versus, training, the
  level intro, level-start, pause and level-clear screens (those keep `HUD_TeammateStatus_Draw`) and while the HUD
  itself is hidden. `team.c` keeps display-only notes of the rows for the view trace's `teamhud=` field.
- **Team status (follow-up 7).** `HUD_TeammateStatus_Draw` (`fox_hud.c`) maps its three wingman rows to team ids
  3, 2 and 1 (Peppy, Slippy, Falco). A human wingman row shows its own picture scaled from 48 to 44 and its label
  scaled to fit the row's text width, following the two switches; a CPU row keeps the original sprites. A human
  without a picture keeps the classic portrait, but with names on its typed name still replaces the label; with names
  off the original sprite label stays. The pause and level-clear status (`CoopScore_DrawStatus`) already shows player
  pictures and names.
- **Picture crash fix.** `CMakeLists.txt` copies the vendored `tools/Torch/lib/n64graphics/stb_image.h` over
  `${CMAKE_BINARY_DIR}/_deps/stb/stb_image.h` after `add_subdirectory(libultraship)` and stops the configure if the
  vendored header is missing. `avatar.c` fails at compile time if `STBI_VERSION` is not defined. Cause of the crash:
  a failed libultraship download left a 0-byte `stb_image.h`, so `stbi_load_from_memory` was called through an
  implicit `int` declaration and its 64-bit pointer was truncated before `Avatar_Fit` read it.
- **Automated tests (follow-up 4).** `radio_text_test.py` tests `radio_text.c` standalone (60 checks, including
  line widths and fit scales for 8-character names and the 19-column boundary); `menu_test.py --game` scenarios
  `game_radio_box`, `game_radio_box_solo`, `game_radio_box_campaign` and `game_radio_box_boss` check the real view
  trace's `radio=` field (`speaker:portrait:textchanged:label`) for a human with a picture and name (including the
  changed-text flag), a human without a picture, a host alone in the session, single-player Campaign outside a
  session, a CPU wingman, a boss line, and both switches. `radio_box.c` only records these display notes for the
  trace.
- Display only: none of the radio box, team status, preview or switches enters the game state, state hash, protocol or
  lockstep.

## 10. Customization choices (2026-12-20)

- **Color everywhere.** `CoopShipColor_PlayerRgb` (`ship_color.c`) gives each player slot's primary scheme color to the
display code (white outside a session or with no scheme). It colors ship name tags and their live shield bars (`view.c`),
team health rows and labels, teammate status, lives icons and numbers (`fox_hud.c`), the radio speaker name and wingman
shield gauge (`fox_radio.c`), the status-screen player names (`score.c`), the co-op player lines in the window
(`menu_window.cpp` `TextColored`), and the lobby RML ship text and swatch accent pixels (`.ship-text-*` and
`.ship-px-accent` classes in `lobby_rml.cpp` and the RML/CSS). The lobby preview still has 117 pixels and the rows keep
their order; no lobby accent row was added. Display only; no protocol or hash change.
- **Two-color vehicles and Custom RGB.** Each seat has a primary scheme: Standard to Rose (0 to 7), or Custom (8,
`COOP_SHIP_SCHEME_CUSTOM 8`, `COOP_SHIP_SCHEME_COUNT 9`), the player's own RGB from the full color picker. The accent
choice is 0 Match primary, 1 to 8 the same presets in order, or 9 Custom accent RGB (`COOP_SHIP_ACCENT_CUSTOM 9`,
`COOP_SHIP_ACCENT_COUNT 10`). `CoopShipAccent_Name`, `CoopShipAccent_Resolve`, `CoopShipColor_SetCustom`,
`CoopShipColor_SetAccentCustom` and `CoopShipColor_Resolve` are in `ship_color.c/.h`; the Arwing, Landmaster and Blue
Marine recolors in `ship_paint.cpp` paint the primary parts with the primary scheme or RGB and the trim/emblem accent
parts with the resolved accent. The window has dropdowns `ship-color` (`ship-color-0..8`), `ship-accent`
(`ship-accent-0..9`) and, for split pairs, `ship-color2` and `ship-accent2`. Custom shows `ship-custom-picker`
(`ColorEdit3`: hue, saturation, value wheel) with RGB sliders `ship-custom-r/g/b`; Custom accent shows
`ship-accent-picker` with sliders `ship-accent-r/g/b` (the second seat uses `ship-custom2*` and `ship-accent2*`). The
player line shows `Ship/Accent` when either differs from the default.
  Shareable palette codes are `STARSHIP-COLOR-1|primary|accent|RRGGBB|RRGGBB`
  (`CoopShipColor_FormatPalette`/`CoopShipColor_ParsePalette`): the color names are matched case-insensitively against
  the current scheme and accent names, the two hex colors must be six hex digits each, and bad codes return a short
  reason. The window has Share palette (`palette-share`), the code field (`palette-code`), Copy palette
  (`palette-copy`), Import palette (`palette-import`), Close (`palette-close`) and a message line (`palette-message`).
  Import applies the scheme, accent, primary RGB and accent RGB to the local seat; copy puts the current code in the
  field. `SESSION_SHIP` is protocol version 24: a client sends 9 bytes (player, scheme, accent, primary RGB 3 bytes,
  accent RGB 3 bytes), the host list is 32 bytes (four schemes, four accents, then per slot 3 bytes primary RGB and
  3 bytes accent RGB). Protocol version 26 adds a ship model byte per seat (10 and 36 bytes; see §16). Leaves reset
  to Standard with Match primary. The view trace records drawn accents in `accents=`,
drawn schemes in `ships=`, and each drawn vehicle's resolved primary RGB in `looks=`.
- **Remembered ship colors, saved profiles and preferred wingman.** The window saves both local seats' colors in CVars
`gCoopShip1` and `gCoopShip2` as `scheme,accent,r,g,b,ar,ag,ab` as soon as they change, with no level start needed
(a ninth value, the ship model, follows in §16).
Four profile slots live in `gCoopProfile1` to `gCoopProfile4`; each is
`name|playerName|playerName2|picture|picture2|seat0color|seat1color|preferredPick|preferredPick2`, with a seat color in
that same comma text. The Settings tab has the slot combo (`profile-slot`, entries `profile-slot-1..4`), Load
(`profile-load`), Save (`profile-save`), the profile name field (`profile-name`), Delete (`profile-delete`), a message
line (`profile-message`), and Preferred wingman (`preferred-wingman`, entries `preferred-wingman-0/3/4/5`: None, Falco,
Slippy, Peppy). Save stores both names, both picture paths, both seats' schemes, accents and custom RGB and the preferred
wingman; Load restores them and saves `gCoopShip1/2` and `gCoopPreferredPick`. A missing picture is reported and the
other profile fields still load. On joining a room, `Menu_TryPreferredPicks` asks the host for each local seat's
preferred wingman when that seat holds no character and the wingman is free; a taken wingman is ignored and the player
picks normally.
- **Shared lives, life count and friendly-fire strength.** `src/port/coop/game/rules.c/.h` holds `gCoopSharedLives`
(default 1), `gCoopLives` (default 0; 1 to 9 sets a count) and `gCoopFriendlyFire` (default 0 off; 1 half damage,
rounded up; 2 full damage). They are level-start values 173, 174 and 175 (game mode 171, balance 172; checkpoint flag
176, checkpoint values 177 to 186; `COOP_LEVEL_START_VALUES` is 187), so the host's choices travel to every game and are
part of the state hash. The host room has the Shared lives checkbox (`shared-lives`), the Lives combo (`lives`,
entries `lives-0..9`: Default and 1 to 9) and the Friendly fire combo (`friendly-fire`, entries `friendly-fire-0..2`:
Off, Half damage, Full damage). Shared lives keeps the team pool (Default: 2 plus one per extra human); separate lives
gives every human its own count (Default: 2 each) (`CoopRules_Lives`, `CoopPlayers_NewStart`,
`CoopPlayers_ReturnFromDown`, `CoopPlayers_RefillFox`, `CoopPlayers_SkipUpdate`, `CoopScore_LifeSlot`,
`CoopScore_StartLives`). Friendly fire off lets human shots pass through wingmen. Half or Full lets human laser hits in
all-range and on rails and bomb blasts hurt other humans through `CoopRules_FriendlyDamage` in `fox_beam.c` (Arwing
laser hit base 20, on-foot 60; bomb blast base 80 on Arwing, 60 on Landmaster, 180 on foot); enemy fire is unchanged.
The rules take effect at the next level start, as room rules.
- **Team preview, color clash and Unused color.** `DrawTeamPreview` lists every present player as `team-preview-0..3`
with a two-color ship preview, name, hero (or `no character`) and `Ship/Accent` (for example `P1 Fox - Gold/Violet`).
When two present players have the same primary RGB, `color-clash` warns `Color clash: P1 and P2 share the same ship
color. Pick an unused color.` `auto-color` ("Unused color") changes the local seat's primary scheme to the first preset
not used by another present player (a second-seat button is `auto-color2`); the buttons are enabled only during a clash.
- **Saved room presets and readable codes.** Four slots live in config CVars `gCoopRoomPreset1` to `gCoopRoomPreset4`.
The config row is `name|balance|shared|friendly|max|late|ready|mode|level|lives` (an old 9-field row loads with lives
0, the default). The readable share code is
`STARSHIP-ROOM-1|name|balance|shared|friendly|max|late|ready|mode|level|lives`
(`CoopMenu_PresetFormat`/`CoopMenu_PresetParse`): a 1 to `COOP_ROOM_PRESET_NAME - 1` character printable ASCII name
without `|`, then nine integers (balance 0 or 1, shared 0 or 1, friendly 0 to 2, max players 2 to 4, late 0 or 1, ready
0 or 1, valid mode, valid start level, lives 0 or 1 to 9), with no extra text; bad codes return a reason. The host room
has Room preset (`room-preset`, entries `room-preset-1..4`), Load (`preset-load`), Save (`preset-save`) and Share
(`preset-share`). Share opens a panel with the preset name field (`preset-name`), Rename (`preset-rename`), Delete
(`preset-delete`), Copy (`preset-duplicate`, into the first empty slot), the code field (`preset-code`), Copy code
(`preset-copy-code`), Import code (`preset-import-code`, into the chosen slot and applied to the room), Close
(`preset-share-close`) and a message line (`preset-message`). Save captures the current room settings
(`CoopMenu_PresetCapture`), game mode and start level; Load and import apply them (`CoopMenu_PresetApply`,
`CoopMenuGame_SetMode`, `CoopMenuGame_SetStartLevel`) and update the ready-check CVar. Names are cleaned to printable
ASCII without `|`, at most `COOP_ROOM_PRESET_NAME - 1` characters; empty becomes `Preset N`. Malformed or out-of-range
config rows are ignored. Rules still reach clients only through the level start; the existing room state messages carry
the other host settings.
- **Last room restore.** `RememberLastRoom` saves the current room settings, mode and start level as a readable preset
code in `gCoopLastRoom`, with the fixed name `Last room`, when the host starts a level, on Leave and host button
actions, and when the window closes. At startup `RestoreLastRoom` applies that code unless `gCoopRestoreRoom` is 0
(default 1).
- **Display scaling.** Settings has two sliders, 50 to 150 percent, default 100: `gCoopTagScale` ("Name tag and shield
bar scale (%)", widget `tag-scale`) and `gCoopTeamHealthScale` ("Team health scale (%)", widget `team-health-scale`).
`CoopView_BaseBarScale`/`CoopView_BarScale`/`CoopView_NameScale` (`view.c`) scale the name tag (name, picture,
placement box) and shield bar positions and sizes together; `fox_hud.c` scales the team health rows' width, step and
fonts, fits long labels to `COOP_TEAM_HEALTH_LABEL_WIDTH` before applying the display scale, and uses
`HUD_TeamShields_DrawTint`. Display only; the view trace records both values in `display=`.
- **Split-screen layout.** `gCoopSplitLayout` picks Stacked (0, default, top and bottom) or Side by side (1, left and
right); `gCoopSplitSwap` swaps the two views. The Split tab has the View layout combo (`split-layout`,
`split-layout-0/1`) and Swap the two views checkbox (`split-swap`), both saved at once. `CoopSplit_Layout`,
`CoopSplit_Swap` and `CoopSplit_SetTextureView/TextureX/TextureY` (`split.c/.h`) drive the viewport and scissor setup in
`game_init`, the draw-loop view selection, divider and glare for both layouts, the split texture rect helpers
(`Lib_TextureRect_*`, `TextureRect_CI8_2`), `Message_DisplayChar/Scaled`, and `Graphics_FillRectangle`. Side-by-side uses
a half-scale HUD in each view; swapped views use the same per-player view selection everywhere. `CoopSplit_ViewPlayer`
returns the swapped player for HUD and trace code.
- **One gamepad in split screen.** `gCoopSplitPadPlayer` picks the player the single connected gamepad drives: 2
  (default) keeps it on port 1, 1 gives it to port 0 (`CoopSplit_SinglePadPlayer`, `split.c/.h`); the Split tab has the
  One gamepad drives combo (`split-pad`, `split-pad-0/1`), saved at once. Port 1 gets default keyboard mappings with its
  gamepad mappings on first use (`CoopSplitPads_Enable`), so both ports can read the keyboard;
  `ControlDeck::SetKeyboardPort` (libultraship, COOP) sends keyboard events to one port only while split runs and
  releases every key on every port when the route changes: to the port of the player without the gamepad, and to
  port 0 otherwise. `CoopSplitPads_Apply` hands the one gamepad to the picked player's port and the other port ignores
  it; `CoopSplitPads_Refresh` also re-applies when the picked player changes, and `CoopSplitPads_Disable` gives the
  keyboard back to every port. The status line names the player with the gamepad ("One gamepad: P1 uses the gamepad;
  P2 uses keyboard and mouse (plug in a second at any time)."). Mouse aim stays with `gCoopMouseAimSeat`, and the
  combo's tooltip says so. `game_split_mode` checks the combo picks Player 1 and saves `gCoopSplitPadPlayer` = 1;
  `game_split_pad` starts split screen with a virtual SDL gamepad (`SF64_COOP_TEST_VPAD`, `test_pad.c`: attached at
  rest, no port written) and checks the one-gamepad status line for both picks and, in the player trace, that the
  pad's A press reaches only the picked player's port, also after a live pick change.
- **Checks and limits.** `menu_test.py --game` scenarios on the final build: `game_customization` checks the Split tab
layout and swap saved to config, the two Settings sliders, Gold/Violet pick and player line, a preset saved with shared
lives off, friendly fire full and 3 lives and restored, and a two-player level where both view traces report
`rules=0,2`, `ships=0:2`, `accents=0:6`, player 2 with 3 separate lives and `display=150,150`/`100,100`, plus two
side-by-side split games with 150% tag boxes about 1.5x wider; `game_custom_ship_color` imports
`STARSHIP-COLOR-1|Custom|Custom|112233|445566` and sees scheme 0:8, accent 0:9 and RGB 112233 drawn in both games with
equal hashes; `game_profiles_presets` saves and restores a profile across a restart, checks ship colors saved without a
level, team preview and clash warning with Unused color, the Custom picker and RGB sliders, palette import and copy,
preset save, rename, copy, delete and import code, last room restore and the preferred wingman asked on join;
`game_friendly_fire` forces a real host laser shot onto the client's ship on rails with
`SF64_COOP_VIEW_POKE=0:0:friendly:1@0`, and `game_friendly_fire_all_range` forces the same laser poke in Endless
survival's all-range Training arena (mode 1, level 10); both use Original balance at off, half and full strength:
both games report `rules=1,0/1/2` and player 2's shields drop by 0, 10 and 20 with equal hashes.
`game_friendly_fire_bomb` forces a real host `PLAYERSHOT_BOMB` blast onto the client's ship on Corneria with
`SF64_COOP_VIEW_POKE=0:0:friendlybomb:1@0` at off, half and full strength: player 2's shields drop by 0, 40 and 80
with equal hashes. The view trace adds `rules=`, `display=`, `accents=`, `looks=`, `models=` and `ffhit=`;
`coop_session_test` and `session_test.py --only level_start` cover the 10-byte and 36-byte ship payloads, bounds,
host-list checks and the 187 level-start values (the ship picker is in §16); `coop_menu_test sim` (57 scenarios) and
`coop_lobby_rml_test` check the menu and lobby markup. Team health scale pixels and long-name fit, on-foot friendly fire and 3-4 player friendly hits,
the RGB picker wheel dragged by hand, four-player host room layout and the visuals were not exercised; the package
zip was rebuilt, not hand-played.

## 12. Live webcam picture (2026-12-21)

- **What it does.** The player can use a live webcam instead of a picture file as their player picture. On the Settings
  tab, **Use webcam as my picture** (`gCoopWebcam`, 0/1, default 0) sits under the picture controls, with a **Webcam**
  device picker (`gCoopWebcamDevice`, "" for the system default camera, else the friendly name; a name that is gone
  falls back to the first camera), a rate slider (`gCoopWebcamFps`, 1 to 10, default 4), a live 44 x 44 preview, a
  status line and a short hint, in the same place in the in-session window. Unticking the box gives the picture file
  (or no picture) back.
- **Same path as a picture file.** `Game_SyncWebcam` (`menu_game.c`) asks `CoopWebcam_Update` for a new picture each
  tick and passes it to `CoopMenu_SetAvatar`, which sends it as `SESSION_AVATAR` exactly like a loaded file. The
  picture is 48 x 48 RGB24, display only, not in the state hash, and no protocol message or version changed. The
  second local seat of a split game keeps its file picture.
- **Module.** `src/port/coop/game/webcam.c/.h` holds the state and rules: it reads the CVars itself each tick; when on
  it opens the camera once; a camera that fails to open or is lost is not retried until the option goes off and on
  again or the device changes; the preview follows the newest frame; one picture per tick at most is delivered and
  only when it differs from the last one and at least `1000 / fps` ms have passed (the first one at once). The status
  texts are `Webcam: <name> (<w> x <h>)` while running, `No webcam found. Connect a webcam and try again.`,
  `Could not open the webcam. Close other apps that use it, and check Windows camera privacy settings.`,
  `Webcam stopped: <reason>` and the fallback `Could not open the webcam.`. `CoopWebcam_FitFrame` turns a source frame
  into the 48 x 48 picture: centre square crop, box average, left-right mirror. `CoopWebcam_Nv12ToRgb` (BT.601 limited
  range) and `CoopWebcam_Rgb32ToRgb` (positive pitch bottom-up, negative top-down, pitch 0 bottom-up, padding skipped)
  convert camera buffers to RGB24. `webcam_capture.h` is the backend interface.
- **Windows backend.** `webcam_capture_win.cpp` uses Media Foundation. Devices are enumerated with
  `MFEnumDeviceSources` (cached one second, up to 8). Start turns on the video processing attribute (colour conversion
  and scaling in the pipeline), asks for NV12 and falls back to RGB32, reads the default stride, trims odd sizes to
  even and refuses sizes over 4096. The session holds one `MFStartup`/`MFShutdown` pair from Start until Stop, after
  the reader and the source are released. A worker thread does its own `CoInitializeEx`, loops on `ReadSample`,
  converts each sample (locked through `IMF2DBuffer::Lock2D` or `IMFMediaBuffer::Lock`; a sample shorter than its
  size implies, or a top-down NV12 sample, is refused) and calls `CoopWebcam_FitFrame` and `CoopWebcam_PushFrame`. A
  device loss calls `CoopWebcam_CaptureStopped`. Stop sets a flag and joins; the reader is not flushed, so a stop waits
  for the camera's next frame (about 0.4 s on the test camera). Other systems compile `webcam_capture_stub.c`, which
  reports `Webcam pictures are only built for Windows in this build.`. The main executable and the camera test link
  `mf mfplat mfreadwrite mfuuid ole32`.
- **Checks and limits.** `tools/coop/webcam_test.py` (84 checks, fake backend and CVars) covers the pure module.
  `coop_webcam_camera_test` (Windows, real camera) on the test PC's `webcam AC310` at 1920 x 1080 delivered 8 to 9
  changed pictures in 3 s through the same code, and a scripted two-game run with the host's webcam on showed the live picture
  above the host's ship in the client's view trace. Not checked: the window looked at on screen, manual clicks on the
  new controls, two PCs, Linux and a camera that is busy or unplugged by hand.

## 13. Talking pictures (2026-12-21)

- **What it does.** A player's picture flips with a slightly squashed, moved copy while a radio line of that player is
  on screen or voice chat hears that player, as Fox's radio portrait moves with his voice. The picture shows as it is
  for `COOP_TALK_HOLD` (2) frames, then as the talking copy for 2 frames: 15 times a second at 60 frames a second.
- **The copy.** `CoopPictureTalk_Variant` (`src/port/coop/game/picture_talk.c/.h`) writes the picture
  (`COOP_AVATAR_SIZE` 48 x 48 RGB, `avatar.h`) into the same-sized buffer: row y (0 to `COOP_TALK_ROWS` - 1, 41) takes
  the picture's row `y * (COOP_AVATAR_SIZE - 1) / (COOP_TALK_ROWS - 1)` (rows 0 to 47 spread over rows 0 to 41, so rows
  6, 8, 22, 24, 47 of the picture land on rows 6, 7, 20, 21, 41), all 48 columns unchanged; rows 42 to 47
  (`COOP_TALK_REPEAT`, 6) repeat the picture's last row. The picture looks a little shorter (its bottom row 6 pixels
  higher, its centre 3 pixels up) over a band of its own last row, and a solid colour picture is unchanged. `rgbOut`
  must not overlap `rgbIn`.
- **Who talks.** `CoopPictureTalk_Mask(voiceMask, radioPlayer)` (`picture_talk.c`): the low four bits of the voice
  speaking mask (`CoopVoice_SpeakingMask() | CoopVoice_PrivateSpeakingMask()`, as the speaking mark in `view.c`, which
  includes the local player) with the bit of the radio player added. `CoopView_BeginDraw` (`view.c`) calls
  `CoopAvatar_UpdateTalk((uint32_t) gGameFrameCount, voiceMask, radioPlayer)` once a frame before anything draws.
  `radioPlayer` is `CoopTeam_RadioPlayer((int32_t) gRadioMsgRadioId)` while `Radio_Draw` (`src/engine/fox_radio.c`) has
  a line on screen with the speaker's own portrait: state 3 (the box opens with the speaker's portrait), 4 (the text
  types and the voice plays) and 31 and 32 (between the pages of a long line); these are the only states that set
  `gCurrentRadioPortrait` to a speaker who is not the static noise. States 6 and 7 close the box with the static
  portrait and do not count, nor does a paused game or `gHideRadio`. In the radio box the frames the player's picture
  is drawn and the frames the flip runs are the same.
- **Textures and draw sites.** `avatar.c` keeps each picture's RGBA16 texture `sTex` and its talking copy `sTalkTex`,
  built together in `CoopAvatar_Set` when the picture changes (same big-endian RGBA16 texels), with the masks
  `sShownMask = CoopPictureTalk_Shown(talkingMask, frame)` (the talking players on every other run of
  `COOP_TALK_HOLD` frames, 0 on the others). `CoopAvatar_TexNow(index)` returns the talking copy when `sShownMask`
  has the player's bit and the picture exists, else the picture, and notes the players it gave the copy to
  (`CoopAvatar_TalkDrawn`, test only); `CoopAvatar_Tex` stays for the plain picture. The four places a picture draws
  now use `CoopAvatar_TexNow`: the radio box portrait (`fox_radio.c` `func_radio_800BAAE8`), the tag over the ship
  (`view.c` `CoopView_DrawTag`), team status (`fox_hud.c` `HUD_TeammateStatus_Draw`) and the pause/level-clear hits
  list (`score.c` `CoopScore_DrawStatus`). The lobby 10 x 10 sample and the window previews do not flip. Display only:
  nothing is in the game state, state hash, protocol or lockstep.
- **Setting.** `gCoopPictureTalk` (default 1) is the Settings tab checkbox **Pictures move when players talk**
  (`menu_window.cpp` `DrawSettings`: `VoiceCheckbox("picture-talk", ...)`). `CoopAvatar_UpdateTalk` reads it each
  frame: 0 gives an empty talking mask, so the pictures stay still. Like the other picture switches it is local to
  each PC: a client with the setting off keeps the pictures still while the host's PC flips them.
- **Checks.** `tools/coop/picture_talk_test.py` (`tools/coop/talktest/coop_picture_talk_test.c`, step `picture-talk`
  of `test_all.py`) tests `picture_talk.c` alone: 38 checks for the squash rows and columns, the repeated bottom rows,
  the unchanged solid colour, the mask and the flip over 600 frames. The view trace has two new fields (after
  `radio=`): `talk=<player>,...` (`CoopViewTrace_WriteTalk`, `CoopAvatar_TalkShown`), the players whose picture is the
  talking copy that frame, and `talkdraw=<player>,...` (`CoopViewTrace_WriteTalkDrawn`, `CoopAvatar_TalkDrawn`), the
  players whose talking copy a draw call actually drew that frame. `menu_test.py --game --only game_picture_talk`
  checks three runs: Endless survival with both players holding a picture and `SF64_COOP_TEST_SPEAKING=3` on both PCs
  (host and client show `talk=0,1` on exactly the alternate 2-frame phases and `-` on the others, no radio line runs
  in Training; the host draws player 1's copy on the tag over Falco and the client draws player 0's copy on the tag
  over the host, `talkdraw` matching `pics` on the copy frames), the same with the checkbox unticked on both PCs'
  Settings tab (no `talk`, no `talkdraw`, tag pictures still draw), and the host alone in Corneria (the opening Fox
  line draws the host's picture in the radio box, and the copy shows and is drawn on the alternate phases of exactly
  the frames the line draws the picture). The local player's own picture is not drawn on its own screen in flight, so
  only the other players' screens draw it there (the radio box, or team status once a status screen draws it).

## 14. Open Net player accounts, the smallest version (2026-12-21)

An optional account server lets a player keep one profile — lobby name, picture, ship colors and preferred wingman —
across PCs. It is outside the game state and the state hash: the account only fills in the same profile a player types
by hand (the window fields, `gCoopName`, `gCoopPicture`, `gCoopShip1`, `gCoopPreferredPick`). Nothing in a session or
the protocol changes; an account is never needed to play.

- **Server.** `tools/coop/accounts_server.py`, Python 3.8+ standard library only (`http.server`, `sqlite3`,
  `hashlib.scrypt`, PBKDF2 fallback). One SQLite file (`accounts.sqlite`; `--db PATH`) holds one row per account: the
  lower-case username, the display name, a salted password hash (`scrypt$n$r$p$salt$hash`, never the password), the
  profile JSON, and one sign-in token stored as its SHA-256 hash with an expiry 30 days out. A new sign-in replaces the
  token, so an account is signed in on one PC at a time. Options: `--local` (127.0.0.1 only), `--host`, `--port`
  (36101), `--db`, `--no-register` (new sign-ups get 403), `--check` (print what would run, exit 0). Five wrong
  passwords for one username from one address within a minute stop tries for that username until the minute is over
  (429; the same limit holds on the password of `DELETE /v1/account`). Bodies are at most 16 KB (413 above), must
  be JSON objects (400); a missing `Content-Length` is 411, a malformed one 400. An unknown username is checked
  against a dummy hash, so the 401 answer takes as long as a wrong password.
- **Requests** (JSON in, JSON out; errors are `{"error":"..."}`):
  `POST /v1/register {"username","password","profile"}` -> 201 `{"username","token","profile"}` (409 taken, 403
  closed); `POST /v1/login {"username","password"}` -> 200 the same (401 wrong username or password, the same text
  for an unknown user; 429 rate limit); `GET /v1/profile` (Bearer token) -> 200 `{"username","profile"}` (401 bad or
  expired token); `PUT /v1/profile {"profile"}` -> 200 `{"username","profile"}`; `POST /v1/logout` -> 200
  `{"ok":true}`; `DELETE /v1/account {"password"}` -> 200 `{"ok":true}` (401 wrong password); `GET /` ->
  `{"ok":true,"service":"starship-coop-accounts"}`. 404 for unknown paths; 405 for a wrong method on a known path
  (GET, POST, PUT and DELETE are the methods handled; other methods get 501 from the HTTP library). Every error reply
  is an object `{"error":"..."}`.
- **Rules, the same in the server and the game** (`src/port/coop/net/account.h/.c`): username 3 to 20 letters, digits
  or `_` (sent and kept in lower case); password 8 to 64 printable ASCII characters; profile name 1 to 8 characters
  from `COOP_NAME_CHARS`, no space at either end (the lobby name rules); picture base64 of 48 x 48 x 3 bytes (9216
  characters, `""` for none); scheme 0 to 8, accent 0 to 9, custom and accent custom three numbers 0 to 255, wingman 0
  to 3. The server keeps only the known profile fields.
- **Pure C module.** `account.c` holds the checks, base64, the JSON writer and a small strict JSON reader (escapes,
  unknown fields skipped, any field order, whole-number fields only), and the state machine: `CoopAccount_BeginLogin`,
  `BeginRegister`, `BeginRestore` (GET with the saved token), `BeginPush`, `BeginLogout` fill a
  `CoopAccountRequest {kind, method, url, token, body}` and set `waiting`; `CoopAccount_HandleReply(state, status,
  body, transportError)` turns the answer into the `status` line and returns `COOP_ACCOUNT_APPLY_PROFILE` or
  `COOP_ACCOUNT_APPLY_SIGNED_OUT`; `CoopAccount_Fail` puts a request that could not start back to idle. One request at
  a time. Status lines: "Not signed in.", "Signing in...", "Creating account...", "Checking saved sign-in...", "Saving
  profile...", "Signing out...", "Signed in as <user>.", "Profile saved to account.", "Signed out.", "Wrong username
  or password.", "Your sign-in has ended. Sign in again.", "That username is taken.", "Too many tries. Wait a minute
  and try again.", "The account server does not take new sign-ups.", "Enter the account server address (http://... or
  https://...).", "Username: 3 to 20 letters, digits or _.", "Password: 8 to 64 characters.", "Type your name
  first.", "Could not reach the account server: <reason>.", "The account server sent a redirect. Use its https://
  address." A restore that cannot reach the server keeps the saved
  token and leaves the player signed out until the next start; a push or restore answered with 401 signs out and
  clears the token; a logout with no answer signs out on this computer too.
- **HTTP glue.** `src/port/coop/net/account_http.h/.cpp` uses libcurl's multi interface on the menu thread: Start adds
  the easy handle, Poll drives it once a frame and hands back the reply (status, body up to 16 KB, error text), Stop
  frees it. 5 s connect, 10 s total, no redirects, `Expect:` suppressed, certificate checked for `https://`. On
  Windows (Schannel) a revocation check that cannot be made (a private CA with no revocation list, or an OCSP/CRL
  responder that is down) does not stop the sign-in (`CURLSSLOPT_REVOKE_BEST_EFFORT`); a certificate known to be
  revoked is still refused. A failed certificate check gives the box one line ("Could not reach the account server:
  certificate check failed: wrong name, expired, not trusted or revoked.") instead of Schannel's own long text; the
  reason in "Could not reach the account server: <reason>." is cut at 100 characters. The
  request body (which can hold the password) and the reply buffer are wiped after use. Built where the updater is
  built (`COOP_IN_GAME_UPDATE`: Windows and Linux x64 with networking; CMake adds `COOP_ACCOUNT_HTTP=1` and
  `CURL::libcurl`); other builds link stubs where Start returns false.
- **Window.** The **Account** box sits at the top of the **Open Net** tab (`DrawAccount` in `menu_window.cpp`). Signed
  out: fields `account-server` (Account server), `account-user` (Username), `account-pass` (Password, hidden) and
  buttons `account-sign-in` (Sign in) and `account-create` (Create account), disabled while a request runs. An empty
  server field means `https://` with the host of the Open Net server field. Signed in: the line `account-name`
  ("Signed in as <user>.", shown when the status line says something else), `account-push` (Sync profile to account)
  and `account-sign-out` (Sign out). `account-status` shows the state's line always. CVars: `gCoopAccountServer` (as
  typed; after a good sign-in it holds the address that answered, so an empty field saved as `https://` + the Open
  Net host still restores on the next start), `gCoopAccountUser`, `gCoopAccountToken`
  (written only after a good sign-in, cleared on sign-out or a 401; the password is never saved). `PollAccount` runs
  every frame from `UpdateElement`: on the first frame, a saved user + token + server starts a restore; later it polls
  the HTTP layer and on `APPLY_PROFILE` applies the profile to the game (name to `sName` and `gCoopName`, picture to
  `sAvatar`/`sHasAvatar` and `CoopMenu_SetAvatar`, clearing `sPicturePath` and `gCoopPicture`; colors with
  `SeatColor_Apply(0, ...)`; wingman to `sPreferredPick`), saves the account CVars; on `APPLY_SIGNED_OUT` clears user
  and token CVars. The profile sent (register, push) is the current window/profile state: `sName`, the avatar if
  `sHasAvatar`, `sMenu.shipScheme`/`shipAccent`/`shipCustom[0]`/`shipAccentCustom[0]`, `sPreferredPick`. `Destroy`
  calls `CoopAccountHttp_Stop` and wipes the password buffer.
- **Tests.** `tools/coop/accounts_server_test.py` (93 checks): rules and hashing, a real server on a free loopback
  port with a temp database: health line, 404/405/400/413/411 and a malformed `Content-Length`, each error an object
  with `error`, register validation, 201, duplicate 409 in any case, login and token rotation, GET/PUT profile with a
  48 x 48 picture, bad tokens, logout, closed sign-ups, the rate limit on sign-in and on delete, delete, an expired
  token, a restart over the same file, and that neither password nor token is in the database file. `tools/coop/account_test.py` with `tools/coop/accounttest/coop_account_test.c` (1,662 checks): rules, name
  cleaning, base64, request JSON, reply parsing (unknown fields, escapes, bad values, a reply cut at many lengths),
  and the whole state machine with the exact status lines. `tools/coop/menu_test.py --game --only game_account`: the
  real server subprocess on 127.0.0.1, one game that creates an account, signs out, gets a wrong password, signs in,
  changes the name and syncs, then a second game started with the saved token that restores the account's name over
  the local one. Packaging: `package.py` copies the server as `accounts-server.py` and the README names it;
  `package_test.py` checks it. Steps `accounts-server` and `account-test` of `test_all.py`; `check.py` runs
  `accounts_server_test.py`.
- **Limits.** No email or password recovery; one token per account (a second sign-in ends the first); the token sits
  in the config in clear text; HTTP sends the password in clear text, so use localhost, a trusted network or HTTPS;
  the account changes only local seat 0's colors, name, picture and the preferred wingman; a picture from the account
  replaces a picture file path; no account screen for deleting an account (the server has `DELETE /v1/account`,
  covered by its test only). Behind a reverse proxy every player has the address 127.0.0.1, so the rate limit is one
  bucket per username (the same count as for one address without a proxy). Run on 2026-12-22 behind HTTPS with a test
  CA (Caddy 2.11.9 and a small Python TLS proxy in front of the server on this PC, the CA trusted in the Windows
  store and in a Debian 12 virtual machine), with the Linux x64 build of `account.c` and `account_http.cpp` (GCC
  12.2, libcurl 7.88.1 OpenSSL, HTTP/2) and with the virtual machine as a second PC: an account created on one was
  signed in and restored on the other over `https://<LAN address>:36443`. Wrong host name, expired and untrusted
  certificates, a redirect, a reply over 16 KB, a reply that is not JSON, a refused connection and the 10 s timeout
  were seen on both systems (the game on Windows and the Linux driver); a certificate whose revocation cannot be
  checked was seen on Windows only. Not tried: a certificate from a
  public CA (no domain here), a server on the internet, a second physical PC (the VM used QEMU user-mode networking),
  Caddy's automatic HTTPS, or the full Linux game build (only those two source files were compiled and linked there).
  The dirty zip was not rebuilt with this.

## 15. Gamepad in a level with the Co-op window open, and Reset controller settings (2026-12-22)

In a level the gamepad always belongs to the game: the Co-op window and the F1 menu bar keep the mouse and keyboard
there and never take the pad or block it. That holds with the window closed, open, left open or docked, host or
client, and with Menubar Controller Navigation (`gControlNav`) on and the F1 menu bar (`gOpenMenuBar`) pinned open.

- **Co-op window (`menu_window.cpp`).** `kLevelGamepadBlock` and the gamepad half of `SetGameInputBlocks` are gone;
  the one block (`kNavGameInputBlock`) is held while the window's keyboard navigation cursor is visible
  (`io.NavVisible`) or a text field takes input (`io.WantTextInput`), which stops all game input (`navigating`).
  `UpdateElement` calls `Gui::SetGamepadMenuNavSuspended(gGameState == GSTATE_PLAY)` and
  `Gui::SetCoopWindowPadNav(shown && !level)` every frame; the window only overrides `NavEnableKeyboard` itself
  (while shown). Outside a level the D-pad and A still move through the window.
- **One writer for gamepad navigation (`Gui.h/.cpp`).** `Gui::UpdateGamepadNavigationFlag()` is the only place that
  sets or clears `ImGuiConfigFlags_NavEnableGamepad`: on while (`gControlNav` with a visible menu bar and not
  suspended) or (the open Co-op window outside a level, `mCoopWindowPadNav`). It is called from `Init`, the
  F1/Esc/Back toggle, `SetGamepadMenuNavSuspended`, `SetCoopWindowPadNav` and the reset. `UnblockGamepadNavigation`
  (Input Editor) still only sets the flag. `ControlDeck::GamepadGameInputBlocked()` returns true for any blocker, or
  for a visible menu bar with `gControlNav` while not suspended. `BlockGamepadInput` / `UnblockGamepadInput` and the
  sign-bit blocker ids are removed again. The F1 menu's "Menubar Controller Navigation" tooltip (`ImguiUI.cpp`) now
  reads "CAUTION: Outside a level this will disable game inputs while the menubar is visible."
- **Reset controller settings (`menu_window.cpp`, Settings tab).** Button `controls-reset`, text
  `controls-message`: "Controller settings reset: player 1 and player 2 use the default keyboard, mouse and gamepad
  controls, and Menubar Controller Navigation is off." `ResetControls` clears the mappings of ports 0 and 1 and adds
  the defaults with `ControlDeck::AddDefaultMappingsForPort(controller, port)` (port 0: Keyboard, Mouse, SDLGamepad;
  port 1: SDLGamepad, Keyboard), which `ControlDeck::Init` and `CoopSplitPads_Enable` use too; it sets `gControlNav`
  = 0, calls `UpdateGamepadNavigationFlag` and saves the config. `Destroy` clears the message, the window's pad
  navigation and the suspension.
- **Tests.** `game_pad` (new): host with `gControlNav` 1 and the menu bar open (the owner's config) sends A to `pad0`
  0x8000 in a level with the Co-op window open; the client, started with `gControllers.Port1.HasConfig` 1 and no
  mappings and `gControlNav` 1, clicks `controls-reset` on the title screen (message, saved `gControlNav` 0, default
  P0 keyboard and gamepad A ids, `Port2.HasConfig` 1), then sends A to its slot `pad1` 0x8000 with the window open in
  the level. `game_chat` checks the host's pad A and D-pad right (`pad0` 0x8100, `Thanks!`) and the client's pad Left
  (`pad1` 0x0200, `SAM!: Help!`) with the windows open, the block while the window's cursor is visible, and that pad
  keys leave the window alone in a level while arrow keys and Enter still work. `game_split_pad` presses A with the
  window open in the split level and again after closing it. `coop_menu_test sim`, `coop_lobby_rml_test`,
  `split_test.py` and `menu_test.py --game` (`game_pad`, `game_split_pad`, `game_chat`, `game_lobby`) pass.
- **Boot logo timer (`fox_game.c`, found with `game_split_pad`).** The 1-second timer made in `GSTATE_CHECK_SAVE`
  now calls `Game_LogoWaitDone`: it adds 1 to `gGameState` only while `gGameState == GSTATE_LOGO_WAIT`. A level that
  starts during the logo (a script's clicks in the ImGui draw; the window is drawn over the logo) leaves the logo
  state first, and the blind +1 used to turn `GSTATE_PLAY` (7) into `GSTATE_ENDING` (8): a crash (0xc0000005) or an
  instant return to the title that ended the split. Real play cannot start a level in that first second.
- **Limits.** Real gamepad hardware, the owner's docked `imgui.ini` layout and the F1 menu bar's keyboard navigation
  with `gControlNav` 1 were not tried. The boot logo timer fix was seen through the scripted driver only. A gamepad
  that SDL does not recognise (not in `gamecontrollerdb.txt`) is not helped by any of this: Reset restores the SDL
  gamepad defaults only.

## 16. Synced lobby ship picker: the game's own ships (2026-12-22)

- **Model table.** `src/port/coop/game/ship_model.h/.c` holds the game's own ships that a player can fly in place of
  their Arwing: `COOP_SHIP_MODEL_ARWING` 0, `COOP_SHIP_MODEL_COUNT` 9, `COOP_SHIP_MODEL_PLAYERS` 4 (a static assert
  in `menu_game.c` ties it to `COOP_SESSION_PLAYERS`) and `CoopShipModelInfo {name, asset, scale, offset[3]}`. Ids, names,
  assets (the `__OTR__` name of the display list), scale and offset are: 0 Arwing (no asset; the upstream draw),
  1 Wolfen (`__OTR__ast_star_wolf/aStarWolfStandardShipDL`, 0.80, 0,6,12), 2 Upgraded Wolfen
  (`__OTR__ast_star_wolf/aStarWolfUpgradedShipDL`, 0.62, 0,5,10), 3 Venom Fighter 1
  (`__OTR__ast_enmy_planet/aVenomFighter1DL`, 0.80, 0,3,4), 4 Venom Fighter 2 (`__OTR__ast_enmy_planet/aVenomFighter2DL`,
  0.80, 0,0,6), 5 Attacker 1 (`__OTR__ast_enmy_space/aAttacker1DL`, 0.75, 0,0,20), 6 Bill's ship
  (`__OTR__ast_allies/aBillShipDL`, 0.80, 0,3,4), 7 Katt's ship (`__OTR__ast_allies/aKattShipDL`, 0.95, 0,3,6) and
  8 Versus Arwing (`__OTR__ast_versus/D_versus_300EE80`, 0.85, 0,0,-4); the asset text matches `SHIPS` in
  `tools/coop/ship_swap.py`.
  `CoopShipModel_Count/Name/Info`, `CoopShipModel_Set/Get/ClearAll` and the test-only frame marks
  `CoopShipModel_BeginFrame/MarkDrawn/Drawn` are the API; an unknown id becomes the Arwing and a bad slot is
  ignored by `Set` and reads as the Arwing from `Get`. Custom models stay local mod files where they are; they do not
  go on the wire. Display only: nothing is in the game state, the state hash or lockstep.
- **Protocol 26.** `SESSION_SHIP` (0x001C) adds a u8 ship model to each seat's choice: a client's own choice is 10
  bytes (player, scheme, accent, model, 3-byte primary RGB, 3-byte accent RGB; `COOP_SESSION_SHIP_ONE_SIZE` 10), the
  host's list is 36 bytes (4 schemes, 4 accents, 4 ship models, then per slot 3+3 RGB bytes;
  `COOP_SESSION_SHIP_LIST_SIZE` = `COOP_SESSION_PLAYERS * 9`). `CoopSessionShips.model[4]` is session state shared
  like the colors (`CoopSession_SetShipModel`/`SetSeatShipModel`; same flow: the host holds and sends the whole list
  when any slot changes, a client sends its own once and on change; the join list also goes when only a model is not
  the Arwing). Bad values: the host ends a client on a size other than 10, a slot it does not own, a scheme above 8,
  an accent above 9 or a model above 8; a client ends with `BAD_MESSAGE` on a list of a size other than 36 or a
  scheme, accent or model out of range; a local model above 8 becomes the Arwing. A gone slot goes back to Standard,
  Match primary and the Arwing; a returning player keeps what the host holds. `COOP_PROTOCOL_VERSION` is 26.
- **Menu, lobby and window.** `CoopMenu.shipModel`/`shipModel2` hold each local seat's choice;
  `CoopMenu_SetSeatShipModel` updates them and tells an open session, and `CoopMenu_View` gives `shipModel`/
  `shipModel2`, sanitizing a bad value to the Arwing; each `CoopMenuPlayer.model` comes from the session's list for
  that slot (bad -> Arwing). `Game_SyncShips` (`menu_game.c`) copies `ships->model[i]` into `CoopShipModel_Set` on
  every pre-update tick, and `CoopMenuGame_SessionEnded` calls `CoopShipModel_ClearAll()`. In the title lobby
  (`lobby.c`, `lobby.h`), the Ship row (`COOP_LOBBY_ROW_SHIP_MODEL`, label `SHIP: <NAME>`) sits before the Ship color
  row; `CycleRow` cycles all 9 models (Left/Right or A, wrapping) for local seat 0, the controls line says
  `LEFT RIGHT CHANGE SHIP  A NEXT` and `lobby_rml.cpp` marks the row class `ship-model`. Player lines show every
  player's model between the character and the ship color (short codes `ARW`, `WLF`, `UPW`, `VF1`, `VF2`, `ATK`,
  `BIL`, `KAT`, `VSA` when the line is wider than `LOBBY_TEXT_WIDTH`), and the event line says
  `P<n> CHANGED SHIP TO <NAME>`. The Co-op window's in-lobby ship section (`DrawShipScheme`) has the `ship-model`
  combo ("Ship model") and, for split pairs, `ship-model2` ("2nd player ship model"), entries
  `ship-model-0..8`/`ship-model2-0..8`, and the note `ship-model-note`: "A chosen ship uses its own textures; the
  ship color paints only the Arwing."
- **Saving.** `CoopMenu_SeatShipFormat`/`CoopMenu_SeatShipParse` use the 9-value text
  `scheme,accent,r,g,b,ar,ag,ab,model` for `gCoopShip1`/`gCoopShip2` and the profile seat fields; the old 8-value
  text loads with model 0 (the Arwing), an unknown or negative model becomes the Arwing, and a bad scheme or accent
  becomes the default. `SavedProfile.model[2]` and `SeatColor_Apply(..., model)` (`menu_window.cpp`) carry the choice
  through profile save/load. Account profiles have no model field: `Account_BuildProfile` sends name, picture, ship
  colors and preferred wingman, and `Account_ApplyProfile` keeps the local seat's current model.
- **Drawing.** In `src/engine/fox_display.c`, `Display_ArwingWingsFor(s32 player, ArwingInfo* arwing)` holds the
  Arwing draw and the model branch; `Display_ArwingWings` calls it with -1 for the plain upstream Arwing (title,
  map, ending and team Arwings in `ActorTeamArwing_Draw`, `fox_edisplay.c`). In `GSTATE_PLAY` for a player, the draw
  reads `CoopShipModel_Get(player)` and marks it with `CoopShipModel_MarkDrawn(player, model)`. When the model has
  an asset, it pushes the matrix, translates by the table offset and scales by the table scale in the player's ship
  space, sets the gfx matrix with `Display_SetCullingMode()`, draws the asset's display list and skips the Arwing
  skeleton, wings, guns, face, canopy and ship paint (`CoopShipPaint_Begin/End` and `CoopShipColor_MarkDrawnTwo` are
  not called). The outer `Display_Player_Update` damage display list stays, so the hit flash covers the chosen model;
  shadow, engine glow, contrails and lasers are unchanged. A vehicle's ship color still paints Arwings, the
  Landmaster and the Blue Marine; a chosen model uses its own textures.
- **Damage cues.** `CoopShipModel_DamageCue(flashEnabled, leftTimer, rightTimer, leftBroken, rightBroken, rgba[4])`
  (`ship_model.h/.c`) gives a chosen ship the Arwing wings' damage tints: with the flash on (`D_display_800CA22C`), an
  odd left or right wing flash timer at or below 1000 gives red (255,0,0,255), an odd timer above 1000 gives blue
  (32,32,255,255) (repair), red wins over blue; with no flash a broken wing (`WINGSTATE_BROKEN`) gives a steady dark
  red (176,48,48,255); otherwise no tint. In the model branch of `Display_ArwingWingsFor`, a true cue runs
  `RCP_SetupDL(&gMasterDisp, SETUPDL_34)`, `Display_SetCullingMode()` and `gDPSetPrimColor` with the cue before the
  model display list, the setup the Arwing wing limbs use. `Display_ArwingWingsOverrideLimbDraw` calls the same helper
  for its four wing flash blocks (one wing's timer, 0 for the other), so the red/blue/1000 rule has one owner; a wing
  flash is not gated by `dmgEffect` (only the limb base setup is), and the model branch passes `D_display_800CA22C` as
  `flashEnabled`, the same condition.
- **Previews.** `ship_model.c` holds a 13 x 9 top-view picture of each model 1 to 8 (`sPreview[9][9]` strings of `.`
  and shades `1` to `4`, `sPreviewRgb[9][4][3]`), generated from the placed triangles of
  `ship_swap.compile_swap(..., report_only=True)` (screen x = ship x, screen y = -z), lit from the upper left, four
  hull shades in the ship's own colors; `CoopShipModelPreview_Rgb(model, x, y, rgb)` returns one cell's color
  (`COOP_SHIP_MODEL_PREVIEW_W/H` 13/9; false for the Arwing, an unknown model or an outside cell). Title lobby
  (`lobby_rml.cpp`): one 36 px picture row - a non-Arwing model is drawn in the ship-model row by `AppendModelPreview`
  (4 x 4 px blocks, 52 x 36, inline RGB per hull cell), the row gets classes `ship-model preview` (36 px) and the ship
  color row becomes `compact` (8 px, plain label); the Arwing keeps the painted Arwing picture (`AppendShipPreview`)
  in the tall ship-color row (`ship`) and a plain ship-model row. The second-seat row is always plain. The Co-op
  window draws the same picture with `DrawShipModelPreview(model, cell)` and `DrawPlayerShipPreview(player, cell)`
  (2 px cells) beside every Team preview line; the Arwing keeps the painted color picture.
- **Second seat and window text.** `CoopLobbyView.shipModel2`/`shipPair` come from `menu->shipModel2` and
  `menu->showChoices2`. `COOP_LOBBY_ROW_SHIP_MODEL2` follows the seat 0 row when `shipPair`: seat 0 reads
  `P1 SHIP: <NAME>` in a pair else `SHIP: <NAME>`, seat 1 reads `P2 SHIP: <NAME>`; `CycleRow` and the key handler
  cycle `shipModel2` through `CoopMenu_SetSeatShipModel(menu, 1, model)`; `COOP_LOBBY_ROWS` is
  `COOP_MENU_CHOICES + 5` (8) and `#content.pair` keeps the 10 px player lines, sets rules and message line-height
  8 px and zeroes the bottom margins on `#players`, `#rules` and `#rows`, so 8 rows and 10 px player pictures still
  fit 320 x 240. `View_Player` (`menu.c`, buffer 64) adds ` - <ModelName>`
  after the ship color for a model other than the Arwing; the Rml lobby player line uses the short code when the line
  is too wide. `DrawTeamPreview` puts ` - <ModelName>` at the end of its line (`P2 Sam - Falco - Azure - Venom
  Fighter 2`). `DrawShipScheme` has `ship-mod-note` ("A local ship mod (tools/coop/ship_swap.py) changes only the
  Arwing; a ship chosen here keeps the game's own model."), `DrawAccount` has `account-model-note` ("Your account
  keeps your name, picture, ship colors and wingman. It does not keep the ship model.").
- **View trace and tests.** `CoopView_BeginDraw` (`view.c`) calls `CoopShipModel_BeginFrame()`; the view trace writes
  `models=<player>:<model>,...` after `looks=` (0 for the Arwing, `-` for none; `view_trace.c/.h`).
  `coop_menu_test sim` passes 57 scenarios (`ship_models`: table, API, frame marks, each preview picture with a
  bright and a dark hull cell and eight different pictures, every damage-cue case; `ship_model_menu`: menu state,
  session sync, split pair; `ship_model_saved`: 9-value text and old 8-value / bad values; `ship_model_lobby` and
  `lobby_extras`: row, player lines and event line, plus a split pair's client lobby with `P1 SHIP`/`P2 SHIP` rows
  and independent cycling). `coop_lobby_rml_test` checks the row markup, controls, the model 1 picture pixels and
  classes (`ship-model preview`, `compact`), switching to model 4 rebuilding the picture pixels, the Arwing fallback,
  the split pair rows and `pair` class, a mouse click on the `P2 SHIP` row, a 10 x 10 player picture not clipped in
  the 8-row pair layout and the 7-row layout. `coop_session_test sim` (step 2 build) covers the 10/36-byte payloads,
  model rules, resets and bad values in the `ships` script. `menu_test.py --only game_ship_model --no-build` (40.0 s
  after the audit fixes, Release, drawing on) passes four two-game rounds with host/client models (1,7), (2,3), (4,5)
  and (6,8): all ids 1 to 8 are drawn in both view traces, no `ships=` line carries a color with a model, the hashes
  stay equal on 1795, 1722, 1722 and 1706 frames, and the player line / team preview / `ship-mod-note` checks pass;
  rules, resets and bad values in the `ships` script. `menu_test.py --only game_ship_model --no-build` (39.7 s,
  Release, drawing on) passes four two-game rounds with host/client models (1,7), (2,3), (4,5) and (6,8): all ids 1
  to 8 are drawn in both view traces, no `ships=` line carries a color with a model, the hashes stay equal on 1779,
  1714, 1713 and 1713 frames, and the player line / team preview / `ship-mod-note` checks pass; round 1 also picks
  Gold for the host and pokes a hit (`SF64_COOP_VIEW_POKE=1690:0:hit:1@0`) and checks the hit flash over the Wolfen
  and the shield drop. `game_profiles_presets` (1/1) picks `ship-model-3`, checks `gCoopShip1 ==
  "8,9,17,34,51,68,85,102,3"`, saves and restores the model in a profile across a restart, loads an old 8-value
  text and profile line as the Arwing (`profiles-old`), and checks `ship-mod-note`, the team preview
  `P1 Fox - Standard - Venom Fighter 1` and player lines with the model name; `game_account` checks
  `account-model-note`. Drawn windowed check: eight solo host Corneria runs at 1024 x 768 (`SF64_COOP_TEST_NO_DRAW=0`)
  with `gCoopShip1` set to model 1 to 8, each trace showing `models=0:<id>`; `PrintWindow` pictures show each ship
  at the player's spot in place of the Arwing, in level flight and at a similar size to the Arwing (no placement
  change needed). A windowed host-and-client lobby (Gold Wolfen, Azure Venom Fighter 2) showed the Rml lobby ship
  picture in the `SHIP:` row, the compact color row, abbreviated player lines (`WLF`, `VF2`), the window Team
  preview pictures, `P1 Fox - Gold - Wolfen`, `P2 no character - Azure - Venom Fighter 2`, `ship-model-note` and
  `ship-mod-note`.
- **Limits.** The damage tints (red, blue, broken) were not viewed on screen (unit table and `flash=` trace only);
  the split-pair `P2 SHIP` row and `pair` layout were not viewed in a live window (headless layout test only); the
  `account-model-note` and the `ship-model2` combo were not viewed or driven in the real window; team Arwings or
  wingmen with a chosen model, an old account profile, two PCs, Linux and hand-play remain open.

## 17. Join a Steam game by the host's Steam name (2026-12-23)

- **Field and flow.** The Steam tab's join field is **Host's Steam name** (widget `steam-host-name`, buffer
  `COOP_MENU_STEAM_NAME_SIZE`, 64 bytes) with the button **Join with Steam name** (`join-steam`). `CoopMenu_JoinSteam`
  takes the text as typed: a 17-digit Steam ID goes straight to the Steam transport as before
  (`Menu_JoinSteamHost`); any other text is a Steam name (spaces and tabs around it trimmed, 1 to 64 bytes, no
  control character: `SteamName_Read`), which `Menu_SteamFind` gives to the backend's optional `steamFindHost` on
  the click and then on each idle tick while it returns 0. 1 joins the host ID it returns (`Menu_JoinSteamHost`; the
  lookup's host name goes on the connecting line when Steam has none for the ID); 2 says why and brings the window
  up; a build without `steamFindHost` says "This build cannot join by Steam name."; an empty or too-long name says
  "Enter the host's Steam name."; while a lookup is on its way the status reads "Looking for <name> on Steam...",
  friend requests are not polled, and the next Host/Join/Leave call drops it. A friend's Invite, Join game and
  `+connect_lobby` flows are unchanged.
- **Lobby search.** Steamworks has no lookup from a Steam name to a Steam ID, so a Steam host now creates a public
  lobby (`k_ELobbyTypePublic`, 2) and sets lobby data `starship=coop` and `hostname=<own Steam name, 64 bytes at
  most>` once the lobby exists (`Flat_GotLobbyCreated`, `steam_backend_flat.c`). `CoopSteamFlat_FindByName` asks for
  the lobby list with the string filter `starship=coop`, distance worldwide and 50 results at most, picks the lobby
  whose `hostname` equals the typed name (ASCII letters in any case), a lobby whose `players` data is not full first,
  joins it with the same join call as `+connect_lobby`, reads its owner through `LobbyPump` and returns that Steam ID
  (and the matched host name). A list with no match is asked for again every 500 ms for 5 s (Steam can list a new
  lobby a moment after it is made); no answer at all fails after 8 s. The lobby search exports are optional
  (`searchOps`), separate from the lobby exports. Open Net public rooms use the same public lobby type and mark
  their lobby `starship=opennet` instead, so a join by Steam name does not pick them (friends reach the room through
  the invite/Join game handoff). Calling `CoopSteamFlat_FindByName` with another name than the search on its way
  starts again with the new name (a lobby join already on its way is not taken back); a host lobby that becomes
  ready, or a friend's join request, ends a lookup; `LobbyCreate` refuses while a lobby join is on its way.
- **Tests.** `coop_menu_test sim` has `steam_find` (fake `steamFindHost`: trimmed name, pending ticks and status,
  friend poll held back, host name fallback on the connecting line, failure message and window, ID fallback, bad
  names, build without the lookup, lookup dropped when a session opens) and `steam_bad_input` covers the name rules;
  `menu_test.py --only game_steam` drives the renamed field and button; `coop_steam_test find --library <dll>
  [--name NAME]` creates the lobby and finds and joins it from a second backend on real Steam (first with a wrong
  name, to check the restart on the right name).

## 18. The Steam tab's Public games list (2026-12-23)

- **The list.** Below the Steam join controls the Steam tab has **Public games**: a **Refresh public games** button
  (`steam-refresh-games`), one line for each open game (`steam-public-game-<i>`: `<host> - n/m players - <version>`,
  and ` - Open Net room` at the end for an Open Net public room) and a **Join** button on each line
  (`steam-public-game-join-<i>`). The lines under the button say "Looking for public games...", "No public games are
  open now.", why the list failed, or, before the first load, "Click Refresh public games to see open Steam Co-op
  lobbies and Open Net rooms.". The window asks for the list once when the Steam tab is drawn with Steam OK and no
  list yet; Refresh public games asks again. Opening or leaving a session, or a new Steam check, drops the list so the
  tab asks again.
- **Where the games come from.** `CoopSteamFlat_ListLobbies` asks Steam in two filtered searches, one after the other
  (§19): `starship=coop` (Steam Co-op lobbies, worldwide, 50 results at most), then, while the list has fewer than 16
  entries, `starship=opennet` (Open Net public rooms published on Steam by
  `CoopMenuSteam_OpenNetPresence`, which also sets `hostname` = this player's Steam name, `players` = `n/4` from the
  tick's player count and `version` = the version label; the keys are set until every one of them took, a key
  Steam refused is tried again on the next tick). Full lobbies (`players` data `n/m` with `n >= m`) and
  `starship=opennet` lobbies without `opennet_server` or `opennet_room` are left out. Each entry has the lobby owner
  (the host's Steam ID: Steam's `GetLobbyOwner` when the player is in the lobby, else the `hostid` lobby data key the
  host publishes, §19), `hostname`, `players` (`n/m`, 1/4 when missing) and `version` ("" when missing) from the
  lobby data; an Open Net room also has its `opennet_server`, `opennet_port` and `opennet_room`. Steam's list returns
  the lobby data as of the search; §19 adds live updates through the watch.
- **One search at a time.** `CoopSteamFlat_ListLobbies` returns 0 while the request is on its way (call again on the
  next idle tick), 1 with the list, 2 with `error` (no lobby support, Steam refused the search, or no answer within
  8 s); a call after 1 or 2 starts a new request. While a `FindByName` search waits for Steam's answer the list waits
  too, and a `FindByName` call cancels a pending list wait. A list request or result not yet used is dropped when a
  host lobby becomes ready, a lobby join starts, the lobby closes or a join by name starts (`Flat_ListReset`), so the
  next Refresh asks Steam again. The state lives in `CoopMenu` (`publicGames[16]`,
  `publicGameCount`, `publicGamesLooking`, `publicGamesSearched`, `publicGamesError`) and is polled in `CoopMenu_Tick`
  while idle; `CoopMenu_RefreshPublicGames` starts it and `CoopMenu_JoinPublicGame` joins the row at an index.
- **Join.** A Steam Co-op row joins over Steam by its host ID and host name (`Menu_JoinSteamHost`); the player's own
  Steam ID is refused with the same line as the Steam name join. An Open Net row joins that room on its server and
  port (`CoopMenu_JoinOpenNetRoom`). A row without a host ID, server or room says to refresh the list.
- **Tests.** `coop_menu_test sim` has `steam_public_games` and `steam_list_privacy`; `coop_steam_test list --library
  <dll>` checks the list on real Steam (a Steam Co-op lobby with name, players and version; a live update through the
  watch; the same lobby marked `starship=opennet` with its server, port and room; a full lobby dropped by the watch;
  a friends-only lobby left out); `menu_test.py --only game_steam` checks the section in the real window with no
  Steam library.
- **Limits.** §19 adds live updates, friends-only hosting, the block list and the name check, so player counts and
  versions are kept up to date by the watch. Two real Steam accounts, two PCs, Linux and hand-play remain open.

## 19. Public games list: filtered searches, privacy, moderation and live updates (2026-12-23)

Follow-ups 2, 5 and 3 after §18. It replaces the one unfiltered lobby search and the "values as of the search" limit.

- **Two filtered searches.** Steam has no OR filter, and the unfiltered search over the shared Spacewar app (480)
  could let other projects' lobbies fill the 50 results. `CoopSteamFlat_ListLobbies` now runs two Steam lobby
  searches one after the other: `starship=coop` (worldwide, 50 results at most), then, while the list has fewer than
  16 entries, `starship=opennet`. Each pass keeps only lobbies whose `starship` data is the kind that pass asked for
  (`Flat_ReadLobby`), so a lobby Steam's filter lets through for another kind is dropped. Each pass has its own 8 s
  timeout. A pass's answer is taken from whichever comes first, the `LobbyMatchList_t` callback or the API call
  result of `RequestLobbyList`; the callback twin of an answer that came as a call result is skipped, so it cannot
  pass for the next pass's answer. An Open Net pass that fails keeps the Steam Co-op entries already found. Full
  lobbies, lobbies without an owner and Open Net rooms without a server or room are left out, as in §18.
  `FindByName` keeps its own `starship=coop` search.
- **Host ID in the list.** A row's owner is needed to join it (the Steam transport connects to the host's Steam ID)
  and to match the block list. Steam's `GetLobbyOwner` answers only for a lobby the player is a member of
  (`k_steamIDNil` otherwise), so a public lobby's host also sets the lobby data key `hostid` = its own Steam ID when
  the lobby is created (`Flat_GotLobbyCreated`). `Flat_LobbyOwner` (used by `Flat_ReadLobby` and `Flat_FindAnswer`)
  takes `GetLobbyOwner` when it is not 0 and else parses `hostid`; an entry with neither is left out. `hostid` is the
  host's claim, like `hostname`.
- **Friends-only hosting.** The Steam tab has a **Friends only** checkbox (`steam-friends-only`, CVar
  `gCoopSteamFriendsOnly`, off by default). `CoopMenu_SetSteamFriendsOnly` sets the menu's choice; `CoopMenu_HostSteam`
  passes it to `CoopMenuSteam_Host` / `CoopSteamFlat_LobbyCreate(b, friendsOnly, ...)`, which uses
  `k_ELobbyTypeFriendsOnly` (1) instead of `k_ELobbyTypePublic` (2) and sets no `starship` marker: the lobby is in
  no lobby list and no name search finds it; Steam friends join it from their friends list or an invite. The Steam
  ID can still be typed.
- **Name check.** `Flat_LobbyNameCheck` compares a listed lobby's `hostname` data with the lobby owner's Steam
  persona name (`CoopSteamFlat_Name`). When the name is known and differs, the entry shows the owner's real Steam
  name and `nameMismatch`; the row says " - lobby name differs from Steam name". When the name is not known yet and
  the library has `RequestUserInformation`, the backend asks for it (once per owner until the list is reset) and
  checks the entry again on `PersonaStateChange_t` (callback 300 + 4). `Flat_FindAnswer` skips lobbies whose owner's
  known Steam name differs from the typed name, so a host cannot pass itself off as another player in a join by name.
- **Block list.** The Steam tab keeps up to `COOP_MENU_BLOCKED_MAX` (16) blocked Steam IDs (17 digits) in `CoopMenu`
  (`blockedIds`, `blockedCount`; CVar `gCoopSteamBlocked`, comma separated, loaded at `Setup` and saved after every
  Block or Unblock). Each game row has a **Block** button (`steam-public-game-block-<i>`); the **Blocked players**
  list has an **Unblock** button per row (`steam-blocked-<i>`, `steam-blocked-unblock-<i>`). Blocking takes the
  host's rows out of the shown list at once; every list from the backend is filtered (`Menu_SetPublicGames`), and
  joins to a blocked ID are refused with "You blocked this player. Unblock them before joining their game." in
  `Menu_JoinSteamHost` (join by Steam name or ID, public game row), `CoopMenu_JoinPublicGame` (Open Net row) and
  `CoopMenu_JoinSteamFriend`. The block list is player-side only: it hides games and refuses joins on this PC; it
  does not stop a blocked player joining this player's own game (hosts have friends-only hosting and Steam's own
  lobby controls).
- **Live updates.** `CoopSteamFlat_ListWatch` keeps the list the last `ListLobbies` handed out (`listWatch`). On each
  call it handles Steam callbacks and, every `LOBBY_WATCH_ASK_MS` (2.5 s) when the library has `RequestLobbyData`,
  asks Steam for fresh data of every listed lobby (`RequestLobbyData` and `RequestUserInformation` are optional
  exports; an older library without them still lists). `LobbyDataUpdate_t` (callback 500 + 5; only the lobby's own
  data, `member == lobby`) re-reads the entry (`Flat_ListDataUpdated`): a lobby that filled up, closed, is gone
  (result false) or is no longer an open Starship game leaves the list; a changed entry (players, version, host
  name, owner, room details) replaces it, and `ListWatch` returns 1 with the new list. `PersonaStateChange_t`
  re-checks entries owned by that user (`Flat_ListPersonaChanged`). `ListWatch` returns 0 when nothing changed, 2
  on an error. `Flat_ListReset` (new list, a host lobby ready, a lobby join, a join by name) also drops the watch.
- **Menu side.** `CoopMenuBackend.steamLobbiesWatch` (`CoopMenuSteam_LobbiesWatch`) is polled in `CoopMenu_Tick`
  while the list is shown and Steam is OK; a change replaces the rows, a watch error keeps the shown list and its
  refresh timer. `CoopMenu_PublicGamesShown` (called on every frame of the Steam tab with Steam OK) asks for the
  first list when none was asked for yet, and asks again in the background when the last answer is
  `COOP_MENU_PUBLIC_GAMES_AUTO_MS` (6 s) old; the shown rows stay meanwhile (the view shows "Refreshing public
  games..." while a list is on its way with rows shown, "Looking for public games..." without rows). The backend
  writes to a local copy (`Menu_PublicGamesPoll`), so a refresh on its way never clears the rows; a failed list
  drops the rows and shows the error. `CoopMenu_PublicGamesShown` does nothing when a session is open, Steam is
  not OK or the build cannot list.
- **Tests.** See `tools/coop/README.md`, "Steam Public games privacy, moderation and live updates (2026-12-23)":
  `coop_menu_test sim` (`steam_list_privacy`), `coop_steam_test list --library <dll>` and `menu_test.py --only
  game_steam`.
- **Limits.** Two real Steam accounts, two PCs, Linux, hand-play and a real-library window run remain open. The
  host-side ban is not implemented (the block list is player-side). Name mismatches for owners whose Steam name
  Steam never gives (not a friend, not fetched) cannot be detected yet.

