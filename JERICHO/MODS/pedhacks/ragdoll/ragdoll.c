/* ragdoll.c - basic Verlet ragdoll for the on-foot player ped.
 *
 * How it works
 * ------------
 * One Verlet point per skeleton joint (the 22 drawn bones), in world space.
 * Constraints, solved by simple relaxation each tick:
 *   - fixed bone length to the previous joint in the draw route
 *   - a rigid torso/pelvis cluster (every pair of pelvis/spine/shoulder/hip
 *     points keeps its captured distance)
 *   - joint limits: cone limits (hips, shoulders, neck, hands, feet), and
 *     hinge limits for knees and elbows (min bend angle + only bend the
 *     anatomical way)
 *   - ground plane from MapHeight() with friction
 *
 * The solved points are turned back into bone ORIENTATIONS (one 3x3 per bone,
 * shortest-arc swing from the body frame) and handed to the engine through
 * jer_anim_set_bone_matrix(), so the stock mesh transform is reused as-is. The
 * pelvis position is fed back through JER_EVENT_PED_SKELETON phase 0.
 *
 * World space is the engine's: x/z horizontal, y DOWN (up is negative), the
 * same frame as ped->position and vJPos + playerPos.
 *
 * Toggle: F8 while on foot. ON captures the current animated pose and gives it
 * a small shove; OFF resumes the normal animation (frame 0).
 */

#include "jericho.h"
#include "jer_events.h"
#include "jer_anim.h"
#include "jer_sound.h"
#include "jer_texture.h"
#include "jer_pause_menu.h"
#include "jer_config.h"

#include "driver2.h"
#include "players.h"
#include "main.h"
#include "pad.h"
#include "cars.h"
#include "dr2math.h"
#include "dr2roads.h"	/* MapHeight, sdGetCell */
#include "objcoll.h"	/* CellScanBoxes */
#include "pedest.h"
#include "camera.h"
#include "handling.h"
#include "pause.h"	/* pauseflag */

#include "ragdoll.h"
#include "../anim/anim.h"
#include "../dualstick/dualstick.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef PSX
#include <SDL.h>
#endif

/* ------------------------------------------------------------------ */
/* Tunables (world units: the engine's, ~1 unit = 1 cm)                */
/* ------------------------------------------------------------------ */

#define RD_TOGGLE_KEY		SDL_SCANCODE_F8
#define RD_OVERLAY_KEY		SDL_SCANCODE_F10	/* bone overlay (F9 is AntFarm's) */
#define RD_TOGGLE_PAD		MPAD_R3		/* controller: right stick click (debug only; off the combat buttons: R1/R2/L1/L2 are d2pl's) */
#define RD_MOMENTUM_MAX		25.0f	/* clamp on the carried-over speed, units / tick */
#define RD_GRAVITY		1.1f	/* units / tick^2, +y is down. ~1 unit = 1 cm, game logic
					 * ticks at 30 Hz: 980 cm/s^2 / 900 = 1.09 per tick^2 */
#define RD_DAMPING		0.998f	/* velocity kept per tick */
#define RD_ITERATIONS		12
#define RD_GROUND_FRICTION	0.44f	/* tangential speed kept per grounded tick (low speed) */
#define RD_SLIDE_DECEL		1.6f	/* a fast slide loses at most this much speed per grounded tick (units/tick) */
#define RD_BAIL_CLAMP		400.0f	/* max joint speed after a bail-out (a car can be going much faster than a hit) */
#define RD_BAIL_KICK		0.10f	/* outward kick through the door, fraction of the car speed */
#define RD_BAIL_SIDE		0.14f	/* extra push perpendicular to the car's heading, away from it: fraction of the car speed */
#define RD_BAIL_SIDE_MAX	9.0f	/* ... capped, units/tick */
#define RD_BAIL_CAR_REACT	0.04f	/* the car gets this fraction of the ped's side impulse back (ped mass / car mass, roughly) */
#define RD_BAIL_TUMBLE		0.004f	/* forward pitch rate (rad/tick) per unit of car speed, capped */
#define RD_LIMB_THICKNESS	6.0f	/* non-foot joints rest this far above the plane */
#define RD_BIAS_CLAMP		30.0f	/* max trusted lowest-joint-to-ground offset */
#define RD_SHOVE_FWD		0.8f	/* initial upper-body shove, units / tick */
#define RD_SHOVE_SIDE		0.2f
#define RD_MOVE_TIMEOUT		120	/* ticks with no move/input/draw at all = ped is gone */

/* car collision: oriented boxes from the engine's own car data */
#define RD_CAR_NEAR		700.0f	/* only cars this close (x/z) to the pelvis are tested */
#define RD_CAR_MAX		6	/* at most this many cars per tick */
#define RD_CAR_FRICTION		0.08f	/* tangential speed lost per tick against a car surface while pressed into it (was 0.37: bodies rode the car) */
#define RD_CAR_REST_KEEP	0.985f	/* relative sliding speed kept per tick while resting on / leaving a car surface (was 0.88): a ped slides off a roof or bonnet */
#define RD_CAR_MARGIN		0.01f	/* extra collision skin on every car collider (mesh and box hull), as a fraction of its largest half extent (1%): stops limbs clipping into the paint */
#define RD_CAR_TRANSFER		1.0f	/* share of the car's velocity given to a hit joint */
/* car hits (idle ped struck by a moving car) and getting up afterwards */
#define RD_HIT_MIN_SPEED	3.0f	/* car units / tick to count as a hit (~3 km/h: a parked or crawling car is not one) */
#define RD_HIT_MIN_CLOSING	1.5f	/* units/tick the car must close on the ped along the contact normal (a graze closes slowly) */
#define RD_HIT_RADIUS		18.0f	/* body sphere radius used for the hit test */
#define RD_CAR_IMPACT_GAIN	1.6f	/* x car speed: a car (~1500 kg) hitting an 80 kg body, e ~0.3, plus the push that follows */	/* ped speed / car speed (80 kg vs ~1500 kg, mostly inelastic) */
#define RD_HIT_UP		0.35f	/* extra upward speed as a share of the car speed */
#define RD_SETTLE_SPEED		1.2f	/* every joint slower than this (units / tick) counts as settled */
#define RD_SETTLE_TICKS		70	/* ~1.3 s settled, then get up */
#define RD_GETUP_MIN_TICKS	75	/* never get up sooner than this after going down */
#define RD_HIT_COOLDOWN		45	/* ticks after getting up before another hit counts */
#define RD_VEL_CLAMP		60.0f	/* max joint speed after a hit, units / tick */

/* car hull (local fractions of the engine's colBox half extents) */
#define RD_HULL_BELT		0.1f	/* where the cabin starts, as a fraction of half height above centre */
#define RD_HULL_CABIN_W		0.88f	/* cabin half width / body half width */
#define RD_HULL_CABIN_BASE	0.55f	/* cabin footprint half length / body half length */
#define RD_HULL_CABIN_ROOF	0.25f	/* roof half length / body half length (hood + windscreen slope) */

/* restitution: a small bounce on ground and car surfaces, only above a speed */
#define RD_BOUNCE		0.25f
#define RD_BOUNCE_MIN		3.0f	/* units / tick of impact speed below which there is no bounce */

/* joint limits (cosine of the max angle from the cone axis) */
#define RD_HIP_COS		0.42f	/* thigh within ~65 deg of the forward-tilted down axis */
#define RD_SHOULDER_COS		-0.34f	/* upper arm within ~110 deg of down-and-out */
#define RD_KNEE_COS		-0.766f	/* shin at most 140 deg from the thigh line (min bend 40) */
#define RD_ELBOW_COS		-0.819f	/* forearm at most 145 deg from the upper arm */
#define RD_NECK_COS		0.77f	/* head within ~40 deg of the spine line */
#define RD_HAND_COS		0.5f
#define RD_FOOT_COS		0.5f

/* angular damping: fraction of a joint's velocity relative to its parent lost
 * per tick (distal joints a little more, so limbs do not windmill) */
#define RD_ANG_DAMP		0.03f
#define RD_ANG_DAMP_DISTAL	0.05f

/* Segment masses, % of body mass (Dempster / Winter), spread over the joint points
 * each segment connects (a segment's mass splits half and half onto its two ends):
 *   trunk 50 (pelvis + torso, 4 points)   head 5 + neck 3
 *   upper arm 2.8, forearm 1.6, hand 0.6 (each side)
 *   thigh 10, shank 4.6, foot 1.4 (each side)
 * The impulse and momentum-transfer code uses these directly; the constraint solver
 * uses their square root (RD_MASS_MIN floors it) so a 40:1 ratio cannot blow it up. */
#define RD_MASS_TRUNK_PCT	12.5f	/* each of root, lower back, upper back, hips */
#define RD_MASS_HEAD_PCT	5.0f
#define RD_MASS_NECK_PCT	3.0f
#define RD_MASS_SHOULDER_PCT	1.4f	/* half the upper arm */
#define RD_MASS_ELBOW_PCT	2.2f	/* half upper arm + half forearm */
#define RD_MASS_HAND_PCT	1.1f	/* half forearm + half hand */
#define RD_MASS_FINGERS_PCT	0.3f	/* half hand */
#define RD_MASS_HIPJOINT_PCT	5.0f	/* half thigh */
#define RD_MASS_KNEE_PCT	7.3f	/* half thigh + half shank */
#define RD_MASS_FOOT_PCT	3.0f	/* half shank + half foot */
#define RD_MASS_TOE_PCT		0.7f	/* half foot */
#define RD_MASS_MIN		0.6f	/* floor of the solver weight */

/* muscle tone: a weak pull of knees and elbows toward a relaxed, slightly
 * flexed pose that fades out after switching on (and part-way back after a
 * big impact), so the body does not collapse like cloth at once */
#define RD_TONE_TICKS		45	/* about 1.5 s */
#define RD_TONE_STRENGTH	0.06f	/* fraction of the error corrected per iteration */
#define RD_TONE_KNEE_DEG	160	/* relaxed interior angle at the knee */
#define RD_TONE_ELBOW_DEG	150	/* ... and at the elbow */

/* impact sounds: speeds are the joint's downward speed (units / tick) on the
 * tick it first reaches the ground */
#define RD_SND_MOD_ID		"pedhacks"
#define RD_SND_DIR		"ragdoll/sound/impact/"
#define RD_SND_RATE		JER_D2_SFX_RATE	/* match Driver 2 PSX SFX rate (11025 Hz) + VAG cache */
#define RD_SND_SOFT_MIN		2.5f
#define RD_SND_HARD_MIN		8.0f
#define RD_SND_EXTREME_MIN	14.0f
#define RD_SND_COOLDOWN		8	/* ticks between impact sounds */
#define RD_CAR_SND_MIN		4.0f	/* closing speed against a car that makes a car-impact sound */
#define RD_CAR_SND_HARD		12.0f
#define RD_CAR_SND_EXTREME	24.0f
#define RD_CAR_SND_COOLDOWN	10	/* ticks between car-impact sounds (its own cooldown) */
#define RD_SND_LIMB_SCALE	0.75f	/* limbs count a little quieter than the trunk */

#define RD_NB			23
#define RD_NJ			22	/* drawn joints: 0..21 (22 is not drawn) */

enum
{
	J_ROOT = 0, J_LOWERBACK, J_JOINT_1, J_NECK, J_HEAD,
	J_LSHOULDER, J_LELBOW, J_LHAND, J_LFINGERS,
	J_RSHOULDER, J_RELBOW, J_RHAND, J_RFINGERS,
	J_HIPS, J_LHIP, J_LKNEE, J_LFOOT, J_LTOE,
	J_RHIP, J_RKNEE, J_RFOOT, J_RTOE
};

/* previous joint in the draw route (== what newShowTanner adds the offset to) */
static const int kPrev[RD_NB] =
{
	-1, 0, 1, 2, 3, 2, 5, 6, 7, 2, 9, 10, 11, 1, 13, 14, 15, 16, 13, 18, 19, 20, -1
};

/* the rigid torso/pelvis cluster */
static const int kCluster[] =
{
	J_ROOT, J_LOWERBACK, J_JOINT_1, J_NECK, J_LSHOULDER, J_RSHOULDER, J_HIPS, J_LHIP, J_RHIP
};
#define RD_NCLUSTER ((int)(sizeof(kCluster) / sizeof(kCluster[0])))

/* ------------------------------------------------------------------ */
/* Tiny vector / matrix helpers                                        */
/* ------------------------------------------------------------------ */

typedef struct V3 { float x, y, z; } V3;
typedef struct M3 { float m[3][3]; } M3;	/* m[row][col], v' = M v */

