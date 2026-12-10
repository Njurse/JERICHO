/* stumble.h - balance-then-fall stumble inside the ragdoll solver:
 * 2-bone foot IK with planted stance + swing-arc catch steps, and dynamic arm
 * counterbalance leverage pulling the centre of gravity back over the feet.
 * Included once by ragdoll.c after active.h. See STUMBLE_PLAN.md.
 */

#ifndef RD_CFG_MOD
#define RD_CFG_MOD "pedhacks"
#endif

#define STM_HIT_BASE	1.8f	/* initial chest shove, units/tick at mag 0 ... */
#define STM_HIT_SPAN	7.2f	/* ... plus this at mag 1 */
#define STM_SUG_ACCEL	0.32f	/* peak suggestion push, units/tick^2, at mag 1 and 100% strength */
#define STM_DUR_MIN	24	/* suggestion length at mag 0, ticks */
#define STM_DUR_SPAN	96	/* ... plus this at mag 1 (about 4 s) */
/* time constants, in ticks (30 per second): a limb closes 63% of the gap to its target in this long.
 * Exponential ease: fast to start, slow to arrive, never a snap. Human-range values. */
#define STM_TAU_ARM	24.0f	/* arms: 0.8 s */
#define STM_TAU_HEAD	18.0f	/* head */
#define STM_TAU_LEAN	14.0f	/* the lean / drift estimate that drives the arms and steps */
#define STM_SETTLE_MUL	2.5f	/* a stumble ragdoll must be this much stiller (RD_SETTLE_SPEED / this) to count as settled and get up */

#define STM_ANG_DAMP	0.22f	/* share of each joint's velocity relative to the hips removed per tick */
#define STM_LEAN_LOST	0.98f	/* head offset from hips / head height above hips -> give up and fall */
#define STM_LOST_FADE	8	/* ticks over which legs/arms buckle once balance is lost */

static V3 PedFwd(LPPEDESTRIAN ped);
static int PlayerOnFoot(void);
static V3 ComPos(void);
static V3 ComVel(const V3* v);

static int sSetStumble = 1;		/* master toggle, on by default */
static int sSetStmL3 = 1;		/* L3 starts a stumble */
static int sSetStmStrength = 100;	/* % of STM_SUG_ACCEL */
static int sSetStmLength = 100;		/* % of the suggestion length */

static V3 sStmDir;			/* suggested direction (world, horizontal, unit) */
static float sStmMag;
static int sStmUntil;			/* FrameCnt the suggestion runs out; 0 = no stumble */
static int sStmTotal = 1;
static V3 sStmSteer;			/* what the player is holding, world space, length 0..1 */
static int sStmL3Prev;
static int sStmReq;			/* an L3 press waiting for the move hook */
static V3 sStmReqDir;
static int sStmTestDir;

/* balance, foot IK gait, and arm leverage state */
static int sStmBalTotal;		/* ticks the body actively fights to stay upright */
static int sStmAge;			/* live ticks since the start */
static int sStmLost;			/* 0 = balancing, >0 = ticks since balance was lost */
static float sStmBalStr;		/* this tick's balance effort 0..1 */
static int sStmRecovered;		/* caught balance upright -> stand back up seamlessly */
static int sStmStable;			/* consecutive balanced ticks on planted feet */

static int sStmIkInit;			/* latched geometry & initial foot anchors on first live tick */
static float sStmAnkleH;		/* ankle height above ground when foot is flat */
static float sStmLegL;			/* thigh + shin rest length */
static float sStmStandH;		/* natural athletic hip height above ankle */
static float sStmTorsoH;		/* hips-to-neck rest length */
static float sStmJ1H;			/* hips-to-chest (JOINT_1) rest length */

static V3 sStmAnchor[2];		/* planted world ankle positions: 0 = left, 1 = right */
static V3 sStmFootTgt[2];		/* current tick's IK ankle targets (planted or mid-swing) */
static V3 sStmFootPrev[2];		/* previous tick's IK ankle targets (for swing velocity) */
static int sStmSwing;			/* -1 = double support, 0 = left swinging, 1 = right swinging */
static int sStmLastLeg;			/* last leg that completed a step */
static int sStmStepAge;
static int sStmStepDur;
/* explicit exit: lean urgency, balance-point drift and hip speed all stay under these for STM_CALM_TICKS in a row
 * -> the balance phase ends and control comes back (not run to a timer). The ragdoll settle gate (STM_SETTLE_MUL)
 * is a separate path (ragdoll.c, sSettle) and does not hold a stumble open. */
#define STM_CALM_URG	1.50f
#define STM_CALM_DRIFT	70.0f
#define STM_CALM_SPEED	5.5f
#define STM_CALM_TICKS	10
/* human joint limits during the balance phase (applied to the finished pose in StumblePostStep) */
#define STM_KNEE_BACK_MAX	0.0f	/* knee may not sit behind the hip-ankle line (units): no hyperextension */
#define STM_ELBOW_FWD_MAX	2.0f	/* elbow may not sit in front of the shoulder-wrist line (units): bends one way */
#define STM_ARM_MIN_LAT		7.0f	/* elbow / wrist keep at least this far to their own side of the body midline (no swing through the torso) */
#define STM_FOOT_MIN_LAT	3.0f	/* feet keep at least this far to their own side of the hips (legs cannot cross) */
#define STM_REACH_MAX		0.97f	/* foot-hip distance <= this x leg length (max stride, no overstretch) */
#define STM_MAX_ANG		0.10f	/* max change of a limb joint's angle per tick, radians: relative speed <= bone length x this */
#define STM_STEP_LATCH	26	/* ticks after a step during which an opposite-direction step is held back ... */
#define STM_STEP_REVERSE 28.0f	/* ... unless the capture point is this far (units) from the stance centre */
#define STM_STEP_NEED	9.0f	/* capture point this far (units) outside the stance centre starts a catch step */
#define STM_STEP_HOLD	3	/* ... for this many ticks in a row (reaction time) */
static int sStmDown;			/* this ragdoll started as a stumble: uses STM_SETTLE_MUL */
static V3 sStmDirLatch;		/* direction of the last catch step */
static int sStmDirTick = -1000;	/* sStmAge when it was chosen */
static V3 sStmCapRaw;			/* unfiltered capture point (trigger); the filtered one only aims the landing */
static int sStmNeedHold;		/* ticks the step trigger has held (reaction delay) */
static int sStmCooldown;		/* brief double-support beat between catch steps */
static V3 sStmStepFrom;
static V3 sStmStepTo;

static V3 sStmSup;			/* current support base on the ground */
static V3 sStmOpp;			/* unit horizontal direction OPPOSITE the lean (pull CoM here) */
static float sStmDriftLen;		/* horizontal CoM + velocity offset from support */
static float sStmUrg;			/* 0..1 urgency of imbalance */
static ActDir sStmArmL[3];		/* counterbalance directions for left upper, fore, hand */
static ActDir sStmArmR[3];		/* counterbalance directions for right upper, fore, hand */
static ActDir sStmHeadDir;

static int StumbleWasActive(void)
{
	return sStmUntil != 0;
}

static int StumbleBalancing(void)
{
	return sStmUntil != 0 && sB == &sBodies[0] && sStmBalStr > 0.01f;
}

