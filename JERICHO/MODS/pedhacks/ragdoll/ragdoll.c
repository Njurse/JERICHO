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

#include "ragdoll.h"
#include "../anim/anim.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef PSX
#include <SDL.h>
#endif

/* ------------------------------------------------------------------ */
/* Tunables (world units: the engine's, ~1 unit = 1 cm)                */
/* ------------------------------------------------------------------ */

#define RD_TOGGLE_KEY		SDL_SCANCODE_F8
#define RD_OVERLAY_KEY		SDL_SCANCODE_F10	/* bone overlay (F9 is AntFarm's) */
#define RD_TOGGLE_PAD		MPAD_R1		/* controller: right bumper (unused by the stock on-foot controls) */
#define RD_MOMENTUM_MAX		25.0f	/* clamp on the carried-over speed, units / tick */
#define RD_GRAVITY		1.1f	/* units / tick^2, +y is down. ~1 unit = 1 cm, game logic
					 * ticks at 30 Hz: 980 cm/s^2 / 900 = 1.09 per tick^2 */
#define RD_DAMPING		0.998f	/* velocity kept per tick */
#define RD_ITERATIONS		12
#define RD_GROUND_FRICTION	0.44f	/* tangential speed kept per grounded tick (low speed) */
#define RD_SLIDE_DECEL		1.6f	/* a fast slide loses at most this much speed per grounded tick (units/tick) */
#define RD_BAIL_CLAMP		200.0f	/* max joint speed after a bail-out (a car can be going much faster than a hit) */
#define RD_BAIL_KICK		0.10f	/* outward kick through the door, fraction of the car speed */
#define RD_BAIL_TUMBLE		0.004f	/* forward pitch rate (rad/tick) per unit of car speed, capped */
#define RD_LIMB_THICKNESS	6.0f	/* non-foot joints rest this far above the plane */
#define RD_BIAS_CLAMP		30.0f	/* max trusted lowest-joint-to-ground offset */
#define RD_SHOVE_FWD		0.8f	/* initial upper-body shove, units / tick */
#define RD_SHOVE_SIDE		0.2f
#define RD_MOVE_TIMEOUT		120	/* ticks with no move/input/draw at all = ped is gone */

/* car collision: oriented boxes from the engine's own car data */
#define RD_CAR_NEAR		700.0f	/* only cars this close (x/z) to the pelvis are tested */
#define RD_CAR_MAX		6	/* at most this many cars per tick */
#define RD_CAR_FRICTION		0.37f	/* tangential speed lost against a car surface */
#define RD_CAR_TRANSFER		1.0f	/* share of the car's velocity given to a hit joint */
/* car hits (idle ped struck by a moving car) and getting up afterwards */
#define RD_HIT_MIN_SPEED	6.0f	/* car units / tick to count as a hit (~6 km/h) */
#define RD_HIT_MIN_CLOSING	5.0f	/* units/tick the car must close on the ped along the contact normal */
#define RD_HIT_RADIUS		16.0f	/* body sphere radius used for the hit test */
#define RD_CAR_IMPACT_GAIN	1.6f	/* x car speed: a car (~1500 kg) hitting an 80 kg body, e ~0.3, plus the push that follows */	/* ped speed / car speed (80 kg vs ~1500 kg, mostly inelastic) */
#define RD_HIT_UP		0.35f	/* extra upward speed as a share of the car speed */
#define RD_SETTLE_SPEED		0.7f	/* every joint slower than this (units / tick) counts as settled */
#define RD_SETTLE_TICKS		40	/* ~1.3 s settled, then get up */
#define RD_GETUP_MIN_TICKS	45	/* never get up sooner than this after going down */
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
#define RD_SND_RATE		22050	/* sources above this are downsampled on load */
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

