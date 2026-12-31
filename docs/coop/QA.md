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
   SteamIDs, so they stay in `local/`.
5. **The co-op menu (WP-25).** `python tools/coop/menu_test.py` checks the menu layer with no game: `sim` on the real
   session in a virtual network, `udp` over real sockets. `python tools/coop/menu_test.py --game` starts three real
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
date:       2026-12-29
commit:     68418ad9 (the combined test build 6, merged into coop as 8d18cfc5 with the same tree); the gate of
            v0.2.0-coop-alpha1
identity:   ROM US 1.0, Linux, GCC 16.2, Debug and Release, OpenGL on a software renderer, no window; one PC, niced
what ran:   python tools/coop/test_all.py --mixed --base-ref 07c03c1f, with SDL_GAMECONTROLLER_IGNORE_DEVICES naming the
            PC's own gamepads
result:     automated: RESULT: PASS, 62/62 steps, 22m57s; coop-off equal to 07c03c1f, Release equal to Debug (builds), no
            tracked file changed. The run before it, without the variable, was 61/62: input failed (live 5/6), its trace
            shows the scripted buttons on time with others on top. Derived: the PC's real gamepads reach the test game;
            with them ignored input_test.py passed 20 of 20. The crash of #387 did not come back in either run. Not run:
            Windows, two PCs, a real connection drop, a person playing.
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
