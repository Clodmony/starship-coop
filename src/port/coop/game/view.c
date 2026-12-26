#include "view.h"

#include <math.h>
#include <string.h>

#include "global.h"
#include "gfx.h"
#include "avatar.h"
#include "names.h"
#include "players.h"
#include "radio_box.h"
#include "ship_color.h"
#include "ship_model.h"
#include "team.h"
#include "sfx.h"
#include "port/Engine.h"
#include "public/bridge/consolevariablebridge.h"
#include "port/interpolation/FrameInterpolation.h"
#ifdef USE_NETWORKING
#include "port/coop/voice/voice.h"
#endif

static f32 sCamYaw[COOP_PLAYERS_MAX];
static f32 sCamPitch[COOP_PLAYERS_MAX];
static bool sCamSet = false;

// The view of every player this frame, the same on every client: each is made from that player's own state, never
// from the camera a client draws. [0] is the reference of #96; a lock-on is judged by its own player's (#382).
static Matrix sReference[COOP_PLAYERS_MAX];

static bool sHidden = false;
static Gfx* sHiddenDisp;
static Mtx* sHiddenMtx;
static Lightsn* sHiddenLight;

// What CoopView_DrawAnyway last heard: the object is in the camera this client draws.
static s32 sInDrawnView = 0;

#define HIT_FLASH_FIRST_TIMER 19 // the frame after dmgEffectTimer is set to 20
#define HIT_FLASH_LAST_TIMER 3
#define HIT_FLASH_STEP 8

// A shield bar, in units of Display_ActorMarks.
#define BAR_HALF_WIDTH 120.0f
#define BAR_ABOVE 170.0f

static Vtx sBarVtx[] = {
    VTX(0, 0, 0, 0, 0, 255, 255, 255, 255),
    VTX(0, 26, 0, 0, 0, 255, 255, 255, 255),
    VTX(240, 0, 0, 0, 0, 255, 255, 255, 255),
    VTX(240, 26, 0, 0, 0, 255, 255, 255, 255),
};

static Gfx sBarDL[] = {
    gsSPVertex(sBarVtx, ARRAY_COUNT(sBarVtx), 0),
    gsSP2Triangles(0, 1, 2, 0, 1, 2, 3, 0),
    gsSPEndDisplayList(),
};

static bool sBarOn[COOP_PLAYERS_MAX];
static bool sBarShown[COOP_PLAYERS_MAX];
static Vec3f sBarView[COOP_PLAYERS_MAX];
static f32 sBarValue[COOP_PLAYERS_MAX];

// The name over the bar (#257, #258): the player's name in the game's small font, white, centred above the bar. It
// stands NAME_ABOVE units of the bar above the bar's origin, and a texel of the font is NAME_TEXEL units of the bar at
// the size the bar has far away: the name keeps that size on screen, also where the bar grows as the other ship comes
// close (the bar's scale stops at 1, as Display_ActorMarks' does).
#define NAME_TEXEL 8.0f
#define NAME_ABOVE 226.0f // the bottom of the name: a little above the top of the bar (170 + 26)
#define NAME_SMALL_H 8
// A player's own picture above its name: 20 font texels tall, the size a name has far away. The name stays below it
// (view.c, CoopView_DrawTag), so the ship shows the custom name with the picture on top.
#define TAG_PICTURE_SIZE (NAME_TEXEL * 20.0f)
#define TAG_PICTURE_GAP NAME_TEXEL
#define TAG_PICTURE_BOTTOM (NAME_SMALL_H * NAME_TEXEL + TAG_PICTURE_GAP)
#define TAG_PICTURE_TOP (TAG_PICTURE_BOTTOM + TAG_PICTURE_SIZE)
// The speaking mark (voice.h): a speaker and two sound waves in font texels, to the right of the name. Its shadow
// extends one texel further right and down, as the name's does.
#define SPEAKER_WIDTH 11.0f
#define SPEAKER_GAP NAME_TEXEL
#define SPEAKER_LEFT (NAME_TEXEL + SPEAKER_GAP)
#define SPEAKER_RIGHT (SPEAKER_LEFT + (SPEAKER_WIDTH + 1.0f) * NAME_TEXEL)

// The small font of src/engine/fox_std_lib.c, as Graphics_DisplaySmallText reads it.
extern char sSmallChars[];
extern u8* sSmallCharTex[];

static Vtx sSmallGlyphVtx[] = {
    VTX(0, 0, 0, 0, NAME_SMALL_H << 5, 255, 255, 255, 255),
    VTX(0, NAME_SMALL_H, 0, 0, 0, 255, 255, 255, 255),
    VTX(8, 0, 0, 8 << 5, NAME_SMALL_H << 5, 255, 255, 255, 255),
    VTX(8, NAME_SMALL_H, 0, 8 << 5, 0, 255, 255, 255, 255),
};
static Vtx sDigitGlyphVtx[] = {
    // the small font's digits are 16 texels wide, mostly empty
    VTX(0, 0, 0, 0, NAME_SMALL_H << 5, 255, 255, 255, 255),
    VTX(0, NAME_SMALL_H, 0, 0, 0, 255, 255, 255, 255),
    VTX(16, 0, 0, 16 << 5, NAME_SMALL_H << 5, 255, 255, 255, 255),
    VTX(16, NAME_SMALL_H, 0, 16 << 5, 0, 255, 255, 255, 255),
};
static Vtx sAvatarVtx[] = {
    // the player's picture, COOP_AVATAR_SIZE x COOP_AVATAR_SIZE RGBA16 texels
    VTX(0, 0, 0, 0, COOP_AVATAR_SIZE << 5, 255, 255, 255, 255),
    VTX(0, COOP_AVATAR_SIZE, 0, 0, 0, 255, 255, 255, 255),
    VTX(COOP_AVATAR_SIZE, 0, 0, COOP_AVATAR_SIZE << 5, COOP_AVATAR_SIZE << 5, 255, 255, 255, 255),
    VTX(COOP_AVATAR_SIZE, COOP_AVATAR_SIZE, 0, COOP_AVATAR_SIZE << 5, 0, 255, 255, 255, 255),
};
static Vtx sSpeakerVtx[] = {
    // body: a rectangle 3 x 4 texels; horn: a cone to its right; two waves to the right of that
    VTX(0, 6, 0, 0, 0, 255, 255, 255, 255),
    VTX(0, 2, 0, 0, 0, 255, 255, 255, 255),
    VTX(3, 6, 0, 0, 0, 255, 255, 255, 255),
    VTX(3, 2, 0, 0, 0, 255, 255, 255, 255),
    VTX(3, 6, 0, 0, 0, 255, 255, 255, 255),
    VTX(3, 2, 0, 0, 0, 255, 255, 255, 255),
    VTX(7, 8, 0, 0, 0, 255, 255, 255, 255),
    VTX(7, 0, 0, 0, 0, 255, 255, 255, 255),
    VTX(8, 7, 0, 0, 0, 255, 255, 255, 255),
    VTX(8, 1, 0, 0, 0, 255, 255, 255, 255),
    VTX(9, 7, 0, 0, 0, 255, 255, 255, 255),
    VTX(9, 1, 0, 0, 0, 255, 255, 255, 255),
    VTX(10, 8, 0, 0, 0, 255, 255, 255, 255),
    VTX(10, 0, 0, 0, 0, 255, 255, 255, 255),
    VTX(11, 8, 0, 0, 0, 255, 255, 255, 255),
    VTX(11, 0, 0, 0, 0, 255, 255, 255, 255),
};
static Gfx sSpeakerDL[] = {
    gsSPVertex(sSpeakerVtx, ARRAY_COUNT(sSpeakerVtx), 0),
    gsSP2Triangles(0, 1, 2, 0, 1, 2, 3, 0),
    gsSP2Triangles(4, 5, 6, 0, 5, 6, 7, 0),
    gsSP2Triangles(8, 9, 10, 0, 9, 10, 11, 0),
    gsSP2Triangles(12, 13, 14, 0, 13, 14, 15, 0),
    gsSPEndDisplayList(),
};

