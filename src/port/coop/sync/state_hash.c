// State hash per game frame (WP-04). See state_hash.h for how to switch the log on.
//
// The hash is FNV-1a (64 bit) over the raw bytes of the simulation state, one hash per region plus a total over all
// regions. Regions: the players (all of them: CoopPlayers_Count(), gCamCount stays 1 in co-op), the fixed object arrays
// (src/engine/fox_context.c), the all-range scenery buffer, the RNG seeds (src/sys/sys_math.c) and a list of key
// globals.
//
// Pointers differ from run to run (address space layout randomisation) and from build to build, so they are never
// hashed as they are:
// - ObjectInfo.draw/dList, .action and .hitbox are cleared. They follow from the object id, which is hashed.
// - Effect.unk_74 (a display list) and Player.sfx.srcPos/srcVel (sound sources) are cleared.
// - Actor.iwork[] holds plain numbers and, in some actors, pointers to other objects (for example
//   src/overlays/ovl_i5/fox_ti.c:694-697). A value that points into one of the hashed arrays is replaced by
//   (array, byte offset); any other value above 32 bits is replaced by one fixed marker, except in co-op, where
//   negative numbers stay what they are.
// Padding bytes are hashed too. The game clears every object byte by byte before use (Actor_Initialize and friends
// in src/engine/fox_enmy.c:156-210, Player_InitializeAll in src/engine/fox_play.c:2605), so padding is 0 unless
// the game wrote it.
//
// Co-op hashes differently from single player: negative numbers in Actor.iwork[] (NormalizeWord), free gScenery360
// slots (HashScenery360), the per-player arrays, the co-op slots and return counters (HashPlayerArrays), the team
// member arrays (HashTeamArrays), the progress in the save (HashSave), and it leaves out the per-player values of
// players who are not in the level (HashPerPlayer) and what follows the camera a client draws and only sound or draw
// code reads (ClearViewState, ClearPlayerViewState). With co-op off the hash stays as it was, so a single-player log
// still lines up with one from an older build (docs/coop/QA.md, test plan item 1).
//
// The listener runs on GamePreUpdateEvent, before any game logic of the frame, so the hash of frame N is the state
// after frame N-1. It runs after the input replay listener (EVENT_PRIORITY_LOW runs first, see
// src/port/hooks/impl/EventSystem.cpp:27-29), so on frame 0 it sees the seeds the replay restored.

#include "state_hash.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "port/hooks/Events.h"
#include "port/coop/game/players.h"
#include "port/coop/game/save.h"
#include "port/coop/game/vehicles.h"
#include "port/coop/test/stop_signal.h"

#if defined(__linux__) && !defined(__ANDROID__)
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#define HASH_CRASH_END 1 // CoopStateHash_EndCrash, see CoopStopSignal_AddCrashEnd (stop_signal.h)
#endif
#include "port/coop/game/team.h"
#include "port/coop/game/aim.h"
#include "port/coop/game/modes.h" // COOP: the game mode in the hash
#include "port/coop/game/rules.h" // COOP: shared lives and friendly fire in the hash
#include "port/coop/sync/voice_clock.h"
#include "port/coop/test/switches.h"

// src/sys/sys_math.c
extern s32 sRandSeed1;
extern s32 sRandSeed2;
extern s32 sRandSeed3;
extern s32 sSeededRandSeed1;
extern s32 sSeededRandSeed2;
extern s32 sSeededRandSeed3;

#define FNV_OFFSET 0xCBF29CE484222325ULL
#define FNV_PRIME 0x100000001B3ULL
#define FOREIGN_POINTER 0xFFFFFFFFFFFFFFFEULL
#define SCENERY360_COUNT 200 // MEM_ARRAY_ALLOCATE(gScenery360, 200), src/engine/fox_play.c:2958
#define VIEW_LOG_PERIOD 100  // frames between two "# view" lines

static const char* sRegionNames[COOP_HASH_REGION_COUNT] = {
    "players", "actors",     "bosses", "effects", "items", "scenery",
    "sprites", "scenery360", "shots",  "misc",    "rng",   "globals",
};

typedef struct {
    uintptr_t base;
    size_t size;
} HashRange;

enum {
    RANGE_PLAYERS,
    RANGE_ACTORS,
    RANGE_BOSSES,
    RANGE_EFFECTS,
    RANGE_ITEMS,
    RANGE_SCENERY,
    RANGE_SPRITES,
    RANGE_SCENERY360,
    RANGE_SHOTS,
    RANGE_COUNT,
};

static HashRange sRanges[RANGE_COUNT];

// One value per player, outside the Player struct, that the simulation reads. Why the other per-player arrays are left
// out: docs/coop/NOTES.md, 2026-11-06, #67. gLifeCount, gBombCount and gPlayerScores are in HashGlobals.
typedef struct {
    const char* name;
    void* array; // COOP_PLAYERS_MAX values
    size_t size; // of one value
} PlayerArray;

#define PLAYER_ARRAY(array) { #array, (array), sizeof((array)[0]) }

static const PlayerArray sPlayerArrays[] = {
    PLAYER_ARRAY(gLeftWingHealth),       PLAYER_ARRAY(gRightWingHealth), PLAYER_ARRAY(gLaserStrength),
    PLAYER_ARRAY(gChargeTimers),         PLAYER_ARRAY(gUturnDownTimers), PLAYER_ARRAY(gUturnBrakeTimers),
    PLAYER_ARRAY(gLoopDownTimers),       PLAYER_ARRAY(gLoopBoostTimers), PLAYER_ARRAY(gLeftWingDebrisTimer),
    PLAYER_ARRAY(gRightWingDebrisTimer), PLAYER_ARRAY(gHasShield),       PLAYER_ARRAY(gShieldTimer),
    PLAYER_ARRAY(gShieldAlpha),          PLAYER_ARRAY(gCoopTankState),
    PLAYER_ARRAY(gCoopMarineState),
};

static FILE* sLog = NULL;
#ifdef HASH_CRASH_END
static int sLogFd = -1;                  // sLog's file, for CoopStateHash_EndCrash, which may not use stdio
static volatile sig_atomic_t sEnded = 0; // the closing line is in the file
#endif
static CoopStateDump* sDump = NULL;         // while ComputeDump runs
static const uint64_t* sDumpRegions = NULL; // its out->region, to name the region of a chunk from its hash pointer
static bool sStarted = false;
static u32 sFrame = 0;
static s64 sPokeFrame = -1;
static s32 sPokePlayer = -1;
static s64 sProbePeriod = 0;
static u32 sSlotsPeriod = VIEW_LOG_PERIOD; // SF64_COOP_HASH_SLOTS_EVERY: frames between two "# slots" lines (#284)

static void Fnv(uint64_t* h, const void* data, size_t size) {
    const u8* p = (const u8*) data;
    size_t i;

    for (i = 0; i < size; i++) {
        *h ^= p[i];
        *h *= FNV_PRIME;
    }
}

// What a hashed value is written back as when a repair restores it (decision 0016). The same traversal that hashes
// the state restores it, so a variable that is hashed cannot be left out of a restore.
typedef enum {
    K_NONE, // no way to write it: it has to be equal already
    K_RAW,  // the bytes are the variable
    K_PLAYER,
    K_ACTOR,
    K_BOSS,
    K_EFFECT,
    K_ITEM,
    K_SCENERY,
    K_SPRITE,
    K_SCENERY360,
    K_SHOT,
    K_SLOT,
    K_RETURN_TIMER,
} RestoreKind;

// The stream of a dump (desync_dump.h) as a list of chunks, while CoopStateHash_Restore runs.
typedef struct {
    const uint8_t* name;
    uint8_t nameLen;
    int32_t index;
    uint32_t size;
    const uint8_t* bytes;
    bool used;
} RestoreChunk;

#define RESTORE_WHY 192
#define RESTORE_NAMES 6

static struct {
    bool active;
    bool failed;
    bool dry; // first pass: everything is checked on a copy, nothing is written
    char why[RESTORE_WHY];
    RestoreChunk* chunks;
    uint32_t count;
    uint32_t cursor;
    uint32_t written;
    char names[RESTORE_NAMES][40];
} sRestore;

static void Restore_Fail(const char* format, const char* name, int32_t index) {
    if (!sRestore.failed) {
        sRestore.failed = true;
        snprintf(sRestore.why, sizeof(sRestore.why), format, name, (int) index);
    }
}

static bool Restore_Word(uint64_t value, uintptr_t* out);
static void Restore_Write(RestoreKind kind, void* dest, const uint8_t* in, size_t size, const char* name, int32_t index);

// The chunk of the stream with this name and index. Chunks come in the order they were hashed, so the one after the
// last found is tried first.
static RestoreChunk* Restore_Find(const char* name, int32_t index) {
    size_t len = strlen(name);
    uint32_t n;

    for (n = 0; n < sRestore.count; n++) {
        RestoreChunk* c = &sRestore.chunks[(sRestore.cursor + n) % sRestore.count];

        if (!c->used && (c->index == index) && (c->nameLen == len) && (memcmp(c->name, name, len) == 0)) {
            sRestore.cursor = (uint32_t) ((c - sRestore.chunks) + 1) % sRestore.count;
            return c;
        }
    }
    return NULL;
}

