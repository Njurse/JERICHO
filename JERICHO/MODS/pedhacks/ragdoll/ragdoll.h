#ifndef PEDHACKS_RAGDOLL_H
#define PEDHACKS_RAGDOLL_H

/* pedhacks/ragdoll - a basic ped ragdoll, kept as its own submodule.
 *
 * Deliberately separate from the pedestrian asset code: this is a physics pose
 * that replaces the stock motion-capture animation, a big departure from the
 * original game. It talks to the engine only through the public hooks
 * (JER_EVENT_PED_MOVE / PED_POSE / PED_SKELETON) and the jer_anim bone API.
 *
 * Scope of this first pass: single player, on-foot player ped, ground-only
 * collision, toggled with F8. No multiplayer sync, no car/world-geometry
 * collision.
 */

#include "jericho.h"

#ifdef __cplusplus
extern "C" {
#endif

/* register the ragdoll hooks; safe to call once from pedhacks_register */
void ragdoll_register(JERICHO_CONTEXT* ctx);

#ifdef __cplusplus
}
#endif

#endif /* PEDHACKS_RAGDOLL_H */