static bool sTagShown[COOP_PLAYERS_MAX];
static bool sTagPicShown[COOP_PLAYERS_MAX]; // the tag also drew the player's own picture above the name (test only)
static bool sTagSpeakerShown[COOP_PLAYERS_MAX]; // the tag also drew the speaking mark beside the name (test only)
static uint32_t sSpeakingMask; // the player slots heard on team voice now (voice.h)
static uint32_t sPrivateSpeakingMask; // the player slots heard on private radio now (voice.h)
// Where each name was drawn this frame on a 320x240 screen, shadow included: left, top, right, bottom (#332, test
// only).
static f32 sTagBox[COOP_PLAYERS_MAX][4];
// The same for each shield bar (#332, test only).
static f32 sBarBox[COOP_PLAYERS_MAX][4];
// The place of each bar and of each name among what CoopView_DrawShieldBars drew this frame, the first drawn being 0
// (#342, test only): of two of them on one spot the one drawn later is on top.
static s32 sBarPlace[COOP_PLAYERS_MAX];
static s32 sTagPlace[COOP_PLAYERS_MAX];
static s32 sDrawPlace;

// The eye and target Display_Update works out for `player`. It has one more case, for a level complete cutscene in
// all-range (Display_CsLevelCompleteHandleCamera), which keeps state of its own and is left out: there the plain camera
// counts.
static void CoopView_Camera(const Player* player, Vec3f* eye, Vec3f* at) {
    Vec3f rel;

    if (gLevelMode != LEVELMODE_ON_RAILS) {
        *eye = player->cam.eye;
        *at = player->cam.at;
        return;
    }

    Matrix_RotateY(gCalcMatrix, player->yRot_114 * M_DTOR, MTXF_NEW);
    Matrix_RotateX(gCalcMatrix, player->xRot_120 * M_DTOR, MTXF_APPLY);

    rel.x = player->cam.eye.x - player->pos.x;
    rel.y = player->cam.eye.y - player->pos.y;
    rel.z = player->cam.eye.z - (player->trueZpos + player->zPath);
    Matrix_MultVec3f(gCalcMatrix, &rel, eye);
    eye->x += player->pos.x;
    eye->y += player->pos.y;
    eye->z += player->trueZpos + player->zPath;

    rel.x = player->cam.at.x - player->pos.x;
    rel.y = player->cam.at.y - player->pos.y;
    rel.z = player->cam.at.z - (player->trueZpos + player->zPath);
    Matrix_MultVec3f(gCalcMatrix, &rel, at);
    at->x += player->pos.x;
    at->y += player->pos.y;
    at->z += player->trueZpos + player->zPath;

    if (player->alternateView && (player->boostSpeed > 5.0f)) {
        at->x += SIN_DEG(gGameFrameCount * 150.0f) * player->boostSpeed * 0.2f;
    }
}

static void CoopView_SetReference(s32 index, const Player* player, const Vec3f* eye, const Vec3f* at) {
    Vec3f src = { 0.0f, 100.0f, 0.0f };
    Vec3f up;

    Matrix_RotateY(gCalcMatrix, -player->camYaw, MTXF_NEW);
    Matrix_RotateX(gCalcMatrix, player->camPitch, MTXF_APPLY);
    Matrix_RotateZ(gCalcMatrix, -player->camRoll * M_DTOR, MTXF_APPLY);
    Matrix_MultVec3f(gCalcMatrix, &src, &up);
    Matrix_LookAt(&sReference[index], eye->x, eye->y, eye->z, at->x, at->y, at->z, up.x, up.y, up.z, MTXF_NEW);
}

// No co-op: nothing of the last co-op frame stays for the view trace (a single-player level after split screen must
// not report the bars and names drawn in the split level, src/port/coop/test/view_trace.h).
static void CoopView_ResetMarks(void) {
    s32 i;

    for (i = 0; i < COOP_PLAYERS_MAX; i++) {
        sBarOn[i] = false;
        sBarShown[i] = false;
        sTagShown[i] = false;
        sTagPicShown[i] = false;
        sTagSpeakerShown[i] = false;
    }
    sSpeakingMask = 0;
}

void CoopView_BeginDraw(void) {
    Vec3f eye;
    Vec3f at;
    s32 i;
    uint32_t voiceMask = 0;
    int32_t radioPlayer = -1;

    CoopShipColor_BeginFrame();
    CoopShipModel_BeginFrame();
    CoopRadio_BeginFrame();
    CoopTeamHealth_BeginFrame();
    // COOP: talking pictures (avatar.h, picture_talk.h): a player's picture flips with a squashed, moved copy while a
    // radio line of that player is on screen or voice chat hears that player. Display only.
#ifdef USE_NETWORKING
    voiceMask = CoopVoice_SpeakingMask() | CoopVoice_PrivateSpeakingMask();
#endif
    if ((gPlayState != PLAY_PAUSE) && !gHideRadio) {
        // Radio_Draw states with a line on screen and the speaker's own portrait (src/engine/fox_radio.c): 3 the box
        // opens, 4 the text and the voice, 31 and 32 between the pages of a long line. States 6 and 7 close the box
        // with the static portrait.
        switch (gRadioState) {
            case 3:
            case 4:
            case 31:
            case 32:
                radioPlayer = CoopTeam_RadioPlayer((int32_t) gRadioMsgRadioId);
                break;
            default:
                break;
        }
    }
    CoopAvatar_UpdateTalk((uint32_t) gGameFrameCount, voiceMask, radioPlayer);
    if (!CoopPlayers_IsCoop()) {
        CoopView_ResetMarks();
        return;
    }
    if (gDrawMode != DRAW_PLAY) {
        return;
    }

    for (i = 0; i < CoopPlayers_Count(); i++) {
        CoopView_Camera(&gPlayer[i], &eye, &at);
        sCamYaw[i] = -Math_Atan2F(eye.x - at.x, eye.z - at.z);
        sCamPitch[i] = -Math_Atan2F(eye.y - at.y, sqrtf(SQ(eye.z - at.z) + SQ(eye.x - at.x)));
        gPlayer[i].camYaw = sCamYaw[i];
        gPlayer[i].camPitch = sCamPitch[i];
        gPlayer[i].arwing.drawFace = true; // Display_Update does this for player 0 only; every pilot shows
        CoopView_SetReference(i, &gPlayer[i], &eye, &at);
        // Background_DrawGround clears this for the player drawn, src/engine/fox_bg.c.
        if ((gLevelMode == LEVELMODE_ALL_RANGE) || (gGroundType == 7)) {
            gPlayer[i].xPath = 0.0f;
        }
    }
    sCamSet = true;
}