// A value of the traversal while restoring: equal already, or written from the stream.
static void Restore_One(const char* name, int32_t index, const void* data, size_t size, void* dest, RestoreKind kind) {
    RestoreChunk* c;

    if (sRestore.failed) {
        return;
    }
    c = Restore_Find(name, index);
    if (c == NULL) {
        Restore_Fail("this game has %s[%d], the stream does not", name, index);
        return;
    }
    c->used = true;
    if (c->size != size) {
        Restore_Fail("%s[%d] is another size in the stream", name, index);
        return;
    }
    if (memcmp(data, c->bytes, size) == 0) {
        return;
    }
    if ((dest == NULL) && (kind != K_SLOT) && (kind != K_RETURN_TIMER)) {
        Restore_Fail("%s[%d] differs and cannot be written", name, index);
        return;
    }
    if (sRestore.written < RESTORE_NAMES) {
        snprintf(sRestore.names[sRestore.written], sizeof(sRestore.names[0]), "%s[%d]", name, (int) index);
    }
    sRestore.written++;
    if (sRestore.dry) {
        // The same write on a copy, so that a stream that does not fit changes nothing here.
        if (dest != NULL) {
            void* copy = malloc(size);

            if (copy == NULL) {
                Restore_Fail("no memory to check %s[%d]", name, index);
                return;
            }
            memcpy(copy, dest, size);
            Restore_Write(kind, copy, c->bytes, size, name, index);
            free(copy);
        } else if (size != sizeof(int32_t)) {
            Restore_Fail("%s[%d] is not one number", name, index);
        }
        return;
    }
    Restore_Write(kind, dest, c->bytes, size, name, index);
}

// Every hashed value or element goes through here, so a dump holds exactly the bytes the hash saw (WP-23). `dest` is
// the variable it came from and `kind` how to write one back, for a repair; with neither, a restore only checks it.
static void HashNamedTo(uint64_t* h, const char* name, int32_t index, const void* data, size_t size, void* dest,
                        RestoreKind kind) {
    if (sRestore.active) {
        Restore_One(name, index, data, size, dest, kind);
        return;
    }
    Fnv(h, data, size);
    if (sDump != NULL) {
        CoopStateDump* d = sDump;

        if ((d->used + size > d->cap) || (d->count >= d->chunkCap)) {
            d->overflow = true;
            return;
        }
        memcpy(d->bytes + d->used, data, size);
        d->chunks[d->count].name = name;
        d->chunks[d->count].index = index;
        d->chunks[d->count].region = (uint8_t) (h - sDumpRegions);
        d->chunks[d->count].size = (uint32_t) size;
        d->chunks[d->count].offset = (uint32_t) d->used;
        d->count++;
        d->used += size;
    }
}

static void HashNamed(uint64_t* h, const char* name, int32_t index, const void* data, size_t size) {
    HashNamedTo(h, name, index, data, size, NULL, K_NONE);
}

// What says which level and part this is: a repair never writes it, the games have to be there already.
#define HASH_VAR_EQUAL(h, var) HashNamed((h), #var, -1, &(var), sizeof(var))
#define HASH_VAR(h, var) HashNamedTo((h), #var, -1, &(var), sizeof(var), &(var), K_RAW)

// One value per team member, beyond gTeamShields, that the simulation reads. WP-17 puts human players in these slots.
// Only the slots from `first` up to `end` are read as a team member's: gTeamDamage drains for Falco to Peppy
// (src/engine/fox_play.c:7029), shields are restored from Falco up (src/engine/fox_play.c:2935).
typedef struct {
    const char* name;
    s32* array;
    s32 count;
    s32 first;
    s32 end;
} TeamArray;

#define TEAM_ARRAY(array, first, end) { #array, (array), ARRAY_COUNT(array), (first), (end) }

static const TeamArray sTeamArrays[] = {
    TEAM_ARRAY(gTeamDamage, TEAM_ID_FALCO, TEAM_ID_PEPPY + 1),
    TEAM_ARRAY(gSavedTeamShields, TEAM_ID_FALCO, TEAM_ID_MAX),
    TEAM_ARRAY(gPrevPlanetTeamShields, TEAM_ID_FALCO, TEAM_ID_MAX),
    TEAM_ARRAY(D_ctx_80177C58, TEAM_ID_FALCO, TEAM_ID_MAX),
    TEAM_ARRAY(gTeamEventActorIndex, TEAM_ID_FOX, ARRAY_COUNT(gTeamEventActorIndex)),
    TEAM_ARRAY(D_enmy_Timer_80161670, TEAM_ID_FOX, ARRAY_COUNT(D_enmy_Timer_80161670)),
};

static bool PlayersValid(void) {
    return (gGameState == GSTATE_PLAY) && (gPlayer != NULL) && (CoopPlayers_Count() >= 1) &&
           (CoopPlayers_Count() <= COOP_PLAYERS_MAX);
}

// With co-op off every slot of a per-player array counts, used or not. In co-op a slot counts only while its player is
// in the level. A waiting player's values are what an earlier level or versus match left, which clients need not
// share, and joining overwrites them (CoopPlayers_JoinFromPlayer0). An out player's stop changing, and were hashed
// until then.
static bool PlayerValuesCount(s32 i) {
    if (!CoopPlayers_IsCoop()) {
        return true;
    }
    return (i < CoopPlayers_Count()) && !CoopPlayers_IsParked(i);
}

static bool Scenery360Valid(void) {
    return (gGameState == GSTATE_PLAY) && (gLevelMode == LEVELMODE_ALL_RANGE) && (gScenery360 != NULL);
}

static void SetRange(s32 index, const void* base, size_t size) {
    sRanges[index].base = (uintptr_t) base;
    sRanges[index].size = (base != NULL) ? size : 0;
}

static void UpdateRanges(void) {
    SetRange(RANGE_PLAYERS, PlayersValid() ? gPlayer : NULL, CoopPlayers_Count() * sizeof(Player));
    SetRange(RANGE_ACTORS, gActors, sizeof(gActors));
    SetRange(RANGE_BOSSES, gBosses, sizeof(gBosses));
    SetRange(RANGE_EFFECTS, gEffects, sizeof(gEffects));
    SetRange(RANGE_ITEMS, gItems, sizeof(gItems));
    SetRange(RANGE_SCENERY, gScenery, sizeof(gScenery));
    SetRange(RANGE_SPRITES, gSprites, sizeof(gSprites));
    SetRange(RANGE_SCENERY360, Scenery360Valid() ? gScenery360 : NULL, SCENERY360_COUNT * sizeof(Scenery360));
    SetRange(RANGE_SHOTS, gPlayerShots, sizeof(gPlayerShots));
}

// A pointer into a hashed array becomes (array, offset); any other value too large for 32 bits becomes a marker. In
// co-op a negative number stays: the game's s32 values sign-extend into the word, so its top half is all ones, and no
// user-space pointer looks like that.
static uint64_t NormalizeWord(uintptr_t value) {
    s32 i;

    if (value == 0) {
        return 0;
    }
    for (i = 0; i < RANGE_COUNT; i++) {
        if ((sRanges[i].size != 0) && (value >= sRanges[i].base) && (value < sRanges[i].base + sRanges[i].size)) {
            return ((uint64_t) (i + 1) << 56) | (uint64_t) (value - sRanges[i].base);
        }
    }
    if ((uint64_t) value > 0xFFFFFFFFULL) {
        if (CoopPlayers_IsCoop() && (((uint64_t) value >> 32) == 0xFFFFFFFFULL)) {
            return (uint64_t) value;
        }
        return FOREIGN_POINTER;
    }
    return (uint64_t) value;
}

static void ClearInfoPointers(ObjectInfo* info) {
    info->draw = NULL;
    info->action = NULL;
    info->hitbox = NULL;
}

// Where an object is for the sound engine, as seen from the camera a client draws. In co-op that differs between
// clients with nothing wrong. Only sound and draw code read it: docs/coop/NOTES.md, 2026-11-06, #96.
static void ClearViewState(f32* sfxSource) {
    if (CoopPlayers_IsCoop()) {
        sfxSource[0] = sfxSource[1] = sfxSource[2] = 0.0f;
    }
}

// The same for a player, with what draw code writes for a player the camera sees. Same note.
static void ClearPlayerViewState(Player* player) {
    if (!CoopPlayers_IsCoop()) {
        return;
    }
    ClearViewState(player->sfxSource);
    ClearViewState(player->sfxVel);
    memset(&player->sfx, 0, sizeof(player->sfx));
    player->shadowing = 0;
    player->arwing.unk_28 = 0.0f;
    player->arwing.upperRightFlapYrot = 0.0f;
    player->arwing.bottomRightFlapYrot = 0.0f;
    player->arwing.upperLeftFlapYrot = 0.0f;
    player->arwing.bottomLeftFlapYrot = 0.0f;
}

