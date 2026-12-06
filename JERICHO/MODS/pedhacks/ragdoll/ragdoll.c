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

#include "driver2.h"
#include "players.h"
#include "main.h"
#include "pad.h"
#include "cars.h"
#include "dr2math.h"
#include "dr2roads.h"	/* MapHeight */
#include "pedest.h"

#include "ragdoll.h"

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
#define RD_TOGGLE_PAD		MPAD_R1		/* controller: right bumper (unused by the stock on-foot controls) */
#define RD_MOMENTUM_MAX		25.0f	/* clamp on the carried-over speed, units / tick */
#define RD_GRAVITY		1.3f	/* units / tick^2, +y is down */
#define RD_DAMPING		0.992f	/* velocity kept per tick */
#define RD_ITERATIONS		10
#define RD_GROUND_FRICTION	0.55f	/* tangential speed kept per grounded tick */
#define RD_LIMB_THICKNESS	6.0f	/* non-foot joints rest this far above the plane */
#define RD_BIAS_CLAMP		30.0f	/* max trusted lowest-joint-to-ground offset */
#define RD_SHOVE_FWD		2.2f	/* initial upper-body shove, units / tick */
#define RD_SHOVE_SIDE		0.5f
#define RD_MOVE_TIMEOUT		120	/* ticks with no move/input/draw at all = ped is gone */

/* car collision: oriented boxes from the engine's own car data */
#define RD_CAR_NEAR		700.0f	/* only cars this close (x/z) to the pelvis are tested */
#define RD_CAR_MAX		6	/* at most this many cars per tick */
#define RD_CAR_FRICTION		0.3f	/* tangential speed lost against a car surface */
#define RD_CAR_TRANSFER		1.0f	/* share of the car's velocity given to a hit joint */
#define RD_VEL_CLAMP		40.0f	/* max joint speed after a hit, units / tick */

/* impact sounds: speeds are the joint's downward speed (units / tick) on the
 * tick it first reaches the ground */
#define RD_SND_MOD_ID		"pedhacks"
#define RD_SND_DIR		"ragdoll/sound/impact/"
#define RD_SND_RATE		22050	/* sources above this are downsampled on load */
#define RD_SND_SOFT_MIN		2.5f
#define RD_SND_HARD_MIN		8.0f
#define RD_SND_EXTREME_MIN	14.0f
#define RD_SND_COOLDOWN		8	/* ticks between impact sounds */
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
static int sPadDown;
static int sStartSpeed;		/* ped speed when the ragdoll was switched on */
static int sStartDir;		/* ... and its heading */
static int sTouchPrev[RD_NB];
static int sSndNextFrame;
static unsigned int sSndRng = 12345u;

static V3 sP[RD_NB];		/* current joint positions (world) */
static V3 sQ[RD_NB];		/* previous joint positions */
static V3 sOff[RD_NB];		/* rest offset to kPrev[i], ped-local */
static float sLen[RD_NB];	/* its length */
static M3 sRdir;		/* ped-local -> world at capture */
static M3 sFrestWorld;		/* rest body frame in world (Rdir * local frame) */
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

static void SolveDistance(int a, int b, float rest)
{
	V3 d = vsub(sP[b], sP[a]);
	float l = vlen(d);
	float k;

	if (l < 1e-4f)
		return;

	k = 0.5f * (l - rest) / l;
	sP[a] = vadd(sP[a], vmul(d, k));
	sP[b] = vsub(sP[b], vmul(d, k));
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
	sP[ci] = vadd(sP[pi], vmul(vadd(vmul(axis, cosMax), vmul(perp, sinMax)), l));
}

/* knee / elbow: the joint must sit on the anatomical side of the line
 * between its neighbours. side = +1 forward of the line, -1 behind it */
static void SolveHinge(int joint, int a, int b, V3 fwd, float side)
{
	V3 mid = vmul(vadd(sP[a], sP[b]), 0.5f);
	float off = vdot(vsub(sP[joint], mid), fwd) * side;

	if (off < 0.0f)
		sP[joint] = vsub(sP[joint], vmul(fwd, off * side));
}