static int StumbleRecovered(void)
{
	return sStmUntil != 0 && sB == &sBodies[0] && !sStmLost && sStmRecovered;
}

/* active.h asks each tick: drive head + counterbalance arms (leave leg joints to 2-bone Foot IK!) */
static int StumbleActiveTargets(ActDir tgt[RD_NB], int has[RD_NB], float* strength)
{
	static const int kL[3] = { J_LELBOW, J_LHAND, J_LFINGERS };
	static const int kR[3] = { J_RELBOW, J_RHAND, J_RFINGERS };
	int i;

	*strength = 0.0f;

	if (!sStmUntil || sB != &sBodies[0] || sStmBalStr <= 0.005f)
		return 0;

	memset(has, 0, sizeof(int) * RD_NB);

	tgt[J_HEAD] = sStmHeadDir;
	has[J_HEAD] = 1;

	for (i = 0; i < 3; i++)
	{
		tgt[kL[i]] = sStmArmL[i];
		has[kL[i]] = 1;
		tgt[kR[i]] = sStmArmR[i];
		has[kR[i]] = 1;
	}

	/* legs are intentionally left with has[] = 0 so ActiveMuscles never fights StumbleSolveIK */
	*strength = sStmBalStr;
	return 1;
}

/* clamp target XZ so leg `leg` (0=L/+latL, 1=R/-latL) stays on its own side of `stance` and within max stride of `hip` */
static V3 StmClampStepTarget(int leg, V3 to, V3 stance, V3 hip, V3 latL, float maxReach)
{
	float sideS = (leg == 0) ? 1.0f : -1.0f;
	V3 sideAxis = vmul(latL, sideS);
	V3 rel = v3(to.x - stance.x, 0.0f, to.z - stance.z);
	float lat = vdot(rel, sideAxis);
	V3 fromHip;
	float hl;

	/* never cross over the stance foot's midline */
	if (lat < 9.0f)
	{
		to.x += sideAxis.x * (9.0f - lat);
		to.z += sideAxis.z * (9.0f - lat);
	}

	fromHip = v3(to.x - hip.x, 0.0f, to.z - hip.z);
	hl = sqrtf(fromHip.x * fromHip.x + fromHip.z * fromHip.z);

	if (hl > maxReach && hl > 1e-3f)
	{
		to.x = hip.x + fromHip.x * (maxReach / hl);
		to.z = hip.z + fromHip.z * (maxReach / hl);
	}

	to.y = GroundY(&to) - sStmAnkleH;
	return to;
}

