#pragma once

// What the co-op menu needs from the game itself (#126): menu.c runs with no game in tools/coop/menutest, and the
// event system's macros are C, so this is neither there nor in menu_window.cpp.
//
// The menu's session runs on GamePreUpdateEvent, as src/port/coop/test/join_driver.c does: before any game logic of the
// frame, so CoopLevelStart_Enter's change of level is taken up by Game_SetGameState on the same frame and nothing runs
// between the values and the level. The window's own update comes after Game_Update, with the audio and the timers of
// the frame still ahead of the next one.

#include "menu.h"

#ifdef __cplusplus
extern "C" {
#endif

// Ticks menu on every game frame from here on. Without a session that is a function that returns at once.
void CoopMenuGame_Listen(CoopMenu* menu);
// The menu this game's window and in-game lobby drive; NULL before CoopMenuGame_Listen.
CoopMenu* CoopMenuGame_Menu(void);
// CoopMenuBackend.levelStart: the level the host chose in the lobby, Corneria unless it picked another (#211).
void CoopMenuGame_Level(CoopLevelStart* out);
// Puts the menu's host rules (balance, shared lives, friendly fire) into the game's simulation globals. Call before a
// level start that does not go through CoopMenuGame_Level, such as local split screen.
void CoopMenuGame_SyncRules(void);
// The levels a host can start a session at (#211): the campaign's, in the order of its first routes. An index is a
// place in this list, not a LevelId. The choice is the host's alone and goes back to Corneria when the session ends.
int32_t CoopMenuGame_StartLevelCount(void);
const char* CoopMenuGame_StartLevelName(int32_t index);
int32_t CoopMenuGame_StartLevelIndex(void);
// The LevelId of the start level chosen, for local split screen (WP-13), which starts straight in the level.
uint8_t CoopMenuGame_StartLevelId(void);
void CoopMenuGame_SetStartLevel(int32_t index);
// The game modes the host can choose (modes.h): Campaign, Endless survival, Boss Rush and Arcade. The choice goes
// back to Campaign when the session ends.
int32_t CoopMenuGame_ModeCount(void);
const char* CoopMenuGame_ModeName(int32_t index);
const char* CoopMenuGame_ModeDescription(int32_t index);
int32_t CoopMenuGame_Mode(void);
void CoopMenuGame_SetMode(int32_t index);
// Host, while a session is open and no level has started: shares the room info (rules, mode, start level and the start
// countdown, 0 for none) with every client (SESSION_ROOM, protocol 25). Called each lobby frame; unchanged info sends
// nothing. Display only: the rules still travel in the level start values.
void CoopMenuGame_PublishRoom(uint8_t countdown);
// CoopMenuBackend.enterLevel: goes there, and from there on the frames of this game are in lockstep with the others.
void CoopMenuGame_EnterLevel(const CoopLevelStart* start);
// CoopMenuBackend.sessionEnded: the next level is the game's own again, with no roster to count players from.
void CoopMenuGame_SessionEnded(void);
// CoopMenuBackend.message and .waiting: what sync needs from the session, and what the window tells the player. A
// HANDOVER from another game that ends the session (#189) ends it here too, through CoopMenu_Fail.
void CoopMenuGame_Message(int peer, uint16_t msgId, const uint8_t* data, uint16_t size);
uint32_t CoopMenuGame_Waiting(int32_t* player);
// Decision 0016 part A: the menu's backend asks whether a lost player comes back into the level where it was, and, on
// the host, tells the games that one did.
bool CoopMenuGame_ResumeOn(void);
bool CoopMenuGame_Resume(int peer);
// CoopMenuBackend.handover: lockstep ends first, so its last lines go along, then the handover (handover_game.h).
void CoopMenuGame_Handover(CoopSession* s, bool leaving);
// CoopMenuBackend.recover: lockstep stops until the session starts the level again (CoopSyncGame_Pause).
void CoopMenuGame_Recover(void);

#ifdef __cplusplus
}
#endif
