# QA

Every PR states the QA level it reached and how. Levels follow Co-op Anything:

| Level | Meaning |
|---|---|
| `none` | Compiles, or nothing was run. Say which. |
| `community-reports` | People played it and reported back, without a test plan. |
| `automated` | A scripted harness drove real game clients and checked shared state. Paste the summary. |
| `verified-playthrough` | A full campaign was finished in co-op, written up with known issues. |

`automated` needs at least two game clients sharing state. A run of one game is `none`, even when a script drove it and
checked its state: the PR says what ran.

Current project level: `automated`. Two real game clients in one session, on one PC, stay equal on every frame through all of Corneria (`python tools/coop/lockstep_test.py`), and, a level per session, from the start to the end of all 17 campaign levels (`python tools/coop/campaign.py`, #28; the route of 2026-11-11 in NOTES.md, with Bolse, Venom (Andross), Sector Y, Zoness and Area 6 finished after the pilot's changes of that day), and Andross' second part, which only Venom 2 leads to, from Venom 2 through the brain and the escape to the ending (`campaign.py --levels venom-2-andross`, #275, 2026-11-12). With four games (`campaign.py --route all --players 4`, #28, 2026-11-16) all 18 levels of the route stay equal on every frame to their end; the tool counts 14, as in Titania, Aquas, Venom 2 and Macbeth two pilots share one spot on more than 5 % of the frames (#345). Not covered with real clients: a level that follows from the one before (each starts as a new game, no route state), a player who goes down (all but Corneria with `gInvincible`), two PCs, Windows, a real network and a Release build. A full campaign was played by hand on two PCs on 2026-11-09 (issue #2); that record is not this one, and its level stays the owner's to enter.

## Test identity

Record with every result: commit hash, ROM version (US 1.0 or 1.1), OS, compiler and version, graphics backend,
number of clients, transport.

## Test plan (to be built in M0 and M2)

1. **Replays (WP-03).** Controller input recorded per game frame and played back. Single-player replays guard the rule
   that co-op off changes nothing: a replay recorded on upstream must give the same per-frame hashes on this fork.
   `python tools/coop/replay.py record <file>` (someone plays, closes the window to stop; with `--frames <n>` it stops
   by itself and nobody has to play) and `python tools/coop/replay.py play <file>` (unattended, exit code 0 on `PASS`).
   Each run gets a fresh folder under `local/`, and `SHIP_HOME` is set to that folder whatever your shell says.
   Recording starts at `GSTATE_START`, after the boot logo; each frame stores a checkpoint (game state, level,
   player 0 state and position, RNG seeds) and playback reports the first frame that differs. Replay files hold raw
   structs: same build and platform only, and they stay in `local/` (made from game play, not shared).
   Only a whole file can pass: `FAIL_NO_FRAMES` is a file with a header and nothing else, `FAIL_TRUNCATED` one that
   ends inside a frame (a recording that was killed can), `ERROR_BAD_FILE` one without a valid header. These win over
   `FAIL_MISMATCH`, and `src/port/coop/test/replay.h` lists every result.
   `python tools/coop/replay_test.py` (unattended, exit code 0 on `PASS`, needs a build with assets) tests the tools
   themselves: it records a short replay nobody plays and plays it whole and damaged through `replay.py`,
   `hash_check.py` and `determinism.py`, with a decoy `SHIP_HOME` that must stay untouched.
2. **State hashes (WP-04).** One hash per game frame over players, object arrays, RNG seeds and key globals. Two
   clients compare hashes; the first different frame is the desync. `SF64_COOP_HASH_LOG=<file>` makes the game write
   one line per frame (`src/port/coop/sync/state_hash.h`): frame, game state, level, total hash and one hash per
   region (players, actors, bosses, effects, items, scenery, sprites, scenery360, shots, misc, rng, globals). Frame 0
   is the same frame as in the replay, so logs from two runs of one replay line up. Pointers are normalised or left
   out, so two runs of the same build give equal logs despite address randomisation.
   `python tools/coop/hash_check.py run <replay>` (unattended, exit code 0 on `PASS`) plays the replay three times:
   two plain runs must give equal hashes on every recorded frame, and a third run with `SF64_COOP_HASH_POKE=<frame>`
   (one bit of game state flipped) must first differ at exactly that frame.
   `python tools/coop/hash_check.py run --players 2 --poke-player 1` does the same with two co-op players and the bit
   flipped in player 2. Without a replay file, `run` and `probe` play input by rule (A every 30 frames, one L into
   all-range with `gDebugJumpToAllRange`), so they need no recording. Such a replay has no checkpoints and reports
   `FAIL_MISMATCH` at frame 0, as does any co-op run, so those runs only have to play through.
   `python tools/coop/hash_check.py probe --players 2` (one game, unattended, exit code 0 on `PASS`): every 200 frames
   of a level the game changes single values, hashes, changes them back and logs what the hash did
   (`SF64_COOP_HASH_PROBE`, `# probe` lines in the log). Each player, parked or flying, must change `players` and
   nothing else; two negative `iwork` numbers must differ; two foreign pointers must not; an active `gScenery360` slot
   must show and a free one must not. Every per-player array the hash covers, all four slots, must show for a player
   in the level and not for anyone else, and so must each co-op slot. Both hashes come from one frame of one process,
   so this does not need two runs to agree. With `--players 1` (co-op off) it checks that single player kept the old
   rules: the arrays that are new in co-op must not show, `gLifeCount`, `gBombCount` and `gPlayerScores` must, in every
   slot.
   `python tools/coop/hash_check.py views` (unattended, exit code 0 on `PASS`) plays one replay with
   `SF64_COOP_TEST_LOCAL_INDEX` 0 and 1, in Corneria's rails and its all-range section: two clients of one session, who
   draw different cameras and must still hash alike on every frame. It names the first differing frame and regions.
   The client with index 1 has also ticked 6 more frames since boot (`SF64_COOP_TEST_SYS_FRAME_OFFSET`, `--skew`):
   `gSysFrameCount` is not simulation state, and two clients of a session do not share it (#129). `--level katina`
   (or a list, or `all`) flies another Arwing level for 2400 frames instead, and `--cvar NAME=VALUE` sets a CVar on both.
   The two clients also render different sample counts per audio update (`SF64_COOP_TEST_AUDIO_SAMPLES` high and low,
   `--audio`), as a radio line follows the voice sequence of the sound thread; the log counts the radio state changes, so
   a run shows that a line was played. In co-op the hash also holds that sequence's clock in a level (#230,
   `src/port/coop/sync/voice_clock.h`), so two games whose radio lines would end on different frames differ from the
   frames after the voice player starts, not only at a radio step. `python tools/coop/hash_check.py slots --level katina,fortuna,corneria` plays a level
   with 1 player and with 2 and fails when co-op holds more than 15 more effect slots (median): the draw code frees nothing
   for leaving the view in co-op (#96), so an effect that only that freed would stay for the whole level (#129).
   `python tools/coop/hash_check.py views --pilot` (#181, unattended, exit code 0 on `PASS`) takes the same two clients
   through the rest of each level: the boss and the end. Per level, one game with 2 players and `gInvincible` starts past
   the intro, and a pilot that reads game state (`src/port/coop/test/pilot.h`, `pilot_aim.h`) flies every player to level
   complete and on to the map or whatever comes next, and writes a replay; the two clients then play it and must `PASS`
   every checkpoint, hash alike on every frame and equal the pilot's game. Every campaign level and the vehicle levels
   by default, or `--level`; level 4 only when `--level level-4` names it, as no menu offers it and two clients differ
   from its first frame (#307); `--mortal` leaves `gInvincible` off. The summary gives per level the result, the
   frames, the frame of level complete and the downs per player; a level the pilot does not finish says so, with the
   frames that were compared, and so does one that ends without its boss's death (`FAILED_ENDS`: Katina's base hit by
   the Saucerer's laser). `venom-2-andross` flies Venom 2 on into Andross' second part, the brain and the escape (#181).
   Like `views` this is one game per run, so it says nothing about two clients over a network: that is
   `lockstep_test.py`, and `campaign.py`, whose two clients also run at the high and low audio sample counts and 6
   frames of boot apart (#181).
   `python tools/coop/hash_check.py builds --debug <exe> --release <exe>` (unattended, exit code 0 on `PASS`) plays the
   same two sections on two Release runs and a Debug run of one commit, and all three must hash alike on every frame.
   `python tools/coop/hash_check.py rates --exe <exe>` (unattended, exit code 0 on `PASS`) does the same across
   `gInterpolationFPS`, which no handshake compares: 30 (no interpolated draw), 60, 120, 144 (not a multiple of the
   game's 30) and 360 (the top of the menu's slider). Vsync is off, because it clamps the rate without a word, and a run
   that did not log the draws its rate asks for fails (`# draws` lines in the log).
   `python tools/coop/hash_check.py draw` (unattended, exit code 0 on `PASS`) plays the same two sections with and
   without `SF64_COOP_TEST_NO_DRAW`, from each of the three starts below, and both must hash alike on every frame, with no
   draws in one and draws in the other (#147). `python tools/coop/hash_check.py base --base <exe>` (unattended, exit code 0
   on `PASS`) plays input by rule through the menus with co-op off on this build and on the build before a change, and they
   must hash alike on every frame.
   `python tools/coop/view_check.py` (unattended, exit code 0 on `PASS`) plays the same two clients with buttons and
   pokes that give the two players different numbers, and checks what each one shows and hears from a view trace
   (`src/port/coop/test/view_trace.h`): camera, shield gauge, bomb counter, cockpit, hit flash, shield bar, sound, pause.
   The trace holds what a client means to show. What reached the screen needs a picture: a game with no window can be
   read back from OpenGL, and such pictures are game art, so they stay local and are deleted after reading.
   `python tools/coop/solar_check.py` (unattended, exit code 0 on `PASS`) plays Solar with the same two clients and
   gInvincible off: both players' shields must fall to the heat, and the hashes stay equal (#200).
   `python tools/coop/hash_check.py diff <a> <b>` compares every column of the two logs, names the first differing
   frame and the regions that differ there. It compares the common frames: read its first line for the two lengths.
   `python tools/coop/desync_report.py diff <a> <b>` (WP-23) does the same for two desync reports, the files a game
   writes into its own folder when two clients went out of step (`docs/coop/PROTOCOL.md`, Desync check): it checks each
   dump against the region hashes in its header, then names the regions that differ and the first value that does, by
   chunk and byte offset. `show <report>` prints one report's header and what its dump holds.
   `python tools/coop/replay.py play <replay> --hash-log` writes a log next to an ordinary playback.
   `python tools/coop/determinism.py <replay>` (WP-02, unattended, exit code 0 on `PASS`) plays the replay once alone
   and then six more times at once, each under a condition that can differ between machines: graphics backend,
   window and frame pacing, audio timing (`SF64_COOP_TEST_AUDIO_SAMPLES`) and C runtime math without FMA3
   (`SF64_COOP_TEST_NO_FMA3`, `src/port/coop/test/switches.h`). Every run's hash must equal the first run's on every
   recorded frame. `--only opengl,no-fma3` picks variants.
   `python tools/coop/full_level.py` (#142, unattended, exit code 0 on `PASS`) is a whole level with 2 players: a pilot
   that reads game state (`src/port/coop/test/pilot.h`) flies Corneria from level start to the map once and writes a
   replay, which two games then play with no pilot, one of them drawing and one not (#147). `gCoopDebugPlayerCount` is the only CVar set, as there is no other
   way yet to have a second player without a session. Both must `PASS` every checkpoint, and their hash logs must equal
   each other's and the pilot's on every frame. A third game flips a bit of player 2 in all-range, and that must show at
   exactly its frame. Each run is one game: this says nothing about two clients.
   `python tools/coop/input_test.py` (WP-14, unattended, exit code 0 on `PASS`) checks who steers whom. `SF64_COOP_TEST_PAD=<file>`
   makes the game attach an SDL virtual gamepad that presses what the file says (`src/port/coop/test/test_pad.h`), so
   the live local controller is tested on the road a real pad takes, with nobody at the controls.
   `SF64_COOP_REPLAY_LIVE_LOCAL=1` makes a replay fly every player but the local one (`src/port/coop/test/replay.h`).
   The `unit` scenario is the only test of a local index other than 0, until the game can have one.
   `determinism.py` runs in real time, as pacing and audio timing are what it varies. Its variant `speed` plays as the
   other tools do, with no frame limit, and has to give the same hash (#137); without a replay file the tool plays input
   by rule, through Corneria's rails into all-range. Tests count frames, so the tools run a game with
   `SF64_COOP_TEST_SPEED=max`, silent and on Linux without a window (`game_env` in `tools/coop/replay.py`). A tool that
   needs wall-clock time keeps real time and says why. At test speed each game frame is drawn once, so frame
   interpolation does not run and those tools cannot see it. `determinism.py` and `hash_check.py builds` and `rates`
   are the tests that play with it on, and `speed` against the base of `determinism.py` is interpolation off against on.
   Most tools do not test the menus, so a game can skip them (#148): `SF64_COOP_TEST_START_LEVEL=<level>` goes straight to
   a level and `SF64_COOP_TEST_START_SKIP_INTRO=1` past its intro too (`src/port/coop/test/start_level.h`). `Start` in
   `tools/coop/replay.py` holds these three, with Corneria's frames, and input by rule counts from when player 0 flies, so
   one rule fits all three:

   | Start | Level frame 0 | Player 0 flies | Who plays it |
   |---|---|---|---|
   | `menus` | 3101 | 4775 | `determinism.py`, `full_level.py`, `join_test.py`, `menu_test.py`, `exit_test.py`, `replay_test.py`, `hash_check.py builds` and `rates`, `wingman_check.py sitout` and `chain` |
   | `level` | 10 | 1684 | `hash_check.py probe`, `player_trace.py rails`, `view_check.py` |
   | `flying` | 10 | 14 | `hash_check.py run` and `views`, `player_trace.py shots`, `lowhealth` and `effects`, `input_test.py`, `wingman_check.py alive` and `down` (in Sector X) |

   A level's intro is real simulation, and only `menus` and `level` run it. `level` from `START_SEEDS` is the game `menus`
   plays, frame for frame: `python tools/coop/hash_check.py start` (#148, unattended, exit code 0 on `PASS`) plays through
   the menus, starts twice in the level from the seeds that game entered it with, and needs the two starts equal on every
   frame and each equal to the game from the menus in every region from level frame 1 on (with `--players 1` but for
   `scenery360`, whose free slots hold what earlier screens left). `flying` is another flight: what it leaves out is in
   NOTES.md, 2026-11-07, #148. `determinism.py`, `full_level.py`, `join_test.py` and `menu_test.py`
   keep the whole path from boot, and fail on a game that started in a level (`hash_check.whole_path_problem`), as
   `replay_test.py` shows for the first two. `builds` and `rates` keep it as well: frame interpolation first went wrong in
   the option menu (#141), and only they play it in Release and at many rates. A replay with checkpoints holds the frames it
   was made on, so it plays from where it was made, wherever the tool's own input by rule would start.
   A test game does not draw either (`SF64_COOP_TEST_NO_DRAW`, #147): its draw code runs, as that is part of the
   simulation, and the renderer gets an empty display list, while ImGui, the window, the swap and the frame limit go on.
   A tool that needs pixels or interpolation asks for them (`DRAWN`, `REAL_TIME`), says why, and fails if it did not get
   them: `determinism.py`, `hash_check.py builds` and `rates`, `exit_test.py`, `version_test.py`. `replay_test.py` shows
   each of those fails without.
   `python tools/coop/test_all.py` (#147, unattended) runs every test here in lanes, on a Debug build or with
   `--config Release` on a Release build in a folder of its own. Exit code 0 only when every step ran and passed.
   Two games that meet over sockets play at 8 times real time (`replay.MEETING_SPEED`), and a client opens its session on
   its own frame 100 (`replay.CLIENT_JOIN_FRAME`, #287): a client whose level start comes in its first 21 frames parts from
   the host at level frame 4 to 9 (22 of 23 runs; from frame 22 on 0 of 50), which a Release build at no frame limit did
   until then, as it plays 1100 frames a second and more. `COOP_TOOLS_MEETING_SPEED=max` runs the `lockstep` step on
   Release in 5m49s against 13m57s (46 of 48 scenarios; `save_own` is intermittent there and `log` is on the clock).
   `save_own` was the audio reset of a level start (#289, decision 0015) and passes 10 of 10 there since; a control run
   turns that off with `COOP_TOOLS_AUDIO_RESET_RUNS_ON=1`, and `COOP_TOOLS_AUDIO_TRACE=1` makes every test game write
   `audio-trace.txt` in its folder (`src/port/coop/test/audio_trace.h`). NOTES.md, 2026-11-13, #289.
   `join` and `menu` stay at 8: their replays are counted in frames and their ping is on the clock. NOTES.md, 2026-11-13.
   A full `test_all.py` run takes 23m26s since #290 (41m37s before): `lockstep` 4 scenarios at a time, the mutation suites in
   a second checkout beside the rest, the `rates` steps with their 5 games at once. NOTES.md, 2026-11-13, #290.
   `python tools/coop/test_all.py --mixed` takes 18m04s (two runs, 56 of 56 steps ok, `coop-off` not run, against 23m47s
   for the same tree on Debug): it builds Debug and Release and plays every step that starts the game on Release, except
   `wingman`, `exit-test`, `builds` and `coop-off`, and the unit tests and loopback tools run in a lane of their own beside
   the others. On Debug alone the lanes do not help (24m46s): the machine is the limit there. A full `menu` failed in
   2 of 2 runs of the old lanes (`game_leave`, a 40 s timer on a loaded machine) and passed in 4 of 4 of these.
   NOTES.md, 2026-11-13, #290 (second part). It was no timer: the games parted at level frame 0 of the restart and the
   client's wait was measured from the wrong time (NOTES.md, 2026-11-13, #293).
   Since the third part `exit-test` plays 4 games at a time (376 s to about
   100 s; 672 of 672 games in 14 runs beside other test runs), the Release build of `--mixed` skips the repository checks Debug's ran (93 s to 65 s), and
   `--base-ref <git ref>` makes `coop-off` build its base itself, so a full run can have it: equal on all 5800 frames
   against `origin/coop` and against the commit before. A whole run with these was not measured here.
3. **Two clients on one machine.** Two Starship processes with their own config, save and log folders (never the
   owner's), connected over loopback, both fed replays. `python tools/coop/join_test.py` (WP-24, unattended, exit code
   0 only when everything passed) takes two or three games from the lobby into a level through the scripted flow in
   `src/port/coop/test/join_driver.h`. Each game starts from other seeds, and its hash log must then equal the host's
   on every frame from the first frame in the level. `control` lets a client keep its own values and must differ.
   `python tools/coop/lockstep_test.py` (WP-22, unattended, exit code 0 only when everything passed) is two clients
   playing one game in lockstep. Each game takes its input from `src/port/coop/test/lockstep_driver.h`, which writes
   port 0, so from there on input goes the road a pad's goes. The hash logs from the first frame in the level and a log of
   every player's input per frame must be equal on every frame; `control` runs the same with no lockstep and must
   differ. `sim` is `lockstep.c` alone in a virtual network, and `python tools/coop/lockstep_mutants.py` shows that can
   fail. The rest are in the tool: steering, three games, pause, what a save or a zero seed could do, a slow client, lag
   through the chaos relay, another input delay, and every way of losing a player, through the join driver and through
   the real menu. `--only vehicles` (#16) plays Titania, Aquas and Macbeth side by side with two clients each: same
   hash, both players driving in Titania and Aquas, the client's player parked in Macbeth (`--levels` picks some). `--only full` flies all of Corneria with a pilot on each client, repeats the flight with plain games,
   and flips a bit on one client, which must show at exactly its frame. Its log feeds `--only menu,release,rates,audio
   --feed <log>`: the same flight through the real menu, on a Release build, and with the clients at different
   `gInterpolationFPS` or audio sample counts.
   The desync check (WP-23) is tested there too: `desync_sim` is `desync.c` alone in a virtual network
   (`tools/coop/desynctest`), and `python tools/coop/desync_mutants.py` shows that can fail. `desync` flips a bit of
   player 2 on one client, on rails and in all-range: both games must write a report naming that frame, the pair and
   the region `players`, end the session within a few frames with the text for the player, and `desync_report.py diff`
   on the two reports must name `gPlayer[1]`. `desync_three` does it with a third game that stays in step, and
   `desync_control` with `SF64_COOP_TEST_NO_DESYNC_CHECK`: the hashes differ and nobody says so. The poke in `full`
   is checked the same way, and every scenario that compares two games also checks that neither wrote a report.
   `python tools/coop/campaign.py` (WP-32, #28, unattended, exit code 0 when every level passed) is the campaign with
   two real clients: per level a host and a client through the join driver, the level started as the lobby's
   "Start at" does (#211), a pilot on each client flying its own player (`SF64_COOP_LOCKSTEP_PILOT`) and `gInvincible`
   on both unless `--mortal`. The levels run in the order of a route (`--route blue|red|owner|all`, the map's paths in
   `fox_map.c`, or `--levels`), each as a session of its own, so no route state goes from one to the next: lives,
   score, lasers, team shields and medals start as for a new game. A level passes when the two games are equal on
   every frame, hash log and input log, from its first frame to the map or whatever follows its level complete, with no
   desync report, and player 0 reached level complete. One summary at the end: per level the result, the frames
   compared, the frame of level complete and the downs per player. `venom-2-andross` (#275) is Venom 2 and the level
   its clear jumps into, Andross' second part: the brain, then the escape through a maze to the trigger at its exit
   and the ending; the escape's start, a level complete of its own, does not count. A game over ends a level's run.
   `--lock <file>` holds an flock for each level's
   session, so other tests on the PC take turns. This is not the hand-played campaign of 2026-11-09 (issue #2), the
   only `verified-playthrough`: no level here follows from the one before.
4. **Network conditions (WP-27).** Lag, loss and reordering between the clients with a chaos relay, as in the hub's
   [network chaos testing](https://github.com/cranebeaker/coop-anything/blob/main/playbook/network-chaos-testing.md).
   The transport on its own already runs through that relay: `python tools/coop/net_test.py` (WP-20), which needs a
   configured build directory but no ROM. `python tools/coop/chaos_run.py` (WP-27, #25, unattended, exit code 0 when
   every run passed) does the same with real game clients: per profile of `chaos/profiles.json` and per seed (default
   1, 2 and 3), one session over loopback with the client's datagrams through the relay, a pilot on each client flying
   Corneria from its intro (6000 lockstep frames by default, `--frames`). Lockstep stamps every input with its frame,
   so the flight is the same at any lag: a run passes when both games reach the last frame equal on every frame, hash
   and input logs, with no desync report, and equal to the first passing run. Per run it reports the frames and the
   time held, the longest single hold, resends, ping, what the relay dropped and duplicated, and where a session that
   broke ended, with the profile and seed that repeat it. `--profiles`, `--seeds`, `--lock <file>`.
   Whether those scenarios can fail at all is checked by `python tools/coop/net_mutants.py`: it breaks one behaviour
   of `net_core.c` at a time and requires the named scenario to fail (#44). Run it after changing `net_core.c`.
   `python tools/coop/session_mutants.py` does the same for `session.c` and `session_test.py` (#55; `test_all.py` runs
   it), and `python tools/coop/session_test.py --asan` runs the session tests under AddressSanitizer and UBSan (`test_all.py`
   does, on Linux); `session_mutants.py --asan` shows that run can fail. `python tools/coop/net_test.py --asan` does
   the same for the transport tests (#75; `test_all.py` does), and `net_mutants.py --asan` shows that run can fail
   (#92).
   The Steam relay transport (WP-26) runs without Steam: `python tools/coop/steam_test.py` puts it on a fake of
   `ISteamNetworkingMessages` in a virtual network (no SDK, no ROM, no sockets), with the chaos relay's profiles, and
   then runs its real backend on a mock Steam library in two processes. `--asan` runs it under AddressSanitizer and
   UBSan, and `python tools/coop/steam_mutants.py` shows the scenarios can fail. This proves the transport keeps its
   promises under the rules Steam documents, not that Steam behaves that way. A real run takes two PCs and two Steam
   accounts, so it is the owner's to start: `python tools/coop/steam_test.py --live host --library <steam library>`,
   then `--live client --library <steam library> --connect <the SteamID the host printed>`. Its result files hold
   SteamIDs, so they stay in `local/`. On real Steam (2026-12-18), with Steam running and logged in and a
   `steam_api64.dll` from a game installed on this PC, `coop_steam_test.exe open --library <that dll>` printed
   `open: OK <SteamID>`: the library loads, Steam starts as app 480 and the account's SteamID is read (NOTES.md).
   The Co-op window's Steam controls are wired to the real backend (`src/port/coop/ui/menu_steam.c`; on by default with
   networking, `USE_STEAM_RELAY`): `menu_test.py sim` tests them with a fake Steam backend (Check Steam and your Steam
   name, the Steam ID when Steam has no name, the missing-library, not-running and failed lines, bad and own IDs, bad
   Steam names, Host on Steam, Join with Steam ID, Join with Steam name (the lookup on the ticks, the looking status, a
   found host, a failed lookup and its line, a build without the lookup), the host's Steam name in the join line,
   invite and Steam section with the Steam ID as fallback, coming back over Steam with the saved host Steam ID, and a
   build without Steam), and `menu_test.py --only game_steam` opens the real Co-op window on a PC without Steam next
   to the game and checks the Steam section's line and clicks (it stops at once, with a message, if a Steam library
   sits next to the exe: move it away first). With a
   copy of the game and a real `steam_api64.dll` next to it, Steam is asked at the game's first tick while the Co-op
   window stays closed until it is opened, the window shows your Steam name, Host on Steam hosts and the top block
   shows your Steam name with the copy buttons (done on this PC with the menu driver, NOTES.md).
   `coop_steam_test.exe overlap --library <dll>` opens two backends at once (as a Steam rejoin does), closes the first
   and checks the second still reads its Steam ID and clock (done on real Steam). Friends and lobbies: a Steam host
   asks Steam for a public lobby (with its host name in the lobby data) and **Invite friends** opens Steam's invite
   window; a friend's "Join game" from the Steam friends list (or an accepted invite) joins the lobby's owner by his
   Steam ID. A join by name searches Steam's public lobby list for the host's Steam name (`CoopSteamFlat_FindByName`,
   `CoopMenuSteam_FindHost`): `coop_steam_test.exe find --library <dll>` creates the lobby, finds and joins it from a
   second backend by the host's Steam name and checks the owner is this account (done on real Steam, NOTES.md). With no session open, the
   menu asks Steam at its first tick and polls for a friend's request from then on, so the Co-op window does not have
   to be opened first; a request brings the window up by itself. `menu_test.py sim` tests both through the fake Steam
   backend (`steam_friends`, and `steam_friends_start` for the request without the window opened first),
   `coop_steam_test.exe lobby --library <dll>` creates a lobby
   and calls the invite window on real Steam (printed `lobby: OK` and `invite: OK`), and the real window on this PC
   showed the Invite friends button and clicked it with no error. The app ID is a setting: `gCoopSteamAppId` in the
   config (0, the default, is automatic: Steam's own app when Steam starts the game, with no steam_appid.txt written,
   else 480 Spacewar; a nonzero value runs as that app ID on every launch); `coop_steam_test.exe open --app-id N`
   checks both paths. The game reads Steam's `+connect_lobby <lobby>` launch argument (a friend's "Join game" or
   accepted invite while the game was not running): it joins that lobby on its idle ticks once Steam is OK, reads its
   owner and leaves it, and the Co-op window comes up for the join or why it failed; with Steam not OK the window
   comes up once with the Steam line and the lobby stays pending (`CoopMenu_JoinSteamLobby`, tested in `sim`'s
   `steam_lobby` and in the real game by `game_steam_lobby`; on real Steam the nonexistent-lobby failure was run and
   `coop_steam_test.exe lobby-join --library <dll>` created a lobby, joined it by its ID from a second backend and
   read its owner, NOTES.md). While a Steam session is open, friends see the player count and game version: the rich
   presence `status` (`Hosting on Steam, N of 4 players - <version>` on the host, `In a Co-op game on Steam, N of 4
   players - <version>` on a client) and, on the host, the lobby data `players` (`N/4`) and `version`;
   `coop_steam_test.exe presence --library <dll>` reads this account's Steam name, sets the rich presence, creates a
   lobby, sets its data and clears the rich presence (done on real Steam), and `sim`'s `steam_presence` checks what
   the menu tells the backend on each tick and after the session ends. The two-PC `--live` run and a session over
   Steam in the game are the checks still open.
5. **The co-op menu (WP-25).** `python tools/coop/menu_test.py` checks the menu layer with no game: `sim` on the real
   session in a virtual network, `udp` over real sockets, `relay` through `tools/coop/relay_server.py` with a room code.
   `game_relay` runs the real windows through `tools/coop/relay_server.py` with a room code, checks the relay and room,
   copies the invite and room code, gets the missing-room error, and has a client take over the room after the host
   leaves. `game_steam` opens the real Co-op window with no Steam library next to the game: the menu asked Steam at its
   first tick, opening the window asks again, the Steam section shows the missing-library line, a bad host Steam name is
   refused, and Check Steam, Host on Steam and Join with Steam name (by name and by ID) are clicked and checked (it
   stops at once, with a message, if a Steam library sits next to the exe); `game` checks that the window stays closed at boot while Steam is asked; `game_steam_lobby`
   starts the real game with `+connect_lobby <id>` and no Steam library: the window comes up by itself with the
   missing-library line, stays closed after closing, and a bad lobby ID leaves it closed.
   `sim` also has `steam_friends`: Invite friends from a Steam host, a friend's join request from the Steam friends
   list, and their failure lines through the fake Steam backend; `steam_friends_start`: a game whose Co-op window
   was never opened asks Steam on its first tick once, polls for a friend's request from then on, joins the friend's
   Steam game, and the window comes up by itself for the request and for a failed one, once; Steam not running at the
   first tick is asked once, polls nothing and leaves the window shut; a build without the Steam friends calls asks
   nothing; `steam_presence`: each tick of a Steam session tells the backend who hosts and the player count (0 while
   a client connects or comes back, 2 once it is in on both sides, 1 on the host after a client leaves), a build
   without the call ticks and stays in its session, and nothing is told after the session ends; and `steam_lobby`: `CoopMenu_JoinSteamLobby` takes 1 to 20 digits only, the tick joins the lobby, reads
   the host and brings the window up once, a failed lobby join or a build without the lobby call says why and
   clears the lobby, Steam not OK at the first tick brings the window up once and keeps the lobby pending until
   Steam is OK, and a session the player opens drops the pending lobby. `relay_server_test.py` tests the relay server's
   control replies and HTTP admin tools without a game. `python
   tools/coop/menu_test.py --game` starts three real
   games with `SF64_COOP_TEST_MENU=<folder>` (`src/port/coop/test/menu_driver.h`), clicks the real ImGui widgets through
   ImGui's input queue and reads back what each window holds, so it needs nobody at the screen. Its `game_level` and
   `game_level_map` scenarios (#126) go on to the Start button and compare the state hash logs from the first frame after
   `Play_Init`, as `join_test.py` does. Its `game_platform` scenario reads what the menu shows both players for a
   platform warning (decision 0010), against `coop_session_test` as the other side, because two games on one PC never
   differ in platform. Its `game_leave` scenario (#132) has player 2 leave during a level, checks that the level starts
   again for the two who stay (the session survives), has player 3 leave and checks that the session then ends while
   every game keeps running (lockstep, #160), then holds a second session in the same games, starts
   a level again and checks that all three players stay past the time-out. `game_level` and `game_leave` print the
   longest stall of the session tick that any game saw. Neither says how the window looks.
6. **Regression per bug.** Every desync fix comes with the replay that triggered it; every transport fix adds a
   break to `tools/coop/net_mutants.py`, every session fix one to `tools/coop/session_mutants.py`.

Running tests must never use or modify the owner's own `starship.cfg.json`, saves, `mods/` folder or running game.

## Results

Newest first. One block per run that matters (a milestone, a release, a QA level change).

```
date:       2026-12-19
commit:     working tree on 68418ad9 (follow-up items 2, 6, 8, 10 and 11; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; coop_menu_test, coop_open_net_test, coop_steam_test
            and voice_test from the same tree; simulated backends for Steam and Open Net in the menu test, real
            open-net server with the room kit on loopback (127.0.0.1) for open_net_test
what ran:   cmake --build build/x64 --config Release --target Starship coop_menu_test coop_open_net_test coop_steam_test coop_session_test
            (session_test objects rebuilt fresh after COOP_LEVEL_START_VALUES changed to 184)
            python -I tools/coop/menu_test.py --no-build (sim 48 scenarios, udp, relay)
            python -I tools/coop/voice_test.py (957 checks, including microphone monitor with filter on/off)
            python -I tools/coop/mouse_aim_test.py (18 checks, pure mouse aim stick rules)
            OPEN_NET_SERVER=open-net-server python -I tools/coop/open_net_test.py --no-build --config Release
            python -I tools/coop/steam_test.py --no-build --config Release
            python -I tools/coop/session_test.py --no-build --config Release --only sim,level_start
            python -I tools/coop/menu_test.py --only game_voice_settings,game_start_level,game_steam,game_chat
                --no-build --config Release --exe build/x64/Release/Starship.exe
result:     automated. PASS. coop_menu_test sim 48/48 scenarios (new follow_ups scenario: balance scaling, one Join
            Open Net field routing a room ID or an invite code, four quick messages, public Open Net host/join-by-ID
            and host callback requirement, Steam friends list state, invite friend, one-click Open Net friend join and
            Steam-lobby handoff); udp and relay scenarios PASS; voice_test 678 checks, 0 failed; open_net_test real
            loopback PASS including public room listed by SEARCH_ROOMS and joined by room ID with datagrams both
            ways; steam_test 45/45 scenarios; session_test sim and level_start PASS after session_test.py
            LEVEL_VALUES was updated to 184 and the session test target was rebuilt fresh; game_voice_settings PASS
            (push-to-talk, mute and per-player volume widgets save and reload, microphone picker and radio filter as
            before); game_start_level PASS (host balance choice Original and Co-op balance, no balance control on the
            client, two games equal on 1452 frames from Meteo); game_steam PASS (Open Net tab public room, room
            browser, saved friend name control, a 16-digit room ID in the Join Open Net field reaches the room-ID
            join and gives the server message, Steam section as before); game_chat PASS (Watch out! button and D-pad
            Down, four D-pad quick messages with the window closed, hashes/chat as before).
            Not checked: UI widgets and markers looked at on a screen by a person, voice audio heard, quick radio
            Q+1..4 keys sent in a real level, two-PC Steam or Open Net run, real Steam friends list with Steam
            running, public rooms over the internet.
```

```
date:       2026-12-19
commit:     working tree on 68418ad9 (audit fixes for the lobby ship preview and microphone picker; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree (Starship.exe md5 9da22a1046f7cd148ecd7868aa59e5d1);
            game archive ROM US 1.1 (94F1D5A7); coop_menu_test and coop_lobby_rml_test from the same tree; one real game
            through the menu driver for the Settings scenario (no drawing)
what ran:   cmake --build build/x64 --config Release --target Starship coop_menu_test coop_lobby_rml_test
            build/x64/coop-menu-test/Release/coop_lobby_rml_test.exe
            build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python -I tools/coop/voice_test.py
            python -I tools/coop/menu_test.py --only game_voice_settings --no-build --config Release --exe
            build/x64/Release/Starship.exe
            python -I tools/coop/save_merge_test.py
            python -I tools/coop/check.py
result:     automated. PASS. coop_lobby_rml_test PASS: the preview box has no background color, every pixel's computed
            color matches the shared 13 by 9 pattern in ship_color.c (grey hull, dark cockpit, scheme trim), the
            preview is 26 by 18 with 117 pixels, the color name follows it, and the trim color changes from Gold to
            Azure with the scheme; coop_menu_test sim 47/47; voice_test 663 checks, 0 failed; game_voice_settings PASS
            in 2.2 s (unknown saved microphone shown as not found, System default clears it, radio filter saves off and
            on, volume and status shown); save_merge_test 19 cases, 17/17 mutants; check.py ALL OK.
not run:    a screen view of the lobby preview or the Settings widgets; listening to the radio filter or a real
            microphone; a real voice session; two PCs; Linux; a co-op-off build; full lockstep suite and test_all.py.
```

```
date:       2026-12-19
commit:     working tree on 68418ad9 (lobby ship preview, microphone picker and radio voice filter, earned planet
            events; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree (Starship.exe md5 13b354aede7198ec50d36c4d5653e73e);
            game archive ROM US 1.1 (94F1D5A7); coop_menu_test and coop_lobby_rml_test from the same tree; two real games
            on one PC over loopback through the join driver/menu driver (no drawing)
what ran:   cmake -S . -B build/x64; cmake --build build/x64 --config Release --parallel 10 --target Starship
            coop_menu_test coop_lobby_rml_test
            python -I tools/coop/voice_test.py
            python -I tools/coop/save_merge_test.py
            build/x64/coop-menu-test/Release/coop_lobby_rml_test.exe
            build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python -I tools/coop/menu_test.py --only game_voice_settings --no-build --config Release --exe
            build/x64/Release/Starship.exe
            python -I tools/coop/lockstep_test.py --no-build --speed max --config Release --exe
            build/x64/Release/Starship.exe --only save_kept_host_had,map_saves_host_full
            python -I tools/coop/lockstep_test.py --no-build --speed max --config Release --exe
            build/x64/Release/Starship.exe --only other_bosses
            --levels granga,shogun,crusher,sarumarine,bacoon,spyborg,vulkain,goras,macbeth,bolse
            python -I tools/coop/check.py
result:     automated. PASS. coop_lobby_rml_test PASS: the ship color row has a 26 by 18 preview of 117 2-pixel pixels
            and one cockpit pixel, the color name follows it, and the preview class changes ship-2 to ship-4 with the
            color; coop_menu_test sim 47/47; game_voice_settings PASS in 2.1 s (voice checkbox on saves 1; the
            microphone picker shows an unknown saved device as `Missing Mic (not found)` and System default clears
            gCoopVoiceInput to empty; the radio checkbox defaults on and saves 0 then 1; volume slider and status line
            are shown; a click on the checkbox words failed first and was fixed by drawing the label as part of the
            ImGui checkbox); voice_test 663 checks, 0 failed (packet layout and rejects, distance gain, jitter buffer,
            radio filter band-pass, DC and 7 kHz cut, soft saturation bounds and reset); save_merge_test 19 cases and
            17/17 mutants; lockstep save_kept_host_had (equal on 11741 frames, 22 s) and map_saves_host_full (equal on
            12349 frames, 22 s): the client keeps Corneria's clear and played flags when the host already had them,
            and not the host's Meteo; other_bosses PASS 1/1 (all ten runs, 327 s): granga 5700 frames, shogun 5700,
            crusher 19000, sarumarine 19000, bacoon 9000, spyborg 13000, vulkain 12000, goras 11000, macbeth 12000,
            bolse 3200 (3071 cannon frames, 36840 cannon checks, 12 before the cannons update, 480 stale-slot checks),
            every run with equal hashes and its nearest-human checks holding; check.py ALL OK.
not run:    a screen view of the lobby preview or the Settings widgets; listening to the radio filter or a real
            microphone; a real voice session; two PCs; Linux; a co-op-off build; full lockstep suite and test_all.py.
```

```
date:       2026-12-19
commit:     working tree on 68418ad9 (drawn look check for every ship color; no source change; uncommitted)
identity:   Windows x64, existing MSVC Release build of this working tree (Starship.exe md5 6777eb1e22d2f535e8aae62f93d08144);
            game archive ROM US 1.1 (94F1D5A7); drawn runs (SF64_COOP_TEST_NO_DRAW=0), real Co-op windows with
            the menu driver, host window topmost, client Falco Azure; host scheme set per run by a temporary local
            test edit (not kept in the tree); screenshots taken from the screen every 200 ms
what ran:   python tools/coop/menu_test.py --only game_ship_color --no-build --config Release --exe
            build/x64/Release/Starship.exe   (temporary edit, CAPTURE_SCHEME=1,3,4,5,6,7)
            python -I tools/coop/check.py
result:     automated, PASS. game_ship_color drawn runs 6/6: host Crimson 1705 frames, Emerald 1699, Azure 1703,
            Violet 1699, Teal 1699, Rose 1720; client Azure in all; both view traces show ships=0:<scheme>,1:4 and both
            games keep the same hash. Screenshots of the Arwing close-up and the in-level ships were looked at for
            Standard, Crimson, Gold, Emerald, Azure, Violet, Teal and Rose. Each non-Standard scheme recolored the
            wing trim, wing light and Fox emblem blue parts with no blue left: Crimson red, Gold gold, Emerald green,
            Azure light sky blue (lighter and more cyan than Standard's deeper blue), Violet purple, Teal aqua and
            Rose pink. Wing pixel hues matched the preview hues: Crimson 0, Gold 49, Emerald 140, Azure 204-206,
            Violet 276-281, Teal 176 and Rose 327-328 degrees (Standard 216-218). No color looked wrong, so no source
            file changed. check.py ALL OK.
not run:    two PCs; relay or Steam; Landmaster and Blue Marine (still Standard); split-screen ship colors; a person
            playing; Linux; a co-op-off build.
```

```
date:       2026-12-19
commit:     working tree on 68418ad9 (Open Net server helper, Star Fox lobby look and gamepad color pick, Arwing recolor;
            uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); coop_menu_test and
            coop_lobby_rml_test from the same tree; real Co-op windows with the menu driver, drawn runs for screenshots
what ran:   cmake --build build/x64 --config Release --parallel 10 --target Starship coop_menu_test coop_lobby_rml_test
            python -I tools/coop/open_net_server_test.py
            build/x64/coop-menu-test/Release/coop_lobby_rml_test.exe
            build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python -I tools/coop/package_test.py
            python -I tools/coop/menu_test.py --only game_lobby,game_ship_color --no-build --config Release --exe
            build/x64/Release/Starship.exe
            python -I tools/coop/check.py
result:     automated, PASS. open_net_server_test 5/5 (find order, command line, pinned source URL, printed help, --check);
            no network and no build. coop_lobby_rml_test PASS (DOM text and classes, ship row kind and controls, row
            clicks). coop_menu_test sim PASS 47 scenarios, including Left/Right on the Ship color row only and wrap at
            both ends. package_test PASS 38/38 (open-net-server.py copied from the helper, README names it and 36100).
            menu_test.py: game_lobby PASS (D-pad down + A = Slippy, D-pad right = Crimson; C-down twice + A = Peppy,
            stick left = Rose; host Start on the pad starts the level on all 3 games); game_ship_color PASS drawn on
            purpose (SF64_COOP_TEST_NO_DRAW=0 so the Fast3D interpreter runs the override commands; host Gold, client
            Azure; both view traces draw ships 0:2,1:4 and the state hashes stay equal on 1699 frames, 9.7 s). check.py
            ALL OK (682 COOP: markers).
            Screenshots of drawn windowed runs (made with temporary test changes for a pause and window order, not kept
            in the tree) were looked at: the lobby draws its navy starfield, gold corners,
            blue header with red accents and gold title, player rows with color swatches (Slippy Crimson, Peppy Rose),
            gold selected Ship color row, leave row and footer controls without overlap once divs were given display:block
            and the unused row-6 was removed; a host with Gold drew its Arwing with gold wings and yellow wing lights where
            the Standard ship is blue. The first build wrote both G_REGBLENDEDTEX entries to one Gfx slot (the
            gSPRegisterBlendedTex macro in this tree) and a drawn run faulted in the Fast3D interpreter; after writing
            both entries by hand, a drawn game_ship_color run passed (4098 frames) and the clean drawn scenario passed
            (1699 frames).
not run:    a server started by the helper with two games or two PCs; internet/NAT; Linux; a co-op-off build; a real
            gamepad; the Azure client's own ship in a screenshot (the topmost window showed the host or client view); the
            other six ship colors; Landmaster and Blue Marine; a drawn Debug build; relay or Steam with recolor; a full
            menu_test.py --game run with every scenario; a person playing the lobby by hand.
```

```
date:       2026-12-19
commit:     working tree on 68418ad9 (real Open Net loopback transport test; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; real undecuple/open-net server built from source at
            commit 30d8ceb7 with Go 1.27.5 on 127.0.0.1; coop_open_net_test from the same tree (no fake backend)
what ran:   cmake --build build/x64 --config Release --target coop_open_net_test
            python -I tools/coop/open_net_test.py --server <open-net-server.exe> --config Release --build-dir build/x64
            python -I tools/coop/check.py
result:     automated, PASS. The server ran on loopback with -addr 127.0.0.1:<free> -http "" -db off -relay -log-level
            debug. Its log showed hello comm_id=STARFOX_0001, room created max=4, room access mode=1 (invite-only),
            join member=2, disconnect CLIENT, join member=3 to the same room, and room closed at host exit. The real
            wrapper hosted the invite-only room, joined by its 8-character room code, reached CONNECTED on both sides,
            and passed reliable and unreliable datagrams both ways with the same bytes, including a 1176-byte
            (COOP_NET_MAX_MESSAGE) reliable datagram host to client. Closing the client made the host see DISCONNECTED
            with COOP_NET_END_CLOSED while the host room stayed READY with the same code; a second client joined the same
            room with the lower-case dashed code (s1qy-maen), reached CONNECTED, and exchanged reliable and unreliable
            datagrams both ways again. Loopback runs passed (for example rooms S1QY-MAEN, FQJK-ECV1 and 35NY-7RSH);
            check.py ALL OK (683 COOP: markers).
not run:    NAT or UDP punching across routers; two PCs or the internet; the relay fallback path (server had -relay but
            loopback links used direct UDP); Linux; a Debug build; the Open Net tab drawn or clicked in a real game
            window; a co-op-off rebuild; server versions later than the tested commit.
```

```
date:       2026-12-19
commit:     working tree on 68418ad9 (Open Net room kit transport, optional beside relay and Steam; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; coop_menu_test/coop_session_test/coop_lobby_rml_test from
            the same tree; simulated Open Net backend in the menu test (no real open-net server or sockets)
what ran:   cmake --build build/x64 --config Release --target Starship coop_menu_test coop_session_test coop_lobby_rml_test
            build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            build/x64/coop-session-test/Release/coop_session_test.exe sim
            build/x64/coop-menu-test/Release/coop_lobby_rml_test.exe
            python -I tools/coop/session_mutants.py --check
            python -I tools/coop/check.py
result:     automated, PASS. Open Net is an optional transport under CoopNetCore: the undecuple/open-net room kit
            (vendored client commit 30d8ceb7, MIT; server separate) carries CoopNetCore datagrams through an invite-only
            room with punching and relay fallback; our handshake, lockstep and checks are unchanged; the room kit compat
            key is neutral so our SESSION_HELLO names build/ROM/CVar mismatches. The Co-op window has an Open Net tab
            beside Play, Steam, Relay, Split and Settings; the Play default and Relay tab and methods are unchanged.
            coop_menu_test sim: PASS, 47 scenarios (43 before plus open_net_bad_input, open_net_host_join,
            open_net_rejoin, open_net_errors): server parse and default port 36100, player names, room-code aliases,
            waiting host then room code and invite, join and leave, status, error lines (missing code, not found, full,
            kicked, incompatible, name taken, no server, no relay, host closed, server lost; rejoin waits on a missing
            room and a taken name; State/Room reject a non-Open-Net transport). coop_session_test sim PASS (120 lossy
            runs, 2671 datagrams dropped); coop_lobby_rml_test PASS; session_mutants.py --check: all 469 patterns match
            session.c once; check.py: ALL OK (683 COOP: markers).
not run:    a live undecuple/open-net server with the room kit (the vendor preview only compiled; no loopback, NAT, relay
            fallback, real loss or two-PC run); the Open Net tab drawn or clicked in a real game window; Linux;
            co-op-off rebuild; a Debug build; server version compatibility beyond the vendored commit; frame cost of
            the per-poll 4 ms room wait.
```

```
date:       2026-12-19
commit:     working tree on 68418ad9 (RmlUi in-game lobby: display only; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7);
            coop_lobby_rml_test, coop_menu_test and coop_session_test from the same tree; real Co-op games with no
            drawing (menu driver), host and client state hashes and view traces
what ran:   cmake --build build/x64 --config Release --target Starship coop_menu_test coop_session_test coop_lobby_rml_test
            build/x64/coop-menu-test/Release/coop_lobby_rml_test.exe
            build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            build/x64/coop-session-test/Release/coop_session_test.exe sim
            python -I tools/coop/session_mutants.py --check
            python tools/coop/menu_test.py --game --no-build --config Release --exe build/x64/Release/Starship.exe --only game_lobby,game_ship_color,game_level,game_avatar_name
            python -I tools/coop/check.py
result:     automated, PASS. RmlUi 6.2 is fetched under USE_NETWORKING and linked as rmlui_core, with its own bitmap
            font engine (no FreeType or font files), an ImGui draw-list renderer (no textures or layers) and an embedded
            320x240 document; DrawGame adds it over the game image and under the floating ImGui windows. The bitmap
            advances match lobby.c GlyphWidth so the lobby's own wrap still fits; fullscreen mouse capture is released
            while the lobby is active and restored when it hides; mouse clicks are blocked over the Co-op window, the F1
            menu/popup or any other hovered ImGui window. The old title lobby drawing is gone; the pad still goes through
            CoopLobby_Key and a mouse click calls CoopLobby_Choose.
            coop_lobby_rml_test PASS: document load, DOM text/classes, row clicks (including after hide/show and after
            shutdown/setup). coop_menu_test sim: PASS, 43 scenarios, including Choose on Ship color and the disabled Start
            row and ships[] in the view. coop_session_test sim: PASS, 120 lossy runs. session_mutants.py --check: all 469
            patterns match session.c once. game_lobby PASS (17.2 s): 3 players in the lobby, D-pad and C-down picks
            reached the host, host Start on the pad started the level on every game. game_ship_color PASS (9.7 s): host
            Gold and client Azure, both view traces draw ships 0:2,1:4, same hash on 1731 frames. game_level PASS (11.8 s):
            same hash on 1455 frames, Fox,Falco,Slippy,-. game_avatar_name PASS (9.5 s): CAPTAIN picture above the tag,
            FALCO alone. check.py ALL OK (683 COOP: markers).
not run:    a drawn lobby looked at by eye or in a picture; a mouse click in a live game (the RmlUi click path was
            tested headless and the row action by coop_menu_test); Linux; co-op off (USE_NETWORKING=OFF) rebuild; relay
            and Steam; performance measurement of the per-frame draw-list geometry.
```

```
date:       2026-12-19
commit:     working tree on 68418ad9 (first version of ship color schemes: display only; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); coop_menu_test
            and coop_session_test from the same tree; real Co-op windows with no drawing (menu driver), two games from
            different seeds, host and client state hashes; view traces from both games
what ran:   build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python tools/coop/session_test.py --only sim --no-build --config Release
            python -I tools/coop/session_mutants.py --check
            python tools/coop/menu_test.py --game --no-build --config Release --exe build/x64/Release/Starship.exe --only game_ship_color,game_lobby,game_level,game_avatar_name
            python -I tools/coop/check.py
result:     automated, PASS. coop_menu_test sim: 43 scenarios, including the Ship color row (host Start/Ship/Leave, client
            choices/Ship/Leave), A cycling to the next preset, tight player lines with the short ship code and the full
            line when it fits, and host/client scheme sync through CoopMenu_SetShip and the lobby. coop_session_test sim:
            PASS including ship colors (host list on join/change, client's own scheme at once and sent to the host, host's
            own change broadcast, a second client's change, a client back to Standard, a leaving client clearing its
            slot, bad scheme, wrong slot and short message ending a client with BAD_MESSAGE, client bad list ending the
            session; 120 lossy runs). session_mutants.py --check: all 469 patterns match session.c once. game_ship_color
            PASS (10.1 s): host picked Gold (scheme 2), client picked Azure (scheme 4) in the Co-op window; the rows showed
            "Fox - Gold" and "no character yet - Azure" on both sides, both view traces show ships=0:2,1:4, same hash
            on 1730 frames. game_lobby PASS (17.5 s): 3 players, D-pad and C-down picks, host Start on the pad.
            game_level PASS (11.8 s): same hash on 1458 frames, Fox,Falco,Slippy,-. game_avatar_name PASS (9.6 s):
            picture above CAPTAIN, FALCO alone. check.py ALL OK, including 683 COOP: markers. A rebuild once hit an
            empty generated stb_image.h (CMake file(DOWNLOAD) when offline); restored from the local stb_image.h and
            the avatar test passed. game_ship_color compares host and client hashes with the chosen colors; no sync or
            simulation source reads ship_color or SESSION_SHIP.
not run:    Linux; a drawn lobby or Co-op window looked at by eye (swatches and combo were only clicked through the
            menu driver); manual play; the ship colors over relay or Steam (same reliable session lane); a separate
            Standard-colored same-seed hash baseline; visuals outside co-op (the tint is gated on CoopPlayers_IsCoop).
```

```
date:       2026-12-19
commit:     working tree on 68418ad9 (final-clear tests for Boss Rush and Arcade; uncommitted)
identity:   Windows x64, existing MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7);
            coop_menu_test from the same tree; real Co-op windows with no drawing (menu driver), two games per scenario
            from different seeds, lockstep clear and route reports from both games, host and client state hashes
what ran:   python tools/coop/menu_test.py --game --no-build --exe build/x64/Release/Starship.exe --only game_boss_rush_route,game_arcade_route
            python -I tools/coop/check.py
result:     automated, PASS. game_boss_rush_route (7.7 s): 4 stage clears including level 9 on the same frames in
            both games, 3 stage transitions, then both games held GSTATE_MAP at level 9 for at least 300 frames
            with no next stage, the session still open, all route places L1 M1 L2 M2 L3 M3 L4 M4 equal on host and
            client, last route state 4 level 9 phase 1, same hash on 1274 frames. game_arcade_route (30.1 s): 8
            stage clears including level 9 on the same frames in both games, 7 stage transitions, then the map at
            level 9 for at least 300 frames with no next stage, session open, all route places L1..M8 equal on both
            games, last route state 4 level 9 phase 0, same hash on 6260 frames. Both kept only the intermediate stage
            transitions in the co-op log and had the same report clear levels as their stage list. check.py: ALL OK.
not run:    Linux; the real boss ending/escape after the final boss (the driver uses the level's fadeout to the map);
            a drawn map or input on it; the map's mission counter, save update and idle state after Map_Setup_Play
            (the route line is from the first map frame before it); Map_Setup_Play with PLANET_NONE under a sanitizer;
            a full menu_test.py --game run with every scenario; two PCs, a real network or a real gamepad.
```

```
date:       2026-12-19
commit:     working tree on 68418ad9 (player picture above the name over the ship; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); coop_menu_test
            from the same tree; real Co-op windows with no drawing (menu driver), two games per scenario from different
            seeds, host and client view traces SF64_COOP_VIEW_TRACE
what ran:   cmake --build build/x64 --config Release --parallel 10 --target Starship
            python tools/coop/menu_test.py --game --no-build --exe build/x64/Release/Starship.exe --only game_avatar_name
            python tools/coop/lockstep_test.py --no-build --speed max --only player_names,names_four
            python -I tools/coop/check.py
result:     automated, PASS. game_avatar_name (9.4 s): Settings loaded a 4x4 PNG picture and the name Captain; the
            client view trace showed tag 0:CAPTAIN, pics=0, and its tag box was taller than 0.8 of its bar box width,
            so the name and picture were drawn together with the picture above the name; the host showed tag 1:FALCO
            with no pics and a shallow box. player_names passed (7 s) with CAPTAIN and SAM.OK! and the same hash on
            2700 frames; names_four passed (11 s) with no name or bar over another, none on a bar, screen edge, HUD or
            radar (1681 frames per game; same hash on 1728 frames; two or more names on screen on 351, 560, 748 and 681
            frames; moved apart on 96, 184, 172 and 246). check.py: ALL OK.
not run:    Linux; a drawn window or a person looking at the tag; a picture in split screen; two or more pictures on
            one screen; the hits list; reading the Settings preview; a full menu_test.py --game run with every
            scenario; two PCs, a real network or a real gamepad.
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (game modes: Endless survival, Boss Rush, Arcade; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); coop_menu_test
            from the same tree; real Co-op windows with no drawing (menu driver), two games per scenario from different
            seeds, host player trace SF64_COOP_TRACE, lockstep driver SF64_COOP_LOCKSTEP_CLEAR
what ran:   cmake --build build/x64 --config Release --parallel 10 --target Starship coop_menu_test
            python tools/coop/menu_test.py --game --no-build --exe build/x64/Release/Starship.exe --only game_arcade_route
            python tools/coop/menu_test.py --game --no-build --exe build/x64/Release/Starship.exe --only game_boss_rush_route,game_endless,game_boss_rush,game_arcade,game_start_level,game_remember
            python tools/coop/menu_test.py --game --no-build --exe build/x64/Release/Starship.exe --only game_endless,game_split_mode
            python tools/coop/menu_test.py --game --no-build --exe build/x64/Release/Starship.exe --only game_mode_reset
            python tools/coop/menu_test.py --game --no-build --exe build/x64/Release/Starship.exe --only game_endless,game_boss_rush_route,game_arcade_route
            python tools/coop/menu_test.py --only sim --no-build
            python -I tools/coop/check.py
result:     automated, PASS. Final route run: Arcade route 7 stage transitions (levels 1, 5, 14, 16, 13, 7, 9, all
            phase 0), last level 9, same hash on 5882 frames (28.5 s); Boss Rush route 3 stage transitions (levels 2,
            16, 9; phases 1, 0, 1), last level 9, same hash on 1454 frames (8.3 s); both check the full (level, phase)
            log rows. Endless started level 10 phase 0, same hash on 1454 frames (8.3 s; host trace showed level=10 with
            mode=1, all-range); earlier lobby picks Boss Rush level 1 phase 1 (1457 frames) and Arcade level 0 phase 0
            (1454 frames), Campaign start at Meteo (1455 frames) and game_remember passed. game_split_mode: Boss Rush in
            the Split tab started Meteo (level 1 in the trace), Stop ended split and the mode showed Campaign again
            (1.5 s). game_mode_reset: player 2 left an Endless session in Training; the host showed the session-over
            message, kept flying alone and its player trace's game_mode field went from 1 to 0 (Campaign) (2.6 s).
            check.py: ALL OK. (Before the reset fix, gCoopGameMode stayed 1 after the session ended; the earlier route
            pass cleared stages with SF64_COOP_LOCKSTEP_CLEAR and compared levels only.)
not run:    Linux; a drawn window or a person playing a mode; the Endless refill, down, game-over and skipped radio;
            the final stage's clear, ending or game over inside a mode; a full menu_test.py --game run with every
            scenario; two PCs, a real network or a real gamepad.
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (gamepad one-button quick messages in a level; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); coop_menu_test
            from the same tree; real Co-op windows with no drawing (menu driver, one SDL virtual test pad per game),
            host chat trace SF64_COOP_CHAT_TRACE and player trace SF64_COOP_TRACE read by the tool
what ran:   build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python tools/coop/menu_test.py --only game_chat --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python tools/coop/menu_test.py --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python -I tools/coop/check.py
result:     automated, PASS. coop_menu_test sim passes 43 scenarios (unchanged). game_chat PASS (7.5 s): with the
            host's Co-op window closed in Corneria, the host's SDL test pad D-pad Left, Up and Right (6 frames each)
            sent Help!, Nice shot! and Thanks! without opening the window (host window still had no chat-input). New
            host chat-trace rows (state 7) showed CAPTAIN:_Help!, then CAPTAIN:_Help!|CAPTAIN:_Nice_shot!, then
            CAPTAIN:_Nice_shot!|CAPTAIN:_Thanks!; the client's open window showed the three lines in order in
            chat-log. The client's window was then closed in the level and its test pad D-pad Left sent Help!, seen as
            SAM!:_Help! in a new host trace row. The earlier blocked gamepad presses still left pad0 button 0 and left
            the client's chat-log ending at "SAM!: In the level, café!" (no quick message while the window was open);
            after closing the host window, the test pad's A and D-pad right still reached pad0 bits 0x8000 and 0x0100.
            Full menu_test.py --game PASS 17/17; check.py ALL OK.
not run:    Linux; real gamepad hardware or the Win32 XInput path (the SDL virtual test pad stood in); a drawn window
            (the chat box was already drawn and seen before; the chat trace shows its lines).
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (gamepad input blocked from the game while the Co-op window is open or navigated
            in a level; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); coop_menu_test
            from the same tree; real Co-op windows with no drawing (menu driver clicks, keys, ImGui pad commands and
            the SDL test pad's live A/right presses), player trace SF64_COOP_TRACE read by the tool
what ran:   build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python tools/coop/menu_test.py --only game_chat --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python tools/coop/menu_test.py --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python -I tools/coop/check.py
result:     automated, PASS. coop_menu_test sim passes 43 scenarios (unchanged). game_chat PASS: after the in-level
            overlay check, with the navigation cursor still hidden after the mouse click on Start, the SDL test pad's A
            and D-pad right are pressed for 6 frames each and 180 new player-trace rows all show pad0 button 0
            (blocked from the game, including the first press). Tab moves focus to chat-quick-help; with the quick
            messages focused the same A and D-pad right presses again leave 180 new rows at pad0 button 0. A mouse
            click on chat-quick-nice sends "Nice shot!", the Co-op window is closed through the menu bar, and the
            same test pad's A and D-pad right then show pad0 bits 0x8000 and 0x0100 in new trace rows (released and
            reaching the game). Full menu_test.py --game passes 17/17, including game_lobby: the lobby test pad's
            D-pad down, A and C-down picks and Start still reach the lobby with the Co-op windows open. check.py ALL OK.
not run:    Linux; nobody played it by hand; no real gamepad hardware or Win32 XInput pad was pressed (ImGui navigation
            was driven by Tab, game input by the SDL virtual test pad).
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (text chat: Enter opens chat, quick messages, speaker colors and times, window
            navigation by keyboard and gamepad, lower case and a wider font; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); coop_menu_test
            from the same tree; real Co-op windows with no drawing (menu driver clicks, keys and pad commands); drawn
            DirectX 11 windows at real time for the screenshots
what ran:   build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python tools/coop/menu_test.py --only game_chat --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python tools/coop/menu_test.py --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python -I tools/coop/check.py
result:     automated, PASS. coop_menu_test sim passes 43 scenarios, including chat: one advance rule for drawing and
            wrapping (ROM widths, 8 for extra glyphs, 0 for neither), the extra font off until chat_game turns it on,
            cleaning keeps case, punctuation and accents ("hi @ there!", "Café señor, ¿qué tal?"), UTF-8 bytes count
            to the 48-character and 96-byte limits (47 accented letters plus a space and another accented letter does
            not leave a trailing space), the packet length is bytes and a packet with accents round trips, clock text
            HH:MM, speaker colors differ and are stable, and each screen line carries its sender and the byte count
            of "NAME: ". game_chat PASS (4.5 s): two real games with names CAPTAIN and SAM!, lower case and
            punctuation kept ("Hello, Sam! How's it going?", "Hi host, café señor. ¿Listo?"), timestamps and colored
            speakers in both windows, quick button Help! sent to both, Enter with the Co-op window closed opened it
            and put focus on chat-input, Enter in the field sent "sent with enter", 60 typed digits sent the first
            48, Enter with the Co-op window already open and no visible navigation cursor put focus on chat-input,
            Tab reached chat-quick-help, D-pad right moved to chat-quick-nice and A sent "Nice shot!", D-pad right to
            chat-quick-thanks and Enter sent "Thanks!"; in Corneria the host's trace drew "SAM!:_In_the_level,_café!"
            in state 7. Full menu_test.py --game passes 17/17 including game_lobby (test pad picks still reach the
            game with the Co-op windows open). check.py ALL OK.
            Drawn window screenshots looked at (screenshots/coop-chat-window.png, screenshots/coop-chat-ingame.png):
            the session window shows the Message field and Send, the Help!, Nice shot! and Thanks! buttons, and three
            log lines with gray HH:MM times, orange CAPTAIN: and blue SAM! names, and the typed lower case, commas,
            question marks, inverted question mark and accented letters ("café señor. ¿Listo?"). With the Co-op
            window closed in Corneria, the game draws the dark box near the top with two lines: "SAM!: In the level,
            café!" in blue and "CAPTAIN: Nice flying, Sam!" in orange, the rest of the text yellow; the accented é
            and punctuation are readable.
not run:    Linux; nobody played it by hand; no real gamepad or physical keyboard was pressed (the driver sends
            Tab, Enter and D-pad/A through ImGui); gamepad input still reaches the game while the Co-op window has
            navigation focus (game input is not blocked by the Co-op window, so a real pad can fly and fire while it
            moves through the window).
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (text chat in the Co-op window and on the game's screen; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); coop_menu_test
            from the same tree; real Co-op windows with no drawing (menu driver clicks); drawn DirectX 11 window at
            real time for the screenshots
what ran:   build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python tools/coop/menu_test.py --only game_chat --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python tools/coop/menu_test.py --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python -I tools/coop/check.py
result:     automated, PASS. coop_menu_test sim passes 43 scenarios: the 42 before and chat (cleaning, the CHAT packet
            including a sender above 3 and a zero byte, host to clients, client to host and through the host, the
            speaker's name or P2 stored with the line and kept after that player left, forged sender and malformed
            messages dropped, the history of 8, the screen's last two messages for 10 s, a 48-character message and a
            long message with two digit groups wrapping into two lines without losing text). game_chat PASS (2.6 s):
            two real games, names CAPTAIN and SAM!, a message from the host and one from player 2 show in both windows
            ("CAPTAIN: HELLO FROM HOST", "SAM!: HI HOST READY"; the field drops , and ? as the game's font cannot
            draw them); the host starts Corneria, player 2 sends IN THE LEVEL, and the host's chat trace shows the
            game's screen drew "SAM!: IN THE LEVEL" in state 7. menu_test.py --game passes 17/17 (game_chat PASS 2.6 s,
            game_remember PASS 7.7 s); earlier a full run failed game_remember once on its third game with the menu
            driver's "no widget address on screen" (the Co-op window did not stay open through the driver's toggle)
            and the scenario passed when run alone. check.py ALL OK.
            Drawn window screenshots looked at (screenshots/coop-chat-window.png, screenshots/coop-chat-ingame.png):
            in a level the session window shows Text chat, the Message field, Send and three lines above Leave, all
            inside the window; with the window closed, in active Corneria with the HUD showing (shield bar and score
            top-left; lives, boost bar and bombs top-right), the game draws the last two messages ("SAM!: OVERLAY
            CHECK TWO", "SAM!: OVERLAY CHECK ONE") in a dark box just below the HUD, spanning the screen's width in
            readable yellow small-font text; the HUD is clear above the box.
not run:    Linux; nobody played it by hand; no message over relay or Steam (the same session lane carries it).
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (idle Co-op window is a row of tabs: Play, Steam, Relay, Split, Settings; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); coop_menu_test
            from the same tree; real Co-op windows with no drawing (menu driver clicks); no steam_api64.dll next to
            build/x64/Release/Starship.exe
what ran:   build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python tools/coop/menu_test.py --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python tools/coop/split_test.py --exe build/x64/Release/Starship.exe
            python -I tools/coop/check.py
result:     automated, PASS. coop_menu_test sim passes 42 scenarios (unchanged: the menu layer has no tabs).
            menu_test.py --game passes 16/16: join/host_session click the Play tab, game_names and game_remember click
            Settings and Split, game_relay clicks Settings then Relay, game_steam clicks Steam, game_update clicks
            Settings, Play and Settings; game_steam_lobby opens on the Steam tab by itself and shows the
            missing-library line. split_test.py PASS: Stop split screen is clicked on the Split tab and returns the
            button to Start split screen. check.py ALL OK.
            An earlier run of the same build failed game_update with a Windows PermissionError reading
            update-result.txt; the scenario passed when run again (2.6 s) and in the full run.
            Drawn window, Release build, menu driver clicking the five tabs, screenshots looked at: all five tabs show
            their controls inside the window. The Split tab's Start split screen label was cut off (its width came from
            the shorter Stop split screen label); after sizing the button from the wider label it showed in full.
            menu_test.py game_remember, split_test.py and check.py passed again after that fix.
not run:    Linux.
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (Steam names in the Steam section and join lines; rich presence and lobby data with player count and game version; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); coop_menu_test
            and coop_steam_test from the same tree; real Co-op windows with no drawing (menu driver clicks); real
            Steam client running and logged in on this PC; no steam_api64.dll next to build/x64/Release/Starship.exe;
            the desktop package (starship-coop-68418ad993b3-dirty-windows-x64) with the real steam_api64.dll next to
            Starship.exe
what ran:   build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python tools/coop/menu_test.py --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python tools/coop/steam_test.py --config Release --no-build
            coop_steam_test.exe (Release, same tree) presence --library <real steam_api64.dll>
            the menu driver on the desktop copy with the real steam_api64.dll: started with "+connect_lobby
            109775240917155234", and a second run that opened the window, clicked Host on Steam and Leave
            python -I tools/coop/check.py
result:     automated, PASS. coop_menu_test sim passes 42 scenarios: the 41 before and steam_presence (the host tells
            the backend it hosts with 1 player; a connecting client tells it no session; once in, host and client tell
            it 2 players; a client that leaves drops the host's count to 1; a client that comes back is 0 on the way
            and 2 once in; nothing after the session ends; a build without the call ticks and stays in its session);
            steam_info, steam_host_join, steam_rejoin and steam_friends now expect the Steam name ("Your Steam name:
            Sim Fox", "Connecting to Sim Falco over Steam...", the invite with the name and Steam ID, the coming-back
            line) and the Steam ID fallback when no name is known. menu_test.py --game passes 16/16; steam_test.py
            Release passes 45/45; check.py ALL OK.
            Real Steam, presence command: `coop_steam_test presence` printed `name: OK <name>`, `presence: OK`,
            `lobby: OK <id>`, `lobbydata: OK`, `clear: OK`.
            Real Steam, real window: the desktop copy with the real steam_api64.dll, started with "+connect_lobby
            109775240917155234", brought the Co-op window up by itself, showed "Your Steam name: <name>" and "Could
            not join your friend's Steam game. the lobby no longer exists (Steam code 2)", status "Not in a
            session."; a second run opened the window idle ("Your Steam name: <name>"), Host on Steam showed
            "Hosting on Steam, 1 of 4 players." and the host block "Your Steam name: <name>" with Invite friends
            enabled, and Leave returned to "Not in a session." with the Steam name line.
not run:    two real Steam accounts: the Steam friends list of another account (the status text, the player count and
            game version shown there), a friend's "Join game" with the game closed, a lobby join on another account's
            lobby, the session over Steam; a drawn window; Linux.
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (Steam's +connect_lobby joins the friend's lobby at startup; the Co-op window comes up for it; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); coop_menu_test
            and coop_steam_test from the same tree; real Co-op windows with no drawing (menu driver clicks); real
            Steam client running and logged in on this PC; no steam_api64.dll next to build/x64/Release/Starship.exe;
            the desktop package (starship-coop-68418ad993b3-dirty-windows-x64) with the real steam_api64.dll next to
            Starship.exe
what ran:   build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python tools/coop/menu_test.py --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python tools/coop/steam_test.py --config Release --no-build
            the menu driver on the desktop copy with the real steam_api64.dll, started outside Steam with
            "+connect_lobby 109775240917155234"
            coop_steam_test.exe (Release, same tree) lobby-join --library <real steam_api64.dll>
            python -I tools/coop/check.py
result:     automated, PASS. coop_menu_test sim passes 41 scenarios: the 40 before and steam_lobby (bad lobby IDs
            refused and nothing pending; a good ID joins on the tick once Steam is OK, joins the named host, sets
            CoopMenu_WantsEyes once and is asked once; a failed lobby join shows "Could not join your friend's Steam
            game. the lobby no longer exists (Steam code 2)" and sets WantsEyes once and is not retried; Steam not
            running at the first tick brings the window up once, starts no lobby join, keeps the lobby pending and
            joins it after Check Steam; a build without the lobby call or without Steam says why and brings the window
            up; a session opened while the lobby is pending drops it; in the tick loop a game given the lobby joins
            the host's Steam game with no window opened). menu_test.py --game passes 16/16: new game_steam_lobby
            (started with "+connect_lobby 109775240917155234" and no Steam library, the Co-op window came up by itself
            with the missing-library line, closed through the menu bar and stayed closed; "+connect_lobby
            not-a-lobby" left the window closed at boot), game_steam and game still pass. steam_test.py Release
            passes 45/45, check.py ALL OK (a first run hit the crash_test play-crash timing flake and the known
            pure-beside flake; the rerun passed).
            Real Steam, real window: the desktop copy with the real steam_api64.dll, started outside Steam with
            "+connect_lobby 109775240917155234", brought the Co-op window up by itself, showed "Your Steam ID: <17
            digits>" and "Could not join your friend's Steam game. the lobby no longer exists (Steam code 2)", status
            "Not in a session.".
            Real Steam, lobby join: `coop_steam_test lobby-join` printed `lobby: OK <id>` and `join: OK owner <id>`
            (a friends-only lobby was created, joined by its ID from a second backend, its owner read and the lobby
            left).
not run:    two real Steam accounts: a friend's "Join game" with the game closed and the real Steam launch that
            passes "+connect_lobby"; a lobby join on another account's lobby; the session over Steam; Linux; a drawn
            window.
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (Steam friends' join requests from game start; the Co-op window comes up by itself; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); coop_menu_test
            from the same tree; real Co-op windows with no drawing (menu driver clicks); real Steam client running and
            logged in on this PC; no steam_api64.dll next to build/x64/Release/Starship.exe; the desktop package
            (starship-coop-68418ad993b3-dirty-windows-x64) with the real steam_api64.dll next to Starship.exe
what ran:   build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python tools/coop/menu_test.py --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python tools/coop/steam_test.py --config Release --no-build
            the menu driver on the desktop copy with the real steam_api64.dll: started outside Steam, the window stayed
            closed; steam_appid.txt `480` appeared in the run folder before the window was opened; opening the window
            showed "Your Steam ID: <17 digits>", Host on Steam showed "Hosting on Steam, 1 of 4 players." with
            copy-steam-id, copy-invite and steam-invite enabled; Leave returned to Not in a session.
            python -I tools/coop/check.py
result:     automated, PASS. coop_menu_test sim passes 40 scenarios: the 39 before and steam_friends_start (a menu
            that never checked Steam asks it once on its first tick and then polls for a friend's request on every
            tick; a friend's request joins through the Steam transport and sets CoopMenu_WantsEyes once; a failed
            request shows "Could not join your friend's Steam game. the lobby is full (Steam code 4)" and sets it
            once; Steam not running at the first tick is asked once, polls nothing and leaves the window shut; a
            backend without the friends calls does not ask Steam from the tick; in the tick loop, with no Check Steam,
            a host that only ticked hosts over Steam and a friend's request gets into its session). menu_test.py
            --game passes 15/15 (real games with no Steam library: Steam is asked at the first tick, the `game`
            scenario still sees no window at boot, game_steam shows the missing-library line), steam_test.py Release
            passes 45/45, check.py ALL OK.
            Real window, real library: at boot the Co-op window stayed closed while Steam was asked (steam_appid.txt
            480 written in the run folder); the window then showed the Steam ID, Host on Steam hosted and the host
            buttons were enabled; Leave returned to idle.
not run:    two real Steam accounts: a friend's request reaching a game whose Co-op window was never opened, and the
            window coming up on that request; Linux; a drawn window.
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (Co-op window: Steam friends and lobbies, Steam app ID setting; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); real Co-op
            windows with no drawing (menu driver clicks); coop_menu_test and coop_steam_test from the same tree; real
            Steam client running and logged in on this PC; no steam_api64.dll next to build/x64/Release/Starship.exe;
            a copy of that Release folder in local/ with a real steam_api64.dll next to the copied Starship.exe
what ran:   build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python tools/coop/menu_test.py --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python tools/coop/steam_test.py --config Release --no-build
            coop_steam_test.exe (Release, same tree) lobby --library <real steam_api64.dll>
            coop_steam_test.exe (Release, same tree) open --library <real steam_api64.dll> [--app-id N], in an empty
            local/ folder, with and without SteamAppId=480 in the environment
            the menu driver on the copy of the Release folder with the real steam_api64.dll next to Starship.exe, one
            run as started outside Steam and one with SteamAppId=480
            python -I tools/coop/check.py
result:     automated, PASS. coop_menu_test sim passes 39 scenarios: the 38 before and steam_friends (the view
            offers Steam friends; Invite friends from a Steam host reaches the backend, fails with Steam's line when
            there is no lobby, and is not offered to an idle player or a client; a friend's join request polled on
            the tick while idle with Steam OK joins the friend's game through the Steam transport, is not polled
            while a session is open or Steam is not OK, and a failed request shows "Could not join your friend's
            Steam game. the lobby is full (Steam code 4)"; a build with Steam but no friends calls has no Invite
            friends, says "This build cannot invite Steam friends." and is not polled). menu_test.py --game passes
            15/15, steam_test.py Release passes 45/45, check.py ALL OK.
            Real Steam: `coop_steam_test lobby` printed `lobby: OK` (the accessors SteamAPI_SteamMatchmaking_v009 and
            SteamAPI_SteamFriends_v018 and the flat lobby calls were found in the installed library; CreateLobby
            completed through SteamAPICallCompleted_t / SteamAPI_ManualDispatch_GetAPICallResult, LobbyCreated_t and
            SetLobbyJoinable) and `invite: OK` (ActivateGameOverlayInviteDialog called with the lobby). Whether the
            Steam invite window became visible on screen was not looked at.
            App ID: `open --app-id 480` and `open` with no option wrote steam_appid.txt `480` and printed `open: OK
            <SteamID>`; `open --app-id 0` with no steam_appid.txt and no SteamAppId env printed `open: ERROR FAILED:
            Steam did not start (code 1): No appID found.  Either launch the game from Steam, or put the file
            steam_appid.txt containing the correct appID in your game folder.` and wrote no file; `--app-id 0` with
            SteamAppId=480 and no file printed `open: OK <SteamID>` and wrote no file; with SteamAppId=480 and a
            steam_appid.txt holding `0` it also printed `open: OK <SteamID>` and left the file as it was.
            Real window, copied Release with the real steam_api64.dll: started outside Steam it wrote steam_appid.txt
            `480`, showed "Your Steam ID: <17 digits>", Host on Steam showed "Hosting on Steam, 1 of 4 players." and
            the top block with copy-steam-id, copy-invite and steam-invite enabled; clicking Invite friends left no
            message and the status stayed Hosting on Steam; Leave returned to Not in a session. With SteamAppId=480
            in the environment it showed "Your Steam ID: <17 digits>" and wrote no steam_appid.txt.
not run:    two real Steam accounts: a friend joining from the Steam friends list (GameLobbyJoinRequested_t and
            JoinLobby through the lobby's owner) and the invite window seen on screen; a friend launching the game
            from Steam (+connect_lobby is not read, so the game must be running); a failed lobby join on real Steam;
            a session over Steam in the game and the live two-PC run; Linux; a drawn window.
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (Co-op window: Steam relay controls wired in; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); real Co-op
            windows with no drawing (menu driver clicks); coop_menu_test and coop_steam_test from the same tree; real
            Steam client running and logged in on this PC; no steam_api64.dll next to build/x64/Release/Starship.exe;
            a copy of that Release folder in local/ with a real steam_api64.dll next to the copied Starship.exe for
            the OK path
what ran:   build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python tools/coop/menu_test.py --only game_steam --config Release --no-build --exe build/x64/Release/Starship.exe
            python tools/coop/menu_test.py --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python tools/coop/steam_test.py --config Release --no-build
            coop_steam_test.exe (Debug, same tree) open --library <steam_api64.dll from an installed game>
            coop_steam_test.exe (Release, same tree) open --library <a missing file> and <a DLL without SteamAPI_InitFlat>
            coop_steam_test.exe (Release, same tree) overlap --library <real steam_api64.dll> and <a missing file>
            the menu driver on the copy of the Release folder with the real steam_api64.dll next to Starship.exe
            python -I tools/coop/menu_test_test.py
            python -I tools/coop/package_test.py
            python -I tools/coop/check.py
result:     automated, PASS. coop_menu_test sim passes 38 scenarios: the 34 before, and 4 new with a fake Steam
            backend (steam_info: steamSupport, steamState, your Steam ID, the missing-library, not-running and failed
            lines, an empty backend answer; steam_bad_input: bad IDs, own-ID refusal from the cached and from the
            backend's answer, Host on Steam and Join with Steam ID failures, a build without Steam; steam_host_join:
            Host on Steam, a client joining with the host's Steam ID and spaces around it, statuses and invite, the
            level, leaving clears the Steam state; steam_rejoin: coming back over Steam with the saved host Steam ID
            and the message when Steam stops during the tries). game_steam passes in 1.4 s: the real window asks
            Steam by itself when the Steam section is first drawn and shows "No Steam library found. Put
            steam_api64.dll (Windows) or libsteam_api.so (Linux) in the game's folder, then try again."; a short ID
            gets "Enter the host's Steam ID: 17 digits."; Host on Steam and Join with Steam ID with a 17-digit ID
            report the missing library; Check Steam asks again. menu_test.py --game passes 15/15 in about 2 min 15 s
            (sim, udp, relay and all 12 game_ scenarios, with the split screen and relay controls still clickable).
            steam_test.py Release passes 45/45; coop_steam_test open on real Steam prints `open: OK <SteamID>` with
            the new open-result parameter (SteamID kept out of this file); menu_test_test.py passes 47 checks;
            package_test.py passes 38/38 (the package README now mentions Steam); check.py ALL OK.
            `coop_steam_test open` prints the open result class: `open: ERROR NO_LIBRARY: ...` for a missing file and
            `open: ERROR FAILED: the Steam library is too old: it has no SteamAPI_InitFlat` for an unrelated DLL (both
            seen); the Linux mock scenarios now expect `open: ERROR NOT_RUNNING:` as well (not run on Windows).
            With the real steam_api64.dll next to a copy of Starship.exe, the real window on this PC (SteamID64 digits
            kept out of this file): opening the Co-op window showed "Your Steam ID: <17 digits>"; Host on Steam gave
            "Hosting on Steam, 1 of 4 players.", the top Steam block with the same Steam ID and "Player 1 (you): Fox",
            Copy Steam ID gave "Steam ID copied." and Copy invite gave "Invite copied."; Leave returned to "Not in a
            session."; Join with Steam ID holding that same ID gave "That is your own Steam ID. Enter the host's Steam
            ID."; a short ID gave "Enter the host's Steam ID: 17 digits.". `game_steam` now fails at once with a clear
            message when a Steam library sits next to the exe (seen with a dummy file: 0/1 in 0.0 s, file removed).
            Two backends may overlap now: Steam's flat API starts on the first open and shuts down on the last close
            (`sStarted` in steam_backend_flat.c), so a Steam rejoin that opens the new transport before closing the
            old session no longer shuts Steam down under itself. Seen on the real library: `coop_steam_test overlap`
            opened two backends at once, both gave the same Steam ID, the second still read its user and clock after
            the first was destroyed, and the last close shut Steam down, printing `overlap: OK <SteamID>` (exit 0);
            with a missing file it printed `overlap: ERROR NO_LIBRARY: ...` (exit 1). Host, Join, HostRelay,
            JoinRelay, HostSteam and JoinSteam in menu.c share `Menu_OpenHost` and `Menu_OpenClient` instead of
            repeating the session setup. menu_steam.c's own-ID branch now hands the player's ID to menu.c (state OK)
            so the own-ID line is worded in one place.
            Layout, measured from the menu driver's item rectangles relative to the window (420 x 700, clip ends at
            699): before, steam-host-id 726-751 and host-steam / join-steam 757-786, below the clip, so clicks on
            them hit nothing; after putting Steam, Check Steam and Host on Steam on one row and Host's Steam ID,
            field and Join with Steam ID on another, and with the split screen heading and button on one row and the
            relay note line gone: steam-check / host-steam 577-606, steam-host-id 657-682, join-steam 657-686 (with
            the two-line missing-library line shown), relay buttons 489-518, room row 524-553.
not run:    a session over Steam in the game and the two-PC --live run (the live host on this PC waited 3600 s and
            ended with no client: host.json finished false, never connected); Steam not running or not logged in in
            the real window and COOP_STEAM_OPEN_NOT_RUNNING outside the Linux mock (Steam was running here; that line
            is tested with the fake backend only); a full rejoin in the game over real Steam (the backend overlap
            it uses passes `coop_steam_test overlap` on the real library); two real Steam IDs; Linux; a drawn window
            (layout read from item rectangles and the clicks the driver's mouse made).
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (menu_test.py: game_platform gives the probe the host's ROMs; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game archive ROM US 1.1 (94F1D5A7); real Co-op
            windows with no drawing (menu driver clicks), probes from coop_session_test of the same build, host and
            bots over loopback
what ran:   python tools/coop/menu_test.py --only game_platform --config Release --no-build --exe
            build/x64/Release/Starship.exe
            python tools/coop/menu_test.py --game --config Release --no-build --exe build/x64/Release/Starship.exe
            python tools/coop/test_all.py --no-build --only menu --config Release
            python -I tools/coop/menu_test_test.py
            python -I tools/coop/check.py
result:     automated, PASS. Before the fix game_platform failed on this PC at the first probe: the probe's default
            ROM is US 1.0 (76924CA9) while the game's archive is US 1.1 (94F1D5A7), so the refusal held DIFF_BUILD
            and DIFF_ROM (diff 3) instead of the build alone. menu_test.py now reads the host's ROM ids from the
            identity line of the host's own co-op log and passes them to the probes with --rom: game_platform passes
            in 20.8 s (host view, joining view, both sessions); menu_test.py --game passes 14/14 in about 2 min 10 s;
            the test_all menu step passes 3/3 steps (programs, menu 129 s, tree); menu_test_test.py passes 45 checks
            (new host_rom_options checks: US 1.1 line, two ROMs, another player's log ignored, no ROM data, no
            identity line); check.py ALL OK.
not run:    a US 1.0 archive here; a PC whose game archive has no ROM id; Linux.
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (Co-op window: the relay controls fit the default window size; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; real Co-op windows with no drawing
            (SF64_COOP_TEST_MENU, menu driver clicking the real widgets), two games through
            tools/coop/relay_server.py; coop_menu_test from the same tree
what ran:   python tools/coop/menu_test.py --only game_relay --no-build --exe build/x64/Release/Starship.exe
            python tools/coop/menu_test.py --game --config Release --no-build --exe build/x64/Release/Starship.exe
            build/x64/coop-menu-test/Release/coop_menu_test.exe sim
            python -I tools/coop/check.py
result:     automated, PASS. Before the fix, game_relay failed at the client's click on "Join with relay": the
            driver's widget rectangle put the button at y 739-768 of the 420 x 700 window (center 753) while the
            window's clip rect ended at 699 (two-line relay-check-result, then host-relay, room code, Host this room
            and Join with relay in stacked rows), so the click hit nothing and no missing-room message showed in
            60 s. Check relay, Host with relay and Join with relay now share one row and the Room code field shares
            its row with Host this room. Measured rectangles after the fix: relay server y 527-552, the three
            buttons 558-587, room code 593-618 and Host this room 593-622 (before a check result shows; the two-line
            result is drawn between the buttons and the room row and moves that row down by its height, still
            inside 699). game_relay passes in about 6 s (room code, copy invite and code, relay check, missing-room
            error, join, Falco pick, host takeover, rejoin). Picture (677-706) and voice (771-784) stay at or below
            the clip rect at the default window height, as before this change.
            In the full --game run 13 of 14 scenarios pass; game_platform fails on this PC because its game archive
            is ROM US 1.1 while the probe is US 1.0 (the handshake stops at the different ROMs before the platform
            warning the scenario checks), which this change does not touch.
not run:    a drawn game (the layout was read from the driver's widget rectangles, no screenshot); Linux.
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (the automated check of the held-frame wait bar; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; two games with no drawing (SF64_COOP_TEST_NO_DRAW,
            menu driver at 8 times real time), each process frozen in turn; wait traces read by the tool
            (src/port/coop/test/wait_trace.h)
what ran:   python tools/coop/wait_bar_test.py --exe build/x64/Release/Starship.exe (26 s)
            the same on a build whose CoopStatusGame_PushHeldFrame pushes the last frame with no wait line drawn, and
            on one that draws it on its first 8 held frames only (both FAIL, as they should)
            build/x64/coop-menu-test/Release/coop_menu_test.exe sim (PASS: 34 scenarios)
            python -I tools/coop/check.py (co-op checks: ALL OK)
result:     automated, PASS. Each game's process is frozen in turn (NtSuspendProcess): the client for 5 s, the host
            for 14.5 s. Host trace: 4 held frames before the line shows, then 16 held frames that draw
            "WAITING FOR PLAYER 2 - N S" with N 1 to 4. Client trace: 4 held frames before the line, then 36 held
            frames that draw "WAITING FOR PLAYER 1 - N S" with N 1 to 9, then 18 held frames that draw "WAITING FOR
            THE HOST - N S LEFT" with the seconds left 30 down to 26. Every held frame from the first wait line on
            draws it; no held frame drops it. With the line not drawn (the push without the drawn line) the check
            fails: host 20 held frames and client 56 held frames before the line, no held frame draws a wait line
            (`host-wait`, `client-wait`), exit code 1. With the line drawn on the first 8 held frames only, it fails
            on the first held frame after them (`host-no-drop`: text=-, the line stopped being drawn while the game
            waited), exit code 1.
not run:    Linux (SIGSTOP/SIGCONT); a drawn game (the trace reads the pushed display list, not pixels; the on-screen
            look is in the 2026-12-18 block below).
```

```
date:       2026-12-18
commit:     working tree on 68418ad9 (split campaign, on-screen wait line, lobby version and update hint, split choices
            saved, relay Dockerfile; uncommitted)
identity:   Windows x64, MSVC Release build of this working tree; game with no drawing (SF64_COOP_TEST_NO_DRAW),
            SF64_COOP_TEST_SPLIT=18 and SF64_COOP_TEST_PAD; state hash, player trace and view trace read by the tool;
            coop_menu_test built from the same tree
what ran:   python tools/coop/split_test.py --exe build/x64/Release/Starship.exe (33 s)
            python tools/coop/menu_test.py --only game_lobby --no-build --exe build/x64/Release/Starship.exe (17 s)
            python tools/coop/menu_test.py --only game_remember --no-build --exe build/x64/Release/Starship.exe (7 s)
            build/x64/coop-menu-test/Release/coop_menu_test.exe sim (PASS: 34 scenarios, includes the wait-line text
            and the lobby version text)
            python -I tools/coop/check.py (co-op checks: ALL OK)
            a pause run with SF64_COOP_TEST_SPLIT=18 and the test pad: Start on port 0 at frame 2000, again at 2200,
            16 times real time, 9 s, then stopped
            a drawn windowed run (DirectX 11, real time, 640x480 at 2x, SDL_AUDIODRIVER=dummy, test pad): split screen
            from the Co-op window with saved gCoopSplitLevel=1 and gCoopSplitWingman=2, pad Start at frame 1500; and a
            second run at the title screen: Co-op window open, Host a game clicked
            a drawn windowed run with two games (DirectX 11, 1024x768, 8 times real time, SF64_COOP_TEST_NO_DRAW=0,
            menu driver): host and client in a session on Corneria, Co-op windows closed; the client process frozen 4 s,
            then the host process frozen 22 s; run again with the line drawn into the end list (unkDL2) and the Co-op
            windows left open
result:     automated, PASS. split_test runs at 16 times real time because the Co-op window's clicks need drawn
            frames. Level 18 (Sector Z): 7347 trace rows, players=2 with p0 and p1 on all, both flying on 2922; 7347
            view rows, both players on all, camera player 1's on 2922 and player 0's tag on 2922. Map on frames
            7357-8381, port 1's A presses ignored, port 0's A starts level 17 at frame 8382. Level 17 (Bolse): 588
            trace rows, players=2, both flying on 316, ships apart on 316, look-at point player 1's on all 316, player
            0's tag on 316. Stop split screen from level 17 via the window's clicks: GSTATE_TITLE one frame later,
            button reads "Start split screen". Title menus then level 0 (Corneria): 1981 trace rows, players=1 with p0
            only, 1981 view rows with p0 only and bars=- tags=- view=0. All 12 rules hold. game_lobby: three players
            with the test pad; client A D-pad down + A gives "Player 2: Slippy", client B C-down twice + A gives
            "Player 3: Peppy" on the host; host Start gives "The level has started." in all three games and the host
            still shows "3 of 4 players." 3 s later. game_remember: split wingman pick Peppy and level pick Meteo are
            saved as gCoopSplitWingman=2 and gCoopSplitLevel=1; a new game shows Peppy and Meteo. Pause run: 200 view
            trace rows with pause=1 and 3421 with pause=0, the game stayed alive and its output had no error.
            Drawn run, looked at on screen: the split pause screen (Sector Z, Continue/Retry Course) shows a dark bar
            at top center with "PAUSED BY PLAYER 1" in yellow; the Co-op window's split section shows "Start at Meteo"
            and "Wingman Peppy" from the saved CVars; after Host a game the title screen shows the lobby: "CO-OP
            LOBBY", "HOSTING ON PORT 46464, 1 OF 4 PLAYERS.", "P1 YOU: FOX", "START THE LEVEL", "LEAVE THE
            SESSION", and at the bottom "CO-OP 68418AD9-DIRTY", "UPDATES: CO-OP WINDOW - F1", "UP DOWN MOVE  A
            SELECT  START GO".
            Drawn run, looked at on screen: the host's screen shows a dark bar at top center with "WAITING FOR PLAYER
            2 - 2 S" and "WAITING FOR PLAYER 2 - 4 S" while the client is frozen (the Co-op window opens by itself and
            covers the left part of the bar); the client's screen shows "WAITING FOR THE HOST - 28 S LEFT", "- 21 S
            LEFT" and "- 17 S LEFT" while the host is frozen; after the host resumes the client's screen shows "WAITING
            FOR THE LEVEL TO START AGAIN" and the level starts again. The client came back as player 4 (not player 2)
            and the host refused one handshake ("Connected, but the handshake did not finish in time."): the host
            process was frozen, so its timeouts fired late. In the repeat run, looked at on screen: the host shows
            "WAITING FOR PLAYER 2 - 2 S" and "WAITING FOR PLAYER 2 - 5 S" while the client is frozen; the client shows
            "WAITING FOR THE HOST - 28 S LEFT", "- 24 S LEFT", "- 21 S LEFT" and "- 19 S LEFT" while the host is
            frozen; both screens show "WAITING FOR THE LEVEL TO START AGAIN" after the host resumes.
not run:    docker build and run of tools/coop/relay.Dockerfile (no Docker here); the Steam relay on two real PCs;
            a person at real pads; Linux; frame interpolation. The wait lines were seen only with the Co-op window
            open (it opens by itself; on the host it covers the lower part of the first words).
```

```
date:       2026-12-17
commit:     working tree on 68418ad9 (local split screen and its end test, uncommitted; before the split campaign
            change, see the 2026-12-18 block: split screen now stays on through the map and ends on Stop or title)
identity:   Windows x64, MSVC Release and Debug builds of this working tree; game with no window output (test speed,
            no frame limit, no drawing: SF64_COOP_TEST_NO_DRAW), SF64_COOP_TEST_SPLIT=18 (Sector Z) and
            SF64_COOP_TEST_PAD on ports 0 and 1; state hash, player trace and view trace read by the tool
what ran:   python tools/coop/split_test.py --exe build/x64/Release/Starship.exe (16 s), the same with
            --exe build/x64/Debug/Starship.exe (153 s), and as a test_all.py step:
            python tools/coop/test_all.py --only split --no-build --config Release --build-dir build/x64 --lanes 1
            (RESULT: PASS, 2/2 steps ok, 16 s)
result:     automated, PASS. Level 18 (Sector Z): 7347 trace rows, players=2 with p0 and p1 on all, both flying on
            2897 frames; 7347 view rows, both players on all, the camera is player 1's on all 2897 flying frames (the
            last view drawn) and the bottom view draws player 0's name tag on 2897. Player 0 reaches
            PLAYERSTATE_LEVEL_COMPLETE at level frame 4380; the trace of the level ends at frame 7346. The state hash
            shows GSTATE_MAP on frames 7357-8381 (1025 frames), then GSTATE_PLAY level 17 (Bolse) at frame 8382.
            Port 1's A presses on the map at pad frames 7600, 7650 and 7700 did nothing: all 300 hash rows to 7899
            stay GSTATE_MAP. Port 0's A at pad frame 7900 started Bolse after 482 frames of map zoom. Level 17: 841
            trace rows, players=1 with p0 only on all, player 0 flying on 493 frames; 841 view rows from level frame
            0, p0 only with bars=- tags=- view=0 on all. Eight rules, all hold; each rule failed on a broken copy of
            the logs (throwaway check, not committed). The Debug build gave the same frames and the same result
            (PASS in 153 s; the run stopped at 481 rows of level 17, 209 flying).
            A hand run at speed 4, drawn, with the test pad had shown the same path: level complete at level frame
            4428, map at frame 7355, port 1's A presses ignored, port 0's A at pad frame 20500 started Bolse at
            frame 20980, one full-screen view and one HUD on the map and in Bolse.
not run:    Linux, real gamepads (the test pad stood in), other levels than Sector Z and Bolse, the Co-op window's
            label on the map here (checked by hand before: "Start split screen"), frame interpolation.
```

```
date:       2026-12-17
commit:     working tree on 68418ad9 (local split screen, uncommitted)
identity:   ROM US 1.1, Windows x64, MSVC Release build of this working tree; real windowed games (DirectX 11,
            1024x798, real time, drawn) on one PC, one process; SF64_COOP_TEST_PAD (virtual SDL pad on port 0 for
            player 0, direct port 1 for player 1), the Co-op window clicked by the menu driver, hash/trace/viewtrace
            logs and screenshots saved and looked at
what ran:   (1) SF64_COOP_TEST_SPLIT=0 with pads on both ports, ~2700 frames in the level; (2) the same level from
            the Co-op window (wingman Slippy picked in the combo, Start split screen), START on port 0 at pad frame
            2700 and again at 6000, then Stop split screen, to frame ~6140; (3) split from the test switch, then Stop
            split screen from the Co-op window opened in the level; (4) python tools/coop/menu_test.py --only
            game_start_level --game (the lobby's start-level combo).
result:     automated, with the screens looked at. (1) Two stacked views: each has its own HUD (lives, shield gauge,
            bombs, score); the lower view's viewtrace shows its own shield 0.843 and the other ship tagged FOX; the
            top view shows the FALCO tag; each pad moved its own ship (x +1100 / -1100). (2) The split section is
            visible without scrolling; the combo picked Slippy; split started; START on port 0 paused (hash repeats,
            one pause screen over both views); START again resumed (hash changes from frame 6003); Stop split screen
            changed the label back to Start split screen and returned to the title (hash game state 2), the window
            still open. A crash found on the way (a menu start during the boot logo second turned GSTATE_PLAY into
            GSTATE_ENDING in Background_DrawStarfield) is fixed by a guard in CoopSplit_Start, which refuses a start
            before GSTATE_TITLE (a click during the boot second does nothing). The two combos first sat at the window
            bottom and their popups opened off screen (a click
            closed them without a pick); moved above Relay, they pick. (3) Stop from the test-start run returned to
            the title. (4) 1/1 scenarios passed (1454 frames, Meteo). Not run: a person at real pads, real gamepads,
            Linux, the end of a level started in split (CoopSplit_Tick ends it by code, not by a run), other levels,
            three or four players, audio panning and edge arrows (they follow the last view drawn); frame
            interpolation is off while split runs.
```

```
date:       2026-12-17
commit:     working tree on 68418ad9 (in-game lobby, with the word-wrap fix in lobby.c; uncommitted)
identity:   ROM US 1.1, Windows x64, MSVC Release build of this working tree; real windowed games (DirectX 11, 1024x798,
            real time, drawn) on one PC over loopback, a scratch script driving the pad with SF64_COOP_TEST_PAD (SDL
            virtual gamepad, port 0) and, for the client's pick in run 2, the Co-op window through the menu driver;
            screenshots saved and looked at
what ran:   four runs: (1) host and client, client pad: Down 3 times and again (clamp), Up 4 times (clamp), A (pick),
            A (disabled row), Start, Down 3 times, A on Leave; (2) host and client, host pad: A and Start on the
            disabled Start row, client picks Falco in its Co-op window, host Down, Up, A on Start; (3) host alone,
            Start; (4) host alone, Down, A on Leave. Hash logs (SF64_COOP_HASH_LOG) and screenshots of each screen.
result:     automated, with the screens on screen looked at. The lobby draws as designed in the game's small font:
            heading CO-OP LOBBY, section heads, status, player list with names, characters and ping, the blue bar on
            the selected row (yellow text when enabled, pale when disabled), hints, messages and the controls line.
            A real fault was found and fixed: Wrap (lobby.c) broke words in the middle ("A / S PLAYER 2", "LEV / EL",
            "CHARACT / ER"); it now moves whole words to the next line, and Test_Lobby in coop_menu_test sim joins
            the lines back and checks the full text (33/33). Pad, run 1: Down moved the bar FALCO -> SLIPPY -> LEAVE
            and a fourth Down left it on LEAVE; four Ups brought it back to FALCO and a further Up left it there; A on
            the disabled row and the client's Start changed nothing; A picked FALCO for player 2 (FALCO YOU, P2 line
            "SAM! - FALCO - 33 MS", host START row enabled, hint gone); A on LEAVE after three Downs ended the
            client's session: the client's window went back to the title's 3D hangar, the host showed 1 of 4
            players and "PLAYER 2 LEFT. THE OTHER PLAYER CLOSED THE CONNECTION." Run 2 (host pad): A and Start on
            the disabled Start row did nothing; after the client picked Falco, Down selected LEAVE, Up selected
            START and A started Corneria (both hash logs state 2 for 4600 frames, then state 7). Run 3: START alone
            started Corneria at frame 1500 (state 2 for 1500 frames, then state 7). Run 4: Down then A on LEAVE
            closed the host's lobby and stayed on the title (state 2 only, 2837 frames). The title menu did not
            react behind the lobby: in run 1 every frame of both games stayed state 2 (GSTATE_TITLE), though A or
            Start on the bare title goes to GSTATE_MENU (fox_title.c:3426). Screenshots stay in the system temp
            folder, not in the repo. Not run: a person at a real pad or keyboard (the test pad stood in), D-pad and
            C-buttons (the test pad gives only buttons, A, B, Start, R, Z and the stick), the rest of the game_
            scenarios, full test_all.py, two PCs, three or four players.
```

```
date:       2026-12-17
commit:     working tree on 68418ad9 (uncommitted changes for the in-game lobby and the earlier #220, #343, #346, #7)
identity:   ROM US 1.1, Windows x64, MSVC Release build of this working tree; real games with no window, on one PC over
            loopback, through the ImGui menu driver (menu_test.py) and the co-op menu test program
what ran:   python tools/coop/menu_test.py --only sim --no-build (coop_menu_test sim, 33 scenarios);
            python tools/coop/menu_test.py --only game_level --no-build --exe build/x64/Release/Starship.exe;
            --only game_level_map; --only game,game_names,game_leave;
            python tools/coop/lockstep_test.py --only menu --no-build --exe build/x64/Release/Starship.exe
result:     automated. Green: sim 33/33 (Test_Lobby checks the lobby's rows, hints, picks, Start, Leave, and that every
            line uses only glyphs of the game's small font and fits 288 pixels); game_level (same hash on 1455 frames,
            Fox,Falco,Slippy,-), game_level_map (host came from game state [4], same hash on 1457 frames), game,
            game_names, game_leave, lockstep menu (same hash on 2700 frames). Not run: the rest of the menu game_
            scenarios, full lockstep suite, campaign, hand play. The lobby's look on screen has not been viewed: the
            real game runs built its display lists on the title screen, but no screenshot was taken and no pad pressed
            the lobby's keys in a real game.
```

```
date:       2026-12-17
commit:     working tree on 68418ad9 (uncommitted changes for #220, #343, #346 and #7)
identity:   ROM US 1.1, Windows x64, MSVC Release build of this working tree; two to four games on one PC over
            loopback through the join driver
what ran:   python tools/coop/lockstep_test.py --no-build --speed max --only ma_bump,pool_start;
            --only names_four; --only other_bosses --levels bolse; --only macbeth_bombs,ma_turret;
            python tools/coop/lockstep_rules_test.py; update_center_test.py; package_test.py;
            release_check_test.py; tools/coop/check.py
result:     automated, for #220, #343, #346 and #7 on Windows Release. Green: ma_bump (same hash on 4900 frames;
            tank 1 bumps at frame 2259, only it moves back, 157 frames with a tank moving back; 12 frames later it
            is 335.9 behind the three others); pool_start (pools 3, 4, 5 from frame 1674 for two, three, four
            players, hashes equal on 2000 frames, host flew alone first); names_four (same hash on 1505 frames in
            four games, 1501 trace frames each; no name or bar covers another or lies on a name, no box crosses a
            screen edge or touches the HUD or radar; names moved apart on 96/180/172/246 frames); other_bosses
            bolse (same hash on 3200 frames, 3071 cannon frames, 36840 checks, 12 skipped, 480 stale-slot checks);
            macbeth_bombs and ma_turret with two players; the unit tests and check.py. Red and not changed:
            the existing four-player scenarios ma_turret_four and macbeth_bombs_four, whose edge-holding steering
            scripts assume all tanks share one z after a bump and now leave them at different trueZpos values.
            Not run: full lockstep suite, campaign, hand play, a screen view of the tags.
```

```
date:       2026-11-18
commit:     issue/382-lockon-own-camera, fix 4fc1a01d, on issue/combined-test-6 1ef5aeac (the red on the build of
            b94bf122, the trace's new field without the fix, with the scenarios of eafb670f; the wider steps on
            02375786)
identity:   ROM US 1.0, Linux, GCC 16.2, Debug, OpenGL on a software renderer, no window; two games on one PC over
            loopback through the join driver, niced, one session at a time
what ran:   python tools/coop/lockstep_test.py --no-build --jobs 2 --only lock_release,lock_release_all_range (red
            before the fix, green on it); four breaks of the fix, each built and run the same way: the rails release
            for slot 0 alone again 1/2 (lock_release fails), the all-range release for slot 0 alone again 1/2
            (lock_release_all_range fails), every player judged from player 0's view 0/2, players 1 and up judged
            from the camera each game draws 0/2 (both sessions part, desync reports at the first release);
            python tools/coop/test_all.py --base-ref origin/issue/combined-test-6 --lanes 2 --only coop-off,views,
            view-check,draw,hash-run-1,hash-run-2,determinism,full-level,campaign-4,shots,rails-2,rails-4,lockstep:
            17/17 steps, lockstep 85/85 scenarios
result:     automated, for the release of a lock-on by its own player's camera (#382, decision 0007 rule 16). Red:
            player 1 kept a lock-on with its target nearer than the release depth in its own camera on 29 frames
            (Corneria's rails, 13 of them behind it) and on 120 (Katina, 114 behind it); player 0 on none. Green:
            none for either player; 3 lock-ons of player 1 ended at its camera on the rails and 1 on Katina, 4 of
            player 0 on the rails as before; hashes equal on 3700 and 4000 frames. The depth is measured in each game
            from the camera it drew, by the trace, not by the code under test. Co-op off: equal to a build of
            1ef5aeac (coop-off). Not run: player 0 letting go in all-range (none of its targets came near on
            Katina), Meteo's MeMora, three or four players with lock-ons, the rates and builds steps, Release,
            Windows, two PCs, a person looking at the screen.
```

```
date:       2026-11-18
commit:     issue/384-own-bombs aa2d3312 on issue/combined-test-6 1ef5aeac: each player keeps its own bomb count from
            level to level (decision 0007 rule 15, #384).
identity:   ROM US 1.0, Linux, GCC 16.2, Debug, OpenGL software renderer, no window; two games on one PC over
            loopback through the join driver, lockstep, niced, one session at a time, frame limit 8
what ran:   on the fix: lockstep_test.py --no-build --only own_bombs_down,own_bombs_restart,own_lasers_down,
            own_lasers_restart,own_bombs: 5/5.
            four breaks, each built and run, sources restored and built again: the copy of player 0's count put back
            in the join (the code before the fix): own_bombs 0/1, [6, 6] at player 1's join of Meteo; no 3 in
            CoopPlayers_SetDown: own_bombs_down 0/1; no 3 in CoopPlayers_NewStart: own_bombs_restart 0/1; no 3 in
            the level start from outside a level: own_bombs 1/1 (the break survives, see NOTES).
            python tools/coop/build.py --quiet: build: OK.
result:     automated. Pilots fly Corneria, player 1 joins with 3 bombs, a poke gives players 0 and 1 five and seven,
            player 0 takes a bomb item: [6, 7] on Corneria's last frame, at Meteo's start, when player 1 joins 853
            frames into it and 60 frames later, on both games, equal on 13789 frames. A player 1 that goes down has 3
            from that frame through its return, player 0 keeps 5 (2700 frames). Player 0 down with the refill
            closed: both 3 from the restart on (2700 frames).
            Not run: test_all.py; the default lockstep run; a new game inside a session, the map's retry, a lobby
            start after an earlier session, a player still down at the level's end; three and four games; all-range;
            Release; Windows; two PCs; a person.
```

```
date:       2026-11-18
commit:     issue/379-bot-reticle, fix edcf98fd, on issue/combined-test-6 2c7326e9 (the red on the build of 93bc6401,
            the trace without the fix)
identity:   ROM US 1.0, Linux, GCC 16.2, Debug, OpenGL on a software renderer, no window; two games on one PC over
            loopback through the join driver, niced, one session at a time
what ran:   python tools/coop/lockstep_test.py --no-build --jobs 2 --only lock_marks,lock_marks_all_range (red on
            93bc6401, green on edcf98fd); four mutants of the fix, each built and run the same way: the whole fix
            reverted 0/2, the rails placement removed 1/2 (lock_marks fails), the all-range loop back on gCamCount
            1/2 (lock_marks_all_range fails), the indicator loop back on gCamCount 0/2
result:     automated, for the lock-on mark of players 1 and up (#379). Red: player 1 held a lock-on on 491 frames
            (rails) and 152 (Katina), and its mark was never drawn on its own client. Green: drawn on 464 and 129,
            every new lock-on settled within 30 frames, only on the client that looks through player 1; hashes equal
            on 3700 and 4000 frames; the simulation's trace the same as before on every common frame. The mark is
            checked from the trace (where it was drawn, scale, turn), no picture was looked at. Not run: three or
            four players, Release, Windows, two PCs, a person looking at the screen.

commit:     issue/380-own-lasers on issue/combined-test-6 2c7326e9: each player keeps its own laser strength from
            level to level (decision 0007 rule 14, #380). The fix is 1011154c, and the three breaks ran on it; the
            other runs on the fix are on 222af48d, which differs from it in a comment and two READMEs.
identity:   ROM US 1.0, Linux, GCC 16.2, Debug, OpenGL software renderer, no window; two games on one PC over
            loopback through the join driver, lockstep, niced, one session at a time, frame limit 8
what ran:   before (game code of 2c7326e9): lockstep_test.py --no-build --only own_lasers: 0/1, lasers [1, 0] on
            Corneria's last frame, [1, 1] at player 1's join in level 1 (frame 853), on both games.
            on the fix: lockstep_test.py --no-build --only own_lasers,own_lasers_other,own_lasers_down,
            own_lasers_restart: 4/4. player_trace.py shots --players 2: PASS (with its old setup, which counted on
            the copy: FAIL, 0 frames with two laser marks from an upgraded player 1, need 5).
            three breaks, each built and run, sources restored and built again: the copy of player 0's value put
            back in the join: own_lasers,own_lasers_other 0/2; no reset in CoopPlayers_SetDown: own_lasers_down 0/1;
            no call at the restart: own_lasers_restart 0/1.
            python tools/coop/build.py --quiet: build: OK.
result:     automated. Pilots fly Corneria, player 0 takes a laser item, the map starts Meteo: on both games the
            lasers of players 0 and 1 are [1, 0] on Corneria's last frame, at Meteo's start, when player 1 joins 853
            frames into it and 60 frames later, equal on 13189 frames. The other way round (player 1 given hyper
            lasers on Meteo's first frame, player 0 single): [0, 2] at the join and after, equal on 13789 frames. A
            player 1 that goes down is single from that frame through its return, player 0 keeps twin (2700 frames).
            Player 0 down with the refill closed: both single from the restart on (2700 frames).
            Not run: test_all.py; the default lockstep run; a new game inside a session, the map's retry, a lobby
            start after an earlier session, a player still down at the level's end; three and four games; all-range;
            Release; Windows; two PCs; a person.
```

```
date:       2026-11-17
commit:     issue/373-k2-save-merge at fcf37a9b on issue/combined-test-6 1898ed4c: every player keeps the planet flags
            a session earned (decision 0017, K2, #373)
identity:   ROM US 1.0, Linux, GCC 16.2, Debug, OpenGL software renderer, no window; two games on one PC over
            loopback, niced, one session at a time; save_merge_test.py has no game and no ROM
what ran:   python tools/coop/save_merge_test.py: PASS, ASan and UBSan, 15 cases, 12 of 12 mutants caught (whole_byte:
            the session's planet byte in place of the OR).
            lockstep_test.py --jobs 1 --only save_kept,save_kept_host_had,save_kept_none,save_kept_window,map_saves,
            map_saves_host_full,map_saves_equal,save,save_own,leave,handover,menu: 12/12.
            save.c with the session's starting point removed, built: --only save_kept,save_kept_host_had 0/2 (the
            client's save got the host's Meteo); restored and built again.
            test_all.py --no-build --only checks,save-merge,menu,menu-asan,join,version: PASS, 8/8 steps, 6m57s.
result:     automated. Two games with two different saves fly Corneria to its clear (equal on 11741 frames): each
            default.sav afterwards is the one from before but for Corneria's byte (old OR a0) and the checksum, in the
            save and its backup; the client's does not get the host's Meteo; no file changed while the session ran;
            the co-op window (read from the real windows in save_kept_window) and the co-op log say `Kept from this
            session: Corneria.` A session that ends 600 frames into Corneria leaves both files byte for byte. A host
            that had Corneria cleared: nothing is earned, both files byte for byte, the client does not get the clear
            (decision 0017 item 1 as written; open for the owner). Not covered: a medal with real games, expert mode,
            a game over, three or four players, a session that ends by a desync or the host's leaving, Windows, two
            PCs, Release, a person.
```

```
date:       2026-11-17
commit:     issue/262-sessions-docs (69b3b6bc) on issue/combined-test-6 80a8e8ee: four scenarios for the drops decision
            0016 part A had read and not run, and the fault one of them found, fixed in session.c (a client on its way
            back can wait for a recovery)
identity:   ROM US 1.0, Linux, GCC 16.2, Debug, OpenGL software renderer; two games on one PC (three in resume_three
            and survive_three), niced, one session at a time
what ran:   lockstep_test.py --jobs 1 --only resume_repair (three sessions): ok on the fix; RESUME_REPAIR_ONLY=raced on a
            throwaway build with the old refusal: FAILED, the level did not start again. On the fix (dae40f5e):
            --only resume_level,resume_map,resume_silent 3/3; --only sim,desync_sim 2/2; --only
            resume,resume_early,resume_refused,resume_gone,resume_three,left,host_left 7/7; --only
            resync,resync_refused,steer,pause,stall,frozen,survive_desync,survive_three,survive_gaps_map_lost 9/9;
            session_mutants.py --only recover_coming_back_*: all 4 breaks caught.
            On 69b3b6bc: test_all.py --lanes 1 --base-exe <a build of 80a8e8ee> --only
            checks,session,session-asan,session-mutants,session-mutants-asan,menu,menu-asan,join,coop-off,
            replay-test,hash-run-2,desync_dump: PASS, 16/16 steps, 13m21s (session-mutants: all 462 breaks caught).
            Before the fix, on 269cd7cd: test_all.py --lanes 1 --only
            checks,coop-off,replay-test,exit-test,hash-run-2,join,menu,session,desync_dump: PASS, 12/12 steps
result:     a client that stops dead 120 frames into the map, or on the second frame of the level after it, for 14 s
            comes back into its slot and the session goes on: equal on 13240 and 13256 frames, the route equal, no
            level start. No answer to the host's question: the level starts again after 5 s. A client lost at the
            repair offer: back after 14 s its game says no, back after 24 s the host's repair has given up (20 s
            before the barrier, not the 10 s at it: decision 0016 A.4 corrected); the level starts again, no repair
            completes, no session ends. Fault found and fixed: a client whose own repair gave up while it was on its
            way back ended its session (2 of 8 runs of that session by chance; forced by the session `raced`).
            Found, not changed: a returning game is refused when a setting that changes the game changed during the
            session (NOTES.md, 2026-11-16). NOT run: Windows, two PCs, a real connection that is cut (a stopped
            process stands in), Release, three and four games for the new scenarios, the lockstep step as a whole,
            lockstep-mutants and desync-mutants, a person. The QA level of the project does not change.
```

```
date:       2026-11-16
commit:     issue #370 branch on issue/combined-test-6 80a8e8ee
identity:   ROM US 1.0, Linux, GCC 16.2, Debug, OpenGL software renderer; two games on one PC, niced, one session
what ran:   lockstep_test.py --only bot (play_with_bot.py's bot against a stand-in for the person: the real co-op
            window, clicked by the menu driver, at real time); play_with_bot.py by hand with nobody hosting, stopped with
            Ctrl+C; check.py
result:     the bot retries while nobody hosts, is refused with the setting named when the host's config differs,
            joins with --settings-from, and its pilot flies player 2: hashes and input logs equal on 2700 frames of
            Corneria. In the level the bot took 9% of a core. NOT run: a person, --window, other levels with the bot,
            the bot going down, Release, Windows, two PCs. The QA level of the project does not change.

commit:     the #28 branch at 9f417515 (src/port/coop/test/pilot_aim.c: Andross' eyes after his last hand, a bomb into
            his inhale) on issue/combined-test-6 80a8e8ee
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL software renderer; up to four games on one PC, niced, one session at a
            time
what ran:   campaign.py --route all --players 4; campaign.py --levels venom-2-andross --players 4 with five seeds
            (default, 7,11,13,17,19,23, 101,...,606, 31,...,53, 59,...,79); --levels venom-andross,venom-2-andross
            --players 2; --levels venom-andross --players 4; test_all.py --no-build --only checks,campaign-4,views
            --lanes 1: PASS, 4/4 steps; lockstep_test.py --no-build --jobs 1: 74/74
result:     all 18 levels of the route equal on every frame to their level complete with four players, no desync
            report, Aquas (#366) included; the tool counts 14/18 as four levels break the one-spot rule of #345
            (Titania, Aquas, Venom 2 at 5.7 %, Macbeth). venom-2-andross with four pilots finishes on all five seeds
            (level frames 11050 to 14903; on 80a8e8ee 33142 on the default seed, and two of the seeds hit the 50000
            cap with fix 1 alone). NOT run: Release, Windows, two PCs, a real network, a person, route state between
            levels, --mortal, the mutation suites (no session, net or lockstep code changed). The QA level of the
            project does not change: automated.
```

```
date:       2026-11-16
commit:     issue/345-four-pilots (abd5e309; the escape runs on 7b2ce117, abd5e309 only wraps two lines) on
            issue/combined-test-6 82a44d62
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL software renderer; up to four games on one PC, niced, one session at a
            time
what ran:   campaign.py --players 4 --levels venom-andross (base 82a44d62 and 1a70bf21); --players 3 --levels
            venom-andross (base), --levels meteo (abd5e309); lockstep_test.py --only escape_look_three and
            escape_look_four --levels cases_inv (each step of the pilot's room, see NOTES 2026-11-16); test_all.py
            --no-build --only checks,campaign-4 --lanes 1: PASS, 3/3 steps; lockstep_test.py --no-build --jobs 1: 72/74,
            the two others (sim, desync_sim) lacked their programs and pass after building them: 2/2
result:     Venom/Andross with four pilots: frames on one spot per pair 237, 435, 314 on base, at most 9 after (the 5%
            rule passes); escape_look with three and four games runs a case on every player of the pilots' row, each in
            reach, no two pilots in one another, hashes and probe logs equal. NOT run: the other escape sessions
            (cases_noinv, route_*), the other rails levels with three or four, Release, Windows, two PCs, a person. The
            QA level of the project does not change.
```

```
date:       2026-11-15
commit:     issue/267-resume (the resume after a drop, decision 0016 part A, Proposed) on issue/267-repair
identity:   ROM US 1.0, Linux, GCC 16.2, Debug, OpenGL software renderer
what ran:   lockstep_test.py --only resume,resume_early,resume_three,resume_refused,resume_gone; coop_session_test sim
            (host_resume), coop_lockstep_test (reopen), coop_menu_test sim (resume); session_mutants.py 456/456,
            lockstep_mutants.py 23/23; test_all.py --mixed --base-ref origin/issue/combined-test-6 on 7ab59440:
            PASS, 61/61 steps, 17m24s
result:     a client stopped for 33 s (past the transport time-out and the host's 10 s without input) comes back into
            its slot and the level goes on where it stood: equal on every frame, no level start. In another slot, with
            a no, or when the wait of 30 s is over, the level starts again. NOT run: Windows, two PCs, a real connection
            that drops (a stopped process stands in), Release, a person. The QA level of the project does not change.
```

```
date:       2026-11-15
commit:     issue/267-repair (the repair of a desync in place, decision 0016, Proposed) on 07d9207b
identity:   ROM US 1.0, Linux, GCC 16.2, Debug, OpenGL software renderer
what ran:   lockstep_test.py --only resync,resync_targets,resync_three,resync_twice,resync_refused,resync_near,resync_lag;
            --only sim,desync_sim,desync,survive_desync,survive_three,desync_three,handover (the scenarios that look at
            the level start, now with SF64_COOP_TEST_NO_REPAIR=1); desync_mutants.py; check.py
result:     the scripted runs of two to four games on one PC pass: a flipped bit of each kind of value is written back at
            a barrier frame and the hash logs are equal from there to the end of the level run, with no level start; the
            refusal and the second desync within 300 frames take the level start; desync_mutants.py 29 of 29 caught.
            test_all.py --mixed --base-ref origin/issue/combined-test-6 on 30525d40 (the repair with the fixes of a
            second model's review): PASS, 61/61 steps, 19m10s. NOT run: Windows, two PCs, a person. The QA level of the
            project does not change.
```

```
date:       2026-11-15
commit:     issue/combined-test-6, the merge of issue/357-needle-origin (PR #361) into 7cf293dc
identity:   ROM US 1.0, Linux, GCC; no game started for this record
what ran:   git merge --no-ff --no-commit (no conflict: NOTES.md and the tools README merged by git);
            python tools/coop/check.py; python tools/coop/needle_search.py --help
result:     research only: a NOTES entry (2026-11-15, #357) and the search tool needle_search.py, which reads a ROM from an
            argument and holds no game data. No game code changed, so the gate on 0bc99fc4 (59 of 59, 20m33s) holds.
            The worker's headline (1,609 listed textures, best correlation 0.953, control passed) was rerun by the
            coordinator on a scratch ROM copy, since deleted; the 12-minute --raw stage was not rerun.
```

```
date:       2026-11-15
commit:     issue/combined-test-6, the merge of issue/358-release-workflow (PR #359) into the merge of PR #360
identity:   ROM US 1.0, Linux, GCC; no game started for this record
what ran:   git merge --no-ff --no-commit; one conflict, in the step list of tools/coop/test_all.py (injection-scan from
            #360 and release-check from #359 added at the same line, both kept); python tools/coop/check.py;
            package_test.py (35 of 35), release_check_test.py (14 of 14), injection_scan_test.py (9 of 9),
            lockstep_rules_test.py; both workflow files parse as YAML
result:     the release workflow (.github/workflows/release.yml, a workflow_call trigger in coop-build.yml, actions
            pinned by commit hash), tools/coop/release_check.py, package.py --release-tag, the notes template and the
            Releases section of MAINTAINING.md. Nothing of it has run on GitHub. No game code changed, so the gate on
            0bc99fc4 (59 of 59) holds for the game; the new steps run in the next gate.
```

```
date:       2026-11-15
commit:     issue/combined-test-6, the merge of docs/untrusted-content (PR #360) into dee185b8
identity:   ROM US 1.0, Linux, GCC; no game started for this record
what ran:   git merge --no-ff --no-commit (no conflict); git diff --cached docs/untrusted-content (empty);
            python tools/coop/check.py; python tools/coop/injection_scan_test.py (9 scenarios)
result:     AGENTS.md rule 13, the injection tripwire (tools/coop/injection_scan.py and its test, the step
            injection-scan) and the "Agent safety" section of MAINTAINING.md. No game code changed, so the gate on
            0bc99fc4 (59 of 59, 20m33s) holds for the game; the new step runs in the next gate.
```

```
date:       2026-11-15
commit:     issue/combined-test-6, the merge of docs/followup-rule (PR #356) into 0bc99fc4
identity:   ROM US 1.0, Linux, GCC; no game started for this record
what ran:   git merge --no-ff --no-commit (no conflict); git diff --cached docs/followup-rule (empty);
            python tools/coop/check.py
result:     documentation only: AGENTS.md ground rule 12 (follow-up issues only for a game bug, a rule question for
            the owner, or a real-hardware task). No code changed, so the gate on 0bc99fc4 (59 of 59, 20m33s) holds for
            this head.
```

```
date:       2026-11-14
commit:     issue/combined-test-6, the merge of issue/345-pilot-places (PR #349) into the merge of PR #348
identity:   ROM US 1.0, Linux, GCC; no game started for this record
what ran:   git merge --no-ff --no-commit; conflicts in docs/coop/NOTES.md (both entries kept), tools/coop/README.md
            (one row changed by both PRs, merged word by word) and tools/coop/lockstep_rules_test.py (the list of
            tests: test_aim from #348 and test_places from #349); no duplicate top-level function in
            lockstep_test.py, lockstep_rules_test.py or campaign.py; python tools/coop/check.py;
            python tools/coop/lockstep_rules_test.py
result:     the two PRs touch different C and tool code, the conflicts were in docs and the list of rule tests only.
            The runs of PR #349 are its own record (checks, lockstep 61 of 61, campaign-4, replay-test, hash-run-1,
            coop-off; escape_look_three rerun by the coordinator); the full gate on this merged head is the next
            step and its result is in the comment on PR #285.
```

```
date:       2026-11-14
commit:     issue/combined-test-6, the merge of issue/345-turret-aim-trace (PR #348) into f18733f5
identity:   ROM US 1.0, Linux, GCC; no game started for this record
what ran:   git merge --no-ff --no-commit (no conflict); git diff --cached issue/345-turret-aim-trace (empty);
            python tools/coop/check.py; python tools/coop/lockstep_rules_test.py
result:     the merged tree, before this record, is the tree of issue/345-turret-aim-trace at 59150e01, so its runs
            hold for it: the worker's record in PR #348 (aim_four and ma_turret_four, 2 of 2, rerun by the
            coordinator; checks, lockstep 61 of 61, replay-test, hash-run-1, coop-off, lockstep-mutants 22 of 22). The
            full gate runs on the head after PR #349 is merged as well; the last one is the record for f18733f5
            (59 of 59, 18m44s).
```

```
date:       2026-11-14
commit:     issue/combined-test-6, the merge of issue/342-bars-before-names (PR #347) into ce17520d
identity:   ROM US 1.0, Linux, GCC; no game started for this record
what ran:   git merge --no-ff --no-commit (no conflict); git diff --cached issue/342-bars-before-names (empty);
            python tools/coop/check.py; python tools/coop/lockstep_rules_test.py
result:     the merged tree, before this record, is the tree of issue/342-bars-before-names at 87cef76c, so its runs
            hold for it: the record of #342 above (names_four red then green; 11 of 11 steps and rates-rails,
            rates-all-range 3 of 3 on the C sources d118f78f). The full gate was not rerun on this head; the last one
            is the record for ce17520d (59 of 59).
```

```
date:       2026-11-14
commit:     issue/342-bars-before-names, C sources as built d118f78f (the later commits change docs and tools), on
            issue/combined-test-6 ce17520d (the red on the build of 74187b4b, the probe without the fix)
identity:   ROM US 1.0, Linux, GCC, OpenGL on a software renderer, no window; 4 game clients on one PC, UDP over
            loopback, through the join driver; Debug (Release for builds)
what ran:   python tools/coop/lockstep_test.py --no-build --only names_four (red on 74187b4b, green on d118f78f);
            python tools/coop/test_all.py --no-build --only checks,views,view-check,draw,builds,coop-off,lockstep,
            hash-run-2,replay-test and --only rates-rails,rates-all-range on d118f78f, --base-exe <Debug build of
            ce17520d>; python tools/coop/lockstep_rules_test.py
result:     automated, for the draw order of the other ships' shield bars and names (#342). Red: a bar drawn after a
            name it lies on, 492 times in the four games' traces. Green: none, hashes equal on 1580 frames, a bar
            lies on a name on the same frames as before (99 to 232 per game). 11 of 11 steps ok in 10m40s (lockstep
            61 of 61 scenarios, view-check, views, draw, builds, coop-off, hash-run-2, replay-test, checks) and 3 of
            3 ok in 12m11s (rates-rails, rates-all-range). The order is the trace's record of the display list; no
            picture of the screen was looked at. Not run: three clients, Windows, two PCs, a person looking at the
            screen.
```

```
date:       2026-11-14
commit:     issue/335-hud-lives, on issue/combined-test-6 ade4c08e (the red on the build of 4b035734, the probe
            without the fix)
identity:   ROM US 1.0, Linux, GCC, OpenGL on a software renderer, no window; 2 and 4 game clients on one PC, UDP
            over loopback, through the join driver; Debug
what ran:   python tools/coop/lockstep_test.py --no-build --only hud_lives (red on 4b035734, green on 145cd696);
            python tools/coop/test_all.py --no-build --only checks,view-check,coop-off --base-exe <build of
            ade4c08e> and --only hash-run-1,hash-run-2,replay-test on 145cd696; --only checks,lockstep on 668a48cc
result:     automated, for the lives number each client's HUD draws (#335). Red: a client looking through player 1,
            2 or 3 drew its own slot (2 for a pool of 1 with two games; 4 or 5 for a pool of 3 or 4 with four).
            Green: every game draws the pool on every frame, two and four games, also with the port's beta boost
            gauge, equal on 2150 frames. lockstep 57 of 57 scenarios, view-check, hash-run-1 and -2, replay-test,
            the checks and coop-off (co-op off hashes as ade4c08e does) pass. Not run: three clients, Release,
            Windows, two PCs, split screen, a person looking at the screen.
```

```
date:       2026-11-14
commit:     issue/329-rules-four, C sources as built d32fc9dc (the later commits change tools and docs), on
            issue/combined-test-6 ade4c08e
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window; 2, 3 and 4 game clients on one
            PC, UDP over loopback, through the join driver
what ran:   python tools/coop/lockstep_test.py --no-build --jobs 3 --only <name>, <name>_three, <name>_four for aim,
            macbeth_bombs, ma_turret, sy_robot_spread, sy_robot_pose, granga_spread and escape_look (all five
            sessions of escape_look each); python tools/coop/test_all.py --no-build --only
            checks,lockstep,hash-run-2,coop-off --base-exe <Debug build of ade4c08e> (twice, the first without the
            last two) and --only lockstep-mutants,replay-test,hash-run-1; python tools/coop/lockstep_rules_test.py
result:     automated, for the rules of #193, #272, #280, #281, #282, #302 and #303 with a third and a fourth player.
            All 21 scenarios pass, every game of a session equal on every frame (4000 to 10063 frames). Per rule and
            player: NOTES.md, 2026-11-14, #329. lockstep 59 of 59 scenarios in 6m25s and in 6m05s (aim_four,
            macbeth_bombs_four and ma_turret_four are new in it: 26, 84 and 49 s of 1356 scenario seconds in the first
            run, 26, 54 and 32 s of 1272 in the second, four at a time: 30 to 45 s of the step), every lockstep
            break caught, replay-test, hash-run-1, hash-run-2 and coop-off (co-op off hashes as ade4c08e does) pass,
            the rule checks' own test passes (rows broken for a third or fourth player fail). Each new scenario was red first for a reason of its own making (the tanks not 250
            apart, a probe without a place for its object, a trace that could not tell two players apart), none for
            a rule. Not shown: a turret's first shot at player 2 of four tanks; the escape's explosion for a player
            inside the pilots' row (player 1 of three, players 1 and 2 of four); the boss scenarios and the score
            probes with three or four players. Not run: Release, Windows and MSVC, two PCs, a person playing.
```

```
date:       2026-11-14
commit:     issue/14-lives-pool-start, on issue/combined-test-6 58b019c1 (the red on 58b019c1's own build)
identity:   ROM US 1.0, Linux, GCC, OpenGL on a software renderer, no window; 2, 3 and 4 game clients on one PC, UDP
            over loopback, through the join driver; Debug, and Release for the campaign run
what ran:   python tools/coop/lockstep_test.py --no-build --only pool_start (on 58b019c1's build, red, and on the
            branch); python tools/coop/test_all.py --no-build --only
            checks,lockstep,replay-test,hash-run-1,hash-run-2,coop-off --base-exe <build of 58b019c1>;
            lockstep_test.py --no-build --only survive_gaps_four; python tools/coop/campaign.py --players 4 --levels
            aquas --mortal on Release
result:     automated, for the pool's start value (decision 0007 rule 1). Red on 58b019c1: pool 2 with two, three and
            four players. Branch: pool 3, 4 and 5 from the first frame player 0 flies, every game of a session
            equal on 2000 frames. lockstep 56 of 56 scenarios, replay-test, hash-run-1 and -2, the checks and
            coop-off (co-op off hashes as 58b019c1 does) pass. A restart of the first level for three and for two
            games began with 4 and 3. Four clients without gInvincible in Aquas: game over at frame 7558, equal on
            the 6945 frames flown (5965 and 4946 with a pool of 2), so the level is still not finished that way.
            Not run: a route past the first level, a player joining or leaving between levels, the lobby's own
            start (menu_test.py), the number a HUD draws, Windows, two PCs, a person playing.
date:       2026-11-14
commit:     issue/322-players-campaign: campaign runs on the game code of issue/combined-test-6 8c342fbf with the
            tool of 5ea0a5e5; #324's fix 1be6625b (test code under src/port/coop/test and game/input.c), its red on
            8c342fbf's build
identity:   ROM US 1.0, Linux, GCC, OpenGL on a software renderer, no window; 3 or 4 game clients on one PC, UDP over
            loopback, through the join driver, a pilot on each; Corneria and Titania of the first table on Debug,
            every other campaign run on Release; test runs of other branches on the PC at the same time
what ran:   python tools/coop/campaign.py --players 3 --levels <level>, for corneria, titania, macbeth, aquas, meteo;
            --players 4 --levels <level> for each of the 18 entries of the route `all`; --players 4 --mortal for
            macbeth, aquas, titania, meteo, sector-y; one level per run. python tools/coop/lockstep_test.py --no-build
            --only replay_ends (Debug: on 8c342fbf's build and on 1be6625b; Release with
            COOP_TOOLS_MEETING_SPEED=max, 3 runs); --only survive_gaps_four on Release with
            COOP_TOOLS_MEETING_SPEED=max, 3 runs, two scenarios at a time; --only survive_three,survive_gaps_four on
            Debug; python tools/coop/test_all.py --no-build --only lockstep (on 1be6625b), then --only
            hash-run-1,hash-run-2,input,replay-test; python tools/coop/check.py
result:     automated, for the levels and frames listed, each flown once with the default seeds. Four clients: equal
            on every frame to the end on all 18 entries, 214950 frames in all (corneria 9859, titania 11853, macbeth
            13111, aquas 9237, meteo 19723, sector-x 11536, fortuna 7500, sector-y 9606, katina 13188, bolse 10667,
            area-6 14999, solar 10324, zoness 12426, sector-z 7507, venom-1 10497, venom-andross 7506, venom-2 5184,
            venom-2-andross 30227), every player flying in each. Three clients: equal to the end on corneria 9742,
            titania 11709, macbeth 11886, aquas 9718, meteo 19378. Four clients without gInvincible: equal on the
            frames flown, macbeth 9404, aquas 4946 and meteo 6790 to a game over, titania 11695 and sector-y 9622 to
            level complete; all four players lost shields in each. #324: replay_ends fails on 8c342fbf (`the hash
            logs differ at level frame 1698: players, globals`) and passes on 1be6625b (2700 frames equal; Debug, and
            3 of 3 on Release); survive_gaps_four 3 of 3 on Release at no frame limit (it failed 1 of 12 there
            before, by #324's count, so 3 runs do not prove the fix; the red and green of replay_ends do, for the
            cause they show). lockstep 53 of 53 scenarios, hash-run-1 and -2, input, replay-test and the checks pass.
            Not run: three clients on 13 entries of the route, other seeds, any single rule (an aim, a hit) with a
            third or fourth player, the picture with three other ships, three or four PCs, Windows, a person
            playing; co-op off against the base (no upstream file changed).
date:       2026-11-13
commit:     issue/302-303-304-macbeth-shogun, C sources as built 2d65e62d (#302's rule change: the nearest human in
            the window); red: the commit before it, e9dea93a (the first rule's code with the new test)
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window; 2 game clients on one PC, UDP over
            loopback, through the join driver; test runs of other branches on the PC at the same time
what ran:   python tools/coop/lockstep_test.py --no-build --only ma_turret (on 2d65e62d, and with --exe <build of
            e9dea93a>); python tools/coop/test_all.py --no-build --lanes 2 --base-exe <build of 684b6568> --only
            lockstep,checks, then --only hash-run-1,hash-run-2,replay-test,coop-off; python tools/coop/hash_check.py
            base --base <build of 684b6568> --level macbeth --frames 4000; one tool at a time in the checkout
result:     automated. A ready turret of a Macbeth train car holds its fire on 0 frames while a human is well inside
            its window (76 on the first rule's code, 68 of them with player 1 alone in it); with one human alone in
            the window 149 yaw steps go to that one's direction and 0 to the other's (11 and 151); with nobody in it
            73 to the nearer one's, 0 to the other's; 3 of 12 salvos start with player 1 alone in the window. Hashes
            equal on 4500 frames. lockstep 52 of 52 scenarios (aim and macbeth_bombs among them), checks, hash-run-1
            and -2, replay-test pass; co-op off equal to the build of 684b6568 on Corneria (5800 frames) and in
            Macbeth (5684 frames). Not run: three or four players, two PCs, Windows, Release, a person driving.
date:       2026-11-13
commit:     issue/302-303-304-macbeth-shogun, C sources as built 48cd67cd (later commits docs and the checks of one
            scenario), on issue/combined-test-6 684b6568; red build: the game code of 684b6568 with this branch's
            test code (b2beb6fa)
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window; 2 game clients on one PC, UDP over
            loopback, through the join driver; test runs of other branches on the PC at the same time
what ran:   python tools/coop/lockstep_test.py --no-build --only ma_turret, --only macbeth_bombs, --only shogun_bonus,
            one at a time, on this branch and with --exe <red build>; python tools/coop/test_all.py --no-build --only
            <steps> --lanes 2 --base-exe <build of 684b6568> for hash-run-1,hash-run-2; coop-off,view-check;
            replay-test; lockstep,checks; python tools/coop/hash_check.py base --base <build of 684b6568> --level
            macbeth --frames 4000, and --level sector-y --frames 3000
result:     automated. Macbeth's turrets (#302): with player 1 the nearer to a train car, 284 yaw steps of its turret
            go to player 1's direction and 58 to player 0's (0 and 235 on the red build); 3 of 11 salvos start with
            player 1 alone in the window (0 of 11). Car 7's flash (#303): a blast on player 1 is red on player 1's
            client and white on player 0's on 30 of 30 frames, a blast on player 0 the other way round, the fill
            the games hold equal (red build: white on both for player 1, red on both for player 0). Sector Y (#304):
            player 1's laser as the last hit pays the team 4 hits for a small Shogun and 11 for the last, as player
            0's does; Falco's pays 0 (red build: 0 and 0 for player 1). Hashes equal on every frame of every run;
            co-op off equal to the build of 684b6568 on Corneria (5800 frames), in Macbeth (hash_check.py base
            --level macbeth, 5684 frames) and in Sector Y's rails (4684 frames, before the Shoguns); the lockstep
            step 52 of 52 scenarios; view-check, replay-test, hash-run-1 and -2 pass. Not run: the Shoguns' death
            with one player against the base, a blast or a Shogun's last hit that a player makes in play (probes
            place them), three or four players, two PCs, Windows, Release, a person playing, a picture of the flash.
date:       2026-11-13
commit:     issue/280-281-hazards-aim, C sources as built 15ebf002 (later commits docs only), on issue/combined-test-6
            d726f9dd; red build: the game code of d726f9dd with this branch's test code (0fd87a2f)
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window; 2 game clients on one PC, UDP over
            loopback, through the join driver; up to 3 test runs of other branches on the PC at the same time
what ran:   python tools/coop/lockstep_test.py --no-build --jobs 2 --only macbeth_bombs,sy_robot_pose,granga_spread,
            sy_robot_spread,aim (this branch); --only macbeth_bombs,sy_robot_pose,granga_spread --exe <red build>;
            python tools/coop/test_all.py --no-build --only coop-off,hash-run-1,hash-run-2,rails-2 --base-exe <build
            of d726f9dd>; check.py and sp_audit.py --check (in build.py)
result:     automated. Macbeth (#280): a turret's shot and the blast of train car 7, placed on one tank at a time by
            the probe, hit player 1 2 of 2 times each, and a forced barrel roll of player 1 deflects the shot 2 of 2
            (0 of 2 each on the red build); player 0 2 of 2 on both builds; the bomb and beam cases of #272 2 of 2;
            never the other tank. Sector Y (#281): with player 1 the nearer, 587 angle steps of a robot's head and gun
            go to player 1's direction and 5 to player 0's (0 and 556 on the red build). Corneria (#281): 116 plasma
            shots of the Granga, none straight at a human, all within the spread of the nearest (7 straight at the
            human the spread did not move on the red build). Hashes equal on every frame of every run; sy_robot_spread
            and aim unchanged; co-op off equal to the build of d726f9dd on Corneria (5 of 5 steps). Not run: Macbeth,
            Sector Y and the Granga fight with one player against the base, a turret's own shot or a car a player
            blows up hitting player 1, the robot's body yaw, three or four players, two PCs, Windows, Release, a
            person playing.
commit:     issue/181-coverage (#181, #232, #284) on issue/combined-test-6 d726f9dd; the game code is the base's but
            for test code (pilot_aim.c's Katina entries, SF64_COOP_HASH_SLOTS_EVERY)
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window; views --pilot one game per run
            (local index 0 and 1, 6 frames of boot apart, high and low audio sample counts), campaign.py and
            lockstep_test.py two real clients over loopback in lockstep, a pilot on each, the same differences
what ran:   hash_check.py views --pilot on every level (groups per run); campaign.py --levels venom-2-andross,
            titania, sector-y, zoness, macbeth, bolse, area-6, katina (aquas: not within a hold); lockstep_test.py --only vehicle_end --levels
            titania; full_level.py --players 1 and 2 --slots-every 1
result:     automated. views --pilot equal on every frame to the end on all 17 campaign levels, Katina now through the
            Saucerer's defeat (its laser end fails the tools now: red on the base's pilot, green with the new one);
            venom-2-andross equal on the 60014 frames flown (the one-game pilot does not finish it). Two real clients
            with the audio and boot differences: venom-2-andross to the ending (37303 frames, the brain and the
            escape), Titania, Sector Y, Zoness, Macbeth, Bolse, Area 6 equal to the end; Katina equal but ended at the
            laser. vehicle_end Titania ok (level complete at 9399: Goras' 8 dying sites run). Level 4 differs from its
            first frame (voice clock, no audio heap reset; no menu reaches it). The burst at Granga's death fills the
            effect array with co-op off too. Not run: --mortal, Windows, two PCs, test_all.py.
commit:     issue/282-escape-hits b251f40b (bb6cc7e0 the red test), on issue/282-escape-look aeae394e
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window; 2 game clients per session on one PC,
            UDP over loopback, through the join driver
what ran:   python tools/coop/lockstep_test.py --only escape_look (on bb6cc7e0, red, and on b251f40b); --only aim;
            campaign.py --levels venom-2-andross; hash_check.py base --base <build of aeae394e>; test_all.py --no-build
            --only coop-off --base-exe <build of aeae394e>; check.py
result:     automated. #282, the owner's choice A: the explosions of Andross' escape hit every human. An explosion 450
            from player 1 (player 0 at least 510 away) sets its shields to 0 with a hit, takes it down on the next
            frame and it comes back beside player 0 150 frames later with 255 shields for a life of the pool, while
            player 0 flies on untouched; 550 away nobody is hurt; the exit's trigger does nothing for player 1; an
            explosion on player 0 leaves player 1 unhurt; the same with gInvincible on. Both games equal on every
            frame of all five sessions (7060 to 7080 frames). On the red commit the scenario fails: "an explosion in
            reach of player 1 did not take it down". aim ok (4000 frames). Venom 2 into Andross equal on all 37361
            frames to the ending, level complete at level frame 25439, downs 0, 0. Co-op off equal to the base on all
            5800 frames. Not run: Windows and MSVC, Release, two PCs, three or four players, a person flying into an
            explosion, the rest of test_all.py (the coordinator's gate runs it on the merged tree).
```

```
date:       2026-11-13
commit:     issue/282-escape-look, C sources as built 5722fd4f (1775a400 adds docs), on issue/combined-test-6 d726f9dd
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window; 2 game clients per session on one PC,
            UDP over loopback, through the join driver
what ran:   python tools/coop/lockstep_test.py --only escape_look (on this branch, and on a build of d726f9dd's C code);
            campaign.py --levels venom-2-andross; test_all.py --no-build --only checks,join; --only
            replay-test,exit-test,hash-run-2; --only lockstep,coop-off --base-exe <build of d726f9dd's C code>
result:     automated, as an observation (#282, no rule changed). Five sessions start at Andross' escape
            (SF64_COOP_JOIN_CHECKPOINT) and stay equal on every frame: an explosion or the exit's trigger 450 from
            player 1 for 60 updates leaves it untouched and ends nothing; the explosion on player 0 takes it down and
            kills it with gInvincible on or off; James' route stays over 3000 from every explosion in all three mazes
            (NOTES.md, 2026-11-13, #282). On the base the scenario fails "no escape". Venom 2 into Andross equal on all
            37267 frames to the ending. Steps ok: checks, join, replay-test, exit-test, hash-run-2, lockstep (52/52),
            coop-off (equal to the base on all 5800 frames). Not run: Windows and MSVC, Release, two PCs, three or four
            players, a person flying into an explosion.
```

```
date:       2026-11-13
commit:     issue/combined-test-6 (PR #285) with #288, #291 and #292 merged in: the C sources are those of 7e4385cc (#288
            changed the test join driver; #291 and #292 changed test tools and docs only); the runs are of 0b9dc392, the
            merged tree has the docs commit 3ceacfac after it, on 07c03c1f (coop)
identity:   ROM US 1.0, Linux, GCC 16.2, Debug and Release, OpenGL on a software renderer, no window; 2 or 3 game clients
            on one PC, UDP over loopback, normal priority, 4 game lanes
what ran:   python tools/coop/test_all.py --mixed (builds both configs), twice; the default (Debug) once; --mixed with the
            first rule of #292 once, on 47723983 (NOTES.md, 2026-11-13, #290 second part)
result:     automated. --mixed: 56 of 56 steps ok in 18m04s, both runs (builds, determinism, both rates steps, lockstep with
            results_hole, menu, join, net, session, steam, all seven mutant suites, replay-test, rails-2, rails-4,
            full-level, views, exit-test and wingman on Debug, and the check that no tracked file changed). Default
            Debug: 55 of 55 in 24m46s. coop-off was not run (no base build). The gate recorded below (52 of 53, on e8f038c6)
            is not of this head; these runs are. On 90594a98 with the old lanes menu's game_leave failed in 2 of 2 full runs
            (#293). Not run: Windows and MSVC, two PCs, a real connection that drops.
```

```
date:       2026-11-12
commit:     issue/combined-test-6 (PR #285): C sources as built 04af2b4d, the gate on its head e8f038c6 (the commits after
            04af2b4d change docs only), on 07c03c1f (coop)
identity:   ROM US 1.0, Linux, GCC, Debug (the Release build is the one the `builds` step compares), OpenGL on a software
            renderer, no window; 2 or 3 game clients on one PC, UDP over loopback
what ran:   python tools/coop/test_all.py --no-build --base-exe <build of 07c03c1f> --lanes 2 (53 steps, 42 minutes);
            before it, one scenario per run on 04af2b4d: lockstep_test.py --only macbeth_bombs, sy_robot_spread,
            other_bosses --levels macbeth, survive_gaps_checkpoints --levels andross, aim, bosses --levels andross;
            campaign.py --levels venom-2-andross; hash_check.py base --base <build of 07c03c1f>; then results_hole alone
            (see result)
result:     automated. 52 of 53 steps passed, among them coop-off (equal to the build of 07c03c1f), builds (Release
            against Debug), determinism, both rates steps, rails-2, rails-4, full-level, views, replay-test, the session,
            net, lockstep, desync and steam mutant suites (every break caught), and the check that no tracked
            file changed. The one failure is the `lockstep` step's scenario results_hole (#259): "seats: the one who left
            is player 3, the other 2". It is intermittent and also fails on the build of #259 alone: alternating, 6 of 8
            runs passed on each build (7 of 12 on this tree and 10 of 13 on #259 alone over all runs); the other 50
            lockstep scenarios passed (issue #286). The Andross end is reached with equal hashes (36998 frames), and
            survive_gaps_checkpoints --levels andross flies on to the ending (5339 frames). Not run: Windows and MSVC,
            two PCs, a real connection that drops, three or four players beyond the scenarios of #270, a person playing.
```

```
date:       2026-11-12
commit:     issue/272-macbeth-bombs, C sources as built c121da89 (later commits docs only), on 07c03c1f (coop)
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window; 2 game clients on one PC,
            UDP over loopback, through the join driver
what ran:   python tools/coop/lockstep_test.py --only macbeth_bombs (on this branch, on the test commit c670ff0c
            alone, and on 07c03c1f); --only vehicles --levels macbeth; --only vehicle_end --levels macbeth;
            --only aim; python tools/coop/test_all.py --no-build --only coop-off,effects,effects-allrange,rails-2,
            rails-4,shots,lowhealth-rails,lowhealth-allrange,full-level,wingman,hash-run-1,hash-run-2,draw,exit-test,
            replay-test; determinism.py --only no-draw; check.py; sp_audit.py --check
result:     automated. Macbeth's bomb fire and state-16 beams, placed on one tank at a time by a probe, hit player 1
            3 of 3 times each (0 of 3 on the test commit without the fix), player 0 3 of 3 (the control), never the
            other tank; hashes and probe logs equal on every frame. Macbeth to level complete with two pilots and
            the other runs unchanged; co-op off equal to 07c03c1f on Corneria and, by a scratch script, in Macbeth.
            Not run: the train's end's own bombs and beams hitting player 1 in a fight, two PCs, Windows, Release,
            three or four players, a person driving it.
```

```
date:       2026-11-12
commit:     issue/220-macbeth-end, C sources as built ebfdd215 (later commits docs only), on wave7-base 07c03c1f (coop)
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window; 2 game clients on one PC,
            UDP over loopback, through the join driver, a pilot on each
what ran:   python tools/coop/lockstep_test.py --only other_bosses --levels macbeth; --only w7macbeth_ram;
            --only vehicle_end --levels macbeth; --only vehicles; --only fox_refill_levels --levels macbeth;
            --only fox_refill_long --levels macbeth; --only other_bosses --levels <each of the other eight>;
            --only vehicle_end --levels titania (one per run); python tools/coop/campaign.py --levels macbeth;
            python tools/coop/hash_check.py base --base <build of 33bd5fe6>; check.py; sp_audit.py --check
result:     automated. Macbeth's train end goes to and faces the tank that was the nearer when each of its states
            started (906 and 396 frames toward player 1 when it was the nearer, 0 toward player 0; a build of this
            branch with fox_ma.c at wave7-base fails the same run). Its ram at the end of the track takes player 0
            down once and is not refilled under it (34 refills before the fix). Macbeth with two pilots to level
            complete, equal on every frame; the other bosses, vehicles, the refill tests and co-op off unchanged.
            Not run: two PCs, Windows, Release, three or four players, a person driving it.
```

```
date:       2026-11-12
commit:     issue/273-sy-robot-spread, build 103b864c717c, on coop 07c03c1f; red build 70e49d5caebf (the base's game
            code with this branch's aim trace); reference build 07c03c1f822d
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window; 2 game clients on one PC, UDP over
            loopback, through the join driver, gInvincible on both
what ran:   python tools/coop/lockstep_test.py --only sy_robot_spread (branch, red build, reference build), aim, steer,
            other_bosses --levels shogun (one scenario per run); test_all.py --only checks,draw,exit-test,coop-off
            --base-exe <07c03c1f>, then --only wingman, then --only shots,effects,effects-allrange,lowhealth-rails,
            lowhealth-allrange; Sector Y with one player from its level start against 07c03c1f (a scratch script with
            hash_check.py's play and compare, no tool does it)
result:     automated. Sector Y's robots spread their shots around the human they aim at (#273): equal on all 9500
            frames, 23 robot shots, the 10 plain ones at the nearest human (within 0.00), the 13 spread ones within 150
            in x and y of it, 11 around player 1 with a root mean square of 100. The red build fails: 11 of 11 spread
            shots with player 1 the nearer fly straight at it, and one with player 0 the nearer went to player 1. Co-op
            off equal to 07c03c1f on Corneria (5800 frames) and on Sector Y (9510 frames). The test_all.py steps:
            all ok. Not run: the steps that start three or more games at once (full-level, hash-run-1, hash-run-2,
            rails-2, rails-4, replay-test, determinism) and the rest of the default lockstep run, two PCs, Windows, a
            Release build, more than two players.
```

```
date:       2026-11-12
commit:     issue/267-survive-gaps, code 4f162f64 (the C of the branch), on wave7-base 07c03c1f (coop)
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window; 2 to 4 game clients on one PC,
            UDP over loopback, through the join driver; pilots on both clients (gInvincible but in Corneria, as
            campaign.py) or a feed
what ran:   python tools/coop/lockstep_test.py --only survive_gaps_route, survive_gaps_map, survive_gaps_map_lost,
            survive_gaps_venom_jump, survive_gaps_four, and survive_gaps_checkpoints --levels <one level> for katina,
            bolse, andross and corneria, meteo, sector_x, area_6, sector_y, venom_1, solar, zoness, macbeth, titania,
            aquas (each @ring: the level's own ring put where player 2 flies), one scenario or level per run;
            regression: survive_desync, survive_three, survive_checkpoint, survive_checkpoint_allrange,
            survive_next_level, stall, frozen, save_own, vehicles --levels macbeth; join_test.py; check.py
result:     automated. Decision 0014 beyond Corneria and three players. A level that started again (Corneria; Meteo
            with the route it carried) flown to its end, the map and the next level: equal on every frame, the same
            route and save on both games at every level and map. A desync and a lost player on the map: the level
            the team last entered starts again from its own level start, the map's changes dropped, equal on 600
            frames. A restart at the game's own checkpoint in 13 levels (11 rails rings, Katina, Bolse), each flown
            on to the level's end equal on every frame; in Andross' second part the restart at the brain held for
            4872 frames, but the pilots ran out of lives there, so its end was not reached. A restart in Venom 2's
            second part from the point Venom 1's jump leaves, flown on into Andross. Four players: one lost, the
            level started again for three; a second lost, again for two. Fault found and fixed: a restart at
            Macbeth's checkpoint parted again 34 frames in (the tank's state and Macbeth's rail survived the level
            start); seen on ebe1afbb, gone on 4f162f64. Not run: two PCs, Windows, a real connection drop, a Release
            build, what a player sees and hears.
```

```
date:       2026-11-12
commit:     issue/275-andross-pilot at 3cd90834 (build 3cd90834ee4f; pilot_andross.c, campaign.py) on 07c03c1f
            (coop); the failure on the reference build of 07c03c1f
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window, 2 clients per run over loopback
            through the join driver, lockstep, a pilot on each client, gInvincible and gInfiniteBombs on both
what ran:   python tools/coop/campaign.py --levels venom-2-andross --lock <file>, also with --seeds
            17,71,170,710,1700,7100; --levels corneria,venom-andross; the same session from Venom 2 with 10 more sets of
            start seeds; lockstep_test.py --only full and --only bosses --levels andross; test_all.py --no-build --only
            checks,replay-test,exit-test,hash-run-2,full-level; #270's survive_gaps_checkpoints --levels andross on a
            scratch merge of #270 and this branch
result:     automated. Andross' second part, after Venom 2 (the face, the brain, the escape) to the ending: equal on
            every frame, 36461 frames compared, level complete at the escape's exit at level frame 25439, downs 0, 0;
            with the other seeds 33146 and 23281; each of the 10 seed sets to the ending, equal; all three of the
            escape's mazes flown. #270's scenario with this branch: run 2 to the ending, equal on 4313 frames. On
            the reference build the same session ends in a game over: an escape explosion sets player 0's shields to
            0 whatever gInvincible says (src/overlays/ovl_i6/fox_andross.c:751), and the old pilot flew into one.
            Corneria and Venom/Andross' first part as on 2026-11-11 (10601 and 7581 frames, equal); full, bosses:
            ok; test_all: 6/6. Not run: two PCs, Windows, Release, --mortal, other_bosses, vehicle_end.
```

```
date:       2026-11-13
commit:     issue/145-stray-reads: 8000bb37 (Aquas) and e9e130f1 (audio) on d726f9dd (issue/combined-test-6)
identity:   ROM US 1.0 (the archives shared for the run), Linux, GCC 16.2.1, Debug, plain and with AddressSanitizer
            and UBSan (build-asan), OpenGL on a software renderer, no window; one game per run, no session; the
            sweep with 2 players by gCoopDebugPlayerCount, three games at a time on a PC other runs shared
what ran:   python tools/coop/w7asan_sweep.py baseline and sweep (17 levels in nine pieces, 206785 frames) on the
            sanitizer build of the fix, baseline and Aquas on that of the base; hash_check.py base; a pilot flight
            of Aquas on the base build and on the fix, compared with hash_check.py diff; test_all.py --no-build
            --only determinism and --only hash-run-1,hash-run-2,replay-test
result:     QA level none (one game per run). Before: UBSan's bounds report in aADPCMdecImpl in every run (the
            sanitizer clamp of audio_synthesis.c), a float cast at fox_aq.c:4254 in Aquas, and, the clamp taken
            out, a heap read past a sample in aLoadBufferImpl. After: w7asan: PASS, 17 of 17 levels to level
            complete, 0 reports that fail the run (7, 9 and 24 known or listed), none of the three. Co-op off equal
            to the build of d726f9dd on 5800 frames; Aquas equal on 9424 frames; determinism 2/2, the hash and
            replay steps 4/4. Not run: Windows, MSVC, ARM, Release, two clients, the full test_all.py.
            docs/coop/NOTES.md, 2026-11-13, #145, #232, #276.
```

```
date:       2026-11-12
commit:     issue/262-stray-reads: the sweep on the game code of wave7-base (07c03c1f), the runs after the fixes on
            a7e3f2c2
identity:   ROM US 1.0, Linux, GCC, Debug with AddressSanitizer and UBSan (build-asan), OpenGL on a software
            renderer, no window; one game per run, 2 players by gCoopDebugPlayerCount, no transport; each level
            started past its intro, gInvincible but in Corneria, gInfiniteBombs in Zoness and at Andross
what ran:   python tools/coop/w7asan_sweep.py baseline; python tools/coop/w7asan_sweep.py sweep (17 levels, 229304
            frames, 71 minutes), and the same again after the fixes
result:     QA level none (one game per run). Before: 17 AddressSanitizer and 18 UBSan bounds reports in 71 distinct
            lines, 17 of them not known as harmless: six places that read or wrote outside an array (the map's
            mission bar, Aquas' jellyfish, Venom 1's Golemech, Katina's team at the end, Macbeth's texture scroll,
            which ended that game at frame 4494, and the test pilot at Goras). After: w7asan: PASS, 17 of 17 levels
            to level complete, 0 reports that fail the run (7, 10 and 28 known or listed). Two clients on the plain build of a7e3f2c2 (automated): eels,
            vehicle_end macbeth, aquas and titania, campaign.py venom-1 and katina, each equal on every frame; co-op
            off equal to the reference build on 5800 frames. Not run: Windows, MSVC, a Release build, a session
            under the sanitizers, test_all.py. docs/coop/NOTES.md, 2026-11-12, the sanitizer sweep.
```

```
date:       2026-11-11
commit:     issue/session-survives at 921d6411, on top of a4867d99 (coop)
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window; 2 or 3 game clients on one PC,
            UDP over loopback, through the join driver and through the real menu
what ran:   python tools/coop/lockstep_test.py --only survive_desync,survive_three,survive_checkpoint,
            survive_checkpoint_allrange,survive_next_level,save_own,desync,handover,stall,frozen,left,host_left
            (one scenario per run); python tools/coop/menu_test.py --game; python tools/coop/join_test.py;
            python tools/coop/hash_check.py base --base <build of a4867d99>
result:     automated. A session survives a desync and a lost player: the level starts again from the host's state
            and is equal on its first 600 frames in every scenario (from the level's start; from a rails checkpoint
            on Corneria; from Fortuna's all-range checkpoint; in the level after the map, with the campaign's values;
            with a client that stopped sending input or was frozen and came back with the session id; with one of two
            clients gone). Both co-op logs name the first differing field as desync_report.py diff does (#189). With
            nobody left, or after two restarts that part at once, the session ends as before. menu_test.py --game
            8/8, join_test.py 5/5, co-op off equal to the base build on 5800 frames. Not run: two PCs, Windows, a
            real connection drop, a Release build, four players, the map after a level that started again.
```

```
date:       2026-11-10
commit:     issue/map-host-save-impl, code 00a34694 (build 00a3469451fe) and 4bbf2898 (build 4bbf289836e3, the same
            code and docs), on issue/combined-test-4 b98c3870; base b98c38708b44
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window, 2 clients over loopback through
            the join driver, lockstep, a pilot on each client, each game with its own save file (tools/coop/make_save.py)
what ran:   python tools/coop/lockstep_test.py --only map_saves, map_saves_host_full, map_saves_equal, save, save_own,
            full, handover, menu, leave (one scenario per run); join_test.py; hash_check.py base --base <coop 0e5a5cf6>
result:     automated. Two different saves (decision 0009 item 8): equal on every frame from Corneria's level start
            through the map into the next level (Meteo) and 300 frames of it: host blank and client all cleared 11689
            frames, host all cleared and client blank 11449, both all cleared 11449. After the session every
            default.sav byte for byte as before, the host's too, and each game's save in memory its own again; in the
            session both held the host's progress, the client its own sound settings. On b98c38708b44 both orders part
            at frame 10582, 41 frames into the map. save, save_own, full, handover, menu, leave: ok; join_test 5/5;
            co-op off equal to coop on all 5800 frames. Not covered: the alternate exit, two PCs, Windows, Release.
```

```
date:       2026-11-10
commit:     issue/181-views-later-parts (pilot_aim.c, views --pilot), on 80ff9be6
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window, one game per run (local index 0
            and 1, the second 6 frames ahead since boot, high and low audio sample counts), no transport, 2 players by
            gCoopDebugPlayerCount, gInvincible, each level started past its intro
what ran:   python tools/coop/hash_check.py views --pilot --level <name>, one level per run, all 17 campaign levels and
            level 4; hash_check.py slots --level meteo,katina,zoness,area-6 --frames 9000
result:     QA level none (one game per run). Equal on every frame to the map or what follows level complete:
            Corneria 10215, Meteo 14828, Sector X 12517, Solar 10212, Fortuna 8811, Katina 15823, Sector Z 5572,
            Venom 2 17911, Venom 1 10147, Aquas 7973, Titania 53552, Macbeth 11524 (there the pilot's own game
            differed from both clients on 6 single frames, gRadioState). Equal on every frame flown, level not
            finished by the pilot: Area 6 60014, Sector Y 36014, Zoness 24014, Bolse 24014, Andross 24014, level 4
            24014 (no end). Not covered: Training (no level complete), level 15 (crashes with co-op off too).
            slots: PASS, co-op minus single player median effects 0 to +12; the explosion mark piles up in Katina.
```

```
date:       2026-11-10
commit:     issue/28-campaign-run (campaign.py) on 80ff9be6, against the build of issue/181-views-later-parts a36dea0a
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window, 2 clients per level over loopback
            through the join driver, lockstep, a pilot on each client, gInvincible on both but in Corneria
what ran:   python tools/coop/campaign.py --route all --lock <file>; then --levels corneria and --levels titania
result:     automated. Equal on every frame, hash and input logs, from the level start to the map or what follows level
            complete, no desync report: Corneria 10291, Meteo 21410, Fortuna 9426, Sector X 12155, Titania 45111, Venom
            1 11172, Aquas 8599, Sector Z 6505, Venom 2 17968, Katina 16751, Solar 12711, Macbeth 11315. Equal on every
            frame flown, the pilot did not reach the end: Bolse 26312, Venom (Andross) 26059, Sector Y 36131, Zoness
            26041, Area 6 40270. Downs: 0 on every level.
```

```
date:       2026-11-10
commit:     issue/25-chaos-numbers (chaos_run.py) on 80ff9be6, against the build of issue/181-views-later-parts a36dea0a
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window, 2 clients over loopback through
            the join driver, the client's datagrams through chaos/relay.py, a pilot on each client, real time
what ran:   python tools/coop/chaos_run.py --seeds 1,2,3 --frames 6000 --lock <file> (every profile);
            python tools/coop/chaos_run.py --profiles lan --seeds 1 --outages 5,9,12 --lock <file>
result:     automated. 18/18 profile runs reached frame 6000 equal on every frame, each equal to the first: lan and
            good_wifi waited 0 to 44 ms in all, bad_wifi 0.4 to 0.5 s, mobile_tether 3.5 to 6.6 s, transatlantic
            2.7 to 15.9 s, hell 151 to 154 s (longest single wait 0.8 to 1.4 s, 26 to 28 % of datagrams dropped).
            Link down 5 s and 9 s: waited out, equal. Link down 12 s: the session ends after 10 s without input
            (frame 3059). One PC, loopback, no real WAN.
```

```
date:       2026-11-08
commit:     issue/145-windows-release, game code at 4283e076
identity:   ROM US 1.0, Windows 11, MSVC 19.44 (14.44.35207), Release and Debug from build.py (Visual Studio 2022),
            DirectX 11, drawn in real time, 2 players by gCoopDebugPlayerCount, input by rule through the menus, no
            transport
what ran:   python tools/coop/hash_check.py builds --debug build/x64/Debug/Starship.exe
            --release build/x64/Release/Starship.exe; python tools/coop/hash_check.py rates
            --exe build/x64/Release/Starship.exe (30, 60, 120, 144, 360 fps)
result:     PASS on both. builds: two Release runs equal, and Debug equal to Release, on 10500/10500 rail frames and
            8000/8000 all-range frames. rates: 60, 120, 144 and 360 fps each equal to 30 fps on all 10500 rail and
            all 8000 all-range frames, every run with the draws its rate asks for. Each run's replay result is
            FAIL_MISMATCH at frame 0, as for every co-op run (see Test plan). About 35 min in all
```

```
date:       2026-11-06
commit:     issue/10-rails-player2, game code at e3aaaa4a, on 95962d04
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window, 1 client per run, no transport,
            input by rule (Corneria's rail section into all-range, 10500 frames), players 2 to 4 from the replay file
what ran:   python tools/coop/player_trace.py rails --players 2, and --players 4; hash_check.py run <rail replay>
            --players 2 --poke-frame 5400 --poke-player 1; one plain 1-player run of 95962d04 and of this commit,
            compared with hash_check.py diff; player_trace.py run with input by rule into all-range; hash_check.py run
            --players 2 --poke-player 1 and probe --players 2
result:     PASS on all. Rail section 4525 frames, 2 and 4 players: gPathProgress, gPathVelZ and gPathTexScroll equal
            single player on every frame, largest difference 0.000, path speed 20 to 70, section ends on the same frame.
            Hash, 2 players on rails: A = B on 10500/10500 frames, poke in player 2 at 5400 first seen at 5400
            (players). Co-op off: 10512/10512 common log rows equal to 95962d04. Before: player 1 parked for all 4598
            rail frames, FAIL. Without CoopPlayers_FollowPath: gPathProgress matches on 26 of 4525 frames, FAIL.
```

```
date:       2026-11-06
commit:     issue/53-hash-players at 47a90af5, on a69c811a
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window, 1 client per run, no transport,
            input by rule (Corneria, all-range, 5800 frames)
what ran:   python tools/coop/hash_check.py probe --players 2, probe --players 1, run --players 2 --poke-player 1, run;
            one plain 1-player run of a69c811a and of this commit, compared with hash_check.py diff
result:     PASS on all four. Probes 2 players: player 1 14/14 (10 parked, 4 flying), player 0 14/14, iwork 14/14 twice,
            scenery360 5/5 twice. A = B on 5800/5800 frames with 1 and with 2 players; poke in player 2 at 5400 first
            seen at 5400 (players); poke in an actor at 5400 first seen at 5400 (actors). Co-op off: 5801/5801 log rows
            equal to a69c811a, every region. Same checks on the test commit 54837e0e: FAIL, quoted in the PR.
```

```
date:       2026-11-06
commit:     issue/67-hash-player-arrays at 14a353d2, on 95962d04
identity:   ROM US 1.0, Linux, GCC, Debug, OpenGL on a software renderer, no window, 1 client per run, no transport,
            input by rule (Corneria, all-range, 5800 frames)
what ran:   python tools/coop/hash_check.py probe --players 2, probe --players 4, probe --players 1,
            run --players 2 --poke-player 1, run; two plain 1-player runs of 95962d04 and of this commit, compared in
            pairs with hash_check.py diff
result:     PASS on all five. Per-player arrays, co-op slots, team arrays: all seen for players in the level, 14/14 and
            4/4; parked players, players who do not exist and unread slots leave the hash alone. A = B on 5800/5800
            frames with 1 and with 2 players; poke in player 2 at 5400 first seen at 5400 (players). Co-op off: no
            difference on 5821 and on 5809 common rows, every column, each past the 5800 recorded frames. Same probe on
            the test commit edca28d4: FAIL, 64 checks, quoted in the PR.
```

```
date:       2026-11-06
commit:     issue/55-session-tests, on a69c811a
identity:   no game, no ROM; Linux, GCC, Debug; 2 or 3 processes, UDP over loopback, chaos relay
what ran:   python tools/coop/session_test.py, then with --asan; python tools/coop/session_mutants.py, then with --asan;
            python tools/coop/net_mutants.py
result:     9/9 scenarios, plain and under AddressSanitizer and UBSan. All 129 session breaks caught (139 break-and-test
            pairs), all 3 sanitizer breaks caught, all 16 transport breaks caught (20 pairs). Handshake and transport
            only, not co-op play.
```

```
date:       2026-11-06
commit:     issue/58-session-characters (WP-34), on 95962d04
identity:   no game, no ROM; Linux, GCC, Debug; 2 to 4 processes, UDP over loopback, chaos relay
what ran:   python tools/coop/session_test.py, then with --asan; python tools/coop/session_mutants.py, then with --asan;
            python tools/coop/net_test.py
result:     12/12 scenarios, plain and under AddressSanitizer and UBSan, with three clients in characters, taken and
            taken_bad_wifi. All 225 session breaks caught (238 break-and-test pairs), all 4 sanitizer breaks caught,
            17/17 transport scenarios. Session only: nothing in the game calls it yet, and until WP-17 a character
            changes nothing in a level.
```

```
date:       2026-11-05
commit:     issue/19-session (WP-21), on 1ec6c677
identity:   no game, no ROM; Windows 11, MSVC 19.44, Debug; 2 or 3 processes, UDP over loopback, chaos relay
what ran:   python tools/coop/session_test.py
result:     9/9 scenarios: virtual network (identity wire form and fuzz, transport endings, 10 mismatch cases, two
            clients, broken and silent peers, 80 lossy runs), then real processes: match, build, ROM, CVar,
            platform warning, two clients, a match through bad_wifi and a refusal through hell. Handshake only;
            the game glue (CoopIdentity_FromGame) compiles but has not run.
```

```
date:       2026-11-05
commit:     326b4572
identity:   ROM US 1.0 (SHA-1 d8b1088520f7c5f81433292a9258c1184afa1457), Linux, GCC 16.2.1, Debug, OpenGL,
            USE_NETWORKING on
what ran:   boot with a private SHIP_HOME and no input, game state read through gdb every 7 s, one screenshot
result:     title screen at frame 3131, still running at frame 3762, no crash. Boot only: nothing calls the
            transport yet, so no socket was opened inside the game.
```

```
date:       2026-11-05
commit:     fdd01ee1
identity:   no game, no ROM; CI on Linux (GCC) and Windows (MSVC), Release; 2 or 3 processes, UDP over loopback, chaos relay
what ran:   python tools/coop/net_test.py --config Release
result:     17/17 scenarios on both. Transport only, not co-op play.
```

```
date:       2026-11-05
commit:     12329623
identity:   no game, no ROM; Linux, GCC, Debug; 2 or 3 processes on one machine, UDP over loopback, chaos relay
what ran:   python tools/coop/net_test.py
result:     17/17 scenarios: virtual network with 200 seeds, every relay profile, corruption, outages, timeouts,
            killed client, full host, two clients, junk datagrams. Transport only, not co-op play.
```

```
date:       2026-11-05
commit:     issue/2-determinism (WP-02), on top of e8c4e6a2
identity:   ROM US 1.0, Windows 11, MSVC 19.44, Debug, DirectX 11 (OpenGL in one run), 1 client per run, no transport
what ran:   python tools/coop/determinism.py local/replays/corneria.sfcr
result:     PASS. 6/6 variants (base-2, opengl, window, audio-low, audio-high, no-fma3) equal to base on 13545/13545
            frames; 7 replays PASS; 1040 s
```

```
date:       2026-11-04
commit:     issue/4-state-hash (WP-04), on top of 070256bd
identity:   ROM US 1.0, Windows 11, MSVC 19.44, Debug, DirectX 11, 1 client per run, no transport
what ran:   python tools/coop/hash_check.py run local/replays/corneria.sfcr
result:     PASS. A = B on 13545/13545 frames; poke at 6772 first seen at 6772 (actors); 3 replays PASS; 467 s
```

```
date:       YYYY-MM-DD
commit:     <hash>
identity:   <ROM version, OS, compiler, backend>
what ran:   <command>
result:     <pass/fail counts, first failing frame>
```

## Follow-up item 8 checks (2026-12-19)

Work in the uncommitted follow-up change (follow-up item 8: a local split-screen pair joins an online session as one
client, with explicit seats, a protocol bump to 18, and tests). Windows 11, MSVC 19.44, Release mirror build (no
`sf64.o2r`).

- Build: `Starship`, `coop_session_test`, `coop_menu_test`, `coop_lockstep_test`, `coop_input_test` built after
  copying the changed sources to the mirror and deleting stale `.obj` files.
- `coop_session_test.exe sim`: PASS, including new host pair tests (two seats, both picks, full refusal, remove, late
  pair, pair rejoin) and client pair tests (pair hello flag, two-seat welcome, picks per seat, roster validation, pair
  rejoin wire).
- `coop_lockstep_test.exe`: 11/11 scenarios, 2610010 checks; new `pair` scenario has two local slots at one peer and
  host input reaching both, with lossy/duplicate traffic.
- `coop_menu_test.exe sim`: PASS, 50 scenarios; new `split_pair` scenario joins as a pair, shows both choice rows,
  picks for both seats, starts the level with both characters, and comes back into both seats after a lost connection.
- `coop_input_test.exe`: 16893/16893 checks; new `TestSeats` checks controller ports 0 and 1 driving two explicit
  player seats, press edges per port and `CoopInput_ControllerAt`.
- `python tools/coop/session_mutants.py --check`: PASS, all 469 patterns match `session.c` once (patterns updated for
  explicit seats). The full mutation run was not run.
- Not run: asset/game scenarios (`split_test.py`, menu in the real game) because the mirror has no game assets; the
  real Split-screen UI was not viewed.

## Follow-up checks (2026-12-19)

Work in the uncommitted follow-up change (late join, room browser, room controls, incoming damage balance, target
callout, lobby voice and push-to-talk; item 8 split-screen pair not implemented).

- `coop_session_test.exe sim` (Release mirror build): PASS, all handshake, room, late-join, room-controls, refusal and
  lossy runs.
- `coop_menu_test.exe sim` (Release mirror build): PASS, 49 scenarios, including room controls and callout.
- `python -I tools/coop/voice_test.py`: PASS, 678 checks.
- `python -I tools/coop/session_mutants.py --check`: PASS, 469 patterns match `session.c` once.
- `python -I tools/coop/check.py` in this checkout: FAILED in environment checks that use long workspace paths
  (`WinError 206` in run-folder/audit/crash unit tests) and git-init checks; the source check that failed first
  (`session_mutants.py --check`) was fixed and passes alone. Not run: real game / `--game` scenarios, Open Net server
  loopback and assets-dependent tests (the mirror build has no `sf64.o2r`).

## Follow-up items 5, 6, 7, 8, 9 and 10 checks (2026-12-19)

Work in the uncommitted follow-up change (local seat controls/rumble/hot-plug, per-seat identity and voice, co-op
progression/ending/ranking, enemy fire balance, room flow, and session recording/replay/spectator). Windows 11, MSVC
19.44 Release mirror build (no `sf64.o2r`).

- Build: `Starship`, `coop_session_test`, `coop_menu_test`, `coop_lockstep_test`, `coop_input_test` built after copying
  the changed sources to the mirror and deleting stale `.obj` files for every source that includes a changed header.
- `coop_session_test.exe sim`: PASS (identity, 12 mismatch cases, two clients, broken/silent/raw peers, scripted
  transport, characters, level start, names, pictures, ship colors, 120 lossy runs).
- `coop_lockstep_test.exe`: 12/12 scenarios, 2610866 checks; new `record` scenario writes a `.sfcrec` record and
  replays it offline through `CoopLockstep` with delay 0 (856 checks).
- `coop_menu_test.exe sim`: PASS, 51 scenarios; new `room_flow` covers per-seat names and pictures on a pair, pair
  labels, ready check blocking and unblocking Start, host and pair random pick, and the 30 s AFK hint clearing when
  the client gets ready. Balance checks now include `CoopBalance_FireTimer` and `CoopBalance_ExtraShots`.
- `coop_input_test.exe`: 16893/16893 checks.
- Save/progression test (run from the short mirror path because the workspace path exceeded Windows' path limit):
  `python tools/coop/save_merge_test.py` PASS, 23 cases and 21/21 mutants caught, including the ending byte in the
  own save, the separate `coop_ranking.dat` rows, and the existing earned-planet merge. Built with MinGW GCC without
  sanitizers.
- `python tools/coop/session_mutants.py --check`: PASS, all 469 patterns match `session.c` once (patterns updated for
  per-seat names and room flow). The full mutation run was not run.
- Not run: real game/UI and asset scenarios (no `sf64.o2r`), live in-game spectator (only offline replay exists),
  the full session mutation run, and the real Steam/hot-plug hardware paths. The new menu controls were built but not
  viewed in the game window.

## Protocol 19 direct coverage and review checks (2026-12-19)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- `coop_session_test.exe sim`: PASS, including new room state, pair partner, per-seat identity, host random pick and
  malformed ready/room/name/avatar cases.
- `coop_menu_test.exe sim`: PASS, 51 scenarios. `coop_lockstep_test.exe`: 12/12, 2610866 checks.
  `coop_input_test.exe`: 16893/16893 checks. `Starship` and all four test targets built.
- `python tools/coop/session_mutants.py --check`: PASS, all 534 patterns match `session.c` once.
- Focused mutation run of the 65 new/changed protocol 19 and per-seat breaks: all 65 caught.
- Review: removed redundant `readyDue` sets in `Host_Hello` and `Host_Rejoin` (`Host_RoomChanged` sets it for every
  joined peer), renamed `Peer.readySent` to `roomShared` to match its meaning, simplified host `SetSeatName`, and made
  client room-state validation reject a host that is not ready, a partner that points to the host, or a partner map
  that is not a matching pair. Docs corrected: ship colors stay one scheme per client; names and pictures are per seat.
- Not run: full `session_mutants.py` run, real game/UI and asset scenarios (no `sf64.o2r`), live in-game spectator,
  real gamepad hot-plug and Steam paths.

## Follow-up items 1, 2, 4, 5, 6 and 11 checks (2026-12-19)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- `coop_session_test sim`: PASS, including `Script_JoinCode` (clean rules, wrong/missing/right code, open host, client
  HELLO code, refusal text), `Script_Spectator` (flags, 0/0 welcome, no seat, malformed flags 3, save/level start to a
  spectator, leave without recovery, client welcome/roster/level start) and per-seat ship colors.
- `coop_menu_test sim`: PASS, 52 scenarios. New checks: join code from the menu, wrong/right code join, ranking row
  line, spectator join from the menu, relay room takeover by the idle client.
- `coop_lockstep_test`: 12/12 scenarios. `Starship` Release built with `menu_window.cpp` and `menu_game.c` changes.
- `python tools/coop/session_mutants.py --check`: PASS, all 536 patterns match `session.c` once.
- Focused mutation run: `hello_not_read`, `join_code_not_checked`, `join_code_lax_wire`, `host_not_joined` all caught.
- Debug build found an uninitialized trailing byte in `JoinCode_FromWire` (fixed with `memset`); Release tests had
  masked it.
- Not run: full mutation run, real game/UI and asset scenarios (no `sf64.o2r`), live in-game spectator, real relay
  takeover across two PCs, real gamepad hot-plug and Steam paths. The new menu controls were built but not viewed.

## Review cleanup and spectator coverage (2026-12-19)

- `coop_lockstep_test`: 13/13 scenarios. New `spectator` scenario checks the host `spectatorPeers` link, confirms the
  spectator sends only header-only confirmations (no input blocks), reads every player's input, never stalls the
  players, and that the host refuses an input block from the spectator link.
- `coop_menu_test sim`: PASS 52 scenarios, with new checks that a spectator view has no player number or character
  choices, and that a spectator leaving during a level does not end the host session. Split-pair rejoin now checks
  names, pictures and both ship colors survive.
- `coop_session_test sim`: PASS. `Starship` Release built. `session_mutants.py --check`: all 536 patterns match once.
- Fixed from review: spectator `LEFT` now carries a spectator flag so the host menu does not end the session;
  client spectator views use no player seat; pair rejoin restores both names, pictures and ship colors; after a
  welcome every local ship color is sent again, Standard included; the host refuses input blocks from spectators.

## Mutation survivors follow-up (2026-12-19)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Debug mirror build (no `sf64.o2r`).

- `coop_session_test.exe sim`: PASS.
- `python tools/coop/session_mutants.py --check`: PASS, all 533 patterns match `session.c` once.
- Added direct coverage for a rejoin while a recovery is under way (`host_resume`): JOINED has `resumed == 0`, the
  recovery finishes and the level starts again. Added a check that a rejoin with resume off has `resumed == 0`
  (`host_rejoin`).
- Removed stale break entries and redundant code: `names_258_client_before_welcome` and
  `client_room_before_welcome_taken` (the `CLIENT_ACTIVE` guards were redundant with `selfCount == 0`), and
  `resume_other_slot_no_recover` (dead condition after explicit seats). Retargeted `names_258_client_never_sends` to
  the local loop and checked it is caught.
- Review cleanup: removed the same redundant `CLIENT_ACTIVE` guards from `Client_SendAvatar` and `Client_SendShip`,
  added one comment in `Client_Poll` that `selfCount == 0` blocks all four sends before the welcome, and renamed
  `resume_other_slot_resumes` to `resume_during_recovery_resumes`.
- Focused mutation runs: `resume_during_recovery_resumes` and `resume_flag_stale` caught; retargeted
  `names_258_client_never_sends` caught. PROTOCOL.md now says a rejoin during a recovery restarts the level, not a
  rejoin in another slot.
- Full Debug mutation run after the fixes: `RESULT: all 526 breaks caught (547 break-and-test pairs)`, no survivors.
  All eight Debug targets rebuilt first.
- Not run: real game/UI and asset scenarios (no `sf64.o2r`).

## Speaker mark on the ship (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- `src/port/coop/game/view.c`: each other player's ship tag draws a small green speaker mark beside the name when
  `CoopVoice_SpeakingMask()` marks that player's slot, with a dark shadow; tag bounds and placement include the mark.
  No network protocol or game-state change.
- `src/port/coop/voice/voice.c` / `voice.h`: test-only `CoopVoice_TestSpeaking(mask)` forces the speaking mask for tests.
  `src/port/coop/test/view_trace.c` reads `SF64_COOP_TEST_SPEAKING=<mask>` and writes `speaks=<player>,...` each frame;
  `view_trace.h` documents both.
- `tools/coop/view_check.py`: new `speaking_mark` rule for both sections. It sets the test mask to player 1 and checks
  that client 0 marks player 1's tag while client 1 marks none; parse and rule checks passed on synthetic trace rows.
- `Starship` Release built in the mirror. Python syntax and `view_check.py --help` passed.
- Not run: real-game `view_check.py` (no game assets or `sf64.o2r`), Debug `Starship` build, and the visual look of the
  icon. `coop_session_test` and protocol code were not changed by this task.

## Private player-to-player radio checks (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- `python -I tools/coop/voice_test.py`: PASS, 735 checks. New checks cover the `VOICE_PRIVATE` packet layout and
  rejects, cross-parser size rejection, target cycling (own seats, empty slots, OFF), and host relay routing (host to
  client, client to client, client to host local, forged sender, split-screen own-peer target, free and invalid slots).
- `cmake --build build/x64 --config Release --target Starship`: PASS in the Release mirror. Protocol version is 21 and
  `VOICE_PRIVATE` is dispatched in `menu_game.c`.
- Not run: real three- or four-player session with microphones, audio playback heard, in-game radio line and target
  selection viewed, menu key pickers clicked, Steam/Open Net paths, Linux, Debug build, mutation suites, and other game
  test targets. Normal team voice code was left intact but was not exercised in a live session.

## Private radio edge fixes (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- `python -I tools/coop/voice_test.py`: PASS, 771 checks. New `CoopVoice_RadioKeys` tests cover target and talk
  rising edges, blocked/out-of-level keys, keys held across a block or level start, fresh press after release,
  target-gone/OFF reset, talk stop, and the 2-second notice; all earlier packet, target, route and filter checks pass.
- `cmake --build build/x64 --config Release --target Starship`: PASS. `menu_game.c` passes
  `CoopUi_WindowOrTyping()` (Co-op window visible or ImGui text input active) to `CoopVoice_Update`; `voice.c` has no
  UI header dependency. The pure key state helper blocks both target and talk keys and requires a fresh talk press
  after a block.
- `sPrivateSeq` is no longer reset by `Voice_ResetPrivate`, so it continues across voice close and reopen, like
  `sSendSeq`.
- Not run: real co-op window/typing interaction, microphone session, audio playback.

## Voice/radio follow-ups 2 to 9 (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- `python -I tools/coop/voice_test.py`: PASS, 934 checks (882 pure + 52 real-entry). Pure checks cover IMA ADPCM
  compression (packet sizes 167/168 bytes, round trip, loud/full-scale frames, rejection of bad state), silence gate
  and beep, previous/direct radio targets, gamepad L3 + D-pad key rules, the routing/sequence module (`voice_route.c`)
  with a fake session and fake transport, and all earlier packet, target, route, key-state, distance, speaking, jitter
  and radio-filter checks. The entry harness (`voice_entry_test.c` + fake SDL/CVar/player/session/transport in
  `vfakes/`) compiles real `voice.c` and checks `CoopVoice_Update`, `CoopVoice_Message`, `CoopVoice_PrivateMessage`,
  host/client private routing, forged drops, host-local playback, host relay with local private off, UI-blocked capture,
  silence gate, L3 team vs L3 + D-pad suppression, private sequence continuity across close/reopen, direct 1-4 keys,
  L3 + D-pad target cycle/off, lobby radio line, and `RADIO: <name> -> YOU` via the private speaking mask.
- Audit fixes in the same pass: 64-bit ADPCM error accumulation (no signed overflow on loud frames); team outgoing peer
  list respects a small buffer in ascending order; `Voice_Open` resets all streams on the first open so a first frame
  with sequence 0 is not dropped; the radio line shows `RADIO: <name> -> YOU` for incoming private speech in the HUD
  and lobby; wider `slotKey` buffer removes a format-truncation warning.
- `cmake --build build/x64 --config Release --target Starship`: PASS in the Release mirror after reconfiguring for the
  new `voice_route.c`. Protocol version is 22.
- Not run: real microphone/audio heard, real three- or four-player session over a transport, game window HUD/lobby/menu
  viewed or clicked, Steam/Open Net paths, Linux, Debug build, full `test_all.py`, mutation suites.
- Known unrelated failures remain in the broad `check.py` checkout checks (stale lockstep mutant patterns, Windows path
  length, `git init` failures, crash_test missing replay); none were changed here.

## Mouse aim and microphone monitor (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- Mouse aim: `src/port/coop/game/mouse_aim.c` (pure stick rules), `mouse_aim.cpp` (window delta and capture), wired in
  `CoopInput_OnGamePreUpdate` before `CoopInput_RouteSeats`; Settings tab has Mouse aim and sensitivity. Capture is
  active only in a co-op level with `gPlayState == PLAY_UPDATE`, no Co-op window or typing, and no ImGui menu; leaving
  it releases capture or restores the normal fullscreen rule. Co-op off returns before apply, so input stays upstream.
- Microphone monitor: `gCoopVoiceMonitor`, `gCoopVoiceMonitorRadio`, `gCoopVoiceMonitorVolume` and
  `CoopVoice_MonitorStatus`; Settings tab has the monitor checkbox with filter and volume controls. Monitor PCM is
  tapped in `Voice_CapturePcm` before voice gating and UI blocking, filtered/scaled into a bounded 4-frame queue and
  mixed only locally. Monitor-only mode opens capture and playback without a session or voice chat; incoming voice
  playback, radio and speaking marks require `sVoiceOn`, so monitor-only never plays peer voice or sends packets.
- `python -I tools/coop/voice_test.py`: PASS 957 checks (882 pure + 75 real-entry); the entry harness adds monitor-only
  with no session, UI blocked, unfiltered exact playback, filtered 6 kHz attenuation, half volume, no packets and
  device close. `python -I tools/coop/mouse_aim_test.py`: PASS 18 checks. `test_all.py` has a `mouse-aim` step.
- Audit pass fixes: the microphone picker now shows in monitor-only mode (shared by voice chat and the monitor);
  mouse aim drains buffered deltas on capture activation/release to avoid a stale first-frame kick; duplicated
  open-time success status lines were removed; unused `COOP_MOUSE_AIM_HOLD_LIMIT` removed.
- `cmake --build build/x64 --config Release --target Starship --parallel`: PASS in the Release mirror after
  reconfiguring for the new `mouse_aim.c`/`mouse_aim.cpp` files. Protocol version stays 22 (no protocol change).
- Not run: real microphone/headphones audio heard, real mouse aiming/capture in a window, Settings tab clicked, Linux,
  Debug build, full `test_all.py`.

## Follow-up groups 1 to 3: mouse aim, comms filter and monitor (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- Mouse aim: separate X/Y sensitivity (`gCoopMouseAimSensitivity`, `gCoopMouseAimSensitivityY`), invert Y, optional aim
  assist (`gCoopMouseAimAssist`, 0 to 100), split-screen seat choice (`gCoopMouseAimSeat`), toggle hotkey
  (`gCoopMouseAimToggleKey`, default F8), live test box in Settings and a game-screen status line. The shared key helper
  `key_state.c` reads Windows keys when the game is foreground and falls back to SDL keys.
- Microphone monitor: 32-frame ring, playback topped up to 4 frames (80 ms) per update, input level and clipping
  meter, gate-open line and gate slider, microphone and output device pickers that reopen live, talk-only monitor mode,
  self-mute key (default M) that also silences monitoring, speaker-feedback warning, 660 Hz test tone and one-second
  record/playback test.
- Radio voice option now runs the in-game comms filter (`voice_filter.c`): 450 Hz to 2.8 kHz band-pass, 1.4 kHz
  presence boost, soft overdrive, gated static, 8 kHz sample-and-hold and coarse quantisation.
- `python -I tools/coop/mouse_aim_test.py`: PASS 37 checks. `python -I tools/coop/voice_test.py`: PASS 1012 checks
  (887 pure + 125 real-entry); pure checks cover the comms filter bands, presence boost, sample-and-hold,
  quantisation and gated static; entry checks cover monitor meter/gate, talk-only, self-mute, output picker, test tone
  and record/playback. The entry harness caught a bug where monitor test playback drained the buffer while it was
  still recording; fixed. Audit fixes: talk-only mode now uses the real private-talk state (a held private key with no
  target or with voice chat off does not count), and the record test cannot start without a capture device, disables
  its button with "No microphone to record", and times out after 2.5 s if capture stalls.
- `cmake --build build/x64 --config Release --target Starship --parallel`: PASS in the Release mirror. Protocol
  version stays 22 (no protocol change); game state, hash and lockstep are unchanged.
- Not run: real microphone/speakers audio heard, real mouse capture/aim/HUD seen, Settings tab clicked, Alt-Tab or
  fullscreen change during play, Windows raw-input timing, Linux, Debug build, full `test_all.py`, `menu_test.py`.

## Radio box player pictures and names (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- `cmake --build build/x64 --config Release --target Starship --parallel`: PASS. `CoopTeam_RadioPlayer` maps Fox
  (both frames, plus `RCID_FOX_EXPERT` and its second frame), Falco, Slippy and Peppy (both frames) to their human
  slots; bosses, ROB64, Katt, Bill, CPU wingmen and co-op off return -1. `fox_radio.c` draws the 48 x 48 avatar scaled
  to 44 x 44 in the radio portrait position; without one the character portrait stays. `fox_hud.c` draws
  `CoopNames_Label(slot)` in the existing yellow label and keeps original names for all other speakers.
- `docs/coop/DESIGN.md` section 11 and `docs/coop/NOTES.md` updated. Display only; protocol stays 22, no game state,
  hash or lockstep change.
- Rebuilt package and test zip from the new Release build: `package.py --scan` passes on the package folder and on
  the extracted zip, `Starship.exe` carries build id `b807e085b7fe-dirty`; dirty zip has 112 files, 5,960,552 bytes,
  SHA-256 `6a52e8f104e6049a62ce8cdd79a6ce52dd199d868de3637c3ffa61c52835afd2`. The other three zips are unchanged.
- Audit found the stale zip and missing QA entry; both fixed. No automated test covers the mapping or radio draw.
- Not run: radio box seen in a real game, custom picture drawn in the portrait slot, split-screen lower view, radio
  line for each player character, player without a picture, CPU wingman, boss/ROB64 line, Linux, Debug build,
  `check.py` or `menu_test.py`.

## Radio box follow-ups 2 to 7 and picture crash fix (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- Picture crash fixed: the mirror's `build/x64/_deps/stb/stb_image.h` was 0 bytes from a failed offline libultraship
  download, so `avatar.c` called `stbi_load_from_memory` through an implicit `int` declaration and cut the 64-bit
  pointer before `Avatar_Fit` used it. `CMakeLists.txt` now copies the vendored
  `tools/Torch/lib/n64graphics/stb_image.h` over the build copy after `add_subdirectory(libultraship)`, and
  `avatar.c` fails at compile time without `STBI_VERSION`. Reconfigure and build pass; the mirror header is 290,831
  bytes. Real window check on the Release exe: loaded a PNG through Browse and through the picture field, saw
  "Picture loaded.", the 44 x 44 preview panel with "FOX", then typed `Captain` and saw `CAPTAIN`; no crash. The same
  real window run also confirmed the Settings checkboxes and the 44 x 44 preview before this final build.
- Follow-ups 2, 3, 6 and 7: names inside radio text are replaced for human players with a typed name (`radio_text.c`,
  whole words only, case preserved); `gRadioMsg` stays original so the state machine, hash and lockstep do not change,
  and the draw path uses the mapped display copy. `CoopTeam_RadioTeam` normalizes red-alert Fox/Falco/Slippy/Peppy
  variants (and expert Fox) to a team id; the portrait, label, names-in-text, wingman shield gauge and `DOWN` mark,
  low-shield line guard and names-off classic label all cover them. An 8-character name adds at most 5 columns;
  `CoopRadioText_MaxLine` and `CoopRadioText_FitScale` measure the 19-column radio box and the named text draws through
  `Message_DisplayTextScaled` at a horizontal scale below 1 when a line is wider, so longer names fit without clipping
  or changing the message. `gCoopPlayerPictures` and `gCoopPlayerNames` default on and gate the radio
  portrait/label/text and team status; `HUD_TeammateStatus_Draw` shows a human wingman's picture (48 scaled to 44) and
  fitted label, keeping the classic label when names are off, with classic sprites for CPU rows.
- `python -I tools/coop/radio_text_test.py`: PASS 60 checks (built without sanitizers; no ASan libraries on this
  Windows setup), including line widths and fit scales for 8-character names at the 19-column boundary.
  `test_all.py` has a `radio-text` step.
- `python tools/coop/menu_test.py --game --only game_radio_box,game_radio_box_boss` in the mirror: PASS 2/2
  (9.8 s and 11.2 s). Host sees `radio=0:0:0:CAPTAIN` (Fox picture and name, no name in that line), `radio=10:-1:1:WING`
  (Falco name only, text changed), `radio=20:2:0:SLIPPY` (picture and classic label), `radio=30:-1:0:-` (classic Peppy
  for the CPU wingman); the pictures-off client keeps the classic portrait with `CAPTAIN` and `WING` (Falco text
  changed); the names-off client keeps the picture and classic label with no text change; the Boss Rush Andross line
  `radio=55:-1:0:-` keeps the classic boss portrait and has no player label. State hashes stayed equal. The boss
  scenario clears stages with `SF64_COOP_LOCKSTEP_CLEAR=500`.
- Review fixes after the first pass: red-alert lines missing their normal wingman gauge/`DOWN` and names-off classic
  label; `game_radio_box` not asserting `text_changed=1` on Falco's named line; no fit for longer names in the radio
  box; team-status DESIGN wording for a human without a picture. All addressed; build, pure test and both scenarios
  reran and pass.
- `cmake --build build/x64 --config Release --target Starship --parallel`: PASS. `package.py` package scan and
  extracted zip scan pass; `Starship.exe` carries `b807e085b7fe-dirty` and matches the mirror exe byte for byte;
  dirty zip has 112 files, 5,963,532 bytes, SHA-256
  `064bc021210e182523d4c7f516ed361d02dde75320e9cf52556db675b8337223`, fixed dates and modes as before; the other
  three zips are unchanged.
- `check.py` in the mirror reaches the final lockstep-mutant check and fails on a pre-existing base mismatch (the
  `lockstep_mutants.py` table expects `player == l->config.self` patterns while the base `lockstep.c` uses
  `Local_Mask`); the checks before it pass. `check.py` in the workspace fails `crash_test` because this scratch
  workspace has no build folder. Not changed as it is outside this request.
- Not run: red-alert radio lines in a real game, team status screen or pause status viewed in a real game,
  split-screen lower radio view, full `test_all.py`, the older `menu_test.py` scenarios, Linux, Debug build. The radio
  box (including the horizontal fit scale) was checked by view trace and pure tests, not looked at on screen; the
  picture preview and Settings checkboxes were looked at in the real window.

## Radio box solo and campaign intro fix (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- Cause: a Co-op session with one human (the host alone) made `CoopPlayers_IsCoop()` false
  (`CoopPlayers_Count() == gCamCount == 1`). `CoopTeam_RadioPlayer` returned -1 for Fox and `Radio_CoopText` returned
  early, so Corneria's opening Fox lines drew the classic Fox portrait and `FOX` label and left the text unchanged.
  Reproduced in the mirror real game before the fix: solo host with picture and name `Captain` emitted
  `radio=0:-1:0:-`. The existing `game_radio_box` with two or more humans already showed the chosen picture and name.
  With no session (single-player Campaign), `Game_SyncAvatars` cleared every picture and `Menu_Names` passed empty
  names, so the chosen picture and name were absent there too.
- Changed `src/port/coop/game/team.c` so Fox maps to player 0 in a single-player campaign (`gCamCount == 1`), a
  one-human session and a co-op session with Fox in slot 0; versus keeps -1. `src/engine/fox_radio.c` now checks only
  the names switch before replacing names in radio text (no typed names still changes nothing). CPU wingmen still
  return -1, and with no picture or name the classic Fox look stays. With no session, the menu's own pictures and
  names for local seats 0 and 1 feed the display modules (single-player Campaign and local split); a name edited in
  Settings now reaches the menu and an open session at once (`menu_game.c`, `menu.c`, `menu_window.cpp`).
- Added `game_radio_box_solo` (host alone in a session) and `game_radio_box_campaign` (single-player Campaign outside
  a session through `SF64_COOP_TEST_START_LEVEL`, name and picture from config) to `tools/coop/menu_test.py`; both
  expect `radio=0:0:0:CAPTAIN` and CPU Falco, Slippy and Peppy `radio=10/20/30:-1:0:-`. Updated DESIGN, NOTES and the
  tools README. Display only; no protocol, state or hash change.
- `python -I tools/coop/radio_text_test.py`: PASS 60 checks (no sanitizers).
- `python tools/coop/menu_test.py --game --only game_radio_box_solo,game_radio_box_campaign,game_radio_box,game_radio_box_boss`
  in the mirror: PASS 4/4 (8.3 s, 7.3 s, 8.8 s, 9.9 s). The multi-player host/client switch checks and the Andross
  boss line still pass; state hashes stayed equal. `--only game_split_mode`: PASS 1/1 (1.4 s).
- `cmake --build build/x64 --config Release --target Starship --parallel`: PASS. Rebuilt package and test zip from the
  new Release build: `package.py --scan` passes on the package folder and on the extracted zip, `Starship.exe` carries
  build id `b807e085b7fe-dirty` and matches the mirror exe (`a6fb887ba3e003b808eea890246b54318e78462f2a71a84a2b6eaefc0ecb9aa5`);
  dirty zip has 112 files, 5,963,188 bytes, SHA-256
  `e873c3f86805ab717613e8955efb14dc79512c8e5024c8bb148e8a028bb5b000`, fixed dates and modes; the other three zips
  are unchanged.
- Not checked: the intro radio box viewed on screen in this pass (view trace and pure tests only). The pre-existing
  `check.py` lockstep-mutant mismatch remains as noted above.

## Team health bars during play (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- Added `HUD_TeamHealth_Draw` in `src/engine/fox_hud.c`, called from `HUD_SinglePlayer` while flying when the new
  Co-op Settings switch `gCoopTeamHealth` (checkbox `team-health`, default on) is set. It draws three rows at the right
  below the top HUD (x 196..310, y 62..106, layout constants `COOP_TEAM_HEALTH_*` in `team.h`) with
  `HUD_TeamShields_Draw` and `CoopTeam_DisplayShields`. The rows fit the top 120 px band of each split-screen view and
  `view.c` reserves the same rectangle in `sTagHudRects` so ship tags stay clear. Labels are right-aligned and fit
  56 px; human wingmen follow `gCoopPlayerNames`, CPU wingmen keep FALCO, SLIPPY, PEPPY. Downed wingmen show a grey
  label and yellow `DOWN`; absent wingmen (team shield -2) show an empty bar without `DOWN`. The rows stay hidden in
  versus, training, the level intro, pause, level start and level clear (those keep the existing team status views).
- Added display-only row notes in `src/port/coop/game/team.c` (`CoopTeamHealth_BeginFrame`, `NoteRow`, `RowsDrawn`,
  `RowDrawn`) reset by `CoopView_BeginDraw`, and a `teamhud=` field in the view trace (`src/port/coop/test/view_trace.*`).
- Added `game_team_health` to `tools/coop/menu_test.py`: the Settings switch saves off and on; host sees
  `1:255:WING,2:255:SLIPPY,3:255:PEPPY` on an active frame (`p0=3`), the client with player names off sees
  `1:255:FALCO,2:255:SLIPPY,3:255:PEPPY` on an active frame, a local split-screen game draws them on an active frame,
  and a Campaign game with `gCoopTeamHealth=0` has no non-empty `teamhud=` row over its active frames. Updated
  `docs/coop/DESIGN.md`, NOTES and the tools README.
- `python tools/coop/menu_test.py --game --only game_team_health` in the mirror: PASS 1/1 (10.2 s).
  `--only game_radio_box_solo,game_radio_box_campaign,game_split_mode`: PASS 3/3 (7.3 s, 7.3 s, 1.4 s).
  `python -I tools/coop/radio_text_test.py`: PASS 60 checks. An extra `game_avatar_name` run failed before the level
  (relative picture path with a relative `--out`, then Player 2 not ready), unrelated to this change.
- `cmake --build build/x64 --config Release --target Starship --parallel`: PASS. Rebuilt package and test zip from the
  new Release build: `package.py --scan` passes on the package folder and on the extracted zip, `Starship.exe` carries
  build id `b807e085b7fe-dirty` and matches the mirror exe
  (`1cc07c6f403b7692d9c0abe287c06c40c238f88ae8a857f09054d2378091f037`); dirty zip has 112 files, 5,965,374 bytes,
  SHA-256 `4ea0736270e639b2ed0e2439300fd7b3269838dd6996687865e6b1ff3958fbab`, fixed dates and modes; the other three zips
  are unchanged.
- Not checked: the team health bars viewed on screen (view trace and pure tests only), and a pause or level start/clear
  screen viewed in this pass. The pre-existing `check.py` lockstep-mutant mismatch remains as noted above.

## Radio box picture byte order fix (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- Cause: a screenshot showed the chosen picture in the radio box as a magenta/white noisy patch with rainbow edge
  speckles, while the Co-op window preview showed it clearly. `CoopAvatar_Set` (`src/port/coop/game/avatar.c`) stored
  each RGBA16 texel in a native `uint16_t`, low byte first on x86, while the renderer reads RGBA16 texture bytes as
  big-endian texels (as the game's own RGBA16 assets and `ship_paint.cpp` do). Swapping each texel's two bytes moves
  the colour fields and opaque bit, producing the noise and transparent holes.
- Changed `CoopAvatar_Set` to write each texel as two bytes, high byte first; `avatar.h` documents the big-endian
  order. Picture loading, scaling, preview, protocol, state and hash are unchanged; display only.
- One-off pure check of `CoopAvatar_Set` with the workspace compiler: red `(255,0,0)` stores bytes `F8 01`, white
  `(255,255,255)` stores `FF FF`, `(128,64,32)` stores `82 09`, and clearing removes the texture; PASS.
- `python -I tools/coop/radio_text_test.py`: PASS 60 checks. `python -I tools/coop/menu_test.py --game --only
  game_radio_box_solo,game_avatar_name,game_team_health` in the mirror: `game_radio_box_solo` PASS (7.9 s) and
  `game_team_health` PASS (10.2 s); the extra `game_avatar_name` run failed before the level (`Player 2` joined but
  did not become ready), unrelated to this change.
- `cmake --build build/x64 --config Release --target Starship --parallel`: PASS. Rebuilt package and test zip from the
  new Release build: `package.py --scan` passes on the package folder and on the extracted zip, `Starship.exe` carries
  build id `b807e085b7fe-dirty` and matches the mirror exe
  (`8085f28cfd3b367257f98d0a03a99ef0ab8b1afcb9c2f95e1688b668e1eaa240`); dirty zip has 112 files, 5,965,360 bytes,
  SHA-256 `5f90234bdf63a521823bc48791cbb2e50f2e314340946f225c535276f213a01d`, fixed dates and modes; the other three zips
  are unchanged.
- Not checked: the radio box viewed on screen after the fix (the view trace records which portrait is selected, not
  its pixels). The pre-existing `check.py` lockstep-mutant mismatch remains as noted above.

## Solo host ship color fix (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- Report: a picked ship color did not change the ship. `Display_ArwingWings` (`src/engine/fox_display.c`) called the
  recolor only when `CoopPlayers_IsCoop()` was true. With the host alone in a session, `CoopPlayers_Count()` equals
  `gCamCount` (1), so the picker stored and synced the scheme but the draw skipped it. Reproduced with the new
  `game_ship_color_solo` scenario before the fix: `ships=-` on every Corneria view trace line.
- Changed `Display_ArwingWings` to call `CoopShipPaint_Begin` without the `CoopPlayers_IsCoop()` gate (Begin returns
  false for Standard) and to call `CoopShipColor_MarkDrawn` only when Begin registered the texture overrides; offline
  play and Standard keep the upstream draw. Added `game_ship_color_solo` and a shared `ship_schemes` trace parser to
  `tools/coop/menu_test.py`, and fixed the existing `game_ship_color` row checks for the ready suffix (client now
  clicks `ready`). Corrected the old SESSION_SHIP sentence in DESIGN; updated NOTES and the tools README.
- `game_ship_color_solo`: PASS (2.4 s), solo host with Gold draws `ships=0:2` with drawing on, and the trace mark now
  requires the paint registration. `game_ship_color`: PASS (9.7 s), host Gold and client Azure draw `ships=0:2,1:4`
  with the same hash on 1703 frames. `game_team_health` PASS (10.2 s) and `game_radio_box_solo` PASS (7.5 s) on the
  same final build. An earlier `game_ship_color` failure was the stale test row match (`Fox - Gold, ready`), fixed
  before the passing run.
- `cmake --build build/x64 --config Release --target Starship --parallel`: PASS. Rebuilt package and test zip from the
  final Release build: `package.py --scan` passes on the package folder and on the extracted zip, `Starship.exe`
  carries build id `b807e085b7fe-dirty` and matches the mirror exe
  (`018a178a5336becbd132b5bcf28914cd3fd24512511b50a5ef8ef9b475af7f5e`); dirty zip has 112 files, 5,965,205 bytes,
  SHA-256 `955237db488fb40077c96fe2aed2a5c7d7deaf2c25775373247d3a20ffaf376d`, fixed dates and modes; the other three
  zips are unchanged.
- Not checked: the solo-host recolored Arwing viewed on screen (view trace and drawn Fast3D run only); the recolor of
  all schemes was looked at on screen in the two-player check of 2026-12-19. Landmaster and Blue Marine stayed
  Standard in that pass (superseded by the vehicle colors QA section below). The pre-existing `check.py` lockstep
  mismatch remains.

## Landmaster and Blue Marine ship colors (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- Report: the picked ship color did not apply to the Landmaster and Blue Marine; rebuild the dirty zip for testing.
  `Display_Landmaster` (`src/engine/fox_display.c`) and `Aquas_BlueMarine_Draw` (`src/overlays/ovl_i3/fox_aq.c`) drew
  without `CoopShipPaint_Begin`, and `ship_paint.cpp` had only Arwing textures, so both vehicles always kept Standard.
- Decoded `sf64.o2r` textures and display lists: Landmaster blue hull panel `D_landmaster_30054A8` and cyan lamp
  `D_landmaster_3001680`; Blue Marine blue hull `D_blue_marine_3003980`, blue stripe `D_blue_marine_3002980` and
  blue-purple stripes `D_blue_marine_3004180` (lower saturation floor 0.15 so light and dark rows recolor together).
  Beige, grey, red fox emblems, yellow hazard stripes, green arrow and grayscale engine blur stay unchanged.
- The dark navy hulls (HSV value about 0.26) looked dull at the Arwing's 1.08 value gain: Gold became dark olive and
  Azure nearly matched Standard. Added per-texture value gains: Landmaster hull 2.0 and lamp 1.08; Blue Marine hull
  2.0, stripe 1.8 and hull stripes 1.15; Arwing 1.08.
- `ship_paint.h/.cpp` gained the `CoopShipPaintVehicle` enum and per-vehicle texture arrays; Begin checks every
  texture of the vehicle before emitting any override (all-or-nothing, so a partial load cannot pass the trace
  check). `Display_Landmaster` wraps the model and cannon draw (not versus mode) and `Aquas_BlueMarine_Draw` wraps
  all five parts; both call `CoopShipColor_MarkDrawn(player->num, scheme)` only when Begin registers overrides.
  Updated comments in `ship_color.h/.c`, `view_trace.h/.c`, README, DESIGN and the tools README.
- `menu_test.py`: added `game_ship_color_landmaster` (solo Gold host, Macbeth row 10 picked with keyboard Down x 10
  and Enter because the combo shows 8 rows), `game_ship_color_bluemarine` (solo Gold host, Aquas row 5) checking
  `ships=0:2`, and `game_ship_color_bluemarine_pair` (host Gold, client Azure, Aquas) checking both view traces show
  `ships=0:2,1:4` with equal hashes.
- `cmake --build build/x64 --config Release --target Starship --parallel`: PASS.
- `game_ship_color_landmaster`: PASS (2.2 s), Macbeth level 11, `ships=0:2`. `game_ship_color_bluemarine`: PASS
  (2.4 s), Aquas level 13, `ships=0:2`. `game_ship_color_bluemarine_pair`: PASS (10.8 s), both view traces draw
  `ships=0:2,1:4`, same hash on 1279 frames. `game_ship_color_solo`: PASS (2.2 s). `game_ship_color`: PASS (9.7 s,
  1700 equal hash frames). `game_team_health`: PASS (10.3 s). `game_radio_box_solo`: PASS (7.3 s). All on the final
  build.
- Off-line PNG contact sheets of the five recolored textures for all 8 schemes looked at with the value gains: the
  dark hulls take bright, distinct scheme colors (Azure clearly lighter than Standard, Gold clear), and only the
  blue parts change. The actual vehicle frame in game was not viewed on screen; the tests check paint registration
  via the view trace and run the Fast3D interpreter with drawing on.
- Rebuilt package and dirty zip from the final Release build: `package.py --scan` passes on the package folder and on
  the extracted zip; `Starship.exe` carries build id `b807e085b7fe-dirty` and matches the mirror exe
  (`a46f8e2c4b38a204223e850fd92df73e58b9074ea4ba5277fb1159d10af30e4d`); dirty zip has 112 files, 5,965,653 bytes,
  SHA-256 `d26c48f486f2f13856fad3d94355efbc2c77cdf8f69709ad4b06613a57c522d0`, fixed dates and modes; the other three zips
  are unchanged.
- Not checked: split-screen vehicle colors, an online client in a Landmaster level (Blue Marine client is covered by
  the pair scenario), Landmaster versus-mode textures (`ast_versus`), two PCs, Linux. The pre-existing `check.py`
  lockstep mismatch remains.

## Co-op customization features (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- Added color everywhere (`CoopShipColor_PlayerRgb`): name tags and live shield bars, team health rows and labels,
  teammate status, lives icons and numbers, radio speaker name and wingman gauge, status-screen names, lobby player
  lines and lobby RML ship text/swatches. Added two-color vehicles (primary 0 to 7, accent 0 Match primary and 1 to 8
  the same presets) in `ship_color.c/.h`, `ship_paint.cpp`, session, menu and view trace `accents=`. `COOP_PROTOCOL_VERSION`
  is 23: client `SESSION_SHIP` is 3 bytes (player, scheme, accent), host list is 8 bytes (four schemes then four
  accents); both sides reject out-of-range scheme/accent values. Added saved room presets in CVars `gCoopRoomPreset1` to
  `gCoopRoomPreset4` (`name|balance|shared|friendly|max|late|ready|mode|level`), host room controls and load/save.
  Added `rules.c/.h` (`gCoopSharedLives`, `gCoopFriendlyFire`) as level-start values 174 and 175 (checkpoint flag now
  176, checkpoint values 177 to 186, `COOP_LEVEL_START_VALUES` 186), separate two-life pools, human-shot friendly fire
  in `fox_beam.c` (laser hits in all-range and on rails, and bomb blasts), and the host room Shared lives/Friendly
  fire checkboxes. Added `gCoopTagScale` and
  `gCoopTeamHealthScale` (50 to 150, default 100) with Settings sliders and overlay/HUD scaling. Added split-screen
  layout `gCoopSplitLayout` (0 stacked, 1 side by side) and `gCoopSplitSwap` with Split tab controls, viewport/scissor
  and draw-loop layout, texture/fill mapping and half-scale HUD in side-by-side views.
- The mirror's `lobby_game.c` object was stale against the changed `CoopMenuView` struct, so `CoopLobby_View` overflowed
  the stack cookie and every real-game scenario exited with `0xC0000409`. Forced a full recompile of the mirror
  `src` and rebuilt all targets; no source fix was needed for that crash.
- Found and fixed a real UI bug while testing: the preset Load and Save buttons used the full-row button style after
  `SameLine`, which pushed Save past the window edge so it could not be clicked. Both now use `ButtonSized` with their
  label width. Put Shared lives and Friendly fire on one row and removed one separator, so the level selector and Start
  stay reachable in the 420x700 Co-op window with the new controls (a temporary change to the update modal size was
  reverted; the Co-op window was not resized). With the modal size restored, `game_ship_color_bluemarine_pair` and
  `game_customization` still pass.
- Audit fixes: `CoopView_BarScale` now multiplies `CoopView_BaseBarScale` by the overlay scale and
  `CoopView_NameScale` divides by the base scale, so names, pictures, speaker marks, placement boxes and shield bars
  all scale with `gCoopTagScale` instead of cancelling. `HUD_TeamHealth_Draw` fits long labels to
  `COOP_TEAM_HEALTH_LABEL_WIDTH` before multiplying by the display scale, so a clamped name stays within
  `COOP_TEAM_HEALTH_LABEL_WIDTH * ts`. Human friendly fire on rails now runs the player-hit loop too. Removed the
  unused `CoopSplit_TextureYOffset`/`CoopSplit_SetTextureYOffset` API, fixed the stale viewport comment and simplified
  the identical overlay ternaries in `Game_InitSplitViewport`. Fixed the stale `LEVEL_VALUES = 184` in
  `tools/coop/session_test.py` to 186; `session_test.py --only level_start` now passes.
- `view_trace.c` now writes `rules=<shared>,<friendly>`, `display=<tag scale>,<team health scale>` and
  `accents=<player>:<accent>` beside `ships=` and `teamhud=`. Added `game_customization` to `tools/coop/menu_test.py`:
  Split tab layout and swap saved, both display sliders present, Gold primary with Violet accent picked and shown on
  the player line, preset saved as `Preset 1|0|0|1|...`, both rule checkboxes toggled back and the preset loaded, then
  host and client start Corneria: both active (unpaused, `p0=3`) traces report `rules=0,1`, `ships=0:2`,
  `accents=0:6`, and player 2 with 2 separate lives; host trace has `display=150,150`, client `display=100,100`. Two
  side-by-side split games (layout 1, swap 1, drawing on) each draw more than 60 active frames; one has tag scale 100
  and one 150, and on 20+ matching active frames the 150% tag boxes are 1.3x to 1.7x wider (about 1.5x, measured from
  the trace `tagbox=` geometry).
- Fixed the session ship test expectations for the accent payload: the host list after a client leaves keeps the other
  slot's scheme and accent (`{4,0,5,0,5,0,0,0}`), the client sends its own accent and shows it before the host list,
  and the host-list/client checks assert accents. The test now prints got/want bytes on a ship list mismatch.
- Checks on the final build: `session_test.py --only level_start` PASS (0.6 s), `coop_session_test.exe sim` PASS,
  `coop_menu_test.exe sim` PASS (52 scenarios), `coop_lobby_rml_test.exe` PASS. `menu_test.py --game`:
  `game_customization` PASS (10.6 s, with the split tag-scale geometry check), `game_ship_color_bluemarine_pair` PASS
  (10.8 s), `game_team_health` PASS (10.2 s), `game_split_mode` PASS (1.4 s), `game_ship_color` PASS (9.7 s, 1708
  equal hash frames), `game_radio_box_solo` PASS (7.4 s); earlier on the same change `game_ship_color_solo` (2.2 s),
  `game_ship_color_bluemarine` (2.2 s), `game_ship_color_landmaster` (2.2 s) and the first `game_customization` run
  passed.
- `cmake --build build/x64 --config Release --target Starship --parallel`: PASS. Rebuilt package and test zip from the
  final Release build: `package.py --scan` passes on the package folder and on the extracted zip, `Starship.exe`
  carries build id `b807e085b7fe-dirty` and matches the mirror exe
  (`eba76e73eac45b8d7a51f776dae8691788960e4bded98bf61fa4c43934492615`); dirty zip has 112 files, 5,975,672 bytes,
  SHA-256 `a7af239f144dd0c94b36c85db95c09ccd77ff2b5fc1465503a5cf094178d11ef`, fixed dates (2020-01-01 00:00:00) and
  modes; the other three zips are unchanged.
- Not checked: the visuals were not viewed on screen (colors everywhere, accent paint, display scaling, side-by-side
  split layout); tag scaling is checked by the split-game `tagbox=` geometry, but the team health scaling pixels and
  long-name fit are not measured in a test. Friendly fire on was verified through the level-start rule value and state
  hash, not by forcing a human shot or bomb to hit another human (the rails laser-hit path was added after the audit
  and compiled, with no forced-hit test). Separate lives was verified by player 2 starting with 2 lives. Typed preset
  names in the name field and presets loaded after a game restart were not exercised; the saved preset used the
  default `Preset 1` name. Four-player host room layout, two PCs, Linux and hand-play remain open; the pre-existing
  `check.py` lockstep mismatch remains.

## Co-op customization follow-ups (2026-12-20)

Work in this section covers the remaining customization follow-ups: saved profiles, remembered ship colors, custom RGB
and palette codes, readable room preset codes with lives, team preview and color-clash helper, life count and
friendly-fire strength, and a forced real-game friendly-fire hit test.

### What changed

- **Profiles, remembered colors and preferred wingman.** The Settings tab has four profile slots (`profile-slot`,
  `profile-load`, `profile-save`, `profile-name`, `profile-delete`, `profile-message`) stored in `gCoopProfile1` to
  `gCoopProfile4`; each saves both local seats' names, pictures, ship colors and the preferred wingman
  (`preferred-wingman`: None, Falco, Slippy, Peppy). Ship colors save to `gCoopShip1`/`gCoopShip2` as soon as they
  change, with no level start needed. On join, `Menu_TryPreferredPicks` asks for a free preferred wingman; a taken one is
  ignored.
- **Custom RGB and palettes (protocol 24).** Ship schemes are 0 to 7 presets plus 8 Custom; accents are 0 Match, 1 to 8
  presets plus 9 Custom. The window has dropdowns and ColorEdit3/RGB slider controls for both seats; palette codes
  `STARSHIP-COLOR-1|primary|accent|RRGGBB|RRGGBB` use `CoopShipColor_FormatPalette/ParsePalette`. `SESSION_SHIP` is
  now 9 bytes for a client (player, scheme, accent, primary RGB 3 bytes, accent RGB 3 bytes) and 32 bytes for the host
  list (four schemes, four accents, then per slot primary RGB and accent RGB). The view trace records drawn primary RGB
  in `looks=`.
- **Readable presets with lives, copy/rename/delete/import.** Preset rows and share codes are
  `name|balance|shared|friendly|max|late|ready|mode|level|lives` and
  `STARSHIP-ROOM-1|name|...|lives` (`CoopMenu_PresetFormat/Parse`). The Share panel adds name/rename, copy, delete,
  code copy and code import into the chosen slot and applies it. Old 9-field rows load with lives 0. `gCoopLastRoom`
  saves the current room as `Last room` and `RestoreLastRoom` applies it at startup.
- **Team preview, clash, Unused color, lives and friendly fire.** `DrawTeamPreview` lists every present player as
  `team-preview-0..3`; `color-clash` names two players with the same primary RGB; `auto-color`/`auto-color2` pick an
  unused preset during a clash. `rules.c/.h` adds `gCoopLives` (0 default, 1 to 9) and friendly-fire strength
  `gCoopFriendlyFire` (0 off, 1 half rounded up, 2 full). Level-start values are now 171 mode, 172 balance, 173 shared
  lives, 174 lives, 175 friendly fire, 176 checkpoint flag, 177 to 186 checkpoint, 187 values in all; PROTOCOL.md was
  corrected for the shifted values.
- **Forced friendly-fire hit path.** The view trace got a `friendly` poke
  (`SF64_COOP_VIEW_POKE=0:0:friendly:1@0`) and an `ffhit=<shooter>:<target>:<frame>` field. The poke waits until both
  players fly unpaused, measures the target's world motion from the previous post-update position (rails move
  `trueZpos`), and spawns a real `PLAYERSHOT_SINGLE_LASER` from player 0 with the target's motion as shot velocity.
  `menu_test.py` registers `scenario_game_friendly_fire` as `game_friendly_fire`.
- **Bugs fixed on the way.** `menu_driver.cpp` now checks that a control sits inside the window clip rect and main
  viewport before clicking, waits for two stable frames in `Step::Verify` and re-centers the control, and uses a
  120-frame scroll timeout with a 240-frame verify timeout; without this, scrolled Settings controls were missed or
  clicked at stale positions. `game_friendly_fire` first predicted the target position without the rails world
  motion and clicked Start before the host saw the client's ready text; both races were fixed in the poke and the
  scenario. `coop_menu_test` expectations and `session_test.py` `LEVEL_VALUES` were updated (187).

### Verification on the final build

All commands ran in the mirror build folder with the final sources (build `cmake --build build/x64 --config Release
--target Starship --parallel`: PASS).

- `menu_test.py --game --only game_friendly_fire`: PASS in 28.4 s. Original balance, rules `1,0`, `1,1`, `1,2`:
  player 2 shields drop by 0 (1774 equal frames), 10 (1770 equal frames) and 20 (1770 equal frames); both games report
  the same rules and equal state hashes on every counted frame.
- `menu_test.py --game --only game_custom_ship_color,game_profiles_presets,game_customization`: 3/3 PASS:
  `game_custom_ship_color` 8.8 s (palette code import; scheme 0:8, accent 0:9, RGB 112233 in both games; 1447 equal
  frames); `game_profiles_presets` 10.3 s (profile across restart, colors saved without a level, team preview, clash
  warning and Unused color, picker and RGB sliders, palette import/copy, preset save/rename/copy/delete/import code,
  last room restore, preferred wingman on join); `game_customization` 11.4 s (split layout/swap, display sliders,
  Gold/Violet, preset restored shared off/friendly full/3 lives, `rules=0,2`, separate lives 3 each, `display=` and
  150% tag-box geometry).
- `coop_menu_test sim`: PASS, 53 scenarios (0.1 s), including `Test_SettingsFollowUps` for rules, lives, friendly
  damage rounding, preset codes with lives, bad codes, palette codes, custom RGB and preferred-wingman picks.
- `session_test.py --no-build --only sim`: PASS (1.1 s), covering 9-byte client and 32-byte host ship payloads,
  size/bounds checks, 187 level-start values and 120 lossy runs.
- `coop_lobby_rml_test`: PASS (Custom is the ninth lobby color).
- Package rebuild: `python -I tools/coop/package.py --config Release` gives
  `starship-coop-b807e085b7fe-dirty-windows-x64` (112 files, 17.9 MB). `package.py --scan` passes on the package
  folder and on the extracted zip. `Starship.exe` (16,285,184 bytes) has SHA-256
  `aa36c52bc196e87dbcf236c05178d12e5bb4763101ef7f52eb1e2ea693a7a8d1` and matches the mirror Release exe. The rebuilt
  zip has fixed dates (2020-01-01 00:00:00) and modes, 112 files, 5,993,573 bytes, SHA-256
  `ace00c6734a56328a14ff28891e700d8502f4ae78a02e14e87b7cdee603504ca` (replaces the earlier
  `b807e085b7fe-dirty` zip of 5,975,672 bytes, `a7af239f...`; the other three zips are unchanged).
- Not checked: the visuals were not viewed on screen (profiles panel, team preview, clash warning, picker, Share
  panel, team health scale pixels and long-name fit); the RGB picker wheel and sliders were checked as present and
  through imported palette codes, not dragged by hand; the friendly-fire forced hit covers the host's single-laser
  on-rails path with Original balance, not bomb blasts, on-foot/all-range shots, 3-4 player hits or a hand-flown
  shot, and the all-range path shares `CoopRules_FriendlyDamage` but was not forced-hit tested; text fields in the
  tests were set by the driver, not viewed while typed; four-player host room layout, two PCs, Linux and hand-play
  remain open; the pre-existing `check.py` lockstep mismatch remains.

## Forced friendly-fire checks: all-range laser and bomb blasts (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- **Cause of the all-range miss.** `view_trace.c` spawned the friendly laser from the target's previous-frame
  position, but on the first all-range arena frame the players jump from about z=0 to z=7960; the shot copied that
  jump as its velocity and flew past the target. The unified `friendly`/`friendlybomb` spawn now skips a frame where
  the target moves more than 400 in x, y or z, so the poke waits for steady flight (`friendlybomb` uses the same
  wait and aim).
- **Bomb poke.** `friendlybomb` spawns a real `PLAYERSHOT_BOMB` at the target's next-frame position with `timer=1`,
  `unk_48=30.0f`, `unk_60=0`, `unk_5C=0`, `scale=1.0f`, starts `Audio_InitBombSfx(shooter, 1)` and the bomb flight
  sound, and `CoopViewTrace_UpdateFriendlyBomb` stops the explosion after its first detonation frame (`unk_5C==1` sets
  `timer=0; unk_58=0`) so exactly one blast hits.
- **Scenarios.** `tools/coop/menu_test.py` now has `friendly_fire_scenario` with `game_friendly_fire` (on-rails
  laser, unchanged), `game_friendly_fire_all_range` (host picks Mode: Endless survival before joining; mode 1,
  Training level 10; `friendly` poke; checks trace `mode=1`, `level=10`, `rules=1,<level>`) and
  `game_friendly_fire_bomb` (Corneria on rails; `friendlybomb` poke; checks `mode=0`, `level=0`, `rules=1,<level>`).
  Each case compares the client's shields at the marker frame and after settle (30 frames laser, 60 bomb), then waits
  for at least 1200 equal in-level hash frames before `join_test.check_same_level`.
- **Driver fix.** `Item_In_View` in `menu_driver.cpp` now needs a 6 px margin inside the clip rect and main viewport.
  The Start button after choosing the Mode combo had its center only 2.5 px above the clip bottom (y 856.5 of 859);
  ImGui ignored the click. With the margin it scrolls into view and starts the level. `game_endless` and
  `game_start_level` still fail as they did before this pass (`could not scroll to widget mode-1`; client stayed
  `not ready` after 60 s) and were not fixed.
- **Checks on the final Release build.** `python -I tools/coop/menu_test.py --game --no-build --config Release
  --only game_friendly_fire,game_friendly_fire_all_range,game_friendly_fire_bomb`: PASS 3/3.
  `game_friendly_fire` 28.5 s: shields drop 0/10/20 with 1769/1764/1767 equal frames. `game_friendly_fire_all_range`
  22.8 s: shields drop 0/10/20 with 1304/1304/1306 equal frames. `game_friendly_fire_bomb` 28.4 s: shields drop
  0/40/80 with 1768/1765/1764 equal frames.
- **Package.** Rebuilt `starship-coop-b807e085b7fe-dirty-windows-x64` (112 files, 17.9 MB); `package.py --scan`
  passes on the folder and on the extracted zip. `Starship.exe` is 16,285,696 bytes, SHA-256
  `691ec484284dc175578a2b9fbe6ce2b240c61708eba18fa34c010e4dd7e866af`, and matches the mirror Release exe byte for
  byte. The zip has fixed dates (2020-01-01 00:00:00) and modes, 112 files, 5,993,688 bytes, SHA-256
  `b1b36efd6e5396307d6d29746186f72a6d3e11d32ec91f2d99b8cea08ba62efe` (replaces `ace00c67...`; the other three zips
  are unchanged).
- **Not checked.** On-foot friendly fire (base 60), Landmaster/on-foot bomb base damage (60/180), 3-4 player
  friendly hits, hand-flown shots, the visuals on screen, two PCs, Linux and hand-play. The pre-existing
  `game_endless`/`game_start_level` failures (fixed in the next section) and `check.py` lockstep mismatch remained at
  this pass.

## Endless/Start level menu failures fixed; full menu suite passes (2026-12-20)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- **Mode combo popup scroll.** `menu_driver.cpp` now scrolls the parent window of a combo popup (`SetScrollY` with the
  window's current scroll plus the delta) so the popup fits inside the main viewport with a 6 px margin. In
  multi-viewport mode ImGui lets popups use the whole monitor; a popup near the bottom of the Co-op window opened
  below the main viewport and `Item_In_View` could not reach `mode-1` (original failure: `visible 1, center
  380.5/888.5, clip 205.0/856.0..556.0/940.0, viewport 100.0/100.0..1124.0/868.0`). `Item_In_View` now also requires
  a popup's whole clip rect to stay inside the main viewport with that 6 px margin; otherwise multi-viewport moves a
  popup that reaches past the main viewport to its own platform window, where the test mouse click closed it without
  choosing (the start-level list in `game_ship_color_bluemarine`: popup clip bottom 874 against viewport bottom 868,
  item center 822.5 passed the old center check). Combo scrolling moves the parent window because the popup itself
  cannot scroll; `Step::Scroll` waits until the control is in view, `Step::Verify` waits two stable frames and
  re-centers, and the "could not scroll" error prints visibility, center, clip, viewport and screen state.
- **Ready check.** The ready check defaults on (`CVarGetInteger(kReadyCheckCvar, 1)`), so a client must click `ready`
  after joining. `menu_test.py` now clicks `ready` and waits for the ready text in `scenario_game_level` (a, b),
  `scenario_game_start_level` (a), `start_mode_lobby` (a; used by endless/boss_rush/arcade/mode_reset/routes),
  `scenario_game_avatar_name`, `scenario_game_level_map`, `start_three` (a, b; game_leave), `scenario_game_chat` and
  `scenario_game_lobby` (a, b). Old player-line regexes accept the `, ready` / `, not ready` suffix.
- **Other failures exposed by the full run.**
  - `menu.c`: `Menu_Names` now sends the menu's own names for local seats 0 and 1 when there is no session
    (single-player Campaign and local split), as `Game_SyncAvatars` already did for pictures; `CoopMenu_Tick` syncs
    names every tick whether or not a session is open, and `CoopMenu_SetSeatName` applies a changed name to an open
    session at once. `game_radio_box_campaign` now sees `radio=0:0:0:CAPTAIN` instead of `FOX`.
  - `lobby.c`: the pad's left/right and confirm on the Ship color row cycle the eight preset colors again
    (`COOP_SHIP_SCHEME_PRESETS`), so stick left from Standard gives Rose instead of the Custom color added as scheme
    8; Custom stays selectable in Settings. `game_lobby` passes.
  - `menu_test.py`: the `game_names` after-hosting line accepts `, ready`.
- **Checks on the final Release build.** `python -I tools/coop/menu_test_test.py`: ok, 101 checks.
  `python -I tools/coop/menu_test.py --game --no-build --config Release --exe build/x64/Release/Starship.exe
  --build-dir build/x64`: 42/42 scenarios passed, including `sim` (53 scenarios), `udp`, `relay`, `game` (20.0 s),
  `game_level` (11.7 s), `game_start_level` (8.8 s), `game_endless` (8.3 s), `game_radio_box_campaign` (7.4 s),
  `game_ship_color_bluemarine` (2.3 s), `game_names` (3.0 s), `game_chat`, `game_lobby` (17.5 s), `game_relay`
  (4.9 s), the friendly-fire scenarios and the other menu scenarios. Targeted reruns after the last fixes passed:
  `game_ship_color_bluemarine,game_endless,game_start_level`: 3/3.
- **Package.** Rebuilt `starship-coop-b807e085b7fe-dirty-windows-x64` (112 files, 17.9 MB); `package.py --scan`
  passes on the folder and on the extracted zip. `Starship.exe` is 16,286,720 bytes, SHA-256
  `86a31a51a8cb4fbd31b2fe4da3bb1917e99e40813f483b25f050f392f8d9d8a4`, and matches the mirror Release exe byte for
  byte. The zip has fixed dates (2020-01-01 00:00:00) and modes, 112 files, 5,994,453 bytes, SHA-256
  `44e3ba539f0bc44e9c5da29ef8437422d6493f482a47e711cdda4ba02959ca21` (same entry layout as before; replaces
  `b1b36efd...`; the other three zips are unchanged).
- **Not checked.** The visuals on screen, two PCs, Linux and hand-play. The pre-existing `check.py` lockstep mismatch
  remains.

## In-game lobby interactions (2026-12-21)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- **What changed.** `SESSION_ROOM` (0x001F, protocol version 25, 58 bytes, display only) carries the host's room info to
  clients: rules, mode and start level index and name, and the start countdown (1 to 3). The lobby shows the rules, each
  player's 10x10 picture, an animated starfield, a pulsing selected row and a 2x ship preview. The footer shows one
  notice line (the event line: `P2 CHOSE FALCO`, `P1 CHANGED COLOR TO GOLD`, `P3 JOINED`, `P3 LEFT`, 4 s; else the radio
  line; else the build line with `F1: UPDATES`) and the newest chat or emote message (5 s, one line, longer text cut
  with `..`). The host has Mode and Start level rows (Left/Right cycles, A next); clients with the ready check on get a
  Ready row after Ship color and `READY` / `NOT READY` tags; a client's three character picks share one row. On the
  host, Start from the pad (A on the Start row), a click on the START row, or the window's Start button begins a 3 s
  countdown shown on every screen (`STARTING IN N...`); any other row click or pad move cancels it, and a client that
  joins during a countdown gets 0 (no countdown). B, Z and R send "Hi!", "Good luck!" and "Ready?" through `CHAT`;
  the footer controls name only the pad keys. The view fill has no side effects; `CoopLobbyGame_Tick` publishes the
  room info.
- **Ready row place.** The Ready row sits after Ship color and before Leave, so the fixed pad steps of `game_lobby` still
  reach Ship color; the first run with Ready before Ship color failed `game_lobby` (`no text player2 matching ^Player 2:
  Slippy - Crimson`).
- **Layout fit (fixed after the first pass).** The first pass overflowed the 320 x 240 screen (the content box ran to
  y 181 while the footer began at y 174, and no test caught it). Now the header is y 1 to 20, the content box is y 21 to
  198 (inner bottom 196) and the footer is y 200 to 238 in its tallest state; host rules take two lines, client rules
  (mode and level in front) up to three, a client's picks share one row, hint and message share two lines (a longer
  message hides the hint), chat is one line, and the notice line shows one of event line, radio or build. Player lines
  are 10 px high, so four players take 40 px.
- **Tests.** `coop_menu_test sim` scenario `lobby_extras`: room API rows and labels, rules for host and client, Ready row
  and hint, `SESSION_ROOM` host to client (values, names, countdown, refused from a client, kept on both sides), event
  line, picture sampling, newest chat line with its one-line cut. `coop_lobby_rml_test` covers `#rules`, `#log`,
  `#chat`, `#countdown`, `pic-0` pixels and computed colors, star twinkle and row pulse, and checks the measured layout
  (every visible `#content` child inside the content box, content above the footer, nothing past y 240) in two full
  views: host with four players, rules, hint, message and every footer line; client with four players, three rules
  lines, six rows, a two-line message and every footer line. Checks on the final build:
  - Release: `coop_menu_test.exe sim` PASS 53 scenarios; `coop_lobby_rml_test.exe` PASS; the full menu suite
    `python -I tools/coop/menu_test.py --game --no-build --config Release --exe build/x64/Release/Starship.exe
    --build-dir build/x64` ran alone and passed 42/42 scenarios (sim, udp, relay, and `game` plus 38 other game
    scenarios, including `game_lobby` at 20.5 s where pad Start ran the countdown and all three games entered the level).
  - Debug: `coop_menu_test` and `coop_lobby_rml_test` rebuilt; `coop_menu_test.exe sim` PASS 53 scenarios and
    `coop_lobby_rml_test.exe` PASS.
  - One note: an earlier full Release run at the same time as the Debug build timed out once in `relay` (`the pick did
    not reach the other relay client`, 10.3 s); `relay` passed alone in 0.2 s and the runs alone passed 42/42.
- **Package.** Rebuilt `starship-coop-b807e085b7fe-dirty-windows-x64` (112 files, 17.9 MB) and the dirty zip (112 files,
  6,004,110 bytes, fixed dates 2020-01-01 and modes, SHA-256
  `a4c0f2fd9b05d74998712d6f95c57f51d13405281279e25624b6988a08f8cf2c`). `package.py --scan` passes on the folder and on the
  extracted zip. `Starship.exe` is 16,301,056 bytes, SHA-256
  `7d9b3a7e41958497f7daa405c8bc532fed26deda3175f1780042ced4615a307a`, and matches the packaged copy.
- **Not checked.** The lobby visuals on screen (stars, pulse, larger preview, pictures, rules, notice and chat lines,
  layout), emotes and countdown key presses by hand, two PCs, Linux and hand-play. The pre-existing `check.py` lockstep
  mismatch remains.

## Lobby review: emote help, gamepad emotes, cleanup (2026-12-21)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- **What changed.** The lobby code was reviewed with fresh eyes and simplified: unused `CoopLobbyView` fields removed
  (`self`, `showChoiceHeading`, `readyCheck`, `selfReady`); the chat footer field is one `char chat` line (no line
  count, `SetText` / `SetHidden`); `CoopLobby_StartRow` is the one Start-row lookup (`CoopLobby_Key`, `BeginStart`,
  row clicks, pad A and Start); `RoomRow`, `CycleRow` and `HeroTag` helpers; `menu_game.c`'s `roomApi` points at the
  `CoopMenuGame_*` functions directly; `CoopSession_SetRoomInfo` compares the zeroed struct bytes only; the ship
  swatch, text and preview pixel CSS classes (`.ship-N`, `.ship-text-N`, `.ship-preview-N .ship-px-trim` /
  `.ship-px-accent`) and the unused `start` / `leave` row classes are gone (colors are inline).
- **Emote help and keys.** The Co-op window now shows `lobby-emotes` while the lobby is up: "Lobby emotes on the title
  screen: keyboard B sends Hi!, Z sends Good luck!, R sends Ready!. On an Xbox-style gamepad: X sends Hi!, LB sends
  Good luck!, RB sends Ready!." Keyboard Z and R and gamepad X, LB and RB go through the default controller mappings
  to the pad's B, Z and R bits (no mapping changed). The keyboard letter B is read directly (`CoopKey_NameDown("B")`)
  because the default map puts the pad's B on C: it sends Hi! once per press and is gated by `CoopUi_WindowOrTyping()`
  (the pad buttons still send while the Co-op window is open, as before). The key state stores the raw key, so closing
  the window or the lobby with B held fires nothing.
- **Tests.** `coop_menu_test sim` scenario `lobby_extras`: pad B, Z and R bits send the three emotes; the raw letter B
  sends Hi! once (hold does not repeat, release sends nothing); blocked by the Co-op window for the letter B while the
  pad's Z still sends; a B held while the window closes fires nothing; a B press while the lobby is closed fires once
  when it opens and a hold across closed frames fires nothing; `CoopLobby_StartRow` gives 0 on the host and -1 on a
  client; the single chat line shows the newest message with its one-line cut. `coop_lobby_rml_test` passes with the
  removed preview pixel CSS (colors come from the inline styles) and the one-line chat. `menu_test.py --game --only
  game_lobby` (20.8 s) checks `lobby-emotes` and `chat-log` (`P1: Hi! | P1: Good luck! | P1: Ready?`) in all three
  windows after the host's gamepad X, LB and RB, then pad Start. The full Release suite on the final exe ran alone
  and passed 42/42 scenarios (`game_lobby` at 20.5 s included); an earlier full run, on the build before the last
  cleanup pass, had three driver timing failures (`game_relay`, `game_ship_color_bluemarine_pair`,
  `game_friendly_fire_all_range`) that each passed alone on that build. Debug: `coop_menu_test` and `coop_lobby_rml_test` rebuilt; `sim` PASS 53 scenarios and `coop_lobby_rml_test` PASS.
- **Package.** Rebuilt `starship-coop-b807e085b7fe-dirty-windows-x64` (112 files, 17.9 MB) and the dirty zip (112 files,
  6,003,389 bytes, fixed dates 2020-01-01 and modes, SHA-256
  `ca76cf5a9bbbd5eb9eb3d69e0913e786b44da43b54f59c1bf7ff640b57fb693b`). `package.py --scan` passes on the folder and on the
  extracted zip. `Starship.exe` is 16,297,984 bytes, SHA-256
  `0f27273faea735979175689d4d445d32a6710820b38dae92afac9bed6f5814e0`, and matches the packaged copy.
- **Not checked.** Keyboard B, Z and R pressed by hand (the test driver cannot press raw OS keys; the letter B logic is
  covered by the sim cases, and keyboard Z and R ride the same pad bits the test pad drives through the gamepad
  mapping). The lobby visuals on screen, two PCs, Linux and hand-play. The pre-existing `check.py` lockstep mismatch
  remains.

## Lobby visual pass and ready auto-start (2026-12-21)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- **Visual pass.** Three real windowed Release games (1024x768, `SF64_COOP_TEST_NO_DRAW=0`, `SF64_COOP_TEST_SPEED=1`)
  were run and the game window was captured frame by frame (window-scoped `PrintWindow`, no desktop capture): lobby
  with three players (one ready, two not), countdown 3-2-1 by itself after the last client marked Ready, and the
  level after it. Three tunes came out of it. (1) Client player lines with a ping that did not fit went to the tight
  form ("P2: FALCO-STD-33MS NOT READY"): `PlayerLine` now keeps the " - " separators through stages 0 to 2 (short
  ship code, ping as " - 33MS"), tightens them from stage 3, gives " OK" / " WAIT" at stage 4 and drops the HOST /
  [SPEAKING] tags at stage 5. (2) The selected disabled Start row pulsed between `#6E5B2A` / `#E8D9AC` and `#8C7334`
  / `#E8D9AC` (muddy, low contrast): the pulse shade is now `#80692F` with `#FFF6D8` text and a `#FFFFFF` left
  border, and the pulse toggles every 16 frames (about 2 Hz) instead of every 3 (10 Hz). (3) The countdown banner
  (`#countdown`) sat at `top: 104px` over rows 1 and 2 and cut "MODE: CAMPAIGN" in half, and its 16 px left edge left
  a sliver of the message's first letter: it now has `padding: 0` (18 px, the two hint/message lines), `left` and
  `right` 13 px, and `SyncView` places its top right under `#rows` (+1 px) from the laid-out rows; it covers the hint
  and message lines whole and never a row. Seen on the captured frames: the spaced lines ("P2: FALCO - STANDARD - 33
  MS READY", "P3: SLIPPY - STD - 33MS NOT READY"), the new selected disabled row colors, the countdown 3, 2, 1 and
  the banner under the rows. `coop_lobby_rml_test` now checks the banner sits under `#rows` and inside the content
  box.
- **Ready auto-start.** With the ready check on and at least one other player in the room, the host's 3 s countdown
  begins by itself when every player is ready (then the Start row is enabled): `CoopLobby_AutoStart` (`lobby.c`,
  `autoDone` in `CoopLobby`) allows one auto countdown per all-ready state; `CoopLobbyGame_Tick` (`lobby_game.c`)
  computes `autoOk = lv.host && mv.readyCheck && (lv.playerLines >= 2) && (startRow >= 0)`, cancels only a countdown
  that began by itself (`sAutoCounting`) when a player unreadies or leaves, and does not start a second one for the
  same state after a manual start, a cancel by pad move or a row click. `CountdownEnd` clears both countdown flags at
  every end (time, pad move, A on another row, row click, lobby closed), and the window's Start button during an
  automatic countdown leaves that countdown as it is (no timer reset, still cancelled by an unready or a leave). No
  protocol change; the countdown still travels in `SESSION_ROOM`.
- **Tests.** `coop_menu_test sim` scenario `lobby_extras`: `CoopLobby_AutoStart` cases (NULL lobby, not eligible, one
  countdown per ready state, no second countdown, off after a manual start or cancel, off after not eligible, on
  again for the next ready state) and the spaced player lines (`P1 HOST: CAPTAIN - FOX - AZR`, `P2: SAM! - NO
  CHARACTER - GLD`, `P3: BUZZ - NO CHARACTER - STD`, `P2: SAM! - NO CHARACTER - EMR`): 53 scenarios pass.
  `coop_lobby_rml_test` passes with the 24-frame pulse window and the banner placement check. `menu_test.py --game
  --only game_lobby` (44.4 s): round 1 turns the ready check off on the host, so the host's pad Start at frame 6000
  starts the level after the clients' picks; round 2 starts two fresh games with the ready check on, the client picks
  Falco and clicks Ready, and the 3 s countdown begins by itself (no Start click, no pad press); the client clicking
  Ready again cancels it (the Start row goes disabled and no level starts for 4 s on either game), and readying again
  begins a fresh countdown that starts the level on both games. Full suite on the final Release exe, run alone:
  42/42 scenarios passed (`game_lobby` 44.4 s). An earlier full run on the same exe had one driver timing failure
  (`game_ship_color_landmaster`: no widget open on screen at 1.5 s, a menu-bar popup click); it passed alone twice
  (5.0 s, 5.8 s) and in this run. Debug: `coop_menu_test` (53 scenarios) and `coop_lobby_rml_test` rebuilt and pass.
- **Package.** Rebuilt `starship-coop-b807e085b7fe-dirty-windows-x64` (112 files, 17.9 MB) and the dirty zip (112
  files, 6,003,877 bytes, fixed dates 2020-01-01 and modes, SHA-256
  `c103645e05d181e373d839aea05a78ffbeab535b976743d506a2cc70be89a090`). `package.py --scan` passes on the folder and on
  the extracted zip. `Starship.exe` is 16,299,008 bytes, SHA-256
  `732550fd23289d756b7f948da15da69333b35f8e0ca6f236aaa84e2465ea42ac`, and matches the packaged copy.
- **Not checked.** Hand-play, two PCs, Linux, a 4-player lobby by hand, and a cancel of the automatic countdown by hand (the rule is covered by `CoopLobby_AutoStart` and the `sAutoCounting` logic, not by an end-to-end game run).
The pre-existing `check.py` lockstep mismatch remains.

## Live webcam picture checks (2026-12-21)

Work in a new uncommitted follow-up change. Windows 11, one PC with an OK Camera `webcam AC310` (1920 x 1080), MSVC
Release mirror build (no `sf64.o2r`), unless noted. Not played by hand; no screen or window was looked at.

- **Pure module test.** `python tools/coop/webcam_test.py`: PASS 84 checks, 0 failed on the final tree (77 checks
  before the review fix below; the work folder `local/test-webcam` is removed on a pass; the script uses the platform
  C compiler and adds ASan/UBSan when the compiler takes them, otherwise builds once more without). The fake backend
  and fake CVars drive `CoopWebcam_Update`
  and the pure helpers through: NV12 to RGB24 (BT.601 red, white and black rows, even sizes, short frame gives a black
  picture), RGB32 to RGB24 (bottom-up and top-down, padding, pitch 0), fitting (centre square, box average, mirror,
  small and empty sources), off (no camera opened, status empty), on (opened once, first picture at once, same
  picture skipped, 250 ms limit at 4 fps, 100 ms limit at 10 fps, 0 clamps to 1 fps and 100 clamps to 10 fps), device
  change, untick (closed, static picture restored, no retry), failed start (status text, no retry), a new device
  choice after a failed start, lost camera (status `Webcam stopped: <reason>`, no retry), a new device choice after a
  lost camera, shutdown and the camera list. Two real bugs came out of this test: a changed picture that arrived
  inside the rate limit was dropped instead of held for the next tick, and `CoopWebcam_Rgb32ToRgb` treated pitch 0
  as too short before reading it as "no padding, bottom-up"; both are fixed. `tools/coop/test_all.py` has a new
  step `webcam-test` that runs it.
- **Real-camera smoke test.** `coop_webcam_camera_test` (Release, `tools/coop/webcamtest/camera_check.cpp`, new
  target `coop_webcam_camera_test` in `tools/coop/menutest/CMakeLists.txt`, built on demand): lists 1 camera
  (`webcam AC310`), status `Webcam: webcam AC310 (1920 x 1080)`, 9 pictures delivered in 3 s (first after 922 ms, all
  9 changed, preview set), first picture mean RGB 9 10 9 with luma 0 to 129 (17 of 2304 pixels above 64; the room was
  dim), shutdown 406 ms; PASS. Across runs on this tree the harness delivered 8 to 9 changed pictures in 3 s (first
  after 922 to 985 ms), mean RGB 9 to 11 with luma 0 to 129 in a dark room (17 of 2304 pixels above 64) and mean RGB
  106 to 110 with luma 0 to 255 in a lit room (1375 to 1432 of 2304 pixels above 64), shutdown 391 to 438 ms. The
  last run, after the review fixes and the final rebuild, delivered 8 pictures in 3 s (first after 985 ms, mean RGB
  110 113 110, luma 0 to 255, 1432 of 2304 pixels above 64) and shut down in 422 ms. The camera is on for about 3 s
  (its LED shows) and no image is saved.
- **Real-game end-to-end.** A one-off script (`local/webcam_e2e_check.py`, not kept; it reuses `menu_test.py` helpers)
  ran two Release games with view traces: the host with `gCoopWebcam=1`, `gCoopName=Captain` and no picture file, a
  client with no webcam. On the host's Settings tab the driver read `webcam-status` = `Webcam: webcam AC310 (1920 x
  1080)`; then the host hosted, the client joined as player 2, picked Falco, readied and the host started the level.
  The client's view trace then showed player 0 with a picture above the ship (the host's live webcam picture); PASS.
  `menu_test.py --game --no-build --config Release --only game_avatar_name` passes on the same exe (12.5 s: client
  sees CAPTAIN with its picture file above the tag, host sees FALCO with no picture). That run came before the review
  fixes. After the fixes and the package build, the same script ran again with the `Starship.exe` extracted from the
  dirty zip (`local/test-package/`, not kept): PASS again; the host's Settings read `Webcam: webcam AC310 (1920 x
  1080)` and the client's view trace showed player 0 with the live picture above the ship. `game_avatar_name` was not
  repeated on the final exe.
- **Review fixes.** A review found that picking another camera after a failed start or a lost camera did nothing
  until the box was ticked off and on, though the docs and the header promised it: `CoopWebcam_Update` now treats a
  device change as a new try (`(sRunning || sTried) && !Webcam_DeviceMatches(device)`), the hint line reads "Tick Use
  webcam off and on, or pick another camera, to try the camera again", and `TestState` has the two new cases (77 to
  84 checks). In `webcam_capture_win.cpp` the camera session now holds one `MFStartup`/`MFShutdown` pair from Start
  until `StopLocked`, after the reader and the source are released; the capture thread makes its own
  `CoInitializeEx` call and uninitializes only on success; `ConvertSample` refuses a sample shorter than its size
  implies (checked against `IMFMediaBuffer::Lock` length or `IMF2DBuffer::GetContiguousLength`) and a negative NV12
  pitch; a failed `std::thread` construction is caught and the reader and source are released by the normal cleanup;
  the unused `CaptureState::running` flag is gone.
- **Builds and other tests.** `cmake --build build/x64 --config Release --target coop_webcam_camera_test Starship
  coop_menu_test coop_lobby_rml_test`: ok, no warnings in the new files. On the final tree: `webcam_test.py` PASS 84
  checks, `coop_webcam_camera_test` PASS, `coop_menu_test sim` PASS 53 scenarios, `coop_lobby_rml_test` PASS.
- **Test package (dirty zip).** Built after the review fixes from the dirty mirror tree (HEAD `0186a909` plus the
  webcam change, build id `0186a9099dc7-dirty`): `python tools/coop/package.py --config Release --out package-out`
  gave `package: OK starship-coop-0186a9099dc7-dirty-windows-x64 (112 files, 17.9 MB)` and `--scan` on the package
  folder was OK. Zipped as `starship-coop-0186a9099dc7-dirty-windows-x64.zip` (113 files, 6,148,531 bytes, SHA-256
  `8335c0a23c13a950da291b0f66e333bb88c6b9631ca539136cbc5c1c18bdcf18`, entries dated 2020-01-01, deflate, one
  `starship-coop-0186a9099dc7-dirty-windows-x64/` folder, top-level files then `assets/`), adding the user's
  `steam_api64.dll` (298,856 bytes, SHA-256
  `a44e5537939ae4eebc69000589aa9b2437a667813a1657cc779198bae9b815a9`, the same file as in the clean `0186a909` zip)
  as in the clean zip. `Starship.exe` in the zip is 16,312,832 bytes, SHA-256
  `980c53bcca3efa0c6e9c7fa5c7c771d8f4c800bf834639c50a955f6c8fef9ce3`, equal to `build/x64/Release/Starship.exe`;
  `starship.o2r` SHA-256 `bbb7b564a41d52b785ed3bf9bb38f9572df560abe078bdccea53e7f3c9c3d89b`. `version.txt` reads
  `build_id=0186a9099dc7-dirty`, `release_tag=`, `platform=windows-x64`; `README.txt` names it as a test build. The
  zip was extracted and compared with the package folder: all 112 files equal, plus the DLL, no bad CRC.
  `package.py --scan` on the extracted zip reports only `steam_api64.dll: not on the list` (the same single problem
  as the clean zip, because the DLL is added by hand and is not on the package list); the game files themselves pass
  the scan. The zip is at the mirror root and copied to the Desktop as
  `starship-coop-0186a9099dc7-dirty-windows-x64.zip` (same SHA-256). The packaged exe was run from the extracted zip
  in the two-game check above; it was not played by hand. One-off helper scripts in `local/` were not kept.
- **Not checked.** No screen or window was viewed; the checkbox, picker and slider were not clicked by hand; no second
  camera, busy camera or unplugged cable; no two PCs; the new-device path was not tried with real cameras, only with
  the fake backend; Linux was not built (the stub text is checked only by reading the stub source); the 48 x 48
  picture quality in play was not judged by eye. The pre-existing `check.py` lockstep mismatch remains. Not
  committed.

## Talking pictures (2026-12-21)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- **What changed.** A player's picture now moves like Fox's radio portrait while that player talks: it flips every 2
  frames between the picture and a slightly squashed, moved copy (rows 0 to 41 drawn from picture rows `y * 47 / 41` in
  the same columns, rows 42 to 47 repeating the picture's last row: the bottom row 6 pixels higher, the centre 3 pixels
  up) while a radio line of that player is on screen or voice chat hears the player. New pure module
  `src/port/coop/game/picture_talk.h/.c` (`CoopPictureTalk_Variant`, `CoopPictureTalk_Mask`, `CoopPictureTalk_Shown`,
  `COOP_TALK_HOLD` 2). `avatar.c` builds the talking copy texture for each picture next to the normal one and exposes
  `CoopAvatar_UpdateTalk` (called once a frame in `CoopView_BeginDraw` with `gGameFrameCount`, the voice speaking mask
  and the radio player while `Radio_Draw` shows a line with the speaker's own portrait: states 3, 4, 31 and 32, not
  paused, radio not hidden), `CoopAvatar_TexNow`, and the test-only `CoopAvatar_TalkShown` and `CoopAvatar_TalkDrawn`.
  `CoopAvatar_TexNow` notes every player it gives the talking copy to. The four draw sites use
  `CoopAvatar_TexNow`: radio box portrait (`fox_radio.c`), tag over the ship (`view.c`), team status (`fox_hud.c`) and
  the pause/level-clear hits list (`score.c`). New Settings checkbox **Pictures move when players talk**
  (`VoiceCheckbox("picture-talk", ...)`, CVar `gCoopPictureTalk`, default 1). The view trace writes two new fields
  after `radio=` (`view_trace.c` `CoopViewTrace_WriteTalk` and `CoopViewTrace_WriteTalkDrawn`, `view_trace.h`):
  `talk=<player>,...` is the flip's state (the players whose picture is the talking copy this frame, drawn or not on
  this client) and `talkdraw=<player>,...` is the players whose talking copy a draw call actually drew this frame.
  Display only: no protocol change, nothing in the game state or state hash, not in `sim_cvars.c`.
- **Unit test.** `tools/coop/picture_talk_test.py` + `tools/coop/talktest/coop_picture_talk_test.c` (step `picture-talk`
  of `test_all.py`): 38 checks, PASS. The squash (rows 0..41 from picture rows 0..47 with the columns unchanged; rows
  42..47 repeat the last row; the bottom row is drawn 6 rows higher; rows 0, 1, 6, 8, 22, 24 and 47 land on rows 0..41;
  40 of 48 rows differ from the picture; a solid colour picture is unchanged; the source is left alone), the mask
  (voice bits, radio player, both together, only the low four bits, out-of-range radio players) and the flip (frames
  0..1 normal, 2..3 copy, 4..5 normal, 6..7 copy, 70 copy, 72 normal; over 600 frames 300 frames of the copy, 300 of
  the picture, 299 switches, 15 shows a second at 60 frames a second). Built with MinGW gcc here without sanitizers
  (no ASan runtime, as `webcam_test.py`). The work folder is `local/test-talk/`: with `local/test-picture-talk/` the
  full path of the exe went past Windows' 260-character limit and Python raised `FileNotFoundError` starting it; the
  shorter names fixed it.
- **Build.** `cmake -S . -B build/x64` (new file picked up by the glob) and
  `cmake --build build/x64 --config Release --target Starship coop_menu_test coop_lobby_rml_test --parallel`: ok, no
  errors, no warnings in the new files. `coop_menu_test.exe sim` PASS 53 scenarios, `coop_lobby_rml_test.exe` PASS.
- **Game test.** New `menu_test.py --game --only game_picture_talk` scenario, PASS in 16.6 s, three parts:
  1. Endless survival (Training, no radio lines; checked: every trace row has `radio=-`) with both players holding a
     picture (host Captain, client Wing as Falco) and `SF64_COOP_TEST_SPEAKING=3` on both PCs: on the host and on the
     client `talk=0,1` on exactly the frames where `frame / 2` is odd and `-` on the others; `talkdraw=1` on the host
     is exactly the copy frames where Falco's tag picture drew (`pics=1`: 60 frames) and `talkdraw=0` on the client is
     exactly the copy frames where the host's tag picture drew (`pics=0`: 60 frames). The local player's own picture
     is not drawn on its own screen in flight.
  2. The same with the new checkbox `picture-talk` (label `Pictures move when players talk`) found and clicked on both
     PCs' Settings tab through the menu driver: no `talk` and no `talkdraw` on either PC, while the other player's tag
     picture still draws.
  3. The host alone in Corneria with a picture and the name Captain, no forced speaking mask: the opening Fox line
     draws the host's picture in the radio box for 56 frames (`radio=0:0:0:CAPTAIN`), and `talk=0` and `talkdraw=0`
     are exactly the alternate 2-frame phase of those frames (28 copy frames), none elsewhere, no player other than 0.
  `game_avatar_name`, `game_radio_box` and `game_radio_box_solo` pass again on the same exe (12.4, 11.9 and 7.3 s).
  One run hit the known driver flake (`radio-host: the driver says: no widget name on screen`, the first Settings click
  of a fresh game); the rerun passed and the traces above are from the passing run's own checks.
- **Review fixes (audit after the first pass).** Narrowed the radio trigger to the states `Radio_Draw` assigns (3, 4,
  31, 32; states 5 and 8 are never assigned: `gRadioState` is only set to 0, 1, 100, 4, 6, 31 or stepped 1 to 4, 31 to
  32, 6 to 7) and fixed the stale comment in `view.c`. `CoopAvatar_UpdateTalk` is void with a local talking mask;
  `CoopAvatar_TexNow` and `CoopAvatar_TalkShown` share one shown-check. Added `CoopAvatar_TalkDrawn` and the trace
  field `talkdraw=` so the trace shows the talking copy was actually handed to a draw call, not only that the flip is
  on the copy's frame. Extended the game test so a second player (player 1, Falco) has a picture and the copy is seen
  drawn on the host's tag for player 1 and on the client's tag for player 0. Corrected the README sentence on what
  flips where and the scenario comment that said the host's own picture draws on its own screen in flight.
- **Test package (dirty zip).** Rebuilt from this tree after the review fixes (build id `0186a9099dc7-dirty`):
  `python -I tools/coop/package.py --config Release --out package-out` gave
  `package: OK starship-coop-0186a9099dc7-dirty-windows-x64 (112 files, 17.9 MB)` and `--scan` on the package folder
  was OK. Zipped as `starship-coop-0186a9099dc7-dirty-windows-x64.zip` (113 files, 6,149,513 bytes, SHA-256
  `44a6047a2bb56e6fd34f22217d57ac630a5f8b17a5e12f95d85cc00131a15e8b`, entries dated 2020-01-01, deflate, one
  `starship-coop-0186a9099dc7-dirty-windows-x64/` folder, top-level files then `assets/`), adding the user's
  `steam_api64.dll` (298,856 bytes, SHA-256
  `a44e5537939ae4eebc69000589aa9b2437a667813a1657cc779198bae9b815a9`, the same file as in the clean `0186a909` zip,
  added by hand because it is not on the package list). `Starship.exe` in the zip is 16,314,368 bytes, SHA-256
  `daf092c9832a1bb6ee116f0620202b979b4d9a5b57e8640a4673060ca2ad66bf`, equal to `build/x64/Release/Starship.exe`
  (relinked from the final sources; `starship.o2r` SHA-256 `bbb7b564a41d52b785ed3bf9bb38f9572df560abe078bdccea53e7f3c9c3d89b`,
  unchanged). `version.txt` reads `build_id=0186a9099dc7-dirty`, `release_tag=`, `platform=windows-x64`; `README.txt`
  names it as a test build. The zip was extracted and compared with the package folder: all 112 files equal, plus the
  DLL, no bad CRC. `package.py --scan` on the extracted zip reports only `steam_api64.dll: not on the list` (the DLL
  is added by hand and is not on the package list). The zip is at the mirror root and copied to the Desktop as
  `starship-coop-0186a9099dc7-dirty-windows-x64.zip` (same SHA-256), replacing the old dirty zip. The packaged exe was
  run from the extracted zip with `menu_test.py --game --only game_picture_talk`: PASS (16.8 s). It was not played by
  hand; the one-off zip helper script in `local/` was not kept. The build id is the same as the old dirty zip
  (`0186a9099dc7-dirty`), so both PCs need this new zip: a PC on the old dirty zip passes the build check but has no
  talking pictures. `README.md` tells the reader to unzip the new zip over the old folder (same name, keeps
  `sf64.o2r`).
- **Not checked.** The motion seen on screen by eye (the flip, the squash and the 6-pixel band were not viewed), a
  real microphone or voice chat through SDL audio (the speaking mask was forced with `SF64_COOP_TEST_SPEAKING`), two
  PCs, Linux (no Linux build was made; `picture_talk.c` and `avatar.c` use only portable C), hand-play. The team
  status (`fox_hud.c`) and hits list (`score.c`) draw calls use the same `CoopAvatar_TexNow` call as the radio box and
  tag, but no game run put their pictures on screen during a flip (they draw on level-start, pause and level-clear
  screens and team status for a human wingman). The pre-existing `check.py` lockstep mismatch remains. Not committed.

## Discord presence (2026-12-21, removed 2026-12-22)

[removed 2026-12-22] Not in the tree any more: the owner removed Discord rich presence before the first release
(NOTES.md, 2026-12-22). This section is kept as the record of the checks that were run on it.

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- **What changed.** Discord rich presence on the player's profile: two lines (`details`, `state`) that show the menus
  ("In the menus"), a lobby ("In a lobby", "2 of 4 players"), or the level, game mode and player count
  ("Corneria", "Campaign, 2 players"; solo "Campaign, 1 player"; Endless survival in Training etc.). New module
  `src/port/coop/game/discord_presence.h/.c`: `CoopDiscord_ActivityFor` (pure mapping), `CoopDiscord_FormatText` (the
  one-token trace text), `CoopDiscord_ValidAppId`, `CoopDiscord_BuildHandshake` (opcode 0, `{"v":1,"client_id":"<id>"}`),
  `CoopDiscord_BuildActivity` / `CoopDiscord_BuildClear` (opcode 1, SET_ACTIVITY with `details`, `state` when not
  empty, `timestamps.start` when not 0, a nonce and the process id), `CoopDiscord_MaySend` (the 4-second gap:
  Discord takes 5 updates in 20 s), `CoopDiscord_Update` (CVar `gCoopDiscordPresence`, default 1; starts the link on
  first use, posts the newest lines when they change and the gap allows, stops the link while the option is off or
  the application ID is empty), `CoopDiscord_Shutdown`, `CoopDiscord_Text`. New transport layer `discord_ipc.h`:
  `discord_ipc_win.c` (Win32 named pipes `\\.\pipe\discord-ipc-0` to `-9` and a `CreateThread` worker, plain C,
  kernel32 only), `discord_ipc_posix.c` (Unix sockets `$XDG_RUNTIME_DIR`, TMPDIR, TMP, TEMP, `/tmp` + pthreads),
  `discord_ipc_stub.c`: handshake on every connection, newest posted frame wins, one pending frame replaced by a
  newer one, reconnect every 2 s, handshake and newest frame sent again after a reconnect, `SF64_COOP_DISCORD_IPC`
  test hook for the pipe path. `menu_game.c` `Game_SyncDiscord` every tick (level in `GSTATE_PLAY` with
  `CoopDesyncReport_LevelName`, `CoopModes_Name` and the player count; lobby with the session roster count of
  `CoopSession_MaxPlayers`; else menu). Settings checkbox **Show my game on Discord** (`VoiceCheckbox("discord-presence",
  ...)` in `DrawSettings`, after **Pictures move when players talk**); `CoopDiscord_Shutdown()` in the menu window's
  `Destroy`. View trace field `discord=<details>[/<state>]` after `talkdraw=` (`view_trace.c`
  `CoopViewTrace_WriteDiscord`, `view_trace.h`). The Discord application ID sits in one place: `COOP_DISCORD_APP_ID`
  at the top of `discord_presence.c`, `""` in the tree (nothing is sent until the player fills it in); the test build
  defines it on the compiler command line with a made-up ID. Display only: no protocol, state hash, lockstep or
  network change; nothing is sent to anyone but the Discord desktop app on the same PC.
- **Unit and fake-server test.** `tools/coop/discord_test.py` + `tools/coop/discordtest/coop_discord_test.c` (step
  `discord-test` of `test_all.py`): PASS 124 checks, built with MinGW gcc without sanitizers (no ASan runtime here).
  Pure part: the two lines for menu, lobby (1 to 4 players, limits, clamping) and level (Campaign, Endless survival,
  no mode, no level name, long names cut to 63 characters), the one-token text and its cut to the buffer, the
  application ID rules (1 to 20 digits), the handshake frame, the SET_ACTIVITY JSON exact text with and without
  state and timer, escaping of quotes, backslashes, newlines and tabs, the clear frame, the 4-second gap including a
  clock wrap. Fake local Discord server (`coop_discord_test.c` serves its own named pipe as a server thread; the link
  is pointed at it with `SF64_COOP_DISCORD_IPC`, a fake CVar stands in for the checkbox): a missing pipe (no Discord
  app) sends nothing and `CoopDiscord_Shutdown` returns at once; the handshake frame and the menu activity arrive;
  inside the gap the place goes lobby then level and only the level lines go out after the gap (the lobby lines are
  never sent), with the timer start kept and nonce 2; the same place sends nothing for half a second; the option off
  closes the pipe and stops the worker; on again with the server dropping the first connection right after its
  handshake, the link reconnects after its 2-second retry and sends the handshake and the newest (lobby) lines again;
  a second quick drop (the changed level lines go out on the third connection, the fake server drops the pipe at once
  again) makes the link wait about 4 s, not 2 s, before the fourth connection, which sends the handshake and the
  newest lines again; shutdown closes the pipe and nothing reconnects in the next 2.4 s. The run takes about 17 s
  (the real 4 s gap, the 2 s retry and the 4 s backoff wait are waited out). The fake server part is Windows only; on
  other systems the test prints that it is skipped and runs the pure checks.
- **Build and other tests.** `cmake -S . -B build/x64` (new files picked up by the glob) and
  `cmake --build build/x64 --config Release --target Starship coop_menu_test coop_lobby_rml_test --parallel`: ok, no
  errors, no warnings in the new files. `coop_menu_test.exe sim` PASS 53 scenarios, `coop_lobby_rml_test.exe` PASS.
- **Game test.** New `menu_test.py --game --only game_discord` scenario, PASS in 5.8 s: two real games in a 2-player
  Campaign Corneria session (the host's Settings tab checkbox `discord-presence` **Show my game on Discord** is
  clicked off and on before hosting) and two solo games started with `SF64_COOP_TEST_START_LEVEL=0`: the host's and
  client's view traces show `discord=Corneria/Campaign,_2_players` on every row (61 rows each), the default solo game
  shows `Corneria/Campaign,_1_player` (781 rows), and the game whose config sets `gCoopDiscordPresence` to 0 shows
  `-` on every row. `game_picture_talk` passes again on the same exe (16.6 s). The first game run showed
  `Corneria/Campaign,_1_player` on frame 0 of the level on both PCs (the game's own player count is still 1 on the
  first level frame): `Game_SyncDiscord` now takes the session roster count in a level until the game is co-op, so
  the presence never shows one player on the way into a 2-player level; the test keeps checking every row.
- **Review fixes (audit).** One audit pass over the change (spec, design, correctness, quality); the gaps worth
  fixing were fixed and re-checked: (1) the worker retried every 2 s with no backoff, so a Discord app that accepts
  the pipe and closes it again (bad application ID, handshake error) would be hit about 30 times a minute against
  Discord RPC's 2 connections a minute: a try that fails or ends within 10 s now doubles the wait (2, 4, 8, 16, then
  30 s); a connection that stayed up 10 s starts over at 2 s. Covered by the new backoff checks in `discord_test.py`.
  (2) A synchronous pipe write to a Discord app that stopped reading could hold up `CoopDiscordIpc_Stop` on the game
  thread (setting off, window close): `Stop` now calls `CancelSynchronousIo` on the worker before it waits (Windows
  only; the POSIX socket write is unchanged). (3) The 512-byte frame cap was below the worst case of two 63-character
  lines with every character escaped as `\u00xx` (about 912 bytes): the cap is now 1024. (4) Not changed, left as
  follow-ups: the Windows and POSIX workers share their state machine by copy (the POSIX copy was still not built
  here), `Session_PlayerCount` in `menu_game.c` repeats the menu's roster count, a host who keeps flying after the
  session ends keeps the level's player count until the level ends, and the menu and lobby lines and the live
  checkbox toggle are still not seen in a running game's trace. After the fixes: build ok, `discord_test.py` PASS 124
  checks, `game_discord` PASS again on the new exe, `coop_menu_test sim` PASS 53.
- **Test package (dirty zip).** Rebuilt from this tree after the review fixes (build id `0186a9099dc7-dirty`):
  `python -I tools/coop/package.py --config Release --out package-out` gave
  `package: OK starship-coop-0186a9099dc7-dirty-windows-x64 (112 files, 17.9 MB)` and `--scan` on the package folder
  was OK. Zipped as `starship-coop-0186a9099dc7-dirty-windows-x64.zip` (113 files, 6,153,528 bytes, SHA-256
  `7826bd939adfd23790ed7e86bec70fec44dfedfa08e7165a30ff0b197e01a9a2`, entries dated 2020-01-01, deflate, one
  `starship-coop-0186a9099dc7-dirty-windows-x64/` folder, top-level files then `assets/`), adding the user's
  `steam_api64.dll` (298,856 bytes, SHA-256
  `a44e5537939ae4eebc69000589aa9b2437a667813a1657cc779198bae9b815a9`, the same file as in the clean `0186a909` zip,
  added by hand because it is not on the package list). `Starship.exe` in the zip is 16,323,584 bytes, SHA-256
  `d22ef65f3e40f5131c0fb5a7fe339d93b67fd68e1ae430c0ac5c57d322258037`, equal to `build/x64/Release/Starship.exe`
  (relinked from the final sources; `starship.o2r` SHA-256 `bbb7b564a41d52b785ed3bf9bb38f9572df560abe078bdccea53e7f3c9c3d89b`,
  unchanged). `version.txt` reads `build_id=0186a9099dc7-dirty`, `release_tag=`, `platform=windows-x64`; `README.txt`
  names it as a test build. The zip was extracted and compared with the package folder: all 112 files equal, plus the
  DLL, no bad CRC. `package.py --scan` on the extracted zip reports only `steam_api64.dll: not on the list` (the DLL
  is added by hand and is not on the package list). The zip is at the mirror root and copied to the Desktop as
  `starship-coop-0186a9099dc7-dirty-windows-x64.zip` (same SHA-256), replacing the old dirty zip. The packaged exe was
  run from the extracted zip with `menu_test.py --game --only game_discord`: PASS (6.0 s: host and client
  `Corneria/Campaign,_2_players` on 61 rows each, solo `Corneria/Campaign,_1_player`, setting off `-`). It was not
  played by hand; the one-off zip helper script in `local/` was not kept. The build id is the same as the old dirty
  zip (`0186a9099dc7-dirty`), so both PCs need this new zip: a PC on the old dirty zip passes the build check but has
  no Discord presence. The zip is built with `COOP_DISCORD_APP_ID` empty like the tree: the checkbox is there, but it
  sends nothing to Discord until the ID is filled in and the game is rebuilt. `README.md` tells the reader to unzip
  the new zip over the old folder (same name, keeps `sf64.o2r`).
- **Not checked.** The real Discord desktop app: the tree's application ID is `""`, so no game sent anything to
  Discord, and the real handshake reply (READY) was only drained, not parsed; the menu and lobby texts in a real game
  (the view trace has rows only in a level; their mapping to lines is covered by the C test); the POSIX link (no
  Linux build was made); the Settings checkbox by eye or by hand; two PCs. Not committed.

## Open Net player accounts (2026-12-21, removed 2026-12-26)

[removed 2026-12-26] Not in the tree any more: the owner asked to take the account sign-in out of the Open Net
tab (NOTES.md, 2026-12-26). DESIGN.md section 14 at the time held the design; it is removed, and the sections
after it moved down by one. This section is kept as the record of the checks that were run on it.

- **What it is.** The **Account** box at the top of the Co-op window's **Open Net** tab signs in to a small account
  server (or creates an account) and syncs the player's profile: lobby name, picture, ship colors of the first local
  seat and preferred wingman. Server: `tools/coop/accounts_server.py` (Python 3.8+, stdlib, SQLite); game rules:
  `src/port/coop/net/account.c`; HTTP: `account_http.cpp` (libcurl multi, polled once a frame, no thread). Design in
  `DESIGN.md` §14.
- **No game, no build:** `python tools/coop/accounts_server_test.py` (starts the real server on a free loopback port
  with a database in the temp folder; 93 checks, PASS on 2026-12-21); `python tools/coop/account_test.py` (compiles
  `account.c` with the platform compiler; 1,647 checks, PASS on 2026-12-21, built without sanitizers here).
- **Real games on 127.0.0.1:** `python tools/coop/menu_test.py --game --no-build --config Release --exe
  build/x64/Release/Starship.exe --build-dir build/x64 --only game_account` starts `accounts_server.py --local` on a
  free port and runs two games: Create account (name ANA, server profile checked with an HTTP GET), Sign out (token
  refused by the server), a wrong password, Sign in, name FOX-1 and Sync profile to account, then a second game
  started with the saved server, user and token and `gCoopName` LOCAL, which restores and takes the name FOX-1. PASS
  (4.2 s after the audit fixes) on 2026-12-21. `game_steam` still passes with the Account box added above the Open
  Net items (2.2 s).
- **By hand, with the server on this PC:** run `python tools/coop/accounts_server.py --local` (port 36101,
  `accounts.sqlite` in the folder; `--db PATH` elsewhere). In the game press F1, then Co-op, tab **Open Net**. In the
  Account box type Account server `http://127.0.0.1:36101`, a username (3 to 20 letters, digits or `_`), a password
  (8 to 64 characters), type your name on the Settings tab, then click **Create account**. The line reads "Signed in
  as <name>.". Change the name or colors and click **Sync profile to account** ("Profile saved to account."). Click
  **Sign out** ("Signed out."); the fields come back. Sign in with the same username and password ("Signed in as
  <name>."). Start the game again: the saved sign-in is checked by itself and the account's name, picture, colors and
  wingman replace the local ones. A wrong password says "Wrong username or password."; five wrong ones in a minute
  say "Too many tries. Wait a minute and try again."; with no server running "Could not reach the account server:
  <reason>.".
- **Server on another PC or the internet:** run `python tools/coop/accounts_server.py` (all interfaces, port 36101),
  open TCP port 36101 there, and type `http://<address>:36101` in Account server. Without HTTPS the password travels
  in clear text: use it only on a trusted network, or put it behind HTTPS (for example Caddy in front of
  127.0.0.1:36101) and type the `https://` address. An empty Account server means `https://` with the Open Net
  server's host.
- **Config:** `gCoopAccountServer` (as typed; after a good sign-in the address that answered, so an empty field
  saved as `https://` + the Open Net host still restores on the next start), `gCoopAccountUser` and
  `gCoopAccountToken` in `starship.cfg.json`; the token is written only after a sign-in works and cleared on Sign out
  or when the server answers 401. The password is not saved. `gCoopName` and the other profile CVars follow what the
  account applied.
- **Server options:** `--port N` (default 36101), `--local` (127.0.0.1 only), `--host ADDR`, `--db PATH` (default
  `accounts.sqlite`), `--no-register` (new sign-ups get 403; existing accounts can still sign in), `--check` (print
  and stop). Server test: `python tools/coop/accounts_server_test.py`.
- **Audit fixes (same day).** An independent audit of the diff found that the 400/411/413 replies were bare JSON
  strings, not `{"error":...}` objects; a malformed `Content-Length` gave 500; wrong passwords on delete were not
  rate-limited; an unknown username answered faster than a wrong password; a sign-in with an empty server field did
  not restore after a restart; and the box showed "Signed in as <user>." twice. All are fixed and re-checked:
  `accounts_server_test.py` PASS 93, `account_test.py` PASS 1647, `game_account` PASS (4.2 s), `game_steam` PASS,
  `package_test.py` PASS 38 of 38. Not committed.
- **Real network path (2026-12-22).** `accounts_server.py` on 0.0.0.0:36101 behind HTTPS: Caddy 2.11.9 on :36443
  (HTTP/1.1 from the Windows game, HTTP/2 from Linux) and a small Python TLS proxy for the bad-certificate cases,
  with a test CA (openssl) trusted in the Windows current-user root store (removed afterwards) and in a Debian 12
  virtual machine (QEMU user-mode network, address 10.0.2.15). Windows game over `https://localhost:36443` and
  `https://192.168.12.227:36443`: Create account, Sign in and restore work; an empty Account server field with Open
  Net server `localhost` uses `https://localhost` (Caddy on 127.0.0.1:443) and saves it in `gCoopAccountServer`.
  Before the fix the trusted private-CA certificate failed with "schannel: next InitializeSecurityContext failed:
  CRYPT_E_NO_REVO." (Schannel could not check revocation); `CURLSSLOPT_REVOKE_BEST_EFFORT` in `account_http.cpp`
  fixes it. Wrong host name, expired and untrusted certificates each say "Could not reach the account server:
  certificate check failed: wrong name, expired, not trusted or revoked." (the reason cut went from 64 to 100
  characters, so the timeout and connection messages are whole). A 302 first said "The account server had a problem
  (302). Try again."; after the audit it says "The account server sent a redirect. Use its https:// address." on
  sign-in, register, push and restore (nine C checks; not re-run in the game); a 20 KB reply says "the reply is too
  big"; an HTML reply is the "reply the game cannot read" line; a
  hanging or 12 s slow server ends at 10 s with "Operation timed out after 10005 milliseconds with 0 bytes
  received.". Linux: Debian 12, GCC 12.2, libcurl 7.88.1 (OpenSSL 3.0.22, nghttp2): `account.c` + `account_http.cpp`
  compile with `-Wall -Wextra -Werror -DCOOP_ACCOUNT_HTTP=1` and link; `coop_account_test.c` PASS 1653 there (1662
  here after the audit's redirect change); a
  25-check driver over `https://` (Caddy, HTTP/2, TLS 1.3) passes (register 201, push with a 48 x 48 picture,
  restore, logout, old token 401, wrong password 401, login), and the bad endpoints give the same status lines as on
  Windows (a closed port shows libcurl's own text: "Failed to connect to 192.168.12.227 port 36499 after 5000 ms:
  Timeout was reached."). Second computer: an account and profile pushed on the VM restored in the Windows game (name LINUX over
  LOCAL); an account created in the Windows game, signed in on the VM (name VM-2), made the game's saved token end
  ("Your sign-in has ended. Sign in again.", token cleared), signing in again brought VM-2 in, and the VM's token
  then got 401. Regression: `accounts_server_test.py` PASS 93, `account_test.py` PASS 1662 after the audit's redirect
  change, `game_account` PASS (4.0 s).
- **Not checked:** a certificate from a public CA (Caddy's automatic HTTPS needs a domain) and a server on the
  internet; a second physical PC (the VM shares this PC's network through QEMU user-mode networking); a full Linux
  game build (only `account.c` and `account_http.cpp` were built there); a certificate known to be revoked being
  refused (only the "cannot check" case was seen); the box by eye (the scripted driver reads what the window
  draws); syncing a picture from the window (pictures are covered by the C test, the server test and the Linux
  driver); an account deleted from the window (no button; the server endpoint has a test); the dirty zip was not
  rebuilt with this (it was on 2026-12-22; see the last section).

## Discord presence removed; dirty zip rebuilt (2026-12-22)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`).

- **What changed.** Discord rich presence is out of the tree at the owner's request before the first release: the
  module and link (`discord_presence.h/.c`, `discord_ipc.h`, `discord_ipc_win.c`, `discord_ipc_posix.c`,
  `discord_ipc_stub.c`), the test (`tools/coop/discord_test.py`, `tools/coop/discordtest/`), the `discord-test` step
  of `test_all.py`, the `game_discord` scenario and `discord_rows` in `menu_test.py`, the Settings checkbox
  `discord-presence` and `CoopDiscord_Shutdown()` in `menu_window.cpp`, `Game_SyncDiscord` and `Session_PlayerCount`
  in `menu_game.c`, the `discord=` field in `view_trace.c/.h`, the `tools/coop/README.md` row, README.md's bullet,
  and DESIGN.md section 14 (Open Net player accounts is now section 14; the `§15` links became `§14`). The NOTES
  entry and the QA section of 2026-12-21 are marked removed. Display-only code: no protocol, state hash or lockstep
  change.
- **Build and other tests.** `cmake -S . -B build/x64` and `cmake --build build/x64 --config Release --target Starship
  coop_menu_test coop_lobby_rml_test --parallel`: ok. `coop_menu_test.exe sim` PASS 53 scenarios,
  `coop_lobby_rml_test.exe` PASS. `Starship.exe` byte scan: no `Show my game on Discord`, `gCoopDiscordPresence`,
  `discord-presence`, `COOP_DISCORD` or `discord-ipc`; `gCoopAccountServer`, `gCoopAccountToken`, `account-sign-in` and
  `Signed in as` are in.
- **Game tests.** `menu_test.py --game --no-build --config Release --exe build/x64/Release/Starship.exe --only
  game_account,game_picture_talk`: PASS 2/2 (`game_account` 4.3 s, `game_picture_talk` 16.7 s with its view trace rows
  written without `discord=`). `game_account` run with the packaged `Starship.exe` extracted from the new zip: PASS
  (4.2 s). `test_all.py --list` has no `discord-test`, and lists `accounts-server` and `account-test`.
- **Test package (dirty zip).** `python -I tools/coop/package.py --config Release --out package-out`: `package: OK
  starship-coop-0186a9099dc7-dirty-windows-x64 (113 files, 18.0 MB)`, `--scan` on the package folder OK. Zipped as
  `starship-coop-0186a9099dc7-dirty-windows-x64.zip` (114 entries: the 113 package files and the user's
  `steam_api64.dll`, SHA-256 `a44e5537939ae4eebc69000589aa9b2437a667813a1657cc779198bae9b815a9`, added by hand;
  entries dated 2020-01-01, deflate, one top folder, top-level files then `assets/`): 6,171,323 bytes, SHA-256
  `df33b66471c8707594021d27409d3791870b1c09735e42b5ed280a74a05c97d0`. `Starship.exe` in the zip is 16,342,528 bytes,
  SHA-256 `9309b9e4b2bec742399f4d38103fb47ec65a13482ec5b3e09915404fa789e0c4`, equal to `build/x64/Release/Starship.exe`.
  `version.txt` reads `build_id=0186a9099dc7-dirty`, `release_tag=`, `platform=windows-x64`; the package now holds
  `accounts-server.py` and README.txt's account lines. The zip was extracted and compared with the package folder: all
  113 files equal plus the DLL, no bad CRC; `package.py --scan` on the extracted zip reports only `steam_api64.dll: not
  on the list`. The zip is at the mirror root and on the Desktop, replacing the old dirty zip (the user's old extracted
  folder is untouched; unzipping the new zip over it keeps `sf64.o2r`). The build id did not change, so both PCs need
  the new zip: an old-zip PC passes the build check but has no Open Net accounts (and its Discord checkbox sends
  nothing).
- **Superseded.** The zip hashes above are from the earlier zip; the zip was rebuilt again the same day with the
  Steam lobby export fix and a newer `steam_api64.dll`, same name and build id; see the last section.
- **Not checked.** The window by eye (the removed checkbox was not looked for on screen; `game_account` reads the
  window's driver items); the full `test_all.py --mixed` gate; a Linux build (the POSIX link is gone with the feature);
  two PCs; play by hand. Not committed.
## Steam library too old; lobby export fix and Invite buttons made to fit; dirty zip rebuilt (2026-12-22)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`), real Steam
client running and logged in on this PC.

- **What changed.** (1) `steam_backend_flat.c`: `Flat_BindLobby` loads `SteamAPI_ISteamMatchmaking_InviteUserToLobby`
  instead of `SteamAPI_ISteamFriends_InviteUserToLobby` (no real `steam_api64.dll` exports the Friends name; the
  matchmaking name is in the SDK 1.65 header and in every library checked), and `CoopSteamFlat_InviteFriend` calls it
  with the matchmaking interface. Before, `lobbyOps` was false on every real library: `coop_steam_test lobby --library
  <real dll>` printed `lobby: ERROR this Steam library has no lobby support`, and the window showed no Steam name, no
  friends and no lobby. (2) `menu_window.cpp`: the Steam host block (`copy-steam-id`, `copy-invite`, `steam-invite`) and
  the room-code block (`copy-room-code`, `copy-invite`, `steam-invite` for a public Open Net room) use `ButtonWidth`,
  `RowBefore` and `ButtonSized` like the Relay tab's rows; plain `Button` fills the row (`Sizes::Fill`), so the buttons
  after `SameLine()` were 4-pixel slivers at the right edge and Invite friends could not be clicked in the default
  420 x 700 window. (3) README.md and `tools/coop/package.py`'s README text name the too-old line ("the Steam library is
  too old: it has no SteamAPI_InitFlat") and the Steamworks SDK 1.65 redistributable as a newer library. Display and
  Steam glue only: no protocol, state hash or lockstep change.
- **Why "too old".** The `steam_api64.dll` in the old dirty zip (298,856 bytes, SHA-256 `a44e5537...`, the same library
  as Bomb Rush Cyberfunk's) is a pre-flat Steamworks library: it has `SteamAPI_Init` but not `SteamAPI_InitFlat`. Of 25
  `steam_api64.dll` files in the installed Steam games, 11 export all 20 `STEAM_EXPORTS` names; the SDK 1.65
  redistributable (319,128 bytes, `e6d9bafb...`) and the second-PC package's DLL (317,080 bytes, `e3fe06e2...`) open on
  real Steam (`coop_steam_test open --library`).
- **Real Steam, live (one PC, the logged-in account, app 480).** Before the export fix: `lobby: ERROR this Steam library
  has no lobby support` with the SDK 1.65 DLL. After it: `open: OK <SteamID>`; `lobby: OK`, `invite: OK`; `lobby-join`:
  `lobby: OK <id>`, `join: OK owner <id>`; `presence`: `name: OK <name>`, `presence: OK`, `lobby: OK <id>`, `lobbydata:
  OK`, `clear: OK`. IDs and the Steam name are left out here.
- **Real Co-op window (menu driver, no drawing, real Steam, game data from the Desktop extraction).** With the rebuilt
  `Starship.exe` and the SDK 1.65 DLL: the Steam tab showed "Your Steam name: <name>" and the Steam friends list drew the
  account's friends with online and offline states; Host on Steam showed "Hosting on Steam, 1 of 4 players." and the
  host block with "Your Steam name: <name>" and Invite friends enabled; the click on Invite friends left no message and
  the status stayed Hosting on Steam; Leave returned to "Not in a session.". Before the button fix the driver refused
  the click (`could not scroll to widget steam-invite (visible 0, center 579.0/264.5, clip 161.0/185.0..565.0/859.0,
  ...)`).
- **Build and other tests.** `cmake --build build/x64 --config Release --target Starship coop_steam_test coop_menu_test
  coop_lobby_rml_test --parallel`: ok. `menu_test.py --game --only game_relay` with the new exe: PASS (5.3 s).
  `steam_test.py --config Release --no-build`: 45/45 scenarios passed; `coop_menu_test.exe sim` PASS 53 scenarios;
  `coop_lobby_rml_test.exe` PASS. `Starship.exe`: 16,343,040 bytes, SHA-256 `c269b1c2...`; byte scan
  `SteamAPI_ISteamMatchmaking_InviteUserToLobby` 1, `SteamAPI_ISteamFriends_InviteUserToLobby` 0, `SteamAPI_InitFlat` 1.
- **Test package (dirty zip).** `python -I tools/coop/package.py --config Release --out package-out`: `package: OK
  starship-coop-0186a9099dc7-dirty-windows-x64 (113 files, 18.0 MB)`, `--scan` on the package folder OK. Zipped as
  before (top-level files, `steam_api64.dll` added by hand, then `assets/`; entries dated 2020-01-01, deflate):
  `starship-coop-0186a9099dc7-dirty-windows-x64.zip`, 114 entries, 6,180,380 bytes, SHA-256
  `4321a1f4585d1b04116729eb477a9f699be8b26329e631c0c5a54adbbb0e0181`. `steam_api64.dll` in the zip is the SDK 1.65
  redistributable (319,128 bytes, `e6d9bafb...`); `README.txt` is 5,646 bytes with the too-old line; `version.txt`
  unchanged. Extracted and compared with the package folder: all 113 files equal plus the DLL; `package.py --scan` on
  the extracted zip reports only `steam_api64.dll: not on the list`. At the mirror root and on the Desktop. The user's
  extracted folder got the new `Starship.exe`, `steam_api64.dll` and `README.txt` (the game was running: the running
  exe was renamed, the new one copied in, the old name removed). Build id unchanged, so both PCs need the new zip.
- **Not checked.** The Steam invite window on screen (the call returned without an error line; whether the dialog
  becomes visible was not looked at); a friend accepting an invite, joining from the friends list or from
  `+connect_lobby`; two PCs over Steam; the full `test_all.py --mixed` gate; a Linux build; play by hand. Not committed.

## One gamepad in split screen: pick which player it drives (2026-12-22)

Work in the same uncommitted follow-up change. Windows 11, MSVC 19.44 Release mirror build (no `sf64.o2r`), no physical
gamepad connected on this PC at test time (no present PnP device with VID_3537; the GameSir dongle was not plugged in).

- **What changed.** (1) `split.c/.h`: `CoopSplit_SinglePadPlayer` reads CVar `gCoopSplitPadPlayer` (1 or 2, default 2).
  (2) `menu_window.cpp`: the Split tab has the One gamepad drives combo (`split-pad`, `split-pad-0/1` = Player 1, Player
  2), saved at once, with a tooltip that names the two-gamepad order and the mouse aim seat setting. (3) `split_pads.cpp`:
  with one gamepad, it goes to port 0 when Player 1 is picked and port 1 otherwise; `CoopSplitPads_Enable` also adds
  port 1's default keyboard mappings when it has none (14 buttons and 4 stick directions, the same keys as port 0);
  `CoopSplitPads_Refresh` re-applies when the picked player changes; `CoopSplitPads_Disable` gives the keyboard back to
  every port; the status line names the player with the gamepad ("One gamepad: P1 uses the gamepad; P2 uses keyboard
  and mouse (plug in a second at any time)."). (4) libultraship `ControlDeck::SetKeyboardPort` (COOP): keyboard events
  go to one port only while split runs (the player without the gamepad, port 0 otherwise) and every key is released on
  every port when the route changes; -1 is upstream behavior. (5) Test only: `SF64_COOP_TEST_VPAD=1` (`test_pad.c`)
  attaches a virtual SDL gamepad at rest on the first frame, writes no port and leaves the split pad hand-out on; the
  menu driver's `gamepad` command presses its buttons. Display and input routing only: no protocol, state hash or
  lockstep change.
- **Build and tests.** `cmake --build build/x64 --config Release --target Starship coop_menu_test coop_lobby_rml_test
  --parallel`: ok. `coop_menu_test.exe sim`: PASS 53 scenarios; `coop_lobby_rml_test.exe`: PASS. `menu_test.py --game
  --no-build --config Release --exe build/x64/Release/Starship.exe --only game_split_mode,game_split_pad` and `--only
  game_customization`: 3/3 PASS. `game_split_mode` (1.7 s) checks `split-pad` starts at Player 2, picks `split-pad-0`
  and `gCoopSplitPadPlayer` is saved as 1 before Boss Rush starts Meteo and Stop ends it; the kept run's config has port
  2 with 14 `KeyboardKeyToButtonMapping` and 4 `KeyboardKeyToAxisDirectionMapping` entries beside its SDL mappings, the
  same counts as port 0. `game_split_pad` (4.8 s) runs the game with `SF64_COOP_TEST_VPAD=1` and the player trace: with
  Player 1 picked and the Co-op window closed, the virtual pad's A press (menu driver `gamepad a`, 6 frames) is on
  `pad0=` of the trace rows and `pad1=` stays 0, and the status line reads "One gamepad: P1 uses the gamepad; P2 uses
  keyboard and mouse (plug in a second at any time)."; picking Player 2 in the open window while split runs (no
  restart) changes the status line to "One gamepad: P1 uses keyboard and mouse; P2 uses the gamepad (plug in a second
  at any time).", and the next A press is on `pad1=` only with `pad0=` at 0; Stop ends split. `split_test.py --exe
  build/x64/Release/Starship.exe`: PASS (test pad; split, map, stop and one-player checks). `game_customization` failed
  once on its tag box ratio check (a value outside 1.3 to 1.7 after the first 8 of 20+ frames) and passed on the rerun;
  no drawing code changed.
- **Pre-existing crash seen on the way (not touched).** A menu-driver game that starts split screen from the Split tab
  in Campaign mode (Corneria, `start mode 0, level 0`) ends with exception 0xc0000005 in `Background_DrawStarfield`
  (`fox_bg.c:269`) within 8 seconds, with the exe before this change (`c269b1c2...`) as well and with no gamepad; Boss
  Rush starts (Meteo) do not crash in the same driver, and the owner's log of 00:34:47 has the same Campaign start in
  real play.
- **Test package (dirty zip).** `python -I tools/coop/package.py --config Release --out package-out`: `package: OK
  starship-coop-0186a9099dc7-dirty-windows-x64 (113 files, 18.0 MB)`, `--scan` on the package folder OK. Zipped in the
  same layout as before (entry order of the old zip, entries dated 2020-01-01, deflate, `steam_api64.dll` added):
  `starship-coop-0186a9099dc7-dirty-windows-x64.zip`, 114 entries, 6,182,107 bytes, SHA-256
  `3d50eac0414a40a77ba309c49ddb60bee66dfd9098720d9d84b93f89bc87c1a1`. `steam_api64.dll` is the SDK 1.65
  redistributable (319,128 bytes, `e6d9bafb...`); `README.txt` unchanged (5,646 bytes). Extracted and compared with the
  package folder: all 113 files equal plus the DLL; `package.py --scan` on the extracted zip reports only
  `steam_api64.dll: not on the list`. At the mirror root and on the Desktop. The user's extracted folder got the new
  `Starship.exe` (16,346,112 bytes, SHA-256 `c063614b86067d5ed925e2f973e8d35cf64b86fc1a7326f7b085335bb7674f74`; the
  game was not running). Build id unchanged, so both PCs need the new zip.
- **Not checked.** A physical gamepad with split screen and play by hand (none connected at test time); real key
  presses through `ControlDeck::SetKeyboardPort` (the keyboard route was not exercised: the menu driver presses ImGui
  keys, not SDL key events); two gamepads; mouse aim for player 2 (`gCoopMouseAimSeat` set to the 2nd local player);
  the full `test_all.py --mixed` gate; `check.py`; a Linux build. Not committed.

### 2026-12-22, Gamepad in a level with the Co-op window open or the menu bar pinned; Reset controller settings

- **Cause (from the owner's files).** `menu_window.cpp` held `kLevelGamepadBlock` while the Co-op window was visible
  in a level (`gGameState == GSTATE_PLAY`), so every gamepad read zero there; the owner docks the Co-op window in a
  330 px sidebar (`imgui.ini`), and a client who leaves the window open after joining has the same state. In addition
  the owner's config has `gControlNav = 1` and `gOpenMenuBar = 1`: `ControlDeck::GamepadGameInputBlocked()` blocks
  the pad whenever the F1 menu bar is visible with Menubar Controller Navigation on, in every state.
- **Change.** In a level the gamepad always drives the game: `kLevelGamepadBlock` and the gamepad-only blockers are
  removed; `UpdateElement` suspends the F1 menu bar's controller navigation and its block in a level
  (`Gui::SetGamepadMenuNavSuspended`, `UpdateGamepadNavigationFlag`, `ControlDeck::GamepadGameInputBlocked`) and the
  Co-op window does not enable ImGui gamepad navigation there (the keyboard navigation and the all-input block while
  navigating or typing stay). Outside a level nothing changes. Settings tab: **Reset controller settings**
  (`controls-reset`): defaults for ports 0 and 1 (keyboard, mouse, gamepad), `gControlNav` = 0, saved.
- **Build.** `cmake --build build/x64 --config Release --target Starship coop_menu_test coop_lobby_rml_test --parallel`:
  OK. Final `Starship.exe`: 16,349,696 bytes, SHA-256
  `b4959e23e5b5fabaa770317a0a4cedac92d68f94cbbbbe59dba28c432fe22592` (the package holds the same file).
- **Tests (all on the final exe).**
  - `coop_menu_test.exe sim`: `PASS: 53 scenarios`. `coop_lobby_rml_test.exe`: `coop_lobby_rml_test: PASS`.
  - `python tools/coop/split_test.py --exe build/x64/Release/Starship.exe`: PASS (split, map, stop, one-player and
    one-view checks).
  - `python tools/coop/menu_test.py --game --no-build --config Release --exe build/x64/Release/Starship.exe --only
    game_pad,game_split_pad,game_chat,game_lobby`: 4/4 PASS. `game_pad`: host with `gControlNav` 1 and the F1 menu
    bar open sent A to `pad0` 0x8000 in the level with the Co-op window open; Reset controller settings showed
    "Controller settings reset: player 1 and player 2 use the default keyboard, mouse and gamepad controls, and
    Menubar Controller Navigation is off.", saved `gControlNav` 0, `P0-B32768-SDLB0`, `P0-B32768-KB45` and
    `Port2.HasConfig` 1; the client's next A press reached its slot `pad1` 0x8000 with the Co-op window still open.
    `game_chat`: with the window open in the level the host's pad A and D-pad right reached `pad0` 0x8100 and right
    sent `Thanks!`, the client's pad Left reached `pad1` 0x0200 and sent `SAM!: Help!`; with Tab showing the window's
    cursor the pad left `pad0` at 0 and sent no message; `host.pad("right")` / `host.pad("a")` left the focus on
    `chat-quick-help` and sent nothing, `key("right")` / `key("enter")` moved to `chat-quick-nice` and sent
    `Nice shot!`; after the window closed Left, Up, Right and Down sent `Help!`, `Nice shot!`, `Thanks!` and
    `Watch out!`. `game_split_pad`: the pad's A press reached port 0 only with the Co-op window open in the split
    level and again after closing it; the live Player 2 pick and Stop still passed. `game_lobby`: PASS (lobby pad
    picks and emotes with the window open, title screen unchanged).
  - `game_split_pad` was run 3 more times alone: 3 of 3 PASS, after the boot-logo fix below. Before that fix it
    failed 5 of 5 times from 02:09 on (2 crashes `0xc0000005`; 3 where the split level ended at once and the test
    waited on forever); it had passed once at 01:49. The exe built before the audit edits failed the same way, so
    the audit edits were not the cause.
- **Pre-existing race found on the way (fixed): the boot logo's 1-second timer.** A debug print in `CoopSplit_Tick`
  / `CoopSplit_Start` showed `split start mode=2 level=0 gGameState=104` and then
  `split end after play: gGameState=8 gNextGameState=0`. The scripted menu clicks run in the ImGui draw, so they
  open the window and start the split level during the boot logo (`GSTATE_LOGO_WAIT` = 104);
  `CoopSplit_Start`'s guard `gGameState < GSTATE_TITLE` does not refuse boot states (100 and up). The 1000 ms logo
  timer created in `GSTATE_CHECK_SAVE` (`fox_game.c`) then fired in the level and did `gGameState++`: `GSTATE_PLAY`
  (7) became `GSTATE_ENDING` (8), so the credits ran from a bad state (crash `0xc0000005`) or the game went back to
  the title and the split ended. `fox_game.c` now passes `Game_LogoWaitDone`, which adds the 1 only while
  `gGameState == GSTATE_LOGO_WAIT`; the comments in `split.h` and `menu_game.c` are updated. Real play cannot start
  a level in the first second of the logo (a script can). The Campaign split crash in `Background_DrawStarfield`
  noted above may be the same race; it was not re-checked.
- **Test package (dirty zip).** `python -I tools/coop/package.py --config Release --out package-out`: `package: OK
  starship-coop-0186a9099dc7-dirty-windows-x64 (113 files, 18.0 MB)`, `--scan` on the folder OK. Zipped in the old
  zip's layout (its entry order, entries dated 2020-01-01, deflate, `steam_api64.dll` from the old zip):
  `starship-coop-0186a9099dc7-dirty-windows-x64.zip`, 114 entries, 6,183,696 bytes, SHA-256
  `e4c9aadabfbfe512579592c6de2b67afbc7c835975a41c8180a472ca0c792660`; `README.txt` unchanged (5,646 bytes). At the
  mirror root and on the Desktop; the user's extracted folder got the new `Starship.exe` (the game was not
  running). Build id unchanged, so both PCs need the new zip. Not committed.
- **Audit pass (same day).** One owner for `NavEnableGamepad` (`Gui::UpdateGamepadNavigationFlag` plus
  `Gui::SetCoopWindowPadNav`; the window's `sNavHadGamepad` snapshot is gone); default mappings shared through
  `ControlDeck::AddDefaultMappingsForPort` (Init, split screen, reset); the reset message is a constant cleared in
  `Destroy`; the F1 menu tooltip now says "Outside a level this will disable game inputs while the menubar is
  visible."; README gained the title-screen hint. Build and all tests above were run again after these edits.
- **Not checked.** A physical gamepad with the game (none connected at test time); the owner's docked `imgui.ini`
  layout itself (the tests use floating windows, which are also visible); the F1 menu bar's keyboard navigation with
  `gControlNav` 1 while the bar is open; the boot-logo timer fix in real play (only through the scripted driver);
  the full `test_all.py` gate and `test_all_test.py`; Linux. Not committed.

### 2026-12-22, Ship swap mod (`tools/coop/ship_swap.py`)

- **Unit test.** `python -I tools/coop/ship_swap_test.py`: `ship_swap_test: OK (41 checks)`, added to `check.py`
  (step 8f). A made-up `sf64.o2r` (body, wing and damaged-wing lists, skeleton, three limbs, Star Wolf's ship and a
  vertex list) is swapped and the result read back: entries, marker hash, moved vertex references and vertices,
  cleared limb, empty damaged-wing list, the same bytes on a second build, `--remove` twice, and exit 2 for a list
  call, a missing ship, a vertex past 16 bits, a missing archive and no action. The test caught the empty damaged-wing
  list repeating the 8-byte microcode prefix; `empty_display_list` now writes the prefix once.
- **Real archive and game.** The tool ran on the mirror's `build/x64/sf64.o2r` (19 entries, 8 vertex lists moved) and
  read-only on the owner's installed `sf64.o2r` (21 entries, 10 vertex lists moved; the same bytes twice, SHA-256
  `9ca699bee3b2072865308b52e151a2971586f2e3910b4132cbc390f2305c3b23`). The mod was copied to
  `build/x64/Release/mods/ship-swap.o2r` and a drawn windowed Corneria game (1024x768, `SF64_COOP_TEST_NO_DRAW=0`,
  `SF64_COOP_TEST_SPEED=1`, `SF64_COOP_TEST_START_LEVEL=0`, `SF64_COOP_TEST_START_SKIP_INTRO=1`) was started on its own
  run folder; the log showed the archive read and added. Window screenshots (`PrintWindow`) were viewed for no mod
  (normal Arwing) and for `versus-arwing`, `starwolf`, `starwolf-upgraded`, `venom-fighter`, `venom-fighter2`,
  `attacker`, `bill` and `katt`: each ship stood upright, nose forward, at the ship position, and the game did not
  crash. After the `empty_display_list` fix `starwolf` ran again and the window was viewed again.
- **Not checked.** A damaged wing in a level; the title screen; split screen, online co-op and the wingmen; the
  Landmaster, Blue Marine, cockpit view and shadow; the owner's installed game with the mod; Linux; hand-play.
  Nothing committed.

### 2026-12-22, Ship swap mod: your own model (`--model`)

- **Unit test.** `python -I tools/coop/ship_swap_test.py`: `ship_swap_test: OK (89 checks)` (41 before this change).
  New checks: a model archive (one display list, one vertex list, two textures, one light set) and the same model as a
  folder of files give the same mod bytes; the body list has the model's prefix, the marker of `aAwBodyDL`, both
  vertex references moved to `ast_arwing/shipswap_myship_ship_vtx`, texture and light hashes unchanged at their
  offsets, the three model resources copied unchanged; the first vertex lands at `(z+62, x, y)` for the default
  placement and at the `--scale 0.5 --offset 1,2,3` position (colour, flag and texture coordinates kept); a second
  display list needs `--model-dl` (its name in other letter case works) and can use a vertex list from `sf64.o2r`;
  exit 2 with one line for a model without vertices, a texture hash in neither the model nor `sf64.o2r`, a file path
  command, a display list call, a plain file, a missing path, an empty folder, `--ship` with `--model`, a bad `--scale`
  or `--offset`, and `--scale` with `--ship`; no refused run leaves an archive.
- **Real archives.** A model pack made from Katt's ship (`myship/ship_dl`, 7 vertex lists, 5 textures, 13 entries;
  kept in `local/test-shipswap-modelfiles/` during the check and deleted after) ran through the tool with the mirror's
  `build/x64/sf64.o2r`: `23 entries, 7 vertex lists copied and moved, 5 textures or light sets copied, scale 0.95,
  offset (0.0, 3.0, 6.0), limbs hidden: 1, 2, 4, 5, 6, 8, 12, 13`; the 7 moved vertex lists are byte for byte those of
  `--ship katt --scale 0.95 --offset 0,3,6`, and the folder form gave the same archive bytes. The same command on the
  owner's installed `sf64.o2r` (read-only, output to a temp file, deleted) gave 23 entries too.
- **Real game.** The model mod was copied to `build/x64/Release/mods/ship-swap.o2r` and a drawn windowed Corneria game
  (1024x768, `SF64_COOP_TEST_NO_DRAW=0`, `SF64_COOP_TEST_SPEED=1`, `SF64_COOP_TEST_START_LEVEL=0`,
  `SF64_COOP_TEST_START_SKIP_INTRO=1`, own run folder) ran 7 s and was still up at the end; the log showed the archive
  read and added. Two `PrintWindow` screenshots were viewed: Katt's ship (pink body, two spikes) upright at the ship
  position, no crash.
- **Not checked.** A model with a light set or a matrix, or from another modeler than the repackaged game ship; a
  damaged wing in a level; title screen, split screen, online co-op and wingmen; Landmaster, Blue Marine, cockpit
  view and shadow; the owner's installed game with the mod; Linux; hand-play. `check.py` was not run again (only
  step 8f's test file changed, and it passes); its earlier failures (`lockstep_mutants.py --check`, `sp_audit.py
  --check`, and `open_net_server_test.py` find-order with the cached open-net exe in the user profile) were not
  re-checked. Nothing committed.

### 2026-12-22, Ship swap mod: called lists, matrices, `--auto-fit` and `--info`

- **Unit test.** `python -I tools/coop/ship_swap_test.py`: `ship_swap_test: OK (162 checks)` (89 before this change).
  New checks: a model with push/load of a rotation and translate matrix and a pop after it: the matrix command is
  two no-ops, the pop one no-op, the vertex under the matrix and the vertex after the pop get their own moved copies
  (`ast_arwing/shipswap_*_vtx` and `..._vtx_2`) whose bytes equal the formula; a called model list is copied under
  `ast_arwing/shipswap_mycalls_parts_dl` with its marker, the caller's call hash and its vertex hash renamed, the
  push in the called list and the caller's pop are no-ops, the called list's matrix moves only its own vertices, the
  matrix entry is not copied; a called list used twice gives two copied lists and one shared moved vertex list; a
  built-in ship list with a matrix or a call behaves the same. `--auto-fit`: `auto_fit_placement` by width, by
  length and centred, the build output `scale 0.48, offset (0.0, 5.0, 4.5), fitted to the Arwing body`, the moved
  vertices, a flat model refused. `--info` for a model, for `--ship katt`, with `--auto-fit`, and with a missing
  texture or light set listed as MISSING while the build without `--info` exits 2; nothing written, no `mods`
  folder made. Exit 2 with one line for: a branch call, a call to a missing list, a loop, a projection matrix, a
  missing matrix, a pop without a push, a non-matrix entry, a 96-byte matrix, a call to an `sf64.o2r` list under a
  matrix, more than 10 pushes, `--auto-fit` with `--ship` or `--scale`/`--offset`, and `--info` with `--list` or
  alone.
- **Real archives.** A model pack made from Katt's ship with a sub-list call and a 128-byte float matrix
  (`myship/body_dl`, `myship/part_dl`, `myship/part_vtx`, `myship/rot`; kept in `local/test-shipswap-modelfiles/`
  during the check and deleted after) ran through the tool with the mirror's `build/x64/sf64.o2r`: `--info` printed
  20 entries, 2 display lists, 8 vertex lists (150 vertices), box x -50.0..100.0, y -39.0..44.0, z -80.0..70.0,
  placement scale 1, offset (0.0, 0.0, 0.0), 5 textures in `sf64.o2r`, limbs hidden 1, 2, 4, 5, 6, 8, 12, 13, and
  wrote nothing; the same `--info` on the owner's installed `sf64.o2r` (read-only) printed the same lines. With
  `--auto-fit` the build printed `20 entries, 8 vertex lists copied and moved, 0 textures or light sets copied,
  scale 0.64, offset (-16.0, 3.4, 7.7), fitted to the Arwing body`. In that archive the body's call hash and the
  copied list's marker are the CRC-64 of the new list name, its vertex hash the CRC-64 of the new vertex name, the
  matrix command and pop are `0xC0000000` no-ops, the matrix entry is absent, the part vertex list equals
  `moved_vertices` with the matrix, and the body vertex lists equal `moved_vertices` with the identity matrix.
  `--ship katt --info` on the owner's `sf64.o2r` printed 18 entries, 7 vertex lists (118 vertices), placement scale
  0.95, offset (0.0, 3.0, 6.0).
- **Real game.** The auto-fit model mod was copied to `build/x64/Release/mods/ship-swap.o2r` and a drawn windowed
  Corneria game (1024x768, `SF64_COOP_TEST_NO_DRAW=0`, `SF64_COOP_TEST_SPEED=1`, `SF64_COOP_TEST_START_LEVEL=0`,
  `SF64_COOP_TEST_START_SKIP_INTRO=1`, own run folder) ran 20 s; the log shows `ship-swap.o2r` read and added. One
  `PrintWindow` screenshot was viewed: Katt's pink ship at the ship position with the matrix-turned part on its
  back; no crash.
- **Not checked.** Models from other modelers and with light sets; a fixed-point matrix (refused); a damaged wing in
  a level; title screen, split screen, online co-op and wingmen; Landmaster, Blue Marine, cockpit view and shadow;
  the owner's installed game with the mod; Linux; hand-play. `check.py` was not run again (only step 8f's test file
  changed, and it passes); its earlier failures (`lockstep_mutants.py --check`, `sp_audit.py --check`, and
  `open_net_server_test.py` find-order with the cached open-net exe in the user profile) were not re-checked.
  Nothing committed.

### 2026-12-22, Ship swap mod: triangles and `--preview`

- **Unit test.** `python -I tools/coop/ship_swap_test.py`: `ship_swap_test: OK (183 checks)` (162 before this change).
  New checks: `parse_display_list` gives vertex loads with their w0 and the triangles of G_TRI1 (0xBF) and G_TRI2
  (0xB1) with their offsets and slots; `compile_swap` gives the placed triangle and points in ship space (matrix
  pushing z by 10, identity placement: ((100, -60, -40), (-84, 41, 72), (7, -3, 21))); a triangle before its vertex
  load and one past the end of the vertex list are not drawn; `--preview` on a model with a triangle writes a valid
  PNG (signature, chunk CRC-32s, 8-bit RGB, filter 0, length) of 776 x 354 pixels with the model, box, panel,
  background and label colours, and the mod archive too; a model without triangles and `--ship katt --preview` draw
  the model's vertices as dots; `--info --preview` writes the PNG and no mod archive; `--preview` alone or with
  `--list` exits 2 with one line.
- **Real archives.** `--preview` with the mirror's `build/x64/sf64.o2r` for `--ship starwolf`, `--ship katt` and a
  model pack made from Katt's ship with a sub-list, a matrix and triangle commands (built in
  `local/test-shipswap-preview/` during the check and deleted after) with `--auto-fit`: three PNGs were viewed. Each
  has the side view on the left (z right, y up) and the top view on the right (z right, x down) at one scale, the
  Arwing body box as a green rectangle and the placed model as a filled blue shape; the Wolfen's wings reach the box
  width in the top view, and the sub-list model's matrix-turned part tilts out above and below the box as expected.
  `--ship katt --preview` read-only on the owner's installed `sf64.o2r` gave 18 entries and a 776 x 354 PNG (model
  and box pixel counts read from the image).
- **Not checked.** No game run was done for this change (the preview and the triangle reading were checked on
  files and pictures only); `G_TRI1_OTR` (0x26) models; anything visual in the game with a new mod. `check.py` was
  not run again (only step 8f's test file changed, and it passes); its earlier failures
  (`lockstep_mutants.py --check`, `sp_audit.py --check`, and `open_net_server_test.py` find-order with the cached
  open-net exe in the user profile) were not re-checked. Nothing committed.

### 2026-12-22, Ship swap mod: XML display lists and vertex lists (file-path resources)

- **Unit test.** `python -I tools/coop/ship_swap_test.py`: `ship_swap_test: OK (224 checks)` (183 before this change).
  New checks: an XML model (`<DisplayList Version="0">` main list with `Matrix Path=`, `LoadVertices Path=
  Count= VertexBufferIndex= VertexOffset=`, `Triangle1`, `CallDisplayList Path=`, two `SetTextureImage Path=` and an
  `EndDisplayList`; a parts list with a `__OTR__`-prefixed `LoadVertices` and `Triangles2`; an XML `<Vertex>` list; a
  binary matrix; a texture in the model and a texture path naming an sf64.o2r entry): the pick-one error names both
  lists; the build writes the body and the copied sub-list as XML text with the matrix element gone, the vertex and
  call paths renamed to the moved binary vertex list and the copied list, the texture paths unchanged and the model
  texture copied; the sub-list gets an `EndDisplayList` and its vertex path is resolved through `__OTR__`; the moved
  vertex holds the matrix, vertex offset and colour values; `--info` lists 1 vertex list (3 vertices) and both
  textures as copied / in sf64.o2r; `--preview` writes a valid PNG with model and box pixels. A binary list calling
  an XML list whose vertex list is XML text: hash call renamed, sub list XML with renamed path and end, moved vertex.
  Exit 2 with one line for: `JumpToDisplayList`, a call / vertex list / matrix / texture path found in neither, a
  `Version="1"` list, a DisplayList entry where a vertex list belongs, a segmented address (`>0x...`); an XML texture
  path found in neither is MISSING under `--info`; an XML vertex colour past 255 is refused.
- **Real archives.** An XML test model (pyramid of 5 vertices and 6 triangles, an XML sub-list at `VertexOffset` 1, a
  binary matrix by path, the texture path `ast_arwing/aArwingLifeIconTex`, built in the system temp folder during
  the check and deleted after) on the mirror's `build/x64/sf64.o2r`: `--info` printed 13 entries, 2 display lists, 1
  vertex list (5 vertices), box x -40.0..40.0, y -12.0..38.0, z -40.0..40.0, placement scale 1, offset (0.0, 0.0,
  0.0), `texture ast_arwing/aArwingLifeIconTex: in sf64.o2r`, limbs hidden 1, 2, 4, 5, 6, 8, 12, 13; `--auto-fit`
  printed 13 entries, scale 1.2, offset (0.0, -10.6, 4.5), 0 textures copied. The mod's `ast_arwing/aAwBodyDL` is
  XML text (starts `<DisplayList Version="0"`, no Matrix element, renamed vertex and call paths), the copied sub
  list is XML text with `EndDisplayList`, the moved vertex list is binary `OVTX`, and the `--preview` PNG (776 x 354)
  was viewed: the pyramid sits inside the Arwing body box.
- **Real game.** The auto-fit XML mod was copied to `build/x64/Release/mods/ship-swap.o2r` and a drawn windowed
  Corneria game (1024x768, `SF64_COOP_TEST_NO_DRAW=0`, `SF64_COOP_TEST_SPEED=1`, `SF64_COOP_TEST_START_LEVEL=0`,
  `SF64_COOP_TEST_START_SKIP_INTRO=1`, own run folder) ran 42 s and was still up at capture; the log shows
  `ship-swap.o2r` read and added and has no error or warning line. Screenshots (`PrintWindow`) were viewed: at 14 s
  the player's ship at the bottom of the screen is the textured pyramid (Arwing life-icon texture on its faces, no
  Arwing wings or guns); at 30 s and 42 s the ship was not in view.
- **Not checked.** Other modelers' XML exports with elements the tool does not act on (they are copied as they are);
  XML light commands; a damaged wing in a level; title screen, split screen, online co-op and wingmen; Landmaster,
  Blue Marine, cockpit view and shadow; the owner's installed game with the mod; Linux; hand-play. `check.py` was
  not run again (only step 8f's test file changed, and it passes); its earlier failures (`lockstep_mutants.py
  --check`, `sp_audit.py --check`, and `open_net_server_test.py` find-order with the cached open-net exe in the user
  profile) were not re-checked. Nothing committed.

### 2026-12-22, Ship swap mod: OBJ/glTF files with PNG textures, XML elements, other slots

- **Unit test.** `python -I tools/coop/ship_swap_test.py`: `ship_swap_test: OK (344 checks)` (224 before this change).
  New checks: slots on a made-up archive with Bill's and Katt's ships, the Landmaster and its cannon and the Blue
  Marine's body and four parts: the model's list takes the slot's body entry (both wingmen entries get a copy and each
  marker names its own entry), the slot's other lists are emptied to a marker and an end, the Arwing entries are not
  touched, vertices stay in the slot's own space, `--auto-fit` fits the slot's box, `--info` prints `limbs hidden:
  none`, `--ship` with another slot and `--slot nope` exit 2 and a slot target missing from the archive exits 2; PNG
  reading (the five filters, grey, RGB, grey and alpha, palette with tRNS, 16-bit RGBA and grey, non-PNG, no header,
  interlaced, bad filter, no PLTE, 4-bit), `png_texture` (OTEX version 1 fields, RGBA32 pixels at 0x5C, odd sizes
  refused), `texture_setup` (8x4 and the 1024x1024 load-block clamp) and `mesh_model` without triangles; an OBJ file
  with MTL (Kd colour, map_Kd PNG) and vt (v flipped): 6 triangles, 8 vertices, body 224 bytes, one texture reference
  and the OTEX header and pixels, first vertex `(12, -25, 0)` and `--auto-fit` giving `scale 1.33, offset (0.0,
  -28.25, 4.5)`; a missing face, a bad vertex line, a non-PNG texture, a texture not next to the OBJ and an unknown
  file each exit 2; a `.gltf` with external `.bin` and PNG and the same as a `.glb` with the PNG in the binary give
  the same mod bytes (5 vertices, 4 triangles, first vertex `(62, 0, 0)`, vertex 3 `(162, 0, 0)` with s,t 64,64, the
  texture pixels); a bad JSON, a non-PNG picture, a bad `.glb` and a missing buffer each exit 2; XML elements:
  `LoadTextureBlock Path=` copies its texture, `LightColor N="2" Col="0x00FFFFFF"`, `PipeSync` and an unknown
  `Bogus` element stay in the body in order, the run prints the unknown-element note and the unused-entry note
  (`xn/spare`), `--info` lists the texture as copied; `LightColor` N=0, N=9, a non-numeric Col and `CullDisplayList`
  each exit 2.
- **Real archives.** On the mirror's `build/x64/sf64.o2r` (test assets in the system temp folder, deleted after):
  `--model ship.obj --auto-fit` (and the `.gltf` and `.glb` of the same model) wrote 13 entries, 1 vertex list
  copied and moved, 1 textures or light sets copied, scale 1.2, offset (0.0, -31.0, -7.5), body 224 bytes, 6
  triangles. `--slot landmaster --auto-fit` wrote 4 entries, scale 1.3, offset (0.0, -10.0, -12.5); `--slot
  bluemarine --auto-fit` 7 entries, scale 0.475, offset (0.0, -16.25, -13.25); `--slot wingmen --auto-fit` 4 entries,
  scale 1.57, offset (0.0, -47.1, -17.2), and a display-list parse showed both wingman markers name their own entry.
  Entries read back: the Landmaster cannon and the four Blue Marine part lists are marker plus end only.
- **Real game.** Drawn windowed runs (1024x768, `SF64_COOP_TEST_NO_DRAW=0`, `SF64_COOP_TEST_SPEED=1`,
  `SF64_COOP_TEST_START_SKIP_INTRO=1`, own run folder, the mod in `build/x64/Release/mods/ship-swap.o2r` because the
  game's mods folder is next to `Starship.exe` on Windows). Each run was alive at the end, its log had 6 lines with
  the mod archive read and added and no error or warning line. Screenshots (`PrintWindow`) were viewed: Corneria
  (level 0) with the OBJ mod: the player's ship is the textured pyramid (checker texture at 10 s; at 16 s and 22 s
  the pyramid fills the top right as the camera comes close), no Arwing wings or guns; Macbeth (level 11) with the
  Landmaster mod: the textured pyramid in place of the Landmaster, cannon gone, red hit flash at 16 s; Aquas (level
  13) with the Blue Marine mod: the textured pyramid in place of the Blue Marine, fins gone; title screen (no start
  level) at 8 s: the STARFOX logo, no ship; Corneria with `SF64_COOP_LOCKSTEP_ITEM=60:0:0:1` and
  `SF64_COOP_LOCKSTEP_REPORT=<temp file>`: the pyramid is drawn at 12 s after the wings are broken; Katina (level
  16) with the wingmen mod: Bill's radio message shows at 20-22 s, the player's Arwing draws as before, Bill's ship
  was not in view in the 14, 22, 26, 30, 36 and 44 s pictures.
- **Not checked.** The wingmen slot drawn in the game (Bill's ship did not come into view); the glTF and GLB files in
  a game run (only the OBJ file was run; the three share the mesh and PNG code); split screen, online co-op, cockpit
  view and shadow; the owner's installed game with the mod; Linux; hand-play. `check.py` was not run again (only
  step 8f's test file changed, and it passes); its earlier failures (`lockstep_mutants.py --check`, `sp_audit.py
  --check`, and `open_net_server_test.py` find-order with the cached open-net exe in the user profile) were not
  re-checked. Nothing committed.

### 2026-12-22, Ship swap mod: enemy ship and boss slots

- **Unit test.** `python -I tools/coop/ship_swap_test.py` (mirror): `ship_swap_test: OK (517 checks)` (344 before this
  change). New checks on a made-up archive for the 12 slots (enemy ships `venom-fighter`, `venom-fighter2`,
  `venom-fighter3`, `attacker`, `attacker2`, `attacker3`, `starwolf`, `starwolf-upgraded`; bosses `boss-crusher`,
  `boss-katina-base`, `boss-fortuna-base`, `boss-bolse-base`): the mod archive holds the slot's body entry with its
  marker, the slot's emptied lists are a marker and an end only (nothing else), the vertices stay in the slot's own
  coordinates (no Arwing pose), `--auto-fit` fits the slot's box and moves the vertices to that scale and offset,
  `--list` prints each slot and its display list, `--info` prints the title and the entry count (5, or 6 with an
  emptied list); a body list missing from the archive exits 2 with `aVenomFighter1DL is not in this sf64.o2r`;
  `--ship starwolf --slot starwolf` exits 2 with `--ship is for the Arwing slot`; no refused run leaves an archive.
- **Real archive.** On the mirror's `build/x64/sf64.o2r` (15898 entries), in an isolated temp folder, `--model
  pyramid.obj --auto-fit` for each of the 12 slots: all 12 OK (0 failures). Each mod archive had the slot's body
  entry (marker naming the entry, 6 triangles, end), the model's vertex list under the slot's `shipswap_` prefix
  (5 vertices at the fit scale and offset), the model's texture, and each emptied list as marker and end only
  (Katina `aKaFLBaseDestroyedDL`, Fortuna `aFoBaseDL1`, Bolse `D_BO_600BF30`); `--info` gave the entry count and
  placement line for each slot.
- **Real game.** Drawn runs (1024x768, `SF64_COOP_TEST_NO_DRAW=0`, `SF64_COOP_TEST_SPEED=1`,
  `SF64_COOP_TEST_START_SKIP_INTRO=1`, own run folder, the mod in `build/x64/Release/mods/ship-swap.o2r` because the
  game's mods folder is next to `Starship.exe` on Windows, removed after each run; the log read and added the mod,
  no error line). Where the scripted pilot was needed (`SF64_COOP_LOCKSTEP_PILOT=1`), the run folder's
  `starship.cfg.json` had `gOpenMenuBar=1`, `gCoopDebugPlayerCount=2` and `gInvincible=1`, because the pilot does
  not fly in a single-player level without a second player; the lockstep report then read `start` and the pilot
  log had lines (Area 6 reached the Gorgon, `boss id=302` at frame 6420; Fortuna logged `boss 0 id=308` at frame
  2220). Checker model: a pyramid OBJ with an MTL and a 32x32 PNG of magenta and green squares, built with
  `--model checker.obj --auto-fit`. Screenshots (`PrintWindow`) viewed: `venom-fighter`, Corneria (level 0), 16 s
  and 21 s: checker pyramids in formation where the Venom Fighters were; `attacker`, Meteo (level 1), 14.5 s:
  checker pyramid right of the green target box; `attacker2`, Meteo, 19.6 s: many checker pyramids around the
  player; `attacker3`, Meteo, pilot on, 105 s: a large checker pyramid in the centre and two more beside it;
  `venom-fighter2`, Venom 1 (level 6), 32 s (after the team intro at about 24 s): checker pyramids over the
  tunnels; `venom-fighter3`, Area 6 (level 3), pilot on, 106 s: the Venom Fighter 3 formation around the planet
  drawn as checkered pyramids (dark purple and green in the level's light; close views show the checker squares),
  also at 100 s, 118 s and 142 s, while the brown diamond-patterned ships stay as they are; `starwolf`, Fortuna
  (level 14), pilot on, 100 s: three checker pyramids in formation (with Wolf's radio line), 105 s: a checker
  pyramid right of the centre; `starwolf-upgraded`, Venom 2 (level 19), pilot on, 8 to 14 s: four checker pyramids
  with engine glows where Star Wolf's upgraded ships are; `boss-crusher`, Meteo, pilot on, 128.7 to 132.7 s (boss
  intro line): a giant red and green checker pyramid in the background in place of the Meteo Crusher;
  `boss-katina-base`, Katina (level 16), pilot on, 10 to 20 s: a large brown angular shape at the top, 29 to 34 s:
  giant green and magenta checker faces fill the view as the camera passes the pyramid; `boss-fortuna-base`,
  Fortuna, pilot on, 17 to 29 s: giant purple and green checker faces around the player where the base is drawn
  from the start of the level; `boss-bolse-base`, Bolse (level 17), pilot on, 8.7 s: a giant red checker surface at
  the top right, 10.1 s: large red and green checkered faces at the left.
- **Not checked.** The emptied lists in a drawn game (the Katina base after it is destroyed, the Fortuna base core
  list, the Bolse pieces); the Katina scenery entry `OBJ_SCENERY_KA_FLBASE` in other views; skeleton bosses (no
  slot: Granga, Attack Carrier, Shogun, Bacoon, Sarumarine, Mechbeth, Goras, Spyborg, Gorgon, Vulcain, Saucerer,
  Golemech, Andross); other levels and camera views; split screen, online co-op, cockpit view and shadow; the
  owner's installed game with the mod; Linux; hand play. `check.py` was not run again (only step 8f's test file
  changed, and it passes); its earlier failures (`lockstep_mutants.py --check`, `sp_audit.py --check`, and
  `open_net_server_test.py` find-order with the cached open-net exe in the user profile) were not re-checked.
  Nothing committed.

## Synced lobby ship picker: the game's own ships (2026-12-22)

### 2026-12-22, Model table, protocol 26, menu, lobby and saving

- **Model table and protocol.** `src/port/coop/game/ship_model.h/.c` holds the 9 game ships (0 Arwing, 1 Wolfen, 2
  Upgraded Wolfen, 3 Venom Fighter 1, 4 Venom Fighter 2, 5 Attacker 1, 6 Bill's ship, 7 Katt's ship, 8 Versus
  Arwing) with name, asset, scale and offset, matching `SHIPS` in `tools/coop/ship_swap.py`. Protocol version 26 adds
  a u8 ship model to `SESSION_SHIP` 0x001C: 10-byte client choice, 36-byte host list (`COOP_SESSION_SHIP_ONE_SIZE`,
  `COOP_SESSION_SHIP_LIST_SIZE`). Display only; not in the state hash or lockstep.
- **Sim session test.** `coop_session_test sim` (step 2 build; session code unchanged after it): exit 0. The `ships`
  script covers the 10-byte and 36-byte payloads, host and client holding, one-shot sends, the join list with a model
  only, leave reset to the Arwing, bad model ids and bad sizes ending the peer, the host taking only local seat 0,
  and a client taking other seats' models from the host list while keeping its own pick.
- **Sim menu and markup tests.** `coop_menu_test sim`: `PASS: 57 scenarios`, adding `ship_models`, `ship_model_menu`,
  `ship_model_saved`, `ship_model_lobby` and `lobby_extras` checks (`SHIP: ARWING` row before `SHIP COLOR:`, the
  9-model cycle, player-line model names and short codes, `P1 CHANGED SHIP TO WOLFEN`). `coop_lobby_rml_test`: PASS
  (row class `ship-model`, not `ship`; `SHIP: WOLFEN`; `LEFT RIGHT CHANGE SHIP  A NEXT` controls; layout inside
  320 x 240).
- **Saving in the real window.** `menu_test.py --game --only game_profiles_presets --no-build` (12.1 s, Release):
  1/1 scenarios passed. It picks `ship-model-3` (Venom Fighter 1), checks `gCoopShip1` ends in `,3`, saves and
  restores the model in a profile across a restart (`gCoopShip1 == "8,9,17,34,51,68,85,102,3"`), and the
  `profiles-old` game loads an old 8-value `gCoopShip1` and an old profile line as the Arwing.
- **Not checked.** Visuals were not viewed on screen (row, combos, note text); the split-screen `ship-model2` combo
  was not driven in the real window (the sim covers seat 2); an old account profile was not loaded (account profiles
  carry no model field). `check.py` was not run for these docs-only step 7 changes; its earlier failures
  (`lockstep_mutants.py --check`, `sp_audit.py --check`, and `open_net_server_test.py` find-order) were not
  re-checked. Nothing committed.

### 2026-12-22, Drawing a chosen ship in a level (`game_ship_model`)

- **Drawing.** `src/engine/fox_display.c`: `Display_ArwingWingsFor(player, arwing)` draws the chosen ship's display
  list at the table's scale and offset in player ship space and skips the Arwing skeleton, wings, guns, face, canopy
  and ship paint; the outer damage display list stays so the hit flash covers it; shadow, engine glow, contrails and
  lasers are unchanged; `Display_ArwingWings` (title, map, ending, team Arwings) keeps the plain upstream Arwing.
  `CoopView_BeginDraw` resets the frame marks; the view trace adds `models=<player>:<model>,...`.
- **Real game.** `menu_test.py --game --only game_ship_model --no-build` (51.6 s, Release, two games with drawing on):
  1/1 scenarios passed. Four rounds with host/client models (1,7), (2,3), (4,5) and (6,8): all ids 1 to 8 were drawn
  in both view traces in place of the Arwing, no `ships=` line carried a color with a model, and the hashes stayed
  equal on 1790, 1740, 1719 and 1738 frames. Round 1 also picked Gold for the host with Wolfen 1 and used
  `SF64_COOP_VIEW_POKE=1690:0:hit:1@0`: the hit flash covered the Wolfen with no ship color drawn over it (the
  earlier two-game round showed 16 hit-flash frames and shields 255 -> 253).
- **Not checked.** The ships and their placement (scale and offset) were not checked by eye; hit flash over a model
  is checked by trace and shields only; team Arwings and wingmen with a chosen model, split screen, two PCs, Linux
  and hand-play remain open. Nothing committed.

### 2026-12-22, Follow-ups: previews, damage cues, seat 2, window text and all ships on screen

- **Previews (follow-up 4).** `ship_model.c` holds a 13 x 9 top-view picture of each model 1 to 8 (from the placed
  triangles in `tools/coop/ship_swap.py`, top view, lit from the upper left, four hull shades in the ship's own
  colors) and `CoopShipModelPreview_Rgb(model, x, y, rgb)`. Title lobby (`lobby_rml.cpp`): one 36 px picture row -
  a non-Arwing model is drawn in the ship-model row (`ship-model preview`, 4 x 4 px blocks, 52 x 36, inline RGB per
  cell) and the ship color row becomes `compact` (8 px, plain); the Arwing keeps the painted Arwing picture in the
  tall ship-color row and a plain model row. Co-op window: `DrawShipModelPreview`/`DrawPlayerShipPreview` draw the
  same picture (2 px cells) beside every Team preview line; the Arwing keeps the painted color picture.
- **Damage cues (follow-up 2).** `CoopShipModel_DamageCue(flashEnabled, leftTimer, rightTimer, leftBroken,
  rightBroken, rgba[4])`: with the flash on, an odd wing timer at or below 1000 gives red (255,0,0,255), an odd
  timer above 1000 gives blue (32,32,255,255) (repair), red wins; with no flash a broken wing gives a steady dark
  red (176,48,48,255); otherwise no tint. The model branch of `Display_ArwingWingsFor` applies `SETUPDL_34` +
  `gDPSetPrimColor` with the cue before the model display list; the Arwing wing limb override calls the same helper
  (one wing's timer, 0 for the other), so the red/blue/1000 rule has one owner.
- **Seat 2 and window text (follow-ups 8, 7).** Title lobby: `COOP_LOBBY_ROW_SHIP_MODEL2` (`P2 SHIP: <NAME>`) after
  the seat 0 row (`P1 SHIP: <NAME>` in a split pair, else `SHIP: <NAME>`) when `showChoices2`; cycling calls
  `CoopMenu_SetSeatShipModel(menu, 1, model)`; `#content.pair` keeps the 10 px player lines, sets rules and message
  line-height 8 px and zeroes the bottom margins on `#players`, `#rules` and `#rows`, so 8 rows and 10 px player
  pictures fit. `View_Player` adds ` - <ModelName>` after the ship color for a non-Arwing model (the Rml lobby uses
  the short code `WLF`/`VF2`/... when the line is too wide); `DrawTeamPreview` puts ` - <ModelName>` at the end of
  each line; `ship-mod-note` in `DrawShipScheme` and `account-model-note` in `DrawAccount` name the local-mod rule
  and the account rule.
- **Sim and markup tests.** `coop_menu_test sim`: `PASS: 57 scenarios` (`ship_models` checks each picture: filled
  cells, a bright and a dark hull cell, eight different pictures, and every damage-cue case; `ship_model_lobby`
  covers a split pair: P1/P2 rows, independent cycling, P2 row order). `coop_lobby_rml_test`: PASS (model 1 picture
  markup of 117 pixels with the API's hull colors, switching to model 4 replacing the picture pixels, classes
  `ship-model preview` / `compact`, Arwing fallback, P1/P2 rows, a mouse click on the P2 ship row calling the row
  action, `pair` content class, and the 8-row pair layout with four players, three rules lines, two message lines
  and a 10 x 10 player picture not clipped inside 320 x 240; the per-model filled, bright/dark and uniqueness checks
  are in `coop_menu_test sim`). `tools/coop/menutest/CMakeLists.txt` now gives `coop_lobby_rml_test` `ship_model.c`.
- **Real-game runs (Release, drawing on).** `menu_test.py --game --only game_ship_model --no-build` (40.0 s, after
  the audit fixes): 1/1, four two-game rounds (host/client models (1,7), (2,3), (4,5), (6,8)), equal hashes on 1795,
  1722, 1722 and 1706 frames; the player line and team preview name the model (`- Wolfen`, `P1 Fox - Gold - Wolfen`),
  the Arwing line
  stays short, `ship-mod-note` shows. `game_profiles_presets`: 1/1 (`ship-mod-note`, team preview
  `P1 Fox - Standard - Venom Fighter 1`, player1 line names the model). `game_account` checks `account-model-note`.
- **Ships on screen (follow-up 1, not a scripted scenario).** Eight solo host Corneria runs, windowed Release at
  1024 x 768 with drawing on (`SF64_COOP_TEST_NO_DRAW=0`, `SF64_COOP_TEST_SPEED=1`, `gCoopShip1` =
  `0,0,0,0,0,0,0,0,<id>` for ids 1 to 8), Co-op window closed after the level started; each view trace showed
  `models=0:<id>` and a `PrintWindow` picture was taken at two times and viewed. Every ship was drawn in place of
  the Arwing at the player's spot, in level flight and at a similar size to the Arwing in a model 0 reference run;
  no placement change was needed. Model 3 (Venom Fighter 1) shows as a thin flat wing from behind, which fits its
  flat arrowhead picture. A windowed host-and-client lobby (host Gold Wolfen, client Azure Venom Fighter 2) was
  also viewed: the Rml lobby shows the ship picture in the `SHIP:` row and a compact `SHIP COLOR:` row, the lines
  `P1 YOU HOST: FOX - WLF - GLD READY` and `P2: NONE-VF2-AZR-32MS NOT READY`; the Co-op window shows Team preview
  pictures with `P1 Fox - Gold - Wolfen` and `P2 no character - Azure - Venom Fighter 2`, `ship-model-note`,
  `ship-mod-note`; the client window shows the same for its seat.
- **Audit pass fixes.** The split-pair lobby no longer clips a 10 x 10 player picture (10 px player lines kept; 8 px
  taken from block gaps and the rules and message line heights); the Arwing wing limb flash calls
  `CoopShipModel_DamageCue` (one owner of the red/blue/1000 rule); the "Rear-view" comment in `ship_model.c` and the
  tools README claim about per-model checks in `coop_lobby_rml_test` were corrected. After these edits:
  `coop_lobby_rml_test` PASS, `coop_menu_test sim` PASS 57 scenarios, `game_ship_model` 1/1 (40.0 s, equal hashes on
  1795, 1722, 1722 and 1706 frames).
- **Not checked.** Damage tints (red, blue, broken) were not viewed on screen (unit table and `flash=` trace only);
  the split-pair `P2 SHIP` row and `pair` layout were not viewed in a live window (headless layout test only); the
  account note was not viewed on screen (text check only); team Arwings or wingmen with a chosen model, the
  split-screen `ship-model2` combo in the real window, two PCs, Linux and hand-play remain open. `check.py` was not
  re-run; its pre-existing failures (`lockstep_mutants.py --check`, `sp_audit.py --check`,
  `open_net_server_test.py` find-order) were not re-checked. Nothing committed.

## 2026-12-23: join a Steam game by the host's Steam name

- **What changed.** The Steam tab's join field is **Host's Steam name** (`steam-host-name`) with the button **Join
  with Steam name** (`join-steam`); a 17-digit Steam ID in the same field still joins directly. A name searches
  Steam's public lobby list for a lobby whose `hostname` data matches (a Steam host lobby carries `starship=coop` and
  `hostname=<host Steam name>`); the list is asked for again every 500 ms for 5 s while no lobby matches. A second
  Join click with another name restarts the search with that name; a host lobby, or a friend's join request, ends a
  lookup; Open Net public-room lobbies carry `starship=opennet`, so a join by name does not pick them.
- **Checks run.**
  - `coop_menu_test sim`: PASS 58 scenarios (new `steam_find`; `steam_bad_input` covers the Steam name rules).
  - `menu_test.py --only game_steam --no-build` against the rebuilt Release game: 1/1 passed (2.0 s): the renamed
    field and button, an empty name and spaces only refused, a name and a 17-digit ID report the missing Steam
    library.
  - Real Steam (this PC, Steam running and logged in, SDK 1.65 `steam_api64.dll`, app 480):
    `coop_steam_test.exe find --library <dll>` printed `lobby: OK <id>` then `find: OK owner <17-digit id> name
    <name> lobby <id>` with the lobby ID equal to the host's; with `--name` in other case and with spaces around the
    name it found the lobby and reported the host name as Steam stores it; `--name NobodyHere` printed `find: ERROR
    no Steam game was found under the host name NobodyHere. Check the name, and that the host clicked Host on
    Steam` after 5 s. The first version gave up at once: Steam's list held 0 matching lobbies right after the lobby
    was made and 1 after a 3 s wait; the retry every 500 ms for 5 s fixed that (the find then passed with no wait).
  - After the audit fixes: `coop_menu_test sim` PASS 58 scenarios (`steam_find` also clicks a corrected name while a
    lookup is pending); `coop_steam_test find --library <dll>` (now giving a wrong name `NobodyHere` first and the
    right name 600 ms later) printed `find: OK owner <id> name <name> lobby <id>`: the search restarted with the
    right name and joined the lobby. `game_steam` was not re-run after these backend edits (it passed just before
    them; the edits are not in the window path).
- **Not checked.** Two real Steam accounts on two PCs; a successful join by name in the real window on this PC (real
  Steam was driven through `coop_steam_test find`, and the window through `game_steam` without a Steam library);
  a real-Steam window session joined by name; the Steam friends list and Invite friends with the public lobby on
  real Steam; Linux. `check.py` was not re-run; its pre-existing failures (`lockstep_mutants.py --check`,
  `sp_audit.py --check`, `open_net_server_test.py` find-order) were not re-checked. Nothing committed.

## 2026-12-23: Steam tab Public games list

- **What changed.** The Steam tab has a **Public games** section below the Steam join controls: **Refresh public
  games** (`steam-refresh-games`), a result line (`steam-public-games-result` or `steam-public-games-none`) and one
  line per open game (`steam-public-game-<i>`: `<host> - n/m players - <version>`, plus ` - Open Net room` for an
  Open Net public room) with a **Join** button (`steam-public-game-join-<i>`). The list holds open Steam Co-op lobbies
  (`starship=coop`) and Open Net public rooms published on Steam (`starship=opennet`), from one unfiltered Steam lobby
  search; full lobbies and Open Net lobbies without a server or room are left out. Join joins a Steam Co-op lobby over
  Steam by its host ID or an Open Net room on its server, port and room. `CoopMenuSteam_OpenNetPresence` now also
  sets `hostname`, `players` (`n/4`) and `version` on the Open Net lobby.
- **Checks run.**
  - Release build of `Starship`, `coop_menu_test`, `coop_steam_test` and `coop_lobby_rml_test`: built; only the
    pre-existing `Roster_Holder` warning in `menu.c`.
  - `coop_menu_test sim`: PASS 59 scenarios (new `steam_public_games`: list on its way over idle ticks, both row
    kinds in the view, Join on each row, own Steam ID refused, rows without host ID or server, failed list with and
    without a reason, empty list, build without the list, no request with a session open). `coop_lobby_rml_test`:
    PASS.
  - `menu_test.py --only game_steam --no-build` against the rebuilt Release game: 1/1 passed (2.1 s): the Public
    games section shows Refresh public games and its hint line, Refresh with no Steam library reports the missing
    library in `steam-public-games-result`, status stays "Not in a session.".
  - Real Steam (this PC, Steam running and logged in, SDK 1.65 `steam_api64.dll`, app 480): `coop_steam_test.exe
    list --library <dll>` printed `lobby: OK <id>`, `list: OK coop lobby <id> host MiruSenpai players 2/4 version
    list-test`, `list: OK opennet lobby <id> room 123456789 on open.example.com:36100 host MiruSenpai`, `list: OK
    full lobby left out` (twice in a row). The first run found the lobby with `players` `2/4` and an empty `version`:
    Steam's list carries the lobby a moment before its data; `List_Find` now asks again until the entry has every
    value the phase checks. `coop_steam_test find --library <dll>` also passed: `find: OK owner <id> name MiruSenpai
    lobby <id>`.
  - After the audit fixes: the Steam backend drops a pending or unused list when a host lobby becomes ready, a join
    starts, the lobby closes or a join by name starts (`Flat_ListReset`); `CoopMenuSteam_OpenNetPresence` sets the
    Open Net lobby data keys until every one took (a key Steam refused is tried again on the next tick).
    `coop_menu_test sim`: PASS 59 scenarios (`steam_public_games` also checks a list dropped by an opening session
    and a fresh list after it); `coop_lobby_rml_test`: PASS; `menu_test.py --only game_steam`: 1/1 passed (2.1 s);
    `coop_steam_test list --library <dll>` printed the three `list: OK` lines and `list: OK full lobby left out`.
- **Not checked.** Two real Steam accounts on two PCs; the list in the real window with a real Steam library (real
  Steam was driven through `coop_steam_test list`; the window through `game_steam` without a library); live updates
  of player counts and versions between searches (not implemented: Steam would need `RequestLobbyData` and
  `LobbyDataUpdate_t`); Linux. `check.py` was not re-run; its pre-existing failures (`lockstep_mutants.py --check`,
  `sp_audit.py --check`, `open_net_server_test.py` find-order) were not re-checked. Nothing committed.

## 2026-12-23: Steam Public games privacy, moderation and live updates

- **What changed.** Follow-ups 2, 5 and 3 after the Public games list. `CoopSteamFlat_ListLobbies` runs two filtered
  Steam lobby searches (`starship=coop`, then `starship=opennet` while fewer than 16 entries);
  `CoopSteamFlat_ListWatch` keeps the handed-out list live (`RequestLobbyData` every 2.5 s, `LobbyDataUpdate_t`
  removes full or closed lobbies and updates changed rows, `PersonaStateChange_t` re-checks names);
  `CoopSteamLobbyInfo.nameMismatch` and the row suffix " - lobby name differs from Steam name";
  `CoopSteamFlat_LobbyCreate(..., friendsOnly, ...)` makes a friends-only lobby (no `starship` marker);
  `FindByName` skips a lobby whose owner's known name differs. The Steam tab has a **Friends only** checkbox
  (`steam-friends-only`, `gCoopSteamFriendsOnly`), a **Block** button per public game row
  (`steam-public-game-block-<i>`), a **Blocked players** list with **Unblock** (`steam-blocked-<i>`,
  `steam-blocked-unblock-<i>`, `gCoopSteamBlocked`), a background refresh every 6 s (`CoopMenu_PublicGamesShown`),
  "Refreshing public games..." while rows stay during a refresh, and the watch poll in `CoopMenu_Tick`. Joins to a
  blocked Steam ID are refused in join by name or ID, public game rows and the friends list. After the audit: a
  public lobby's host publishes `hostid` = its own Steam ID and `Flat_LobbyOwner` falls back to it when Steam's
  `GetLobbyOwner` is 0 (Steam's docs: `GetLobbyOwner` returns nil for a lobby the player is not a member of, the
  normal case for a listed lobby); a `LobbyMatchList_t` callback that twins a list answer already taken from the API
  call result is skipped; a failed Open Net pass keeps the Steam Co-op entries; `RequestUserInformation` is asked
  once per owner; `Menu_HideBlockedGames` reuses `Menu_SetPublicGames`.
- **Checks run.**
  - Release build of `Starship`, `coop_menu_test`, `coop_steam_test`, `coop_lobby_rml_test`: built (only the
    pre-existing `Roster_Holder` warning in `menu.c`).
  - `coop_menu_test sim`: PASS 60 scenarios (new `steam_list_privacy`: first show loads once, no refresh before 6 s,
    background refresh keeps rows while looking and replaces them when the answer is in, watch tick and change,
    watch error keeps the list, block list bad ID / hide at once / refresh / watch / refused Steam ID join / refused
    friend join / full at 16 / unblock, friends-only flag reaches `steamHost`); `coop_lobby_rml_test`: PASS.
  - Real Steam (this PC, Steam running and logged in, SDK 1.65 `steam_api64.dll`, app 480): `coop_steam_test.exe
    list --library <dll>` printed `lobby: OK <id>`, `list: OK coop lobby <id> host MiruSenpai players 2/4 version
    list-test`, `list: OK live update players 3/4 version list-test-2`, `list: OK opennet lobby <id> room 123456789
    on open.example.com:36100 host MiruSenpai`, `list: OK full lobby left out by watch`, `list: OK friends-only lobby
    <id>`, `list: OK friends-only lobby left out`. Run again after the audit fixes: same seven lines, exit 0.
  - `coop_steam_test list` was run about 45 times this day; most runs passed. Repeated runs met Steam-side limits of
    the one-account test: after a few runs in a few minutes `CreateLobby` was refused ("Steam could not create a
    lobby") or got no answer in 10 s ("Steam has not answered about the lobby yet") until a few minutes passed;
    twice the host's `players` `4/4` change did not show in the guest's reads for 15 s ("the watch did not drop
    the full lobby"). In every passing run the changed or removed row came from Steam's pushed
    `LobbyDataUpdate_t` (no `RequestLobbyData` ask was needed); in the failing runs the asks got answers with the
    old `2/4` data.
  - `menu_test.py --only game_steam --no-build` against the rebuilt Release game: 1/1 passed: Friends only saves
    `gCoopSteamFriendsOnly`, the seeded blocked rows show and Unblock saves the rest of `gCoopSteamBlocked`; Public
    games and Open Net checks as before.
- **Not checked.** Two real Steam accounts on two PCs (friends-only join from a friends list or invite, a blocked
  host on the other PC, a name-spoofed lobby from a non-friend account); the watch on another account's lobby
  (the one-account test gets pushed updates, so the 2.5 s `RequestLobbyData` ask was never the source of a change);
  reading a listed lobby as a non-member (the `hostid` key is written, but the one-account test is always a member of
  its lobby, so the `GetLobbyOwner == 0` fallback and the persona-name request for a non-friend were not exercised);
  the list in the real window with a real
  Steam library; the two filtered searches and the watch over the fake Steam transport (its fakes have no lobby
  operations: covered on real Steam and in the menu tests over a fake watch); host-side ban (not implemented: the
  block list is player-side); Linux. `check.py` was not re-run; its pre-existing failures were not re-checked.
  Nothing committed.

## 2026-12-23: co-op gate re-run after the check.py fixes (Windows short-path clone)

- **What changed.** The gate fixes of this day: `b303ca86` (`check.py` was ALL OK: the `lockstep_mutants.py` break
  table for the changed `lockstep.c`, `open_net_server_test.py` no longer reads the real user cache, `sp_audit`
  verdicts and the single-player audit doc for the new `gPlayer[0]` sites); `c279ad63` (`HUD_TeammateStatus_Draw`
  computes `shield` before its colour block, which removed the Debug run-time check dialog; `HashGlobals` hashes the
  co-op globals only in co-op; `CoopLogSpdlog_Flush` before the replay report is written; view-check types names
  through the run config `gCoopName`; `input_test.py` host path; menu pad scripts for the SHIP row and the ready
  click; per-step replay files in `player_trace.py`; the ready click in `wait_bar_test.py`); `8d728e42` (`stop_game`
  waits 0.25 s for a game that ends on its own; the crash-test flake); `08695763` (`menu_test.py`: the two split
  games of `game_customization` fly the same seeds and replay, so their tag boxes stay on the same flight;
  `toggle_window` sends the menu-bar click again, at most 4 times, when a click is lost).
- **Checks run.**
  - `check.py`: ALL OK (alone before, and in the gate).
  - `menu_test.py --game --only game_customization,game_names --no-build` on the Release game: 2/2 passed. The two
    split games' view traces agree on eye and player 0 on all 2881 common frames; the tag width ratio is 1.4949 to
    1.5046 on all 1207 frames that have a tag box.
  - `menu_test.py --game --only game_names` 8 times at once on the Release game: 8/8 passed (3.2 to 3.5 s each).
  - `toggle_window` against a fake game that loses the first or second click (0, 1 or 2 menu-bar clicks lost; 0, 1
    or 2 entry clicks lost): always opens; 9 lost entry clicks end in its Fail after 4 attempts.
  - Full gate: `python -u tools/coop/test_all.py --mixed --base-exe <Debug build of b807e085>` in a short-path
    clone (`%TEMP%\sc-gate`; the workspace path is over Windows' 260-character limit),
    Windows 11, MSVC 19.44, 4 lanes, 13:38:28 to 14:51. **RESULT: FAILED, 61/63 steps ok, 72m55s** (logs
    `local/test-all-20261223-133828` in the clone; copy in `%TEMP%\gate-run3-logs-20261223`).
  - Steps ok (61): build (175 s), build-release (46 s), programs, checks (ALL OK, 174 s), package, injection-scan,
    release-check, release-bundle, update, update-center, math, rand_order, handover, desync_dump, save-merge,
    voice-test, webcam-test, picture-talk, accounts-server, account-test, mouse-aim, radio-text, net, session,
    steam, rates-all-range, determinism, view-check, solar-heat, rates-rails, split, full-level, campaign-4,
    wait-bar, lowhealth-rails, lowhealth-allrange, views, draw, replay-test, hash-run-1, hash-run-2, hash-start-1,
    hash-start-2, hash-probe-1, hash-probe-2, rails-2, rails-4, shots, effects, effects-allrange, coop-off (97 s,
    equal to the base build on all 5800 frames), builds (21m50s, Release against Debug, all-range equal on all 8000
    frames), input (6/6), join (264 s), lockstep-full (161 s), session-mutants (all 533 breaks caught), net-mutants
    (all 20), lockstep-mutants (all 23), desync-mutants (all 29), steam-mutants (all 38), tree (no tracked file
    changed).
  - FAILED `menu` (773 s): 45/47 scenarios. The two fixed scenarios pass (`game_customization`, `game_names`). The
    two failures are `game_ship_model` (m45-a: the Play tab's address field was empty at Join: "Enter the host's
    address.") and `game_leave` (client b joined as player 3, but the `pick-slippy` click did not take: "no
    character yet"). Both are one lost input in the menu driver while the machine was busy (`builds` and the game
    lane ran beside it); both passed in the earlier run of the day.
  - FAILED `lockstep` (378 s): 70/88 scenarios. Failed: `frozen`, `resume`, `resume_three`, `resume_early`,
    `resume_gone`, `resume_refused`, `resume_silent`, `resume_repair` (all "needs SIGSTOP": Linux only); `leave`,
    `menu` ("the Co-op entry did not close after 4 clicks; items ['menu']"), `bot` ("no widget start after 60 s");
    `log` ("host's log of player 1 never shows the home folder as ~"); `ma_turret_four`, `macbeth_bombs_four`
    (probes); `player_names` ("player 1 marked on 1027 of 2701 frames, other marks ['FALCO'], its own player on
    0"); `survive_desync`, `survive_checkpoint`, `survive_checkpoint_allrange` ("host: the first level start
    carries a checkpoint: [0, 0, 1, 0, ...]").
  - `lockstep_test.py --only menu` alone: at `--speed max` (what the mixed gate gives lockstep on Release) the
    menu-bar click never opens the Co-op menu, with the Release and the Debug game; at `--speed 8` the Release game
    opens the window and joins, then fails at the host's Start button ("no widget start"). The retry does not hide a
    fixed case: these scenarios do not pass on this machine at either speed.
  - An earlier run of the same gate on `8d728e42` in the same clone (12:24 to 13:35): the runner restarted at
    13:01 during `lockstep-full`, the gate went on, and it was stopped at 13:35 in `steam-mutants` (5 minutes in
    the `send_takes_oversize` `limits` case, its 300 s limit). It had 59 steps ok, `menu` 45/47
    (`game_customization`, `game_names`), `lockstep` 70/88 (the same 18 scenarios; `leave` and `menu` then said
    "no widget open after 60 s; items ['menu']", before the retry existed), and no result for `steam-mutants`.
    In this run `steam-mutants` is ok and the other two are as above.
- **Not checked.** Linux (the platform the earlier full gates ran on; the workspace has none); the 9 Linux-only
  steps; why the menu driver loses a click now and then on this busy Windows machine (the four retried menu-bar
  clicks of `leave` and `menu` suggest a lost click at max speed that the retry does not recover; the two menu
  failures of this run are other lost inputs); two PCs; a real Steam account, webcam, microphone and a relay to the
  internet; a person playing.
## 2026-12-23: second co-op gate re-run, on 6b170d60 (Windows short-path clone)

- **What changed.** `6b170d60` and libultraship `052813f7`: `GfxWindowBackendDXGI::IsFrameReady` now lets every frame
  through above 1000 frames a second (a test speed only gives such a rate). At `SF64_COOP_TEST_SPEED=max` the DXGI
  target rate is fps * 100000 (3,000,000); the frame time stamp counted one target interval per call and the game
  loop calls about 2,200 times a second, so every frame was dropped and a frame was drawn only when it was 66 ms
  late (about one in 25 s): the `menu` and `leave` scenarios of `lockstep` had no frame to read their clicks. With
  the fix frames flow at about 1000 a second. `lockstep_test.py` `menu_level` now clicks `ready` on the client (the
  game's Require ready check defaults on, and all three menu scenarios had stopped at the Start button);
  `menu_test.py` `toggle_window` retry cut from 4 tries to 2.
- **Command.** `python -u tools/coop/test_all.py --mixed --base-exe %TEMP%\sc-base-exe\Starship.exe`
  (base `b807e085`, Debug) in the short-path clone `%TEMP%\sc-gate` at `6b170d60` (its
  libultraship at `052813f7`), Windows 11, MSVC 19.44, 4 lanes, 16:02:22 to 17:17. **RESULT: FAILED, 62/63 steps
  ok, 75m01s** (logs `local/test-all-20261223-160222` in the clone; copy in
  `%TEMP%\gate-run4-logs-20261223`).
- **Steps ok (62):** every step except `lockstep`. The ones with work to name: build (200 s), build-release (56 s),
  checks (ALL OK, 160 s), coop-off (108 s, PASS), builds (1118 s, PASS), menu (671 s, 47/47 scenarios:
  `game_customization`, `game_ship_model`, `game_leave` and `game_names` all pass), input (6/6), join (264 s),
  lockstep-full (154 s), session-mutants (1289 s, all 533 breaks caught, 554 pairs), net-mutants (342 s, all 20),
  lockstep-mutants (68 s, all 23), desync-mutants (64 s, all 29), steam-mutants (375 s, all 38 breaks caught, 47
  pairs), tree (no tracked file changed). Longest step: session-mutants, 21m29s.
- **FAILED `lockstep` (413 s): 72/88 scenarios.** Passed now: `menu` (2700 equal frames), `leave`,
  `save_kept_window`, `pool_start`. Failed (16): `frozen`, `resume`, `resume_three`, `resume_early`, `resume_gone`,
  `resume_refused`, `resume_silent`, `resume_repair` (all "needs SIGSTOP": Linux only); `ma_turret_four`,
  `macbeth_bombs_four` (probes); `bot` ("host: no widget start after 60 s": the bot joins through the join driver,
  which cannot click Ready, and the host requires it; not changed); `log` ("host's log of player 1 never shows the
  home folder as ~ (11 s)"); `player_names` ("player 1 marked on 1087 of 2761 frames, other marks ['FALCO'], its
  own player on 0 (13 s)"); `survive_desync`, `survive_checkpoint`, `survive_checkpoint_allrange` ("the first level
  start carries a checkpoint: [0, 0, 1, 0, ...]").
- **Not checked.** Linux; the 9 Linux-only steps; the 16 `lockstep` scenarios above; why `log`, `player_names`,
  `survive_desync`, `survive_checkpoint`, `survive_checkpoint_allrange`, `ma_turret_four` and `macbeth_bombs_four`
  fail on Windows (the same failures as the first re-run); two PCs; a real Steam account, webcam, microphone and a
  relay to the internet; a person playing.
## 2026-12-24: Windows fixes for the lockstep failures of the 6b170d60 gate

- **Changes.** `src/port/coop/game/app_folder.cpp`: `CoopAppFolder_Path` uses `SHIP_HOME` when set, on every platform (libultraship honours it on Linux only); a Windows game's co-op log header now names its folder under the user's home as `~\...` (`log`). `src/port/coop/test/stop_signal.c` and `tools/coop/lockstep_test.py` (`Client.stop`): Windows has no SIGTERM, so a lockstep game is stopped by the file `SF64_COOP_TEST_STOP_FILE`; the game ends its loop and its exit handlers run, so the log gets `log closed`. `src/port/coop/test/join_driver.c`: the session's names are written again on `PlayUpdateEvent` (HIGH) in the level, after the menu's own names each pre-update, so a join-driver game marks the other player by their session name (`player_names`). `tools/coop/lockstep_test.py`: `SURVIVE_CHECKPOINT_FLAG = 176`, the value of `CHECKPOINT_FLAG` in `level_start.c` (`COOP_LEVEL_START_VALUES` 187 less `CHECKPOINT_VALUES` 10 less 1); it was 171.
- **Checked** in the short-path clone `sc-gate` (Release build, `--only`): `log` ok (2700 equal frames, both folders hold both logs, 100 lines received), `player_names` ok (host marks SAM.OK!, client marks CAPTAIN, 2700 equal frames), `survive_desync` ok, `survive_checkpoint` ok (checkpoint at frame 2581, object index 41, path 32448), `survive_checkpoint_allrange` ok (checkpoint at frame 2883, object index 0, path 0, all-range 1).
- **Not fixed at `498daaa7` (fixed at `ddbfcdbb`, next entry):** `ma_turret_four` and `macbeth_bombs_four`. Their four-tank steering scripts (`w14_turret_script_turns`, `apart_in_turn`) hold the stick against the track walls at x = +-700 and cross structures on the right; a tank that bumps adds 336 to its bump offset, which moves its world z, so the mabomb probe's `front` stays 0 for the rest of the run, and the bumped tanks leave the turret windows. The track's soft push from about path 26000 to 33000 and the tall structures at x 220..650 on path 33700..39600 and at x 500..650 on path 52400..55400 still need a steering script that keeps all four tanks clear of them and still gives each tank turns as the leftmost or rightmost one.

## 2026-12-24: four-tank steering for ma_turret_four and macbeth_bombs_four (ddbfcdbb)

- **Changes.** `ddbfcdbb` (`tools/coop/lockstep_test.py`, tests only, #345): the four-tank scripts keep the tanks out
  of the bump zones: they hold the left clamp at -700 only where the scenery is clear of it, and otherwise keep to
  lanes clear of the walls and the structures on the right. A bump adds 336 to a tank's bump offset and moves its
  world z out of the team's (the mabomb probe's `front` then stays 0). `four_tank_pulse` turns a lane distance into
  frames of stick (about 10.3 a frame, plus 13 of coast). `apart_in_turn` for four tanks (used by
  `macbeth_bombs_four`) returns `four_tank_bombs`: the tanks leave the intro bumps into lanes at -110, 160, 430 and
  700, then drive to the left clamp at -700; from frame 1860 one tank at a time goes out 44 frames for its probe case
  (turns of 58 frames) while the other three stay at the clamp; from frame 3310 (path about 45200) to 3720 (path
  about 51400), where the clamp is blocked, the next target waits at +135 and the others at -170; the turn that
  starts at frame 4382 stays at -700 (scenery at path 59300..59500). `w14_turret_script_turns` for four tanks (used
  by `ma_turret_four`): intro lanes at -110, 160, 430 and 700, then each tank follows its own schedule in
  `FOUR_TANK_TURRET_TURNS`, at the left clamp at -700 where the scenery is clear of it and in lanes clear of the
  scenery (x about -430 to -115) where the structures reach past the clamp; so far as the trains in range reach,
  the lanes stay outside the turrets' windows.
  `sc_ma_turret` with four tanks also fails when one tank's world z parts from player 0's by more than 1.0 (a bump).
  The two- and three-tank scripts are unchanged. This fixes the `Not fixed` item of the entry above.
- **Checked** in the short-path clone `%TEMP%\sc-gate` (Release build of `6b170d60` with the source fixes of the entry
  above; `tools/coop/lockstep_test.py` at `ddbfcdbb`; Windows 11, MSVC 19.44, 4 game clients on one PC):
  `python -u tools/coop/lockstep_test.py --only macbeth_bombs_four,ma_turret_four --exe build/x64/Release/Starship.exe`
  ended `RESULT: 2/2 scenarios passed` (logs `local/test-lockstep-20261224-181537` in the clone; the same pass at
  17:02 is in `local/test-lockstep-20261224-170238`).
  - `macbeth_bombs_four` ok (50 s): same hash on 9500 frames; 40 cases, 0 lost; each of the four tanks hit under a
    bomb's fire, in a beam, by a turret's shot, (its roll deflects the shot) and in a car's blast on 2 of 2; no hazard
    hit another tank; frames to the hit [0, 1]; last case at frame 5711; car 7's flash 2 blasts on each player, 30
    frames: its own client drew it red on 30 and white on 0, the other clients red on 0 and white on 30.
  - `ma_turret_four` ok (50 s): same hash on 9000 frames; no bump (each tank's world z within 1.0 of player 0's); 10974 turret
    frames, 9434 waiting; nearest human counts 5937/2351/963/183; 0 frames ready with a human in the window and no
    shot; yaw steps with one human alone in the window: 274 to that one's direction (0/90/95/89), 0 to another's;
    with nobody in it: 10 to the nearest one's (10/0/0/0); with several in it: to 112/15/49/0, 0 of them to one
    outside it; 17 first shots: with one human alone in the window 0/1/3/1, 12 with several, 0 with nobody; the gun
    on 2/1/1/1 at its first shot, 0 of them outside the window, 2/1/1/1 on the human the rule picked, 0 on another.
- **Not checked:** Linux; the full gate on `ddbfcdbb`; a Debug build; two PCs.

## 2026-12-24: Windows port of the 8 SIGSTOP freeze/resume lockstep scenarios (combined-test-6 at `29ededea`, uncommitted)

- **Changes.** `tools/coop/lockstep_test.py`: the 8 scenarios that stop a game dead (`frozen`, `resume`,
  `resume_three`, `resume_early`, `resume_gone`, `resume_refused`, `resume_silent`, `resume_repair`) no longer require
  Linux (`expect(IS_LINUX, "needs SIGSTOP")` removed). `freeze(game)` / `thaw(game)` stop and continue a game's
  process: SIGSTOP/SIGCONT on Linux; on Windows, where there is no SIGSTOP, NtSuspendProcess/NtResumeProcess (ntdll)
  on every thread, as `tools/coop/wait_bar_test.py` does. `stopped_dead(pid)` reads state T in `/proc/<pid>/stat` on
  Linux; on Windows it is true when every thread of the process has a suspend count above 0 (Toolhelp32 thread list,
  each thread probed with SuspendThread and put back with ResumeThread). `wait_stopped` uses it (the client that stops
  itself at the host's repair offer in `resume_repair`). `src/port/coop/test/switches.c`: `CoopTestSwitches_FreezeNow`
  on Windows looks up `NtSuspendProcess` in ntdll with GetModuleHandleA/GetProcAddress and calls it on the current
  process (every thread stops; before, it did nothing on Windows). `switches.h` and `lockstep_driver.h` comments
  updated. The LONG scenarios `resume_map` and `resume_level` (`resume_place`), not in the gate, stay Linux only.
- **Checked** in the short-path clone `%TEMP%\sc-gate` with the 4 changed files copied in (Windows 11 x64, MSVC 19.44,
  DXGI, Windows Python; Release and Debug `Starship.exe` built there with `cmake --build build/x64 --config
  Release|Debug --target Starship`; the clone's `build.py` wrapper fails its submodule check, and its `libultraship` was
  restored from `<repo>`): `python -u tools/coop/lockstep_test.py --only
  frozen,resume,resume_three,resume_early,resume_gone,resume_refused,resume_silent,resume_repair --jobs 4 --speed max
  --exe build/x64/Release/Starship.exe` ended `RESULT: 8/8 scenarios passed` (exit 0; logs
  `local/test-lockstep-20261224-192325` in the clone).
  - `frozen` ok (19 s): the host stopped lockstep after 10 s and kept player 2's slot; the thawed client came back with
    the session id; the level that started again is equal on 600 frames.
  - `resume` ok (44 s): gone 33 s and back into the level where it stood; equal on 2593 frames, no level start.
  - `resume_three` ok (45 s): three games, player 3 gone 33 s and back; equal on 2449 frames, no level start.
  - `resume_early` ok (25 s): transport time-out 4 s, client gone 14 s; equal on 2425 frames, no level start.
  - `resume_gone` ok (49 s): the second client was gone for good; the level started again for the two who stayed,
    equal on 600 frames.
  - `resume_refused` ok (41 s): the client refused to go on; the level started again, equal on 600 frames.
  - `resume_silent` ok (27 s): the client came back and never answered; after 5 s the level started again, equal on
    600 frames.
  - `resume_repair` ok (89 s): the three sessions (`back` 14 s, `late` 24 s, `raced` 15 s with the host held until
    21.5 s) each ended with level start 2 equal on 600 frames, no repair completed and no session end.
  - `python tools/coop/lockstep_rules_test.py`: PASS. `python -m py_compile tools/coop/lockstep_test.py`: OK.
- **Not checked:** Linux (the 8 were not run there after the change; its paths are the same SIGSTOP/SIGCONT and
  `/proc` reads, moved into the helpers); the full `test_all.py --mixed` gate on this port; the 8 on a Debug build (only
  Release at `--speed max`, the `--mixed` lane; Debug builds too); `resume_map` and `resume_level` on Windows (still
  Linux only, LONG); the release notes' gate lines are still PENDING.

## 2026-12-24: tag layout fix for names_four (#332) on 0294b8f6, and the held-back simplification 7abcee1e

- **Changes.** `src/port/coop/game/view.c`: `0294b8f6` adds `CoopView_TagPlaceFits` and a 2D candidate search in
  `CoopView_PlaceTags`. The gate on `a4e3b41e` failed `names_four` (`lockstep` 87/88): four names bunched at the top
  right, behind the team health bars and over the radar, left a name with no free place above or below at its own x;
  the old search fell back to its own x and it covered a nearer name on 12 frames (host frame 472:
  `2:274/56/298/65 3:251/56/318/65`). Now, when no free place exists at the tag's own x, the columns beside the nearer
  tags and the HUD rects (left and right edges, gap 1) are tried in turn and the first column with a free place sets the
  x; within a column the same preference picks y (no move or upward first, then the smallest move). `7abcee1e` (a
  simplification, held back from this release) tries each column in turn with its own best y (the earlier loop scored
  every candidate by a move distance but broke at the first valid column, so the x part never counted), adds the HUD
  edge y candidates to every column, and skips the sideways columns for a tag wider than the screen margins; it leaves
  the placement in the `names_four` frame the same.
- **Checked.** In `%TEMP%\sc-gate` (Release build, `--speed max`): `python -u tools/coop/lockstep_test.py --only
  player_names,names_four --no-build --config Release --exe build/x64/Release/Starship.exe` passed at `0294b8f6` (2/2;
  logs `local/test-lockstep-20261224-204734` for `names_four` alone and `local/test-lockstep-20261224-204817`) and at
  `7abcee1e` (2/2; logs `local/test-lockstep-20261224-221737`): `names_four` ok at `7abcee1e`, same hash on 1564
  frames in the four games; no name or bar covers another, none on a name, bar, screen edge, HUD or radar; host 1565
  frames, two or more names on screen on 351, moved apart on 97, a bar on a name on 0 (clients 539/182, 740/169,
  662/251). `0294b8f6` was run against the failing frame of the gate on `a4e3b41e`: names 2 and 3 at the top right (y 56)
  behind the team health bars and over the radar had no free place above or below, so name 2 moved to a column left of
  the nearer name and name 3 below it. Edge cases: a tag wider than the screen margins gets one column, its left edge at
  `TAG_MARGIN`; a tag taller than the safe band keeps its top at `TAG_TOP`; a tag with no free place anywhere falls back
  to its own x and the nearest y in the band; at most 3 placed tags are in the `placed` list.
- **Not checked.** Linux; a hand view of the layout on screen (scripts only); the full gate on `7abcee1e` (stopped in
  `menu`, see the gate entry below).

## 2026-12-24: third co-op gate re-run: FAILED on a4e3b41e and 7abcee1e, PASS on 0294b8f6 (Windows short-path clone)

- **Command.** `python -u tools/coop/test_all.py --mixed --base-exe %TEMP%\sc-base-exe\Starship.exe` (base `b807e085`,
  Debug) in `%TEMP%\sc-gate` (Windows 11 x64, MSVC 19.44, DXGI, 4 lanes), libultraship `052813f7`.
- **On 0294b8f6 (the gated commit): PASS.** 20:49:11 to 22:14, **RESULT: PASS, 63/63 steps ok, 84m51s** (logs
  `local/test-all-20261224-204910`). Steps ok (63), the ones with work to name: build (214 s), build-release (57 s),
  checks (ALL OK, 195 s), package (38/38), update (20/20), rates-all-range (547 s, PASS), rates-rails (635 s, PASS),
  determinism (646 s, PASS), builds (1178 s, PASS: two Release runs equal on all 8000 frames; Debug and Release equal on
  all 8000), menu (686 s, 47/47), input (6/6), join (5/5), lockstep (611 s, 88/88), lockstep-full (154 s, 1/1: 11501
  frames of Corneria to the map, equal), session-mutants (1495 s, all 533 breaks caught, 554 pairs), net-mutants (351 s,
  all 20, 24 pairs), lockstep-mutants (71 s, all 23), desync-mutants (69 s, all 29), steam-mutants (381 s, all 38, 47
  pairs), coop-off (150 s, PASS), draw (334 s, PASS), tree (no tracked file changed). `names_four` ok: same hash on 1633
  frames in the four games; no name or bar covers another, none on a name, bar, screen edge, HUD or radar; host 1634
  frames, two or more names on screen on 351, moved apart on 97, a bar on a name on 0; clients 560/182, 748/169,
  676/251. Longest step: session-mutants, 24m55s.
- **On 7abcee1e (the simplification, held back): FAILED in `menu`, stopped.** Started 22:18:07, stopped at 22:51 during
  the `menu` step once three scenarios had failed (52 steps ok; logs `local/test-all-20261224-221807`, menu log copy in
  `%TEMP%\gate-7abcee1e-menu.log`). `menu`: `game_picture_talk` ("voice-a: the driver says: no widget name on screen"),
  `game_radio_box` ("b: no widget pick-slippy (enabled True, label None) after 60 s") and `game_customization` ("host: no
  host active trace: rules 0,2, accent 0:6, ships 0:2, player 2 has 3 separate lives after 600 s"). These are timeouts
  and lost clicks of the menu driver, like those of the earlier gates on this busy machine (the entries above; the cause
  is not diagnosed). The run was stopped there, since it could not end in PASS. `7abcee1e` is not in this release: it is
  on fork branch `tag-layout-simplify`, to be gated after this alpha.
- **On a4e3b41e: FAILED.** Started 19:47:34, stopped at 20:47 during `session-mutants` once both failures were known: 55
  steps ok, 2 failed. `menu` 46/47: `game_boss_rush` failed (player 2 never reached "In the session" in 60 s; the join
  timed out: "The connection timed out: nothing was heard from the other side."). `lockstep` 87/88: `names_four`
  failed, "two names cover each other on 12 frames", first host frame 472 (`2:274/56/298/65 3:251/56/318/65`), host
  1555 frames, together 351, moved apart 96.
- **Earlier gate on 6b170d60, 2026-12-23 22:11:32.** 61/63 steps ok, 83m27s: `menu` 45/47 (`game`: host: no Co-op
  entry in the menu bar after 180 s; `game_radio_box`: host: no text player2 after 60 s) and `lockstep` 77/88, with the
  same `names_four` overlap on 12 frames (host frame 472, host 1554 frames, together 351, moved apart 96) beside the 8
  SIGSTOP scenarios and the two probe scenarios (`ma_turret_four`, `macbeth_bombs_four`). The earlier `6b170d60` gate
  at 16:02:22 (62/63, 75m01s) had `names_four` pass (host 1501 frames, together 346, moved apart 94): the overlap shows
  up on the longer flights of the later runs.
- **Not checked.** Linux on this build (no Linux here; the 9 Linux-only steps were not run); two real PCs (#2); Windows
  against Linux in one session (decision 0010); a person playing this build; real Steam accounts, webcam, microphone and
  a relay to the internet; a real dropped connection; a macOS build; why the menu driver loses inputs now and then on
  this busy Windows machine.

## 2026-12-25: Linux fixes and CI green for alpha2 (334c35e7, 3a3c66a0, b6a88e4f, 4017deb2, a9e7315d)

- **Changes.** The alpha1 tag's release workflow built the Windows package but failed the Linux compile, and the Linux
  job of the fork's `coop-build.yml` then showed test failures. `334c35e7`: `src/port/coop/game/radio_box.c` adds
  `#include <stddef.h>` (gcc does not find `NULL` through `radio_box.h`) and `src/port/coop/ui/menu.c` has a forward
  declaration of `static int Roster_Holder(const CoopRoster*, uint8_t)` before its definition (gcc rejects the implicit
  declaration; MSVC accepts both). `3a3c66a0`: `tools/coop/update_center_test.py` passes `platform=HOST_PLATFORM` in
  `center_background`, `center_cancel` and `center_session_guard` (their installed fixture used the default windows-x64
  `version.txt`, so the Linux update center refused it as another platform). `b6a88e4f`: `ready_long` in
  `tools/coop/sessiontest/coop_session_test.c` sent `COOP_SESSION_PLAYERS + 1` bytes from an `empty[4]` stack array and
  the sanitizer build of `sim` aborted; it now sends from a buffer of that length. `4017deb2`: `Script_HostPickSeat`
  closes its first host session (`CoopSession_Close`) before the client part (the sanitizer build reported the leak).
  `a9e7315d`: `stop_game` in `tools/coop/replay.py` waits up to 2 s (was 0.25 s) for a game that wrote its report and
  ended on its own before it sends the stop signal; on a busy Windows PC the `.cmd` wrapper of a crashed test game
  took longer than 0.25 s to exit, so `crash_test.py` read a crash as a plain PASS (see the gate entry below). The
  fork's `coop` branch (`fork-coop` at `0ad4ee15`, `f4fa5aa5` before it) holds the same commits with fork-only workflow
  changes (build and test logs uploaded on failure, `-k 0` error list, `--expect-sha` in the release verify,
  libultraship fetched through the fork); none of the workflow changes are in the release tag.
- **Checked.** Linux, GitHub Actions run 51731493310 on the fork's `coop` branch at `f4fa5aa5` (the code of `4017deb2`
  with the fork-only workflow changes; 2026-12-25 05:24:07 to 05:44:11 UTC): the Linux job passed every step: Release
  build OK, the transport tests, the ASan/UBSan transport tests, the session tests (17/17), `update_center_test` PASS,
  the ASan/UBSan session tests (17/17), the package `starship-coop-f4fa5aa5aeef-linux-x64` (113 files, 18.1 MB) and
  the session mutation suite (`RESULT: all 533 breaks caught (554 break-and-test pairs)`). The Windows job of the same
  run passed. Locally (Windows 11 x64, Windows Python, `%TEMP%\sc-gate`): `python tools/coop/crash_test.py` failed in
  3 of 7 full runs with 0.25 s (the gate's co-op checks and 2 of 6 standalone runs: `play-crash`, `hash-crash`,
  `det-crash`) and passed 14 of 14 full runs with 2 s; `python tools/coop/test_all_test.py` passed 4 of 4 (it had
  failed 2 of 12 scenarios once in the gate's co-op checks on `4017deb2`); `python -m py_compile tools/coop/replay.py`
  OK.
- **Not checked.** The full 72-step Linux gate on this build (the 9 Linux-only steps and all game-client steps; the
  Linux CI job builds, tests and packages the game and runs the session tests and mutation suite only); the Linux
  package started on a real Ubuntu 24.04 desktop; the alpha2 release workflow at the time of this entry (see the gate
  entry below, which records its run and the publish).

## 2026-12-25: fourth co-op gate re-run: PASS on a9e7315d with 2 lanes (Windows short-path clone)

- **Command.** `python -u tools/coop/test_all.py --mixed --lanes 2 --base-exe %TEMP%\sc-base-exe\Starship.exe` (base
  `b807e085`, Debug) in `%TEMP%\sc-gate` (Windows 11 x64, MSVC 19.44, DXGI, 2 lanes), libultraship `052813f7`.
- **On a9e7315d (the gated commit): PASS.** 08:40:23 to 10:01:50, **RESULT: PASS, 63/63 steps ok, 81m27s** (logs
  `local/test-all-20261225-084023`). Steps ok (63), the ones with work to name: build (221 s), build-release (59 s), checks
  (ALL OK, 184 s), package (38/38), update (20/20), rates-all-range (368 s, PASS), rates-rails (452 s, PASS: 30 and 120,
  144 and 360 fps equal on all 10500 frames), determinism (418 s, PASS: 8/8 variants equal to base), builds (800 s, PASS:
  two Release runs equal on all 8000 frames; Debug and Release equal on all 8000), menu (688 s, 47/47), input (6/6), join
  (5/5), lockstep (586 s, 88/88), lockstep-full (155 s, 1/1: 11501 frames of Corneria to the map, equal), session-mutants
  (1431 s, all 533 breaks caught, 554 pairs), net-mutants (344 s, all 20, 24 pairs), lockstep-mutants (71 s, all 23),
  desync-mutants (69 s, all 29), steam-mutants (381 s, all 38, 47 pairs), coop-off (85 s, PASS), draw (225 s, PASS), tree
  (no tracked file changed). `names_four` ok: same hash on 1590 frames in the four games; no name or bar covers another,
  none on a name, bar, screen edge, HUD or radar; host 1591 frames, two or more names on screen on 351, moved apart on 97,
  a bar on a name on 0; clients 560/182, 748/169, 662/251. Longest step: session-mutants, 23m50s.
- **Earlier four-lane runs on a9e7315d: FAILED in `menu`.** Started 00:56:31 (logs `local/test-all-20261225-005631`): 52
  steps ok, `menu` 699 s, 46 of 47 (`game`: "a: the driver says: no widget address on screen", 2.7 s), and `hash-probe-2`
  failed with `KeyError: 'parked'` in `hash_check.py` `check_probes` (a probe record without that key; not diagnosed);
  stopped once `menu` had failed. Started 01:28:12 (logs `local/test-all-20261225-012812`): 36 steps ok at the stop, `menu`:
  `game_start_level`: "a: the driver says: no widget address on screen" (2.1 s); stopped during `menu`. Started 01:49:38
  (logs `local/test-all-20261225-014938`): 61 of 63 steps ok, 81m06s: `menu` 757 s, 45 of 47: `game_ship_model`
  (`m45-a: no widget ship-model-5 (enabled None, label None) after 60 s`) and `game_ship_color_landmaster` (`host: no widget
  start-level (enabled None, label Macbeth) after 60 s`); and `tree` failed ("a tracked file changed"): the empty tracked
  file `libultraship/src/public/libultra/os_time.cpp` was missing at the end of the run. It was put back with
  `git -C libultraship checkout -- src/public/libultra/os_time.cpp`; the file was present through the whole 2-lane run (a
  check every 20 s) and the cause is not known. These are the lost clicks and 60 s widget timeouts of the menu driver beside
  the four game lanes, as in the entries above; the cause is not diagnosed. On this busy machine the gate then ran with
  `--lanes 2`: the serial lane is the clock either way (81m27s against 81m06s), and `menu` passed 47 of 47.
- **Release workflow (tag `v0.1.0-coop-alpha2`, commit `d7d87a3c`).** Run 51804580482 on the fork: Check the tag OK,
  Build (Windows) OK (20m25s), Build (Linux) OK (17m43s), Draft release OK; the draft was published on 2026-12-25 15:33
  UTC as a pre-release on the fork's Releases page with `starship-coop-d7d87a3c1af6-windows-x64.zip` (114 files),
  `starship-coop-d7d87a3c1af6-linux-x64.tar.gz` (114 files) and `SHA256SUMS.txt`; both archives match `SHA256SUMS.txt` and
  their `version.txt` reads `build_id=d7d87a3c1af6`, `release_tag=v0.1.0-coop-alpha2`. `Co-op build` run 51804563181 on
  the fork's `coop` branch (same commit) passed on Linux and Windows. The tag's commit `d7d87a3c` is a merge whose tree is
  the docs commit `1f4c4464`: the code of `a9e7315d` with the official workflows.
- **Not checked.** Linux on this build (no Linux here; the 9 Linux-only steps were not run); two real PCs (#2); Windows
  against Linux in one session (decision 0010); a person playing this build; real Steam accounts, webcam, microphone and
  a relay to the internet; a real dropped connection; a macOS build; why the menu driver loses inputs now and then on
  this busy Windows machine; why `hash-probe-2` failed with `KeyError: 'parked'` in the 00:56:31 run; why the `libultraship`
  file went missing once.

## 2026-12-25: fifth co-op gate run: PASS on a9e7315d with the menu fixes, 4 lanes (Windows short-path clone)

- **Command.** `python -u tools/coop/test_all.py --mixed --lanes 4 --base-exe %TEMP%\sc-base-exe\Starship.exe` (base
  `b807e085`, Debug) in `%TEMP%\sc-gate` (Windows 11 x64, MSVC 19.44, DXGI, 4 lanes), libultraship `052813f7`.
- **Changes (same commit as this entry: `src/port/coop/test/menu_driver.cpp`, `src/port/coop/test/menu_driver.h`,
  `tools/coop/menu_test.py`, `tools/coop/hash_check.py`).** Four causes of lost menu input and of failed menu tests
  were fixed. (1) Driver input: the driver's events shared ImGui's queue with real input. A real `WM_MOUSELEAVE` queued
  a -FLT_MAX mouse position, and a real click or key made ImGui defer the driver's events so its press and release (or
  key down and up) landed in one frame and were dropped. `CoopMenuDriver_PreNewFrame` now drops every queued event
  outside the ids the driver recorded for its own (`sOwnEventsFrom`..`sOwnEventsTo`, set around its `Add*Event` calls)
  and adds the driver's mouse position and viewport; `menu_driver.h` says so. (2) `Read_Command`: reads the whole
  `menu-commands.txt` in binary mode with `fread` and keeps the read position in `sCommandOffset` (no `fseek`/`ftell`),
  one whole `\n` line per call with a trailing `\r` stripped. In the 12:30:16 run `ftell` on the text-mode stream came
  back -415 and -432 right after the test appended to the file while the game read it; `fseek` failed, the driver
  replayed every command from byte 0, and the second `click open` closed the Co-op window ("no widget address on
  screen"). (3) Tests: after a character pick is confirmed the lobby layout moves (the Ready checkbox went from y
  471..496 to y 518..543) and a Ready click sent right after the pick was pressed on the old rectangle and released on
  the new one, so it did nothing (`game_radio_box`: player 2 "not ready, may be AFK"). `menu_test.py` now waits for
  `pick-<char>` to become disabled ("Falco (you)") before it clicks Ready, at 14 sites. (4) `menu_test.py` keyboard
  loops and ping waits: the Down loop of the level choice in `vehicle_ship_color` and the Tab loops of the chat focus
  now wait for the focus to move per key before the next key is sent, and eight host-text waits take `ping [^,]+, ready`
  instead of `ping \d+ ms, ready`. `hash_check.py` `read_probes` drops a cut last line and appends only whole probe
  lines (the `KeyError: 'parked'` of the 00:56:31 run).
- **On a9e7315d with these fixes (uncommitted when the gate ran): PASS.** 13:45:18 to 14:58:39, **RESULT: PASS, 63/63
  steps ok, 73m21s** (logs `local/test-all-20261225-134518`). Steps ok (63), the ones with work to name: build (219 s),
  build-release (54 s), checks (ALL OK, 178 s), package (38/38), update (20/20), rates-all-range (598 s, PASS),
  rates-rails (795 s, PASS), determinism (686 s, PASS), builds (1099 s, PASS), menu (716 s, 47/47), input (6/6), join
  (154 s), lockstep (548 s, 88/88), lockstep-full (154 s, 1/1), session-mutants (1301 s, all 533 breaks caught, 554
  pairs), net-mutants (342 s, all 20, 24 pairs), lockstep-mutants (70 s, all 23), desync-mutants (66 s, all 29),
  steam-mutants (77 s, all 38, 47 pairs), coop-off (121 s, PASS), draw (284 s, PASS), tree (no tracked file changed).
  Longest step: session-mutants, 21m40s.
- **Earlier four-lane run on a9e7315d without the fixes: FAILED in `menu`, stopped.** Started 12:30:16 (logs
  `local/test-all-20261225-123016`): 55 of 63 steps written, 54 ok, `menu` 705 s, 44 of 47: `game_radio_box` (host: no
  text player2 matching `^Player 2: WING, Falco, ping [^,]+, ready` after 60 s; the host showed `Player 2: WING, Falco,
  ping 18 ms, not ready, may be AFK` and the client `Player 2 (you): WING, Falco, not ready, may be AFK`: the client's
  Ready press was at frame 269-270 on the checkbox at y 471..496 and its release at frame 271 on the checkbox moved to
  y 518..543), `game_ship_model` (`m68-a: the driver says: no widget address on screen`, 45.7 s) and
  `game_friendly_fire_bomb` (`ffb-full-a: the same`, 27.6 s). Stopped once `menu` had failed: lockstep, lockstep-full,
  session-mutants, net-mutants, lockstep-mutants, desync-mutants, steam-mutants and tree did not run and there is no
  RESULT line.
- **A 4-lane run at 13:17:24 (`local/test-all-20261225-131723`) failed on a full disk, not on the code.** `menu` 281 s,
  21 of 47, then `WinError 112` / `Errno 28` on the game steps; 37 ok, 18 failed, then `test_all.py` stopped with a
  traceback in `lane()` (line 364). The C: drive had no free bytes: `sc-gate/local` held about 24 GB, 20 GB of it old
  `test-replay-*` game folders. They were deleted (31 GB free again) and the gate was run again.
- **Checked before the gate.** Release build in `%TEMP%\sc-gate`: ok; `python tools/coop/menu_test_test.py`: ok, 111
  checks; `py_compile` of `menu_test.py` and `hash_check.py`: ok; two loop runs of `game_radio_box`, `game_ship_model`,
  `game_friendly_fire_bomb` and `game` on the fixed Release exe: all passed.
- **Not checked.** Linux on this build (no Linux here; the 9 Linux-only steps were not run); two real PCs (#2); Windows
  against Linux in one session (decision 0010); a person playing this build; real Steam accounts, webcam, microphone and
  a relay to the internet; a real dropped connection; a macOS build; why `libultraship/src/public/libultra/os_time.cpp`
  went missing in the 01:49:38 run (the `tree` step was ok here).

## 2026-12-26: Open Net account sign-in removed

Removed at the owner's request: the **Account** box at the top of the **Open Net** tab is gone, and the game no longer
signs in to an account server. Open Net hosting and joining are unchanged and need no account. Display-only and
local: no protocol, state hash or lockstep change. Older configs may still hold the removed sign-in CVars
(`gCoopAccountServer`, `gCoopAccountUser`, `gCoopAccountToken`); `Setup` erases them and saves the config.

- **What changed.** Removed `src/port/coop/net/account.h/.c` and `account_http.h/.cpp` (rules, JSON, state machine,
  libcurl glue), `tools/coop/accounts_server.py`, `accounts_server_test.py`, `account_test.py` and
  `tools/coop/accounttest/`. `CMakeLists.txt`: the `COOP_ACCOUNT_HTTP` define and the game target's `CURL::libcurl`
  link are gone. `menu_window.cpp`: the account includes, the CVars, `sAccount*`, the `Account_*` functions,
  `DrawAccount`, `PollAccount`, the `DrawAccount()` call in `DrawOpenNet` and `CoopAccountHttp_Stop` with the buffer
  wipe in `Destroy` are gone. `Setup` erases any old `gCoopAccountServer`, `gCoopAccountUser` and `gCoopAccountToken`
  from the config and saves the config when one was there. `test_all.py`: steps `accounts-server` and
  `account-test`; `check.py`: the `accounts_server_test.py` run; `menu_test.py`: the `game_account` scenario, the
  account helpers and the unused `urllib` imports, plus two checks in `game_steam`: no `account-*` item is in the
  Open Net tab, and old account CVars seeded in the config are erased at start. `package.py`: no
  `accounts-server.py` copy, README line or allowed name, with `package_test.py` following. Docs: README.md's
  Open Net accounts paragraph, follow-up bullet and the account lines in the ship
  picker section; the `tools/coop/README.md` rows; DESIGN.md section 14 (sections 15 to 19 are now 14 to 18 and the
  `§` links in README.md and DESIGN.md follow). The 2026-12-21/22 accounts sections in this file and NOTES.md are
  marked removed.
- **Build.** Windows 11, MSVC Release, short-path clone (`%TEMP%\sc-gate`, same build dir as the fifth gate):
  `cmake -S . -B build/x64` ok (22.6 s) and `cmake --build build/x64 --config Release --target Starship coop_menu_test
  --parallel` ok, 0 `error C`; `menu_window.cpp` has only the existing `C4005` macro-redefinition warnings from
  `include/libc/math.h`, as other files do.
- **Byte scan of the new `Starship.exe`** (16,357,376 bytes): 0 hits for `account-sign-in`, `account-create`,
  `account-status`, `account-model-note`, `account-server`, `account-push`, `account-sign-out`, `Signed in as`,
  `Could not reach the account server`, `accounts-server.py`, `COOP_ACCOUNT_HTTP`, `CoopAccount_Begin` and
  `starship-coop-accounts`; the three old CVar names (`gCoopAccountServer`, `gCoopAccountUser`, `gCoopAccountToken`)
  are in only for the erase at start; the Open Net strings are in (`open-net-server`, `Host on Open Net`,
  `Join Open Net`, `open-net-room`, `gCoopOpenNetServer`, `Host public room`).
- **Tests (short-path clone, after the audit fixes).** `menu_test.py --only sim --no-build` (Release): PASS 60
  scenarios. `menu_test.py --game --only game_steam --no-build` (Release): PASS 1/1 (2.5 s), including the two new
  checks (the Open Net tab has no `account-*` item; the seeded old account CVars are erased from the config).
  `menu_test.py --list`: 46 scenarios, no `game_account`. `test_all.py --list`: 66 steps, no
  `accounts-server` or `account-test`. `test_all_test.py`: PASS 12 scenarios. `menu_test_test.py`: ok, 109 checks.
  `package_test.py`: PASS 38 of 38. `open_net_server_test.py`: PASS 5 of 5. `relay_server_test.py`: PASS.
  `coop_log_test.py`: ok, 14 checks. `release_check_test.py`: PASS 17 of 17. `release_bundle_test.py`: PASS 11 of 11.
  `py_compile` of the edited Python files: ok.
- **Run from the workspace (`Q:`).** `test_all_test.py` and `package_test.py` fail there on the long workspace path
  (temp folders cannot be created: `WinError 206` / `WinError 3`; `package_test.py` 35 of 38); both pass in the
  short-path clone above.
- **Not checked.** Linux (no Linux here; the removed module and its CMake define are not platform-specific, and the
  updater's own libcurl link is untouched); the Co-op window on screen (the guard reads the window's driver items);
  play by hand; two PCs; the full `test_all.py --game` gate; a package built from these sources.
