#pragma once

// The on-screen wait line in the game, see status.h.

#ifdef __cplusplus
extern "C" {
#endif

// Draws the wait line on the game's screen while a level runs: who paused, the countdown of a player coming back, or
// the hold while the level starts again. Call once, from CoopMenuGame_Listen.
void CoopStatusGame_Listen(void);

// Pushes the last frame again with the wait line on it: the game frame does not run while the game waits for a player
// or for the host to come back. Call from CoopSyncGame_HoldFrame.
void CoopStatusGame_PushHeldFrame(void);

#ifdef __cplusplus
}
#endif