static void SolveJoints(V3 fwd, V3 down, V3 latL)
{
	V3 hipAxisL = vnorm(vadd(vadd(down, vmul(fwd, 0.5f)), vmul(latL, 0.2f)), down);
	V3 hipAxisR = vnorm(vadd(vsub(down, vmul(latL, 0.2f)), vmul(fwd, 0.5f)), down);
	V3 shAxisL = vnorm(vadd(vmul(down, 0.8f), vmul(latL, 0.6f)), down);
	V3 shAxisR = vnorm(vsub(vmul(down, 0.8f), vmul(latL, 0.6f)), down);
	V3 axis;

	/* hips: thigh stays within ~80 degrees of the (forward-tilted) down axis */
	SolveCone(J_LHIP, J_LKNEE, hipAxisL, 0.17f);
	SolveCone(J_RHIP, J_RKNEE, hipAxisR, 0.17f);

	/* shoulders: upper arm within ~115 degrees of down-and-outward */
	SolveCone(J_LSHOULDER, J_LELBOW, shAxisL, -0.42f);
	SolveCone(J_RSHOULDER, J_RELBOW, shAxisR, -0.42f);

	/* knees and elbows: bend at most 150 degrees, only the anatomical way */
	axis = vnorm(vsub(sP[J_LKNEE], sP[J_LHIP]), down);
	SolveCone(J_LKNEE, J_LFOOT, axis, -0.866f);
	axis = vnorm(vsub(sP[J_RKNEE], sP[J_RHIP]), down);
	SolveCone(J_RKNEE, J_RFOOT, axis, -0.866f);
	SolveHinge(J_LKNEE, J_LHIP, J_LFOOT, fwd, 1.0f);
	SolveHinge(J_RKNEE, J_RHIP, J_RFOOT, fwd, 1.0f);

	axis = vnorm(vsub(sP[J_LELBOW], sP[J_LSHOULDER]), down);
	SolveCone(J_LELBOW, J_LHAND, axis, -0.866f);
	axis = vnorm(vsub(sP[J_RELBOW], sP[J_RSHOULDER]), down);
	SolveCone(J_RELBOW, J_RHAND, axis, -0.866f);
	SolveHinge(J_LELBOW, J_LSHOULDER, J_LHAND, fwd, -1.0f);
	SolveHinge(J_RELBOW, J_RSHOULDER, J_RHAND, fwd, -1.0f);

	/* hands and fingers follow the forearm; feet point forward */
	axis = vnorm(vsub(sP[J_LHAND], sP[J_LELBOW]), down);
	SolveCone(J_LHAND, J_LFINGERS, axis, 0.5f);
	axis = vnorm(vsub(sP[J_RHAND], sP[J_RELBOW]), down);
	SolveCone(J_RHAND, J_RFINGERS, axis, 0.5f);
	SolveCone(J_LFOOT, J_LTOE, fwd, 0.5f);
	SolveCone(J_RFOOT, J_RTOE, fwd, 0.5f);

	/* neck: head within ~55 degrees of the spine's upward line */
	axis = vnorm(vsub(sP[J_NECK], sP[J_JOINT_1]), vmul(down, -1.0f));
	SolveCone(J_NECK, J_HEAD, axis, 0.57f);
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
	jer_sound_mod_wav_play_ex(RD_SND_MOD_ID, rel, RD_SND_RATE, gain, 94 + (int)(RdRand() % 13u));
}

/* ------------------------------------------------------------------ */
/* Car collision (one-way: cars push the ragdoll, never the reverse)    */
/* ------------------------------------------------------------------ */

typedef struct CarBox
{
	V3 c;		/* centre, ragdoll frame (y down) */
	V3 ax[3];	/* unit body axes in the ragdoll frame */
	V3 half;	/* half extents */
	V3 vel;		/* centre displacement per tick */
} CarBox;

static CarBox sBoxes[RD_CAR_MAX];
static int sNumBoxes;
static float sCarPrev[MAX_CARS + 2][3];
static int sCarPrevFrame[MAX_CARS + 2];

/* gather the cars near the pelvis. Car positions are y-UP in the engine, the
 * ragdoll frame is y-down, so y is negated. A car's per-tick velocity comes
 * from how far its position moved since the last tick it was gathered. */