// A per-player array, slot by slot. With co-op off that is the same bytes in the same order as hashing the array whole.
// The zeros a slot that does not count hashes as. As long as every value was an s32 or smaller, four bytes were enough;
// the vehicle arrays (#16) have 96 and 172 bytes a player, and hashing `size` bytes from a four-byte buffer read the
// data next to it: asset names on Linux, pointers on Windows, so two games of one platform agreed and a Windows and a
// Linux game parted at frame 0 in `players` (the 2026-11-09 two-PC test).
#define EMPTY_VALUE_BYTES 512

static void HashPerPlayer(uint64_t* h, const char* name, const void* array, size_t size) {
    static const u8 sEmpty[EMPTY_VALUE_BYTES] = { 0 };
    const u8* value = (const u8*) array;
    s32 i;

    if (size > sizeof(sEmpty)) { // a new, larger per-player value: make EMPTY_VALUE_BYTES bigger
        fprintf(stderr, "state hash: %s has %zu bytes a player, more than the %d of an empty slot\n", name, size,
                EMPTY_VALUE_BYTES);
        abort();
    }
    for (i = 0; i < COOP_PLAYERS_MAX; i++, value += size) {
        HashNamedTo(h, name, i, PlayerValuesCount(i) ? value : sEmpty, size, PlayerValuesCount(i) ? (void*) value : NULL, K_RAW);
    }
}

#define HASH_PER_PLAYER(h, array) HashPerPlayer((h), #array, (array), sizeof((array)[0]))

static void HashPlayers(uint64_t* h) {
    Player copy;
    s32 i;

    if (!PlayersValid()) {
        return;
    }
    for (i = 0; i < CoopPlayers_Count(); i++) {
        copy = gPlayer[i];
        copy.sfx.srcPos = NULL;
        copy.sfx.srcVel = NULL;
        ClearPlayerViewState(&copy);
        HashNamedTo(h, "gPlayer", i, &copy, sizeof(copy), &gPlayer[i], K_PLAYER);
    }
}

static void HashPlayerArrays(uint64_t* h) {
    s32 slot;
    s32 i;

    for (i = 0; i < ARRAY_COUNT(sPlayerArrays); i++) {
        HashPerPlayer(h, sPlayerArrays[i].name, sPlayerArrays[i].array, sPlayerArrays[i].size);
    }
    for (i = 0; i < CoopPlayers_Count(); i++) {
        slot = CoopPlayers_SlotState(i);
        HashNamedTo(h, "slot", i, &slot, sizeof(slot), NULL, K_SLOT);
    }
    for (i = 0; i < CoopPlayers_Count(); i++) {
        slot = CoopPlayers_ReturnTimer(i); // how long a downed player still waits (decision 0007 rule 4, #14)
        HashNamedTo(h, "returnTimer", i, &slot, sizeof(slot), NULL, K_RETURN_TIMER);
    }
}

// Whom each boss and all-range enemy follows, and whom a boss holds (#213, aim.h). Co-op only: outside co-op the slots
// are never read.
static void HashKeptTargets(uint64_t* h) {
    int32_t count;
    const int8_t* kept = CoopAim_KeptSlots(&count);

    HashNamedTo(h, "keptTarget", 0, kept, (size_t) count, (void*) kept, K_RAW);
}

static void HashTeamArrays(uint64_t* h) {
    const TeamArray* team;
    s32 i;
    const uint8_t* choices;
    int32_t count;

    for (i = 0; i < ARRAY_COUNT(sTeamArrays); i++) {
        team = &sTeamArrays[i];
        HashNamedTo(h, team->name, team->first, &team->array[team->first], (team->end - team->first) * sizeof(s32),
                    &team->array[team->first], K_RAW);
    }
    // Who flies each scene of a human-flown wingman in this level (decision 0012, src/port/coop/game/team.h).
    choices = CoopTeam_Choices(&count);
    HashNamed(h, "sceneChoice", 0, choices, count);
}

static void HashActors(uint64_t* h) {
    Actor copy;
    s32 i;
    s32 k;

    for (i = 0; i < ARRAY_COUNT(gActors); i++) {
        copy = gActors[i];
        ClearInfoPointers(&copy.info);
        ClearViewState(copy.sfxSource);
        // SectorX_SxSlippy_Draw turns it to face the camera drawn, and only draw code reads that.
        if (CoopPlayers_IsCoop() && (copy.obj.id == OBJ_ACTOR_SX_SLIPPY)) {
            copy.obj.rot.x = copy.obj.rot.y = 0.0f;
        }
        for (k = 0; k < ARRAY_COUNT(copy.iwork); k++) {
            copy.iwork[k] = (uintptr_t) NormalizeWord(copy.iwork[k]);
        }
        HashNamedTo(h, "gActors", i, &copy, sizeof(copy), &gActors[i], K_ACTOR);
    }
}

