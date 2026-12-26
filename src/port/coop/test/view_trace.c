#include "view_trace.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "global.h"
#include "sf64audio_provisional.h"
#include "port/hooks/Events.h"
#include "port/coop/game/avatar.h"     // COOP: talking pictures in the trace
#include "port/coop/game/names.h"
#include "port/coop/game/players.h"
#include "port/coop/game/radio_box.h" // COOP: what the radio box drew for a human player
#include "port/coop/game/rules.h"     // COOP: shared lives and friendly fire values in the trace
#include "public/bridge/consolevariablebridge.h"
#include "port/coop/game/score.h"
#include "port/coop/game/ship_color.h"
#include "port/coop/game/ship_model.h"
#include "port/coop/game/team.h"
#include "port/coop/game/view.h"
#ifdef USE_NETWORKING
#include "port/coop/voice/voice.h"
#endif

// What the HUD and the draw code keep for themselves.
extern f32 D_801617AC;
extern s32 sHudBombCount;
extern bool sDrawCockpit;
extern u8 sPlayersVisible[];
extern SfxRequest sSfxRequests[];
extern PlayerNoiseModulation sPlayerNoise[];
extern u8 sSfxRequestWriteIndex;
extern f32 gDefaultSfxSource[];

#define VIEW_POKES_MAX 32

typedef enum {
    VIEW_POKE_SHIELDS,
    VIEW_POKE_BOMBS,
    VIEW_POKE_LIVES,
    VIEW_POKE_BOOST,
    VIEW_POKE_HIT,
    VIEW_POKE_DOWN,
    VIEW_POKE_GUNS,
    VIEW_POKE_LASERS,
    VIEW_POKE_FRIENDLY,
    VIEW_POKE_FRIENDLY_BOMB,
} ViewPokeKind;

typedef struct {
    s32 frame;
    s32 level; // gCurrentLevel it waits for, -1 for any (#380)
    s32 player;
    ViewPokeKind kind;
    f32 value; // a whole number, but for guns, which can take a half step
    bool done;
} ViewPoke;

static const char* sPokeNames[] = { "shields", "bombs", "lives", "boost", "hit", "down", "guns", "lasers",
                                    "friendly", "friendlybomb" };

static ViewPoke sPokes[VIEW_POKES_MAX];
static s32 sPokeCount = 0;
static s32 sFriendlyFrame = -1;
static s32 sFriendlyShooter = 0;
static s32 sFriendlyTarget = 0;
static s32 sFriendlyBombShot = -1;
// Where each player was on the frame before, for the world speed of a friendly-fire shot (rails scroll in trueZpos).
static f32 sPrevPos[COOP_PLAYERS_MAX][3];
static s32 sPrevPosFrame[COOP_PLAYERS_MAX] = { -1000, -1000, -1000, -1000 };
static FILE* sFile = NULL;
static u8 sSfxSeen = 0;

static void CoopViewTrace_UpdateFriendlyBomb(void);