static int sState = RD_IDLE;
static void* sPed = NULL;		/* the DRAWN player ped (latched in the pose hook) */
static void* sMovePed = NULL;		/* the MOVED player ped (latched in the move hook) */
static int sLastMoveFrame;
static int sLastStepFrame = -1;
static int sKeyDown;
/* runtime settings (pause menu, saved in the JERICHO config under "pedhacks") */
static int sSetEnabled = 1;
static int sSetGravityPct = 100;	/* percent of RD_GRAVITY */
static int sSetBouncePct = 30;		/* restitution, percent (RD_BOUNCE) */
static int sSetTone = 1;
static int sSetCars = 1;
static int sSetSounds = 1;
static int sSetRough = 100;	/* surface roughness, percent */
static int sSetWorld = 1;	/* walls / scenery collision */
static int sSetMeshHull = 1;	/* car hull from the car mesh instead of the box */
static int sSetCoast = 1;	/* the car you bailed out of keeps rolling */
static int sSetOverlay = 0;	/* debug: draw the player ped's bones */
static int sOvKeyDown;
static V3 sOvPose[RD_NB];	/* the pose being drawn, world, captured in the skeleton hook */
static int sOvFrame = -1000;
static V3 sTravel;		/* the ped's real travel velocity (position delta per tick), idle only */
static V3 sPedPrev;
static int sPedPrevFrame = -1000;
static int sSetCarForce = 100;	/* car impact force, percent of RD_CAR_IMPACT_GAIN */
static int sSetBail = 0;	/* leave a moving car by being thrown out of it */
static int sHitJoint = -1;	/* the joint a car hit made contact with */
static int sSetPush = 10;	/* test push strength, units / tick */
static int sSetDebugManual = 0;	/* F8 / pad R1 / numpad / companion / menu launch may START a ragdoll (debug only) */
static int sSetFall = 1;	/* a big fall ragdolls the player */
static int sSetJump = 1;	/* on-foot jump (L1 / Left Shift) */
static int sSetJumpPct = 100;	/* jump height, percent */
static int sSetCarHit = 1;	/* a car that hits the on-foot player ragdolls them */
static int sSetAutoGetUp = 1;	/* after a car hit: get up once settled */
static V3 sPendPush;		/* queued push (world velocity change), applied in the next Step */
static float sPendSpin;
static int sPendOn;
static const char* sCause;	/* who is starting the ragdoll (logged on every start) */
static int sBailGraceUntil, sBailTrackUntil, sBailTrackCar = -1;
static float sBailTrackPrev[3];
static int sBailTrackPrevFrame = -1000;
static int sPushHeld;	/* ticks a numpad push key has been held while idle */
static int sBailCarId = -1, sBailCarUntil;	/* the car just left: no hull collision with it for a moment */
static int sBailPending;	/* thrown from a car: seed from the seat with the car's velocity */
static V3 sBailV, sBailCar, sBailOut;
static int sBailFrame;	/* FrameCnt when the bail was requested */
static float sBailCarY, sBailYaw, sBailHalfW;
static int sHitPending;		/* a car hit started this ragdoll: apply sHitVel at capture */
static V3 sHitVel;
static int sHitTriggered;	/* this ragdoll was started by a car (it auto gets up) */
static int sSettle;
static int sDownFrame;
static int sCooldownUntil;
static int sPushKeyDown[6];
static int sPadPushPrev;
static M3 sFcap;		/* the animated body frame at capture */
static M3 sAcap[RD_NB];		/* the animated accumulated bone matrices at capture */
static V3 sDcap[RD_NB];		/* the animated segment directions at capture */
static V3 sCapP[RD_NB];
static int sHaveA;
static int sPubLogs;
static V3 sFwdRestW = { 0, 0, 1 };
static int sSetTrafficIgnore = 0;	/* civilian traffic does not brake for the on-foot player */
static int sSetVolume = 100;		/* impact sound volume, percent */
static int sPadDown;
static unsigned int sPadPrevWord;
static int sPadUpTicks;	/* consecutive ticks R1 has been up */
static int sPadFrame = -1000;
static int sToneAge;
static int sToggleLogs;
static V3 sAnimCur[RD_NB];		/* the player ped's animated joint positions, last tick seen */
static int sAnimCurFrame = -1000;
static int sStartSpeed;		/* ped speed when the ragdoll was switched on */
static int sStartDir;		/* ... and its heading */
static int sTouchPrev[RD_NB];
static int sSndNextFrame;
static int sCarSndNext;
static unsigned int sSndRng = 12345u;

