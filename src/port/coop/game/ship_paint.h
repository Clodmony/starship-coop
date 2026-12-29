#ifndef COOP_GAME_SHIP_PAINT_H
#define COOP_GAME_SHIP_PAINT_H

// Display-only recoloring of a co-op player's vehicle (Arwing, Landmaster or Blue Marine) from the ship color scheme.
// The draw code calls CoopShipPaint_Begin before the vehicle is drawn: for a non-Standard scheme it points the Fast3D
// texture override at recolored copies of that vehicle's blue textures. CoopShipPaint_End puts the original textures
// back for everything drawn after the vehicle. Nothing here changes the game state or the state hash; for Standard
// (including offline play) Begin does nothing and the draw stays upstream's.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    COOP_SHIP_PAINT_ARWING = 0,
    COOP_SHIP_PAINT_LANDMASTER,
    COOP_SHIP_PAINT_BLUE_MARINE,
} CoopShipPaintVehicle;

// gfx is the address of the display list pointer being built (&gMasterDisp, a Gfx** passed as void*); player is the
// player slot whose custom RGB (if chosen) applies; scheme is a COOP_SHIP_SCHEME_* and accent a COOP_SHIP_ACCENT_*
// (COOP_SHIP_ACCENT_MATCH follows the primary). Both advance the display list pointer. Begin returns true when
// overrides were registered, and then End must be called after the vehicle draw with the same vehicle.
bool CoopShipPaint_Begin(void* gfx, int32_t player, uint8_t scheme, uint8_t accent, CoopShipPaintVehicle vehicle);
void CoopShipPaint_End(void* gfx, CoopShipPaintVehicle vehicle);

#ifdef __cplusplus
}
#endif

#endif
