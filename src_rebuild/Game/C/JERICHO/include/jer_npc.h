#ifndef JER_NPC_H
#define JER_NPC_H

/* jer_npc — the JERICHO pedestrian/NPC scaffolding library.
 *
 * Thin wrappers over the game's ped API so modules can script peds (the
 * future pedestrian-AI / police-bail-out systems) without digging into
 * pedest.c. The implementations live in the GAME (jer_npc.c) because only
 * the game sees the ped types; the core stays header-free and hands back
 * an opaque handle. A spawned NPC is a stock pedestrian: it walks with the
 * game's state machines, so the usual animation/behaviour hooks apply.
 */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct JerNpc
{
	void* ped;	/* LPPEDESTRIAN, opaque */
} JerNpc;

/* spawn a pedestrian at world (x, z) — the ground Y is snapped to the map.
 * Returns NULL on failure (the ped table is full). */
JerNpc* jer_npc_spawn(int x, int z);

/* spawn a pedestrian of a given model type: 0 = Tanner, 1 = the other player
 * model, 3 = civilian. Civilians are recycled by the ambient-pedestrian system
 * once they are far from the camera, so a ped a module wants to keep attached
 * to something (e.g. a crew member mounted on a car) should use 0 or 1. */
JerNpc* jer_npc_spawn_model(int pedModel, int x, int z);

/* freeze a ped where it stands: both state slots become no-ops, so it neither
 * walks, turns nor re-poses, and its current animation frame is held. Use it
 * before driving the transform yourself with jer_npc_set_world. */
void jer_npc_park(JerNpc* n);

/* hold an action pose: type = a PED_ACTION_* value (e.g. PED_ACTION_GETOUTCAR)
 * with the animation frozen at `frame` (0..15; 14 is the last "climbing out"
 * frame). Both the parsed `frame1` animation frame and the raw motion block
 * for `action` are set. Parks the ped as well, so the pose stays put. */
void jer_npc_set_action(JerNpc* n, int action, int frame);

/* place the ped outright: world x/z, raw engine Y (`position.vy`; the engine
 * is Y-DOWN, so ground level is -MapHeight and the ped origin sits 130 units
 * above it) and the whole-body yaw (0..4095). A parked ped holds this exactly,
 * so a module can hang it out of a car window from the car's transform. */
void jer_npc_set_world(JerNpc* n, int x, int y, int z, int yaw);

/* as jer_npc_set_world, but sets the FULL body orientation: the engine builds
 * a ped's root matrix with RotMatrixYXZ(dir) over all three of dir.vx/vy/vz,
 * so pitch and roll are settable too. Pass the parent's body rotation (a car's
 * body tilt, say) so a carried ped banks with it instead of staying upright.
 * yaw here is the same value jer_npc_set_world takes; pitch/roll are 0 when
 * upright. */
void jer_npc_set_orient(JerNpc* n, int pitch, int yaw, int roll);

/* remove the ped from the world (safe on NULL / already-despawned) */
void jer_npc_despawn(JerNpc* n);

/* face a heading (0..4095) without moving */
void jer_npc_face(JerNpc* n, int heading);

/* set the movement speed (positive = forward, negative = backpedal; the
 * ped must already be in a run/walk state) */
void jer_npc_set_speed(JerNpc* n, int speed);

/* play the ped's walk/run frames backwards (PEDESTRIAN flag 4, the stock
 * walk-back and car-door reverse bit). The engine also sets this bit itself
 * for a car door, so a caller that sets it must clear only what it set. */
void jer_npc_set_reverse_anim(JerNpc* n, int on);

/* the nearest non-player ped to world (x, y, z) -- y in the RENDER frame (down
 * is positive, as camera and skeleton positions are) -- within `radius` on the
 * ground plane and 2*radius vertically, or NULL. For hit tests. A module-owned
 * player-model ped (a JMPPed stand-in, a test ped) counts; the players do not. */
JerNpc* jer_npc_nearest(int x, int y, int z, int radius);

/* walk toward a world point at the given speed (turns + runs; the module
 * should poll or re-issue each frame while chasing) */
void jer_npc_move_to(JerNpc* n, int x, int z, int speed);

/* halt the ped (speed 0 + idle state) */
void jer_npc_stop(JerNpc* n);
/* Mirror a player's gait: heading, speed (<0 = backing up), and the matching
 * idle/walk/run clip. Call jer_npc_tick after it. */
void jer_npc_set_gait(JerNpc* n, int heading, int speed);

/* advance an owned ped one frame: move it at its current speed along its heading
 * AND advance its walk animation. The ambient pedestrian system only drives
 * CIVILIAN peds (ControlPedestrians), and the player-ped loop only drives the
 * LOCAL player's own ped -- so a ped a module spawned with jer_npc_spawn_model
 * (a NON-civilian model such as 0 = Tanner) is driven by NEITHER and would stand
 * still / glide instead of walking. A module driving such a ped must call this
 * once per frame after setting the intent (jer_npc_move_to, or jer_npc_stop +
 * jer_npc_face). A PARKED ped (jer_npc_park / jer_npc_set_action) is left alone. */
void jer_npc_tick(JerNpc* n);

/* query: the ped's current speed (for decision making) */
int jer_npc_speed(const JerNpc* n);

/* query: the ped's position in the engine/RENDER frame (y down, as the
 * PED_SKELETON joints and camera use; the ped origin sits ~130 above the
 * ground). Returns 0 on NULL. */
int jer_npc_get_pos(const JerNpc* n, int out[3]);

