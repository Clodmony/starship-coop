// Tests the real talking picture rules (src/port/coop/game/picture_talk.c: CoopPictureTalk_Variant,
// CoopPictureTalk_Mask, CoopPictureTalk_Shown): the squashed, moved copy of a player's picture, which players talk
// from voice chat and the radio line, and the frames the copy shows. No SDL, no game, no CVars.

#include <stdio.h>
#include <string.h>

#include "port/coop/game/avatar.h"
#include "port/coop/game/picture_talk.h"

static int sChecks;
static int sFails;

static void Check(int ok, const char* what) {
    sChecks++;
    if (!ok) {
        sFails++;
        printf("FAIL %s\n", what);
    }
}

// A picture whose every row and column differ: pixel (x, y) is red y * 5, green x * 5, blue (y * 7 + x * 3) & 0xFF.
static void FillPicture(uint8_t* rgb) {
    int x, y;

    for (y = 0; y < COOP_AVATAR_SIZE; y++) {
        for (x = 0; x < COOP_AVATAR_SIZE; x++) {
            uint8_t* p = rgb + ((size_t) y * COOP_AVATAR_SIZE + x) * 3;

            p[0] = (uint8_t) (y * 5);
            p[1] = (uint8_t) (x * 5);
            p[2] = (uint8_t) ((y * 7 + x * 3) & 0xFF);
        }
    }
}

// The picture's row that row y of the talking copy must show: rows 0 to 41 spread over the picture's rows 0 to 47,
// the rows below them repeat its last row.
static int WantSourceRow(int y) {
    if (y >= COOP_TALK_ROWS) {
        return COOP_AVATAR_SIZE - 1;
    }
    return (y * (COOP_AVATAR_SIZE - 1)) / (COOP_TALK_ROWS - 1);
}

static const uint8_t* Row(const uint8_t* rgb, int y) {
    return rgb + ((size_t) y * COOP_AVATAR_SIZE) * 3;
}

static void TestVariant(void) {
    uint8_t in[COOP_AVATAR_BYTES];
    uint8_t out[COOP_AVATAR_BYTES];
    uint8_t solid[COOP_AVATAR_BYTES];
    uint8_t solidOut[COOP_AVATAR_BYTES];
    int x, y;
    int wrongRows = 0;
    int sameRows = 0;

    Check(COOP_AVATAR_SIZE == 48 && COOP_TALK_ROWS == 42 && COOP_TALK_REPEAT == 6,
          "the talking copy squashes the 48 row picture to 42 rows, its bottom 6 rows higher");
    FillPicture(in);
    memset(out, 0xAA, sizeof(out));
    CoopPictureTalk_Variant(in, out);

    // The picture hangs from its top: row 0 stays, the last picture row is drawn 6 rows higher (row 41), a little
    // shorter, its centre 3 pixels up.
    Check(memcmp(Row(out, 0), Row(in, 0), COOP_AVATAR_SIZE * 3) == 0, "row 0 of the copy is row 0 of the picture");
    Check(memcmp(Row(out, 41), Row(in, 47), COOP_AVATAR_SIZE * 3) == 0,
          "row 41 of the copy is the picture's last row, 6 rows higher");
    Check(memcmp(Row(out, 41), Row(in, 41), COOP_AVATAR_SIZE * 3) != 0, "the copy differs from the picture at row 41");
    Check(WantSourceRow(0) == 0 && WantSourceRow(1) == 1 && WantSourceRow(6) == 6 && WantSourceRow(7) == 8 &&
              WantSourceRow(20) == 22 && WantSourceRow(21) == 24 && WantSourceRow(41) == 47,
          "the squash drops some rows evenly: rows 0, 1, 6, 8, 22, 24 and 47 of the picture land on rows 0..41");
    // Rows 42 to 47 have no picture of their own: they repeat the picture's last row.
    for (y = COOP_TALK_ROWS; y < COOP_AVATAR_SIZE; y++) {
        if (memcmp(Row(out, y), Row(in, COOP_AVATAR_SIZE - 1), COOP_AVATAR_SIZE * 3) != 0) {
            wrongRows++;
        }
    }
    Check(wrongRows == 0, "rows 42 to 47 of the copy repeat the picture's last row");

    // Every row and column: row y is the source row the squash gives, the 48 columns unchanged.
    wrongRows = 0;
    for (y = 0; y < COOP_AVATAR_SIZE; y++) {
        if (memcmp(Row(out, y), Row(in, WantSourceRow(y)), COOP_AVATAR_SIZE * 3) != 0) {
            wrongRows++;
        }
        if (memcmp(Row(out, y), Row(in, y), COOP_AVATAR_SIZE * 3) == 0) {
            sameRows++;
        }
    }
    Check(wrongRows == 0, "every row of the copy is its source row, all 48 columns unchanged");
    // Only the rows the squash leaves in place (0 to 6) and the bottom row (47) match the picture row for row: the
    // copy is a different picture, so the flip shows.
    Check(sameRows == 8, "the copy differs from the picture in 40 of its 48 rows");
    for (x = 0; x < COOP_AVATAR_SIZE; x++) {
        if (Row(out, 20)[x * 3 + 1] != (uint8_t) (x * 5)) {
            wrongRows++;
        }
    }
    Check(wrongRows == 0, "the columns stay as they are: no sideways move");

    // A solid colour picture looks the same squashed: the copy only moves what the picture shows.
    memset(solid, 0, sizeof(solid));
    for (y = 0; y < COOP_AVATAR_SIZE * COOP_AVATAR_SIZE; y++) {
        solid[y * 3 + 0] = 200;
        solid[y * 3 + 1] = 100;
        solid[y * 3 + 2] = 50;
    }
    memset(solidOut, 0, sizeof(solidOut));
    CoopPictureTalk_Variant(solid, solidOut);
    Check(memcmp(solidOut, solid, COOP_AVATAR_BYTES) == 0, "a solid colour picture is unchanged by the squash");

    // The source picture is left as it was.
    Check(memcmp(Row(in, 20), Row(out, 18), COOP_AVATAR_SIZE * 3) == 0 && in[0] == 0 && in[1] == 0 && in[2] == 0,
          "the picture itself is not changed");
}