static bool CoopViewTrace_Poke(ViewPoke* poke) {
    Player* player = &gPlayer[poke->player];

    switch (poke->kind) {
        case VIEW_POKE_SHIELDS:
            player->shields = (s32) poke->value;
            break;
        case VIEW_POKE_BOMBS:
            gBombCount[poke->player] = (s32) poke->value;
            break;
        case VIEW_POKE_LIVES:
            gLifeCount[poke->player] = (s32) poke->value;
            break;
        case VIEW_POKE_BOOST:
            player->boostMeter = (s32) poke->value;
            break;
        case VIEW_POKE_HIT:
            Player_ApplyDamage(player, 0, (s32) poke->value);
            break;
        case VIEW_POKE_DOWN:
            // What Player_Update wants before it calls Player_Down; gInvincible keeps the timer from being set by a
            // hit.
            player->shields = 0;
            player->radioDamageTimer = (s32) poke->value;
            break;
        case VIEW_POKE_GUNS:
            // Where the laser guns of the Arwing are (-10 fully out, in steps of 0.5 as Player_Shoot moves them);
            // laserGunsXpos follows from it (#192).
            player->arwing.laserGunsYpos = poke->value;
            break;
        case VIEW_POKE_LASERS:
            gLaserStrength[poke->player] = (LaserStrength) (s32) poke->value; // #380
            break;
        case VIEW_POKE_FRIENDLY:
        case VIEW_POKE_FRIENDLY_BOMB: {
            // A real human laser or bomb shot from player poke->player at player poke->value. It waits until both fly
            // so it lands in the level and in both games of a session at the same frame.
            bool bomb = (poke->kind == VIEW_POKE_FRIENDLY_BOMB);
            s32 shooter = poke->player;
            s32 target = (s32) poke->value;
            PlayerShot* shot = NULL;
            s32 i;

            if (!CoopPlayers_IsCoop() || (CoopPlayers_Count() < 2) || (shooter < 0) || (shooter >= CoopPlayers_Count()) ||
                (target < 0) || (target >= CoopPlayers_Count()) || (target == shooter)) {
                return false;
            }
            if ((gPlayState == PLAY_PAUSE) || CoopPlayers_IsParked(shooter) || CoopPlayers_IsParked(target) ||
                (gPlayer[shooter].state != PLAYERSTATE_ACTIVE) || (gPlayer[target].state != PLAYERSTATE_ACTIVE) ||
                (gPlayer[target].hitTimer != 0) || (gPlayer[target].barrelRollAlpha >= 100.0f) ||
                (sPrevPosFrame[target] != (gGameFrameCount - 1))) {
                return false;
            }
            // Wait for steady flight: an all-range arena places the players with a large jump on its first frame, and a
            // shot that copied that jump as its speed would miss on the next frame.
            if ((fabsf(gPlayer[target].pos.x - sPrevPos[target][0]) > 400.0f) ||
                (fabsf(gPlayer[target].pos.y - sPrevPos[target][1]) > 400.0f) ||
                (fabsf(gPlayer[target].trueZpos - sPrevPos[target][2]) > 400.0f)) {
                return false;
            }
            for (i = ARRAY_COUNT(gPlayerShots) - 1; i >= 0; i--) {
                if (gPlayerShots[i].obj.status == SHOT_FREE) {
                    shot = &gPlayerShots[i];
                    break;
                }
            }
            if (shot == NULL) {
                return false;
            }
            PlayerShot_Initialize(shot);
            shot->obj.status = SHOT_ACTIVE;
            shot->sourceId = shooter;
            if (bomb) {
                // As Player_SmartBomb sets a bomb up: a one-frame fuse so it explodes at the target, then
                // CoopViewTrace_UpdateFriendlyBomb stops the explosion after its first blast frame so one blast hits.
                shot->obj.id = PLAYERSHOT_BOMB;
                shot->timer = 1;
                shot->unk_48 = 30.0f;
                shot->unk_60 = 0;
                shot->unk_5C = 0;
                shot->scale = 1.0f;
                Audio_InitBombSfx(shooter, 1);
                Audio_PlayBombFlightSfx(shooter, shot->sfxSource);
                sFriendlyBombShot = i;
            } else {
                shot->obj.id = PLAYERSHOT_SINGLE_LASER;
                shot->timer = 10;
            }
            // The shot travels with the target's world motion, so on the next frame it is on the target (rails move
            // trueZpos with the path, not with the player's own vel).
            shot->vel.x = gPlayer[target].pos.x - sPrevPos[target][0];
            shot->vel.y = gPlayer[target].pos.y - sPrevPos[target][1];
            shot->vel.z = gPlayer[target].trueZpos - sPrevPos[target][2];
            shot->obj.pos.x = gPlayer[target].pos.x;
            shot->obj.pos.y = gPlayer[target].pos.y;
            shot->obj.pos.z = gPlayer[target].trueZpos;
            shot->obj.rot.x = gPlayer[target].rot.x;
            shot->obj.rot.y = gPlayer[target].rot.y + gPlayer[target].yRot_114;
            shot->obj.rot.z = 0.0f;
            sFriendlyFrame = gGameFrameCount;
            sFriendlyShooter = shooter;
            sFriendlyTarget = target;
            break;
        }
    }
    return true;
}

