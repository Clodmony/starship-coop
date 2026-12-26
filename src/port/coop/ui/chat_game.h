#pragma once

// Text chat on the game's screen: the last messages as lines of the game's small font, drawn in a dark box just below
// the top HUD band while a level runs (chat.h holds the text and the history). Also sends the local pad's D-pad quick
// messages in a level (Left Help!, Up Nice shot!, Right Thanks!, Down Watch out!), the quick radio menu (hold Q and
// press 1 to 4, follow-up item 11), team speaking marks and distinct private radio voice marks (P<n> RADIO -> YOU),
// and the private radio target line (target name, talk buttons / RADIO: OFF). Display only: it changes nothing in the
// game state, the state hash or lockstep. L3 + D-pad belongs to the voice radio, so it sends no quick message. Call
// once, from CoopMenuGame_Listen.

#ifdef __cplusplus
extern "C" {
#endif

void CoopChatGame_Listen(void);

#ifdef __cplusplus
}
#endif
