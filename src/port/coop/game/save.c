// The session's save (decision 0009 item 8). See save.h.

#include "save.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "global.h"
#include "port/coop/game/app_folder.h"
#include "port/coop/log/coop_log.h"

// src/engine/fox_save.c
u16 Save_Checksum(Save* arg0);

#define SAVE_DATA_SIZE ((uint16_t) sizeof(SaveData))

// What a client keeps of its own: the sound mode and the volumes (0x14 to 0x17), the two language bytes (0xEB, 0xEC),
// and the checksum, which follows from the rest. Everything between is the session's.
static const CoopSaveRange sProgress[] = {
    { offsetof(SaveData, planet), offsetof(SaveData, soundMode) - offsetof(SaveData, planet),
      "gSaveFile.planet" }, // planet[16], pad10
    { offsetof(SaveData, rankNameEntry), offsetof(SaveData, textLanguage) - offsetof(SaveData, rankNameEntry),
      "gSaveFile.ranking" }, // rankNameEntry to unk_EA
    { offsetof(SaveData, padEE), sizeof(SaveData) - offsetof(SaveData, padEE), "gSaveFile.padEE" }, // [0]: ending seen
};

_Static_assert(sizeof(Save) == COOP_SAVE_SIZE, "a Save is not COOP_SAVE_SIZE bytes");
_Static_assert(offsetof(Save, checksum) == sizeof(SaveData), "the checksum does not follow the data");
_Static_assert(offsetof(SaveData, soundMode) == 0x14 && offsetof(SaveData, sfxVolume) == 0x17 &&
                   offsetof(SaveData, rankNameEntry) == 0x18,
               "the settings are not where the ranges leave them out");
_Static_assert(offsetof(SaveData, textLanguage) == 0xEB && offsetof(SaveData, padEE) == 0xED,
               "the language bytes are not where the ranges leave them out");

#define PLANETS ARRAY_COUNT(gSaveFile.save.data.planet)

// Save slot -> name (include/sf64level.h: PlanetId 0 to 12, then SAVE_SLOT_SOLAR, SAVE_SLOT_VENOM_1,
// SAVE_SLOT_VENOM_2).
static const char* const sPlanetNames[] = { "Meteo",   "Area 6",  "Bolse",   "Sector Z", "Sector X", "Sector Y",
                                            "Katina",  "Macbeth", "Zoness",  "Corneria", "Titania",  "Aquas",
                                            "Fortuna", "Solar",   "Venom 1", "Venom 2" };
// The order the kept planets are named in: as the map has them, from Corneria to Venom.
static const u8 sPlanetOrder[] = { PLANET_CORNERIA, PLANET_METEO,   PLANET_SECTOR_Y,   PLANET_FORTUNA,
                                   PLANET_KATINA,   PLANET_AQUAS,   PLANET_SECTOR_X,   SAVE_SLOT_SOLAR,
                                   PLANET_ZONESS,   PLANET_TITANIA, PLANET_MACBETH,    PLANET_SECTOR_Z,
                                   PLANET_BOLSE,    PLANET_AREA_6,  SAVE_SLOT_VENOM_1, SAVE_SLOT_VENOM_2 };

_Static_assert(sizeof(PlanetData) == 1 && offsetof(SaveData, planet) == 0,
               "a planet is not one byte at the save's start");
_Static_assert(ARRAY_COUNT(sPlanetNames) == PLANETS && ARRAY_COUNT(sPlanetOrder) == PLANETS,
               "a planet of the save has no name or no place in the order");
_Static_assert(PLANET_CORNERIA == 9 && PLANET_FORTUNA == 12 && SAVE_SLOT_SOLAR == 13 && SAVE_SLOT_VENOM_2 == 15,
               "the save slots are not where the names have them");

#define COOP_RANK_FILE "coop_ranking.dat"
#define COOP_RANK_HEAD 12
static const char sRankMagic[8] = { 'S', 'F', 'C', 'R', 'A', 'N', 'K', '1' };