static V3 sP[RD_NB];		/* current joint positions (world) */
static V3 sQ[RD_NB];		/* previous joint positions */
static V3 sOff[RD_NB];		/* rest offset to kPrev[i], ped-local */
static float sLen[RD_NB];	/* its length */
static M3 sRdir;		/* ped-local -> world at capture */
static M3 sFrestWorld;		/* rest body frame in world (Rdir * local frame) */
static V3 sFwdLocal = { 0, 0, -1 };	/* the model's forward in ped-local space (from the toe offsets) */
static V3 sFwdC;		/* ped forward, in rest-frame coordinates */
static float sBias;		/* lowest-joint-to-ground offset at capture */
static float sClusterD[RD_NCLUSTER][RD_NCLUSTER];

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

static float sInvMass[RD_NB];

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

		sP[b] = vadd(sP[b], vmul(vsub(target, sP[b]), 0.5f));
	}
}

/* keep point p at least r from the segment s0-s1 (moves p only) */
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
		sP[p] = vadd(sP[p], vmul(d, RD_SELF_STRENGTH * (r - l) / l));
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
#define RD_MU			0.8f	/* Coulomb coefficient (times gravity) added to the slide decel */
#define RD_DECEL_BASE		0.60f	/* slide decel scale with one joint down ... */
#define RD_DECEL_PER_JOINT	0.20f	/* ... plus this per extra grounded joint ... */
#define RD_DECEL_JOINT_CAP	8	/* ... up to this many */
#define RD_BAIL_FRICTION	0.30f	/* share of the friction kept during the bail grace window */
#define RD_ROLL_RESIST		0.08f	/* share of a grounded joint's speed relative to the pelvis lost per tick */
#define RD_STICK_SPEED		1.0f	/* below this tangential speed (units/tick) ... */
#define RD_STICK_KEEP		0.15f	/* ... only this share is kept: it stops */
#define RD_JITTER		0.25f	/* +- friction jitter per joint per tick */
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

