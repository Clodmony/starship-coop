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
2. Lives: decided in [0007](decisions/0007-lives-and-respawn.md). One shared pool, 2 plus 1 per extra player; the run
   ends when the pool is 0 and the last player goes down.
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

- **Balance choice (item 10).** The host selects Original or Co-op balance before a level start. The choice is the simulation value `gCoopBalance` in the level start values (`src/port/coop/game/balance.h`, value 173), so every game scales the same enemies, bosses and medal hit targets and the state hash matches. Co-op balance multiplies enemy and boss health (including enemy and boss parts an init function sets in `OBJ_INIT` slots, scaled once) and medal hit targets by `1 + 0.5 * (players - 1)` for 2 to 4 players (1.5x, 2x, 2.5x), rounded to nearest for health and up for medal hits. Original leaves all values unchanged. Not scaled in this pass: enemy shot damage/rate.
- **Voice controls and speaking markers (items 3, 8 and follow-ups 2 to 9).** Push-to-talk gates microphone capture on holding V or gamepad L3 (L_TRIG, alone without D-pad); open microphone is the default. The Co-op window or an active ImGui text field blocks ALL capture and radio input, and held keys need a release before they act again. Per-slot mute and volume, `gCoopVoicePrivate`, `gCoopVoicePrivateVolume` and the silence gate `gCoopVoiceGate` apply in playback or capture. Team and private received streams share one stream helper (jitter, radio filter, expiry, mix); the speaking threshold is peak 300 with a 400 ms hold. Team markers are green; private senders heard by the target get a distinct amber `P<n> RADIO -> YOU` line and an amber ship-tag speaker mark. Short local radio beeps sound on private talk open/close and private speech start/end. Markers and beeps are display only; no voice data enters the game state or state hash. The lobby shows `[SPEAKING]`, the game screen shows `P<n> SPEAKING`, and each speaking other player's ship tag draws a small speaker mark beside the name (`view.c`).
- **Private player-to-player radio (protocol version 22).** Works in a level and in the lobby. `T` cycles the local target through the other active players and OFF; holding `T` and pressing 1 to 4 picks a slot directly. Holding `G` talks privately. Gamepad: L3 alone is team talk; L3 + D-pad left/right selects the target, L3 + D-pad down turns it off, L3 + D-pad up holds private talk. `VOICE_PRIVATE` (0x0084, 168 bytes) carries target, sender, sequence, reserved 0 and 164 bytes of IMA ADPCM; `VOICE` uses the same ADPCM body (167 bytes). Host/client routing lives in the pure `voice_route.c` module (transport peers 0 to 2 on a host, peer 0 on a client is the host); the host validates the sender seat and target, sends one copy only to the target's client peer, and plays locally when it is the target. Clients accept private voice only from the host and only for their own seats. All radio input is ignored while the Co-op window is open or an ImGui text field is typing; a held key is not a fresh press. Team and private sequence counters are separate and continue across voice close and reopen. Private frames use separate stream state, full volume (no distance falloff) times `gCoopVoicePrivateVolume`, per-player volume/mute and the radio filter. The HUD and lobby radio line show the target's name and talk buttons, or `RADIO: OFF` for 2 seconds after a change. Target selection is local display state. Nothing enters the game state, state hash or lockstep.
- **Quick radio (item 11).** A fourth quick message `Watch out!` joins the existing three in list order, with D-pad Down. Holding Q in a level opens a small quick radio panel where keys 1 to 4 send the four messages. All quick messages use the existing reliable `CHAT` message.
- **Saved friends, public rooms and Steam handoff (items 2 and 6).** Saved friend names live in the local config CVar `gCoopOpenNetFriends` (display and `[FRIEND]` marking only). Open Net public rooms use the room kit's public room flag, join by room ID, and list by `SEARCH_ROOMS`; they have no password. While hosting a public Open Net room, the menu publishes the server, port and room in Steam rich presence and a friends-only Steam lobby; a friend's Steam join request carries those lobby data keys and the menu hands them to the Open Net public-room join instead of a Steam transport. The Steam tab lists friends from the Steam backend with online and hosting state, and can invite or join one friend directly.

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
  `gCoopName2`/`gCoopPicture2`). `SESSION_SHIP` stays one scheme per client, shared by both seats of a pair. Voice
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
- **Per-seat ship colors (item 11, protocol version 20).** Each local seat has its own scheme (`ownShip[2]`,
  `sentShip[2]`, `CoopSession_SetSeatShip`, menu `shipScheme2` and `CoopMenu_SetSeatShip`). `SESSION_SHIP` sends one
  changed seat per poll; the host updates only that slot.
- **Session record, replay and spectator (item 10).** With CVar `gCoopRecord` on, the lockstep game writes one
  `coop-record-<ticks>-player<N>.sfcrec` file per session in the app folder: a 16-byte little-endian header
  (`SF64REC1`, version 1, self seat, local seat mask), level-start records (level, phase, run, roster, all 184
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

## 10. Mouse aim and microphone monitor (2026-12-20)

- **Mouse aim.** `gCoopMouseAim` (default 0) and `gCoopMouseAimSensitivity` (10 to 300%, default 100) in the Co-op
  window's Settings tab. In a co-op level, `mouse_aim.cpp` reads the window's frame mouse delta, captures the mouse
  while aim is active (releasing it for the Co-op window, typing, menus and fullscreen changes; it drains buffered
  mouse deltas on activation and release so no stale kick is applied), and applies it to local port 0 through the
  pure `mouse_aim.c` helper. The helper uses the N64 dead-zone curve (16, limit 60) by
  encoding the hold stick so small mouse moves still aim, and adds to the keyboard/gamepad base stick. This happens in
  `CoopInput_OnGamePreUpdate` before `CoopInput_RouteSeats`, so the routed pad, `CoopInput_Controller` and lockstep
  carry the same input as a gamepad; co-op off leaves input untouched. No game state, state hash, protocol or
  lockstep data is added.
- **Microphone monitor.** `gCoopVoiceMonitor` (default 0), `gCoopVoiceMonitorRadio` (default 0: off) and
  `gCoopVoiceMonitorVolume` (0 to 100, default 100) in the Settings tab. Captured 16 kHz mono PCM is taken before the
  voice gate, push-to-talk and UI block, optionally passed through the same radio filter (`CoopVoice_RadioFrame`),
  scaled and mixed only into local playback. It works with voice chat off, without a session, and while the Co-op
  window is open; the microphone picker is shown whenever voice chat or the monitor is on. Audio devices open when
  either voice chat or the monitor needs them and close when neither does.
  Monitor audio never enters the send path, voice packets, radio keys, speaking marks, game state, state hash or
  lockstep. Incoming voice is ignored for local playback while voice chat is off. No protocol change.