static bool sEntered = false;
// What a session earns (decision 0017, K2). The planet bytes the session began with: what the first CoopSave_Enter of
// the session put into memory. A level start that comes again in the same session (a recovery) leaves them alone.
static u8 sBegan[PLANETS];
// What the session's own play earned, noted by the game's save hooks (played, clear, medal): ORed with the flags new
// since sBegan, so a planet the host had already cleared is still earned by the players who play it.
static u8 sEarned[PLANETS];
// Follow-up item 7: separate co-op ranking rows and ending flag. The session-start snapshot is taken at the first
// CoopSave_Enter of a session, as for sBegan.
static u8 sBeganRanks[COOP_SAVE_RANKS][COOP_SAVE_RANK_ROW_SIZE];
static bool sBeganEnding;
static bool sEndingEarned;
// "Kept from this session: Corneria (medal), Meteo." after a session that added something to this game's own save,
// "" otherwise and from the next session's start on.
static char sKept[768];

int32_t CoopSave_ProgressRanges(const CoopSaveRange** ranges) {
    *ranges = sProgress;
    return (int32_t) ARRAY_COUNT(sProgress);
}

int32_t CoopSave_WriteBlocked(void) {
    return sEntered;
}

void CoopSave_FromGame(uint8_t out[COOP_SAVE_SIZE]) {
    Save copy = gSaveFile.save;

    copy.checksum = Save_Checksum(&copy);
    memcpy(out, copy.raw, SAVE_DATA_SIZE);
    out[SAVE_DATA_SIZE] = (uint8_t) copy.checksum;
    out[SAVE_DATA_SIZE + 1] = (uint8_t) (copy.checksum >> 8);
}

// The 16 planet bytes as hex, for the co-op log: who holds what is the first thing to read when a map parts.
static void Planets_Text(const u8* raw, char* out, size_t cap) {
    size_t used = 0;
    s32 i;

    out[0] = '\0';
    for (i = 0; (i < (s32) ARRAY_COUNT(gSaveFile.save.data.planet)) && (used < cap); i++) {
        used += (size_t) snprintf(out + used, cap - used, "%s%02x", (i != 0) ? " " : "", raw[i]);
    }
}

// One ranking row as 21 bytes: 3 name bytes, route, lives, medal (2 bytes, little-endian), 7 PlanetStats (14 bytes).
static void Rank_Row(const SaveData* data, int row, u8 out[COOP_SAVE_RANK_ROW_SIZE]) {
    memcpy(out, data->rankNameEntry[row], 3);
    out[3] = data->rankingRoute[row];
    out[4] = data->rankingLives[row];
    out[5] = (u8) data->rankingMedal[row];
    out[6] = (u8) (data->rankingMedal[row] >> 8);
    memcpy(out + 7, (const u8*) data->stats[row], 14);
}

static bool Rank_Any(const u8 row[COOP_SAVE_RANK_ROW_SIZE]) {
    int i;

    for (i = 0; i < COOP_SAVE_RANK_ROW_SIZE; i++) {
        if (row[i] != 0) {
            return true;
        }
    }
    return false;
}

static bool Rank_Same(const u8 a[COOP_SAVE_RANK_ROW_SIZE], const u8 b[COOP_SAVE_RANK_ROW_SIZE]) {
    return memcmp(a, b, COOP_SAVE_RANK_ROW_SIZE) == 0;
}

static bool Rank_FileRead(u8 rows[COOP_SAVE_RANKS][COOP_SAVE_RANK_ROW_SIZE], int32_t* count) {
    char folder[512];
    char path[768];
    u8 head[COOP_RANK_HEAD];
    FILE* f;
    int32_t i;

    *count = 0;
    memset(rows, 0, COOP_SAVE_RANKS * COOP_SAVE_RANK_ROW_SIZE);
    CoopAppFolder_Path(folder, sizeof(folder));
    if (folder[0] == '\0') {
        return false;
    }
    snprintf(path, sizeof(path), "%s/%s", folder, COOP_RANK_FILE);
    f = fopen(path, "rb");
    if (f == NULL) {
        return false;
    }
    if ((fread(head, 1, sizeof(head), f) != sizeof(head)) || (memcmp(head, sRankMagic, 8) != 0) ||
        (head[8] != 1) || (head[9] > COOP_SAVE_RANKS)) {
        fclose(f);
        return false;
    }
    *count = head[9];
    for (i = 0; i < *count; i++) {
        if (fread(rows[i], 1, COOP_SAVE_RANK_ROW_SIZE, f) != COOP_SAVE_RANK_ROW_SIZE) {
            *count = 0;
            memset(rows, 0, COOP_SAVE_RANKS * COOP_SAVE_RANK_ROW_SIZE);
            fclose(f);
            return false;
        }
    }
    fclose(f);
    return true;
}