void CoopView_EndDraw(void) {
    s32 i;

    if (!CoopPlayers_IsCoop()) {
        return;
    }

    if (sCamSet) {
        for (i = 0; i < CoopPlayers_Count(); i++) {
            gPlayer[i].camYaw = sCamYaw[i];
            gPlayer[i].camPitch = sCamPitch[i];
        }
        sCamSet = false;
    }
    gPlayerNum = 0;
}

int32_t CoopView_DrawAnyway(int32_t inView) {
    if (!CoopPlayers_IsCoop()) {
        return 0;
    }
    sInDrawnView = inView;
    if (!inView && !sHidden) {
        sHidden = true;
        sHiddenDisp = gMasterDisp;
        sHiddenMtx = gGfxMtx;
        sHiddenLight = gLight;
    }
    return 1;
}

void CoopView_EndHidden(void) {
    if (sHidden) {
        sHidden = false;
        gMasterDisp = sHiddenDisp;
        gGfxMtx = sHiddenMtx;
        gLight = sHiddenLight;
    }
}

void CoopView_ToReference(const Vec3f* world, Vec3f* view) {
    Vec3f src = *world;

    Matrix_MultVec3f(&sReference[0], &src, view);
}

void CoopView_OtherLockOns(Actor* actor, float nearZ) {
    Vec3f src = { 0.0f, 0.0f, 0.0f };
    s32 i;

    if (!CoopPlayers_IsCoop()) {
        return;
    }
    src.y = actor->info.targetOffset;
    for (i = 1; i < CoopPlayers_Count(); i++) {
        if (actor->lockOnTimers[i] != 0) {
            // the mark, in the camera drawn: for the draw alone (#379)
            Matrix_MultVec3f(gGfxMatrix, &src, &gLockOnTargetViewPos[i]);
            // the release, in that player's own view: the simulation, the same on every client (#382)
            if (CoopView_LockOnZ(i, &actor->obj.pos, 0.0f) > nearZ) {
                actor->lockOnTimers[i] = 0;
            }
        }
    }
}

static struct {
    s32 drawn;
    Vec3f pos;
    f32 scale;
    f32 turn;
} sLockMarks[COOP_PLAYERS_MAX];

void CoopView_NoteLockMark(int32_t index, const Vec3f* viewPos, float scale, float turn) {
    if ((index >= 0) && (index < COOP_PLAYERS_MAX)) {
        sLockMarks[index].drawn = true;
        sLockMarks[index].pos = *viewPos;
        sLockMarks[index].scale = scale;
        sLockMarks[index].turn = turn;
    }
}

int32_t CoopView_TakeLockMark(int32_t index, Vec3f* viewPos, float* scale, float* turn) {
    s32 drawn;

    if ((index < 0) || (index >= COOP_PLAYERS_MAX)) {
        return 0;
    }
    drawn = sLockMarks[index].drawn;
    *viewPos = sLockMarks[index].pos;
    *scale = sLockMarks[index].scale;
    *turn = sLockMarks[index].turn;
    sLockMarks[index].drawn = false;
    return drawn;
}

static struct {
    s32 drawn;
    Vec3f pos;
} sCalloutMarks[4];

void CoopView_NoteCalloutMark(int32_t sender, const Vec3f* viewPos) {
    if ((sender >= 0) && (sender < 4) && (viewPos != NULL)) {
        sCalloutMarks[sender].drawn = true;
        sCalloutMarks[sender].pos = *viewPos;
    }
}

int32_t CoopView_TakeCalloutMark(int32_t sender, Vec3f* viewPos) {
    s32 drawn;

    if ((sender < 0) || (sender >= 4) || (viewPos == NULL)) {
        return 0;
    }
    drawn = sCalloutMarks[sender].drawn;
    if (drawn) {
        *viewPos = sCalloutMarks[sender].pos;
    }
    sCalloutMarks[sender].drawn = false;
    return drawn;
}

float CoopView_LockOnZ(int32_t index, const Vec3f* pos, float drawnZ) {
    Vec3f world;
    Vec3f view;

    if (!CoopPlayers_IsCoop() || (index < 0) || (index >= COOP_PLAYERS_MAX)) {
        return drawnZ;
    }
    world.x = pos->x;
    world.y = pos->y;
    world.z = pos->z + gPathProgress;
    Matrix_MultVec3f(&sReference[index], &world, &view);
    return view.z;
}

int32_t CoopView_InDrawnView(int32_t seen) {
    return CoopPlayers_IsCoop() ? sInDrawnView : seen;
}

void CoopView_ToDrawnCamera(const Vec3f* pos, float* sfxSrc) {
    static Matrix sEars;
    const Player* camera = &gPlayer[CoopPlayers_ViewIndex()];
    Vec3f src;
    Vec3f dest;

    Matrix_RotateY(&sEars, camera->camYaw, MTXF_NEW);
    Matrix_RotateX(&sEars, camera->camPitch, MTXF_APPLY);
    src.x = pos->x - gPlayCamEye.x;
    src.y = pos->y - gPlayCamEye.y;
    src.z = pos->z + gPathProgress - gPlayCamEye.z;
    Matrix_MultVec3f(&sEars, &src, &dest);
    sfxSrc[0] = dest.x;
    sfxSrc[1] = dest.y;
    sfxSrc[2] = dest.z;
}

int32_t CoopView_HitFlashAlpha(void) {
    s32 timer;

    if (!CoopPlayers_IsCoop() || (gGameState != GSTATE_PLAY) || (gDrawMode != DRAW_PLAY) || (gPlayer == NULL)) {
        return 0;
    }
    // As the hit did with the fill: 128 on the first frame, then 8 less on each (Player_Update, Play_UpdateFillScreen).
    timer = gPlayer[CoopPlayers_ViewIndex()].dmgEffectTimer;
    return ((timer > HIT_FLASH_LAST_TIMER) && (timer < HIT_FLASH_FIRST_TIMER + 1))
               ? (timer - HIT_FLASH_LAST_TIMER) * HIT_FLASH_STEP
               : 0;
}

// The full screen fill as Game_Update drew it on this client, for the view trace: red, green, blue, alpha.
static s32 sDrawnFill[4];

void CoopView_DrawnFill(int32_t* rgba) {
    s32 i;

    for (i = 0; i < 4; i++) {
        rgba[i] = sDrawnFill[i];
    }
}

// The flash of Macbeth's train car 7 (#303): view state, written by the simulation and by the draw, read by the draw
// alone. Not in the state hash: it is the same on every game of a session, and nothing in the simulation reads it.
static s32 sBlastOn;    // the fill is that flash
static s32 sBlastMask;  // bit i: player i was in the blast
static s32 sBlastAlpha; // the fill's alpha when it was last drawn

void CoopView_MacbethBlast(int32_t inBlast) {
    if (!CoopPlayers_IsCoop()) {
        return;
    }
    sBlastOn = 1;
    sBlastMask = inBlast;
    sBlastAlpha = 255;
}