/* ---- health ---------------------------------------------------------------
 * Every jer NPC carries a health value so modules can track damage: a ped
 * spawned through this API starts at JER_NPC_HEALTH_DEFAULT / DEFAULT, and any
 * other ped (an ambient civilian, the player's own ped) is tracked lazily from
 * its first write and reads as full until then. Values are kept in a small
 * table keyed by the ped pointer; an entry whose (non-player) ped has left the
 * engine's live list is dropped, so a recycled slot starts full again. The
 * engine itself never reads these -- killing / knocking down is the module's
 * call. `ped` is a JerNpc* or the raw ped pointer a hook handed you. */
#define JER_NPC_HEALTH_DEFAULT	100
int  jer_npc_health(const void* ped);			/* 0 for NULL */
int  jer_npc_health_max(const void* ped);		/* 0 for NULL */
void jer_npc_set_health(void* ped, int health, int max);	/* max <= 0 keeps the current max */
int  jer_npc_damage(void* ped, int amount);		/* returns the health left (>= 0) */
void jer_npc_health_forget(const void* ped);	/* back to "untracked, full" */
void jer_npc_health_reset_all(void);

/* STUB for the future police AI: have the ped's driver (if any) bail out
 * of its car onto the street. Returns 0 when unimplemented/not possible. */
int jer_npc_leave_car(JerNpc* n);

/* ---- engine-side (not for modules) ------------------------------------
 * Ownership: the JERICHO ped hooks that let a module pose a ped
 * (JER_EVENT_PED_POSE / JER_EVENT_PED_SKELETON) fire only for peds a MODULE
 * owns, so the engine never pays for ambient pedestrians and a random civ can
 * never be posed. Ownership is granted by spawning through this API
 * (jer_npc_spawn / jer_npc_spawn_model) and released by jer_npc_despawn.
 *
 * The engine (motion_c.c) calls jer_npc_owned() at the hook sites. It also
 * verifies the ped is still live, so a ped the engine destroyed behind our
 * back reports 0 rather than posing whatever slot got recycled. */
int jer_npc_owned(const void* ped);

/* ---- skeleton civilians ------------------------------------------------------
 * An ambient civilian is drawn as a flat sprite figure with no skeleton, so the pose hooks, the
 * layered animation and the ragdoll cannot touch it. jer_civ_promote gives one the Tanner body (a
 * skeleton draw in DrawAllPedestrians, the walk/run clips remapped onto it) and reports it as
 * jer_npc_owned, so every hook fires for it. The stock AI keeps driving the ped (type stays CIVILIAN):
 * it walks, runs and is pinged out as before. DestroyPedestrian clears the flag.
 *
 *   jer_civ_can_promote   a plain walking/running/dodging civilian that is not a small (0x8000) ped
 *   jer_civ_promote       1 = it now draws as a skeleton ped
 *   jer_civ_demote        back to a sprite
 *   jer_civ_skeletal      query
 *
 * gJerCivSkeletonOn is the master switch the module sets: off, nothing draws as a skeleton.
 * gJerCivDodgeVeto(ped, car): return 1 to stop the stock "leap away from the car" for that skeleton
 * civilian (the module then lets the car hit it). gJerCivDestroyCb(ped): called when the engine
 * destroys a skeleton civilian, before its flag is cleared. */
extern int gJerCivSkeletonOn;
extern int (*gJerCivDodgeVeto)(void* ped, void* car);
extern void (*gJerCivDestroyCb)(void* ped);
int  jer_civ_can_promote(const void* ped);
int  jer_civ_promote(void* ped);
void jer_civ_demote(void* ped);
int  jer_civ_skeletal(const void* ped);

/* fade (0 = gone .. 8 = fully drawn, the default): a dithered draw, so a civilian can dissolve away.
 * Reset when the ped is promoted or destroyed. */
void jer_civ_set_fade(void* ped, int level);
int  jer_civ_fade(const void* ped);

/* make a walking or running civilian (skeleton or not) run away from a world point, using the stock
 * run state. Returns 1 when it took (sitting, ragdolled and dodging peds are left alone). */
int  jer_civ_flee(void* ped, int fromX, int fromZ);

/* remove a civilian from the world now (DestroyPedestrian) */
void jer_civ_remove(void* ped);

/* ---- engine-side (not for modules) ---- */
void jer_civ_destroyed(void* ped);
void jer_civ_reset_all(void);
int  jer_civ_dodge_vetoed(void* ped, void* car);


/* ---- world FX ------------------------------------------------------------
 * jer_fx_impact: a rudimentary bullet impact at (x, y, z) in the RENDER frame
 * (y down, the frame car positions and the PED_SKELETON joints use): the
 * car-collision sparks (+ debris for a world hit) and a small black smoke puff
 * as the dark impact mark. (vx, vz) is the spark/debris push, car-velocity
 * scale (tens). Particles come from the engine's shared smoke/debris pools,
 * so a burst may be partly dropped when they are full. */
#define JER_FX_IMPACT_WORLD	0
#define JER_FX_IMPACT_PED	1
void jer_fx_impact(int x, int y, int z, int vx, int vz, int kind);

/* jer_fx_explosion: the engine's own bang (the fireball hemisphere + its
 * sound, the one a bomb or a mission explosion makes) at (x, y, z) in the
 * RENDER frame. big 0 = small bang, 1 = big bang. The stock bang also pushes
 * and damages cars in its box. */
void jer_fx_explosion(int x, int y, int z, int big);

/* jer_fx_smoke: one puff from the engine's smoke pool. kind 0 white, 1 black,
 * 2 grey, 3 fire; start/end are the puff's width at birth and death (a car's
 * exhaust is ~10..40, a burning wreck 100..700). */
void jer_fx_smoke(int x, int y, int z, int start, int end, int kind);

#ifdef __cplusplus
}
#endif

#endif /* JER_NPC_H */