static bool Rank_FileWrite(const u8 rows[COOP_SAVE_RANKS][COOP_SAVE_RANK_ROW_SIZE], int32_t count) {
    char folder[512];
    char path[768];
    u8 head[COOP_RANK_HEAD];
    FILE* f;
    int32_t i;
    bool ok;

    CoopAppFolder_Path(folder, sizeof(folder));
    if ((folder[0] == '\0') || (count < 0) || (count > COOP_SAVE_RANKS)) {
        return false;
    }
    snprintf(path, sizeof(path), "%s/%s", folder, COOP_RANK_FILE);
    f = fopen(path, "wb");
    if (f == NULL) {
        return false;
    }
    memset(head, 0, sizeof(head));
    memcpy(head, sRankMagic, 8);
    head[8] = 1;
    head[9] = (u8) count;
    ok = fwrite(head, 1, sizeof(head), f) == sizeof(head);
    for (i = 0; ok && (i < count); i++) {
        ok = fwrite(rows[i], 1, COOP_SAVE_RANK_ROW_SIZE, f) == COOP_SAVE_RANK_ROW_SIZE;
    }
    if (fclose(f) != 0) {
        ok = false;
    }
    return ok;
}

// The session's ranking rows that are not rows the session began with (and not duplicates of each other), merged in
// front of the rows already in the separate co-op ranking file, up to 10. Returns how many new rows were written.
static int32_t Rank_Collect(const SaveData* session) {
    u8 stored[COOP_SAVE_RANKS][COOP_SAVE_RANK_ROW_SIZE];
    u8 added[COOP_SAVE_RANKS][COOP_SAVE_RANK_ROW_SIZE];
    u8 merged[COOP_SAVE_RANKS][COOP_SAVE_RANK_ROW_SIZE];
    int32_t storedCount = 0;
    int32_t addedCount = 0;
    int32_t mergedCount = 0;
    int32_t r, i;

    Rank_FileRead(stored, &storedCount);
    for (r = 0; r < COOP_SAVE_RANKS; r++) {
        u8 row[COOP_SAVE_RANK_ROW_SIZE];
        bool old = false;
        bool dup = false;

        Rank_Row(session, r, row);
        if (!Rank_Any(row)) {
            continue;
        }
        for (i = 0; i < COOP_SAVE_RANKS; i++) {
            if (Rank_Same(row, sBeganRanks[i])) {
                old = true;
                break;
            }
        }
        if (old) {
            continue;
        }
        for (i = 0; i < addedCount; i++) {
            if (Rank_Same(row, added[i])) {
                dup = true;
                break;
            }
        }
        if (!dup && (addedCount < COOP_SAVE_RANKS)) {
            memcpy(added[addedCount++], row, COOP_SAVE_RANK_ROW_SIZE);
        }
    }
    if (addedCount == 0) {
        return 0;
    }
    for (i = 0; (i < addedCount) && (mergedCount < COOP_SAVE_RANKS); i++) {
        memcpy(merged[mergedCount++], added[i], COOP_SAVE_RANK_ROW_SIZE);
    }
    for (i = 0; (i < storedCount) && (mergedCount < COOP_SAVE_RANKS); i++) {
        bool dup = false;
        int32_t j;

        for (j = 0; j < mergedCount; j++) {
            if (Rank_Same(stored[i], merged[j])) {
                dup = true;
                break;
            }
        }
        if (!dup) {
            memcpy(merged[mergedCount++], stored[i], COOP_SAVE_RANK_ROW_SIZE);
        }
    }
    return Rank_FileWrite(merged, mergedCount) ? addedCount : 0;
}

int32_t CoopSave_CoopRanks(uint8_t rows[COOP_SAVE_RANKS][COOP_SAVE_RANK_ROW_SIZE]) {
    int32_t count = 0;

    Rank_FileRead(rows, &count);
    return count;
}