/* once per sim tick in Step() BEFORE ActiveTick(): plan catch-steps and arm counterbalance targets */
static void StumbleBalance(void)
{
	V3 fwd, down, latL, vel[RD_NJ], com, comV, chestOff, cap, drift;
	float t, cf, cl, pump, hipHalfW = 13.0f, maxStride;
	int i;

	sStmBalStr = 0.0f;

	if (!sStmUntil || sB != &sBodies[0])
		return;

	if (sStmLost)
	{
		if (sStmLost < STM_LOST_FADE)
		{
			float u = 1.0f - (float)sStmLost / (float)STM_LOST_FADE;

			sStmBalStr = u * u;
			sStmLost++;
		}
		else
			sStmBalStr = 0.0f;

		return;
	}

	if (sStmAge >= sStmBalTotal)
		return;

	t = (float)sStmAge / (float)sStmBalTotal;
	t = (t < 0.78f) ? 1.0f : 1.0f - (t - 0.78f) / 0.22f;
	sStmBalStr = t * t * (3.0f - 2.0f * t);

	BodyAxes(&fwd, &down, &latL);

	for (i = 0; i < RD_NJ; i++)
		vel[i] = vsub(sP[i], sQ[i]);

	com = ComPos();
	comV = ComVel(vel);

	/* soft deadzone: near-zero velocity is noise, its direction must not drive steps / lean / arms */
	{
		float sp = sqrtf(comV.x * comV.x + comV.z * comV.z);

		if (sp < 0.25f)
			comV = v3(0.0f, comV.y, 0.0f);
		else
			comV = v3(comV.x * (sp - 0.25f) / sp, comV.y, comV.z * (sp - 0.25f) / sp);
	}

	if (!sStmIkInit)
	{
		float latShove;

		sStmIkInit = 1;
		sStmAnkleH = sLen[J_LTOE] * 0.34f;
		if (sStmAnkleH < 8.0f) sStmAnkleH = 8.0f;
		if (sStmAnkleH > 16.0f) sStmAnkleH = 16.0f;

		sStmLegL = sLen[J_LKNEE] + sLen[J_LFOOT];
		if (sStmLegL < 60.0f) sStmLegL = 145.0f;
		sStmStandH = sStmLegL * 0.93f;

		sStmTorsoH = vlen(vsub(sP[J_NECK], sP[J_HIPS]));
		if (sStmTorsoH < 40.0f) sStmTorsoH = 115.0f;
		sStmJ1H = vlen(vsub(sP[J_JOINT_1], sP[J_HIPS]));
		if (sStmJ1H < 30.0f) sStmJ1H = 82.0f;

		sStmAnchor[0] = sP[J_LFOOT];
		sStmAnchor[0].y = GroundY(&sStmAnchor[0]) - sStmAnkleH;
		sStmAnchor[1] = sP[J_RFOOT];
		sStmAnchor[1].y = GroundY(&sStmAnchor[1]) - sStmAnkleH;
		sStmFootTgt[0] = sStmFootPrev[0] = sStmAnchor[0];
		sStmFootTgt[1] = sStmFootPrev[1] = sStmAnchor[1];

		sStmSwing = -1;
		sStmStepAge = 0;
		sStmStepDur = 8;
		sStmCooldown = 0;
		sStmStable = 0;
		sStmRecovered = 0;
		sStmDirTick = -1000;
		sStmDirLatch = v3(0, 0, 0);

		/* pick sStmLastLeg so the FIRST catch-step uses the outer leg on side shoves, or trailing leg on fore/aft shoves */
		latShove = vdot(sStmDir, latL);
		if (fabsf(latShove) > 0.38f)
			sStmLastLeg = (latShove > 0.0f) ? 1 : 0;	/* shoved left (+latL) -> step left (0) first */
		else
		{
			float dL = (sStmAnchor[0].x - com.x) * sStmDir.x + (sStmAnchor[0].z - com.z) * sStmDir.z;
			float dR = (sStmAnchor[1].x - com.x) * sStmDir.x + (sStmAnchor[1].z - com.z) * sStmDir.z;

			sStmLastLeg = (dL < dR) ? 1 : 0;		/* trailing foot is unloaded -> steps first */
		}
	}

	sStmFootPrev[0] = sStmFootTgt[0];
	sStmFootPrev[1] = sStmFootTgt[1];
	maxStride = sStmLegL * 0.85f;	/* bigger steps */

	/* inverted-pendulum capture point on the ground */
	chestOff = v3(sP[J_JOINT_1].x - sP[J_HIPS].x, 0.0f, sP[J_JOINT_1].z - sP[J_HIPS].z);
	cap = v3(com.x + comV.x * 6.5f + chestOff.x * 0.65f, 0.0f, com.z + comV.z * 6.5f + chestOff.z * 0.65f);

	/* reaction latency: the capture point the legs react to is heavily low-passed (~0.25 s lag) */
	{
		static V3 capF;

		sStmCapRaw = cap;

		if (sStmAge <= 1)
			capF = cap;

		capF.x += (cap.x - capF.x) * 0.055f;
		capF.z += (cap.z - capF.z) * 0.055f;
		cap = v3(capF.x, 0.0f, capF.z);
	}

	/* update catch-step gait */
	if (sStmSwing >= 0)
	{
		int s = sStmSwing, st = 1 - s;
		int hipJ = (s == 0) ? J_LHIP : J_RHIP;
		float sideS = (s == 0) ? 1.0f : -1.0f;
		float u, su, gy, stride, lift;
		V3 ft;

		sStmStepAge++;

		/* re-aim landing spot during first half of swing if CoM velocity shifted */
		if (0)	/* committed: the landing spot is chosen at lift-off and never re-aimed */
		{
			V3 raw = v3(cap.x + latL.x * sideS * hipHalfW, 0.0f, cap.z + latL.z * sideS * hipHalfW);
			V3 hipPred = v3(sP[hipJ].x + comV.x * 3.0f, sP[hipJ].y, sP[hipJ].z + comV.z * 3.0f);

			sStmStepTo = StmClampStepTarget(s, raw, sStmAnchor[st], hipPred, latL, maxStride);
		}

		u = (float)sStmStepAge / (float)sStmStepDur;
		if (u > 1.0f) u = 1.0f;
		su = u * u * (3.0f - 2.0f * u);

		ft = vadd(vmul(sStmStepFrom, 1.0f - su), vmul(sStmStepTo, su));
		gy = GroundY(&ft) - sStmAnkleH;
		stride = sqrtf((sStmStepTo.x - sStmStepFrom.x) * (sStmStepTo.x - sStmStepFrom.x) +
			       (sStmStepTo.z - sStmStepFrom.z) * (sStmStepTo.z - sStmStepFrom.z));
		lift = fminf(38.0f, 10.0f + stride * 0.36f) * sinf(3.14159265f * u);
		ft.y = ((1.0f - u) * sStmStepFrom.y + u * gy) - lift;	/* -Y is up */

		sStmAnchor[st].y = GroundY(&sStmAnchor[st]) - sStmAnkleH;
		sStmFootTgt[st] = sStmAnchor[st];
		sStmFootTgt[s] = ft;

		if (sStmStepAge >= sStmStepDur)
		{
			/* touchdown: plant the foot and absorb a discrete beat of horizontal momentum */
			V3 stepDir = vnorm(v3(ft.x - sStmStepFrom.x, 0.0f, ft.z - sStmStepFrom.z), v3(0, 0, 0));
			float along = comV.x * stepDir.x + comV.z * stepDir.z;

			ft.y = gy;
			sStmAnchor[s] = ft;
			sStmFootTgt[s] = ft;
			sStmLastLeg = s;
			sStmSwing = -1;
			sStmCooldown = 8;	/* a beat of double support between steps */

			if (along > 0.4f)
			{
				V3 check = vmul(stepDir, along * 0.10f * sStmBalStr);

				for (i = 0; i < RD_NJ; i++)
					if (i != J_LFOOT && i != J_LTOE && i != J_RFOOT && i != J_RTOE)
						sQ[i] = vadd(sQ[i], check);	/* reduces (sP - sQ) along stepDir */
			}
		}
	}
	else
	{
		V3 mid;
		float need, dL, dR;

		sStmAnchor[0].y = GroundY(&sStmAnchor[0]) - sStmAnkleH;
		sStmAnchor[1].y = GroundY(&sStmAnchor[1]) - sStmAnkleH;
		sStmFootTgt[0] = sStmAnchor[0];
		sStmFootTgt[1] = sStmAnchor[1];

		if (sStmCooldown > 0)
			sStmCooldown--;

		mid = vmul(vadd(sStmAnchor[0], sStmAnchor[1]), 0.5f);
		need = sqrtf((sStmCapRaw.x - mid.x) * (sStmCapRaw.x - mid.x) + (sStmCapRaw.z - mid.z) * (sStmCapRaw.z - mid.z));
		dL = sqrtf((sP[J_LHIP].x - sStmAnchor[0].x) * (sP[J_LHIP].x - sStmAnchor[0].x) +
			   (sP[J_LHIP].z - sStmAnchor[0].z) * (sP[J_LHIP].z - sStmAnchor[0].z));
		dR = sqrtf((sP[J_RHIP].x - sStmAnchor[1].x) * (sP[J_RHIP].x - sStmAnchor[1].x) +
			   (sP[J_RHIP].z - sStmAnchor[1].z) * (sP[J_RHIP].z - sStmAnchor[1].z));

		{ static int hold; hold = (need > STM_STEP_NEED || dL > maxStride * 0.92f || dR > maxStride * 0.92f) ? hold + 1 : 0; sStmNeedHold = hold; }

		if ((sStmAge % 20) == 0 && sStmAge < 400)
			jer_log("stumble: age=%d need=%d (step at %d) hold=%d cooldown=%d dL=%d dR=%d maxStride=%d urg=%d%%\n", sStmAge, (int)need, (int)STM_STEP_NEED,
				sStmNeedHold, sStmCooldown, (int)dL, (int)dR, (int)maxStride, (int)(sStmUrg * 100.0f));

		if (sStmCooldown == 0 && sStmNeedHold >= STM_STEP_HOLD && (need > STM_STEP_NEED || dL > maxStride * 0.92f || dR > maxStride * 0.92f))
		{
			float latErr = (cap.x - mid.x) * latL.x + (cap.z - mid.z) * latL.z;
			int s;
			float sideS;
			int hipJ;
			V3 raw, hipPred, to;
			float moveDist;

			if (latErr > 11.0f)
				s = 0;		/* leaning left -> outer (left) leg must step out */
			else if (latErr < -11.0f)
				s = 1;		/* leaning right -> outer (right) leg must step out */
			else
				s = (sStmLastLeg == 0) ? 1 : 0;

			sideS = (s == 0) ? 1.0f : -1.0f;
			hipJ = (s == 0) ? J_LHIP : J_RHIP;
			raw = v3(cap.x + comV.x * 5.0f + latL.x * sideS * hipHalfW, 0.0f, cap.z + comV.z * 5.0f + latL.z * sideS * hipHalfW);
			hipPred = v3(sP[hipJ].x + comV.x * 3.5f, sP[hipJ].y, sP[hipJ].z + comV.z * 3.5f);
			to = StmClampStepTarget(s, raw, sStmAnchor[1 - s], hipPred, latL, maxStride);
			moveDist = sqrtf((to.x - sStmAnchor[s].x) * (to.x - sStmAnchor[s].x) +
					 (to.z - sStmAnchor[s].z) * (to.z - sStmAnchor[s].z));

			/* latch: right after a step, a step the opposite way is held back unless the drift is large - this is
			 * what made him rock back and forth */
			{
				V3 sd = vnorm(v3(to.x - sStmAnchor[s].x, 0.0f, to.z - sStmAnchor[s].z), v3(0.0f, 0.0f, 0.0f));

				if (sStmAge - sStmDirTick < STM_STEP_LATCH && vdot(sd, sStmDirLatch) < -0.3f && need < STM_STEP_REVERSE)
					moveDist = 0.0f;
				else if (moveDist > 6.5f)
				{
					sStmDirLatch = sd;
					sStmDirTick = sStmAge;
				}
			}

			if (moveDist > 6.5f)
			{
				float urg = fminf(1.0f, need / 52.0f);

				sStmSwing = s;
				sStmStepAge = 0;
				sStmStepDur = 26 - (int)(urg * 6.0f);	/* 20..26 ticks: slow, deliberate, long steps */
				if (sStmStepDur < 20) sStmStepDur = 20;
				sStmStepFrom = sStmAnchor[s];
				sStmStepTo = to;
			}
		}
	}

	/* current ground support centre */
	if (sStmSwing < 0)
		sStmSup = vmul(vadd(sStmAnchor[0], sStmAnchor[1]), 0.5f);
	else
	{
		float w = (float)sStmStepAge / (float)(sStmStepDur > 0 ? sStmStepDur : 1);
		float sw = (w > 0.7f) ? (w - 0.7f) / 0.3f * 0.4f : 0.0f;

		sStmSup = vadd(vmul(sStmAnchor[1 - sStmSwing], 1.0f - sw), vmul(sStmFootTgt[sStmSwing], sw));
	}

	/* CoM drift relative to support -> counterbalance arm targets OPPOSITE the drift */
	drift = v3((com.x - sStmSup.x) + comV.x * 4.5f, 0.0f, (com.z - sStmSup.z) + comV.z * 4.5f);
	sStmDriftLen = sqrtf(drift.x * drift.x + drift.z * drift.z);
	sStmUrg = fminf(1.0f, sStmDriftLen / 40.0f);
	/* direction hysteresis: only follow the drift once it clearly exceeds a small band, and blend toward it */
	{
		static V3 holdOpp;

		if (sStmAge <= 1)
			holdOpp = v3(0.0f, 0.0f, 0.0f);

		if (sStmDriftLen > 4.0f)
		{
			V3 nw = v3(-drift.x / sStmDriftLen, 0.0f, -drift.z / sStmDriftLen);
			/* a reversal of direction is eased in slowly unless the drift is large */
			float k = (vdot(nw, holdOpp) < -0.3f && sStmDriftLen < 24.0f) ? 0.03f : 0.15f;

			holdOpp = vnorm(vadd(vmul(holdOpp, 1.0f - k), vmul(nw, k)), nw);
		}

		sStmOpp = holdOpp;
		sStmUrg *= (sStmDriftLen > 4.0f) ? 1.0f : sStmDriftLen / 4.0f;
	}

	/* low-pass the drive so noise in the drift doesn't make the arms (and steps) twitch */
	{
		static float fU, fF, fL;
		float rawF = vdot(sStmOpp, fwd), rawL = vdot(sStmOpp, latL);

		if (sStmAge <= 1) { fU = sStmUrg; fF = rawF; fL = rawL; }

		fU += (sStmUrg - fU) * (1.0f - expf(-1.0f / STM_TAU_LEAN));
		fF += (rawF * sStmUrg - fF) * (1.0f - expf(-1.0f / STM_TAU_LEAN));
		fL += (rawL * sStmUrg - fL) * (1.0f - expf(-1.0f / STM_TAU_LEAN));
		sStmUrg = fU;
		cf = (fU > 0.02f) ? fF / fU : 0.0f;
		cl = (fU > 0.02f) ? fL / fU : 0.0f;
		cf = cf < -1.0f ? -1.0f : cf > 1.0f ? 1.0f : cf;
		cl = cl < -1.0f ? -1.0f : cl > 1.0f ? 1.0f : cl;
	}

	/* a slow, uneven flail: the arms wave in opposition, bigger when the fall is closer */
	pump = sinf((float)sStmAge * 0.11f) * (0.10f + 0.16f * sStmUrg);

	/* arms reach and windmill opposite the fall as counterweight levers:
	 * - tipping forward (cf < 0): arms sweep back & high; tipping back (cf > 0): arms thrust forward & up
	 * - tipping right (cl > 0): left arm reaches wide & high left while right arm sweeps across; and vice versa */
	{
		float uBase = -0.35f + 0.30f * sStmUrg;
		float lOut = 0.12f + 0.16f * sStmUrg + 0.12f * cl;
		float rOut = 0.12f + 0.16f * sStmUrg - 0.12f * cl;
		float lf = -cf * (0.30f * sStmUrg) + pump;	/* arms reach toward the fall, slowly */
		float rf = -cf * (0.30f * sStmUrg) - pump;

		if (lOut < 0.08f) lOut = 0.08f;
		if (rOut < 0.08f) rOut = 0.08f;

		sStmArmL[0].f = lf;
		sStmArmL[0].u = 0.12f * cosf((float)sStmAge * 0.11f) * (0.5f + sStmUrg) + uBase + 0.22f * fmaxf(0.0f, cl);
		sStmArmL[0].l = lOut;

		sStmArmL[1].f = lf * 1.15f;
		sStmArmL[1].u = uBase + 0.20f + 0.25f * fmaxf(0.0f, cl);
		sStmArmL[1].l = lOut + 0.25f * cl;	/* forearm can cross slightly for extra lever torque */

		sStmArmL[2] = sStmArmL[1];

		/* right side: ActiveMuscles interprets .l along +latL, so outward-right is negative .l */
		sStmArmR[0].f = rf;
		sStmArmR[0].u = uBase + 0.22f * fmaxf(0.0f, -cl);
		sStmArmR[0].l = -rOut;

		sStmArmR[1].f = rf * 1.15f;
		sStmArmR[1].u = uBase + 0.20f + 0.25f * fmaxf(0.0f, -cl);
		sStmArmR[1].l = -(rOut - 0.25f * cl);

		sStmArmR[2] = sStmArmR[1];

		/* stability returning (calm drive): arms come down to the standing pose to help straighten up */
		{
			float k = (0.40f - sStmUrg) / 0.28f;
			/* relaxed guard: upper arm down but tucked a little forward, forearm bent up toward the torso */
			static const ActDir kRelax[3] = { { 0.18f, -0.80f, 0.22f }, { 0.60f, -0.30f, 0.10f }, { 0.60f, -0.20f, 0.10f } };
			int a;

			k = k < 0.0f ? 0.0f : k > 1.0f ? 1.0f : k;
			k = k * k * (3.0f - 2.0f * k);

			for (a = 0; a < 3; a++)
			{
				sStmArmL[a].f += (kRelax[a].f - sStmArmL[a].f) * k;
				sStmArmL[a].u += (kRelax[a].u - sStmArmL[a].u) * k;
				sStmArmL[a].l += (kRelax[a].l - sStmArmL[a].l) * k;
				sStmArmR[a].f += (kRelax[a].f - sStmArmR[a].f) * k;
				sStmArmR[a].u += (kRelax[a].u - sStmArmR[a].u) * k;
				sStmArmR[a].l += (-kRelax[a].l - sStmArmR[a].l) * k;
			}
		}

		sStmHeadDir.f = 0.25f * cf * sStmUrg;
		sStmHeadDir.u = 1.0f;
		sStmHeadDir.l = 0.20f * cl * sStmUrg;

		/* limbs ease toward their targets exponentially (time constants STM_TAU_*), never snap */
		{
			static ActDir cur[7];
			static const float kTau[7] = { STM_TAU_ARM, STM_TAU_ARM, STM_TAU_ARM, STM_TAU_ARM, STM_TAU_ARM, STM_TAU_ARM, STM_TAU_HEAD };
			ActDir* tgt[7] = { &sStmArmL[0], &sStmArmL[1], &sStmArmL[2], &sStmArmR[0], &sStmArmR[1], &sStmArmR[2], &sStmHeadDir };
			int n;

			for (n = 0; n < 7; n++)
			{
				float al = 1.0f - expf(-1.0f / kTau[n]);

				if (sStmAge <= 1)
					cur[n] = *tgt[n];

				cur[n].f += (tgt[n]->f - cur[n].f) * al;
				cur[n].u += (tgt[n]->u - cur[n].u) * al;
				cur[n].l += (tgt[n]->l - cur[n].l) * al;
				*tgt[n] = cur[n];
			}
		}
	}
}