static V3 v3(float x, float y, float z) { V3 r; r.x = x; r.y = y; r.z = z; return r; }
static V3 vadd(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static V3 vsub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static V3 vmul(V3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static float vdot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 vcross(V3 a, V3 b)
{
	return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static float vlen(V3 a) { return sqrtf(vdot(a, a)); }
static V3 vnorm(V3 a, V3 fallback)
{
	float l = vlen(a);

	if (l < 1e-5f)
		return fallback;

	return vmul(a, 1.0f / l);
}

static M3 m3_identity(void)
{
	M3 r;
	int i, j;

	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
			r.m[i][j] = (i == j) ? 1.0f : 0.0f;

	return r;
}

static M3 m3_mul(const M3* a, const M3* b)
{
	M3 r;
	int i, j, k;

	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
		{
			float s = 0.0f;

			for (k = 0; k < 3; k++)
				s += a->m[i][k] * b->m[k][j];

			r.m[i][j] = s;
		}

	return r;
}

static M3 m3_transpose(const M3* a)
{
	M3 r;
	int i, j;

	for (i = 0; i < 3; i++)
		for (j = 0; j < 3; j++)
			r.m[i][j] = a->m[j][i];

	return r;
}

static V3 m3_apply(const M3* a, V3 v)
{
	return v3(
		a->m[0][0] * v.x + a->m[0][1] * v.y + a->m[0][2] * v.z,
		a->m[1][0] * v.x + a->m[1][1] * v.y + a->m[1][2] * v.z,
		a->m[2][0] * v.x + a->m[2][1] * v.y + a->m[2][2] * v.z);
}

/* rotation matrix whose columns are the given axes */
static M3 m3_from_columns(V3 c0, V3 c1, V3 c2)
{
	M3 r;

	r.m[0][0] = c0.x; r.m[1][0] = c0.y; r.m[2][0] = c0.z;
	r.m[0][1] = c1.x; r.m[1][1] = c1.y; r.m[2][1] = c1.z;
	r.m[0][2] = c2.x; r.m[1][2] = c2.y; r.m[2][2] = c2.z;
	return r;
}

/* any unit vector perpendicular to a (a is unit) */
static V3 perp_to(V3 a)
{
	V3 t = (fabsf(a.x) < 0.8f) ? v3(1, 0, 0) : v3(0, 1, 0);

	return vnorm(vcross(a, t), v3(0, 0, 1));
}

/* shortest-arc rotation taking direction a to direction b */
static M3 m3_arc(V3 a, V3 b)
{
	V3 k = vcross(a, b);
	float s = vlen(k);
	float c = vdot(a, b);
	M3 r;
	int i, j;

	if (s < 1e-5f)
	{
		if (c > 0.0f)
			return m3_identity();

		k = perp_to(a);	/* 180 degrees about any perpendicular axis */
		s = 0.0f;
		c = -1.0f;
	}
	else
		k = vmul(k, 1.0f / s);

	/* Rodrigues: R = c I + s [k]x + (1 - c) k k^T */
	r.m[0][0] = c;		r.m[0][1] = -s * k.z;	r.m[0][2] = s * k.y;
	r.m[1][0] = s * k.z;	r.m[1][1] = c;		r.m[1][2] = -s * k.x;
	r.m[2][0] = -s * k.y;	r.m[2][1] = s * k.x;	r.m[2][2] = c;

	{
		float kk[3] = { k.x, k.y, k.z };

		for (i = 0; i < 3; i++)
			for (j = 0; j < 3; j++)
				r.m[i][j] += (1.0f - c) * kk[i] * kk[j];
	}

	return r;
}

/* ------------------------------------------------------------------ */
/* State                                                               */
/* ------------------------------------------------------------------ */

enum
{
	RD_IDLE = 0,
	RD_WANT_OFFSETS,	/* toggled on: read the rest offsets in the next pose pass */
	RD_WANT_CAPTURE,	/* offsets read: capture the animated pose in the skeleton pass */
	RD_ACTIVE
};

static int sKeyDown;
/* One simulated body. The solver was written for exactly one (the player's, or one puppet), so everything
 * that belongs to a body lives here and the old names are macros onto the CURRENT body (sB): the whole
 * simulation keeps reading `sP[i]`, `sState`, ... and is correct for whichever body is selected. Every
 * entry point (hooks, API) selects first: body 0 is the player, 1 the legacy puppet (physgun, d2pl test
 * ped), 2.. the civilians (npc API). Settings, player input state and scratch caches stay global. */
#define RD_MAX_BODIES	9
#define RD_NPC_FIRST	2

typedef struct RdBody
{
	int b_sState;
	void* b_sPed;
	void* b_sMovePed;
	void* b_sPuppet;
	int b_sHoldJoint;
	int b_sHoldFrame;
	V3 b_sHoldTarget;
	int b_sLastMoveFrame;
	int b_sLastStepFrame;
	V3 b_sOvPose[RD_NB];
	int b_sOvFrame;
	V3 b_sTravel;
	V3 b_sPedPrev;
	int b_sPedPrevFrame;
	int b_sHitJoint;
	V3 b_sPendPush;
	float b_sPendSpin;
	int b_sPendOn;
	int b_sBailGraceUntil;
	int b_sBailTrackUntil;
	int b_sBailTrackCar;
	float b_sBailTrackPrev[3];
	int b_sBailTrackPrevFrame;
	int b_sBailCarId;
	int b_sBailCarUntil;
	int b_sBailPending;
	V3 b_sBailV;
	V3 b_sBailCar;
	V3 b_sBailOut;
	int b_sBailFrame;
	float b_sBailCarY;
	float b_sBailYaw;
	float b_sBailHalfW;
	int b_sHitPending;
	V3 b_sHitVel;
	int b_sHitTriggered;
	int b_sSettle;
	int b_sDownFrame;
	int b_sCooldownUntil;
	M3 b_sFcap;
	M3 b_sAcap[RD_NB];
	V3 b_sDcap[RD_NB];
	V3 b_sCapP[RD_NB];
	int b_sHaveA;
	int b_sPubLogs;
	V3 b_sFwdRestW;
	int b_sToneAge;
	V3 b_sAnimCur[RD_NB];
	int b_sAnimCurFrame;
	int b_sStartSpeed;
	int b_sStartDir;
	int b_sTouchPrev[RD_NB];
	int b_sSndNextFrame;
	int b_sCarSndNext;
	unsigned int b_sSndRng;
	V3 b_sP[RD_NB];
	V3 b_sQ[RD_NB];
	V3 b_sOff[RD_NB];
	float b_sLen[RD_NB];
	M3 b_sRdir;
	M3 b_sFrestWorld;
	V3 b_sFwdLocal;
	V3 b_sFwdC;
	float b_sBias;
	float b_sClusterD[RD_NCLUSTER][RD_NCLUSTER];
	float b_sInvMass[RD_NB];
	int b_sThrownUntil;
	int b_sFallPending;
	float b_sFallV;
	int b_sFrozen;
	int b_sNpc;
} RdBody;

static RdBody sBodies[RD_MAX_BODIES];
static RdBody* sB = &sBodies[0];

#define sState (sB->b_sState)
#define sPed (sB->b_sPed)
#define sMovePed (sB->b_sMovePed)
#define sPuppet (sB->b_sPuppet)
#define sHoldJoint (sB->b_sHoldJoint)
#define sHoldFrame (sB->b_sHoldFrame)
#define sHoldTarget (sB->b_sHoldTarget)
#define sLastMoveFrame (sB->b_sLastMoveFrame)
#define sLastStepFrame (sB->b_sLastStepFrame)
#define sOvPose (sB->b_sOvPose)
#define sOvFrame (sB->b_sOvFrame)
#define sTravel (sB->b_sTravel)
#define sPedPrev (sB->b_sPedPrev)
#define sPedPrevFrame (sB->b_sPedPrevFrame)
#define sHitJoint (sB->b_sHitJoint)
#define sPendPush (sB->b_sPendPush)
#define sPendSpin (sB->b_sPendSpin)
#define sPendOn (sB->b_sPendOn)
#define sBailGraceUntil (sB->b_sBailGraceUntil)
#define sBailTrackUntil (sB->b_sBailTrackUntil)
#define sBailTrackCar (sB->b_sBailTrackCar)
#define sBailTrackPrev (sB->b_sBailTrackPrev)
#define sBailTrackPrevFrame (sB->b_sBailTrackPrevFrame)
#define sBailCarId (sB->b_sBailCarId)
#define sBailCarUntil (sB->b_sBailCarUntil)
#define sBailPending (sB->b_sBailPending)
#define sBailV (sB->b_sBailV)
#define sBailCar (sB->b_sBailCar)
#define sBailOut (sB->b_sBailOut)
#define sBailFrame (sB->b_sBailFrame)
#define sBailCarY (sB->b_sBailCarY)
#define sBailYaw (sB->b_sBailYaw)
#define sBailHalfW (sB->b_sBailHalfW)
#define sHitPending (sB->b_sHitPending)
#define sHitVel (sB->b_sHitVel)
#define sHitTriggered (sB->b_sHitTriggered)
#define sSettle (sB->b_sSettle)
#define sDownFrame (sB->b_sDownFrame)
#define sCooldownUntil (sB->b_sCooldownUntil)
#define sFcap (sB->b_sFcap)
#define sAcap (sB->b_sAcap)
#define sDcap (sB->b_sDcap)
#define sCapP (sB->b_sCapP)
#define sHaveA (sB->b_sHaveA)
#define sPubLogs (sB->b_sPubLogs)
#define sFwdRestW (sB->b_sFwdRestW)
#define sToneAge (sB->b_sToneAge)
#define sAnimCur (sB->b_sAnimCur)
#define sAnimCurFrame (sB->b_sAnimCurFrame)
#define sStartSpeed (sB->b_sStartSpeed)
#define sStartDir (sB->b_sStartDir)
#define sTouchPrev (sB->b_sTouchPrev)
#define sSndNextFrame (sB->b_sSndNextFrame)
#define sCarSndNext (sB->b_sCarSndNext)
#define sSndRng (sB->b_sSndRng)
#define sP (sB->b_sP)
#define sQ (sB->b_sQ)
#define sOff (sB->b_sOff)
#define sLen (sB->b_sLen)
#define sRdir (sB->b_sRdir)
#define sFrestWorld (sB->b_sFrestWorld)
#define sFwdLocal (sB->b_sFwdLocal)
#define sFwdC (sB->b_sFwdC)
#define sBias (sB->b_sBias)
#define sClusterD (sB->b_sClusterD)
#define sInvMass (sB->b_sInvMass)
#define sThrownUntil (sB->b_sThrownUntil)
#define sFallPending (sB->b_sFallPending)
#define sFallV (sB->b_sFallV)
#define sFrozen (sB->b_sFrozen)
#define sNpc (sB->b_sNpc)

/* a body at rest: every field zero except the ones whose idle value is not */
static void BodyReset(RdBody* b)
{
	memset(b, 0, sizeof(*b));
	b->b_sHoldJoint = -1;
	b->b_sHoldFrame = -1000;
	b->b_sLastStepFrame = -1;
	b->b_sOvFrame = -1000;
	b->b_sPedPrevFrame = -1000;
	b->b_sHitJoint = -1;
	b->b_sBailTrackCar = -1;
	b->b_sBailTrackPrevFrame = -1000;
	b->b_sBailCarId = -1;
	b->b_sAnimCurFrame = -1000;
	b->b_sFwdRestW.x = 0; b->b_sFwdRestW.y = 0; b->b_sFwdRestW.z = 1;
	b->b_sFwdLocal.x = 0; b->b_sFwdLocal.y = 0; b->b_sFwdLocal.z = -1;
	b->b_sSndRng = 12345u;
}

static void BodiesInit(void)
{
	int i;

	for (i = 0; i < RD_MAX_BODIES; i++)
		BodyReset(&sBodies[i]);

	sB = &sBodies[0];
}

/* the body a ped's draw belongs to: a live body 1.. that owns it, else the player's */
static void SelectBodyForPed(void* ped)
{
	int i;

	for (i = 1; i < RD_MAX_BODIES; i++)
	{
		if (sBodies[i].b_sState != RD_IDLE && sBodies[i].b_sPed == ped)
		{
			sB = &sBodies[i];
			return;
		}
	}

	sB = &sBodies[0];
}

/* runtime settings (pause menu, saved in the JERICHO config under "pedhacks") */
static int sSetEnabled = 1;
static int sSetGravityPct = 100;	/* percent of RD_GRAVITY */
static int sSetBouncePct = 30;		/* restitution, percent (RD_BOUNCE) */
static int sSetTone = 1;
static int sSetCars = 1;
static int sSetSounds = 1;
static int sSetRough = 100;	/* surface roughness, percent */
static int sSetWorld = 1;	/* walls / scenery collision */
static int sSetMeshHull = 1;	/* car collider from the car's own triangles instead of the box hulls */
static int sSetCoast = 1;	/* the car you bailed out of keeps rolling */
static int sSetOverlay = 0;	/* debug: draw the player ped's bones */
static int sOvKeyDown;
static int sSetCarForce = 100;	/* car impact force, percent of RD_CAR_IMPACT_GAIN */
static int sSetBail = 0;	/* leave a moving car by being thrown out of it */
static int sSetPush = 10;	/* test push strength, units / tick */
static int sSetDebugManual = 0;	/* F8 / pad R1 / numpad / companion / menu launch may START a ragdoll (debug only) */
static int sSetFall = 1;	/* a big fall ragdolls the player */
static int sSetJump = 1;	/* on-foot jump (L1 / Left Shift) */
static int sSetJumpPct = 100;	/* jump height, percent */
static int sSetCarHit = 1;	/* a car that hits the on-foot player ragdolls them */
static int sSetAutoGetUp = 1;	/* after a car hit: get up once settled */
static const char* sCause;	/* who is starting the ragdoll (logged on every start) */
static int sPushHeld;	/* ticks a numpad push key has been held while idle */
static int sPushKeyDown[6];
static int sPadPushPrev;
static int sSetTrafficIgnore = 0;	/* civilian traffic does not brake for the on-foot player */
static int sSetVolume = 100;		/* impact sound volume, percent */
static int sPadDown;
static unsigned int sPadPrevWord;
static int sPadUpTicks;	/* consecutive ticks R1 has been up */
static int sPadFrame = -1000;
static int sToggleLogs;


/* ------------------------------------------------------------------ */
/* Body frame                                                          */
/* ------------------------------------------------------------------ */

/* orthonormal frame from hip axis + spine: columns x (hip axis), y, z */
static M3 BodyFrame(const V3* p)
{
	V3 ex = vnorm(vsub(p[J_RHIP], p[J_LHIP]), v3(1, 0, 0));
	V3 u = vsub(p[J_NECK], p[J_HIPS]);
	V3 ez = vnorm(vcross(ex, u), v3(0, 0, 1));
	V3 ey = vcross(ez, ex);

	return m3_from_columns(ex, ey, ez);
}

/* ------------------------------------------------------------------ */
/* Constraints                                                         */
/* ------------------------------------------------------------------ */


static float JointMassPct(int i)
{
	switch (i)
	{
	case J_ROOT: case J_LOWERBACK: case J_JOINT_1: case J_HIPS: return RD_MASS_TRUNK_PCT;
	case J_HEAD: return RD_MASS_HEAD_PCT;
	case J_NECK: return RD_MASS_NECK_PCT;
	case J_LSHOULDER: case J_RSHOULDER: return RD_MASS_SHOULDER_PCT;
	case J_LELBOW: case J_RELBOW: return RD_MASS_ELBOW_PCT;
	case J_LHAND: case J_RHAND: return RD_MASS_HAND_PCT;
	case J_LFINGERS: case J_RFINGERS: return RD_MASS_FINGERS_PCT;
	case J_LHIP: case J_RHIP: return RD_MASS_HIPJOINT_PCT;
	case J_LKNEE: case J_RKNEE: return RD_MASS_KNEE_PCT;
	case J_LFOOT: case J_RFOOT: return RD_MASS_FOOT_PCT;
	case J_LTOE: case J_RTOE: return RD_MASS_TOE_PCT;
	default: return 1.0f;
	}
}

/* the solver's (compressed) weight */
static float JointMass(int i)
{
	float m = sqrtf(JointMassPct(i));

	return m < RD_MASS_MIN ? RD_MASS_MIN : m;
}

/* number of bones between two joints along the skeleton tree */
static int BoneDist(int a, int b)
{
	int da[RD_NB], i, d;

	for (i = 0; i < RD_NB; i++)
		da[i] = -1;

	for (i = a, d = 0; i >= 0 && i < RD_NB; i = kPrev[i], d++)
		da[i] = d;

	for (i = b, d = 0; i >= 0 && i < RD_NB; i = kPrev[i], d++)
		if (da[i] >= 0)
			return da[i] + d;

	return 99;
}

/* how much of a hit's velocity change joint j takes, given the contacted joint c:
 * the contact point takes it all, neighbours within 1-2 bones most of it (so a hit
 * on the legs whips the legs and the lagging torso flips over), the far body less;
 * lighter segments take a bit more than heavy ones */
static float HitShare(int c, int j)
{
	float w, mf;

	if (c < 0)
		w = (j == J_HEAD || j == J_NECK) ? 0.85f : 1.0f;
	else
	{
		int d = BoneDist(c, j);

		w = d == 0 ? 1.0f : d == 1 ? 0.8f : d == 2 ? 0.62f : 0.42f;
	}

	mf = powf(5.0f / JointMassPct(j), 0.25f);

	if (mf < 0.8f) mf = 0.8f;
	if (mf > 1.25f) mf = 1.25f;
	return w * mf;
}

static void SolveDistance(int a, int b, float rest)
{
	V3 d = vsub(sP[b], sP[a]);
	float l = vlen(d);
	float k;

	if (l < 1e-4f)
		return;

	k = (l - rest) / (l * (sInvMass[a] + sInvMass[b]));
	sP[a] = vadd(sP[a], vmul(d, k * sInvMass[a]));
	sP[b] = vsub(sP[b], vmul(d, k * sInvMass[b]));
}

/* weak pull of a and b toward a rest separation (muscle tone) */
static void SolveDistanceSoft(int a, int b, float rest, float strength)
{
	V3 d = vsub(sP[b], sP[a]);
	float l = vlen(d);
	float k;

	if (l < 1e-4f || strength <= 0.0f)
		return;

	k = strength * (l - rest) / (l * (sInvMass[a] + sInvMass[b]));
	sP[a] = vadd(sP[a], vmul(d, k * sInvMass[a]));
	sP[b] = vsub(sP[b], vmul(d, k * sInvMass[b]));
}

/* keep the pi->ci segment within acos(cosMax) of a unit axis; moves ci only */
static void SolveCone(int pi, int ci, V3 axis, float cosMax)
{
	V3 d = vsub(sP[ci], sP[pi]);
	float l = vlen(d);
	float c;
	V3 perp;
	float sinMax;

	if (l < 1e-4f)
		return;

	c = vdot(d, axis) / l;

	if (c >= cosMax)
		return;

	perp = vsub(d, vmul(axis, vdot(d, axis)));
	perp = vnorm(perp, perp_to(axis));
	sinMax = sqrtf(fmaxf(0.0f, 1.0f - cosMax * cosMax));
	{
		/* move the segment's far end to the cone, but share the correction by
		 * mass (opposite on the near end): a one-sided push would add net
		 * momentum every iteration and make the whole body drift */
		V3 target = vadd(sP[pi], vmul(vadd(vmul(axis, cosMax), vmul(perp, sinMax)), l));
		V3 delta = vsub(target, sP[ci]);
		float wc = sInvMass[ci], wp = sInvMass[pi];

		sP[ci] = vadd(sP[ci], vmul(delta, wc / (wc + wp)));
		sP[pi] = vsub(sP[pi], vmul(delta, wp / (wc + wp)));
	}
}

/* knee / elbow: the joint must sit on the anatomical side of the line
 * between its neighbours. side = +1 forward of the line, -1 behind it */
static void SolveHinge(int joint, int a, int b, V3 fwd, float side)
{
	V3 mid = vmul(vadd(sP[a], sP[b]), 0.5f);
	float off = vdot(vsub(sP[joint], mid), fwd) * side;

	if (off < 0.0f)
	{
		/* shift the joint by delta along fwd and its two neighbours the other
		 * way, mass-weighted so total momentum is unchanged */
		float delta = -off * side;
		float mj = 1.0f / sInvMass[joint], ma = 1.0f / sInvMass[a], mb = 1.0f / sInvMass[b];
		float tot = mj + ma + mb;
		V3 dj = vmul(fwd, delta * (ma + mb) / tot);
		V3 ds = vmul(fwd, -delta * mj / tot);

		sP[joint] = vadd(sP[joint], dj);
		sP[a] = vadd(sP[a], ds);
		sP[b] = vadd(sP[b], ds);
	}
}

/* asymmetric limb limits: the direction of a limb, split into forward / outward / down
 * components, is clamped per component (fwd >= -back, -adduct <= out <= abduct, down >= -flex)
 * and the knee is moved to the clamped direction at the same bone length. */
#define RD_HIP_BACK		0.34f	/* thigh extension behind the body: sin 20 deg */
#define RD_HIP_ABDUCT		0.71f	/* outward: sin 45 deg */
#define RD_HIP_ADDUCT		0.42f	/* inward (across the body): sin 25 deg */
#define RD_HIP_FLEX		0.50f	/* flexion limit: thigh up to 120 deg from straight down (cos = -0.5) */
#define RD_SH_BACK		0.60f	/* upper arm behind the body */
#define RD_SH_UP		0.85f	/* upper arm overhead: ~148 deg from down */
#define RD_LEG_SEP		8.0f	/* min distance between the two legs' knees / feet */
#define RD_LEG_TRUNK		9.0f	/* knee / foot to the pelvis-neck line */
#define RD_ARM_TRUNK		7.0f	/* elbow / hand to the pelvis-neck line */
#define RD_SELF_STRENGTH	0.6f	/* share of an overlap removed per iteration */

static void LimitLimb(int a, int b, V3 fwd, V3 out, V3 down, float back, float abduct, float adduct, float flex)
{
	V3 d = vsub(sP[b], sP[a]);
	float len = vlen(d), f, l, dn, m;
	int changed = 0;

	if (len < 1e-3f)
		return;

	d = vmul(d, 1.0f / len);
	f = vdot(d, fwd); l = vdot(d, out); dn = vdot(d, down);

	if (f < -back) { f = -back; changed = 1; }
	if (l > abduct) { l = abduct; changed = 1; }
	if (l < -adduct) { l = -adduct; changed = 1; }

	if (changed)
	{
		m = sqrtf(fmaxf(0.0f, 1.0f - f * f - l * l));
		dn = (dn >= 0.0f) ? m : -m;
	}

	if (dn < -flex)
	{
		float r = f * f + l * l;

		dn = -flex;
		m = sqrtf(1.0f - dn * dn);

		if (r > 1e-6f)
		{
			r = m / sqrtf(r);
			f *= r; l *= r;
		}

		changed = 1;
	}

	if (changed)
	{
		V3 nd = vadd(vadd(vmul(fwd, f), vmul(out, l)), vmul(down, dn));
		V3 target = vadd(sP[a], vmul(vnorm(nd, d), len));
		V3 delta = vmul(vsub(target, sP[b]), 0.5f);
		float wa = sInvMass[a], wb = sInvMass[b];

		/* shared by mass (the limb moves, its parent takes the reaction): a one-sided push added
		 * net momentum to the whole body every iteration it stayed against a limit */
		sP[b] = vadd(sP[b], vmul(delta, wb / (wa + wb)));
		sP[a] = vsub(sP[a], vmul(delta, wa / (wa + wb)));
	}
}

/* keep point p at least r from the segment s0-s1. The correction is shared by inverse mass with the
 * segment's end points (point-segment constraint), so it cannot add net momentum to the body */
static void SolveCapsule(int p, int s0, int s1, float r)
{
	V3 ab = vsub(sP[s1], sP[s0]), ap = vsub(sP[p], sP[s0]), q, d;
	float l2 = vdot(ab, ab), t, l;

	if (l2 < 1e-4f)
		return;

	t = vdot(ap, ab) / l2;
	t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
	q = vadd(sP[s0], vmul(ab, t));
	d = vsub(sP[p], q);
	l = vlen(d);

	if (l < r && l > 1e-3f)
	{
		float w0 = sInvMass[s0], w1 = sInvMass[s1], wp = sInvMass[p];
		float lam = RD_SELF_STRENGTH * (r - l) / (wp + (1.0f - t) * (1.0f - t) * w0 + t * t * w1);
		V3 n = vmul(d, 1.0f / l);

		sP[p] = vadd(sP[p], vmul(n, wp * lam));
		sP[s0] = vsub(sP[s0], vmul(n, w0 * (1.0f - t) * lam));
		sP[s1] = vsub(sP[s1], vmul(n, w1 * t * lam));
	}
}

/* keep two points at least dmin apart */
static void SolveSep(int a, int b, float dmin)
{
	V3 d = vsub(sP[b], sP[a]);
	float l = vlen(d), k;

	if (l >= dmin || l < 1e-3f)
		return;

	k = RD_SELF_STRENGTH * (dmin - l) / (l * (sInvMass[a] + sInvMass[b]));
	sP[a] = vsub(sP[a], vmul(d, k * sInvMass[a]));
	sP[b] = vadd(sP[b], vmul(d, k * sInvMass[b]));
}

static void SolveJoints(V3 fwd, V3 down, V3 latL)
{
	V3 hipAxisL = vnorm(vadd(vadd(down, vmul(fwd, 0.5f)), vmul(latL, 0.2f)), down);
	V3 hipAxisR = vnorm(vadd(vsub(down, vmul(latL, 0.2f)), vmul(fwd, 0.5f)), down);
	V3 shAxisL = vnorm(vadd(vmul(down, 0.8f), vmul(latL, 0.6f)), down);
	V3 shAxisR = vnorm(vsub(vmul(down, 0.8f), vmul(latL, 0.6f)), down);
	V3 axis;

	/* hips: thigh stays within ~80 degrees of the (forward-tilted) down axis */
	SolveCone(J_LHIP, J_LKNEE, hipAxisL, RD_HIP_COS);
	SolveCone(J_RHIP, J_RKNEE, hipAxisR, RD_HIP_COS);
	LimitLimb(J_LHIP, J_LKNEE, fwd, latL, down, RD_HIP_BACK, RD_HIP_ABDUCT, RD_HIP_ADDUCT, RD_HIP_FLEX);
	LimitLimb(J_RHIP, J_RKNEE, fwd, vmul(latL, -1.0f), down, RD_HIP_BACK, RD_HIP_ABDUCT, RD_HIP_ADDUCT, RD_HIP_FLEX);
	LimitLimb(J_LSHOULDER, J_LELBOW, fwd, latL, down, RD_SH_BACK, 1.0f, 0.9f, RD_SH_UP);
	LimitLimb(J_RSHOULDER, J_RELBOW, fwd, vmul(latL, -1.0f), down, RD_SH_BACK, 1.0f, 0.9f, RD_SH_UP);

	/* shoulders: upper arm within ~115 degrees of down-and-outward */
	SolveCone(J_LSHOULDER, J_LELBOW, shAxisL, RD_SHOULDER_COS);
	SolveCone(J_RSHOULDER, J_RELBOW, shAxisR, RD_SHOULDER_COS);

	/* knees and elbows: bend at most 150 degrees, only the anatomical way */
	axis = vnorm(vsub(sP[J_LKNEE], sP[J_LHIP]), down);
	SolveCone(J_LKNEE, J_LFOOT, axis, RD_KNEE_COS);
	axis = vnorm(vsub(sP[J_RKNEE], sP[J_RHIP]), down);
	SolveCone(J_RKNEE, J_RFOOT, axis, RD_KNEE_COS);
	SolveHinge(J_LKNEE, J_LHIP, J_LFOOT, fwd, 1.0f);
	SolveHinge(J_RKNEE, J_RHIP, J_RFOOT, fwd, 1.0f);

	axis = vnorm(vsub(sP[J_LELBOW], sP[J_LSHOULDER]), down);
	SolveCone(J_LELBOW, J_LHAND, axis, RD_ELBOW_COS);
	axis = vnorm(vsub(sP[J_RELBOW], sP[J_RSHOULDER]), down);
	SolveCone(J_RELBOW, J_RHAND, axis, RD_ELBOW_COS);
	SolveHinge(J_LELBOW, J_LSHOULDER, J_LHAND, fwd, -1.0f);
	SolveHinge(J_RELBOW, J_RSHOULDER, J_RHAND, fwd, -1.0f);

	/* hands and fingers follow the forearm; feet point forward */
	axis = vnorm(vsub(sP[J_LHAND], sP[J_LELBOW]), down);
	SolveCone(J_LHAND, J_LFINGERS, axis, RD_HAND_COS);
	axis = vnorm(vsub(sP[J_RHAND], sP[J_RELBOW]), down);
	SolveCone(J_RHAND, J_RFINGERS, axis, RD_HAND_COS);
	SolveCone(J_LFOOT, J_LTOE, fwd, RD_FOOT_COS);
	SolveCone(J_RFOOT, J_RTOE, fwd, RD_FOOT_COS);

	/* neck: head within ~55 degrees of the spine's upward line */
	axis = vnorm(vsub(sP[J_NECK], sP[J_JOINT_1]), vmul(down, -1.0f));
	SolveCone(J_NECK, J_HEAD, axis, RD_NECK_COS);

	/* soft self collision: legs apart, limbs out of the trunk capsule */
	SolveSep(J_LKNEE, J_RKNEE, RD_LEG_SEP);
	SolveSep(J_LFOOT, J_RFOOT, RD_LEG_SEP);
	SolveSep(J_LKNEE, J_RFOOT, RD_LEG_SEP);
	SolveSep(J_RKNEE, J_LFOOT, RD_LEG_SEP);
	SolveCapsule(J_LKNEE, J_ROOT, J_NECK, RD_LEG_TRUNK);
	SolveCapsule(J_RKNEE, J_ROOT, J_NECK, RD_LEG_TRUNK);
	SolveCapsule(J_LFOOT, J_ROOT, J_NECK, RD_LEG_TRUNK);
	SolveCapsule(J_RFOOT, J_ROOT, J_NECK, RD_LEG_TRUNK);
	SolveCapsule(J_LELBOW, J_ROOT, J_NECK, RD_ARM_TRUNK);
	SolveCapsule(J_RELBOW, J_ROOT, J_NECK, RD_ARM_TRUNK);
	SolveCapsule(J_LHAND, J_ROOT, J_NECK, RD_ARM_TRUNK);
	SolveCapsule(J_RHAND, J_ROOT, J_NECK, RD_ARM_TRUNK);
}

/* ---- surface types: friction / bounce multipliers by the surface under a joint ----
 * sdGetCell()->surface (the engine's SurfaceType, also used for tyre grip and footsteps). */
/* ground friction model (see Step): Coulomb-style decel per grounded joint that grows with
 * how many joints lie on the ground, rolling resistance, a hard low-speed stick, and
 * deterministic surface noise / snags */
#define RD_FRICTION_SCALE	0.6f	/* global multiplier on every surface's friction (slide decel, stick speed, rolling resistance); 1.0 = old feel */
#define RD_MU			0.8f	/* Coulomb coefficient (times gravity) added to the slide decel */
#define RD_DECEL_BASE		0.60f	/* slide decel scale with one joint down ... */
#define RD_DECEL_PER_JOINT	0.20f	/* ... plus this per extra grounded joint ... */
#define RD_DECEL_JOINT_CAP	8	/* ... up to this many */
#define RD_BAIL_FRICTION	0.30f	/* share of the friction kept during the bail grace window */
#define RD_ROLL_RESIST		0.08f	/* share of a grounded joint's speed relative to the pelvis lost per tick */
#define RD_STICK_SPEED		1.0f	/* below this tangential speed (units/tick) ... */
#define RD_STICK_KEEP		0.15f	/* ... only this share is kept: it stops */
#define RD_JITTER		0.25f	/* +- friction jitter per joint per tick */
#define RD_REST_SPEED		3.0f	/* resting body: fastest joint below this (units/tick) with 3+ joints down gets extra damping ... */
#define RD_REST_KEEP		0.80f	/* ... velocity kept per tick */
#define RD_SLEEP_TICKS		12	/* settled this long (RD_SETTLE_SPEED) = asleep: velocities zeroed every tick so it cannot creep, slide or twist */
#define RD_SPEED_CAP		90.0f	/* hard cap on any joint's speed after the solve (blow-up guard; bail grace is exempt) */
#define RD_BUMP_MIN		0.5f	/* surface bump height range (units) at roughness 1 */
#define RD_BUMP_MAX		2.0f
#define RD_SNAG_PROB		0.045f	/* per tick, per sliding joint at speed, at roughness 1 */
#define RD_SNAG_SPEED		6.0f	/* tangential speed a joint needs to snag */
#define RD_SNAG_KILL		0.80f	/* share of the joint's tangential speed killed by a snag */
#define RD_SNAG_POP		2.5f	/* upward speed given to a snagged joint's neighbours */

#define RD_SURF_CONCRETE_FRIC	1.0f	/* road / pavement tiles */
#define RD_SURF_CONCRETE_BOUNCE	1.0f
#define RD_SURF_CONCRETE_ROUGH	0.30f	/* snag / bump roughness 0..1 */
#define RD_SURF_ALLEY_ROUGH	1.00f
#define RD_SURF_GRASS_ROUGH	0.90f
#define RD_SURF_SAND_ROUGH	0.60f
#define RD_SURF_WATER_ROUGH	0.20f
#define RD_SURF_DEEP_ROUGH	0.10f
#define RD_SURF_ALLEY_FRIC	1.3f	/* gravel / rough alley ground */
#define RD_SURF_ALLEY_BOUNCE	0.8f
#define RD_SURF_GRASS_FRIC	1.5f
#define RD_SURF_GRASS_BOUNCE	0.6f
#define RD_SURF_SAND_FRIC	1.8f
#define RD_SURF_SAND_BOUNCE	0.4f
#define RD_SURF_WATER_FRIC	3.0f	/* drag only, no splash */
#define RD_SURF_WATER_BOUNCE	0.2f
#define RD_SURF_DEEP_FRIC	3.5f
#define RD_SURF_DEEP_BOUNCE	0.1f

static int sSurfLoggedFor = -1;
static int sSnagLogs, sSnagLoggedFor = -1;

/* cheap deterministic noise 0..1 from a few integers */
static float Hash01(int a, int b, int c, int d)
{
	unsigned int h = (unsigned int)a * 374761393u + (unsigned int)b * 668265263u + (unsigned int)c * 2147483647u + (unsigned int)d * 40503u;

	h = (h ^ (h >> 13)) * 1274126177u;
	h ^= h >> 16;
	return (float)(h & 0xffffu) / 65535.0f;
}

static float sSurfRough;	/* roughness of the surface found by the last SurfaceAt */

static void SurfaceAt(const V3* p, float* fric, float* bounce, int* id)
{
	VECTOR v;
	sdPlane* pl;
	int sf = 0;

	v.vx = (int)p->x; v.vy = 0; v.vz = (int)p->z; v.pad = 0;
	pl = sdGetCell(&v);

	if (pl != NULL)
		sf = pl->surface;

	*id = sf;
	*fric = RD_SURF_CONCRETE_FRIC;
	*bounce = RD_SURF_CONCRETE_BOUNCE;
	sSurfRough = RD_SURF_CONCRETE_ROUGH;

	switch (sf)
	{
	case SURF_GRASS:	*fric = RD_SURF_GRASS_FRIC; *bounce = RD_SURF_GRASS_BOUNCE; sSurfRough = RD_SURF_GRASS_ROUGH; break;
	case SURF_ALLEY:	*fric = RD_SURF_ALLEY_FRIC; *bounce = RD_SURF_ALLEY_BOUNCE; sSurfRough = RD_SURF_ALLEY_ROUGH; break;
	case SURF_SAND:		*fric = RD_SURF_SAND_FRIC; *bounce = RD_SURF_SAND_BOUNCE; sSurfRough = RD_SURF_SAND_ROUGH; break;
	case SURF_WATER:	*fric = RD_SURF_WATER_FRIC; *bounce = RD_SURF_WATER_BOUNCE; sSurfRough = RD_SURF_WATER_ROUGH; break;
	case SURF_DEEPWATER:	*fric = RD_SURF_DEEP_FRIC; *bounce = RD_SURF_DEEP_BOUNCE; sSurfRough = RD_SURF_DEEP_ROUGH; break;
	default: break;
	}
}

/* ---- world collision: scenery boxes from the engine's cell objects (CellScanBoxes) ----
 * Boxes are 2D (x/z, rotated); a joint is kept out of every box that stands within reach of
 * its height above the ground, and a fast joint's path prev -> now is swept against the
 * box (slab test) so a bail-out cannot tunnel through a wall. */
#define RD_WALL_RANGE	450
#define RD_WALL_MAX	48
#define RD_WALL_HEIGHT	260.0f	/* only joints lower than this above the ground see scenery */
#define RD_WALL_BOUNCE	0.25f
#define RD_WALL_KEEP	0.8f	/* tangential speed kept after a wall hit */

static int sWall[RD_WALL_MAX * 6];
static int sWallN;
static int sWallLoggedFor = -1;

static void ScanWalls(V3 centre)
{
	VECTOR c;

	sWallN = 0;

	if (!sSetWorld)
		return;

	c.vx = (int)centre.x; c.vy = 0; c.vz = (int)centre.z; c.pad = 0;
	sWallN = CellScanBoxes(&c, RD_WALL_RANGE, sWall, RD_WALL_MAX);
}

/* returns 1 and the horizontal outward normal when the joint was moved */
static int WallPush(V3* p, V3 prev, float r, V3* nrm, int* boxOut)
{
	int k, hit = 0;

	for (k = 0; k < sWallN; k++)
	{
		const int* w = &sWall[k * 6];
		float t = (float)w[4] * 6.2831853f / 4096.0f;
		float cs = cosf(t), sn = sinf(t);
		float ax = cs, ay = -sn;	/* local x axis in (x, z) */
		float bx = sn, by = cs;		/* local z axis */
		float hx = (float)w[2] + r, hz = (float)w[3] + r;
		float lx = (p->x - (float)w[0]) * ax + (p->z - (float)w[1]) * ay;
		float lz = (p->x - (float)w[0]) * bx + (p->z - (float)w[1]) * by;
		float px = (prev.x - (float)w[0]) * ax + (prev.z - (float)w[1]) * ay;
		float pz = (prev.x - (float)w[0]) * bx + (prev.z - (float)w[1]) * by;
		float n_lx = 0.0f, n_lz = 0.0f, tEnter = -1.0f;
		int moved = 0;

		/* sweep: slab test of prev -> now against the inflated box */
		if (fabsf(px) >= hx || fabsf(pz) >= hz)
		{
			float dx = lx - px, dz = lz - pz;
			float t0 = 0.0f, t1 = 1.0f;
			float axisN[2] = { 0.0f, 0.0f };
			int ok = 1, a;

			for (a = 0; a < 2 && ok; a++)
			{
				float o = a ? pz : px, d = a ? dz : dx, h = a ? hz : hx;

				if (fabsf(d) < 1e-5f)
				{
					if (fabsf(o) >= h)
						ok = 0;
				}
				else
				{
					float ta = (-h - o) / d, tb = (h - o) / d, tn = ta, nsg = -1.0f;

					if (ta > tb) { float tmp = ta; ta = tb; tb = tmp; nsg = 1.0f; tn = ta; }
					if (ta > t0)
					{
						t0 = ta;
						axisN[0] = a ? 0.0f : nsg * (d > 0 ? -1.0f : 1.0f) * -1.0f;
						axisN[1] = a ? nsg * (d > 0 ? -1.0f : 1.0f) * -1.0f : 0.0f;
					}
					if (tb < t1) t1 = tb;
					(void)tn;
					if (t0 > t1) ok = 0;
				}
			}

			if (ok && t0 > 0.0f && t0 <= 1.0f && (axisN[0] != 0.0f || axisN[1] != 0.0f))
			{
				/* entry point; step back out along the entry face normal (toward prev) */
				float ex = px + dx * t0, ez = pz + dz * t0;

				n_lx = (px >= 0.0f ? 1.0f : -1.0f) * (axisN[0] != 0.0f ? 1.0f : 0.0f);
				n_lz = (pz >= 0.0f ? 1.0f : -1.0f) * (axisN[1] != 0.0f ? 1.0f : 0.0f);
				lx = ex + n_lx * 0.5f;
				lz = ez + n_lz * 0.5f;
				tEnter = t0;
				moved = 1;
			}
		}

		if (!moved && fabsf(lx) < hx && fabsf(lz) < hz)
		{
			float penx = hx - fabsf(lx), penz = hz - fabsf(lz);

			if (penx < penz)
			{
				n_lx = lx >= 0.0f ? 1.0f : -1.0f;
				lx = n_lx * hx;
			}
			else
			{
				n_lz = lz >= 0.0f ? 1.0f : -1.0f;
				lz = n_lz * hz;
			}

			moved = 1;
		}

		if (moved)
		{
			float nx = n_lx * ax + n_lz * bx, nz = n_lx * ay + n_lz * by;

			p->x = (float)w[0] + lx * ax + lz * bx;
			p->z = (float)w[1] + lx * ay + lz * by;
			*nrm = v3(nx, 0.0f, nz);
			*boxOut = k;
			hit = 1;
			(void)tEnter;
		}
	}

	return hit;
}

static float GroundY(const V3* p)
{
	VECTOR v;

	v.vx = (int)p->x;
	v.vy = (int)(-p->y);
	v.vz = (int)p->z;
	v.pad = 0;

	return (float)(-MapHeight(&v)) + sBias;
}

/* ------------------------------------------------------------------ */
/* Impact sounds                                                       */
/* ------------------------------------------------------------------ */

/* sound sets: files are impact_<set>_NN.wav under RD_SND_DIR */
static const char* const kSoftSet[] = { "soft_01", "soft_02", "soft_03" };
static const char* const kHardSet[] = { "hard_01", "hard_02", "hard_03" };
static const char* const kExtremeSet[] =
{
	"extreme_01", "extreme_02", "extreme_03", "big_01", "big_02", "big_03"
};

static unsigned int RdRand(void)
{
	sSndRng = sSndRng * 1664525u + 1013904223u;
	return sSndRng >> 8;
}

static void PlayImpact(float speed)
{
	const char* const* set;
	int n, gain;
	char rel[96];

	if (speed >= RD_SND_EXTREME_MIN)
	{
		set = kExtremeSet; n = (int)(sizeof(kExtremeSet) / sizeof(kExtremeSet[0])); gain = 100;
	}
	else if (speed >= RD_SND_HARD_MIN)
	{
		set = kHardSet; n = (int)(sizeof(kHardSet) / sizeof(kHardSet[0])); gain = 90;
	}
	else
	{
		set = kSoftSet; n = (int)(sizeof(kSoftSet) / sizeof(kSoftSet[0])); gain = 70;
	}

	snprintf(rel, sizeof(rel), RD_SND_DIR "impact_%s", set[RdRand() % (unsigned int)n]);

	/* a little pitch variation so repeats do not sound identical */
	jer_sound_mod_wav_play_ex(RD_SND_MOD_ID, rel, RD_SND_RATE, gain * sSetVolume / 100, 94 + (int)(RdRand() % 13u));
}

/* car-on-body impacts (impact_car_*.wav): bonnet thumps for light hits, body hits for
 * medium ones, crunch / hard-vehicle / gore for the hardest */
static const char* const kCarSoft[] = { "car_hood_01", "car_hood_02", "car_body_01" };
static const char* const kCarHard[] = { "car_body_01", "car_body_02", "car_body_03", "car_hard_01" };
static const char* const kCarExtreme[] = { "car_crunch_01", "car_hard_01", "car_gore_01", "car_body_03" };

static void PlayCarImpact(float speed)
{
	const char* const* set;
	int n, gain;
	char rel[96];

	if (!sSetSounds || sSetVolume <= 0 || speed < RD_CAR_SND_MIN || FrameCnt < sCarSndNext)
		return;

	if (speed >= RD_CAR_SND_EXTREME)
	{
		set = kCarExtreme; n = (int)(sizeof(kCarExtreme) / sizeof(kCarExtreme[0])); gain = 100;
	}
	else if (speed >= RD_CAR_SND_HARD)
	{
		set = kCarHard; n = (int)(sizeof(kCarHard) / sizeof(kCarHard[0])); gain = 95;
	}
	else
	{
		set = kCarSoft; n = (int)(sizeof(kCarSoft) / sizeof(kCarSoft[0])); gain = 80;
	}

	snprintf(rel, sizeof(rel), RD_SND_DIR "impact_%s", set[RdRand() % (unsigned int)n]);
	jer_sound_mod_wav_play_ex(RD_SND_MOD_ID, rel, RD_SND_RATE, gain * sSetVolume / 100, 94 + (int)(RdRand() % 13u));
	sCarSndNext = FrameCnt + RD_CAR_SND_COOLDOWN;
}

/* ------------------------------------------------------------------ */
/* Car collision (one-way: cars push the ragdoll, never the reverse)    */
/* ------------------------------------------------------------------ */

#define RD_HULL_MAX	40	/* planes per hull piece (6 for the box fallback, up to 32 for a mesh hull) */

typedef struct Hull
{
	int n;
	V3 nrm[RD_HULL_MAX];	/* outward unit normals (world, ragdoll frame) */
	float off[RD_HULL_MAX];	/* plane offsets: inside is dot(n, p) < off */
} Hull;

struct CarMesh;

typedef struct CarBox
{
	const struct CarMesh* mesh;	/* the car's own triangles (local frame), or NULL: the box hulls below */
	V3 rc[3];	/* mesh frame -> ragdoll frame: world direction of each local axis (the drawn orientation, drawCarMat) */
	V3 c;		/* centre, ragdoll frame (y down) */
	V3 ax[3];	/* unit body axes in the ragdoll frame */
	V3 half;	/* half extents */
	V3 vel;		/* centre displacement per tick */
	int id;		/* car_data index */
	Hull piece[2];	/* lower body box + tapered cabin */
} CarBox;

static CarBox sBoxes[RD_CAR_MAX];
static int sNumBoxes;
static float sCarPrev[MAX_CARS + 2][3];
static int sCarPrevFrame[MAX_CARS + 2];
static float sCarVelCache[MAX_CARS + 2][3];	/* this frame's velocity: a second gather in the same tick (player + puppet hit checks) must reuse it, not read 0 */

/* add a plane given in the car's local (a = width, u = up, f = length) frame */
static void HullPlane(Hull* h, const CarBox* b, V3 a, V3 u, V3 f, float na, float nu, float nf, float offLocal)
{
	V3 n = vadd(vadd(vmul(a, na), vmul(u, nu)), vmul(f, nf));
	float l = vlen(n);

	if (l < 1e-5f || h->n >= RD_HULL_MAX)
		return;

	n = vmul(n, 1.0f / l);
	h->nrm[h->n] = n;
	h->off[h->n] = vdot(n, b->c) + offLocal / l;
	h->n++;
}

/* The collision data the engine has per car is the oriented box carCos->colBox
 * (half extents). No usable per-car mesh is read here, so the hull is a
 * tapered shape built from that box: a lower body box up to just above the
 * belt line, and a cabin on top whose front and back faces slope inwards (the
 * windscreen / hood and rear window), narrower than the body. The shape is
 * symmetric front-to-back, so which end is the front does not matter. */
static void BuildCarHull(CarBox* b)
{
	V3 a = b->ax[0], f = b->ax[2], u = b->ax[1];
	float W = b->half.x, H = b->half.y, L = b->half.z;
	float belt = RD_HULL_BELT * H;
	float baseL = RD_HULL_CABIN_BASE * L, roofL = RD_HULL_CABIN_ROOF * L;
	float sf, su;
	Hull* lo = &b->piece[0];
	Hull* cab = &b->piece[1];

	/* local "up" must be world up (y is down in the ragdoll frame) */
	if (u.y > 0.0f)
		u = vmul(u, -1.0f);

	lo->n = 0;
	HullPlane(lo, b, a, u, f, 1, 0, 0, W);
	HullPlane(lo, b, a, u, f, -1, 0, 0, W);
	HullPlane(lo, b, a, u, f, 0, 0, 1, L);
	HullPlane(lo, b, a, u, f, 0, 0, -1, L);
	HullPlane(lo, b, a, u, f, 0, 1, 0, belt);
	HullPlane(lo, b, a, u, f, 0, -1, 0, H);

	cab->n = 0;
	HullPlane(cab, b, a, u, f, 1, 0, 0, RD_HULL_CABIN_W * W);
	HullPlane(cab, b, a, u, f, -1, 0, 0, RD_HULL_CABIN_W * W);
	HullPlane(cab, b, a, u, f, 0, 1, 0, H);
	HullPlane(cab, b, a, u, f, 0, -1, 0, -belt);

	/* slopes: through (f = +-baseL, u = belt) and (f = +-roofL, u = H) */
	sf = H - belt;				/* normal's f component (outward) */
	su = baseL - roofL;			/* normal's u component */
	HullPlane(cab, b, a, u, f, 0, su, sf, su * belt + sf * baseL);
	HullPlane(cab, b, a, u, f, 0, su, -sf, su * belt + sf * baseL);
}

/* ---- car trimesh ----------------------------------------------------------
 * Car-vs-ped contact uses the car's own (low-poly, ~100-250 triangle) clean model, not a hull of it:
 * the triangle list the renderer already built (NewCarModel[slot]) over the clean model's vertices,
 * which are exactly the shape drawn (origin + cog, drawCarMat). It is built once per model slot, in
 * the car's LOCAL frame, so a tick only moves the QUERY point into that frame (3 dot products) instead
 * of transforming a triangle. A car whose AABB is nowhere near the point costs 6 compares.
 *
 * Triangles get outward-facing normals: the renderer's winding is only "consistent" and nothing says
 * which way, so the build orients each connected piece by edge adjacency (a shared edge must run in
 * opposite directions) and then flips the whole piece if most of its area faces towards its centre.
 *
 * A contact is a closest-point query, so a body that ends up inside the shell (a fast car passed
 * through it in one tick) is still found, using the sign of the closest triangle's normal, and is
 * pushed out of it. Fast approach is handled by sweeping the point's motion relative to the car. A car
 * whose model cannot be read, or whose mesh disagrees with colBox wildly, keeps the box hull. */
#define RD_MESH_SLOTS	16
#define RD_MESH_SKIN	6.0f	/* the shell is pushed out this far along its normals (world units) so limbs clip less */
#define RD_TRI_MAX	400

typedef struct CarTri
{
	V3 a, b, c;	/* local frame, wound so that cross(b - a, c - a) points out of the car */
	V3 n;		/* outward unit normal */
	V3 lo, hi;	/* bounds */
} CarTri;

typedef struct CarMesh
{
	int state;	/* 0 unbuilt, 1 ready, -1 unusable */
	unsigned int sig;	/* identity of the model it was built from: a hot-loaded car rebuilds */
	int n;
	CarTri* tri;
	V3 lo, hi;
} CarMesh;

static CarMesh sMesh[RD_MESH_SLOTS];

static unsigned int CarModelSig(int slot, const SVECTOR* vt, int nv)
{
	const CAR_MODEL* cm = &NewCarModel[slot];
	unsigned int s = (unsigned int)nv * 2654435761u + (unsigned int)(cm->numGT3 * 31 + cm->numFT3 * 131 + cm->numB3 * 7);
	int i;

	for (i = 0; i < nv; i++)
		s = s * 33u + (unsigned int)(vt[i].vx * 3 + vt[i].vy * 5 + vt[i].vz * 7);

	return s;
}

/* +1: s shares an edge with t running the opposite way (consistent winding), -1: the same way, 0: none */
static int EdgeRel(const unsigned char* t, const unsigned char* s)
{
	int e, f;

	for (e = 0; e < 3; e++)
	{
		int u = t[e], v = t[(e + 1) % 3];

		for (f = 0; f < 3; f++)
		{
			int p = s[f], q = s[(f + 1) % 3];

			if (p == v && q == u)
				return 1;

			if (p == u && q == v)
				return -1;
		}
	}

	return 0;
}

static int BuildCarMesh(int slot, const CAR_DATA* cp, unsigned int sig)
{
	CarMesh* m = &sMesh[slot];
	MODEL* mdl = gCarCleanModelPtr[slot];
	const SVECTOR* vt;
	const CAR_MODEL* cm = &NewCarModel[slot];
	const CAR_POLY* lists[3];
	int counts[3];
	static unsigned char tv[RD_TRI_MAX][3];
	static int comp[RD_TRI_MAX], flip[RD_TRI_MAX], stack[RD_TRI_MAX];
	V3 pv[256];
	unsigned char used[256];
	int nv, nt = 0, nc = 0, nflip = 0, i, j, l;
	V3 lo = v3(1e9f, 1e9f, 1e9f), hi = v3(-1e9f, -1e9f, -1e9f);
	V3 cog;
	const SVECTOR* col;

	if (m->tri != NULL)
	{
		free(m->tri);
		m->tri = NULL;
	}

	m->n = 0;
	m->state = -1;
	m->sig = sig;

	if (mdl == NULL || cp->ap.carCos == NULL)
		return 0;

	vt = (const SVECTOR*)_MDL_GETTER_vertices(mdl);
	nv = (int)mdl->num_vertices;

	if (vt == NULL || nv < 8)
		return 0;

	if (nv > 256)
		nv = 256;

	col = &cp->ap.carCos->colBox;
	cog = v3((float)cp->ap.carCos->cog.vx, (float)cp->ap.carCos->cog.vy, (float)cp->ap.carCos->cog.vz);

	for (i = 0; i < nv; i++)
		pv[i] = v3((float)vt[i].vx + cog.x, (float)vt[i].vy + cog.y, (float)vt[i].vz + cog.z);

	lists[0] = cm->pGT3; counts[0] = cm->numGT3;
	lists[1] = cm->pFT3; counts[1] = cm->numFT3;
	lists[2] = cm->pB3; counts[2] = cm->numB3;

	for (l = 0; l < 3; l++)
	{
		if (lists[l] == NULL)
			continue;

		for (j = 0; j < counts[l] && nt < RD_TRI_MAX; j++)
		{
			unsigned int vi = (unsigned int)lists[l][j].vindices;
			int a = (int)(vi & 0xff), b = (int)((vi >> 8) & 0xff), c = (int)((vi >> 16) & 0xff);

			if (a >= nv || b >= nv || c >= nv || a == b || b == c || a == c)
				continue;

			tv[nt][0] = (unsigned char)a; tv[nt][1] = (unsigned char)b; tv[nt][2] = (unsigned char)c;
			nt++;
		}
	}

	if (nt < 12)
		return 0;

	/* extents of the vertices the polys really use (the vertex list can hold more) */
	memset(used, 0, sizeof(used));

	for (i = 0; i < nt; i++)
		for (j = 0; j < 3; j++)
			used[tv[i][j]] = 1;

	for (i = 0; i < nv; i++)
	{
		if (!used[i])
			continue;

		if (pv[i].x < lo.x) lo.x = pv[i].x;
		if (pv[i].y < lo.y) lo.y = pv[i].y;
		if (pv[i].z < lo.z) lo.z = pv[i].z;
		if (pv[i].x > hi.x) hi.x = pv[i].x;
		if (pv[i].y > hi.y) hi.y = pv[i].y;
		if (pv[i].z > hi.z) hi.z = pv[i].z;
	}

	/* mesh vs colBox sanity: half extents agree within a factor of two and a half (the cog shifts the centre, not the size) */
	{
		float hw = 0.5f * (hi.x - lo.x), hh = 0.5f * (hi.y - lo.y), hl = 0.5f * (hi.z - lo.z);

		if (col->vx < 10 || col->vy < 10 || col->vz < 10 ||
		    hw < 0.4f * (float)col->vx || hw > 2.5f * (float)col->vx ||
		    hh < 0.4f * (float)col->vy || hh > 2.5f * (float)col->vy ||
		    hl < 0.4f * (float)col->vz || hl > 2.5f * (float)col->vz)
		{
			jer_log("ragdoll: car mesh slot %d rejected: mesh half %d x %d x %d vs colBox %d x %d x %d (box hull used)\n", slot,
				(int)hw, (int)hh, (int)hl, (int)col->vx, (int)col->vy, (int)col->vz);
			return 0;
		}
	}

	/* orientation: pieces by shared edges, then a vote per piece for "out" */
	for (i = 0; i < nt; i++)
		comp[i] = -1;

	for (i = 0; i < nt; i++)
	{
		int sp = 0;

		if (comp[i] >= 0)
			continue;

		comp[i] = nc;
		flip[i] = 0;
		stack[sp++] = i;

		while (sp > 0)
		{
			int t = stack[--sp];

			for (j = 0; j < nt; j++)
			{
				int r;

				if (comp[j] >= 0)
					continue;

				r = EdgeRel(tv[t], tv[j]);

				if (r == 0)
					continue;

				comp[j] = nc;
				flip[j] = (r > 0) ? flip[t] : !flip[t];
				stack[sp++] = j;
			}
		}

		nc++;
	}

	for (l = 0; l < nc; l++)
	{
		V3 clo = v3(1e9f, 1e9f, 1e9f), chi = v3(-1e9f, -1e9f, -1e9f), cen;
		float vote = 0.0f;

		for (i = 0; i < nt; i++)
		{
			if (comp[i] != l)
				continue;

			for (j = 0; j < 3; j++)
			{
				V3 p = pv[tv[i][j]];

				if (p.x < clo.x) clo.x = p.x;
				if (p.y < clo.y) clo.y = p.y;
				if (p.z < clo.z) clo.z = p.z;
				if (p.x > chi.x) chi.x = p.x;
				if (p.y > chi.y) chi.y = p.y;
				if (p.z > chi.z) chi.z = p.z;
			}
		}

		cen = vmul(vadd(clo, chi), 0.5f);

		for (i = 0; i < nt; i++)
		{
			V3 a, b, c, n, mid;

			if (comp[i] != l)
				continue;

			a = pv[tv[i][0]];
			b = pv[tv[i][flip[i] ? 2 : 1]];
			c = pv[tv[i][flip[i] ? 1 : 2]];
			n = vcross(vsub(b, a), vsub(c, a));	/* length = 2 x area */
			mid = vmul(vadd(vadd(a, b), c), 1.0f / 3.0f);
			vote += vdot(n, vnorm(vsub(mid, cen), v3(0, 0, 0)));
		}

		if (vote < 0.0f)
		{
			for (i = 0; i < nt; i++)
				if (comp[i] == l)
					flip[i] = !flip[i];
		}
	}

	m->tri = (CarTri*)malloc((size_t)nt * sizeof(CarTri));

	if (m->tri == NULL)
		return 0;

	m->lo = v3(1e9f, 1e9f, 1e9f);
	m->hi = v3(-1e9f, -1e9f, -1e9f);

	for (i = 0; i < nt; i++)
	{
		CarTri* t = &m->tri[m->n];
		V3 n;

		t->a = pv[tv[i][0]];
		t->b = pv[tv[i][flip[i] ? 2 : 1]];
		t->c = pv[tv[i][flip[i] ? 1 : 2]];
		n = vcross(vsub(t->b, t->a), vsub(t->c, t->a));

		if (vlen(n) < 1.0f)	/* a sliver: nothing to collide with */
			continue;

		t->n = vnorm(n, v3(0, -1, 0));
		t->lo = v3(fminf(t->a.x, fminf(t->b.x, t->c.x)), fminf(t->a.y, fminf(t->b.y, t->c.y)), fminf(t->a.z, fminf(t->b.z, t->c.z)));
		t->hi = v3(fmaxf(t->a.x, fmaxf(t->b.x, t->c.x)), fmaxf(t->a.y, fmaxf(t->b.y, t->c.y)), fmaxf(t->a.z, fmaxf(t->b.z, t->c.z)));

		if (t->lo.x < m->lo.x) m->lo.x = t->lo.x;
		if (t->lo.y < m->lo.y) m->lo.y = t->lo.y;
		if (t->lo.z < m->lo.z) m->lo.z = t->lo.z;
		if (t->hi.x > m->hi.x) m->hi.x = t->hi.x;
		if (t->hi.y > m->hi.y) m->hi.y = t->hi.y;
		if (t->hi.z > m->hi.z) m->hi.z = t->hi.z;
		m->n++;
	}

	for (i = 0; i < nt; i++)
		nflip += flip[i];

	if (m->n < 12)
		return 0;

	m->state = 1;
	jer_log("ragdoll: car mesh slot %d: %d tris from %d, %d piece(s), %d reversed, half %d x %d x %d (colBox %d x %d x %d)\n", slot, m->n, nt, nc, nflip,
		(int)(0.5f * (m->hi.x - m->lo.x)), (int)(0.5f * (m->hi.y - m->lo.y)), (int)(0.5f * (m->hi.z - m->lo.z)),
		(int)col->vx, (int)col->vy, (int)col->vz);
	return 1;
}

static const CarMesh* GetCarMesh(const CAR_DATA* cp)
{
	int slot = cp->ap.model;
	CarMesh* m;
	MODEL* mdl;
	unsigned int sig;

	if (!sSetMeshHull || slot < 0 || slot >= RD_MESH_SLOTS || slot >= MAX_CAR_RESIDENT_MODELS)
		return NULL;

	mdl = gCarCleanModelPtr[slot];

	if (mdl == NULL || mdl->num_vertices < 8)
		return NULL;

	m = &sMesh[slot];
	sig = CarModelSig(slot, (const SVECTOR*)_MDL_GETTER_vertices(mdl), (int)mdl->num_vertices);

	if (m->state == 0 || m->sig != sig)
		BuildCarMesh(slot, cp, sig);

	return m->state == 1 ? m : NULL;
}

/* closest point of triangle abc to p (Ericson, Real-Time Collision Detection) */
static V3 ClosestOnTri(V3 p, V3 a, V3 b, V3 c)
{
	V3 ab = vsub(b, a), ac = vsub(c, a), ap = vsub(p, a), bp, cpv;
	float d1 = vdot(ab, ap), d2 = vdot(ac, ap), d3, d4, d5, d6, va, vb, vc, v, w, dn;

	if (d1 <= 0.0f && d2 <= 0.0f)
		return a;

	bp = vsub(p, b);
	d3 = vdot(ab, bp);
	d4 = vdot(ac, bp);

	if (d3 >= 0.0f && d4 <= d3)
		return b;

	vc = d1 * d4 - d3 * d2;

	if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
		return vadd(a, vmul(ab, d1 / (d1 - d3)));

	cpv = vsub(p, c);
	d5 = vdot(ab, cpv);
	d6 = vdot(ac, cpv);

	if (d6 >= 0.0f && d5 <= d6)
		return c;

	vb = d5 * d2 - d1 * d6;

	if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
		return vadd(a, vmul(ac, d2 / (d2 - d6)));

	va = d3 * d6 - d5 * d4;

	if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
		return vadd(b, vmul(vsub(c, b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));

	dn = 1.0f / (va + vb + vc);
	v = vb * dn;
	w = vc * dn;
	return vadd(a, vadd(vmul(ab, v), vmul(ac, w)));
}

/* sphere (centre q, radius r), car-local: where it rests once pushed out, and the outward normal there */
static int MeshContact(const CarMesh* m, V3 q, float r, V3* qOut, V3* nOut)
{
	float best = 1e30f;
	int bi = -1, i;
	V3 bc = q, w, n;
	float dist;

	r += RD_MESH_SKIN;

	if (q.x < m->lo.x - r || q.x > m->hi.x + r || q.y < m->lo.y - r || q.y > m->hi.y + r ||
	    q.z < m->lo.z - r || q.z > m->hi.z + r)
		return 0;

	for (i = 0; i < m->n; i++)
	{
		const CarTri* t = &m->tri[i];
		float dx = fmaxf(fmaxf(t->lo.x - q.x, q.x - t->hi.x), 0.0f);
		float dy = fmaxf(fmaxf(t->lo.y - q.y, q.y - t->hi.y), 0.0f);
		float dz = fmaxf(fmaxf(t->lo.z - q.z, q.z - t->hi.z), 0.0f);
		V3 cp;
		float d2;

		if (dx * dx + dy * dy + dz * dz >= best)
			continue;

		cp = ClosestOnTri(q, t->a, t->b, t->c);
		w = vsub(q, cp);
		d2 = vdot(w, w);

		/* The underside is one-sided: a point INSIDE the shell is never pushed out through the floor (the
		 * ground is there, so the body stayed wedged inside the car); it leaves through the nearest other face. */
		if (t->n.y > 0.7f && vdot(w, t->n) < 0.0f)
			continue;

		if (d2 < best)
		{
			best = d2;
			bi = i;
			bc = cp;
		}
	}

	if (bi < 0)
		return 0;

	w = vsub(q, bc);
	dist = sqrtf(best);

	if (dist > 1e-4f && vdot(w, m->tri[bi].n) < 0.0f)
	{
		/* behind the closest face: inside the shell, come out through it */
		n = m->tri[bi].n;
	}
	else if (dist >= r)
		return 0;
	else
		n = (dist > 1e-4f) ? vmul(w, 1.0f / dist) : m->tri[bi].n;

	*qOut = vadd(bc, vmul(n, r));
	*nOut = n;
	return 1;
}

/* the motion q0 -> q1 (car-local), tested in steps no longer than ~0.75 r; the first step that touches wins */
static int MeshSweep(const CarMesh* m, V3 q0, V3 q1, float r, V3* qOut, V3* nOut)
{
	V3 d = vsub(q1, q0);
	float len = vlen(d);
	int k = 1 + (int)(len / (0.75f * r)), i;

	if (fminf(q0.x, q1.x) > m->hi.x + r || fmaxf(q0.x, q1.x) < m->lo.x - r ||
	    fminf(q0.y, q1.y) > m->hi.y + r || fmaxf(q0.y, q1.y) < m->lo.y - r ||
	    fminf(q0.z, q1.z) > m->hi.z + r || fmaxf(q0.z, q1.z) < m->lo.z - r)
		return 0;

	if (k > 16)
		k = 16;

	for (i = 0; i <= k; i++)
	{
		if (MeshContact(m, vadd(q0, vmul(d, (float)i / (float)k)), r, qOut, nOut))
			return 1;
	}

	return 0;
}

/* gather the cars near the pelvis. Car positions are y-UP in the engine, the
 * ragdoll frame is y-down, so y is negated. A car's per-tick velocity comes
 * from how far its position moved since the last tick it was gathered. */
static void GatherCarsAt(V3 centre)
{
	int c;

	sNumBoxes = 0;

	if (!sSetCars)
		return;

	for (c = 0; c < MAX_CARS && sNumBoxes < RD_CAR_MAX; c++)
	{
		CAR_DATA* cp = &car_data[c];
		CarBox* b;
		V3 pos;
		int k;

		if (cp->controlType == 0 || cp->ap.carCos == NULL)
			continue;

		if (c == sBailCarId && FrameCnt < sBailCarUntil)
			continue;

		pos = v3((float)cp->hd.where.t[0], -(float)cp->hd.where.t[1], (float)cp->hd.where.t[2]);

		if (fabsf(pos.x - centre.x) > RD_CAR_NEAR || fabsf(pos.z - centre.z) > RD_CAR_NEAR)
			continue;

		b = &sBoxes[sNumBoxes++];
		b->id = c;
		b->c = pos;

		for (k = 0; k < 3; k++)
			b->ax[k] = vnorm(v3((float)cp->hd.where.m[0][k], -(float)cp->hd.where.m[1][k],
					    (float)cp->hd.where.m[2][k]), v3(k == 0, k == 1, k == 2));

		b->half = v3((float)cp->ap.carCos->colBox.vx, (float)cp->ap.carCos->colBox.vy,
			     (float)cp->ap.carCos->colBox.vz);

		if (sCarPrevFrame[c] == FrameCnt)
			b->vel = v3(sCarVelCache[c][0], sCarVelCache[c][1], sCarVelCache[c][2]);
		else if (sCarPrevFrame[c] >= FrameCnt - 4 && sCarPrevFrame[c] < FrameCnt)
		{
			/* last seen a few ticks ago (a hit cooldown, the car out of range): the average speed since */
			float inv = 1.0f / (float)(FrameCnt - sCarPrevFrame[c]);

			b->vel = v3((pos.x - sCarPrev[c][0]) * inv, (pos.y - sCarPrev[c][1]) * inv, (pos.z - sCarPrev[c][2]) * inv);
		}
		else
			b->vel = v3(0, 0, 0);

		sCarVelCache[c][0] = b->vel.x;
		sCarVelCache[c][1] = b->vel.y;
		sCarVelCache[c][2] = b->vel.z;

		/* the drawn orientation: drawCarMat = where.m with x and z negated (UpdateCarDrawMatrix), into the y-down frame */
		for (k = 0; k < 3; k++)
			b->rc[k] = vnorm(v3(-(float)cp->hd.where.m[0][k], (float)cp->hd.where.m[1][k], -(float)cp->hd.where.m[2][k]),
					 v3(k == 0, k == 1, k == 2));

		b->mesh = GetCarMesh(cp);

		if (b->mesh == NULL)
			BuildCarHull(b);

		sCarPrev[c][0] = pos.x;
		sCarPrev[c][1] = pos.y;
		sCarPrev[c][2] = pos.z;
		sCarPrevFrame[c] = FrameCnt;
	}
}

static void GatherCars(void)
{
	GatherCarsAt(sP[J_ROOT]);
}

static V3 CarToLocal(const CarBox* b, V3 p)
{
	V3 d = vsub(p, b->c);

	return v3(vdot(d, b->rc[0]), vdot(d, b->rc[1]), vdot(d, b->rc[2]));
}

static V3 CarToWorld(const CarBox* b, V3 q)
{
	return vadd(b->c, vadd(vmul(b->rc[0], q.x), vadd(vmul(b->rc[1], q.y), vmul(b->rc[2], q.z))));
}

static V3 CarDirToWorld(const CarBox* b, V3 n)
{
	return vadd(vmul(b->rc[0], n.x), vadd(vmul(b->rc[1], n.y), vmul(b->rc[2], n.z)));
}

/* push p (a sphere of radius r) out of a convex plane-set along the face of
 * least penetration. Returns 1 and the outward unit normal when it was inside. */
static int PushOutOfHull(V3* p, float r, const Hull* h, V3* normal)
{
	float best = 1e9f;
	int k, bestK = -1;

	for (k = 0; k < h->n; k++)
	{
		float pen = h->off[k] + r - vdot(h->nrm[k], *p);

		if (pen <= 0.0f)
			return 0;	/* outside this plane: separated */

		if (pen < best)
		{
			best = pen;
			bestK = k;
		}
	}

	if (bestK < 0)
		return 0;

	*normal = h->nrm[bestK];
	*p = vadd(*p, vmul(h->nrm[bestK], best));
	return 1;
}

/* both convex pieces of a car (union): the first one that holds the joint */
static int PushOutOfBox(V3* p, float r, const CarBox* b, V3* normal)
{
	return PushOutOfHull(p, r, &b->piece[0], normal) || PushOutOfHull(p, r, &b->piece[1], normal);
}

/* Push a sphere (centre *p, radius r) out of car b and return the outward contact normal.
 * `prev` is where the sphere was one tick ago: with the car's own motion that is a swept path
 * relative to the car, so a car that crosses the body in one tick still touches it, at its
 * leading face, instead of skipping over it. The pushed position is on the car as it is NOW
 * (carried along with it). Cars without a mesh use the box hulls, static. */
static int PushOutOfCar(V3* p, V3 prev, float r, const CarBox* b, V3* normal)
{
	V3 qo, nl;

	/* collision skin: inflate the collider by RD_CAR_MARGIN of its largest half extent */
	r += RD_CAR_MARGIN * fmaxf(b->half.x, fmaxf(b->half.y, b->half.z));

	if (b->mesh != NULL)
	{
		V3 q1 = CarToLocal(b, *p);
		V3 q0 = CarToLocal(b, vadd(prev, b->vel));	/* the car stood b->vel behind where it is now */

		if (!MeshSweep(b->mesh, q0, q1, r, &qo, &nl))
			return 0;

		*p = CarToWorld(b, qo);
		*normal = vnorm(CarDirToWorld(b, nl), v3(0, -1, 0));
		return 1;
	}

	return PushOutOfBox(p, r, b, normal);
}

/* pull the hip-foot (or shoulder-hand) separation toward the one a limb with
 * interior angle `deg` at its middle joint would have */
static void ToneBend(int a, int m, int c, int deg, float tone)
{
	float l1 = sLen[m];	/* a -> m */
	float l2 = sLen[c];	/* m -> c */
	float rad = (float)deg * 3.14159265f / 180.0f;
	float d = sqrtf(l1 * l1 + l2 * l2 - 2.0f * l1 * l2 * cosf(rad));

	SolveDistanceSoft(a, c, d, RD_TONE_STRENGTH * tone);
}

#include "blood.h"

/* ------------------------------------------------------------------ */
/* Simulation step                                                     */
/* ------------------------------------------------------------------ */

static void BodyAxes(V3* fwd, V3* down, V3* latL)
{
	M3 F = BodyFrame(sP);

	*fwd = vnorm(m3_apply(&F, sFwdC), v3(0, 0, 1));
	*down = vnorm(vsub(sP[J_HIPS], sP[J_JOINT_1]), v3(0, 1, 0));
	*latL = vnorm(vsub(sP[J_LSHOULDER], sP[J_RSHOULDER]), v3(1, 0, 0));
}

#include "active.h"
#include "stumble.h"

/* ---- energy audit / guard ----------------------------------------------
 * Internal constraints and friction cannot add momentum to the body. Only a car hit, a wall bounce,
 * the physgun, a queued push, a bail-out or the ground (an upward bounce) can. Each tick the centre
 * of mass velocity is compared with what it was after integration: a horizontal gain, or an upward
 * speed no bounce explains, is a solver artefact (the "flying" ragdoll), so it is removed from the
 * whole body and logged with the stages whose centre-of-mass shifts caused it. */
#define RD_AUD_N		6
#define RD_GUARD_HORIZ		0.3f	/* units/tick of unexplained horizontal centre-of-mass gain allowed */
#define RD_GUARD_UP		3.0f	/* upward centre-of-mass speed allowed on top of the bounce when touching */
#define RD_GUARD_UP_AIR		0.5f	/* ... and when nothing touches (ballistic) */
static V3 sAud[RD_AUD_N];	/* this tick's centre-of-mass shift per stage, world units */
static const char* const kAudName[RD_AUD_N] = { "distance", "cluster", "joints", "tone", "muscles", "ground/car/wall" };
static int sGuardLogs, sGuardLoggedFor = -1;

static V3 ComPos(void)
{
	V3 c = v3(0, 0, 0);
	float m = 0.0f;
	int i;

	for (i = 0; i < RD_NJ; i++)
	{
		float w = 1.0f / sInvMass[i];

		c = vadd(c, vmul(sP[i], w));
		m += w;
	}

	return vmul(c, 1.0f / m);
}

static V3 ComVel(const V3* v)
{
	V3 c = v3(0, 0, 0);
	float m = 0.0f;
	int i;

	for (i = 0; i < RD_NJ; i++)
	{
		float w = 1.0f / sInvMass[i];

		c = vadd(c, vmul(v[i], w));
		m += w;
	}

	return vmul(c, 1.0f / m);
}

#define AUD_BEGIN()	V3 audC0 = ComPos()
#define AUD_END(slot)	sAud[slot] = vadd(sAud[slot], vsub(ComPos(), audC0))


static void Step(void)
{
	int i, j, it;
	float ground[RD_NJ];
	int touching[RD_NJ];
	float impact[RD_NJ];
	float loudest = 0.0f;
	float carLoud = 0.0f;
	int carJoint = -1, loudJoint = -1;
	V3 fwd, down, latL;
	V3 velPre[RD_NJ];
	float tone;
	V3 velDamped[RD_NJ];
	int fresh[RD_NJ];
	V3 hitN[RD_NJ];
	int hitBox[RD_NJ];
	int wallBox[RD_NJ];
	V3 wallN[RD_NJ];
	V3 hitV[RD_NJ];
	int hitSet[RD_NJ];

	int pushed = sPendOn;
	V3 comVelPre;

	/* a joint held by the physgun: remember where it started this tick */
	int held = (sHoldJoint >= 0 && FrameCnt - sHoldFrame <= 2);
	V3 holdOld = held ? sP[sHoldJoint] : v3(0, 0, 0);

	if (held)
		sThrownUntil = FrameCnt + 600;	/* physgun flings are not capped (NaN / inf still reset below) */

	/* angular damping: bleed each joint's velocity relative to its parent */
	for (i = 0; i < RD_NJ; i++)
		velDamped[i] = vsub(sP[i], sQ[i]);

	for (i = 1; i < RD_NJ; i++)
	{
		V3 vp = velDamped[kPrev[i]];
		float k = (i >= J_LELBOW && i != J_HIPS && i != J_RHIP && i != J_LHIP && i != J_RSHOULDER) ? RD_ANG_DAMP_DISTAL : RD_ANG_DAMP;

		velDamped[i] = vadd(vp, vmul(vsub(velDamped[i], vp), 1.0f - k));
	}

	for (i = 0; i < RD_NJ; i++)
	{
		V3 v = vmul(velDamped[i], FrameCnt < sBailGraceUntil ? 1.0f : RD_DAMPING);

		sQ[i] = sP[i];
		sP[i] = vadd(sP[i], v);
		sP[i].y += RD_GRAVITY * (float)sSetGravityPct / 100.0f;
		touching[i] = 0;
		impact[i] = sP[i].y - sQ[i].y;	/* downward speed this tick */
		velPre[i] = vsub(sP[i], sQ[i]);
		hitBox[i] = -1;
		wallBox[i] = -1;
		hitSet[i] = 0;
		fresh[i] = 0;
	}

	/* queued test pushes / launches: a velocity change on the whole body, strongest
	 * on the trunk, with the upper body pushed a little harder than the legs so it
	 * tumbles, plus an optional spin about the vertical through the pelvis */
	if (sPendOn)
	{
		for (i = 0; i < RD_NJ; i++)
		{
			V3 r = vsub(sP[i], sP[J_ROOT]);
			V3 dv = sPendPush;	/* plain linear impulse: identical on every joint, no tumble torque */

			dv = vadd(dv, vmul(vcross(v3(0, -1, 0), r), sPendSpin * 0.01f));
			sQ[i] = vsub(sQ[i], dv);
			velPre[i] = vadd(velPre[i], dv);
		}

		sPendPush = v3(0, 0, 0);
		sPendSpin = 0.0f;
		sPendOn = 0;
	}

	comVelPre = ComVel(velPre);
	memset(sAud, 0, sizeof(sAud));

	GatherCars();
	ScanWalls(sP[J_ROOT]);

	tone = sSetTone ? 1.0f - (float)sToneAge / (float)RD_TONE_TICKS : 0.0f;

	if (tone < 0.0f)
		tone = 0.0f;

	sToneAge++;
	StumbleBalance();
	ActiveTick();

	for (i = 0; i < RD_NJ; i++)
		ground[i] = GroundY(&sP[i]);

	for (it = 0; it < RD_ITERATIONS; it++)
	{
		if (held)
			sP[sHoldJoint] = sHoldTarget;

		{
			AUD_BEGIN();

			for (i = 1; i < RD_NJ; i++)
				SolveDistance(kPrev[i], i, sLen[i]);

			AUD_END(0);
		}

		{
			AUD_BEGIN();

			for (i = 0; i < RD_NCLUSTER; i++)
				for (j = i + 1; j < RD_NCLUSTER; j++)
					SolveDistance(kCluster[i], kCluster[j], sClusterD[i][j]);

			AUD_END(1);
		}

		{
			AUD_BEGIN();

			BodyAxes(&fwd, &down, &latL);
			SolveJoints(fwd, down, latL);
			AUD_END(2);
		}

		/* muscle tone: nudge knees and elbows toward a relaxed flexed pose */
		if (tone > 0.0f)
		{
			AUD_BEGIN();

			ToneBend(J_LHIP, J_LKNEE, J_LFOOT, RD_TONE_KNEE_DEG, tone);
			ToneBend(J_RHIP, J_RKNEE, J_RFOOT, RD_TONE_KNEE_DEG, tone);
			ToneBend(J_LSHOULDER, J_LELBOW, J_LHAND, RD_TONE_ELBOW_DEG, tone);
			ToneBend(J_RSHOULDER, J_RELBOW, J_RHAND, RD_TONE_ELBOW_DEG, tone);
			AUD_END(3);
		}

		/* active muscles toward a target pose (active.h) + stumble foot IK & arm leverage */
		{
			AUD_BEGIN();

			ActiveMuscles(fwd, down, latL);
			StumbleSolveIK(fwd, down, latL);
			AUD_END(4);
		}

		/* bone lengths last so they leave the iteration exact */
		{
			AUD_BEGIN();

			for (i = 1; i < RD_NJ; i++)
				SolveDistance(kPrev[i], i, sLen[i]);

			AUD_END(0);
		}

		for (i = 0; i < RD_NJ; i++)
		{
			float lim = ground[i] - ((i == J_LTOE || i == J_RTOE || i == J_LFOOT || i == J_RFOOT) ? 0.0f : RD_LIMB_THICKNESS);

			if (sP[i].y > lim)
			{
				sP[i].y = lim;
				touching[i] = 1;
			}
		}

		/* cars: push joints out of the nearby boxes */
		for (i = 0; i < RD_NJ; i++)
		{
			int b;

			for (b = 0; b < sNumBoxes; b++)
			{
				V3 n;

				if (PushOutOfCar(&sP[i], sQ[i], RD_LIMB_THICKNESS, &sBoxes[b], &n))
				{
					hitBox[i] = b;
					hitN[i] = n;
				}
			}
		}

		/* scenery: keep joints out of walls, sweep fast ones */
		if (sWallN > 0)
		{
			for (i = 0; i < RD_NJ; i++)
			{
				V3 wn;
				int wb;

				if (ground[i] - sP[i].y > RD_WALL_HEIGHT && ground[i] - sQ[i].y > RD_WALL_HEIGHT)
					continue;

				if (WallPush(&sP[i], sQ[i], RD_LIMB_THICKNESS, &wn, &wb))
				{
					wallBox[i] = wb;
					wallN[i] = wn;
				}
			}
		}
	}

	if (held)
	{
		sP[sHoldJoint] = sHoldTarget;
		sQ[sHoldJoint] = holdOld;
	}

	/* walls: reflect the part of the velocity going into the wall, rub the rest */
	for (i = 0; i < RD_NJ; i++)
	{
		V3 v, n;
		float vn;

		if (wallBox[i] < 0)
			continue;

		n = wallN[i];
		v = vsub(sP[i], sQ[i]);
		vn = vdot(v, n);

		if (wallBox[i] >= 0 && sWallLoggedFor != sDownFrame)
		{
			const int* w = &sWall[wallBox[i] * 6];

			sWallLoggedFor = sDownFrame;
			jer_log("ragdoll: first wall hit: joint=%d box=(%d,%d half %d,%d theta=%d flags=%d) into-wall speed=%d (cell objects, model id not exposed by CellScanBoxes)\n",
				i, w[0], w[1], w[2], w[3], w[4], w[5], (int)(-vn));
		}

		/* the push-out itself is a position jump that verlet reads as speed: never let a wall
		 * contact speed a joint up beyond what it came in with */
		{
			float vl = vlen(v), pl = vlen(velPre[i]) + 2.0f;

			if (vl > pl)
			{
				v = vmul(v, pl / vl);
				vn = vdot(v, n);
				sQ[i] = vsub(sP[i], v);
			}
		}

		if (vn < 0.0f)
		{
			v = vsub(v, vmul(n, vn));
			v = vmul(v, RD_WALL_KEEP);
			if (-vn > RD_BOUNCE_MIN)
				v = vadd(v, vmul(n, -vn * RD_WALL_BOUNCE));
			sQ[i] = vsub(sP[i], v);
		}
	}

	/* cars: a hit joint takes the car's velocity (plus its own sliding, with
	 * friction, and no motion into the car) */
	for (i = 0; i < RD_NJ; i++)
	{
		V3 rel, nv;
		float rn, gain;

		if (hitBox[i] < 0)
			continue;

		rel = vsub(velPre[i], sBoxes[hitBox[i]].vel);
		rn = vdot(rel, hitN[i]);
		gain = (rn < 0.0f) ? RD_CAR_IMPACT_GAIN * (float)sSetCarForce / 100.0f : 1.0f;	/* only a closing contact is kicked: a joint already leaving just matches the car, so overlap ticks cannot keep adding 1.6x its speed */

		if (rn < 0.0f)
		{
			rel = vsub(rel, vmul(hitN[i], rn));	/* remove the part going into the car */

			if (-rn > carLoud)
			{
				carLoud = -rn;
				carJoint = i;
			}

			if (-rn > RD_BOUNCE_MIN)
				rel = vadd(rel, vmul(hitN[i], -rn * ((float)sSetBouncePct / 100.0f)));
		}

		if (rn >= 0.0f && hitN[i].y > -0.6f)
		{
			/* not closing, and not lying on a roof or bonnet: the car must not drag the body along (that glued
			 * it to the car that hit it). Keep the body's own velocity; only a car surface moving outward
			 * faster than the body pushes it, so a car overtaking a lagging limb sweeps it clear. */
			float cn = vdot(sBoxes[hitBox[i]].vel, hitN[i]);

			nv = velPre[i];

			if (rn >= 0.0f && vdot(nv, hitN[i]) < cn)
				nv = vadd(nv, vmul(hitN[i], cn - vdot(nv, hitN[i])));
		}
		else
		{
			/* lying on the car: a light grip only, so a body on the bonnet slides off as the car moves or brakes
			 * instead of riding it */
			rel = vmul(rel, (rn >= 0.0f) ? RD_CAR_REST_KEEP : 1.0f - RD_CAR_FRICTION);
			nv = vadd(vmul(sBoxes[hitBox[i]].vel, RD_CAR_TRANSFER * gain), rel);
		}

		if (vlen(nv) > RD_VEL_CLAMP)
			nv = vmul(vnorm(nv, v3(0, 0, 0)), RD_VEL_CLAMP);

		sQ[i] = vsub(sP[i], nv);
		hitV[i] = nv;
		hitSet[i] = 1;
	}

	/* the contact joints whip their neighbours: 1 bone away takes half of the change, 2 bones a quarter
	 * (scaled up for lighter segments) */
	for (i = 0; i < RD_NJ; i++)
	{
		if (!hitSet[i])
			continue;

		for (j = 0; j < RD_NJ; j++)
		{
			int d;
			float f;
			V3 cv;

			if (hitSet[j])
				continue;

			d = BoneDist(i, j);

			if (d != 1 && d != 2)
				continue;

			f = (d == 1 ? 0.5f : 0.25f) * powf(5.0f / JointMassPct(j), 0.25f);

			if (f > 0.6f)
				f = 0.6f;

			cv = vsub(sP[j], sQ[j]);
			sQ[j] = vsub(sP[j], vadd(cv, vmul(vsub(hitV[i], cv), f)));
		}
	}

	PlayCarImpact(carLoud);

	/* blood: a car's hit, a hard landing, then smears while the body slides */
	if (sSetBlood)
	{
		if (carJoint >= 0 && carLoud >= BL_CAR_MIN)
			BloodBurst(sP[carJoint], sBoxes[hitBox[carJoint]].vel, carLoud);
		else if (loudJoint >= 0 && loudest >= BL_GROUND_MIN)
			BloodBurst(sP[loudJoint], v3(0, 0, 0), loudest * 0.6f);

		for (i = 0; i < RD_NJ; i++)
		{
			if (touching[i] && (i <= J_NECK || i == J_HIPS || i == J_HEAD))
			{
				float sp = sqrtf((sP[i].x - sQ[i].x) * (sP[i].x - sQ[i].x) + (sP[i].z - sQ[i].z) * (sP[i].z - sQ[i].z));

				BloodSmear(sP[i], sp);
				break;
			}
		}
	}

	/* impact sound: a joint that newly reached the ground while moving fast */
	for (i = 0; i < RD_NJ; i++)
	{
		if (touching[i] && !sTouchPrev[i] && impact[i] > 0.0f)
		{
			float sp = impact[i];
			int trunk = (i <= J_NECK || i == J_HIPS);

			if (!trunk)
				sp *= RD_SND_LIMB_SCALE;

			if (sp > loudest)
			{
				loudest = sp;
				loudJoint = i;
			}
		}

		fresh[i] = touching[i] && !sTouchPrev[i];
		sTouchPrev[i] = touching[i];
	}

	if (loudest >= RD_SND_EXTREME_MIN && sToneAge > RD_TONE_TICKS / 2)
		sToneAge = RD_TONE_TICKS / 2;	/* a hard knock: muscles tense up again */

	if (sSetSounds && sSetVolume > 0 && loudest >= RD_SND_SOFT_MIN && FrameCnt >= sSndNextFrame)
	{
		PlayImpact(loudest);
		sSndNextFrame = FrameCnt + RD_SND_COOLDOWN;
	}

	/* ground friction: bleed horizontal velocity of grounded joints, and kill
	 * any vertical velocity left over from the projection (no bounce).
	 * Per grounded joint: Coulomb-like slide decel that grows with the number of joints on the
	 * ground (a body lying flat stops quickly), per-joint jitter, a hard low-speed stick, rolling
	 * resistance against the pelvis motion, surface bumps and occasional snags. */
	{
		int nt = 0, snagJ[RD_NJ], nSnag = 0;
		float decelScale, rough = (float)sSetRough / 100.0f;
		V3 rv = vsub(sP[J_ROOT], sQ[J_ROOT]);
		float grace = (FrameCnt < sBailGraceUntil) ? RD_BAIL_FRICTION : 1.0f;
		int bodyCell = ((int)sP[J_ROOT].x >> 5) * 7919 + ((int)sP[J_ROOT].z >> 5);	/* ONE cell for the whole body: a per-joint cell flipped the jitter/bump draws between joints across 32-unit cell edges, dragging limbs unequally = random slide / twist */

		for (i = 0; i < RD_NJ; i++)
			nt += touching[i];

		decelScale = RD_DECEL_BASE + RD_DECEL_PER_JOINT * (float)(nt > RD_DECEL_JOINT_CAP ? RD_DECEL_JOINT_CAP : nt);

		for (i = 0; i < RD_NJ; i++)
		{
			float sfFric, sfBounce, jit;
			int sfId, cell;
			float tx, tz, sp;

			if (!touching[i])
				continue;

			SurfaceAt(&sP[i], &sfFric, &sfBounce, &sfId);
			sfFric *= RD_FRICTION_SCALE;

			if (sSurfLoggedFor != sDownFrame)
			{
				sSurfLoggedFor = sDownFrame;
				jer_log("ragdoll: ground surface id=%d friction x%.2f bounce x%.2f roughness %.2f\n", sfId, (double)sfFric, (double)sfBounce, (double)sSurfRough);
			}

			cell = bodyCell;
			jit = 1.0f + RD_JITTER * (2.0f * Hash01(0, cell, FrameCnt, 1) - 1.0f);	/* same for every joint: per-joint noise made limbs drag unequally and twist the body */

			tx = sP[i].x - sQ[i].x;
			tz = sP[i].z - sQ[i].z;
			sp = sqrtf(tx * tx + tz * tz);

			if (sp > 1e-4f)
			{
				float decel = (RD_SLIDE_DECEL * decelScale + RD_MU * RD_GRAVITY * (float)sSetGravityPct / 100.0f) * sfFric * jit * grace;
				float k = sp * RD_GROUND_FRICTION / (sfFric * jit);
				float k2 = sp - decel;
				float rx, rz;

				k = (k2 > k) ? k2 : k;

				if (sp < RD_STICK_SPEED * sfFric && grace >= 1.0f)
					k = sp * RD_STICK_KEEP;

				if (k < 0.0f)
					k = 0.0f;

				tx *= k / sp;
				tz *= k / sp;

				/* rolling resistance: lose some of the motion relative to the pelvis */
				if (i != J_ROOT)
				{
					rx = tx - rv.x; rz = tz - rv.z;
					tx -= rx * RD_ROLL_RESIST * sfFric;
					tz -= rz * RD_ROLL_RESIST * sfFric;
				}

				/* bumps: a sideways wobble of the slide and a little hop, scaled by speed and roughness */
				if (sp > 2.0f)
				{
					/* one random draw for the whole body (joint key 0): independent per-joint kicks
					 * every tick were the spaz / twist; a shared one just jostles the body */
					float hb = Hash01(0, cell, FrameCnt, 2), hl = Hash01(0, cell, FrameCnt, 3) - 0.5f;
					float r = sSurfRough * rough, side = hl * 0.04f * r * sp;
					float nx = -tz / sp * side, nz = tx / sp * side;

					tx += nx;
					tz += nz;

					if (hb > 0.6f)
						sP[i].y -= (RD_BUMP_MIN + (RD_BUMP_MAX - RD_BUMP_MIN) * Hash01(0, cell, FrameCnt, 4)) * r * 0.5f;
				}

				/* snag: a sliding joint catches, most of its speed is gone and the body pivots on it */
				if (sp > RD_SNAG_SPEED && grace >= 1.0f && vlen(rv) > RD_SNAG_SPEED * 0.5f)	/* only while the BODY is sliding: a flailing limb on a resting body must not snag and pop its neighbours into the air */
				{
					float p = RD_SNAG_PROB * (sp > 10.0f ? (sp > 15.0f ? 1.5f : sp / 10.0f) : sp / 10.0f) * sSurfRough * rough;

					if (Hash01(i, cell, FrameCnt, 5) < p)
					{
						tx *= 1.0f - RD_SNAG_KILL;
						tz *= 1.0f - RD_SNAG_KILL;
						snagJ[nSnag++] = i;

						if (sSnagLoggedFor != sDownFrame)
						{
							sSnagLoggedFor = sDownFrame;
							sSnagLogs = 0;
						}

						if (sSnagLogs < 4)
						{
							sSnagLogs++;
							jer_log("ragdoll: snag joint=%d speed=%d surface=%d\n", i, (int)sp, sfId);
						}
					}
				}

				sQ[i].x = sP[i].x - tx;
				sQ[i].z = sP[i].z - tz;
			}

			if (fresh[i] && impact[i] > RD_BOUNCE_MIN)
				sQ[i].y = sP[i].y + ((float)sSetBouncePct / 100.0f) * sfBounce * impact[i];	/* leaves upwards at e * impact speed */
			else
				sQ[i].y = sP[i].y;
		}

		/* a snag pops the joint's neighbours up a little so the body tumbles around it */
		for (j = 0; j < nSnag; j++)
		{
			int sj = snagJ[j], q;

			for (q = 0; q < RD_NJ; q++)
				if (q != sj && (kPrev[q] == sj || kPrev[sj] == q))
					sQ[q].y = sP[q].y + RD_SNAG_POP;
		}
	}

	if (held)
	{
		/* the pin wins over friction, so a thrown body leaves with the hand's velocity */
		sP[sHoldJoint] = sHoldTarget;
		sQ[sHoldJoint] = holdOld;
	}

	/* bail speed trace: car vs pelvis displacement per tick */
	if (FrameCnt < sBailTrackUntil && sBailTrackCar >= 0 && (FrameCnt % 5) == 0)
	{
		CAR_DATA* tc = &car_data[sBailTrackCar];
		float cx = (float)tc->hd.where.t[0], cz = (float)tc->hd.where.t[2];
		float cs = 0.0f, ps = vlen(vsub(sP[J_ROOT], sQ[J_ROOT]));
		int nt = 0, ti;

		for (ti = 0; ti < RD_NJ; ti++)
			nt += touching[ti];


		if (sBailTrackPrevFrame > 0 && FrameCnt > sBailTrackPrevFrame)
		{
			float dx = cx - sBailTrackPrev[0], dz = cz - sBailTrackPrev[2];
			cs = sqrtf(dx * dx + dz * dz) / (float)(FrameCnt - sBailTrackPrevFrame);
		}
		sBailTrackPrev[0] = cx; sBailTrackPrev[2] = cz; sBailTrackPrevFrame = FrameCnt;
		jer_log("bail speed track: car=%d pelvis=%d ground=%d\n", (int)cs, (int)ps, nt);
	}

	/* energy guard (see the audit block above Step) */
	{
		int hitExt = held || FrameCnt < sBailGraceUntil || FrameCnt < sThrownUntil;
		int ext = hitExt || pushed;
		int nt3 = 0;

		for (i = 0; i < RD_NJ; i++)
		{
			nt3 += touching[i];

			if (hitSet[i] || wallBox[i] >= 0 || hitBox[i] >= 0)
			{
				ext = 1;
				hitExt = 1;
			}
		}

		if (StumbleBalancing())
		{
			StumblePostStep(comVelPre, hitExt);
			ext = 1;
		}

		if (!ext)
		{
			V3 vel[RD_NJ], cv, rem = v3(0, 0, 0);
			float gh, up, allowUp, impMax = 0.0f;

			for (i = 0; i < RD_NJ; i++)
			{
				vel[i] = vsub(sP[i], sQ[i]);

				if (fresh[i] && impact[i] > impMax)
					impMax = impact[i];
			}

			cv = ComVel(vel);
			gh = sqrtf((cv.x - comVelPre.x) * (cv.x - comVelPre.x) + (cv.z - comVelPre.z) * (cv.z - comVelPre.z));

			if (gh > RD_GUARD_HORIZ)
			{
				float k = (gh - RD_GUARD_HORIZ) / gh;

				rem.x = (cv.x - comVelPre.x) * k;
				rem.z = (cv.z - comVelPre.z) * k;
			}

			/* upward (negative y) centre-of-mass speed: the bounce explains some of it while touching,
			 * nothing explains it in the air beyond what it already had */
			up = -cv.y;
			allowUp = (nt3 > 0 ? RD_GUARD_UP + (float)sSetBouncePct / 100.0f * impMax : RD_GUARD_UP_AIR) + (comVelPre.y < 0.0f ? -comVelPre.y : 0.0f);

			if (up > allowUp)
				rem.y = -(up - allowUp);

			if (rem.x != 0.0f || rem.y != 0.0f || rem.z != 0.0f)
			{
				for (i = 0; i < RD_NJ; i++)
					sQ[i] = vadd(sQ[i], rem);

				if (sGuardLoggedFor != sDownFrame)
				{
					sGuardLoggedFor = sDownFrame;
					sGuardLogs = 0;
				}

				if (sGuardLogs < 12)
				{
					int k;

					sGuardLogs++;
					jer_log("ragdoll: energy guard removed com gain (%d,%d,%d)/10 touching=%d comVel=(%d,%d,%d) pre=(%d,%d,%d)\n",
						(int)(rem.x * 10.0f), (int)(rem.y * 10.0f), (int)(rem.z * 10.0f), nt3,
						(int)cv.x, (int)cv.y, (int)cv.z, (int)comVelPre.x, (int)comVelPre.y, (int)comVelPre.z);

					for (k = 0; k < 5; k++)
						if (vlen(sAud[k]) > 0.3f)
							jer_log("ragdoll:   stage %s moved the com by (%d,%d,%d)/10\n", kAudName[k],
								(int)(sAud[k].x * 10.0f), (int)(sAud[k].y * 10.0f), (int)(sAud[k].z * 10.0f));
				}
			}
		}
	}

	/* settled: every joint nearly at rest */
	{
		float mv = 0.0f;

		for (i = 0; i < RD_NJ; i++)
		{
			float l = vlen(vsub(sP[i], sQ[i]));

			if (l > mv)
				mv = l;
		}

		sSettle = (mv < ((sStmDown && sB == &sBodies[0]) ? RD_SETTLE_SPEED / STM_SETTLE_MUL : RD_SETTLE_SPEED) && !held) ? sSettle + 1 : 0;

		{
			int nt2 = 0, grace2 = (FrameCnt < sBailGraceUntil);

			for (i = 0; i < RD_NJ; i++)
				nt2 += touching[i];

			if (!held && !grace2)
			{
				if (sSettle >= RD_SLEEP_TICKS && sActStr <= 0.0f)
				{
					/* asleep: no velocity at all, so nothing can build up from solver residue */
					for (i = 0; i < RD_NJ; i++)
						sQ[i] = sP[i];
				}
				else if (mv < RD_REST_SPEED && nt2 >= 3)
				{
					/* resting on the ground: bleed the leftover motion */
					for (i = 0; i < RD_NJ; i++)
						sQ[i] = vsub(sP[i], vmul(vsub(sP[i], sQ[i]), RD_REST_KEEP));
				}
			}

			/* blow-up guard: no joint may move faster than the cap (NaN / inf reset to still) */
			{
				float cap = grace2 ? RD_BAIL_CLAMP : RD_SPEED_CAP;	/* the bail grace used to be uncapped: solver spikes flew the body off */

				for (i = 0; i < RD_NJ; i++)
				{
					V3 dv = vsub(sP[i], sQ[i]);
					float l = vlen(dv);

					if (!(l == l) || l > 1e6f)
						sQ[i] = sP[i];
					else if (l > cap && FrameCnt >= sThrownUntil)
						sQ[i] = vsub(sP[i], vmul(dv, cap / l));
				}
			}
		}
	}
}

/* publish the solved pose as per-bone orientations for this ped.
 *
 * Orientations are expressed RELATIVE TO THE ANIMATION captured when the ragdoll
 * switched on (the engine's own accumulated bone matrices), so no assumption about
 * the engine's axis/handedness conventions is needed: with nothing moved, the
 * output is exactly the animated pose. B is the rotation of the body frame since
 * capture; each bone then swings from its captured segment direction to the
 * current one. */
static void PublishPose(void)
{
	M3 Fnow = BodyFrame(sP);
	M3 FcT = m3_transpose(&sFcap);
	M3 B = m3_mul(&Fnow, &FcT);
	M3 FrestT = m3_transpose(&sFrestWorld);
	M3 Bold = m3_mul(&Fnow, &FrestT);
	M3 Oref = m3_mul(&Bold, &sRdir);
	V3 pred[RD_NB];
	float maxErr = 0.0f;
	int i;

	pred[0] = sP[J_ROOT];

	for (i = 1; i < RD_NJ; i++)
	{
		V3 d = vsub(sP[i], sP[kPrev[i]]);
		M3 Oi;
		short out[9];
		int k;

		if (sHaveA)
		{
			M3 base = m3_mul(&B, &sAcap[i]);
			V3 dc = m3_apply(&B, sDcap[i]);

			Oi = base;

			if (vlen(dc) > 1e-3f && vlen(d) > 1e-3f)
			{
				M3 arc = m3_arc(vnorm(dc, v3(0, 1, 0)), vnorm(d, v3(0, 1, 0)));

				Oi = m3_mul(&arc, &base);
			}
		}
		else
		{
			V3 r = m3_apply(&Oref, sOff[i]);

			Oi = Oref;

			if (vlen(r) > 1e-3f && vlen(d) > 1e-3f)
			{
				M3 arc = m3_arc(vnorm(r, v3(0, 1, 0)), vnorm(d, v3(0, 1, 0)));

				Oi = m3_mul(&arc, &Oref);
			}
		}

		for (k = 0; k < 9; k++)
		{
			float f = Oi.m[k / 3][k % 3] * 4096.0f;

			if (f > 32767.0f) f = 32767.0f;
			if (f < -32768.0f) f = -32768.0f;
			out[k] = (short)(f >= 0.0f ? f + 0.5f : f - 0.5f);
		}

		/* what the engine will draw: the joint chain built from these matrices */
		pred[i] = vadd(pred[kPrev[i]], m3_apply(&Oi, sOff[i]));

		{
			float e = vlen(vsub(pred[i], sP[i]));

			if (e > maxErr)
				maxErr = e;
		}

		ActiveNotePublished(i, out);
		jer_anim_set_bone_matrix(sPed, i, out);
	}

	if (sPubLogs < 4)
	{
		float capErr = 0.0f;

		for (i = 0; i < RD_NJ; i++)
		{
			float e = vlen(vsub(sP[i], sCapP[i]));

			if (e > capErr)
				capErr = e;
		}

		sPubLogs++;
		jer_log("ragdoll: pose check #%d (%s): drawn-chain vs sim max err=%d, sim vs captured animated pose max err=%d\n",
			sPubLogs, sHaveA ? "relative-to-animation" : "rest-frame fallback", (int)maxErr, (int)capErr);
	}
}

static void Stop(const char* why)
{
	void* gone = sPed;

	if (sState == RD_ACTIVE && sPed != NULL)
		ActiveBeginBlendOut(sPed, why);

	if (sState != RD_IDLE)
		jer_log("ragdoll: off (%s)\n", why);

	if (sState == RD_ACTIVE && sPed != NULL)
		((LPPEDESTRIAN)sPed)->frame1 = 0;

	StumbleCancel();
	sState = RD_IDLE;
	sPed = NULL;
	sMovePed = NULL;
	sPuppet = NULL;
	sHoldJoint = -1;
	sLastStepFrame = -1;
	sHitTriggered = 0;
	sHitPending = 0;
	sPendOn = 0;
	sPendPush = v3(0, 0, 0);
	sPendSpin = 0.0f;
	sSettle = 0;
	sFrozen = 0;

	/* only this body's overrides: the others keep theirs */
	if (gone != NULL)
		jer_anim_clear_bone_matrices_ped(gone);

	/* a civilian's body goes back to pristine: the next one to use the slot starts from nothing */
	if (sB != &sBodies[0] && sB != &sBodies[1])
		BodyReset(sB);
}

static int PlayerOnFoot(void);

/* Is this the player's own ped? padId alone is NOT enough (ambient peds have
 * padId 0 too), and the player's moved/drawn ped is not always player[0].pPed
 * for a custom character. The player's ped is a model ped whose position is
 * exactly the one the engine copied into player[0].pos, or pPed itself. Only
 * used to LATCH the pointers when the ragdoll switches on; after that the
 * latched pointer is compared. */
static int IsPlayerPedNow(LPPEDESTRIAN p)
{
	if (sPuppet != NULL)
		return (void*)p == sPuppet;	/* a puppet ragdoll stands in for the player ped */

	if (p == NULL || p->padId != 0 || p->pedType > OTHER_MODEL)
		return 0;

	if ((void*)p == (void*)player[0].pPed)
		return 1;

	return p->position.vx == player[0].pos[0] && p->position.vz == player[0].pos[2];
}

RagdollState ragdoll_get_state(void)
{
	sB = &sBodies[0];
	return (sState == RD_IDLE) ? RAGDOLL_NONE : RAGDOLL_FULL;
}

void ragdoll_set_state(RagdollState want)
{
	sB = &sBodies[0];

	switch (want)
	{
	case RAGDOLL_FULL:
		if (sState == RD_IDLE && !sSetDebugManual && sCause != NULL &&
		    (strcmp(sCause, "toggle-key") == 0 || strcmp(sCause, "toggle-pad") == 0 || strcmp(sCause, "push") == 0 ||
		     strcmp(sCause, "push-key") == 0 || strcmp(sCause, "companion") == 0 || strcmp(sCause, "menu-launch") == 0))
		{
			sCause = NULL;	/* manual triggers only work with the debug row on */
			break;
		}

		if (sState == RD_IDLE && sSetEnabled && PlayerOnFoot())
		{
			sPed = NULL;
			sMovePed = NULL;
			sStartSpeed = player[0].pPed->speed;
			sStartDir = player[0].pPed->dir.vy;
			sState = RD_WANT_OFFSETS;
			sLastMoveFrame = FrameCnt;
			jer_log("ragdoll: start cause=%s pos=(%d,%d,%d) speed=%d pad=%04x\n", sCause ? sCause : "other",
				player[0].pPed->position.vx, player[0].pPed->position.vy, player[0].pPed->position.vz,
				player[0].pPed->speed, (unsigned int)Pads[0].mapped);
			sCause = NULL;
		}
		break;

	case RAGDOLL_NONE:
		if (sState != RD_IDLE)
			Stop("toggle");
		break;

	case RAGDOLL_SEMI:
	default:
		/* reserved: the partial (animation-blended) ragdoll is not built yet */
		jer_log("ragdoll: SEMI is reserved and not implemented - ignored\n");
		break;
	}
}

/* ------------------------------------------------------------------ */
/* Hooks                                                               */
/* ------------------------------------------------------------------ */

static int PlayerOnFoot(void)
{
	return player[0].playerCarId < 0 && player[0].pPed != NULL;
}

/* The camera follows player[].pos, which AnimatePed copies from the ped's
 * position: keep the (invisible) ped under the ragdoll's pelvis, and write the
 * player's pos too so the view tracks the body even on the frame the ped's own
 * update has not run yet. */
static void FollowCamera(LPPEDESTRIAN ped)
{
	int px = (int)sP[J_ROOT].x;
	int pz = (int)sP[J_ROOT].z;

	ped->position.vx = px;
	ped->position.vz = pz;

	if (sPuppet == NULL)
	{
		player[0].pos[0] = px;
		player[0].pos[2] = pz;
	}
}

/* ped heading as a horizontal unit vector (the direction AnimatePed walks) */
static V3 PedFwd(LPPEDESTRIAN ped)
{
	return v3((float)RSIN((ped->dir.vy - 2048) & 0xfff) / 4096.0f, 0.0f,
		  (float)RCOS((ped->dir.vy - 2048) & 0xfff) / 4096.0f);
}

/* queue a test push: a velocity change in world units / tick, optional spin */
static void QueuePush(V3 v, float spin)
{
	if (!sSetDebugManual)
		return;	/* every debug push (pad, numpad, companion, menu) needs the debug row on, idle or ragdolled */

	sPendPush = vadd(sPendPush, v);
	sPendSpin += spin;
	sPendOn = 1;

	if (sState == RD_IDLE)
	{
		if (sCause == NULL)
			sCause = "push";
		ragdoll_set_state(RAGDOLL_FULL);
	}
}

/* horizontal "forward" for pushes: away from the camera (what the player sees as
 * forward on screen), falling back to the ped's heading */
static V3 PushFwd(LPPEDESTRIAN ped)
{
	float dx = (float)(ped->position.vx - camera_position.vx);
	float dz = (float)(ped->position.vz - camera_position.vz);
	float l = sqrtf(dx * dx + dz * dz);

	if (l > 50.0f)
		return v3(dx / l, 0.0f, dz / l);

	return PedFwd(ped);
}

/* the per-tick push for a held direction: Push strength is an acceleration scale,
 * so holding a key keeps speeding the body up (hold-to-accelerate) */
#define RD_PUSH_ACCEL	0.05f	/* units / tick^2 per point of strength */
#define RD_PUSH_UP	0.15f	/* launch: has to beat gravity (1.1) */
#define RD_PUSH_SPIN	0.03f

static void HeldPush(LPPEDESTRIAN ped, int fwdAxis, int sideAxis, int up, int spin)
{
	V3 f = PushFwd(ped);
	V3 side = vcross(v3(0, 1, 0), f);	/* right of the view: x right, y DOWN, z forward -> right = down x forward (f x down was LEFT) */
	float a = (float)sSetPush * RD_PUSH_ACCEL;
	V3 v = vadd(vmul(f, a * (float)fwdAxis), vmul(side, a * (float)sideAxis));

	/* held test pushes (pad R2/L2/L1, numpad) are debug only: R2/L2/L1 are gameplay buttons and
	 * were accelerating / launching every ragdoll while held */
	if (!sSetDebugManual)
		return;

	if (up)
		v.y -= (float)sSetPush * RD_PUSH_UP;

	QueuePush(v, spin ? (float)sSetPush * RD_PUSH_SPIN : 0.0f);
}

/* keyboard test pushes (numpad), polled raw every tick and applied while held:
 * 8 forward, 2 back, 4 left, 6 right (relative to the view), 5 up, 0 spin */
static void PollPushKeys(LPPEDESTRIAN ped)
{
#ifndef PSX
	const Uint8* keys = SDL_GetKeyboardState(NULL);
	int f, sd, up, sp;

	if (keys == NULL)
		return;

	f = (keys[SDL_SCANCODE_KP_8] != 0) - (keys[SDL_SCANCODE_KP_2] != 0);
	sd = (keys[SDL_SCANCODE_KP_6] != 0) - (keys[SDL_SCANCODE_KP_4] != 0);
	up = keys[SDL_SCANCODE_KP_5] != 0;
	sp = keys[SDL_SCANCODE_KP_0] != 0;

	if (f || sd || up || sp)
	{
		/* an idle ped needs the key held for a few ticks: a brushed numpad key must not start it */
		if (sState == RD_IDLE && ++sPushHeld < 4)
			return;

		sCause = "push-key";
		HeldPush(ped, f, sd, up, sp);
		sCause = NULL;
	}
	else
		sPushHeld = 0;
#else
	(void)ped;
#endif
}

/* one-shot test commands from outside the module (anim companion): "on", "off", "toggle",
 * "push fwd|back|left|right|up|spin", "bail". Returns 1 when understood. */
int ragdoll_command(const char* cmd)
{
	LPPEDESTRIAN ped = (player[0].pPed != NULL) ? (LPPEDESTRIAN)player[0].pPed : NULL;
	float k = (float)sSetPush * RD_PUSH_ACCEL * 20.0f;	/* one tick worth of a ~20 tick hold */
	V3 f, side;

	if (cmd == NULL)
		return 0;

	sB = &sBodies[0];
	sCause = "companion";

	if (strcmp(cmd, "on") == 0) { ragdoll_set_state(RAGDOLL_FULL); return 1; }
	if (strcmp(cmd, "off") == 0) { ragdoll_set_state(RAGDOLL_NONE); return 1; }
	if (strcmp(cmd, "toggle") == 0) { ragdoll_set_state(ragdoll_get_state() == RAGDOLL_NONE ? RAGDOLL_FULL : RAGDOLL_NONE); return 1; }

	if (ped == NULL || !PlayerOnFoot())
	{
		jer_log("[pedhacks/ragdoll] command '%s' ignored: player is not on foot\n", cmd);
		return 0;
	}

	if (strncmp(cmd, "stumble ", 8) == 0)
	{
		int ok = (sState == RD_IDLE) && StumbleCommand(cmd);

		sCause = NULL;
		return ok;
	}

	f = PushFwd(ped);
	side = vcross(v3(0, 1, 0), f);

	if (strcmp(cmd, "push fwd") == 0) QueuePush(vmul(f, k), 0.0f);
	else if (strcmp(cmd, "push back") == 0) QueuePush(vmul(f, -k), 0.0f);
	else if (strcmp(cmd, "push left") == 0) QueuePush(vmul(side, -k), 0.0f);
	else if (strcmp(cmd, "push right") == 0) QueuePush(vmul(side, k), 0.0f);
	else if (strcmp(cmd, "push up") == 0) QueuePush(v3(0.0f, -(float)sSetPush * 1.4f, 0.0f), 0.0f);
	else if (strcmp(cmd, "push spin") == 0) QueuePush(v3(0, 0, 0), (float)sSetPush * RD_PUSH_SPIN * 20.0f);
	else if (strcmp(cmd, "bail") == 0)
	{
		/* on-foot stand-in for the bail-out: thrown forward and up */
		V3 v = vmul(f, k * 1.2f);

		v.y -= (float)sSetPush * 1.0f;
		QueuePush(v, (float)sSetPush * RD_PUSH_SPIN * 10.0f);
	}
	else
	{
		sCause = NULL;
		return 0;
	}

	sCause = NULL;
	return 1;
}

/* ------------------------------------------------------------------ */
/* Puppets and holding (physgun)                                       */
/* ------------------------------------------------------------------ */

static int CheckCarHit(LPPEDESTRIAN ped, int puppet);

/* Body 1 is the legacy puppet (d2pl physgun, the d2pl test ped); bodies 2.. are civilians (ragdoll_npc_*).
 * Both use the same solver as the player's. */
static int PuppetStart(RdBody* b, void* ped, const int vel[3], int npc)
{
	LPPEDESTRIAN p = (LPPEDESTRIAN)ped;

	sB = b;

	if (p == NULL || sState != RD_IDLE || !sSetEnabled)
		return 0;

	sPuppet = ped;
	sPed = ped;
	sMovePed = ped;
	sNpc = npc;
	sStartSpeed = p->speed;
	sStartDir = p->dir.vy;
	sHitTriggered = 1;	/* gets up once settled (the legacy puppet); a civilian is managed by its module */
	sHitJoint = -1;
	sHitPending = 0;
	sHoldJoint = -1;

	if (vel != NULL && (vel[0] != 0 || vel[1] != 0 || vel[2] != 0))
	{
		sHitVel = v3((float)vel[0], (float)vel[1], (float)vel[2]);

		if (vlen(sHitVel) > RD_VEL_CLAMP)
			sHitVel = vmul(vnorm(sHitVel, v3(0, 0, 0)), RD_VEL_CLAMP);

		sHitPending = 1;
	}

	sState = RD_WANT_OFFSETS;
	sLastMoveFrame = FrameCnt;
	jer_log("ragdoll: %s start ped=%p body=%d pos=(%d,%d,%d)\n", npc ? "npc" : "puppet", ped, (int)(b - sBodies), p->position.vx, p->position.vy, p->position.vz);
	return 1;
}

static RdBody* NpcBodyFor(void* ped)
{
	int i;

	for (i = RD_NPC_FIRST; i < RD_MAX_BODIES; i++)
		if (sBodies[i].b_sState != RD_IDLE && sBodies[i].b_sPed == ped)
			return &sBodies[i];

	return NULL;
}

static RdBody* NpcBodyFree(void)
{
	int i;

	for (i = RD_NPC_FIRST; i < RD_MAX_BODIES; i++)
		if (sBodies[i].b_sState == RD_IDLE)
			return &sBodies[i];

	return NULL;
}

/* bodies that are still simulating (a frozen one costs nothing but its pose) */
static int sNpcSimMax = 4;

static int NpcSimCount(void)
{
	int i, n = 0;

	for (i = RD_NPC_FIRST; i < RD_MAX_BODIES; i++)
		if (sBodies[i].b_sState != RD_IDLE && !sBodies[i].b_sFrozen)
			n++;

	return n;
}

static int CheckCarHit(LPPEDESTRIAN ped, int puppet);

int ragdoll_puppet_busy(void* ped)
{
	return ped != NULL && ((sBodies[1].b_sPuppet == ped && sBodies[1].b_sState != RD_IDLE) || NpcBodyFor(ped) != NULL);
}

/* the player's ped is thrown limp by a death: the same start the debug push uses, minus the
 * debug-row gate (see QueuePush) */
void ragdoll_player_down(const int vel[3])
{
	sB = &sBodies[0];

	if (sState != RD_IDLE || vel == NULL)
		return;

	sPendPush = v3((float)vel[0], (float)vel[1], (float)vel[2]);
	sPendSpin = 0.0f;
	sPendOn = 1;
	sCause = "death";
	ragdoll_set_state(RAGDOLL_FULL);
}

/* ragdoll any other ped (a jer_npc owned ped: the pose hooks only fire for those).
 * vel = launch velocity in world units / tick (render frame, y down), or NULL.
 * One legacy puppet at a time; it no longer competes with the player or the civilians for the solver. */
int ragdoll_puppet_start(void* ped, const int vel[3])
{
	if (NpcBodyFor(ped) != NULL)
		return 0;

	return PuppetStart(&sBodies[1], ped, vel, 0);
}

void ragdoll_puppet_stop(void)
{
	sB = &sBodies[1];

	if (sPuppet != NULL)
		Stop("puppet stop");
}

/* once a tick for an idle puppet: a car that hits it ragdolls it. While it is
 * ragdolled this keeps its own walking off the body. Returns 1 while ragdolled. */
int ragdoll_puppet_tick(void* ped)
{
	LPPEDESTRIAN p = (LPPEDESTRIAN)ped;

	if (p == NULL)
		return 0;

	sB = &sBodies[1];

	if (sPuppet == ped && sState != RD_IDLE)
	{
		p->speed = 0;
		sLastMoveFrame = FrameCnt;
		return 1;
	}

	if (NpcBodyFor(ped) != NULL)
		return 1;

	if (sState == RD_IDLE && sPuppet == NULL)
	{
		V3 saved = sTravel;
		int hit;

		sTravel = v3(0, 0, 0);
		hit = CheckCarHit(p, 1);
		sTravel = saved;

		if (hit)
		{
			sPuppet = ped;
			sPed = ped;
			sMovePed = ped;
			sStartSpeed = p->speed;
			sStartDir = p->dir.vy;
			sState = RD_WANT_OFFSETS;
			sLastMoveFrame = FrameCnt;
			sHoldJoint = -1;
			jer_log("ragdoll: puppet hit by a car\n");
			return 1;
		}
	}

	return 0;
}

/* the simulated body, once it is live (not while it is still capturing) */
void* ragdoll_body_ped(void)
{
	return (sBodies[1].b_sState == RD_ACTIVE) ? sBodies[1].b_sPed : NULL;
}

int ragdoll_joint_count(void)
{
	return RD_NJ;
}

int ragdoll_joint_pos(int j, int out[3])
{
	sB = &sBodies[1];

	if (sState != RD_ACTIVE || j < 0 || j >= RD_NJ)
		return 0;

	out[0] = (int)sP[j].x;
	out[1] = (int)sP[j].y;
	out[2] = (int)sP[j].z;
	return 1;
}

/* pin joint j to a world point (render frame) for this tick; call every tick
 * while holding. It lapses 2 ticks after the last call. */
void ragdoll_hold(int j, const int target[3])
{
	sB = &sBodies[1];

	if (sState != RD_ACTIVE || j < 0 || j >= RD_NJ)
		return;

	sHoldJoint = j;
	sHoldFrame = FrameCnt;
	sHoldTarget = v3((float)target[0], (float)target[1], (float)target[2]);
}

void ragdoll_release(void)
{
	sBodies[1].b_sHoldJoint = -1;
}

/* ---- civilians (see civs.c) ----------------------------------------------
 * ragdoll_npc_tick: once a tick for every promoted civilian. While it is ragdolled it zeroes the ped's own
 * walk; otherwise a car that strikes it starts the ragdoll (at most sNpcSimMax simulating at once).
 * The body is NOT refreshed from here: it only lives while the ped is being drawn, and one that has not
 * been drawn for a few seconds is let go ("not drawn"), so a civilian knocked out of sight cannot hold a body. */
int ragdoll_npc_tick(void* ped)
{
	LPPEDESTRIAN p = (LPPEDESTRIAN)ped;
	RdBody* b;

	if (p == NULL)
		return 0;

	b = NpcBodyFor(ped);

	if (b != NULL)
	{
		sB = b;
		p->speed = 0;

		if (FrameCnt - sLastMoveFrame > RD_MOVE_TIMEOUT + 30)
		{
			Stop("not drawn");
			return 0;
		}

		return 1;
	}

	if (ragdoll_puppet_busy(ped) || !sSetEnabled || !sSetCarHit || NpcSimCount() >= sNpcSimMax)
		return 0;

	b = NpcBodyFree();

	if (b == NULL)
		return 0;

	sB = b;

	if (CheckCarHit(p, 1))
	{
		sPuppet = ped;
		sPed = ped;
		sMovePed = ped;
		sNpc = 1;
		sStartSpeed = p->speed;
		sStartDir = p->dir.vy;
		sState = RD_WANT_OFFSETS;
		sLastMoveFrame = FrameCnt;
		sHoldJoint = -1;
		jer_log("ragdoll: civilian ped=%p hit by a car (body %d)\n", ped, (int)(b - sBodies));
		return 1;
	}

	return 0;
}

/* a civilian is thrown (gunshot blast, physgun throw, a scripted event) */
int ragdoll_npc_start(void* ped, const int vel[3])
{
	RdBody* b;

	if (NpcBodyFor(ped) != NULL)
		return 1;

	if (ragdoll_puppet_busy(ped) || NpcSimCount() >= sNpcSimMax)
		return 0;

	b = NpcBodyFree();

	if (b == NULL)
		return 0;

	return PuppetStart(b, ped, vel, 1);
}

/* 0 none, 1 starting, 2 simulating, 3 frozen (posed, not simulated) */
int ragdoll_npc_state(void* ped)
{
	RdBody* b = NpcBodyFor(ped);

	if (b == NULL)
		return 0;

	if (b->b_sFrozen)
		return 3;

	return (b->b_sState == RD_ACTIVE) ? 2 : 1;
}

/* consecutive ticks the body has been at rest */
int ragdoll_npc_settled(void* ped)
{
	RdBody* b = NpcBodyFor(ped);

	return b != NULL ? b->b_sSettle : 0;
}

/* stop simulating but keep the final pose */
void ragdoll_npc_freeze(void* ped)
{
	RdBody* b = NpcBodyFor(ped);

	if (b != NULL && b->b_sState == RD_ACTIVE)
		b->b_sFrozen = 1;
}

/* let the body go (the ped's own animation takes over again) */
void ragdoll_npc_release(void* ped)
{
	RdBody* b = NpcBodyFor(ped);

	if (b != NULL)
	{
		sB = b;
		Stop("released");
	}
}

void ragdoll_npc_set_max(int n)
{
	sNpcSimMax = n < 1 ? 1 : (n > RD_MAX_BODIES - RD_NPC_FIRST ? RD_MAX_BODIES - RD_NPC_FIRST : n);
}

/* Has a moving car just struck the (animated, idle) player? Tested against a few
 * body spheres of the animated pose with the same car hulls the ragdoll uses. */
static int CheckCarHit(LPPEDESTRIAN ped, int puppet)
{
	V3 pts[6];
	int ids[6];
	int c = 0, b, k;
	V3 centre;

	if (!sSetCarHit || !sSetEnabled || FrameCnt < sCooldownUntil || (!puppet && !PlayerOnFoot()))
		return 0;

	if (!puppet && FrameCnt - sAnimCurFrame <= 3)
	{
		ids[c] = J_ROOT; pts[c++] = sAnimCur[J_ROOT];
		ids[c] = J_HEAD; pts[c++] = sAnimCur[J_HEAD];
		ids[c] = J_LFOOT; pts[c++] = sAnimCur[J_LFOOT];
		ids[c] = J_RFOOT; pts[c++] = sAnimCur[J_RFOOT];
		ids[c] = J_LSHOULDER; pts[c++] = sAnimCur[J_LSHOULDER];	/* a car clipping the side catches a shoulder first */
		ids[c] = J_RSHOULDER; pts[c++] = sAnimCur[J_RSHOULDER];
	}
	else
	{
		V3 pp = v3((float)ped->position.vx, (float)ped->position.vy, (float)ped->position.vz);

		ids[c] = J_ROOT; pts[c++] = pp;
		ids[c] = J_HEAD; pts[c++] = vadd(pp, v3(0, -60, 0));
		ids[c] = J_LFOOT; pts[c++] = vadd(pp, v3(0, 60, 0));
	}

	centre = pts[0];

	/* every tick, so each car's per-tick velocity is tracked */
	GatherCarsAt(centre);

	for (b = 0; b < sNumBoxes; b++)
	{
		float sp = vlen(v3(sBoxes[b].vel.x, 0.0f, sBoxes[b].vel.z));

		if (sp < RD_HIT_MIN_SPEED)
			continue;

		/* the car the player just bailed out of is not a hit for a while */
		if (sBoxes[b].id == sBailCarId && FrameCnt < sBailCarUntil + 120)
			continue;

		for (k = 0; k < c; k++)
		{
			V3 p = pts[k], n;

			/* swept against the car's triangles (the ped's own travel is the path in) and counted by how fast
			 * the car's surface closes on the body at the contact: a car moving away, or a ped walking into a
			 * parked car, never gets through (the speed gate above, the closing test below) */
			if (PushOutOfCar(&p, vsub(pts[k], sTravel), RD_HIT_RADIUS, &sBoxes[b], &n))
			{
				V3 v;
				float closing = vdot(vsub(sBoxes[b].vel, sTravel), n);

				/* the car has to actually be closing in on the body along the contact normal */
				if (closing < RD_HIT_MIN_CLOSING)
					continue;

				v = v3(sBoxes[b].vel.x * RD_CAR_IMPACT_GAIN * (float)sSetCarForce / 100.0f, 0.0f, sBoxes[b].vel.z * RD_CAR_IMPACT_GAIN * (float)sSetCarForce / 100.0f);

				v.y = -sp * RD_HIT_UP * (float)sSetCarForce / 100.0f;

				if (vlen(v) > RD_VEL_CLAMP)
					v = vmul(vnorm(v, v3(0, 0, 0)), RD_VEL_CLAMP);

				PlayCarImpact(sp * 1.5f);
				BloodBurst(pts[k], sBoxes[b].vel, sp * 1.2f);
				sHitVel = v;
				sHitJoint = ids[k];
				sHitPending = 1;
				sHitTriggered = 1;
				jer_log("ragdoll: car hit! car=%d closing=%d contact joint=%d car speed=%d units/tick -> impulse dv=(%d,%d,%d) |dv|=%d (force %d%%)\n",
					sBoxes[b].id, (int)closing, ids[k], (int)sp, (int)v.x, (int)v.y, (int)v.z, (int)vlen(v), sSetCarForce);
				return 1;
			}
		}
	}

	return 0;
}

/* settled after a car hit: stand the ped back up where the pelvis lies, facing
 * the way the chest points, with the animation restarted */
static void GetUp(LPPEDESTRIAN ped)
{
	M3 F = BodyFrame(sP);
	V3 f = m3_apply(&F, sFwdC);
	float hl = sqrtf(f.x * f.x + f.z * f.z);
	VECTOR v;
	int a;

	if (hl < 0.3f)
	{
		f = vsub(sP[J_HEAD], sP[J_HIPS]);
		hl = sqrtf(f.x * f.x + f.z * f.z);
	}

	if (hl > 1e-3f)
	{
		a = (int)(atan2f(f.x / hl, f.z / hl) * (4096.0f / 6.2831853f));
		ped->dir.vy = (short)((a + 2048) & 0xfff);
	}

	v.vx = (int)sP[J_ROOT].x;
	v.vy = (int)(-sP[J_ROOT].y);
	v.vz = (int)sP[J_ROOT].z;
	v.pad = 0;

	ped->position.vx = v.vx;
	ped->position.vz = v.vz;
	ped->position.vy = -MapHeight(&v) - 130;
	ped->speed = 0;

	if (sPuppet == NULL)
	{
		player[0].pos[0] = v.vx;
		player[0].pos[2] = v.vz;

		if (sMovePed != NULL && sMovePed != (void*)ped)
		{
			LPPEDESTRIAN mp = (LPPEDESTRIAN)sMovePed;

			mp->position = ped->position;
			mp->dir.vy = ped->dir.vy;
			mp->speed = 0;
		}
	}

	jer_log("ragdoll: getting up (settled %d ticks)\n", sSettle);
	Stop("get up");
	sCooldownUntil = FrameCnt + RD_HIT_COOLDOWN;
}

/* per-tick on the player ped: toggle key, freeze its own movement */
/* ---- airborne: jump and falls ----
 * The stock ped is snapped to the ground every tick (AnimatePed: vy = -130 - MapHeight), so a
 * step off a roof is an instant teleport down. After that snap, PED_MOVE lets this module hold
 * the ped above the ground instead: height H above the current ground (units, up positive) with
 * its own vertical speed and gravity. Jump = L1 / Left Shift (free on foot). A ground drop of
 * more than RD_FALL_STEP in one tick (curbs and stairs are far smaller) starts a fall; landing
 * after RD_FALL_DIST units of peak height above the landing ground ragdolls the player. */
#define RD_FALL_STEP		60	/* ground drop in one tick that counts as stepping off a ledge */
#define RD_FALL_DIST		250.0f	/* peak height above the landing ground that ragdolls (~2.5 m) */
#define RD_JUMP_BASE		100.0f	/* jump apex height at 100% (~1 m) */

static int sAir, sAirGPrev, sAirFrame = -1000, sJumpPrev, sAirSpeed;
static float sAirH, sAirV, sAirPeak;

static void AirTick(LPPEDESTRIAN ped)
{
	int g = ped->position.vy;
	int pid = (player[0].padid >= 0 && player[0].padid < 2) ? (int)player[0].padid : 0;
	int jumpDown = ((Pads[pid].mapped | Pads[pid].direct) & MPAD_SQUARE) != 0;		/* jump = Square (GTA style); Space on the keyboard */
	static int jumpLogs;

#ifndef PSX
	{
		const Uint8* keys = SDL_GetKeyboardState(NULL);

		if (keys != NULL && keys[SDL_SCANCODE_SPACE])
			jumpDown = 1;
	}
#endif

	float grav = RD_GRAVITY * (float)sSetGravityPct / 100.0f;

	if (FrameCnt - sAirFrame > 2)
	{
		sAir = 0;
		sAirGPrev = g;
		sJumpPrev = jumpDown;
	}

	sAirFrame = FrameCnt;

	if (jumpDown && !sJumpPrev && jumpLogs < 12)
	{
		jumpLogs++;
		jer_log("ragdoll: jump button pressed (jump %s, air=%d, mapped=%04x direct=%04x pad=%d)\n", sSetJump ? "on" : "OFF", sAir,
			(unsigned int)Pads[pid].mapped, (unsigned int)Pads[pid].direct, pid);
	}

	if (!sSetJump && !sSetFall)
	{
		sAir = 0;
		sAirGPrev = g;
		sJumpPrev = jumpDown;
		return;
	}

	if (!sAir)
	{
		int drop = g - sAirGPrev;

		if (sSetFall && drop > RD_FALL_STEP && drop < 4000)
		{
			sAir = 1; sAirH = (float)drop; sAirV = 0.0f; sAirPeak = sAirH; sAirSpeed = ped->speed;
			jer_log("ragdoll: fall start, ground dropped %d\n", drop);
		}
		else if (sSetJump && jumpDown && !sJumpPrev)
		{
			sAir = 1; sAirH = 0.5f;
			sAirV = sqrtf(2.0f * grav * RD_JUMP_BASE * (float)sSetJumpPct / 100.0f);
			sAirPeak = 0.0f; sAirSpeed = ped->speed;
		}
	}
	else
	{
		sAirH += (float)(g - sAirGPrev);	/* ground moved under the ped: height above it follows */
		sAirV -= grav;
		sAirH += sAirV;

		if (sAirH > sAirPeak)
			sAirPeak = sAirH;

		if (sAirH <= 0.0f)
		{
			float landV = -sAirV;

			sAir = 0;
			jer_log("ragdoll: landed, peak %d above the ground, landing speed %d\n", (int)sAirPeak, (int)landV);

			if (sSetFall && sAirPeak >= RD_FALL_DIST && sState == RD_IDLE)
			{
				sFallV = landV;
				sFallPending = 1;
				sCause = "fall";
				ragdoll_set_state(RAGDOLL_FULL);
			}
		}
	}

	sAirGPrev = g;
	sJumpPrev = jumpDown;

	if (sAir)
	{
		ped->position.vy = g - (int)sAirH;
		ped->speed = sAirSpeed;	/* momentum is kept in the air */
	}
}

static int RagdollOnPedMove(void* userdata, void* args)
{
	JER_ARGS_PED_MOVE* a = (JER_ARGS_PED_MOVE*)args;
	LPPEDESTRIAN ped = (LPPEDESTRIAN)a->ped;
	int down = 0;

	(void)userdata;

	sB = &sBodies[0];

	if (ped == NULL || a->padId < 0)
		return JER_RESULT_CONTINUE;

	/* identify the player's ped by its pad, NOT by pointer: with a custom
	 * (pedhacks / mp) character the ped the engine moves and the one it draws
	 * can be different objects, and pPed need not equal either */
	if (a->padId != 0)
		return JER_RESULT_CONTINUE;

	/* only the player's own ped: the latched one, or (until latched) the one
	 * that matches the player's position */
	if (sMovePed != NULL ? (void*)ped != sMovePed : !IsPlayerPedNow(ped))
		return JER_RESULT_CONTINUE;

#ifndef PSX
	{
		const Uint8* keys = SDL_GetKeyboardState(NULL);

		down = (keys != NULL) && keys[RD_TOGGLE_KEY];
	}
#endif

	if (down && !sKeyDown)
	{
		sCause = "toggle-key";
		ragdoll_set_state(ragdoll_get_state() == RAGDOLL_NONE ? RAGDOLL_FULL : RAGDOLL_NONE);
		sCause = NULL;
	}

	sKeyDown = down;

	/* the ped's real travel velocity (position change per tick), tracked while idle */
	if (sState == RD_IDLE)
	{
		V3 now = v3((float)ped->position.vx, (float)ped->position.vy, (float)ped->position.vz);

		if (FrameCnt == sPedPrevFrame + 1)
			sTravel = vadd(vmul(sTravel, 0.5f), vmul(vsub(now, sPedPrev), 0.5f));
		else
			sTravel = v3(0, 0, 0);

		sPedPrev = now;
		sPedPrevFrame = FrameCnt;
	}

	PollPushKeys(ped);

	if (sState == RD_IDLE && PlayerOnFoot())
		AirTick(ped);
	else
		sAir = 0;

	StumbleService();

	if (sState == RD_ACTIVE && sB == &sBodies[0])
		StumbleTick();
	else if (sState == RD_IDLE)
		StumbleCancel();

	/* thrown out of a moving car (handling.c): ragdoll with the car's velocity, a kick
	 * away from the car and a little lift */
	if (gJerBailRequest && sState == RD_IDLE && PlayerOnFoot())
	{
		V3 cv = v3((float)gJerBailVel[0], -(float)gJerBailVel[1], (float)gJerBailVel[2]);
		V3 away = v3((float)(ped->position.vx - gJerBailPos[0]), 0.0f, (float)(ped->position.vz - gJerBailPos[2]));

		gJerBailRequest = 0;
		sBailV = cv;
		sBailFrame = FrameCnt;
		sBailCar = v3((float)gJerBailPos[0], 0.0f, (float)gJerBailPos[2]);
		sBailCarY = (float)gJerBailPos[1];
		sBailOut = vnorm(away, v3(1, 0, 0));
		sBailYaw = (float)gJerBailYawRate * 6.2831853f / 4096.0f;
		sBailHalfW = (float)gJerBailHalfW;
		sBailPending = 1;
		sBailCarId = gJerBailCarId;
		sBailCarUntil = FrameCnt + 6;
		sHitPending = 0;
		sHitJoint = -1;
		sHitTriggered = 1;
		sCooldownUntil = FrameCnt + 20;
		jer_log("ragdoll: bail out! car velocity=(%d,%d,%d) speed=%d yaw=%.3f rad/tick halfW=%d\n", (int)cv.x, (int)cv.y, (int)cv.z,
			(int)sqrtf(cv.x * cv.x + cv.z * cv.z), (double)sBailYaw, gJerBailHalfW);
		sBailGraceUntil = FrameCnt + 45;
		sBailTrackUntil = FrameCnt + 66;
		sBailTrackCar = gJerBailCarId;
		sBailTrackPrevFrame = -1000;
		sCause = "bail";
		ragdoll_set_state(RAGDOLL_FULL);
	}

	if (sState == RD_IDLE && CheckCarHit(ped, 0))
	{
		sCause = "car-hit";
		ragdoll_set_state(RAGDOLL_FULL);
	}

	if (sState != RD_IDLE && sMovePed == NULL)
		sMovePed = ped;

	if (sState != RD_IDLE && !PlayerOnFoot())
		Stop("left foot");

	if (sState != RD_IDLE)
	{
		sLastMoveFrame = FrameCnt;
		ped->speed = 0;		/* the body belongs to the sim now */

		if (sState == RD_ACTIVE)
		{
			/* keep the (invisible) ped under the pelvis so camera and
			 * streaming follow the body */
			FollowCamera(ped);
		}
	}

	return JER_RESULT_CONTINUE;
}

/* fully ragdolled: no walking, no buttons (enter car, attack, pick up, ...) */
static int RagdollOnPedInput(void* userdata, void* args)
{
	JER_ARGS_PED_INPUT* a = (JER_ARGS_PED_INPUT*)args;
	PLAYER* pl = (PLAYER*)a->player;
	unsigned int raw;
	int down;
	LPPEDESTRIAN ped_for_push = (LPPEDESTRIAN)pl->pPed;

	(void)userdata;

	sB = &sBodies[0];

	if (pl != &player[0])
		return JER_RESULT_CONTINUE;

	/* The toggle reads the pad's own mapped word (Pads[].mapped), not a->pad,
	 * which other modules and the engine may already have rewritten. It needs
	 * exactly the R1 bit; no other button or movement state matters. */
	raw = (pl->padid >= 0 && pl->padid < 2) ? (unsigned int)Pads[(int)pl->padid].mapped : (unsigned int)a->pad;
	down = (raw & RD_TOGGLE_PAD) != 0;

	/* the hook does not run every tick (in a car, in a cutscene): after a gap
	 * take the current state as the baseline so a held or stale button can
	 * never look like a fresh press */
	if (FrameCnt - sPadFrame > 2)
	{
		sPadDown = down;
		sPadPrevWord = raw;
		sPadUpTicks = down ? 0 : 2;
	}

	sPadFrame = FrameCnt;

	/* R1 is mapped bit 0x8: PsyX_pad.cpp puts R1 at raw 0x800 and MapPad byte-swaps the word,
	 * so 0x800 -> 0x0008 (MPAD_R1). A press only counts when R1 was up for 2+ ticks and it is
	 * the one bit that changed this tick (any other button changing alongside is not a toggle) */
	{
		unsigned int changed = raw ^ sPadPrevWord;

		if (sPuppet == NULL && down && !sPadDown && sPadUpTicks >= 2 && (changed & ~(unsigned int)RD_TOGGLE_PAD) == 0u)
		{
			if (sToggleLogs < 24)
			{
				sToggleLogs++;
				jer_log("ragdoll: start cause=toggle-pad word=%04x prev=%04x changed=%04x direct=%04x a->pad=%04x\n",
					raw, sPadPrevWord, changed, (unsigned int)Pads[(int)pl->padid].direct, (unsigned int)a->pad);
			}

			sCause = "toggle-pad";
			ragdoll_set_state(ragdoll_get_state() == RAGDOLL_NONE ? RAGDOLL_FULL : RAGDOLL_NONE);
			sCause = NULL;
		}
		else if (down && !sPadDown && sToggleLogs < 24)
		{
			sToggleLogs++;
			jer_log("ragdoll: pad toggle REJECTED word=%04x prev=%04x changed=%04x up=%d\n", raw, sPadPrevWord, changed, sPadUpTicks);
		}

		sPadUpTicks = down ? 0 : sPadUpTicks + 1;
		sPadPrevWord = raw;
	}

	sPadDown = down;

	/* test pushes from the pad while ragdolled: R2 forward, L2 back, L1 launch */
	{
		unsigned int pb = (sState == RD_ACTIVE && sPuppet == NULL) ? (raw & (MPAD_R2 | MPAD_L2 | MPAD_L1)) : 0u;

		/* held, every tick */
		if (pb && ped_for_push != NULL)
			HeldPush(ped_for_push, ((pb & MPAD_R2) != 0) - ((pb & MPAD_L2) != 0), 0, (pb & MPAD_L1) != 0, 0);

		sPadPushPrev = (int)pb;
	}

	/* L3 = stumble (on foot, idle); while one runs the stick / d-pad only bend its direction */
	if (sPuppet == NULL && sSetStumble && sSetStmL3)
	{
		static int l3Frame;
		int l3 = (raw & MPAD_L3) != 0;

		if (FrameCnt - l3Frame > 2)
			sStmL3Prev = l3;

		l3Frame = FrameCnt;

		if (sState == RD_IDLE && ped_for_push != NULL && PlayerOnFoot())
		{
			if (l3 && !sStmL3Prev)
				StumbleFromL3(ped_for_push, a->pad, a->stickX);

			a->pad &= ~MPAD_L3;	/* not the car-enter action either */
		}

		sStmL3Prev = l3;
	}

	if (sState != RD_IDLE && sPuppet == NULL && ped_for_push != NULL)
		StumbleSteer(ped_for_push, a->pad, a->stickX);

	if (down)
		a->pad &= ~RD_TOGGLE_PAD;
	/* nothing else sees the toggle press */

	if (sState != RD_IDLE && sPuppet == NULL)
	{
		a->pad = 0;
		a->stickX = 0;
		sLastMoveFrame = FrameCnt;	/* the ped is still in play */
	}

	return JER_RESULT_CONTINUE;
}

/* main-pass pose window: read rest data, step the sim, publish orientations */
/* authored entry pose (bail_launch / fall_* / land_sprawl): posed on the skeleton for the capture tick, so the
 * captured pose (and the entry blend that fades out of it) starts from it. NULL = keep the live animation. */
static JER_BONE_ROT sClipSaved[JER_LIMB_COUNT];
static void* sClipSkel;

static const char* EntryClip(void)
{
	if (sStmUntil)
		return NULL;
	if (sBailPending)
		return "bail_launch";
	if (sFallPending)
		return "land_sprawl";
	if (sHitPending)
		return (sHitVel.x * sFwdRestW.x + sHitVel.z * sFwdRestW.z) > 0.0f ? "fall_fwd_brace" : "fall_back_flail";
	return NULL;
}

static int RagdollOnPedPose(void* userdata, void* args)
{
	JER_ARGS_PED_POSE* a = (JER_ARGS_PED_POSE*)args;
	LPPEDESTRIAN ped = (LPPEDESTRIAN)a->ped;
	int i;

	(void)userdata;

	if (ped == NULL)
		return JER_RESULT_CONTINUE;

	SelectBodyForPed(ped);

	if (sState == RD_IDLE)
		return JER_RESULT_CONTINUE;

	if (sPed != NULL ? (void*)ped != sPed : !IsPlayerPedNow(ped))
		return JER_RESULT_CONTINUE;

	sPed = ped;	/* latch the DRAWN player ped */

	if (FrameCnt - sLastMoveFrame > RD_MOVE_TIMEOUT)
	{
		Stop("ped gone");
		return JER_RESULT_CONTINUE;
	}

	sLastMoveFrame = FrameCnt;	/* the ped was drawn this frame: it still exists */

	if (sState == RD_WANT_OFFSETS)
	{
		SVECTOR r;
		MATRIX rm;
		V3 rest[RD_NB];
		M3 Frest;
		V3 fwdRest;

		for (i = 1; i < RD_NJ; i++)
		{
			const JER_BONE_POS* off = jer_anim_bone_rest(a->skel, i);

			if (off == NULL)
				continue;

			sOff[i] = v3((float)off->vx, (float)off->vy, (float)off->vz);
			sLen[i] = vlen(sOff[i]);
		}

		/* the same ped-yaw rotation newRotateBones builds */
		r.vx = ped->dir.vx & 0xfff;
		r.vy = ped->dir.vy & 0xfff;
		r.vz = ped->dir.vz & 0xfff;
		RotMatrixYXZ(&r, &rm);

		for (i = 0; i < 3; i++)
		{
			int j;

			for (j = 0; j < 3; j++)
				sRdir.m[i][j] = (float)rm.m[i][j] / 4096.0f;
		}

		/* rest (T-pose) joint positions in ped-local space */
		rest[J_ROOT] = v3(0, 0, 0);
		for (i = 1; i < RD_NJ; i++)
			rest[i] = vadd(rest[kPrev[i]], sOff[i]);

		Frest = BodyFrame(rest);
		sFrestWorld = m3_mul(&sRdir, &Frest);

		/* ped forward in rest-frame coordinates. Forward is the direction
		 * AnimatePed walks: (RSIN, RCOS)(dir - 2048). */
		{
			/* the model's forward is where its toes point from the ankles
			 * (z of the rest offsets), not assumed from the walk heading */
			float tz = sOff[J_LTOE].z + sOff[J_RTOE].z;

			sFwdLocal = v3(0.0f, 0.0f, tz >= 0.0f ? 1.0f : -1.0f);
			fwdRest = vnorm(m3_apply(&sRdir, sFwdLocal), v3(0, 0, 1));
			sFwdRestW = fwdRest;

			jer_log("ragdoll: heading dir=%d toeZ=%d modelFwd=(%d,%d) walkDir=(%d,%d)\n", (int)ped->dir.vy, (int)tz,
				(int)(fwdRest.x * 100.0f), (int)(fwdRest.z * 100.0f),
				RSIN((ped->dir.vy - 2048) & 0xfff) / 41, RCOS((ped->dir.vy - 2048) & 0xfff) / 41);
		}
		{
			M3 t = m3_transpose(&sFrestWorld);

			sFwdC = m3_apply(&t, fwdRest);
		}

		sState = RD_WANT_CAPTURE;
		return JER_RESULT_CONTINUE;
	}

	if (sState == RD_WANT_CAPTURE && sClipSkel == NULL)
	{
		const char* clip = EntryClip();

		sActClip = 0;

		if (clip != NULL && anim_clip_exists(clip))
		{
			jer_anim_save_rotations(a->skel, sClipSaved);

			if (anim_hold_pose_full(a->skel, clip))
			{
				sClipSkel = a->skel;
				sActClip = (clip[0] == 'b');
			}
		}
	}

	if (sState != RD_ACTIVE)
		return JER_RESULT_CONTINUE;

	/* pause menu open: FrameCnt keeps counting but the world is frozen. Hold the
	 * sim (verlet velocity is sP - sQ, so skipping Step keeps it intact: no spike
	 * on resume) and push every frame stamp forward one tick so no timer elapses. */
	if (pauseflag)
	{
		sDownFrame++;
		sCooldownUntil++;
		sBailGraceUntil++;
		sBailCarUntil++;
		sBailTrackUntil++;
		sBailTrackPrevFrame++;
		sBailFrame++;
		sCarSndNext++;
		sSndNextFrame++;
		sAnimCurFrame++;
		sPedPrevFrame++;
		sPadFrame++;
		PublishPose();
		return JER_RESULT_CONTINUE;
	}

	if (FrameCnt != sLastStepFrame)
	{
		sLastStepFrame = FrameCnt;

		if (!sFrozen)
			Step();
	}

	if (!sNpc && ((sSetAutoGetUp && sHitTriggered && sSettle >= RD_SETTLE_TICKS && FrameCnt - sDownFrame >= RD_GETUP_MIN_TICKS) || StumbleRecovered()))
	{
		GetUp(ped);
		return JER_RESULT_CONTINUE;
	}

	PublishPose();
	FollowCamera(ped);

	{
		static int logged;

		if (sState == RD_ACTIVE && sLastStepFrame == FrameCnt && logged < 8)
		{
			logged++;
			jer_log("ragdoll: tick pelvis=(%d,%d,%d) vel=(%d,%d,%d) ped=(%d,%d) dir=%d\n",
				(int)sP[J_ROOT].x, (int)sP[J_ROOT].y, (int)sP[J_ROOT].z,
				(int)(sP[J_ROOT].x - sQ[J_ROOT].x), (int)(sP[J_ROOT].y - sQ[J_ROOT].y), (int)(sP[J_ROOT].z - sQ[J_ROOT].z),
				(int)ped->position.vx, (int)ped->position.vz, (int)ped->dir.vy);
		}
	}
	return JER_RESULT_CONTINUE;
}

/* ---- debug bone overlay ---------------------------------------------
 * Lines for the player ped's skeleton, drawn with the engine's world-space debug
 * line (Debug_AddLine, no depth test, so always visible). Cyan = the pose the
 * engine is drawing (animation when the ragdoll is off, the solved pose when on);
 * orange = the ragdoll's own simulation points (only while it runs), so a gap
 * between the two shows the pose-conversion error. */
static void RmSave(void);

extern void Debug_AddLine(VECTOR& pointA, VECTOR& pointB, CVECTOR& color);

static void OvSeg(const V3* a, const V3* b, CVECTOR& col)
{
	VECTOR va, vb;

	/* Debug_AddLine negates Y itself (it takes +Y-up), the engine's world is -Y up: pre-negate */
	va.vx = (int)a->x; va.vy = -(int)a->y; va.vz = (int)a->z;
	vb.vx = (int)b->x; vb.vy = -(int)b->y; vb.vz = (int)b->z;
	Debug_AddLine(va, vb, col);
}

static void OvSkeleton(const V3* pts, CVECTOR& col, CVECTOR& mark)
{
	int i;
	const float r = 7.0f;

	for (i = 0; i < RD_NJ; i++)
	{
		V3 a = pts[i], b;

		if (kPrev[i] >= 0)
			OvSeg(&pts[kPrev[i]], &a, col);

		b = v3(a.x - r, a.y, a.z); a.x += r; OvSeg(&b, &a, mark); a.x -= r;
		b = v3(a.x, a.y - r, a.z); a.y += r; OvSeg(&b, &a, mark); a.y -= r;
		b = v3(a.x, a.y, a.z - r); a.z += r; OvSeg(&b, &a, mark); a.z -= r;
	}
}

static int RagdollOnDrawWorld(void* userdata, void* args)
{
#ifndef PSX
	const Uint8* keys = SDL_GetKeyboardState(NULL);
	int down = (keys != NULL) && keys[RD_OVERLAY_KEY];

	if (down && !sOvKeyDown)
	{
		sSetOverlay = !sSetOverlay;
		RmSave();
	}

	sOvKeyDown = down;
#endif
	(void)userdata; (void)args;

	sB = &sBodies[0];
	BloodDraw();

	if (!sSetOverlay || FrameCnt - sOvFrame > 3)
		return JER_RESULT_CONTINUE;

	{
		CVECTOR cPose = { 40, 230, 250 };
		CVECTOR cPoseMark = { 250, 250, 250 };
		CVECTOR cSim = { 250, 140, 30 };
		CVECTOR cSimMark = { 250, 250, 60 };

		OvSkeleton(sOvPose, cPose, cPoseMark);

		if (sState == RD_ACTIVE)
			OvSkeleton(sP, cSim, cSimMark);
	}

	return JER_RESULT_CONTINUE;
}

/* skeleton pass: capture the animated pose (phase 1) and place the pelvis (phase 0) */
/* remember the animated pose (world joint positions) once per tick while the
 * ragdoll is off, so switching on can seed every point with its real velocity */
static void TrackAnimPose(const VECTOR* pp, const SVECTOR* jp)
{
	int i;

	if (FrameCnt == sAnimCurFrame)
		return;

	for (i = 0; i < RD_NJ; i++)
		sAnimCur[i] = v3((float)(pp->vx + jp[i].vx), (float)(pp->vy + jp[i].vy), (float)(pp->vz + jp[i].vz));

	sAnimCurFrame = FrameCnt;
}

/* Thrown out of a moving car. The ragdoll starts at the seat (not on the road beside the
 * door), in a tucked pose, with the car's own velocity at that point (translation + yaw rate
 * x offset), a kick out of the door, a forward tumble and trailing limbs. */
static void SeedBail(void)
{
	M3 F = BodyFrame(sP);
	V3 fwd = m3_apply(&F, sFwdC);
	V3 lat = vsub(sP[J_LHIP], sP[J_RHIP]);
	V3 seat, shift, up = v3(0, -1, 0), dn = v3(0, 1, 0), dirT, v[RD_NJ], sideV;
	V3 car = sBailCar;
	float g0, cA, cB, cy, pelvisY, speed, wp, wr, kick, lift;
	int i, side;

	/* The capture happens a few ticks after the bail was requested (the skeleton hook has to
	 * run first), and the car has kept going meanwhile: seat the body at the car's CURRENT
	 * position and give it the car's measured average speed since the bail. Seeding from the
	 * request-time position left the body (speed x delay) behind the car. */
	{
		int dt = FrameCnt - sBailFrame;

		if (sBailCarId >= 0 && sBailCarId < MAX_CARS && dt > 0 && dt < 30 && car_data[sBailCarId].controlType != 0)
		{
			const CAR_DATA* bc = &car_data[sBailCarId];
			V3 now = v3((float)bc->hd.where.t[0], 0.0f, (float)bc->hd.where.t[2]);
			V3 avg = v3((now.x - sBailCar.x) / (float)dt, sBailV.y, (now.z - sBailCar.z) / (float)dt);

			jer_log("ragdoll: bail catch-up: %d ticks since request, car moved (%d,%d), measured speed=%d vs handling speed=%d\n", dt,
				(int)(now.x - sBailCar.x), (int)(now.z - sBailCar.z), (int)sqrtf(avg.x * avg.x + avg.z * avg.z),
				(int)sqrtf(sBailV.x * sBailV.x + sBailV.z * sBailV.z));

			car = now;
			sBailV = avg;
		}
	}

	sBailCarUntil = FrameCnt + 6;
	sBailGraceUntil = FrameCnt + 45;
	sBailTrackUntil = FrameCnt + 66;
	sBailTrackPrevFrame = -1000;

	fwd.y = 0.0f;
	fwd = vnorm(fwd, v3(0, 0, 1));
	lat.y = 0.0f;
	lat = vnorm(lat, v3(1, 0, 0));

	/* seat: at the door, just outside the hull (the car keeps full collision) */
	{
		float t = 1.10f * sBailHalfW + 14.0f;	/* just outside the door, so the car hull is not around the body */

		seat = vadd(car, vmul(sBailOut, t));
	}

	/* height: the car's centre above the road (y is down; car y is up in handling.c, but pick
	 * whichever sign puts the centre above the ground) */
	g0 = GroundY(&seat) - sBias;
	cA = -sBailCarY;
	cB = sBailCarY;
	cy = (g0 - cA >= 0.0f && g0 - cA <= 160.0f) ? cA : ((g0 - cB >= 0.0f && g0 - cB <= 160.0f) ? cB : g0 - 45.0f);
	pelvisY = cy - 10.0f;

	if (pelvisY > g0 - 60.0f) pelvisY = g0 - 60.0f;
	if (pelvisY < g0 - 130.0f) pelvisY = g0 - 130.0f;

	shift = v3(seat.x - sP[J_ROOT].x, pelvisY - sP[J_ROOT].y, seat.z - sP[J_ROOT].z);

	for (i = 0; i < RD_NJ; i++)
		sP[i] = vadd(sP[i], shift);

	/* tucked pose from the captured bone lengths: thighs forward, shins down, forearms up
	 * to the head (brace); skipped when bail_launch posed the capture (sP is already that pose) */
	for (side = 0; side < 2 && !sActClip; side++)
	{
		int hip = side ? J_RHIP : J_LHIP, kn = side ? J_RKNEE : J_LKNEE, ft = side ? J_RFOOT : J_LFOOT, to = side ? J_RTOE : J_LTOE;
		int sh = side ? J_RSHOULDER : J_LSHOULDER, el = side ? J_RELBOW : J_LELBOW, ha = side ? J_RHAND : J_LHAND, fi = side ? J_RFINGERS : J_LFINGERS;
		float sg = side ? -1.0f : 1.0f;
		V3 d;

		d = vnorm(vadd(vadd(vmul(fwd, 0.9f), vmul(dn, 0.28f)), vmul(lat, 0.12f * sg)), fwd);
		sP[kn] = vadd(sP[hip], vmul(d, vlen(sDcap[kn])));
		d = vnorm(vadd(vadd(vmul(dn, 1.0f), vmul(fwd, 0.18f)), vmul(lat, 0.05f * sg)), dn);
		sP[ft] = vadd(sP[kn], vmul(d, vlen(sDcap[ft])));
		d = vnorm(vadd(vmul(fwd, 1.0f), vmul(dn, 0.35f)), fwd);
		sP[to] = vadd(sP[ft], vmul(d, vlen(sDcap[to])));

		d = vnorm(vadd(vadd(vmul(dn, 0.75f), vmul(fwd, 0.55f)), vmul(lat, 0.15f * sg)), dn);
		sP[el] = vadd(sP[sh], vmul(d, vlen(sDcap[el])));
		d = vnorm(vadd(vadd(vmul(up, 0.85f), vmul(fwd, 0.45f)), vmul(lat, -0.2f * sg)), up);
		sP[ha] = vadd(sP[el], vmul(d, vlen(sDcap[ha])));
		sP[fi] = vadd(sP[ha], vmul(d, vlen(sDcap[fi])));
	}

	speed = sqrtf(sBailV.x * sBailV.x + sBailV.z * sBailV.z);
	dirT = vnorm(v3(sBailV.x, 0.0f, sBailV.z), fwd);
	wp = speed * RD_BAIL_TUMBLE;
	if (wp > 0.10f) wp = 0.10f;
	wr = wp * 0.6f;
	kick = speed * RD_BAIL_KICK;
	if (kick > 7.0f) kick = 7.0f;
	lift = speed * 0.10f;
	if (lift > 5.0f) lift = 5.0f;

	/* perpendicular push: sideways off the car's heading, on the side the ped left from */
	{
		V3 perp = v3(-dirT.z, 0.0f, dirT.x);

		if (vdot(perp, sBailOut) < 0.0f)
			perp = vmul(perp, -1.0f);

		sideV = vmul(perp, fminf(speed * RD_BAIL_SIDE, RD_BAIL_SIDE_MAX));

		/* equal and opposite (scaled by the mass ratio) on the car */
		if (sBailCarId >= 0 && sBailCarId < MAX_CARS && car_data[sBailCarId].controlType != 0)
		{
			CAR_DATA* bc = &car_data[sBailCarId];

			bc->st.n.linearVelocity[0] -= (int)(sideV.x * RD_BAIL_CAR_REACT * 4096.0f);
			bc->st.n.linearVelocity[2] -= (int)(sideV.z * RD_BAIL_CAR_REACT * 4096.0f);
		}
	}

	for (i = 0; i < RD_NJ; i++)
	{
		V3 r = vsub(sP[i], sP[J_ROOT]);
		float a = vdot(r, dirT), h = -r.y, ao = vdot(r, sBailOut);
		V3 rc = vsub(sP[i], v3(car.x, 0.0f, car.z));
		V3 w;
		float lag = 1.0f;

		/* the car's velocity at this point: translation + yaw rate x offset from its centre */
		w = v3(sBailV.x + sBailYaw * rc.z, sBailV.y, sBailV.z - sBailYaw * rc.x);
		/* kick out of the door and a little lift */
		w = vadd(w, vadd(vadd(vmul(sBailOut, kick), sideV), v3(0.0f, -lift, 0.0f)));
		/* forward pitch about the pelvis (head goes forward, feet trail) and a roll out of the door */
		w = vadd(w, vadd(vmul(dirT, wp * h), v3(0.0f, wp * a, 0.0f)));
		w = vadd(w, vadd(vmul(sBailOut, wr * h), v3(0.0f, wr * ao, 0.0f)));

		if (i == J_LHAND || i == J_RHAND || i == J_LFINGERS || i == J_RFINGERS || i == J_LFOOT || i == J_RFOOT || i == J_LTOE || i == J_RTOE)
			lag = 0.72f;
		else if (i == J_LKNEE || i == J_RKNEE || i == J_LELBOW || i == J_RELBOW)
			lag = 0.86f;

		w.x = sBailV.x + (w.x - sBailV.x) * lag;
		w.z = sBailV.z + (w.z - sBailV.z) * lag;

		if (vlen(w) > RD_BAIL_CLAMP)
			w = vmul(vnorm(w, v3(0, 0, 0)), RD_BAIL_CLAMP);

		v[i] = w;
		sQ[i] = vsub(sP[i], w);
	}

	jer_log("ragdoll: bail seed: car speed=%d seat=(%d,%d,%d) road y=%d car centre y=%d pelvis y=%d  pelvis v=(%d,%d,%d) pitch=%.3f roll=%.3f kick=%d\n",
		(int)speed, (int)seat.x, (int)sP[J_ROOT].y, (int)seat.z, (int)g0, (int)cy, (int)pelvisY,
		(int)v[J_ROOT].x, (int)v[J_ROOT].y, (int)v[J_ROOT].z, (double)wp, (double)wr, (int)kick);
}

static int RagdollOnPedSkeleton(void* userdata, void* args)
{
	JER_ARGS_PED_SKELETON* a = (JER_ARGS_PED_SKELETON*)args;
	SVECTOR* jp = (SVECTOR*)a->jointPos;
	VECTOR* pp = (VECTOR*)a->playerPos;

	(void)userdata;

	if (a->ped != NULL)
		SelectBodyForPed(a->ped);
	else
		sB = &sBodies[0];

	if (sSetOverlay && a->phase == 1 && !a->shadow && pp != NULL && jp != NULL && a->ped != NULL
		&& (a->ped == sPed || IsPlayerPedNow((LPPEDESTRIAN)a->ped)))
	{
		int k;

		for (k = 0; k < RD_NJ; k++)
			sOvPose[k] = v3((float)(pp->vx + jp[k].vx), (float)(pp->vy + jp[k].vy), (float)(pp->vz + jp[k].vz));

		sOvFrame = FrameCnt;
	}

	if (a->phase == 1 && !a->shadow && pp != NULL && jp != NULL && a->ped != NULL
		&& (sState == RD_IDLE || sState == RD_WANT_OFFSETS) && IsPlayerPedNow((LPPEDESTRIAN)a->ped))
	{
		TrackAnimPose(pp, jp);
		return JER_RESULT_CONTINUE;
	}

	if (sState == RD_IDLE || a->ped == NULL || a->ped != sPed || pp == NULL || jp == NULL)
		return JER_RESULT_CONTINUE;

	if (a->phase == 1 && !a->shadow && sState == RD_WANT_CAPTURE)
	{
		LPPEDESTRIAN ped = (LPPEDESTRIAN)a->ped;
		float lowest = -1e9f;
		float groundHere;
		V3 shove, fwdW, fwdM;
		int i, j;

		for (i = 0; i < RD_NJ; i++)
		{
			sP[i] = v3((float)(pp->vx + jp[i].vx), (float)(pp->vy + jp[i].vy), (float)(pp->vz + jp[i].vz));

			if (sP[i].y > lowest)
				lowest = sP[i].y;
		}

		for (i = 0; i < RD_NCLUSTER; i++)
			for (j = 0; j < RD_NCLUSTER; j++)
				sClusterD[i][j] = vlen(vsub(sP[kCluster[i]], sP[kCluster[j]]));

		/* where the standing body meets the ground plane */
		/* the animated pose, kept to express the ragdoll relative to it */
		sFcap = BodyFrame(sP);
		sHaveA = 1;

		for (i = 0; i < RD_NJ; i++)
		{
			sCapP[i] = sP[i];
			sDcap[i] = (i > 0) ? vsub(sP[i], sP[kPrev[i]]) : v3(0, 0, 0);

			if (i > 0)
			{
				short am[9];
				int k;

				if (jer_anim_get_bone_matrix(a->ped, i, am))
				{
					for (k = 0; k < 9; k++)
						sAcap[i].m[k / 3][k % 3] = (float)am[k] / 4096.0f;
				}
				else
					sHaveA = 0;
			}
		}

		{
			M3 t = m3_transpose(&sFcap);

			sFwdC = m3_apply(&t, sFwdRestW);
		}

		sPubLogs = 0;
		sBias = 0.0f;
		groundHere = GroundY(&sP[J_ROOT]);
		sBias = lowest - groundHere;

		if (sBias > RD_BIAS_CLAMP) sBias = RD_BIAS_CLAMP;
		if (sBias < -RD_BIAS_CLAMP) sBias = -RD_BIAS_CLAMP;

		/* momentum: the ped's walk/run velocity (speed along its heading, the
		 * same per-tick displacement AnimatePed applies) carries into every
		 * point; the upper body then gets a small extra shove so a standing
		 * body does not balance */
		fwdW = v3((float)RSIN((sStartDir - 2048) & 0xfff) / 4096.0f, 0.0f,
			  (float)RCOS((sStartDir - 2048) & 0xfff) / 4096.0f);
		{
			float mv = (float)sStartSpeed;

			if (mv > RD_MOMENTUM_MAX) mv = RD_MOMENTUM_MAX;
			if (mv < -RD_MOMENTUM_MAX) mv = -RD_MOMENTUM_MAX;
			shove = vmul(fwdW, mv);
		}

		/* Seed velocities. The ped's REAL travel (position change per tick, tracked
		 * while it was walking) is the common velocity of every point; the animation's
		 * own pose-to-pose motion (limb swing) is added at half strength relative to the
		 * pelvis only, so the walk cycle's vertical bounce does not turn into an upward
		 * jump. y is down: a negative y velocity is rising, which only a real jump has. */
		{
			V3 travel = sTravel;
			int dt = FrameCnt - sAnimCurFrame;
			V3 dirT;
			float spd;

			/* a puppet (physgun / test ped) is not the player: sTravel and sAnimCur track the PLAYER, so
			 * using them launched the puppet toward / along the player. Seed it from its own speed only. */
			if (sPuppet != NULL)
			{
				travel = shove;
				dt = 0;
			}

			if (FrameCnt - sPedPrevFrame > 4 || vlen(travel) > RD_MOMENTUM_MAX)
				travel = (FrameCnt - sPedPrevFrame > 4) ? shove : vmul(vnorm(travel, v3(0, 0, 0)), RD_MOMENTUM_MAX);

			if (travel.y < -3.0f)
				travel.y = -3.0f;

			if (sFallPending)
				travel.y = 0.0f;	/* the landing speed is added below: the ped's own last-tick drop would count it twice */

			spd = sqrtf(travel.x * travel.x + travel.z * travel.z);
			dirT = (spd > 1.0f) ? v3(travel.x / spd, 0.0f, travel.z / spd) : vnorm(v3(fwdW.x, 0.0f, fwdW.z), v3(0, 0, 1));

			for (i = 0; i < RD_NJ; i++)
			{
				V3 v = travel;

				if (dt >= 1 && dt <= 3)
				{
					V3 rel = vsub(vmul(vsub(sP[i], sAnimCur[i]), 1.0f / (float)dt),
							  vmul(vsub(sP[J_ROOT], sAnimCur[J_ROOT]), 1.0f / (float)dt));

					if (rel.y < 0.0f)
						rel.y = 0.0f;	/* limbs lifting must not launch the body */

					v = vadd(v, vmul(rel, 0.5f));
				}

				/* trip: the feet and shins are held back, so the torso carries on and
				 * the body pitches forward in the direction of travel */
				if (i == J_LFOOT || i == J_RFOOT || i == J_LTOE || i == J_RTOE)
				{
					v.x = travel.x * 0.4f + (v.x - travel.x);
					v.z = travel.z * 0.4f + (v.z - travel.z);
				}
				else if (i == J_LKNEE || i == J_RKNEE)
				{
					v.x = travel.x * 0.7f + (v.x - travel.x);
					v.z = travel.z * 0.7f + (v.z - travel.z);
				}

				if (vlen(v) > RD_MOMENTUM_MAX)
					v = vmul(vnorm(v, v3(0, 0, 0)), RD_MOMENTUM_MAX);

				sQ[i] = vsub(sP[i], v);
			}

			fwdM = dirT;

			jer_log("ragdoll: seed travel=(%d,%d,%d) speed=%d dir=(%d,%d) facing=(%d,%d) pelvisVel=(%d,%d,%d) pedSpeed=%d\n",
				(int)travel.x, (int)travel.y, (int)travel.z, (int)spd, (int)(dirT.x * 100.0f), (int)(dirT.z * 100.0f),
				(int)(sFwdRestW.x * 100.0f), (int)(sFwdRestW.z * 100.0f),
				(int)(sP[J_ROOT].x - sQ[J_ROOT].x), (int)(sP[J_ROOT].y - sQ[J_ROOT].y), (int)(sP[J_ROOT].z - sQ[J_ROOT].z),
				(int)sStartSpeed);
		}

		/* upper-body shove along the direction of travel so a standing body topples */
		for (i = 0; i < RD_NJ; i++)
		{
			if (i == J_JOINT_1 || i == J_NECK || i == J_HEAD || i == J_LSHOULDER || i == J_RSHOULDER
				|| i == J_LELBOW || i == J_RELBOW || i == J_LHAND || i == J_RHAND)
			{
				sQ[i] = vsub(sQ[i], vmul(fwdM, RD_SHOVE_FWD));
			}
		}

		/* a car hit: the ped takes the car's momentum (heavier trunk, so the legs go
		 * first and the body tumbles over the bonnet) */
		if (sHitPending)
		{
			for (i = 0; i < RD_NJ; i++)
				sQ[i] = vsub(sQ[i], vmul(sHitVel, HitShare(sHitJoint, i)));

			sHitPending = 0;
		}

		/* a fall: carry the landing speed (y is down) */
		if (sFallPending)
		{
			for (i = 0; i < RD_NJ; i++)
				sQ[i].y -= sFallV;

			sFallPending = 0;
		}

		/* thrown out of a car: replace the whole seed (seat position, tucked pose, car velocity) */
		if (sBailPending)
		{
			SeedBail();
			sBailPending = 0;
		}

		for (i = 0; i < RD_NB; i++)
			sInvMass[i] = 1.0f / JointMass(i);

		sToneAge = 0;
		sSettle = 0;
		sDownFrame = FrameCnt;
		sLastStepFrame = FrameCnt;
		memset(sTouchPrev, 0, sizeof(sTouchPrev));
		sSndNextFrame = FrameCnt + RD_SND_COOLDOWN;
		if (sClipSkel != NULL)
		{
			jer_anim_restore_rotations(sClipSkel, sClipSaved);
			sClipSkel = NULL;
		}

		ActiveBegin();
		sState = RD_ACTIVE;
		jer_log("ragdoll: captured (lowest joint y=%d ground=%d bias=%d speed=%d)\n",
			(int)lowest, (int)groundHere, (int)sBias, (int)ped->speed);
		return JER_RESULT_CONTINUE;
	}

	if (a->phase == 0 && sState == RD_ACTIVE)
	{
		/* the accumulated joint chain starts at the sim pelvis */
		jp[J_ROOT].vx = (short)(sP[J_ROOT].x - (float)pp->vx);
		jp[J_ROOT].vy = (short)(sP[J_ROOT].y - (float)pp->vy);
		jp[J_ROOT].vz = (short)(sP[J_ROOT].z - (float)pp->vz);
	}

	return JER_RESULT_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* Pause menu: JERICHO Addons -> Ragdoll                               */
/* ------------------------------------------------------------------ */

#define RD_CFG_MOD "pedhacks"

enum { RM_ENABLED, RM_KEYS, RM_GRAVITY, RM_BOUNCE, RM_TONE, RM_CARS, RM_SOUNDS, RM_VOLUME, RM_TRAFFIC, RM_OVERLAY, RM_PUSH, RM_LAUNCH, RM_CARHIT, RM_GETUP, RM_FORCE, RM_BAIL, RM_BLOOD, RM_BLOODAMT, RM_COAST, RM_MESHHULL, RM_WORLD, RM_ROUGH, RM_FALL, RM_JUMP, RM_JUMPH, RM_DEBUGMAN, RM_COUNT };
static int kRmIds[RM_COUNT] = { RM_ENABLED, RM_KEYS, RM_GRAVITY, RM_BOUNCE, RM_TONE, RM_CARS, RM_SOUNDS, RM_VOLUME, RM_TRAFFIC, RM_OVERLAY, RM_PUSH, RM_LAUNCH, RM_CARHIT, RM_GETUP, RM_FORCE, RM_BAIL, RM_BLOOD, RM_BLOODAMT, RM_COAST, RM_MESHHULL, RM_WORLD, RM_ROUGH, RM_FALL, RM_JUMP, RM_JUMPH, RM_DEBUGMAN };

static int RmStep(int value, int dir, int step, int lo, int hi)
{
	value += dir * step;
	return value < lo ? lo : value > hi ? hi : value;
}

static void RmSave(void)
{
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_enabled", sSetEnabled);
	jer_config_set_int(RD_CFG_MOD, "ragdoll_gravity_pct", sSetGravityPct);
	jer_config_set_int(RD_CFG_MOD, "ragdoll_bounce_pct", sSetBouncePct);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_tone", sSetTone);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_cars", sSetCars);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_sounds", sSetSounds);
	jer_config_set_int(RD_CFG_MOD, "ragdoll_volume_pct", sSetVolume);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_traffic_ignore", sSetTrafficIgnore);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_bone_overlay", sSetOverlay);
	jer_config_set_int(RD_CFG_MOD, "ragdoll_push", sSetPush);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_car_hit", sSetCarHit);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_auto_getup", sSetAutoGetUp);
	jer_config_set_int(RD_CFG_MOD, "ragdoll_car_force_pct", sSetCarForce);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_bail_out", sSetBail);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_coast", sSetCoast);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_mesh_hull", sSetMeshHull);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_world", sSetWorld);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_fall", sSetFall);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_jump", sSetJump);
	jer_config_set_int(RD_CFG_MOD, "ragdoll_jump_pct", sSetJumpPct);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_debug_manual", sSetDebugManual);
	jer_config_set_int(RD_CFG_MOD, "ragdoll_roughness_pct", sSetRough);
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_blood", sSetBlood);
	jer_config_set_int(RD_CFG_MOD, "ragdoll_blood_pct", sSetBloodPct);
}