void CoopSave_NoteEnding(void) {
    if (sEntered) {
        sEndingEarned = true;
    }
}

void CoopSave_Enter(const uint8_t save[COOP_SAVE_SIZE]) {
    Save merged = gSaveFile.save; // this game's own, so its settings stay
    Save sent;
    u16 sentChecksum = (u16) (save[SAVE_DATA_SIZE] | (save[SAVE_DATA_SIZE + 1] << 8));
    char planets[64];
    size_t i;
    int r;

    memcpy(sent.raw, save, SAVE_DATA_SIZE);
    for (i = 0; i < ARRAY_COUNT(sProgress); i++) {
        memcpy(merged.raw + sProgress[i].offset, save + sProgress[i].offset, sProgress[i].size);
    }
    // As Save_Write leaves memory, without the write.
    merged.checksum = Save_Checksum(&merged);
    gSaveFile.save = merged;
    gSaveFile.backup = merged;
    if (!sEntered) {
        memcpy(sBegan, merged.raw, sizeof(sBegan));
        memset(sEarned, 0, sizeof(sEarned));
        sEndingEarned = false;
        sBeganEnding = merged.data.padEE[0] == 1;
        for (r = 0; r < COOP_SAVE_RANKS; r++) {
            Rank_Row(&merged.data, r, sBeganRanks[r]);
        }
        sKept[0] = '\0';
    }
    sEntered = true;

    Planets_Text(merged.raw, planets, sizeof(planets));
    CoopLog_Write(COOP_LOG_SESSION, false,
                  "save: this session plays on the host's progress, planets %s%s; this game keeps its own sound "
                  "settings, and no save is written until the session ends",
                  planets, (Save_Checksum(&sent) == sentChecksum) ? "" : " (its checksum does not match)");
}

void CoopSave_NoteEarn(int32_t slot, CoopSaveEarn what, int32_t expert) {
    union {
        PlanetData flags;
        u8 raw;
    } planet = { 0 };

    if (!sEntered || (slot < 0) || (slot >= PLANETS)) {
        return;
    }
    switch (what) {
        case COOP_SAVE_EARN_PLAYED:
            planet.flags.played = 1;
            break;
        case COOP_SAVE_EARN_CLEAR:
            if (expert) {
                planet.flags.expertClear = 1;
            } else {
                planet.flags.normalClear = 1;
            }
            break;
        case COOP_SAVE_EARN_MEDAL:
            if (expert) {
                planet.flags.expertMedal = 1;
            } else {
                planet.flags.normalMedal = 1;
            }
            break;
        default:
            break;
    }
    sEarned[slot] |= planet.raw;
}

// The five flags of a planet byte (PlanetData, include/sf64save.h); the three bits below them are unused.
static u8 Planet_Flags(void) {
    union {
        PlanetData flags;
        u8 raw;
    } all = { 0 };

    all.flags.played = 1;
    all.flags.normalClear = 1;
    all.flags.normalMedal = 1;
    all.flags.expertClear = 1;
    all.flags.expertMedal = 1;
    return all.raw;
}

// "Corneria (medal), Meteo" for the flags of `kept`, one byte per planet; "" for none. A planet stands alone when its
// normal clear was kept, and says what else or what instead: played (flown, not cleared), expert, medal, expert medal.
static void Kept_Text(const u8* kept, char* out, size_t cap) {
    size_t used = 0;
    s32 i;

    out[0] = '\0';
    for (i = 0; (i < PLANETS) && (used < cap); i++) {
        s32 slot = sPlanetOrder[i];
        union {
            u8 raw;
            PlanetData flags;
        } planet;
        const char* words[4];
        s32 count = 0;
        s32 w;

        planet.raw = kept[slot];
        if (planet.raw == 0) {
            continue;
        }
        if (planet.flags.played && !planet.flags.normalClear && !planet.flags.expertClear) {
            words[count++] = "played";
        }
        if (planet.flags.expertClear) {
            words[count++] = "expert";
        }
        if (planet.flags.normalMedal) {
            words[count++] = "medal";
        }
        if (planet.flags.expertMedal) {
            words[count++] = "expert medal";
        }
        used += (size_t) snprintf(out + used, cap - used, "%s%s", (used != 0) ? ", " : "", sPlanetNames[slot]);
        for (w = 0; (w < count) && (used < cap); w++) {
            used += (size_t) snprintf(out + used, cap - used, "%s%s%s", (w == 0) ? " (" : ", ", words[w],
                                      (w == count - 1) ? ")" : "");
        }
    }
}