static void TestMask(void) {
    Check(CoopPictureTalk_Mask(0, -1) == 0, "nobody talking: no players");
    Check(CoopPictureTalk_Mask(0x1, -1) == 0x1, "voice chat on player 0");
    Check(CoopPictureTalk_Mask(0xA, -1) == 0xA, "voice chat on players 1 and 3");
    Check(CoopPictureTalk_Mask(0, 0) == 0x1, "radio line of player 0");
    Check(CoopPictureTalk_Mask(0, 2) == 0x4, "radio line of player 2");
    Check(CoopPictureTalk_Mask(0, 3) == 0x8, "radio line of player 3");
    Check(CoopPictureTalk_Mask(0x2, 0) == 0x3, "voice chat and a radio line together");
    Check(CoopPictureTalk_Mask(0x2, 2) == 0x6, "voice chat and another player's radio line");
    Check(CoopPictureTalk_Mask(0xFFFFFFFFu, -1) == 0xF, "only the four player bits count");
    Check(CoopPictureTalk_Mask(0x10, -1) == 0, "a bit above the four players counts for nobody");
    Check(CoopPictureTalk_Mask(0, 4) == 0, "radio player 4 is no player: none");
    Check(CoopPictureTalk_Mask(0, -2) == 0, "negative radio player: none");
    Check(CoopPictureTalk_Mask(0, 999) == 0, "far out of range radio player: none");
}

static void TestShown(void) {
    uint32_t frame;
    uint32_t prev;
    int wrong = 0;
    int copies = 0;
    int normals = 0;
    int changes = 0;

    Check(CoopPictureTalk_Shown(0, 0) == 0 && CoopPictureTalk_Shown(0, 2) == 0 && CoopPictureTalk_Shown(0, 3) == 0,
          "nobody talking: no talking copy on any frame");
    Check(CoopPictureTalk_Shown(0xF, 0) == 0 && CoopPictureTalk_Shown(0xF, 1) == 0,
          "frames 0 and 1 show the normal picture");
    Check(CoopPictureTalk_Shown(0xF, 2) == 0xF && CoopPictureTalk_Shown(0xF, 3) == 0xF,
          "frames 2 and 3 show the talking copy");
    Check(CoopPictureTalk_Shown(0xF, 4) == 0 && CoopPictureTalk_Shown(0xF, 5) == 0,
          "frames 4 and 5 show the normal picture again");
    Check(CoopPictureTalk_Shown(0xF, 6) == 0xF && CoopPictureTalk_Shown(0xF, 7) == 0xF,
          "frames 6 and 7 show the talking copy again");
    Check(CoopPictureTalk_Shown(0xF, 70) == 0xF && CoopPictureTalk_Shown(0xF, 72) == 0,
          "the flip goes on: frame 70 the copy, frame 72 the normal picture");
    Check(CoopPictureTalk_Shown(0x5, 2) == 0x5 && CoopPictureTalk_Shown(0x2, 3) == 0x2,
          "only the bits of the players talking show");
    Check(CoopPictureTalk_Shown(0xFFFFFFFFu, 2) == 0xF, "only the four player bits show");
    Check(CoopPictureTalk_Shown(0xFFFFFFFFu, 3) == 0xF && CoopPictureTalk_Shown(0x1u, 4) == 0,
          "the frame decides, not the players: everyone stops on a normal frame");

    // 600 frames (10 seconds at 60 frames a second): the copy shows on every other run of COOP_TALK_HOLD frames, half
    // of all frames, 15 times a second, and the picture switches 299 times.
    prev = CoopPictureTalk_Shown(0xF, 0);
    for (frame = 0; frame < 600; frame++) {
        uint32_t shown = CoopPictureTalk_Shown(0xF, frame);
        int wantCopy = ((frame / COOP_TALK_HOLD) & 1u) != 0;

        if (shown != (wantCopy ? 0xFu : 0u)) {
            wrong++;
        }
        if (shown != 0) {
            copies++;
        } else {
            normals++;
        }
        if (frame > 0 && shown != prev) {
            changes++;
        }
        prev = shown;
    }
    Check(wrong == 0, "600 frames: the copy shows on every other run of COOP_TALK_HOLD frames");
    Check(COOP_TALK_HOLD == 2, "each picture stays 2 frames");
    Check(copies == 300 && normals == 300, "600 frames: 300 frames of the copy and 300 of the normal picture");
    Check(copies == 15 * 10 * COOP_TALK_HOLD, "10 seconds at 60 frames a second: the copy shows 15 times a second");
    Check(changes == 299, "600 frames: the picture switches 299 times");
}

int main(void) {
    TestVariant();
    TestMask();
    TestShown();
    if (sFails != 0) {
        printf("FAIL %d of %d checks failed\n", sFails, sChecks);
        return 1;
    }
    printf("PASS %d checks, 0 failed\n", sChecks);
    return 0;
}