static void RmLabel(void* ud, char* out, int max)
{
	static int logged;

	if (!logged)
	{
		logged = 1;
		jer_log("[pedhacks/ragdoll] pause page built (JERICHO Addons -> Ragdoll)\n");
	}

	switch (*(int*)ud)
	{
	case RM_ENABLED:	snprintf(out, (size_t)max, "Ragdoll: %s", sSetEnabled ? "On" : "Off"); break;
	case RM_KEYS:		snprintf(out, (size_t)max, "Toggle on foot: R3 / F8"); break;
	case RM_GRAVITY:	snprintf(out, (size_t)max, "Gravity: %d%%", sSetGravityPct); break;
	case RM_BOUNCE:		snprintf(out, (size_t)max, "Bounce: %d%%", sSetBouncePct); break;
	case RM_TONE:		snprintf(out, (size_t)max, "Muscle tone: %s", sSetTone ? "On" : "Off"); break;
	case RM_CARS:		snprintf(out, (size_t)max, "Car collision: %s", sSetCars ? "On" : "Off"); break;
	case RM_SOUNDS:		snprintf(out, (size_t)max, "Impact sounds: %s", sSetSounds ? "On" : "Off"); break;
	case RM_VOLUME:		snprintf(out, (size_t)max, "Impact volume: %d%%", sSetVolume); break;
	case RM_PUSH:	snprintf(out, (size_t)max, "Push strength: %d", sSetPush); break;
	case RM_LAUNCH:	snprintf(out, (size_t)max, "Launch up (numpad 8/2/4/6/5/0 push)"); break;
	case RM_CARHIT:	snprintf(out, (size_t)max, "Cars ragdoll player: %s", sSetCarHit ? "On" : "Off"); break;
	case RM_FORCE:	snprintf(out, (size_t)max, "Car impact force: %d%%", sSetCarForce); break;
	case RM_BLOOD:	snprintf(out, (size_t)max, "Blood effects: %s", sSetBlood ? "On" : "Off"); break;
	case RM_BLOODAMT:	snprintf(out, (size_t)max, "Blood amount: %d%%", sSetBloodPct); break;
	case RM_BAIL:	snprintf(out, (size_t)max, "Bail out at speed: %s", sSetBail ? "On" : "Off"); break;
	case RM_ROUGH:	snprintf(out, (size_t)max, "Surface roughness: %d%%", sSetRough); break;
	case RM_FALL:	snprintf(out, (size_t)max, "Fall ragdoll: %s", sSetFall ? "On" : "Off"); break;
	case RM_JUMP:	snprintf(out, (size_t)max, "Jump (L1 / Space): %s", sSetJump ? "On" : "Off"); break;
	case RM_JUMPH:	snprintf(out, (size_t)max, "Jump height: %d%%", sSetJumpPct); break;
	case RM_DEBUGMAN:	snprintf(out, (size_t)max, "Debug manual trigger: %s", sSetDebugManual ? "On" : "Off"); break;
	case RM_WORLD:	snprintf(out, (size_t)max, "World collision: %s", sSetWorld ? "On" : "Off"); break;
	case RM_MESHHULL:	snprintf(out, (size_t)max, "Car collider from mesh: %s", sSetMeshHull ? "On" : "Off"); break;
	case RM_COAST:	snprintf(out, (size_t)max, "Abandoned car coasts: %s", sSetCoast ? "On" : "Off"); break;
	case RM_GETUP:	snprintf(out, (size_t)max, "Auto get up after hit: %s", sSetAutoGetUp ? "On" : "Off"); break;
	case RM_OVERLAY:	snprintf(out, (size_t)max, "Bone overlay (F10): %s", sSetOverlay ? "On" : "Off"); break;
	case RM_TRAFFIC:	snprintf(out, (size_t)max, "Traffic ignores ped: %s", sSetTrafficIgnore ? "On" : "Off"); break;
	default:		out[0] = 0; break;
	}
}

