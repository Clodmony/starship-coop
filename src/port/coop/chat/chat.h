#pragma once

// Text chat: messages typed in the co-op window, shown there and on the game's screen. Display only: nothing here is
// in the game state, the state hash or lockstep. A message is one CHAT message (PROTOCOL.md, Text chat):
//   [0] u8 sender player (0 to 3), [1] u8 byte length L (1 to 96), [2..2+L-1] the UTF-8 characters.
// The host passes a client's message on to the other clients. The packet, the cleaning, the history and the lines for
// the game's small font are here; chat_game.c draws them on the game's screen and menu_window.cpp shows the input.
// The history lives in a CoopChat: the running game has one (CoopChat_Game), tests hold one per game.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "port/coop/session/session.h"

#ifdef __cplusplus
extern "C" {
#endif

// The longest message, in characters (Unicode code points) of the game's small font or chat_font.c.
#define COOP_CHAT_MAX 48
// A message holds at most this many bytes in UTF-8 (up to two for an accented letter), plus the end of the string.
#define COOP_CHAT_TEXT_SIZE (COOP_CHAT_MAX * 2 + 1)
// A CHAT packet: the sender, the byte length and the text. Holds any clean message.
#define COOP_CHAT_PACKET_SIZE (2 + COOP_CHAT_MAX * 2)
// Messages kept for the co-op window, newest last.
#define COOP_CHAT_HISTORY 8
// How long a message stays on the game's screen.
#define COOP_CHAT_SHOW_MS 10000
// How many recent messages the game's screen shows, and the most lines they take (two per message).
#define COOP_CHAT_SCREEN_MESSAGES 2
#define COOP_CHAT_SCREEN_LINES (COOP_CHAT_SCREEN_MESSAGES * 2)
// Shared target callout (follow-up item 6): press 5 in the quick radio to call out the locked actor. The packet is
// [0] u8 sender player (0 to 3), [1] u8 actor index in gActors (0 to 59). The host relays it to the other clients, a
// notice line is added to the chat, and the called actor gets a mark in the caller's color for a few seconds. Display
// only: no game state, state hash or lockstep. COOP_CHAT_CALLOUT_ACTORS is the count of gActors (fox_context.c).
#define COOP_CHAT_CALLOUT_ACTORS 60
#define COOP_CHAT_CALLOUT_PACKET_SIZE 2
#define COOP_CHAT_CALLOUT_SHOW_MS 8000
#define COOP_CHAT_CALLOUT_TEXT "Target called!"
// A line on the game's screen is at most 304 pixels wide (320 less 8 on each side).
#define COOP_CHAT_SCREEN_WIDTH 304
#define COOP_CHAT_SCREEN_TEXT 96
#define COOP_CHAT_PLAYERS 4
// The quick messages, in the Co-op window's order and the D-pad and quick radio order (follow-up item 11).
// D-pad: Left Help!, Up Nice shot!, Right Thanks!, Down Watch out!. Quick radio: hold Q in a level, press 1 to 4.
#define COOP_CHAT_QUICK_HELP 0
#define COOP_CHAT_QUICK_NICE 1
#define COOP_CHAT_QUICK_THANKS 2
#define COOP_CHAT_QUICK_WATCH_OUT 3
#define COOP_CHAT_QUICK_COUNT 4

typedef struct {
    uint8_t sender; // player slot 0 to 3
    char speaker[COOP_NAME_MAX + 1]; // the speaker's name when the line was added, else P1 to P4
    char text[COOP_CHAT_TEXT_SIZE];
    uint32_t atMs; // when this game sent or received it
    uint16_t minuteOfDay; // local clock time of that moment, minutes since midnight (0xFFFF if unknown)
} CoopChatLine;

typedef struct {
    CoopChatLine lines[COOP_CHAT_HISTORY]; // oldest first, at lines[0]
    int32_t count;
    // Latest target callout of each sender; untilMs 0 means none.
    uint8_t calloutActor[COOP_CHAT_PLAYERS];
    uint32_t calloutUntilMs[COOP_CHAT_PLAYERS];
} CoopChat;

typedef struct {
    char text[COOP_CHAT_SCREEN_TEXT];
    uint8_t sender; // player slot 0 to 3 of the message this line belongs to
    uint8_t speakerBytes; // bytes at the start of text that hold "NAME: " (0 on a continuation line)
} CoopChatScreenLine;

// The running game's chat history.
CoopChat* CoopChat_Game(void);
// Forgets every line (new chat, session end, game teardown).
void CoopChat_Reset(CoopChat* chat);
// The text of quick message `index` (COOP_CHAT_QUICK_HELP to COOP_CHAT_QUICK_WATCH_OUT), "" outside that range.
const char* CoopChat_QuickText(int32_t index);

// True for a character chat takes: space, printable ASCII and the accented Latin letters chat_font.c draws.
bool CoopChat_CharAllowed(uint32_t codepoint);
// Cleans typed text into out (COOP_CHAT_TEXT_SIZE bytes): keeps its case, takes only characters chat takes, one space
// between words, no space at either end, at most COOP_CHAT_MAX characters and COOP_CHAT_MAX * 2 bytes.
void CoopChat_Clean(const char* in, char* out);
// Writes a CHAT packet for already cleaned text; 0 for a bad sender or text that is not clean. Out holds
// COOP_CHAT_PACKET_SIZE bytes.
uint16_t CoopChat_PacketWrite(uint8_t* out, uint8_t sender, const char* text);
// Reads a CHAT packet. False for a wrong size, a sender above 3, an empty or too long text, or a character or space
// out of place. text holds COOP_CHAT_TEXT_SIZE bytes.
bool CoopChat_PacketRead(const uint8_t* data, uint16_t size, uint8_t* sender, char* text);

// Sends the text in the session: to the host from a client, to every joined peer from the host. Adds the line to the
// history. False when there is no session, nothing is left after cleaning, the sender is unknown, or a send failed;
// then nothing is added.
bool CoopChat_Send(CoopChat* chat, CoopSession* session, const char* text, uint32_t nowMs);
// A COOP_MSG_CHAT message from transport peer `peer`: checks the sender, passes a client's message on to the other
// clients on the host, and adds the line to the history. A bad message is dropped and changes nothing.
void CoopChat_Message(CoopChat* chat, CoopSession* session, int peer, const uint8_t* data, uint16_t size,
                      uint32_t nowMs);

// Writes a CALLOUT packet for sender and actor (below COOP_CHAT_CALLOUT_ACTORS); 0 for a bad sender or actor. Out holds
// COOP_CHAT_CALLOUT_PACKET_SIZE bytes. Read checks the size, the sender and the actor.
uint16_t CoopChat_CalloutPacketWrite(uint8_t* out, uint8_t sender, uint8_t actor);
bool CoopChat_CalloutPacketRead(const uint8_t* data, uint16_t size, uint8_t* sender, uint8_t* actor);
// Sends a target callout for actor in the session (as CoopChat_Send does), adds the notice line and makes the target
// the sender's callout for COOP_CHAT_CALLOUT_SHOW_MS. False when there is no session, the sender is unknown or a send
// failed; then nothing is added.
bool CoopChat_SendCallout(CoopChat* chat, CoopSession* session, uint8_t actor, uint32_t nowMs);
// A COOP_MSG_CALLOUT message from transport peer `peer`: checks the sender, passes a client's message on to the other
// clients on the host, adds the notice line and sets the sender's callout. A bad message is dropped and changes
// nothing.
void CoopChat_CalloutMessage(CoopChat* chat, CoopSession* session, int peer, const uint8_t* data, uint16_t size,
                             uint32_t nowMs);
// Ends callouts older than COOP_CHAT_CALLOUT_SHOW_MS. Called every frame of a level.
void CoopChat_TickCallouts(CoopChat* chat, uint32_t nowMs);
// Nonzero when sender's active callout is `actor` (for the mark on the game's screen), else 0.
bool CoopChat_CalloutIsActor(const CoopChat* chat, uint8_t actor, int32_t sender);
// The actor sender calls out, nonzero when it has an active callout; writes it into `actor` when actor is not NULL.
bool CoopChat_CalloutForSender(const CoopChat* chat, int32_t sender, uint8_t* actor);

// The history of this chat, oldest first. Valid until the next send, message or reset.
int32_t CoopChat_Count(const CoopChat* chat);
const CoopChatLine* CoopChat_At(const CoopChat* chat, int32_t index);
// The speaker's name in the session, else "P2" for player slot 1 (P1 to P4). out holds COOP_NAME_MAX + 1 or more.
void CoopChat_Speaker(const CoopSession* session, uint8_t sender, char* out, size_t cap);
// The RGB color of a speaker's name, the same in the Co-op window and on the game's screen (player slots 0 to 3).
void CoopChat_PlayerColor(uint8_t sender, uint8_t* r, uint8_t* g, uint8_t* b);
// The line's clock time as "HH:MM" (out holds 6 bytes or more), "--:--" when unknown.
void CoopChat_TimeText(const CoopChatLine* line, char* out, size_t cap);
// The lines the game's screen shows now: messages sent or received less than COOP_CHAT_SHOW_MS ago, each as
// "NAME: TEXT" (the name stored with the line) wrapped to COOP_CHAT_SCREEN_WIDTH pixels in at most two lines, oldest
// first. speakerBytes on the first line of a message holds the length of "NAME: " so its name can have its speaker's
// color. A message that still does not fit ends in "..". Returns the line count.
int32_t CoopChat_ScreenLines(const CoopChat* chat, uint32_t nowMs, CoopChatScreenLine* out, int32_t max);

#ifdef __cplusplus
}
#endif
