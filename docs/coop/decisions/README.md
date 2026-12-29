# Decision records

One file per architecture decision: `NNNN-short-title.md`, numbered in order. Copy `0000-template.md`.

- **Proposed** records are open for discussion on their PR. Code may prototype against them but must not be merged
  as if they were settled.
- **Accepted** records bind everyone. To change one, write a new record that supersedes it; do not edit the old one
  beyond setting its status to `Superseded by NNNN`.
- Open a decision record as its own PR, before the code that depends on it.

| # | Title | Status |
|---|---|---|
| [0001](0001-fork-and-code-layout.md) | Fork of Starship, co-op code isolated in `src/port/coop/` | Accepted (branch layout superseded by 0003) |
| [0002](0002-sync-model.md) | Sync model: lockstep or host authority | Accepted (option A, deterministic lockstep; platform rule superseded by 0010) |
| [0003](0003-branch-layout.md) | Branch layout: `coop` integrates, `main` mirrors upstream | Accepted |
| [0004](0004-transport.md) | Transport: UDP on SDL2_net with our own reliability layer | Accepted |
| [0005](0005-players-and-characters.md) | Players and characters: player 1 is Fox, players 2-4 pick a wingman | Accepted |
| [0006](0006-human-flown-wingman.md) | What a human-flown wingman is: the character's shields follow the player | Accepted |
| [0007](0007-lives-and-respawn.md) | Lives and respawn: a shared pool, players 2-4 return while Fox is refilled in place | Accepted |
| [0008](0008-routes-and-score.md) | Routes, warps, hit count and medals: the team earns, the host steers, the team scores | Accepted |
| [0009](0009-vehicles-cutscenes-save.md) | Vehicles, cutscene timing and save | Proposed; item 6 Accepted (a vehicle per player); item 8 Accepted (the host's save for the session, no real save written in one) |
| [0010](0010-cross-platform-sessions.md) | Cross-platform sessions: a platform difference warns, it does not refuse | Accepted |
| [0011](0011-deterministic-sine-in-sessions.md) | Sine, cosine and arctangent in a session come from the N64's own code, not the C library | Accepted |
| [0012](0012-taken-wingman-scenes.md) | A wingman a human flies is not shown twice: the scene goes to a free computer wingman, else Katt or Bill | Accepted (changes 0006 C1 for on-rails scenes) |
| [0013](0013-rescue-lines.md) | A borrowed rescue keeps its radio: the substitute's own help and thanks lines | Accepted (changes 0012 rule 5 for the scenes in its table) |
| [0014](0014-the-session-survives.md) | The session survives a lost player or a desync: the level starts again from the host's state | Proposed (the owner's answers of 2026-11-11 are its rules; the text waits for the owner) |
| [0015](0015-level-start-settles-the-sound.md) | A session's level start plays the sound ahead until no audio reset is running | Accepted (2026-11-13) |
| [0016](0016-resume-and-repair.md) | The session resumes after a short drop and repairs a desync in place | Proposed (2026-11-15; waits for the owner) |
| [0017](0017-what-a-session-earns.md) | What a session earns: keep nothing, or merge the planets a session cleared into each player's own save | Accepted (2026-11-17, K2; built in #373) |
| [0018](0018-spectator-and-host-migration.md) | Live spectators as seatless peers; host migration by relay re-host | Accepted (2026-12-19, follow-up items 1 and 2) |