static int RmActivate(void* ud, int dir)
{
	switch (*(int*)ud)
	{
	case RM_ENABLED:
		sSetEnabled = !sSetEnabled;
		gJerBailOutAtSpeed = sSetBail && sSetEnabled;

		if (!sSetEnabled)
			ragdoll_set_state(RAGDOLL_NONE);
		break;
	case RM_GRAVITY:	sSetGravityPct = RmStep(sSetGravityPct, dir ? dir : 1, 10, 30, 300); break;
	case RM_BOUNCE:		sSetBouncePct = RmStep(sSetBouncePct, dir ? dir : 1, 5, 0, 60); break;
	case RM_TONE:		sSetTone = !sSetTone; break;
	case RM_CARS:		sSetCars = !sSetCars; break;
	case RM_SOUNDS:		sSetSounds = !sSetSounds; break;
	case RM_VOLUME:		sSetVolume = RmStep(sSetVolume, dir ? dir : 1, 10, 0, 100); break;
	case RM_OVERLAY:	sSetOverlay = !sSetOverlay; break;
	case RM_PUSH:	sSetPush = RmStep(sSetPush, dir ? dir : 1, 2, 2, 40); break;
	case RM_LAUNCH:	sCause = "menu-launch"; QueuePush(v3(0.0f, -(float)sSetPush * 1.4f, 0.0f), 0.0f); break;
	case RM_CARHIT:	sSetCarHit = !sSetCarHit; break;
	case RM_GETUP:	sSetAutoGetUp = !sSetAutoGetUp; break;
	case RM_FORCE:	sSetCarForce = RmStep(sSetCarForce, dir ? dir : 1, 10, 50, 300); break;
	case RM_BLOOD:	sSetBlood = !sSetBlood; break;
	case RM_BLOODAMT:	sSetBloodPct = RmStep(sSetBloodPct, dir ? dir : 1, 25, 25, 200); break;
	case RM_BAIL:	sSetBail = !sSetBail; gJerBailOutAtSpeed = sSetBail && sSetEnabled; break;
	case RM_ROUGH:	sSetRough = RmStep(sSetRough, dir ? dir : 1, 10, 0, 200); break;
	case RM_FALL:	sSetFall = !sSetFall; break;
	case RM_JUMP:	sSetJump = !sSetJump; break;
	case RM_JUMPH:	sSetJumpPct = RmStep(sSetJumpPct, dir ? dir : 1, 10, 50, 200); break;
	case RM_DEBUGMAN:	sSetDebugManual = !sSetDebugManual; break;
	case RM_WORLD:	sSetWorld = !sSetWorld; break;
	case RM_MESHHULL:	sSetMeshHull = !sSetMeshHull; break;
	case RM_COAST:	sSetCoast = !sSetCoast; gJerBailCoast = sSetCoast; break;
	case RM_TRAFFIC:	sSetTrafficIgnore = !sSetTrafficIgnore; jer_civ_ignore_ped(sSetTrafficIgnore); break;
	default:		return JER_PAUSE_QUIT_NONE;
	}

	RmSave();
	return JER_PAUSE_QUIT_NONE;
}