/* inside the Step() solver iteration loop: 2-bone analytical leg IK + arm-leverage CoM righting */
static void StumbleSolveIK(V3 fwd, V3 down, V3 latL)
{
	float b = sStmBalStr;
	V3 fwdH;
	int leg;
	float plantW;

	if (!sStmUntil || sB != &sBodies[0] || !sStmIkInit || b <= 0.005f)
		return;

	fwdH = vnorm(v3(fwd.x, 0.0f, fwd.z), v3(0.0f, 0.0f, 1.0f));

	/* 1. Two-bone leg IK (hip -> knee -> foot + flat toe) for both legs */
	for (leg = 0; leg < 2; leg++)
	{
		int hipJ = (leg == 0) ? J_LHIP : J_RHIP;
		int kneeJ = (leg == 0) ? J_LKNEE : J_RKNEE;
		int footJ = (leg == 0) ? J_LFOOT : J_RFOOT;
		int toeJ = (leg == 0) ? J_LTOE : J_RTOE;
		int swinging = (leg == sStmSwing);
		float sideS = (leg == 0) ? 1.0f : -1.0f;
		float L1 = sLen[kneeJ], L2 = sLen[footJ], L3 = sLen[toeJ];
		V3 H = sP[hipJ], F = sStmFootTgt[leg];
		V3 d = vsub(F, H);
		float dist = vlen(d), minR, maxR, dc, cosA, sinA, toeDrop, toeFwd, gFoot, gKnee;
		V3 u, bend, n, Kik, Fik, Tik;

		if (L1 < 5.0f || L2 < 5.0f)
			continue;

		minR = fabsf(L1 - L2) + 4.0f;
		maxR = (L1 + L2) * 0.992f;
		dc = dist < minR ? minR : (dist > maxR ? maxR : dist);
		u = vnorm(d, down);
		Fik = vadd(H, vmul(u, dc));

		cosA = (L1 * L1 + dc * dc - L2 * L2) / (2.0f * L1 * dc);
		if (cosA < -0.999f) cosA = -0.999f;
		if (cosA > 0.999f) cosA = 0.999f;
		sinA = sqrtf(fmaxf(0.0f, 1.0f - cosA * cosA));

		/* knee bends forward (+fwd) and slightly outward so knees never knock */
		bend = vadd(fwd, vmul(latL, sideS * 0.16f));
		n = vnorm(vsub(bend, vmul(u, vdot(bend, u))), fwd);
		Kik = vadd(H, vadd(vmul(u, L1 * cosA), vmul(n, L1 * sinA)));

		toeDrop = swinging ? sStmAnkleH * 0.55f : sStmAnkleH;
		if (toeDrop > L3 * 0.8f) toeDrop = L3 * 0.8f;
		toeFwd = sqrtf(fmaxf(4.0f, L3 * L3 - toeDrop * toeDrop));
		Tik = vadd(F, v3(fwdH.x * toeFwd, toeDrop, fwdH.z * toeFwd));

		gFoot = (swinging ? 0.55f : 0.72f) * b;
		gKnee = (swinging ? 0.50f : 0.48f) * b;

		/* planted foot anchors directly to its ground target; swinging foot follows its lifted arc */
		sP[footJ] = vadd(sP[footJ], vmul(vsub(F, sP[footJ]), gFoot));
		sP[kneeJ] = vadd(sP[kneeJ], vmul(vsub(Kik, sP[kneeJ]), gKnee));
		sP[toeJ] = vadd(sP[toeJ], vmul(vsub(Tik, sP[toeJ]), gFoot * 0.85f));
	}

	/* 2. Ground-reaction pelvis support + arm-leverage CoM restoring pull */
	plantW = (sStmSwing < 0) ? 1.0f : 0.75f;
	{
		float cosTilt = 1.0f - sStmDriftLen / (sStmStandH * 1.7f);
		float wantHipY;
		V3 chest = sP[J_JOINT_1];
		V3 handsMid = vmul(vadd(sP[J_LHAND], sP[J_RHAND]), 0.5f);
		V3 elbMid = vmul(vadd(sP[J_LELBOW], sP[J_RELBOW]), 0.5f);
		V3 armVec = vsub(vadd(vmul(handsMid, 0.65f), vmul(elbMid, 0.35f)), chest);
		float armReach = sLen[J_LELBOW] + sLen[J_LHAND];
		float armAlong = (armReach > 10.0f && sStmDriftLen > 1.0f)
			? fmaxf(0.0f, (armVec.x * sStmOpp.x + armVec.z * sStmOpp.z) / armReach)
			: 0.45f;
		/* the further the arms extend opposite the fall, the more leverage they get to pull the CoM straight */
		float lever = (0.35f + 0.95f * fminf(1.0f, armAlong)) * b * plantW;

		if (cosTilt < 0.74f) cosTilt = 0.74f;
		if (cosTilt > 1.0f) cosTilt = 1.0f;
		wantHipY = sStmSup.y - sStmStandH * cosTilt;

		/* planted leg extension holds the pelvis up against gravity (+Y is down) */
		if (sP[J_HIPS].y > wantHipY)
		{
			float lift = (wantHipY - sP[J_HIPS].y) * 0.14f * b * plantW;

			sP[J_HIPS].y += lift;
			sP[J_ROOT].y += lift;
			sP[J_LHIP].y += lift;
			sP[J_RHIP].y += lift;
		}

		/* upright spine + CoM lever pull back over the planted support base sStmSup */
		{
			static const int kSpine[4] = { J_HIPS, J_LOWERBACK, J_JOINT_1, J_NECK };
			static const float kSW[4] = { 0.30f, 0.60f, 0.85f, 1.0f };
			float wantJ1Y = sP[J_HIPS].y - sStmJ1H * 0.96f;
			int i;

			for (i = 0; i < 4; i++)
			{
				int j = kSpine[i];
				float k = 0.020f * lever * kSW[i];

				sP[j].x += (sStmSup.x - sP[j].x) * k;
				sP[j].z += (sStmSup.z - sP[j].z) * k;
			}

			if (sP[J_JOINT_1].y > wantJ1Y)
			{
				float upPull = (wantJ1Y - sP[J_JOINT_1].y) * 0.18f * lever;

				sP[J_JOINT_1].y += upPull;
				sP[J_NECK].y += upPull;
				sP[J_HEAD].y += upPull * 0.8f;
			}
		}
	}
}