void CoopView_FillColor(int32_t* red, int32_t* green, int32_t* blue) {
    s32 blastColor = (*red == 255) && (*green == *blue) && ((*green == 255) || (*green == 0));

    if (sBlastOn &&
        (!CoopPlayers_IsCoop() || (gFillScreenAlpha <= 0) || (gFillScreenAlpha > sBlastAlpha) || !blastColor)) {
        sBlastOn = 0;
    }
    if (sBlastOn) {
        sBlastAlpha = gFillScreenAlpha;
        *green = *blue = ((sBlastMask >> CoopPlayers_ViewIndex()) & 1) ? 0 : 255;
    }
    sDrawnFill[0] = *red;
    sDrawnFill[1] = *green;
    sDrawnFill[2] = *blue;
    sDrawnFill[3] = gFillScreenAlpha;
}

void CoopView_DrawHitFlash(void) {
    Graphics_FillRectangle(&gMasterDisp, OTRGetRectDimensionFromLeftEdge(0), 0,
                           OTRGetRectDimensionFromRightEdge(SCREEN_WIDTH), SCREEN_HEIGHT, 255, 0, 0,
                           CoopView_HitFlashAlpha());
}

void CoopView_SeePlayer(const Player* player) {
    Vec3f world;
    s32 i = player->num;

    if (!CoopPlayers_IsCoop() || (i < 0) || (i >= COOP_PLAYERS_MAX)) {
        return;
    }
    sBarShown[i] = false;
    sTagShown[i] = false;
    sTagPicShown[i] = false;
    sTagSpeakerShown[i] = false;
    sBarOn[i] = !CoopPlayers_IsCurrentView(i) && !CoopPlayers_IsParked(i) && player->draw; // COOP: per view in split screen
    if (sBarOn[i]) {
        world.x = player->pos.x;
        world.y = player->pos.y;
        world.z = player->trueZpos + player->zPath;
        Matrix_MultVec3f(gGfxMatrix, &world, &sBarView[i]);
    }
}

// One bar, from its left end, `length` of the full width.
static void CoopView_DrawBar(f32 length) {
    Matrix_Push(&gGfxMatrix);
    Matrix_Scale(gGfxMatrix, length, 1.0f, 1.0f, MTXF_APPLY);
    Matrix_SetGfxMtx(&gMasterDisp);
    gSPDisplayList(gMasterDisp++, sBarDL);
    Matrix_Pop(&gGfxMatrix);
}

// One glyph of a font, its lower left corner at x, y in units of the bar.
static void CoopView_Glyph(u8* texture, s32 width, s32 height, Vtx* vtx, f32 x, f32 y) {
    Matrix_Push(&gGfxMatrix);
    Matrix_Translate(gGfxMatrix, x, y, 0.0f, MTXF_APPLY);
    Matrix_Scale(gGfxMatrix, NAME_TEXEL, NAME_TEXEL, 1.0f, MTXF_APPLY);
    Matrix_SetGfxMtx(&gMasterDisp);
    gDPLoadTextureBlock(gMasterDisp++, texture, G_IM_FMT_IA, G_IM_SIZ_8b, width, height, 0, G_TX_NOMIRROR | G_TX_CLAMP,
                        G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK, G_TX_NOLOD, G_TX_NOLOD);
    gSPVertex(gMasterDisp++, vtx, 4, 0);
    gSP2Triangles(gMasterDisp++, 0, 1, 2, 0, 1, 2, 3, 0);
    Matrix_Pop(&gGfxMatrix);
}

// Where a character is in the small font's table, -1 if the font has none: as Graphics_DisplaySmallText looks it up.
static s32 CoopView_FontIndex(char c) {
    const char* found = strchr(sSmallChars, c);

    return ((c != '\0') && (found != NULL)) ? (s32) (found - sSmallChars) : -1;
}

// Text in the small font from x, y, as Graphics_DisplaySmallText steps it.
static void CoopView_SmallText(const char* text, f32 x, f32 y) {
    f32 at = 0.0f;
    s32 c;

    for (; *text != '\0'; text++) {
        c = CoopView_FontIndex(*text);
        if (c < 0) {
            continue;
        }
        if (sSmallCharTex[c] != NULL) {
            CoopView_Glyph(sSmallCharTex[c], (c > 30) ? 16 : 8, NAME_SMALL_H,
                           (c > 30) ? sDigitGlyphVtx : sSmallGlyphVtx, x + at * NAME_TEXEL, y);
        }
        switch (*text) {
            case '!':
            case ':':
            case 'I':
                at += 4.0f;
                break;
            case '-':
                at += 6.0f;
                break;
            default:
                at += (c >= 30) ? 9.0f : 8.0f;
                break;
        }
    }
}

// 1 / tan of half the field of view of Lib_InitPerspective's projection.
static f32 CoopView_Cot(void) {
    return 1.0f / tanf(gFovY * M_DTOR / 2.0f);
}

// A point of the view drawn on a 320x240 screen, through the projection of Lib_InitPerspective.
static void CoopView_Project(const Vec3f* eye, f32* screenX, f32* screenY) {
    f32 depth = (eye->z > -1.0f) ? 1.0f : -eye->z;

    *screenX = (SCREEN_WIDTH / 2) * (1.0f + eye->x * CoopView_Cot() * ((f32) SCREEN_HEIGHT / SCREEN_WIDTH) / depth);
    *screenY = (SCREEN_HEIGHT / 2) * (1.0f - eye->y * CoopView_Cot() / depth);
}

// A point of the plane of the name (or of the bar), in its units, on the 320x240 screen: for the trace (#332).
static void CoopView_TagCorner(f32 x, f32 y, f32* screenX, f32* screenY) {
    Vec3f src = { x, y, 0.0f };
    Vec3f eye;

    Matrix_MultVec3f(gGfxMatrix, &src, &eye);
    CoopView_Project(&eye, screenX, screenY);
}

// Display scaling: the co-op overlay scale in percent, clamped to 50..150 (CVar gCoopTagScale, default 100). It
// scales the on-screen size of the name tags and on-ship shield bars; 100 keeps the original size.
static f32 CoopView_OverlayScale(void) {
    s32 pct = CVarGetInteger("gCoopTagScale", 100);

    if (pct < 50) {
        pct = 50;
    }
    if (pct > 150) {
        pct = 150;
    }
    return (f32) pct / 100.0f;
}

// The scale of player i's bar before the display scale: as Display_ActorMarks, about the same size on screen at
// any distance.
static f32 CoopView_BaseBarScale(s32 i) {
    f32 scale = VEC3F_MAG(&sBarView[i]) * 0.0015f;

    return (scale > 100.0f) ? 100.0f : (scale < 1.0f) ? 1.0f : scale;
}

// The scale of player i's bar: the base size times the display scale.
static f32 CoopView_BarScale(s32 i) {
    return CoopView_BaseBarScale(i) * CoopView_OverlayScale();
}

// The scale of player i's name in the bar's units: the size the name has far away (#257, #258), independent of the
// display scale (CoopView_BarScale carries that, so the drawn name grows with the bar too).
static f32 CoopView_NameScale(s32 i) {
    return MIN(VEC3F_MAG(&sBarView[i]) * 0.0015f, 100.0f) / CoopView_BaseBarScale(i);
}