/* the page is split into submenus so it fits on screen */
static const JER_PAUSE_MENU_ITEM kRmPhysItems[] =
{
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_GRAVITY], NULL, 1 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_BOUNCE], NULL, 1 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_ROUGH], NULL, 1 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_TONE], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_PUSH], NULL, 1 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_LAUNCH], NULL, 0 },
};
static const JER_PAUSE_MENU kRmPhys = { "Physics", kRmPhysItems, (int)(sizeof(kRmPhysItems) / sizeof(kRmPhysItems[0])), "pedhacks.ragdoll.physics" };

static const JER_PAUSE_MENU_ITEM kRmCarItems[] =
{
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_CARHIT], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_FALL], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_JUMP], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_JUMPH], NULL, 1 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_DEBUGMAN], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_FORCE], NULL, 1 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_GETUP], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_BAIL], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_COAST], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_MESHHULL], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_WORLD], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_TRAFFIC], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_CARS], NULL, 0 },
};
static const JER_PAUSE_MENU kRmCar = { "Cars & bail-out", kRmCarItems, (int)(sizeof(kRmCarItems) / sizeof(kRmCarItems[0])), "pedhacks.ragdoll.cars" };

static const JER_PAUSE_MENU_ITEM kRmSndItems[] =
{
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_SOUNDS], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_VOLUME], NULL, 1 },
};
static const JER_PAUSE_MENU kRmSnd = { "Sound", kRmSndItems, (int)(sizeof(kRmSndItems) / sizeof(kRmSndItems[0])), "pedhacks.ragdoll.sound" };