static void CoopViewTrace_WriteSfx(void) {
    s32 count = 0;
    s32 i;

    fputs(" sfx=", sFile);
    for (; sSfxSeen != sSfxRequestWriteIndex; sSfxSeen++) {
        const SfxRequest* request = &sSfxRequests[sSfxSeen];

        fprintf(sFile, "%s%08x@", (count++ == 0) ? "" : ",", (u32) request->sfxId);
        if (request->source == gDefaultSfxSource) {
            fputc('d', sFile);
            continue;
        }
        for (i = 0; i < CoopPlayers_Count(); i++) {
            if (request->source == gPlayer[i].sfxSource) {
                fprintf(sFile, "p%d", i);
                break;
            }
        }
        if (i == CoopPlayers_Count()) {
            fputc('o', sFile);
        }
    }
    if (count == 0) {
        fputc('-', sFile);
    }
}

// The tags drawn over other players this frame (#257, #258): the name shown (custom name or character name) and, when
// a picture is drawn above it, its player. A name's spaces are written as _, so the line stays split by spaces.
static void CoopViewTrace_WriteTags(void) {
    s32 tags = 0;
    s32 i;
    const char* c;

    fputs(" tags=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        if (!CoopView_TagShown(i)) {
            continue;
        }
        fprintf(sFile, "%s%d:", (tags++ == 0) ? "" : ",", i);
        for (c = CoopNames_Label(i); *c != '\0'; c++) {
            fputc((*c == ' ') ? '_' : *c, sFile);
        }
    }
    if (tags == 0) {
        fputc('-', sFile);
    }
    tags = 0;
    fputs(" pics=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        if (CoopView_TagPicShown(i)) {
            fprintf(sFile, "%s%d", (tags++ == 0) ? "" : ",", i);
        }
    }
    if (tags == 0) {
        fputc('-', sFile);
    }
    tags = 0;
    fputs(" speaks=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        if (CoopView_TagSpeakerShown(i)) {
            fprintf(sFile, "%s%d", (tags++ == 0) ? "" : ",", i);
        }
    }
    if (tags == 0) {
        fputc('-', sFile);
    }
    // #332: where each of those names and its bar were drawn, on a 320x240 screen: left/top/right/bottom of the name,
    // then of the bar, then how far the name was lifted clear of a nearer one; #342: then the place of the bar and the
    // place of the name among what the frame drew, the first being 0
    tags = 0;
    fputs(" tagbox=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        float box[4];
        float bar[4];
        int32_t place[2];

        if (CoopView_TagBox(i, box, bar, place)) {
            fprintf(sFile, "%s%d:%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%.1f/%d/%d", (tags++ == 0) ? "" : ",", i,
                    box[0], box[1], box[2], box[3], bar[0], bar[1], bar[2], bar[3], CoopView_TagLift(i), (int) place[0],
                    (int) place[1]);
        }
    }
    if (tags == 0) {
        fputc('-', sFile);
    }
    // Ship color schemes applied to the ships/vehicles drawn this frame (Arwing, Landmaster, Blue Marine): the scheme
    // each was drawn with.
    tags = 0;
    fputs(" ships=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        int32_t scheme = CoopShipColor_Drawn(i);

        if (scheme >= 0) {
            fprintf(sFile, "%s%d:%d", (tags++ == 0) ? "" : ",", i, (int) scheme);
        }
    }
    if (tags == 0) {
        fputc('-', sFile);
    }
    // Two-color vehicle accents drawn this frame: the accent choice each player's vehicle was drawn with.
    tags = 0;
    fputs(" accents=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        int32_t accent = CoopShipColor_DrawnAccent(i);

        if (accent >= 0) {
            fprintf(sFile, "%s%d:%d", (tags++ == 0) ? "" : ",", i, (int) accent);
        }
    }
    if (tags == 0) {
        fputc('-', sFile);
    }
    // Resolved primary RGB of each player's drawn vehicle, for custom color and palette checks.
    tags = 0;
    fputs(" looks=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        int32_t scheme = CoopShipColor_Drawn(i);
        const uint8_t* rgb = CoopShipColor_PlayerRgb(i);

        if ((scheme >= 0) && (rgb != NULL)) {
            fprintf(sFile, "%s%d:%02X%02X%02X", (tags++ == 0) ? "" : ",", i, rgb[0], rgb[1], rgb[2]);
        }
    }
    if (tags == 0) {
        fputc('-', sFile);
    }
    // Ship models drawn in place of the Arwing this frame (ship_model.h): the model id of each player's ship, 0 for the
    // Arwing itself.
    tags = 0;
    fputs(" models=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        int32_t model = CoopShipModel_Drawn(i);

        if (model >= 0) {
            fprintf(sFile, "%s%d:%d", (tags++ == 0) ? "" : ",", i, (int) model);
        }
    }
    if (tags == 0) {
        fputc('-', sFile);
    }
}