static void GatherCars(void)
{
	int c;

	sNumBoxes = 0;

	for (c = 0; c < MAX_CARS && sNumBoxes < RD_CAR_MAX; c++)
	{
		CAR_DATA* cp = &car_data[c];
		CarBox* b;
		V3 pos;
		int k;

		if (cp->controlType == 0 || cp->ap.carCos == NULL)
			continue;

		pos = v3((float)cp->hd.where.t[0], -(float)cp->hd.where.t[1], (float)cp->hd.where.t[2]);

		if (fabsf(pos.x - sP[J_ROOT].x) > RD_CAR_NEAR || fabsf(pos.z - sP[J_ROOT].z) > RD_CAR_NEAR)
			continue;

		b = &sBoxes[sNumBoxes++];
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

		sCarPrev[c][0] = pos.x;
		sCarPrev[c][1] = pos.y;
		sCarPrev[c][2] = pos.z;
		sCarPrevFrame[c] = FrameCnt;
	}
}

/* push p (a sphere of radius r) out of box b along the axis of least
 * penetration. Returns 1 and the outward unit normal when it was inside. */
static int PushOutOfBox(V3* p, float r, const CarBox* b, V3* normal)
{
	V3 d = vsub(*p, b->c);
	float l[3], pen, best = 1e9f;
	int k, bestK = -1;
	float h[3];

	h[0] = b->half.x + r; h[1] = b->half.y + r; h[2] = b->half.z + r;

	for (k = 0; k < 3; k++)
	{
		l[k] = vdot(d, b->ax[k]);

		if (fabsf(l[k]) >= h[k])
			return 0;	/* separated on this axis */
	}

	for (k = 0; k < 3; k++)
	{
		pen = h[k] - fabsf(l[k]);

		if (pen < best)
		{
			best = pen;
			bestK = k;
		}
	}

	*normal = vmul(b->ax[bestK], l[bestK] >= 0.0f ? 1.0f : -1.0f);
	*p = vadd(*p, vmul(*normal, best));
	return 1;
}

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
	V3 fwd, down, latL;
	V3 velPre[RD_NJ];
	V3 hitN[RD_NJ];
	int hitBox[RD_NJ];

	for (i = 0; i < RD_NJ; i++)
	{
		V3 v = vmul(vsub(sP[i], sQ[i]), RD_DAMPING);

		sQ[i] = sP[i];
		sP[i] = vadd(sP[i], v);
		sP[i].y += RD_GRAVITY;
		touching[i] = 0;
		impact[i] = sP[i].y - sQ[i].y;	/* downward speed this tick */
		velPre[i] = vsub(sP[i], sQ[i]);
		hitBox[i] = -1;
	}

	GatherCars();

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

				if (PushOutOfBox(&sP[i], RD_LIMB_THICKNESS, &sBoxes[b], &n))
				{
					hitBox[i] = b;
					hitN[i] = n;
				}
			}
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

			if (-rn > loudest)
				loudest = -rn;
		}

		rel = vmul(rel, 1.0f - RD_CAR_FRICTION);
		nv = vadd(vmul(sBoxes[hitBox[i]].vel, RD_CAR_TRANSFER), rel);

		if (vlen(nv) > RD_VEL_CLAMP)
			nv = vmul(vnorm(nv, v3(0, 0, 0)), RD_VEL_CLAMP);

		sQ[i] = vsub(sP[i], nv);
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
				loudest = sp;
		}

		sTouchPrev[i] = touching[i];
	}

	if (loudest >= RD_SND_SOFT_MIN && FrameCnt >= sSndNextFrame)
	{
		PlayImpact(loudest);
		sSndNextFrame = FrameCnt + RD_SND_COOLDOWN;
	}

	/* ground friction: bleed horizontal velocity of grounded joints, and kill
	 * any vertical velocity left over from the projection (no bounce) */
	for (i = 0; i < RD_NJ; i++)
	{
		if (!touching[i])
			continue;

		sQ[i].x = sP[i].x - (sP[i].x - sQ[i].x) * RD_GROUND_FRICTION;
		sQ[i].z = sP[i].z - (sP[i].z - sQ[i].z) * RD_GROUND_FRICTION;
		sQ[i].y = sP[i].y;
	}
}