static const JER_PAUSE_MENU_ITEM kRmTestItems[] =
{
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_OVERLAY], NULL, 0 },
};
static const JER_PAUSE_MENU kRmTest = { "Debug", kRmTestItems, (int)(sizeof(kRmTestItems) / sizeof(kRmTestItems[0])), "pedhacks.ragdoll.test" };

static const JER_PAUSE_MENU_ITEM kRmFxItems[] =
{
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_BLOOD], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_BLOODAMT], NULL, 1 },
};
static const JER_PAUSE_MENU kRmFx = { "Effects", kRmFxItems, (int)(sizeof(kRmFxItems) / sizeof(kRmFxItems[0])), "pedhacks.ragdoll.fx" };

static const JER_PAUSE_MENU_ITEM kRmItems[] =
{
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_ENABLED], NULL, 0 },
	{ NULL, RmLabel, RmActivate, &kRmIds[RM_KEYS], NULL, 0 },
	{ "Physics", NULL, NULL, NULL, &kRmPhys, 0 },
	{ "Cars & bail-out", NULL, NULL, NULL, &kRmCar, 0 },
	{ "Sound", NULL, NULL, NULL, &kRmSnd, 0 },
	{ "Effects", NULL, NULL, NULL, &kRmFx, 0 },
	{ "Active", NULL, NULL, NULL, &kActMenu, 0 },
	{ "Stumble", NULL, NULL, NULL, &kStmMenu, 0 },
	{ "Debug", NULL, NULL, NULL, &kRmTest, 0 },
	{ "Anim clips", NULL, NULL, NULL, &kAnimClipsMenu, 0 },
};