// How deep in the camera this client drew the nearest target sits that the player it looks through still holds a
// lock-on on after the draw (#382): negative in front of the camera, 0 and up behind it. Worked out here from the eye
// and the target point the draw left (gPlayCamEye, gPlayCamAt), not through the view module's matrices, so that the
// trace judges the release of a lock-on by itself. The depth of a point does not depend on the camera's roll.
static void CoopViewTrace_WriteLockDepth(void) {
    s32 view = CoopPlayers_ViewIndex();
    Vec3f look = { gPlayCamAt.x - gPlayCamEye.x, gPlayCamAt.y - gPlayCamEye.y, gPlayCamAt.z - gPlayCamEye.z };
    f32 length = VEC3F_MAG(&look);
    f32 nearest = 0.0f;
    s32 locks = 0;
    s32 j;

    for (j = 0; (j < ARRAY_COUNT(gActors)) && (length > 0.0f); j++) {
        const Actor* actor = &gActors[j];
        f32 depth;

        if ((actor->obj.status != OBJ_ACTIVE) || (actor->lockOnTimers[view] == 0)) {
            continue;
        }
        depth = -((actor->obj.pos.x - gPlayCamEye.x) * look.x + (actor->obj.pos.y - gPlayCamEye.y) * look.y +
                  (actor->obj.pos.z + gPathProgress - gPlayCamEye.z) * look.z) /
                length;
        if ((locks++ == 0) || (depth > nearest)) {
            nearest = depth;
        }
    }
    if (locks == 0) {
        fputs(" lockz=-", sFile);
    } else {
        fprintf(sFile, " lockz=%.1f", nearest);
    }
}

// The lock-on marks this client drew, and the lock-ons and charge they come from (#379).
static void CoopViewTrace_WriteLocks(void) {
    s32 count = 0;
    s32 i;
    s32 j;

    fputs(" marks=", sFile);
    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        Vec3f pos;
        f32 scale;
        f32 turn;

        if (CoopView_TakeLockMark(i, &pos, &scale, &turn)) {
            fprintf(sFile, "%s%d:%.1f,%.1f,%.1f,%.3f,%.1f", (count++ == 0) ? "" : ";", i, pos.x, pos.y, pos.z, scale,
                    turn);
        }
    }
    if (count == 0) {
        fputc('-', sFile);
    }
    fputs(" locks=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        s32 locks = 0;

        for (j = 0; j < ARRAY_COUNT(gActors); j++) {
            locks += (gActors[j].obj.status == OBJ_ACTIVE) && (gActors[j].lockOnTimers[i] != 0);
        }
        fprintf(sFile, "%s%d", (i == 0) ? "" : ",", locks);
    }
    fputs(" charge=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        fprintf(sFile, "%s%d", (i == 0) ? "" : ",", gChargeTimers[i]);
    }
    CoopViewTrace_WriteLockDepth();
}

