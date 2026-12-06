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
 * collision. Impact sounds come from sound/impact/ (resampled on load by
 * jer_sound_mod_wav_play_ex).
 */

#include "jericho.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Ragdoll state of the player's on-foot ped.
 *   RAGDOLL_NONE - normal animated ped (default)
 *   RAGDOLL_FULL - fully simulated: the mocap pose is replaced by the physics
 *                  body and the player cannot walk or interact (pad input and
 *                  speed are zeroed until it is switched off)
 *   RAGDOLL_SEMI - RESERVED for a later partial ragdoll (physics blended with
 *                  the animation, the player keeps some control). Not
 *                  implemented: ragdoll_set_state(RAGDOLL_SEMI) logs and does
 *                  nothing, and nothing reports it. F8 only toggles
 *                  NONE <-> FULL for now. */
typedef enum RagdollState
{
	RAGDOLL_NONE = 0,
	RAGDOLL_SEMI,
	RAGDOLL_FULL
} RagdollState;

RagdollState ragdoll_get_state(void);

/* request a state. FULL needs the player on foot (otherwise ignored). */
void ragdoll_set_state(RagdollState state);

/* test command from outside ("on", "off", "toggle", "push fwd|back|left|right|up|spin", "bail");
 * returns 1 when understood */
int ragdoll_command(const char* cmd);

/* register the ragdoll hooks; safe to call once from pedhacks_register */
void ragdoll_register(JERICHO_CONTEXT* ctx);

#ifdef __cplusplus
}
#endif

#endif /* PEDHACKS_RAGDOLL_H */