/* right after ground friction in Step(): pin planted-foot velocity, track swing-foot velocity, cap CoM energy */
static void StumbleConstrainJoints(void)
{
	static const int kHip[2] = { J_LHIP, J_RHIP }, kKnee[2] = { J_LKNEE, J_RKNEE }, kFoot[2] = { J_LFOOT, J_RFOOT };
	static const int kSh[2] = { J_LSHOULDER, J_RSHOULDER }, kEl[2] = { J_LELBOW, J_RELBOW }, kHa[2] = { J_LHAND, J_RHAND };
	V3 fwd, down, latL, mid;
	int side, i;

	BodyAxes(&fwd, &down, &latL);
	fwd.y = 0.0f;
	fwd = vnorm(fwd, v3(0, 0, 1));
	mid = vmul(vadd(sP[J_LHIP], sP[J_RHIP]), 0.5f);

	for (side = 0; side < 2; side++)
	{
		float sg = side ? -1.0f : 1.0f;	/* +latL is the left side */
		V3 m, off;
		float c, d, lat;

		/* knee: bends forward only */
		m = vmul(vadd(sP[kHip[side]], sP[kFoot[side]]), 0.5f);
		off = vsub(sP[kKnee[side]], m);
		c = vdot(off, fwd);

		if (c < STM_KNEE_BACK_MAX)
			sP[kKnee[side]] = vsub(sP[kKnee[side]], vmul(fwd, c - STM_KNEE_BACK_MAX));

		/* feet: stay on their own side of the hips, within the maximum stride */
		lat = sg * vdot(vsub(sP[kFoot[side]], mid), latL);

		if (lat < STM_FOOT_MIN_LAT)
			sP[kFoot[side]] = vadd(sP[kFoot[side]], vmul(latL, sg * (STM_FOOT_MIN_LAT - lat)));

		{
			V3 hf = vsub(sP[kFoot[side]], sP[kHip[side]]);
			float hl = sqrtf(hf.x * hf.x + hf.z * hf.z), maxH = STM_REACH_MAX * sStmLegL;

			if (hl > maxH)
			{
				float k = maxH / hl;

				sP[kFoot[side]].x = sP[kHip[side]].x + hf.x * k;
				sP[kFoot[side]].z = sP[kHip[side]].z + hf.z * k;
			}
		}

		/* elbow: bends one way (forearm swings forward, elbow stays behind the shoulder-wrist line) */
		m = vmul(vadd(sP[kSh[side]], sP[kHa[side]]), 0.5f);
		off = vsub(sP[kEl[side]], m);
		d = vdot(off, fwd);

		if (d > STM_ELBOW_FWD_MAX)
			sP[kEl[side]] = vsub(sP[kEl[side]], vmul(fwd, d - STM_ELBOW_FWD_MAX));

		/* arms never swing through the torso */
		lat = sg * vdot(vsub(sP[kEl[side]], mid), latL);

		if (lat < STM_ARM_MIN_LAT)
			sP[kEl[side]] = vadd(sP[kEl[side]], vmul(latL, sg * (STM_ARM_MIN_LAT - lat)));

		lat = sg * vdot(vsub(sP[kHa[side]], mid), latL);

		if (lat < STM_ARM_MIN_LAT)
			sP[kHa[side]] = vadd(sP[kHa[side]], vmul(latL, sg * (STM_ARM_MIN_LAT - lat)));
	}

	/* restore bone lengths after the nudges */
	for (i = 0; i < 2; i++)
	{
		SolveDistance(kHip[i], kKnee[i], sLen[kKnee[i]]);
		SolveDistance(kKnee[i], kFoot[i], sLen[kFoot[i]]);
		SolveDistance(kSh[i], kEl[i], sLen[kEl[i]]);
		SolveDistance(kEl[i], kHa[i], sLen[kHa[i]]);
	}

	/* limb angular rate: a joint's velocity relative to its parent is capped (bone length x STM_MAX_ANG per tick) */
	for (i = 0; i < 2; i++)
	{
		static const int kLimb[2][6] = { { J_LKNEE, J_LFOOT, J_LELBOW, J_LHAND, J_LFINGERS, J_LTOE }, { J_RKNEE, J_RFOOT, J_RELBOW, J_RHAND, J_RFINGERS, J_RTOE } };
		int n;

		for (n = 0; n < 6; n++)
		{
			int j = kLimb[i][n], pj = kPrev[j];
			V3 rel = vsub(vsub(sP[j], sQ[j]), vsub(sP[pj], sQ[pj]));
			float lim = sLen[j] * STM_MAX_ANG, rl = vlen(rel);

			if (rl > lim && rl > 1e-4f)
				sQ[j] = vadd(sQ[j], vmul(rel, (rl - lim) / rl));
		}
	}
}

