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

/* 1 while the player's kinematic balance stumble runs (ragdoll state is still NONE then). Layers that write the
 * player's bones (d2pl hold poses, anim clips) should stand down while it is true. */
int ragdoll_stumble_active(void);

/* request a state. FULL needs the player on foot (otherwise ignored). */
void ragdoll_set_state(RagdollState state);

/* test command from outside ("on", "off", "toggle", "push fwd|back|left|right|up|spin", "bail");
 * returns 1 when understood */
int ragdoll_command(const char* cmd);

/* ---- puppets and holding (used by the d2pl physgun) ----------------------
 * Any jer_npc-owned ped (the pose hooks only fire for those) can be ragdolled
 * through the same solver, one body at a time. Positions are the render frame
 * (y down), velocities world units / tick. */
/* the player's own ped goes limp with a launch velocity (world units / tick, render frame,
 * y down); no-op unless it is on foot and idle. For a death, not the debug toggle. */
void ragdoll_player_down(const int vel[3]);
int  ragdoll_puppet_start(void* ped, const int vel[3]);	/* vel may be NULL; 0 = refused */
void ragdoll_puppet_stop(void);
int  ragdoll_puppet_busy(void* ped);			/* ragdolled or starting */
int  ragdoll_puppet_tick(void* ped);			/* each tick for an idle puppet: a car hit ragdolls it */
void* ragdoll_body_ped(void);				/* the ped of the live simulated body, or NULL */
int  ragdoll_joint_count(void);
int  ragdoll_joint_pos(int joint, int out[3]);		/* 0 unless the body is live */
void ragdoll_hold(int joint, const int target[3]);	/* pin a joint for this tick; call every tick */
void ragdoll_release(void);

/* ---- civilians (pedhacks npc/civs.c) -----------------------------------------
 * Up to RD_MAX_BODIES-2 civilian bodies, each its own solver instance; at most ragdoll_npc_set_max of
 * them simulate at once (default 4). A settled body can be frozen (kept posed, not simulated). */
int  ragdoll_npc_tick(void* ped);			/* each tick for a promoted civilian: a car hit ragdolls it; 1 while ragdolled */
int  ragdoll_npc_start(void* ped, const int vel[3]);	/* throw it (vel may be NULL); 0 = refused */
int  ragdoll_npc_state(void* ped);			/* 0 none, 1 starting, 2 simulating, 3 frozen */
int  ragdoll_npc_settled(void* ped);			/* consecutive ticks at rest */
void ragdoll_npc_freeze(void* ped);
void ragdoll_npc_release(void* ped);
void ragdoll_npc_set_max(int n);

/* ---- hit-position impulses ---------------------------------------------------
 * Positions are the render frame (y down). Both act on every live (simulating) body and are a no-op on
 * ones that are not. Tunables are the RD_BULLET_* / RD_BLAST_* constants in ragdoll.c.
 * bullet: pushes the joint nearest `pos` along `dir`, scaled by the weapon's damage; 1 if a body took it. */
int  ragdoll_impulse_at(const int pos[3], const int dir[3], int damage);
/* explosion: pushes bodies away from `centre` with linear falloff out to RD_BLAST_RADIUS; returns bodies hit.
 * Stock/themed explosions already call this through JER_EVENT_EXPLOSION_SPAWN (strength 100). */
int  ragdoll_blast(const int centre[3], int strength);

/* register the ragdoll hooks; safe to call once from pedhacks_register */
void ragdoll_register(JERICHO_CONTEXT* ctx);

#ifdef __cplusplus
}
#endif

#endif /* PEDHACKS_RAGDOLL_H */