// The always-on team health bars as drawn this frame: team id, displayed shields and the label drawn (spaces written
// as _), in the order drawn; - for none.
static void CoopViewTrace_WriteTeamHud(void) {
    const s32 rows = CoopTeamHealth_RowsDrawn();
    s32 i;

    fputs(" teamhud=", sFile);
    if (rows <= 0) {
        fputc('-', sFile);
        return;
    }
    for (i = 0; i < rows; i++) {
        s32 teamId = 0;
        s32 shields = 0;
        const char* label = "";
        const char* c;

        if (!CoopTeamHealth_RowDrawn(i, &teamId, &shields, &label)) {
            continue;
        }
        fprintf(sFile, "%s%d:%d:", (i == 0) ? "" : ",", (int) teamId, (int) shields);
        for (c = label; *c != '\0'; c++) {
            fputc((*c == ' ') ? '_' : *c, sFile);
        }
        if (label[0] == '\0') {
            fputc('-', sFile);
        }
    }
}

// The radio box as drawn this frame: speaker id, the player whose own picture drew (-1 for a character portrait),
// 1 when a player name was put into the message text, and the player label drawn (- for the character name).
static void CoopViewTrace_WriteRadio(void) {
    const s32 shown = (gRadioState > 0) && (gRadioState != 100) && !gHideRadio &&
                      (gCurrentRadioPortrait != RCID_STATIC) && (gCurrentRadioPortrait != RCID_STATIC + 1) &&
                      (gCurrentRadioPortrait != RCID_1000);
    const char* label;
    const char* c;

    if (!shown) {
        fputs(" radio=-", sFile);
        return;
    }
    label = CoopRadio_DrawnLabel();
    fprintf(sFile, " radio=%d:%d:%d:", (int) gRadioMsgRadioId, (int) CoopRadio_DrawnPortrait(), CoopRadio_TextChanged() ? 1 : 0);
    for (c = label; *c != '\0'; c++) {
        fputc((*c == ' ') ? '_' : *c, sFile);
    }
    if (label[0] == '\0') {
        fputc('-', sFile);
    }
}

// The players whose picture is the squashed talking copy this frame (avatar.h, picture_talk.h): their radio line is
// on screen or voice chat hears them, and the flip is on the copy's frames. Wherever their picture draws this frame
// (radio box, tag over the ship, team status, hits list) it is the copy.
static void CoopViewTrace_WriteTalk(void) {
    s32 count = 0;
    s32 i;

    fputs(" talk=", sFile);
    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        if (CoopAvatar_TalkShown(i)) {
            fprintf(sFile, "%s%d", (count++ == 0) ? "" : ",", i);
        }
    }
    if (count == 0) {
        fputc('-', sFile);
    }
}

// The players whose picture drew as the squashed talking copy this frame (avatar.h CoopAvatar_TalkDrawn): a draw call
// asked CoopAvatar_TexNow for the copy and put it on screen (the radio box, the tag over the ship, team status or the
// hits list). The local player's own picture is not drawn on its own screen while flying.
static void CoopViewTrace_WriteTalkDrawn(void) {
    const uint32_t drawn = CoopAvatar_TalkDrawn();
    s32 count = 0;
    s32 i;

    fputs(" talkdraw=", sFile);
    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        if ((drawn & (1u << i)) != 0) {
            fprintf(sFile, "%s%d", (count++ == 0) ? "" : ",", i);
        }
    }
    if (count == 0) {
        fputc('-', sFile);
    }
}