static void StumblePostStep(V3 comVelPre, int hadExternalHit)
{
	float b = sStmBalStr;
	int leg, i;

	if (!sStmUntil || sB != &sBodies[0] || !sStmIkInit || b <= 0.005f)
		return;

	for (leg = 0; leg < 2; leg++)
	{
		int footJ = (leg == 0) ? J_LFOOT : J_RFOOT;
		int toeJ = (leg == 0) ? J_LTOE : J_RTOE;

		if (leg != sStmSwing)
		{
			/* planted stance foot grips the ground (static friction: no skating) */
			float keep = 1.0f - 0.88f * b;

			sQ[footJ].x = sP[footJ].x - (sP[footJ].x - sQ[footJ].x) * keep;
			sQ[footJ].z = sP[footJ].z - (sP[footJ].z - sQ[footJ].z) * keep;
			sQ[toeJ].x = sP[toeJ].x - (sP[toeJ].x - sQ[toeJ].x) * keep;
			sQ[toeJ].z = sP[toeJ].z - (sP[toeJ].z - sQ[toeJ].z) * keep;
		}
		else
		{
			/* swinging foot follows its arc smoothly without ground-bounce kick */
			V3 sv = vsub(sStmFootTgt[leg], sStmFootPrev[leg]);

			sQ[footJ] = vsub(sP[footJ], sv);
			sQ[toeJ] = vsub(sP[toeJ], sv);
		}
	}

	/* angular damping: bleed each joint's velocity relative to the hips, so the trunk and limbs swing with
	 * momentum but don't whip or oscillate (the hips' own motion is the stumble and is left alone) */
	{
		V3 hv = vsub(sP[J_HIPS], sQ[J_HIPS]);
		float d = STM_ANG_DAMP * b;

		for (i = 0; i < RD_NJ; i++)
		{
			V3 rel;

			if (i == J_HIPS || i == J_ROOT || i == J_LFOOT || i == J_RFOOT || i == J_LTOE || i == J_RTOE)
				continue;

			rel = vsub(vsub(sP[i], sQ[i]), hv);
			sQ[i] = vadd(sQ[i], vmul(rel, d));
		}
	}

	StumbleConstrainJoints();

	/* sanity cap so internal IK + ground support can never launch or accelerate the body unstably */
	if (!hadExternalHit)
	{
		V3 vel[RD_NJ], cv, rem = v3(0, 0, 0);
		float preH = sqrtf(comVelPre.x * comVelPre.x + comVelPre.z * comVelPre.z);
		float allowH = preH + 0.45f;
		float curH;

		if (allowH < 2.5f)
			allowH = 2.5f;

		for (i = 0; i < RD_NJ; i++)
			vel[i] = vsub(sP[i], sQ[i]);

		cv = ComVel(vel);
		curH = sqrtf(cv.x * cv.x + cv.z * cv.z);

		if (curH > allowH)
		{
			float k = (curH - allowH) / curH;

			rem.x = cv.x * k;
			rem.z = cv.z * k;
		}

		if (-cv.y > 2.2f)
			rem.y = cv.y + 2.2f;

		if (rem.x != 0.0f || rem.y != 0.0f || rem.z != 0.0f)
		{
			for (i = 0; i < RD_NJ; i++)
				sQ[i] = vadd(sQ[i], rem);
		}
	}
}