const char* CoopSave_KeptLine(void) {
    return sKept;
}

void CoopSave_Leave(void) {
    Save session;
    u8 kept[PLANETS];
    u8 flags = Planet_Flags();
    char planets[64];
    char names[sizeof(sKept) - 32];
    size_t used;
    bool any = false;
    bool ending;
    int32_t rankRows;
    s32 i;

    if (!sEntered) {
        return;
    }
    sEntered = false;
    sKept[0] = '\0';
    session = gSaveFile.save; // the session's copy as the session leaves it
    // As at boot (src/engine/fox_game.c, GSTATE_CHECK_SAVE), but a file that cannot be read is left alone: nothing is
    // written over it, so nothing of the session is kept.
    if (Save_Read() != 0) {
        gSaveFile.save = gDefaultSave;
        gSaveFile.backup = gDefaultSave;
        CoopLog_Write(COOP_LOG_SESSION, false,
                      "save: the session is over, and this game's own save file could not be read: nothing is "
                      "written, and what the session earned is not kept");
        return;
    }
    Planets_Text(gSaveFile.save.raw, planets, sizeof(planets));
    // What the session earned (decision 0017, K2): the flags its copy holds now and did not begin with, plus the
    // events the session's own play noted (so a planet the host had cleared before still counts). Of those, the ones
    // this game's own save does not have yet are kept: an OR, which cannot take a flag away. The ranking table is not
    // written into the single-player save; its new rows go to the separate co-op ranking file.
    for (i = 0; i < PLANETS; i++) {
        u8 earned = (u8) ((session.raw[i] & ~sBegan[i]) | sEarned[i]);

        kept[i] = (u8) (earned & ~gSaveFile.save.raw[i] & flags);
        any = any || (kept[i] != 0);
    }
    ending = ((session.data.padEE[0] == 1 && !sBeganEnding) || sEndingEarned) && (gSaveFile.save.data.padEE[0] != 1);
    rankRows = Rank_Collect(&session.data);
    Kept_Text(kept, names, sizeof(names));
    used = strlen(names);
    if (ending) {
        snprintf(names + used, sizeof(names) - used, "%sending", (used != 0) ? ", " : "");
    }
    if (!any && !ending) {
        CoopLog_Write(COOP_LOG_SESSION, false,
                      "save: the session is over, this game's own save is back from its file, planets %s; the "
                      "session earned nothing this save does not have, so nothing is written",
                      planets);
        if (rankRows > 0) {
            CoopLog_Write(COOP_LOG_SESSION, false, "save: co-op ranking rows kept: %d", rankRows);
        }
        return;
    }
    for (i = 0; i < PLANETS; i++) {
        gSaveFile.save.raw[i] |= kept[i];
    }
    if (ending) {
        gSaveFile.save.data.padEE[0] = 1;
    }
    // The one real write of a session, after it: the game's own Save_Write, with its checksum and its backup copy.
    // It returns Save_WriteData's answer, true when the file was written (src/sys/sys_joybus.c).
    if (!Save_Write()) {
        CoopLog_Write(COOP_LOG_SESSION, false,
                      "save: the session is over, this game's own save is back from its file, planets %s; the save "
                      "file could not be written, so what the session earned is not kept: %s",
                      planets, names);
        return;
    }
    snprintf(sKept, sizeof(sKept), "Kept from this session: %s.", names);
    Planets_Text(gSaveFile.save.raw, planets, sizeof(planets));
    CoopLog_Write(COOP_LOG_SESSION, false,
                  "save: the session is over, this game's own save is back from its file and keeps what the session "
                  "earned: %s; planets now %s, written to the save file",
                  names, planets);
    if (rankRows > 0) {
        CoopLog_Write(COOP_LOG_SESSION, false, "save: co-op ranking rows kept: %d", rankRows);
    }
}