static void CoopViewTrace_OnGamePostUpdate(IEvent* event) {
    int32_t drawn[4];
    s32 bars = 0;
    s32 i;

    (void) event;
    if ((gGameState != GSTATE_PLAY) || (gPlayer == NULL)) {
        sSfxSeen = sSfxRequestWriteIndex;
        return;
    }

    fprintf(sFile, "frame=%d level=%d mode=%d local=%d view=%d eye=%.1f,%.1f,%.1f at=%.1f,%.1f,%.1f", gGameFrameCount,
            gCurrentLevel, gLevelMode, CoopPlayers_LocalIndex(), CoopPlayers_ViewIndex(), gPlayCamEye.x, gPlayCamEye.y,
            gPlayCamEye.z, gPlayCamAt.x, gPlayCamAt.y, gPlayCamAt.z);
    fprintf(sFile, " shield=%.4f bombs=%d cockpit=%d fill=%d,%d,%d,%d flash=%d", D_801617AC, sHudBombCount,
            sDrawCockpit, gFillScreenRed, gFillScreenGreen, gFillScreenBlue, gFillScreenAlpha,
            CoopView_HitFlashAlpha());
    CoopView_DrawnFill(drawn);
    fprintf(sFile, " drawn=%d,%d,%d,%d", (int) drawn[0], (int) drawn[1], (int) drawn[2], (int) drawn[3]);
    fputs(" bars=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        if (CoopView_ShieldBar(i) >= 0.0f) {
            fprintf(sFile, "%s%d:%.3f", (bars++ == 0) ? "" : ",", i, CoopView_ShieldBar(i));
        }
    }
    if (bars == 0) {
        fputc('-', sFile);
    }
    CoopViewTrace_WriteTags();
    for (i = 0; i < CoopPlayers_Count(); i++) {
        const Player* p = &gPlayer[i];

        fprintf(sFile, " p%d=%d,%d,%d,%d,%d,%d,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f", i, p->state, CoopPlayers_IsParked(i),
                p->shields, gBombCount[i], gLifeCount[i], p->alternateView, p->sfxSource[0], p->sfxSource[1],
                p->sfxSource[2], p->pos.x, p->pos.y, p->trueZpos);
    }
    fputs(" seen=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        fprintf(sFile, "%s%d", (i == 0) ? "" : ",", sPlayersVisible[i]);
    }
    fputs(" guns=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        fprintf(sFile, "%s%g/%g", (i == 0) ? "" : ",", gPlayer[i].arwing.laserGunsYpos,
                gPlayer[i].arwing.laserGunsXpos);
    }
    fputs(" noise=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        fprintf(sFile, "%s%d", (i == 0) ? "" : ",", sPlayerNoise[i].form);
    }
    fprintf(sFile, " pause=%d rules=%d,%d display=%d,%d", gPlayState == PLAY_PAUSE, (int) gCoopSharedLives,
            (int) gCoopFriendlyFire, (int) CVarGetInteger("gCoopTagScale", 100),
            (int) CVarGetInteger("gCoopTeamHealthScale", 100));
    if (sFriendlyFrame >= 0) {
        fprintf(sFile, " ffhit=%d:%d:%d", sFriendlyShooter, sFriendlyTarget, sFriendlyFrame);
    }
    fputs(" reticles=", sFile);
    for (i = 0; i < CoopPlayers_Count(); i++) {
        fprintf(sFile, "%s%d", (i == 0) ? "" : ",", gShowReticles[i]);
    }
    {
        int32_t heatShields;
        int32_t heatHeight;

        if (CoopView_HeatAlarmSet(&heatShields, &heatHeight)) {
            fprintf(sFile, " heat=%d,%d", heatShields, heatHeight);
        } else {
            fputs(" heat=-", sFile);
        }
    }
    {
        int32_t billboards;
        int32_t turned = CoopView_TakeTurned(&billboards);

        fprintf(sFile, " turned=%d/%d", turned, billboards);
    }
    {
        int32_t lives = CoopScore_TakeLivesDrawn();

        if (lives >= 0) {
            fprintf(sFile, " hudlives=%d", lives);
        } else {
            fputs(" hudlives=-", sFile);
        }
    }
    CoopViewTrace_WriteTeamHud();
    CoopViewTrace_WriteLocks();
    CoopViewTrace_WriteSfx();
    CoopViewTrace_WriteRadio();
    CoopViewTrace_WriteTalk();
    CoopViewTrace_WriteTalkDrawn();
    fputc('\n', sFile);
    if ((gGameFrameCount % 60) == 0) {
        fflush(sFile); // tests may kill the game on a timeout
    }

    for (i = 0; i < sPokeCount; i++) {
        if (!sPokes[i].done && (gGameFrameCount >= sPokes[i].frame) &&
            ((sPokes[i].level < 0) || (sPokes[i].level == gCurrentLevel))) {
            if (CoopViewTrace_Poke(&sPokes[i])) {
                sPokes[i].done = true;
            }
        }
    }
    CoopViewTrace_UpdateFriendlyBomb();
    for (i = 0; i < CoopPlayers_Count(); i++) {
        if (!CoopPlayers_IsParked(i) && (gPlayer[i].state == PLAYERSTATE_ACTIVE)) {
            sPrevPos[i][0] = gPlayer[i].pos.x;
            sPrevPos[i][1] = gPlayer[i].pos.y;
            sPrevPos[i][2] = gPlayer[i].trueZpos;
            sPrevPosFrame[i] = gGameFrameCount;
        } else {
            sPrevPosFrame[i] = -1000;
        }
    }
}