int ragdoll_stumble_active(void)
{
	return sStmUntil != 0;
}

static void StumbleCancel(void)
{
	sStmUntil = 0;
	sStmDown = 0;
	sStmSteer = v3(0, 0, 0);
	sStmBalStr = 0.0f;
	sStmIkInit = 0;
	sStmSwing = -1;
	sStmLost = 0;
	sStmRecovered = 0;
	sStmStable = 0;
}

/* dir: world direction of the shove (any length, horizontal part used); mag 0..1. Starts the ragdoll. */
static int StumbleBegin(V3 dir, float mag)
{
	V3 d = v3(dir.x, 0.0f, dir.z);

	if (!sSetStumble || !sSetEnabled || sState != RD_IDLE || !PlayerOnFoot() || vlen(d) < 1e-4f)
		return 0;

	d = vnorm(d, v3(0, 0, 1));
	mag = mag < 0.1f ? 0.1f : mag > 1.0f ? 1.0f : mag;

	sStmDir = d;
	sStmMag = mag;
	sStmTotal = (int)((float)(STM_DUR_MIN + (int)(mag * (float)STM_DUR_SPAN)) * (float)sSetStmLength / 100.0f);

	if (sStmTotal < 6)
		sStmTotal = 6;

	sStmAge = 0;
	sStmLost = 0;
	sStmBalStr = 0.0f;
	sStmIkInit = 0;
	sStmSwing = -1;
	sStmRecovered = 0;
	sStmStable = 0;
	sStmBalTotal = 75 + (int)((1.0f - mag) * 45.0f);
	if (sStmBalTotal < sStmTotal + 24)
		sStmBalTotal = sStmTotal + 24;

	/* arm sStmUntil BEFORE ragdoll_set_state so EntryClip() sees the stumble and keeps the standing legs */
	sStmUntil = FrameCnt + sStmTotal + 1000000;

	sHitVel = vmul(d, STM_HIT_BASE + mag * STM_HIT_SPAN);
	sHitJoint = J_JOINT_1;	/* the chest, so the shove pitches the torso */
	sHitPending = 1;
	sHitTriggered = 1;
	sCause = "stumble";
	sStmDown = 1;
	ragdoll_set_state(RAGDOLL_FULL);

	if (sState == RD_IDLE)
	{
		StumbleCancel();	/* refused */
		return 0;
	}

	jer_log("ragdoll: stumble begin dir=(%d,%d) mag=%d pct suggestion %d ticks balance %d ticks\n",
		(int)(d.x * 100.0f), (int)(d.z * 100.0f), (int)(mag * 100.0f), sStmTotal, sStmBalTotal);
	return 1;
}

/* stick / d-pad while the player is locked out of walking: bends the suggested direction */
static void StumbleSteer(LPPEDESTRIAN ped, int pad, int stickX)
{
	V3 f, side;
	float a, b;

	if (!sStmUntil || ped == NULL)
		return;

	f = PedFwd(ped);
	side = vcross(v3(0, 1, 0), f);
	a = (float)(((pad & TANNER_PAD_GOFORWARD) != 0) - ((pad & TANNER_PAD_GOBACK) != 0));
	b = (float)stickX / 127.0f;
	sStmSteer = vadd(vmul(f, a), vmul(side, b));

	if (vlen(sStmSteer) > 1.0f)
		sStmSteer = vnorm(sStmSteer, v3(0, 0, 0));
}

/* each tick the ragdoll (player body) is live: check fall / recovery and apply the fading direction suggestion */
static void StumbleTick(void)
{
	float fade = 0.0f, accel;
	int sugLeft;
	V3 d;

	if (!sStmUntil)
		return;

	if (sStmUntil > FrameCnt + 500000)
		sStmUntil = FrameCnt + sStmTotal;	/* first live tick: start the clock */

	if (pauseflag)
	{
		sStmUntil++;
		return;
	}

	sugLeft = sStmUntil - FrameCnt;
	if (sugLeft > 0)
		fade = (float)sugLeft / (float)sStmTotal;

	if (sStmUntil < FrameCnt + 2 && !sStmLost && sStmAge < sStmBalTotal)
		sStmUntil = FrameCnt + 2;	/* keep stumble active until balance resolves (recovers or falls) */

	if (!sSetStumble || (FrameCnt >= sStmUntil && (sStmLost >= STM_LOST_FADE || sStmAge >= sStmBalTotal)))
	{
		if (!sStmLost && sStmIkInit)
			sStmRecovered = 1;
		else
			sStmUntil = 0;
		return;
	}

	sStmAge++;

	if (!sStmLost && sStmIkInit)
	{
		float hx = sP[J_HEAD].x - sP[J_HIPS].x, hz = sP[J_HEAD].z - sP[J_HIPS].z;
		float hy = sP[J_HIPS].y - sP[J_HEAD].y;		/* up is -Y */
		float hipClear = sStmSup.y + sStmAnkleH - sP[J_HIPS].y;
		float hOff = sqrtf(hx * hx + hz * hz);

		if (hy < sStmTorsoH * 0.35f || hOff > STM_LEAN_LOST * hy || hipClear < sStmStandH * 0.48f)
		{
			sStmLost = 1;
			jer_log("ragdoll: stumble lost balance at tick %d (lean=%d/%d hipH=%d)\n",
				sStmAge, (int)hOff, (int)hy, (int)hipClear);
		}
		else
		{
			V3 pv = vsub(sP[J_HIPS], sQ[J_HIPS]);
			float hSpd = sqrtf(pv.x * pv.x + pv.z * pv.z);

			if (sStmAge >= 20 && sStmSwing < 0 && sStmUrg < STM_CALM_URG &&
			    sStmDriftLen < STM_CALM_DRIFT && hSpd < STM_CALM_SPEED && hy > sStmTorsoH * 0.72f)
			{
				if (++sStmStable >= STM_CALM_TICKS)
				{
					sStmRecovered = 1;
					jer_log("ragdoll: stumble recovered upright at tick %d\n", sStmAge);
				}
			}
			else if (sStmAge >= sStmBalTotal && hy > sStmTorsoH * 0.62f && hipClear > sStmStandH * 0.58f)
			{
				sStmRecovered = 1;
				jer_log("ragdoll: stumble held upright to end (%d ticks) -> recover\n", sStmAge);
			}
			else
				sStmStable = 0;
		}
	}

	if (fade > 0.0f && !sStmLost && !sStmRecovered)
	{
		accel = STM_SUG_ACCEL * (float)sSetStmStrength / 100.0f * sStmMag * fade;
		d = vadd(sStmDir, vmul(sStmSteer, 1.2f));
		d = vnorm(vmul(d, 1.0f), sStmDir);
		sPendPush = vadd(sPendPush, vmul(d, accel));
		sPendOn = 1;
	}
}