// True when player i's tag gets the team speaking mark this frame.
static bool CoopView_TagSpeaks(s32 i) {
    return (i >= 0) && (i < COOP_PLAYERS_MAX) && ((sSpeakingMask & (1u << i)) != 0);
}

// True when player i's tag gets the private radio speaking mark this frame.
static bool CoopView_TagSpeaksPrivate(s32 i) {
    return (i >= 0) && (i < COOP_PLAYERS_MAX) && ((sPrivateSpeakingMask & (1u << i)) != 0);
}

// The names and bars of up to three other ships can meet on the screen (#332, #7). The tag of the nearest ship stays
// on its ship; a tag further away that would cover a nearer one goes up, TAG_GAP pixels above it, bar and name
// together. Every tag on the screen is also kept inside a safe area: TAG_MARGIN from the screen's sides, below the
// top HUD band (TAG_TOP) and above the radio box (TAG_BOTTOM), and out of the radar's corner and the team health bars.
// In pixels of the 320x240 screen, set by CoopView_PlaceTags each frame.
#define TAG_GAP 1.0f
#define TAG_MARGIN 2.0f
#define TAG_TOP 56.0f    // top HUD: score, shield gauge, incoming message, lives, boost, bombs
#define TAG_BOTTOM 170.0f // the radio portrait and text box start at y 174
static const f32 sTagHudRects[][4] = {
    { 244.0f, 150.0f, 320.0f, 216.0f }, // the radar window at the bottom right (x 254..302, y 162..206)
    { COOP_TEAM_HEALTH_LEFT - 2.0f, COOP_TEAM_HEALTH_TOP - 2.0f, COOP_TEAM_HEALTH_RIGHT + 2.0f,
      COOP_TEAM_HEALTH_BOTTOM + 2.0f }, // the always-on team health bars (HUD_TeamHealth_Draw)
};
static f32 sTagShiftX[COOP_PLAYERS_MAX];
static f32 sTagShiftY[COOP_PLAYERS_MAX];

// Player i's bar as it stands without a shift, on the 320x240 screen: left, top, right, bottom. As
// CoopView_DrawShieldBars puts it: from the ship's point, scale * 0.25, -BAR_HALF_WIDTH..240 - BAR_HALF_WIDTH in x and
// BAR_ABOVE..BAR_ABOVE + 26 in y.
static void CoopView_BarBoxBase(s32 i, f32* box) {
    f32 bar = CoopView_BarScale(i) * 0.25f;
    Vec3f corner = sBarView[i];

    corner.x = sBarView[i].x + bar * -BAR_HALF_WIDTH;
    corner.y = sBarView[i].y + bar * (BAR_ABOVE + 26.0f);
    CoopView_Project(&corner, &box[0], &box[1]);
    corner.x = sBarView[i].x + bar * (-BAR_HALF_WIDTH + 240.0f);
    corner.y = sBarView[i].y + bar * BAR_ABOVE;
    CoopView_Project(&corner, &box[2], &box[3]);
}

// Player i's tag in the name plane's units: the name (shadow included) and, when it has one, the picture above it.
// The placement box and the box the draw records with the trace both use this.
static void CoopView_TagBounds(s32 i, f32* left, f32* right, f32* top, f32* bottom) {
    f32 x = -Graphics_GetSmallTextWidth((char*) CoopNames_Label(i)) * NAME_TEXEL / 2.0f;

    *left = x;
    *right = -x + NAME_TEXEL;
    *top = NAME_SMALL_H * NAME_TEXEL;
    *bottom = -NAME_TEXEL;
    if (CoopAvatar_Has(i)) {
        *left = MIN(*left, -TAG_PICTURE_SIZE / 2.0f);
        *right = MAX(*right, TAG_PICTURE_SIZE / 2.0f);
        *top = TAG_PICTURE_TOP;
    }
    if (CoopView_TagSpeaks(i)) {
        *right = MAX(*right, -x + SPEAKER_RIGHT);
    }
}

// Player i's tag as it stands without a shift, on the 320x240 screen: left, top, right, bottom, shadow included. As
// CoopView_DrawShieldBars puts it: from the ship's point, NAME_ABOVE units of the bar up, the name at its scale; with
// a picture, that stands above the name.
static void CoopView_NameBox(s32 i, f32* box) {
    f32 bar = CoopView_BarScale(i) * 0.25f;
    f32 name = bar * CoopView_NameScale(i);
    f32 left, right, top, bottom;
    Vec3f corner = sBarView[i];

    CoopView_TagBounds(i, &left, &right, &top, &bottom);
    corner.x = sBarView[i].x + name * left;
    corner.y = sBarView[i].y + bar * NAME_ABOVE + name * top;
    CoopView_Project(&corner, &box[0], &box[1]);
    corner.x = sBarView[i].x + name * right;
    corner.y = sBarView[i].y + bar * NAME_ABOVE + name * bottom;
    CoopView_Project(&corner, &box[2], &box[3]);
}

static s32 CoopView_BoxOverlap(const f32* a, const f32* b) {
    return (a[0] < b[2]) && (a[2] > b[0]) && (a[1] < b[3]) && (a[3] > b[1]);
}

// A player's bar and tag (name and picture) together, on the 320x240 screen: left, top, right, bottom.
static void CoopView_TagGroupBox(s32 i, f32* box) {
    f32 bar[4];
    f32 name[4];

    CoopView_BarBoxBase(i, bar);
    CoopView_NameBox(i, name);
    box[0] = MIN(bar[0], name[0]);
    box[1] = MIN(bar[1], name[1]);
    box[2] = MAX(bar[2], name[2]);
    box[3] = MAX(bar[3], name[3]);
}

// Whether player tag box g, moved by dx and dy, clears every nearer tag and the HUD (and radar).
static s32 CoopView_TagPlaceFits(const f32* g, f32 dx, f32 dy, const f32 placed[][4], s32 placedCount) {
    f32 b[4];
    s32 p;
    s32 h;

    for (h = 0; h < 4; h++) {
        b[h] = g[h];
    }
    b[0] += dx;
    b[2] += dx;
    b[1] += dy;
    b[3] += dy;
    for (p = 0; p < placedCount; p++) {
        if (CoopView_BoxOverlap(b, placed[p])) {
            return 0;
        }
    }
    for (h = 0; h < (s32) ARRAY_COUNT(sTagHudRects); h++) {
        if (CoopView_BoxOverlap(b, sTagHudRects[h])) {
            return 0;
        }
    }
    return 1;
}