// The test bomb detonates through the normal bomb path; stop it after the frame it detonates so its blast applies once.
static void CoopViewTrace_UpdateFriendlyBomb(void) {
    PlayerShot* shot;

    if ((sFriendlyBombShot < 0) || (sFriendlyBombShot >= ARRAY_COUNT(gPlayerShots))) {
        return;
    }
    shot = &gPlayerShots[sFriendlyBombShot];
    if (shot->obj.status != SHOT_ACTIVE) {
        sFriendlyBombShot = -1;
        return;
    }
    if (shot->unk_5C == 1) {
        shot->timer = 0;
        shot->unk_58 = 0;
        sFriendlyBombShot = -1;
    }
}

static void CoopViewTrace_ReadPokes(const char* text) {
    while ((text != NULL) && (text[0] != '\0') && (sPokeCount < VIEW_POKES_MAX)) {
        ViewPoke* poke = &sPokes[sPokeCount];
        char what[16];
        u32 kind;

        poke->level = -1;
        if (sscanf(text, "%d:%d:%15[a-z]:%f@%d", &poke->frame, &poke->player, what, &poke->value, &poke->level) >= 4) {
            for (kind = 0; kind < ARRAY_COUNT(sPokeNames); kind++) {
                if (strcmp(what, sPokeNames[kind]) == 0) {
                    poke->kind = (ViewPokeKind) kind;
                    sPokeCount++;
                    break;
                }
            }
        }
        text = strchr(text, ',');
        if (text != NULL) {
            text++;
        }
    }
}

// SF64_COOP_TEST_NAMES: the players' names without a session, as the session would hand them in (#258).
static void CoopViewTrace_ReadNames(const char* text) {
    char name[COOP_NAME_MAX + 1];
    s32 i;
    s32 n;

    for (i = 0; (text != NULL) && (i < COOP_PLAYERS_MAX); i++) {
        for (n = 0; (text[n] != '\0') && (text[n] != ','); n++) {}
        snprintf(name, sizeof(name), "%.*s", n, text);
        CoopNames_Set(i, name);
        text = (text[n] == ',') ? text + n + 1 : NULL;
    }
}

// SF64_COOP_TEST_SPEAKING: force the voice speaking mask for the trace, when no audio is available (voice.h).
static void CoopViewTrace_ReadSpeaking(const char* text) {
#ifdef USE_NETWORKING
    char* end;
    unsigned long mask;

    if ((text == NULL) || (text[0] == '\0')) {
        return;
    }
    mask = strtoul(text, &end, 0);
    if (end != text) {
        CoopVoice_TestSpeaking((uint32_t) mask);
    }
#else
    (void) text;
#endif
}

void CoopViewTrace_Init(void) {
    const char* path = getenv("SF64_COOP_VIEW_TRACE");

    CoopViewTrace_ReadNames(getenv("SF64_COOP_TEST_NAMES"));
    CoopViewTrace_ReadSpeaking(getenv("SF64_COOP_TEST_SPEAKING"));

    if ((path == NULL) || (path[0] == '\0')) {
        return;
    }
    sFile = fopen(path, "w");
    if (sFile == NULL) {
        return;
    }
    setvbuf(sFile, NULL, _IOFBF, 1 << 16);
    CoopViewTrace_ReadPokes(getenv("SF64_COOP_VIEW_POKE"));
    REGISTER_LISTENER(GamePostUpdateEvent, CoopViewTrace_OnGamePostUpdate, EVENT_PRIORITY_NORMAL);
}