static int StumbleFromPlayerDir(float fwd, float side, float mag)
{
	LPPEDESTRIAN ped = (player[0].pPed != NULL) ? (LPPEDESTRIAN)player[0].pPed : NULL;
	V3 f, s;

	if (ped == NULL)
		return 0;

	f = PedFwd(ped);
	s = vcross(v3(0, 1, 0), f);
	return StumbleBegin(vadd(vmul(f, fwd), vmul(s, side)), mag);
}

/* L3 pressed (rising edge) on foot: shove along what the player is holding, else the way they are moving,
 * else the way they face */
static int StumbleFromL3(LPPEDESTRIAN ped, int pad, int stickX)
{
	V3 f = PedFwd(ped), s = vcross(v3(0, 1, 0), f);
	V3 d = vadd(vmul(f, (float)(((pad & TANNER_PAD_GOFORWARD) != 0) - ((pad & TANNER_PAD_GOBACK) != 0))), vmul(s, (float)stickX / 127.0f));

	if (vlen(d) < 0.2f)
		d = (vlen(sTravel) > 1.0f) ? sTravel : f;

	/* only queued here (input hook): the move hook starts it, like every other hit does */
	sStmReqDir = d;
	sStmReq = 1;
	return 1;
}

static void StumbleService(void)
{
	if (!sStmReq)
		return;

	sStmReq = 0;

	if (sState == RD_IDLE && PlayerOnFoot())
		StumbleBegin(sStmReqDir, 0.6f);
}

/* "stumble fwd|back|left|right [mag 0..1]" and "stumble off"; 1 when understood */
static int StumbleCommand(const char* cmd)
{
	float mag = 0.6f, f = 0.0f, s = 0.0f;
	const char* sp;

	if (strncmp(cmd, "stumble ", 8) != 0)
		return 0;

	cmd += 8;

	if (strcmp(cmd, "off") == 0) { StumbleCancel(); return 1; }

	if (strncmp(cmd, "fwd", 3) == 0) f = 1.0f;
	else if (strncmp(cmd, "back", 4) == 0) f = -1.0f;
	else if (strncmp(cmd, "left", 4) == 0) s = -1.0f;
	else if (strncmp(cmd, "right", 5) == 0) s = 1.0f;
	else return 0;

	sp = strchr(cmd, ' ');

	if (sp != NULL)
		mag = (float)atof(sp + 1);

	return StumbleFromPlayerDir(f, s, mag);
}

/* ---- pause menu: Ragdoll -> Stumble ---- */

enum { SM_ON, SM_L3, SM_STRENGTH, SM_LENGTH, SM_TESTDIR, SM_TEST, SM_COUNT };
static int kSmIds[SM_COUNT] = { SM_ON, SM_L3, SM_STRENGTH, SM_LENGTH, SM_TESTDIR, SM_TEST };

static void StmSave(void)
{
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_stumble", sSetStumble);
	jer_config_set_bool(RD_CFG_MOD, "stumble_l3", sSetStmL3);
	jer_config_set_int(RD_CFG_MOD, "stumble_strength_pct", sSetStmStrength);
	jer_config_set_int(RD_CFG_MOD, "stumble_length_pct", sSetStmLength);
}

static void StmLabel(void* ud, char* out, int max)
{
	static const char* kDir[4] = { "fwd", "back", "left", "right" };

	switch (*(int*)ud)
	{
	case SM_ON:	snprintf(out, (size_t)max, "Stumble: %s", sSetStumble ? "On" : "Off"); break;
	case SM_L3:	snprintf(out, (size_t)max, "L3 stumbles: %s", sSetStmL3 ? "On" : "Off"); break;
	case SM_STRENGTH: snprintf(out, (size_t)max, "Steering push: %d%%", sSetStmStrength); break;
	case SM_LENGTH:	snprintf(out, (size_t)max, "Stumble length: %d%%", sSetStmLength); break;
	case SM_TESTDIR: snprintf(out, (size_t)max, "Test direction: %s", kDir[sStmTestDir]); break;
	case SM_TEST:	snprintf(out, (size_t)max, "Start test stumble"); break;
	default:	out[0] = 0; break;
	}
}

static int StmClamp(int v, int dir, int step, int lo, int hi)
{
	v += dir * step;
	return v < lo ? lo : v > hi ? hi : v;
}

static int StmActivate(void* ud, int dir)
{
	switch (*(int*)ud)
	{
	case SM_ON:	sSetStumble = !sSetStumble; if (!sSetStumble) StumbleCancel(); break;
	case SM_L3:	sSetStmL3 = !sSetStmL3; break;
	case SM_STRENGTH: sSetStmStrength = StmClamp(sSetStmStrength, dir ? dir : 1, 10, 0, 300); break;
	case SM_LENGTH:	sSetStmLength = StmClamp(sSetStmLength, dir ? dir : 1, 10, 30, 300); break;
	case SM_TESTDIR: sStmTestDir = (sStmTestDir + (dir < 0 ? 3 : 1)) & 3; break;
	case SM_TEST:
	{
		static const float kF[4] = { 1, -1, 0, 0 }, kS[4] = { 0, 0, -1, 1 };

		StumbleFromPlayerDir(kF[sStmTestDir], kS[sStmTestDir], 0.6f);
		return JER_PAUSE_QUIT_NONE;
	}
	default:	return JER_PAUSE_QUIT_NONE;
	}

	StmSave();
	return JER_PAUSE_QUIT_NONE;
}

static const JER_PAUSE_MENU_ITEM kStmMenuItems[] =
{
	{ NULL, StmLabel, StmActivate, &kSmIds[SM_ON], NULL, 0 },
	{ NULL, StmLabel, StmActivate, &kSmIds[SM_L3], NULL, 0 },
	{ NULL, StmLabel, StmActivate, &kSmIds[SM_STRENGTH], NULL, 1 },
	{ NULL, StmLabel, StmActivate, &kSmIds[SM_LENGTH], NULL, 1 },
	{ NULL, StmLabel, StmActivate, &kSmIds[SM_TESTDIR], NULL, 1 },
	{ NULL, StmLabel, StmActivate, &kSmIds[SM_TEST], NULL, 0 },
};
static const JER_PAUSE_MENU kStmMenu = { "Stumble", kStmMenuItems, (int)(sizeof(kStmMenuItems) / sizeof(kStmMenuItems[0])), "pedhacks.ragdoll.stumble" };

static void StumbleRegister(void)
{
	sSetStumble = jer_config_get_bool(RD_CFG_MOD, "ragdoll_stumble", 1);
	sSetStmL3 = jer_config_get_bool(RD_CFG_MOD, "stumble_l3", 1);
	sSetStmStrength = jer_config_get_int(RD_CFG_MOD, "stumble_strength_pct", 100);
	sSetStmLength = jer_config_get_int(RD_CFG_MOD, "stumble_length_pct", 100);
	sStmUntil = 0;
	sStmIkInit = 0;
	sStmSwing = -1;
}