// Objects whose only pointers are in ObjectInfo.
#define HASH_INFO_ARRAY(h, Type, array, count, kind)           \
    do {                                                       \
        Type copy_;                                            \
        s32 i_;                                                \
        for (i_ = 0; i_ < (count); i_++) {                     \
            copy_ = (array)[i_];                               \
            ClearInfoPointers(&copy_.info);                    \
            HashNamedTo((h), #array, i_, &copy_, sizeof(copy_), &(array)[i_], (kind)); \
        }                                                      \
    } while (0)

// The same, for objects that also have a sound position.
#define HASH_SOUND_ARRAY(h, Type, array, count, kind)          \
    do {                                                       \
        Type copy_;                                            \
        s32 i_;                                                \
        for (i_ = 0; i_ < (count); i_++) {                     \
            copy_ = (array)[i_];                               \
            ClearInfoPointers(&copy_.info);                    \
            ClearViewState(copy_.sfxSource);                   \
            HashNamedTo((h), #array, i_, &copy_, sizeof(copy_), &(array)[i_], (kind)); \
        }                                                      \
    } while (0)

static void HashEffects(uint64_t* h) {
    Effect copy;
    s32 i;

    for (i = 0; i < ARRAY_COUNT(gEffects); i++) {
        copy = gEffects[i];
        ClearInfoPointers(&copy.info);
        copy.unk_74 = NULL;
        ClearViewState(copy.sfxSource);
        HashNamedTo(h, "gEffects", i, &copy, sizeof(copy), &gEffects[i], K_EFFECT);
    }
}

// gScenery360 comes from Memory_Allocate, which does not clear it, and the game only sets the status of each slot. So
// a free slot keeps what the memory held before (all 133 free slots in Corneria's all-range section were not zero). In
// co-op it counts as empty.
static void HashScenery360(uint64_t* h) {
    Scenery360 copy;
    s32 i;

    for (i = 0; i < SCENERY360_COUNT; i++) {
        copy = gScenery360[i];
        ClearInfoPointers(&copy.info);
        if (CoopPlayers_IsCoop() && (copy.obj.status == OBJ_FREE)) {
            memset(&copy, 0, sizeof(copy));
        }
        HashNamedTo(h, "gScenery360", i, &copy, sizeof(copy), &gScenery360[i], K_SCENERY360);
    }
}

static void HashItems(uint64_t* h) {
    Item copy;
    s32 i;

    for (i = 0; i < ARRAY_COUNT(gItems); i++) {
        copy = gItems[i];
        ClearInfoPointers(&copy.info);
        ClearViewState(copy.sfxSource);
        // ItemMeteoWarp_Draw turns it to face the camera drawn, and only Item_Draw reads that.
        if (CoopPlayers_IsCoop() && (copy.obj.id == OBJ_ITEM_METEO_WARP)) {
            copy.obj.rot.y = 0.0f;
        }
        HashNamedTo(h, "gItems", i, &copy, sizeof(copy), &gItems[i], K_ITEM);
    }
}

static void HashShots(uint64_t* h) {
    PlayerShot copy;
    s32 i;

    for (i = 0; i < ARRAY_COUNT(gPlayerShots); i++) {
        copy = gPlayerShots[i];
        ClearViewState(copy.sfxSource);
        HashNamedTo(h, "gPlayerShots", i, &copy, sizeof(copy), &gPlayerShots[i], K_SHOT);
    }
}

// The voice line's clock in the sound thread (#230, voice_clock.h): where it stands says on which frame the radio
// leaves a line. In a level only: the way in from the map and the session's level start (level_start.c) reset the
// audio heap and start the voice player over, so games that came the same way hold the same clock from there on.
// Before the first such reset the player runs on from boot, and the boot logo runs on wall-clock time. Nothing while
// the player is stopped, as its fields are left from before the reset.
static void HashVoiceClock(uint64_t* h) {
    CoopVoiceClock clock;
    u8 running;

    if (gGameState != GSTATE_PLAY) {
        return;
    }
    running = CoopVoiceClock_Read(&clock);
    HashNamed(h, "voicePlayerRunning", -1, &running, sizeof(running));
    if (running) {
        HashNamed(h, "voiceClock", -1, &clock, sizeof(clock));
    }
}

// The save (decision 0009 item 8): a session plays on the host's progress on every game, and the map, the intro skip
// and the briefing read it, so a copy that drifted shows here, named, rather than as a map that parts later. The
// settings each game keeps of its own are left out (CoopSave_ProgressRanges).
static void HashSave(uint64_t* h) {
    const CoopSaveRange* ranges;
    int32_t count = CoopSave_ProgressRanges(&ranges);
    int32_t i;

    for (i = 0; i < count; i++) {
        HashNamedTo(h, ranges[i].name, -1, gSaveFile.save.raw + ranges[i].offset, ranges[i].size,
                    gSaveFile.save.raw + ranges[i].offset, K_RAW);
    }
}

static void HashGlobals(uint64_t* h) {
    HASH_VAR_EQUAL(h, gGameState);
    HASH_VAR(h, gNextGameStateTimer);
    HASH_VAR_EQUAL(h, gPlayState);
    HASH_VAR_EQUAL(h, gLevelMode);
    HASH_VAR_EQUAL(h, gCamCount);
    HASH_VAR_EQUAL(h, gCurrentLevel);
    HASH_VAR(h, gLevelPhase);
    HASH_VAR(h, gCoopGameMode); // COOP: Endless survival, Boss Rush or Arcade
    HASH_VAR(h, gLevelType);
    HASH_VAR(h, gMissionStatus);
    HASH_VAR(h, gBossActive);
    HASH_VAR(h, gBossHealthBar);
    HASH_VAR(h, gGameFrameCount);
    HASH_VAR(h, gCsFrameCount);
    HASH_VAR(h, gObjectLoadIndex);
    HASH_VAR(h, gPathProgress);
    HASH_VAR(h, gPathVelZ);
    HASH_VAR(h, gGroundHeight);
    HASH_VAR(h, gHitCount);
    HASH_VAR(h, gRingPassCount);
    HASH_VAR(h, gTeamShields);
    HASH_PER_PLAYER(h, gLifeCount);
    HASH_PER_PLAYER(h, gBombCount);
    HASH_VAR(h, gGoldRingCount); // four slots, but not per player: [0] is the count, [1] what the HUD shows of it
    HASH_PER_PLAYER(h, gPlayerScores);
    HASH_VAR(h, gRadioState);
    HASH_VAR(h, gRadioMsgId);
    if (CoopPlayers_IsCoop()) {
        // The low-health radio timer (#87). A drifted one shows only at the next limit that draws a number, so it is
        // hashed on its own. Co-op only, so a single-player log lines up with one from an older build.
        HASH_VAR(h, gTeamLowHealthMsgTimer);
        // The co-op rules (shared or separate lives, friendly fire): they change only a co-op game, so the co-op-only
        // block keeps a single-player log in line with one from an older build.
        HASH_VAR(h, gCoopSharedLives);
        HASH_VAR(h, gCoopLives);
        HASH_VAR(h, gCoopFriendlyFire);
        HashKeptTargets(h);
        HashVoiceClock(h);
        HashSave(h);
    }
}

// ---- Restore (decision 0016): the repair of a desync writes the host's state back through the same traversal ----

// The inverse of NormalizeWord: a value that names a place in a hashed array becomes the address of that place here.
// False for what NormalizeWord cannot have made (a stream from another PC is untrusted: a number above 32 bits that is not
// a negative one and names no array, an offset that is not the start of an element) and for the marker of a pointer that
// points anywhere else, which nothing here can rebuild.
static const size_t sRangeElement[RANGE_COUNT] = {
    sizeof(Player), sizeof(Actor), sizeof(Boss),       sizeof(Effect),     sizeof(Item),
    sizeof(Scenery), sizeof(Sprite), sizeof(Scenery360), sizeof(PlayerShot),
};

static bool Restore_Word(uint64_t value, uintptr_t* out) {
    uint64_t tag = value >> 56;

    if (value == FOREIGN_POINTER) {
        return false;
    }
    if ((tag >= 1) && (tag <= RANGE_COUNT)) {
        uint64_t offset = value & 0x00FFFFFFFFFFFFFFULL;

        if ((sRanges[tag - 1].size == 0) || (offset >= sRanges[tag - 1].size) ||
            ((offset % sRangeElement[tag - 1]) != 0)) {
            return false;
        }
        *out = sRanges[tag - 1].base + (uintptr_t) offset;
        return true;
    }
    if ((value > 0xFFFFFFFFULL) && ((value >> 32) != 0xFFFFFFFFULL)) {
        return false;
    }
    *out = (uintptr_t) value;
    return true;
}

// What ClearInfoPointers took out. An object that is in use here and keeps its id keeps its own pointers; a free slot of
// this game, or an object with another id, gets what the game sets for that id (the hash holds the id, and says the
// pointers follow from it; SYNC_REPAIRED carries a fingerprint of what they stand for, since 91 places set them after
// Object_SetInfo). An object that is free in the stream keeps what this game has.
static void Restore_Info(ObjectInfo* now, const ObjectInfo* before, s16 idNow, s16 idBefore, u8 statusNow,
                         u8 statusBefore) {
    if ((statusNow == OBJ_FREE) || ((u32) idNow >= OBJ_ID_MAX) ||
        ((idNow == idBefore) && (statusBefore != OBJ_FREE))) {
        now->draw = before->draw;
        now->action = before->action;
        now->hitbox = before->hitbox;
    } else {
        ObjectInfo made;

        Object_SetInfo(&made, (u32) idNow);
        now->draw = made.draw;
        now->action = made.action;
        now->hitbox = made.hitbox;
    }
}

#define RESTORE_VIEW(now, before) memcpy((now)->sfxSource, (before)->sfxSource, sizeof((now)->sfxSource))

static void Restore_Write(RestoreKind kind, void* dest, const uint8_t* in, size_t size, const char* name,
                          int32_t index) {
    int32_t value;

    switch (kind) {
        case K_RAW:
            memcpy(dest, in, size);
            return;
        case K_SLOT:
        case K_RETURN_TIMER:
            if (size != sizeof(value)) {
                Restore_Fail("%s[%d] is not one number", name, index);
                return;
            }
            memcpy(&value, in, sizeof(value));
            if (kind == K_SLOT) {
                CoopPlayers_SetSlotState(index, value);
            } else {
                CoopPlayers_SetReturnTimer(index, value);
            }
            return;
        case K_PLAYER: {
            Player* p = (Player*) dest;
            Player before;

            if (size != sizeof(Player)) {
                break;
            }
            before = *p;
            memcpy(p, in, sizeof(Player));
            memcpy(p->sfxSource, before.sfxSource, sizeof(p->sfxSource));
            memcpy(p->sfxVel, before.sfxVel, sizeof(p->sfxVel));
            p->sfx = before.sfx;
            p->shadowing = before.shadowing;
            p->arwing.unk_28 = before.arwing.unk_28;
            p->arwing.upperRightFlapYrot = before.arwing.upperRightFlapYrot;
            p->arwing.bottomRightFlapYrot = before.arwing.bottomRightFlapYrot;
            p->arwing.upperLeftFlapYrot = before.arwing.upperLeftFlapYrot;
            p->arwing.bottomLeftFlapYrot = before.arwing.bottomLeftFlapYrot;
            return;
        }
        case K_ACTOR: {
            Actor* a = (Actor*) dest;
            Actor before;
            s32 k;

            if (size != sizeof(Actor)) {
                break;
            }
            before = *a;
            memcpy(a, in, sizeof(Actor));
            for (k = 0; k < ARRAY_COUNT(a->iwork); k++) {
                uintptr_t word;

                if (!Restore_Word((uint64_t) a->iwork[k], &word)) {
                    Restore_Fail("%s[%d] holds a pointer outside the hashed arrays", name, index);
                    return;
                }
                a->iwork[k] = word;
            }
            Restore_Info(&a->info, &before.info, a->obj.id, before.obj.id, a->obj.status, before.obj.status);
            RESTORE_VIEW(a, &before);
            if (a->obj.id == OBJ_ACTOR_SX_SLIPPY) {
                a->obj.rot.x = (before.obj.id == OBJ_ACTOR_SX_SLIPPY) ? before.obj.rot.x : 0.0f;
                a->obj.rot.y = (before.obj.id == OBJ_ACTOR_SX_SLIPPY) ? before.obj.rot.y : 0.0f;
            }
            return;
        }
        case K_BOSS: {
            Boss* b = (Boss*) dest;
            Boss before;

            if (size != sizeof(Boss)) {
                break;
            }
            before = *b;
            memcpy(b, in, sizeof(Boss));
            Restore_Info(&b->info, &before.info, b->obj.id, before.obj.id, b->obj.status, before.obj.status);
            RESTORE_VIEW(b, &before);
            return;
        }
        case K_EFFECT: {
            Effect* e = (Effect*) dest;
            Effect before;

            if (size != sizeof(Effect)) {
                break;
            }
            before = *e;
            memcpy(e, in, sizeof(Effect));
            Restore_Info(&e->info, &before.info, e->obj.id, before.obj.id, e->obj.status, before.obj.status);
            RESTORE_VIEW(e, &before);
            // A display list only effect 394 reads; it cannot be made from the id.
            if (((e->obj.id == before.obj.id) && (before.obj.status != OBJ_FREE)) || (e->obj.status == OBJ_FREE)) {
                e->unk_74 = before.unk_74;
            } else if (e->obj.id == OBJ_EFFECT_394) {
                Restore_Fail("%s[%d] is an effect that has to be created, not copied", name, index);
                return;
            } else {
                e->unk_74 = NULL;
            }
            return;
        }
        case K_ITEM: {
            Item* it = (Item*) dest;
            Item before;

            if (size != sizeof(Item)) {
                break;
            }
            before = *it;
            memcpy(it, in, sizeof(Item));
            Restore_Info(&it->info, &before.info, it->obj.id, before.obj.id, it->obj.status, before.obj.status);
            RESTORE_VIEW(it, &before);
            if (it->obj.id == OBJ_ITEM_METEO_WARP) {
                it->obj.rot.y = (before.obj.id == OBJ_ITEM_METEO_WARP) ? before.obj.rot.y : 0.0f;
            }
            return;
        }
        case K_SCENERY: {
            Scenery* sc = (Scenery*) dest;
            Scenery before;

            if (size != sizeof(Scenery)) {
                break;
            }
            before = *sc;
            memcpy(sc, in, sizeof(Scenery));
            Restore_Info(&sc->info, &before.info, sc->obj.id, before.obj.id, sc->obj.status, before.obj.status);
            RESTORE_VIEW(sc, &before);
            return;
        }
        case K_SPRITE: {
            Sprite* sp = (Sprite*) dest;
            Sprite before;

            if (size != sizeof(Sprite)) {
                break;
            }
            before = *sp;
            memcpy(sp, in, sizeof(Sprite));
            Restore_Info(&sp->info, &before.info, sp->obj.id, before.obj.id, sp->obj.status, before.obj.status);
            return;
        }
        case K_SCENERY360: {
            Scenery360* sc = (Scenery360*) dest;
            Scenery360 before;

            if (size != sizeof(Scenery360)) {
                break;
            }
            before = *sc;
            memcpy(sc, in, sizeof(Scenery360));
            Restore_Info(&sc->info, &before.info, sc->obj.id, before.obj.id, sc->obj.status, before.obj.status);
            return;
        }
        case K_SHOT: {
            PlayerShot* sh = (PlayerShot*) dest;
            PlayerShot before;

            if (size != sizeof(PlayerShot)) {
                break;
            }
            before = *sh;
            memcpy(sh, in, sizeof(PlayerShot));
            RESTORE_VIEW(sh, &before);
            return;
        }
        case K_NONE:
            break;
    }
    Restore_Fail("%s[%d] cannot be written here", name, index);
}

static void Compute(CoopStateHash* out) {
    uint64_t* r = out->region;
    s32 i;

    UpdateRanges();
    for (i = 0; i < COOP_HASH_REGION_COUNT; i++) {
        r[i] = FNV_OFFSET;
    }

    HashPlayers(&r[COOP_HASH_PLAYERS]);
    if (CoopPlayers_IsCoop()) {
        HashPlayerArrays(&r[COOP_HASH_PLAYERS]);
    }
    HashActors(&r[COOP_HASH_ACTORS]);
    HASH_SOUND_ARRAY(&r[COOP_HASH_BOSSES], Boss, gBosses, ARRAY_COUNT(gBosses), K_BOSS);
    HashEffects(&r[COOP_HASH_EFFECTS]);
    HashItems(&r[COOP_HASH_ITEMS]);
    HASH_SOUND_ARRAY(&r[COOP_HASH_SCENERY], Scenery, gScenery, ARRAY_COUNT(gScenery), K_SCENERY);
    HASH_INFO_ARRAY(&r[COOP_HASH_SPRITES], Sprite, gSprites, ARRAY_COUNT(gSprites), K_SPRITE);
    if (Scenery360Valid()) {
        HashScenery360(&r[COOP_HASH_SCENERY360]);
    }
    HashShots(&r[COOP_HASH_SHOTS]);
    HASH_VAR(&r[COOP_HASH_MISC], gTexturedLines);
    HASH_VAR(&r[COOP_HASH_MISC], gBonusText);
    HASH_VAR(&r[COOP_HASH_MISC], gRadarMarks);

    HASH_VAR(&r[COOP_HASH_RNG], sRandSeed1);
    HASH_VAR(&r[COOP_HASH_RNG], sRandSeed2);
    HASH_VAR(&r[COOP_HASH_RNG], sRandSeed3);
    HASH_VAR(&r[COOP_HASH_RNG], sSeededRandSeed1);
    HASH_VAR(&r[COOP_HASH_RNG], sSeededRandSeed2);
    HASH_VAR(&r[COOP_HASH_RNG], sSeededRandSeed3);

    HashGlobals(&r[COOP_HASH_GLOBALS]);
    if (CoopPlayers_IsCoop()) {
        HashTeamArrays(&r[COOP_HASH_GLOBALS]);
    }

    out->total = FNV_OFFSET;
    Fnv(&out->total, r, sizeof(out->region));
}

void CoopStateHash_Compute(CoopStateHash* out) {
    Compute(out);
}

static uint32_t Get32(const uint8_t* p) {
    return (uint32_t) p[0] | ((uint32_t) p[1] << 8) | ((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

// Reads the chunks of a stream (desync_dump.h, "the stream") into sRestore. What a peer sent is untrusted, so every
// length is checked before it is read. False if it does not parse.
static bool Restore_Parse(const uint8_t* stream, size_t size) {
    size_t pos;
    uint32_t pass;

    for (pass = 0; pass < 2; pass++) {
        uint32_t count = 0;

        pos = 0;
        while (pos < size) {
            uint8_t nameLen;
            uint32_t chunkSize;
            RestoreChunk* c = (pass == 1) ? &sRestore.chunks[count] : NULL;

            if ((size - pos) < 2) {
                return false;
            }
            nameLen = stream[pos + 1];
            if ((nameLen == 0) || (nameLen >= 96) || ((size - pos) < (size_t) 2 + nameLen + 8)) {
                return false;
            }
            chunkSize = Get32(stream + pos + 2 + nameLen + 4);
            if ((size - pos - 2 - nameLen - 8) < chunkSize) {
                return false;
            }
            if (c != NULL) {
                c->name = stream + pos + 2;
                c->nameLen = nameLen;
                c->index = (int32_t) Get32(stream + pos + 2 + nameLen);
                c->size = chunkSize;
                c->bytes = stream + pos + 2 + nameLen + 8;
                c->used = false;
            }
            pos += (size_t) 2 + nameLen + 8 + chunkSize;
            count++;
            if (count > 4 * COOP_STATE_DUMP_CHUNKS) {
                return false;
            }
        }
        if (pass == 0) {
            if (count == 0) {
                return false;
            }
            sRestore.chunks = (RestoreChunk*) calloc(count, sizeof(RestoreChunk));
            if (sRestore.chunks == NULL) {
                return false;
            }
            sRestore.count = count;
        }
    }
    return true;
}

bool CoopStateHash_Restore(const uint8_t* stream, size_t size, char* why, size_t cap, uint32_t* written) {
    CoopStateHash scratch;
    uint32_t n;
    bool ok;

    memset(&sRestore, 0, sizeof(sRestore));
    if (!Restore_Parse(stream, size)) {
        free(sRestore.chunks);
        memset(&sRestore, 0, sizeof(sRestore));
        snprintf(why, cap, "the state of the host could not be read");
        return false;
    }
    // Check first, write second: a refusal changes nothing.
    sRestore.active = true;
    sRestore.dry = true;
    Compute(&scratch);
    for (n = 0; (n < sRestore.count) && !sRestore.failed; n++) {
        if (!sRestore.chunks[n].used) {
            char name[96];
            uint8_t k;

            for (k = 0; k < sRestore.chunks[n].nameLen; k++) { // a name from another PC: printable bytes only
                uint8_t c = sRestore.chunks[n].name[k];

                name[k] = ((c >= 0x20) && (c < 0x7F)) ? (char) c : '?';
            }
            name[sRestore.chunks[n].nameLen] = '\0';
            Restore_Fail("the stream has %s[%d], this game does not", name, sRestore.chunks[n].index);
        }
    }
    if (!sRestore.failed) {
        for (n = 0; n < sRestore.count; n++) {
            sRestore.chunks[n].used = false;
        }
        sRestore.cursor = 0;
        sRestore.written = 0;
        sRestore.dry = false;
        Compute(&scratch);
    }
    sRestore.active = false;
    ok = !sRestore.failed;
    if (written != NULL) {
        *written = sRestore.written;
    }
    if (!ok) {
        snprintf(why, cap, "%s", sRestore.why);
    } else if (cap > 0) {
        why[0] = '\0';
        if (sRestore.written > 0) {
            size_t used = 0;

            for (n = 0; (n < sRestore.written) && (n < RESTORE_NAMES) && (used + 40 < cap); n++) {
                used += (size_t) snprintf(why + used, cap - used, "%s%s", (n > 0) ? " " : "", sRestore.names[n]);
            }
        }
    }
    free(sRestore.chunks);
    memset(&sRestore, 0, sizeof(sRestore));
    return ok;
}

// What the pointers the hash clears stand for, as a number (decision 0016): for every object in use its id, whether
// `action`, `draw` and `hitbox` are what the game sets for that id, and the boxes the hitbox points at. A repair writes
// objects without those pointers, so this is how a wrong one is seen: the clients send it with the hash after a repair and
// the host compares. No addresses go in, so two PCs agree.
static void Print_Object(uint64_t* h, const ObjectInfo* info, s16 id, u8 status) {
    ObjectInfo made;
    u32 flags = 0;
    s32 count = 0;

    if (status == OBJ_FREE) {
        return;
    }
    Fnv(h, &id, sizeof(id));
    if ((u32) id < OBJ_ID_MAX) {
        Object_SetInfo(&made, (u32) id);
        flags = ((info->action == made.action) ? 1u : 0u) | ((info->draw == made.draw) ? 2u : 0u) |
                ((info->hitbox == made.hitbox) ? 4u : 0u);
    }
    Fnv(h, &flags, sizeof(flags));
    if (info->hitbox != NULL) {
        count = (s32) info->hitbox[0];
        if ((count < 0) || (count > 32)) {
            count = -1;
        }
    } else {
        count = -2;
    }
    Fnv(h, &count, sizeof(count));
    if (count > 0) {
        Fnv(h, info->hitbox, sizeof(f32) * (size_t) (1 + 6 * count));
    }
}

#define PRINT_ARRAY(h, array, count)                                                      \
    do {                                                                                  \
        s32 i_;                                                                           \
        for (i_ = 0; i_ < (count); i_++) {                                                \
            Print_Object((h), &(array)[i_].info, (array)[i_].obj.id, (array)[i_].obj.status); \
        }                                                                                 \
    } while (0)

uint64_t CoopStateHash_PointerPrint(void) {
    uint64_t h = FNV_OFFSET;

    PRINT_ARRAY(&h, gActors, ARRAY_COUNT(gActors));
    PRINT_ARRAY(&h, gBosses, ARRAY_COUNT(gBosses));
    PRINT_ARRAY(&h, gEffects, ARRAY_COUNT(gEffects));
    PRINT_ARRAY(&h, gItems, ARRAY_COUNT(gItems));
    PRINT_ARRAY(&h, gScenery, ARRAY_COUNT(gScenery));
    PRINT_ARRAY(&h, gSprites, ARRAY_COUNT(gSprites));
    if (Scenery360Valid()) {
        PRINT_ARRAY(&h, gScenery360, SCENERY360_COUNT);
    }
    return h;
}

size_t CoopStateHash_DumpBytes(void) {
    size_t bytes = COOP_PLAYERS_MAX * sizeof(Player) + sizeof(gActors) + sizeof(gBosses) + sizeof(gEffects) +
                   sizeof(gItems) + sizeof(gScenery) + sizeof(gSprites) + SCENERY360_COUNT * sizeof(Scenery360) +
                   sizeof(gPlayerShots) + sizeof(gTexturedLines) + sizeof(gBonusText) + sizeof(gRadarMarks);
    s32 i;

    for (i = 0; i < ARRAY_COUNT(sPlayerArrays); i++) {
        bytes += COOP_PLAYERS_MAX * sPlayerArrays[i].size;
    }
    for (i = 0; i < ARRAY_COUNT(sTeamArrays); i++) {
        bytes += sTeamArrays[i].count * sizeof(s32);
    }
    return bytes + sizeof(SaveData) + 1024; // the save, then the slots, the seeds and HashGlobals take far less
}

void CoopStateHash_ComputeDump(CoopStateHash* out, CoopStateDump* dump) {
    dump->used = 0;
    dump->count = 0;
    dump->overflow = false;
    sDump = dump;
    sDumpRegions = out->region;
    Compute(out);
    sDump = NULL;
    sDumpRegions = NULL;
}

const char* CoopStateHash_RegionName(CoopHashRegion region) {
    if ((region < 0) || (region >= COOP_HASH_REGION_COUNT)) {
        return "?";
    }
    return sRegionNames[region];
}

// Test only: flip the lowest bit of the first byte of one value. By default that is the last actor's fwork[29]: the
// last actor slot is rarely in use, so the change usually stays in memory and the hash stays different from that frame
// on. With SF64_COOP_HASH_POKE_PLAYER it is that player's pos.x, a difference the game itself then goes on with.
// SF64_COOP_HASH_POKE_TARGET: what the poke flips when it is not an actor or a player, to give each way a repair writes
// a value back (decision 0016) a flipped bit of its own. A slot of an array that a level rarely uses (the last, or for effects, which spawn from both ends, the middle), so the
// bit stays; or a value nothing recomputes.
static const char* sPokeTarget = NULL;

static u8* PokeTarget(const char* name, char* target, size_t cap) {
    u8* p = NULL;
    const char* what = NULL;

    if (strcmp(name, "live") == 0) {
        // An actor that is in use, so that what the repair does with its pointers shows (Restore_Info).
        s32 i;

        for (i = 0; i < ARRAY_COUNT(gActors); i++) {
            if (gActors[i].obj.status == OBJ_ACTIVE) {
                p = (u8*) &gActors[i].fwork[29];
                break;
            }
        }
        what = "gActors[first active].fwork[29]";
    } else if (strcmp(name, "effect") == 0) {
        p = (u8*) &gEffects[ARRAY_COUNT(gEffects) / 2].unk_60.x;
        what = "gEffects[mid].unk_60.x";
    } else if (strcmp(name, "item") == 0) {
        p = (u8*) &gItems[ARRAY_COUNT(gItems) - 1].unk_50;
        what = "gItems[last].unk_50";
    } else if (strcmp(name, "boss") == 0) {
        p = (u8*) &gBosses[ARRAY_COUNT(gBosses) - 1].fwork[29];
        what = "gBosses[last].fwork[29]";
    } else if (strcmp(name, "scenery") == 0) {
        p = (u8*) &gScenery[ARRAY_COUNT(gScenery) - 1].vel.x;
        what = "gScenery[last].vel.x";
    } else if (strcmp(name, "sprite") == 0) {
        p = (u8*) &gSprites[ARRAY_COUNT(gSprites) - 1].obj.pos.x;
        what = "gSprites[last].obj.pos.x";
    } else if (strcmp(name, "shot") == 0) {
        p = (u8*) &gPlayerShots[ARRAY_COUNT(gPlayerShots) - 1].obj.pos.x;
        what = "gPlayerShots[last].obj.pos.x";
    } else if (strcmp(name, "rng") == 0) {
        p = (u8*) &sRandSeed2;
        what = "sRandSeed2";
    } else if (strcmp(name, "global") == 0) {
        p = (u8*) &gGoldRingCount[0];
        what = "gGoldRingCount[0]";
    } else if (strcmp(name, "perplayer") == 0) {
        p = (u8*) &gLaserStrength[1];
        what = "gLaserStrength[1]";
    } else if (strcmp(name, "team") == 0) {
        p = (u8*) &gTeamDamage[TEAM_ID_FALCO];
        what = "gTeamDamage[TEAM_ID_FALCO]";
    } else if (strcmp(name, "life") == 0) {
        p = (u8*) &gLifeCount[1];
        what = "gLifeCount[1]";
    }
    if (what != NULL) {
        snprintf(target, cap, "%s", what);
    }
    return p;
}

static void Poke(void) {
    char target[32];
    u8* p;

    if ((sPokeTarget != NULL) && (sPokePlayer < 0)) {
        p = PokeTarget(sPokeTarget, target, sizeof(target));
        if (p == NULL) {
            return;
        }
    } else if (sPokePlayer < 0) {
        p = (u8*) &gActors[ARRAY_COUNT(gActors) - 1].fwork[29];
        snprintf(target, sizeof(target), "gActors[%d].fwork[29]", (s32) ARRAY_COUNT(gActors) - 1);
    } else if ((gGameState == GSTATE_PLAY) && (gPlayer != NULL) && (sPokePlayer < CoopPlayers_Count())) {
        p = (u8*) &gPlayer[sPokePlayer].pos.x;
        snprintf(target, sizeof(target), "gPlayer[%d].pos.x", sPokePlayer);
    } else {
        return; // no such player on this frame: nothing changes, and hash_check.py reports that
    }
    *p ^= 1;
    if (sLog != NULL) {
        fprintf(sLog, "# poke frame=%u target=%s byte=0 bit=0\n", sFrame, target);
    }
}

// Test only: log what one change did to the hash. Both hashes come from the same frame of the same process, so this
// needs no second run to compare with, and it says nothing about determinism.
static void ProbeReport(const char* target, s32 parked, const CoopStateHash* a, const CoopStateHash* b) {
    s32 count = 0;
    s32 i;

    fprintf(sLog, "# probe frame=%u target=%s parked=%d changed=%d regions=", sFrame, target, parked,
            a->total != b->total);
    for (i = 0; i < COOP_HASH_REGION_COUNT; i++) {
        if (a->region[i] != b->region[i]) {
            fprintf(sLog, "%s%s", (count++ == 0) ? "" : ",", sRegionNames[i]);
        }
    }
    fprintf(sLog, "%s\n", (count == 0) ? "none" : "");
}

// Hash, flip the lowest bit of one byte, hash again and flip it back, so the game goes on as if nothing happened.
static void ProbeBit(const char* target, s32 parked, void* where) {
    CoopStateHash before;
    CoopStateHash after;

    CoopStateHash_Compute(&before);
    *(u8*) where ^= 1;
    CoopStateHash_Compute(&after);
    *(u8*) where ^= 1;
    ProbeReport(target, parked, &before, &after);
}

// Hash one word of the last actor at two values, then put the word back.
static void ProbeIwork(const char* target, uintptr_t first, uintptr_t second) {
    uintptr_t* word = &gActors[ARRAY_COUNT(gActors) - 1].iwork[0];
    uintptr_t saved = *word;
    CoopStateHash a;
    CoopStateHash b;

    *word = first;
    CoopStateHash_Compute(&a);
    *word = second;
    CoopStateHash_Compute(&b);
    *word = saved;
    ProbeReport(target, 0, &a, &b);
}

static void ProbeScenery360(const char* target, u8 status) {
    s32 i;

    for (i = 0; i < SCENERY360_COUNT; i++) {
        if (gScenery360[i].obj.status == status) {
            ProbeBit(target, 0, &gScenery360[i].obj.pos.x);
            return;
        }
    }
}

static void ProbePlayerValue(const char* name, s32 i, void* where) {
    char target[40];

    snprintf(target, sizeof(target), "%s[%d]", name, i);
    ProbeBit(target, !PlayerValuesCount(i), where);
}

// As ProbeBit, for the slot of player i, which only players.c can reach.
static void ProbeSlot(s32 i) {
    char target[40];
    s32 saved = CoopPlayers_SlotState(i);
    CoopStateHash before;
    CoopStateHash after;

    CoopStateHash_Compute(&before);
    CoopPlayers_SetSlotState(i, saved ^ 1);
    CoopStateHash_Compute(&after);
    CoopPlayers_SetSlotState(i, saved);
    snprintf(target, sizeof(target), "slot[%d]", i);
    ProbeReport(target, !PlayerValuesCount(i), &before, &after);
}

// The same for the return counter of player i (#14).
static void ProbeReturnTimer(s32 i) {
    char target[40];
    s32 saved = CoopPlayers_ReturnTimer(i);
    CoopStateHash before;
    CoopStateHash after;

    CoopStateHash_Compute(&before);
    CoopPlayers_SetReturnTimer(i, saved ^ 1);
    CoopStateHash_Compute(&after);
    CoopPlayers_SetReturnTimer(i, saved);
    snprintf(target, sizeof(target), "returnTimer[%d]", i);
    ProbeReport(target, !PlayerValuesCount(i), &before, &after);
}

// Test only: what tools/coop/hash_check.py probe reads. Which of these must change the hash is written there.
static void Probe(void) {
    char target[16];
    s32 i;
    s32 k;

    if ((gGameState != GSTATE_PLAY) || (gPlayer == NULL)) {
        return; // the player count is fixed by the first level, and co-op does not start before it
    }
    for (i = 0; i < CoopPlayers_Count(); i++) {
        snprintf(target, sizeof(target), "player%d", i);
        ProbeBit(target, CoopPlayers_IsParked(i), &gPlayer[i].pos.x);
    }
    ProbeIwork("iwork-negative", (uintptr_t) -1, (uintptr_t) -2);
    ProbeIwork("iwork-foreign", (uintptr_t) &sFrame, (uintptr_t) &sProbePeriod); // two addresses outside the arrays
    if (Scenery360Valid()) {
        ProbeScenery360("scenery360-active", OBJ_ACTIVE);
        ProbeScenery360("scenery360-free", OBJ_FREE);
    }
    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        for (k = 0; k < ARRAY_COUNT(sPlayerArrays); k++) {
            ProbePlayerValue(sPlayerArrays[k].name, i, (u8*) sPlayerArrays[k].array + i * sPlayerArrays[k].size);
        }
        ProbePlayerValue("gLifeCount", i, &gLifeCount[i]);
        ProbePlayerValue("gBombCount", i, &gBombCount[i]);
        ProbePlayerValue("gPlayerScores", i, &gPlayerScores[i]);
        ProbeSlot(i);
        ProbeReturnTimer(i);
    }
    ProbeBit("gTeamLowHealthMsgTimer", 0, &gTeamLowHealthMsgTimer);
    if (CoopVoiceClock_ProbeByte() != NULL) {
        ProbeBit("voiceClock", 0, CoopVoiceClock_ProbeByte()); // not while an audio reset stops the player (#230)
    }
    {
        int32_t count;
        int8_t* kept = CoopAim_KeptSlots(&count);

        ProbeBit("keptTarget[0]", 0, &kept[0]);            // the first boss
        ProbeBit("keptTarget[last]", 0, &kept[count - 1]); // the last boss's held player
    }
    for (k = 0; k < ARRAY_COUNT(sTeamArrays); k++) {
        for (i = 0; i < sTeamArrays[k].count; i++) {
            char target[40];

            snprintf(target, sizeof(target), "%s[%d]", sTeamArrays[k].name, i);
            ProbeBit(target, 0, &sTeamArrays[k].array[i]);
        }
    }
}

static s32 sRadioPrev = 0;
static s32 sRadioChanges = 0;

// Test only: the frame each effect slot's object was set up, for the "# ages" line (#284). An effect that nothing ends
// grows old; a burst, or a set that an effect keeps renewing (smoke, fire), does not, however many slots it holds.
#define EFFECT_OLD_FRAMES 900 // an effect this many frames old (30 seconds of play) counts as old
static u32 sEffectBorn[ARRAY_COUNT(gEffects)];
static s32 sEffectId[ARRAY_COUNT(gEffects)]; // the id the slot held when last looked at, -1 while free

static void CoopStateHash_OnObjectInit(ObjectInitEvent* event) {
    ptrdiff_t k;

    if (event->type != OBJECT_TYPE_EFFECT) {
        return;
    }
    k = (Effect*) event->object - gEffects;
    if ((k >= 0) && (k < (ptrdiff_t) ARRAY_COUNT(gEffects))) {
        sEffectBorn[k] = sFrame;
        sEffectId[k] = gEffects[k].obj.id;
    }
}

// Every frame of a level: a free slot forgets its object, and an object the slot was not seen to set up (an effect set
// up straight into OBJ_ACTIVE, or another id) is born now. *old gets how many are EFFECT_OLD_FRAMES old or more,
// *oldestId and *oldestAge the id and age of the oldest.
static void Effects_Age(s32* old, s32* oldestId, u32* oldestAge) {
    s32 k;

    *old = 0;
    *oldestId = -1;
    *oldestAge = 0;
    for (k = 0; k < ARRAY_COUNT(gEffects); k++) {
        u32 age;

        if (gEffects[k].obj.status == OBJ_FREE) {
            sEffectId[k] = -1;
            continue;
        }
        if (sEffectId[k] != gEffects[k].obj.id) {
            sEffectId[k] = gEffects[k].obj.id;
            sEffectBorn[k] = sFrame;
        }
        age = sFrame - sEffectBorn[k];
        *old += age >= EFFECT_OLD_FRAMES;
        if (age > *oldestAge) {
            *oldestAge = age;
            *oldestId = gEffects[k].obj.id;
        }
    }
}

// Slots of an object array that are not free. Every object type starts with an Obj, whose status is its first byte.
static s32 CountUsed(const void* array, size_t size, size_t count) {
    s32 used = 0;
    size_t i;

    for (i = 0; i < count; i++) {
        used += ((const Object*) ((const u8*) array + i * size))->status != OBJ_FREE;
    }
    return used;
}

static void CoopStateHash_OnGamePreUpdate(IEvent* event) {
    CoopStateHash hash;
    s32 i;

    (void) event;
    if (sLog == NULL) {
        return;
    }
    // Same frame 0 as the input replay: the boot logo runs on wall-clock time (replay.c).
    if (!sStarted) {
        if (gGameState != GSTATE_START) {
            return;
        }
        sStarted = true;
    }

    if ((sPokeFrame >= 0) && ((s64) sFrame == sPokeFrame)) {
        Poke();
    }
    if ((sProbePeriod > 0) && (((s64) sFrame % sProbePeriod) == 0)) {
        Probe();
    }

    // Test only: the camera this client drew, which the hash must not show. tools/coop/hash_check.py views reads it, to
    // know two runs really looked through different players.
    if (CoopPlayers_IsCoop() && (gGameState == GSTATE_PLAY) && ((sFrame % VIEW_LOG_PERIOD) == 0)) {
        fprintf(sLog, "# view frame=%u player=%d eye=%.1f %.1f %.1f\n", sFrame, CoopPlayers_ViewIndex(), gPlayCamEye.x,
                gPlayCamEye.y, gPlayCamEye.z);
    }

    // Test only: how many slots of each object array are in use. Nothing frees an effect or a shot for leaving the view
    // in co-op any more (#96), so tools/coop/hash_check.py views reads this to see whether any array piles up or fills
    // (#129). With co-op off too, to have single player to compare with.
    // Which effects hold the slots: id:count for every effect id in use (Effect.obj.id).
    if ((gGameState == GSTATE_PLAY) && ((sFrame % sSlotsPeriod) == 0)) {
        s32 counts[512] = { 0 };
        s32 k;

        for (k = 0; k < ARRAY_COUNT(gEffects); k++) {
            if (gEffects[k].obj.status != OBJ_FREE) {
                counts[gEffects[k].obj.id & 511]++;
            }
        }
        fprintf(sLog, "# effects frame=%u", sFrame);
        for (k = 0; k < 512; k++) {
            if (counts[k] != 0) {
                fprintf(sLog, " %d:%d", k, counts[k]);
            }
        }
        fprintf(sLog, "\n");
    }

    // And how often the radio state changed so far: tools/coop/hash_check.py views plays two clients at different audio
    // sample counts, and the radio follows the sound thread, so it wants to know a line was played.
    if (gGameState == GSTATE_PLAY) {
        sRadioChanges += (gRadioState != sRadioPrev);
        sRadioPrev = gRadioState;
    }
    if (gGameState == GSTATE_PLAY) {
        s32 old;
        s32 oldestId;
        u32 oldestAge;

        Effects_Age(&old, &oldestId, &oldestAge);
        if ((sFrame % VIEW_LOG_PERIOD) == 0) {
            fprintf(sLog, "# ages frame=%u old=%d oldest=%d:%u\n", sFrame, old, oldestId, oldestAge);
        }
    }
    if ((gGameState == GSTATE_PLAY) && ((sFrame % sSlotsPeriod) == 0)) {
        fprintf(sLog, "# slots frame=%u effects=%d/%d actors=%d/%d shots=%d/%d items=%d/%d radio=%d\n", sFrame,
                CountUsed(gEffects, sizeof(gEffects[0]), ARRAY_COUNT(gEffects)), (s32) ARRAY_COUNT(gEffects),
                CountUsed(gActors, sizeof(gActors[0]), ARRAY_COUNT(gActors)), (s32) ARRAY_COUNT(gActors),
                CountUsed(gPlayerShots, sizeof(gPlayerShots[0]), ARRAY_COUNT(gPlayerShots)),
                (s32) ARRAY_COUNT(gPlayerShots), CountUsed(gItems, sizeof(gItems[0]), ARRAY_COUNT(gItems)),
                (s32) ARRAY_COUNT(gItems), sRadioChanges);
    }

    // Test only: the most draws a game frame got since the last line, counted at the draw loop. Vsync and test speed
    // can both keep a game from gInterpolationFPS without a word, and GameEngine_GetInterpolationFrameCount reads only
    // the CVars, so tools/coop/hash_check.py rates reads this to know a run really used its rate. The most, as a rate
    // that does not divide evenly gives frames of different counts, and this line lands on the same ones.
    if ((sFrame % VIEW_LOG_PERIOD) == 0) {
        fprintf(sLog, "# draws frame=%u count=%d\n", sFrame, CoopTestSwitches_TakeMostDraws());
    }

    // Test only: Play_Init runs on this frame, from these seeds. tools/coop/hash_check.py start lines two logs up here,
    // and a game that starts straight in a level starts from them (start_level.h). A restart logs another line.
    if ((gGameState == GSTATE_PLAY) && (gPlayState == PLAY_INIT)) {
        fprintf(sLog, "# level frame=%u seeds=%d,%d,%d,%d,%d,%d\n", sFrame, sRandSeed1, sRandSeed2, sRandSeed3,
                sSeededRandSeed1, sSeededRandSeed2, sSeededRandSeed3);
    }

    CoopStateHash_Compute(&hash);
    fprintf(sLog, "%u %d %d %016llx", sFrame, (s32) gGameState, (s32) gCurrentLevel, (unsigned long long) hash.total);
    for (i = 0; i < COOP_HASH_REGION_COUNT; i++) {
        fprintf(sLog, " %016llx", (unsigned long long) hash.region[i]);
    }
    fputc('\n', sLog);
    // Every frame: the test tools stop the game as soon as the replay report exists, which on Windows ends the
    // process without running atexit, so anything still buffered would be lost (seen in WP-02).
    fflush(sLog);
    sFrame++;
}

void CoopStateHash_PokeNow(void) {
    sPokeFrame = sFrame;
}

static void CoopStateHash_OnExit(void) {
    if (sLog != NULL) {
        fprintf(sLog, "# end frames=%u\n", sFrame);
        fflush(sLog);
#ifdef HASH_CRASH_END
        sEnded = 1;
#endif
        fclose(sLog);
        sLog = NULL;
    }
}

#ifdef HASH_CRASH_END
// The closing line, from a signal handler, when a crash handler did not get to exit() (stop_signal.h, #158). Straight
// to the file, without stdio: what stdio still holds of the frame that was running is lost, and a line the file ends
// inside is cut off, so the log holds sFrame whole frames and then this line, as after a clean exit.
static void CoopStateHash_EndCrash(void) {
    CoopCrashText line;
    char tail[512];
    struct stat st;
    off_t end;

    if ((sLogFd < 0) || sEnded || (fstat(sLogFd, &st) != 0)) {
        return;
    }
    sEnded = 1;
    end = st.st_size;
    while (end > 0) {
        const off_t from = (end > (off_t) sizeof(tail)) ? end - (off_t) sizeof(tail) : 0;
        const ssize_t got = pread(sLogFd, tail, (size_t) (end - from), from);
        ssize_t i = got;

        if (got <= 0) {
            break;
        }
        while ((i > 0) && (tail[i - 1] != '\n')) {
            i--;
        }
        end = from + i;
        if (i > 0) {
            break;
        }
    }
    if ((end != st.st_size) && (ftruncate(sLogFd, end) != 0)) {
        return;
    }
    line.used = 0;
    CoopCrashText_Add(&line, "# end frames=");
    CoopCrashText_AddNumber(&line, sFrame);
    CoopCrashText_Add(&line, "\n");
    (void) pwrite(sLogFd, line.text, line.used, end);
}
#endif

void CoopStateHash_Init(void) {
    const char* logPath = getenv("SF64_COOP_HASH_LOG");
    const char* poke = getenv("SF64_COOP_HASH_POKE");
    const char* pokePlayer = getenv("SF64_COOP_HASH_POKE_PLAYER");
    const char* probe = getenv("SF64_COOP_HASH_PROBE");
    const char* slots = getenv("SF64_COOP_HASH_SLOTS_EVERY");
    s32 i;

    if ((logPath == NULL) || (logPath[0] == '\0')) {
        return;
    }
    sLog = fopen(logPath, "w");
    if (sLog == NULL) {
        return;
    }
    if ((poke != NULL) && (poke[0] != '\0')) {
        sPokeFrame = strtoll(poke, NULL, 10);
    }
    if ((pokePlayer != NULL) && (pokePlayer[0] != '\0')) {
        sPokePlayer = strtol(pokePlayer, NULL, 10);
    }
    if ((getenv("SF64_COOP_HASH_POKE_TARGET") != NULL) && (getenv("SF64_COOP_HASH_POKE_TARGET")[0] != '\0')) {
        sPokeTarget = getenv("SF64_COOP_HASH_POKE_TARGET");
    }
    if ((probe != NULL) && (probe[0] != '\0')) {
        sProbePeriod = strtoll(probe, NULL, 10);
    }
    if ((slots != NULL) && (strtol(slots, NULL, 10) > 0)) {
        sSlotsPeriod = (u32) strtol(slots, NULL, 10);
    }

    fprintf(sLog, "# starship-coop state hash v1 (src/port/coop/sync/state_hash.c)\n");
    fprintf(sLog, "# frame gamestate level total");
    for (i = 0; i < COOP_HASH_REGION_COUNT; i++) {
        fprintf(sLog, " %s", sRegionNames[i]);
    }
    fputc('\n', sLog);

    for (i = 0; i < ARRAY_COUNT(sEffectId); i++) {
        sEffectId[i] = -1;
    }
    REGISTER_LISTENER(GamePreUpdateEvent, CoopStateHash_OnGamePreUpdate, EVENT_PRIORITY_NORMAL);
    REGISTER_LISTENER(ObjectInitEvent, CoopStateHash_OnObjectInit, EVENT_PRIORITY_NORMAL); // the "# ages" line
    atexit(CoopStateHash_OnExit);
#ifdef HASH_CRASH_END
    sLogFd = fileno(sLog);
    CoopStopSignal_AddCrashEnd(CoopStateHash_EndCrash);
#endif
}