static const JER_PAUSE_MENU kRmMenu = { "Ragdoll", kRmItems, (int)(sizeof(kRmItems) / sizeof(kRmItems[0])), "pedhacks.ragdoll" };

/* a level started or restarted: every ped, car and texture pointer the bodies, the car caches and the blood
 * decals held is dead, and FrameCnt may have gone back to 0 */
static int RagdollOnGameStart(void* userdata, void* args)
{
	int i;

	(void)userdata; (void)args;

	BodiesInit();
	jer_anim_clear_bone_matrices();
	sAir = 0;
	sAirFrame = -1000;
	sJumpPrev = 0;
	sPadFrame = -1000;
	sBoOn = 0;
	sActLastFrame = -1000;
	sNumBoxes = 0;

	for (i = 0; i < MAX_CARS + 2; i++)
	{
		sCarPrevFrame[i] = 0;
		sCarPrev[i][0] = sCarPrev[i][1] = sCarPrev[i][2] = 0.0f;
		sCarVelCache[i][0] = sCarVelCache[i][1] = sCarVelCache[i][2] = 0.0f;
	}

	/* the car triangle meshes are keyed by model slot and verified by signature, but the car in a slot
	 * may be a different one now: drop them so they rebuild */
	for (i = 0; i < RD_MESH_SLOTS; i++)
	{
		if (sMesh[i].tri != NULL)
		{
			free(sMesh[i].tri);
			sMesh[i].tri = NULL;
		}

		sMesh[i].state = 0;
		sMesh[i].n = 0;
		sMesh[i].sig = 0;
	}

	memset(sBlPart, 0, sizeof(sBlPart));
	memset(sBlSplat, 0, sizeof(sBlSplat));
	sBlSplatNext = sBlPartNext = 0;
	sBlStep = -1;
	sBlNextBurst = sBlSmearUntil = sBlSmearNext = 0;

	return JER_RESULT_CONTINUE;
}