// Where this frame's tags go: the nearest ship first, each tag moved horizontally inside the screen and then vertically
// to the nearest free place that clears every nearer tag and the HUD, inside the safe band. Upward is preferred, as in
// #332, but a tag under the top HUD or over the radar moves down when it must. A tag with no free place above or below
// at its own x also tries the free places beside the nearer tags and the HUD, so that it never covers another tag.
static void CoopView_PlaceTags(void) {
    static const f32 screen[4] = { 0.0f, 0.0f, SCREEN_WIDTH, SCREEN_HEIGHT };
    s32 order[COOP_PLAYERS_MAX];
    f32 group[COOP_PLAYERS_MAX][4];
    f32 placed[COOP_PLAYERS_MAX][4];
    s32 count = 0;
    s32 placedCount = 0;
    s32 i;
    s32 n;
    s32 p;
    s32 h;
    s32 q;

    for (i = 0; i < CoopPlayers_Count(); i++) {
        sTagShiftX[i] = 0.0f;
        sTagShiftY[i] = 0.0f;
        if (!sBarOn[i] || (sBarView[i].z >= 0.0f)) {
            continue;
        }
        CoopView_TagGroupBox(i, group[i]);
        if (!CoopView_BoxOverlap(group[i], screen)) {
            continue; // wholly off screen: leave it there, as upstream draws it
        }
        // nearest first; ships as far apart in player order
        for (n = count; (n > 0) && (VEC3F_MAG(&sBarView[order[n - 1]]) > VEC3F_MAG(&sBarView[i])); n--) {
            order[n] = order[n - 1];
        }
        order[n] = i;
        count++;
    }
    for (n = 0; n < count; n++) {
        f32 g[4];
        f32 xs[1 + 2 * (COOP_PLAYERS_MAX + ARRAY_COUNT(sTagHudRects))];
        f32 ys[3 + 2 * (COOP_PLAYERS_MAX + ARRAY_COUNT(sTagHudRects))];
        f32 baseDx;
        f32 bestDx = 0.0f;
        f32 bestDy = 0.0f;
        f32 bestMove;
        f32 move;
        f32 minDx;
        f32 maxDx;
        f32 minDy;
        f32 maxDy;
        f32 dx;
        f32 dy;
        s32 xCount = 0;
        s32 yCount = 0;
        s32 bestFound = false;
        s32 valid;

        i = order[n];
        for (p = 0; p < 4; p++) {
            g[p] = group[i][p];
        }
        minDx = TAG_MARGIN - g[0];
        maxDx = SCREEN_WIDTH - TAG_MARGIN - g[2];
        baseDx = 0.0f;
        if (g[0] < TAG_MARGIN) {
            baseDx = minDx;
        } else if (g[2] > SCREEN_WIDTH - TAG_MARGIN) {
            baseDx = maxDx;
        }
        if (minDx > maxDx) {
            maxDx = minDx; // wider than the margins allow: keep its left edge at TAG_MARGIN
            baseDx = minDx;
        }
        minDy = TAG_TOP - g[1];
        maxDy = TAG_BOTTOM - g[3];
        if (minDy > maxDy) {
            maxDy = minDy; // taller than the safe band: keep its top at TAG_TOP
        }
        xs[xCount++] = baseDx;
        for (p = 0; p < placedCount; p++) {
            xs[xCount++] = placed[p][0] - TAG_GAP - g[2]; // left of the nearer tag
            xs[xCount++] = placed[p][2] + TAG_GAP - g[0]; // right of it
        }
        for (h = 0; h < (s32) ARRAY_COUNT(sTagHudRects); h++) {
            xs[xCount++] = sTagHudRects[h][0] - TAG_GAP - g[2];
            xs[xCount++] = sTagHudRects[h][2] + TAG_GAP - g[0];
        }
        ys[yCount++] = 0.0f;
        ys[yCount++] = minDy;
        ys[yCount++] = maxDy;
        for (p = 0; p < placedCount; p++) {
            ys[yCount++] = placed[p][1] - TAG_GAP - g[3]; // above the nearer tag
            ys[yCount++] = placed[p][3] + TAG_GAP - g[1]; // below it
        }
        for (h = 0; h < (s32) ARRAY_COUNT(sTagHudRects); h++) {
            if ((g[0] + baseDx < sTagHudRects[h][2]) && (g[2] + baseDx > sTagHudRects[h][0])) {
                ys[yCount++] = sTagHudRects[h][1] - TAG_GAP - g[3];
                ys[yCount++] = sTagHudRects[h][3] + TAG_GAP - g[1];
            }
        }
        for (q = 0; q < xCount; q++) {
            dx = xs[q];
            if (q > 0) {
                if (bestFound) {
                    break; // a place at the tag's own x was found: keep it there
                }
                if ((dx < minDx - 0.001f) || (dx > maxDx + 0.001f)) {
                    continue;
                }
                dx = CLAMP(dx, minDx, maxDx);
            }
            for (p = 0; p < yCount; p++) {
                dy = ys[p];
                if ((dy < minDy - 0.001f) || (dy > maxDy + 0.001f)) {
                    continue;
                }
                dy = CLAMP(dy, minDy, maxDy);
                valid = CoopView_TagPlaceFits(g, dx, dy, placed, placedCount);
                if (!valid) {
                    continue;
                }
                // Prefer no move or an upward move, as #332 lifts names, then the smallest move.
                move = fabsf(dx - baseDx) + fabsf(dy);
                bestMove = bestFound ? (fabsf(bestDx - baseDx) + fabsf(bestDy)) : 0.0f;
                if (!bestFound || (((dy <= 0.0f) && (bestDy > 0.0f)) ||
                                   (((dy <= 0.0f) == (bestDy <= 0.0f)) && (move < bestMove - 0.0001f)))) {
                    bestDx = dx;
                    bestDy = dy;
                    bestFound = true;
                }
            }
        }
        if (!bestFound) {
            bestDx = baseDx;
            bestDy = CLAMP(0.0f, minDy, maxDy);
        }
        sTagShiftX[i] = bestDx;
        sTagShiftY[i] = bestDy;
        for (p = 0; p < 4; p++) {
            placed[placedCount][p] = g[p];
        }
        placed[placedCount][0] += bestDx;
        placed[placedCount][2] += bestDx;
        placed[placedCount][1] += bestDy;
        placed[placedCount][3] += bestDy;
        placedCount++;
    }
}

// A shift in pixels of the 320x240 screen as a shift in the camera's view units at this tag's depth.
static void CoopView_TagShiftView(s32 i, f32* vx, f32* vy) {
    f32 unit = -sBarView[i].z / ((SCREEN_HEIGHT / 2.0f) * CoopView_Cot());

    *vx = sTagShiftX[i] * unit;
    *vy = -sTagShiftY[i] * unit;
}

// Player i's own picture, centred on x 0 from TAG_PICTURE_BOTTOM up, TAG_PICTURE_SIZE units square in the units of
// the name.
static void CoopView_Avatar(u16* texture) {
    f32 scale = TAG_PICTURE_SIZE / (f32) COOP_AVATAR_SIZE;

    Matrix_Push(&gGfxMatrix);
    Matrix_Translate(gGfxMatrix, -TAG_PICTURE_SIZE / 2.0f, TAG_PICTURE_BOTTOM, 0.0f, MTXF_APPLY);
    Matrix_Scale(gGfxMatrix, scale, scale, 1.0f, MTXF_APPLY);
    Matrix_SetGfxMtx(&gMasterDisp);
    gDPLoadTextureBlock(gMasterDisp++, texture, G_IM_FMT_RGBA, G_IM_SIZ_16b, COOP_AVATAR_SIZE, COOP_AVATAR_SIZE, 0,
                        G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMIRROR | G_TX_CLAMP, G_TX_NOMASK, G_TX_NOMASK,
                        G_TX_NOLOD, G_TX_NOLOD);
    gSPVertex(gMasterDisp++, sAvatarVtx, 4, 0);
    gSP2Triangles(gMasterDisp++, 0, 1, 2, 0, 1, 2, 3, 0);
    Matrix_Pop(&gGfxMatrix);
}