typedef struct CarBox
{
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

/* ---- mesh hull ----------------------------------------------------------
 * The car model's vertices are reduced once per model slot to two k-DOPs
 * (convex solids bounded by a fixed set of ~32 plane directions, each pushed
 * out to the farthest vertex): a lower body piece and a cabin piece above the
 * belt. The union follows the real silhouette (hood / windscreen / roof /
 * boot) without a full hull build, caps at RD_HULL_MAX planes a piece, and
 * is stored in the car's local frame (a = width, u = up, f = length) so each
 * tick only transforms the planes. A model that cannot be read, or whose mesh
 * disagrees with colBox wildly, keeps the box hull. */
#define RD_DOP_DIRS	32
#define RD_DOP_SLOTS	16

typedef struct LocalDop
{
	int state;	/* 0 unbuilt, 1 ready, -1 failed */
	int n[2];
	float nrm[2][RD_DOP_DIRS][3];
	float off[2][RD_DOP_DIRS];
} LocalDop;

static LocalDop sDop[RD_DOP_SLOTS];

static int DopDirs(float d[RD_DOP_DIRS][3])
{
	int n = 0, i, j, k;
	static const float tilt[6] = { 15.0f, 30.0f, 45.0f, 60.0f, 75.0f, 0.0f };

	for (i = -1; i <= 1; i++)
		for (j = -1; j <= 1; j++)
			for (k = -1; k <= 1; k++)
			{
				float l = sqrtf((float)(i * i + j * j + k * k));

				if (l < 0.5f || n >= 26)
					continue;

				d[n][0] = (float)i / l; d[n][1] = (float)j / l; d[n][2] = (float)k / l;
				n++;
			}

	/* extra slopes in the length/up plane: hood, windscreen, rear window */
	for (i = 0; i < 5 && n < RD_DOP_DIRS - 1; i++)
	{
		float t = tilt[i] * 3.14159265f / 180.0f;

		d[n][0] = 0.0f; d[n][1] = sinf(t); d[n][2] = cosf(t); n++;
		d[n][0] = 0.0f; d[n][1] = sinf(t); d[n][2] = -cosf(t); n++;
	}

	return n;
}

static int BuildDop(int slot, const CAR_DATA* cp)
{
	LocalDop* d = &sDop[slot];

	MODEL* mdl;
	const SVECTOR* vt;
	int nv, i, k, piece, ymin = 32767, ymax = -32768;
	float dirs[RD_DOP_DIRS][3];
	int nd;
	float wTop = 0, wBot = 0, upSign, ulo = 1e9f, uhi = -1e9f, belt;
	float bx = 0, bz = 0;

	d->state = -1;

	if (cp->ap.carCos == NULL || cp->ap.model < 0 || cp->ap.model >= MAX_CAR_RESIDENT_MODELS)
		return 0;

	mdl = gCarCleanModelPtr[cp->ap.model];
	vt = (mdl != NULL) ? (const SVECTOR*)_MDL_GETTER_vertices(mdl) : NULL;
	nv = (mdl != NULL) ? (int)mdl->num_vertices : 0;

	if (vt == NULL || nv < 8)
		return 0;

	for (i = 0; i < nv; i++)
	{
		if (vt[i].vy < ymin) ymin = vt[i].vy;
		if (vt[i].vy > ymax) ymax = vt[i].vy;
	}

	/* which way is up: the roof is narrower than the sills */
	for (i = 0; i < nv; i++)
	{
		float w = fabsf((float)vt[i].vx);
		float f = (float)(vt[i].vy - ymin) / (float)(ymax - ymin + 1);

		if (f < 0.2f && w > wBot) wBot = w;	/* low-y end */
		if (f > 0.8f && w > wTop) wTop = w;	/* high-y end */
	}

	/* PSX models are y-down: the high-y end is the underside unless the narrow end says otherwise */
	upSign = (wTop < wBot * 0.95f) ? 1.0f : -1.0f;

	for (i = 0; i < nv; i++)
	{
		float u = upSign * (float)vt[i].vy;

		if (u < ulo) ulo = u;
		if (u > uhi) uhi = u;
		bx += (float)vt[i].vx; bz += (float)vt[i].vz;
	}

	/* mesh vs colBox sanity: half extents agree within a factor of two */
	{
		float mw = 0, ml = 0;

		for (i = 0; i < nv; i++)
		{
			float x = fabsf((float)vt[i].vx), z = fabsf((float)vt[i].vz);

			if (x > mw) mw = x;
			if (z > ml) ml = z;
		}

		if (cp->ap.carCos->colBox.vx < 10 || cp->ap.carCos->colBox.vz < 10 ||
		    mw < 0.5f * cp->ap.carCos->colBox.vx || mw > 2.0f * cp->ap.carCos->colBox.vx ||
		    ml < 0.5f * cp->ap.carCos->colBox.vz || ml > 2.0f * cp->ap.carCos->colBox.vz)
		{
			jer_log("ragdoll: mesh hull slot %d rejected (mesh %d x %d vs colBox %d x %d)\n", slot, (int)mw, (int)ml,
				(int)cp->ap.carCos->colBox.vx, (int)cp->ap.carCos->colBox.vz);
			return 0;
		}
	}

	nd = DopDirs(dirs);
	belt = ulo + 0.45f * (uhi - ulo);

	for (piece = 0; piece < 2; piece++)
	{
		int cnt = 0;

		for (k = 0; k < nd; k++)
			d->off[piece][k] = -1e9f;

		for (i = 0; i < nv; i++)
		{
			float x = (float)vt[i].vx, y = upSign * (float)vt[i].vy, z = (float)vt[i].vz;

			/* lower piece: everything up to a bit above the belt; cabin: from a bit below it */
			if (piece == 0 && y > belt + 0.05f * (uhi - ulo))
				continue;
			if (piece == 1 && y < belt - 0.05f * (uhi - ulo))
				continue;

			cnt++;

			for (k = 0; k < nd; k++)
			{
				float o = dirs[k][0] * x + dirs[k][1] * y + dirs[k][2] * z;

				if (o > d->off[piece][k])
					d->off[piece][k] = o;
			}
		}

		if (cnt < 4)
		{
			d->n[piece] = 0;
			continue;
		}

		for (k = 0; k < nd; k++)
		{
			d->nrm[piece][k][0] = dirs[k][0];
			d->nrm[piece][k][1] = dirs[k][1];
			d->nrm[piece][k][2] = dirs[k][2];
		}

		d->n[piece] = nd;
	}

	if (d->n[0] == 0)
		return 0;

	d->state = 1;
	jer_log("ragdoll: mesh hull slot %d: %d verts -> %d + %d planes, up=%s, half w=%d l=%d belt=%d top=%d (colBox %d,%d,%d) centre=(%d,%d)\n",
		slot, nv, d->n[0], d->n[1], upSign > 0 ? "+y" : "-y", (int)((float)(ymax - ymin) * 0.5f), 0, (int)belt, (int)uhi,
		(int)cp->ap.carCos->colBox.vx, (int)cp->ap.carCos->colBox.vy, (int)cp->ap.carCos->colBox.vz,
		(int)(bx / (float)nv), (int)(bz / (float)nv));
	return 1;
}

/* transform the slot's local planes into the car's current frame */
static int BuildMeshHull(CarBox* b, const CAR_DATA* cp)
{
	int slot = cp->ap.model, piece, k;
	LocalDop* d;
	V3 a = b->ax[0], f = b->ax[2], u = b->ax[1];

	if (!sSetMeshHull || slot < 0 || slot >= RD_DOP_SLOTS)
		return 0;

	d = &sDop[slot];

	if (d->state == 0)
		BuildDop(slot, cp);

	if (d->state != 1)
		return 0;

	if (u.y > 0.0f)
		u = vmul(u, -1.0f);

	for (piece = 0; piece < 2; piece++)
	{
		Hull* h = &b->piece[piece];

		h->n = 0;

		for (k = 0; k < d->n[piece] && h->n < RD_HULL_MAX; k++)
			HullPlane(h, b, a, u, f, d->nrm[piece][k][0], d->nrm[piece][k][1], d->nrm[piece][k][2], d->off[piece][k]);
	}

	return 1;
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

		if (sCarPrevFrame[c] == FrameCnt - 1)
			b->vel = v3(pos.x - sCarPrev[c][0], pos.y - sCarPrev[c][1], pos.z - sCarPrev[c][2]);
		else
			b->vel = v3(0, 0, 0);

		if (!BuildMeshHull(b, cp))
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
static int PushOutOfCar(V3* p, float r, const CarBox* b, V3* normal)
{
	return PushOutOfHull(p, r, &b->piece[0], normal) || PushOutOfHull(p, r, &b->piece[1], normal);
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
			float w = (i == J_JOINT_1 || i == J_NECK || i == J_HEAD || i == J_LSHOULDER || i == J_RSHOULDER) ? 1.15f
				: (i == J_LKNEE || i == J_RKNEE || i == J_LFOOT || i == J_RFOOT || i == J_LTOE || i == J_RTOE) ? 0.55f : 0.9f;
			V3 r = vsub(sP[i], sP[J_ROOT]);
			V3 dv = vmul(sPendPush, w);

			dv = vadd(dv, vmul(vcross(v3(0, -1, 0), r), sPendSpin * 0.01f));
			sQ[i] = vsub(sQ[i], dv);
			velPre[i] = vadd(velPre[i], dv);
		}

		sPendPush = v3(0, 0, 0);
		sPendSpin = 0.0f;
		sPendOn = 0;
	}

	GatherCars();
	ScanWalls(sP[J_ROOT]);

	tone = sSetTone ? 1.0f - (float)sToneAge / (float)RD_TONE_TICKS : 0.0f;

	if (tone < 0.0f)
		tone = 0.0f;

	sToneAge++;

	for (i = 0; i < RD_NJ; i++)
		ground[i] = GroundY(&sP[i]);

	for (it = 0; it < RD_ITERATIONS; it++)
	{
		for (i = 1; i < RD_NJ; i++)
			SolveDistance(kPrev[i], i, sLen[i]);

		for (i = 0; i < RD_NCLUSTER; i++)
			for (j = i + 1; j < RD_NCLUSTER; j++)
				SolveDistance(kCluster[i], kCluster[j], sClusterD[i][j]);

		BodyAxes(&fwd, &down, &latL);
		SolveJoints(fwd, down, latL);

		/* muscle tone: nudge knees and elbows toward a relaxed flexed pose */
		if (tone > 0.0f)
		{
			ToneBend(J_LHIP, J_LKNEE, J_LFOOT, RD_TONE_KNEE_DEG, tone);
			ToneBend(J_RHIP, J_RKNEE, J_RFOOT, RD_TONE_KNEE_DEG, tone);
			ToneBend(J_LSHOULDER, J_LELBOW, J_LHAND, RD_TONE_ELBOW_DEG, tone);
			ToneBend(J_RSHOULDER, J_RELBOW, J_RHAND, RD_TONE_ELBOW_DEG, tone);
		}

		/* bone lengths last so they leave the iteration exact */
		for (i = 1; i < RD_NJ; i++)
			SolveDistance(kPrev[i], i, sLen[i]);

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

				if (PushOutOfCar(&sP[i], RD_LIMB_THICKNESS, &sBoxes[b], &n))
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
		float rn;

		if (hitBox[i] < 0)
			continue;

		rel = vsub(velPre[i], sBoxes[hitBox[i]].vel);
		rn = vdot(rel, hitN[i]);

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

		rel = vmul(rel, 1.0f - RD_CAR_FRICTION);
		nv = vadd(vmul(sBoxes[hitBox[i]].vel, RD_CAR_TRANSFER * RD_CAR_IMPACT_GAIN * (float)sSetCarForce / 100.0f), rel);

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

			if (sSurfLoggedFor != sDownFrame)
			{
				sSurfLoggedFor = sDownFrame;
				jer_log("ragdoll: ground surface id=%d friction x%.2f bounce x%.2f roughness %.2f\n", sfId, (double)sfFric, (double)sfBounce, (double)sSurfRough);
			}

			cell = ((int)sP[i].x >> 5) * 7919 + ((int)sP[i].z >> 5);
			jit = 1.0f + RD_JITTER * (2.0f * Hash01(i, cell, FrameCnt, 1) - 1.0f);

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
					float hb = Hash01(i, cell, FrameCnt, 2), hl = Hash01(i, cell, FrameCnt, 3) - 0.5f;
					float r = sSurfRough * rough, side = hl * 0.12f * r * sp;

					tx += -tz / sp * side;
					tz += tx / sp * side;

					if (hb > 0.6f)
						sP[i].y -= (RD_BUMP_MIN + (RD_BUMP_MAX - RD_BUMP_MIN) * Hash01(i, cell, FrameCnt, 4)) * r;
				}

				/* snag: a sliding joint catches, most of its speed is gone and the body pivots on it */
				if (sp > RD_SNAG_SPEED && grace >= 1.0f)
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

	/* settled: every joint nearly at rest */
	{
		float mv = 0.0f;

		for (i = 0; i < RD_NJ; i++)
		{
			float l = vlen(vsub(sP[i], sQ[i]));

			if (l > mv)
				mv = l;
		}

		sSettle = (mv < RD_SETTLE_SPEED) ? sSettle + 1 : 0;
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
	if (sState != RD_IDLE)
		jer_log("ragdoll: off (%s)\n", why);

	if (sState == RD_ACTIVE && sPed != NULL)
		((LPPEDESTRIAN)sPed)->frame1 = 0;

	sState = RD_IDLE;
	sPed = NULL;
	sMovePed = NULL;
	sLastStepFrame = -1;
	sHitTriggered = 0;
	sHitPending = 0;
	sPendOn = 0;
	sPendPush = v3(0, 0, 0);
	sPendSpin = 0.0f;
	sSettle = 0;
	jer_anim_clear_bone_matrices();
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
	if (p == NULL || p->padId != 0 || p->pedType > OTHER_MODEL)
		return 0;

	if ((void*)p == (void*)player[0].pPed)
		return 1;

	return p->position.vx == player[0].pos[0] && p->position.vz == player[0].pos[2];
}

RagdollState ragdoll_get_state(void)
{
	return (sState == RD_IDLE) ? RAGDOLL_NONE : RAGDOLL_FULL;
}

void ragdoll_set_state(RagdollState want)
{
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
	player[0].pos[0] = px;
	player[0].pos[2] = pz;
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
	if (sState == RD_IDLE && !sSetDebugManual)
		return;	/* pushes only start (or apply to) a ragdoll with the debug row on */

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
	V3 side = vcross(f, v3(0, 1, 0));
	float a = (float)sSetPush * RD_PUSH_ACCEL;
	V3 v = vadd(vmul(f, a * (float)fwdAxis), vmul(side, a * (float)sideAxis));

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

	sCause = "companion";

	if (strcmp(cmd, "on") == 0) { ragdoll_set_state(RAGDOLL_FULL); return 1; }
	if (strcmp(cmd, "off") == 0) { ragdoll_set_state(RAGDOLL_NONE); return 1; }
	if (strcmp(cmd, "toggle") == 0) { ragdoll_set_state(ragdoll_get_state() == RAGDOLL_NONE ? RAGDOLL_FULL : RAGDOLL_NONE); return 1; }

	if (ped == NULL || !PlayerOnFoot())
	{
		jer_log("[pedhacks/ragdoll] command '%s' ignored: player is not on foot\n", cmd);
		return 0;
	}

	f = PushFwd(ped);
	side = vcross(f, v3(0, 1, 0));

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

/* Has a moving car just struck the (animated, idle) player? Tested against a few
 * body spheres of the animated pose with the same car hulls the ragdoll uses. */
static int CheckCarHit(LPPEDESTRIAN ped)
{
	V3 pts[4];
	int ids[4];
	int c = 0, b, k;
	V3 centre;

	if (!sSetCarHit || !sSetEnabled || FrameCnt < sCooldownUntil || !PlayerOnFoot())
		return 0;

	if (FrameCnt - sAnimCurFrame <= 3)
	{
		ids[c] = J_ROOT; pts[c++] = sAnimCur[J_ROOT];
		ids[c] = J_HEAD; pts[c++] = sAnimCur[J_HEAD];
		ids[c] = J_LFOOT; pts[c++] = sAnimCur[J_LFOOT];
		ids[c] = J_RFOOT; pts[c++] = sAnimCur[J_RFOOT];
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
			V3 away = vsub(pts[k], sBoxes[b].c);

			/* the car must be moving towards the body, not away from it */
			if (vdot(sBoxes[b].vel, away) <= 0.0f)
				continue;

			if (PushOutOfCar(&p, RD_HIT_RADIUS, &sBoxes[b], &n))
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
	player[0].pos[0] = v.vx;
	player[0].pos[2] = v.vz;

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

static int sAir, sAirGPrev, sAirFrame = -1000, sJumpPrev, sAirSpeed, sFallPending;
static float sAirH, sAirV, sAirPeak, sFallV;

static void AirTick(LPPEDESTRIAN ped)
{
	int g = ped->position.vy;
	int pid = (player[0].padid >= 0 && player[0].padid < 2) ? (int)player[0].padid : 0;
	int jumpDown = ((Pads[pid].mapped | Pads[pid].direct) & MPAD_L1) != 0;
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

	if (sState == RD_IDLE && CheckCarHit(ped))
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

		if (down && !sPadDown && sPadUpTicks >= 2 && (changed & ~(unsigned int)RD_TOGGLE_PAD) == 0u)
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
		unsigned int pb = (sState == RD_ACTIVE) ? (raw & (MPAD_R2 | MPAD_L2 | MPAD_L1)) : 0u;

		/* held, every tick */
		if (pb && ped_for_push != NULL)
			HeldPush(ped_for_push, ((pb & MPAD_R2) != 0) - ((pb & MPAD_L2) != 0), 0, (pb & MPAD_L1) != 0, 0);

		sPadPushPrev = (int)pb;
	}

	if (down)
		a->pad &= ~RD_TOGGLE_PAD;
	/* nothing else sees the toggle press */

	if (sState != RD_IDLE)
	{
		a->pad = 0;
		a->stickX = 0;
		sLastMoveFrame = FrameCnt;	/* the ped is still in play */
	}

	return JER_RESULT_CONTINUE;
}

/* main-pass pose window: read rest data, step the sim, publish orientations */
static int RagdollOnPedPose(void* userdata, void* args)
{
	JER_ARGS_PED_POSE* a = (JER_ARGS_PED_POSE*)args;
	LPPEDESTRIAN ped = (LPPEDESTRIAN)a->ped;
	int i;

	(void)userdata;

	if (sState == RD_IDLE || ped == NULL)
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

	if (sState != RD_ACTIVE)
		return JER_RESULT_CONTINUE;

	if (FrameCnt != sLastStepFrame)
	{
		sLastStepFrame = FrameCnt;
		Step();
	}

	if (sSetAutoGetUp && sHitTriggered && sSettle >= RD_SETTLE_TICKS && FrameCnt - sDownFrame >= RD_GETUP_MIN_TICKS)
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

	va.vx = (int)a->x; va.vy = (int)a->y; va.vz = (int)a->z;
	vb.vx = (int)b->x; vb.vy = (int)b->y; vb.vz = (int)b->z;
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
	V3 seat, shift, up = v3(0, -1, 0), dn = v3(0, 1, 0), dirT, v[RD_NJ];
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
	 * to the head (brace) */
	for (side = 0; side < 2; side++)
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
		w = vadd(w, vadd(vmul(sBailOut, kick), v3(0.0f, -lift, 0.0f)));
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

			if (FrameCnt - sPedPrevFrame > 4 || vlen(travel) > RD_MOMENTUM_MAX)
				travel = (FrameCnt - sPedPrevFrame > 4) ? shove : vmul(vnorm(travel, v3(0, 0, 0)), RD_MOMENTUM_MAX);

			if (travel.y < -3.0f)
				travel.y = -3.0f;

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
	case RM_KEYS:		snprintf(out, (size_t)max, "Toggle on foot: R1 / F8"); break;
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
	case RM_MESHHULL:	snprintf(out, (size_t)max, "Car hull from mesh: %s", sSetMeshHull ? "On" : "Off"); break;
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
	{ "Debug", NULL, NULL, NULL, &kRmTest, 0 },
	{ "Anim clips", NULL, NULL, NULL, &kAnimClipsMenu, 0 },
};

static const JER_PAUSE_MENU kRmMenu = { "Ragdoll", kRmItems, (int)(sizeof(kRmItems) / sizeof(kRmItems[0])), "pedhacks.ragdoll" };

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
	jer_pause_menu_register(&kRmMenu);
	jer_log("[pedhacks/ragdoll] pause page registered as menu #%d (id pedhacks.ragdoll, same API as crumple/fulltwist)\n", jer_pause_menu_count());

	Stop("register");
	sKeyDown = 0;

	ctx->jer_register_hook(ctx, JER_EVENT_PED_MOVE, RagdollOnPedMove, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_INPUT, RagdollOnPedInput, NULL, -10000);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_POSE, RagdollOnPedPose, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_SKELETON, RagdollOnPedSkeleton, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_DRAW_WORLD, RagdollOnDrawWorld, NULL, 0);
	ctx->jer_log(ctx, "[pedhacks/ragdoll] registered (F8 / pad R1: none <-> full ragdoll on foot)\n");
}