/* publish the solved pose as per-bone orientations for this ped */
static void PublishPose(void)
{
	M3 Fnow = BodyFrame(sP);
	M3 FrestT = m3_transpose(&sFrestWorld);
	M3 B = m3_mul(&Fnow, &FrestT);
	M3 Oref = m3_mul(&B, &sRdir);
	int i;

	for (i = 1; i < RD_NJ; i++)
	{
		V3 r = m3_apply(&Oref, sOff[i]);
		V3 d = vsub(sP[i], sP[kPrev[i]]);
		M3 Oi = Oref;
		short out[9];
		int k;

		if (vlen(r) > 1e-3f && vlen(d) > 1e-3f)
		{
			M3 arc = m3_arc(vnorm(r, v3(0, 1, 0)), vnorm(d, v3(0, 1, 0)));

			Oi = m3_mul(&arc, &Oref);
		}

		for (k = 0; k < 9; k++)
		{
			float f = Oi.m[k / 3][k % 3] * 4096.0f;

			if (f > 32767.0f) f = 32767.0f;
			if (f < -32768.0f) f = -32768.0f;
			out[k] = (short)(f >= 0.0f ? f + 0.5f : f - 0.5f);
		}

		jer_anim_set_bone_matrix(sPed, i, out);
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
		if (sState == RD_IDLE && PlayerOnFoot())
		{
			sPed = NULL;
			sMovePed = NULL;
			sStartSpeed = player[0].pPed->speed;
			sStartDir = player[0].pPed->dir.vy;
			sState = RD_WANT_OFFSETS;
			sLastMoveFrame = FrameCnt;
			jer_log("ragdoll: FULL (F8 again to stop)\n");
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

/* per-tick on the player ped: toggle key, freeze its own movement */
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
		ragdoll_set_state(ragdoll_get_state() == RAGDOLL_NONE ? RAGDOLL_FULL : RAGDOLL_NONE);

	sKeyDown = down;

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
	int selectDown;

	(void)userdata;

	if (a->player != (void*)&player[0])
		return JER_RESULT_CONTINUE;

	/* raw pad, read before it is zeroed: R1 toggles, edge-triggered */
	selectDown = (a->pad & RD_TOGGLE_PAD) != 0;

	if (selectDown && !sPadDown)
		ragdoll_set_state(ragdoll_get_state() == RAGDOLL_NONE ? RAGDOLL_FULL : RAGDOLL_NONE);

	sPadDown = selectDown;

	if (selectDown)
		a->pad &= ~RD_TOGGLE_PAD;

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
		fwdRest = v3((float)RSIN((ped->dir.vy - 2048) & 0xfff) / 4096.0f, 0.0f,
			     (float)RCOS((ped->dir.vy - 2048) & 0xfff) / 4096.0f);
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

	PublishPose();
	FollowCamera(ped);
	return JER_RESULT_CONTINUE;
}

/* skeleton pass: capture the animated pose (phase 1) and place the pelvis (phase 0) */
static int RagdollOnPedSkeleton(void* userdata, void* args)
{
	JER_ARGS_PED_SKELETON* a = (JER_ARGS_PED_SKELETON*)args;
	SVECTOR* jp = (SVECTOR*)a->jointPos;
	VECTOR* pp = (VECTOR*)a->playerPos;

	(void)userdata;

	if (sState == RD_IDLE || a->ped == NULL || a->ped != sPed || pp == NULL || jp == NULL)
		return JER_RESULT_CONTINUE;

	if (a->phase == 1 && !a->shadow && sState == RD_WANT_CAPTURE)
	{
		LPPEDESTRIAN ped = (LPPEDESTRIAN)a->ped;
		float lowest = -1e9f;
		float groundHere;
		V3 shove, fwdW;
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

		for (i = 0; i < RD_NJ; i++)
			sQ[i] = vsub(sP[i], shove);

		for (i = 0; i < RD_NJ; i++)
		{
			if (i == J_JOINT_1 || i == J_NECK || i == J_HEAD || i == J_LSHOULDER || i == J_RSHOULDER
				|| i == J_LELBOW || i == J_RELBOW || i == J_LHAND || i == J_RHAND)
			{
				sQ[i] = vsub(sQ[i], vmul(fwdW, RD_SHOVE_FWD));
				sQ[i] = vsub(sQ[i], vmul(vcross(fwdW, v3(0, 1, 0)), RD_SHOVE_SIDE));
			}
		}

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

void ragdoll_register(JERICHO_CONTEXT* ctx)
{
	Stop("register");
	sKeyDown = 0;

	ctx->jer_register_hook(ctx, JER_EVENT_PED_MOVE, RagdollOnPedMove, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_INPUT, RagdollOnPedInput, NULL, -10000);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_POSE, RagdollOnPedPose, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_SKELETON, RagdollOnPedSkeleton, NULL, 0);
	ctx->jer_log(ctx, "[pedhacks/ragdoll] registered (F8 / pad R1: none <-> full ragdoll on foot)\n");
}