// The speaking mark beside a tag's name: a speaker and two sound waves, its lower left corner at x, y 0, in units of
// the name. A dark copy one texel down and right sits behind it, as behind the name. Team speech is green, private
// radio speech is amber.
static void CoopView_Speaker(f32 x, bool privateMark) {
    Matrix_Push(&gGfxMatrix);
    Matrix_Translate(gGfxMatrix, x, 0.0f, 0.0f, MTXF_APPLY);
    Matrix_Scale(gGfxMatrix, NAME_TEXEL, NAME_TEXEL, 1.0f, MTXF_APPLY);
    RCP_SetupDL(&gMasterDisp, SETUPDL_12);
    gSPClearGeometryMode(gMasterDisp++, G_CULL_BACK);
    gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 0, 0, 0, 200);
    Matrix_Push(&gGfxMatrix);
    Matrix_Translate(gGfxMatrix, 1.0f, -1.0f, 0.0f, MTXF_APPLY);
    Matrix_SetGfxMtx(&gMasterDisp);
    gSPDisplayList(gMasterDisp++, sSpeakerDL);
    Matrix_Pop(&gGfxMatrix);
    if (privateMark) {
        gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 255, 150, 70, 255);
    } else {
        gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 120, 255, 150, 255);
    }
    Matrix_SetGfxMtx(&gMasterDisp);
    gSPDisplayList(gMasterDisp++, sSpeakerDL);
    Matrix_Pop(&gGfxMatrix);
}

// Player i's tag above the bar: its name (#257, #258: the player's custom name, else the character's), when it has a
// picture, the picture above the name (#257: no letter), and when the player is speaking now, the speaker mark beside
// the name. The name is centred on x 0 from y 0 up, with a dark copy one texel down and right behind it so it reads
// on sky and ground alike.
static void CoopView_DrawTag(s32 i) {
    const char* name = CoopNames_Label(i);
    f32 x = -Graphics_GetSmallTextWidth((char*) name) * NAME_TEXEL / 2.0f;
    f32 left, right, top, bottom;

    // #332: the box the trace reports, shadow and picture included
    CoopView_TagBounds(i, &left, &right, &top, &bottom);
    CoopView_TagCorner(left, top, &sTagBox[i][0], &sTagBox[i][1]);
    CoopView_TagCorner(right, bottom, &sTagBox[i][2], &sTagBox[i][3]);

    sTagPlace[i] = sDrawPlace++; // #342: for the trace
    if (CoopView_TagSpeaks(i) || CoopView_TagSpeaksPrivate(i)) {
        CoopView_Speaker(-x + SPEAKER_LEFT, !CoopView_TagSpeaks(i));
        sTagSpeakerShown[i] = true;
    }
    RCP_SetupDL(&gMasterDisp, SETUPDL_62);
    gDPSetTextureFilter(gMasterDisp++, G_TF_POINT);
    gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 0, 0, 0, 200);
    CoopView_SmallText(name, x + NAME_TEXEL, -NAME_TEXEL);
    {
        const uint8_t* rgb = CoopShipColor_PlayerRgb(i);

        if (rgb != NULL) {
            gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, rgb[0], rgb[1], rgb[2], 255);
        } else {
            gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 255, 255, 255, 255);
        }
    }
    CoopView_SmallText(name, x, 0.0f);
    if (CoopAvatar_Has(i)) {
        gDPSetTextureFilter(gMasterDisp++, G_TF_BILERP);
        CoopView_Avatar((u16*) CoopAvatar_TexNow(i)); // COOP: the talking copy on the flip's frames (avatar.h)
        sTagPicShown[i] = true;
    }
    gDPSetTextureFilter(gMasterDisp++, G_TF_BILERP);
    sTagShown[i] = true;
}

// #342: every bar is drawn before every name. The bars' and names' display lists clear G_ZBUFFER, so what is drawn
// later is on top, and a bar of a ship drawn after another ship's name used to cover it.
void CoopView_DrawShieldBars(void) {
    f32 scale;
    f32 tagScale;
    f32 shiftX;
    f32 shiftY;
    f32 shields;
    s32 i;

    if (!CoopPlayers_IsCoop()) {
        return;
    }
#ifdef USE_NETWORKING
    sSpeakingMask = CoopVoice_SpeakingMask();
    sPrivateSpeakingMask = CoopVoice_PrivateSpeakingMask();
#else
    sSpeakingMask = 0;
    sPrivateSpeakingMask = 0;
#endif
    CoopView_PlaceTags(); // #332, #7
    sDrawPlace = 0;
    for (i = 0; i < CoopPlayers_Count(); i++) {
        if (!sBarOn[i] || (sBarView[i].z >= 0.0f)) {
            continue;
        }
        FrameInterpolation_RecordOpenChild("CoopShieldBar", i);
        sBarPlace[i] = sDrawPlace++; // #342: for the trace
        scale = CoopView_BarScale(i);
        shields = MIN(gPlayer[i].shields, 255) / 255.0f;

        CoopView_TagShiftView(i, &shiftX, &shiftY);
        Matrix_Push(&gGfxMatrix);
        Matrix_Translate(gGfxMatrix, sBarView[i].x + shiftX, sBarView[i].y + shiftY, sBarView[i].z, MTXF_APPLY);
        Matrix_Scale(gGfxMatrix, scale * 0.25f, scale * 0.25f, 1.0f, MTXF_APPLY);
        RCP_SetupDL(&gMasterDisp, SETUPDL_12);
        gSPClearGeometryMode(gMasterDisp++, G_CULL_BACK);
        Matrix_Push(&gGfxMatrix);
        Matrix_Translate(gGfxMatrix, -BAR_HALF_WIDTH, BAR_ABOVE, 0.0f, MTXF_APPLY);
        gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 0, 0, 0, 160);
        CoopView_TagCorner(0.0f, 26.0f, &sBarBox[i][0], &sBarBox[i][1]); // #332: for the trace
        CoopView_TagCorner(240.0f, 0.0f, &sBarBox[i][2], &sBarBox[i][3]);
        CoopView_DrawBar(1.0f);
        if (shields < 0.25f) {
            gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 255, 40, 0, 255);
        } else {
            const uint8_t* rgb = CoopShipColor_PlayerRgb(i);

            if (rgb != NULL) {
                gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, rgb[0], rgb[1], rgb[2], 255);
            } else {
                gDPSetPrimColor(gMasterDisp++, 0x00, 0x00, 80, 220, 80, 255);
            }
        }
        CoopView_DrawBar(shields);
        Matrix_Pop(&gGfxMatrix);
        Matrix_Pop(&gGfxMatrix);
        FrameInterpolation_RecordCloseChild();

        sBarShown[i] = true;
        sBarValue[i] = shields;
    }
    for (i = 0; i < CoopPlayers_Count(); i++) {
        if (!sBarOn[i] || (sBarView[i].z >= 0.0f)) {
            continue;
        }
        FrameInterpolation_RecordOpenChild("CoopShieldName", i);
        scale = CoopView_BarScale(i);

        CoopView_TagShiftView(i, &shiftX, &shiftY);
        Matrix_Push(&gGfxMatrix);
        Matrix_Translate(gGfxMatrix, sBarView[i].x + shiftX, sBarView[i].y + shiftY, sBarView[i].z, MTXF_APPLY);
        Matrix_Scale(gGfxMatrix, scale * 0.25f, scale * 0.25f, 1.0f, MTXF_APPLY);
        // #257, #258: the name above the bar, the size it has far away; #332, #7: its tag placed clear of others
        Matrix_Translate(gGfxMatrix, 0.0f, NAME_ABOVE, 0.0f, MTXF_APPLY);
        tagScale = CoopView_NameScale(i);
        Matrix_Scale(gGfxMatrix, tagScale, tagScale, 1.0f, MTXF_APPLY);
        CoopView_DrawTag(i);
        Matrix_Pop(&gGfxMatrix);
        FrameInterpolation_RecordCloseChild();
    }
    gSPSetGeometryMode(gMasterDisp++, G_CULL_BACK);
}