/* ---- hit-position impulses (bullets, explosions) -------------------------
 * A velocity change (units / tick, y down) given to the joint nearest a world point; the joint's
 * bone neighbours follow with HitShare falloff. strength is the speed given to the hit joint. */
#define RD_IMPULSE_REACH	45.0f	/* a hit within this many units of a joint counts (render frame) */
#define RD_IMPULSE_MAX		40.0f	/* clamp on one impulse's speed, units / tick */
#define RD_BULLET_PER_DMG	0.08f	/* bullet impulse: hit-joint speed per point of weapon damage (25 dmg pistol = 2, 70 shotgun = 5.6) */
#define RD_BLAST_PER_STRENGTH	0.35f	/* explosion impulse: joint speed at the centre, per unit of strength (pass 100 for a rocket) */
#define RD_BLAST_RADIUS		600.0f	/* explosions push bodies out to here, falling off linearly to 0 */
#define RD_BLAST_UP		0.35f	/* extra upward share of a blast push */
#define RD_BLAST_STRENGTH	100	/* strength used for the stock explosion hook (bang types) */

static void ImpulseBody(RdBody* b, int j, V3 dv)
{
	int i;
	float l = vlen(dv);

	if (l > RD_IMPULSE_MAX)
		dv = vmul(dv, RD_IMPULSE_MAX / l);

	sB = b;
	sFrozen = 0;
	sSettle = 0;

	for (i = 0; i < RD_NJ; i++)
		sQ[i] = vsub(sQ[i], vmul(dv, HitShare(j, i)));
}

/* nearest live body joint to p (render frame); returns the body (NULL if none within reach) */
static RdBody* NearestJoint(V3 p, float reach, int* jointOut, float* distOut)
{
	RdBody* best = NULL;
	float bd = reach;
	int k, i;

	for (k = 0; k < RD_MAX_BODIES; k++)
	{
		RdBody* b = &sBodies[k];

		if (b->b_sState != RD_ACTIVE)
			continue;

		sB = b;

		for (i = 0; i < RD_NJ; i++)
		{
			float d = vlen(vsub(sP[i], p));

			if (d < bd)
			{
				bd = d;
				best = b;
				*jointOut = i;
			}
		}
	}

	sB = &sBodies[0];
	*distOut = bd;
	return best;
}

/* a bullet: `pos` is the world hit point, `dir` the shot direction (any length), `damage` the weapon's
 * damage. Pushes the nearest ragdoll joint along dir. Returns 1 if a ragdoll took it. */
int ragdoll_impulse_at(const int pos[3], const int dir[3], int damage)
{
	V3 d = v3((float)dir[0], (float)dir[1], (float)dir[2]);
	float l = vlen(d);
	RdBody* b;
	int j = 0;
	float dist;

	if (l < 1e-3f || damage <= 0)
		return 0;

	b = NearestJoint(v3((float)pos[0], (float)pos[1], (float)pos[2]), RD_IMPULSE_REACH, &j, &dist);

	if (b == NULL)
		return 0;

	ImpulseBody(b, j, vmul(d, RD_BULLET_PER_DMG * (float)damage / l));
	return 1;
}

/* an explosion at `centre` (render frame): every ragdoll joint within RD_BLAST_RADIUS is pushed away
 * from it, linear falloff, plus a lift. Each body gets one push, at its nearest joint. Returns bodies hit. */
int ragdoll_blast(const int centre[3], int strength)
{
	V3 c = v3((float)centre[0], (float)centre[1], (float)centre[2]);
	int k, i, n = 0;

	for (k = 0; k < RD_MAX_BODIES; k++)
	{
		RdBody* b = &sBodies[k];
		float bd = 1e9f;
		int bj = -1;
		V3 away;
		float l, f;

		if (b->b_sState != RD_ACTIVE)
			continue;

		sB = b;

		for (i = 0; i < RD_NJ; i++)
		{
			float d = vlen(vsub(sP[i], c));

			if (d < bd) { bd = d; bj = i; }
		}

		if (bj < 0 || bd >= RD_BLAST_RADIUS)
			continue;

		away = vsub(sP[bj], c);
		l = vlen(away);
		away = (l > 1e-3f) ? vmul(away, 1.0f / l) : v3(0, -1, 0);
		away.y -= RD_BLAST_UP;			/* y is down: -y lifts */
		f = (1.0f - bd / RD_BLAST_RADIUS) * RD_BLAST_PER_STRENGTH * (float)strength;
		ImpulseBody(b, bj, vmul(away, f));
		n++;
	}

	sB = &sBodies[0];
	return n;
}

/* stock + themed explosions: the engine's pos is the world frame (y up); the ragdoll frame is y down */
static int RagdollOnExplosionSpawn(void* ud, void* args)
{
	JER_ARGS_EXPLOSION_SPAWN* a = (JER_ARGS_EXPLOSION_SPAWN*)args;
	const VECTOR* v = (const VECTOR*)a->pos;
	int c[3];

	(void)ud;

	if (v != NULL)
	{
		c[0] = v->vx; c[1] = -v->vy; c[2] = v->vz;
		ragdoll_blast(c, RD_BLAST_STRENGTH);
	}

	return JER_RESULT_CONTINUE;
}

void ragdoll_register(JERICHO_CONTEXT* ctx)
{
	sSetEnabled = jer_config_get_bool(RD_CFG_MOD, "ragdoll_enabled", 1);
	sSetGravityPct = jer_config_get_int(RD_CFG_MOD, "ragdoll_gravity_pct", 100);
	sSetBouncePct = jer_config_get_int(RD_CFG_MOD, "ragdoll_bounce_pct", 30);
	sSetTone = jer_config_get_bool(RD_CFG_MOD, "ragdoll_tone", 1);
	sSetCars = jer_config_get_bool(RD_CFG_MOD, "ragdoll_cars", 1);
	sSetSounds = jer_config_get_bool(RD_CFG_MOD, "ragdoll_sounds", 1);
	sSetVolume = jer_config_get_int(RD_CFG_MOD, "ragdoll_volume_pct", 100);
	sSetTrafficIgnore = jer_config_get_bool(RD_CFG_MOD, "ragdoll_traffic_ignore", 0);
	jer_civ_ignore_ped(sSetTrafficIgnore);
	sSetOverlay = jer_config_get_bool(RD_CFG_MOD, "ragdoll_bone_overlay", 0);
	sSetPush = jer_config_get_int(RD_CFG_MOD, "ragdoll_push", 10);
	sSetCarHit = jer_config_get_bool(RD_CFG_MOD, "ragdoll_car_hit", 1);
	sSetAutoGetUp = jer_config_get_bool(RD_CFG_MOD, "ragdoll_auto_getup", 1);
	sSetCarForce = jer_config_get_int(RD_CFG_MOD, "ragdoll_car_force_pct", 100);
	sSetBail = jer_config_get_bool(RD_CFG_MOD, "ragdoll_bail_out", 0);
	sSetCoast = jer_config_get_bool(RD_CFG_MOD, "ragdoll_coast", 1);
	sSetMeshHull = jer_config_get_bool(RD_CFG_MOD, "ragdoll_mesh_hull", 1);
	sSetWorld = jer_config_get_bool(RD_CFG_MOD, "ragdoll_world", 1);
	sSetFall = jer_config_get_bool(RD_CFG_MOD, "ragdoll_fall", 1);
	sSetJump = jer_config_get_bool(RD_CFG_MOD, "ragdoll_jump", 1);
	sSetJumpPct = jer_config_get_int(RD_CFG_MOD, "ragdoll_jump_pct", 100);
	sSetDebugManual = jer_config_get_bool(RD_CFG_MOD, "ragdoll_debug_manual", 0);
	sSetRough = jer_config_get_int(RD_CFG_MOD, "ragdoll_roughness_pct", 100);
	gJerBailCoast = sSetCoast;
	sSetBlood = jer_config_get_bool(RD_CFG_MOD, "ragdoll_blood", 0);
	sSetBloodPct = jer_config_get_int(RD_CFG_MOD, "ragdoll_blood_pct", 100);
	gJerBailOutAtSpeed = sSetBail && sSetEnabled;
	ActiveRegister(ctx);
	StumbleRegister();
	jer_pause_menu_register(&kRmMenu);
	jer_log("[pedhacks/ragdoll] pause page registered as menu #%d (id pedhacks.ragdoll, same API as crumple/fulltwist)\n", jer_pause_menu_count());

	BodiesInit();
	Stop("register");
	sKeyDown = 0;

	ctx->jer_register_hook(ctx, JER_EVENT_PED_MOVE, RagdollOnPedMove, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_INPUT, RagdollOnPedInput, NULL, -10000);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_POSE, RagdollOnPedPose, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_SKELETON, RagdollOnPedSkeleton, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_DRAW_WORLD, RagdollOnDrawWorld, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_GAME_START, RagdollOnGameStart, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_EXPLOSION_SPAWN, RagdollOnExplosionSpawn, NULL, 50);	/* after the weapon mods' own handlers */
	ctx->jer_log(ctx, "[pedhacks/ragdoll] registered (F8 / pad R3: none <-> full ragdoll on foot)\n");
}
