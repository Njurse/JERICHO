#ifndef OVERMAP_H
#define OVERMAP_H

#define MAP_SIZE_W	64
#define MAP_SIZE_H	60

extern int gMapXOffset;
extern int gMapYOffset;

extern int map_x_shift;
extern int map_z_shift;

/* JERICHO-HOOK: the sandbox's map-teleport forces the unrotated map so its
 * screen-relative cursor maps 1:1 to world space */
extern int gUseRotatedMap;

/* JERICHO-HOOK: non-zero = the map (overhead or multiplayer) shows the red/blue
 * felony flash whatever the felony. A module sets it while it wants it and
 * clears it after; the engine never writes it. */
extern int gJerMapForceFlash;

/* JERICHO-HOOK: bit N set = car_data[N] draws a cop sight cone on the overhead and
 * multiplayer maps, beside the engine's own cops (CONTROL_TYPE_PURSUER_AI,
 * CONTROL_FLAG_COP). For cops the engine does not drive: a remote player's police
 * car carries CONTROL_TYPE_PLAYER and no cop flag. A module owns the mask and
 * rewrites it every frame it cares; InitOverheadMap clears it each level. Drawing
 * only: no AI, felony or sound reads it. */
extern unsigned gJerMapCopCars;

extern void InitOverheadMap(); // 0x000197BC
extern void ProcessOverlayLump(char *lump_ptr, int lump_size); // 0x00016AE8

extern void DrawTargetBlip(VECTOR *pos, u_char r, u_char g, u_char b, int flags); // 0x00016280
extern void DrawPlayerDot(VECTOR *pos, short rot, u_char r, u_char g, u_char b, int flags); // 0x00016208
extern void DrawTargetArrow(VECTOR *pos, int flags); // 0x00016578

extern void DrawCopIndicators(void);

extern void DrawOverheadMap(); // 0x00016D14
extern void DrawFullscreenMap();

/* JERICHO-HOOK: map scale (world units per px) for the fullscreen map —
 * lets modules convert cursor offsets back to world units */
extern int FullscreenMapScale(void);

/* JERICHO-HOOK: a fullscreen-map screen point (320x256 viewport) -> world X/Z, scroll
 * included. Valid while the map is unrotated (gUseRotatedMap == 0). */
extern void FullscreenMapScreenToWorld(int sx, int sz, int* wx, int* wz);

/* JERICHO-HOOK: forget what the minimap's 16 VRAM tile slots hold, so the next drawn
 * minimap reloads them all. The minimap checks itself every frame (overmap.c,
 * jer_slot_tx); call this after writing over the OVERHEAD texture page yourself. */
extern void JerOverheadMapForget(void);

extern u_int Long2DDistance(VECTOR *pPoint1, VECTOR *pPoint2); // 0x00016C0C

#endif
