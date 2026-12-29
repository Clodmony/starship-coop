#pragma once

// The session's save (decision 0009 item 8, S1 as the owner changed it on 2026-11-10). The host's progress is the save
// of a co-op session: at the level start the host's game hands its Save to every client (SESSION_SAVE,
// docs/coop/PROTOCOL.md), and every game, the host's too, plays the session on a copy of it in memory. No machine
// writes a real save while the session runs, and when it ends each game reads its own real save back from its file.
//
// What a session earns (decision 0017, K2, accepted 2026-11-17; save hooks added 2026-12-19; ending and separate
// co-op ranking added 2026-12-19 follow-up item 7): every game, the host's too, keeps the planet flags the session
// earned. Earned is a flag (played, normal clear, normal medal, expert clear, expert medal) that the session's copy
// holds when the session ends and did not hold when the session began, plus every flag the save hooks note for the
// session's play (CoopSave_NoteEarn): so a planet the host had cleared before is earned by every player who plays it,
// and the host's other progress is not kept. Once, in CoopSave_Leave, after the game's own file is back in memory,
// those flags are ORed into the game's own planet bytes, and one Save_Write of the game writes the file; a session
// that earned nothing this save lacks writes nothing. An OR cannot take a flag away. The ending-seen byte is kept the
// same way (CoopSave_NoteEnding). The ranking table of the session is not written into the single-player save: its
// rows that the session added or changed are kept in a separate 10-row co-op ranking file (CoopSave_CoopRanks), and
// the rest of the session's copy is dropped. A medal earned with cheats on counts as in single player.
//
// Why: the simulation reads the save. The map after a level takes another way when the planet was not played before
// (src/overlays/ovl_menu/fox_map.c, D_menu_801CD980), the intro and the briefing can be skipped only on a cleared or
// played planet, and two PCs hold two different saves (docs/coop/NOTES.md, 2026-11-10).
//
// A client keeps its own settings, which live in the same struct (include/sf64save.h): the sound mode and the three
// volumes, and the two language bytes no code of the port reads. Everything else is the host's: planet flags, medals,
// rankings, the ending-seen flag. The settings are no simulation: GSTATE_INIT and the option menu hand them to the
// audio thread, and the state hash leaves them out.
//
// Co-op off: nothing here runs, and Save_WriteData writes as upstream.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// A save as the game writes it to its file: 254 bytes of data (SaveData), then the checksum, low byte first.
#define COOP_SAVE_SIZE 256

// Host: this game's save as it is in memory, with a checksum of what is sent.
void CoopSave_FromGame(uint8_t out[COOP_SAVE_SIZE]);

// Every game, the host's too, at the level start of a session, before the level: the session's save is the progress of
// `save` with this game's own settings, in gSaveFile and its backup copy. From here on Save_WriteData writes nothing,
// until CoopSave_Leave. The first call of a session also notes the planet bytes the session begins with; a level start
// that comes again in the same session (a recovery) does not.
void CoopSave_Enter(const uint8_t save[COOP_SAVE_SIZE]);

// A planet flag event of the session (played, clear, medal), noted by the game hooks in fox_map.c, fox_hud.c and
// fox_option.c. The session earns it even when the session's copy already held the flag (for example a planet the host
// had cleared before), so every player who plays the level keeps it. Ignored outside a session (not entered or bad
// slot); the note is cleared at the first CoopSave_Enter of a session. `expert` selects the expert clear or medal.
typedef enum {
    COOP_SAVE_EARN_PLAYED = 0,
    COOP_SAVE_EARN_CLEAR,
    COOP_SAVE_EARN_MEDAL,
} CoopSaveEarn;

void CoopSave_NoteEarn(int32_t slot, CoopSaveEarn what, int32_t expert);

// The session is over, however it ended: this game's real save back into memory from its file (Save_Read), as at boot,
// then the planet flags and ending flag the session earned ORed into it and the file written once, if there are any
// (decision 0017 and follow-up item 7). Changed ranking rows go to the separate co-op ranking file. A file that cannot
// be read is left alone and nothing is kept. Nothing if no session save was entered; a second call does nothing.
void CoopSave_Leave(void);

// One line for the player after a session that added something to this game's own save: "Kept from this session:
// Corneria (medal), Meteo." Otherwise "", and "" again from the next session's level start on.
const char* CoopSave_KeptLine(void);

// Follow-up item 7: the ending was seen in this session, for a host whose copy already had the flag. Ignored outside a
// session; cleared at the first CoopSave_Enter of a session.
void CoopSave_NoteEnding(void);

// Follow-up item 7: separate co-op ranking table. 10 rows of 21 bytes: 3 name bytes, route, lives, medal (2 bytes,
// little-endian), then 7 PlanetStats (2 bytes each), as in the save's ranking table. Returns how many rows are stored
// (0 to 10). The file is written once in CoopSave_Leave, after the session, from rows the session added or changed.
#define COOP_SAVE_RANKS 10
#define COOP_SAVE_RANK_ROW_SIZE 21
int32_t CoopSave_CoopRanks(uint8_t rows[COOP_SAVE_RANKS][COOP_SAVE_RANK_ROW_SIZE]);

// Nonzero from CoopSave_Enter to CoopSave_Leave: what the hook in Save_WriteData (src/sys/sys_joybus.c) reads.
int32_t CoopSave_WriteBlocked(void);

// The bytes of a save that are the session's, for the state hash: everything but the settings and the checksum.
typedef struct {
    uint16_t offset;
    uint16_t size;
    const char* name;
} CoopSaveRange;

// The ranges, in save order; returns how many.
int32_t CoopSave_ProgressRanges(const CoopSaveRange** ranges);

#ifdef __cplusplus
}
#endif