int32_t CoopView_TagShown(int32_t index) {
    return (index >= 0) && (index < COOP_PLAYERS_MAX) && sTagShown[index];
}

int32_t CoopView_TagPicShown(int32_t index) {
    return (index >= 0) && (index < COOP_PLAYERS_MAX) && sTagPicShown[index];
}

int32_t CoopView_TagSpeakerShown(int32_t index) {
    return (index >= 0) && (index < COOP_PLAYERS_MAX) && sTagSpeakerShown[index];
}

int32_t CoopView_TagBox(int32_t index, float* box, float* bar, int32_t* place) {
    s32 i;

    if (!CoopView_TagShown(index)) {
        return 0;
    }
    for (i = 0; i < 4; i++) {
        box[i] = sTagBox[index][i];
        bar[i] = sBarBox[index][i];
    }
    place[0] = sBarPlace[index];
    place[1] = sTagPlace[index];
    return 1;
}

float CoopView_TagLift(int32_t index) {
    return CoopView_TagShown(index) ? -sTagShiftY[index] : 0.0f;
}

float CoopView_ShieldBar(int32_t index) {
    if ((index < 0) || (index >= COOP_PLAYERS_MAX) || !sBarShown[index]) {
        return -1.0f;
    }
    return sBarValue[index];
}

// ---- What still followed player 0 on every client (#140) ----

static s32 sHeatShields = -1;
static s32 sHeatHeight = -1;

void CoopView_HeatAlarm(uint8_t shields, uint8_t heightParam) {
    const Player* player;
    f32 y;

    if (CoopPlayers_IsCoop() && (CoopPlayers_ViewIndex() != 0)) {
        player = &gPlayer[CoopPlayers_ViewIndex()];
        shields = (u8) CLAMP(player->shields, 0, 255);
        // As Play_UpdateLevel works it out for player 0: 0 up to 200 high, then one more for each 100, at most 5.
        y = player->pos.y;
        heightParam = (y > 600.0f) ? 5 : (y > 500.0f) ? 4 : (y > 400.0f) ? 3 : (y > 300.0f) ? 2 : (y > 200.0f) ? 1 : 0;
    }
    sHeatShields = shields;
    sHeatHeight = heightParam;
    Audio_SetHeatAlarmParams(shields, heightParam);
}

int32_t CoopView_HeatAlarmSet(int32_t* shields, int32_t* heightParam) {
    int32_t set = sHeatShields >= 0;

    *shields = sHeatShields;
    *heightParam = sHeatHeight;
    sHeatShields = sHeatHeight = -1;
    return set;
}

int32_t CoopView_PauseReticles(void) {
    Player* player;
    s32 i;

    if (!CoopPlayers_IsCoop()) {
        return 0;
    }
    for (i = 0; i < CoopPlayers_Count(); i++) {
        player = &gPlayer[i];
        // As upstream for player 0, from each player's own pad slot, which every client holds the same.
        if ((gControllerPress[CoopPlayers_PadOf(i)].button & R_TRIG) && (player->form != FORM_BLUE_MARINE) &&
            (player->state != PLAYERSTATE_STANDBY)) {
            gShowReticles[i] = !gShowReticles[i];
            if (i == CoopPlayers_LocalIndex()) {
                AUDIO_PLAY_SFX(gShowReticles[i] ? NA_SE_MAP_WINDOW_OPEN : NA_SE_MAP_WINDOW_CLOSE, gDefaultSfxSource, 4);
            }
        }
    }
    return 1;
}

// The drawn rotation of every facade, by gScenery slot, to know when it flips: -1 for none yet.
static f32 sFacadeDrawn[ARRAY_COUNT(gScenery)];
static s32 sFacadeInit = 0;
static s32 sTurned = 0;
static s32 sBillboards = 0;

static s32 CoopView_IsDoodad(const Object* obj) {
    return (obj->id == OBJ_SPRITE_CO_POLE) || (obj->id == OBJ_SPRITE_CO_TREE) || (obj->id == OBJ_SPRITE_FO_POLE);
}

f32 CoopView_DrawnRotY(const Object* obj, int32_t facade, int32_t* flipped) {
    const Player* camera;
    f32 rotY;
    s32 slot;

    if (!CoopPlayers_IsCoop()) {
        return obj->rot.y;
    }
    if (facade || CoopView_IsDoodad(obj)) {
        sBillboards++;
    }
    if (CoopPlayers_ViewIndex() == 0) {
        return obj->rot.y;
    }
    camera = &gPlayer[CoopPlayers_ViewIndex()];
    if (facade) {
        // Object_SetMatrix's choice for player 0's eye, made for the eye drawn.
        rotY = (camera->cam.eye.x < obj->pos.x) ? 271.0f : 0.0f;
        slot = (s32) ((const Scenery*) obj - gScenery);
        if (!sFacadeInit) {
            for (s32 i = 0; i < ARRAY_COUNT(sFacadeDrawn); i++) {
                sFacadeDrawn[i] = -1.0f;
            }
            sFacadeInit = 1;
        }
        if ((slot >= 0) && (slot < ARRAY_COUNT(sFacadeDrawn))) {
            *flipped = (sFacadeDrawn[slot] >= 0.0f) && (sFacadeDrawn[slot] != rotY);
            sFacadeDrawn[slot] = rotY;
        }
    } else if (CoopView_IsDoodad(obj)) {
        // Sprite_UpdateDoodad's turn to player 0's eye, made for the eye drawn.
        rotY =
            (Math_Atan2F(camera->cam.eye.x - obj->pos.x, camera->cam.eye.z - (obj->pos.z + gPathProgress)) * 180.0f) /
            M_PI;
    } else {
        return obj->rot.y;
    }
    if (rotY != obj->rot.y) {
        sTurned++;
    }
    return rotY;
}

int32_t CoopView_TakeTurned(int32_t* billboards) {
    s32 turned = sTurned;

    *billboards = sBillboards;
    sTurned = sBillboards = 0;
    return turned;
}
