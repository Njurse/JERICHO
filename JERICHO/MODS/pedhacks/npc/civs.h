#ifndef PEDHACKS_CIVS_H
#define PEDHACKS_CIVS_H

/* pedhacks/npc/civs: ambient civilians as Tanner-skeleton peds (see docs/NPC_CONVERSION.md).
 * They keep the stock AI; the module promotes them (engine: jer_civ_*), recolours them, lets cars hit
 * them (ragdoll bodies 2.., at most `max` simulating), makes them run from gunfire, and retires
 * settled bodies (freeze, fade, remove) so the slot frees up. */

#include "jericho.h"

#ifdef __cplusplus
extern "C" {
#endif

void civs_register(JERICHO_CONTEXT* ctx);

/* a gunshot / explosion at world (x, z): every civilian within `radius` runs away from it.
 * Pass radius <= 0 for the default hearing range. Safe to call from other mods (d2pl). */
void civs_alarm(int x, int z, int radius);

#ifdef __cplusplus
}
#endif

#endif
