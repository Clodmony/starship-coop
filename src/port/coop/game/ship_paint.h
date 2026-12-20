#ifndef COOP_GAME_SHIP_PAINT_H
#define COOP_GAME_SHIP_PAINT_H

// Display-only recoloring of a co-op player's Arwing from the ship color scheme. The draw code calls
// CoopShipPaint_Begin before the Arwing skeleton is drawn: for a non-Standard scheme it points the Fast3D texture
// override at recolored copies of the ship's blue textures. CoopShipPaint_End puts the original textures back for
// everything drawn after the ship. Nothing here changes the game state or the state hash; outside co-op Begin is not
// called and the draw stays upstream's.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// gfx is the address of the display list pointer being built (&gMasterDisp, a Gfx** passed as void*); scheme is a
// COOP_SHIP_SCHEME_*. Both advance the display list pointer. Begin returns true when overrides were registered, and
// then End must be called after the ship draw.
bool CoopShipPaint_Begin(void* gfx, uint8_t scheme);
void CoopShipPaint_End(void* gfx);

#ifdef __cplusplus
}
#endif

#endif
