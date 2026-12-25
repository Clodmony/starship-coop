#!/usr/bin/env python3
"""Real game clients in lockstep (WP-22, #20): two games over loopback, each with its own folder, playing one game.

    python tools/coop/lockstep_test.py                     # sim, then every game scenario but the long ones
    python tools/coop/lockstep_test.py --only sim          # no game, no ROM
    python tools/coop/lockstep_test.py --only steer,pause
    python tools/coop/lockstep_test.py --jobs 4            # four scenarios at a time, after sim and desync_sim (#290)
    python tools/coop/lockstep_test.py --jobs 4 --speed max --exe <Release build>  # test_all.py's Release lane (#316)
    python tools/coop/lockstep_test.py --only full         # all of Corneria, about 10 minutes
    python tools/coop/lockstep_test.py --list
    python tools/coop/lockstep_test.py --only release,rates,audio,menu --feed <lockstep log of full> --release-exe <Starship>

Every game gets a fresh folder under local/ with its own SHIP_HOME, plays a replay with no input so no controller reaches
it, and takes its input from src/port/coop/test/lockstep_driver.h, which writes port 0 before the input layer reads the
local controller. From there on the input goes the road a pad's does: stamped with a frame, delayed, sent, read back.

What counts is the state hash log from the first frame after Play_Init on, every frame and every region, as in
join_test.py. A lockstep log of inputs and game state per frame has to be equal as well. A game that plays alone cannot
pass: a client's input reaches the host only through lockstep, and `control` shows the same run differs without it.

  sim       src/port/coop/sync/lockstep.c alone, in a virtual network with loss, lag, reordering and duplicates, for two to
            four players (tools/coop/locksteptest).
  steer     each client flies its own player. Hashes equal, each game looks through its own player.
  unlimited the flight of steer with no frame limit on either game (#287): the games run as fast as they can, and
            the client's frames before it joins are the same however fast that is. Hashes equal. On a Release
            build a client that joined in its first frames left the host at level frame 4 to 9 (voice player).
  aim       enemies aim at the nearest human (#193): on Corneria's rails some enemy shots or missiles fly at player 1,
            the two games log the same ones (src/port/coop/test/aim_trace.h), and the hashes stay equal. Since #345
            the shot lines hold the shot's start and the players' places: every shot that flies at a player's place
            flies at the nearest to its start (the kinds it cannot judge are counted apart, see w14_aim_story).
  return    a player 2-4 who goes down comes back (decision 0007 rule 4, #14): player 1 is forced down on Corneria's
            rails, is out for exactly RETURN_FRAMES frames, comes back beside player 0 with full shields, 3 bombs and
            one life less in the pool, gLifeCount[0]; down again with the pool at 0 it stays out until a life comes in.
            The two games hash alike on every frame.
  return_all_range the same in Corneria's all-range section, where a return also waits for player 0 to be ACTIVE.
  return_fox_down player 1 goes down, and player 0 goes down before player 1 is due back: the return is dropped,
            the level restarts as for one player, player 0's death spends the life and player 1 joins again for free.
            The level is closed for the refill of player 0 (SF64_COOP_TEST_FOX_REFILL_OFF), as a level not yet open is.
  fox_refill player 0 would go down on Corneria's rails with lives in the pool (decision 0007 rule 3): a life refills
            it where it flies (full shields, 3 bombs, single laser), the pool drops by one, player 1 flies on untouched,
            nothing fades or restarts; at pool 0 it goes down as before and player 1 parks. Same hash on every frame.
  fox_refill_all_range the same in Corneria's all-range section, during the fight with Granga.
  fox_lead_swap the spike of #183 (0007 rule 13), with SF64_COOP_TEST_LEAD_SWAP: at pool 0 player 0 would go down
            while player 1 flies, and player 1's ship takes slot 0: the path goes on, the client steers slot 0 and
            looks through it, the host's ship returns in slot 1 for a life, the lead swaps back, and with nobody
            left slot 0 goes down. An experiment; not in the default run.
  fox_lead_swap_all_range the same in Corneria's all-range section.
  laser     a laser item in front of player 1 only (#201): its lasers go 0 to 1 and its wings are set on both games,
            player 0's stay, the hashes are equal.
  laser_wing1 player 1's wing is broken and it collects a laser item: its wings are repaired, lasers not raised (#201).
  laser_wing0 only Fox's wing is broken and player 1 collects a laser item: player 1's lasers go up, Fox's wings stay.
  repair    a wing repair item collected by player 1 repairs player 1's wings, not Fox's.
  crate     a supply crate bursts with Fox at twin lasers and player 1 at single: it drops lasers.
  kill      the team scores (decision 0008 4b, #210): in Corneria's all-range section an enemy killed by player 1 adds
            its hit to gHitCount and, with the drop counter at 14, drops lasers; one with DMG_SRC_2 and one shot down
            by Falco add nothing, one by player 0 adds its hit (src/port/coop/test/score_probe.h).
  lives     the sixth gold ring and a 1-up, collected by player 1, add a life to the pool gLifeCount[0] and not to
            player 1's own slot (decision 0007 rule 2, #210).
  wing      EVC_WING_BROKEN fires on player 1's broken wing (#210, the owner's "any active player" of #201): the
            event actor of Corneria's script 39 turns into a wing repair item, and with every wing whole it does not.
  saucerer  Katina's Saucerer takes damage from player 1's shot (decision 0008 1a, #210): put into its fight state as
            Katina's own restart from the checkpoint does, a laser of player 1 in a hatch takes 10 off it, as one of
            player 0 does in another.
  three     the same with three games, so that input goes through the host to the other client.
  replay_ends a game's replay file runs out in the middle of the level (#324): the session's input stays the
            lockstep's, and both games stay equal once the feed steers.
  control   the same run with SF64_COOP_TEST_NO_LOCKSTEP: it must differ, or this test says nothing.
  pause     Start on either client pauses both on the same frame, Start on either resumes.
  save      the intro skip goes by the host's save, which every game holds in a session (decision 0009 item 8, #191),
            with real save files: with Corneria cleared in the host's and the client's blank, the host's Start in the
            intro skips it on both games and both players fly, and so does the client's; with it cleared only in the
            client's save, nobody's Start does anything.
  save_own  the control for the session's save: a client that keeps its own save, one byte apart from the host's,
            parts from it at frame 0 in region globals, and desync_report.py names gSaveFile.planet.
  zero_seed a seed zeroed on both clients: no clock read, so they stay equal.
  reset     a client flew Corneria alone, took a hit on a wing and went back to the title through the reset (F4), in the
            same process: the session's level is equal from frame 0 on (#187).
  in_scene  a client still in its own Corneria when the session starts Corneria from the host's title: both hold the 2
            frames of a scene change, equal from frame 0 on (#375; before, level frame 10, the voice player).
  lock_marks each player charges and fires the guided shot in turn on Corneria's rails (#379): each game draws the
            lock-on mark of the player it looks through and no other, and every new mark settles on its target.
  lock_marks_all_range the same on Katina, all-range.
  lock_release each player holds A and keeps its lock-on while the target comes past, on Corneria's rails (#382): a
            lock-on ends when its target is nearer than 200 in the camera of the player that holds it, for player 2
            as for player 1, on the same frame in both games.
  lock_release_all_range the same on Katina, all-range, at 300.
  slow      one game takes much longer on some frames: the other one waits, and nothing differs.
  poke      a bit flipped on one client shows at exactly that frame, and nowhere before.
  lag       the clients talk through the chaos relay, with lag, jitter and a little loss.
  delay     another input delay: the same flight, the same hashes.
  left      a client is killed: the host says so, ends the session and plays on.
  host_left the same with the host.
  leave     a player leaves through the real menu: the other reads why, in a window it never opened.
  stall     a client stops sending input with its connection up: the session ends after COOP_LOCKSTEP_STALL_MS.
  frozen    a client stops dead (SIGSTOP; NtSuspendProcess on Windows): the session ends on the transport's timeout,
            and it can be thawed.
  menu      the whole way through the real menu, with real widgets.
  bot       play_with_bot.py (#370): a stand-in for a person hosts from the real window at real time, the tool's bot
            first tries before anyone hosts and starts again, is refused for a setting the host's config holds, then
            joins with --settings-from that config and marks itself ready, as the client's Ready click in the menu
            scenarios does (the host's Require ready check is on by default); its pilot flies player 2. Same hash and
            input log on every frame.
  full      all of Corneria: pilots fly it live, one on each client, then plain runs repeat what they flew. Takes a while.
  player_hits Corneria with pilots (#252): each human's own hits count, add up to at most the team's, same on both.
  results   the level clear status screen out of Corneria (#252): the scene holds until both pressed A, a press
            before 2 s does not count; then again with player 1 idle: it goes on alone after 30 s. Same on both.
  guests    Corneria, client as Falco, Slippy and Peppy down (#15, 0012 B4): Katt flies Falco's scenes.
  map_saves two PCs with two saves (decision 0009 item 8): the host's blank, the client's with every level cleared
            and its own sound settings. Pilots fly Corneria to its end, the map writes the save, and the games go on
            through the map into the next level: equal on every frame, and no save file changes while the session
            runs. Then the client leaves: in the session both held the host's progress with their own sound settings,
            each save file is the one from before with the flags the session earned (decision 0017: the host's gets
            Corneria's clear), and each game's save in memory is its file's again. About 15 minutes.
  map_saves_host_full the same with the host's save all cleared and the client's blank: the clear was the host's
            before, but the level's own clear and played events earn it, so the client's save gets both (the host's
            already has them).
  map_saves_equal the same with one save on both, all cleared.
  own_lasers each player keeps its own laser strength from level to level (decision 0007 rule 14, #380): pilots fly
            Corneria, player 0 takes a laser item, the map starts the next level, and when player 1 joins there player
            0 still has twin lasers and player 1 a single one, on both games; before, a player joined every level with
            a copy of player 0's. Long, by name.
  own_lasers_other the other way round: player 1 holds hyper lasers before it joins the next level and keeps them
            beside a player 0 on a single laser. Long, by name.
  own_lasers_down a player 2-4 that goes down is single from that frame on, through its return, and player 0 keeps
            its upgrade.
  own_lasers_restart player 0 goes down in a level closed for the refill: the team's restart takes every player's
            upgrade, as the original takes Fox's.
  own_bombs each player keeps its own bomb count from level to level (decision 0007 rule 15, #384): the flight of
            own_lasers, player 1 joins Corneria with 3 bombs, a poke gives player 0 five and player 1 seven, and when
            player 1 joins the next level both still have theirs, on both games. Long, by name.
  own_bombs_down a player 2-4 that goes down has 3 bombs from that frame on, through its return; player 0 keeps its.
  own_bombs_restart player 0 goes down in a level closed for the refill: the team's restart gives every player 3.
  save_kept what a session earns (decision 0017, K2, #373): two games with two different saves (the host's has Meteo,
            the client's Katina and its own sound settings) fly Corneria to its clear, and the session ends on the
            map. Each save file afterwards is the one from before but for Corneria's byte and the checksum, in the save
            and its backup; the client's does not get the host's Meteo; nothing was written while the session ran; the
            co-op window's line and the co-op log name Corneria.
  save_kept_host_had the same with a host that had Corneria cleared: the map's played and clear events still earn
            them, so the client's save gets Corneria's clear and played (not the host's Meteo).
  save_kept_none the same two games, and the session ends 600 frames into Corneria: both save files are byte for byte
            as before.
  save_kept_window the same flight started and left through the real co-op windows, with blank saves: after the
            client's Leave both windows show `Kept from this session: Corneria.`, the host's under `Player 2 left`.
  scenes    Corneria to Granga with the client as Falco (#15): no scene shows a second Falco, his rescue goes to Slippy,
            gTeamShields[Falco] holds the client's shields while it flies, and no computer Falco joins the boss fight.
  allrange  Katina with the client as Falco (#15): Falco's all-range slot is a body on the client's ship, and no
            computer Falco flies while the client does.
  allrange_others the allrange check on Fortuna, Bolse, Sector Z and Venom 2 (#15).
  allrange_down_others the allrange_down check on Fortuna, Bolse, Sector Z and Venom 2 (#15).
  allrange_down Katina with the client as Falco, downed on purpose (#15): Falco's body waits away, gTeamShields[Falco]
            is -1, and no computer Falco takes over.
  audio     the plain run with the two clients at different audio sample counts, as a radio line follows the sound thread.
  release   the plain run on a Release build (--release-exe) and on Debug: all four clients have to hash alike.
  vehicles  Titania, Aquas and Macbeth, the Landmaster and Blue Marine levels: same hash, both drive where co-op has opened.
  vehicle_end a vehicle level to its end: pilots drive it live, one on each client, with gInvincible on both, through
            the boss to level complete. Same hash on every frame. By hand, not in test_all.py. All three took 23
            minutes with other tests running when Titania's limit was 42000; it is 14000 now (level complete at about
            9399 since #271, #276).
  rates     the plain run at real time, with the two clients at different gInterpolationFPS.
  desync_sim src/port/coop/sync/desync.c alone, in a virtual network (tools/coop/desynctest), WP-23.
  desync    a bit flipped on one client, on rails and in all-range: both games name that frame, the players and the
            region, write a report, and the session ends; desync_report.py names the flipped value.
  desync_control the same with SF64_COOP_TEST_NO_DESYNC_CHECK: the hashes differ and nobody says so.
  desync_three a third game that stays in step hears which two differed, and writes its report too.
  handover  the handover (#189): after a desync both folders hold both reports, byte for byte, desync_report.py diff
            reads the two of one folder as it reads the originals, and each folder's copy of the other player's log
            runs to its `session closed`.
  bosses    the bosses and dogfighters go after the nearest human (#213): Area 6's Gorgon, Andross' face and Star Wolf
            in Venom 2, with player 1 the nearer one. Each run ends with a bit flipped, and the boss's or Star Wolf's
            place is read from the desync report's dump, so the check runs on an old build too. Hashes equal up to the
            poke; with src/port/coop/test/boss_trace.h the boss trace is alike on both games and shows player 1 kept.
            `dogfight` checks the picks (#266): each time a Star Wolf member that chases Fox picks a human, it takes the
            nearer one (PICK_MARGIN), and player 1 is picked at least once; the frames each human is kept on are
            printed, not checked, as they follow which members chase Fox when. `inhale`: the face's inhale swallows
            player 1, chews and spits it out (its wings break), and player 0 flies on and is not hit meanwhile
            (owner's choice A for #213's option D). By hand, not in test_all.py: about 2 minutes.
  inhale_four whom the face's inhale swallows with four players (#330), from the boss trace: `nearest`, players 0 to 2
            hold a corner each and player 3 lets go: player 3, the nearest to the mouth, with all four in reach; `tie`,
            players 2 and 3 on one spot, nearer than the others: player 2, the lower index. Four games each, hashes and
            traces equal on all four. By hand, not in test_all.py: under a minute on Release.
  other_bosses the other bosses go after the nearer human too (#220), read from the boss trace, which the base build
            writes as well: `granga`, Corneria's Granga walks at and turns to player 1 on most frames that player 1 is
            the nearer; `shogun`, Sector Y's Shoguns keep player 1 often and turn toward the player they keep;
            `crusher`, Meteo's Crusher rings home in on player 1 too (SF64_COOP_BOSS_POKE puts the Crusher into its
            ring attack, which takes its shields shot away to reach); `sarumarine`, Zoness' Sarumarine balls fly at
            player 1; `bacoon`, Aquas' Bacoon looks at player 1; `spyborg`, Sector X's Spyborg goes after player 1
            across the path, `goras`, Titania's Goras goes after the player it keeps (pilots on both), and `vulkain`,
            Solar's Vulkain turns its head to player 1 (campaign run). On
            rails player 0 holds the top left and player 1 the bottom right, the nearer one. Hashes and boss traces
            equal on both games. `macbeth` (wave 7): Macbeth's train end, actor 207, goes to and faces the tank that
            is the nearer when each of its states starts; pilots drive both Landmasters and keep them apart in the
            fight (SF64_COOP_PILOT_LANES), player 1 on the train's side. The build before it fails as "goes to and
            faces player 0 while player 1 is nearer". About 5 minutes.
  w7macbeth_ram Macbeth's train end at the end of the track (#220, the owner's choice of 2026-11-12): it rams player 0
            (states 18 and 19), and that ends the try as upstream: player 0 goes down at the ram, not refilled under
            it (decision 0007's refill would buy only the next ram until the pool is gone). Pilots in lanes, no
            gInvincible, a pool of 90, SF64_COOP_MA_TRACK_END to reach the track's end at the fight's start. By hand,
            about 3 minutes.
  sy_robot_spread Sector Y's robots spread some shots around the human they aim at (#273): on the rails player 0
            holds the top left and player 1 flies near the middle. The aim trace's syrobot lines give each robot
            shot's start and direction: a plain one flies at the nearest human, a spread one at a point at most 150
            from it in x and y, and those with player 1 the nearer are spread around it. Hashes equal on all 9500
            frames. By hand, not in test_all.py: about a minute.
  sy_robot_pose the same flight (#281): a robot that aims turns its head and gun to the human its shot flies at, the
            nearest. The aim trace's sypose lines give each angle before and after a frame, so the target the game
            turned it to, and each player's direction: with player 1 the nearer the target is player 1's. Upstream it
            is player 0's always. By hand.
  granga_spread Corneria's Granga (#281): both players fly the same circle side by side over it, so each is the nearer
            to its gun at times. The aim trace's plasma lines give each shot's line: it passes within the spread of the
            human nearest to its start, and no shot flies straight at a human (a spread that made the other human the
            nearer did, before). By hand.
  eels    Aquas' boss fight with both marines firing, so the eels of the Bacoon's pods (actor 255) are shot and
            explode piece by piece. src/port/coop/test/smoke_trace.h names every smoke puff: each puff of an eel has to
            lie in the fight, not at a position read from outside the eel's history (the desync of a real Windows and
            Linux session, NOTES.md 2026-11-11). Hashes and smoke traces equal on both games.
  player_names two players with names of their own (#257, #258), typed as a player might ("Captain Fox", "sam.ok!"):
            the session cleans them to CAPTAIN and SAM.OK!, the host shares both, and by the level start each game
            holds both. Each game marks the other player's ship with its name (CAPTAIN on the client, SAM.OK! on the
            host) and never its own, and the hashes are equal on every frame.
  macbeth_bombs Macbeth with two Landmasters (#272, #280): a bomb's fire, a state-16 beam of the train's end, a shot of
            a train car's turret and the blast of train car 7, placed on one tank at a time by
            src/port/coop/test/mabomb_probe.h, hit that tank, player 1 as well as player 0, and no other, and a
            turret's shot at a tank in a barrel roll is deflected; on a build without the fixes they hit and are
            deflected by player 0 only. Hashes and the two probe logs equal. The view traces of the two games then show
            car 7's flash (#303): the client whose own tank is in the blast draws the fill red, the other white, on
            every frame of the fade, and both games hold the same fill.
  ma_turret Macbeth with two Landmasters (#302): the turret of a train car turns to and fires at the nearest of the
            humans in its window, so a ready turret never holds its fire while a human is in the window; with nobody
            in it, it turns to the nearest human. Upstream it turned to and fired by player 0 alone. Read from the
            aim trace's turret lines (the angle steps and who is in the window), which do not ask the aim code. In
            the default run since #318.
  shogun_bonus Sector Y's all-range, two sessions (#304): the score probe's `shogun` kind makes one player's laser the
            last hit on the first small Shogun and on the last Shogun, and Falco's on the second small one. The team
            gets the same hits whether the player is player 1 or player 0 (decision 0008, 4b), and nothing for
            Falco's. In the default run since #318.
  ve1_pillars Venom 1 with pilots (#276): src/port/coop/test/ve1_pillar_probe.h makes the Golemech raise six pillars
            from the last row of its tables; the sixth, read past the table, stands where the N64 puts it, and the
            hashes and the two probe logs are equal. By hand, not in test_all.py.
  escape_look Andross' escape (#282, option A): sessions start at it (SF64_COOP_JOIN_CHECKPOINT), and
            src/port/coop/test/escape_probe.h puts an explosion just out of player 1's reach (nobody hurt), one in its
            reach (player 1 goes down, comes back 150 frames later for a life of the pool; player 0 flies on), the
            exit's trigger in its reach (nothing: the exit is player 0's), then an explosion on player 0 (down, the
            level starts again; player 1 unhurt), with gInvincible and without, the same; then James' route alone in
            each of the three mazes; no two pilots fly in one another (#345). On a build without
            CoopHits_AndrossExplosion the explosion leaves player 1 alone.
            By hand, not in test_all.py: about 3 minutes.
  log     the co-op log (#172): each game's folder holds its own log and the other player's, streamed during the
            session; the hash stays equal with streaming on; nothing personal is in the files; coop_log.py merges them.
  survive_gaps_route #267: Corneria parts and starts again, pilots fly it to the map and into the next level, which
            parts 200 frames in and starts again with the route it carries; flown to its end, the map and the level
            after. Every frame of both restarted runs equal, and every game holds the same route and save at every
            level and map (the driver's `route` lines). About 5 minutes.
  survive_gaps_map #267: the games part on the map after Corneria: Corneria starts again from the session's own level
            start, the map's changes to the route and the save dropped, equal from its frame 0.
  survive_gaps_map_lost the same with a client that stops sending input on the map: it comes back with the session id.
  survive_gaps_checkpoints #267: a restart from the game's own checkpoint, one session per level (--levels; by default
            the 11 rails levels' own rings, put where player 2 flies, and Katina and Bolse; andross by name), flown
            on to the level's end. About 20 minutes.
  survive_gaps_venom_jump #267: a restart in Venom 2's second part, which Venom 1 jumps into: the restart point a
            jump leaves, flown on into the level after.
  survive_gaps_four #267: four games; one lost, the level starts again for three; a second lost, again for two.
  pool_start decision 0007 rule 1 (#14): sessions of two, three and four games; the team's pool of lives, gLifeCount[0],
            is 2 plus 1 for each player after the first (3, 4, 5) from the first frame player 0 flies, the same in
            every game, and the games are equal on every frame.
  hud_lives #335: sessions of two and four games on Corneria's rails, and of two with the port's beta boost gauge
            (which draws the number itself, src/port/mods/PortEnhancements.c); player 1 goes down and comes back for
            a life, then player 0 is refilled for another. On every frame each game's HUD draws the pool,
            gLifeCount[0], as its lives number (the view trace's hudlives), also the games that look through player
            1, 2 or 3, whose own slots the pool's changes do not write. The games are equal on every frame.
  names_four four games in Fortuna's all-range with pilots and names of 3 to 8 letters (#332): the ships bunch, and
            each game's view trace gives every name and shield bar it drew as a box on the 320x240 screen. On no
            frame may two names on screen cover each other, and on some frames two of them must have stood where
            they would have, had one not been moved up (the trace's lift); a build that never moves a name fails.
            #342: no shield bar may be drawn after a name it lies on (the trace's places of each bar and name:
            the later one is on top), and on some frames a bar must lie on a name. Hashes equal on every frame of
            the four.
  <rule>_three, <rule>_four  #329: a scenario that checks one rule, with three and with four games: aim,
            macbeth_bombs, ma_turret, sy_robot_spread, sy_robot_pose, granga_spread and escape_look. Every game's
            hashes and traces
            are the host's, and the checks read every player of the session: a shot or missile at each player; every
            hazard of Macbeth on each tank in turn, that tank hit and no other, the flash red on its own client; a
            turret's steps to each player when the rule names it, and (#345) a first shot with the gun on each tank
            while it is the nearest in the window, the tanks taking turns at the track's left edge; a spread shot
            around each player when it is the nearest; an explosion in reach of each player after the second; every
            shot at a player's place at the nearest (#345). The default run has aim_four,
            macbeth_bombs_four and ma_turret_four; the others are by name.

Every scenario that compares two games also checks that neither wrote a desync report (WP-23).

Prints one line per scenario and a RESULT line, exits 0 only when everything passed. Needs a build with assets.
"""
import argparse
import getpass
import json
import math
import os
import platform
import re
import shutil
import signal
import socket
import struct
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor, as_completed
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(ROOT / "tools" / "coop" / "chaos"))
import coop_log  # noqa: E402
import desync_report  # noqa: E402
import full_level  # noqa: E402
import hash_check  # noqa: E402
import join_test  # noqa: E402
import make_save  # noqa: E402
import menu_test  # noqa: E402
import play_with_bot  # noqa: E402
import player_trace  # noqa: E402
import replay as replay_tool  # noqa: E402
from run_folder import make_run_folder  # noqa: E402
import view_check  # noqa: E402

IS_LINUX = platform.system() == "Linux"
IS_WINDOWS = platform.system() == "Windows"
BUTTON_A, BUTTON_B, BUTTON_START, BUTTON_L = 0x8000, 0x4000, 0x1000, 0x0020
BUTTON_C_LEFT = 0x0002  # gBoostButton, src/engine/fox_game.c
BOOST_AT, BOOST_FRAMES = 2000, 40  # feed frames of sc_boost
START_FRAME = 600
REPLAY_FRAMES = 30000  # longer than a short run: the games stop on `done`, not at the end of this. Until #324 a game
# whose replay ended left lockstep there (its pads were its own again), which is why a longer run passes replay_frames
# to session(); now the lockstep keeps the input (sc_replay_ends), but a pilot still steps twice a frame only while
# the replay lasts (src/port/coop/test/pilot.h), so a pilot's run keeps its long replay
INPUT_DELAY = 3  # COOP_LOCKSTEP_INPUT_DELAY
TIMEOUT_MS = 30000  # the join driver's transport timeout
STALL_SECONDS = 10  # COOP_LOCKSTEP_STALL_MS
SEEDS = "1111,2222,3333,4444,5555,6666"  # every level start of a run: the flight then depends on nothing but the input
JOIN_FRAME = 1700  # a little after both players fly: level frames, 1674 in NOTES.md, #142
SHORT_FRAMES = 2700
AIM_FRAMES = 4000  # Corneria's rails from the join on, long enough for some enemies to fire (#193)
LEVEL_COMPLETE, MAP, PLAY_PAUSE = 7, 4, 100  # PLAYERSTATE_LEVEL_COMPLETE, GSTATE_MAP, PLAY_PAUSE
PLAY_INIT, PLAY_UPDATE, LEVEL_INTRO = 1, 2, 2  # PLAY_INIT, PLAY_UPDATE, PLAYERSTATE_LEVEL_INTRO
MAP_TAIL = 60
MAP_FRAMES = 3000  # the map after Corneria, on its way to the next level with A every 30 frames: room enough
GSTATE_PLAY = 7
FLY_FRAMES = 14000  # Corneria took 11200 frames from level start to the map in #142, the rest is room
DESYNC_PERIOD = 10  # COOP_DESYNC_PERIOD: a desync shows within this many frames plus the input delay
DESYNC_SEEN_WITHIN = 2 * DESYNC_PERIOD + 2 * INPUT_DELAY + 10  # frames from the flipped bit to the session's end


class Fail(Exception):
    pass


def expect(condition, text):
    if not condition:
        raise Fail(text)


def pad_columns(button, x, y, last_button):
    return f"{button} {x} {y} {button & ~last_button} {x} {y}"


def write_feed(path, frames, script):
    """A feed for lockstep_driver.h: script(frame, player) gives (button, stick x, stick y) for each frame."""
    last = [0, 0, 0, 0]
    lines = []
    for frame in range(frames):
        columns = []
        for player in range(4):
            button, x, y = script(frame, player)
            columns.append(pad_columns(button, x, y, last[player]))
            last[player] = button
        lines.append(f"{frame} 0 0 " + " ".join(columns))
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def sway(frame, player):
    """Both players steer, against each other, and fire. Only what flies can show in the hash, so from the join on."""
    if frame < JOIN_FRAME:
        return 0, 0, 0
    side = 1 if player == 0 else -1
    x = int(60 * side * math.sin(frame * 0.05))
    y = int(30 * math.sin(frame * 0.03 + player))
    button = BUTTON_A if frame % (7 + 2 * player) == 0 else 0
    return button, x, y


class Client(join_test.LevelLog):
    """One game. It joins through the join driver unless menu is set: then menu_test.Game clicks the real widgets."""

    def __init__(self, args, folder, name, env, replay_frames=REPLAY_FRAMES):
        self.name = name
        self.run = replay_tool.make_run_dir(args.exe, f"lockstep-{name}")
        self.report_path = self.run / "join-report.txt"
        self.sync_report = self.run / "lockstep-report.txt"
        self.sync_log = self.run / "lockstep-log.txt"
        replay = self.run / "input.sfcr"
        join_test.write_replay(replay, replay_frames, join_test.SEEDS.get(name, join_test.SEEDS["client0"]))
        self.env = replay_tool.game_env(self.run)
        self.env["SF64_COOP_TEST_SPEED"] = replay_tool.MEETING_SPEED  # games that meet over sockets, as in join_test.py
        self.env.update({
            "SF64_COOP_REPLAY_PLAY": str(replay),
            "SF64_COOP_REPLAY_REPORT": str(self.run / "replay-report.txt"),
            "SF64_COOP_HASH_LOG": str(self.run / "state-hash.txt"),
            "SF64_COOP_JOIN_REPORT": str(self.report_path),
            "SF64_COOP_LOCKSTEP_REPORT": str(self.sync_report),
            "SF64_COOP_LOCKSTEP_LOG": str(self.sync_log),
            "SF64_COOP_TRACE": str(self.run / "trace.txt"),
            "SF64_COOP_TEST_STOP_FILE": str(self.run / "stop"),
        })
        self.env.update(env)
        self.log = open(folder / f"{name}.log", "wb")
        self.proc = None
        self.exe = args.exe

    def start(self, config=None):
        if config is not None:
            (self.run / "starship.cfg.json").write_text(json.dumps(config, indent=4), encoding="utf-8")
        self.proc = subprocess.Popen([str(self.exe)], cwd=self.run, env=self.env, stdout=self.log,
                                     stderr=subprocess.STDOUT)

    def sync(self):
        return join_test.read_report(self.sync_report)

    def stop(self, kill=False):
        if self.proc is not None and self.proc.poll() is None:
            # Only the process this script started.
            if kill:
                self.proc.kill()
            elif os.name == "nt":
                # Windows has no SIGTERM: make the stop file and let the game end its loop and its exit handlers run
                # (src/port/coop/test/stop_signal.c), so the co-op log gets its closing line ("log closed").
                try:
                    (self.run / "stop").write_text("stop", encoding="utf-8")
                    self.proc.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    self.proc.terminate()
            else:
                self.proc.terminate()
            try:
                self.proc.wait(timeout=30)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()

    def close(self):
        self.stop()
        self.log.close()


def session(args, folder, host_env=None, client_env=None, both=None, config=None, client_config=None, client_port=None,
            clients=1, client_envs=None, replay_frames=REPLAY_FRAMES, saves=None, repair=False, resume=False):
    """A host and its clients through the join driver, on their way to a level. Returns them started: with one client as
    (host, client), with more as (host, client, client, ...). client_envs holds one more dict per client. saves maps a
    game's name (host, client0, ...) to a save file that goes into its folder before it starts: a game holds a blank
    save otherwise (it writes gDefaultSave at boot), and a real pair of PCs holds two different ones. A save is a file
    or its bytes (make_save.save_file()); None is no file."""
    folder.mkdir(parents=True, exist_ok=True)
    port_file = folder / "port"
    env = dict(both or {})
    env["SF64_COOP_TEST_START_SEEDS"] = SEEDS
    if not resume:
        # A player who is lost and comes back starts the level again for everyone (decision 0014), which the scenarios of
        # the lost player look at; only the scenarios of the resume (decision 0016 part A, `resume`) let it go on.
        env["SF64_COOP_TEST_NO_RESUME"] = "1"
    if not repair:
        # A desync starts the level again (decision 0014), which is what the scenarios that provoke one look at; only the
        # scenarios of the repair (decision 0016, `resync`) let the games put themselves in step again.
        env["SF64_COOP_TEST_NO_REPAIR"] = "1"
    host = Client(args, folder, "host", {**env, "SF64_COOP_JOIN_PORT_FILE": str(port_file),
                                         "SF64_COOP_JOIN_CLIENTS": str(clients), "SF64_COOP_JOIN_LEVEL": "0",
                                         "SF64_COOP_JOIN_START_FRAME": str(START_FRAME), **(host_env or {})},
                  replay_frames)
    if saves and saves.get("host") is not None:
        put_save(saves["host"], host.run)
    host.start(config)
    deadline = time.monotonic() + 180
    while not (port_file.exists() and port_file.read_text(encoding="utf-8").strip()):
        if host.proc.poll() is not None or time.monotonic() >= deadline:
            host.close()  # a host left running keeps the build from linking Starship.exe
            raise Fail("the host did not report its port")
        time.sleep(0.2)
    port = port_file.read_text(encoding="utf-8").strip()
    if client_port is not None:
        port = client_port(port)
    games = [host]
    for n, pick in zip(range(clients), ("falco", "slippy", "peppy")):
        games.append(Client(args, folder, f"client{n}", {**env, "SF64_COOP_JOIN_CONNECT": f"127.0.0.1:{port}",
                                                         "SF64_COOP_JOIN_PICKS": pick,
                                                         "SF64_COOP_JOIN_CONNECT_FRAME": str(replay_tool.CLIENT_JOIN_FRAME),
                                                         **(client_env or {}),
                                                         **((client_envs or [{}] * clients)[n])}, replay_frames))
        if saves and saves.get(f"client{n}") is not None:
            put_save(saves[f"client{n}"], games[-1].run)
        games[-1].start(client_config if client_config is not None else config)
        if n < clients - 1:
            # The host seats the clients in the order their joins arrive, so the next one starts when this one is in:
            # two started back to back took the seats in either order (#286).
            deadline = time.monotonic() + 120
            while not join_test.said(games[-1].report(), "joined"):
                if games[-1].proc.poll() is not None or time.monotonic() >= deadline:
                    break
                time.sleep(0.1)
    return tuple(games)


def put_save(save, folder):
    """A save file into a game's folder, where the game reads it (default.sav, libultraship os_eeprom.cpp)."""
    path = folder / "default.sav"
    if isinstance(save, (bytes, bytearray)):
        path.write_bytes(bytes(save))
    else:
        shutil.copy2(save, path)


def wait_for(games, word, seconds, what=None):
    """Until every game's lockstep report says word."""
    deadline = time.monotonic() + seconds
    while True:
        pending = [game for game in games if not join_test.said(game.sync(), word)]
        if not pending:
            return
        for game in pending:
            expect(game.proc.poll() is None, f"{game.name} ended with code {game.proc.returncode} before `{word}`")
        expect(time.monotonic() < deadline,
               f"no `{word}` from {', '.join(g.name for g in pending)} after {seconds} s {what or ''}")
        time.sleep(0.5)


def compare(host, client, frames=None):
    """Hash logs and lockstep logs equal, frame by frame. Returns the number of frames compared."""
    names, _, ours = host.rows()
    _, _, theirs = client.rows()
    n = min(len(ours), len(theirs))
    if frames is not None:
        expect(n >= frames, f"only {n} frames in the level, want {frames}")
        n = frames
    difference = join_test.first_difference(names, ours[:n], theirs[:n])
    expect(difference is None, f"the hash logs differ at {difference}")
    a = host.sync_log.read_text(encoding="utf-8").splitlines()
    b = client.sync_log.read_text(encoding="utf-8").splitlines()
    m = min(len(a), len(b))
    for i in range(m):
        expect(a[i] == b[i], f"the lockstep logs differ at frame {i}: host {a[i]}, client {b[i]}")
    no_desync([host, client])
    return n


def desync_reports(game):
    """The desync reports in a game's own folder (WP-23), its own and the ones handed over to it (#189), by name."""
    return sorted(game.run.glob("coop-desync-*.txt"))


REPORT_NAME = re.compile(r"coop-desync-(\d+)-player(\d)(?:-\d)?\.txt$")


def player_of(game):
    """The player number a game flies as: 1 for the host, a client's from the join driver's `joined` line."""
    if game.name == "host":
        return 1
    return int(join_test.said(game.report(), "joined")[0]["player"]) + 1


def reports_by_player(game):
    """{player: [paths]} of the desync reports in a game's folder."""
    found = {}
    for path in desync_reports(game):
        match = REPORT_NAME.match(path.name)
        if match:
            found.setdefault(int(match.group(2)), []).append(path)
    return found


def own_reports(game):
    """The reports a game wrote itself, not the ones the others handed over."""
    return reports_by_player(game).get(player_of(game), [])


def no_desync(games):
    for game in games:
        reports = desync_reports(game)
        expect(not reports, f"{game.name} wrote a desync report in a run that stayed in step: "
                            f"{reports[0].name if reports else ''}")
        said = [line for _, _, line in game.report() if "out of step" in line]
        expect(not said, f"{game.name} said {said[0] if said else ''}")


def view_of(game):
    """(frame, player looked through) of every `# view` line of the hash log, in the level."""
    found = []
    for line in (game.run / "state-hash.txt").read_text(encoding="utf-8", errors="replace").splitlines():
        match = re.match(r"# view frame=(\d+) player=(\d+)", line)
        if match:
            found.append((int(match.group(1)), int(match.group(2))))
    return found


def flown(game):
    """Per player, how far it moved across the path in all, from the trace of this game."""
    rows = player_trace.parse(game.run / "trace.txt")
    moved = [0.0, 0.0]
    for a, b in zip(rows, rows[1:]):
        for i in range(min(2, len(a.players), len(b.players))):
            if not a.players[i].parked and not b.players[i].parked:
                moved[i] += abs(b.players[i].x - a.players[i].x)
    return moved


def played(game):
    held = join_test.said(game.sync(), "done")
    return f"{game.name} held {held[0]['held']} frames, {held[0]['held_ms']} ms" if held else ""


def run_short(args, folder, script=sway, frames=SHORT_FRAMES, host_env=None, client_env=None, both=None, seconds=900,
              saves=None, players=2, client_envs=None, config=None):
    """Every game fed by script, to frame `frames`. Returns them, stopped: two, or `players` of them (#329). saves,
    client_envs and config: see session()."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, frames + 16, script)
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(frames), **(both or {})}
    games = session(args, folder, host_env, client_env, env, saves=saves, clients=players - 1, client_envs=client_envs,
                    config=config)
    try:
        wait_for(list(games), "done", seconds, "" if players == 2 else f"with {players} players")
    finally:
        for game in games:
            game.close()
    return games


# ---- #329: the scenarios that check one rule each take a player count ----
#
# A rule scenario has a `players` parameter, 2 unless a row of SCENARIOS says otherwise (`aim_three`, `aim_four`, ...:
# with_players). With more than two the session has that many games (session(clients=players - 1)), the hashes and
# traces of every game are compared with the host's, and the checks read every player of the trace, not p0 and p1.

def with_players(scenario, players):
    """`scenario` with `players` games, as a row of SCENARIOS."""
    def run(args, folder):
        return scenario(args, folder, players=players)
    run.__doc__ = f"{scenario.__name__} with {players} players (#329)."
    return run


def compare_all(games, frames=None):
    """compare() of the host with every other game: the least number of frames compared."""
    return min(compare(games[0], other, frames) for other in games[1:])


def same_trace(games, rows_of, what):
    """The rows of every game's trace, as far as both hold them, are the host's: a game can run a little past `done`
    before it is stopped, so the shorter trace has to start the longer one. Returns the host's rows that every game
    holds."""
    ours = rows_of(games[0])
    n = len(ours)
    for other in games[1:]:
        theirs = rows_of(other)
        n = min(n, len(theirs))
        for a, b in zip(ours, theirs):
            expect(a == b, f"the {what} differ: {games[0].name} `{a}`, {other.name} `{b}`")
    return ours[:n]


def sway_apart(players):
    """sway for `players` players: each steers the same wave a part of its period later, so that every pair of them
    is far apart across the path at times and each is the nearest to something. With 2 it is sway but for rounding."""
    def script(frame, player):
        if frame < JOIN_FRAME:
            return 0, 0, 0
        x = int(60 * math.sin(frame * 0.05 + 2 * math.pi * (player % players) / players))
        y = int(30 * math.sin(frame * 0.03 + player))
        button = BUTTON_A if frame % (7 + 2 * player) == 0 else 0
        return button, x, y
    return script


# ---- Scenarios. Each returns the text for its summary line. ----

def find_sim(build_dir, config):
    """The test program of `sim`, in a build folder: a Visual Studio build puts it under the configuration."""
    for path in (build_dir / "coop-lockstep-test" / "coop_lockstep_test",
                 build_dir / "coop-lockstep-test" / config / "coop_lockstep_test.exe"):
        if path.exists():
            return path
    return None


def find_desync_sim(build_dir, config):
    """The test program of `desync_sim`, as find_sim."""
    for path in (build_dir / "coop-desync-test" / "coop_desync_test",
                 build_dir / "coop-desync-test" / config / "coop_desync_test.exe"):
        if path.exists():
            return path
    return None


def run_sim(args, folder, target, find):
    folder.mkdir(parents=True, exist_ok=True)
    build = Path(args.build_dir).resolve() if args.build_dir else ROOT / "build-cmake"
    if not args.no_build:
        done = subprocess.run(["cmake", "--build", str(build), "--config", args.config, "--target", target],
                              capture_output=True, text=True)
        expect(done.returncode == 0, f"could not build {target}: {done.stdout[-400:]}")
    program = find(build, args.config)
    expect(program is not None, f"no {target} in {build}")
    done = subprocess.run([str(program)], capture_output=True, text=True, timeout=300)
    (folder / "sim.log").write_text(done.stdout + done.stderr, encoding="utf-8")
    expect(done.returncode == 0, f"{target} failed: {done.stdout[-600:]}")
    return done.stdout.strip().splitlines()[-1]


def sc_sim(args, folder):
    return run_sim(args, folder, "coop_lockstep_test", find_sim)


def sc_desync_sim(args, folder):
    return run_sim(args, folder, "coop_desync_test", find_desync_sim)


def sc_steer(args, folder):
    # A PC whose first controller sits on port 1 reads team-wide input from there unless the level start says otherwise.
    host, client = run_short(args, folder, client_env={"SF64_COOP_JOIN_MAIN_PORT": "1"})
    frames = compare(host, client, SHORT_FRAMES)
    main = join_test.said(client.report(), "level_running")[0]["main"]
    expect(main == "0", f"the client reads team-wide input from slot {main}")
    views = {name: {player for frame, player in view_of(game)} for name, game in (("host", host), ("client", client))}
    expect(1 in views["client"], f"the client never looked through player 1: {views['client']}")
    expect(views["host"] == {0}, f"the host looked through {views['host']}")
    moved = flown(client)
    expect(moved[0] > 500 and moved[1] > 500, f"a player did not fly: moved {moved}")
    return f"same hash on {frames} frames, moved {moved[0]:.0f} and {moved[1]:.0f}; {played(host)}, {played(client)}"


def sc_unlimited(args, folder):
    """steer with no frame limit (#287). A Release game plays 1100 frames a second and more, so a client that joins as
    soon as it can has played a few title frames when the host's level start arrives, and the two part at level frame 4
    to 9 (the voice player of the sound thread, NOTES.md #287). With a limit of 8 the client had played 290. The session
    ends, both games play on alone and no `done` comes: this waits two minutes, a run takes seconds."""
    host, client = run_short(args, folder, both={"SF64_COOP_TEST_SPEED": "max"}, seconds=120)
    frames = compare(host, client, SHORT_FRAMES)
    moved = flown(client)
    expect(moved[0] > 500 and moved[1] > 500, f"a player did not fly: moved {moved}")
    return f"no frame limit: same hash on {frames} frames, moved {moved[0]:.0f} and {moved[1]:.0f}; {played(host)}"


# #329, #345: four Landmasters kept in lanes inside the track. The stick held against the wall at x = +-700 bumps a
# tank (336 on its bump offset, never reset, which moves its world z out of a turret's window and makes the mabomb
# probe's `front` 0 for good), and the structures on the right bump and push a tank at x 220..650 on path 33700..39600
# and at x 500..650 on path 52400..55400; a soft push moves a tank at x 16..53 to 228..462 on path 26000..33000. The
# four lanes are 250 apart and inside x -600..150, clear of all these. The first three lanes hold the three tanks of
# the intro from x 0, 250 and 500, which all have to move -600; the fourth moves -505 from 655.
FOUR_TANK_LANES = (-600, -350, -100, 150)
FOUR_TANK_PERIOD = 240


FOUR_TANK_INTRO = 270  # the first lockstep frame the Landmasters drive (state 3); sticks before it do nothing


def four_tank_pulse(delta):
    """(frames of full stick, stick) that move a tank `delta` across the track: about 10.3 a frame for each frame the
    stick is held, plus 13, which the coast after the release adds (from traces: 0 to 57 frames of stick)."""
    size = abs(int(delta))
    if size == 0:
        return 0, 0
    return max(4, int(round((size - 13) / 10.3))), (60 if delta > 0 else -60)


def four_tank_script(players, intro=False, initial=None, start=JOIN_FRAME, period=FOUR_TANK_PERIOD,
                     lanes=FOUR_TANK_LANES):
    """Four tanks in FOUR_TANK_LANES (#329, #345). `intro`: steer from frame 0 into the lanes (the probe run's intro
    would bump a tank left at x 10 on path 11300..12000). `initial`: the x each tank is at on `start` (None: already in
    its lane). From `start` the lane order turns by one every `period` frames (player k leftmost in turn, and the
    rightmost the turn before), so each tank is an edge tank for two turns in four, the only ones the mabomb probe's
    blast case can use (the others 250 or more away; the blast 700 across is 950 from the nearest)."""
    pulses = [[] for _ in range(players)]
    lanes = tuple(lanes)

    def add(player, frame, delta):
        frames, stick = four_tank_pulse(delta)
        if frames > 0:
            pulses[player].append((frame, frame + frames, stick))

    if intro:
        for player in range(players):
            add(player, FOUR_TANK_INTRO, lanes[player] - (0, 250, 500, 700)[player])
    if initial is not None:
        for player in range(players):
            add(player, start, lanes[player] - initial[player])
    k = 1
    while True:
        first = start + k * period
        if first > 9500:
            break
        for player in range(players):
            before = (player - (k - 1)) % players
            now = (player - k) % players
            if before < len(lanes) and now < len(lanes):
                add(player, first, lanes[now] - lanes[before])
        k += 1

    def script(frame, player):
        for first, end, stick in pulses[player]:
            if first <= frame < end:
                return 0, stick, 0
        return 0, 0, 0
    return script


# #329: the four-tank mabomb run. The probe places a bomb, beam, shot, roll or blast on each tank in turn; a target
# needs every other tank 250 or more away (strictly), the blast also one side of it. The walls at x = +-700 and the
# scenery bump a tank and add to its bump offset for good, which makes the probe's `front` 0 for that tank; so no tank
# is held at an edge where the bump zone is, and no tank is bumped during the probe's 40 cases. One tank is sent out
# at a time (one probe case per turn of 58 frames, the target order of the probe) while the other three wait against
# the left clamp at -700 (clear of walls and structures until path 45650, and the left clamp bends a knocked tank back).
# The intro lanes keep all four tanks clear of the intro bumps (x -20..30 near path 11350, 680..700 near 12450 and
# 18150, -700..-660 near 13100 and 18950). For path 45650..50600 the left clamp is blocked, so from path about 45200
# the next target waits at +135 and the others at -170, both clear there; all drive back to -700 for path about 52000.
# The turn at path about 59300..59500 stays pinned, where the scenery reaches to -380.
FOUR_TANK_BOMBS_INTRO = 270
FOUR_TANK_BOMBS_LANES = (-110, 160, 430, 700)
FOUR_TANK_BOMBS_JOIN = 1700
FOUR_TANK_BOMBS_ROT = 1860          # all at -700 by now, wherever the intro left them
FOUR_TANK_BOMBS_TURN = 58           # one probe case (40 frames after the hit) per turn
FOUR_TANK_BOMBS_OUT_LONG = 44       # out tank ends near -374, 326 from the stack
FOUR_TANK_BOMBS_PARK = 3310         # 1860 + 58 * 25: start of turn 25, before path 45650
FOUR_TANK_BOMBS_PARK_OUT_L = 93     # the next target to +135
FOUR_TANK_BOMBS_PARK_STAY_L = 64    # the three stack tanks to -170
FOUR_TANK_BOMBS_PARK_BACK_L = 32    # the tank still out (near -374) to -170
FOUR_TANK_BOMBS_PARK_END = 3720     # path about 51400: the left clamp is clear again
FOUR_TANK_BOMBS_RESUME = 3860       # all at -700 again
FOUR_TANK_BOMBS_FREEZE = (4382,)    # turn start frames held at -700 (scenery at path 59300..59500)


def four_tank_bombs(players=4):
    """For `players` tanks in the mabomb probe: see the block above."""
    pulses = [[] for _ in range(players)]

    def hold(player, first, last, stick):
        if last > first:
            pulses[player].append((first, last, stick))

    def add_turns(start, stop):
        k = 0
        while start + k * FOUR_TANK_BOMBS_TURN < stop:
            first = start + k * FOUR_TANK_BOMBS_TURN
            last = min(first + FOUR_TANK_BOMBS_TURN, stop)
            for player in range(players):
                if player == k % players and first not in FOUR_TANK_BOMBS_FREEZE:
                    hold(player, first, first + FOUR_TANK_BOMBS_OUT_LONG, 60)
                else:
                    hold(player, first, last, -60)
            k += 1

    for player in range(players):
        frames, stick = four_tank_pulse(FOUR_TANK_BOMBS_LANES[player] - (0, 250, 500, 700)[player])
        hold(player, FOUR_TANK_BOMBS_INTRO, FOUR_TANK_BOMBS_INTRO + frames, stick)
        hold(player, FOUR_TANK_BOMBS_JOIN, FOUR_TANK_BOMBS_ROT, -60)
    add_turns(FOUR_TANK_BOMBS_ROT, FOUR_TANK_BOMBS_PARK)
    last_out = ((FOUR_TANK_BOMBS_PARK - FOUR_TANK_BOMBS_ROT) // FOUR_TANK_BOMBS_TURN - 1) % players
    next_out = (last_out + 1) % players
    for player in range(players):
        if player == next_out:
            length, stick = FOUR_TANK_BOMBS_PARK_OUT_L, 60
        elif player == last_out:
            length, stick = FOUR_TANK_BOMBS_PARK_BACK_L, 60
        else:
            length, stick = FOUR_TANK_BOMBS_PARK_STAY_L, 60
        hold(player, FOUR_TANK_BOMBS_PARK, FOUR_TANK_BOMBS_PARK + length, stick)
        hold(player, FOUR_TANK_BOMBS_PARK_END, FOUR_TANK_BOMBS_RESUME, -60)
    add_turns(FOUR_TANK_BOMBS_RESUME, 9500)

    def script(frame, player):
        for first, end, stick in pulses[player]:
            if first <= frame < end:
                return 0, stick, 0
        return 0, 0, 0
    return script


def apart_in_turn(players, period=150):
    """For `players` Landmasters (#329): for `period` frames at a time one tank steers to the left edge of the track
    and every other to the right, each tank in its turn, so that each is far across the track from all the others for
    a part of every round. sway and sway_apart do not part three or four tanks by 250 (macbeth_bombs_three placed 11
    of its 30 cases with sway_apart). Four tanks use four_tank_bombs, in lanes clear of the walls and the structures
    (the edges bump a tank, and a bump moves its world z, which the mabomb probe's `front` refuses)."""
    if players == 4:
        return four_tank_bombs(players)

    def script(frame, player):
        if frame < JOIN_FRAME:
            return 0, 0, 0
        return 0, (-60 if (frame // period) % players == player else 60), 0
    return script


AIM_LINE = re.compile(r"(shot|missile) level=(\d+) frame=(\d+) .*player=(-?\d+)(?: |$)")  # #345: places after it


def aim_rows(path):
    """(kind, level, frame, player, line) of every line of an aim trace (src/port/coop/test/aim_trace.h)."""
    rows = []
    if path.exists():
        for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
            match = AIM_LINE.match(line)
            if match:
                rows.append((match.group(1), int(match.group(2)), int(match.group(3)), int(match.group(4)), line))
    return rows


def aim_traces(folder, players):
    """{game name: its aim trace} for a session of `players` games, the old files removed (the trace appends), and the
    env of each client that names its own."""
    folder.mkdir(parents=True, exist_ok=True)
    traces = {name: folder / f"{name}-aim.txt" for name in ["host"] + [f"client{n}" for n in range(players - 1)]}
    for path in traces.values():
        if path.exists():
            path.unlink()
    return traces, [{"SF64_COOP_AIM_TRACE": str(traces[f"client{n}"])} for n in range(players - 1)]


def sc_aim(args, folder, players=2):
    """Enemies aim at the nearest human (#193). The trace watches the shots and does not ask the aim code, so a build
    with every enemy aiming at player 0 fails here. With more than two players (#329) each steers apart from the
    others (sway_apart) and some shot or missile has to fly at each of them."""
    traces, client_envs = aim_traces(folder, players)
    games = run_short(args, folder, script=sway if players == 2 else sway_apart(players), frames=AIM_FRAMES,
                      host_env={"SF64_COOP_AIM_TRACE": str(traces["host"])}, client_envs=client_envs, players=players)
    frames = compare_all(games, AIM_FRAMES)
    ours = aim_rows(traces["host"])
    n = len(same_trace(games, lambda game: [row[4] for row in aim_rows(traces[game.name])], "aim traces"))
    at = {player: sum(1 for row in ours if row[3] == player) for player in (-1, *range(players))}
    text = ", ".join(f"{at[player]} at player {player}" for player in range(players - 1, -1, -1))
    missed = [player for player in range(1, players) if at[player] == 0]
    expect(not missed, f"no enemy shot or missile flew at player {', '.join(str(p) for p in missed)}: {text}, "
                       f"{at[-1]} at nobody")
    nearest = w14_aim_check(w14_aim_story(w14_shot_rows(traces["host"])[:sum(1 for r in ours[:n] if r[0] == "shot")],
                                          players), players)
    return (f"same hash on {frames} frames; shots or missiles: {text}, {at[-1]} at nobody; {n} trace lines alike; "
            f"{nearest}")


# ---- #345: the player a shot flies at is the nearest to its start ----
#
# Since #345 a `shot` line of the aim trace holds the shot's start, its direction and every player's place
# (src/port/coop/test/aim_trace.h). func_effect_8007E6B8 (src/engine/fox_effect.c), behind Effect_EnemyLaser, aims at
# the place of CoopAim_Nearest of the shot's start (src/port/coop/game/aim.c): the nearest by straight-line distance of
# player 0 and the players that fly, a tie to the lower index. w14_aim_story judges each shot line by that rule where
# the line can tell, and counts the others by why it cannot:
# - nobody: a shot at nobody (player=-1: straight ahead, at a camera, at a moved point) says nothing about a pick;
# - spread: a Sector Y robot's spread shot (354 with its syrobot line) and the Granga's plasma (376 in Corneria) aim at
#   a point moved around the nearest human; sy_robot_spread and granga_spread judge those;
# - near: a line that passes the player's place more than W14_AIM_EXACT degrees off was aimed at a point near it, not
#   at it (Corneria's EVACT_8 moves player 0 by up to 150 in x and y for its shot, src/engine/fox_enmy2.c);
# - tie: two players nearly as far from the start (W14_AIM_TIE): the printed places cannot tell the tie rule;
# - scatter: a shot at a player after the first while player 0 was the nearer, by less than EVACT_8's scatter can
#   move it: such a shot aimed at the nearest of the moved places, and the trace does not name the shooter.
# Every other shot at a player's place has to be at the nearest. Not the rule here: a boss keeps its target (#213)
# and works out its own aim, and a Macbeth turret fires at the nearest in its window (#302); the aim scenario's
# Corneria rails hold neither, and a run with them would need the shooter, which the trace does not give.
W14_AIM_EXACT = 0.05  # degrees: the 43 shots at a player of aim and aim_four (#345) were all within 0.00005
W14_AIM_TIE = 0.5  # distance under which the printed places (3 decimals) do not tell the nearer of two players
W14_AIM_SCATTER = 150.0  # EVACT_8 moves player 0 by RAND_FLOAT_CENTERED(300.0f) in x and in y
W14_LEVEL_CORNERIA = 0  # include/sf64level.h


def w14_shot_rows(path):
    """The shot lines of an aim trace: one dict per line, in order (w14_shot_lines)."""
    if not path.exists():
        return []
    return w14_shot_lines(path.read_text(encoding="utf-8", errors="replace").splitlines())


def w14_shot_lines(lines):
    """The shot lines of the lines of an aim trace: one dict per line, in order. row["start"] is None for a line
    without places (a build before #345). row["robot"] is True for a shot with a syrobot line of the same frame and
    start."""
    rows = []
    robots = set()
    for line in lines:
        if line.startswith("syrobot "):
            f = dict(kv.split("=", 1) for kv in line.split()[1:])
            robots.add((f["frame"], f["start"]))
    for line in lines:
        if not line.startswith("shot "):
            continue
        f = dict(kv.split("=", 1) for kv in line.split()[1:])
        row = {"level": int(f["level"]), "frame": int(f["frame"]), "id": int(f["id"]), "player": int(f["player"]),
               "start": None, "line": line}
        if "start" in f:
            row["start"] = tuple(float(v) for v in f["start"].split(","))
            row["dir"] = tuple(float(v) for v in f["dir"].split(","))
            row["players"] = sorted(int(key[1:]) for key in f if re.fullmatch(r"p\d", key))
            for n in row["players"]:
                p = f[f"p{n}"].split(",")
                row[f"p{n}"] = tuple(float(v) for v in p[:3])
                row[f"flies{n}"] = n == 0 or p[3] == "1"
            row["robot"] = (f["frame"], f["start"]) in robots
        rows.append(row)
    return rows


def w14_off(row, n):
    """Degrees between the shot's direction and the line from its start to player n."""
    to = [a - b for a, b in zip(row[f"p{n}"], row["start"])]
    length = math.hypot(*to) * math.hypot(*row["dir"])
    if length <= 0.0:
        return 180.0
    cosine = sum(a * b for a, b in zip(to, row["dir"])) / length
    return math.degrees(math.acos(max(-1.0, min(1.0, cosine))))


def w14_aim_story(rows, players):
    """Counts over the shot lines: see the comment above. count["judged"] is per player, count["wrong"] the lines of
    shots at a player's place that was not the nearest."""
    count = {"lines": len(rows), "old": 0, "nobody": 0, "spread": 0, "near": 0, "tie": 0, "scatter": 0,
             "judged": [0] * players, "wrong": []}
    for row in rows:
        n = row["player"]
        if row["start"] is None:
            count["old"] += 1
            continue
        expect(row["players"] == list(range(players)),
               f"a shot line holds players {row['players']}, the session has {players}: `{row['line']}`")
        if n < 0:
            count["nobody"] += 1
            continue
        if (row["id"] == 354 and row["robot"]) or (row["id"] == 376 and row["level"] == W14_LEVEL_CORNERIA):
            count["spread"] += 1
            continue
        if w14_off(row, n) > W14_AIM_EXACT:
            count["near"] += 1
            continue
        flying = [m for m in range(players) if row[f"flies{m}"]]
        if n not in flying:
            count["wrong"].append(f"{row['line']} (player {n} does not fly)")
            continue
        far = {m: math.dist(row[f"p{m}"], row["start"]) for m in flying}
        nearest = min(flying, key=lambda m: (far[m], m))
        # Within W14_AIM_TIE of the nearest the printed places do not tell which the game found nearer.
        if far[n] - far[nearest] < W14_AIM_TIE and (nearest != n or any(
                far[m] - far[n] < W14_AIM_TIE for m in flying if m != n)):
            count["tie"] += 1
            continue
        if nearest == n:
            count["judged"][n] += 1
            continue
        # Player 0 the nearer: EVACT_8 may have moved it away for this shot. n has to be the nearest of the others,
        # which stayed where they are, and no nearer than player 0 can be with the scatter.
        others = [m for m in flying if m not in (0, n)]
        if nearest == 0 and all(far[n] < far[m] for m in others):
            x, y, z = row["p0"]
            moved = max(math.dist((x + dx, y + dy, z), row["start"])
                        for dx in (-W14_AIM_SCATTER, W14_AIM_SCATTER) for dy in (-W14_AIM_SCATTER, W14_AIM_SCATTER))
            if far[n] < moved:
                count["scatter"] += 1
                continue
        count["wrong"].append(f"{row['line']} (player {nearest} was the nearest, {far[n] - far[nearest]:.1f} nearer)")
    return count


def w14_aim_check(count, players):
    """The check of aim on w14_aim_story's counts; raises Fail. Returns its text."""
    judged = count["judged"]
    text = (f"{sum(judged)} shots at a player's place, each at the nearest human to its start (players "
            f"{'/'.join(str(n) for n in range(players))}: {'/'.join(str(v) for v in judged)}); not judged: "
            f"{count['nobody']} at nobody, {count['spread']} spread around a human, {count['near']} near a human but "
            f"not at its place, {count['tie']} at a near tie, {count['scatter']} that may be Corneria's scatter of "
            f"player 0 (EVACT_8)")
    expect(count["old"] == 0, f"{count['old']} of {count['lines']} shot lines hold no places: a build before the "
                              f"shot line of #345 (src/port/coop/test/aim_trace.h) cannot say whom a shot was for")
    expect(not count["wrong"], f"{len(count['wrong'])} shots flew at a human who was not the nearest to their start, "
                               f"first `{count['wrong'][0] if count['wrong'] else ''}`: {text}")
    expect(sum(judged[1:]) > 0, f"no shot at a player after the first could be judged: {text}")
    return text


def boost_of_player_1(frame, player):
    """sway, and player 1 alone holds boost (C-left) for BOOST_FRAMES frames from BOOST_AT. Player 0 never does."""
    button, x, y = sway(frame, player)
    if player == 1 and BOOST_AT <= frame < BOOST_AT + BOOST_FRAMES:
        button |= BUTTON_C_LEFT
    return button, x, y


def sc_boost(args, folder):
    """#194: on the rails any player's boost speeds the level for everyone. Player 1 boosts, player 0 does not."""
    host, client = run_short(args, folder, script=boost_of_player_1)
    frames = compare(host, client, SHORT_FRAMES)
    seen = []
    for game in (host, client):
        rows = [r for r in player_trace.parse(game.run / "trace.txt") if r.level == 0 and r.mode == 0
                and len(r.players) > 1 and r.players[1].state == 3 and not r.players[1].parked]
        before = sorted(r.pathvel for r in rows if r.frame < BOOST_AT and r.pathvel > 0)
        expect(len(before) > 50 and any(r.frame >= BOOST_AT for r in rows),
               f"{game.name}: only {len(before)} frames on the rails with both flying before the boost")
        base = before[len(before) // 2]
        window = [r for r in rows if BOOST_AT <= r.frame < BOOST_AT + BOOST_FRAMES + 40]
        top = max(r.pathvel for r in window)
        lead = min(r.players[1].camdist for r in window)
        # Player 0 does not press boost: inside the window his camDist stays where it was just before it (the level
        # intro pulls it forward earlier on, so the minimum over the whole run says nothing).
        own_before = sorted(r.players[0].camdist for r in rows if BOOST_AT - 60 <= r.frame < BOOST_AT)
        own_base = own_before[len(own_before) // 2] if own_before else 0.0
        own = min(r.players[0].camdist for r in window)
        expect(lead < -100, f"{game.name}: player 1 did not boost, camDist only {lead}")
        expect(top > base + 15, f"{game.name}: level speed {base} before, {top} at most while player 1 boosts")
        expect(own > own_base - 10, f"{game.name}: player 0 boosted too, camDist {own} against {own_base} before")
        seen.append((base, top, [(r.frame, r.pathvel) for r in rows]))
    # A game can run a few frames past `done` before it is stopped, so compare the frames both traces hold.
    ours, theirs = dict(seen[0][2]), dict(seen[1][2])
    common = sorted(set(ours) & set(theirs))
    expect(len(common) > 50 and all(ours[f] == theirs[f] for f in common),
           f"the two games do not have one level speed ({len(common)} common frames)")
    return (f"same hash on {frames} frames; level speed {seen[0][0]:.1f} -> {seen[0][1]:.1f} in both games while only "
            f"player 1 boosts")


RETURN_FRAMES = 150  # COOP_RETURN_FRAMES, src/port/coop/game/players.c: decision 0007 rule 4
RETURN_SHIELDS = 255  # Play_GetMaxShields without three gold rings: full
RETURN_BOMBS = 3  # as player 0 gets after a death
FOX_BOMBS = 6  # poked into player 0 first, with `shields` of the plan, so a return that copies player 0's numbers shows
# Level frames; a poke lands after its frame (view_trace.h). Rails: the pool is set to 1, player 1 goes down twice, a
# life comes in while it waits at pool 0. All-range: the same after L (gDebugJumpToAllRange) at `jump`. Granga's fight
# takes about 140 of player 0's shields in the 1000 frames after `pool` there, so he starts it higher.
RETURN_PLANS = {
    "rails": {"pool": JOIN_FRAME + 50, "downs": (JOIN_FRAME + 100, JOIN_FRAME + 400), "life": JOIN_FRAME + 800,
              "frames": SHORT_FRAMES, "jump": None, "shields": 160},
    "all-range": {"pool": JOIN_FRAME + 650, "downs": (JOIN_FRAME + 700, JOIN_FRAME + 1000), "life": JOIN_FRAME + 1400,
                  "frames": JOIN_FRAME + 1600, "jump": JOIN_FRAME + 100, "shields": 230},
}


def return_pokes(plan):
    """SF64_COOP_VIEW_POKE for a plan: the same list on both games, so they stay one game."""
    pool = plan["pool"]
    pokes = [f"{pool}:0:lives:1", f"{pool}:0:shields:{plan['shields']}", f"{pool}:0:bombs:{FOX_BOMBS}"]
    pokes += [f"{down}:1:down:4" for down in plan["downs"]]
    pokes.append(f"{plan['life']}:0:lives:2")  # a life comes in: the waiting player takes one of the two
    return ",".join(pokes)


def run_return(args, folder, plan, pokes=None, both=None, level=None, script=None):
    """Both games through one plan, with sway (and L at plan['jump']). Returns the two, stopped."""
    folder.mkdir(parents=True, exist_ok=True)
    frames = plan["frames"]
    feed = folder / "feed.txt"
    jump = plan["jump"]
    script = script or sway
    write_feed(feed, frames + 16, press(script, {(jump, 0)}, BUTTON_L) if jump is not None else script)
    config = {"CVars": {"gDebugJumpToAllRange": 1}} if jump is not None else None
    pokes = pokes or return_pokes(plan)
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(frames), "SF64_COOP_VIEW_POKE": pokes,
           **(both or {})}
    traces = {name: folder / f"{name}-view.txt" for name in ("host", "client0")}
    for path in traces.values():
        if path.exists():
            path.unlink()
    host_env = {"SF64_COOP_VIEW_TRACE": str(traces["host"])}
    if level is not None:
        host_env["SF64_COOP_JOIN_LEVEL"] = str(level)
    host, client = session(args, folder, host_env=host_env,
                           client_env={"SF64_COOP_VIEW_TRACE": str(traces["client0"])}, both=env, config=config)
    try:
        wait_for([host, client], "done", 900)
    finally:
        host.close()
        client.close()
    return host, client, traces


def check_return(game, view_path, plan, section):
    """What one game shows of the plan, from its player trace and view trace. Returns a line for the summary."""
    rows = [r for r in player_trace.parse(game.run / "trace.txt") if r.level == 0 and len(r.players) > 1]
    by_frame = {r.frame: r for r in rows}
    view = view_check.read_trace(1, view_path).by_frame
    mode = player_trace.ALL_RANGE if section == "all-range" else player_trace.ON_RAILS
    found = []

    def parked_from(frame):
        later = [r for r in rows if r.frame > frame and r.players[1].parked]
        return later[0].frame if later else None

    def back_from(frame):
        later = [r for r in rows if r.frame > frame and not r.players[1].parked]
        return later[0].frame if later else None

    def pool(frame):
        return view[frame].players[0].lives if frame in view else None

    def due_from(frame):
        """A return is due on the first frame from `frame` on that player 0 is ACTIVE: in all-range a U-turn waits."""
        due = [r.frame for r in rows if r.frame >= frame and r.players[0].state == player_trace.ACTIVE]
        return due[0] if due else None

    for n, poke in enumerate(plan["downs"]):
        before = by_frame.get(poke)
        expect(before is not None and before.mode == mode and not before.players[1].parked
               and before.players[1].state == player_trace.ACTIVE,
               f"{game.name}: player 1 does not fly {section} at frame {poke}, where it is poked down: "
               f"{before.players[1] if before else 'no row'}")
        down = parked_from(poke)
        expect(down == poke + 1, f"{game.name}: player 1 went down at frame {down}, want {poke + 1}")
        back = back_from(down)
        # Drawn on the frame it goes down, as since WP-11 (NOTES.md, #9): Player_Update sets draw after Player_Down.
        out = [r for r in rows if down < r.frame < (back if back is not None else rows[-1].frame + 1)]
        drawn = [r.frame for r in out if r.players[1].draw != 0]
        expect(not drawn, f"{game.name}: player 1 drawn while out, first at frame {drawn[0] if drawn else None}")
        if n == 0:
            due = due_from(down + RETURN_FRAMES)
            expect(back is not None, f"{game.name}: player 1 went down at frame {down} and never came back "
                                     f"(pool {pool(down)}, trace to frame {rows[-1].frame})")
            expect(back == due, f"{game.name}: player 1 back at frame {back}, want {due} ({RETURN_FRAMES} after the "
                                f"down at {down}, on a frame player 0 is ACTIVE)")
            r = by_frame[back]
            p0, p1 = r.players[0], r.players[1]
            offset = (p1.x - p0.x, p1.y - p0.y, p1.z - p0.z)
            expect(abs(offset[0] - 250) < 0.2 and abs(offset[1] - 80) < 0.2 and abs(offset[2]) < 0.2,
                   f"{game.name}: player 1 back at {offset} from player 0, want (250, 80, 0)")
            expect(p1.shields == RETURN_SHIELDS and p1.state == player_trace.ACTIVE,
                   f"{game.name}: player 1 back with shields {p1.shields}, state {p1.state}")
            v = view[back].players
            expect(pool(back - 1) == 1 and pool(back) == 0,
                   f"{game.name}: pool {pool(back - 1)} before the return, {pool(back)} after, want 1 and 0")
            expect(v[1].bombs == RETURN_BOMBS and v[1].lives == 0,
                   f"{game.name}: player 1 back with {v[1].bombs} bombs and lives slot {v[1].lives}")
            expect(v[0].bombs == FOX_BOMBS, f"{game.name}: player 0 has {v[0].bombs} bombs, not the poked {FOX_BOMBS}")
            found.append(f"down {down}, back {back} ({back - down} out) beside player 0, shields {p1.shields}, "
                         f"bombs {v[1].bombs}, pool 1 -> 0")
        else:
            life = plan["life"]
            due = due_from(life + 1)
            expect(pool(down) == 0, f"{game.name}: pool {pool(down)} at the second down, want 0")
            expect(back == due, f"{game.name}: player 1 back at frame {back}, want {due}: a life came in after {life}")
            expect(back - down > RETURN_FRAMES, f"{game.name}: back after {back - down} frames at pool 0")
            expect(pool(back) == 1 and by_frame[back].players[1].shields == RETURN_SHIELDS,
                   f"{game.name}: pool {pool(back)} after the return, want 1 (2 came in, 1 spent)")
            found.append(f"down {down} at pool 0, out {back - down} frames until a life came in, back {back}, pool 2 -> 1")
    return "; ".join(found)


PLAYERSTATE_DOWN = 4  # include/sf64player.h
FOX_DOWN_PLAN = {"pool": JOIN_FRAME + 50, "downs": (JOIN_FRAME + 100,), "fox": JOIN_FRAME + 110, "life": None,
                 "frames": SHORT_FRAMES, "jump": None, "shields": 160}


def sc_return_fox_down(args, folder):
    """0007 rule 3 in a level not open for the refill: player 0 down with a return waiting. Corneria is open since the
    refill was built, so the run closes it (SF64_COOP_TEST_FOX_REFILL_OFF, src/port/coop/test/switches.h)."""
    plan = FOX_DOWN_PLAN
    pokes = f"{plan['pool']}:0:lives:1,{plan['downs'][0]}:1:down:4,{plan['fox']}:0:down:4"
    host, client, traces = run_return(args, folder, plan, pokes, both={"SF64_COOP_TEST_FOX_REFILL_OFF": "1"})
    frames = compare(host, client, plan["frames"])
    lines = []
    for game in (host, client):
        rows = [r for r in player_trace.parse(game.run / "trace.txt") if r.level == 0 and len(r.players) > 1]
        restart = next((n for n in range(1, len(rows)) if rows[n].frame < rows[n - 1].frame), None)
        expect(restart is not None, f"{game.name}: the level did not restart after player 0 went down")
        before, after = rows[:restart], rows[restart:]
        view = view_check.read_trace(1, traces[game.name]).rows
        view_restart = next((n for n in range(1, len(view)) if view[n].frame < view[n - 1].frame), None)
        expect(view_restart is not None, f"{game.name}: the view trace has no restart")
        view_before, view_after = view[:view_restart], view[view_restart:]
        down = next((r.frame for r in before if r.frame > plan["downs"][0] and r.players[1].parked), None)
        fox = next((r.frame for r in before if r.frame > plan["fox"] and r.players[0].state == PLAYERSTATE_DOWN), None)
        expect(down == plan["downs"][0] + 1 and fox == plan["fox"] + 1,
               f"{game.name}: player 1 down at {down}, player 0 at {fox}")
        back = [r.frame for r in before if r.frame > down and not r.players[1].parked]
        expect(not back, f"{game.name}: player 1 came back at frame {back[0] if back else None} with player 0 down")
        last = before[-1].frame
        joined = next((r for r in after if not r.players[1].parked), None)
        flies = next((r for r in after if r.players[0].state == player_trace.ACTIVE), None)
        expect(joined is not None and flies is not None and joined.frame == flies.frame,
               f"{game.name}: after the restart player 1 joined at {joined.frame if joined else None}, player 0 flies "
               f"from {flies.frame if flies else None}")
        pools = (view_before[-1].players[0].lives, view_after[-1].players[0].lives, view_after[-1].players[1].lives)
        expect(pools == (0, 0, 0), f"{game.name}: pool {pools[0]} before the restart, {pools[1]} at the end, player "
                                   f"1's slot {pools[2]}; want 0, 0, 0 (player 0's death took the one life)")
        lines.append(f"player 1 down {down}, player 0 down {fox}, due {down + RETURN_FRAMES}, level restarted after "
                     f"frame {last}; player 1 out until then, joined with player 0 on restart frame {joined.frame}, "
                     f"pool 1 -> 0 by player 0's death only")
    expect(lines[0] == lines[1], f"the games differ: host {lines[0]}, client {lines[1]}")
    return f"same hash on {frames} frames; {lines[0]}"


# Decision 0007 rule 3, Corneria (rule 12): player 0 is poked down twice with lives in the pool, then once at pool 0.
# `end` leaves the last one FOX_REFILL_TAIL frames: long enough to see player 0 go down and player 1 park, short of
# the fade and the game over that follow (Cutscene_KillPlayer comes 20 frames or more after the down, the fade 70
# after that).
FOX_REFILL_TAIL = 40
FOX_REFILL_POOL = 2
FOX_REFILL_MERCY = 30  # COOP_RETURN_MERCY_FRAMES
FOX_REFILL_DOWN_LINES = (20090, 20091, 20092, 20318)  # what Cutscene_KillPlayer has the team say
FOX_REFILL_SFX_DOWN = 0x0900C010  # NA_SE_ARWING_DOWN, include/sfx.h: what Player_Down plays
FOX_REFILL_PLANS = {
    "rails": {"pool": JOIN_FRAME + 50, "downs": (JOIN_FRAME + 100, JOIN_FRAME + 400), "last": JOIN_FRAME + 900,
              "jump": None, "shields": 255},
    "all-range": {"pool": JOIN_FRAME + 650, "downs": (JOIN_FRAME + 700, JOIN_FRAME + 1000), "last": JOIN_FRAME + 1400,
                  "jump": JOIN_FRAME + 100, "shields": 255},
}


# The other levels: name -> (LevelId of include/sf64level.h, section, the first frame both players fly with this
# file's seeds and feed; read from a run's player trace). One plan shape for all: the pool is set 20 frames after that,
# with both at full shields, player 0 is poked down after 60 and 260 frames and, at pool 0, after 460.
FOX_REFILL_LEVELS = {
    "meteo": (1, "rails", 853), "sector_x": (2, "rails", 343), "area_6": (3, "rails", 542),
    "sector_y": (5, "rails", 611), "venom_1": (6, "rails", 302), "solar": (7, "rails", 631),
    "zoness": (8, "rails", 272), "fortuna": (14, "all-range", 266), "katina": (16, "all-range", 262),
    "bolse": (17, "all-range", 272), "sector_z": (18, "all-range", 802), "venom_2": (19, "all-range", 622),
    # The Landmaster and the Blue Marine: their own down sites (Tank_UpdateOnRails, Player_UpdateOnRails).
    "macbeth": (11, "rails", 264), "titania": (12, "rails", 602), "aquas": (13, "rails", 546),
}
# radioDamageTimer of a poke. It counts down in every state and the down is only tested while player 0 is ACTIVE, so in
# all-range it has to outlast a U-turn (about 110 frames) that a poke can fall into.
FOX_REFILL_TIMER = {"rails": 4, "all-range": 150}


def fox_refill_level_plan(name):
    level, section, join = FOX_REFILL_LEVELS[name]
    return {"level": level, "section": section, "pool": join + 20, "downs": (join + 60, join + 260),
            "last": join + 460, "jump": None, "timer": FOX_REFILL_TIMER[section]}


def fox_refill_pokes(plan):
    pool = plan["pool"]
    pokes = [f"{pool}:0:lives:{FOX_REFILL_POOL}", f"{pool}:0:bombs:{FOX_BOMBS}", f"{pool}:1:bombs:{FOX_BOMBS}",
             f"{pool}:1:shields:255"]
    pokes.append(f"{pool}:0:shields:{RETURN_SHIELDS}")
    pokes += [f"{down}:0:down:{plan.get('timer', 4)}" for down in plan["downs"] + (plan["last"],)]
    return ",".join(pokes)


def fox_refill_check(game, view_path, plan, section):
    """What one game shows of a fox_refill plan. Returns a line for the summary."""
    rows = [r for r in player_trace.parse(game.run / "trace.txt")
            if r.level == plan.get("level", 0) and len(r.players) > 1]
    by_frame = {r.frame: r for r in rows}
    trace = view_check.read_trace(1, view_path)
    view = trace.by_frame
    mode = player_trace.ALL_RANGE if section == "all-range" else player_trace.ON_RAILS
    frames = [r.frame for r in rows]
    expect(frames == sorted(set(frames)), f"{game.name}: the level restarted (the trace's frames go back)")
    found = []
    timer = plan.get("timer", 4)

    def refill_from(frame):
        """The first frame after `frame` on which the pool is one lower than on the frame before."""
        return next((f for f in sorted(view) if f > frame and f - 1 in view
                     and view[f].players[0].lives == view[f - 1].players[0].lives - 1), None)

    for n, poke in enumerate(plan["downs"]):
        # The poke is seen on the first frame player 0's ACTIVE update runs: the next one on the rails, after a U-turn
        # in all-range, where the down is not tested.
        at = refill_from(poke)
        pool = FOX_REFILL_POOL - n
        expect(at is not None and at <= poke + timer,
               f"{game.name}: no refill within {timer} frames of the poke at {poke} (pool then "
               f"{view[poke].players[0].lives if poke in view else None}, next change at {at})")
        expect(section != "rails" or at == poke + 1, f"{game.name}: refilled at {at}, want {poke + 1}")
        expect(by_frame[at].mode == mode, f"{game.name}: frame {at} is not {section}")
        before, after = view[at - 1].players, view[at].players
        expect((before[0].lives, after[0].lives) == (pool, pool - 1),
               f"{game.name}: pool {before[0].lives} -> {after[0].lives} at frame {at}, want {pool} -> {pool - 1}: "
               f"player 0 was not refilled (state {after[0].state}, shields {after[0].shields})")
        # Solar's heat takes a point on the same frame (Play_UpdateLevel, after the players).
        expect(RETURN_SHIELDS - 1 <= after[0].shields <= RETURN_SHIELDS and after[0].bombs == RETURN_BOMBS
               and after[0].state == 3,
               f"{game.name}: player 0 refilled with shields {after[0].shields}, bombs {after[0].bombs}, state "
               f"{after[0].state} at frame {at}")
        expect(by_frame[at].lasers[0] == 0, f"{game.name}: player 0's lasers {by_frame[at].lasers} after the refill")
        expect(view[at].guns[0] == (0.0, 0.0), f"{game.name}: player 0's guns {view[at].guns[0]} after the refill")
        # Player 1 is not touched: where it was plus a frame's flight, its own shields and bombs.
        p1b, p1a = by_frame[at - 1].players[1], by_frame[at].players[1]
        expect(not p1a.parked and p1a.state == player_trace.ACTIVE and p1a.draw != 0,
               f"{game.name}: player 1 parked or not flying at the refill, frame {at}")
        expect(abs(p1a.x - p1b.x) < 80 and abs(p1a.y - p1b.y) < 80,
               f"{game.name}: player 1 moved from {p1b.x, p1b.y} to {p1a.x, p1a.y} at the refill")
        # Its shields move by a frame's drain or heal at most (2, Player_UpdateShields): Granga hits it too.
        expect(after[1].bombs == FOX_BOMBS and abs(after[1].shields - before[1].shields) <= 2,
               f"{game.name}: player 1 has {after[1].bombs} bombs, shields {before[1].shields} -> {after[1].shields}")
        # Player 0 stays where it flies, and the path goes on.
        p0b, p0a = by_frame[at - 1].players[0], by_frame[at].players[0]
        expect(abs(p0a.x - p0b.x) < 80 and abs(p0a.y - p0b.y) < 80,
               f"{game.name}: player 0 moved from {p0b.x, p0b.y} to {p0a.x, p0a.y} at the refill")
        if section == "rails":
            later = by_frame[at + 30]
            expect(later.pathvel > 0 and later.path > by_frame[at].path,
                   f"{game.name}: the path stopped at the refill: {by_frame[at].path} -> {later.path}")
        found.append(f"refilled at {at}, pool {pool} -> {pool - 1}")

    # From the first poke to the last: player 0 never down, player 1 never parked, no fade, no down theme or line.
    first = plan["downs"][0]
    last = next((r.frame for r in rows if r.frame > plan["last"] and r.players[0].state == PLAYERSTATE_DOWN), None)
    expect(last is not None, f"{game.name}: player 0 did not go down after the last poke at {plan['last']}, at pool 0")
    span = [r for r in rows if first <= r.frame < last]
    bad = [(r.frame, r.players[0].state) for r in span if r.players[0].state not in player_trace.FLYING]
    expect(not bad, f"{game.name}: player 0 left its flight at {bad[:1]}")
    parked = [r.frame for r in span if r.players[1].parked]
    expect(not parked, f"{game.name}: player 1 parked at frame {parked[:1]} while player 0 was refilled")
    lines = sorted({r.radio_id for r in span if r.radio_id in FOX_REFILL_DOWN_LINES})
    expect(not lines, f"{game.name}: the team said {lines}, the lines of a player down")
    vspan = [v for v in trace.rows if first <= v.frame < last]
    faded = [v.frame for v in vspan if v.fill[3] != 0 and v.fill[:3] == (0, 0, 0)]
    expect(not faded, f"{game.name}: the screen faded to black at frame {faded[:1]}")
    theme = [v.frame for v in vspan if any(sfx == FOX_REFILL_SFX_DOWN for sfx, _ in v.sfx)]
    expect(not theme, f"{game.name}: the down sound played at frame {theme[:1]}")

    # At pool 0 the original rule: player 0 goes down, player 1 parks on the same frame, the life is not spent yet.
    row, v = by_frame.get(last), view.get(last)
    expect(row is not None and v is not None, f"{game.name}: no row at frame {last}")
    expect(v.players[0].lives == 0 and row.players[0].state == PLAYERSTATE_DOWN and row.players[1].parked,
           f"{game.name}: at pool {v.players[0].lives}, frame {last}: player 0 state {row.players[0].state}, player 1 "
           f"parked {row.players[1].parked}; want pool 0, DOWN and parked")
    expect("frames" not in plan or last < plan["frames"],
           f"{game.name}: the last down at {last} is past the {plan.get('frames')} frames compared")
    found.append(f"down at {last} at pool 0, player 1 parked with it")
    return "; ".join(found)


def fox_refill_in(args, folder, section, both=None):
    plan = dict(FOX_REFILL_PLANS[section])
    plan["frames"] = plan["last"] + FOX_REFILL_TAIL
    host, client, traces = run_return(args, folder, plan, fox_refill_pokes(plan), both=both)
    frames = compare(host, client, plan["frames"])
    lines = [fox_refill_check(game, traces[game.name], plan, section) for game in (host, client)]
    expect(lines[0] == lines[1], f"the games saw different refills: host {lines[0]}, client {lines[1]}")
    return f"same hash on {frames} frames; {lines[0]}; player 1 flew on, no fade, no restart"


def sc_fox_refill(args, folder):
    """Decision 0007 rule 3 on Corneria's rails: a life refills player 0 in place, the team flies on."""
    return fox_refill_in(args, folder, "rails")


def sc_fox_refill_all_range(args, folder):
    return fox_refill_in(args, folder, "all-range")


# A long flight with a deep pool: the feed does not dodge, so player 0 loses its shields to what the level throws at it
# (enemy fire, collisions, the boss) and is refilled each time. Frames from the level's start. Nothing here pokes
# player 0 down: every refill follows a hit of the level's own.
FOX_REFILL_LONG_POOL = 90
FOX_REFILL_LONG_WEAK = 24  # times player 0's shields are set to 1 (the view trace takes 32 pokes)
FOX_REFILL_LONG_FRAMES = {"rails": 9000, "all-range": 4000}
FOX_REFILL_LONG_MORE = {"sector_z": 4300}  # the first hit on player 0 in Sector Z comes at 4145; the level ends at 4380
FOX_REFILL_LONG_LEVELS = {"corneria": (0, "rails", JOIN_FRAME), **FOX_REFILL_LEVELS}


def fox_refill_long_story(game, view_path, level, end):
    """From one game, up to frame `end`: (refills of player 0, returns of player 1, frames by level mode, last frame)."""
    rows = [r for r in player_trace.parse(game.run / "trace.txt")
            if r.level == level and len(r.players) > 1 and r.frame < end]
    frames = [r.frame for r in rows]
    expect(frames == sorted(set(frames)), f"{game.name}: the level restarted (the trace's frames go back)")
    down = [(r.frame, r.players[0].state) for r in rows if r.players[0].state == PLAYERSTATE_DOWN]
    expect(not down, f"{game.name}: player 0 went down at frame {down[:1]} with lives in the pool")
    view = view_check.read_trace(1, view_path).by_frame
    by_frame = {r.frame: r for r in rows}
    refills, returns = [], []
    for f in sorted(view):
        if f - 1 not in view or f not in by_frame or f - 1 not in by_frame:
            continue
        if view[f].players[0].lives == view[f - 1].players[0].lives - 1:
            came_back = by_frame[f - 1].players[1].parked and not by_frame[f].players[1].parked
            (returns if came_back else refills).append(f)
            if not came_back:
                p = view[f].players[0]
                expect(p.state == 3 and p.shields >= RETURN_SHIELDS - 1 and p.bombs == RETURN_BOMBS,
                       f"{game.name}: a life went at frame {f} with player 0 in state {p.state}, shields {p.shields}")
    modes = {}
    for r in rows:
        modes[r.mode] = modes.get(r.mode, 0) + 1
    return refills, returns, modes, rows[-1].frame


def sc_fox_refill_long(args, folder):
    """Decision 0007 rule 12: a long flight per level (--levels, default all open ones) in which player 0 is refilled
    whenever the level itself takes its last shields, the two games equal on every frame."""
    names = args.levels or list(FOX_REFILL_LONG_LEVELS)
    done = []
    for name in names:
        expect(name in FOX_REFILL_LONG_LEVELS, f"no level {name}: {', '.join(FOX_REFILL_LONG_LEVELS)}")
        level, section, join = FOX_REFILL_LONG_LEVELS[name]
        plan = {"frames": FOX_REFILL_LONG_MORE.get(name, FOX_REFILL_LONG_FRAMES[section]), "jump": None}
        # And its shields are set to 1 now and then, so the next thing that hits it takes the last of them: the
        # level's own hit, with the timers a real hit leaves, on whatever frame it comes.
        step = (plan["frames"] - join - 100) // FOX_REFILL_LONG_WEAK
        pokes = ",".join([f"{join + 20}:0:lives:{FOX_REFILL_LONG_POOL}"] +
                         [f"{join + 100 + n * step}:0:shields:1" for n in range(FOX_REFILL_LONG_WEAK)])
        host, client, traces = run_return(args, folder / name, plan, pokes, level=level)
        frames = compare(host, client, plan["frames"])
        stories = [fox_refill_long_story(game, traces[game.name], level, plan["frames"]) for game in (host, client)]
        expect(stories[0][:3] == stories[1][:3], f"{name}: the games differ: host {stories[0]}, client {stories[1]}")
        refills, returns, modes, _ = stories[0]
        expect(refills, f"{name}: player 0 never lost its shields in {plan['frames']} frames, so nothing was shown")
        where = ", ".join(f"{count} frames {'all-range' if mode == player_trace.ALL_RANGE else 'on rails'}"
                          for mode, count in sorted(modes.items()))
        done.append(f"{name}: same hash on {frames} frames ({where}); player 0 refilled {len(refills)} times (first "
                    f"{refills[0]}, last {refills[-1]}), never down, no restart; player 1 returned {len(returns)} times")
    return " | ".join(done)


def sc_fox_refill_levels(args, folder):
    """Decision 0007 rule 12: the same on the other levels that are open for the refill, or on --levels."""
    names = args.levels or list(FOX_REFILL_LEVELS)
    done = []
    for name in names:
        expect(name in FOX_REFILL_LEVELS, f"no level {name}: {', '.join(FOX_REFILL_LEVELS)}")
        plan = fox_refill_level_plan(name)
        plan["frames"] = plan["last"] + (plan["timer"] if plan["section"] == "all-range" else FOX_REFILL_TAIL)
        host, client, traces = run_return(args, folder / name, plan, fox_refill_pokes(plan), level=plan["level"])
        frames = compare(host, client, plan["frames"])
        lines = [fox_refill_check(game, traces[game.name], plan, plan["section"]) for game in (host, client)]
        expect(lines[0] == lines[1], f"{name}: the games saw different refills: host {lines[0]}, client {lines[1]}")
        done.append(f"{name}: same hash on {frames} frames; {lines[0]}")
    return " | ".join(done)


# Spike #183 (decision 0007 rule 13), with SF64_COOP_TEST_LEAD_SWAP on both games: at pool 0 player 0 is poked down
# while player 1 flies, so player 1's ship takes slot 0 (`swap`). A life comes in and the host's ship returns in slot 1
# (`life`). Slot 0 is poked down again at pool 0: the lead goes back (`back`). The last poke finds nobody else flying,
# so slot 0 goes down for good (`last`).
FOX_LEAD_SHIELDS = 135  # poked into player 1 first, so the ship in slot 0 after the swap is known by them
FOX_LEAD_BOMBS = 5
# radioDamageTimer of the last poke: it counts down in every state and the down is only tested while ACTIVE, so in
# all-range it has to outlast a U-turn (about 110 frames) that the poke can fall into.
FOX_LEAD_LAST_TIMER = 150
FOX_LEAD_PLANS = {
    "rails": {"pool": JOIN_FRAME + 50, "swap": JOIN_FRAME + 100, "life": JOIN_FRAME + 400, "back": JOIN_FRAME + 600,
              "last": JOIN_FRAME + 800, "jump": None},
    "all-range": {"pool": JOIN_FRAME + 650, "swap": JOIN_FRAME + 700, "life": JOIN_FRAME + 1000,
                  "back": JOIN_FRAME + 1200, "last": JOIN_FRAME + 1400, "jump": JOIN_FRAME + 100},
}


def fox_lead_level_plan(name):
    """The swap on another level: only where player 0 flies the rails, where a poke is seen on the next frame."""
    level, section, join = FOX_REFILL_LEVELS[name]
    expect(section == "rails", f"{name}: the lead swap plan is for the rails")
    # sway is silent before JOIN_FRAME, Corneria's; here it starts when both fly in this level.
    return {"level": level, "pool": join + 20, "swap": join + 160, "life": join + 360, "back": join + 560,
            "last": join + 760, "jump": None, "script": lambda frame, player: sway(frame + JOIN_FRAME - join, player)}


def fox_lead_pokes(plan):
    pool = plan["pool"]
    return ",".join([f"{pool}:0:lives:0", f"{pool}:0:bombs:{FOX_BOMBS}", f"{pool}:1:bombs:{FOX_LEAD_BOMBS}",
                     f"{plan['swap'] - 1}:1:shields:{FOX_LEAD_SHIELDS}", f"{plan['swap'] - 1}:0:shields:200",
                     f"{plan['swap']}:0:down:4", f"{plan['life']}:0:lives:1", f"{plan['back'] - 1}:0:shields:200",
                     f"{plan['back'] - 1}:1:shields:200", f"{plan['back']}:0:down:4",
                     f"{plan['last']}:0:down:{FOX_LEAD_LAST_TIMER}"])


def fox_lead_check(game, view_path, plan, section):
    """What one game shows of a fox_lead plan. Returns a line for the summary (the same on both games)."""
    rows = [r for r in player_trace.parse(game.run / "trace.txt")
            if r.level == plan.get("level", 0) and len(r.players) > 1]
    by_frame = {r.frame: r for r in rows}
    view = view_check.read_trace(1, view_path).by_frame
    seat = 0 if game.name == "host" else 1
    frames = [r.frame for r in rows]
    expect(frames == sorted(set(frames)), f"{game.name}: the level restarted (the trace's frames go back)")

    def active_from(frame):
        later = [r.frame for r in rows if r.frame >= frame and r.players[0].state == player_trace.ACTIVE]
        return later[0] if later else None

    def local(frame):
        return view[frame].local

    # The swap: slot 0 holds player 1's ship, slot 1 is down, each game looks through the slot its person flies.
    at = active_from(plan["swap"] + 1)
    expect(at is not None and at in view, f"{game.name}: player 0 not ACTIVE after the poke at {plan['swap']}")
    before, after = view[at - 1].players, view[at].players
    expect(local(at - 1) == seat, f"{game.name}: local index {local(at - 1)} before the swap, want {seat}")
    expect(after[0].state == 3 and not after[0].parked and after[1].parked,
           f"{game.name}: at frame {at} slot 0 state {after[0].state}, slot 1 parked {after[1].parked}: no lead swap")
    # Solar's heat takes a point from slot 0 on the frame of the swap (Play_UpdateLevel, after the players).
    expect(0 <= before[1].shields - after[0].shields <= 1 and after[0].bombs == FOX_LEAD_BOMBS
           and after[1].bombs == FOX_BOMBS,
           f"{game.name}: after the swap slot 0 has shields {after[0].shields} (player 1 had {before[1].shields}), "
           f"bombs {after[0].bombs}/{after[1].bombs}")
    expect(after[0].lives == 0, f"{game.name}: pool {after[0].lives} after the swap, want 0")
    expect(local(at) == 1 - seat, f"{game.name}: local index {local(at)} after the swap, want {1 - seat}")
    expect(view[at].view == 0, f"{game.name}: looks through {view[at].view} after the swap, want slot 0")
    p1b, p0a = by_frame[at - 1].players[1], by_frame[at].players[0]
    expect(abs(p0a.x - p1b.x) < 80 and abs(p0a.y - p1b.y) < 80,
           f"{game.name}: slot 0 at {p0a.x, p0a.y} after the swap, player 1 was at {p1b.x, p1b.y}")
    found = [f"lead swap at {at}: slot 0 flies player 1's ship ({after[0].shields} shields), slot 1 down"]
    if section == "rails":
        later = by_frame[at + 60]
        expect(later.pathvel > 0 and later.path > by_frame[at].path,
               f"{game.name}: the path stopped at the swap: {by_frame[at].path} -> {later.path}")
        # Who steers slot 0: the two feeds steer against each other (sway), so slot 0's sideways movement goes with
        # player 0's stick before the swap and against it after.

        steer_of = plan.get("script", sway)

        def follows(first, last):
            total = 0.0
            for f in range(first, last):
                if f in by_frame and f + 1 in by_frame:
                    total += (by_frame[f + 1].players[0].x - by_frame[f].players[0].x) * steer_of(f, 0)[1]
            return total

        own, other = follows(at - 90, at - 1), follows(at + 2, at + 92)
        expect(own * other < 0, f"{game.name}: slot 0's steering did not change hands at the swap ({own:.0f} before, "
                                f"{other:.0f} after)")
        found.append("slot 0 follows the client's stick from then on, the path goes on")

    # A life comes in: the host's ship returns in slot 1, for that life.
    back = next((r.frame for r in rows if r.frame > at and not r.players[1].parked), None)
    due = active_from(max(plan["life"] + 1, at + RETURN_FRAMES))
    expect(back is not None and back == due, f"{game.name}: slot 1 back at {back}, want {due}")
    expect(view[back].players[1].shields >= RETURN_SHIELDS - 1 and view[back].players[0].lives == 0,  # Solar: heat
           f"{game.name}: slot 1 back with {view[back].players[1].shields} shields, pool {view[back].players[0].lives}")
    expect(local(back) == 1 - seat, f"{game.name}: local index {local(back)} after the return")
    found.append(f"the host's ship returned in slot 1 at {back} for the life")

    # The lead goes back at the second poke.
    again = active_from(plan["back"] + 1)
    expect(again is not None and view[again].players[1].parked and view[again].players[0].state == 3
           and local(again) == seat,
           f"{game.name}: at frame {again} slot 1 parked {view[again].players[1].parked}, slot 0 state "
           f"{view[again].players[0].state}, local index {local(again)}; want a second swap")
    found.append(f"swapped back at {again}")

    # Nobody else flies: slot 0 goes down as in the original.
    end = next((r.frame for r in rows if r.frame > plan["last"] and r.players[0].state == PLAYERSTATE_DOWN), None)
    expect(end is not None, f"{game.name}: slot 0 did not go down after the last poke at {plan['last']}; want DOWN, "
                            "nobody left to take the lead")
    row = by_frame[end]
    expect(row.players[0].state == PLAYERSTATE_DOWN and row.players[1].parked,
           f"{game.name}: at frame {end} slot 0 state {row.players[0].state}; want DOWN, nobody left to take the lead")
    span = [r for r in rows if plan["swap"] <= r.frame < end]
    bad = [(r.frame, r.players[0].state) for r in span if r.players[0].state not in player_trace.FLYING]
    expect(not bad, f"{game.name}: slot 0 left its flight at {bad[:1]}")
    expect(end < plan["frames"], f"{game.name}: the last down at {end} is past the {plan['frames']} frames compared")
    found.append(f"down for good at {end}")
    return "; ".join(found)


def fox_lead_in(args, folder, section):
    plan = dict(FOX_LEAD_PLANS[section])
    # In all-range the last down can wait for a U-turn to end, so the run goes on until past it.
    plan["frames"] = plan["last"] + (FOX_LEAD_LAST_TIMER if section == "all-range" else FOX_REFILL_TAIL)
    host, client, traces = run_return(args, folder, plan, fox_lead_pokes(plan), both={"SF64_COOP_TEST_LEAD_SWAP": "1"})
    frames = compare(host, client, plan["frames"])
    lines = [fox_lead_check(game, traces[game.name], plan, section) for game in (host, client)]
    expect(lines[0] == lines[1], f"the games saw different swaps: host {lines[0]}, client {lines[1]}")
    return f"same hash on {frames} frames; {lines[0]}"


def sc_fox_lead_swap(args, folder):
    """Spike #183: the lead role passes to a survivor at pool 0, on Corneria's rails. An experiment, not a rule. With
    --levels, the same on the rails of those levels instead (FOX_REFILL_LEVELS)."""
    if not args.levels:
        return fox_lead_in(args, folder, "rails")
    done = []
    for name in args.levels:
        expect(name in FOX_REFILL_LEVELS, f"no level {name}: {', '.join(FOX_REFILL_LEVELS)}")
        plan = fox_lead_level_plan(name)
        plan["frames"] = plan["last"] + FOX_REFILL_TAIL
        host, client, traces = run_return(args, folder / name, plan, fox_lead_pokes(plan),
                                          both={"SF64_COOP_TEST_LEAD_SWAP": "1"}, level=plan["level"],
                                          script=plan["script"])
        frames = compare(host, client, plan["frames"])
        lines = [fox_lead_check(game, traces[game.name], plan, "rails") for game in (host, client)]
        expect(lines[0] == lines[1], f"{name}: the games saw different swaps: host {lines[0]}, client {lines[1]}")
        done.append(f"{name}: same hash on {frames} frames; {lines[0]}")
    return " | ".join(done)


def sc_fox_lead_swap_all_range(args, folder):
    return fox_lead_in(args, folder, "all-range")


def return_in(args, folder, section):
    plan = RETURN_PLANS[section]
    host, client, traces = run_return(args, folder, plan)
    frames = compare(host, client, plan["frames"])
    lines = [check_return(game, traces[game.name], plan, section) for game in (host, client)]
    expect(lines[0] == lines[1], f"the games saw different returns: host {lines[0]}, client {lines[1]}")
    return f"same hash on {frames} frames; {lines[0]}"


def sc_return(args, folder):
    """#14: a player 2-4 who goes down comes back after RETURN_FRAMES for a life from the pool, at full shields."""
    return return_in(args, folder, "rails")


def sc_return_all_range(args, folder):
    return return_in(args, folder, "all-range")
LASER_AT = 1900  # feed frame a laser item appears in front of player 1 (sc_laser)


def run_item(args, folder, spec):
    """Both games with SF64_COOP_LOCKSTEP_ITEM=spec. Returns (frames, [per game: rows, drops]) where a row is the dict of
    a `lasers` line with strength, wings and states as lists of ints, after hashes and lockstep logs matched. Only the
    lines of the frames compared count: the games play on after their `done` until the tool stops them, and how far
    they get depends on the clock, at no frame limit some 600 frames (#316)."""
    host, client = run_short(args, folder, both={"SF64_COOP_LOCKSTEP_ITEM": spec}, frames=LASER_AT + 200)
    frames = compare(host, client, LASER_AT + 200)
    games = []
    for game in (host, client):
        report = game.sync()
        expect(join_test.said(report, "item"), f"{game.name}: the item was never placed")
        rows = []
        for row in join_test.said(report, "lasers"):
            rows.append({key: ([int(v) for v in row[key].split(",")] if key != "frame" else int(row[key]))
                         for key in ("frame", "strength", "wings", "states")})
        rows = [row for row in rows if row["frame"] < frames]
        expect(rows, f"{game.name}: no `lasers` line in the {frames} frames compared")
        games.append((rows, [drop for drop in join_test.said(report, "drop") if int(drop["frame"]) < frames]))
    expect(games[0][0][1:] == games[1][0][1:] or games[0][0][-1] == games[1][0][-1],
           f"the two games saw different pickups: {games[0][0]} / {games[1][0]}")
    return frames, games


BROKEN, INTACT = 11, 22  # 10 * left + right wing state, WINGSTATE_BROKEN and WINGSTATE_INTACT


def sc_laser(args, folder):
    """#201: a laser item in front of player 1 alone. It has to count for player 1 on both clients: gLaserStrength[1] 0
    to 1, its wing health set, player 0 untouched, and the hashes equal."""
    frames, games = run_item(args, folder, f"{LASER_AT}:1:0:8")
    for n, (rows, _) in enumerate(games):
        first, last = rows[0], rows[-1]
        expect(first["strength"][1] == 0 and last["strength"][1] == 1,
               f"game {n}: player 1's lasers {first['strength'][1]} -> {last['strength'][1]}, want 0 -> 1")
        expect(last["strength"][0] == first["strength"][0], f"game {n}: player 0's lasers changed: {rows}")
        expect(first["wings"][1] == 0 and last["wings"][1] == 60,
               f"game {n}: player 1's wing health {first['wings'][1]} -> {last['wings'][1]}, want 0 -> 60")
    last = games[0][0][-1]
    return (f"same hash on {frames} frames; on both games player 1's lasers 0 -> 1 on frame {last['frame']}, its wings "
            f"{last['wings'][1]}, player 0's lasers stay {last['strength'][0]}")


def sc_laser_wing1(args, folder):
    """#201: player 1's wing is broken, it collects a laser item: the wings are repaired, the lasers are not raised, and
    Fox is untouched (the owner's rule: the collector decides)."""
    frames, games = run_item(args, folder, f"{LASER_AT}:1:0:2")
    for n, (rows, _) in enumerate(games):
        last = rows[-1]
        expect(last["states"][1] == INTACT, f"game {n}: player 1's wings were not repaired: {last}")
        expect(last["strength"] == [0, 0], f"game {n}: lasers changed with a wing to repair: {last}")
        expect(last["wings"][1] > 0, f"game {n}: player 1's wing health was not set: {last}")
        expect(last["states"][0] == INTACT and last["wings"][0] == rows[0]["wings"][0],
               f"game {n}: Fox's wings changed: {rows[0]} -> {last}")
    return f"same hash on {frames} frames; player 1's wings repaired, lasers stay 0, Fox untouched, on both games"


def sc_laser_wing0(args, folder):
    """#201: only Fox's wing is broken, player 1 collects a laser item: player 1's lasers 0 -> 1, Fox's wings stay
    broken (before, the item turned into a wing repair for Fox before anybody reached it)."""
    frames, games = run_item(args, folder, f"{LASER_AT}:1:0:1")
    for n, (rows, _) in enumerate(games):
        last = rows[-1]
        expect(last["strength"] == [0, 1], f"game {n}: lasers {last['strength']}, want 0,1")
        expect(last["states"][0] == BROKEN, f"game {n}: Fox's wings changed: {last}")
    return f"same hash on {frames} frames; player 1's lasers 0 -> 1, Fox's wings stay broken, on both games"


def sc_repair(args, folder):
    """#201: a wing repair item collected by player 1 repairs player 1's wings, not Fox's (both are broken)."""
    frames, games = run_item(args, folder, f"{LASER_AT}:1:1:3")
    for n, (rows, _) in enumerate(games):
        last = rows[-1]
        expect(last["states"][1] == INTACT, f"game {n}: player 1's wings were not repaired: {last}")
        expect(last["states"][0] == BROKEN, f"game {n}: Fox's wings were repaired: {last}")
    return f"same hash on {frames} frames; player 1's wings repaired, Fox's stay broken, on both games"


def sc_crate(args, folder):
    """#201: a supply crate bursts with Fox at twin lasers and player 1 at single: it drops lasers (anyone's need)."""
    frames, games = run_item(args, folder, f"{LASER_AT}:1:2:4")
    for n, (_, drops) in enumerate(games):
        expect(drops, f"game {n}: the crate dropped nothing")
        expect(drops[0]["lasers"] == "1", f"game {n}: the crate dropped item {drops[0]['id']}, not lasers")
    return f"same hash on {frames} frames; the crate dropped lasers on both games"

# ---- #210: who scores, where a life goes, the wing-broken event, the Saucerer (src/port/coop/test/score_probe.h) ----
SCORE_AT = 1900  # feed frame of the pokes on Corneria's rails (lives, wing), as LASER_AT
SCORE_ALL_RANGE_AT = JOIN_FRAME + 650  # kill: after L at JOIN_FRAME + 100, as return_all_range; both fly by then
SAUCERER_FROM = 600  # Katina: from here the poke waits for the first frame both players fly
LEVEL_KATINA = 16  # include/sf64level.h
EVID_ITEM_WING_REPAIR, EVID_FFF = 71, 4095  # include/sf64event.h; EVID_FFF is what ActorEvent_Load starts with
DMG_SRC_2, FALCO_SHOT = 2, 102  # include/sf64player.h; NPC_SHOT_ID + AI360_FALCO + 1, as CoopPlayers_DmgSource gives it
PLAYER_1_KILL, PLAYER_0_KILL = 11, 1  # COOP_DMG_SRC_PLAYER + 1 (src/port/coop/game/players.h); AI360_FOX + 1
SCORE_LINE = re.compile(r"(\w+)=(\S+)")


def steer(frame, player):
    """sway with the fire button never down: only the probe's enemies die by a player's hand."""
    _, x, y = sway(frame, player)
    return 0, x, y


def score_rows(path):
    """The score probe's report as [(kind, {field: text})], or [] without one (a build without score_probe.c)."""
    if not path.exists():
        return []
    rows = []
    for line in path.read_text(encoding="utf-8").splitlines():
        kind, _, rest = line.partition(" ")
        rows.append((kind, dict(SCORE_LINE.findall(rest))))
    return rows


def run_score(args, folder, probe, frames, level=None, jump=None, cvars=None):
    """Both games with SF64_COOP_SCORE_PROBE=probe, steered by `steer` (and L at `jump`). Returns (frames compared, the
    report rows), after hashes and lockstep logs matched and both games reported alike. cvars: more CVars for both."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, frames + 16, press(steer, {(jump, 0)}, BUTTON_L) if jump is not None else steer)
    config = {"CVars": {"gDebugJumpToAllRange": 1}} if jump is not None else None
    if cvars:
        config = {"CVars": {**(config or {}).get("CVars", {}), **cvars}}
    reports = {name: folder / f"{name}-score.txt" for name in ("host", "client")}
    for path in reports.values():
        if path.exists():
            path.unlink()
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(frames), "SF64_COOP_SCORE_PROBE": probe}
    host_env = {"SF64_COOP_SCORE_REPORT": str(reports["host"])}
    if level is not None:
        host_env["SF64_COOP_JOIN_LEVEL"] = str(level)
    host, client = session(args, folder, host_env, {"SF64_COOP_SCORE_REPORT": str(reports["client"])}, env,
                           config=config)
    try:
        wait_for([host, client], "done", 900)
    finally:
        host.close()
        client.close()
    compared = compare(host, client, frames)
    rows = [score_rows(reports[name]) for name in ("host", "client")]
    expect(rows[0], "no score probe report (a build without src/port/coop/test/score_probe.c)")
    expect(rows[0] == rows[1], f"the two games saw different things: host {rows[0]}, client {rows[1]}")
    for kind, row in rows[0]:
        expect(kind != "error", f"the probe said: error {row}")
    return compared, rows[0]


def fly_rows(rows):
    """Every `players` line of a report says player 0 and player 1 fly at the poke (ACTIVE 3 or U_TURN 5, unparked)."""
    for kind, row in rows:
        if kind == "players":
            expect(all(state in ("3", "5") for state in row["states"].split(",")) and row["parked"] == "0,0",
                   f"a poke with the players not both flying: {row}")


def sc_kill(args, folder):
    """#210, decision 0008 4b: a kill by any human scores as one by player 0 does, DMG_SRC_2 and computer wingmen
    score nothing, and the hit-count drop (14: lasers) follows a kill of player 1 in all-range."""
    frames, rows = run_score(args, folder, f"kill:{SCORE_ALL_RANGE_AT}:1", SCORE_ALL_RANGE_AT + 200,
                             jump=JOIN_FRAME + 100)
    fly_rows(rows)
    kills = {int(row["source"]): row for kind, row in rows if kind == "kill"}
    expect(set(kills) == {PLAYER_1_KILL, DMG_SRC_2, FALCO_SHOT, PLAYER_0_KILL}, f"kills seen: {sorted(kills)}")
    texts = []
    for source, gained, dropped in ((PLAYER_1_KILL, 1, 1), (DMG_SRC_2, 0, 0), (FALCO_SHOT, 0, 0),
                                    (PLAYER_0_KILL, 1, 0)):
        row = kills[source]
        hits = [int(v) for v in row["hits"].split(",")]
        drop = [int(v) for v in row["drop"].split(",")]
        lasers = [int(v) for v in row["lasers"].split(",")]
        expect(row["gone"] == "1", f"the enemy of source {source} did not die: {row}")
        expect(hits[1] - hits[0] == gained,
               f"a kill of source {source}: gHitCount {hits[0]} -> {hits[1]}, want +{gained}")
        if source == PLAYER_1_KILL:
            expect(drop == [14, 0] and lasers[1] - lasers[0] == 1,
                   f"player 1's kill at drop counter 14: counter {drop[0]} -> {drop[1]}, laser items {lasers[0]} -> "
                   f"{lasers[1]}; want 14 -> 0 and one more")
        texts.append(f"source {source} +{hits[1] - hits[0]}")
    return (f"same hash on {frames} frames; on both games {', '.join(texts)} (player 1, DMG_SRC_2, Falco, player 0); "
            "player 1's kill dropped lasers at the counter's 14")


def sc_lives(args, folder):
    """#210, decision 0007 rule 2: the sixth gold ring and a 1-up taken by player 1 go to the pool, not slot 1."""
    frames, rows = run_score(args, folder, f"lives:{SCORE_AT}:1", SCORE_AT + 200)
    fly_rows(rows)
    lives = [row for kind, row in rows if kind == "lives"]
    expect(lives, "no `lives` line")
    first, last = lives[0], lives[-1]
    expect(first["rings"] == "5", f"the ring count was not set: {first}")
    expect(last["rings"] == "6", f"player 1 did not take the sixth ring: {last}")
    pool, slot = (int(first["pool"]), int(last["pool"])), (int(first["slot"]), int(last["slot"]))
    expect(pool[1] == pool[0] + 2 and slot[1] == slot[0],
           f"pool {pool[0]} -> {pool[1]}, player 1's slot {slot[0]} -> {slot[1]}; want the pool +2 (ring and 1-up), "
           "the slot unchanged")
    return (f"same hash on {frames} frames; on both games the sixth ring and a 1-up of player 1: pool {pool[0]} -> "
            f"{pool[1]}, player 1's slot stays {slot[1]}")


def sc_wing(args, folder):
    """#210: EVC_WING_BROKEN fires when player 1's wing is broken and player 0's is whole, and not with every wing
    whole: CO S39 turns into a wing repair item, or despawns."""
    frames, rows = run_score(args, folder, f"wing:{SCORE_AT}:1", SCORE_AT + 200)
    fly_rows(rows)
    events = {}
    for kind, row in rows:
        if kind == "event":
            events.setdefault(row["n"], []).append(int(row["type"]))
    expect(set(events) == {"1", "2"}, f"events seen: {events}")
    expect(EVID_ITEM_WING_REPAIR in events["1"],
           f"player 1's broken wing did not fire EVC_WING_BROKEN: event 1 went through {events['1']}")
    expect(events["2"] == [EVID_FFF] * len(events["2"]), f"with every wing whole the event fired: {events['2']}")
    return (f"same hash on {frames} frames; on both games player 1's broken wing made CO S39 a wing repair "
            f"(type {EVID_ITEM_WING_REPAIR}), with every wing whole it stayed {EVID_FFF} and despawned")


def sc_saucerer(args, folder):
    """#210, decision 0008 1a: Katina's Saucerer takes damage from player 1's shot, as from player 0's."""
    frames, rows = run_score(args, folder, f"saucerer:{SAUCERER_FROM}:1", SAUCERER_FROM + 600, level=LEVEL_KATINA)
    fly_rows(rows)
    shots = [row for kind, row in rows if kind == "shot"]
    hatches = [[int(v) for v in row["hp"].split(",")] for kind, row in rows if kind == "hatch"]
    expect(len(shots) == 2, f"shots placed: {shots}")
    expect(hatches, "no `hatch` line: the Saucerer was not put into its fight")
    expect(hatches[-1][1] == 90, f"player 0's shot did not hit the second hatch: {hatches}")
    expect(hatches[-1][0] == 90, f"player 1's shot did not hurt the Saucerer: hatches {hatches[0]} -> {hatches[-1]}")
    return (f"same hash on {frames} frames; on both games player 1's laser took the first hatch {hatches[0][0]} -> "
            f"{hatches[-1][0]}, player 0's the second {hatches[0][1]} -> {hatches[-1][1]}, from frame "
            f"{shots[0]['frame']} (the fight poked in)")

# Name, LevelId (include/sf64level.h), and whether co-op has opened it: there player 1 drives too, elsewhere it stays
# parked (CoopPlayers_SectionSupported, src/port/coop/game/players.c).
VEHICLE_LEVELS = (("Titania", 12, True), ("Aquas", 13, True), ("Macbeth", 11, True))
VEHICLE_FRAMES = 6000  # past each level's intro and well into the drive
STATE_ACTIVE = 3  # PLAYERSTATE_ACTIVE


def vehicle_story(game):
    """From a game's trace: frames on which player 0 was active, the forms it had then, and frames player 1 was not
    parked."""
    rows = player_trace.parse(game.run / "trace.txt")
    active = [r for r in rows if r.players and r.players[0].state == STATE_ACTIVE]
    forms = sorted({r.players[0].form for r in active})
    joined = sum(1 for r in rows if len(r.players) > 1 and not r.players[1].parked)
    return len(active), forms, joined


TORPEDO_PERIOD = 150  # frames between player 1's torpedoes on Aquas; one flies for up to 300 (D_i3_801C4454)
TORPEDO_RE = re.compile(r" torpedo=(-?\d+):(\d+):(\d+):(-?[\d.]+),(-?[\d.]+),(-?[\d.]+)")


def sway_torpedo(frame, player):
    """sway, and player 1 fires a torpedo (B) every TORPEDO_PERIOD frames. Player 0 never does, so the one torpedo
    slot is free for player 1."""
    button, x, y = sway(frame, player)
    if player == 1 and frame >= JOIN_FRAME and (frame - JOIN_FRAME) % TORPEDO_PERIOD == TORPEDO_PERIOD // 2:
        button |= BUTTON_B
    return button, x, y


def torpedo_story(game):
    """From a game's trace: frames player 1's torpedo flew, frames it homed on a target, and the longest way one
    torpedo went (from the first frame it showed to the last of an unbroken run)."""
    flew = homed = 0
    longest = 0.0
    start = last = None
    for line in (game.run / "trace.txt").read_text().splitlines():
        m = TORPEDO_RE.search(line)
        if not m or int(m.group(1)) != 1:
            start = None
            continue
        flew += 1
        homed += int(m.group(2)) != 0 and int(m.group(3)) != 0
        last = tuple(float(v) for v in m.groups()[3:])
        start = start or last
        longest = max(longest, math.dist(start, last))
    return flew, homed, longest


def sc_vehicles(args, folder):
    """The Landmaster and Blue Marine levels with two clients (WP-18, #16), the three levels side by side. Both steer
    and fire from the join frame on. Hashes equal on every frame. In a level co-op has opened, player 1
    drives along with player 0; in one it has not opened it stays parked (decision 0009, item 6: V2 until the level is
    proven). All three are open since #16.
    On Aquas player 1 also fires torpedoes: one has to fly and at least one has to home on a target."""
    only = getattr(args, "levels", None)
    levels = [entry for entry in VEHICLE_LEVELS if not only or entry[0].lower() in only]

    def one(entry):
        name, level, opened = entry
        script = sway_torpedo if name == "Aquas" else sway
        host, client = run_short(args, folder / name.lower(), script=script, frames=VEHICLE_FRAMES,
                                 host_env={"SF64_COOP_JOIN_LEVEL": str(level)})
        frames = compare(host, client, VEHICLE_FRAMES)
        active, forms, joined = vehicle_story(client)
        expect(active > 1000, f"{name}: player 0 drove on only {active} frames")
        if opened:
            expect(joined > 1000, f"{name}: player 1 drove on only {joined} frames")
            moved = flown(client)
            expect(moved[1] > 500, f"{name}: player 1 did not steer, moved {moved[1]:.0f}")
        else:
            expect(joined == 0, f"{name}: player 1 was not parked on {joined} frames")
        text = f"{name} {frames} frames, player 0 active on {active}, player 1 on {joined}, form {forms}"
        if script is sway_torpedo:
            flew, homed, longest = torpedo_story(client)
            expect(flew > 30 and longest > 1000, f"{name}: player 1's torpedo flew on {flew} frames, {longest:.0f} far")
            expect(homed > 0, f"{name}: player 1's torpedo never homed ({flew} frames in flight)")
            text += f", player 1's torpedo flew on {flew} frames (up to {longest:.0f} far), homed on {homed}"
        return text

    with ThreadPoolExecutor(max_workers=len(levels)) as pool:
        futures = [pool.submit(one, entry) for entry in levels]
    return "same hash; " + "; ".join(future.result() for future in futures)


# ---- #213: the bosses and the dogfighters go after the nearest human ----
#
# Each run flies one level with gInvincible on both games, player 0 steered away and player 1 left near where the
# fight is, and ends with a bit of player 2 flipped on the client at BOSS_POKE[name]: both games then write a desync
# report whose dump holds the state of that frame as hashed. What a boss went after is read from the host's dump, so the
# same check runs on any build, an old one included (the base build fails it). A build with
# src/port/coop/test/boss_trace.h also writes the boss trace, and its frames up to the poke are checked too.
BOSS_RUNS = {  # name: level, frame of the poke (state hash numbering), what the dump is checked for
    "gorgon": (3, 9800),
    "andross": (9, 2900),
    "dogfight": (19, 4100),
    "inhale": (9, 3300),
}
OBJ_BOSS_A6_GORGON, OBJ_BOSS_AND_ANDROSS, OBJ_ACTOR_ALLRANGE = 302, 320, 197  # include/sf64object.h
OBJ_ACTIVE = 2
AI360_WOLF, AI360_ANDREW = 4, 7  # Star Wolf, gActors[4] to [7] in Venom 2
# Offsets in the structs as hashed (x86-64): Object.pos (include/sf64object.h), Player.cam.eye, pos and trueZpos
# (include/sf64player.h).
OBJECT_POS, PLAYER_EYE, PLAYER_POS, PLAYER_TRUE_Z = 0x04, 0x40, 0x74, 0x138
BOSS_TRACE_LINE = re.compile(r"(\w+)=(\S+)")


GORGON_NUDGE = 9200  # level frame: Area 6's Gorgon comes at about 9430; debris knocks the ships about before that
ANDROSS_WALLS = 1560  # level frame: the tunnel ends and the face is up from about 1520
INHALE_BOOST = 2190  # level frame: the face's first inhale (state 17) runs from about 2170 in the andross script
INHALE_MASH = 2300  # from here player 1 presses A every other frame: a spat-out player leaves the mouth on presses


def boss_script(name):
    """Player 0 turns away (all-range) or holds the left wall (rails) once player 1 has joined. Player 1 keeps its stick
    still, so it stays where it joined, near the middle, where the fight comes. In Area 6 it drifts with the debris, so
    just before the Gorgon it goes right for 30 frames and left for 15: from any place on the path that ends it well
    away from the left wall (a ship crosses about 30 a frame). Andross: see below."""
    def script(frame, player):
        if name in ("andross", "inhale"):
            # The face's punches knock ships about and its inhale pulls player 0 to the middle, so both hold a wall:
            # player 0 the left one and the top, player 1 the right one at the height it joined, nearer the face.
            # Not before the tunnel ends, or both scrape its walls the whole way and break their wings.
            if frame < ANDROSS_WALLS:
                return 0, 0, 0
            if player == 0:
                return 0, -70, -60
            if name == "inhale" and INHALE_BOOST <= frame < INHALE_BOOST + 60:
                return BUTTON_C_LEFT, 70, 0  # a boost takes player 1 400 ahead, into the mouth first
            if name == "inhale" and frame >= INHALE_MASH and frame % 2 == 0:
                return BUTTON_A, 70, 0
            return 0, 70, 0
        if frame < JOIN_FRAME + 100:
            return 0, 0, 0
        if player == 0:
            return 0, -70, 0
        if name == "gorgon" and GORGON_NUDGE <= frame < GORGON_NUDGE + 30:
            return 0, 70, 0
        if name == "gorgon" and GORGON_NUDGE + 30 <= frame < GORGON_NUDGE + 45:
            return 0, -70, 0
        return 0, 0, 0
    return script


def vec(data, offset):
    return struct.unpack_from("<3f", data, offset)


def dump_state(report):
    """{players: [(pos x, y, trueZpos, eye x, y)], bosses: {slot: (id, pos)}, wolves: {slot: pos}} of a desync report."""
    state = {"players": [], "bosses": {}, "wolves": {}, "wings": {}}
    for chunk in report.chunks:
        data = bytes(chunk.data)
        if chunk.name == "gPlayer":
            x, y, _ = vec(data, PLAYER_POS)
            eye = vec(data, PLAYER_EYE)
            state["players"].append((x, y, struct.unpack_from("<f", data, PLAYER_TRUE_Z)[0], eye[0], eye[1]))
        elif chunk.name in ("gLeftWingHealth", "gRightWingHealth"):
            state["wings"][(chunk.name, chunk.index)] = struct.unpack_from("<i", data, 0)[0]
        elif chunk.name == "gBosses" and data[0] != 0:
            state["bosses"][chunk.index] = (struct.unpack_from("<H", data, 2)[0], vec(data, OBJECT_POS))
        elif (chunk.name == "gActors" and data[0] == OBJ_ACTIVE and struct.unpack_from("<H", data, 2)[0] ==
              OBJ_ACTOR_ALLRANGE and AI360_WOLF <= chunk.index <= AI360_ANDREW):
            state["wolves"][chunk.index] = vec(data, OBJECT_POS)
    return state


def boss_trace(path):
    """The boss trace as a list of {field: text}, or [] without one (a build that has no boss_trace.c)."""
    if not path.exists():
        return []
    return [dict(BOSS_TRACE_LINE.findall(line)) for line in path.read_text(encoding="utf-8").splitlines() if line]


def boss_run(args, folder, name):
    """One run of BOSS_RUNS: returns (the host's dump state, the host's boss trace)."""
    level, poke = BOSS_RUNS[name]
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    frames = poke + 400
    write_feed(feed, frames + 16, boss_script(name))
    traces = {game: folder / f"{game}-boss.txt" for game in ("host", "client")}
    for path in traces.values():
        if path.exists():
            path.unlink()  # the trace appends
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(frames)}
    host, client = session(args, folder, {"SF64_COOP_JOIN_LEVEL": str(level), "SF64_COOP_BOSS_TRACE": str(traces["host"])},
                           {"SF64_COOP_BOSS_TRACE": str(traces["client"]), "SF64_COOP_LOCKSTEP_POKE": str(poke),
                            "SF64_COOP_HASH_POKE_PLAYER": "1"}, env, config={"CVars": {"gInvincible": 1}})
    try:
        wait_for([host, client], "over", 900, "after the flipped bit")
    finally:
        host.close()
        client.close()
    # Every frame of the level before the poke hashes alike on both games. The poke counts level frames, as rows() does.
    names, _, ours = host.rows()
    _, _, theirs = client.rows()
    expect(min(len(ours), len(theirs)) >= poke, f"{name}: only {min(len(ours), len(theirs))} level frames")
    difference = join_test.first_difference(names, ours[:poke], theirs[:poke])
    expect(difference is None, f"{name}: the hash logs differ at {difference}")
    found = own_reports(host)
    expect(len(found) == 1, f"{name}: the host wrote {len(found)} desync reports")
    report = desync_report.Report(found[0])
    expect(report.header.get("frame") == str(poke) and not report.verify(), f"{name}: the host's dump is not of {poke}")
    # The trace has a line per frame from the level start on, and after the poke the two games part (they play on
    # after the session ends), so only the lines well before the poke have to be alike. Those are the ones checked.
    trace, theirs_trace = boss_trace(traces["host"])[:poke - 40], boss_trace(traces["client"])[:poke - 40]
    expect(trace == theirs_trace, f"{name}: the boss traces differ before the poke")
    return dump_state(report), trace, poke


def nearer(a, b, point):
    """Which of a and b (x, y) is nearer to point (x, y), as 0 or 1."""
    return 0 if math.dist(a, point) <= math.dist(b, point) else 1


def check_boss_dump(name, state):
    """What the dump says the boss or Star Wolf went after. Returns a line."""
    p0, p1 = state["players"][0], state["players"][1]
    if name == "inhale":
        # Spat out, the swallowed player's wings break (Andross_AndAndross_Update, state 16): its wing health is 0.
        wings = {player: (state["wings"].get(("gLeftWingHealth", player)), state["wings"].get(("gRightWingHealth", player)))
                 for player in (0, 1)}
        text = f"wing health of player 0 {wings[0]}, of player 1 {wings[1]}"
        expect(wings[1] == (0, 0) and wings[0][0] > 0 and wings[0][1] > 0, f"inhale: player 1 was not spat out: {text}")
        return text
    if name == "dogfight":
        wolves = state["wolves"]
        expect(wolves, "dogfight: no Star Wolf in the dump")
        at = {slot: (math.dist(pos, p0[:3]), math.dist(pos, p1[:3])) for slot, pos in wolves.items()}
        on1 = [slot for slot, (d0, d1) in at.items() if d1 < d0]
        text = ", ".join(f"gActors[{slot}] {d0:.0f} from player 0, {d1:.0f} from player 1" for slot, (d0, d1) in at.items())
        expect(len(on1) * 2 > len(at), f"dogfight: Star Wolf stays with player 0: {text}")
        return text
    boss = next((pos for sid, pos in state["bosses"].values()
                 if sid == (OBJ_BOSS_A6_GORGON if name == "gorgon" else OBJ_BOSS_AND_ANDROSS)), None)
    expect(boss is not None, f"{name}: no boss in the dump")
    # The Gorgon warps to the camera of whom it follows; Andross' face goes to that player's ship.
    a, b = (p0[3:5], p1[3:5]) if name == "gorgon" else (p0[:2], p1[:2])
    text = (f"boss at x {boss[0]:.0f}, y {boss[1]:.0f}; player 0 {a[0]:.0f},{a[1]:.0f}, "
            f"player 1 {b[0]:.0f},{b[1]:.0f}")
    expect(math.dist(a, b) > 500, f"{name}: the players are not apart: {text}")
    expect(nearer(a, b, boss[:2]) == 1, f"{name}: the boss is with player 0: {text}")
    return text


def boss_trace_story(name, trace):
    """From the boss trace: frames on which the boss (or a Star Wolf) kept player 1, and on which it kept player 0."""
    kept = {0: 0, 1: 0}
    for row in trace:
        if name == "dogfight":
            values = [row[k].split(",")[8] for k in row if k in ("a4", "a5", "a6", "a7")]
        else:
            values = [row["b0"].split(",")[7]] if "b0" in row else []
        for value in values:
            if value in ("0", "1"):
                kept[int(value)] += 1
    return kept


# How much nearer the human a Star Wolf did not pick may be at the pick before it counts as a wrong pick (#266). The trace
# line is written after the frame's moves, so who is nearer can change between the pick and the line: in the dogfight
# trace a Star Wolf moves up to 79 units a frame and a ship up to 47, and the difference of two distances then moves by
# at most 2 * 79 + 47 + 47 = 252.
PICK_MARGIN = 250.0


def dogfight_picks(trace):
    """The picks of the Star Wolf members that chase Fox, from the boss trace of `dogfight`: each frame on which a member's
    kept slot (the last number of its aN field) goes from empty (-1) to player 0 or 1 while both can be picked. Returns
    [(frame, member, human, (distance to player 0, distance to player 1))]. #213 keeps a pick until the AI's next choice,
    so the picks are where the rule shows. How many frames a member holds a player does not: it depends on which members
    chase Fox at all (Leon, Pigma and Andrew chase a wingman first) and on where the fight has got to by then."""
    picks, last = [], {}
    for row in trace:
        members = {key: row[key].split(",") for key in row if re.fullmatch(r"a\d+", key)}
        players = [row.get(f"p{i}", "").split(",") for i in (0, 1)]
        # Who a Star Wolf may pick (CoopAim_CanAimAt): player 0 always, player 1 when it is not parked and in state 3
        # or 5 (PLAYERSTATE_ACTIVE, PLAYERSTATE_U_TURN). Only then is "the nearer of the two" what it chose from.
        both = len(players[0]) >= 5 and len(players[1]) >= 5 and players[1][1] == "0" and players[1][0] in ("3", "5")
        for key, fields in members.items():
            if both and last.get(key) == "-1" and fields[8] in ("0", "1"):
                where = [float(v) for v in fields[2:5]]
                distances = tuple(math.dist(where, [float(v) for v in p[2:5]]) for p in players)
                picks.append((row["frame"], key, int(fields[8]), distances))
        last = {key: fields[8] for key, fields in members.items()}
    return picks


def check_dogfight_picks(trace):
    """Every Star Wolf pick went to the nearer human (within PICK_MARGIN), and player 1 was picked at least once (a
    Star Wolf that only ever goes after player 0 never picks it). Returns a line."""
    picks = dogfight_picks(trace)
    expect(picks, "dogfight: no pick of a Star Wolf in the trace (a kept slot going from -1 to a player)")
    for frame, key, human, distances in picks:
        expect(distances[human] <= distances[1 - human] + PICK_MARGIN,
               f"dogfight: {key} kept player {human} at frame {frame}, the farther one: {distances[0]:.0f} from player 0, "
               f"{distances[1]:.0f} from player 1")
    on1 = sum(1 for pick in picks if pick[2] == 1)
    expect(on1, f"dogfight: no Star Wolf picked player 1 in {len(picks)} picks")
    return f"{len(picks)} picks, all to the nearer human, {on1} of them player 1"


def inhale_story(trace):
    """From the boss trace of `inhale`: player 1 swallowed, chewed, spat out and flying again, player 0 flying and not
    hit by the face meanwhile. Returns a line."""
    def player(row, i):
        values = row.get(f"p{i}", "").split(",")
        return values if len(values) >= 12 else None

    mouth = [n for n, row in enumerate(trace) if player(row, 1) and player(row, 1)[0] == "11"]
    expect(mouth, "inhale: player 1 was never in the mouth (PLAYERSTATE_ANDROSS_MOUTH)")
    first, last = mouth[0], mouth[-1]
    expect(last - first + 1 == len(mouth), "inhale: player 1 left the mouth and came back")
    spat = [n for n in mouth if player(trace[n], 1)[10] == "1"]
    expect(spat, "inhale: player 1 was never spat out (csState 1)")
    expect(last + 1 < len(trace) and player(trace[last + 1], 1)[0] == "3",
           "inhale: player 1 did not fly again after the mouth")
    hits = []
    nearest = None
    before = int(player(trace[first - 1], 0)[9]) if first > 0 else 0
    for n in range(first, last + 1):
        p0 = player(trace[n], 0)
        expect(p0[0] == "3" and p0[1] == "0", f"inhale: player 0 was not flying at {trace[n]['frame']}: state {p0[0]}")
        if int(p0[9]) > before:  # Player_ApplyDamage sets hitTimer to 20, gInvincible or not; it counts down after
            hits.append(f"{trace[n]['frame']} ({'an effect' if p0[11] == '0' else 'a hitbox, direction ' + p0[11]})")
        before = int(p0[9])
        if "b0" in trace[n]:
            b = [float(v) for v in trace[n]["b0"].split(",")[2:5]]
            d = math.dist(b, (float(p0[2]), float(p0[3]), float(p0[4])))
            nearest = d if nearest is None else min(nearest, d)
    # A bump is the face's hitbox (Player_CollisionCheck, direction 1 to 4). The inhale's debris fly back out once it
    # ends, as they do upstream when the inhale swallows nobody, and may hit a flying player 0: an effect, direction 0,
    # reported and not counted as a bump.
    bumps = [hit for hit in hits if "hitbox" in hit]
    expect(not bumps, f"inhale: the face bumped player 0 while player 1 was in the mouth, at {', '.join(bumps)}; "
                      f"nearest the face {nearest:.0f}")
    return (f"player 1 in the mouth on {len(mouth)} frames ({trace[first]['frame']} to {trace[last]['frame']}), spat out "
            f"on {len(spat)}, then flying; player 0 flying throughout, not bumped by the face, nearest it {nearest:.0f}; "
            f"other hits on player 0 meanwhile: {', '.join(hits) or 'none'}")


def sc_bosses(args, folder):
    """#213: Area 6's Gorgon, Andross' face and Star Wolf in Venom 2 go after player 1 when it is the nearer human,
    and the face's inhale swallows, chews and spits out player 1 while player 0 flies on unhit, with the hashes equal on
    both games up to the poke. --levels picks some of gorgon,andross,dogfight,inhale."""
    only = getattr(args, "levels", None)
    lines = []
    for name in BOSS_RUNS:
        if only and name not in only:
            continue
        state, trace, frames = boss_run(args, folder / name, name)
        text = check_boss_dump(name, state)
        expect(trace, f"{name}: no boss trace (a build without src/port/coop/test/boss_trace.c)")
        if name == "inhale":
            lines.append(f"{name}: same hash on {frames} frames; {text}; {inhale_story(trace)}")
            continue
        kept = boss_trace_story(name, trace)
        if name == "dogfight":
            # Not the frames each human was kept on (#266): that moved from 3528 and 2573 (#213) to 1819 and 2574
            # with every pick right, and it counts only the members that chase Fox on that frame (NOTES.md, #266). The
            # rule is in the picks.
            lines.append(f"{name}: same hash on {frames} frames; {text}; {check_dogfight_picks(trace)}; kept player 1 on "
                         f"{kept[1]} frames, player 0 on {kept[0]}")
            continue
        expect(kept[1] > kept[0], f"{name}: kept player 1 on {kept[1]} frames, player 0 on {kept[0]}")
        lines.append(f"{name}: same hash on {frames} frames; {text}; kept player 1 on {kept[1]} frames, player 0 on "
                     f"{kept[0]}")
    return "; ".join(lines)


# ---- #330: whom the face's inhale swallows when more than two fly ----
#
# The inhale pulls every human (CoopAim_AndrossPull) and all of them share player 0's z on rails
# (CoopPlayers_FollowPath), so all are within 200 of the face's z on the same frame and CoopAim_AndrossSwallow
# (src/port/coop/game/aim.c) chooses by x and y alone: the nearest to the mouth (the face's x, y - 150, z), a tie to the
# lower index. Four games, gInvincible, nobody fires; read from the boss trace, which does not ask the aim code.
#   nearest: players 0 to 2 each hold a corner of the path and player 3 lets its stick go, so the pull takes it to the
#            mouth: it is swallowed, the highest index, with all four in reach (a choice of the lowest index in reach,
#            or of player 0, fails here).
#   tie:     players 2 and 3 hold the same corner with the same stick and lie on one spot (to the trace's 0.1), nearer
#            than players 0 and 1: player 2 is swallowed (a tie that goes to the higher index fails here).
# An inhale lasts 180 frames (state 17's timer) and ends about 370 short of ships that only fly on, so all four boost
# for 60 frames, as player 1 does in `inhale`: the same boost for each, so they still share one z.
INHALE4_FRAMES = 2700  # level frames: with these sticks the face's first inhale runs from 2052 to 2232
INHALE4_BOOST = 2072
INHALE4_MARGIN = 20.0  # how much nearer the mouth than the others the expected players are, at least
INHALE4_RUNS = {  # name: (sticks x, y of players 0 to 3 once the tunnel ends, the player swallowed)
    "nearest": (((-70, -60), (70, -60), (-70, 60), (0, 0)), 3),
    "tie": (((-70, -60), (70, -60), (70, 60), (70, 60)), 2),
}


def inhale4_swallows(trace):
    """[(frame, player swallowed, [distance to the mouth per player, None when not in reach], [(x, y) per player])] of
    a boss trace: each frame on which a player goes into PLAYERSTATE_ANDROSS_MOUTH. In reach as CoopAim_AndrossSwallow
    counts it: within 200 of the face's z, and for the players after player 0 flying (not parked, state 3 or 5)."""
    found = []
    for before, row in zip(trace, trace[1:]):
        face = next((v.split(",") for k, v in row.items() if re.fullmatch(r"b\d+", k) and
                     v.split(",")[0] == str(OBJ_BOSS_AND_ANDROSS)), None)
        players = [row[f"p{i}"].split(",") for i in range(4) if f"p{i}" in row]
        was = [before.get(f"p{i}", "").split(",") for i in range(len(players))]
        for i, p in enumerate(players):
            if face is None or p[0] != "11" or was[i][0] == "11":
                continue
            mouth = (float(face[2]), float(face[3]) - 150.0, float(face[4]))
            distances = []
            for j, q in enumerate(players):
                state = was[j] if j == i else q  # the swallowed one flew until this frame
                at = tuple(float(v) for v in q[2:5])
                reach = abs(at[2] - mouth[2]) < 200.0 and (j == 0 or (state[1] == "0" and state[0] in ("3", "5")))
                distances.append(math.dist(at, mouth) if reach else None)
            found.append((row["frame"], i, distances, [(q[2], q[3]) for q in players]))
    return found


def check_inhale4(name, swallows):
    """The swallows of one run of INHALE4_RUNS, checked against the rule. Returns a line."""
    want = INHALE4_RUNS[name][1]
    expect(swallows, f"{name}: the face swallowed nobody")
    lines = []
    for frame, player, distances, places in swallows:
        text = (f"frame {frame} player {player} of " +
                ", ".join("out of reach" if d is None else f"{d:.1f}" for d in distances))
        expect(len(distances) == 4 and None not in distances, f"{name}: not all four in reach: {text}")
        expect(player == want, f"{name}: swallowed player {player}, want {want}: {text}")
        rest = [d for j, d in enumerate(distances) if j != want and not (name == "tie" and j == 3)]
        expect(distances[want] + INHALE4_MARGIN < min(rest), f"{name}: the run does not decide: {text}")
        if name == "tie":
            expect(places[2] == places[3], f"{name}: players 2 and 3 are not on one spot: {places[2]}, {places[3]}")
        lines.append(text)
    return "; ".join(lines)


def sc_inhale_four(args, folder):
    """#330: with four players the face's inhale swallows the nearest to its mouth of those in reach, whatever its
    index (`nearest`: player 3), and of two on one spot the lower index (`tie`: player 2). Four games each; hashes
    and boss traces equal on all four. --levels picks some of nearest,tie."""
    only = getattr(args, "levels", None)
    lines = []
    for name, (sticks, _) in INHALE4_RUNS.items():
        if only and name not in only:
            continue
        run = folder / name
        run.mkdir(parents=True, exist_ok=True)
        feed = run / "feed.txt"
        write_feed(feed, INHALE4_FRAMES + 16,
                   lambda frame, player: (0, 0, 0) if frame < ANDROSS_WALLS else
                   (BUTTON_C_LEFT if INHALE4_BOOST <= frame < INHALE4_BOOST + 60 else 0, *sticks[player]))
        traces = [run / f"{game}-boss.txt" for game in ("host", "client0", "client1", "client2")]
        for path in traces:
            if path.exists():
                path.unlink()  # the trace appends
        env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(INHALE4_FRAMES)}
        games = session(args, run, {"SF64_COOP_JOIN_LEVEL": str(BOSS_RUNS["inhale"][0]),
                                    "SF64_COOP_BOSS_TRACE": str(traces[0])}, None, env, clients=3,
                        client_envs=[{"SF64_COOP_BOSS_TRACE": str(path)} for path in traces[1:]],
                        config={"CVars": {"gInvincible": 1}})
        try:
            wait_for(list(games), "done", 900, "with four players at Andross")
        finally:
            for game in games:
                game.close()
        frames = min(compare(games[0], client, INHALE4_FRAMES) for client in games[1:])
        ours = boss_trace(traces[0])
        for path in traces[1:]:
            theirs = boss_trace(path)
            n = min(len(ours), len(theirs))
            expect(n >= INHALE4_FRAMES - 40 and ours[:n] == theirs[:n], f"{name}: the boss traces differ ({path.name})")
        lines.append(f"{name}: same hash on {frames} frames; {check_inhale4(name, inhale4_swallows(ours[:INHALE4_FRAMES]))}")
    return "; ".join(lines)


# ---- #220: the other bosses go after the nearest human ----
#
# Each run flies one level with gInvincible on both games and reads the boss trace (src/port/coop/test/boss_trace.h,
# in every build since #213, so the base build runs the same check and fails it): where the boss is, where it faces or
# goes, and where each player is, frame by frame. The two games' traces and hash logs must be alike up to the end.
# Frames of the plans are level frames (the feed's), as in BOSS_RUNS.


GRANGA_CIRCLE = JOIN_FRAME + 476  # level frame: player 1, flying straight, passes the Granga's start about here


def granga_script(frame, player):
    """Corneria: player 0 presses L (gDebugJumpToAllRange) at JOIN_FRAME + 100, and once the cut to all-range is over
    it circles to the left, about 4500 from the middle of the Granga's ground; player 1 flies straight into the middle
    and circles there, so on most frames of the fight it is the nearer one."""
    if frame == JOIN_FRAME + 100 and player == 0:
        return BUTTON_L, 0, 0
    if frame < JOIN_FRAME + 380:
        return 0, 0, 0
    if player == 0:
        return 0, -70, 0
    return (0, 70, 0) if frame >= GRANGA_CIRCLE else (0, 0, 0)


def rails_script(frame, player):
    """A rails level: from JOIN_FRAME + 100 player 0 holds the top left and player 1 the bottom right, so the two are
    about 2200 apart across the path and player 1, nearer the water or the ground where these bosses are, is the
    nearer one."""
    if frame < JOIN_FRAME + 100:
        return 0, 0, 0
    return (0, -70, -60) if player == 0 else (0, 70, 60)


# Meteo's Crusher fires its rings (states 9 and 10) only once its shields are shot away, and nobody shoots here: as it
# reaches its fight (state 3) SF64_COOP_BOSS_POKE puts it into state 10, the rings, which it then repeats (Meteo_
# MeCrusher_Update, states 9 and 10).
CRUSHER_POKE = "0:3:10:40"
# Bolse's laser cannons (#220): player 0 circles away from JOIN_FRAME + 200, player 1 flies on; player 1 goes down at
# BOLSE_CANNON_DOWN and comes back 150 frames later.
BOLSE_CANNON_DOWN = JOIN_FRAME + 800
BOLSE_CANNON_TOLERANCE = 2.0  # the trace prints one decimal place


def bolse_cannon_script(frame, player):
    if frame < JOIN_FRAME + 200:
        return 0, 0, 0
    if player == 0:
        return 0, -70, 0
    return 0, 0, 0
OTHER_BOSS_RUNS = {  # name: level, frames, script, CVars beyond gInvincible, environment of both games
    "granga": (0, JOIN_FRAME + 100 + 3900, granga_script, {"gDebugJumpToAllRange": 1}, {}),
    "shogun": (5, JOIN_FRAME + 100 + 3900, granga_script, {"gDebugJumpToAllRange": 1}, {}),  # Sector Y's all-range
    "crusher": (1, 19000, rails_script, {}, {"SF64_COOP_BOSS_POKE": CRUSHER_POKE}),  # Meteo: ~14500 after the intro
    "sarumarine": (8, 19000, rails_script, {}, {}),  # Zoness: the Sarumarine comes about 14000 frames after the intro
    "bacoon": (13, 9000, rails_script, {}, {}),  # Aquas: the Bacoon is close to where the players join
    # Campaign run, 2026-11-11 (#220's leftovers): Sector X's Spyborg and Solar's Vulkain.
    "spyborg": (2, 13000, rails_script, {}, {}),
    "vulkain": (7, 12000, rails_script, {}, {}),
    # Titania: Goras waits in state 3 until it is shot, so pilots on both clients drive the Landmasters (the feed is
    # not played then) and bring it into its fight, states 7 to 12, from about 7800 frames in. Since the pilot reads
    # Goras' boxes right (#262, CoopPilot_GorasTarget) it beats Goras and the level ends at about frame 11760, so the run
    # stops before that: the map's frames hold no Goras for the trace the check counts.
    "goras": (12, 11000, rails_script, {}, {"SF64_COOP_LOCKSTEP_PILOT": "1"}),
    # Macbeth's train end (wave 7, #220): pilots on both clients (the feed is not played then) drive the Landmasters to
    # the fight, from about level frame 6400 on, and there keep apart (SF64_COOP_PILOT_LANES): player 0 on the right of
    # the path, player 1 on the left, the side of the train over which the train's end hovers between its attacks. They
    # do not aim at it, so it is not shot down and the run ends before the track does (the ram of states 18 and 19).
    "macbeth": (11, 12000, rails_script, {}, {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt",
                                             "SF64_COOP_PILOT_LANES": "60,-60"}),
    # Bolse's laser cannons (#220): player 0 circles away while player 1 flies straight, then player 1 goes down and
    # its hidden body actor stays where it was; a cannon has to stop aiming at that stale place and pick a flying one.
    "bolse": (17, JOIN_FRAME + 1500, bolse_cannon_script, {}, {"SF64_COOP_VIEW_TRACE": "view-trace.txt",
                                                              "SF64_COOP_VIEW_POKE": f"{BOLSE_CANNON_DOWN}:1:down:4"}),
}
OBJ_BOSS_SX_SPYBORG, OBJ_BOSS_TI_GORAS, OBJ_BOSS_SO_VULKAIN = 303, 306, 315  # include/sf64object.h
SPYBORG_CHASES = (1, 2, 3, 4, 8, 9, 85)  # SectorX_SxSpyborg_Update's states that move it to its target's x and y
GORAS_CHASES = range(7, 13)  # Titania_80193DF0's states that move Goras to its target's x
OBJ_BOSS_AQ_BACOON = 318  # include/sf64object.h
GRANGA_WALKS = (1, 2, 3)  # GRANGA_FORWARD_MISSILE, _BACKWARDS_LASER_PLASMA, _FORWARD_LASER_PLASMA: it walks at its target
FACING, NOT_FACING = 20.0, 40.0  # degrees: the boss faces a player within FACING, and the other one not within NOT_FACING
TURNING = 0.3  # degrees a frame: less is not a turn


def other_boss_run(args, folder, name):
    """One run of OTHER_BOSS_RUNS: both games to the plan's last frame. Returns (the host's boss trace, frames)."""
    level, frames, script, cvars, both = OTHER_BOSS_RUNS[name]
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, frames + 16, script)
    traces = {game: folder / f"{game}-boss.txt" for game in ("host", "client")}
    for path in traces.values():
        if path.exists():
            path.unlink()  # the trace appends
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(frames), **both}
    host, client = session(args, folder, {"SF64_COOP_JOIN_LEVEL": str(level), "SF64_COOP_BOSS_TRACE": str(traces["host"])},
                           {"SF64_COOP_BOSS_TRACE": str(traces["client"])}, env,
                           config={"CVars": {"gInvincible": 1, **cvars}})
    try:
        wait_for([host, client], "done", 900)
    finally:
        host.close()
        client.close()
    compared = compare(host, client, frames)
    # A game runs on a little past `done` before it is stopped, by a number of frames that differs from run to run: the
    # lines both traces hold are compared, and the checks read only the plan's frames, so they count the same each run.
    ours, theirs = boss_trace(traces["host"]), boss_trace(traces["client"])
    n = min(len(ours), len(theirs))
    expect(n >= frames - 40, f"{name}: only {n} lines of boss trace")
    expect(ours[:n] == theirs[:n], f"{name}: the boss traces differ")
    return ours[:min(n, frames)], compared


def facing_story(trace, slot, states, boss_y=None):
    """How the boss in `slot`, in one of `states`, turns (its rot y) on the frames that player 0 and player 1 lie to
    different sides of where it faces: toward player 1 (`turn1`) or toward player 0 (`turn0`). A boss turns at a
    capped rate, so a player that circles close by is seldom right in front of it; the way it turns shows whom it goes
    after. Also: the frames it faces one player within FACING and not the other within NOT_FACING, the frames player 1
    is the nearer, and its kept slot per value."""
    def turn(a):
        return (a + 180.0) % 360.0 - 180.0

    count = {"walk": 0, "near1": 0, "face1": 0, "face0": 0, "turn1": 0, "turn0": 0}
    kept = {}
    last = None
    for row in trace:
        b = row.get(slot, "").split(",")
        if "p1" not in row or len(b) < 8 or int(b[1]) not in states:
            last = None
            continue
        pos = (float(b[2]), float(b[3]) if boss_y is None else boss_y, float(b[4]))
        yaw = float(b[6])
        players = [[float(v) for v in row[f"p{i}"].split(",")[2:5]] for i in (0, 1)]
        dist = [math.dist(pos, p) for p in players]
        want = [turn(math.degrees(math.atan2(p[0] - pos[0], p[2] - pos[2])) - yaw) for p in players]
        count["walk"] += 1
        count["near1"] += dist[1] < dist[0]
        count["face1"] += abs(want[1]) < FACING and abs(want[0]) > NOT_FACING
        count["face0"] += abs(want[0]) < FACING and abs(want[1]) > NOT_FACING
        if last is not None and abs(turn(yaw - last)) > TURNING and (want[0] > 0) != (want[1] > 0):
            count["turn0" if (turn(yaw - last) > 0) == (want[0] > 0) else "turn1"] += 1
        kept[b[7]] = kept.get(b[7], 0) + 1
        last = yaw
    return count, kept


def kept_turns(trace, slots):
    """For the bosses in `slots` (any state): on the frames each keeps player 0 or player 1, how often it turns toward
    that player and how often toward the other one, as in facing_story. Returns {kept: [toward 0, toward 1]} and the
    frames a boss was there."""
    def turn(a):
        return (a + 180.0) % 360.0 - 180.0

    turns = {"0": [0, 0], "1": [0, 0]}
    frames = 0
    for slot in slots:
        last = None
        for row in trace:
            b = row.get(slot, "").split(",")
            if "p1" not in row or len(b) < 8:
                last = None
                continue
            frames += 1
            pos, yaw = (float(b[2]), float(b[4])), float(b[6])
            players = [[float(v) for v in row[f"p{i}"].split(",")[2:5]] for i in (0, 1)]
            want = [turn(math.degrees(math.atan2(p[0] - pos[0], p[2] - pos[1])) - yaw) for p in players]
            if (b[7] in turns and last is not None and abs(turn(yaw - last)) > TURNING and
                    (want[0] > 0) != (want[1] > 0)):
                turns[b[7]][0 if (turn(yaw - last) > 0) == (want[0] > 0) else 1] += 1
            last = yaw
    return turns, frames


def shot_story(trace, prefix):
    """The shots of the boss trace with this prefix (`e` Crusher rings, `o` Sarumarine balls), each followed from the
    first frame its slot shows it to the last: [shots that came nearer player 0 than player 1, the other way round]."""
    near = [0, 0]
    tracks = {}  # slot: [nearest to player 0, nearest to player 1, last row]
    for n, row in enumerate(trace):
        if "p1" not in row:
            continue
        players = [[float(v) for v in row[f"p{i}"].split(",")[2:5]] for i in (0, 1)]
        for key, value in row.items():
            if not (key.startswith(prefix) and key[len(prefix):].isdigit()):
                continue
            pos = [float(v) for v in value.split(",")[1:4]]
            dist = [math.dist(pos, p) for p in players]
            track = tracks.get(key)
            if track is None or track[2] != n - 1:  # a new shot in this slot
                if track is not None:
                    near[0 if track[0] <= track[1] else 1] += 1
                track = [dist[0], dist[1], n]
            track = [min(track[0], dist[0]), min(track[1], dist[1]), n]
            tracks[key] = track
    for track in tracks.values():
        near[0 if track[0] <= track[1] else 1] += 1
    return near


def bacoon_story(trace):
    """Frames on which Aquas' Bacoon looks (its head's yaw, clamped by the game to 40 either way) within FACING of
    player 1 and not within NOT_FACING / 2 of player 0, and the other way round."""
    def turn(a):
        return (a + 180.0) % 360.0 - 180.0

    face = [0, 0]
    frames = 0
    for row in trace:
        boss = next((row[k].split(",") for k in row if re.fullmatch(r"b\d+", k) and
                     row[k].startswith(f"{OBJ_BOSS_AQ_BACOON},")), None)
        if boss is None or "aq" not in row or "p1" not in row or not (4 <= int(boss[1]) < 16):
            continue
        frames += 1
        pos = (float(boss[2]), float(boss[4]))
        yaw = float(row["aq"].split(",")[0])
        players = [[float(v) for v in row[f"p{i}"].split(",")[2:5]] for i in (0, 1)]
        off = [abs(turn(yaw - math.degrees(math.atan2(p[0] - pos[0], p[2] - pos[1])))) for p in players]
        for i in (0, 1):
            face[i] += off[i] < FACING / 2 and off[1 - i] > NOT_FACING / 2
    return face, frames


def other_boss_chase_story(trace, boss_id, states, axes):
    """A boss in a state that moves it to its target across the path (`states`; `axes` 1 for x, 2 for x and y): the
    frames it is nearer player 1 than player 0 on those axes, the other way round, and its kept slot per value."""
    near = [0, 0]
    kept = {}
    for row in trace:
        boss = next((row[k].split(",") for k in row if re.fullmatch(r"b\d+", k) and
                     row[k].startswith(f"{boss_id},")), None)
        if boss is None or "p1" not in row or int(boss[1]) not in states:
            continue
        pos = [float(v) for v in boss[2:2 + axes]]
        players = [[float(v) for v in row[f"p{i}"].split(",")[2:2 + axes]] for i in (0, 1)]
        dist = [math.dist(pos, p) for p in players]
        near[0 if dist[0] < dist[1] else 1] += 1
        kept[boss[7]] = kept.get(boss[7], 0) + 1
    return near, kept


def other_boss_kept_story(trace, boss_id, states, apart=300.0):
    """A boss in a state that moves it to its target's x (`states`), on frames the two players are more than `apart`
    from each other across the path: per kept slot, the frames it is nearer the player it keeps and the frames it is
    nearer the other one ({kept: [nearer kept, nearer other]}; an empty slot, -1, counts against player 0, upstream's
    target)."""
    follow = {}
    for row in trace:
        boss = next((row[k].split(",") for k in row if re.fullmatch(r"b\d+", k) and
                     row[k].startswith(f"{boss_id},")), None)
        if boss is None or "p1" not in row or int(boss[1]) not in states:
            continue
        xs = [float(row[f"p{i}"].split(",")[2]) for i in (0, 1)]
        if abs(xs[0] - xs[1]) <= apart:
            continue
        kept = int(boss[7])
        target = kept if kept in (0, 1) else 0
        mine, other = abs(float(boss[2]) - xs[target]), abs(float(boss[2]) - xs[1 - target])
        follow.setdefault(kept, [0, 0])[0 if mine < other else 1] += 1
    return follow


def other_boss_vulkain_story(trace):
    """Frames on which Solar's Vulkain turns its head (yaw from its body, clamped by the game to 40 either way) within
    FACING / 2 of player 1 and not within NOT_FACING / 2 of player 0, and the other way round, while the head moves."""
    def turn(a):
        return (a + 180.0) % 360.0 - 180.0

    face = [0, 0]
    frames = 0
    last = None
    for row in trace:
        boss = next((row[k].split(",") for k in row if re.fullmatch(r"b\d+", k) and
                     row[k].startswith(f"{OBJ_BOSS_SO_VULKAIN},")), None)
        if boss is None or "so" not in row or "p1" not in row:
            last = None
            continue
        yaw = float(row["so"].split(",")[0])
        if last is None or abs(turn(yaw - last)) < 0.01 and abs(turn(yaw)) < 0.01:
            last = yaw
            continue  # the head at rest
        last = yaw
        frames += 1
        pos = (float(boss[2]), float(boss[4]))
        body = float(boss[6])
        players = [[float(v) for v in row[f"p{i}"].split(",")[2:5]] for i in (0, 1)]
        off = [abs(turn(body + yaw - math.degrees(math.atan2(p[0] - pos[0], p[2] - pos[1])))) for p in players]
        for i in (0, 1):
            face[i] += off[i] < FACING / 2 and off[1 - i] > NOT_FACING / 2
    return face, frames


# Macbeth's train end (wave 7, #220): actor 207 (Macbeth_Actor207_Update, src/overlays/ovl_i5/fox_ma.c), the end of the
# train in the Landmaster fight at the end of Macbeth, with a kept slot of its own (the `ma=` field of the boss trace).
W7MACBETH_GOES = (5, 7, 15)  # its states that move it across the path to its target's x
W7MACBETH_FACES = (4, 5, 6)  # its states in which Macbeth_Actor207_FacePlayer turns it to its target on every frame
W7MACBETH_APART = 300.0  # the players more than this apart across the path, or nobody is the nearer by much


def w7macbeth_story(trace):
    """Macbeth's train end, from the boss trace. Each time it enters one of W7MACBETH_GOES or W7MACBETH_FACES, the human
    then nearer to it (as CoopAim_Nearest measures: x, y and trueZpos, on the row before) is the one it should go after
    in that state. Per that nearer player: the frames of W7MACBETH_GOES on which its x is nearer that player's than the
    other's and the other way round (`goes`), and the frames of W7MACBETH_FACES on which it faces (rot y within FACING)
    that player and not the other (within NOT_FACING) and the other way round (`faces`); only frames with the players
    more than W7MACBETH_APART apart across the path. Also its kept slot per value, over those states."""
    def turn(a):
        return (a + 180.0) % 360.0 - 180.0

    goes = {0: [0, 0], 1: [0, 0]}
    faces = {0: [0, 0], 1: [0, 0]}
    picks = {0: 0, 1: 0}
    kept = {}
    state = None
    pick = None
    last = None
    for row in trace:
        m = row.get("ma", "").split(",")
        if "p1" not in row or len(m) < 8:
            state = None
            last = None
            continue
        now = int(m[1])
        pos = [float(v) for v in m[2:5]]
        players = [[float(v) for v in row[f"p{i}"].split(",")[2:5]] for i in (0, 1)]
        if now != state and now in W7MACBETH_GOES + W7MACBETH_FACES:
            at = last if last is not None else (pos, players)
            dist = [math.dist(at[0], p) for p in at[1]]
            pick = 1 if dist[1] < dist[0] else 0
            picks[pick] += 1
        state = now
        last = (pos, players)
        if now not in W7MACBETH_GOES + W7MACBETH_FACES:
            continue
        kept[m[7]] = kept.get(m[7], 0) + 1
        if abs(players[0][0] - players[1][0]) <= W7MACBETH_APART:
            continue
        if now in W7MACBETH_GOES:
            mine, other = abs(pos[0] - players[pick][0]), abs(pos[0] - players[1 - pick][0])
            goes[pick][0 if mine < other else 1] += 1
        if now in W7MACBETH_FACES:
            yaw = float(m[6])
            off = [abs(turn(yaw - math.degrees(math.atan2(p[0] - pos[0], p[2] - 130.0 - pos[2])))) for p in players]
            if off[pick] < FACING and off[1 - pick] > NOT_FACING:
                faces[pick][0] += 1
            elif off[1 - pick] < FACING and off[pick] > NOT_FACING:
                faces[pick][1] += 1
    return goes, faces, picks, kept


def bolse_cannon_pick(candidates, cannon, fallback):
    """The target Bolse_8018CCE8 picks from `candidates` (slot, (x, y, z)) in slot order: its non-Euclidean compare
    from best dx and dz 10000 (Armips: var_fv1 and var_fa0), with the tie to the later candidate; slot 0 is the
    result when no candidate is under both 10000, and its place is `fallback`."""
    best = (0, fallback)
    best_dx = 10000.0
    best_dz = 10000.0
    for slot, pos in candidates:
        dx = abs(pos[0] - cannon[0])
        dz = abs(pos[2] - cannon[2])
        if not ((best_dx < dx) or (best_dz < dz)):
            best = (slot, pos)
            best_dx = dx
            best_dz = dz
    return best


def bolse_cannons_story(trace):
    """#220: every active Bolse laser cannon aims at the nearest candidate of its rule: player 0, the human of a
    human-flown wingman slot when it flies, and the game's actor for the other slots; a parked or down human is
    skipped, not its stale body actor. Returns (text, wrong, stale_old_picks)."""
    frames = cannons = checks = stale = skipped = 0
    wrong = []
    for row in trace:
        cannon_rows = [(k, [float(v) for v in row[k].split(",")]) for k in row if re.fullmatch(r"bo\d+", k)]
        if not cannon_rows or "p0" not in row or "p1" not in row:
            continue
        bw = {}
        for i in (1, 2, 3):
            if f"bw{i}" in row:
                v = [float(v) for v in row[f"bw{i}"].split(",")]
                bw[i] = (v[2], v[3], v[4])
        if len(bw) != 3:
            continue
        p0 = [float(v) for v in row["p0"].split(",")]
        p1 = [float(v) for v in row["p1"].split(",")]
        pos0 = (p0[2], p0[3], p0[4])
        pos1 = (p1[2], p1[3], p1[4])
        p1_parked = int(p1[1]) != 0
        valid = [(0, pos0)]
        if not p1_parked:
            valid.append((1, pos1))
        valid += [(2, bw[2]), (3, bw[3])]
        old = [(0, pos0), (1, bw[1] if p1_parked else pos1), (2, bw[2]), (3, bw[3])]
        frames += 1
        for key, v in cannon_rows:
            cannon = v[:3]
            target = v[3:6]
            if all(x == 0.0 for x in target):
                skipped += 1  # the cannon did not update on this frame (player 0 is in STANDBY or LEVEL_COMPLETE)
                continue
            cannons += 1
            pick = bolse_cannon_pick(valid, cannon, pos0)
            old_pick = bolse_cannon_pick(old, cannon, pos0)
            checks += 1
            if p1_parked:
                if math.dist(target, pick[1]) > BOLSE_CANNON_TOLERANCE:
                    wrong.append(f"frame {row.get('frame')} {key}: target {target} is not the pick {pick}")
                elif old_pick[0] == 1:
                    stale += 1
                    if math.dist(target, old_pick[1]) <= BOLSE_CANNON_TOLERANCE:
                        wrong.append(f"frame {row.get('frame')} {key}: target {target} is the stale slot 1 body "
                                     f"{old_pick[1]}")
            elif min(math.dist(target, pos) for _, pos in valid) > BOLSE_CANNON_TOLERANCE:
                wrong.append(f"frame {row.get('frame')} {key}: target {target} is not any flying candidate {valid}")
    text = (f"{frames} frames with cannons, {checks} cannon checks ({skipped} before the cannons update), player 1 "
            f"parked while its stale actor would be picked on {stale} checks")
    return text, wrong, stale, cannons


def sc_other_bosses(args, folder):
    """#220: the bosses other than Area 6's and Andross go after the nearer human. granga: Corneria's Granga walks at
    and turns its guns to player 1 when player 1 is the nearer. --levels picks some of OTHER_BOSS_RUNS."""
    only = getattr(args, "levels", None)
    lines = []
    for name in OTHER_BOSS_RUNS:
        if only and name not in only:
            continue
        trace, frames = other_boss_run(args, folder / name, name)
        if name == "granga":
            count, kept = facing_story(trace, "b0", GRANGA_WALKS)
            text = (f"{count['walk']} walking frames, player 1 the nearer on {count['near1']}; it turns toward player 1 "
                    f"on {count['turn1']}, toward player 0 on {count['turn0']}; faces player 1 on {count['face1']}, "
                    f"player 0 on {count['face0']}; kept {', '.join(f'{k}: {v}' for k, v in sorted(kept.items()))}")
            expect(count["turn1"] > 2 * count["turn0"], f"granga: the Granga goes after player 0: {text}")
            expect(count["near1"] * 2 > count["walk"], f"granga: player 1 was not the nearer one: {text}")
            lines.append(f"granga: same hash on {frames} frames; {text}")
        if name == "shogun":
            # Each Shogun picks its target among its kept human and the wingmen, so it often goes after a wingman: what
            # counts is that it keeps player 1 often, the nearer one, and turns toward whom it keeps.
            turns, seen = kept_turns(trace, ("b0", "b1", "b2"))
            kept1 = sum(1 for row in trace for slot in ("b0", "b1", "b2")
                        if len(row.get(slot, "").split(",")) >= 8 and row[slot].split(",")[7] == "1")
            text = (f"{seen} Shogun frames, player 1 kept on {kept1}; keeping player 1 it turns toward player 1 on "
                    f"{turns['1'][1]}, toward player 0 on {turns['1'][0]}; keeping player 0 toward player 0 on "
                    f"{turns['0'][0]}, toward player 1 on {turns['0'][1]}")
            expect(kept1 * 4 > seen, f"shogun: the Shoguns seldom keep player 1: {text}")
            # Chasing a wingman it turns either way, so the margin is smaller than the Granga's.
            expect(turns["1"][1] * 2 > turns["1"][0] * 3,
                   f"shogun: a Shogun that keeps player 1 does not go after it: {text}")
            lines.append(f"shogun: same hash on {frames} frames; {text}")
        if name in ("crusher", "sarumarine"):
            near = shot_story(trace, "e" if name == "crusher" else "o")
            what = "rings" if name == "crusher" else "balls"
            kept = {}
            for row in trace:
                b = row.get("b0", "").split(",")
                if len(b) >= 8:
                    kept[b[7]] = kept.get(b[7], 0) + 1
            text = (f"{sum(near)} {what}, {near[1]} came nearest player 1, {near[0]} player 0; boss kept "
                    f"{', '.join(f'{k}: {v}' for k, v in sorted(kept.items()))}")
            expect(sum(near) >= 4, f"{name}: too few {what} to tell: {text}")
            # The Crusher's rings start at its two sides and each homes in on the human nearest to it: about half go
            # to each side. The Sarumarine's balls fly where its kept human is.
            want = near[1] * 3 >= sum(near) if name == "crusher" else near[1] > 2 * near[0]
            expect(want, f"{name}: the {what} go after player 0: {text}")
            lines.append(f"{name}: same hash on {frames} frames; {text}")
        if name == "bacoon":
            face, seen = bacoon_story(trace)
            text = f"{seen} frames it looks about, at player 1 on {face[1]}, at player 0 on {face[0]}"
            expect(face[1] > 2 * face[0], f"bacoon: the Bacoon looks at player 0: {text}")
            lines.append(f"bacoon: same hash on {frames} frames; {text}")
        if name == "spyborg":
            near, kept = other_boss_chase_story(trace, OBJ_BOSS_SX_SPYBORG, SPYBORG_CHASES, 2)
            text = (f"{sum(near)} frames it goes after its target, nearer player 1 on {near[1]}, player 0 on {near[0]}; "
                    f"kept {', '.join(f'{k}: {v}' for k, v in sorted(kept.items()))}")
            expect(sum(near) >= 300, f"{name}: too few frames of the chase to tell: {text}")
            expect(near[1] > 2 * near[0], f"{name}: the boss goes after player 0: {text}")
            lines.append(f"{name}: same hash on {frames} frames; {text}")
        if name == "goras":
            # Two pilots: either player can be the nearer one, so the check reads whom Goras keeps.
            follow = other_boss_kept_story(trace, OBJ_BOSS_TI_GORAS, GORAS_CHASES)
            text = (f"chase frames with the players apart, per kept slot (nearer the kept player, nearer the other): "
                    f"{', '.join(f'{k}: {v[0]}, {v[1]}' for k, v in sorted(follow.items())) or 'none'}")
            mine = sum(v[0] for v in follow.values())
            other = sum(v[1] for v in follow.values())
            expect(mine + other >= 300, f"goras: too few frames of the chase to tell: {text}")
            expect(sum(follow.get(1, [0, 0])) >= 100, f"goras: Goras seldom keeps player 1: {text}")
            expect(mine > 2 * other, f"goras: Goras does not go after the player it keeps: {text}")
            lines.append(f"goras: same hash on {frames} frames; {text}")
        if name == "vulkain":
            face, seen = other_boss_vulkain_story(trace)
            text = f"{seen} frames its head moves, at player 1 on {face[1]}, at player 0 on {face[0]}"
            expect(sum(face) >= 30, f"vulkain: too few frames of the Vulkain's head to tell: {text}")
            expect(face[1] > 2 * face[0], f"vulkain: the Vulkain turns its head to player 0: {text}")
            lines.append(f"vulkain: same hash on {frames} frames; {text}")
        if name == "macbeth":
            goes, faces, picks, kept = w7macbeth_story(trace)
            text = (f"states picked with player 1 the nearer {picks[1]}, player 0 {picks[0]}; going across the path "
                    f"with player 1 the nearer it goes to player 1 on {goes[1][0]}, to player 0 on {goes[1][1]}, with "
                    f"player 0 the nearer to player 0 on {goes[0][0]}, to player 1 on {goes[0][1]}; facing, with player 1 "
                    f"the nearer, player 1 on {faces[1][0]}, player 0 on {faces[1][1]}, with player 0 the nearer, player "
                    f"0 on {faces[0][0]}, player 1 on {faces[0][1]}; kept "
                    f"{', '.join(f'{k}: {v}' for k, v in sorted(kept.items()))}")
            # Player 1 drives the train's side of the path, so it is mostly the nearer one when a state starts. What
            # counts is that the train's end goes after whoever is the nearer then: player 1 there, and player 0 when
            # player 0 is (seldom here, so that half is not asked to be large).
            expect(sum(goes[1]) >= 100 and sum(faces[1]) >= 50,
                   f"macbeth: too few frames with player 1 the nearer to tell: {text}")
            wrong = [what for what, v in (("goes to", goes[1]), ("faces", faces[1])) if not v[0] > 2 * v[1]]
            expect(not wrong, f"macbeth: the train's end {' and '.join(wrong)} player 0 while player 1 is nearer: {text}")
            expect(goes[0][0] + faces[0][0] >= 2 * (goes[0][1] + faces[0][1]),
                   f"macbeth: the train's end goes after player 1 while player 0 is nearer: {text}")
            lines.append(f"macbeth: same hash on {frames} frames; {text}")
        if name == "bolse":
            text, wrong, stale, cannons = bolse_cannons_story(trace)
            expect(cannons > 0, f"bolse: no active laser cannon check in the trace: {text}")
            expect(not wrong, f"bolse: a cannon does not aim at the nearest flying candidate ({len(wrong)} checks), first "
                              f"{wrong[:3]}: {text}")
            expect(stale > 0, f"bolse: player 1 was never parked with its stale actor the old pick, so the run says "
                              f"nothing about the body actor: {text}")
            lines.append(f"bolse: same hash on {frames} frames; {text}")
    return "; ".join(lines)


# ---- sy_robot_spread (#273) ----
# Some of Sector Y's robots spread their shot (SectorY_SyRobot_Update, iwork[19] != 0): the point they aim at is moved
# by RAND_FLOAT_CENTERED(300.0f) in x and in y, (Rand_ZeroOne() - 0.5f) * 300 (include/macros.h), and Rand_ZeroOne is
# in [0, 1) (src/sys/sys_math.c): each axis by -150 up to just under 150, uniform, mean 0, root mean square 86.6.
W8_SYROBOT_LEVEL = 5  # LEVEL_SECTOR_Y, campaign.py's "sector-y"
W8_SYROBOT_STEER = 650  # both players fly from level frame 611 in Sector Y with this file's seeds (FOX_REFILL_LEVELS)
W8_SYROBOT_FRAMES = 9500  # robot 89 (level script 89, the last that spreads) fires at about level frame 8500
W8_SYROBOT_BOUND = 150.0
W8_SYROBOT_TOLERANCE = 2.0  # how far a shot aimed straight at a player may miss it here: the trace's printed digits
W8_SYROBOT_MIN_AT_1 = 6  # spread shots with player 1 the nearer, fewer is too few to tell
W8_SYROBOT_LINE = re.compile(r"syrobot level=(\d+) frame=(\d+) slot=(\d+) script=(\d+) spread=(-?\d+) start=(\S+) "
                             r"dir=(\S+)((?: p\d=\S+)+)$")


def w8_syrobot_script(frame, player):
    """Sector Y's rails: from W8_SYROBOT_STEER player 0 holds the top left; player 1 never steers and flies where it
    joined, near the middle of the path (250, 80). The robots that spread their shots fire from the middle (level
    scripts 66, 22 and 89), so player 1 is the nearer one for most of their shots."""
    if frame < W8_SYROBOT_STEER or player != 0:
        return 0, 0, 0
    return 0, -70, -60


W8_SYROBOT_UP = (5500, 7500)  # frames in which the players between the first and the last climb (#329)


def w8_syrobot_script_many(players):
    """w8_syrobot_script for more than two players (#329). The players after the first fly where they joined, and in
    that flight the robots of level script 67 (level frames 6500 to 6700) have them all in one place, low on the right
    (x 1100, a tie that goes to player 1), so the last player was never the nearest to a spread shot
    (sy_robot_spread_four: 10 around player 1, 2 around player 2, none around player 3). So the players between the
    first and the last climb for W8_SYROBOT_UP and leave the last one the nearest to those robots."""
    def script(frame, player):
        if 0 < player < players - 1:
            return (0, 0, -60) if W8_SYROBOT_UP[0] <= frame < W8_SYROBOT_UP[1] else (0, 0, 0)
        return w8_syrobot_script(frame, player)
    return script


def w8_syrobot_rows(path):
    """The syrobot lines of an aim trace (src/port/coop/test/aim_trace.h): one dict per robot shot."""
    rows = []
    if not path.exists():
        return rows
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        match = W8_SYROBOT_LINE.match(line)
        if not match:
            continue
        players = {}
        for part in match.group(8).split():
            key, value = part.split("=")
            values = value.split(",")
            players[int(key[1:])] = ([float(v) for v in values[:3]], values[3] == "1")
        rows.append({"level": int(match.group(1)), "frame": int(match.group(2)), "script": int(match.group(4)),
                     "spread": int(match.group(5)), "start": [float(v) for v in match.group(6).split(",")],
                     "dir": [float(v) for v in match.group(7).split(",")], "players": players, "line": line})
    return rows


def w8_syrobot_nearest(row):
    """The player the shot aims at by the rule of src/port/coop/game/aim.c: of the players that may be aimed at, the
    nearest to the shot's start, a tie to the lower index."""
    best, best_dist = 0, None
    for i in sorted(row["players"]):
        pos, flies = row["players"][i]
        if not flies:
            continue
        dist = sum((a - b) ** 2 for a, b in zip(pos, row["start"]))
        if best_dist is None or dist < best_dist:
            best, best_dist = i, dist
    return best


def w8_syrobot_miss(row, player):
    """Where the shot crosses the depth (trueZpos) of `player`, less that player's x and y: the offset of the point the
    robot aimed at from that player. None for a shot that does not fly along z."""
    (px, py, pz), _ = row["players"][player]
    sx, sy, sz = row["start"]
    dx, dy, dz = row["dir"]
    if abs(dz) < 1e-6:
        return None
    t = (pz - sz) / dz
    return sx + t * dx - px, sy + t * dy - py


def w8_syrobot_spread_text(misses):
    if not misses:
        return "none"
    xs, ys = [m[0] for m in misses], [m[1] for m in misses]
    rms = math.sqrt(sum(v * v for v in xs + ys) / (2 * len(misses)))
    return (f"x {min(xs):.0f} to {max(xs):.0f} (mean {sum(xs) / len(xs):.0f}), y {min(ys):.0f} to {max(ys):.0f} "
            f"(mean {sum(ys) / len(ys):.0f}), root mean square {rms:.0f}")


def w8_syrobot_run(args, folder, rows_of, what, players=2):
    """Sector Y's rails as w8_syrobot_script flies them, with the aim trace on every game (gInvincible). Returns (the
    frames compared, the rows rows_of(path) reads from the host's trace that every game's trace holds alike)."""
    traces, client_envs = aim_traces(folder, players)
    games = run_short(args, folder, script=w8_syrobot_script if players == 2 else w8_syrobot_script_many(players),
                      frames=W8_SYROBOT_FRAMES,
                      host_env={"SF64_COOP_JOIN_LEVEL": str(W8_SYROBOT_LEVEL),
                                "SF64_COOP_AIM_TRACE": str(traces["host"])},
                      client_envs=client_envs, config={"CVars": {"gInvincible": 1}}, seconds=1200, players=players)
    frames = compare_all(games, W8_SYROBOT_FRAMES)
    # A game runs on a little past `done`: the lines every trace holds are compared, the checks read the plan's frames.
    n = len(same_trace(games, lambda game: [row["line"] for row in rows_of(traces[game.name])], what))
    return frames, rows_of(traces["host"])[:n]


def sc_sy_robot_spread(args, folder, players=2):
    """#273: Sector Y's robots spread a shot around the human it aims at. On the rails player 0 holds the top left and
    player 1 flies in the middle, near the robots that spread. Each robot shot is read from the aim trace's syrobot
    lines: a plain one flies at the nearest human, a spread one at a point at most W8_SYROBOT_BOUND from it in x and y,
    and the spread shots at player 1 are spread: none straight at it, root mean square at least a fifth of the bound."""
    frames, ours = w8_syrobot_run(args, folder, w8_syrobot_rows, "robot shot lines", players)
    rows = [row for row in ours if row["level"] == W8_SYROBOT_LEVEL and row["frame"] <= W8_SYROBOT_FRAMES]
    expect(rows, "no robot shot in the trace (a build without the syrobot line of aim_trace.h writes none)")
    problems, text = w8_syrobot_story(rows, players)
    expect(not problems, f"{'; '.join(problems)}. {text}")
    return f"same hash on {frames} frames; {text}"


# ---- sy_robot_pose (#281, item 1) ----
# While a Sector Y robot aims (SectorY_SyRobot_Update, work_046 1 or 2) it turns its head and gun to a player. Each
# angle goes a fixed part of the way to its target per frame (Math_SmoothStepToAngle: `scale` of the difference, at most
# `most`), so the angle before and after a frame gives the target the game used: before + step / scale while the step is
# under the cap, else only the side it lies on. The aim trace's sypose line holds both and, per player, the yaw and
# pitch the robot would turn to for that player (aim_trace.h). Upstream the target is player 0's, whoever the shot
# flies at.
W9_SYPOSE_LINE = re.compile(r"sypose level=(\d+) frame=(\d+) slot=(\d+) body=(\d) before=(\S+) after=(\S+) "
                            r"start=(\S+)((?: w\d=\S+)+)((?: p\d=\S+)+)$")
# name, index into the line's 5 angles, the part of w<n> it turns to (0 yaw, 1 pitch), scale, cap, when it applies
# (body 0: the robot turns its head; None: also when it turns its body). The body's own yaw (obj.rot.y, the fifth
# angle) is left out: it does not step to one target, 117 of its 291 steps in a run of the base fit neither player.
W9_SYPOSE_ANGLES = (("head pitch", 0, 1, 0.1, 2.0, None), ("head yaw", 1, 0, 0.1, 2.0, 0),
                    ("gun pitch", 3, 1, 0.2, 5.0, None))
W9_SYPOSE_APART = 5.0  # degrees between the two players' targets for an angle, or the angle cannot tell them apart
W9_SYPOSE_MIN = 100  # angle steps that tell, with player 1 the nearer; fewer is too few
W9_SYPOSE_SHARE = 0.9


def w9_turn(angle):
    """An angle difference in (-180, 180]."""
    return (angle + 180.0) % 360.0 - 180.0


def w9_sypose_rows(path):
    """The sypose lines of an aim trace: one dict per robot and frame."""
    rows = []
    if not path.exists():
        return rows
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        match = W9_SYPOSE_LINE.match(line)
        if not match:
            continue
        wants = {int(part.split("=")[0][1:]): [float(v) for v in part.split("=")[1].split(",")]
                 for part in match.group(8).split()}
        players = {}
        for part in match.group(9).split():
            key, value = part.split("=")
            values = value.split(",")
            players[int(key[1:])] = ([float(v) for v in values[:3]], values[3] == "1")
        rows.append({"level": int(match.group(1)), "frame": int(match.group(2)), "slot": int(match.group(3)),
                     "body": int(match.group(4)), "before": [float(v) for v in match.group(5).split(",")],
                     "after": [float(v) for v in match.group(6).split(",")],
                     "start": [float(v) for v in match.group(7).split(",")], "wants": wants, "players": players,
                     "line": line})
    return rows


def w9_sypose_votes(row, aimed=None):
    """For each angle of W9_SYPOSE_ANGLES that can tell on this frame: the player whose target the robot turned it to,
    or None for nobody's. With two players an angle tells when their two targets are W9_SYPOSE_APART apart. With more
    (#329) `aimed` is the player the rule names, the nearest: an angle tells it from the players whose targets are that
    far from its own (the others fly too near it to tell, and are left out), and the vote is `aimed` when the step
    fits its target, else the one of those players whose target it fits."""
    players = sorted(row["wants"])
    if aimed is None:
        aimed = 0  # two players: either is apart from the other or neither, so it does not matter which is asked
    votes = []
    for _, index, part, scale, most, body in W9_SYPOSE_ANGLES:
        if body is not None and body != row["body"]:
            continue
        want = {i: row["wants"][i][part] for i in players}
        rest = [i for i in players if i != aimed and abs(w9_turn(want[i] - want[aimed])) >= W9_SYPOSE_APART]
        if not rest:
            continue
        before = row["before"][index]
        step = w9_turn(row["after"][index] - before)
        if abs(step) < most - 0.01:
            off = {i: abs(w9_turn(before + step / scale - want[i])) for i in [aimed] + rest}
            near = min(off, key=lambda i: (off[i], i != aimed, i))
            votes.append(near if off[near] < W9_SYPOSE_APART / 2 else None)
        else:
            side = {i: w9_turn(want[i] - before) * step > 0 for i in [aimed] + rest}
            if len(set(side.values())) == 2:
                votes.append(aimed if side[aimed] else next(i for i in rest if side[i]))
    return votes


def w9_sypose_story(rows, players=2):
    """The checks of sy_robot_pose on its pose lines: (the problems found, the summary). count[n] is, for the frames
    with player n the nearest, the angle steps to its own direction, to another player's and to nobody's."""
    count = {nearest: [0, 0, 0] for nearest in range(players)}
    for row in rows:
        nearest = w8_syrobot_nearest(row)
        for vote in w9_sypose_votes(row, nearest if players > 2 else None):
            count[nearest][0 if vote == nearest else 2 if vote is None else 1] += 1
    robots = len({(row["slot"], row["frame"] // 200) for row in rows})
    if players == 2:
        text = (f"{len(rows)} frames of robots aiming (about {robots} robots); with player 1 the nearer, "
                f"{count[1][0]} angle steps go to player 1's direction, {count[1][1]} to player 0's, {count[1][2]} to "
                f"neither; with player 0 the nearer, {count[0][0]} to player 0's, {count[0][1]} to player 1's, "
                f"{count[0][2]} to neither")
    else:
        text = (f"{len(rows)} frames of robots aiming (about {robots} robots); angle steps to the nearest player's "
                f"direction, to another's, to nobody's: "
                + "; ".join(f"with player {n} the nearest {count[n][0]}, {count[n][1]}, {count[n][2]}"
                            for n in (*range(1, players), 0)))
    problems = []
    own = sum(count[n][0] for n in range(1, players))
    told = sum(sum(count[n]) for n in range(1, players))
    whom = "player 1" if players == 2 else "a player after the first"
    if told < W9_SYPOSE_MIN:
        problems.append(f"too few angle steps tell the players apart with {whom} the nearer")
    elif own < W9_SYPOSE_SHARE * told:
        problems.append(f"the robots turn head and gun to player 0 while {whom} is the nearer, the one they shoot at")
    for n in range(2, players):
        if count[n][0] == 0:
            problems.append(f"no angle step tells with player {n} the nearest: the run says nothing about it")
    if count[0][0] < W9_SYPOSE_SHARE * sum(count[0]):
        problems.append("the robots do not turn to player 0 when it is the nearer")
    return problems, text


def sc_sy_robot_pose(args, folder, players=2):
    """#281: a Sector Y robot turns its head and gun to the human its shot flies at, the nearest. The flight of
    sy_robot_spread; from the aim trace's sypose lines, the target of each angle step that can tell the two players
    apart: with player 1 the nearer it is player 1's, with player 0 the nearer player 0's. Upstream it is player 0's
    always. With more players (#329): the target of each step that can tell the nearest player from every other."""
    frames, ours = w8_syrobot_run(args, folder, w9_sypose_rows, "robot pose lines", players)
    rows = [row for row in ours if row["level"] == W8_SYROBOT_LEVEL and row["frame"] <= W8_SYROBOT_FRAMES]
    expect(rows, "no robot pose in the trace (a build without the sypose line of aim_trace.h writes none)")
    problems, text = w9_sypose_story(rows, players)
    expect(not problems, f"{'; '.join(problems)}. {text}")
    return f"same hash on {frames} frames; {text}"


# ---- granga_spread (#281, item 2) ----
# The Granga's gun spreads its plasma shot (Corneria_CoGranga_HandleAttacks, GRANGA_ATTACK_PLASMA,
# src/overlays/ovl_i1/fox_co.c): the point it aims at is the aimed human moved by RAND_FLOAT_CENTERED(300.0f) in x, y
# and z, each by -150 up to just under 150. The aim trace's plasma line gives the shot's start, its direction and the
# players; the shot is a straight line, and how near that line passes a player says whom it was aimed at.
W9_PLASMA_LEVEL = 0  # LEVEL_CORNERIA
W9_PLASMA_FRAMES = JOIN_FRAME + 100 + 5900
W9_PLASMA_BOUND = 150.0 * math.sqrt(3.0)  # the farthest the spread point is from the aimed human
W9_PLASMA_STRAIGHT = 2.0  # a line that passes a player this near was aimed at that player itself
W9_PLASMA_MIN = 6  # plasma shots, and those with player 1 the nearer; fewer is too few to tell
W9_PLASMA_LINE = re.compile(r"plasma level=(\d+) frame=(\d+) start=(\S+) dir=(\S+)((?: p\d=\S+)+)$")
W9_PLASMA_TURN = JOIN_FRAME + 476  # GRANGA_CIRCLE: flying straight, the players pass the Granga's start about here


def w9_plasma_script(frame, player):
    """Corneria: player 0 presses L (gDebugJumpToAllRange) at JOIN_FRAME + 100; then both players fly the same input,
    straight into the middle of the Granga's ground and in a circle there, side by side as they joined. So the two are
    about as far from the Granga's gun, each the nearer at times, and a spread that moves one of them can make the
    other the nearer."""
    if frame == JOIN_FRAME + 100 and player == 0:
        return BUTTON_L, 0, 0
    return (0, 70, 0) if frame >= W9_PLASMA_TURN else (0, 0, 0)


def w9_plasma_rows(path):
    rows = []
    if not path.exists():
        return rows
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        match = W9_PLASMA_LINE.match(line)
        if not match:
            continue
        players = {}
        for part in match.group(5).split():
            key, value = part.split("=")
            values = value.split(",")
            players[int(key[1:])] = ([float(v) for v in values[:3]], values[3] == "1")
        rows.append({"level": int(match.group(1)), "frame": int(match.group(2)),
                     "start": [float(v) for v in match.group(3).split(",")],
                     "dir": [float(v) for v in match.group(4).split(",")], "players": players, "line": line})
    return rows


def w9_plasma_pass(row, player):
    """How near the shot's line passes `player`."""
    to = [a - b for a, b in zip(row["players"][player][0], row["start"])]
    length = math.sqrt(sum(d * d for d in row["dir"]))
    along = sum(a * d for a, d in zip(to, row["dir"])) / length
    return math.sqrt(max(sum(a * a for a in to) - along * along, 0.0))


def sc_granga_spread(args, folder, players=2):
    """#281: the Granga's plasma spread lands around the human the shot aims at, the nearest to its gun, also when the
    spread point lies nearer to another human. Both players fly the same circle side by side over the Granga, so each
    is the nearer at times. From the aim trace's plasma lines: every shot's line passes within the spread
    (W9_PLASMA_BOUND) of the human nearest to its start, and no shot flies straight at a human: a shot that does was
    aimed at a human the spread did not move."""
    traces, client_envs = aim_traces(folder, players)
    games = run_short(args, folder, script=w9_plasma_script, frames=W9_PLASMA_FRAMES,
                      host_env={"SF64_COOP_JOIN_LEVEL": str(W9_PLASMA_LEVEL),
                                "SF64_COOP_AIM_TRACE": str(traces["host"])},
                      client_envs=client_envs, config={"CVars": {"gInvincible": 1, "gDebugJumpToAllRange": 1}},
                      seconds=1200, players=players)
    frames = compare_all(games, W9_PLASMA_FRAMES)
    n = len(same_trace(games, lambda game: [row["line"] for row in w9_plasma_rows(traces[game.name])],
                       "plasma lines"))
    rows = [row for row in w9_plasma_rows(traces["host"])[:n]
            if row["level"] == W9_PLASMA_LEVEL and row["frame"] <= W9_PLASMA_FRAMES]
    expect(rows, "no plasma shot in the trace (a build without the plasma line of aim_trace.h writes none, or the "
                 "Granga did not fire its gun)")
    problems, text = w9_plasma_story(rows, players)
    expect(not problems, f"{'; '.join(problems)}. {text}")
    return f"same hash on {frames} frames; {text}"


def w9_plasma_story(rows, players=2):
    """The checks of granga_spread on its plasma shots: (the problems found, the summary). With more than two players
    the count asked of player 1's shots is asked of the shots at the players after the first, taken together."""
    at = {0: [], 1: []}
    off, straight = [], []
    for row in rows:
        aimed = w8_syrobot_nearest(row)
        passes = {i: w9_plasma_pass(row, i) for i in sorted(row["players"])}
        at.setdefault(aimed, []).append(passes[aimed])
        for i, near in passes.items():
            if near <= W9_PLASMA_STRAIGHT:
                straight.append(f"frame {row['frame']}: at player {i} ({near:.1f}), the nearest was player {aimed}")
        if passes[aimed] > W9_PLASMA_BOUND + W9_PLASMA_STRAIGHT:
            off.append(f"frame {row['frame']} passes player {aimed}, the nearest, at {passes[aimed]:.0f}")

    def spread(values):
        return f"{min(values):.0f} to {max(values):.0f} (mean {sum(values) / len(values):.0f})" if values else "none"

    text = f"{len(rows)} plasma shots; " + "; ".join(
        f"{len(at.get(player, []))} with player {player} the nearer, they pass it at {spread(at.get(player, []))}"
        for player in (1, 0, *range(2, players)))
    problems = []
    others = spread_others(at, players, problems, "plasma shot")
    if straight:
        problems.append(f"{len(straight)} of {len(rows)} spread shots fly straight at a human ({'; '.join(straight)})")
    if off:
        problems.append(f"{len(off)} shots are not around the nearest human, more than {W9_PLASMA_BOUND:.0f} off "
                        f"({'; '.join(off)})")
    if len(rows) < W9_PLASMA_MIN or len(others) < W9_PLASMA_MIN:
        problems.append("too few plasma shots, or too few with "
                        + ("player 1" if players == 2 else "a player after the first") + " the nearer, to tell")
    return problems, text


def spread_others(at, players, problems, what):
    """For a spread story with more than two players (#329): the shots around every player after the first, as one
    list, and a problem for each such player no shot was around (the run says nothing about it). With two players the
    list is player 1's."""
    for player in range(2, players):
        if not at.get(player):
            problems.append(f"no {what} with player {player} the nearest: the run says nothing about it")
    return [m for player in range(1, players) for m in at.get(player, [])]


def w8_syrobot_story(rows, players=2):
    """The checks of sy_robot_spread on its robot shots: (the problems found, the summary). With more than two players
    what is asked of player 1's shots is asked of the shots around every player after the first, taken together."""
    plain = [row for row in rows if row["spread"] == 0]
    spread = [row for row in rows if row["spread"] != 0]
    worst = 0.0
    wide = []  # plain shots that miss the nearest human
    for row in plain:
        miss = w8_syrobot_miss(row, w8_syrobot_nearest(row))
        if miss is not None:
            worst = max(worst, abs(miss[0]), abs(miss[1]))
            if max(abs(miss[0]), abs(miss[1])) > W8_SYROBOT_TOLERANCE:
                wide.append(f"frame {row['frame']} misses player {w8_syrobot_nearest(row)} by {miss[0]:.1f}, "
                            f"{miss[1]:.1f}")
    at = {0: [], 1: []}
    off = []  # spread shots that are not around the nearest human
    for row in spread:
        aimed = w8_syrobot_nearest(row)
        miss = w8_syrobot_miss(row, aimed)
        if miss is None:
            continue
        if max(abs(miss[0]), abs(miss[1])) > W8_SYROBOT_BOUND + W8_SYROBOT_TOLERANCE:
            off.append(f"frame {row['frame']} misses player {aimed} by {miss[0]:.0f}, {miss[1]:.0f}")
            continue
        at.setdefault(aimed, []).append(miss)
    by_command = {value: sum(1 for row in spread if row["spread"] == value)
                  for value in sorted({row["spread"] for row in spread})}
    text = (f"{len(rows)} robot shots: {len(plain)} plain, all within {worst:.2f} of the nearest human; {len(spread)} "
            f"spread (iwork[19] {', '.join(f'{k}: {v}' for k, v in by_command.items()) or 'none'}), "
            + "; ".join(f"{len(at.get(player, []))} around player {player}, the nearer: "
                        f"{w8_syrobot_spread_text(at.get(player, []))}" for player in (1, 0, *range(2, players))))
    problems = []
    others = spread_others(at, players, problems, "spread shot")
    whom = "player 1" if players == 2 else "the players after the first"
    if wide:
        problems.append(f"{len(wide)} plain shots miss the nearest human ({'; '.join(wide)})")
    if off:
        problems.append(f"{len(off)} of {len(spread)} spread shots are not around the nearest human, more than "
                        f"{W8_SYROBOT_BOUND:.0f} off in x or y ({'; '.join(off)})")
    if len(others) < W8_SYROBOT_MIN_AT_1:
        problems.append(f"too few spread shots around {whom} to tell, {len(others)}")
    straight = sum(1 for m in others if abs(m[0]) <= W8_SYROBOT_TOLERANCE and abs(m[1]) <= W8_SYROBOT_TOLERANCE)
    if straight:
        problems.append(f"{straight} of the {len(others)} spread shots with {whom} the nearer fly straight at it")
    if others and math.sqrt(sum(m[0] ** 2 + m[1] ** 2 for m in others) / (2 * len(others))) < W8_SYROBOT_BOUND / 5:
        problems.append(f"the spread around {whom} is too small")
    every = at[0] + others
    if every and any(abs(sum(m[axis] for m in every) / len(every)) >= W8_SYROBOT_BOUND / 2 for axis in (0, 1)):
        problems.append("the spread is not centred on the human aimed at")
    return problems, text


# Macbeth's ram at the end of the track (wave 7, #220; the owner's choice of 2026-11-12): once the track's stage reaches 4
# the train's end rams player 0 (Macbeth_Actor207_Update, states 18 and 19) and zeroes its shields at every touch. That
# ends the try as upstream: player 0 goes down, past decision 0007's refill (CoopPlayers_RefillFox). The run: pilots on
# both clients, in lanes apart once the fight is on, without gInvincible (it keeps a hit from taking a tank down), a pool of
# W7MACBETH_RAM_POOL lives so that both reach the fight, and SF64_COOP_MA_TRACK_END, which gives the track's stage 4 the
# first time the train's end is in state 4, so it rams at once.
W7MACBETH_RAM_FRAMES = 8000  # the fight starts at about level frame 6400; the ram and player 0's down come within 400
W7MACBETH_RAM_POOL = 90
W7MACBETH_RAM_WAIT = 600  # frames from the ram's start (state 19) by which player 0 has to be down


def w7macbeth_ram_story(boss_rows, view):
    """From the host's boss trace and view trace: the frame the train's end starts its ram (state 19), the frames on which
    player 0 was refilled from then on (a life gone from the pool while it stays ACTIVE and player 1 does not come back),
    the first frame it is DOWN, and the pool when the ram starts. Only up to the level's start again (frames go back)."""
    start = next((int(r["frame"]) for r in boss_rows if r.get("ma", "").split(",")[1:2] == ["19"]), None)
    if start is None:
        return None, [], None, None
    rows = []
    for row in view.rows:
        if row.frame < start:
            continue
        if rows and row.frame <= rows[-1].frame:
            break  # the level started again
        rows.append(row)
    refills = []
    for before, now in zip(rows, rows[1:]):
        p, q = before.players[0], now.players[0]
        came_back = len(now.players) > 1 and before.players[1].parked and not now.players[1].parked
        if q.lives == p.lives - 1 and q.state == player_trace.ACTIVE and not came_back:
            refills.append(now.frame)
    down = next((r.frame for r in rows if r.players[0].state == PLAYERSTATE_DOWN), None)
    return start, refills, down, (rows[0].players[0].lives if rows else None)


def sc_w7macbeth_ram(args, folder):
    """#220, the owner's choice of 2026-11-12: Macbeth's train end rams player 0 at the end of the track, and that ends the
    try as upstream: player 0 goes down at the ram, once, and is not refilled under it (decision 0007's refill would buy
    only the next ram, about every 31 frames, until the pool is gone). Hashes equal on both games."""
    folder.mkdir(parents=True, exist_ok=True)
    frames = W7MACBETH_RAM_FRAMES
    traces = {name: folder / f"{name}-boss.txt" for name in ("host", "client")}
    views = {name: folder / f"{name}-view.txt" for name in ("host", "client")}
    for path in [*traces.values(), *views.values()]:
        if path.exists():
            path.unlink()  # the traces append
    both = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt", "SF64_COOP_PILOT_LANES": "60,-60",
            "SF64_COOP_MA_TRACK_END": "1", "SF64_COOP_VIEW_POKE": f"100:0:lives:{W7MACBETH_RAM_POOL}",
            "SF64_COOP_LOCKSTEP_END": str(frames)}
    host, client = session(args, folder, {"SF64_COOP_JOIN_LEVEL": "11", "SF64_COOP_BOSS_TRACE": str(traces["host"]),
                                          "SF64_COOP_VIEW_TRACE": str(views["host"])},
                           {"SF64_COOP_BOSS_TRACE": str(traces["client"]), "SF64_COOP_VIEW_TRACE": str(views["client"])},
                           both, config={"CVars": {}})
    try:
        wait_for([host, client], "done", 900)
    finally:
        host.close()
        client.close()
    compared = compare(host, client, frames)
    stories = [w7macbeth_ram_story(boss_trace(traces[name]), view_check.read_trace(1, views[name]))
               for name in ("host", "client")]
    expect(stories[0] == stories[1], f"w7macbeth_ram: the games differ: host {stories[0]}, client {stories[1]}")
    start, refills, down, pool = stories[0]
    expect(start is not None, f"w7macbeth_ram: the train's end never started its ram (state 19) in {frames} frames")
    text = (f"the ram starts at frame {start} with {pool} lives in the pool; player 0 refilled under it "
            f"{len(refills)} times{f' (first {refills[0]}, last {refills[-1]})' if refills else ''}, down at "
            f"{down if down is not None else 'no frame'}")
    expect(not refills, f"w7macbeth_ram: player 0 is refilled under the ram, so it drains the pool: {text}")
    expect(down is not None and down - start <= W7MACBETH_RAM_WAIT,
           f"w7macbeth_ram: player 0 does not go down at the ram: {text}")
    return f"same hash on {compared} frames; {text}"


EELS_FRAMES = 9000  # Aquas from the join: the Bacoon lets its eels out from about level frame 5600 on
EEL_PUFF_SCALE = 3.0  # the smoke of an eel's piece (Aquas_Actor255_Update); nothing else in Aquas spawns this size here
EEL_REACH = 6000.0  # an eel swims between the Bacoon and the marines, about 3000 apart along the path
SMOKE_LINE = re.compile(r"smoke frame=(\d+) level=(\d+) slot=(\d+) pos=([-\d.]+),([-\d.]+),([-\d.]+) scale=([-\d.]+) "
                        r"path=([-\d.]+)")


def eels_script(frame, player):
    """Aquas: both marines stay where they join, near the middle of the path, and fire their lasers every other frame.
    The eels swim at player 0, into the fire."""
    if frame < JOIN_FRAME + 100:
        return 0, 0, 0
    return (BUTTON_A if frame % 2 == player else 0), 0, 0


def smoke_trace(path):
    """The smoke trace (src/port/coop/test/smoke_trace.h) as (frame, level, slot, x, y, z, scale, path) rows."""
    if not path.exists():
        return []
    rows = []
    for line in path.read_text(encoding="utf-8").splitlines():
        m = SMOKE_LINE.match(line)
        if m:
            rows.append((int(m[1]), int(m[2]), int(m[3])) + tuple(float(m[i]) for i in range(4, 9)))
    return rows


def sc_eels(args, folder):
    """The eels of Aquas' boss die where they are. An eel (actor 255) that is shot explodes piece by piece, each piece
    with a smoke puff at a place from the eel's history of positions. The port's iwork is unsigned, so for the eel of
    pod 0 the index into that history was not wrapped and the place was read from before the array: memory that a
    Windows and a Linux build lay out differently, which parted a real session (NOTES.md, 2026-11-11). Read from the
    smoke trace, so one build on one PC shows it: every eel puff lies in the fight."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, EELS_FRAMES + 16, eels_script)
    traces = {game: folder / f"{game}-smoke.txt" for game in ("host", "client")}
    for path in traces.values():
        if path.exists():
            path.unlink()  # the trace appends
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(EELS_FRAMES)}
    host, client = session(args, folder, {"SF64_COOP_JOIN_LEVEL": "13", "SF64_COOP_SMOKE_TRACE": str(traces["host"])},
                           {"SF64_COOP_SMOKE_TRACE": str(traces["client"])}, env, config={"CVars": {"gInvincible": 1}})
    try:
        wait_for([host, client], "done", 900)
    finally:
        host.close()
        client.close()
    compared = compare(host, client, EELS_FRAMES)
    ours, theirs = smoke_trace(traces["host"]), smoke_trace(traces["client"])
    expect(ours, "no smoke trace (a build before this scenario has none)")
    # A game runs on a little past `done` before it is stopped: compare what both hold.
    n = min(len(ours), len(theirs))
    expect(ours[:n] == theirs[:n], "the smoke traces differ")
    puffs = [row for row in ours[:n] if row[1] == 13 and row[6] == EEL_PUFF_SCALE]
    expect(len(puffs) >= 20, f"only {len(puffs)} eel puffs of {n} puffs: too few eels died to tell")
    # z runs against the path: a puff in the fight has z near -path.
    stray = [row for row in puffs if abs(row[5] + row[7]) > EEL_REACH or abs(row[3]) > EEL_REACH]
    if stray:
        frame, _, _, x, y, z, _, path = stray[0]
        raise Fail(f"{len(stray)} of {len(puffs)} eel puffs lie outside the fight, the first at level frame {frame}: "
                   f"({x:.0f}, {y:.0f}, {z:.0f}) with the path at {path:.0f}")
    return f"same hash on {compared} frames; {len(puffs)} eel puffs of {n} puffs, all in the fight"


# A level, its frames from the join to well past level complete with the pilot and gInvincible (#16): Titania reached
# level complete at frame 29169 in the first run, Macbeth at 9523, Aquas at 7240 (the join is close to its boss), so
# there is room for a slower fight. Titania's moved (#266): level complete came at 43591 on a later build, and at 36223
# on `coop` at 33bd5fe6 (this scenario and campaign.py alike; NOTES.md, "the campaign run"), past the 34000 frames it
# had been given. Why it moves is a guess (Goras follows the tank lined up with it, #220). With the pilot's fix of #271
# (Goras' hitboxes read right, NOTES.md 2026-11-12) it completes at about 9399, so its limit is 14000 again, as the
# others' (#276): a run plays every frame of its limit, and Titania took 261 s with 14000 on 2026-11-13.
# Macbeth's boss kills player 0 outright when the train reaches the end of its track first (Macbeth_Actor207_Update,
# state 18-19), and with gInvincible that tank is never downed: it climbs on and the game crashes later. A slower pilot
# fails there.
# Titania's level complete comes only from Goras' dying function, once its timer has run down from 280 to 0
# (Titania_TiGoras_Dying, src/overlays/ovl_i5/fox_ti.c:4800 and :5659-5662): a run that reaches it ran that function's 8
# signed draws (#209), at its first frame and at timers 140, 120 and 100 (#232).
VEHICLE_END_LEVELS = (("Macbeth", 11, 14000), ("Titania", 12, 14000), ("Aquas", 13, 14000))


def sc_vehicle_end(args, folder):
    """A vehicle level to its end with two players (#16, #181). Each client's pilot (src/port/coop/test/pilot.c) drives
    its own vehicle, and gInvincible on both games keeps them going, so what is tested is the level, the boss and the
    end with two vehicles, not the pilot. Hashes and inputs equal on every frame, player 0 reaches level complete, and
    player 1 drives most of the way. The menu replay is made longer than the run: a game whose replay ends leaves
    lockstep."""
    only = getattr(args, "levels", None)
    texts = []
    for name, level, frames in VEHICLE_END_LEVELS:
        if only and name.lower() not in only:
            continue
        env = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt",
               "SF64_COOP_LOCKSTEP_END": str(frames)}
        host, client = session(args, folder / name.lower(), {"SF64_COOP_JOIN_LEVEL": str(level)}, None, env,
                               config={"CVars": {"gInvincible": 1}}, replay_frames=frames + 20000)
        try:
            wait_for([host, client], "done", max(args.level_seconds, frames * 0.25), f"in {name}")
        finally:
            host.close()
            client.close()
        compared = compare(host, client, frames)
        rows = player_trace.parse(client.run / "trace.txt")
        complete = next((r.frame for r in rows if r.level == level and r.players and
                         r.players[0].state == LEVEL_COMPLETE), None)
        expect(complete is not None, f"{name}: player 0 never reached level complete in {frames} frames")
        active, _, joined = vehicle_story(client)
        expect(joined > frames // 2, f"{name}: player 1 drove on only {joined} of {frames} frames")
        goras = " (Goras' dying function ran to its end)" if level == 12 else ""
        texts.append(f"{name} {compared} frames, level complete at {complete}{goras}, player 1 drove on {joined}")
    expect(texts, "no level chosen")
    return "same hash; " + "; ".join(texts)


# #276: Venom 1's pillars from the last row (src/port/coop/test/ve1_pillar_probe.h). Row 4 of the two tables of
# Venom1_Ve1Golemech_Update (src/overlays/ovl_i1/fox_ve1.c), as (x, y) of the pillars, and what the N64 reads for a
# sixth pillar past it: D_i1_80199B40[4][5] is D_i1_80199CD0[0][0] behind it, D_i1_80199CD0[4][5] the five s16 of
# D_i1_80199E60 (1, 2, 2, 2, 3, big-endian), so x and y are the float bits 0x00010002 and 0x00020002.
VE1_PILLAR_ROWS = {
    "D_i1_80199B40": {(500.0, 424.0), (500.0, 112.0), (787.0, 600.0), (800.0, 291.0), (800.0, 724.0)},
    "D_i1_80199CD0": {(-770.0, 96.0), (-500.0, 478.0), (-500.0, 78.0), (-800.0, 364.0), (-870.0, 708.0)},
}
VE1_PILLAR_N64 = {"D_i1_80199B40": (0xC4408000, 0x42C00000), "D_i1_80199CD0": (0x00010002, 0x00020002)}
VE1_PILLAR_FRAMES = 13000  # Venom 1 reached level complete at 11478 in the sanitizer sweep, the Golemech well before
VE1_PILLAR_PROBE = "ve1-pillars.txt"


def ve1_pillar_batches(path):
    """The probe's pillars, by the frame they were first seen: {frame: [(x bits, y bits)]}, and the Golemech's frame."""
    batches, golemech = {}, None
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines() if path.exists() else []:
        words = dict(word.split("=", 1) for word in line.split()[1:] if "=" in word)
        if line.startswith("golemech "):
            golemech = int(words["frame"])
        elif line.startswith("pillar "):
            batches.setdefault(int(words["frame"]), []).append((int(words["x"], 16), int(words["y"], 16)))
    return batches, golemech


def float_of(bits):
    return struct.unpack("<f", struct.pack("<I", bits))[0]


def sc_ve1_pillars(args, folder):
    """#276: Venom 1's Golemech raises six pillars from the last row of its tables, as it does once in a while in a
    fight (the probe forces its count to 5 and its row to 4). The sixth is read past the table; it has to stand where
    the N64 puts it (VE1_PILLAR_N64), and both games have to hash alike. A pilot on each client, gInvincible on both."""
    env = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt",
           "SF64_COOP_LOCKSTEP_END": str(VE1_PILLAR_FRAMES), "SF64_COOP_VE1_PILLAR_PROBE": VE1_PILLAR_PROBE}
    host, client = session(args, folder, {"SF64_COOP_JOIN_LEVEL": "6"}, None, env,
                           config={"CVars": {"gInvincible": 1}}, replay_frames=VE1_PILLAR_FRAMES + 20000)
    try:
        wait_for([host, client], "done", max(args.level_seconds, VE1_PILLAR_FRAMES * 0.25), "in Venom 1")
    finally:
        host.close()
        client.close()
    compared = compare(host, client, VE1_PILLAR_FRAMES)
    batches, golemech = ve1_pillar_batches(host.run / VE1_PILLAR_PROBE)
    expect(golemech is not None, "the Golemech never came: a build without ve1_pillar_probe.c (#276), or the pilot "
                                 "did not get there")
    expect((batches, golemech) == ve1_pillar_batches(client.run / VE1_PILLAR_PROBE), "the two games' probe logs differ")
    sixth = {table: [] for table in VE1_PILLAR_ROWS}
    for frame, pillars in sorted(batches.items()):
        places = [(float_of(x), float_of(y)) for x, y in pillars]
        for table, row in VE1_PILLAR_ROWS.items():
            if sum(place in row for place in places) >= 3:  # an attack from this table's row 4
                sixth[table] += [(frame, bits) for bits, place in zip(pillars, places) if place not in row]
    expect(any(sixth.values()), f"no attack raised a sixth pillar in {len(batches)} batches of pillars")
    wrong = [f"{table} at frame {frame}: x {x:08x} y {y:08x} ({float_of(x):g}, {float_of(y):g}), the N64's "
             f"{VE1_PILLAR_N64[table][0]:08x} {VE1_PILLAR_N64[table][1]:08x}"
             for table, found in sixth.items() for frame, (x, y) in found if (x, y) != VE1_PILLAR_N64[table]]
    expect(not wrong, f"a sixth pillar is not where the N64 puts it: {'; '.join(wrong[:4])}")
    counts = ", ".join(f"{len(found)} from {table}" for table, found in sixth.items())
    return (f"same hash on {compared} frames; the Golemech at frame {golemech}, {len(batches)} batches of pillars, "
            f"sixth pillars {counts}, each where the N64 puts it")


def sc_three(args, folder):
    """Client input that has to go through the host to reach the other client."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, SHORT_FRAMES + 16, sway)
    games = session(args, folder, both={"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(SHORT_FRAMES)},
                    clients=2)
    try:
        wait_for(list(games), "done", 900)
    finally:
        for game in games:
            game.close()
    host, a, b = games
    equal = (compare(host, a, SHORT_FRAMES), compare(host, b, SHORT_FRAMES))
    expect({player for _, player in view_of(host)} == {0}, "the host looked through someone else")
    for game in (a, b):
        own = int(join_test.said(game.report(), "joined")[0]["player"])  # whoever joined first is player 1
        expect(own in {player for _, player in view_of(game)}, f"{game.name} never looked through player {own}")
    return f"three games: {equal[0]} and {equal[1]} frames equal, each looking through its own player"


W11B_REPLAY_FRAMES = 2000  # the replay of sc_replay_ends: it ends in the level, well before the level's frame SHORT_FRAMES


def sc_replay_ends(args, folder):
    """#324: a game's replay file runs out in the middle of a level, and the session's input must stay the lockstep's.
    Every test game plays a replay from boot (zeros; the feed or the pilot gives the pads), and when it ended the
    playback cleared every input source, the lockstep's with them (src/port/coop/test/replay.c): that game then flew
    its own player from its own pad with no input delay and the others from nothing, so the games parted once the feed
    steered. Two games, a replay of W11B_REPLAY_FRAMES frames that ends in the level in both, the feed's steering from
    JOIN_FRAME on, equal to SHORT_FRAMES. Always at a frame limit of 8, whatever COOP_TOOLS_MEETING_SPEED says: a replay
    counts the frames of the menus too, and at no limit those are as many as the PC renders, so the replay ended
    before the level and the run showed nothing."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, SHORT_FRAMES + 16, sway)
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(SHORT_FRAMES),
           "SF64_COOP_TEST_SPEED": "8"}
    games = session(args, folder, both=env, replay_frames=W11B_REPLAY_FRAMES)
    ended = {}
    try:
        deadline = time.monotonic() + 900
        while not all(join_test.said(game.sync(), "done") for game in games):
            for game in games:
                expect(game.proc.poll() is None, f"{game.name} ended with code {game.proc.returncode} before `done`")
                if game.name not in ended and (game.run / "replay-report.txt").exists():
                    rows = [line for line in game.sync_log.read_text(encoding="utf-8").splitlines()
                            if line and not line.startswith("#")] if game.sync_log.exists() else []
                    ended[game.name] = int(rows[-1].split()[0]) if rows else -1
            expect(time.monotonic() < deadline, "no `done` after 900 s")
            time.sleep(0.05)
    finally:
        for game in games:
            game.close()
    for game in games:
        at = ended.get(game.name)
        expect(at is not None and 0 <= at < SHORT_FRAMES,
               f"{game.name}: its replay did not end in the level (seen at lockstep frame {at}), so this run shows "
               f"nothing")
    host, client = games
    frames = compare(host, client, SHORT_FRAMES)
    return (f"the replays ended in the level (seen by lockstep frame {ended['host']} on the host, {ended['client0']} "
            f"on the client), {frames} frames equal after it, steering from frame {JOIN_FRAME}")


def sc_control(args, folder):
    """Can this test fail? No lockstep: each client's input stays in its own game."""
    env = {"SF64_COOP_TEST_NO_LOCKSTEP": "1", "SF64_COOP_REPLAY_LIVE_LOCAL": "1"}
    host, client = run_short(args, folder, frames=SHORT_FRAMES, both=env)
    names, _, ours = host.rows()
    _, _, theirs = client.rows()
    difference = join_test.first_difference(names, ours, theirs)
    expect(difference is not None, "the hashes agree without lockstep, so this test proves nothing")
    return f"without lockstep they differ at {difference}"


def log_rows(game):
    """The lockstep log as lists of numbers."""
    return [line.split() for line in game.sync_log.read_text(encoding="utf-8").splitlines() if line.count(" ") >= 26]


def fly(args, folder, extra_env=None, saves=None, tail=MAP_TAIL, next_level=None, before_close=None, client_env=None):
    """Pilots fly Corneria, one on each client. Returns (host, client, frames to the map and its tail of `tail`
    frames). With next_level, the games go on through the map into the next level, which player 0's A every 30 frames
    picks (lockstep_driver.h), and the frames run to `next_level` frames into it. host.at_map and host.at_next hold the
    rows where the map and that level began. before_close(host, client) runs while both games still run. saves: see
    session(); client_env goes to the client alone."""
    env = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt", **(extra_env or {})}
    folder.mkdir(parents=True, exist_ok=True)
    host, client = session(args, folder, both=env, saves=saves, client_env=client_env)
    deadline = time.monotonic() + args.level_seconds
    at_map = at_next = None
    try:
        while True:
            rows = log_rows(host) if host.sync_log.exists() else []
            if at_map is None:
                at_map = next((i for i, row in enumerate(rows) if int(row[1]) == MAP), None)
            if at_map is not None and at_next is None and next_level is not None:
                at_next = next((i for i in range(at_map, len(rows)) if int(rows[i][1]) == GSTATE_PLAY), None)
            if next_level is None and at_map is not None and len(rows) >= at_map + tail:
                break
            if at_next is not None and len(rows) >= at_next + next_level:
                break
            expect(at_map is not None or len(rows) < FLY_FRAMES, f"no map in {FLY_FRAMES} frames")
            expect(at_map is None or at_next is not None or next_level is None or len(rows) < at_map + MAP_FRAMES,
                   f"no level after {MAP_FRAMES} frames of the map")
            for game in (host, client):
                expect(game.proc.poll() is None, f"{game.name} ended with code {game.proc.returncode} at {len(rows)}")
            # A desync ends the lockstep log for good and the games run on alone: do not wait for rows that cannot come.
            parted = sorted(host.run.glob("coop-desync-*-player1.txt"))
            expect(not parted, f"the games parted: {parted[0].name if parted else ''}, the log ends at {len(rows)} rows, "
                               f"the map began at row {at_map}")
            expect(time.monotonic() < deadline, f"no map after {args.level_seconds} s, at frame {len(rows)}")
            time.sleep(2)
        host.at_map, host.at_next = at_map, at_next
        if before_close is not None:
            before_close(host, client)
    finally:
        client.close()
        host.close()
    return host, client, (at_next + next_level) if next_level is not None else (at_map + tail)


def level_story(game, frames):
    """The frames of the states a whole level has to pass, from a game's trace and lockstep log."""
    rows = log_rows(game)
    trace = [r for r in player_trace.parse(game.run / "trace.txt") if r.level == 0]
    states = []
    for r in trace:
        if r.players and (not states or states[-1] != r.players[0].state):
            states.append(r.players[0].state)
    expect(LEVEL_COMPLETE in states, f"no level complete: player 0 went through {states}")
    expect(any(int(row[1]) == MAP for row in rows[:frames]), "no map")
    full_level.print_players(game.run / "trace.txt", 2)
    return [player_trace.STATES.get(s, s) for s in states]


def plain(args, folder, feed, frames, exe=None, env=None, host_env=None, client_env=None, config=None,
          client_config=None, seconds=None, client_port=None, until="done"):
    """Two games repeat a flight from its log, with no pilot in them. Returns the two, stopped once both said `until`."""
    both = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(frames - 1), **(env or {})}
    run_args = argparse.Namespace(**{**vars(args), "exe": exe or args.exe})
    host, client = session(run_args, folder, host_env, client_env, both, config, client_config, client_port)
    try:
        wait_for([host, client], until, seconds or args.level_seconds, "in the plain run")
        if until == "over":
            # A desync stops lockstep, and the session starts the level again (the session survives).
            wait_for([host, client], "again", SURVIVE_AGAIN_SECONDS, "after the desync: the level did not start again")
    finally:
        client.close()
        host.close()
    return host, client


def same_as_flight(names, rows, game, frames):
    _, _, theirs = game.rows()
    difference = join_test.first_difference(names, rows[:frames], theirs[:frames])
    expect(difference is None, f"{game.name} differs from the pilots' flight at {difference}")


def sc_full(args, folder):
    pilot_host, pilot_client, frames = fly(args, folder / "fly")
    equal = compare(pilot_host, pilot_client, frames)
    story = level_story(pilot_host, frames)
    print(f"lockstep: flight: {frames} frames, {' '.join(str(s) for s in story)}; {equal} frames equal", flush=True)
    feed = folder / "corneria-lockstep.txt"
    shutil.copy(pilot_host.sync_log, feed)
    print(f"lockstep: feed {feed}", flush=True)
    names, _, flight = pilot_host.rows()

    host, client = plain(args, folder / "plain", feed, frames)
    equal = compare(host, client, frames)
    same_as_flight(names, flight, host, frames)
    print(f"lockstep: plain run: {equal} frames equal, and equal to the flight; {played(host)}, {played(client)}",
          flush=True)

    # Both fly on, so that what the poke changes can only show in the hash of the frame it lands on. The desync check
    # then stops the level (WP-23), each game has to say where, and the session starts the level again.
    poke = frames - 2000
    host, client = plain(args, folder / "poke", feed, poke + 400, client_env={"SF64_COOP_LOCKSTEP_POKE": str(poke),
                                                                              "SF64_COOP_HASH_POKE_PLAYER": "1"},
                         until="over")
    _, _, ours = host.rows()
    _, _, theirs = client.rows()
    difference = next((i for i in range(min(len(ours), len(theirs))) if ours[i] != theirs[i]), None)
    expect(difference == poke, f"poke on the client at frame {poke}, first difference at {difference}")
    regions = [names[k] for k in range(len(ours[poke][3])) if ours[poke][3][k] != theirs[poke][3][k]]
    found = check_desync(host, client, poke, "all-range")
    return (f"{frames} frames of Corneria to the map, equal; poke at {poke} shows there, in {','.join(regions)}; "
            f"{found}")


# Corneria's rows in sScenes (src/port/coop/game/team.c): the fourth is Falco's rescue, S59 with S60 and S61.
CO_RESCUE_SCENE = 3
TEAM_FALCO, TEAM_SLIPPY = 1, 2


def team_lines(game, level=0):
    """The team trace of a game (src/port/coop/test/team_trace.h), lines in `level` (Corneria) while in play, as
    dicts."""
    rows = []
    for line in (game.run / "team.txt").read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith("#"):
            continue
        # p1 and scenes came with #15; a build from before reads as no player 1 and no choice, so it fails on its ships.
        # ai and body came with the all-range part of #15; before it, a wingman read as nobody flying.
        # shown came with the wingman bar of a human with the shield upgrade; before it, the bar drew the held value.
        # radio came with the rescue lines of decision 0013; before it, no line was logged.
        # guests came with Katt and Bill flying a taken wingman's scene (0012 B4); before it, nobody.
        row = {"p1": "-1", "scenes": ",".join(["0"] * 16), "ai": "0,0,0", "body": "0,0,0", "shown": "0,0,0",
               "radio": "0,0", "guests": "0,0",
               **dict(field.split("=", 1) for field in line.split())}
        if row["level"] == str(level) and row["gs"] == "7":  # GSTATE_PLAY
            rows.append({k: [int(v) for v in value.split(",")] if "," in value else value for k, value in row.items()})
    return rows


SCENES_FRAMES = 8500  # Corneria's rails and the start of Granga: the rescue (S59) starts near 5000 in the pilots'
# flight, Granga near 7140 (docs/coop/NOTES.md)


def fly_for(args, folder, frames, extra_env):
    """Pilots fly Corneria, one on each client, for `frames` lockstep frames. Returns (host, client). A whole level
    is not asked for: a borrowed rescue can cost Slippy (0012 rule 4), and the pilots do not always win Granga then."""
    env = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt", **extra_env}
    folder.mkdir(parents=True, exist_ok=True)
    host, client = session(args, folder, both=env)
    deadline = time.monotonic() + args.level_seconds
    try:
        while not (host.sync_log.exists() and len(log_rows(host)) >= frames and len(log_rows(client)) >= frames):
            for game in (host, client):
                expect(game.proc.poll() is None, f"{game.name} ended with code {game.proc.returncode}")
            expect(time.monotonic() < deadline, f"not {frames} frames after {args.level_seconds} s")
            time.sleep(2)
    finally:
        client.close()
        host.close()
    return host, client


HITS_FRAMES = 3500  # Corneria's rails to past the first enemy groups, before the rescue


def trace_hit_rows(game):
    """(frame-ordered) [(gHitCount, [gPlayerScores...])] from the player trace's score= field (#252)."""
    rows = []
    for line in (game.run / "trace.txt").read_text(encoding="utf-8", errors="replace").splitlines():
        field = next((f for f in line.split() if f.startswith("score=")), None)
        if field:
            team, _, own = field[6:].partition(":")
            rows.append((int(team), [int(v) for v in own.split(",")]))
    return rows


def sc_player_hits(args, folder):
    """#252: pilots fly Corneria, one on each client. Each human's own kills go to gPlayerScores[index] next to the
    team's gHitCount: both players score, their sum never passes the team count, and both games agree (the hash)."""
    frames = HITS_FRAMES
    host, client = fly_for(args, folder, frames, {})
    equal = compare(host, client, frames)
    found = []
    for game in (host, client):
        rows = trace_hit_rows(game)
        expect(rows, f"{game.name}: no score= field in the player trace")
        team, own = rows[-1]
        expect(len(own) >= 2, f"{game.name}: one player only in the trace")
        expect(own[0] > 0 and own[1] > 0, f"{game.name}: a player scored nothing: team {team}, players {own}")
        over = [r for r in rows if sum(r[1]) > r[0]]
        expect(not over, f"{game.name}: players {over[0][1] if over else 0} add up past the team's {over[0][0] if over else 0}")
        found.append(f"{game.name}: team {team}, players {own}")
    expect(trace_hit_rows(host)[-1] == trace_hit_rows(client)[-1], "host and client end on different counts")
    return f"{frames} frames of Corneria, {equal} frames equal; " + "; ".join(found)


RESULTS_AT = JOIN_FRAME + 100      # the probe turns the level clear screen on
RESULTS_READY_FROM = 60             # src/port/coop/game/score.c: presses count from here
RESULTS_HOLD_AT = 150               # the scene holds from here
RESULTS_TIMEOUT = 900               # and goes on alone after this many held frames
RESULTS_EARLY = RESULTS_AT + 20     # player 1's press before 2 s: not counted
RESULTS_HOST = RESULTS_AT + 90      # player 0 ready
RESULTS_CLIENT = RESULTS_AT + 400   # player 1 ready, well into the hold


def results_runs(rows):
    """The `results` lines as [(frame, holding, (ready 0, ready 1))], and the frames the screen went on and off."""
    held, on, off = [], None, None
    for kind, row in rows:
        if kind != "results":
            continue
        if "on" in row:
            if row["on"] == "1":
                on = int(row["frame"])
            else:
                off = int(row["frame"])
        else:
            held.append((int(row["frame"]), int(row["holding"]), tuple(int(v) for v in row["ready"].split(","))))
    return held, on, off


def sc_results(args, folder):
    """#252: the level clear status screen holds the scene in a session until every human pressed A or B, presses in
    its first 2 s do not count, and it goes on alone after 30 s. The probe turns the screen on in Corneria, as a
    level's end does. Both games report the same frames, and their hashes match through the hold."""
    def idle(frame, player):
        return 0, 0, 0

    texts = []
    both = press(idle, {(RESULTS_EARLY, 1), (RESULTS_HOST, 0), (RESULTS_CLIENT, 1)}, BUTTON_A)
    frames = RESULTS_CLIENT + 100
    compared, rows = run_results(args, folder / "pressed", both, frames)
    held, on, off = results_runs(rows)
    expect(on == RESULTS_AT, f"the screen went on at {on}, want {RESULTS_AT}")
    ready0 = next((f for f, _, r in held if r[0]), None)
    ready1 = next((f for f, _, r in held if r[1]), None)
    start = next((f for f, h, _ in held if h), None)
    end = next((f for f, h, _ in held if start is not None and f > start and not h), None)
    # Report lines come one frame after the update that changed them (the probe reads in GamePreUpdate).
    expect(ready0 == RESULTS_HOST + 1, f"player 0 counted ready at {ready0}, pressed at {RESULTS_HOST}")
    expect(ready1 == RESULTS_CLIENT + 1, f"player 1 counted ready at {ready1}, pressed at {RESULTS_CLIENT} "
                                          f"(and early at {RESULTS_EARLY}, which must not count)")
    expect(start is not None and abs(start - (RESULTS_AT + RESULTS_HOLD_AT)) <= 2,
           f"the hold began at {start}, want about {RESULTS_AT + RESULTS_HOLD_AT}")
    expect(end == RESULTS_CLIENT + 1, f"the hold ended at {end}, want the frame after player 1's press")
    expect(off == end + 30, f"the probe's screen went off at {off}")
    texts.append(f"both pressed: held {start} to {end}, {compared} frames equal")

    one = press(idle, {(RESULTS_HOST, 0)}, BUTTON_A)
    frames = RESULTS_AT + RESULTS_HOLD_AT + RESULTS_TIMEOUT + 100
    compared, rows = run_results(args, folder / "timeout", one, frames)
    held, on, off = results_runs(rows)
    start = next((f for f, h, _ in held if h), None)
    end = next((f for f, h, _ in held if start is not None and f > start and not h), None)
    expect(start is not None and end is not None, f"no hold, or it never ended: {held}")
    expect(abs((end - start) - RESULTS_TIMEOUT) <= 2, f"held {end - start} frames with player 1 idle, want "
                                                       f"{RESULTS_TIMEOUT}")
    expect(not any(r[1] for _, _, r in held), "player 1 counted ready without a press")
    texts.append(f"player 1 idle: held {end - start} frames, {compared} frames equal")
    return "; ".join(texts)


# #252: a seat with no human holds nobody. Three games, the first client (player 2) leaves on purpose, and the level
# starts again for the other two with roster Fox,-,Slippy: seat 1 is empty (CoopPlayers_IsOut). The probe turns the
# level clear screen on in that second level; Fox and the player in seat 2 press, and the hold must end after the later
# press, not after the 900-frame limit.
def sc_results_hole(args, folder):
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    pad = press(idle, {(RESULTS_HOST, 0), (RESULTS_CLIENT, 2)}, BUTTON_A)
    write_feed(feed, RESULTS_CLIENT + 200, pad)
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(SURVIVE_FRAMES),
           "SF64_COOP_SCORE_PROBE": f"results:{RESULTS_AT}"}
    reports = {n: folder / f"{n}-score.txt" for n in ("host", "client0", "client1")}
    for path in reports.values():
        if path.exists():
            path.unlink()
    games = session(args, folder, both=env, clients=2,
                    client_envs=[{"SF64_COOP_JOIN_LEAVE_FILE": "leave", "SF64_COOP_SCORE_REPORT": str(reports["client0"])},
                                 {"SF64_COOP_SCORE_REPORT": str(reports["client1"])}],
                    host_env={"SF64_COOP_SCORE_REPORT": str(reports["host"])})
    host, goes, stays = games
    try:
        wait_for(list(games), "done", 900, "before the player left")
        (goes.run / "leave").write_text("", encoding="utf-8")
        survive_wait([host, stays], "again", 1, SURVIVE_AGAIN_SECONDS, "after the player left")
        deadline = time.monotonic() + 600
        while not any(k == "results" and r.get("on") == "0" for k, r in score_rows(reports["client1"])):
            expect(time.monotonic() < deadline, "the results screen never went off in the second level")
            expect(stays.proc.poll() is None and host.proc.poll() is None, "a game ended before the screen went off")
            time.sleep(0.5)
        survive_no_end([host, stays])
    finally:
        for game in games:
            game.close()
    expect(player_of(goes) == 2 and player_of(stays) == 3, f"seats: the one who left is player {player_of(goes)}, the "
                                                        f"other {player_of(stays)}; the test needs the hole at seat 1")
    roster = [r for _, r in survive_starts(host)]
    expect(len(roster) == 2 and roster[1].split(",")[1] == "-" and roster[1].split(",")[2] != "-",
           f"the second level start's roster is {roster}, want a hole at player 2")
    rows = [score_rows(reports[n]) for n in ("host", "client1")]
    expect(rows[0] == rows[1], "the two games that stayed saw different things")
    held, on, off = results_runs(rows[0])
    start = next((f for f, h, _ in held if h), None)
    end = next((f for f, h, _ in held if start is not None and f > start and not h), None)
    expect(start is not None and end is not None, f"no hold, or it never ended: {held}")
    expect(end == RESULTS_CLIENT + 1, f"the hold ended at {end}, want the frame after the press of the player in seat "
                                      f"3 at {RESULTS_CLIENT} (the empty seat must not hold it, nor the 900-frame limit)")
    expect(not any(r[1] for _, _, r in held), "the empty seat counted ready")
    return f"seat 2 empty after a leave: held {start} to {end}, the screen did not wait for the empty seat"


def run_results(args, folder, script, frames):
    """run_score with the `results` probe and a feed of its own: nothing but the presses in `script`."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, frames + 16, script)
    reports = {name: folder / f"{name}-score.txt" for name in ("host", "client")}
    for path in reports.values():
        if path.exists():
            path.unlink()
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(frames),
           "SF64_COOP_SCORE_PROBE": f"results:{RESULTS_AT}"}
    host, client = session(args, folder, {"SF64_COOP_SCORE_REPORT": str(reports["host"])},
                           {"SF64_COOP_SCORE_REPORT": str(reports["client"])}, env)
    try:
        wait_for([host, client], "done", 900)
    finally:
        host.close()
        client.close()
    compared = compare(host, client, frames)
    rows = [score_rows(reports[name]) for name in ("host", "client")]
    expect(rows[0], "no score probe report (a build without the results probe)")
    expect(rows[0] == rows[1], f"the two games saw different things: host {rows[0]}, client {rows[1]}")
    return compared, rows[0]


# Decision 0013, Corneria's Falco rescue flown by Slippy: Falco's lines (CO S60:7, :25, S59:44) do not play; Slippy's
# call for help (2062) and Peppy's warning to Slippy (2061) do, and Slippy's thanks (2336) if he comes through.
CO_RESCUE_FALCO_LINES = {2166, 2167, 2337}
CO_RESCUE_SLIPPY_CALLS = {2062, 2061}
CO_RESCUE_SLIPPY_THANKS = 2336
CO_FOX_ASKS_FALCO = 2185  # CO S14:19; with Slippy in Falco's lead, Peppy's 20267 plays instead


GUESTS_FRAMES = 5600  # Corneria past the choice of Falco's rescue (near frame 5000)
TEAM_PEPPY = 3
TEAM_KATT = 4


def sc_guests(args, folder):
    """#15, decision 0012 B4: the client flies Falco, and Slippy and Peppy are down early (SF64_COOP_TEAM_POKE), so no
    computer wingman is free. Falco's scenes go to Katt, who flies them in her own ship, and no Falco shows."""
    frames = GUESTS_FRAMES
    poke = f"0,100,{TEAM_SLIPPY},-1,{TEAM_PEPPY},-1"  # Corneria, Slippy and Peppy down
    host, client = fly_for(args, folder, frames, {"SF64_COOP_TEAM_TRACE": "team.txt", "SF64_COOP_TEAM_POKE": poke})
    equal = compare(host, client, frames)
    found = []
    for game in (host, client):
        lines = team_lines(game)
        expect(lines, f"{game.name}: no Corneria lines in the team trace")
        falco = [l for l in lines if l["ships"][0] > 0]
        expect(not falco, f"{game.name}: a scene shows Falco, first at frame {falco[0]['frame'] if falco else 0}")
        rescue = [l for l in lines if l["scenes"][CO_RESCUE_SCENE] != 0]
        expect(rescue, f"{game.name}: Falco's rescue (S59) never chose a flyer")
        expect(rescue[0]["scenes"][CO_RESCUE_SCENE] == TEAM_KATT,
               f"{game.name}: Falco's rescue went to team {rescue[0]['scenes'][CO_RESCUE_SCENE]}, not Katt")
        katt = [l for l in lines if l["guests"][0] > 0]
        expect(katt, f"{game.name}: Katt never flew in her own ship")
        found.append(f"{game.name}: Falco's rescue to Katt from frame {rescue[0]['frame']}, Katt's ship on "
                     f"{len(katt)} lines from frame {katt[0]['frame']}, no Falco")
    return f"{frames} frames of Corneria, {equal} frames equal; " + "; ".join(found)


def sc_scenes(args, folder):
    """#15: the client flies Falco. No scene shows a second Falco, his rescue goes to Slippy, and gTeamShields[Falco]
    is the human's shields on every frame he flies (decisions 0006 rule 1, 0012)."""
    frames = SCENES_FRAMES
    host, client = fly_for(args, folder, frames, {"SF64_COOP_TEAM_TRACE": "team.txt"})
    equal = compare(host, client, frames)
    found = []
    for game in (host, client):
        lines = team_lines(game)
        expect(lines, f"{game.name}: no Corneria lines in the team trace")
        falco = [l for l in lines if l["ships"][0] > 0]
        expect(not falco, f"{game.name}: a scene shows Falco on {len(falco)} lines, first at frame {falco[0]['frame'] if falco else 0}")
        rescue = [l for l in lines if l["scenes"][CO_RESCUE_SCENE] != 0]
        expect(rescue, f"{game.name}: Falco's rescue (S59) never chose a flyer")
        expect(rescue[0]["scenes"][CO_RESCUE_SCENE] == TEAM_SLIPPY,
               f"{game.name}: Falco's rescue went to team {rescue[0]['scenes'][CO_RESCUE_SCENE]}, not Slippy")
        flying = [l for l in lines if int(l["p1"]) >= 0]
        expect(flying, f"{game.name}: player 1 never flew")
        wrong = [l for l in flying if l["team"][0] != min(max(int(l["p1"]), 1), 255)]
        expect(not wrong, f"{game.name}: gTeamShields[Falco] {wrong[0]['team'][0] if wrong else 0} while player 1 "
                          f"has {wrong[0]['p1'] if wrong else 0}, frame {wrong[0]['frame'] if wrong else 0}")
        shields = sorted({int(l["p1"]) for l in flying})
        # Boss fight (0006 rule 3): no computer Falco beside the human, the computer wingmen as before.
        boss = [l for l in lines if l["ai"][0] > 0]
        expect(not boss, f"{game.name}: a computer Falco flies at the boss from frame {boss[0]['frame'] if boss else 0}")
        others = [l for l in lines if l["ai"][1] + l["ai"][2] > 0]
        expect(others, f"{game.name}: no computer wingman flew at the boss in {frames} frames")
        # Decision 0013: Fox's question to Falco at the waterfall lead (CO S14:19) does not play with Falco human.
        asked = [l for l in lines if l["radio"][0] == CO_FOX_ASKS_FALCO]
        expect(not asked, f"{game.name}: Fox asks Falco where he goes ({CO_FOX_ASKS_FALCO}) at frame "
                          f"{asked[0]['frame'] if asked else 0}")
        # Decision 0013: the borrowed rescue's radio, from the choice to the boss fight.
        window = [l for l in lines if int(rescue[0]["frame"]) <= int(l["frame"]) < int(others[0]["frame"])]
        heard = {l["radio"][0] for l in window}
        falco_lines = sorted(heard & CO_RESCUE_FALCO_LINES)
        expect(not falco_lines, f"{game.name}: Falco's rescue lines {falco_lines} played with Slippy flying the rescue")
        missing = sorted(CO_RESCUE_SLIPPY_CALLS - heard)
        expect(not missing, f"{game.name}: the rescue's lines {missing} never played (heard {sorted(heard)})")
        saved = window[-1]["team"][1] > 0
        expect(not saved or CO_RESCUE_SLIPPY_THANKS in heard,
               f"{game.name}: Slippy came through the rescue but his thanks ({CO_RESCUE_SLIPPY_THANKS}) never played")
        found.append(f"{game.name}: {len(flying)} lines with player 1 flying, shields {shields[0]}..{shields[-1]}, "
                     f"Falco's rescue to Slippy from frame {rescue[0]['frame']} with lines "
                     f"{sorted(heard & (CO_RESCUE_SLIPPY_CALLS | {CO_RESCUE_SLIPPY_THANKS}))}"
                     f"{'' if saved else ' (Slippy downed, no thanks due)'}, computer wingmen at the boss from "
                     f"frame {others[0]['frame']} and no Falco among them")
    return f"{frames} frames of Corneria to Granga, {equal} frames equal; " + "; ".join(found)


ALLRANGE_LEVEL = 16  # LEVEL_KATINA: all-range from the start
ALLRANGE_FRAMES = 4000


def allrange_run(args, folder, level, name):
    """#15: on all-range `level` the client flies Falco. While it flies, Falco's slot holds a body on the client's
    ship and no computer Falco flies; Slippy and Peppy fly as before (decision 0006 rule 3, all-range)."""
    frames = ALLRANGE_FRAMES
    host, client = run_short(args, folder, frames=frames, host_env={"SF64_COOP_JOIN_LEVEL": str(level)},
                             both={"SF64_COOP_TEAM_TRACE": "team.txt"})
    equal = compare(host, client, frames)
    found = []
    for game in (host, client):
        lines = team_lines(game, level)
        expect(lines, f"{game.name}: no {name} lines in the team trace")
        # PLAYERSTATE_ACTIVE, DOWN and U_TURN (player 0 turns at the map's edge), player 1 flying
        play = [l for l in lines if l["p0"] in ("3", "4", "5") and int(l["p1"]) >= 0]
        expect(play, f"{game.name}: player 1 never flew while player 0 was active")
        ai = [l for l in play if l["ai"][0] > 0]
        expect(not ai, f"{game.name}: a computer Falco flies beside player 1 on {len(ai)} of {len(play)} lines, "
                       f"first at frame {ai[0]['frame'] if ai else 0}")
        off = [l for l in play if l["body"][0] != 1]
        expect(not off, f"{game.name}: Falco's body is not on player 1 (body={off[0]['body'][0] if off else 0}) on "
                        f"{len(off)} of {len(play)} lines, first at frame {off[0]['frame'] if off else 0}")
        others = [l for l in play if l["ai"][1] + l["ai"][2] > 0]
        expect(others, f"{game.name}: Slippy and Peppy never flew")
        found.append(f"{game.name}: {len(play)} lines in play, Falco's body on player 1 in all of them, "
                     f"computer Slippy or Peppy in {len(others)}")
    return f"{frames} frames of {name}, {equal} frames equal; " + "; ".join(found)


def sc_allrange(args, folder):
    """#15: allrange_run on Katina."""
    return allrange_run(args, folder, ALLRANGE_LEVEL, "Katina")


# The other all-range levels with wingmen (include/sf64level.h). Katina is `allrange`.
ALLRANGE_OTHERS = ((14, "Fortuna"), (17, "Bolse"), (18, "Sector Z"), (19, "Venom 2"))


def sc_allrange_others(args, folder):
    """#15: allrange_run on each other all-range level; every level runs, and the failures are named together."""
    done, failed = [], []
    for level, name in ALLRANGE_OTHERS:
        try:
            done.append(allrange_run(args, folder / name.replace(" ", "_"), level, name))
        except Exception as e:  # noqa: BLE001, a level's failure is reported with the others
            failed.append(f"{name}: {e}")
    expect(not failed, " | ".join(failed) + (" | passed: " + " | ".join(done) if done else ""))
    return " | ".join(done)


ALLRANGE_DOWN_AFTER = 1500  # frames of player 0 active on Katina before the client's shields drop to 0


def allrange_down_run(args, folder, level, name):
    """#15: on all-range `level` the client flies Falco and goes down (SF64_COOP_TEAM_DOWN). From then on Falco's body
    waits in the retreat state, gTeamShields[Falco] is -1, no computer Falco flies and the body is never somewhere the
    client is not (decision 0006 rules 1 and 3, all-range). Where the client returns in place (#205), the body is on it
    again from the first frame it flies."""
    frames = ALLRANGE_FRAMES
    down = f"{level},{ALLRANGE_DOWN_AFTER},1"
    host, client = run_short(args, folder, frames=frames, host_env={"SF64_COOP_JOIN_LEVEL": str(level)},
                             both={"SF64_COOP_TEAM_TRACE": "team.txt", "SF64_COOP_TEAM_DOWN": down})
    equal = compare(host, client, frames)
    found = []
    for game in (host, client):
        marks = [l for l in (game.run / "team.txt").read_text(encoding="utf-8").splitlines() if l.startswith("# down")]
        expect(marks, f"{game.name}: the client's shields were never dropped")
        at = int(marks[0].split()[2].split("=")[1])
        lines = team_lines(game, level)
        play = [l for l in lines if l["p0"] in ("3", "4", "5")]  # PLAYERSTATE_ACTIVE, DOWN, U_TURN
        before = [l for l in play if int(l["frame"]) < at and int(l["p1"]) >= 0]
        expect(before and all(l["body"][0] == 1 for l in before),
               f"{game.name}: Falco's body was not on player 1 before it went down")
        # Every line after the down, scenes and player 0's own down included, up to a level reload (gPlayState
        # PLAY_INIT, or PLAYERSTATE_INIT): the reload clears the actors and brings everyone back, as the game does.
        after = [l for l in lines if int(l["frame"]) > at]
        restart = [i for i, l in enumerate(after) if l["ps"] == "1" or l["p0"] == "1"]
        after = after[:restart[0]] if restart else after
        expect(after, f"{game.name}: no lines in play after frame {at}")
        away = [l for l in after if l["body"][0] == 2]
        expect(away, f"{game.name}: Falco's body never went away after frame {at}")
        # The window while player 1 is out: from the down to the first line (after the body went away) with its team
        # value above 0 again. Where the return in place is in (#205, decision 0007: a downed player comes back after 150
        # frames) the window ends there; where it is not, the window is the rest of the level. In the window no computer
        # Falco flies, scenes out of play included, and the body stays away.
        up = next((i for i, l in enumerate(after)
                   if int(l["frame"]) > int(away[0]["frame"]) and l["team"][0] > 0), len(after))
        window, rest = after[:up], after[up:]
        ai = [l for l in window if l["ai"][0] > 0]
        expect(not ai, f"{game.name}: a computer Falco flies after player 1 went down, first at frame "
                       f"{ai[0]['frame'] if ai else 0}")
        bad = [l for l in window if l["body"][0] == 3]
        expect(not bad, f"{game.name}: Falco's body is somewhere player 1 is not, first at frame "
                        f"{bad[0]['frame'] if bad else 0}")
        settled = [l for l in window if int(l["frame"]) >= int(away[0]["frame"])]
        wrong = [l for l in settled if l["body"][0] != 2 or l["team"][0] != -1]
        expect(not wrong, f"{game.name}: after going away at frame {away[0]['frame']}, line at frame "
                          f"{wrong[0]['frame'] if wrong else 0} has body={wrong[0]['body'][0] if wrong else 0} "
                          f"team={wrong[0]['team'][0] if wrong else 0} p1={wrong[0]['p1'] if wrong else 0}")
        # After the return: while player 1 flies in play its body is on it again and no computer Falco flies beside it.
        # Out of play (a scene while player 0 is in a standby state and player 1 is parked) the game's own Falco may fly the
        # scene (decision 0006 B3, the intro and level-clear scenes keep the game's wingman): that is not checked.
        returned = [l for l in rest if l["p0"] in ("3", "4", "5") and int(l["p1"]) >= 1]
        wrong = [l for l in returned if l["body"][0] != 1 or l["team"][0] < 0 or l["ai"][0] > 0]
        expect(not wrong, f"{game.name}: player 1 flies again, line at frame {wrong[0]['frame'] if wrong else 0} has "
                          f"body={wrong[0]['body'][0] if wrong else 0} ai={wrong[0]['ai'][0] if wrong else 0} "
                          f"team={wrong[0]['team'][0] if wrong else 0} p1={wrong[0]['p1'] if wrong else 0}")
        found.append(f"{game.name}: down at frame {at}, body away from frame {away[0]['frame']} on "
                     f"{len(settled)} lines, gTeamShields[Falco] -1 there, no computer Falco"
                     + (f"; player 1 back from frame {returned[0]['frame']}, body on it again on {len(returned)} lines"
                        if returned else ""))
    return f"{frames} frames of {name}, {equal} frames equal; " + "; ".join(found)


def sc_allrange_down(args, folder):
    """#15: allrange_down_run on Katina."""
    return allrange_down_run(args, folder, ALLRANGE_LEVEL, "Katina")


def sc_allrange_down_others(args, folder):
    """#15: allrange_down_run on each other all-range level; every level runs, and the failures are named together."""
    done, failed = [], []
    for level, name in ALLRANGE_OTHERS:
        try:
            done.append(allrange_down_run(args, folder / name.replace(" ", "_"), level, name))
        except Exception as e:  # noqa: BLE001, a level's failure is reported with the others
            failed.append(f"{name}: {e}")
    expect(not failed, " | ".join(failed) + (" | passed: " + " | ".join(done) if done else ""))
    return " | ".join(done)


ALLRANGE_RINGS_AFTER = 1500  # frames of player 0 active on Katina before the client gets the rings and its shields
RINGS_SHIELDS = 300  # of the 383 the upgrade allows
SHIELD_MAX_UPGRADED = 383  # Play_GetMaxShields with three gold rings (src/engine/fox_play.c)


def sc_teambar(args, folder):
    """The bar of a human-flown wingman, with the team's shield upgrade. On Katina the client flies Falco and gets the
    three gold rings and 300 of 383 shields (SF64_COOP_TEAM_RINGS). gTeamShields[Falco] stays held to 255 (decision 0006
    rule 1), so a bar that drew it would be full; the pause, level start and level clear rows and the radio portrait
    draw Falco's share of the larger gauge instead, 300 * 255 / 383 = 199, and the same on both clients
    (CoopTeam_DisplayShields)."""
    frames = ALLRANGE_FRAMES
    rings = f"{ALLRANGE_LEVEL},{ALLRANGE_RINGS_AFTER},1,{RINGS_SHIELDS}"
    host, client = run_short(args, folder, frames=frames, host_env={"SF64_COOP_JOIN_LEVEL": str(ALLRANGE_LEVEL)},
                             both={"SF64_COOP_TEAM_TRACE": "team.txt", "SF64_COOP_TEAM_RINGS": rings})
    equal = compare(host, client, frames)
    found = []
    for game in (host, client):
        marks = [l for l in (game.run / "team.txt").read_text(encoding="utf-8").splitlines() if l.startswith("# rings")]
        expect(marks, f"{game.name}: the rings and the shields were never poked")
        at = int(marks[0].split()[2].split("=")[1])
        after = [l for l in team_lines(game, ALLRANGE_LEVEL) if int(l["frame"]) > at and int(l["p1"]) >= 1]
        above = [l for l in after if int(l["p1"]) > 255]
        expect(above, f"{game.name}: player 1 never held more than 255 shields after frame {at}")
        held = [l for l in above if l["team"][0] != 255]
        expect(not held, f"{game.name}: gTeamShields[Falco] is {held[0]['team'][0] if held else 0} at frame "
                         f"{held[0]['frame'] if held else 0}, not held to 255")
        wrong = [l for l in after if abs(l["shown"][0] - max(1, int(l["p1"]) * 255 // SHIELD_MAX_UPGRADED)) > 1]
        expect(not wrong, f"{game.name}: at frame {wrong[0]['frame'] if wrong else 0} player 1 has "
                          f"{wrong[0]['p1'] if wrong else 0} of {SHIELD_MAX_UPGRADED} and Falco's bar draws "
                          f"{wrong[0]['shown'][0] if wrong else 0}, want "
                          f"{int(wrong[0]['p1']) * 255 // SHIELD_MAX_UPGRADED if wrong else 0}")
        found.append(f"{game.name}: rings at frame {at}, {len(above)} lines with more than 255 shields (the bar draws "
                     f"{above[0]['shown'][0]} for {above[0]['p1']}, the held value is {above[0]['team'][0]}), "
                     f"{len(after)} lines in all right")
    return f"{frames} frames of Katina, {equal} frames equal; " + "; ".join(found)


MAP_SAVES_NEXT = 300  # frames into the level after the map: its level start and a little of it
OWN_VOLUMES = (40, 50, 60)  # a game's own music, voice and sfx volumes, which it keeps when it takes the host's save
OWN_SOUND_MODE = 1  # mono


def save_lines(game, word):
    """The saves of the join driver's `save_session` or `save_after` lines, as bytes (256 each)."""
    return [bytes.fromhex(values["save"]) for values in join_test.said(game.report(), word)]


def progress(save):
    """The bytes of a save that are the session's (src/port/coop/game/save.c): all but the settings, the language bytes
    and the checksum."""
    data = bytearray(save[:make_save.DATA_SIZE])
    data[make_save.SETTINGS] = b"\0" * 4
    data[make_save.LANGUAGES] = b"\0" * 2
    return bytes(data)


PLANET_FLAGS = 0xF8  # the five flags of a planet byte (include/sf64save.h); the three bits below are unused
PLANET_CLEAR, PLANET_MEDAL, PLANET_PLAYED = 0x80, 0x40, 0x20
# Save slot -> the name the co-op window gives it (src/port/coop/game/save.c, sPlanetNames).
PLANET_NAMES = ("Meteo", "Area 6", "Bolse", "Sector Z", "Sector X", "Sector Y", "Katina", "Macbeth", "Zoness",
                "Corneria", "Titania", "Aquas", "Fortuna", "Solar", "Venom 1", "Venom 2")
CORNERIA_SLOT = make_save.SLOTS.index("corneria")


def kept_lines(game):
    """The join driver's `kept` lines: what the co-op window says the session added to this game's save, "" for
    nothing."""
    return [line.partition(" line=")[2] for word, _, line in game.report() if word == "kept"]


def with_earned(before, earned):
    """A save file as `before` with the flags of `earned` (16 bytes) ORed into its planets, the checksum of that, and
    the backup the same: what Save_Write leaves."""
    data = bytearray(before[:make_save.DATA_SIZE])
    for slot, bits in enumerate(earned):
        data[slot] |= bits
    save = bytes(data) + make_save.checksum(data).to_bytes(2, "little")
    return save + save


def differing(before, now):
    return [n for n in range(max(len(before), len(now))) if before[n:n + 1] != now[n:n + 1]]


def leave_and_check_saves(host, client, files, want=None, earned_more=None):
    """The client leaves the session (SF64_COOP_JOIN_LEAVE_FILE), the host sees it go, and both end their session.
    files: name -> the bytes of its default.sav before the session. Checked (decisions 0009 item 8 and 0017):

    - until the leave, every game's default.sav is byte for byte what it was before the session;
    - in the session each game held the host's progress with its own settings;
    - what the session earned is the same on both games: the flags its copy held at the end (`save_session_end`) and
      did not begin with (`save_session`), worked out here from the games' reports, plus the events `earned_more`
      gives (save slot -> flags; for level ends whose save hooks note them even when the host's copy already held
      them);
    - after the session each default.sav is the one from before with those flags ORed into its planets, the checksum
      of that, and nothing else changed: byte for byte the same when the session earned nothing this save lacked;
    - the save in memory after the session is that file's save, and the line for the co-op window names every planet
      whose flags this save got, and is empty when it got none.

    want: name -> {save slot: flags} that have to be new in that game's file, and no other planet may change in it;
    None looks at what the reports give alone. `earned_more`: save slot -> flags the session's save hooks earned beyond
    what the copy's diff shows. Returns a line about it."""
    for game in (host, client):
        during = (game.run / "default.sav").read_bytes()
        expect(during == files[game.name], f"{game.name}'s default.sav changed while the session ran: bytes "
                                           f"{differing(files[game.name], during)[:8]}")
    (client.run / "leave").write_text("now\n", encoding="utf-8")
    deadline = time.monotonic() + 120
    while not all(save_lines(game, "save_after") for game in (host, client)):
        for game in (host, client):
            expect(game.proc.poll() is None, f"{game.name} ended with code {game.proc.returncode} before `save_after`")
        expect(time.monotonic() < deadline, "no `save_after` from both games within 120 s of the client's leaving")
        time.sleep(1)
    time.sleep(1)  # `kept` follows `save_after` in the same call
    earned_by = {}
    said = []
    for game in (host, client):
        before = files[game.name]
        held = save_lines(game, "save_session")
        expect(len(held) == 1, f"{game.name}: {len(held)} `save_session` lines")
        expect(progress(held[0]) == progress(files["host"]), f"{game.name}: in the session it held planets "
                                                             f"{make_save.planets(held[0])}, the host's are "
                                                             f"{make_save.planets(files['host'])}")
        expect(make_save.settings(held[0]) == make_save.settings(before),
               f"{game.name}: in the session its sound settings were {make_save.settings(held[0])}, its own are "
               f"{make_save.settings(before)}")
        expect(held[0][make_save.LANGUAGES] == before[make_save.LANGUAGES], f"{game.name}: language bytes")
        ended = save_lines(game, "save_session_end")
        expect(ended, f"{game.name}: no `save_session_end` line")
        earned = bytes(((ended[0][slot] & ~held[0][slot]) |
                        (0 if earned_more is None else earned_more.get(slot, 0))) & PLANET_FLAGS
                       for slot in range(len(make_save.SLOTS)))
        earned_by[game.name] = earned
        now = (game.run / "default.sav").read_bytes()
        expect(not make_save.check(now, game.name), f"{game.name}: {make_save.check(now, game.name)}")
        expect(now == with_earned(before, earned),
               f"{game.name}'s default.sav after the session is not the one from before with what the session earned "
               f"({make_save.planets(earned)}): planets {make_save.planets(before)} before, {make_save.planets(now)} "
               f"after, bytes {differing(with_earned(before, earned), now)[:8]} differ from that")
        new = [now[slot] & ~before[slot] for slot in range(len(make_save.SLOTS))]
        if not any(new):
            expect(now == before, f"{game.name}: the session earned nothing its save lacked, and its default.sav "
                                  f"changed: bytes {differing(before, now)[:8]}")
        if want is not None:
            for slot in range(len(make_save.SLOTS)):
                wanted = want[game.name].get(slot, 0)
                expect(new[slot] & wanted == wanted and (wanted or not new[slot]),
                       f"{game.name}: {make_save.SLOTS[slot]} got the flags {new[slot]:02x}, want "
                       + (f"at least {wanted:02x}" if wanted else "none")
                       + f"; planets {make_save.planets(before)} before, {make_save.planets(now)} after")
            allowed = {off + slot for slot in want[game.name] for off in (0, make_save.SAVE_SIZE)}
            allowed |= {make_save.DATA_SIZE, make_save.DATA_SIZE + 1, make_save.SAVE_SIZE + make_save.DATA_SIZE,
                        make_save.SAVE_SIZE + make_save.DATA_SIZE + 1}
            stray = [n for n in differing(before, now) if n not in allowed]
            expect(not stray, f"{game.name}: its default.sav differs from before at bytes {stray[:8]}, beyond the "
                              f"planets earned and the checksum")
        after = save_lines(game, "save_after")[-1]
        expect(after == now[:make_save.SAVE_SIZE], f"{game.name}: its save in memory after the session is not its "
                                                   f"file's: planets {make_save.planets(after)}")
        lines = kept_lines(game)
        expect(lines, f"{game.name}: no `kept` line")
        names = [PLANET_NAMES[slot] for slot in range(len(make_save.SLOTS)) if new[slot]]
        if names:
            expect(lines[0].startswith("Kept from this session: ") and all(name in lines[0] for name in names),
                   f"{game.name}: the line for the player is `{lines[0]}`, its save got {', '.join(names)}")
            expect(("medal" in lines[0]) == any(bits & (PLANET_MEDAL | 0x08) for bits in new),
                   f"{game.name}: the line for the player is `{lines[0]}`, the flags its save got are "
                   f"{make_save.planets(bytes(new))}")
            log = coop_log_text(game)
            expect(f"keeps what the session earned: {lines[0][len('Kept from this session: '):-1]}" in log,
                   f"{game.name}: its co-op log does not name what was kept")
        else:
            expect(lines[0] == "", f"{game.name}: the line for the player is `{lines[0]}`, and its save got nothing")
        said.append(f"{game.name} {make_save.planets(before)} -> {make_save.planets(now)}"
                    + (f" (`{lines[0]}`)" if lines[0] else " (byte for byte as before)"))
    expect(earned_by["host"] == earned_by["client0"],
           f"the session earned {make_save.planets(earned_by['host'])} on the host and "
           f"{make_save.planets(earned_by['client0'])} on the client")
    return (f"no default.sav changed while the session ran; in it both held the host's planets "
            f"{make_save.planets(files['host'])}, the client its own sound settings "
            f"{make_save.settings(files['client0'])}; the session earned {make_save.planets(earned_by['host'])}; "
            + "; ".join(said))


def coop_log_text(game):
    """Every line of the co-op logs in a game's folder, as one text."""
    return "\n".join(path.read_text(encoding="utf-8", errors="replace")
                     for _, files in sorted(coop_log.log_files(game.run).items()) for path in files.values())


def map_saves_run(args, folder, host_save, client_save, what, want=None):
    """Pilots fly Corneria to its end, the map writes the save (src/overlays/ovl_menu/fox_map.c, Map_Setup...), and
    the games go on through the map into the next level. host_save and client_save are save files, or None for none:
    the game writes gDefaultSave at boot. The hashes and lockstep logs must be equal on every frame, from the level
    start through the map into the next level; then leave_and_check_saves, with want as there. The map's level end
    notes Corneria's played and clear events (Map_PlanetSaveSlot_Setup), so the session earns both even when the
    host's progress already held them."""
    blank = make_save.save_file()
    files = {"host": host_save or blank, "client0": client_save or blank}
    leave = {"SF64_COOP_JOIN_LEAVE_FILE": "leave"}  # in the game's own folder, where it runs
    earned_more = {CORNERIA_SLOT: PLANET_CLEAR | PLANET_PLAYED}
    checked = []
    host, client, frames = fly(args, folder, saves={"host": host_save, "client0": client_save}, next_level=MAP_SAVES_NEXT,
                               client_env=leave,
                               before_close=lambda h, c: checked.append(
                                   leave_and_check_saves(h, c, files, want, earned_more)))
    equal = compare(host, client, frames)
    return (f"{what}: equal on {equal} frames, Corneria to the map at {host.at_map}, the next level at {host.at_next} "
            f"and {MAP_SAVES_NEXT} frames of it; {checked[0]}")


def sc_map_saves(args, folder):
    """Two PCs hold two different saves, as a real pair does: the host's is blank, the client's has every level
    cleared and its own sound settings. The map reads the save (which planets are played and cleared decides what it
    shows and when: a planet played for the first time gets a stage of its own, D_menu_801CD980), so before the host's
    save went to the clients the first real Windows and Linux session parted 41 frames into the map after Corneria
    (route line 15 of gTexturedLines started on one game only, and the random numbers). Both games must stay one game
    through the map into the next level, and no save file may change while the session runs. After it the host's
    save has Corneria cleared, which the session earned (decision 0017), and the client's, which already had it, is as
    before but for a medal if the session earned one."""
    client = make_save.save_file(clear=make_save.slots("all"), volumes=OWN_VOLUMES, sound_mode=OWN_SOUND_MODE)
    return map_saves_run(args, folder, None, client, "host blank, client all cleared",
                         {"host": {CORNERIA_SLOT: PLANET_CLEAR | PLANET_PLAYED}, "client0": {}})


def sc_map_saves_host_full(args, folder):
    """map_saves the other way round: the host's save has every level cleared and its own sound settings, the client's
    is blank. The session's copy began with Corneria cleared, but the map's level end notes Corneria's played and clear
    events, so the client's save gets both too (the host's already has them); a medal, which the host's save does not
    have, would be as well."""
    host = make_save.save_file(clear=make_save.slots("all"), volumes=OWN_VOLUMES, sound_mode=OWN_SOUND_MODE)
    return map_saves_run(args, folder, host, None, "host all cleared, client blank")


def sc_map_saves_equal(args, folder):
    """map_saves with the same save on both, every level cleared."""
    both = make_save.save_file(clear=make_save.slots("all"))
    return map_saves_run(args, folder, both, both, "both all cleared")


OWN_LASERS_NEXT = 1500  # frames into the level after the map: player 1 joins once player 0 flies there, and some more
OWN_LASERS_AFTER = 60  # frames after that join at which the lasers are read again
TWIN, HYPER = 1, 2  # LASERS_TWIN, LASERS_HYPER, include/sf64player.h


def lasers_story(game, field="lasers"):
    """From a game's trace: gLaserStrength of players 0 and 1 on Corneria's last frame, on the next level's first, on
    the frame player 1 joins there and OWN_LASERS_AFTER frames later, with that level and how many frames into it the
    join came; `first_join` is the value on the frame player 1 first joins Corneria. field "bombs" reads gBombCount
    instead (#384)."""
    rows = player_trace.parse(game.run / "trace.txt")
    first = [r for r in rows if r.level == 0]
    first_join = next((getattr(r, field)[:2] for r in first if len(r.players) > 1 and not r.players[1].parked), None)
    later = rows[len(first):]
    expect(first and later and later[0].level != 0, f"{game.name}: its trace does not go from Corneria into a next level")
    later = [r for r in later if r.level == later[0].level]
    joined = next((i for i, r in enumerate(later) if len(r.players) > 1 and not r.players[1].parked), None)
    expect(joined is not None and joined + OWN_LASERS_AFTER < len(later),
           f"{game.name}: player 1 did not join in {len(later)} frames of level {later[0].level} with "
           f"{OWN_LASERS_AFTER} to spare (joined at {joined}), so this run shows nothing")
    value = {i: getattr(r, field)[:2] for i, r in ((-1, first[-1]), (0, later[0]), (1, later[joined]),
                                                  (2, later[joined + OWN_LASERS_AFTER]))}
    return {"level": later[0].level, "joined": joined, "first_join": first_join, "end": value[-1], "start": value[0],
            "join": value[1], "after": value[2]}


def own_lasers_flight(args, folder, env, field="lasers"):
    """Pilots fly Corneria into the next level with env on both games. Returns what compare() and lasers_story() say:
    the frames compared, the host, and the story (of `field`), which both games must tell alike."""
    host, client, frames = fly(args, folder, extra_env=env, next_level=OWN_LASERS_NEXT)
    equal = compare(host, client, frames)
    stories = [lasers_story(game, field) for game in (host, client)]
    expect(stories[0] == stories[1], f"the two games tell two stories: host {stories[0]}, client {stories[1]}")
    return equal, host, stories[0]


def own_lasers_text(equal, host, story):
    return (f"equal on {equal} frames, Corneria to the map at {host.at_map}, level {story['level']} at {host.at_next}; "
            f"lasers of players 0 and 1 on both games: {story['end']} on Corneria's last frame, {story['start']} at "
            f"the next level's start, {story['join']} when player 1 joins {story['joined']} frames into it, "
            f"{story['after']} {OWN_LASERS_AFTER} frames later")


def sc_own_lasers(args, folder):
    """#380, decision 0007 rule 14: each player keeps its own laser strength from level to level; what the owner saw.
    Two games with pilots fly Corneria; on frame LASER_AT player 0 (the host's Fox, "player 1" to a person) gets a
    laser item put in its way (SF64_COOP_LOCKSTEP_ITEM) and takes it. The level is cleared, the map starts the next
    level, player 1 joins there once player 0 flies, and on both games each player's gLaserStrength is what it was on
    Corneria's last frame: twin for player 0, single for player 1. Before the fix player 1 joined every level with a
    copy of player 0's (CoopPlayers_JoinFromPlayer0). Hashes and lockstep logs equal on every frame."""
    equal, host, story = own_lasers_flight(args, folder, {"SF64_COOP_LOCKSTEP_ITEM": f"{LASER_AT}:0"})
    placed = join_test.said(host.sync(), "item")
    expect(placed and placed[0]["player"] == "0", "no laser item was put in player 0's way")
    expect(story["end"] == [TWIN, 0],
           f"the players ended Corneria with the lasers {story['end']}, not twin for player 0 (the item) and single for "
           f"player 1, so this run shows nothing")
    for at in ("start", "join", "after"):
        expect(story[at] == story["end"],
               f"lasers {story['end']} on Corneria's last frame, {story[at]} at `{at}` in level {story['level']} "
               f"(start {story['start']}, player 1's join {story['join']} at frame {story['joined']}, "
               f"{OWN_LASERS_AFTER} frames later {story['after']}): a player did not keep its own")
    return own_lasers_text(equal, host, story)


METEO = 1  # LEVEL_METEO: the level the map starts after Corneria's clear


def sc_own_lasers_other(args, folder):
    """#380, the other way round: an upgrade of player 1's own is not replaced by player 0's. The flight of own_lasers
    without the item, so player 0 stays single; once the next level is the current one, on its first frame and long
    before player 1 joins, player 1 is given hyper lasers (SF64_COOP_VIEW_POKE with @level: the pilot's player 1
    breaks a wing in Corneria, so an upgrade given there would not last to the level's end). When it joins it still
    has them and player 0 is still single, on both games. Before the fix the join set player 1 back to player 0's
    single laser."""
    env = {"SF64_COOP_VIEW_TRACE": "view-trace.txt", "SF64_COOP_VIEW_POKE": f"0:1:lasers:{HYPER}@{METEO}"}
    equal, host, story = own_lasers_flight(args, folder, env)
    expect(story["level"] == METEO and story["joined"] > 1,
           f"the next level is {story['level']} and player 1 joined {story['joined']} frames into it: the poke waits "
           f"for level {METEO} and has to land before the join, so this run shows nothing")
    expect(story["end"] == [0, 0],
           f"lasers {story['end']} on Corneria's last frame, want single for both, so this run shows nothing")
    for at in ("start", "join", "after"):
        expect(story[at] == [0, HYPER],
               f"lasers {story[at]} at `{at}` in level {story['level']} (start {story['start']}, player 1's join "
               f"{story['join']} at frame {story['joined']}, {OWN_LASERS_AFTER} frames later {story['after']}), want "
               f"single for player 0 and the hyper lasers player 1 was given on the level's first frame")
    return own_lasers_text(equal, host, story) + "; player 1 got its hyper lasers on that level's first frame"


OWN_LASERS_PLAN = {"pool": JOIN_FRAME + 50, "downs": (JOIN_FRAME + 100,), "fox": JOIN_FRAME + 110, "life": None,
                   "frames": SHORT_FRAMES, "jump": None}


def own_lasers_rows(game):
    """Corneria's trace rows with two players, in the order the game wrote them."""
    return [r for r in player_trace.parse(game.run / "trace.txt") if r.level == 0 and len(r.players) > 1]


def sc_own_lasers_down(args, folder):
    """#380, decision 0007 rules 4 and 14: a player that goes down loses its laser upgrade, and nobody else does.
    Player 0 is given twin lasers and player 1 hyper, the pool one life, and player 1 goes down. On both games player
    1's gLaserStrength is single from the frame it is out, through the return, and player 0's stays twin. Before the
    fix it stayed hyper until the return: a player still down at the level's end would have taken it along to the next
    level's free return."""
    plan = OWN_LASERS_PLAN
    pool, down = plan["pool"], plan["downs"][0]
    pokes = f"{pool}:0:lives:1,{pool}:0:lasers:{TWIN},{pool}:1:lasers:{HYPER},{down}:1:down:4"
    host, client, _ = run_return(args, folder, plan, pokes)
    frames = compare(host, client, plan["frames"])
    said = []
    for game in (host, client):
        rows = own_lasers_rows(game)
        by_frame = {r.frame: r for r in rows}
        expect(down in by_frame and not by_frame[down].players[1].parked and by_frame[down].lasers[:2] == [TWIN, HYPER],
               f"{game.name}: on frame {down}, before the down, the lasers are "
               f"{by_frame[down].lasers if down in by_frame else None}, want twin and hyper with player 1 flying")
        out = [r for r in rows if r.frame > down and r.players[1].parked]
        expect(out and out[0].frame == down + 1, f"{game.name}: player 1 was not out from frame {down + 1}")
        kept = [(r.frame, r.lasers[:2]) for r in rows if r.frame > down and r.lasers[:2] != [TWIN, 0]]
        expect(not kept, f"{game.name}: lasers {kept[0][1] if kept else None} on frame {kept[0][0] if kept else None} "
                         f"after player 1 went down at {down + 1}, want twin for player 0 and single for player 1 on "
                         f"every frame from there")
        back = next((r.frame for r in rows if r.frame > down + 1 and not r.players[1].parked), None)
        expect(back is not None, f"{game.name}: player 1 never came back, so the return is not in this run")
        said.append(f"{game.name}: [1, 2] on frame {down}, [1, 0] from {down + 1} (out) through the return at {back} "
                    f"to frame {rows[-1].frame}")
    return f"equal on {frames} frames; lasers of players 0 and 1: " + "; ".join(said)


def sc_own_lasers_restart(args, folder):
    """#380, decision 0007 rule 14: where the original takes Fox's upgrade away for a new start, every player's goes.
    Player 0 is given twin lasers and player 1 hyper, then player 0 goes down in a level closed for the refill
    (SF64_COOP_TEST_FOX_REFILL_OFF) with one life in the pool: the level restarts for the team, and on both games both
    players are single from the restart on, player 1 through its join too. Player 1 never went down. Without the call
    at the restart player 1 would join with its hyper lasers beside a Fox who lost his."""
    plan = OWN_LASERS_PLAN
    pool, fox = plan["pool"], plan["fox"]
    pokes = f"{pool}:0:lives:1,{pool}:0:lasers:{TWIN},{pool}:1:lasers:{HYPER},{fox}:0:down:4"
    host, client, _ = run_return(args, folder, plan, pokes, both={"SF64_COOP_TEST_FOX_REFILL_OFF": "1"})
    frames = compare(host, client, plan["frames"])
    said = []
    for game in (host, client):
        rows = own_lasers_rows(game)
        restart = next((n for n in range(1, len(rows)) if rows[n].frame < rows[n - 1].frame), None)
        expect(restart is not None, f"{game.name}: the level did not restart after player 0 went down")
        before, after = rows[:restart], rows[restart:]
        at_fox = next((r for r in before if r.frame == fox), None)
        expect(at_fox is not None and at_fox.lasers[:2] == [TWIN, HYPER] and not at_fox.players[1].parked,
               f"{game.name}: on frame {fox}, before player 0 went down, the lasers are "
               f"{at_fox.lasers if at_fox else None}, want twin and hyper with player 1 flying")
        joined = next((r for r in after if not r.players[1].parked), None)
        expect(joined is not None and len([r for r in after if r.frame > joined.frame]) >= OWN_LASERS_AFTER,
               f"{game.name}: player 1 did not join after the restart with {OWN_LASERS_AFTER} frames to spare")
        kept = [(r.frame, r.lasers[:2]) for r in after if r.lasers[:2] != [0, 0]]
        expect(not kept, f"{game.name}: lasers {kept[0][1] if kept else None} on frame {kept[0][0] if kept else None} "
                         f"after the restart, want single for both on every frame")
        said.append(f"{game.name}: [1, 2] on frame {fox}, the level restarted after frame {before[-1].frame}, [0, 0] "
                    f"on all {len(after)} frames after it, player 1 joined on restart frame {joined.frame}")
    return f"equal on {frames} frames; lasers of players 0 and 1: " + "; ".join(said)


# ---- #384: each player keeps its own bomb count (decision 0007 rule 15) ----

OWN_BOMBS_AT = JOIN_FRAME + 300  # Corneria frame of the poke: both players fly by then
OWN_BOMBS = (5, 7)  # what the poke gives players 0 and 1: neither the 3 of a start nor each other's
START_BOMBS = 3  # Player_Setup's gBombCount at a new game and after a death, src/engine/fox_play.c


def sc_own_bombs(args, folder):
    """#384, decision 0007 rule 15: each player keeps its own bomb count from level to level. Two games with pilots fly
    Corneria; player 1 joins from the session's start with the usual 3 bombs, and on frame OWN_BOMBS_AT the poke gives
    player 0 five bombs and player 1 seven (SF64_COOP_VIEW_POKE bombs, @0). The level is cleared, the map starts the
    next level, player 1 joins there once player 0 flies, and on both games each player's gBombCount is what it was
    on Corneria's last frame. Before the fix player 1 joined every level with a copy of player 0's
    (CoopPlayers_JoinFromPlayer0, COPY_FROM_0(gBombCount)). Hashes and lockstep logs equal on every frame."""
    at = OWN_BOMBS_AT
    env = {"SF64_COOP_VIEW_TRACE": "view-trace.txt",
           "SF64_COOP_VIEW_POKE": f"{at}:0:bombs:{OWN_BOMBS[0]}@0,{at}:1:bombs:{OWN_BOMBS[1]}@0"}
    equal, host, story = own_lasers_flight(args, folder, env, field="bombs")
    expect(story["first_join"] is not None and story["first_join"][1] == START_BOMBS,
           f"player 1 joined Corneria with the bombs {story['first_join']}, want {START_BOMBS} for player 1 at the "
           f"session's first level start")
    end = story["end"]
    expect(end[1] == OWN_BOMBS[1] and end[0] != end[1],
           f"the players ended Corneria with the bombs {end}, not {OWN_BOMBS[1]} for player 1 (the poke) and another "
           f"count for player 0, so this run shows nothing")
    for at_ in ("start", "join", "after"):
        expect(story[at_] == end,
               f"bombs {end} on Corneria's last frame, {story[at_]} at `{at_}` in level {story['level']} "
               f"(start {story['start']}, player 1's join {story['join']} at frame {story['joined']}, "
               f"{OWN_LASERS_AFTER} frames later {story['after']}): a player did not keep its own")
    return (f"equal on {equal} frames, Corneria to the map at {host.at_map}, level {story['level']} at "
            f"{host.at_next}; bombs of players 0 and 1 on both games: {story['first_join']} at player 1's join of "
            f"Corneria, {OWN_BOMBS} given on Corneria's frame {OWN_BOMBS_AT}, {end} on Corneria's last frame, "
            f"{story['start']} at the next level's start, {story['join']} when player 1 joins {story['joined']} frames "
            f"into it, {story['after']} {OWN_LASERS_AFTER} frames later")


def sc_own_bombs_down(args, folder):
    """#384, decision 0007 rules 4 and 15: a player that goes down gets the usual 3 bombs, and nobody else's change.
    Player 0 is given five bombs and player 1 seven, the pool one life, and player 1 goes down. On both games player
    1's gBombCount is 3 from the frame it is out, through the return, and player 0's stays five. Without the line in
    CoopPlayers_SetDown the count would stay seven until the return: a player still down at the level's end would
    have taken it along to the next level's free return."""
    plan = OWN_LASERS_PLAN
    pool, down = plan["pool"], plan["downs"][0]
    b0, b1 = OWN_BOMBS
    pokes = f"{pool}:0:lives:1,{pool}:0:bombs:{b0},{pool}:1:bombs:{b1},{down}:1:down:4"
    host, client, _ = run_return(args, folder, plan, pokes)
    frames = compare(host, client, plan["frames"])
    said = []
    for game in (host, client):
        rows = own_lasers_rows(game)
        by_frame = {r.frame: r for r in rows}
        expect(down in by_frame and not by_frame[down].players[1].parked and by_frame[down].bombs[:2] == [b0, b1],
               f"{game.name}: on frame {down}, before the down, the bombs are "
               f"{by_frame[down].bombs if down in by_frame else None}, want {[b0, b1]} with player 1 flying")
        out = [r for r in rows if r.frame > down and r.players[1].parked]
        expect(out and out[0].frame == down + 1, f"{game.name}: player 1 was not out from frame {down + 1}")
        kept = [(r.frame, r.bombs[:2]) for r in rows if r.frame > down and r.bombs[:2] != [b0, START_BOMBS]]
        expect(not kept, f"{game.name}: bombs {kept[0][1] if kept else None} on frame {kept[0][0] if kept else None} "
                         f"after player 1 went down at {down + 1}, want {[b0, START_BOMBS]} on every frame from there")
        back = next((r.frame for r in rows if r.frame > down + 1 and not r.players[1].parked), None)
        expect(back is not None, f"{game.name}: player 1 never came back, so the return is not in this run")
        said.append(f"{game.name}: {[b0, b1]} on frame {down}, {[b0, START_BOMBS]} from {down + 1} (out) through the "
                    f"return at {back} to frame {rows[-1].frame}")
    return f"equal on {frames} frames; bombs of players 0 and 1: " + "; ".join(said)


def sc_own_bombs_restart(args, folder):
    """#384, decision 0007 rule 15: where the original gives Fox 3 bombs for a new start, every player gets 3. Player 0
    is given five bombs and player 1 seven, then player 0 goes down in a level closed for the refill
    (SF64_COOP_TEST_FOX_REFILL_OFF) with one life in the pool: the level restarts for the team, and on both games both
    players have 3 from the restart on, player 1 through its join too. Player 1 never went down. Without the line in
    CoopPlayers_NewStart player 1 would join with its seven beside a Fox back on 3."""
    plan = OWN_LASERS_PLAN
    pool, fox = plan["pool"], plan["fox"]
    b0, b1 = OWN_BOMBS
    start = [START_BOMBS, START_BOMBS]
    pokes = f"{pool}:0:lives:1,{pool}:0:bombs:{b0},{pool}:1:bombs:{b1},{fox}:0:down:4"
    host, client, _ = run_return(args, folder, plan, pokes, both={"SF64_COOP_TEST_FOX_REFILL_OFF": "1"})
    frames = compare(host, client, plan["frames"])
    said = []
    for game in (host, client):
        rows = own_lasers_rows(game)
        restart = next((n for n in range(1, len(rows)) if rows[n].frame < rows[n - 1].frame), None)
        expect(restart is not None, f"{game.name}: the level did not restart after player 0 went down")
        before, after = rows[:restart], rows[restart:]
        at_fox = next((r for r in before if r.frame == fox), None)
        expect(at_fox is not None and at_fox.bombs[:2] == [b0, b1] and not at_fox.players[1].parked,
               f"{game.name}: on frame {fox}, before player 0 went down, the bombs are "
               f"{at_fox.bombs if at_fox else None}, want {[b0, b1]} with player 1 flying")
        joined = next((r for r in after if not r.players[1].parked), None)
        expect(joined is not None and len([r for r in after if r.frame > joined.frame]) >= OWN_LASERS_AFTER,
               f"{game.name}: player 1 did not join after the restart with {OWN_LASERS_AFTER} frames to spare")
        kept = [(r.frame, r.bombs[:2]) for r in after if r.bombs[:2] != start]
        expect(not kept, f"{game.name}: bombs {kept[0][1] if kept else None} on frame {kept[0][0] if kept else None} "
                         f"after the restart, want {start} on every frame")
        said.append(f"{game.name}: {[b0, b1]} on frame {fox}, the level restarted after frame {before[-1].frame}, "
                    f"{start} on all {len(after)} frames after it, player 1 joined on restart frame {joined.frame}")
    return f"equal on {frames} frames; bombs of players 0 and 1: " + "; ".join(said)


SAVE_KEPT_MAP = 300  # frames of the map after Corneria: Map_Setup_Play has set the flags and called Save_Write
SAVE_KEPT_EARLY = 600  # lockstep frames of Corneria before the session that ends early


def save_kept_saves():
    """Two different saves, as two PCs hold them: the host's has Meteo cleared, the client's Katina and its own sound
    settings. Neither has Corneria."""
    return (make_save.save_file(clear=make_save.slots("meteo")),
            make_save.save_file(clear=make_save.slots("katina"), volumes=OWN_VOLUMES, sound_mode=OWN_SOUND_MODE))


def sc_save_kept(args, folder):
    """What a session earns (decision 0017, K2, #373). Two games with two different saves fly Corneria to its clear
    with pilots, and the session ends on the map. Each default.sav afterwards is the one from before but for
    Corneria's byte and the checksum, in the save and in its backup; Corneria's byte is the old one with the session's
    new flags; the client's save does not get the host's Meteo, nor the host's the client's Katina; nothing was written
    while the session ran; the line for the co-op window and the co-op log name Corneria on both games."""
    host_save, client_save = save_kept_saves()
    files = {"host": host_save, "client0": client_save}
    want = {name: {CORNERIA_SLOT: PLANET_CLEAR | PLANET_PLAYED} for name in files}
    checked = []
    host, client, frames = fly(args, folder, saves={"host": host_save, "client0": client_save}, tail=SAVE_KEPT_MAP,
                               client_env={"SF64_COOP_JOIN_LEAVE_FILE": "leave"},
                               before_close=lambda h, c: checked.append(leave_and_check_saves(h, c, files, want)))
    equal = compare(host, client, frames)
    return f"equal on {equal} frames, Corneria to the map at {host.at_map} and {SAVE_KEPT_MAP} frames of it; {checked[0]}"


def sc_save_kept_host_had(args, folder):
    """save_kept with a host that had Corneria cleared and a client that had not. The session's copy begins with the
    host's clear, and the map's level end notes Corneria's played and clear events: the client's save gets both, while
    the host's Meteo stays the host's alone. The client's save gets no other flag, unless the pilots earn the medal,
    which the host's save does not have."""
    host_save = make_save.save_file(clear=make_save.slots("corneria,meteo"))
    client_save = make_save.save_file(clear=make_save.slots("katina"), volumes=OWN_VOLUMES, sound_mode=OWN_SOUND_MODE)
    files = {"host": host_save, "client0": client_save}
    earned_more = {CORNERIA_SLOT: PLANET_CLEAR | PLANET_PLAYED}
    checked = []
    host, client, frames = fly(args, folder, saves={"host": host_save, "client0": client_save}, tail=SAVE_KEPT_MAP,
                               client_env={"SF64_COOP_JOIN_LEAVE_FILE": "leave"},
                               before_close=lambda h, c: checked.append(
                                   leave_and_check_saves(h, c, files, None, earned_more)))
    equal = compare(host, client, frames)
    now = (client.run / "default.sav").read_bytes()
    expect(now[CORNERIA_SLOT] & (PLANET_CLEAR | PLANET_PLAYED) == (PLANET_CLEAR | PLANET_PLAYED) and
           not now[make_save.SLOTS.index("meteo")],
           f"the client's save got the wrong flags: planets {make_save.planets(now)}")
    return f"equal on {equal} frames, Corneria to the map at {host.at_map} and {SAVE_KEPT_MAP} frames of it; {checked[0]}"


def sc_save_kept_none(args, folder):
    """A session that ends before the clear keeps nothing (decision 0017): the two games of save_kept fly
    SAVE_KEPT_EARLY frames of Corneria, the client leaves, and both default.sav are byte for byte as before; the line
    for the co-op window is empty."""
    host_save, client_save = save_kept_saves()
    files = {"host": host_save, "client0": client_save}
    folder.mkdir(parents=True, exist_ok=True)
    env = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt"}
    host, client = session(args, folder, both=env, saves={"host": host_save, "client0": client_save},
                           client_env={"SF64_COOP_JOIN_LEAVE_FILE": "leave"})
    deadline = time.monotonic() + 900
    try:
        while not (host.sync_log.exists() and len(log_rows(host)) >= SAVE_KEPT_EARLY):
            for game in (host, client):
                expect(game.proc.poll() is None, f"{game.name} ended with code {game.proc.returncode}")
            expect(time.monotonic() < deadline, f"no {SAVE_KEPT_EARLY} frames of the level after 900 s")
            time.sleep(1)
        checked = leave_and_check_saves(host, client, files, {"host": {}, "client0": {}})
    finally:
        client.close()
        host.close()
    for game in (host, client):
        expect((game.run / "default.sav").read_bytes() == files[game.name], f"{game.name}'s default.sav changed")
    return f"the session ended {SAVE_KEPT_EARLY} frames into Corneria; {checked}"


def sc_save_own(args, folder):
    """The control for the session's save (decision 0009 item 8): the client keeps its own save
    (SF64_COOP_JOIN_KEEP_OWN_SAVE), which differs from the host's in one byte, Corneria played. That has to show at
    frame 0 as a desync in region globals, and desync_report.py has to name gSaveFile.planet: a save that drifted is
    a named difference, not a map that parts later. It is also a recovery that cannot help: the level starts again, the
    client keeps its own save again and the games part at frame 0 again, so the session gives up and ends as it did
    before there was a recovery (SYNC_QUICK_PARTS, lockstep_game.c), with two level starts and no third."""
    one_byte = make_save.save_file(played=make_save.slots("corneria"))
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, 400, idle)
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": "300"}
    host, client = session(args, folder, both=env, client_env={"SF64_COOP_JOIN_KEEP_OWN_SAVE": "1"},
                           saves={"host": None, "client0": one_byte})
    try:
        survive_wait([host, client], "over", 2, 600, "with the client on its own save")
        wait_for([host, client], "alive", 120, "after the session ended: a game hangs")
        time.sleep(2)
    finally:
        host.close()
        client.close()
    reports = {}
    for game in (host, client):
        found = own_reports(game)
        expect(len(found) == 2, f"{game.name} wrote {len(found)} desync reports, want one per level start")
        reports[game.name] = desync_report.Report(found[0])
        header = reports[game.name].header
        expect(header.get("frame") == "0", f"{game.name}: {found[0].name} says frame {header.get('frame')}, want 0")
        expect(header.get("regions differing") == "globals", f"{game.name}: regions {header.get('regions differing')}")
        problems = reports[game.name].verify()
        expect(not problems, f"{game.name}: {problems[0] if problems else ''}")
        expect([run for run, _ in survive_starts(game)] == [1, 2], f"{game.name}: level starts {survive_starts(game)}")
        ended = [line for _, _, line in game.report() if line.startswith("ended")]
        expect(ended and "out of step at frame 0" in ended[0], f"{game.name}: {ended[:1]}")
        expect(any("parted again at once, so the session is over" in line for line in ended), f"{game.name}: {ended}")
        expect(not join_test.said(game.sync(), "again") or len(join_test.said(game.sync(), "again")) == 1,
               f"{game.name}: the level started again more than once")
    done = report_diff(own_reports(host)[0], own_reports(client)[0])
    first = next((line.strip() for line in done.stdout.splitlines() if "differs" in line and ":" in line), None)
    expect(first is not None and first.startswith("globals: gSaveFile.planet differs in 1 of"),
           f"desync_report.py diff did not name gSaveFile.planet: {done.stdout[-400:]}")
    return (f"a save one byte apart parts the games at frame 0, in globals: `{first}`; the level started again once, "
            f"parted at frame 0 again, and the session ended there")


def play_states(game):
    return [int(row[2]) for row in log_rows(game)]


def press(script, frames, button=BUTTON_START):
    """script, with `button` down for player p on each (frame, p)."""
    def pad(frame, player):
        if (frame, player) in frames:
            return button, 0, 0
        return script(frame, player)
    return pad


def idle(frame, player):
    return 0, 0, 0


def steer_only(frame, player):
    """sway without its buttons: A in the pause menu is Continue."""
    return (0, *sway(frame, player)[1:])


def sc_pause(args, folder):
    """Start from either client, in either direction. A line of the log shows the frame before it runs."""
    first = JOIN_FRAME + 200
    presses = {(first, 1): "client pauses", (first + 40, 0): "host resumes", (first + 80, 0): "host pauses",
               (first + 120, 1): "client resumes"}
    host, client = run_short(args, folder, press(steer_only, set(presses)), frames=first + 200)
    frames = compare(host, client, first + 200)
    paused = [i for i, state in enumerate(play_states(host)) if state == PLAY_PAUSE]
    want = list(range(first + 1, first + 41)) + list(range(first + 81, first + 121))
    expect(paused == want, f"paused on frames {paused[:3]}..{paused[-3:]} ({len(paused)}), want {want[0]}.. ({len(want)})")
    return f"both clients paused and resumed on the same frames, {len(paused)} of them; same hash on {frames} frames"


def level_trace(game, frames):
    """The first `frames` rows of the trace in Corneria: about one per lockstep frame, as both start with the level."""
    return [r for r in player_trace.parse(game.run / "trace.txt") if r.level == 0][:frames]


def both_fly(row):
    return row.players[0].state == player_trace.ACTIVE and not any(p.parked for p in row.players)


def check_skipped(game, frames, skip):
    """Start at `skip` skipped the intro on this game: Play_Init again on the next frame, and both players fly."""
    inits = [i for i, state in enumerate(play_states(game)[:frames]) if state == PLAY_INIT]
    expect(inits == [skip + 1], f"{game.name}: Play_Init on lockstep frames {inits}, want [{skip + 1}]: the Start did "
                                f"not skip the intro")
    rows = level_trace(game, frames)
    intro = sum(1 for r in rows if r.players[0].state == LEVEL_INTRO)
    expect(intro <= skip + 2, f"{game.name}: player 0 in the intro on {intro} frames, the skip was at {skip}")
    flying = next((n for n, r in enumerate(rows) if both_fly(r)), None)
    expect(flying is not None, f"{game.name}: after the skip the two players never flew together")
    return flying


def sc_save(args, folder):
    """The intro skip goes by the host's save, which every game holds in a session (decision 0009 item 8, #191), with
    real save files that differ at the session start. Corneria cleared in the host's save, the client's blank: the
    host's Start in the intro skips it on both games, Play_Init runs again on both on the same frame and both players
    fly; the same with the client's Start. Cleared in the client's save only: neither Start does anything."""
    frames, skip = 900, 300
    cleared = make_save.save_file(clear=make_save.slots("corneria"))
    found = []
    for who, player in (("host", 0), ("client", 1)):
        host, client = run_short(args, folder / f"host_cleared_{who}_start", press(idle, {(skip, player)}),
                                 frames=frames, saves={"host": cleared, "client0": None})
        equal = compare(host, client, frames)
        flying = [check_skipped(game, frames, skip) for game in (host, client)]
        found.append(f"the {who}'s Start skipped the intro on both, Play_Init again on frame {skip + 1}, both fly "
                     f"{flying[0]} frames into the level, same hash on {equal} frames")
    host, client = run_short(args, folder / "client_cleared", press(idle, {(skip, 0), (skip + 60, 1)}), frames=frames,
                             saves={"host": None, "client0": cleared})
    kept = compare(host, client, frames)
    for game in (host, client):
        states = set(play_states(game)[1:frames])
        expect(states == {PLAY_UPDATE}, f"{game.name}: play states {sorted(states)} after frame 0, want only "
                                        f"{PLAY_UPDATE}: a Start did something in the intro")
        rows = level_trace(game, frames)
        expect(len(rows) >= frames - 2 and all(r.players[0].state == LEVEL_INTRO for r in rows[2:]),
               f"{game.name}: player 0 left the intro within {frames} frames with the host's save not cleared")
    return (f"host's save cleared, client's blank: {found[0]}; {found[1]}; client's save cleared only: Start from "
            f"either did nothing, same hash on {kept} frames")


def sc_zero_seed(args, folder):
    """A zero seed on both clients on one frame: upstream's re-seed reads the clock and parts them."""
    env = {"SF64_COOP_LOCKSTEP_ZERO_SEED": "1000:1"}
    host, client = run_short(args, folder / "seed1", frames=1500, both=env)
    equal = compare(host, client, 1500)
    env = {"SF64_COOP_LOCKSTEP_ZERO_SEED": "1000:3"}
    host, client = run_short(args, folder / "seed3", frames=1500, both=env)
    return f"seeds 1 and 3 zeroed on both clients: same hash on {equal} and {compare(host, client, 1500)} frames"


RESET_FLY_FRAMES = 600  # the client's own flight before the reset
RESET_START_FRAME = 2400  # the host starts once the client is back at the title: boot, title, level, reset, title
RESET_FRAMES = 900


def sc_reset(args, folder):
    """A client that played a level alone in the same process, with damage, then reset to the title: what that level
    left must not part the games at the session's level start (#187)."""
    # The client joins once it is back at the title after its own flight: from its frame RESET_FLY_FRAMES + 100 on, with
    # 100 title frames in a row. The host's frame count says nothing about that when the games run fast, as the host is
    # thousands of frames on while the client boots, and neither does its own: the boot logo waits 1000 ms of the clock,
    # 240 frames on Debug at a limit of 8 and 1750 with no limit (#287).
    client_env = {"SF64_COOP_TEST_START_LEVEL": "0", "SF64_COOP_TEST_START_SKIP_INTRO": "1",
                  "SF64_COOP_TEST_START_TITLE_FRAMES": "40", "SF64_COOP_TEST_START_RESET": str(RESET_FLY_FRAMES),
                  "SF64_COOP_JOIN_CONNECT_FRAME": str(RESET_FLY_FRAMES + 100), "SF64_COOP_JOIN_CONNECT_TITLE": "100"}
    host, client = run_short(args, folder, frames=RESET_FRAMES,
                             host_env={"SF64_COOP_JOIN_START_FRAME": str(RESET_START_FRAME)}, client_env=client_env)
    _, rows = hash_check.read_log(client.run / "state-hash.txt")
    running = join_test.said(client.report(), "level_running")
    expect(running, "the client never got to the session's level")
    first = int(running[0]["frame"])
    before = [row[1] for row in rows if row[0] < first]
    # Its own level is the first stretch in GSTATE_PLAY; the session's level start is in GSTATE_PLAY too.
    start = next((i for i, state in enumerate(before) if state == replay_tool.GS_PLAY), len(before))
    end = next((i for i in range(start, len(before)) if before[i] != replay_tool.GS_PLAY), len(before))
    alone = end - start
    expect(alone >= RESET_FLY_FRAMES, f"the client played {alone} frames before the session, want {RESET_FLY_FRAMES}")
    titles = sum(1 for state in before[end:] if state == replay_tool.GS_TITLE)
    expect(titles >= hash_check.WHOLE_PATH_FRAMES,
           f"the client was at the title for {titles} frames between its own level and the session's")
    frames = compare(host, client, RESET_FRAMES)
    return (f"a client that flew {alone} frames alone and reset to the title: same hash on {frames} frames of the "
            f"session's level")


IN_SCENE_CONNECT_FRAME = 400  # the client's frame to join at: in its own Corneria, past the test start's 40 title frames


def sc_in_scene(args, folder):
    """#375: a client that is in the level's scene when the session's level start comes, the host at its title. The
    host holds Game_ChangeScene's 2 frames for the new scene, the client is in Corneria's scene already; before the fix
    it got to Play_Init 2 frames sooner, its voice player came back 2 lockstep frames later than the host's, and the
    games parted at level frame 10 in `globals` (voicePlayerRunning). The same way in as a host that ran on alone into
    its game over and the map while a lost client came back still in the level (`resume_repair`'s `late` at no frame
    limit). CoopLevelStart_Enter now holds the 2 frames on every game: equal from frame 0 on."""
    client_env = {"SF64_COOP_TEST_START_LEVEL": "0", "SF64_COOP_TEST_START_SKIP_INTRO": "1",
                  "SF64_COOP_TEST_START_TITLE_FRAMES": "40", "SF64_COOP_JOIN_CONNECT_FRAME": str(IN_SCENE_CONNECT_FRAME)}
    host, client = run_short(args, folder, frames=RESET_FRAMES,
                             host_env={"SF64_COOP_JOIN_START_FRAME": str(RESET_START_FRAME)}, client_env=client_env)
    _, rows = hash_check.read_log(client.run / "state-hash.txt")
    running = join_test.said(client.report(), "level_running")
    expect(running, "the client never got to the session's level")
    before = [row[1] for row in rows if row[0] < int(running[0]["frame"])]
    # Its own Corneria runs on up to the session's level start, with no title between (the title is GS_TITLE).
    alone = next((i for i, state in enumerate(reversed(before)) if state != replay_tool.GS_PLAY), len(before))
    expect(alone >= IN_SCENE_CONNECT_FRAME // 2,
           f"the client was in its own level for {alone} frames up to the session's level start, want it in the level")
    frames = compare(host, client, RESET_FRAMES)
    for game in (host, client):
        expect(not join_test.said(game.report(), "recover"), f"{game.name} was told to start again")
    return (f"a client in its own Corneria for {alone} frames up to the session's level start, the host from its title: "
            f"same hash on {frames} frames of the session's level, no level start again")


def sc_slow(args, folder):
    host, client = run_short(args, folder, client_env={"SF64_COOP_LOCKSTEP_SLOW": "40:150"})
    frames = compare(host, client, SHORT_FRAMES)
    waited = int(join_test.said(host.sync(), "done")[0]["held_ms"])
    expect(waited > 2000, f"the host waited {waited} ms in all, so nothing was tested")
    return f"a client 150 ms late every 40 frames: same hash on {frames} frames; {played(host)}"


def relay(folder, target, profile):
    info = folder / "relay.json"
    proc = subprocess.Popen([sys.executable, "-I", str(ROOT / "tools" / "coop" / "chaos" / "chaos.py"), "relay",
                             "--target", f"127.0.0.1:{target}", "--profile", profile, "--seed", "20",
                             "--info-file", str(info), "--log", str(folder / "packets.jsonl")],
                            stdout=subprocess.DEVNULL)
    deadline = time.monotonic() + 20
    while time.monotonic() < deadline:
        if info.exists() and info.read_text(encoding="utf-8"):
            return proc, json.loads(info.read_text(encoding="utf-8"))["listen"], info
        time.sleep(0.05)
    proc.kill()
    raise Fail("the relay did not start")


def through_relay(args, folder, profile, frames=SHORT_FRAMES):
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, frames + 16, sway)
    procs = []

    def to_relay(port):
        proc, listen, _ = relay(folder, port, profile)
        procs.append(proc)
        return listen

    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(frames)}
    host, client = session(args, folder, both=env, client_port=to_relay)
    try:
        wait_for([host, client], "done", 1200, f"through {profile}")
    finally:
        host.close()
        client.close()
        for proc in procs:
            proc.terminate()
            proc.wait()
    return f"{compare(host, client, frames)} frames equal, {played(host)}"


def sc_lag(args, folder):
    results = [f"{profile}: {through_relay(args, folder / profile, profile)}" for profile in args.profiles.split(",")]
    return "; ".join(results)


def sc_delay(args, folder):
    runs = []
    for delay in ("1", "6"):
        # Two sessions are compared here, and the level start carries gRadioMsgId as the host's title screen left it,
        # which is not the same in every run (#289, src/port/coop/test/switches.h): 0 for both.
        host, client = run_short(args, folder / delay, both={"SF64_COOP_TEST_INPUT_DELAY": delay,
                                                             "SF64_COOP_TEST_START_NO_TITLE_RADIO": "1"})
        compare(host, client, SHORT_FRAMES)
        runs.append(host)
    names, _, one = runs[0].rows()
    _, _, six = runs[1].rows()
    difference = join_test.first_difference(names, one[:SHORT_FRAMES], six[:SHORT_FRAMES])
    expect(difference is None, f"delay 1 and delay 6 fly differently: {difference}")
    return f"delays 1 and 6: {SHORT_FRAMES} frames equal between clients and between the two runs"


def lost_player(args, folder, leaver, stayer_name, how):
    """Runs a session into the level, and has the player `leaver` ('host' or 'client') go away by how(game)."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, 3 * SHORT_FRAMES, sway)
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(JOIN_FRAME)}
    host, client = session(args, folder, both=env)
    gone, stays = (host, client) if leaver == "host" else (client, host)
    try:
        wait_for([host, client], "done", 900, "before the player left")
        started = time.monotonic()
        how(gone)
        wait_for([stays], "over", TIMEOUT_MS / 1000 + 30, "after the player left")
        ended = time.monotonic() - started
        wait_for([stays], "alive", 120, "after the session ended: the game hangs")
        # With nobody else in the session there is nothing to start again: the host keeps the lost player's slot for
        # COOP_SESSION_REJOIN_MS, a client tries to come back to its host until the connection times out, and then the
        # session ends as it always did.
        deadline = time.monotonic() + TIMEOUT_MS / 1000 + 45
        while not [line for _, _, line in stays.report() if line.startswith("ended")]:
            expect(stays.proc.poll() is None, f"{stays.name} is gone")
            expect(time.monotonic() < deadline, f"{stays.name}'s session never ended: "
                                                f"{[line for _, _, line in stays.report()][-3:]}")
            time.sleep(0.5)
        over = time.monotonic() - started
        said = [line for _, _, line in stays.report() if line.startswith(("left", "ended", "rejoin", "recover"))]
        tried = [line.split(" ")[0] for line in said]
        expect(tried[:2] == (["rejoin", "ended"] if leaver == "host" else ["left", "recover"]),
               f"{stays.name}: {said}")
        expect(not join_test.said(stays.sync(), "again"), f"{stays.name}: a level started again with nobody there")
        frames_alive = len(join_test.said(stays.sync(), "alive"))
        time.sleep(3)
        expect(len(join_test.said(stays.sync(), "alive")) > frames_alive, f"{stays.name} does not play on")
        return (f"{stays.name} stopped lockstep after {ended:.0f} s, waited for the other ({' '.join(tried)}), ended "
                f"the session after {over:.0f} s with `{said[-1]}`, and played on")
    finally:
        host.close()
        client.close()


def sc_left(args, folder):
    return lost_player(args, folder, "client", "host", lambda game: game.stop(kill=True))


def sc_host_left(args, folder):
    return lost_player(args, folder, "host", "client", lambda game: game.stop(kill=True))


def sc_stall(args, folder):
    """A client that keeps its connection and stops sending input: nothing but lockstep can see that. The host drops
    it as a lost player (its slot is kept), the client sees the host close and comes back with the session id, and
    the level starts again for both (the session survives)."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, 3 * SHORT_FRAMES, sway)
    mute = JOIN_FRAME + 50
    games = session(args, folder, client_env={"SF64_COOP_LOCKSTEP_MUTE": str(mute)},
                    both={"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(SURVIVE_FRAMES)})
    host, client = games
    try:
        wait_for([host, client], "done", 900, "before the stall")
        started = time.monotonic()
        wait_for([host], "over", STALL_SECONDS + 900, "after the stall")
        ended = time.monotonic() - started
        survive_wait(games, "again", 1, SURVIVE_AGAIN_SECONDS, "after the stall: the level did not start again")
        survive_wait(games, "done", 2, 600, "in the level that started again")
        survive_no_end(games)
        over = int(join_test.said(host.sync(), "over")[0]["frame"])
        expect(mute <= over <= mute + 2 * INPUT_DELAY, f"the host ran to frame {over}, input stopped at {mute}")
    finally:
        host.close()
        client.close()
    parted = [line for _, _, line in host.report() if line.startswith("parted")]
    expect(parted and "reason=2" in parted[0] and "stopped sending input" in parted[0], f"host: {parted}")
    left = join_test.said(host.report(), "left")
    expect(left and left[0]["away"] == "1", f"host: the slot of the player it dropped was not kept: {left}")
    recover = [line for _, _, line in host.report() if line.startswith("recover")]
    expect(recover and "Player 2 lost the connection" in recover[0], f"host: {recover}")
    expect(join_test.said(client.report(), "rejoin"), "the client did not try to come back")
    back = [v for v in join_test.said(client.report(), "joined") if v.get("rejoined") == "1"]
    expect(len(back) == 1 and back[0]["player"] == "1", f"the client did not come back as player 2: {back}")
    for game in games:
        expect(survive_starts(game) == [(1, "Fox,Falco,-,-"), (2, "Fox,Falco,-,-")],
               f"{game.name}: level starts {survive_starts(game)}")
    frames = survive_compare(games, 2, SURVIVE_FRAMES)
    no_desync(games)
    return (f"the host stopped at frame {over} after {ended:.0f} s and dropped player 2 with its slot kept; the client "
            f"came back with the session id, and the level that started again is equal on {frames} frames")


def sc_frozen(args, folder):
    """A client that stops dead for longer than the host waits for input, and then goes on: a connection that dropped
    and came back. The host drops the player with its slot kept, the thawed client finds its connection closed, comes
    back with the session id as the player it was, and the level starts again for both (the session survives)."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, 3 * SHORT_FRAMES, sway)
    games = session(args, folder, both={"SF64_COOP_LOCKSTEP_FEED": str(feed),
                                        "SF64_COOP_LOCKSTEP_END": str(SURVIVE_FRAMES)})
    host, client = games
    try:
        wait_for([host, client], "done", 900, "before the freeze")
        freeze(client)
        started = time.monotonic()
        wait_for([host], "over", TIMEOUT_MS / 1000 + 30, "after the freeze")
        ended = time.monotonic() - started
        wait_for([host], "alive", 120, "after the freeze: the host hangs")
        thaw(client)
        survive_wait(games, "again", 1, SURVIVE_AGAIN_SECONDS, "after the thaw: the level did not start again")
        survive_wait(games, "done", 2, 600, "in the level that started again")
        survive_no_end(games)
    finally:
        thaw(client)
        host.close()
        client.close()
    left = join_test.said(host.report(), "left")
    expect(len(left) == 1 and left[0]["away"] == "1", f"host: the lost player's slot was not kept: {left}")
    recover = [line for _, _, line in host.report() if line.startswith("recover")]
    expect(recover and "reason=1" in recover[0] and "Player 2 lost the connection. Waiting for it to come back (15 s)"
           in recover[0], f"host: {recover}")
    expect(join_test.said(client.report(), "rejoin"), "the client did not try to come back")
    back = [v for v in join_test.said(client.report(), "joined") if v.get("rejoined") == "1"]
    expect(len(back) == 1 and back[0]["player"] == "1", f"the client did not come back as player 2: {back}")
    for game in games:
        expect(survive_starts(game) == [(1, "Fox,Falco,-,-"), (2, "Fox,Falco,-,-")],
               f"{game.name}: level starts {survive_starts(game)}")
    frames = survive_compare(games, 2, SURVIVE_FRAMES)
    no_desync(games)
    return (f"the host stopped lockstep after {ended:.0f} s and kept player 2's slot; the thawed client came back "
            f"with the session id, and the level that started again is equal on {frames} frames")


class MenuClient(menu_test.Game):
    """A game that goes through the real menu. Its paths are relative: the folder comes from the base class."""

    def __init__(self, exe, name, out, env):
        env = {"SF64_COOP_LOCKSTEP_REPORT": "lockstep-report.txt", "SF64_COOP_LOCKSTEP_LOG": "lockstep-log.txt",
               "SF64_COOP_TEST_START_SEEDS": SEEDS, **env}
        super().__init__(exe, name, out, seeds=join_test.SEEDS["host" if name == "host" else "client0"], env_extra=env)
        self.sync_report = self.run / "lockstep-report.txt"
        self.sync_log = self.run / "lockstep-log.txt"

    def sync(self):
        return join_test.read_report(self.sync_report)

    def close(self):
        self.stop()


def menu_level(args, folder, env):
    """Host, join, pick and Start with the real widgets, with the windows closed again once the level runs."""
    folder.mkdir(parents=True, exist_ok=True)
    host, client = games = [MenuClient(args.exe, name, folder, env) for name in ("host", "client")]
    try:
        menu_test.open_windows(games)
        port = menu_test.host_session(host)
        menu_test.join(client, port, 2)
        host.wait_text("status", r", 2 of 4 players\.")
        client.click("pick-falco")
        host.wait_text("player2", r"^Player 2: Falco")
        client.click("ready")  # the host requires the ready check by default (gCoopReadyCheck)
        host.wait_text("player2", r"^Player 2: Falco, ping \d+ ms, ready$")
        host.wait_item("start", enabled=True)
        host.click("start")
    except Exception:
        for game in games:
            game.close()
        raise
    return host, client


def sc_menu(args, folder):
    folder.mkdir(parents=True, exist_ok=True)
    feed = args.feed if args.feed else folder / "feed.txt"
    frames = args.feed_frames if args.feed else SHORT_FRAMES
    if not args.feed:
        write_feed(feed, frames + 16, sway)
    host, client = menu_level(args, folder, {"SF64_COOP_LOCKSTEP_FEED": str(feed),
                                             "SF64_COOP_LOCKSTEP_END": str(frames - 1)})
    try:
        wait_for([host, client], "done", args.level_seconds, "through the menu")
        host.read()
        client.read()
        expect(re.search(r"as player 2", client.texts.get("status", "")), f"the client says {client.texts}")
    finally:
        host.close()
        client.close()
    equal = compare(host, client, frames)
    expect(1 in {player for _, player in view_of(client)}, "the client never looked through player 1")
    # The real widgets reach the lockstep start through the menu glue, the other scenarios through the join driver: both
    # have to switch on the session's sine (decision 0011).
    expect_math_line(host, 1)
    expect_math_line(client, 2)
    return (f"through the real menu: same hash on {equal} frames, the client looked through player 1, both logs say "
            f"the session's sine is on")


BOT_FRAMES = SHORT_FRAMES  # both players fly from about frame 1674 (JOIN_FRAME), so the pilot flies 1000 frames
BOT_SETTING = "gSkipBriefing"  # a setting the handshake compares (sim_cvars.c), set in the stand-in's config only


class BotHost(menu_test.Game):
    """The scripted stand-in for the person of play_with_bot.py (#370): the real co-op window, clicked by the menu
    driver, at real time as a person's game runs. No join driver and no start seeds of its own; a feed steers player 0
    as the person's pad would."""

    def __init__(self, exe, out, env, cvars):
        env = {"SF64_COOP_LOCKSTEP_REPORT": "lockstep-report.txt", "SF64_COOP_LOCKSTEP_LOG": "lockstep-log.txt",
               "SF64_COOP_TRACE": "trace.txt", "SF64_COOP_TEST_SPEED": "1", **env}
        super().__init__(exe, "host", out, cvars=cvars, seeds=join_test.SEEDS["host"], env_extra=env)
        self.sync_report = self.run / "lockstep-report.txt"
        self.sync_log = self.run / "lockstep-log.txt"

    def sync(self):
        return join_test.read_report(self.sync_report)

    def close(self):
        self.stop()


def free_udp_port():
    """A port nobody on this PC uses now, for a host that has to be told one before it hosts."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def bot_watch(bot, said, stop, seconds):
    """play_with_bot.watch on a thread of its own, with its lines in `said`: returns (thread, result list)."""
    result = []
    deadline = time.monotonic() + seconds
    thread = threading.Thread(target=lambda: result.append(play_with_bot.watch(
        bot, said.append, retry_seconds=1, stop_when=lambda: stop.is_set() or time.monotonic() > deadline)))
    thread.start()
    return thread, result


def sc_bot(args, folder):
    """play_with_bot.py (#370): a person hosts from the real window, the tool's bot joins and its pilot flies player 2."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, BOT_FRAMES + 16, sway)
    port = free_udp_port()
    host = BotHost(args.exe, folder, {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(BOT_FRAMES)},
                   {BOT_SETTING: 1})
    stop = threading.Event()
    threads = []
    bots = []
    try:
        menu_test.open_windows([host])
        # 1. The bot as a person starts it first, before anyone hosts, without the host's settings: it tries, finds
        # nobody, starts again, and once the window hosts the handshake refuses it and names the setting.
        said_refused = []
        bots.append(play_with_bot.Bot(args.exe, port=port, log=folder / "bot-refused.log"))
        thread, refused = bot_watch(bots[-1], said_refused, stop, 600)
        threads.append(thread)
        deadline = time.monotonic() + 300
        while bots[-1].tries < 2:
            expect(thread.is_alive() and time.monotonic() < deadline,
                   f"the bot did not try again while nobody hosted: {said_refused}")
            time.sleep(0.5)
        host.type("port", str(port))
        host.click("host")
        host.wait_text("status", rf"Hosting on port {port}, 1 of \d+ players\.")
        thread.join(300)
        expect(refused and refused[0][0] == 2, f"the bot without the host's settings was not refused: {refused}, "
                                               f"{said_refused}")
        expect("Skip briefing" in refused[0][1], f"the refusal does not name the setting: {refused[0][1]}")
        bots[-1].close()
        host.wait_text("status", rf"Hosting on port {port}, 1 of \d+ players\.")
        # 2. With --settings-from the host's config, as a person passes it: the bot joins, picks, and flies.
        cvars = play_with_bot.settings_from(host.run / "starship.cfg.json")
        # The game writes its config back with some defaults of its own (gDebugPause): those come along, harmless.
        expect(cvars.get(BOT_SETTING) == 1 and set(cvars) <= set(play_with_bot.sim_cvar_names()),
               f"--settings-from read {cvars}")
        said = []
        bots.append(play_with_bot.Bot(args.exe, port=port, cvars=cvars, log=folder / "bot.log", extra_env={
            "SF64_COOP_HASH_LOG": "state-hash.txt", "SF64_COOP_LOCKSTEP_LOG": "lockstep-log.txt",
            "SF64_COOP_TRACE": "trace.txt", "SF64_COOP_LOCKSTEP_END": str(BOT_FRAMES)}))
        bot = bots[-1]
        thread, result = bot_watch(bot, said, stop, args.level_seconds)
        threads.append(thread)
        # The bot marks itself ready through the join flow, as the client's Ready click in the menu scenarios does;
        # the host requires it by default (gCoopReadyCheck). On a time-out the failure prints the host's texts.
        host.wait_text("player2", r"^Player 2: BOT, Falco, ping \d+ ms, ready$", 300)
        host.wait_item("start", enabled=True)
        host.click("start")
        deadline = time.monotonic() + 600
        while not join_test.said(bot.report(), "level_running"):
            expect(thread.is_alive() and time.monotonic() < deadline, f"the bot never got to the level: {said}")
            time.sleep(0.5)
        cpu0, wall0, host0 = bot.cpu_seconds(), time.monotonic(), play_with_bot.cpu_seconds(host.proc)
        wait_for([host, bot], "done", args.level_seconds, "with the bot")
        cpu1, wall1, host1 = bot.cpu_seconds(), time.monotonic(), play_with_bot.cpu_seconds(host.proc)
        expect(thread.is_alive(), f"the bot's watch ended before `done`: {result}, {said}")
    finally:
        stop.set()
        for thread in threads:
            thread.join(60)
        for game in bots:
            game.close(tidy=True)
        host.close()
    equal = compare(host, bot, BOT_FRAMES)
    expect(1 in {player for _, player in view_of(bot)}, "the bot never looked through player 1")
    moved = flown(bot)
    expect(moved[1] > 500, f"player 2 did not fly: moved {moved[1]:.0f}")  # as `steer` and `vehicles` ask
    pressed = [row for row in log_rows(bot) if len(row) > 10 and int(row[0]) >= JOIN_FRAME and int(row[9]) != 0]
    expect(pressed, "the bot's player never pressed a button after the players fly: no pilot")
    expect(any("joined as player 2" in line for line in said), f"the tool did not say the bot joined: {said}")
    cpu = ""
    if None not in (cpu0, cpu1, host0, host1) and wall1 > wall0:
        cpu = (f"; in the level the bot took {100 * (cpu1 - cpu0) / (wall1 - wall0):.0f}% of a core, the stand-in "
               f"host {100 * (host1 - host0) / (wall1 - wall0):.0f}% ({wall1 - wall0:.0f} s)")
    return (f"refused without the host's settings ({refused[0][1][:60]}...), then joined from the real window and "
            f"marked itself ready after {bot.tries} try: same hash on {equal} frames, player 2 flew {moved[1]:.0f} "
            f"across the path, "
            f"{len(pressed)} frames with its buttons{cpu}")


def sc_leave(args, folder):
    """Leave in the real window, with the other player's window closed: it has to come up by itself and say why."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, 3 * SHORT_FRAMES, sway)
    host, client = menu_level(args, folder, {"SF64_COOP_LOCKSTEP_FEED": str(feed),
                                             "SF64_COOP_LOCKSTEP_END": str(JOIN_FRAME)})
    try:
        wait_for([host, client], "done", 900, "before leaving")
        menu_test.toggle_window(host)
        host.wait(lambda: "status" not in host.texts, "the host's window closing", 60)
        client.click("leave")
        found = host.wait_text("message", r"Player 2 left, so the session is over", 60)
        wait_for([host, client], "over", 60, "after leaving")
        wait_for([host, client], "alive", 120, "after leaving: a game hangs")
        return f"the window came up by itself: `{found.group(0)}`; both games play on"
    finally:
        host.close()
        client.close()


def sc_save_kept_window(args, folder):
    """The co-op window's line for what a session earned (decision 0017, #373), with the real widgets and the menu's
    own end of a session. Two games with blank saves host, join and start through the window, pilots fly Corneria to
    the map, and the client clicks Leave. The client's window (it left by itself, so it has no message) and the
    host's (which comes up with `Player 2 left`) both show `Kept from this session: Corneria.`; until the click no
    default.sav had changed, and after it each has Corneria's flags and nothing else new."""
    blank = make_save.save_file()
    line = r"^Kept from this session: Corneria( \(medal\))?\.$"
    host, client = menu_level(args, folder, {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt"})
    deadline = time.monotonic() + args.level_seconds
    try:
        at_map = None
        while True:
            rows = log_rows(host) if host.sync_log.exists() else []
            if at_map is None:
                at_map = next((i for i, row in enumerate(rows) if int(row[1]) == MAP), None)
            if at_map is not None and len(rows) >= at_map + SAVE_KEPT_MAP:
                break
            for game in (host, client):
                expect(game.proc.poll() is None, f"{game.name} ended with code {game.proc.returncode} at {len(rows)}")
            expect(at_map is not None or len(rows) < FLY_FRAMES, f"no map in {FLY_FRAMES} frames")
            expect(time.monotonic() < deadline, f"no map after {args.level_seconds} s, at frame {len(rows)}")
            time.sleep(2)
        for game in (host, client):
            game.read()
            expect("kept" not in game.texts, f"{game.name}'s window says `{game.texts.get('kept')}` in the session")
            expect((game.run / "default.sav").read_bytes() == blank,
                   f"{game.name}'s default.sav changed while the session ran")
        client.click("leave")
        said = [client.wait_text("kept", line, 60).group(0)]
        host.wait_text("message", r"Player 2 left, so the session is over", 60)
        said.append(host.wait_text("kept", line, 60).group(0))
        wait_for([host, client], "over", 60, "after leaving")
        found = []
        for game in (host, client):
            now = (game.run / "default.sav").read_bytes()
            expect(not make_save.check(now, game.name), f"{game.name}: {make_save.check(now, game.name)}")
            new = [now[slot] & ~blank[slot] for slot in range(len(make_save.SLOTS))]
            expect(new[CORNERIA_SLOT] & (PLANET_CLEAR | PLANET_PLAYED) == PLANET_CLEAR | PLANET_PLAYED
                   and not any(bits for slot, bits in enumerate(new) if slot != CORNERIA_SLOT),
                   f"{game.name}'s default.sav after the session: planets {make_save.planets(now)}")
            expect(now == with_earned(blank, bytes(new)), f"{game.name}'s default.sav differs from a blank save in "
                                                         f"more than the planets and the checksum")
            found.append(f"{game.name} {make_save.planets(now)}")
    finally:
        host.close()
        client.close()
    return (f"through the real windows, Corneria to the map at {at_map} and {SAVE_KEPT_MAP} frames of it: the client's "
            f"window says `{said[0]}`, the host's `{said[1]}` under `Player 2 left`; " + "; ".join(found))


def sc_audio(args, folder):
    """Radio lines follow the sound thread (#129), and how much a client renders per audio update is its own business."""
    expect(args.feed, "needs --feed")
    host, client = plain(args, folder, args.feed, args.feed_frames, host_env={"SF64_COOP_TEST_AUDIO_SAMPLES": "high"},
                         client_env={"SF64_COOP_TEST_AUDIO_SAMPLES": "low"})
    return f"high and low audio samples: {compare(host, client, args.feed_frames)} frames equal"


def sc_release(args, folder):
    """Two Release clients, and the same flight on two Debug clients: all four have to hash alike."""
    expect(args.feed and args.release_exe, "needs --feed and --release-exe")
    frames = args.feed_frames
    host, client = plain(args, folder / "release", args.feed, frames, exe=Path(args.release_exe).resolve())
    equal = compare(host, client, frames)
    debug_host, debug_client = plain(args, folder / "debug", args.feed, frames)
    compare(debug_host, debug_client, frames)
    names, _, release_rows = host.rows()
    _, _, debug_rows = debug_host.rows()
    difference = join_test.first_difference(names, release_rows[:frames], debug_rows[:frames])
    expect(difference is None, f"Release and Debug differ at {difference}")
    return f"two Release clients: {equal} frames equal, and equal to two Debug clients; {played(host)}, {played(client)}"


def sc_rates(args, folder):
    expect(args.feed, "needs --feed")
    a, b = args.rates.split(",")
    base = {"gVsyncEnabled": 0}
    # Real time: at test speed a game frame is drawn once, and frame interpolation is what this is about (#137).
    host, client = plain(args, folder, args.feed, args.feed_frames, env=replay_tool.REAL_TIME,
                         config={"CVars": {**base, "gInterpolationFPS": int(a)}},
                         client_config={"CVars": {**base, "gInterpolationFPS": int(b)}},
                         seconds=args.feed_frames / 10 + 600)
    draws = [hash_check.read_draws(game.run / "state-hash.txt") for game in (host, client)]
    return f"{a} and {b} fps at real time, {draws} draws a frame: {compare(host, client, args.feed_frames)} frames equal"


def report_diff(a, b):
    """desync_report.py diff of two reports; it has to find a difference."""
    done = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "coop" / "desync_report.py"), "diff", str(a),
                           str(b)], capture_output=True, text=True, timeout=120)
    expect(done.returncode == 0, f"desync_report.py diff {a.name} {b.name}: exit {done.returncode}: "
                                 f"{done.stdout[-400:]}")
    return done


def check_desync(host, client, poke, mode, pair=(1, 2), clients=None, ended_later=False):
    """Both games found the flipped bit of player 2 at exactly `poke`: a report each, with the frame, the pair, the
    region and a verified dump, the session over within a few frames and the text for the player; and the diff tool
    names gPlayer[1]. Returns a line about it."""
    games = [host, client, *(clients or [])]
    reports = {}
    for game in games:
        found = own_reports(game)
        expect(len(found) == 1, f"{game.name} wrote {len(found)} desync reports")
        reports[game.name] = desync_report.Report(found[0])
        header = reports[game.name].header
        expect(header.get("frame") == str(poke), f"{game.name}: {found[0].name} says frame {header.get('frame')}")
        expect(header.get("pair") == f"players {pair[0]} and {pair[1]}", f"{game.name}: pair {header.get('pair')}")
        expect(mode in header.get("my state", ""), f"{game.name}: {header.get('my state')} is not {mode}")
        problems = reports[game.name].verify()
        expect(not problems, f"{game.name}: {problems[0] if problems else ''}")
        for key in ("this game", "other game"):
            expect(header.get(key, "").startswith("build "), f"{game.name}: {key}: {header.get(key)}")
        over = join_test.said(game.sync(), "over")
        expect(over, f"{game.name}: lockstep did not stop")
        frame = int(over[0]["frame"])
        expect(poke <= frame <= poke + DESYNC_SEEN_WITHIN, f"{game.name}: over at frame {frame}, poke at {poke}")
        # The session does not end: every game says where the games parted, or hears from the host that the level
        # starts again, and takes the second level start (the session survives).
        said = [line for _, _, line in game.report() if line.startswith(("parted", "recover"))]
        expect(said, f"{game.name} says nothing about the desync")
        ended = [line for _, _, line in game.report() if line.startswith(("ended", "leaving"))]
        expect(ended_later or not ended, f"{game.name}'s session ended: {ended[:1]}")
        if game in (host, client):
            parted = [line for line in said if line.startswith("parted")]
            expect(parted, f"{game.name}: {said}")
            expect(f"out of step at frame {poke} of Corneria ({mode})" in parted[0], f"{game.name}: {parted[0]}")
            expect("report for the developers is in" in parted[0], f"{game.name}: no report named: {parted[0]}")
        else:
            # A game outside the pair waits the grace out, and the host's word comes first: it stops on that, and its
            # report comes from there (NOTES.md, 2026-11-07, #21).
            expect("The games parted" in said[0] or "out of step" in said[0], f"{game.name}: {said[0]}")
        expect(join_test.said(game.sync(), "again"), f"{game.name}: the level did not start again")
    for game in (host, client):
        expect(reports[game.name].header.get("regions differing") == "players",
               f"{game.name}: regions {reports[game.name].header.get('regions differing')}")
    for game in clients or []:
        expect(reports[game.name].header.get("regions differing") == "none",
               f"{game.name}: regions {reports[game.name].header.get('regions differing')}")
    done = report_diff(own_reports(host)[0], own_reports(client)[0])
    first = next((line.strip() for line in done.stdout.splitlines() if "gPlayer[1]" in line), None)
    expect(first is not None and first.startswith("players: gPlayer[1] differs"),
           f"desync_report.py diff did not name gPlayer[1]: {done.stdout[-400:]}")
    return f"both reports verified, `{first}`"


def poke_session(args, folder, poke, jump=None, both=None, client_envs=None, clients=1, after=None):
    """A session with sway, a bit of player 2 flipped on the first client at `poke`, into all-range first when `jump`
    says when player 1 presses L (CVar gDebugJumpToAllRange on every game). Waits for lockstep to stop and the level to
    start again (the session survives), or for `done` when `both` turns the check off. after(games) runs before the
    games are stopped. Returns the games, stopped."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    frames = poke + 400
    write_feed(feed, frames + 16, press(sway, {(jump, 0)}, BUTTON_L) if jump is not None else sway)
    config = {"CVars": {"gDebugJumpToAllRange": 1}} if jump is not None else None
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(frames), **(both or {})}
    envs = [{"SF64_COOP_LOCKSTEP_POKE": str(poke), "SF64_COOP_HASH_POKE_PLAYER": "1"}] + [{}] * (clients - 1)
    games = session(args, folder, both=env, config=config, clients=clients, client_envs=client_envs or envs)
    try:
        if both and "SF64_COOP_TEST_NO_DESYNC_CHECK" in both:
            wait_for(list(games), "done", 900, "with the check off")
        else:
            wait_for(list(games), "over", 900, "after the flipped bit")
            wait_for(list(games), "again", SURVIVE_AGAIN_SECONDS, "after the desync: the level did not start again")
        if after is not None:
            after(games)
    finally:
        for game in games:
            game.close()
    return games


def sc_desync(args, folder):
    rails = JOIN_FRAME + 300
    host, client = poke_session(args, folder / "rails", rails)
    on_rails = check_desync(host, client, rails, "rails")
    all_range = JOIN_FRAME + 700
    host, client = poke_session(args, folder / "all-range", all_range, jump=JOIN_FRAME + 100)
    in_all_range = check_desync(host, client, all_range, "all-range")
    return f"rails, poke at {rails}: {on_rails}; all-range, poke at {all_range}: {in_all_range}"


def sc_desync_control(args, folder):
    """Can this test fail? With the check off the hashes still differ, and nobody says so."""
    poke = JOIN_FRAME + 300
    host, client = poke_session(args, folder, poke, both={"SF64_COOP_TEST_NO_DESYNC_CHECK": "1"})
    _, _, ours = host.rows()
    _, _, theirs = client.rows()
    difference = next((i for i in range(min(len(ours), len(theirs))) if ours[i] != theirs[i]), None)
    expect(difference == poke, f"poke at {poke}, first difference at {difference}")
    no_desync([host, client])
    expect(not join_test.said(host.sync(), "over") and not join_test.said(client.sync(), "over"), "the session ended")
    return f"with the check off the hashes differ from frame {poke} on, no report, the session goes on"


def repair_lines(game):
    """The co-op log lines of this game's own log, as text."""
    path = coop_logs(game)[player_of(game)]
    return [line.format() for line in coop_log.read_lines(path, player_of(game))]


def resync_run(args, folder, target=None, wrote="gActors[", extra_env=None, clients=1, poke_on=0, pokes=None,
               profile=None):
    """One session with a bit flipped on a client at JOIN_FRAME + 300 (`target` is SF64_COOP_HASH_POKE_TARGET: the last
    actor's fwork[29] when None), repair on. Every game ends up equal to the host from the barrier on, no level starts
    again, no session ends; the flipped client's log says the value it wrote starts with `wrote`. Returns the line and
    the barrier."""
    folder.mkdir(parents=True, exist_ok=True)
    poke = JOIN_FRAME + 300
    if pokes is not None:
        poke = pokes[-1]  # several: the last one is the one the checks look at
    frames = poke + 600
    feed = folder / "feed.txt"
    write_feed(feed, frames + 16, sway)
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(frames), **(extra_env or {})}
    flipped = {"SF64_COOP_LOCKSTEP_POKE": str(poke)}
    if pokes is not None:
        flipped = {"SF64_COOP_LOCKSTEP_POKE_AT": ",".join(f"1:L1:{frame}" for frame in pokes)}
    if target is not None:
        flipped["SF64_COOP_HASH_POKE_TARGET"] = target
    envs = [{} for _ in range(clients)]
    envs[poke_on] = flipped
    procs = []

    def to_relay(port):
        proc, listen, _ = relay(folder, port, profile)
        procs.append(proc)
        return listen

    games = session(args, folder, both=env, repair=True, clients=clients, client_envs=envs,
                    client_port=to_relay if profile else None)
    try:
        wait_for(list(games), "done", 1200, "after the flipped bit: the repair did not let the level go on")
        survive_no_end(games)
        time.sleep(2)
    finally:
        for game in games:
            game.close()
        for proc in procs:
            proc.terminate()
            proc.wait()
    host = games[0]
    flipper = games[1 + poke_on]
    for game in games:
        lines = repair_lines(game)
        expect(any("The games are in step again" in line for line in lines),
               f"{game.name}: no repair line: {[line for line in lines if 'repair' in line][:3]}")
        expect(len(survive_starts(game)) == 1, f"{game.name}: level starts {survive_starts(game)}")
        expect(not join_test.said(game.sync(), "again"), f"{game.name}: the level started again")
    done = [line for line in repair_lines(flipper) if "repaired at frame" in line]
    expect(len(done) == (len(pokes) if pokes else 1), f"the flipped client repaired {len(done)} times: {done}")
    match = re.search(r"repaired at frame (\d+): (\d+) chunks written \((.*)\)", done[-1])
    expect(match is not None, f"the client's line: {done[0]}")
    barrier = int(match.group(1))
    expect(int(match.group(2)) >= 1 and wrote in match.group(3),
           f"the client wrote {match.group(2)}: {match.group(3)}, want {wrote}")
    if pokes is None:
        expect(poke < barrier <= poke + 2 * DESYNC_SEEN_WITHIN + 60, f"barrier {barrier}, poke {poke}")
    names, _, ours = host.rows()
    equal = 0
    for game in games[1:]:
        _, _, theirs = game.rows()
        n = min(len(ours), len(theirs))
        expect(n > barrier + 100, f"{game.name}: only {n} frames to compare, barrier {barrier}")
        if game is flipper:
            first = next((i for i in range(n) if ours[i] != theirs[i]), None)
            if pokes is None:
                expect(first == poke, f"the hash logs first differ at frame {first}, poke at {poke}")
            else:
                expect(first is not None, "the hash logs never differed: nothing was flipped")
        difference = join_test.first_difference(names, ours[barrier:n], theirs[barrier:n])
        expect(difference is None, f"{game.name}: the hash logs differ again {difference} frames after the barrier "
                                   f"{barrier}")
        equal = n - barrier
    for game in games:
        found = own_reports(game)
        want = len(pokes) if pokes else 1
        if game in (host, flipper):
            expect(len(found) == want, f"{game.name} wrote {len(found)} desync reports, want {want} (the repair still "
                                       "writes its report)")
        else:
            # A game outside the pair waits the grace for its report, and the repair can come first.
            expect(len(found) <= want, f"{game.name} wrote {len(found)} desync reports, want at most {want}")
    return (f"flipped bit at {poke}, repaired at frame {barrier} ({match.group(2)} chunks: {match.group(3)}); the hash "
            f"logs equal on {equal} frames from there, no level start, no end"), barrier


def sc_resync(args, folder):
    """Decision 0016: a bit of an actor flipped on the client. Both games find it, the host's state is written over the
    client's at a barrier frame, and lockstep goes on: no level starts again, no session ends, the hash logs of both are
    equal on every frame from the barrier to the end of the level run, and differ from the flipped bit to the barrier.
    The client's log names what it wrote (a slot of gActors)."""
    return resync_run(args, folder)[0]


def sc_resync_lag(args, folder):
    """Decision 0016 through the chaos relay (--profiles, default good_wifi): the offer and the state cross a lagging
    link, and every game is still before the barrier when the offer comes. At the games' test speed a frame takes a
    fraction of the link's delay, so a profile that lags more than a few ms can take the fallback; `--profiles` says what
    to try."""
    done = [f"{profile}: {resync_run(args, folder / profile, profile=profile)[0]}" for profile in args.profiles.split(",")]
    return "; ".join(done)


def sc_resync_three(args, folder):
    """Decision 0016 with three and four games: the bit flipped on the second client (and, with four, the third): the
    host's state goes to every client, which write what differs (the others nothing), and all are equal from the barrier."""
    three, _ = resync_run(args, folder / "three", clients=2, poke_on=1)
    four, _ = resync_run(args, folder / "four", clients=3, poke_on=2)
    return f"three games: {three}; four games: {four}"


def sc_resync_twice(args, folder):
    """Decision 0016: two desyncs 400 frames apart are both repaired (the last repair is far enough back): two repairs,
    one level start, two reports, equal from the second barrier on."""
    return resync_run(args, folder, pokes=[JOIN_FRAME + 300, JOIN_FRAME + 700])[0]


def resync_fallback(args, folder, pokes, client_env, why, want):
    """A desync the repair does not take: the level starts again (decision 0014) from the host's state. Run 2 is equal on
    both games from its frame 0, the session does not end, and the log says `want` about it. Returns the frames."""
    folder.mkdir(parents=True, exist_ok=True)
    frames = pokes[-1] + 600
    feed = folder / "feed.txt"
    write_feed(feed, frames + 16, sway)
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(SURVIVE_FRAMES)}
    flipped = {"SF64_COOP_LOCKSTEP_POKE_AT": ",".join(f"1:L1:{frame}" for frame in pokes), **client_env}
    games = session(args, folder, both=env, repair=True, client_envs=[flipped])
    try:
        survive_wait(games, "again", 1, SURVIVE_AGAIN_SECONDS + 120, f"after the desync {why}: the level did not start again")
        survive_wait(games, "done", 2, 600, "in the level that started again")
        survive_no_end(games)
        time.sleep(2)
    finally:
        for game in games:
            game.close()
    said = [line for game in games for line in repair_lines(game)]
    expect(any(want in line for line in said), f"no log says `{want}`: "
           f"{[line for line in said if 'repair' in line or 'parted' in line][:6]}")
    for game in games:
        expect(survive_starts(game)[-1][0] == 2 and len(survive_starts(game)) == 2,
               f"{game.name}: level starts {survive_starts(game)}")
    return survive_compare(games, 2, SURVIVE_FRAMES)


def sc_resync_refused(args, folder):
    """Decision 0016, the fallback: a client that cannot write the state it is sent answers with a refusal, and the level
    starts again for both from the host's state, as before the repair existed."""
    frames = resync_fallback(args, folder, [JOIN_FRAME + 300], {"SF64_COOP_TEST_REPAIR_REFUSE": "1"}, "the client refuses",
                             "refused by SF64_COOP_TEST_REPAIR_REFUSE")
    return f"the client refused the state, the level started again and both hash alike on its first {frames} frames"


def sc_resync_pointers(args, folder):
    """Decision 0016, the fallback: the hash clears the object pointers, so a client whose pointers differ after the write
    (SF64_COOP_TEST_REPAIR_PRINT makes its fingerprint of them differ) would pass the hash; the host compares the
    fingerprint and the level starts again."""
    frames = resync_fallback(args, folder, [JOIN_FRAME + 300], {"SF64_COOP_TEST_REPAIR_PRINT": "1"},
                             "the pointers differ", "holds other pointers for its objects after the repair")
    return f"the fingerprint of the object pointers differed, the level started again and both hash alike on {frames} frames"


def sc_resync_near(args, folder):
    """Decision 0016, the limit: a second desync 100 frames after a repair is not repaired (COOP_REPAIR_SPACING): the level
    starts again, from the host's state."""
    frames = resync_fallback(args, folder, [JOIN_FRAME + 300, JOIN_FRAME + 400], {}, "within 300 frames of a repair",
                             "the last repair is too near")
    return f"a desync 100 frames after the repair took the level start, both hash alike on its first {frames} frames"


# What each target of SF64_COOP_HASH_POKE_TARGET is written back as: the chunk the flipped client names.
RESYNC_TARGETS = {"live": "gActors[", "effect": "gEffects[", "item": "gItems[", "boss": "gBosses[", "scenery": "gScenery[",
                  "sprite": "gSprites[", "shot": "gPlayerShots[", "rng": "sRandSeed2", "global": "gGoldRingCount",
                  "perplayer": "gLaserStrength[", "team": "gTeamDamage", "life": "gLifeCount["}


def sc_resync_targets(args, folder):
    """Decision 0016: one session for each kind of value the repair writes (an effect, an item, a boss, a scenery, a
    sprite, a player shot, a random seed, a global, a per-player array, a team array, the lives): a bit of it flipped on
    the client, repaired, equal from the barrier on. The failure of one is named."""
    done = []
    failed = []
    only = os.environ.get("RESYNC_ONLY")  # a developer's shortcut: one kind, as the name says
    for target, wrote in RESYNC_TARGETS.items():
        if only and target not in only.split(","):
            continue
        try:
            line, barrier = resync_run(args, folder / target, target, wrote)
        except Fail as error:
            failed.append(f"{target}: {error}")
            continue
        done.append(f"{target}@{barrier}")
    expect(not failed, "; ".join(failed))
    return f"{len(done)} kinds repaired and equal after it: {', '.join(done)}"


def lockstep_frames(game):
    """The frames this game's hash log holds so far."""
    try:
        return len(game.rows()[2])
    except (OSError, ValueError, IndexError):
        return 0


def resume_run(args, folder, clients=1, frozen=0, freeze_s=33, refuse=False, wait_after=300, timeout_ms=None,
               mute=False):
    """Decision 0016 part A. A session of 1 + `clients` games in a level; client `frozen` stops dead (freeze()) for
    `freeze_s` seconds, which is longer than the transport's time-out of 30 s (the host keeps its slot) and shorter than
    the wait for it, then goes on. It comes back with the session id into the slot it had, and the level goes on where it
    stood: every game's hash log is equal on every frame, to the end, and no level starts again, no session ends and no
    desync is found. With `refuse` the client's game says it cannot go on, with `mute` it never answers the host's
    question: the level starts again for everyone."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, 4 * SHORT_FRAMES, sway)
    envs = [{} for _ in range(clients)]
    if refuse:
        envs[frozen] = {"SF64_COOP_TEST_RESUME_REFUSE": "1"}
    if mute:
        envs[frozen] = {"SF64_COOP_TEST_RESUME_MUTE": "1"}
    refuse = refuse or mute  # either way the level starts again
    both = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(SURVIVE_FRAMES)}
    if timeout_ms is not None:
        both["SF64_COOP_JOIN_TIMEOUT_MS"] = str(timeout_ms)
    games = session(args, folder, both=both, clients=clients, client_envs=envs, resume=True)
    host = games[0]
    gone = games[1 + frozen]
    try:
        wait_for(list(games), "done", 900, "before the freeze")
        at = lockstep_frames(host)
        freeze(gone)
        time.sleep(freeze_s)
        thaw(gone)
        if refuse:
            survive_wait(games, "again", 1, SURVIVE_AGAIN_SECONDS, "after the thaw: the level did not start again")
            survive_wait(games, "done", 2, 600, "in the level that started again")
        else:
            deadline = time.monotonic() + 180
            while any(lockstep_frames(game) < at + wait_after for game in games):
                expect(time.monotonic() < deadline, f"the level did not go on after the thaw: "
                       f"{[lockstep_frames(game) for game in games]} frames of {at + wait_after}")
                for game in games:
                    expect(game.proc.poll() is None, f"{game.name} ended with code {game.proc.returncode}")
                time.sleep(1)
        survive_no_end(games)
        time.sleep(2)
    finally:
        thaw(gone)
        for game in games:
            game.close()
    left = join_test.said(host.report(), "left")
    expect(len(left) == 1 and left[0]["away"] == "1", f"host: the lost player's slot was not kept: {left}")
    back = [v for v in join_test.said(gone.report(), "joined") if v.get("rejoined") == "1"]
    expect(len(back) == 1 and back[0]["player"] == str(1 + frozen), f"the client did not come back in its slot: {back}")
    if refuse:
        for game in games:
            expect(survive_starts(game)[-1][0] == 2 and len(survive_starts(game)) == 2,
                   f"{game.name}: level starts {survive_starts(game)}")
        recover = join_test.said(host.report(), "recover")
        expect(recover and int(recover[0]["reason"]) == SURVIVE_REASONS["lost"], f"host: recover {recover}")
        if mute:
            asked = [line for line in own_lines(gone) if "not answered (SF64_COOP_TEST_RESUME_MUTE)" in line]
            expect(len(asked) == 1, f"the client was asked to go on {len(asked)} times, want once")
            failed = [line for line in repair_lines(host) if f"resume of player {frozen + 2} failed" in line]
            expect(len(failed) == 1 and failed[0].endswith("no answer"), f"host: {failed}")
            waited = resume_ask_ms(host, frozen + 2)
            # The log's stamps are the wall clock, the wait is SDL's ticks: 100 ms of room below, 3 s above for a
            # busy machine.
            expect(RESUME_ANSWER_MS - 100 <= waited <= RESUME_ANSWER_MS + 3000,
                   f"the host waited {waited} ms for the answer, want about {RESUME_ANSWER_MS}")
        return survive_compare(games, 2, SURVIVE_FRAMES)
    resumed = [v for v in join_test.said(host.report(), "resume")]
    expect(len(resumed) == 1 and resumed[0]["player"] == str(1 + frozen), f"the host did not resume player {frozen + 2}: {resumed}")
    for game in games:
        expect(len(survive_starts(game)) == 1, f"{game.name}: level starts {survive_starts(game)}")
        expect(not join_test.said(game.sync(), "again"), f"{game.name}: the level started again")
        expect(not join_test.said(game.report(), "recover"), f"{game.name} was told to start again")
    no_desync(games)
    host_names, _, ours = host.rows()
    equal = None
    for game in games[1:]:
        _, _, theirs = game.rows()
        n = min(len(ours), len(theirs)) - 2
        expect(n >= at + wait_after - 5, f"{game.name}: only {n} frames to compare, the freeze was at {at}")
        difference = join_test.first_difference(host_names, ours[:n], theirs[:n])
        expect(difference is None, f"{game.name} and the host differ at {difference}")
        equal = n if equal is None else min(equal, n)
    return equal


def sc_resume(args, folder):
    """Decision 0016 part A: a client stops dead for 33 s (past the transport's time-out of 30 s), comes back with the
    session id into the slot it had, and the level goes on where it stood: equal on every frame, no level start."""
    frames = resume_run(args, folder)
    return f"the client was gone for 33 s and came back into the level where it stood; equal on {frames} frames, no level start"


def sc_resume_early(args, folder):
    """Decision 0016 part A with a transport time-out of 4 s, as a real connection has 5 s: the host sees the loss before the
    lockstep's 10 s without input, so the stall check meets a player who is away, and leaves it to the wait for it. The
    client is gone for 14 s, past that check, and comes back into the level."""
    frames = resume_run(args, folder, freeze_s=14, timeout_ms=4000)
    return f"a transport time-out of 4 s, the client gone for 14 s and back; equal on {frames} frames, no level start"


def sc_resume_gone(args, folder):
    """Decision 0016 part A, the wait that ends: three games, the second client is gone for longer than the host waits
    (10 s for the stall check and 30 s after it). The host and the first client start the level again without it, saying
    it did not come back (RECOVER reason 4), and are equal on its first frames."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, 4 * SHORT_FRAMES, sway)
    games = session(args, folder, both={"SF64_COOP_LOCKSTEP_FEED": str(feed),
                                        "SF64_COOP_LOCKSTEP_END": str(SURVIVE_FRAMES)}, clients=2, resume=True)
    host, kept, gone = games
    try:
        wait_for(list(games), "done", 900, "before the freeze")
        freeze(gone)
        wait_for([host, kept], "over", 60, "after the freeze: the host did not stop lockstep")
        survive_wait([host, kept], "again", 1, SURVIVE_AGAIN_SECONDS + 60, "the level did not start again without the player")
        survive_wait([host, kept], "done", 2, 600, "in the level that started again")
        survive_no_end([host, kept])
    finally:
        thaw(gone)
        for game in games:
            game.close()
    recover = join_test.said(host.report(), "recover")
    expect(recover and int(recover[0]["reason"]) == SURVIVE_REASONS["gone"], f"host: recover {recover}")
    said = [line for _, _, line in host.report() if line.startswith("recover")]
    expect("did not come back" in said[0], f"host: {said[0]}")
    for game in (host, kept):
        expect(len(survive_starts(game)) == 2 and survive_starts(game)[1][1] == "Fox,Falco,-,-",
               f"{game.name}: level starts {survive_starts(game)}")
    frames = survive_compare([host, kept], 2, SURVIVE_FRAMES)
    return f"the second client was gone for good: the level started again for the two who stayed, equal on {frames} frames"


def sc_resume_three(args, folder):
    """Decision 0016 part A with three games: the second client stops dead for 33 s; the host and the first client stand
    still meanwhile, and all three go on equal on every frame."""
    frames = resume_run(args, folder, clients=2, frozen=1)
    return f"three games, player 3 gone for 33 s and back; equal on {frames} frames, no level start"


def sc_resume_refused(args, folder):
    """Decision 0016 part A, the fallback: the client's game says it cannot go on (SF64_COOP_TEST_RESUME_REFUSE), and the
    level starts again for both from the host's state."""
    frames = resume_run(args, folder, refuse=True)
    return f"the client refused to go on, the level started again and both hash alike on {frames} frames"


RESUME_ANSWER_MS = 5000  # COOP_SYNC_RESUME_MS, src/port/coop/sync/lockstep_game.h


def own_lines(game):
    """The lines of a game's own co-op log as text, of every session of logs in its folder in order: a client that came
    back after a lost connection writes a second one (repair_lines() reads the one a game that stayed has)."""
    lines = []
    for _, files in sorted(coop_log.log_files(game.run).items()):
        path = files.get(player_of(game))
        if path is not None:
            lines += [line.format() for line in coop_log.read_lines(path, player_of(game))]
    return lines


def resume_ask_ms(host, player):
    """How long the host waited for a returned player's answer: from its co-op log's `asked whether its game can go on`
    to `resume of player N failed`, in ms by the log's time stamps."""
    path = coop_logs(host)[player_of(host)]
    asked = failed = None
    for line in coop_log.read_lines(path, player_of(host)):
        text = line.format()
        if f"player {player} came back: asked whether its game can go on" in text:
            asked = line.time
        elif f"resume of player {player} failed" in text and asked is not None and failed is None:
            failed = line.time
    expect(asked is not None and failed is not None, f"the host's log holds no question and failure for player {player}")
    return round((failed - asked).total_seconds() * 1000)


def sc_resume_silent(args, folder):
    """Decision 0016 part A, the fallback nobody had run (#262): the client comes back into its slot, but the host's
    question whether its game can go on is never answered (SF64_COOP_TEST_RESUME_MUTE). The host waits
    COOP_SYNC_RESUME_MS, 5 s, says so, and the level starts again for both from the host's state."""
    frames = resume_run(args, folder, freeze_s=14, timeout_ms=4000, mute=True)
    return (f"the client came back and never answered the host's question; after 5 s without an answer the level "
            f"started again and both hash alike on {frames} frames")


if IS_WINDOWS:
    import ctypes
    from ctypes import wintypes

    _kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    _kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    _kernel32.OpenProcess.restype = wintypes.HANDLE
    _kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
    _kernel32.CloseHandle.restype = wintypes.BOOL
    _kernel32.CreateToolhelp32Snapshot.argtypes = [wintypes.DWORD, wintypes.DWORD]
    _kernel32.CreateToolhelp32Snapshot.restype = wintypes.HANDLE
    _kernel32.OpenThread.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
    _kernel32.OpenThread.restype = wintypes.HANDLE
    _kernel32.SuspendThread.argtypes = [wintypes.HANDLE]
    _kernel32.SuspendThread.restype = wintypes.DWORD
    _kernel32.ResumeThread.argtypes = [wintypes.HANDLE]
    _kernel32.ResumeThread.restype = wintypes.DWORD

    class THREADENTRY32(ctypes.Structure):
        _fields_ = [("dwSize", wintypes.DWORD), ("cntUsage", wintypes.DWORD), ("th32ThreadID", wintypes.DWORD),
                    ("th32OwnerProcessID", wintypes.DWORD), ("tpBasePri", wintypes.LONG),
                    ("tpDeltaPri", wintypes.LONG), ("dwFlags", wintypes.DWORD)]

    _kernel32.Thread32First.argtypes = [wintypes.HANDLE, ctypes.POINTER(THREADENTRY32)]
    _kernel32.Thread32First.restype = wintypes.BOOL
    _kernel32.Thread32Next.argtypes = [wintypes.HANDLE, ctypes.POINTER(THREADENTRY32)]
    _kernel32.Thread32Next.restype = wintypes.BOOL
    _ntdll = ctypes.WinDLL("ntdll")
    _ntdll.NtSuspendProcess.argtypes = [wintypes.HANDLE]
    _ntdll.NtSuspendProcess.restype = wintypes.LONG
    _ntdll.NtResumeProcess.argtypes = [wintypes.HANDLE]
    _ntdll.NtResumeProcess.restype = wintypes.LONG
    PROCESS_SUSPEND_RESUME = 0x0800
    THREAD_SUSPEND_RESUME = 0x0002
    TH32CS_SNAPTHREAD = 0x00000004
    INVALID_HANDLE_VALUE = wintypes.HANDLE(-1).value


def freeze(game):
    """Stops the game's process dead, as a PC that hangs does: SIGSTOP on Linux; NtSuspendProcess on every thread on
    Windows, which has no SIGSTOP (as wait_bar_test.py does)."""
    if IS_WINDOWS:
        handle = _kernel32.OpenProcess(PROCESS_SUSPEND_RESUME, False, game.proc.pid)
        if not handle:
            raise OSError(ctypes.get_last_error(), f"OpenProcess({game.proc.pid})")
        try:
            status = _ntdll.NtSuspendProcess(handle)
            if status != 0:
                raise OSError(f"NtSuspendProcess({game.proc.pid}): status {status:#x}")
        finally:
            _kernel32.CloseHandle(handle)
    else:
        os.kill(game.proc.pid, signal.SIGSTOP)


def thaw(game):
    """Lets the game's process go on: SIGCONT on Linux, NtResumeProcess on Windows, for a game freeze() stopped and a
    game that stopped itself (wait_stopped) alike. Nothing for a game that has ended."""
    if game.proc.poll() is not None:
        return
    if IS_WINDOWS:
        handle = _kernel32.OpenProcess(PROCESS_SUSPEND_RESUME, False, game.proc.pid)
        if not handle:
            return  # the game ended as it was thawed
        try:
            _ntdll.NtResumeProcess(handle)
        finally:
            _kernel32.CloseHandle(handle)
    else:
        os.kill(game.proc.pid, signal.SIGCONT)


def stopped_dead(pid):
    """True when the process is stopped dead: state T in /proc/<pid>/stat on Linux; on Windows, when every thread of
    the process is suspended (each thread's count read with SuspendThread and put back with ResumeThread)."""
    if IS_WINDOWS:
        snapshot = _kernel32.CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0)
        if snapshot == INVALID_HANDLE_VALUE:
            return False
        threads = []
        try:
            entry = THREADENTRY32()
            entry.dwSize = ctypes.sizeof(THREADENTRY32)
            more = _kernel32.Thread32First(snapshot, ctypes.byref(entry))
            while more:
                if entry.th32OwnerProcessID == pid:
                    threads.append(entry.th32ThreadID)
                more = _kernel32.Thread32Next(snapshot, ctypes.byref(entry))
        finally:
            _kernel32.CloseHandle(snapshot)
        if not threads:
            return False
        for tid in threads:
            handle = _kernel32.OpenThread(THREAD_SUSPEND_RESUME, False, tid)
            if not handle:
                return False  # the thread ended between the snapshot and now
            try:
                count = _kernel32.SuspendThread(handle)
                _kernel32.ResumeThread(handle)
            finally:
                _kernel32.CloseHandle(handle)
            if count == 0 or count == 0xFFFFFFFF:
                return False
        return True
    try:
        stat = Path(f"/proc/{pid}/stat").read_text(encoding="utf-8", errors="replace")
        return stat.rsplit(")", 1)[1].split()[0] == "T"
    except (OSError, IndexError):
        return False


def wait_stopped(game, seconds, what):
    """Until a game has stopped itself (CoopTestSwitches_FreezeNow): stopped_dead(game.proc.pid)."""
    deadline = time.monotonic() + seconds
    while True:
        expect(game.proc.poll() is None, f"{game.name} ended with code {game.proc.returncode} {what}")
        if stopped_dead(game.proc.pid):
            return
        expect(time.monotonic() < deadline, f"{game.name} did not stop after {seconds} s {what}")
        time.sleep(0.2)


def resume_place(args, folder, place, what):
    """Decision 0016 part A away from a level's flight (#262). Pilots fly Corneria to the map and into the next level;
    at `place` (lockstep_driver.h, SF64_COOP_LOCKSTEP_FREEZE_AT) the client stops dead for 14 s, with a transport time-out
    of 4 s as `resume_early` has. It comes back into its slot and the session goes on where it stood: no level starts
    again, the `route` lines are equal on both games at Corneria, the map and the next level, and the hash and lockstep
    logs are equal on every frame up to SURVIVE_GAPS_TAIL frames into that level."""
    expect(IS_LINUX, "needs SIGSTOP")
    folder.mkdir(parents=True, exist_ok=True)
    # No SF64_COOP_LOCKSTEP_CAMPAIGN_CHEATS, which `survive_gaps_route` has: it turns gInvincible on in the level after
    # Corneria, on every game on the same frame, and a game that comes back is then refused: the host compares the
    # settings the returning game holds now with its own of the moment it began to host (seen in the first run of
    # `resume_level`, "Setting "Invincible" (gInvincible): host 0, joining player 1"). The pilots need no cheat for
    # Corneria and the first frames of the next level.
    env = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt", "SF64_COOP_LOCKSTEP_END": "900000",
           "SF64_COOP_LOCKSTEP_ROUTE": "1", "SF64_COOP_JOIN_TIMEOUT_MS": "4000"}
    games = session(args, folder, both=env, replay_frames=SURVIVE_GAPS_REPLAY, resume=True,
                    client_envs=[{"SF64_COOP_LOCKSTEP_FREEZE_AT": f"1:{place}"}])
    host, client = games

    def next_level_flown():
        after = [r for r in survive_gaps_routes(host, 1) if r["place"] == "L2"]
        return bool(after) and all(survive_gaps_run_frames(game, 1) >= int(after[0]["frame"]) + SURVIVE_GAPS_TAIL
                                   for game in games)

    try:
        wait_stopped(client, args.level_seconds, f"at {place} ({what})")
        at = lockstep_frames(host)
        time.sleep(14)
        os.kill(client.proc.pid, signal.SIGCONT)
        survive_gaps_watch(games, next_level_flown, args.level_seconds, f"after the thaw at {place}", again_max=0)
        survive_no_end(games)
        time.sleep(2)
    finally:
        os.kill(client.proc.pid, signal.SIGCONT)
        for game in games:
            game.close()
    froze = join_test.said(client.sync(), "freeze_at")
    expect(len(froze) == 1 and froze[0]["place"] == place.split(":")[0], f"the client did not stop at {place}: {froze}")
    left = join_test.said(host.report(), "left")
    expect(len(left) == 1 and left[0]["away"] == "1", f"host: the lost player's slot was not kept: {left}")
    back = [v for v in join_test.said(client.report(), "joined") if v.get("rejoined") == "1"]
    expect(len(back) == 1 and back[0]["player"] == "1", f"the client did not come back in its slot: {back}")
    resumed = join_test.said(host.report(), "resume")
    expect(len(resumed) == 1 and resumed[0]["player"] == "1", f"the host did not resume player 2: {resumed}")
    for game in games:
        expect(len(survive_starts(game)) == 1, f"{game.name}: level starts {survive_starts(game)}")
        expect(not join_test.said(game.sync(), "again"), f"{game.name}: the level started again")
        expect(not join_test.said(game.report(), "recover"), f"{game.name} was told to start again")
    no_desync(games)
    routes = survive_gaps_same_routes(games, 1, ["L1", "M1", "L2"])
    frames = survive_gaps_compare(games, 1)
    expect(frames >= int(routes[2]["frame"]) + SURVIVE_GAPS_TAIL - 5,
           f"only {frames} frames to compare, the next level began at {routes[2]['frame']}")
    return froze[0], at, routes, frames


def sc_resume_map(args, folder):
    """Decision 0016 part A, a loss while the map is up (#262, not tried by #267): the client stops dead
    SURVIVE_GAPS_ON_MAP frames into the map after Corneria and comes back 14 s later. The map goes on where it stood, and
    both games enter the next level together."""
    froze, at, routes, frames = resume_place(args, folder, f"M1:{SURVIVE_GAPS_ON_MAP}", "the map after Corneria")
    expect(int(froze["state"]) == MAP, f"the client did not stop on the map: {froze}")
    return (f"the client stopped dead {SURVIVE_GAPS_ON_MAP} frames into the map (frame {froze['frame']}; the host stood "
            f"at {at}) for 14 s and came back into its slot; the map went on, both entered level {routes[2]['level']} at "
            f"frame {routes[2]['frame']}; equal on {frames} frames, the route lines equal at all 3 places, no level start")


def sc_resume_level(args, folder):
    """Decision 0016 part A, a loss as the level changes (#262, not tried by #267): the client stops dead on the second
    frame of the level after the map, for 14 s, and comes back into that level."""
    froze, at, routes, frames = resume_place(args, folder, "L2:2", "the second frame of the level after the map")
    expect(froze["level"] == routes[2]["level"] and froze["level"] != "0", f"the client did not stop in the next level: {froze}")
    return (f"the client stopped dead on frame 2 of level {froze['level']} (frame {froze['frame']}; the host stood at "
            f"{at}) for 14 s and came back into its slot; equal on {frames} frames, the route lines equal at all 3 "
            f"places, no level start")


def resume_repair_run(args, folder, freeze_s, host_held_s=0.0):
    """One session of `resume_repair`: the client stops dead at the host's repair offer for `freeze_s` seconds. With
    `host_held_s` the host is stopped just before the client is thawed and thawed that much later, so the client's way
    back has no answer for that long. Returns (frames of run 2 compared, the host's own log lines, the client's)."""
    folder.mkdir(parents=True, exist_ok=True)
    poke = JOIN_FRAME + 300
    feed = folder / "feed.txt"
    write_feed(feed, poke + 616, sway)
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(SURVIVE_FRAMES),
           "SF64_COOP_JOIN_TIMEOUT_MS": "4000"}
    flipped = {"SF64_COOP_LOCKSTEP_POKE": str(poke), "SF64_COOP_TEST_REPAIR_FREEZE": "1"}
    games = session(args, folder, both=env, repair=True, resume=True, client_envs=[flipped])
    host, client = games
    try:
        wait_stopped(client, 900, "at the repair offer")
        time.sleep(freeze_s)
        if host_held_s:
            freeze(host)
        thaw(client)
        if host_held_s:
            time.sleep(host_held_s)
            thaw(host)
        survive_wait(games, "again", 1, SURVIVE_AGAIN_SECONDS + 120, "after the thaw: the level did not start again")
        survive_wait(games, "done", 2, 600, "in the level that started again")
        survive_no_end(games)
        time.sleep(2)
    finally:
        thaw(client)
        thaw(host)
        for game in games:
            game.close()
    ours, theirs = own_lines(host), own_lines(client)
    offered = [line for line in ours if "Syncing them again at frame" in line]
    expect(len(offered) == 1, f"host: {len(offered)} repair offers, want 1")
    expect(any("stopped dead at the repair offer" in line for line in theirs),
           "the client's log does not say it stopped at the offer")
    expect(not any("The games are in step again" in line for line in ours + theirs),
           "a repair was completed although the client was gone")
    left = join_test.said(host.report(), "left")
    expect(len(left) == 1 and left[0]["away"] == "1", f"host: the lost player's slot was not kept: {left}")
    back = [v for v in join_test.said(client.report(), "joined") if v.get("rejoined") == "1"]
    expect(len(back) == 1 and back[0]["player"] == "1", f"the client did not come back in its slot: {back}")
    for game in games:
        expect(survive_starts(game) == [(1, "Fox,Falco,-,-"), (2, "Fox,Falco,-,-")],
               f"{game.name}: level starts {survive_starts(game)}")
    return survive_compare(games, 2, SURVIVE_FRAMES), ours, theirs


def sc_resume_repair(args, folder):
    """Decisions 0016 A and B together, read but never run (#262): a player is lost while a repair is under way. A bit is
    flipped on the client; when the host's repair offer arrives the client stops dead (SF64_COOP_TEST_REPAIR_FREEZE),
    with a transport time-out of 4 s, so the host keeps its slot and stands before the barrier frame, which it cannot
    reach without the client's input. Three sessions (RESUME_REPAIR_ONLY=back,late,raced runs some):
    `back`: gone for 14 s. The client comes back while its repair is still open, so its game says it cannot go on where
    it stands (CoopRepair_Busy), and the level starts again.
    `late`: gone for 24 s, past the repair's own limit before the barrier (twice COOP_REPAIR_MS, 20 s) and inside the
    30 s the host waits for a lost player: the repair gives up first, and the level starts again once the client is
    back.
    `raced`: the client is thawed after 15 s while the host is held (freeze()) from just before that until 21.5 s after
    the offer. The thawed client hears nothing, takes the link for lost 4 s later and is on its way back, with no answer
    from the held host, when its own repair gives up at 20 s. That must be a wait for the host's level start: before the
    fix of #262 the client's session ended there, and the host waited its 30 s for nobody. (`late` took that order by
    itself in about one run of four: a thawed client hears of the loss from the host within a few ms, and its repair's
    limit is due at the same moment.)
    In all three no repair is completed, both games take level start 2 from the host's state and hash alike on its first
    frames, and no session ends."""
    only = os.environ.get("RESUME_REPAIR_ONLY")  # a developer's shortcut, as RESYNC_ONLY
    said = [f"bit flipped at {JOIN_FRAME + 300}, the client stopped dead at the host's repair offer."]
    if not only or "back" in only.split(","):
        frames, ours, theirs = resume_repair_run(args, folder / "back", 14)
        failed = [line for line in ours if "resume of player 2 failed" in line]
        expect(len(failed) == 1 and failed[0].endswith("it says so"), f"back: the host's resume lines: {failed}")
        said_no = [line for line in theirs if "host asks to go on" in line]
        expect(len(said_no) == 1 and said_no[0].endswith(": no"), f"back: the client's answer: {said_no}")
        said.append(f"Gone 14 s: back with its repair still open, its game refused to go on, the level started again, "
                    f"equal on {frames} frames.")
    if not only or "late" in only.split(","):
        frames, ours, theirs = resume_repair_run(args, folder / "late", 24)
        gave_up = [line for line in ours if "repair failed" in line]
        expect(len(gave_up) == 1, f"late: the host's repair did not give up by its own limit: "
               f"{[line.split(' ', 5)[-1][:120] for line in ours if 'repair' in line or 'recover' in line]}")
        way_back, own_end, _ = resume_repair_order(theirs)
        order = ("the client was on its way back when its own repair gave up" if own_end is None or way_back < own_end
                 else "the client's own repair gave up before it was on its way back")
        # At no frame limit the host, alone in the 4 s between its repair's give-up and the client's return, often runs
        # out of lives and stands on the map: the way into run 2 that parted it at level frame 10 before #375.
        came = "the map" if any("game state map -> play" in line for line in ours) else "the level"
        said.append(f"Gone 24 s: the host's repair gave up first (`{gave_up[0].split('repair failed: ', 1)[-1][:90]}`), "
                    f"the level started again once the client was back ({order}; the host came from {came}), equal on "
                    f"{frames} frames.")
    if not only or "raced" in only.split(","):
        frames, ours, theirs = resume_repair_run(args, folder / "raced", 15, host_held_s=6.5)
        way_back, own_end, welcome = resume_repair_order(theirs)
        expect(own_end is not None and way_back < own_end < welcome,
               f"raced: the client's repair did not give up between the start of its way back and the host's answer "
               f"(lines {way_back}, {own_end}, {welcome} of its log): the session did not get the order it is for")
        expect(any("recover (reason 3)" in line for line in theirs[own_end:welcome]),
               "raced: the client on its way back did not take its own recovery")
        said.append(f"Thawed after 15 s with the host held until 21.5 s: the client took the link for lost, was on its "
                    f"way back without an answer when its own repair gave up, waited, and the level started again once "
                    f"the host had it back, equal on {frames} frames.")
    return " ".join(said) + " No repair completed, no session end"


def resume_repair_order(lines):
    """Where a returning client's own co-op log has the start of its way back, its own repair's give-up (None if the
    repair ended otherwise) and the host's answer, as line numbers."""
    way_back = next((i for i, line in enumerate(lines) if "coming back to a session" in line), None)
    own_end = next((i for i, line in enumerate(lines) if "repair failed" in line), None)
    welcome = next((i for i, line in enumerate(lines) if "came back as player 2" in line), None)
    expect(way_back is not None and welcome is not None, "the client's log does not show that it came back")
    return way_back, own_end, welcome


def sc_desync_three(args, folder):
    """The second client flips the bit: the host and it name players 1 and 3, the first client hears it from the host."""
    poke = JOIN_FRAME + 300
    envs = [{}, {"SF64_COOP_LOCKSTEP_POKE": str(poke), "SF64_COOP_HASH_POKE_PLAYER": "1"}]
    host, a, b = poke_session(args, folder, poke, client_envs=envs, clients=2)
    own = int(join_test.said(b.report(), "joined")[0]["player"])  # whoever joined first is player 1
    found = check_desync(host, b, poke, "rails", pair=(1, own + 1), clients=[a])
    return (f"three games, poke on player {own + 1}'s at {poke}: {found}; player {4 - own}'s report says no region "
            f"differs from the host's")


def sc_handover(args, folder):
    """#189: before the connection goes, each game hands its report and the rest of its log to the other. After a desync
    both folders hold both reports, byte for byte the sender's; the diff tool reads the two of one folder as it reads
    the originals; each folder's copy of the other player's log runs on up to its `session closed`; the handover ends
    because it is done, not because its time is up; and the session still ends, with both games playing on. A desync
    alone ends no session any more (the level starts again), so the client leaves the level that started again
    (SF64_COOP_JOIN_LEAVE_FILE): the report of the desync is what crosses then."""
    poke = JOIN_FRAME + 300

    def leave(games):
        (games[1].run / "leave").write_text("", encoding="utf-8")
        survive_wait(games, "over", 2, 120, "after the client left the level that started again")
        wait_for(list(games), "alive", 120, "after the session ended: a game hangs")

    envs = [{"SF64_COOP_LOCKSTEP_POKE": str(poke), "SF64_COOP_HASH_POKE_PLAYER": "1",
             "SF64_COOP_JOIN_LEAVE_FILE": "leave"}]
    host, client = poke_session(args, folder, poke, client_envs=envs, after=leave)
    found = check_desync(host, client, poke, "rails", ended_later=True)
    games = (host, client)
    names = {game: own_reports(game)[0].name for game in games}
    for game in games:
        held = reports_by_player(game)
        expect(set(held) == {1, 2}, f"{game.name}'s folder holds the reports of players {sorted(held)}, want 1 and 2")
        for other in games:
            path = game.run / names[other]
            expect(path.exists(), f"{game.name}'s folder lacks {names[other]}")
            expect(path.read_bytes() == (other.run / names[other]).read_bytes(),
                   f"{game.name}'s {names[other]} is not byte for byte {other.name}'s")
        leftovers = sorted(game.run.glob("*.part"))
        expect(not leftovers, f"{game.name} left {leftovers[0].name if leftovers else ''}")
    originals = report_diff(host.run / names[host], client.run / names[client]).stdout
    for game in games:
        here = report_diff(game.run / names[host], game.run / names[client]).stdout
        expect(here == originals, f"desync_report.py diff in {game.name}'s folder says {here[-300:]}, "
                                  f"on the originals {originals[-300:]}")
    first = next((line.strip() for line in originals.splitlines() if "differs" in line), "?")
    lines = 0
    took = []
    for own_game, other_game in ((host, client), (client, host)):
        player = player_of(own_game)
        own = [line.format() for line in coop_log.read_lines(coop_logs(own_game)[player], player)]
        got = [line.format() for line in coop_log.read_lines(coop_logs(other_game)[player], player)]
        closed = next((i for i, line in enumerate(own) if line.endswith(" session session closed")), None)
        expect(closed is not None, f"player {player}'s own log never says `session closed`")
        expect(got and got[0] in own, f"{other_game.name}'s copy of player {player}'s log starts with a line player "
                                      f"{player} never wrote: {got[:1]}")
        tail = own[own.index(got[0]):closed + 1]
        missing = [line for line in tail if line not in got]
        expect(got[:len(tail)] == tail, f"{other_game.name}'s copy of player {player}'s log stops {len(missing)} lines "
                                        f"short of `session closed`, first missing: {missing[:1]}")
        lines += len(tail)
        done = [re.search(r"handover: done in (\d+) ms", line) for line in own[closed:]]
        done = [int(match.group(1)) for match in done if match]
        expect(done, f"player {player}'s log does not say the handover was done: "
                     f"{[line for line in own if 'handover' in line][-3:]}")
        took.append(done[0])
    return (f"{found}; both folders hold both reports, byte for byte, and the diff in one folder reads as on the "
            f"originals ({first}); each copy of the other's log runs to `session closed`, {lines} lines; the "
            f"handover took {took[0]} and {took[1]} ms; both games play on")


# The line a game writes when the lockstep starts (decision 0011, #186): the N64 sine of 0x406a927f is bf000000 on every
# platform, the value a Windows host needed where glibc gave beffffff, and the game's own arctangent of 0.5 is 3eed6338
# (both from the Python port in math_test.py).
MATH_LINE = ("the N64's sine, cosine and arctangent are on for this session "
             "(sin of 0x406a927f = 0xbf000000, atan of 0x3f000000 = 0x3eed6338)")


def expect_math_line(game, player):
    """The game's own co-op log says the session's sine is on."""
    text = coop_logs(game)[player].read_text(encoding="utf-8", errors="replace")
    expect(MATH_LINE in text, f"{game.name}'s log of player {player} never says `{MATH_LINE}`")


def coop_logs(game):
    """{player: path} of the one session of co-op logs in a game's folder."""
    found = coop_log.log_files(game.run)
    expect(len(found) == 1, f"{game.name} holds {len(found)} sessions of co-op logs, want 1")
    return next(iter(found.values()))


def check_private(game, files):
    """Nothing personal in any log file: no home folder, no user name, no address; the home folder shows as ~."""
    home = str(Path.home())
    user = getpass.getuser()
    for player, path in sorted(files.items()):
        text = path.read_text(encoding="utf-8", errors="replace")
        expect(home not in text, f"{game.name}'s log of player {player} holds the home folder")
        expect(re.search(rf"(?<![\w]){re.escape(user)}(?![\w])", text) is None,
               f"{game.name}'s log of player {player} holds the user name")
        expect(re.search(r"(?<![\w.])\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}(?![\w.])", text) is None,
               f"{game.name}'s log of player {player} holds an IP address")
        expect("~/" in text or "~\\" in text, f"{game.name}'s log of player {player} never shows the home folder as ~")


# What a co-op log holds after a run of so many lockstep frames, whatever the speed (#316). Some lines come on the
# game's clock, not on its frames: the transport's counters every 5 s (LOG_NET_MS, session.c), every player's state
# every second (STATE_LINE_MS, log_game.c), the lockstep's summary every 10 s and a frame held 200 ms or more
# (lockstep_game.c). At no frame limit a Release game plays SHORT_FRAMES in about 2 s and its log has no `net` line;
# at a limit of 8 it has more `state` lines. So the count and the categories go by the lines that come on frames, and
# a line on the clock is wanted only where the log's own clock says one was due.
LOG_CLOCK_CATEGORIES = ("net", "state")
LOG_CLOCK_LOCKSTEP = re.compile(r"frames held for \d+ ms so far|^frame \d+ held \d+ ms for player")
LOG_CHECKED_FRAMES = 300  # a desync line `frame N: M frames compared with a peer` every 300 frames (desync_game.c)
LOG_NET_SECONDS = 5  # LOG_NET_MS: from a peer's join on, a `net` line at least this often
LOG_STATE_SECONDS = 1  # STATE_LINE_MS: in a level, a `state` line at least this often
# The lines on frames up to frame SHORT_FRAMES in either player's own log (#316, Release at no limit): log opened,
# hosting or joining, the other game's build, the roster twice, level start, save and the sine (the host's game state
# init -> title, the client's request for its character), title -> play, desync check on, lockstep started, the desync
# lines of frames 300 to 2700 and the three player lines of frame 1674. The floor was 40 lines of any kind before, which
# a run at a limit of 8 reached with the clock's lines and one at no limit did not (31).
LOG_FRAME_LINES = 25


def on_clock(line):
    """A co-op log line written on the game's clock, not on its frames (see LOG_CLOCK_CATEGORIES)."""
    return line.category in LOG_CLOCK_CATEGORIES or (line.category == "lockstep"
                                                     and LOG_CLOCK_LOCKSTEP.search(line.text) is not None)


def check_log_frames(lines, player, frames):
    """What player's own log must hold after a run of `frames` lockstep frames, at any speed (#316). Returns the number
    of its lines that come on frames, up to `frames`."""
    framed = [line for line in lines if not on_clock(line) and (line.frame is None or line.frame <= frames)]
    expect(len(framed) >= LOG_FRAME_LINES, f"player {player}'s own log has only {len(framed)} lines that come on "
                                           f"frames up to frame {frames}, want {LOG_FRAME_LINES}")
    checked = {int(match.group(1)) for match in (re.match(r"frame (\d+): \d+ frames compared with a peer", line.text)
                                                 for line in lines if line.category == "desync") if match}
    due = [frame for frame in range(LOG_CHECKED_FRAMES, frames, LOG_CHECKED_FRAMES) if frame not in checked]
    expect(not due, f"player {player}'s log lacks the desync line of frame {due[:3]}")
    want = {"session", "lockstep", "desync", "game", "player", "log"}
    categories = {line.category for line in framed}
    expect(want <= categories, f"player {player}'s log lacks {sorted(want - categories)}")
    # The clock's lines, where the log's own times say one was due.
    last = lines[-1].time
    joined = next((line.time for line in lines if line.category == "session"
                   and re.search(r"\bjoined\b", line.text)), None)
    started = next((line.time for line in lines if line.text.startswith("lockstep started")), None)
    for category, since, seconds in (("net", joined, LOG_NET_SECONDS), ("state", started, LOG_STATE_SECONDS)):
        if since is not None and (last - since).total_seconds() >= seconds + 1:
            expect(any(line.category == category for line in lines),
                   f"player {player}'s log has no `{category}` line in {(last - since).total_seconds():.1f} s")
    return len(framed)


def sc_log(args, folder):
    """Every folder holds every player's log, the received copy is the sender's own, the hash stays equal with the
    streaming on, and the merge tool orders them."""
    host, client = run_short(args, folder)
    frames = compare(host, client, SHORT_FRAMES)
    files = {game: coop_logs(game) for game in (host, client)}
    for game in (host, client):
        expect(set(files[game]) == {1, 2},
               f"{game.name} holds logs of players {sorted(files[game], key=lambda p: p or 0)}, want 1 and 2")
        check_private(game, files[game])
    received = 0
    framed = []
    for own_game, other_game, player in ((host, client, 1), (client, host, 2)):
        own_lines = coop_log.read_lines(files[own_game][player], player)
        own = [line.format() for line in own_lines]
        got = [line.format() for line in coop_log.read_lines(files[other_game][player], player)]
        framed.append(check_log_frames(own_lines, player, SHORT_FRAMES))
        missing = [line for line in got if line not in own]
        expect(not missing, f"{other_game.name} holds a line of player {player} that player never wrote: "
                            f"{missing[0] if missing else ''}")
        expect(got == [line for line in own if line in set(got)], f"player {player}'s lines arrived out of order")
        expect(len(got) >= 0.8 * len(own), f"{other_game.name} got {len(got)} of player {player}'s {len(own)} lines")
        texts = "\n".join(own)
        # The session's sine (decision 0011, #186) is on before the level.
        for phrase in ("lockstep started at frame 0", "level start: level 0", "desync check on", "log closed",
                       MATH_LINE):
            expect(phrase in texts, f"player {player}'s log never says `{phrase}`")
        # A test game is told to quit, so its last lines may still be queued; none may have been lost to a full queue.
        closed = [line for line in own if "log closed" in line][-1]
        expect("0 lines dropped for full queues" in closed, f"player {player}'s log: {closed}")
        received += len(got)
    session, merged = coop_log.merge([host.run, client.run])
    expect({line.player for line in merged} == {1, 2}, "the merge lacks a player")
    times = [line.time for line in merged]
    expect(times == sorted(times), "the merged timeline is out of order")
    done = subprocess.run([sys.executable, "-I", str(ROOT / "tools" / "coop" / "coop_log.py"), "merge", str(host.run),
                           str(client.run), "--category", "session,desync"], capture_output=True, text=True)
    expect(done.returncode == 0 and "level start" in done.stdout, f"coop_log.py merge failed: {done.stdout[-300:]}")
    return (f"same hash on {frames} frames with streaming on; both folders hold both logs, {received} lines received, "
            f"{len(merged)} in the merged timeline of session {session}; {framed[0]} and {framed[1]} lines on frames "
            f"up to frame {SHORT_FRAMES}; nothing personal in them")


NAMES_TYPED_258 = ("Captain Fox", "sam.ok!")  # what the host and the client type
NAMES_HELD_258 = "CAPTAIN,SAM.OK!,-,-"  # what every game holds after the session cleaned them (session.h)


def tag_rows_258(path):
    """(frame, {player: name}) of every line of a view trace that has `tags` (src/port/coop/test/view_trace.h)."""
    rows = []
    for line in Path(path).read_text(encoding="utf-8", errors="replace").splitlines():
        fields = dict(kv.split("=", 1) for kv in line.split() if "=" in kv)
        if "tags" not in fields or "frame" not in fields:
            continue
        tags = {} if fields["tags"] == "-" else {
            int(g.split(":", 1)[0]): g.split(":", 1)[1].replace("_", " ") for g in fields["tags"].split(",")}
        rows.append((int(fields["frame"]), tags))
    return rows


def sc_player_names(args, folder):
    """#257, #258: see the list at the top."""
    view = {"SF64_COOP_VIEW_TRACE": "view-trace.txt"}
    host, client = run_short(args, folder, host_env={"SF64_COOP_JOIN_NAME": NAMES_TYPED_258[0]},
                             client_env={"SF64_COOP_JOIN_NAME": NAMES_TYPED_258[1]}, both=view)
    frames = compare(host, client, SHORT_FRAMES)
    no_desync([host, client])
    marks = {}
    for game, own, other, want in ((host, 0, 1, "SAM.OK!"), (client, 1, 0, "CAPTAIN")):
        said = join_test.said(game.report(), "names")
        expect(said and said[-1]["names"] == NAMES_HELD_258, f"{game.name} holds the names {said[-1] if said else None}")
        start = int(join_test.said(game.report(), "level_start")[0]["frame"])
        expect(any(int(s["frame"]) <= start and s["names"] == NAMES_HELD_258 for s in said),
               f"{game.name} did not hold both names by the level start at frame {start}: {said}")
        rows = tag_rows_258(game.run / "view-trace.txt")
        marked = [tags[other] for _, tags in rows if other in tags]
        wrong = sorted({mark for mark in marked if mark != want})
        own_marks = sum(1 for _, tags in rows if own in tags)
        expect(marked and not wrong and own_marks == 0,
               f"{game.name}: player {other} marked on {len(marked)} of {len(rows)} frames, other marks {wrong}, its own "
               f"player on {own_marks}")
        marks[game.name] = f"{want} on {len(marked)} of {len(rows)} frames"
    return (f"both hold {NAMES_HELD_258}; host marks {marks['host']}, client marks {marks['client0']}; same hash on "
            f"{frames} frames")


NAMES_FOUR_332 = ("CAPTAIN", "WINGMAN8", "SAM", "PEPPYOLD")  # each game's name; 8 letters is the most a name holds
NAMES_FOUR_FRAMES_332 = 1500  # lockstep frames of Fortuna: the four ships first bunch at about level frame 270 (#332)
LEVEL_FORTUNA = 14
SCREEN_332 = (0.0, 0.0, 320.0, 240.0)  # the N64's screen, the one the trace's boxes are on


def area_332(a, b):
    """The area two boxes (left, top, right, bottom) share."""
    return max(min(a[2], b[2]) - max(a[0], b[0]), 0.0) * max(min(a[3], b[3]) - max(a[1], b[1]), 0.0)


def name_boxes_332(path, on_screen_only=True):
    """name_box_rows_332 of the view trace in the file `path`."""
    return name_box_rows_332(Path(path).read_text(encoding="utf-8", errors="replace"), on_screen_only)


def name_box_rows_332(text, on_screen_only=True):
    """(frame, {player: (name box, bar box, lift, order)}) of every line of a view trace with `tagbox`
    (src/port/coop/test/view_trace.c), only the names that are on the screen (all that were drawn with
    on_screen_only False). The lift is how far the name was moved up so as not to cover another, in pixels of that
    screen, 0 when the trace has none. The order (#342) is (the place of the player's bar, the place of its name)
    among what the frame drew of them, the first drawn being 0, or None when the trace has none: of two things on one
    spot the later one is on top."""
    rows = []
    for line in text.splitlines():
        fields = dict(kv.split("=", 1) for kv in line.split() if "=" in kv)
        if "tagbox" not in fields or "frame" not in fields:
            continue
        boxes = {}
        for item in ([] if fields["tagbox"] == "-" else fields["tagbox"].split(",")):
            player, values = item.split(":", 1)
            v = [float(x) for x in values.split("/")]
            name, bar, lift = tuple(v[0:4]), tuple(v[4:8]), (v[8] if len(v) > 8 else 0.0)
            order = (int(v[9]), int(v[10])) if len(v) > 10 else None
            if not on_screen_only or area_332(name, SCREEN_332) > 0:
                boxes[int(player)] = (name, bar, lift, order)
        rows.append((int(fields["frame"]), boxes))
    return rows


def bars_on_names_342(boxes):
    """#342: the (bar's player, name's player) pairs of one frame whose bar lies on the name's box, wherever each was
    drawn. `boxes` is one row of name_boxes_332 read with on_screen_only False; only names on the screen count, bars
    everywhere."""
    return [(p, q) for q, (name, _, _, _) in sorted(boxes.items()) if area_332(name, SCREEN_332) > 0
            for p, (_, bar, _, _) in sorted(boxes.items()) if area_332(name, bar) > 0]


def bars_over_names_342(boxes):
    """#342: of bars_on_names_342 those drawn after the name, which cover it: the later of two things on one spot is
    on top. Needs the order of every box (the trace of a build with #342)."""
    return [(p, q) for p, q in bars_on_names_342(boxes) if boxes[p][3][0] > boxes[q][3][1]]


NAMES_SAFE_TOP_332 = 56.0  # #7: the tag layout keeps boxes below the top HUD band (view.c, COOP_VIEW_TAG_TOP)
NAMES_RADAR_332 = (244.0, 150.0, 320.0, 216.0)  # #7: and off the radar rectangle (view.c, COOP_VIEW_TAG_RADAR)


def bars_on_bars_7(boxes):
    """#7: the (a, b) pairs of one frame whose bars cover each other on the screen; boxes are the tag boxes off the
    screen, and a tag wholly off the screen is left there as upstream draws it."""
    ids = [p for p in sorted(boxes) if area_332(boxes[p][1], SCREEN_332) > 0]
    return [(a, b) for n, a in enumerate(ids) for b in ids[n + 1:] if area_332(boxes[a][1], boxes[b][1]) > 0]


def cut_by_screen_7(boxes):
    """#7: the boxes of one frame that cross an edge of the screen: a box either stays wholly off the screen or lies
    wholly inside it (the trace's boxes are (left, top, right, bottom))."""
    cut = []
    for p, (name, bar, _, _) in sorted(boxes.items()):
        for what, box in (("name", name), ("bar", bar)):
            if area_332(box, SCREEN_332) > 0 and (box[0] < -0.5 or box[1] < -0.5 or box[2] > SCREEN_332[2] + 0.5
                                                   or box[3] > SCREEN_332[3] + 0.5):
                cut.append((p, what, tuple(round(v, 1) for v in box)))
    return cut


def on_hud_7(boxes):
    """#7: the boxes of one frame that touch the top HUD band or the radar rectangle."""
    band = (0.0, 0.0, SCREEN_332[2], NAMES_SAFE_TOP_332)
    hits = []
    for p, (name, bar, _, _) in sorted(boxes.items()):
        for what, box in (("name", name), ("bar", bar)):
            if area_332(box, band) > 0 or area_332(box, NAMES_RADAR_332) > 0:
                hits.append((p, what, tuple(round(v, 1) for v in box)))
    return hits


def sc_names_four(args, folder):
    """#332: see the list at the top."""
    env = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_LOCKSTEP_END": str(NAMES_FOUR_FRAMES_332),
           "SF64_COOP_VIEW_TRACE": "view-trace.txt"}
    games = session(args, folder, host_env={"SF64_COOP_JOIN_LEVEL": str(LEVEL_FORTUNA),
                                            "SF64_COOP_JOIN_NAME": NAMES_FOUR_332[0]},
                    both=env, config={"CVars": {"gInvincible": 1}}, clients=3,
                    client_envs=[{"SF64_COOP_JOIN_NAME": name} for name in NAMES_FOUR_332[1:]],
                    replay_frames=NAMES_FOUR_FRAMES_332 + 20000)
    try:
        wait_for(list(games), "done", 900, "with four players in Fortuna")
    finally:
        for game in games:
            game.close()
    host, *clients = games
    frames = min(compare(host, client) for client in clients)
    found, covered, hidden = [], [], []
    over_bars, cut, hud = [], [], []
    lifted_total = lying_total = 0
    for game in games:
        rows = name_boxes_332(game.run / "view-trace.txt")
        expect(rows, f"{game.name}: the view trace has no tagbox (a build before #332)")
        # #342 and #7: every box of the frame, to see where each bar lies on a name or bar and which was drawn later
        every = name_boxes_332(game.run / "view-trace.txt", on_screen_only=False)
        expect(all(box[3] is not None for _, boxes in every for box in boxes.values()),
               f"{game.name}: the view trace has no draw order in its tagbox (a build before #342)")
        lying = 0
        for frame, boxes in every:
            lying += bool(bars_on_names_342(boxes))
            hidden += [f"{game.name} frame {frame} bar {p} drawn after name {q}" for p, q in bars_over_names_342(boxes)]
            over_bars += [f"{game.name} frame {frame} bars {a} and {b}" for a, b in bars_on_bars_7(boxes)]
            cut += [f"{game.name} frame {frame} player {p} {what} {box}" for p, what, box in cut_by_screen_7(boxes)]
            hud += [f"{game.name} frame {frame} player {p} {what} {box}" for p, what, box in on_hud_7(boxes)]
        lying_total += lying
        together = lifted = 0
        for frame, boxes in rows:
            ids = sorted(boxes)
            together += len(ids) >= 2
            pairs = [(a, b) for n, a in enumerate(ids) for b in ids[n + 1:]]
            if any(area_332(boxes[a][0], boxes[b][0]) > 0 for a, b in pairs):
                covered.append(f"{game.name} frame {frame} " + " ".join(
                    f"{p}:{'/'.join(f'{v:.0f}' for v in boxes[p][0])}" for p in ids))
            # where each name would have been without its lift
            down = {p: (b[0][0], b[0][1] + b[2], b[0][2], b[0][3] + b[2]) for p, b in boxes.items()}
            lifted += any(area_332(down[a], down[b]) > 0 for a, b in pairs)
        lifted_total += lifted
        found.append(f"{game.name} {len(rows)} frames, two or more names on screen on {together}, moved apart on "
                     f"{lifted}, a bar on a name on {lying}")
    expect(not covered, f"two names cover each other on {len(covered)} frames, first {covered[:3]}; " + "; ".join(found))
    expect(lifted_total > 0, "no two names ever stood in each other's way, so the run tested nothing: " +
           "; ".join(found))
    expect(not over_bars, f"two bars cover each other ({len(over_bars)} times), first {over_bars[:3]}; " + "; ".join(found))
    expect(not cut, f"a box crosses a screen edge ({len(cut)} times), first {cut[:3]}; " + "; ".join(found))
    expect(not hud, f"a box lies on the HUD or radar ({len(hud)} times), first {hud[:3]}; " + "; ".join(found))
    # #342 and #7: a bar never lies on a name; the layout keeps every tag off the others, so this is also no draw order
    # needed to hide a bar under a name.
    expect(not hidden, f"a bar covers a name ({len(hidden)} times), first {hidden[:3]}; " + "; ".join(found))
    expect(lying_total == 0, f"a bar lies on a name on {lying_total} frames: the tag layout must keep them apart; " +
           "; ".join(found))
    return (f"same hash on {frames} frames in the four games; no name or bar covers another, none on a name, bar, "
            f"screen edge, HUD or radar; " + "; ".join(found))


# ---- The session survives (#189 and its sibling): a desync or a lost player starts the level again ----

SURVIVE_FRAMES = 600  # frames of the level after a restart that have to hash alike: the intro, from frame 0 on
SURVIVE_AGAIN_SECONDS = 120  # a level that starts again does so within a second or two; a build without it never
SURVIVE_REASONS = {"lost": 1, "left": 2, "desync": 3, "gone": 4}  # CoopRecoverReason, src/port/coop/session/session.h


def survive_run_rows(game, run):
    """(names, rows) of a game's hash log from the first frame of its lockstep run `run` on (1 is the first level start
    of the session), without their frame numbers: the join driver says `level_running` once per level start."""
    names, rows = hash_check.read_log(game.run / "state-hash.txt")
    running = join_test.said(game.report(), "level_running")
    expect(len(running) >= run, f"{game.name} got to the level {len(running)} times, want {run}")
    first = int(running[run - 1]["frame"])
    return names, [r[1:] for r in rows if r[0] >= first]


def survive_run_log(game, run):
    """The lines of a game's lockstep log that belong to run `run`."""
    lines = game.sync_log.read_text(encoding="utf-8").splitlines()
    marks = [i for i, line in enumerate(lines) if line.startswith("# run ")]
    starts = [0] + [i + 1 for i in marks]
    ends = marks + [len(lines)]
    expect(len(starts) >= run, f"{game.name}'s lockstep log holds {len(starts)} runs, want {run}")
    return lines[starts[run - 1]:ends[run - 1]]


def survive_wait(games, word, count, seconds, what):
    """Until every game's lockstep report says `word` at least `count` times."""
    deadline = time.monotonic() + seconds
    while True:
        pending = [game for game in games if len(join_test.said(game.sync(), word)) < count]
        if not pending:
            return
        for game in pending:
            expect(game.proc.poll() is None, f"{game.name} ended with code {game.proc.returncode} before `{word}` {what}")
        expect(time.monotonic() < deadline,
               f"no `{word}` number {count} from {', '.join(g.name for g in pending)} after {seconds} s {what}")
        time.sleep(0.5)


def survive_compare(games, run, frames):
    """The games' hash logs and lockstep logs of run `run` are equal on `frames` frames from its frame 0. Returns the
    number of frames compared."""
    names, ours = survive_run_rows(games[0], run)
    logs = survive_run_log(games[0], run)
    for other in games[1:]:
        _, theirs = survive_run_rows(other, run)
        n = min(len(ours), len(theirs))
        expect(n >= frames, f"run {run}: only {n} frames of {games[0].name} and {other.name} to compare, want {frames}")
        difference = join_test.first_difference(names, ours[:frames], theirs[:frames])
        expect(difference is None, f"run {run}: the hash logs of {games[0].name} and {other.name} differ at {difference}")
        theirs_log = survive_run_log(other, run)
        m = min(len(logs), len(theirs_log), frames)
        for i in range(m):
            expect(logs[i] == theirs_log[i], f"run {run}: the lockstep logs differ at frame {i}: {logs[i]} against "
                                             f"{theirs_log[i]}")
    return frames


def survive_starts(game):
    """The level starts a game took, as (run, roster) from its join report."""
    return [(int(v["run"]), v["roster"]) for v in join_test.said(game.report(), "level_start")]


def survive_no_end(games):
    for game in games:
        ended = [line for _, _, line in game.report() if line.startswith("ended")]
        expect(not ended, f"{game.name}'s session ended: {ended[-1] if ended else ''}")
        expect(game.proc.poll() is None, f"{game.name} is gone")


def survive_first_difference(games, poke):
    """#189: every game of the pair wrote the same `first difference` line into its own co-op log, each folder holds
    it in its copy of the other player's log too, each report ends with it, and it starts as the line of
    desync_report.py diff on the two report files does. Returns the line."""
    needle = f"first difference at frame {poke}, players 1 and 2: "
    lines = {}
    for game in games:
        player = player_of(game)
        logs = coop_logs(game)
        for holder, path in sorted(logs.items()):
            found = [line.format() for line in coop_log.read_lines(path, holder) if needle in line.format()]
            expect(len(found) == 1, f"{game.name}'s copy of player {holder}'s log says `{needle}` {len(found)} times")
            lines[(game.name, holder)] = found[0].split(needle, 1)[1]
            category = [line.category for line in coop_log.read_lines(path, holder) if needle in line.format()]
            expect(category == ["desync"], f"{game.name}: the line is in category {category}")
        report = own_reports(game)
        expect(len(report) == 1, f"{game.name} wrote {len(report)} desync reports")
        tail = report[0].read_text(encoding="utf-8", errors="replace").splitlines()[-1]
        expect(tail == f"# {needle}{lines[(game.name, player)]}", f"{game.name}'s report ends with `{tail[:200]}`")
    expect(len(set(lines.values())) == 1, f"the games wrote different lines: {sorted(set(lines.values()))}")
    line = next(iter(lines.values()))
    done = report_diff(own_reports(games[0])[0], own_reports(games[1])[0])
    tool = next((text.strip() for text in done.stdout.splitlines() if " differs in " in text), "")
    head = line.split("; word at", 1)[0]
    expect(tool.startswith(head), f"the game says `{head}`, desync_report.py diff says `{tool}`")
    return line


def sc_survive_desync(args, folder):
    """A bit of player 2 flipped on the client: both games find the desync, and the session does not end. Both stop
    lockstep, the host sends its save and the level start again (run 2), both enter the level from it, and the level
    is equal on both from its frame 0. Both co-op logs name the first differing field (#189)."""
    folder.mkdir(parents=True, exist_ok=True)
    poke = JOIN_FRAME + 300
    feed = folder / "feed.txt"
    write_feed(feed, poke + 16, sway)
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(SURVIVE_FRAMES)}
    games = session(args, folder, both=env,
                    client_envs=[{"SF64_COOP_LOCKSTEP_POKE": str(poke), "SF64_COOP_HASH_POKE_PLAYER": "1"}])
    try:
        survive_wait(games, "over", 1, 900, "after the flipped bit")
        survive_wait(games, "again", 1, SURVIVE_AGAIN_SECONDS, "after the desync: the level did not start again")
        survive_wait(games, "done", 2, 600, "in the level that started again")
        survive_no_end(games)
        time.sleep(2)  # the co-op log's stream: the last lines to the other folder
    finally:
        for game in games:
            game.close()
    host, client = games
    for game in games:
        over = join_test.said(game.sync(), "over")
        expect(poke <= int(over[0]["frame"]) <= poke + DESYNC_SEEN_WITHIN,
               f"{game.name}: lockstep stopped at frame {over[0]['frame']}, poke at {poke}")
        parted = [line for _, _, line in game.report() if line.startswith("parted")]
        expect(parted and f"out of step at frame {poke} of Corneria (rails)" in parted[0]
               and "report for the developers is in" in parted[0], f"{game.name}: {parted[:1]}")
        recover = join_test.said(game.report(), "recover")
        expect(recover and all(int(v["reason"]) == SURVIVE_REASONS["desync"] for v in recover),
               f"{game.name}: recover {recover}")
        said = [line for _, _, line in game.report() if line.startswith("recover")]
        expect("The games parted. Starting the level again together." in said[0], f"{game.name}: {said[0]}")
        expect(survive_starts(game) == [(1, "Fox,Falco,-,-"), (2, "Fox,Falco,-,-")],
               f"{game.name}: level starts {survive_starts(game)}")
        expect(len(own_reports(game)) == 1, f"{game.name} wrote {len(own_reports(game))} desync reports, want the one "
                                            "of the flipped bit and none in the level that started again")
    # No checkpoint was reached, so the level starts again from its start (a checkpoint: survive_checkpoint).
    for game in games:
        second = survive_level_values(game, 2)
        expect(not any(second[SURVIVE_CHECKPOINT_FLAG:]), f"{game.name}: level start 2 carries a checkpoint: "
                                                  f"{second[SURVIVE_CHECKPOINT_FLAG:]}")
        again = survive_run_state(game, 2)
        expect(again["load"] == 0 and again["saved_load"] == 0 and again["path"] == 0 and again["allrange"] == 0,
               f"{game.name}: run 2 did not begin at the level's start: {again}")
    expect(not join_test.said(host.report(), "restart_at_checkpoint"), "the host took a checkpoint it never reached")
    line = survive_first_difference(games, poke)
    frames = survive_compare(games, 2, SURVIVE_FRAMES)
    return (f"poke at {poke}: both games stopped lockstep, took level start 2 from the level's start and hash alike on its first {frames} "
            f"frames; no session ended; both logs say `{line}`, as desync_report.py diff does")


def sc_survive_three(args, folder):
    """Three games, and one client leaves the level on purpose (SF64_COOP_JOIN_LEAVE_FILE, the menu's Leave with its
    handover). The session does not end for the other two: the host answers the one who goes, tells the one who stays,
    and starts the level again for the two of them, without the player who left; the level is equal on both from its
    frame 0. The one who left plays on alone."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, 3 * SHORT_FRAMES, sway)
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(SURVIVE_FRAMES)}
    games = session(args, folder, both=env, clients=2, client_envs=[{}, {"SF64_COOP_JOIN_LEAVE_FILE": "leave"}])
    host, stays, goes = games
    try:
        wait_for(list(games), "done", 900, "before the player left")
        (goes.run / "leave").write_text("", encoding="utf-8")
        survive_wait([host, stays], "again", 1, SURVIVE_AGAIN_SECONDS, "after the player left: the level did not start again")
        survive_wait([host, stays], "done", 2, 600, "in the level that started again")
        survive_no_end([host, stays])
        wait_for([goes], "alive", 120, "after leaving: the game hangs")
    finally:
        for game in games:
            game.close()
    gone = player_of(goes)
    # The two clients join in either order, so who is player 2 and who player 3 comes from the first level start.
    roster = survive_starts(host)[0][1].split(",")
    expect(sorted(roster) == ["-", "Falco", "Fox", "Slippy"], f"the first level start's roster is {roster}")
    kept = list(roster)
    kept[gone - 1] = "-"
    for game in (host, stays):
        expect(survive_starts(game) == [(1, ",".join(roster)), (2, ",".join(kept))],
               f"{game.name}: level starts {survive_starts(game)}, want the second without player {gone}")
        recover = [line for _, _, line in game.report() if line.startswith("recover")]
        expect(recover and f"Player {gone} left. Starting the level again together." in recover[0],
               f"{game.name}: {recover}")
    expect(len(survive_starts(goes)) == 1, f"{goes.name} took {len(survive_starts(goes))} level starts")
    expect(not join_test.said(goes.sync(), "again"), f"{goes.name}: the level started again for the one who left")
    frames = survive_compare([host, stays], 2, SURVIVE_FRAMES)
    no_desync(games)
    return (f"player {gone} left a level of three: the host and player {player_of(stays)} took level start 2 without "
            f"it and hash alike on its first {frames} frames; the one who left plays on alone")



# The level start value that says the level starts at a checkpoint: CHECKPOINT_FLAG in level_start.c, the value
# COOP_LEVEL_START_VALUES (187, level_start.h) less CHECKPOINT_VALUES (10) less 1. The checkpoint's slot follows it.
SURVIVE_CHECKPOINT_FLAG = 176
SURVIVE_ITEM_CHECKPOINT = 3  # SF64_COOP_LOCKSTEP_ITEM kind: the ring a rails level saves its checkpoint at
SURVIVE_FORTUNA = 14  # LEVEL_FORTUNA: its checkpoint is Star Wolf's arrival (src/overlays/ovl_i4/fox_fo.c:300)


def survive_level_values(game, run):
    """The values of the level start of `run` in a game's join report, as numbers."""
    starts = join_test.said(game.report(), "level_start")
    expect(len(starts) >= run, f"{game.name} took {len(starts)} level starts, want {run}")
    return [int(v) for v in starts[run - 1]["values"].split(",")]


def survive_run_state(game, run):
    """The lockstep driver's `run_state` line of `run`: where that run's level began."""
    states = [v for v in join_test.said(game.sync(), "run_state") if v["run"] == str(run)]
    expect(len(states) == 1, f"{game.name} has {len(states)} run_state lines of run {run}")
    return {key: int(value) for key, value in states[0].items()}


def survive_checkpoint_run(args, folder, both, host_env=None, after=300):
    """A session that reaches a checkpoint in its level; `after` frames later a bit of player 2 is flipped on the
    client. Returns (games stopped, the frame of the checkpoint, the frame of the flipped bit)."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    write_feed(feed, 6000, sway)
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(SURVIVE_FRAMES), **both}
    games = session(args, folder, both=env, host_env=host_env,
                    client_envs=[{"SF64_COOP_LOCKSTEP_POKE_AFTER": str(after), "SF64_COOP_HASH_POKE_PLAYER": "1"}])
    try:
        survive_wait(games, "over", 1, 900, "after the flipped bit behind the checkpoint")
        survive_wait(games, "again", 1, SURVIVE_AGAIN_SECONDS, "after the desync: the level did not start again")
        survive_wait(games, "done", 2, 600, "in the level that started again")
        survive_no_end(games)
        time.sleep(2)
    finally:
        for game in games:
            game.close()
    reached = [join_test.said(game.sync(), "checkpoint") for game in games]
    expect(all(reached), "a game never reached a checkpoint")
    expect(reached[0][0] == reached[1][0], f"the games reached different checkpoints: {reached[0][0]}, {reached[1][0]}")
    at = int(reached[0][0]["frame"])
    return games, reached[0][0], at + after


def survive_check_checkpoint(games, checkpoint, poke, level, mode, saved_hits=True):
    """After a desync behind a checkpoint both games took a level start that begins at the host's checkpoint, began
    there, and are equal from the first frame of that run on. Returns a line. saved_hits: the level's setup takes its
    hits from the checkpoint's gSavedHitCount; Andross takes them from D_ctx_80177CA4 instead
    (src/engine/fox_play.c:4710, saved at the brain's arrival, src/overlays/ovl_i6/fox_andross.c:1120), and then the
    run only has to begin with the same hits on every game."""
    host, client = games
    for game in games:
        over = int(join_test.said(game.sync(), "over")[0]["frame"])
        expect(poke <= over <= poke + DESYNC_SEEN_WITHIN, f"{game.name}: lockstep stopped at {over}, poke at {poke}")
        expect([run for run, _ in survive_starts(game)] == [1, 2], f"{game.name}: level starts {survive_starts(game)}")
        first, second = survive_level_values(game, 1), survive_level_values(game, 2)
        expect(first[SURVIVE_CHECKPOINT_FLAG] == 0 and not any(first[SURVIVE_CHECKPOINT_FLAG:]),
               f"{game.name}: the first level start carries a checkpoint: {first[SURVIVE_CHECKPOINT_FLAG:]}")
        expect(second[SURVIVE_CHECKPOINT_FLAG] == 1, f"{game.name}: the second level start does not begin at the checkpoint: "
                                             f"{second[SURVIVE_CHECKPOINT_FLAG:]}")
        expect(second[SURVIVE_CHECKPOINT_FLAG + 1] == int(checkpoint["load"]) and
               second[SURVIVE_CHECKPOINT_FLAG + 4] == int(checkpoint["allrange"]) and
               second[SURVIVE_CHECKPOINT_FLAG + 2] == int(checkpoint["hits"]),
               f"{game.name}: the level start's checkpoint {second[SURVIVE_CHECKPOINT_FLAG:]} is not the one reached, "
               f"{checkpoint}")
        began, again = survive_run_state(game, 1), survive_run_state(game, 2)
        # A level's start: no checkpoint, and the path at 0 or behind it (Macbeth's tank begins at -770).
        expect(began["load"] == 0 and began["saved_load"] == 0 and began["path"] <= 0 and began["allrange"] == 0,
               f"{game.name}: the first run did not begin at the level's start: {began}")
        expect(again["level"] == level and again["mode"] == mode, f"{game.name}: run 2 is in {again}")
        expect(again["saved_load"] == int(checkpoint["load"]) and again["allrange"] == int(checkpoint["allrange"]),
               f"{game.name}: run 2 does not hold the checkpoint: {again}, want {checkpoint}")
        if int(checkpoint["load"]) != 0:
            # On rails the level's setup puts the players at the saved path progress (src/engine/fox_play.c:4734), and
            # five frames in they are a little past it.
            expect(again["load"] >= int(checkpoint["load"]) and
                   0 <= again["path"] - int(checkpoint["path"]) < 400,
                   f"{game.name}: run 2 did not begin at the checkpoint's place: {again}, want {checkpoint}")
        expect(not saved_hits or again["hits"] == int(checkpoint["hits"]),
               f"{game.name}: run 2 began with {again['hits']} hits, the checkpoint held {checkpoint['hits']}")
        expect(again["lives"] == began["lives"], f"{game.name}: the restart cost a life: {again['lives']}")
    expect(join_test.said(host.report(), "restart_at_checkpoint"), "the host did not take its checkpoint")
    expect(survive_run_state(host, 2) == survive_run_state(client, 2),
           f"the games began run 2 apart: {survive_run_state(host, 2)}, {survive_run_state(client, 2)}")
    frames = survive_compare(games, 2, SURVIVE_FRAMES)
    line = survive_first_difference(games, poke)
    again = survive_run_state(host, 2)
    return (f"checkpoint at frame {checkpoint['frame']} (object index {checkpoint['load']}, path {checkpoint['path']}, "
            f"all-range {checkpoint['allrange']}, {checkpoint['hits']} hits), poke at {poke}: both games took level "
            f"start 2 at the checkpoint, began there (object index {again['load']}, path {again['path']}, all-range "
            f"{again['allrange']}) and hash alike on its first {frames} frames; `{line}`")


def sc_survive_checkpoint(args, folder):
    """A desync after a checkpoint, on rails: the level starts again at the checkpoint (the owner's rule of
    2026-11-11). A checkpoint ring is put in front of player 2 on Corneria's rails (the lockstep driver's item), the
    game's own code saves the checkpoint when player 2 flies through it, and 300 frames later a bit is flipped on the
    client. Both games then take a level start that carries the host's checkpoint, begin the level there as the game
    does after a death, without a life taken, and are equal from that run's frame 0 on."""
    ring = JOIN_FRAME + 200
    games, checkpoint, poke = survive_checkpoint_run(
        args, folder, {"SF64_COOP_LOCKSTEP_ITEM": f"{ring}:1:{SURVIVE_ITEM_CHECKPOINT}"})
    # The driver holds the ring back until the level has loaded 40 objects: the game's own restart reads that many back.
    expect(ring <= int(checkpoint["frame"]) and int(checkpoint["load"]) > 40,
           f"the ring from frame {ring} on gave no rails checkpoint: {checkpoint}")
    return survive_check_checkpoint(games, checkpoint, poke, 0, 0)


def sc_survive_checkpoint_allrange(args, folder):
    """The same in an all-range level, with the game's own checkpoint: on Fortuna it is Star Wolf's arrival
    (gAllRangeCheckpoint, src/overlays/ovl_i4/fox_fo.c:300). 300 frames later a bit is flipped on the client; the
    level starts again with Star Wolf there, on both games alike."""
    games, checkpoint, poke = survive_checkpoint_run(args, folder, {}, host_env={"SF64_COOP_JOIN_LEVEL": str(SURVIVE_FORTUNA)})
    expect(int(checkpoint["allrange"]) == 1 and int(checkpoint["load"]) == 0,
           f"Fortuna's checkpoint is not the all-range one: {checkpoint}")
    return survive_check_checkpoint(games, checkpoint, poke, SURVIVE_FORTUNA, 1)


SURVIVE_MISSION_NUMBER = 89  # the level start value that holds gMissionNumber (level_start.c: 87 values, then the
SURVIVE_TOTAL_HITS = 88      # level's hits, gTotalHits, gMissionNumber)


def sc_survive_next_level(args, folder):
    """A desync in the level after the map: the restart point is the level the host's game entered by itself. Pilots
    fly Corneria to its end and through the map into the next level, and 200 frames into it a bit is flipped on the
    client. The host had kept that level's start when its game went into it (`entering` in its join report), so both
    games take a level start for that level, with the mission number and the total hits the campaign had built, and
    are equal from its frame 0 on. Corneria is not flown again."""
    folder.mkdir(parents=True, exist_ok=True)
    env = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt",
           "SF64_COOP_LOCKSTEP_END": str(SURVIVE_FRAMES)}
    games = session(args, folder, both=env, client_envs=[{"SF64_COOP_LOCKSTEP_POKE_IN_LEVEL": "2:200",
                                                          "SF64_COOP_HASH_POKE_PLAYER": "1"}])
    host, client = games
    try:
        survive_wait(games, "over", 1, args.level_seconds, "after the flipped bit in the level after the map")
        survive_wait(games, "again", 1, SURVIVE_AGAIN_SECONDS, "after the desync: the level did not start again")
        survive_wait(games, "done", 2, 600, "in the level that started again")
        survive_no_end(games)
        time.sleep(2)
    finally:
        for game in games:
            game.close()
    poked = join_test.said(client.sync(), "poke_in_level")
    expect(len(poked) == 1 and poked[0]["level"] != "0", f"the bit was not flipped in the level after the map: {poked}")
    poke, level = int(poked[0]["frame"]), int(poked[0]["level"])
    entering = join_test.said(host.report(), "entering")
    expect(entering and int(entering[-1]["level"]) == level, f"the host kept no restart point for level {level}: "
                                                              f"{entering}")
    for game in games:
        over = int(join_test.said(game.sync(), "over")[0]["frame"])
        expect(poke <= over <= poke + DESYNC_SEEN_WITHIN, f"{game.name}: lockstep stopped at {over}, poke at {poke}")
        starts = join_test.said(game.report(), "level_start")
        expect([(v["run"], v["level"]) for v in starts] == [("1", "0"), ("2", str(level))],
               f"{game.name}: level starts {[(v['run'], v['level']) for v in starts]}, want Corneria and then level "
               f"{level}")
        first, second = survive_level_values(game, 1), survive_level_values(game, 2)
        expect(first[SURVIVE_MISSION_NUMBER] == 0 and second[SURVIVE_MISSION_NUMBER] == 1,
               f"{game.name}: the mission number is {first[SURVIVE_MISSION_NUMBER]} in level start 1 and "
               f"{second[SURVIVE_MISSION_NUMBER]} in level start 2, want 0 and 1")
        expect(second[SURVIVE_TOTAL_HITS] > 0, f"{game.name}: level start 2 carries no hits of Corneria")
        expect(not any(second[SURVIVE_CHECKPOINT_FLAG:]), f"{game.name}: level start 2 carries a checkpoint")
        again = survive_run_state(game, 2)
        expect(again["level"] == level and again["load"] == 0 and again["path"] == 0 and again["hits"] == 0,
               f"{game.name}: run 2 did not begin at the start of level {level}: {again}")
    expect(survive_level_values(host, 2) == survive_level_values(client, 2), "the games took different level starts")
    frames = survive_compare(games, 2, SURVIVE_FRAMES)
    line = survive_first_difference(games, poke)
    total = survive_level_values(host, 2)[SURVIVE_TOTAL_HITS]
    return (f"Corneria to the map and into level {level}; poke at frame {poke}, 200 frames into it: both games took "
            f"level start 2 for level {level} with mission number 1 and {total} total hits, began at its start and "
            f"hash alike on its first {frames} frames; `{line}`")


# ---- #272, #280: Macbeth's bomb fire, state-16 beams, turret shots and car blast hit every tank (lane macbeth-bombs) ----
#
# src/port/coop/test/mabomb_probe.h places a hazard where one tank will be, while every other tank is at least 250
# across the track (850 from a blast's car), and logs whom the hazard's own update hit: a bomb of the train's end, a
# beam of its state 16 (#272), a shot of a train car's turret, the same shot at a tank in a barrel roll, and the blast
# of train car 7 (#280). Each kind runs for each tank in turn, W8_MABOMB_ROUNDS times. Upstream all four tests look at
# player 0 only (Macbeth_MaBombDrop_Update, Macbeth_Effect380_Update, Macbeth_Effect378_Update and
# Macbeth_MaTrainCar7_Update in src/overlays/ovl_i5/fox_ma.c), so on a build without the fixes a hazard on player 1
# hits nobody, while the cases on player 0 hit it on every build: they show the probe reaches its target.
W8_MABOMB_FRAMES = 4500  # level frames: the tanks part from JOIN_FRAME on (sway), 20 cases fit well after that
W8_MABOMB_CASES = ("bomb", "beam", "shot", "roll", "blast")  # sMaBombCases in src/port/coop/test/mabomb_probe.c
W8_MABOMB_WORDS = {"bomb": "under a bomb's fire", "beam": "in a beam", "shot": "by a turret's shot",
                   "roll": "(its roll deflects the shot)", "blast": "in a car's blast"}
W8_MABOMB_DEFLECTS = ("roll",)  # cases whose target is not hit: the shot is deflected
# MABOMB_ROUNDS there. Not 3: without a pilot the tanks stop about 2700 frames in (z about -33800) and are seldom 250
# apart there, so the last cases of a third round did not start on a build where a hit moves player 1 (26 of 30 ran).
W8_MABOMB_ROUNDS = 2
W8_MABOMB_UPDATE = re.compile(r"mabomb t=\d+ frame=\d+ case=\w+ target=\d+ at=(\S+) state=-?\d+ p=(\S+)")
W8_MABOMB_PROBE = "mabomb.txt"  # in each game's run folder
W8_MABOMB_MORE = 2500  # level frames more for each player after the second (#329)
W8_MABOMB_LINE = re.compile(r"mabomb frame=(\d+) case=(\w+) target=(\d+) hit=(\d+) first=(\S+) lost=(\d) dx=(\S+)"
                            r"(?: defl=(\d))?")


def w8_mabomb_off(case, target, hit, updates):
    """Whether a bomb case never had its target in the fire's box (#329): the probe drops a bomb where its target
    will be three frames on if it drives on as it does, and a tank that bumps into something (the whole team is thrown
    back along the track) or drives under a wall the bomb bursts on is not there. `updates` are the case's `t=` lines
    as (the bomb's x, y, z, the target's x, y, z); the box is the fire's own (Macbeth_MaBombDrop_Update,
    src/overlays/ovl_i5/fox_ma.c, and CoopHits_MacbethBombFire, src/port/coop/game/hits.c): under 80 in x, under 40
    in z, the tank no more than 5 below the bomb. Its upper edge (35 times the fire's scale) is not asked, so a case
    counts as on its target rather too often. A build without the `t=` lines gives no updates and no case is off."""
    if case != "bomb" or hit & (1 << target) or not updates:
        return False
    return not any(abs(px - x) < 80.0 and abs(pz - z) < 40.0 and py - y > -5.0 for x, y, z, px, py, pz in updates)


def w8_mabomb_rows(path):
    """The probe's case lines as dicts, and whether it wrote its last line. row["off"]: w8_mabomb_off."""
    rows, done, updates = [], False, []
    if not path.exists():
        return rows, done
    for line in path.read_text(encoding="utf-8").splitlines():
        match = W8_MABOMB_LINE.match(line)
        update = W8_MABOMB_UPDATE.match(line)
        if match:
            rows.append({"frame": int(match.group(1)), "case": match.group(2), "target": int(match.group(3)),
                         "hit": int(match.group(4)), "first": [int(v) for v in match.group(5).split(",")],
                         "lost": match.group(6) == "1", "dx": float(match.group(7)),
                         "deflected": match.group(8) == "1"})
            rows[-1]["off"] = w8_mabomb_off(rows[-1]["case"], rows[-1]["target"], rows[-1]["hit"], updates)
            updates = []
        elif update:
            updates.append(tuple(float(v) for v in update.group(1).split(",")[:3])
                           + tuple(float(v) for v in update.group(2).split(",")[:3]))
        elif line.startswith("mabomb done"):
            done = True
    return rows, done


def w8_mabomb_story(rows, players=2):
    """(case, target) -> [cases that ran to their end, of those the ones that did to the target what the case is for
    (hit it; for a case of W8_MABOMB_DEFLECTS: the shot was deflected and hit nobody), the ones that hit another
    tank]. A lost case (the hazard gone early, as at a restart) does not count, nor does a bomb that was never on its
    target (w8_mabomb_off)."""
    story = {(case, target): [0, 0, 0] for case in W8_MABOMB_CASES for target in range(players)}
    for row in rows:
        counts = story.setdefault((row["case"], row["target"]), [0, 0, 0])
        if row["lost"] or row.get("off"):
            continue
        counts[0] += 1
        if row["case"] in W8_MABOMB_DEFLECTS:
            counts[1] += row["deflected"] and not row["hit"]
        else:
            counts[1] += bool(row["hit"] & (1 << row["target"]))
        counts[2] += bool(row["hit"] & ~(1 << row["target"]))
    return story


# ---- #303: the red of train car 7's blast is for the client whose own tank is in it ----
#
# Upstream the blast turns the screen white, and red when player 0 is in it (Macbeth_MaTrainCar7_Update, state 1). The
# fill (gFillScreen*) is one fade every game of a session holds alike, so the rule is in what a client draws
# (CoopView_FillColor, src/port/coop/game/view.c): red on the client whose own tank is in the blast, white on the
# others, the same alpha. The view trace's `drawn` field is the fill as the client drew it. The probe's blast cases put
# the car beside one tank; the host looks through player 0 and the client through player 1.
W10_BLAST_VIEW = "view-trace.txt"  # in each game's run folder
W10_BLAST_LINE = re.compile(r"frame=(\d+) .* view=(\d+) .* fill=(\S+) .* drawn=(\S+)")
W10_BLAST_FADE = 15  # frames: the flash is 255 on the blast's frame and fades by 16 a frame (Play_UpdateFillScreen)
W10_WHITE, W10_RED = (255, 255, 255), (255, 0, 0)


def w10_blast_trace(path):
    """{gGameFrameCount: (view, fill, drawn)} of a view trace; the last line of a frame number wins (a restart)."""
    found = {}
    if path.exists():
        for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
            match = W10_BLAST_LINE.match(line)
            if match:
                found[int(match.group(1))] = (int(match.group(2)), tuple(int(v) for v in match.group(3).split(",")),
                                              tuple(int(v) for v in match.group(4).split(",")))
    return found


def w10_blast_views(games, rows):
    """The rule of #303 on every blast case of the probe: its text for the summary. games[n] is the client of player n
    (the host seats the clients in the order they join, session())."""
    players = range(len(games))
    views = [w10_blast_trace(game.run / W10_BLAST_VIEW) for game in games]
    expect(all(views), "no `drawn` field in a view trace: a build without it (#303)")
    seen = {target: 0 for target in players}
    frames = dict(seen)
    red = {(target, player): 0 for target in players for player in players}  # frames a client drew the flash red
    white = dict(red)
    for row in rows:
        if row["case"] != "blast" or row["lost"]:
            continue
        target = row["target"]
        expect(row["hit"] == 1 << target, f"the blast on player {target} at frame {row['frame']} hit mask {row['hit']}")
        seen[target] += 1
        for frame in range(row["frame"], row["frame"] + W10_BLAST_FADE):
            for player, view in enumerate(views):
                expect(frame in view, f"no view trace line of frame {frame} on the client of player {player}")
                looks, fill, drawn = view[frame]
                expect(looks == player, f"frame {frame}: the client of player {player} looks through player {looks}")
                expect(drawn[3] == fill[3] and fill[3] > 0,
                       f"frame {frame}, blast on player {target}: the client of player {player} drew alpha "
                       f"{drawn[3]}, the game holds {fill[3]}")
                red[(target, player)] += drawn[:3] == W10_RED
                white[(target, player)] += drawn[:3] == W10_WHITE
            fills = [view[frame][1] for view in views]
            expect(all(fill == fills[0] for fill in fills),
                   f"frame {frame}: the games hold different fills, {' and '.join(str(fill) for fill in fills)}")
            frames[target] += 1
    expect(all(seen.values()), "blast cases that ran: "
           + ", ".join(f"{seen[target]} on player {target}" for target in players))

    def others(target):
        return "; ".join(f"the client of player {player} red on {red[(target, player)]} and white on "
                         f"{white[(target, player)]}" for player in players if player != target)

    text = "; ".join(f"{seen[target]} blasts on player {target}, {frames[target]} frames of flash: its own client "
                     f"drew it red on {red[(target, target)]} and white on {white[(target, target)]}, "
                     f"{others(target)}" for target in reversed(players))
    expect(all(red[(target, player)] == (frames[target] if player == target else 0)
               and white[(target, player)] == (0 if player == target else frames[target])
               for target in players for player in players),
           f"car 7's flash is not red on the client whose own tank is in the blast and white on the others (#303): "
           f"{text}")
    return f"car 7's flash (#303): {text}; the fill the games hold is the same on {'both' if len(games) == 2 else 'all'}"


# ---- #302: the turret of a Macbeth train car turns to and fires at the nearest human ----
#
# Macbeth_8019F164 (src/overlays/ovl_i5/fox_ma.c) turns the turret to a player while it waits (the step of its salvo,
# iwork[4], is 0) and fires its first shot when that player is in its window: 300 to 3000 beside the car (any x for the
# train's last car) and 200 to 5000 behind it. Upstream the player is player 0. The aim trace's `turret` lines
# (src/port/coop/test/aim_trace.h) give the angles before and after each frame, the angles it would turn to for each
# player, and who is in the window.
W10_TURRET_FRAMES = 4500
W10_TURRET_APART = 5.0  # degrees between the two players' yaws from which a step tells whom it turns to
W10_TURRET_NEAR = 2.0  # degrees a step's target may be off the player's yaw
# For "the nearest human is in the window": the trace sees the car after its frame, the turret before the car moved (a
# car moves along z, up to 30 a frame). So a player this close to an edge of the window is not counted, nor are
# two players this close in distance (a move of the car along z changes both distances by nearly the same).
W10_TURRET_EDGE = 40.0
W10_TURRET_CLOSE = 5.0


def w10_turret_script(frame, player):
    """Macbeth: both tanks sway against each other, as in `vehicles`, without firing: no turret is shot off. Player 1
    boosts (C-left) for 30 frames of every 150, so it drives ahead of player 0 and is the nearer to the train when
    the two are about as far from the track."""
    _, x, y = sway(frame, player)
    boost = player == 1 and frame >= JOIN_FRAME and frame % 150 < 30
    return (BUTTON_C_LEFT if boost else 0), x, y


def w10_turret_rows(path):
    """The turret lines of an aim trace: one dict per line. row["players"] is the players the line holds (#329)."""
    rows = []
    if not path.exists():
        return rows
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if not line.startswith("turret "):
            continue
        f = dict(kv.split("=", 1) for kv in line.split()[1:])
        row = {"frame": int(f["frame"]), "slot": int(f["slot"]), "car": int(f["car"]), "last": int(f["last"]),
               "boulder": int(f["boulder"]), "step": tuple(int(v) for v in f["step"].split(",")),
               "hp": int(f["hp"]), "wait": int(f["wait"]),
               "yaw": tuple(float(v) for v in f["yaw"].split(",")),
               "at": tuple(float(v) for v in f["at"].split(",")), "line": line}
        players = row["players"] = sorted(int(key[1:]) for key in f if re.fullmatch(r"p\d", key))
        for n in players:
            w = f[f"w{n}"].split(",")
            p = f[f"p{n}"].split(",")
            row[f"w{n}"] = float(w[0])
            row[f"in{n}"] = int(w[2])
            row[f"p{n}"] = tuple(float(v) for v in p[:3])
            row[f"flies{n}"] = int(p[3])  # player 0's is 1 always (CoopAimTrace_Players)
        flying = [n for n in players if n == 0 or row[f"flies{n}"]]
        far = {n: math.dist(row[f"p{n}"], row["at"]) for n in flying}
        row["near"] = min(flying, key=lambda n: (far[n], n))
        # well<n>: player n is well inside the window; out<n>: clearly outside it; sure: one player is the nearest by
        # a margin.
        edge = W10_TURRET_EDGE
        for n in players:
            dx, dz = abs(row[f"p{n}"][0] - row["at"][0]), row[f"p{n}"][2] - row["at"][2]
            flies = n in flying
            row[f"well{n}"] = bool(flies and row[f"in{n}"] and 200.0 + edge < dz < 5000.0 - edge
                                   and (row["last"] or 300.0 + edge < dx < 3000.0 - edge))
            row[f"out{n}"] = bool(not flies or (not row[f"in{n}"] and (
                dz < 200.0 - edge or dz > 5000.0 + edge
                or (not row["last"] and (dx < 300.0 - edge or dx > 3000.0 + edge)))))
        row["sure"] = all(far[n] - far[row["near"]] > W10_TURRET_CLOSE for n in flying if n != row["near"])
        rows.append(row)
    return rows


def w10_angle(a, b):
    """a - b in degrees, in -180 to 180."""
    return (a - b + 180.0) % 360.0 - 180.0


def w10_turret_story(rows, players=2):
    """Counts over the turret lines: see sc_ma_turret. A count per player is a list; with two players the words of
    the two-player text (near1, fire_only1, both_to0, ...) are its entries."""
    each = lambda: [0] * players
    count = {"lines": len(rows), "wait": 0, "near": each(), "none": 0, "fires": 0, "fire_only": each(),
             "fire_several": 0, "fire_none": 0, "flips": 0, "idle": 0, "idle_only": each(), "idle_at": [],
             "one": 0, "one_in": 0, "one_out": 0, "one_in_of": each(), "one_out_of": each(), "nobody": 0,
             "nobody_near": 0, "nobody_far": 0, "nobody_near_of": each(), "nobody_far_of": each(), "several": 0,
             "several_to": each(), "several_out": 0, "fire_at": each(), "fire_at_out": 0, "fire_pick": each(),
             "fire_other": 0, "fire_entering": 0}
    before = {}
    # #345: the human each turret holds, as CoopAim_MacbethTurret picks it: forgotten at the end of a salvo, then the
    # nearest of the humans in the window, kept while it stays in it; nobody while nobody is in it. None: nobody, or
    # not known (a boulder in between).
    pick = {}
    empty = {}  # slot: (frame, the nearest human) of its last waiting frame with nobody in the window, else None
    for row in rows:
        if row["boulder"] or row["step"][0] != 0:
            before.pop(row["slot"], None)
            pick[row["slot"]] = None
            continue
        expect(row["players"] == list(range(players)),
               f"a turret line holds players {row['players']}, the session has {players}: `{row['line']}`")
        count["wait"] += 1
        count["near"][row["near"]] += 1
        last = before.get(row["slot"])
        if last is not None and last[0] == row["frame"] - 1 and last[1] != row["near"]:
            count["flips"] += 1  # the nearest human changed from one waiting frame to the next
        before[row["slot"]] = (row["frame"], row["near"])
        well = [n for n in range(players) if row[f"well{n}"]]
        out = [n for n in range(players) if row[f"out{n}"]]
        inside = [n for n in range(players) if row[f"in{n}"]]
        was_empty = empty.get(row["slot"])
        empty[row["slot"]] = None if inside else (row["frame"], row["near"])
        if pick.get(row["slot"]) not in inside:
            far = {n: math.dist(row[f"p{n}"], row["at"]) for n in inside}
            pick[row["slot"]] = min(inside, key=lambda n: (far[n], n)) if inside else None
        if row["step"][1] == 1:
            count["fires"] += 1
            if len(inside) == 1:
                count["fire_only"][inside[0]] += 1
            else:
                count["fire_several" if inside else "fire_none"] += 1
            # Whom the gun is on at its first shot: the player whose yaw it holds, when that tells (#329).
            off = [abs(w10_angle(row[f"w{n}"], row["yaw"][1])) for n in range(players)]
            on = min(range(players), key=lambda n: off[n])
            if off[on] < W10_TURRET_APART / 2 and all(off[n] >= W10_TURRET_APART for n in range(players) if n != on):
                count["fire_at"][on] += 1
                if not row[f"in{on}"] and was_empty == (row["frame"] - 1, on):
                    # #345: nobody was in the window on the frame before, so the gun was on the nearest human of all;
                    # now another is in it, and the turret fires at once with its gun still on the first, outside the
                    # window (CoopAim_MacbethTurret picks the one in the window, Macbeth_8019F164 fires on the frame
                    # its pick is in the window, its shot flies where the gun points). Counted, not failed.
                    count["fire_entering"] += 1
                else:
                    count["fire_at_out"] += not row[f"in{on}"]
                    # #345: and that player is the one the rule picked (the nearest in the window when the turret
                    # picked, kept while it stayed in it): the first shot flew at it, told by where the gun is. The
                    # trace sees the window after the frame, the game before it, so another human is counted, not
                    # failed.
                    if on == pick[row["slot"]]:
                        count["fire_pick"][on] += 1
                    else:
                        count["fire_other"] += 1
        elif row["wait"] == 0 and row["hp"] != 0 and well:
            count["idle"] += 1  # ready, a human well inside the window, and no shot
            if len(well) == 1 and len(out) == players - 1:
                count["idle_only"][well[0]] += 1
            count["idle_at"].append(row["frame"])
        # Whom the yaw's step goes to: Math_SmoothStepToAngle moves a tenth of the way, 2 degrees at most. A player
        # tells when its yaw is W10_TURRET_APART from every other player's.
        step = w10_angle(row["yaw"][1], row["yaw"][0])
        apart = [n for n in range(players)
                 if all(abs(w10_angle(row[f"w{n}"], row[f"w{m}"])) >= W10_TURRET_APART
                        for m in range(players) if m != n)]
        if not apart or abs(step) < 0.011 or row["yaw"][1] in (120.0, 240.0):
            continue
        to = []
        for n in range(players):
            want = w10_angle(row[f"w{n}"], row["yaw"][0])
            if abs(step) >= 1.999:
                to.append(want * step > 0 and abs(want) >= 19.0)
            else:
                to.append(abs(want - step * 10.0) < W10_TURRET_NEAR)
        if all(to) or not any(to):
            count["none"] += 1
            continue
        # By who is in the window: one human alone, nobody, or several. `who` is the human the rule names; the step
        # goes to it when it fits that one alone, to another when it does not fit it.
        if len(well) == 1 and len(out) == players - 1:
            who, kind = well[0], "one"
        elif len(out) == players:
            who, kind = row["near"], "nobody"
            if not row["sure"]:
                continue
        elif len(well) >= 2 and len(well) + len(out) == players:
            fits = [n for n in range(players) if to[n]]
            if len(fits) == 1 and fits[0] in apart:
                count["several"] += 1
                count["several_to"][fits[0]] += 1
                count["several_out"] += fits[0] in out  # to a human outside the window while others are in it
            continue
        else:
            continue
        if who not in apart or (to[who] and sum(to) > 1):
            continue
        count[kind] += 1
        if kind == "one":
            count["one_in" if to[who] else "one_out"] += 1
            count["one_in_of" if to[who] else "one_out_of"][who] += 1
        else:
            count["nobody_near" if to[who] else "nobody_far"] += 1
            count["nobody_near_of" if to[who] else "nobody_far_of"][who] += 1
    return count


def w10_turret_text(count, players):
    """The summary of w10_turret_story's counts: with two players the text of #302, with more a count per player."""
    if players == 2:
        return (f"{count['lines']} turret frames, {count['wait']} waiting, player 1 the nearer on {count['near'][1]}; "
                f"ready with a human in the window and no shot on {count['idle']} frames ({count['idle_only'][1]} "
                f"with player 1 alone in it, {count['idle_only'][0]} with player 0 alone); yaw steps with one human "
                f"alone in the window: {count['one_in']} to that one's direction ({count['one_in_of'][1]} of them "
                f"player 1's), {count['one_out']} to the other's; with nobody in it: {count['nobody_near']} to the "
                f"nearer one's, {count['nobody_far']} to the other's; with both in it: {count['several_to'][0]} to "
                f"player 0's, {count['several_to'][1]} to player 1's; {count['none']} steps fit neither or both; "
                f"{count['fires']} first shots: {count['fire_only'][1]} with only player 1 in the window, "
                f"{count['fire_only'][0]} with only player 0, {count['fire_several']} with both, "
                f"{count['fire_none']} with neither; the nearest human changed between two waiting frames "
                f"{count['flips']} times")

    def per(key):
        return "/".join(str(v) for v in count[key])

    return (f"{count['lines']} turret frames, {count['wait']} waiting; counts for players "
            f"{'/'.join(str(n) for n in range(players))}: the nearest on {per('near')}; ready with a human in the "
            f"window and no shot on {count['idle']} frames (alone in it: {per('idle_only')}); yaw steps with one human "
            f"alone in the window: {count['one_in']} to that one's direction ({per('one_in_of')}), {count['one_out']} "
            f"to another's ({per('one_out_of')}); with nobody in it: {count['nobody_near']} to the nearest one's "
            f"({per('nobody_near_of')}), {count['nobody_far']} to another's ({per('nobody_far_of')}); with several in "
            f"it: to {per('several_to')}, {count['several_out']} of them to one outside it; {count['none']} steps fit "
            f"nobody or everybody; {count['fires']} first shots: with one human alone in the window "
            f"{per('fire_only')}, {count['fire_several']} with several, {count['fire_none']} with nobody; the gun on "
            f"{per('fire_at')} at its first shot, {count['fire_at_out']} of them outside the window, "
            f"{count['fire_entering']} on the human it had turned to with nobody in the window, as another came in, "
            f"{per('fire_pick')} on the human the rule picked (the nearest in the window, kept while in it), "
            f"{count['fire_other']} on another; the nearest human changed between two waiting frames {count['flips']} "
            f"times")


# #345: with three and four tanks steered apart_in_turn (one tank at the left edge, the others at the right, 150
# frames each) and boosting by turns, 13 first shots of a four-tank run told of players 1 and 3 and never of player 2:
# a turn was too short for the tank to cross the track and wait at the edge for a turret to be ready. In Macbeth the
# cars that fire run on the left of the tanks or level with the track's right side (car 14 at x -1045 to -132, the
# last car at -733 to -415, car 8 at 266 to -16 in the two-tank run of #302, the tanks between x -630 and 130), so a
# tank at the left edge is the nearest in the window, or the only one in it, while the others wait at the right edge.
# Each tank takes that place for W14_TURRET_TURN frames in turn, without boost. 4500 frames held 12 or 13 first shots,
# and with turns of 250 to 450 frames none had one at each tank; W14_TURRET_FRAMES_MANY held 26 with turns of 300, at
# least one at each tank as the turret's pick (the old placement over as many frames: 21, none at players 0 and 2).
W14_TURRET_TURN = 300
W14_TURRET_FRAMES_MANY = 9000


# #345: four tanks in ma_turret. The walls at x = +-700 and the scenery bump a tank (a bump moves its world z, which
# takes it out of every turret's window); so the tanks stay clear of them. The intro lanes keep all four tanks clear of
# the intro bumps. From JOIN_FRAME all four hold the same stick, so they stay side by side in x and share the path.
# They keep to the left clamp at -700 where it is clear of the scenery and out of the turrets' reach (no tank is hit
# there by the trains that pass). Where the structures reach past the clamp they leave it for a lane clear of the
# scenery and, so far as the trains in range reach, outside the windows (|dx| <= 300): the tank stays within 300 of the
# car on its left, so the car does not pick it, and no shot knocks it out of the lane into the scenery. The stretch at
# path 45650..50600 has a lane along the left edge of the clear track (x about -402 there, drifting right to about -170
# as the structures clear); path 53000..56450 a lane at x about -210 (out of car 8's reach); path 59950..60400 a lane at
# x about -300; path 68750..74100 a lane at x about -115 (inside the right-hand channel); path 87050..87450 a lane at
# x about -430. The frame numbers below come from a run of this script: the path advances 11.55 to 15 a frame with the
# stick, so the lane changes are timed by frame once the run fixes the path at each frame. A soft 13 stick drifts the
# tanks right along the rising left edge at path 48700..50550.
FOUR_TANK_TURRET_LANES = (-110, 160, 430, 700)  # the intro lanes for the four-tank turret run (see FOUR_TANK_INTRO)
FOUR_TANK_TURRET_JOIN = 1700
# (first frame, end frame, stick) from the join on: the same for all four tanks
FOUR_TANK_TURRET_STICKS = (
    (1700, 3386, -60),  # left clamp
    (3386, 3426, 60),   # out to the left edge of the clear track for path 45650..50600
    (3426, 3662, 0),
    (3662, 3783, 13),   # drift with the rising left edge
    (3783, 3908, -60),  # back to the clamp
    (3908, 3967, 60),   # out to about -210 for path 53000..56450
    (3967, 4212, 0),
    (4212, 4476, -60),  # back to the clamp
    (4476, 4526, 60),   # out to about -300 for path 59950..60400
    (4526, 4544, 0),
    (4544, 5088, -60),  # back to the clamp
    (5088, 5157, 60),   # out to about -115 for path 68700..74100
    (5157, 5587, 0),
    (5587, 6561, -60),  # back to the clamp
    (6561, 6599, 60),   # out to about -430 for path 87050..87450
    (6599, 6706, 0),
    (6706, 9001, -60),  # back to the clamp
)
# #345: four tanks steered apart for ma_turret_four, in the lanes planned for the turret checks. The path is the
# same for all four (player 0 holds the intro lane and its stick sets it); the others follow the path triggers
# as frames. Each tank is kept clear of the walls and scenery (the corridor of clear lanes along the path), out
# of the firing windows where it must not be picked, and in the lanes the checks ask for: player 3 alone as
# car 14's first pick, player 0 nearest to car 10, player 1 alone in car 8's window early (yaw steps, not a pick) and
# alone in car 4's window for its picks, player 2 alone in car 4's window at its first shot (the hill) and again for
# the late shots after player 1 leaves, and each of players 1 to 3 the nearest to a car at times. All four share the left clamp at path 80550 onward, before the exit ramp.
FOUR_TANK_TURRET_TURNS = (
    (  # player 0: sets the path with its own sticks; first pick of car 10, then the clamp and the rail
        (1700, 3360, -60),   # left clamp through car 14's salvos
        (3360, 3399, 60),    # out to about -405 for the structure at path 45650..48700
        (3399, 3651, 0),
        (3651, 3671, 60),    # the lane at about -180 through path 48700..50800
        (3671, 3790, 0),
        (3790, 3795, 60),    # about -135: apart from player 1, out of car 8's window
        (3795, 4265, 0),
        (4265, 4396, -60),   # back to the clamp before the wall closes at path 58500
        (4396, 4445, 60),    # out to about -300 for path 59950..60400
        (4445, 4474, 0),
        (4474, 6544, -60),   # pressed to the left rail, then the clamp
        (6544, 6586, 60),    # about -380: right of player 2, the nearest to car 4
        (6586, 9001, 0),
    ),
    (  # player 1: alone in car 8's window early, the right rail, then alone in car 4's window and back to the clamp
        (1700, 3005, -60),   # left clamp through car 14's salvos
        (3005, 3060, 60),    # about -240: out of car 10's late window
        (3060, 3380, 0),
        (3380, 3392, 60),    # about -110 as the left edge rises at path 50550
        (3392, 3651, 0),
        (3651, 3658, -60),   # the lane at about -180 through path 48700..50800
        (3658, 3800, 0),
        (3800, 3818, -60),   # about -380: left of car 8's window wherever the train stops
        (3818, 4125, 0),
        (4125, 4136, -60),   # left to about -475: well inside car 8's window wherever it stops, apart
        (4136, 4330, 0),
        (4330, 4396, -60),   # back to the clamp before the wall closes
        (4396, 4445, 60),    # out to about -300 for path 59950..60400
        (4445, 4474, 0),
        (4474, 4481, 60),    # about -225, the right rail: nearest to car 8
        (4481, 5556, 0),
        (5556, 5700, -60),   # left clamp
        (5700, 5745, 60),    # about -345: alone in car 4's window, apart from the clamp
        (5745, 5900, 0),     # holds -345 through car 4's first shot while player 2 is at the clamp
        (5900, 6544, -60),   # back to the left clamp, holding -60 like player 0 through the exit ramp
        (6544, 6586, 60),
        (6586, 9001, 0),
    ),
    (  # player 2: apart at car 10's fire, the right rail and the hill, then alone in car 4's window for its late shots
        (1700, 2250, -60),   # left clamp
        (2250, 2309, 60),    # about -200: apart from player 0 at car 10's fire
        (2309, 3380, 0),
        (3380, 3389, 60),    # about -110 as the left edge rises at path 50550
        (3389, 3651, 0),
        (3651, 3658, -60),   # the lane at about -180 through path 48700..50800
        (3658, 3790, 0),
        (3790, 3795, 60),    # about -130: apart from player 1, out of car 8's window
        (3795, 4265, 0),
        (4265, 4396, -60),   # back to the clamp before the wall closes
        (4396, 4445, 60),    # out to about -300 for path 59950..60400
        (4445, 4474, 0),
        (4474, 4481, 60),    # about -225, the right rail like player 1: inside the channel
        (4481, 5540, 0),     # the right rail at about -284
        (5540, 5725, 60),    # the hill carries it to about -125: alone in car 4's window
        (5725, 5927, -60),   # back to the left clamp
        (5927, 5982, 60),    # out to about -240: alone in car 4's window, apart from the clamp
        (5982, 6130, 0),
        (6130, 6544, -60),   # back to the left clamp, holding -60 like the others through the exit ramp
        (6544, 6586, 60),
        (6586, 9001, 0),
    ),
    (  # player 3: alone in car 14's window, apart at car 8's fire, then the nearest to car 8
        (1700, 1778, -60),   # about -250: alone in car 14's window for its first shot
        (1778, 1870, 0),
        (1870, 3005, -60),   # left clamp, away from car 14's later salvos
        (3005, 3059, 60),    # about -250: out of car 10's late window
        (3059, 3380, 0),
        (3380, 3393, 60),    # about -110: the nearest to car 8, apart from player 1
        (3393, 3651, 0),
        (3651, 3659, -60),   # the lane at about -180 through path 48700..50800
        (3659, 3790, 0),
        (3790, 3796, 60),    # about -125: the nearest to car 8, apart from player 1
        (3796, 4265, 0),
        (4265, 4396, -60),   # back to the clamp before the wall closes
        (4396, 4445, 60),    # out to about -300 for path 59950..60400
        (4445, 4474, 0),
        (4474, 6544, -60),   # pressed to the left rail, then the clamp
        (6544, 6586, 60),    # about -300: the nearest to car 8, apart from player 2 at car 4
        (6586, 9001, 0),
    ),
)

def w14_turret_script_turns(players, period=W14_TURRET_TURN):
    """For `players` tanks (#345) in ma_turret: four tanks stay in lanes clear of the walls and the scenery bumps (see
    the block above); with two or three they take turns of `period` frames at the left edge, the others at the right
    edge, player 0 first. Nobody fires or boosts."""
    if players == 4:
        def script(frame, player):
            if frame < FOUR_TANK_TURRET_JOIN:
                if frame >= FOUR_TANK_INTRO:
                    frames, stick = four_tank_pulse(FOUR_TANK_TURRET_LANES[player] - (0, 250, 500, 700)[player])
                    if frame < FOUR_TANK_INTRO + frames:
                        return 0, stick, 0
                return 0, 0, 0
            for first, end, stick in FOUR_TANK_TURRET_TURNS[player]:
                if first <= frame < end:
                    return 0, stick, 0
            return 0, 0, 0
        return script

    def script(frame, player):
        if frame < JOIN_FRAME:
            return 0, 0, 0
        return 0, (-60 if ((frame - JOIN_FRAME) // period) % players == player else 60), 0
    return script


def w10_turret_check(count, players):
    """The checks of ma_turret on w10_turret_story's counts; raises Fail. With two players they are those of #302.
    With more (#329) a tank is seldom alone in a window, so what is asked of player 1 alone there is asked of each
    player after the first in the cases that name one human: a step to it when it is alone in the window or, with
    nobody in it, the nearest. No step goes to a human outside the window while others are in it, no gun is on one
    outside it at its first shot, and some first shot is at a player after the first (alone in the window, or the gun
    on it). Since #345 every player has to get a first shot with the gun on it while it is the nearest human in the
    window (w14_turret_script_turns places each tank there in turn)."""
    text = w10_turret_text(count, players)
    others = range(1, players)
    told = count["one"] if players == 2 else count["one"] + count["nobody"]
    expect(sum(count["near"][n] for n in others) * 5 > count["wait"] and count["fires"] >= 5 and told >= 20,
           f"too little to tell: player 1 is seldom the nearer, the turrets seldom fire, or a human is seldom alone in "
           f"a window: {text}")
    expect(count["idle"] == 0,
           f"a turret that is ready holds its fire while a human is in its window (first on frames "
           f"{count['idle_at'][:5]}): {text}")
    if players == 2:
        expect(count["one_in"] > 9 * count["one_out"] and count["one_in_of"][1] > 0,
               f"the turrets do not turn to the human that is alone in the window: {text}")
    else:
        expect(count["one_out"] == 0 or count["one_in"] > 9 * count["one_out"],
               f"the turrets do not turn to the human that is alone in the window: {text}")
        expect(count["several"] == 0 or count["several"] > 10 * count["several_out"],
               f"with several humans in the window the turrets turn to one outside it: {text}")
        never = [n for n in others if count["one_in_of"][n] + count["nobody_near_of"][n] == 0]
        expect(not never, f"no turret turned to player {', '.join(str(n) for n in never)} when it was alone in a "
                          f"window or, with nobody in one, the nearest: the run says nothing about it: {text}")
    expect(count["nobody_near"] > 2 * count["nobody_far"],
           f"with nobody in the window the turrets do not turn to the nearer human: {text}")
    if players == 2:
        expect(count["fire_only"][1] > 0 and count["fire_none"] == 0,
               f"no turret fires with player 1 alone in its window, or one fires with nobody in it: {text}")
    else:
        expect(count["fire_none"] == 0 and count["fire_at_out"] == 0,
               f"a turret fires with nobody in its window, or with its gun on a human outside it: {text}")
        expect(sum(count["fire_only"][n] + count["fire_at"][n] for n in others) > 0,
               f"no turret fires with a player after the first alone in its window or with its gun on it: {text}")
        # #345: the tanks take turns at the edge nearest the cars (w14_turret_script_turns), so each is the nearest
        # human in a ready turret's window at times, and the first shot has to fly at it then.
        never = [n for n in range(players) if count["fire_pick"][n] == 0]
        expect(not never, f"no first shot flew at player {', '.join(str(n) for n in never)} with the gun on it as the "
                          f"human the turret picked, the nearest in its window: the run says nothing about it: {text}")
    return text


def sc_ma_turret(args, folder, players=2):
    """#302: Macbeth with two Landmasters. A train car's turret turns to and fires at the nearest of the humans in its
    window (the owner's rule of 2026-11-13), and keeps that one while it stays in the window; with nobody in the window
    it turns to the nearest human. Upstream it turned to and fired by player 0 alone. Read from the aim trace's turret
    lines, which do not ask the aim code. Hashes and the two traces equal. With `players` tanks (#329) every player's
    w<n> and p<n> of the line is read: each player after the first has to be turned to and fired at when it is alone in
    a window. The tanks take turns at the left edge of the track (#345, w14_turret_script_turns) for
    W14_TURRET_FRAMES_MANY frames, and each has to get a first shot with the gun on it as the turret's pick."""
    traces, client_envs = aim_traces(folder, players)
    frames = W10_TURRET_FRAMES if players == 2 else W14_TURRET_FRAMES_MANY
    games = run_short(args, folder, script=w10_turret_script if players == 2 else w14_turret_script_turns(players),
                      frames=frames,
                      host_env={"SF64_COOP_JOIN_LEVEL": "11", "SF64_COOP_AIM_TRACE": str(traces["host"])},
                      client_envs=client_envs, both={"SF64_COOP_TRACE_SHIELDS": ",".join(["255"] * players)},
                      seconds=1800, players=players)
    frames = compare_all(games, frames)
    ours = w10_turret_rows(traces["host"])
    n = len(same_trace(games, lambda game: [r["line"] for r in w10_turret_rows(traces[game.name])], "turret lines"))
    expect(n > 0, "no turret line in the aim trace (a build without the turret line of aim_trace.h writes none, or no "
                  "turret ran)")
    if players == 4:
        # #345: a bump (wall or scenery) adds to one tank's bump offset and moves its world z out of the team's; the
        # four tanks share the path, so any gap in z is a bump. The checks below would not see it.
        bumped = next((row["frame"] for row in ours[:n]
                       if any(abs(row[f"p{k}"][2] - row["p0"][2]) > 1.0 for k in range(1, 4))), None)
        expect(bumped is None, f"a tank bumped into a wall or the scenery: its world z parts from the team's at frame "
                               f"{bumped}: {w10_turret_check(w10_turret_story(ours[:n], players), players)}")
    return f"same hash on {frames} frames; {w10_turret_check(w10_turret_story(ours[:n], players), players)}"


# ---- #304: a Shogun's bonus goes to the team when any human shoots it down (decision 0008, 4b) ----
#
# Sector Y's Shoguns keep the source of the shot that hit them last (swork[19], PlayerShot_CollisionCheck) and pay
# their bonus by it: 4 hits for a small one, the boss bonus (Boss_AwardBonus) for the last. Upstream the source has to
# be player 0. The score probe's `shogun` kind (src/port/coop/test/score_probe.h) shoots the first small one and the
# last one down with a laser of one player and the second small one with a laser of Falco.
SHOGUN_FROM = JOIN_FRAME + 400  # level frame: the cut to all-range (L at JOIN_FRAME + 100) is over
SHOGUN_FRAMES = JOIN_FRAME + 100 + 3900
LEVEL_SECTOR_Y = 5  # include/sf64level.h
SHOGUN_FALCO = 101  # NPC_SHOT_ID + AI360_FALCO, include/sf64object.h and sf64player.h


def shogun_gains(rows):
    """{boss: (source, hits gained, player 0's own gained, player 1's own gained)} of a `shogun` report."""
    gains = {}
    down = {}
    for kind, row in rows:
        if kind == "down":
            down[row["boss"]] = (int(row["source"]), int(row["hits"]), *[int(v) for v in row["own"].split(",")])
            gains[int(row["boss"])] = (int(row["source"]), 0, 0, 0)
        if kind == "bonus" and row["boss"] in down:
            source, hits, own0, own1 = down[row["boss"]]
            now = [int(v) for v in row["own"].split(",")]
            gains[int(row["boss"])] = (source, int(row["hits"].split(",")[1]) - hits, now[0] - own0, now[1] - own1)
    return gains


def sc_shogun_bonus(args, folder):
    """#304: two sessions in Sector Y's all-range. In the first player 1's laser is the last hit on the first small
    Shogun and on the last Shogun, in the second player 0's: the team gets the same hits in both. Falco's laser on the
    second small one pays nothing in either."""
    gains = {}
    frames = {}
    for player in (1, 0):
        frames[player], rows = run_score(args, folder / f"player{player}", f"shogun:{SHOGUN_FROM}:{player}",
                                         SHOGUN_FRAMES, level=LEVEL_SECTOR_Y, jump=JOIN_FRAME + 100,
                                         cvars={"gInvincible": 1})
        fly_rows(rows)
        gains[player] = shogun_gains(rows)
        expect(sorted(gains[player]) == [0, 1, 2],
               f"player {player}'s session: Shoguns shot down: {sorted(gains[player])} of 0, 1, 2; the report: "
               f"{[(kind, row) for kind, row in rows if kind != 'shot']}")
        expect([gains[player][boss][0] for boss in (1, 2, 0)] == [player, SHOGUN_FALCO, player],
               f"player {player}'s session: the Shoguns hold other sources than the lasers': {gains[player]}")
    text = "; ".join(f"with player {player}'s laser the team gets {gains[player][1][1]} hits for the first small "
                     f"Shogun (player {player}'s own count {gains[player][1][2 + player]}) and "
                     f"{gains[player][0][1]} for the last, with Falco's on the second {gains[player][2][1]}"
                     for player in (1, 0))
    expect(gains[0][1][1] == 4 and gains[0][0][1] > 0 and gains[0][2][1] == 0,
           f"player 0, the control, does not get upstream's bonus: {text}")
    expect(gains[1][2][1] == 0, f"a computer wingman's kill pays: {text}")
    expect((gains[1][1][1], gains[1][0][1]) == (gains[0][1][1], gains[0][0][1]),
           f"player 1's kills do not pay the team what player 0's do: {text}")
    expect(gains[1][1][3] == gains[0][1][2] and gains[1][1][2] == 0 and gains[0][1][3] == 0,
           f"the small Shogun's hits are not in the shooter's own count as in player 0's: {text}")
    return f"same hash on {frames[1]} and {frames[0]} frames; {text}"


def sc_macbeth_bombs(args, folder, players=2):
    """Macbeth with two Landmasters (#272, #280): a bomb's fire, a state-16 beam of the train's end, a turret's shot
    and the blast of train car 7, placed on one tank by src/port/coop/test/mabomb_probe.h, hit that tank, player 1 as
    well as player 0, and no other; a turret's shot at a tank in a barrel roll is deflected and hits nobody. Both games
    sway as in `vehicles`, with their shields held (SF64_COOP_TRACE_SHIELDS) so that nobody goes down between cases;
    hashes and the two probe logs equal on every frame. With `players` tanks (#329) the probe takes each of them in
    turn, they steer apart (apart_in_turn), and every game's hashes and probe log are the host's."""
    games = run_short(args, folder, script=sway if players == 2 else apart_in_turn(players),
                      frames=W8_MABOMB_FRAMES + W8_MABOMB_MORE * (players - 2),
                      host_env={"SF64_COOP_JOIN_LEVEL": "11"},
                      both={"SF64_COOP_MABOMB_PROBE": W8_MABOMB_PROBE,
                            "SF64_COOP_TRACE_SHIELDS": ",".join(["255"] * players),
                            "SF64_COOP_VIEW_TRACE": W10_BLAST_VIEW},
                      seconds=1800, players=players)
    host = games[0]
    frames = compare_all(games, W8_MABOMB_FRAMES + W8_MABOMB_MORE * (players - 2))
    rows, done = w8_mabomb_rows(host.run / W8_MABOMB_PROBE)
    expect(rows, "the probe placed nothing: a build without src/port/coop/test/mabomb_probe.c (#272), or the tanks "
                 "never parted by 250")
    for other in games[1:]:
        expect((rows, done) == w8_mabomb_rows(other.run / W8_MABOMB_PROBE),
               f"the probe logs of host and {other.name} differ")
    wanted = len(W8_MABOMB_CASES) * players * W8_MABOMB_ROUNDS
    waits = [line for line in (host.run / W8_MABOMB_PROBE).read_text(encoding="utf-8").splitlines()
             if line.startswith("mabomb wait")]
    expect(done, f"the probe ran {len(rows)} of {wanted} cases in {frames} frames; the last one waited: "
                 f"`{waits[-1] if waits else 'no wait line'}`")
    story = w8_mabomb_story(rows, players)
    lost = sum(row["lost"] for row in rows)
    off = [row for row in rows if row.get("off")]
    for (case, target), (ran, _, _) in sorted(story.items()):
        expect(ran >= W8_MABOMB_ROUNDS - 1, f"{case} on player {target}: only {ran} cases ran to their end "
                                            f"({lost} lost in all, {len(off)} bombs off their target)")

    def hits(target):
        return ", ".join(f"{W8_MABOMB_WORDS[case]} on {story[(case, target)][1]} of {story[(case, target)][0]}"
                         for case in W8_MABOMB_CASES)

    expect(all(story[(case, 0)][1] == story[(case, 0)][0] for case in W8_MABOMB_CASES),
           f"player 0, the control, is not hit every time: {hits(0)}")
    for target in range(1, players):
        expect(all(story[(case, target)][1] == story[(case, target)][0] for case in W8_MABOMB_CASES),
               f"player {target} is not hit: {hits(target)}; player 0, the control: {hits(0)}")
    others = sum(counts[2] for counts in story.values())
    expect(others == 0, f"a hazard hit a tank it was not placed on in {others} cases (the tanks were too close)")
    first = sorted({row["first"][row["target"]] for row in rows
                    if not row["lost"] and not row.get("off") and row["case"] not in W8_MABOMB_DEFLECTS})
    blast = w10_blast_views(games, rows)
    missed = "" if not off else (f", {len(off)} bombs never had their target in the fire's box (not counted: "
                                 + ", ".join(f"player {row['target']} at frame {row['frame']}" for row in off) + ")")
    return (f"same hash on {frames} frames; {len(rows)} cases, {lost} lost{missed}; "
            + "; ".join(f"player {target} hit {hits(target)}" for target in range(players - 1, -1, -1))
            + f"; no hazard hit {'the other tank' if players == 2 else 'another tank'}; frames to the hit {first}; "
                        f"last case at frame {rows[-1]['frame']}; {blast}")


# ---- #346: a Macbeth tank bump moves only the tank that hit the wall ----
#
# In co-op four Landmasters fly down Macbeth's track, one steering right into a wall while the other three go
# straight on. Upstream a bump rewinds the shared path and slows the whole team; #346 gives each tank its own offset:
# the tank that hit the wall goes back for 12 frames (2 * 12 down to 2 * 1 = 156 units in all, instead of the 15 a
# frame it would go forward), the other tanks fly on together. The check reads each tank's trueZpos from the view
# trace: the first frame a tank moves back has one tank moving back and the other three going forward alike, and 12
# frames later the bumper is 156 + 12 * 15 = 336 units behind the other three.
MA_BUMP_LEVEL = 11  # LEVEL_MACBETH
MA_BUMP_FRAMES = 4900  # the first bump is at frame 2259; the run goes on to catch any later bump of another tank
MA_BUMP_OFFSET = 336.0  # sum of 2 * 12 down to 2 * 1, plus the 15 a frame the others went on for 12 frames
MA_BUMP_FRAMES_OFF = 12
MA_BUMP_TOLERANCE = 2.0  # the trace's printed digits


MA_BUMP_RIGHT_END = JOIN_FRAME + 20  # player 1 moves near a wall on the right, then drives on straight
MA_BUMP_LEFT_START = 2240  # and turns left before the wall, so it bumps once and leaves it on the next frames


def ma_bump_script(frame, player):
    """Only player 1 steers: a short way right, straight on to a wall, then left away from it, so one tank hits a wall
    and bumps by itself; the other three fly straight down the middle together."""
    if frame < JOIN_FRAME:
        return 0, 0, 0
    if player != 1:
        return 0, 0, 0
    if frame >= MA_BUMP_LEFT_START:
        return 0, -60, 0
    return 0, 60 if frame < MA_BUMP_RIGHT_END else 0, 0


def sc_ma_bump(args, folder):
    """#346: see the block above."""
    frames = MA_BUMP_FRAMES
    games = run_short(args, folder, script=ma_bump_script, frames=frames,
                      host_env={"SF64_COOP_JOIN_LEVEL": str(MA_BUMP_LEVEL)},
                      both={"SF64_COOP_TRACE_SHIELDS": "255,255,255,255",
                            "SF64_COOP_VIEW_TRACE": "view-trace.txt"},
                      seconds=1200, players=4)
    frames = compare_all(games, frames)
    rows = view_check.read_trace(0, games[0].run / "view-trace.txt").rows
    rows = [row for row in rows if row.frame <= frames and len(row.players) >= 4]
    expect(len(rows) > MA_BUMP_FRAMES_OFF + 1, f"only {len(rows)} view trace rows")
    backs = []
    bump = None
    for prev, row in zip(rows, rows[1:]):
        if row.frame != prev.frame + 1:
            continue
        z = [row.players[i].pos[2] for i in range(4)]
        before = [prev.players[i].pos[2] for i in range(4)]
        dz = [z[i] - before[i] for i in range(4)]
        back = [i for i, v in enumerate(dz) if v > 0.0]
        if back:
            backs.append((row.frame, back, dz, before, z))
            if bump is None:
                bump = (row.frame, back, dz, before, z)
    expect(bump is not None, f"no tank moved back in {len(rows)} rows of the four-tank run, so no bump was tested")
    first, back, dz, before, z = bump
    expect(len(back) == 1, f"at the first bump (frame {first}) {len(back)} tanks moved back together: changes {dz}")
    b = back[0]
    others = [i for i in range(4) if i != b]
    expect(max(before) - min(before) <= MA_BUMP_TOLERANCE,
           f"before the first bump (frame {first - 1}) the tanks were not together: {before}")
    expect(all(dz[i] < 0.0 for i in others), f"at the first bump (frame {first}) a tank that did not hit a wall went "
                                              f"back too: changes {dz}")
    expect(max(dz[i] for i in others) - min(dz[i] for i in others) <= MA_BUMP_TOLERANCE,
           f"at the first bump (frame {first}) the other tanks went different ways: changes {dz}")
    expect(all(len(one) == 1 and one[0] == b for _, one, _, _, _ in backs),
           f"a tank other than {b} moved back at some frame: "
           + ", ".join(f"{frame}:{one}" for frame, one, _, _, _ in backs if not (len(one) == 1 and one[0] == b)))
    at = {row.frame: row for row in rows}
    end = at.get(first + MA_BUMP_FRAMES_OFF - 1)
    expect(end is not None, f"no trace row {MA_BUMP_FRAMES_OFF - 1} frames after the bump at {first}")
    end_z = [end.players[i].pos[2] for i in range(4)]
    for i in others:
        expect(abs(end_z[i] - end_z[others[0]]) <= MA_BUMP_TOLERANCE,
               f"{MA_BUMP_FRAMES_OFF - 1} frames after the bump at {first} the tanks that did not hit a wall are not "
               f"together: {end_z}")
    offset = end_z[b] - sum(end_z[i] for i in others) / len(others)
    expect(abs(offset - MA_BUMP_OFFSET) <= MA_BUMP_TOLERANCE,
           f"the tank that bumped at {first} is {offset:.1f} units behind the others after {MA_BUMP_FRAMES_OFF} frames, "
           f"want {MA_BUMP_OFFSET:.0f}")
    return (f"same hash on {frames} frames; tank {b} bumped at frame {first}, only it moved back ({len(backs)} frames "
            f"with a tank moving back); {MA_BUMP_FRAMES_OFF} frames later it is {offset:.1f} units behind the three "
            f"that went on together")


# ---- #282: what each player gets in Andross' escape, and the rule the owner chose for it (2026-11-13, option A) ----
#
# In the escape after the brain (src/overlays/ovl_i6/fox_andross.c) an explosion within 500 of player 0 in x and z sets
# its shields to 0 and kills it 10 frames later whatever gInvincible says (Andross_AndExplosion_Update), and the exit's
# trigger ends the level only for player 0 (Andross_AndJamesTrigger_Update): both test gPlayer[0] alone. Each session
# here starts in Andross' second part at its checkpoint, which is the escape (SF64_COOP_JOIN_CHECKPOINT=1: the game's
# own restart there, Andross_801961AC), the pilots fly James' route (src/port/coop/test/pilot_andross.c), and
# src/port/coop/test/escape_probe.h puts an explosion or a trigger in reach of one player while every other player is
# out of it. The scenario checks the measurement (the cases ran, the cases on player 0 acted, both games equal) and
# the rule the owner chose on 2026-11-13 (#282, option A): the explosions hit every human, the exit stays player 0's.
#
# The rule for player 1 (CoopHits_AndrossExplosion, src/port/coop/game/hits.c), checked by w9_escape_rule:
#   miss1   an explosion 550 from player 1 and at least 510 from player 0: nobody is hit, no shields or lives change.
#   blast1  an explosion 450 from player 1, player 0 at least 510 away: player 1 gets the hit, shields 0, and goes down
#           (decision 0007 rule 4); player 0 is untouched and flies on; the life is spent when player 1 comes back
#           beside player 0, W9_ESCAPE_RETURN frames after it went down, with full shields.
#   exit1   the trigger 450 from player 1: no level complete, the exit is player 0's.
#   blast0  an explosion 450 from player 0, player 1 away: player 0 goes down and the level starts again (upstream);
#           player 1 gets no hit and loses no shields.
# gInvincible changes none of this, and that is meant: upstream writes player 0's shields to 0 itself, whatever the
# cheat says (the cheat only makes the damage of the two hits 0, Player_ApplyDamage), and the owner left that as it is
# (#282 question 2). The helper repeats upstream's writes for the other players, as the helpers of #136 and #272 repeat
# their tests (those go through Player_ApplyDamage alone, so the cheat makes their damage 0 for every player alike;
# this one writes the shields first, for every player alike). So with the cheat on player 1 goes down in an explosion
# exactly as player 0 does: one danger for every human, cheat or not.
W9_ESCAPE_PROBE = "escape.txt"  # in each game's run folder
# An explosion just out of player 1's reach, one on player 1, the trigger on player 1, an explosion on player 0.
W9_ESCAPE_CASES = ("miss1", "blast1", "exit1", "blast0")
W9_ESCAPE_RETURN = 150  # COOP_RETURN_FRAMES, src/port/coop/game/players.c: frames from a down to the return
W9_ESCAPE_FULL = 255  # Play_GetMaxShields without the team's upgrade: what a returning player holds
W9_ESCAPE_FRAMES = 7000  # lockstep frames: the escape, the cases, a restart at its checkpoint, the flight to the exit
W9_ESCAPE_MORE = 1500  # lockstep frames more for each player after the second: three more cases (#329)
W9_ESCAPE_KEEP = 510.0  # ESCAPE_KEEP in escape_probe.c: every other player at least this far from a case's object
# Two flying players nearer than W9_ESCAPE_APART on each axis fly in one another (#345: a returned player 3 flew within
# 16 of player 0 from frame 560 to the end of the escape, #329); a pass, as when one brakes out of another, is shorter
# than W9_ESCAPE_APART_FRAMES.
W9_ESCAPE_APART = 100.0
W9_ESCAPE_APART_FRAMES = 60
W9_ESCAPE_REACH = 500.0  # both objects act under this in x and in z
# (name, cases, gInvincible, start seeds): with the cases, with and without the cheat; then James' route alone, as #275
# flies it, once in each of the three mazes (Andross_80187C5C draws one; these seeds draw it from the checkpoint).
W9_ESCAPE_RUNS = (("cases_inv", W9_ESCAPE_CASES, True, None), ("cases_noinv", W9_ESCAPE_CASES, False, None),
                  ("route_c036b6c", (), True, None), ("route_c036310", (), True, "1,2,3,4,5,6"),
                  ("route_c03733c", (), True, "31,41,59,26,53,58"))
W9_ESCAPE_STATES = {"3": "active", "4": "down", "5": "u-turn", "6": "next", "7": "level complete"}


def w9_escape_rows(path):
    """The probe's lines as (kind, {key: value}, line): kind is the word after `escape`, or the key of its first pair."""
    rows = []
    if not path.exists():
        return rows
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        parts = line.split()
        if len(parts) < 2 or parts[0] != "escape":
            continue
        rows.append((parts[1].split("=", 1)[0], dict(p.split("=", 1) for p in parts[1:] if "=" in p), line))
    return rows


def w9_escape_together(rows, players):
    """[(i, j, frames, first frame)] for every pair of players that flew nearer than W9_ESCAPE_APART on each axis in
    the escape (level 9, all-range) on more than W9_ESCAPE_APART_FRAMES frames, from a game's trace rows (#345)."""
    found = []
    for i in range(players):
        for j in range(i + 1, players):
            near = [r.frame for r in rows if r.level == 9 and r.mode == player_trace.ALL_RANGE and len(r.players) > j
                    and all(not s.parked and s.state in player_trace.FLYING for s in (r.players[i], r.players[j]))
                    and abs(r.players[i].x - r.players[j].x) < W9_ESCAPE_APART
                    and abs(r.players[i].y - r.players[j].y) < W9_ESCAPE_APART
                    and abs(r.players[i].z - r.players[j].z) < W9_ESCAPE_APART]
            if len(near) > W9_ESCAPE_APART_FRAMES:
                found.append((i, j, len(near), near[0]))
    return found


def w9_escape_session(args, folder, cases, invincible, seeds=None, players=2):
    """One session from the escape's checkpoint to lockstep frame W9_ESCAPE_FRAMES, from SEEDS or `seeds`. Returns (the
    host's probe rows, frames compared). Fails when two pilots flew in one another (w9_escape_together)."""
    folder.mkdir(parents=True, exist_ok=True)
    both = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt",
            "SF64_COOP_LOCKSTEP_END": str(W9_ESCAPE_FRAMES), "SF64_COOP_ESCAPE_PROBE": W9_ESCAPE_PROBE}
    if cases:
        both["SF64_COOP_ESCAPE_CASES"] = ",".join(cases)
    both["SF64_COOP_LOCKSTEP_END"] = str(W9_ESCAPE_FRAMES + W9_ESCAPE_MORE * (players - 2))
    games = session(args, folder, both=both, config={"CVars": {"gInvincible": 1}} if invincible else None,
                    host_env={"SF64_COOP_JOIN_LEVEL": "9", "SF64_COOP_JOIN_PHASE": "1",
                              "SF64_COOP_JOIN_CHECKPOINT": "1",
                              **({"SF64_COOP_TEST_START_SEEDS": seeds} if seeds else {})}, clients=players - 1)
    try:
        wait_for(list(games), "done", args.level_seconds, "in Andross' escape")
    finally:
        for game in games:
            game.close()
    frames = compare_all(games)
    ours = w9_escape_rows(games[0].run / W9_ESCAPE_PROBE)
    same_trace(games, lambda game: [r[2] for r in w9_escape_rows(game.run / W9_ESCAPE_PROBE)], "probe logs")
    expect([r for r in ours if r[0] == "start"],
           "no escape: a build without SF64_COOP_JOIN_CHECKPOINT and src/port/coop/test/escape_probe.c (#282), or the "
           f"level never reached it in {W9_ESCAPE_FRAMES} frames")
    together = w9_escape_together(player_trace.parse(games[0].run / "trace.txt"), players)
    expect(not together, "pilots flew in one another in the escape: " + ", ".join(
        f"players {i} and {j} nearer than {W9_ESCAPE_APART:.0f} on each axis on {n} frames from frame {first}"
        for i, j, n, first in together))
    return ours, frames


def w9_escape_players(values):
    """{player: (least reach, most reach, shields before, least, after, states)} of a case line."""
    found = {}
    for key, value in values.items():
        if re.fullmatch(r"p\d", key):
            reach, shields, states = value.split(",", 2)
            found[int(key[1])] = (*[float(v) for v in reach.split("/")], *[int(v) for v in shields.split("/")],
                                  states)
    return found


def w9_escape_states(text):
    return ">".join(W9_ESCAPE_STATES.get(s, s) for s in text.split("-"))


def w9_escape_case_story(rows, name):
    """The line of case `name` as text; checks that it ran and kept the other players out of reach."""
    found = [v for k, v, _ in rows if k == "case" and v.get("case") == name and "target" in v]
    expect(found, f"case {name} never ran")
    v = found[0]
    target = int(v["target"])
    players = w9_escape_players(v)
    expect(v["lost"] == "0" or v["exit"] == "1", f"case {name} lost its object after {v['updates']} updates")
    for i, (least, _, _, _, _, _) in players.items():
        expect((i == target and not name.startswith("miss")) or least >= W9_ESCAPE_KEEP,
               f"case {name}: player {i} came {least:.0f} near the object")
    # A case whose object never came into its target's reach says nothing (#329): the probe found no place that kept
    # every other player out, and held the object 3000 away (`off`).
    expect(name.startswith("miss") or players[target][0] < W9_ESCAPE_REACH,
           f"case {name} was never in reach of player {target}: its object came {players[target][0]:.0f} near, "
           f"{v['off']} of {v['updates']} updates away from every player (the others fly too close to it)")
    text = []
    for i, (least, most, before, low, after, states) in sorted(players.items()):
        hit = "hit" if int(v["hit"]) & (1 << i) else "no hit"
        down = "down" if int(v["down"]) & (1 << i) else "not down"
        text.append(f"player {i} at {least:.0f} to {most:.0f}, shields {before}>{low}>{after}, {hit}, {down}, "
                    f"{w9_escape_states(states)}")
    return v, (f"{name} (frame {v['frame']}, {v['updates']} updates, {v['off']} away): exit {v['exit']}, lives "
               f"{v['lives']}; " + "; ".join(text))


def w9_escape_cases(players):
    """The cases for a session of more than two players (#329, #345): the explosion on player 0, then the three cases
    of player 1 on the last player, then an explosion on each player inside the pilots' row. The pilots fly James'
    route in a row, about 235 apart, and the probe needs a place 450 from its target and 510 from everyone else: there
    is one for a player at an end of the row and none for a player inside it (with four players the cases on player 2
    waited 3000 away for all 60 updates, `off=60`), so the pilots make room for a case (pilot_andross.c: every other
    player near its target brakes one burst). The explosion on player 0 comes first, not last as with two: a player
    that went down comes back beside player 0, its pilot flies to player 0's own waypoint, and with four games player
    3 then flew within 16 of player 0 for the rest of the escape, so an explosion on player 0 after its return had no
    place either. Player 0's down starts the escape again at its checkpoint, and the other cases run in that second
    escape."""
    return (("blast0",) + tuple(f"{kind}{players - 1}" for kind in ("miss", "blast", "exit"))
            + tuple(f"blast{i}" for i in range(1, players - 1)))


def w9_escape_rule(rows, name, values):
    """#282 option A for case `name` (the table above W9_ESCAPE_CASES; the digit of the name is the player the case
    is on, #329): what the players other than the control got. Returns text for the summary."""
    players = w9_escape_players(values)
    kind, target = name[:-1], int(name[-1])
    hit, down = int(values["hit"]), int(values["down"])
    before, after = (int(v) for v in values["lives"].split("/"))
    untouched = lambda i: not (hit | down) & (1 << i) and players[i][2] == players[i][3] == players[i][4]
    rest = [i for i in sorted(players) if i != target]
    if kind == "miss":
        expect(hit == 0 and down == 0 and all(untouched(i) for i in players) and before == after,
               f"{name}: an explosion out of everyone's reach hurt someone: hit {hit}, down {down}, lives "
               f"{before}/{after}, shields {[players[i][2:5] for i in sorted(players)]}")
        return "nobody hurt"
    if kind == "exit" and target != 0:
        expect(values["exit"] == "0",
               f"{name}: the trigger ended the level for player {target}; the exit is player 0's")
        return "no exit"
    if name == "blast0":
        hurt = [i for i in rest if hit & (1 << i) or players[i][2] != players[i][3]]
        expect(not hurt, f"{name}: player {', '.join(str(i) for i in hurt)}, out of reach, was hurt: hit {hit}, "
                         f"shields {[players[i][2:5] for i in hurt]}")
        return f"player {', '.join(str(i) for i in rest)} unhurt"
    if kind != "blast":
        return ""
    bit = 1 << target
    expect(hit & bit and down & bit and players[target][3] == 0,
           f"{name}: an explosion in reach of player {target} did not take it down (#282 option A): hit mask {hit}, "
           f"down mask {down}, its shields {players[target][2]}>{players[target][3]}>{players[target][4]}, states "
           f"{w9_escape_states(players[target][5])}")
    for i in rest:
        expect(untouched(i) and set(players[i][5].split("-")) <= {"3", "5"},
               f"{name}: player {i}, out of reach, did not fly on untouched: hit {hit}, down {down}, shields "
               f"{players[i][2:5]}, states {w9_escape_states(players[i][5])}")
    expect(before == after, f"{name}: the pool went {before} to {after} during the case; the life is spent at the "
                            "return, not at the crash (decision 0007 rule 4)")
    # The players' lines from the case before this one on: frames start again with an escape, and with more than two
    # players this case runs in the second (w9_escape_cases).
    at = next((n for n, (_, v, _) in enumerate(rows) if v is values), 0)
    since = max([n for n, (k, v, _) in enumerate(rows[:at]) if k == "start" or (k == "case" and "target" in v)],
                default=0)
    mine = [v for k, v, _ in rows[since:] if k == "player" and v["player"] == str(target)
            and int(v["frame"]) >= int(values["frame"]) and v.get("level") == "9"]
    went = next((v for v in mine if v["down"] == "1"), None)
    expect(went is not None, f"{name}: no line says player {target} is down")
    back = next((v for v in mine if int(v["frame"]) > int(went["frame"]) and v["down"] == "0"), None)
    expect(back is not None, f"{name}: player {target} never came back after its down at frame {went['frame']}")
    waited = int(back["frame"]) - int(went["frame"])
    expect(waited == W9_ESCAPE_RETURN and back["parked"] == "0" and back["state"] == "3"
           and int(back["shields"]) == W9_ESCAPE_FULL and int(back["lives"]) == before - 1,
           f"{name}: player {target} came back {waited} frames after its down (want {W9_ESCAPE_RETURN}), parked "
           f"{back['parked']}, state {back['state']}, shields {back['shields']} (want {W9_ESCAPE_FULL}), lives "
           f"{back['lives']} (want {before - 1})")
    return (f"player {target} down at frame {went['frame']}, back at {back['frame']} with shields {back['shields']}, "
            f"lives {before}>{back['lives']}")


def w9_escape_after_exit(rows):
    """What the players' lines say from the exit on: (exit row, [player lines after it])."""
    for n, (kind, values, _) in enumerate(rows):
        if kind == "exit" and values.get("case") == "-":
            return values, [v for k, v, _ in rows[n + 1:] if k == "player"]
    return None, []


def w9_escape_run(args, folder, name, cases, invincible, seeds, players=2):
    """One of W9_ESCAPE_RUNS: its summary text."""
    if cases and players > 2:
        cases = w9_escape_cases(players)
    rows, frames = w9_escape_session(args, folder, cases, invincible, seeds, players)
    starts = [v for k, v, _ in rows if k == "start"]
    ends = [v for k, v, _ in rows if k == "run_end"]
    text = [f"{name}: equal on {frames} frames, gInvincible {int(invincible)}, escapes started at "
            + ", ".join(f"{v['frame']} (lives {v['lives']}, trigger {v['trigger']})" for v in starts)]
    for case in cases:
        values, story = w9_escape_case_story(rows, case)
        text.append(story)
        if case.startswith("blast0"):
            expect(int(values["down"]) & 1, f"{case}, the control: player 0 did not go down in the explosion")
        if case.startswith("exit0"):
            expect(values["exit"] == "1", f"{case}, the control: the trigger did not end the level for player 0")
        text.append(f"{case} rule: {w9_escape_rule(rows, case, values)}")
    exit_row, after = w9_escape_after_exit(rows)
    expect(exit_row is not None, f"{name}: the pilots did not reach the exit in {W9_ESCAPE_FRAMES} frames; escapes "
                                 f"ended: {[(v['frame'], v['why']) for v in ends]}")
    final = [v for v in ends if v["why"] == "exit"][-1]
    text.append(f"exit at frame {exit_row['frame']} of escape {exit_row['run']}, its nearest explosion per player "
                f"{final['nearest']} (frames under {W9_ESCAPE_REACH:.0f}: {final['touch']})")
    later = [v for v in after if v["player"] != "0"]
    if later:
        text.append("then " + ", ".join(f"player {v['player']} at {v['frame']}: state {v['state']} cs {v['cs']} "
                                         f"parked {v['parked']} draw {v['draw']} level {v['level']}"
                                         for v in later[:4]))
    if not cases:
        expect(final["touch"].split(",")[0] == "0", f"{name}: James' route took player 0 into an explosion's reach")
    return " | ".join(text)


def sc_escape_look(args, folder, players=2):
    """#282: what each player gets in Andross' escape, and the rule the owner chose (option A): the explosions hit
    every human, the exit stays player 0's. Sessions start at the escape's checkpoint (SF64_COOP_JOIN_CHECKPOINT);
    pilots fly James' route; src/port/coop/test/escape_probe.h puts an explosion just out of player 1's reach, one in
    reach of player 1 (player 0 out of it), the exit's trigger in reach of player 1, then an explosion in reach of
    player 0, each for 60 of its updates, with gInvincible and without; then the route alone, once in each maze
    (--levels picks some of the sessions of W9_ESCAPE_RUNS). Checks: the cases ran with every other player out of
    reach; the rule (w9_escape_rule): nobody hurt out of reach, player 1 in reach goes down, costs a life of the pool
    at its return 150 frames later, player 0 flies on; the trigger does nothing for player 1; the explosion on player 0
    takes it down and leaves player 1 unhurt; the same with gInvincible; the pilots reached the exit, James' route
    kept player 0 out of every explosion's reach, hashes and probe logs equal."""
    lines, failed = [], []
    names = args.levels or [run[0] for run in W9_ESCAPE_RUNS]
    unknown = [name for name in names if name not in [run[0] for run in W9_ESCAPE_RUNS]]
    expect(not unknown, f"no session {', '.join(unknown)}; the choices are {', '.join(r[0] for r in W9_ESCAPE_RUNS)}")
    for name, cases, invincible, seeds in [run for run in W9_ESCAPE_RUNS if run[0] in names]:
        try:
            lines.append(w9_escape_run(args, folder / name, name, cases, invincible, seeds, players))
            print(f"        {lines[-1]}", flush=True)
        except (Fail, join_test.Fail) as failure:
            failed.append(f"{name}: {failure}")
            print(f"        FAILED {name}: {failure}", flush=True)
    expect(not failed, "; ".join(failed))
    return f"{len(lines)} sessions: " + " || ".join(lines)


# ---- #267: the session survives beyond its first level and its first three players (survive_gaps_*) ----
#
# Decision 0014 on more than Corneria and three games: a level that started again and is then flown to its end, the
# map and the level after it; a restart while the map is up; the game's own checkpoints in the other levels; Venom's
# jump; four players. The lockstep driver's places (lockstep_driver.h: L<n> the n-th level a game entered in a run, M<n>
# the n-th map) say where a bit is flipped or the input stops, and its `route` lines what each game holds there.

SURVIVE_GAPS_TAIL = 300  # frames of the level after the map, or after a jump, that have to hash alike
SURVIVE_GAPS_ON_MAP = 120  # frames into the map at which it goes wrong: well inside the map's 600 or so
SURVIVE_GAPS_REPLAY = 150000  # frames of the empty replay: longer than any run here, as a game leaves lockstep at its end
SURVIVE_GAPS_ROUTE_FIELDS = ("state", "level", "phase", "mission", "planets", "mission_hits", "medals", "team", "paths",
                             "total", "clear", "status", "lives", "save")
SURVIVE_GAPS_ENDING = 8  # GSTATE_ENDING
SURVIVE_GAPS_GAME_OVER = 5  # GSTATE_GAME_OVER


def survive_gaps_routes(game, run=None):
    """The `route` lines of a game's lockstep report (lockstep_driver.h), of run `run` or of all runs."""
    return [r for r in join_test.said(game.sync(), "route") if run is None or r["run"] == str(run)]


def survive_gaps_route_state(route):
    """What a route line says of the campaign and the save, without where and when it was taken."""
    return {key: route[key] for key in SURVIVE_GAPS_ROUTE_FIELDS}


def survive_gaps_route_change(before, after):
    """The fields of two route lines that differ, as a short text."""
    return ", ".join(key for key in SURVIVE_GAPS_ROUTE_FIELDS if before[key] != after[key]) or "nothing"


def survive_gaps_run_frames(game, run):
    """How many lockstep frames of run `run` a game's lockstep log holds; 0 before that run began."""
    lines = game.sync_log.read_text(encoding="utf-8").splitlines() if game.sync_log.exists() else []
    marks = [i for i, line in enumerate(lines) if line.startswith("# run ")]
    starts = [0] + [i + 1 for i in marks]
    ends = marks + [len(lines)]
    return ends[run - 1] - starts[run - 1] if len(starts) >= run else 0


def survive_gaps_watch(games, done, seconds, what, again_max=None):
    """Until done() is true. Fails as soon as a game is gone, a session ended, or a level started again more often than
    again_max: then nothing that is waited for can come."""
    deadline = time.monotonic() + seconds
    while not done():
        for game in games:
            expect(game.proc.poll() is None, f"{game.name} ended with code {game.proc.returncode} {what}")
            ended = [line for _, _, line in game.report() if line.startswith("ended")]
            expect(not ended, f"{game.name}'s session ended {what}: {ended[0][:300] if ended else ''}")
            again = len(join_test.said(game.sync(), "again"))
            expect(again_max is None or again <= again_max,
                   f"{game.name}: the level started again {again} times {what}, want at most {again_max}")
        expect(time.monotonic() < deadline, f"nothing after {seconds:.0f} s {what}")
        time.sleep(1)


def survive_gaps_compare(games, run, frames=None):
    """The hash logs and lockstep logs of run `run` are equal on every game from that run's frame 0: on `frames` frames,
    or on all that the shortest log holds of the run. Returns the frames compared."""
    names, ours = survive_run_rows(games[0], run)
    logs = survive_run_log(games[0], run)
    counted = None
    for other in games[1:]:
        _, theirs = survive_run_rows(other, run)
        theirs_log = survive_run_log(other, run)
        n = frames if frames is not None else min(len(ours), len(theirs), len(logs), len(theirs_log))
        expect(min(len(ours), len(theirs), len(logs), len(theirs_log)) >= n,
               f"run {run}: only {min(len(ours), len(theirs))} hash rows and {min(len(logs), len(theirs_log))} lockstep "
               f"frames of {games[0].name} and {other.name}, want {n}")
        difference = join_test.first_difference(names, ours[:n], theirs[:n])
        expect(difference is None, f"run {run}: the hash logs of {games[0].name} and {other.name} differ at {difference}")
        for i in range(n):
            expect(logs[i] == theirs_log[i], f"run {run}: the lockstep logs of {games[0].name} and {other.name} differ at "
                                             f"frame {i}: {logs[i]} against {theirs_log[i]}")
        counted = n if counted is None else min(counted, n)
    return counted


def survive_gaps_same_routes(games, run, places):
    """Every game wrote the same `route` lines in run `run`, at `places` in that order. Returns the host's."""
    ours = survive_gaps_routes(games[0], run)
    expect([r["place"] for r in ours] == places, f"run {run}: {games[0].name} was at {[r['place'] for r in ours]}, want "
                                                  f"{places}")
    for other in games[1:]:
        theirs = survive_gaps_routes(other, run)
        for a, b in zip(ours, theirs):
            expect(a == b, f"run {run}, {a['place']}: {games[0].name} and {other.name} hold different routes: "
                           f"{survive_gaps_route_change(a, b)}")
        expect(len(theirs) == len(ours), f"run {run}: {other.name} was at {[r['place'] for r in theirs]}")
    return ours


def survive_gaps_first_differences(games, pokes):
    """#189's line for each flipped bit (frames `pokes`, players 1 and 2): once in each game's own co-op log, the same
    in all games. Returns the lines."""
    found = []
    for poke in pokes:
        needle = f"first difference at frame {poke}, players 1 and 2: "
        texts = set()
        for game in games:
            own = coop_logs(game)[player_of(game)]
            lines = [line.format() for line in coop_log.read_lines(own, player_of(game)) if needle in line.format()]
            expect(len(lines) == 1, f"{game.name}'s co-op log says `{needle}` {len(lines)} times")
            texts.add(lines[0].split(needle, 1)[1])
        expect(len(texts) == 1, f"the games wrote different lines for frame {poke}: {sorted(texts)}")
        found.append(texts.pop())
    return found


def sc_survive_gaps_route(args, folder):
    """#267 item 1: a level that started again is flown to its end, then the map and the next level, twice: once in
    the session's first level and once in the level after the map, which the session starts again with the route it
    carries. Pilots fly (lockstep_driver.h), with gInvincible on but in Corneria as tools/coop/campaign.py has it, set on
    the same frame of every game. A bit of player 2 is flipped on the client in Corneria (run 1), so Corneria starts
    again (run 2) and is flown to the map and into the next level, where a second bit is flipped 200 frames in; that
    level starts again (run 3) and is flown to its end, the map and SURVIVE_GAPS_TAIL frames of the level after.
    Every frame of runs 2 and 3 up to the flipped bit is equal, the `route` lines (what the map and the next level read:
    mission number, planets, medals, paths, total hits, clear flags, lives and the save's progress) are equal on both
    games at every level and map, and each level that started again began with the route and the save it was first
    entered with."""
    folder.mkdir(parents=True, exist_ok=True)
    env = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt", "SF64_COOP_LOCKSTEP_END": "900000",
           "SF64_COOP_LOCKSTEP_ROUTE": "1", "SF64_COOP_LOCKSTEP_CAMPAIGN_CHEATS": "1"}
    pokes = f"1:L1:{JOIN_FRAME + 300},2:L2:200"
    games = session(args, folder, both=env, replay_frames=SURVIVE_GAPS_REPLAY,
                    client_envs=[{"SF64_COOP_LOCKSTEP_POKE_AT": pokes, "SF64_COOP_HASH_POKE_PLAYER": "1"}])
    host, client = games

    def next_level_flown():
        after = [r for r in survive_gaps_routes(host, 3) if r["place"] == "L2"]
        return bool(after) and survive_gaps_run_frames(host, 3) >= int(after[0]["frame"]) + SURVIVE_GAPS_TAIL

    try:
        survive_gaps_watch(games, next_level_flown, 2 * args.level_seconds,
                           "on the way through two restarts, two levels and two maps", again_max=2)
        time.sleep(2)
    finally:
        for game in games:
            game.close()
    poked = join_test.said(client.sync(), "poke_at")
    expect([(p["run"], p["place"]) for p in poked] == [("1", "L1"), ("2", "L2")] and poked[0]["level"] == "0" and
           poked[1]["level"] != "0", f"the bits were not flipped in Corneria and in the level after the map: {poked}")
    poke1, poke2, level2 = int(poked[0]["frame"]), int(poked[1]["frame"]), int(poked[1]["level"])
    for game in games:
        starts = join_test.said(game.report(), "level_start")
        expect([(v["run"], v["level"]) for v in starts] == [("1", "0"), ("2", "0"), ("3", str(level2))],
               f"{game.name}: level starts {[(v['run'], v['level']) for v in starts]}, want Corneria twice, then "
               f"level {level2}")
        # A client hears of a desync twice: from its own check and from the host (SESSION_RECOVER).
        recover = join_test.said(game.report(), "recover")
        expect(len(recover) >= 2 and all(int(v["reason"]) == SURVIVE_REASONS["desync"] for v in recover),
               f"{game.name}: recover {recover}")
        overs = [int(v["frame"]) for v in join_test.said(game.sync(), "over")]
        expect(len(overs) == 2 and poke1 <= overs[0] <= poke1 + DESYNC_SEEN_WITHIN and
               poke2 <= overs[1] <= poke2 + DESYNC_SEEN_WITHIN, f"{game.name}: lockstep stopped at {overs}, the bits "
                                                                f"were flipped at {poke1} and {poke2}")
        expect(len(own_reports(game)) == 2, f"{game.name} wrote {len(own_reports(game))} desync reports, want 2")
        first, second, third = (survive_level_values(game, run) for run in (1, 2, 3))
        expect(second == first, f"{game.name}: Corneria did not start again from the session's own level start")
        expect(third[SURVIVE_MISSION_NUMBER] == 1 and third[SURVIVE_TOTAL_HITS] > 0 and
               not any(third[SURVIVE_CHECKPOINT_FLAG:]),
               f"{game.name}: level start 3 holds mission number {third[SURVIVE_MISSION_NUMBER]}, total hits "
               f"{third[SURVIVE_TOTAL_HITS]}, checkpoint {third[SURVIVE_CHECKPOINT_FLAG:]}")
        for run, level in ((2, 0), (3, level2)):
            began = survive_run_state(game, run)
            expect(began["level"] == level and began["load"] == 0 and began["path"] == 0 and began["hits"] == 0,
                   f"{game.name}: run {run} did not begin at the start of level {level}: {began}")
    expect(len(join_test.said(host.report(), "recover")) == 2, f"host: {join_test.said(host.report(), 'recover')}")
    expect(survive_level_values(host, 3) == survive_level_values(client, 3), "the games took different level starts")
    survive_gaps_same_routes(games, 1, ["L1"])
    run2 = survive_gaps_same_routes(games, 2, ["L1", "M1", "L2"])
    run3 = survive_gaps_same_routes(games, 3, ["L1", "M1", "L2"])
    run1 = survive_gaps_routes(host, 1)
    expect(survive_gaps_route_state(run2[0]) == survive_gaps_route_state(run1[0]),
           f"Corneria started again with another route: {survive_gaps_route_change(run1[0], run2[0])}")
    expect(survive_gaps_route_state(run3[0]) == survive_gaps_route_state(run2[2]),
           f"level {level2} started again with another route than it was entered with: "
           f"{survive_gaps_route_change(run2[2], run3[0])}")
    expect(run3[1]["mission"] != run2[1]["mission"] or run3[1]["save"] != run2[1]["save"],
           "the map after the second level holds what the map after Corneria held")
    frames2 = survive_gaps_compare(games, 2, poke2)
    frames3 = survive_gaps_compare(games, 3)
    expect(frames3 >= int(run3[2]["frame"]) + SURVIVE_GAPS_TAIL, f"run 3: {frames3} frames compared")
    lines = survive_gaps_first_differences(games, [poke1, poke2])
    no_more = [r for r in survive_gaps_routes(host) if int(r["run"]) > 3]
    expect(not no_more, f"a fourth run: {no_more[:1]}")
    return (f"Corneria parted at {poke1} and started again from the session's level start (run 2); pilots flew it to "
            f"the map (frame {run2[1]['frame']}) and into level {level2} ({run2[2]['frame']}), which parted at "
            f"{poke2} and started again (run 3) with mission number {run3[0]['mission']} and {run3[0]['total']} total "
            f"hits; flown to the map ({run3[1]['frame']}) and into level {run3[2]['level']} ({run3[2]['frame']}). Equal "
            f"on {frames2} frames of run 2 and {frames3} of run 3; the route lines equal on both games at all 7 places; "
            f"each level that started again began with the route and save of its first entry; the map after Corneria "
            f"changed {survive_gaps_route_change(run2[0], run2[1])}; `{lines[1]}`")


def survive_gaps_map_session(args, folder, client_env):
    """Pilots fly Corneria to the map, where client_env makes the client go wrong, and the level starts again. Returns
    the two games, stopped once both flew SURVIVE_FRAMES frames of the level that started again."""
    folder.mkdir(parents=True, exist_ok=True)
    env = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt",
           "SF64_COOP_LOCKSTEP_END": str(SURVIVE_FRAMES), "SF64_COOP_LOCKSTEP_ROUTE": "1"}
    games = session(args, folder, both=env, client_envs=[client_env])
    try:
        survive_gaps_watch(games, lambda: all(join_test.said(g.sync(), "again") for g in games), args.level_seconds,
                           "before the level started again from the map", again_max=1)
        survive_wait(games, "done", 2, 600, "in the level that started again")
        survive_no_end(games)
        time.sleep(2)
    finally:
        for game in games:
            game.close()
    return games


def survive_gaps_map_check(games):
    """What a restart from the map has to show on both games: Corneria again from the session's own level start, with
    the route and the save it began with, equal on its first SURVIVE_FRAMES frames. Returns (frames, the change the map
    had made to the route)."""
    host, client = games
    for game in games:
        starts = join_test.said(game.report(), "level_start")
        expect([(v["run"], v["level"]) for v in starts] == [("1", "0"), ("2", "0")],
               f"{game.name}: level starts {[(v['run'], v['level']) for v in starts]}, want Corneria twice")
        expect(survive_level_values(game, 2) == survive_level_values(game, 1),
               f"{game.name}: Corneria did not start again from the session's own level start")
        began = survive_run_state(game, 2)
        expect(began["level"] == 0 and began["load"] == 0 and began["path"] == 0 and began["hits"] == 0,
               f"{game.name}: run 2 did not begin at Corneria's start: {began}")
    expect(not join_test.said(host.report(), "restart_at_checkpoint"), "the host took a checkpoint on the map")
    run1 = survive_gaps_same_routes(games, 1, ["L1", "M1"])
    run2 = survive_gaps_same_routes(games, 2, ["L1"])
    expect(survive_gaps_route_state(run2[0]) == survive_gaps_route_state(run1[0]),
           f"Corneria started again with another route than it began with: {survive_gaps_route_change(run1[0], run2[0])}")
    return survive_compare(games, 2, SURVIVE_FRAMES), survive_gaps_route_change(run1[0], run1[1])


def trace_entry_jumps(game):
    """#276: the player trace (SF64_COOP_TRACE) writes players only from Play_Init on, which sets the frame count to 0.
    Entering a level, gPlayer points for a few frames (PLAY_STANDBY) into memory Game_SetGameState freed
    (src/engine/fox_game.c:95-118); a line written then shows as a jump of the frame count that is not to 0. Returns
    those jumps as (frame, next frame); a pause repeats a frame."""
    frames = [int(line.split()[0].split("=")[1]) for line in
              (game.run / "trace.txt").read_text(encoding="utf-8", errors="replace").splitlines()
              if line.startswith("frame=")]
    return [(a, b) for a, b in zip(frames, frames[1:]) if b not in (a, a + 1, 0)]


def sc_survive_gaps_map(args, folder):
    """#267 item 2: the games part while the map is up. Pilots fly Corneria to the map; SURVIVE_GAPS_ON_MAP frames into
    it a bit is flipped on the client (the hash's own target, the last actor slot, which the map hashes too). Decision
    0014 item 2 says the level the team last entered: both games take a level start for Corneria, the session's own,
    so the map's changes to the route and the save are dropped, and the level is equal from its frame 0 on."""
    games = survive_gaps_map_session(args, folder, {"SF64_COOP_LOCKSTEP_POKE_AT": f"1:M1:{SURVIVE_GAPS_ON_MAP}"})
    host, client = games
    poked = join_test.said(client.sync(), "poke_at")
    expect(len(poked) == 1 and poked[0]["place"] == "M1" and int(poked[0]["state"]) == MAP,
           f"the bit was not flipped on the map: {poked}")
    poke = int(poked[0]["frame"])
    for game in games:
        over = int(join_test.said(game.sync(), "over")[0]["frame"])
        expect(poke <= over <= poke + DESYNC_SEEN_WITHIN, f"{game.name}: lockstep stopped at {over}, poke at {poke}")
        recover = join_test.said(game.report(), "recover")
        expect(recover and all(int(v["reason"]) == SURVIVE_REASONS["desync"] for v in recover),
               f"{game.name}: recover {recover}")
    expect(len(join_test.said(host.report(), "recover")) == 1, f"host: {join_test.said(host.report(), 'recover')}")
    parted = next(line for _, _, line in host.report() if line.startswith("parted"))
    said = parted.split("text=", 1)[1].split(" A report", 1)[0][:160]
    # #276: the place is the map, not the level flown before it, whose number the map still holds
    expect(f"out of step at frame {poke} of the map:" in parted, f"the text does not name the map: `{said}`")
    frames, changed = survive_gaps_map_check(games)
    for game in games:  # Corneria entered again from the map
        jumps = trace_entry_jumps(game)
        expect(not jumps, f"{game.name}: the player trace wrote lines while the level was entered: {jumps[:3]}")
    line = survive_first_difference(games, poke)  # one report each: none in the level that started again
    return (f"bit flipped {SURVIVE_GAPS_ON_MAP} frames into the map (frame {poke}): `{said}`; both games took level "
            f"start 2 for Corneria, the session's own, began it with the route it began with (the map had changed "
            f"{changed}) and hash alike on its first {frames} frames; `{line}`")


def sc_survive_gaps_map_lost(args, folder):
    """#267 item 2, a lost player: the client stops sending input SURVIVE_GAPS_ON_MAP frames into the map after
    Corneria, with its connection up (as `stall`). The host drops it as a lost player with its slot kept, the client
    sees the host close and comes back with the session id, and Corneria starts again for both from the session's own
    level start, as after a desync on the map."""
    games = survive_gaps_map_session(args, folder, {"SF64_COOP_LOCKSTEP_MUTE_AT": f"1:M1:{SURVIVE_GAPS_ON_MAP}"})
    host, client = games
    muted = join_test.said(client.sync(), "mute_at")
    expect(len(muted) == 1 and int(muted[0]["state"]) == MAP, f"the input did not stop on the map: {muted}")
    mute = int(muted[0]["frame"])
    over = int(join_test.said(host.sync(), "over")[0]["frame"])
    expect(mute <= over <= mute + 2 * INPUT_DELAY, f"the host ran to frame {over}, input stopped at {mute}")
    parted = [line for _, _, line in host.report() if line.startswith("parted")]
    expect(parted and "reason=2" in parted[0] and "stopped sending input" in parted[0], f"host: {parted}")
    left = join_test.said(host.report(), "left")
    expect(left and left[0]["away"] == "1", f"host: the slot of the player it dropped was not kept: {left}")
    recover = [line for _, _, line in host.report() if line.startswith("recover")]
    expect(recover and "Player 2 lost the connection" in recover[0], f"host: {recover}")
    back = [v for v in join_test.said(client.report(), "joined") if v.get("rejoined") == "1"]
    expect(len(back) == 1 and back[0]["player"] == "1", f"the client did not come back as player 2: {back}")
    for game in games:
        expect(survive_starts(game) == [(1, "Fox,Falco,-,-"), (2, "Fox,Falco,-,-")],
               f"{game.name}: level starts {survive_starts(game)}")
    frames, changed = survive_gaps_map_check(games)
    no_desync(games)
    return (f"input stopped {SURVIVE_GAPS_ON_MAP} frames into the map (frame {mute}); the host stopped at {over}, kept "
            f"player 2's slot, the client came back with the session id, both took Corneria's own level start again, "
            f"began it with the route it began with (the map had changed {changed}) and hash alike on its first "
            f"{frames} frames")


def sc_survive_gaps_four(args, folder):
    """#267 item 4, decision 0014 items 1 and 3 with four players: a lost connection starts the level again for those
    who are there once the host has waited 15 s. Four games in a level; one is killed (its connection is gone for good),
    and the level starts again for the three who stay, without it; then a second is killed, and it starts again for the
    two who are left. Each run is equal on every game that took it, on its first JOIN_FRAME + 300 frames."""
    folder.mkdir(parents=True, exist_ok=True)
    feed = folder / "feed.txt"
    end = JOIN_FRAME + 300
    write_feed(feed, 3 * SHORT_FRAMES, sway)
    env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(end)}
    games = session(args, folder, both=env, clients=3)
    host, a, b, c = games
    try:
        wait_for(list(games), "done", 900, "with four players")
        c.stop(kill=True)
        survive_wait([host, a, b], "again", 1, SURVIVE_AGAIN_SECONDS, "after the first player was lost")
        survive_wait([host, a, b], "done", 2, 900, "in the level that started again for three")
        b.stop(kill=True)
        survive_wait([host, a], "again", 2, SURVIVE_AGAIN_SECONDS, "after the second player was lost")
        survive_wait([host, a], "done", 3, 900, "in the level that started again for two")
        survive_no_end([host, a])
    finally:
        for game in games:
            game.close()
    roster = survive_starts(host)[0][1].split(",")
    expect(sorted(roster) == ["Falco", "Fox", "Peppy", "Slippy"], f"the first level start's roster is {roster}")
    three, two = list(roster), list(roster)
    three[player_of(c) - 1] = "-"
    two[player_of(c) - 1] = two[player_of(b) - 1] = "-"
    want = [(1, ",".join(roster)), (2, ",".join(three)), (3, ",".join(two))]
    for game in (host, a):
        expect(survive_starts(game) == want, f"{game.name}: level starts {survive_starts(game)}, want {want}")
    expect(survive_starts(b) == want[:2], f"{b.name}: level starts {survive_starts(b)}, want {want[:2]}")
    recover = [line for _, _, line in host.report() if line.startswith("recover")]
    for i, lost in enumerate((c, b)):
        expect(len(recover) > i and "reason=1" in recover[i] and
               f"Player {player_of(lost)} lost the connection. Waiting for it to come back (15 s)" in recover[i],
               f"host: {recover}")
    gone = [v for v in join_test.said(host.report(), "left") if v["away"] == "0"]
    expect(len(gone) == 2, f"host: {len(gone)} players gone for good after the wait, want 2: "
                           f"{join_test.said(host.report(), 'left')}")
    frames1 = survive_compare(list(games), 1, end)
    frames2 = survive_compare([host, a, b], 2, end)
    frames3 = survive_compare([host, a], 3, end)
    no_desync([host, a])
    return (f"four games ({','.join(roster)}): player {player_of(c)} lost, the level started again for three "
            f"({want[1][1]}), then player {player_of(b)} lost and it started again for two ({want[2][1]}); equal on "
            f"{frames1} frames with four, {frames2} with three and {frames3} with two")


# Levels with a checkpoint of their own, found in the code and the level object tables of the US 1.0 ROM (#267,
# NOTES.md): (LevelId, phase, frame cap of the level, what the checkpoint is). A rails ring is OBJ_ITEM_CHECKPOINT at
# that index of the level's table (ItemCheckpoint_Update, src/engine/fox_enmy.c:2508); all-range: gAllRangeCheckpoint.
SURVIVE_GAPS_LEVELS = {
    "corneria": (0, 0, 26000, "ring, object 369"),
    "meteo": (1, 0, 26000, "ring, object 479"),
    "sector_x": (2, 0, 26000, "ring, object 275"),
    "area_6": (3, 0, 40000, "ring, object 250"),
    "sector_y": (5, 0, 36000, "ring, object 215"),
    "venom_1": (6, 0, 26000, "ring, object 1164"),
    "solar": (7, 0, 26000, "ring, object 92"),
    "zoness": (8, 0, 26000, "ring, object 271"),
    "macbeth": (11, 0, 26000, "ring, object 313"),
    "titania": (12, 0, 60000, "ring, object 350"),
    "aquas": (13, 0, 26000, "ring, object 189"),
    "katina": (16, 0, 26000, "the Saucerer's arrival, src/overlays/ovl_i4/fox_ka.c:943"),
    "bolse": (17, 0, 40000, "the core's shield down, src/overlays/ovl_i4/fox_bo.c:385 and :309"),
    "andross": (9, 1, 26000, "the brain's arrival, src/overlays/ovl_i6/fox_andross.c:1084"),
}


# What runs without --levels: every level the pilots take to its end from the checkpoint, the rails with their own
# ring put where player 2 flies. Andross' second part runs with --levels andross: there the pilots run out of lives in
# the brain fight (2026-11-12).
SURVIVE_GAPS_DEFAULT = [f"{name}@ring" for name in ("corneria", "meteo", "sector_x", "area_6", "sector_y", "venom_1",
                                                      "solar", "zoness", "macbeth", "titania", "aquas")] + ["katina",
                                                                                                             "bolse"]


def survive_gaps_checkpoint_in(args, folder, name):
    """One level of survive_gaps_checkpoints. Returns its line. `<level>@ring`: the level's own checkpoint ring is put
    across the path where player 2 flies (SF64_COOP_LOCKSTEP_RING_TO, its depth unchanged), as the pilot does not steer
    for rings: the checkpoint is still the level's own, at its object index and path. `<level>@testring`: a ring the
    driver makes in front of player 2 once the level has loaded 40 objects (item kind 3, as survive_checkpoint), which
    builds from before RING_TO have too (a run against the reference build)."""
    name, _, how = name.partition("@")
    level, phase, cap, what = SURVIVE_GAPS_LEVELS[name]
    if how == "ring":
        what = f"{what}, put where player 2 flies"
    elif how == "testring":
        what = f"a test ring from frame {JOIN_FRAME + 1000}"
    cvars = {} if name == "corneria" else {"gInvincible": 1}  # as tools/coop/campaign.py flies a level
    if name in ("zoness", "andross"):
        cvars["gInfiniteBombs"] = 1
    folder.mkdir(parents=True, exist_ok=True)
    env = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt", "SF64_COOP_LOCKSTEP_END": str(cap),
           "SF64_COOP_LOCKSTEP_ROUTE": "1"}
    if how == "ring":
        env["SF64_COOP_LOCKSTEP_RING_TO"] = "1"
    elif how == "testring":
        env["SF64_COOP_LOCKSTEP_ITEM"] = f"{JOIN_FRAME + 1000}:1:{SURVIVE_ITEM_CHECKPOINT}"
    games = session(args, folder, both=env, config={"CVars": cvars} if cvars else None, replay_frames=SURVIVE_GAPS_REPLAY,
                    host_env={"SF64_COOP_JOIN_LEVEL": str(level), "SF64_COOP_JOIN_PHASE": str(phase)},
                    client_envs=[{"SF64_COOP_LOCKSTEP_POKE_AFTER": "300", "SF64_COOP_HASH_POKE_PLAYER": "1"}])
    host, client = games

    def left_routes(run):
        # The map, or another level (a jump); not the same level set up again inside itself (Andross' brain, frame
        # 977 of a run: one frame of PLAY_INIT).
        return [r for r in survive_gaps_routes(host, run) if r["place"].startswith("M") or
                (r["place"] != "L1" and (r["level"], r["phase"]) != (str(level), str(phase)))]

    def run1_over():
        left = left_routes(1)
        expect(not left, f"{name}: the level ended at frame {left[0]['frame'] if left else 0} without a checkpoint")
        expect(not join_test.said(host.sync(), "done"), f"{name}: no checkpoint in {cap} frames")
        return all(join_test.said(g.sync(), "again") for g in games)

    def run2_left():
        # The map, the level a jump goes to, or what follows Andross: the ending.
        expect(len(join_test.said(host.sync(), "done")) < 2, f"{name}: the level did not end in {cap} frames of run 2")
        left = left_routes(2)
        if left:
            return survive_gaps_run_frames(host, 2) >= int(left[0]["frame"]) + 60
        rows = survive_run_log(host, 2) if survive_gaps_run_frames(host, 2) else []
        ending = [i for i, row in enumerate(rows) if row.split()[1] == str(SURVIVE_GAPS_ENDING)]
        return bool(ending) and len(rows) >= ending[0] + 60

    try:
        survive_gaps_watch(games, run1_over, args.level_seconds, f"in {name} before the checkpoint", again_max=1)
        survive_gaps_watch(games, run2_left, args.level_seconds, f"in {name} after the checkpoint", again_max=1)
        time.sleep(2)
    finally:
        for game in games:
            game.close()
    reached = [v for v in join_test.said(host.sync(), "checkpoint") if v["run"] == "1"]
    expect(reached, f"{name}: no checkpoint")
    poke = int(reached[0]["frame"]) + 300  # SF64_COOP_LOCKSTEP_POKE_AFTER: after the first checkpoint
    # The level start carries the checkpoint the host held when the games parted: the last one before the bit.
    before = [v for v in reached if int(v["frame"]) <= poke]
    theirs = [v for v in join_test.said(client.sync(), "checkpoint") if v["run"] == "1"][:len(before)]
    expect(theirs == before, f"{name}: the games reached different checkpoints: {before}, {theirs}")
    checkpoint = before[-1]
    mode = 0 if int(checkpoint["load"]) != 0 else 1
    line = survive_check_checkpoint(games, checkpoint, poke, level, mode, saved_hits=name != "andross")
    frames = survive_gaps_compare(games, 2)
    left = left_routes(2)
    # Out of lives, the game goes to its game over and on to the map: that is no end of the level.
    over = [i for i, row in enumerate(survive_run_log(host, 2)) if row.split()[1] == str(SURVIVE_GAPS_GAME_OVER)]
    expect(not over, f"{name} ({what}): the restart held, {line}, equal on all {frames} frames; but the team ran out of "
                     f"lives at frame {over[0] if over else 0} of run 2 (game over): the pilot did not end the level")
    end = (f"the map at frame {left[0]['frame']}" if left and left[0]["place"].startswith("M") else
           f"level {left[0]['level']} (a jump) at frame {left[0]['frame']}" if left else "the ending")
    return f"{name}{'@' + how if how else ''} ({what}): {line}; run 2 flew on to {end}, equal on all {frames} frames"


def sc_survive_gaps_checkpoints(args, folder):
    """#267 item 3: a restart from the game's own checkpoint in the levels beyond Corneria's rails (--levels, default
    SURVIVE_GAPS_DEFAULT; the names are those of SURVIVE_GAPS_LEVELS). Pilots fly the level from its start (gInvincible
    on but in Corneria, gInfiniteBombs in Zoness and Andross, as tools/coop/campaign.py); 300 frames after the first
    checkpoint a bit of player 2 is flipped on the client. Both games take a level start at the host's checkpoint, begin
    there as after a death with no life taken (survive_check_checkpoint), and fly on to the level's end, the map or the
    level a jump goes to (a game over is no end): equal on every frame of that run. One session per level; the failures
    are named together. `<level>@ring` and `<level>@testring`: survive_gaps_checkpoint_in."""
    names = args.levels or SURVIVE_GAPS_DEFAULT
    unknown = [name for name in names if name.partition("@")[0] not in SURVIVE_GAPS_LEVELS or
               name.partition("@")[2] not in ("", "ring", "testring")]
    expect(not unknown, f"no level {', '.join(unknown)}; the choices are {', '.join(SURVIVE_GAPS_LEVELS)}")
    lines, failed = [], []
    for name in names:
        try:
            lines.append(survive_gaps_checkpoint_in(args, folder / name, name))
            print(f"        {lines[-1]}", flush=True)
        except (Fail, join_test.Fail) as failure:
            failed.append(f"{name}: {failure}")
            print(f"        FAILED {name}: {failure}", flush=True)
    expect(not failed, "; ".join(failed))
    return f"{len(lines)} levels: " + " | ".join(lines)


def sc_survive_gaps_venom_jump(args, folder):
    """#267 item 3, Venom 2's second part: Venom 1 ends with a jump into it (gNextGameState with Venom 2, phase 2,
    src/overlays/ovl_i1/fox_ve1.c:2521), and the host takes its restart point there (CoopLevelStart_Entering), which no
    scenario had run. Pilots fly Venom 1 (gInvincible on both); 60 frames into the second part a bit is flipped on the
    client (the last actor slot: the player poke shows only for a player in flight). Both games take a level start for
    Venom 2, phase 2, begin it as the jump did, with the route it was entered with, and fly on into the level it jumps
    to: equal on every frame of that run."""
    folder.mkdir(parents=True, exist_ok=True)
    env = {"SF64_COOP_LOCKSTEP_PILOT": "1", "SF64_COOP_PILOT_LOG": "pilot-log.txt", "SF64_COOP_LOCKSTEP_END": "60000",
           "SF64_COOP_LOCKSTEP_ROUTE": "1"}
    games = session(args, folder, both=env, config={"CVars": {"gInvincible": 1}}, replay_frames=SURVIVE_GAPS_REPLAY,
                    host_env={"SF64_COOP_JOIN_LEVEL": "6"}, client_envs=[{"SF64_COOP_LOCKSTEP_POKE_AT": "1:L2:60"}])
    host, client = games

    def next_level_flown():
        after = [r for r in survive_gaps_routes(host, 2) if r["place"] == "L2"]
        return bool(after) and survive_gaps_run_frames(host, 2) >= int(after[0]["frame"]) + SURVIVE_GAPS_TAIL

    try:
        survive_gaps_watch(games, next_level_flown, 2 * args.level_seconds, "through Venom 1, its jump and a restart",
                           again_max=1)
        time.sleep(2)
    finally:
        for game in games:
            game.close()
    poked = join_test.said(client.sync(), "poke_at")
    expect(len(poked) == 1 and poked[0]["place"] == "L2" and poked[0]["level"] == "19",
           f"the bit was not flipped in Venom 2's second part: {poked}")
    poke = int(poked[0]["frame"])
    entering = join_test.said(host.report(), "entering")
    expect([(v["level"], v["phase"]) for v in entering][:1] == [("19", "2")],
           f"the host took no restart point at the jump: {entering}")
    for game in games:
        starts = join_test.said(game.report(), "level_start")
        expect([(v["run"], v["level"], v["phase"]) for v in starts] == [("1", "6", "0"), ("2", "19", "2")],
               f"{game.name}: level starts {[(v['run'], v['level'], v['phase']) for v in starts]}")
        over = int(join_test.said(game.sync(), "over")[0]["frame"])
        expect(poke <= over <= poke + DESYNC_SEEN_WITHIN, f"{game.name}: lockstep stopped at {over}, poke at {poke}")
    expect(survive_level_values(host, 2) == survive_level_values(client, 2), "the games took different level starts")
    run1 = survive_gaps_same_routes(games, 1, ["L1", "L2"])
    run2 = survive_gaps_same_routes(games, 2, ["L1", "L2"])
    expect(survive_gaps_route_state(run2[0]) == survive_gaps_route_state(run1[1]),
           f"Venom 2's second part started again with another route: {survive_gaps_route_change(run1[1], run2[0])}")
    frames = survive_gaps_compare(games, 2)
    line = survive_first_difference(games, poke)
    return (f"Venom 1 jumped into Venom 2's second part at frame {run1[1]['frame']} (the host's restart point: level 19, "
            f"phase 2); bit flipped at {poke}; both games took level start 2 there, began it with the route it was "
            f"entered with, and flew on into level {run2[1]['level']} (phase {run2[1]['phase']}, frame "
            f"{run2[1]['frame']}): equal on all {frames} frames; `{line}`")



POOL_START_FRAMES = JOIN_FRAME + 300  # level frames compared: every player flies for 300 of them
POOL_START_SINGLE = 2  # the original's start, src/engine/fox_play.c (Player_Setup, under gClearPlayerInfo)


def sc_pool_start(args, folder):
    """Decision 0007 rule 1 (#14): the pool of lives a session starts with is 2 plus 1 for each player after the first.
    One session each of two, three and four games, a level from its start. The host's game has flown alone before it
    hosts (SF64_COOP_JOIN_HOST_ALONE: gClearPlayerInfo 0, seven lives), as in #343; the level start has to give every
    game the new-game pool anyway. The pool is read from every game's view trace (gLifeCount[0],
    src/port/coop/test/view_trace.c) on the first frame player 0 flies, and every game's own slot once that player has
    joined; the games' hashes, which hold every gLifeCount slot, are equal on every frame."""
    found, wrong = [], []
    for clients in (1, 2, 3):
        players = clients + 1
        want = POOL_START_SINGLE + clients
        sub = folder / f"{players}-players"
        sub.mkdir(parents=True, exist_ok=True)
        feed = sub / "feed.txt"
        write_feed(feed, POOL_START_FRAMES + 16, sway)
        names = ["host"] + [f"client{n}" for n in range(clients)]
        traces = {name: sub / f"{name}-view.txt" for name in names}
        for path in traces.values():
            if path.exists():
                path.unlink()
        env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(POOL_START_FRAMES)}
        games = session(args, sub, both=env, clients=clients,
                        host_env={"SF64_COOP_VIEW_TRACE": str(traces["host"]), "SF64_COOP_JOIN_HOST_ALONE": "1"},
                        client_envs=[{"SF64_COOP_VIEW_TRACE": str(traces[f"client{n}"])} for n in range(clients)])
        try:
            wait_for(list(games), "done", 900, f"with {players} players")
        finally:
            for game in games:
                game.close()
        seen = []
        for game in games:
            rows = [r for r in view_check.read_trace(1, traces[game.name]).rows if r.frame <= POOL_START_FRAMES]
            expect(rows and all(len(r.players) == players for r in rows),
                   f"{players} players, {game.name}: the view trace does not hold {players} players on every frame")
            flies = next((r for r in rows if r.players[0].state == player_trace.ACTIVE), None)
            expect(flies is not None, f"{players} players, {game.name}: player 0 never flew")
            last = rows[-1]
            joined = next((r for r in rows if all(not p.parked for p in r.players)), None)
            expect(joined is not None, f"{players} players, {game.name}: the players never all flew")
            seen.append((flies.frame, flies.players[0].lives, last.frame, last.players[0].lives, joined.frame,
                         tuple(p.lives for p in joined.players)))
        expect(all(s == seen[0] for s in seen), f"{players} players: the games read different pools: " +
               "; ".join(f"{g.name} {s}" for g, s in zip(games, seen)))
        first, pool, end, pool_end, joined_at, slots = seen[0]
        frames = min(compare(games[0], other, POOL_START_FRAMES) for other in games[1:])
        # The three sessions all run before a wrong pool fails the scenario, so its line names every count.
        if (pool, pool_end) != (want, want) or slots != (want,) * players:
            wrong.append(f"{players} players: pool {pool} on frame {first}, the first on which player 0 flies, and "
                         f"{pool_end} on frame {end}, slots {slots} on frame {joined_at}, the first on which everyone "
                         f"flies, in all {players} games; want {want} in each")
        found.append(f"{players} players: pool {pool} from frame {first} to {end} in all {players} games, equal on "
                     f"{frames} frames")
    expect(not wrong, "; ".join(wrong) + " (2 plus 1 for each player after the first)")
    return "; ".join(found)


# Level frames of hud_lives (#335). Player 1 is poked down and comes back RETURN_FRAMES later for a life of the pool;
# then player 0 is poked down and refilled in place for another (decision 0007 rules 3 and 4, Corneria's rails). So
# the pool changes twice, and each time some player's own gLifeCount slot is not written: players 2 and 3 at the
# return, everyone but player 0 at the refill.
HUD_LIVES_DOWN_P1 = JOIN_FRAME + 50
HUD_LIVES_DOWN_P0 = JOIN_FRAME + 300
HUD_LIVES_FRAMES = JOIN_FRAME + 450
HUD_LIVES_MIN_DRAWN = 60  # frames each game has to draw the number after each change of the pool
# The sessions: clients, and the config of every game. The port's "restore beta boost gauge" draws the number itself, at
# the bottom right, in place of the HUD's (OnLivesCounterDraw, src/port/mods/PortEnhancements.c).
HUD_LIVES_SESSIONS = ((1, None, ""), (3, None, ""), (1, {"CVars": {"gRestoreBetaBoostGauge": 1}}, ", beta gauge"))


def hud_lives_story(game, path, players):
    """From one game's view trace, from the first frame player 0 flies (Player_Setup writes the pool on frame 1): (the
    pools in order, the frames the pool changed on, wrong), wrong being one entry per run of frames on which the number
    the HUD drew was not the pool."""
    rows = [r for r in view_check.read_trace(1, path).rows if r.frame <= HUD_LIVES_FRAMES]
    expect(rows and all(len(r.players) == players for r in rows),
           f"{players} players, {game.name}: the view trace does not hold {players} players on every frame")
    flies = next((n for n, r in enumerate(rows) if r.players[0].state == player_trace.ACTIVE), None)
    expect(flies is not None, f"{players} players, {game.name}: player 0 never flew")
    rows = rows[flies:]
    expect(all(r.hudlives is not None for r in rows),
           f"{players} players, {game.name}: the view trace has no hudlives (a build before #335)")
    drops = [b.frame for a, b in zip(rows, rows[1:]) if b.players[0].lives != a.players[0].lives]
    pools = [rows[0].players[0].lives] + [r.players[0].lives for a, r in zip(rows, rows[1:])
                                          if r.players[0].lives != a.players[0].lives]
    drawn_after = [sum(1 for r in rows if r.frame >= f and r.hudlives >= 0) for f in drops]
    expect(drawn_after and min(drawn_after) >= HUD_LIVES_MIN_DRAWN,
           f"{players} players, {game.name}: the HUD drew its lives number on {drawn_after} frames after the pool's "
           f"changes at {drops}, want {HUD_LIVES_MIN_DRAWN} or more after each")
    wrong, run = [], None
    for r in rows:
        bad = r.hudlives >= 0 and r.hudlives != r.players[0].lives
        key = (r.view, r.hudlives, r.players[0].lives) if bad else None
        if run is not None and (key != run[0] or r.frame != run[2] + 1):
            wrong.append(run)
            run = None
        if key is not None:
            run = [key, r.frame, r.frame] if run is None else [run[0], run[1], r.frame]
    if run is not None:
        wrong.append(run)
    text = [f"{game.name} (seat {rows[-1].local}) looking through player {view} drew {drawn} while the pool was "
            f"{pool}, frames {a} to {b}" for (view, drawn, pool), a, b in wrong]
    return pools, drops, text


def sc_hud_lives(args, folder):
    """#335: the lives number the HUD of every game draws is the team's pool, gLifeCount[0] (decision 0007), also in a
    game that looks through player 1, 2 or 3, after the pool changed without that player's own slot being written.
    Sessions of two and four games on Corneria's rails, and of two with the port's beta boost gauge, which draws the
    number in place of the HUD: player 1 goes down and comes back for a life, then player 0 is refilled for another.
    The number drawn is what HUD_LivesCount2_Draw was given (the view trace's hudlives, noted by the draw itself),
    never in the state hash; the games' hashes are equal on every frame."""
    found, wrong = [], []
    pokes = f"{HUD_LIVES_DOWN_P1}:1:down:4,{HUD_LIVES_DOWN_P0}:0:down:4"
    for clients, config, label in HUD_LIVES_SESSIONS:
        players = clients + 1
        start = POOL_START_SINGLE + clients
        sub = folder / f"{players}-players{label.replace(', ', '-').replace(' ', '-')}"
        sub.mkdir(parents=True, exist_ok=True)
        feed = sub / "feed.txt"
        write_feed(feed, HUD_LIVES_FRAMES + 16, sway)
        names = ["host"] + [f"client{n}" for n in range(clients)]
        traces = {name: sub / f"{name}-view.txt" for name in names}
        for path in traces.values():
            if path.exists():
                path.unlink()
        env = {"SF64_COOP_LOCKSTEP_FEED": str(feed), "SF64_COOP_LOCKSTEP_END": str(HUD_LIVES_FRAMES),
               "SF64_COOP_VIEW_POKE": pokes}
        games = session(args, sub, both=env, clients=clients, host_env={"SF64_COOP_VIEW_TRACE": str(traces["host"])},
                        client_envs=[{"SF64_COOP_VIEW_TRACE": str(traces[f"client{n}"])} for n in range(clients)],
                        config=config)
        try:
            wait_for(list(games), "done", 900, f"with {players} players{label}")
        finally:
            for game in games:
                game.close()
        what = f"{players} players{label}"
        stories = [hud_lives_story(game, traces[game.name], players) for game in games]
        expect(all(s[:2] == stories[0][:2] for s in stories), f"{what}: the games' pools differ: " +
               "; ".join(f"{g.name} {s[0]} at {s[1]}" for g, s in zip(games, stories)))
        pools, drops = stories[0][:2]
        expect(pools == [start, start - 1, start - 2],
               f"{what}: the pool went {pools} at frames {drops}, want {start}, {start - 1} at player 1's "
               f"return and {start - 2} at player 0's refill")
        frames = min(compare(games[0], other, HUD_LIVES_FRAMES) for other in games[1:])
        # Every session runs before a wrong number fails the scenario, so its line names every game.
        for story in stories:
            wrong += [f"{what}: {line}" for line in story[2]]
        found.append(f"{what}: pool {' -> '.join(map(str, pools))} at {drops}, the number drawn is the "
                     f"pool in all {players} games, equal on {frames} frames")
    expect(not wrong, "; ".join(wrong) + " (want the pool, gLifeCount[0], in every game)")
    return "; ".join(found)


# ---- #379: the lock-on mark of players 1 and up ----

LOCK_HOLD, LOCK_GAP = 120, 20  # frames of A held to charge and lock on, then let go: the guided shot leaves
LOCK_MIN_LOCKED = 20  # frames with a lock-on of each player at the least; a run had (see NOTES.md, #379)
LOCK_SETTLE = 30  # frames from a new lock-on's first mark until it has settled: scale 3 -> 1 by at most 0.2 a frame,
# turn 300 -> 0 by at most 20 (Display_LockOnIndicator, src/engine/fox_display.c), about 20 frames
LOCK_SETTLED_SCALE, LOCK_SETTLED_TURN = 1.01, 1.0


def charge_in_turn(frame, player):
    """sway, but players 0 and 1 hold A to charge and lock on, half a cycle apart, and let go to fire the guided shot."""
    _, x, y = sway(frame, player)
    if frame < JOIN_FRAME:
        return 0, 0, 0
    phase = (frame - JOIN_FRAME + player * (LOCK_HOLD + LOCK_GAP) // 2) % (LOCK_HOLD + LOCK_GAP)
    return (BUTTON_A if phase < LOCK_HOLD and player < 2 else 0), x, y


def read_lock_trace(path):
    """{frame: (view, {player: (x, y, z, scale, turn)}, locks, charge, lockz)} of a view trace's lock-on fields (#379;
    lockz, #382: the depth of the nearest lock-on target of the player looked through in the camera drawn, None for
    no lock-on)."""
    rows = {}
    for line in Path(path).read_text(encoding="utf-8", errors="replace").splitlines():
        fields = dict(part.split("=", 1) for part in line.split() if "=" in part)
        if not {"frame", "view", "marks", "locks", "charge"} <= fields.keys():
            continue  # stopping the game can cut the last line
        marks = {}
        if fields["marks"] != "-":
            for mark in fields["marks"].split(";"):
                player, values = mark.split(":")
                marks[int(player)] = tuple(float(v) for v in values.split(","))
        depth = fields.get("lockz", "-")  # #382
        rows[int(fields["frame"])] = (int(fields["view"]), marks, [int(n) for n in fields["locks"].split(",")],
                                      [int(n) for n in fields["charge"].split(",")],
                                      None if depth == "-" else float(depth))
    return rows


def lock_marks_run(args, folder, level, name, frames):
    """Each player charges, locks on and fires in turn (#379). Each game draws the lock-on mark of the player it looks
    through and of no other, on every frame that player holds a lock-on on something in front of its camera, and every
    new mark settles: scale and turn reach their rest within LOCK_SETTLE frames. Hashes equal on every frame."""
    traces = {"host": folder / "host-view.txt", "client0": folder / "client0-view.txt"}
    host_env = {"SF64_COOP_VIEW_TRACE": str(traces["host"])}
    if level is not None:
        host_env["SF64_COOP_JOIN_LEVEL"] = str(level)
    host, client = run_short(args, folder, script=charge_in_turn, frames=frames, host_env=host_env,
                             client_env={"SF64_COOP_VIEW_TRACE": str(traces["client0"])})
    equal = compare(host, client, frames)
    found = []
    for game, own in ((host, 0), (client, 1)):
        rows = read_lock_trace(traces[game.name])
        flying = {f: r for f, r in rows.items() if r[0] == own}
        expect(flying, f"{game.name}: never looked through player {own}")
        locked = [f for f, r in flying.items() if r[2][own] > 0]
        charged = sum(1 for r in flying.values() if r[3][own] >= 20)
        expect(len(locked) >= LOCK_MIN_LOCKED, f"{game.name}: player {own} held a lock-on on {len(locked)} frames, "
                                                f"want {LOCK_MIN_LOCKED} (charged on {charged})")
        others = sorted({p for r in rows.values() for p in r[1] if p != r[0]})
        expect(not others, f"{game.name}: drew the lock-on mark of player(s) {others}, which it does not look through")
        drawn = sorted(f for f, r in flying.items() if own in r[1])
        expect(drawn, f"{game.name}: player {own} held a lock-on on {len(locked)} frames ({charged} charged), and its "
                      f"mark was never drawn")
        # A new lock-on resets the mark to scale 3, turn 300; it then settles on its target.
        starts = [f for f in drawn if flying[f][1][own][3] > 2.5 and flying[f][1][own][4] > 250.0]
        expect(starts, f"{game.name}: player {own}'s mark drawn on {len(drawn)} frames, none of them a new lock-on")
        unsettled = []
        for start in starts:
            after = [f for f in drawn if start <= f <= start + LOCK_SETTLE]
            if after[-1] < start + LOCK_SETTLE:
                continue  # the target died or left the view before it could settle
            mark = flying[after[-1]][1][own]
            if mark[3] > LOCK_SETTLED_SCALE or mark[4] > LOCK_SETTLED_TURN:
                unsettled.append((start, mark[3], mark[4]))
        expect(not unsettled, f"{game.name}: player {own}'s mark did not settle within {LOCK_SETTLE} frames of a new "
                              f"lock-on: (frame, scale, turn) {unsettled[:3]}")
        behind = [f for f in drawn if flying[f][1][own][2] >= 0.0]
        expect(not behind, f"{game.name}: player {own}'s mark drawn behind the camera on frame {behind[:1]}")
        found.append(f"{game.name}: player {own} locked on {len(locked)} frames, mark drawn on {len(drawn)}, "
                     f"{len(starts)} new lock-ons settled")
    return f"{name}, {equal} frames equal; " + "; ".join(found)


LOCK_RAIL_FRAMES = JOIN_FRAME + 2000
LOCK_ALL_RANGE_FRAMES = ALLRANGE_FRAMES


def sc_lock_marks(args, folder):
    """#379: lock_marks_run on Corneria's rails."""
    return lock_marks_run(args, folder, None, "Corneria rails", LOCK_RAIL_FRAMES)


def sc_lock_marks_all_range(args, folder):
    """#379: lock_marks_run on Katina, all-range from the start."""
    return lock_marks_run(args, folder, ALLRANGE_LEVEL, "Katina all-range", LOCK_ALL_RANGE_FRAMES)


# ---- #382: a lock-on is let go by the camera of the player that holds it ----

RELEASE_HOLD, RELEASE_GAP = 400, 20  # A held long, so a lock-on lasts until its target comes past the player
RELEASE_RAILS, RELEASE_ALL_RANGE = -200.0, -300.0  # the depth a lock-on ends at: Actor_DrawOnRails, Actor_DrawAllRange


def hold_in_turn(frame, player):
    """charge_in_turn with A held for RELEASE_HOLD frames: a lock-on is kept while its target flies past."""
    _, x, y = sway(frame, player)
    if frame < JOIN_FRAME:
        return 0, 0, 0
    phase = (frame - JOIN_FRAME + player * (RELEASE_HOLD + RELEASE_GAP) // 2) % (RELEASE_HOLD + RELEASE_GAP)
    return (BUTTON_A if phase < RELEASE_HOLD and player < 2 else 0), x, y


def lock_release_run(args, folder, level, name, frames, depth):
    """Each player holds A, locks on and keeps the lock-on while its target comes past (#382, decision 0007 rule 16).
    A lock-on ends when its target is nearer than `depth` in the camera of the player that holds it, or behind it:
    measured in each game from the camera it drew (the view trace's lockz, for the player it looks through), no
    lock-on outlives a draw with its target past that depth, and player 1 had lock-ons end there: the player holds
    one lock-on less on the very frame its nearest target, still beyond the depth on the frame before, would have
    crossed it at the pace it came. Player 0's are counted (on Katina none of its targets came near in this flight).
    Hashes equal on every frame, so both games let go on the same frame."""
    traces = {"host": folder / "host-view.txt", "client0": folder / "client0-view.txt"}
    host_env = {"SF64_COOP_VIEW_TRACE": str(traces["host"])}
    if level is not None:
        host_env["SF64_COOP_JOIN_LEVEL"] = str(level)
    host, client = run_short(args, folder, script=hold_in_turn, frames=frames, host_env=host_env,
                             client_env={"SF64_COOP_VIEW_TRACE": str(traces["client0"])})
    equal = compare(host, client, frames)
    found, kept = [], []
    for game, own in ((host, 0), (client, 1)):
        # The level's frames whose hashes were compared: a game plays on a little after `done`, each run another
        # number of frames, and the trace's frame is the level's (gGameFrameCount, 0 on its first).
        rows = {f: r for f, r in read_lock_trace(traces[game.name]).items() if f < frames}
        flying = {f: r for f, r in rows.items() if r[0] == own}
        expect(flying, f"{game.name}: never looked through player {own}")
        held = {f: r[4] for f, r in flying.items() if r[4] is not None}
        expect(len(held) >= LOCK_MIN_LOCKED, f"{game.name}: player {own} held a lock-on on {len(held)} frames, want "
                                              f"{LOCK_MIN_LOCKED}")
        past = sorted(f for f, z in held.items() if z > depth)
        behind = sum(1 for z in held.values() if z >= 0.0)
        # Let go by the camera: the nearest target was still beyond the depth and coming closer at a pace that takes it
        # past the depth on this frame, and on this frame the player holds one lock-on less. A lock-on that ends for
        # another reason (A let go, the target shot or gone) does not look like that but by chance.
        ended = [f for f in sorted(flying) if f - 1 in held and f - 2 in held and held[f - 1] <= depth
                 and 2 * held[f - 1] - held[f - 2] > depth and flying[f][2][own] < flying[f - 1][2][own]]
        if past:
            kept.append(f"{game.name}: player {own} kept a lock-on on {len(past)} frames with its target nearer than "
                        f"{-depth:.0f} in its own camera, on {behind} of them behind it (first frame {past[0]}, depth "
                        f"{held[past[0]]:.1f}; deepest {max(held.values()):.1f})")
        found.append((game, own, len(held), len(ended), max(held.values())))
    expect(not kept, "; ".join(kept))
    for game, own, held, ended, nearest in found:
        expect(ended or own == 0, f"{game.name}: no lock-on of player {own} ended at its camera (held on {held} "
                                  f"frames, nearest {nearest:.1f}): this flight shows nothing")
    return f"{name}, {equal} frames equal; " + "; ".join(
        f"{game.name}: player {own} held a lock-on on {held} frames, {ended} ended at its camera, none kept nearer "
        f"than {-depth:.0f} (nearest {nearest:.1f})" for game, own, held, ended, nearest in found)


def sc_lock_release(args, folder):
    """#382: lock_release_run on Corneria's rails."""
    return lock_release_run(args, folder, None, "Corneria rails", LOCK_RAIL_FRAMES, RELEASE_RAILS)


def sc_lock_release_all_range(args, folder):
    """#382: lock_release_run on Katina, all-range from the start."""
    return lock_release_run(args, folder, ALLRANGE_LEVEL, "Katina all-range", LOCK_ALL_RANGE_FRAMES, RELEASE_ALL_RANGE)


SCENARIOS = {
    "sim": sc_sim,
    "desync_sim": sc_desync_sim,
    "steer": sc_steer,
    "unlimited": sc_unlimited,
    "aim": sc_aim,
    "boost": sc_boost,
    "return": sc_return,
    "return_all_range": sc_return_all_range,
    "return_fox_down": sc_return_fox_down,
    "fox_refill": sc_fox_refill,
    "fox_refill_all_range": sc_fox_refill_all_range,
    "fox_refill_levels": sc_fox_refill_levels,
    "fox_refill_long": sc_fox_refill_long,
    "fox_lead_swap": sc_fox_lead_swap,
    "fox_lead_swap_all_range": sc_fox_lead_swap_all_range,
    "laser": sc_laser,
    "laser_wing1": sc_laser_wing1,
    "laser_wing0": sc_laser_wing0,
    "repair": sc_repair,
    "crate": sc_crate,
    "kill": sc_kill,
    "lives": sc_lives,
    "wing": sc_wing,
    "saucerer": sc_saucerer,
    "three": sc_three,
    "replay_ends": sc_replay_ends,
    "control": sc_control,
    "pause": sc_pause,
    "save": sc_save,
    "zero_seed": sc_zero_seed,
    "reset": sc_reset,
    "in_scene": sc_in_scene,
    "slow": sc_slow,
    "lag": sc_lag,
    "delay": sc_delay,
    "left": sc_left,
    "host_left": sc_host_left,
    "leave": sc_leave,
    "stall": sc_stall,
    "frozen": sc_frozen,
    "menu": sc_menu,
    "bot": sc_bot,
    "full": sc_full,
    "scenes": sc_scenes,
    "player_hits": sc_player_hits,
    "results": sc_results,
    "results_hole": sc_results_hole,
    "guests": sc_guests,
    "allrange": sc_allrange,
    "allrange_down": sc_allrange_down,
    "allrange_others": sc_allrange_others,
    "allrange_down_others": sc_allrange_down_others,
    "teambar": sc_teambar,
    "map_saves": sc_map_saves,
    "map_saves_host_full": sc_map_saves_host_full,
    "map_saves_equal": sc_map_saves_equal,
    "own_lasers": sc_own_lasers,
    "own_lasers_other": sc_own_lasers_other,
    "own_lasers_down": sc_own_lasers_down,
    "own_lasers_restart": sc_own_lasers_restart,
    "own_bombs": sc_own_bombs,
    "own_bombs_down": sc_own_bombs_down,
    "own_bombs_restart": sc_own_bombs_restart,
    "save_kept": sc_save_kept,
    "save_kept_host_had": sc_save_kept_host_had,
    "save_kept_none": sc_save_kept_none,
    "save_kept_window": sc_save_kept_window,
    "save_own": sc_save_own,
    "audio": sc_audio,
    "release": sc_release,
    "rates": sc_rates,
    "desync": sc_desync,
    "resync": sc_resync,
    "resume": sc_resume,
    "resume_three": sc_resume_three,
    "resume_early": sc_resume_early,
    "resume_gone": sc_resume_gone,
    "resume_refused": sc_resume_refused,
    "resume_silent": sc_resume_silent,
    "resume_map": sc_resume_map,
    "resume_level": sc_resume_level,
    "resume_repair": sc_resume_repair,
    "resync_targets": sc_resync_targets,
    "resync_three": sc_resync_three,
    "resync_lag": sc_resync_lag,
    "resync_twice": sc_resync_twice,
    "resync_refused": sc_resync_refused,
    "resync_near": sc_resync_near,
    "resync_pointers": sc_resync_pointers,
    "desync_control": sc_desync_control,
    "desync_three": sc_desync_three,
    "handover": sc_handover,
    "log": sc_log,
    "survive_desync": sc_survive_desync,
    "survive_three": sc_survive_three,
    "survive_checkpoint": sc_survive_checkpoint,
    "survive_checkpoint_allrange": sc_survive_checkpoint_allrange,
    "survive_next_level": sc_survive_next_level,
    "survive_gaps_route": sc_survive_gaps_route,
    "survive_gaps_map": sc_survive_gaps_map,
    "survive_gaps_map_lost": sc_survive_gaps_map_lost,
    "survive_gaps_checkpoints": sc_survive_gaps_checkpoints,
    "survive_gaps_venom_jump": sc_survive_gaps_venom_jump,
    "survive_gaps_four": sc_survive_gaps_four,
    "vehicles": sc_vehicles,
    "vehicle_end": sc_vehicle_end,
    "ve1_pillars": sc_ve1_pillars,
    "bosses": sc_bosses,
    "other_bosses": sc_other_bosses,
    "sy_robot_spread": sc_sy_robot_spread,
    "sy_robot_pose": sc_sy_robot_pose,
    "granga_spread": sc_granga_spread,
    "w7macbeth_ram": sc_w7macbeth_ram,
    "eels": sc_eels,
    "player_names": sc_player_names,
    "macbeth_bombs": sc_macbeth_bombs,
    "ma_bump": sc_ma_bump,
    "ma_turret": sc_ma_turret,
    "shogun_bonus": sc_shogun_bonus,
    "escape_look": sc_escape_look,
    "pool_start": sc_pool_start,
    "hud_lives": sc_hud_lives,
    "names_four": sc_names_four,
    "inhale_four": sc_inhale_four,
    "lock_marks": sc_lock_marks,
    "lock_marks_all_range": sc_lock_marks_all_range,
    "lock_release": sc_lock_release,
    "lock_release_all_range": sc_lock_release_all_range,
}
# #329: the rule scenarios with a third and a fourth player, `<name>_three` and `<name>_four`.
RULES_WITH_PLAYERS = ("aim", "macbeth_bombs", "ma_turret", "sy_robot_spread", "sy_robot_pose", "granga_spread",
                      "escape_look")
for _name in RULES_WITH_PLAYERS:
    for _word, _players in (("three", 3), ("four", 4)):
        SCENARIOS[f"{_name}_{_word}"] = with_players(SCENARIOS[_name], _players)
LONG = ("survive_next_level", "survive_gaps_route", "survive_gaps_map", "survive_gaps_map_lost",
        "survive_gaps_checkpoints", "survive_gaps_venom_jump", "fox_refill_levels", "fox_refill_long", "fox_lead_swap", "fox_lead_swap_all_range", "full", "scenes", "allrange", "allrange_down", "allrange_others", "allrange_down_others", "teambar",
        "map_saves", "map_saves_host_full", "map_saves_equal", "audio", "release", "rates", "vehicles", "vehicle_end", "bosses", "other_bosses",
        "eels", "w7macbeth_ram")
LONG += ("sy_robot_spread",)  # Sector Y's rails, 9500 frames (#273)
LONG += ("sy_robot_pose", "granga_spread")  # the same rails; Corneria's Granga, 7700 frames (#281)
LONG += ("ve1_pillars",)  # Venom 1 to its boss, 13000 frames (#276)
LONG += ("escape_look",)  # five sessions in Andross' escape: the explosions hit every human (#282)
LONG += ("inhale_four",)  # two sessions of four games at Andross' face (#330)
LONG += ("resume_map", "resume_level")  # a flight of Corneria to the map and into the next level each (#262)
LONG += ("save_kept", "save_kept_host_had", "save_kept_window")  # a flight of Corneria to the map each (#373)
LONG += ("own_lasers", "own_lasers_other")  # a flight of Corneria to the map and into the next level each (#380)
LONG += ("own_bombs",)  # the same flight (#384)
# #329: of the rule scenarios with more players the default run has the four-player ones of the three that are in it
# with two (aim_four, macbeth_bombs_four, ma_turret_four: a third and a fourth player in one session each, 26, 104 and
# 49 s with other runs beside them). The three-player ones and those of the long scenarios are by name.
LONG += tuple(f"{name}_three" for name in RULES_WITH_PLAYERS)
LONG += tuple(f"{name}_four" for name in RULES_WITH_PLAYERS if name in LONG)


# Seconds a scenario took on Debug at a limit of 8 (2026-11-13, #290). Only the order of a pool of --jobs depends on it:
# the long ones start first, so the pool does not end on one of them.
SCENARIO_SECONDS = {"macbeth_bombs_four": 104, "host_left": 67, "shogun_bonus": 57, "ma_turret_four": 49,
                    "pool_start": 42, "aim_four": 26, "ma_turret": 23, "left": 32, "delay": 31, "results_hole": 19, "slow": 14, "stall": 14, "frozen": 14,
                    "lag": 13}
# They build and run the test programs of the build folder, which two of them must not do at once.
RUN_ALONE = ("sim", "desync_sim")


def run_scenario(name, args, root):
    """(passed, the line to print) for one scenario."""
    started = time.monotonic()
    try:
        detail = SCENARIOS[name](args, root / name)
        return True, f"ok      {name}: {detail} ({time.monotonic() - started:.0f} s)"
    except (Fail, join_test.Fail) as failure:
        return False, f"FAILED  {name}: {failure} ({time.monotonic() - started:.0f} s)"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--exe", help="Starship executable (default: newest build found)")
    ap.add_argument("--release-exe", help="for `release`: a Release build of the same commit")
    ap.add_argument("--only", help="scenarios, comma-separated")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--jobs", type=int, default=1,
                    help="scenarios at the same time (default 1); sim and desync_sim go first, alone (#290)")
    ap.add_argument("--no-build", action="store_true", help="do not build coop_lockstep_test")
    ap.add_argument("--speed", help="frame limit of the games that meet over sockets, a number or max (default: "
                                    "COOP_TOOLS_MEETING_SPEED, else 8); test_all.py gives max on a Release build (#316)")
    ap.add_argument("--build-dir", help="where to find coop_lockstep_test (default: build-cmake)")
    ap.add_argument("--config", default="Debug", help="for a build with several configurations")
    ap.add_argument("--out", help="folder for the logs (default: a new one under local/)")
    ap.add_argument("--feed", help="a lockstep log of `full`, for the scenarios that repeat a flight")
    ap.add_argument("--level-seconds", type=float, default=2400, help="give up on a whole level after this long")
    ap.add_argument("--profiles", default="good_wifi", help="for `lag`: chaos relay profiles, comma-separated")
    ap.add_argument("--rates", default="60,120", help="for `rates`: the two clients' gInterpolationFPS")
    ap.add_argument("--levels", type=lambda t: t.lower().split(","),
                    help="for `fox_refill_levels`, `fox_refill_long` and `fox_lead_swap`: some of "
                         + ",".join(FOX_REFILL_LEVELS) + " (and corneria for fox_refill_long); "
                         "for `vehicles` and `vehicle_end`: some of titania,aquas,macbeth (default all); for "
                         "`bosses`: some of gorgon,andross,dogfight,inhale; for `inhale_four`: some of nearest,tie; for "
                         "`other_bosses`: some of "
                         + ",".join(OTHER_BOSS_RUNS) + "; for `survive_gaps_checkpoints`: some of "
                         + ",".join(SURVIVE_GAPS_LEVELS) + "; for `escape_look`: some of "
                         + ",".join(run[0] for run in W9_ESCAPE_RUNS))
    args = ap.parse_args()
    if args.list:
        print("\n".join(SCENARIOS))
        return 0
    if args.speed:
        replay_tool.MEETING_SPEED = args.speed  # as COOP_TOOLS_MEETING_SPEED would, for every game of this run
    names = args.only.split(",") if args.only else [name for name in SCENARIOS if name not in LONG]
    if any(name not in ("sim", "desync_sim") for name in names):
        args.exe = replay_tool.find_exe(args.exe)
    if args.feed:
        args.feed = Path(args.feed).resolve()
        args.feed_frames = len(args.feed.read_text(encoding="utf-8").splitlines())
    for name in names:
        if name not in SCENARIOS:
            sys.exit(f"lockstep: no scenario {name}")
    # make_run_folder notes the folder, in run_folder.py's HAND when run by hand, so that a test_all.py run beside it
    # leaves it (#317), as it leaves the games' folders
    root = Path(args.out).resolve() if args.out else make_run_folder(replay_tool.ROOT / "local", "test-lockstep-")
    passed = 0
    if args.jobs <= 1:
        for name in names:
            ok, line = run_scenario(name, args, root)
            passed += ok
            print(line, flush=True)
    else:
        # Each scenario has a folder of its own under root, games with their own SHIP_HOME and run folders
        # (run_folder.py takes none twice), and a port of the system's choosing, so they can run side by side.
        for name in [n for n in names if n in RUN_ALONE]:
            ok, line = run_scenario(name, args, root)
            passed += ok
            print(line, flush=True)
        rest = sorted((n for n in names if n not in RUN_ALONE), key=lambda n: -SCENARIO_SECONDS.get(n, 0))
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            futures = {pool.submit(run_scenario, name, args, root): name for name in rest}
            for future in as_completed(futures):
                try:
                    ok, line = future.result()
                except Exception as error:  # a scenario that broke in some other way than a failed check
                    ok, line = False, f"FAILED  {futures[future]}: {type(error).__name__}: {error}"
                passed += ok
                print(line, flush=True)
    print(f"RESULT: {passed}/{len(names)} scenarios passed")
    print(f"logs: {root}")
    return 0 if passed == len(names) else 1


if __name__ == "__main__":
    sys.exit(main())
