/*
 * alleycat_feel.c -- short-range obstacle feelers and capsule vehicle avoidance.
 *
 * The A* plan runs on a 256-unit grid refreshed every replan_ms and does not
 * contain moving cars. This file provides two real-time local layers:
 *
 *   1. AlleycatFeelers: speed-scaled 7-ray scenery probes (outer ±512, mid ±256,
 *      overlapping inner shoulders ±128, and nose 0) with release hysteresis so
 *      poles, barriers and building corners are deflected smoothly before impact.
 *   2. AlleycatTrafficAvoid: continuous 64-bit capsule evaluation in WORLD
 *      heading space (matching `aimDir + bias`, avoiding the nose-vs-aim frame
 *      mismatch on corners), checking all nearby vehicles' current and
 *      linearVelocity-predicted positions simultaneously, with side-pass
 *      commitment hysteresis and boxed-in pinch detection.
 */

#include "alleycat_drive_priv.h"

#include <math.h>

static int AlleycatAngleDiff(int a, int b)
{
	return ((a - b + 2048) & 0xfff) - 2048;
}

static int AlleycatWorldSpeed(const CAR_DATA* car)
{
	int vx = FIXEDH(car->st.n.linearVelocity[0]);
	int vz = FIXEDH(car->st.n.linearVelocity[2]);

	return (int)(sqrt((double)vx * (double)vx + (double)vz * (double)vz) + 0.5);
}

/* Squared distance from point (px, pz) to segment (ax, az)->(bx, bz), 64-bit safe. */
static long long AlleycatSegDist2(int ax, int az, int bx, int bz, int px, int pz)
{
	long long dx = (long long)bx - (long long)ax;
	long long dz = (long long)bz - (long long)az;
	long long len2 = dx * dx + dz * dz;
	long long qx = ax, qz = az;

	if (len2 > 0)
	{
		long long t = ((long long)px - (long long)ax) * dx + ((long long)pz - (long long)az) * dz;

		if (t < 0) t = 0;
		if (t > len2) t = len2;

		qx = (long long)ax + (dx * t) / len2;
		qz = (long long)az + (dz * t) / len2;
	}

	{
		long long ex = (long long)px - qx;
		long long ez = (long long)pz - qz;
		return ex * ex + ez * ez;
	}
}

/* ------------------------------------------------------------------ */
/* scenery feelers                                                     */
/* ------------------------------------------------------------------ */

int AlleycatFeelClearDir(CAR_DATA* car, int worldDir, int dist, int radius)
{
	int dir = worldDir & 0xfff;
	VECTOR v;

	v.vx = car->hd.where.t[0] + (int)((long long)dist * RSIN(dir) / 4096);
	v.vz = car->hd.where.t[2] + (int)((long long)dist * RCOS(dir) / 4096);

	if (v.vx + units_across_halved < 0 || v.vx - units_across_halved >= 0 ||
	    v.vz + units_down_halved < 0 || v.vz - units_down_halved >= 0)
		return 0;

	v.vy = MapHeight(&v);

	if (!CellEmpty(&v, radius))
		return 0;

	if (AlleycatMapCellHasSmashable(&v, radius))
		return 0;

	return 1;
}

int AlleycatFeelClear(CAR_DATA* car, int off, int dist, int radius)
{
	return AlleycatFeelClearDir(car, (car->hd.direction + off) & 0xfff, dist, radius);
}

/* Release hysteresis: hold a triggered probe for a few frames after it clears so
 * passing a lamp post ramps the aim smoothly instead of stepping it. */
#define ALLEYCAT_FEEL_HOLD	6

static int sFeelHold[7];	/* [0..5] right/left outer, mid, inner shoulder; [6] nose */
static int sBiasApplied;
static int sDodgeSide;		/* -1 = committed left pass, +1 = committed right pass, 0 = none */
static int sDodgeHold;		/* frames remaining on side commitment after a threat clears */

static int AlleycatFeelBlocked(int which, int clear)
{
	if (!clear)
	{
		sFeelHold[which] = ALLEYCAT_FEEL_HOLD;
		return 1;
	}

	if (sFeelHold[which] > 0)
	{
		sFeelHold[which]--;
		return 1;
	}

	return 0;
}

int AlleycatFeelers(CAR_DATA* car, int* frontBlocked)
{
	int wspd = AlleycatWorldSpeed(car);
	int boost = wspd * 4;
	int bias = 0;
	int mask = 0;

	if (boost > 420)
		boost = 420;

	*frontBlocked = 0;

	/* Note: +off is RIGHT of the nose (CAR_PAD_RIGHT increases direction), so a
	 * blocked +off probe subtracts from `want` (steering LEFT), and vice versa.
	 * The ±128 inner shoulders (~11 deg) overlap across the centreline so a pole
	 * or corner dead ahead deflects asymmetrically before the nose brake fires. */
	if (AlleycatFeelBlocked(0, AlleycatFeelClear(car,  512,  880 + boost / 2, ALLEYCAT_FEEL_RADIUS_SIDE))) { bias -= 280; mask |= (1 << 0); }
	if (AlleycatFeelBlocked(1, AlleycatFeelClear(car,  256, 1150 + boost,     ALLEYCAT_FEEL_RADIUS_SIDE))) { bias -= 170; mask |= (1 << 1); }
	if (AlleycatFeelBlocked(2, AlleycatFeelClear(car,  128, 1050 + boost,     ALLEYCAT_FEEL_RADIUS_SIDE))) { bias -= 220; mask |= (1 << 2); }
	if (AlleycatFeelBlocked(3, AlleycatFeelClear(car, -128, 1050 + boost,     ALLEYCAT_FEEL_RADIUS_SIDE))) { bias += 220; mask |= (1 << 3); }
	if (AlleycatFeelBlocked(4, AlleycatFeelClear(car, -256, 1150 + boost,     ALLEYCAT_FEEL_RADIUS_SIDE))) { bias += 170; mask |= (1 << 4); }
	if (AlleycatFeelBlocked(5, AlleycatFeelClear(car, -512,  880 + boost / 2, ALLEYCAT_FEEL_RADIUS_SIDE))) { bias += 280; mask |= (1 << 5); }

	if (AlleycatFeelBlocked(6, AlleycatFeelClear(car, 0, 760 + boost / 2, ALLEYCAT_FEEL_RADIUS_NOSE)))
	{
		*frontBlocked = 1;
		mask |= (1 << 6);
	}

	gAlleycat.feelerMask = mask;
	return bias;
}

/* Slew-limit the aim bias: gentle (70/frame) for normal wall feelers so minor
 * curb/pole ticks never cause lane weaving, faster (140/frame) during an
 * active vehicle dodge so swerves commit cleanly. */
#define ALLEYCAT_BIAS_SLEW_CALM		70
#define ALLEYCAT_BIAS_SLEW_DODGE	140

int AlleycatBiasSlew(int want, int urgent)
{
	int d = want - sBiasApplied;
	int step = urgent ? ALLEYCAT_BIAS_SLEW_DODGE : ALLEYCAT_BIAS_SLEW_CALM;

	if (d > step)
		d = step;
	else if (d < -step)
		d = -step;

	sBiasApplied += d;

	return sBiasApplied;
}

void AlleycatFeelReset(void)
{
	int i;

	for (i = 0; i < 7; i++)
		sFeelHold[i] = 0;

	sBiasApplied = 0;
	sDodgeSide = 0;
	sDodgeHold = 0;
	gAlleycat.feelerMask = 0;
	gAlleycat.dodgeActive = 0;
	gAlleycat.dodgeSide = 0;
	gAlleycat.dodgeBoxed = 0;
}

/* ------------------------------------------------------------------ */
/* world-frame capsule traffic & compound-threat avoidance             */
/* ------------------------------------------------------------------ */

#define ALLEYCAT_DODGE_CAR_RADIUS	520	/* safe centre-to-centre car clearance */
#define ALLEYCAT_FENDER_RADIUS		460	/* immediate side-fender clearance while passing */

/* Evaluate a world heading `worldDir`:
 *   - checks scenery at 380, 720, 1080, 1450 units (`*sceneryReachOut`);
 *   - measures continuous capsule clearance against ALL nearby vehicles (current,
 *     half-horizon and full-horizon positions using exact linearVelocity >> 12).
 * Returns 1 when scenery is open past 720 units AND every vehicle clears
 * ALLEYCAT_DODGE_CAR_RADIUS along the corridor. */
static int AlleycatEvalWorldCorridor(CAR_DATA* car, int worldDir, int worldSpd, int corridorLen,
	int* sceneryReachOut, long long* minCarD2Out, int* firstThreatRelOut)
{
	static const int sProbes[4] = { 380, 720, 1080, 1450 };
	int cx = car->hd.where.t[0];
	int cz = car->hd.where.t[2];
	int carDir = car->hd.direction & 0xfff;
	int carFwdX = RSIN(carDir), carFwdZ = RCOS(carDir);
	int dir = worldDir & 0xfff;
	int dirSin = RSIN(dir), dirCos = RCOS(dir);
	int sceneryReach = 0, p, i;
	int checkLen, ax, az, bx, bz;
	long long minD2 = 1000000000000LL;
	long long nearestThreatCarD2 = -1;
	int nearestThreatRel = 0;
	int effSpd = (worldSpd > 35) ? worldSpd : 35;

	for (p = 0; p < 4; p++)
	{
		if (!AlleycatFeelClearDir(car, dir, sProbes[p], ALLEYCAT_FEEL_RADIUS_SIDE))
			break;
		sceneryReach = sProbes[p];
	}

	if (sceneryReachOut != NULL)
		*sceneryReachOut = sceneryReach;

	if (sceneryReach < 1080)
	{
		if (minCarD2Out != NULL) *minCarD2Out = -1;
		if (firstThreatRelOut != NULL) *firstThreatRelOut = 0;
		return 0;
	}

	checkLen = corridorLen;
	if (sceneryReach < 1450 && checkLen > sceneryReach + 250)
		checkLen = sceneryReach + 250;
	if (checkLen < 900)
		checkLen = 900;

	ax = cx + (int)(180LL * dirSin / 4096);
	az = cz + (int)(180LL * dirCos / 4096);
	bx = cx + (int)((long long)checkLen * dirSin / 4096);
	bz = cz + (int)((long long)checkLen * dirCos / 4096);

	for (i = 0; i < MAX_CARS; i++)
	{
		const CAR_DATA* o = &car_data[i];
		long long rdx, rdz, carDist2, maxR;
		long long d0, d1, d2, best;
		int ovx, ovz, carDist, tFrames;

		if (o == car || o->controlType == CONTROL_TYPE_NONE || i == gAlleycat.followCarId)
			continue;

		rdx = (long long)o->hd.where.t[0] - cx;
		rdz = (long long)o->hd.where.t[2] - cz;
		maxR = (long long)checkLen + 1200LL;
		carDist2 = rdx * rdx + rdz * rdz;

		if (carDist2 > maxR * maxR)
			continue;

		/* Ignore cars behind our front axle */
		if (rdx * carFwdX + rdz * carFwdZ < -140LL * 4096LL)
			continue;

		carDist = (int)(sqrt((double)carDist2) + 0.5);
		tFrames = carDist / effSpd;
		if (tFrames < 1) tFrames = 1;
		if (tFrames > 12) tFrames = 12;

		ovx = FIXEDH(o->st.n.linearVelocity[0]);
		ovz = FIXEDH(o->st.n.linearVelocity[2]);

		/* Check both front (+260) and rear (-260) of the other vehicle along its
		 * heading so angled, crossing, or slightly offset cars are caught accurately. */
		{
			int oDir = o->hd.direction & 0xfff;
			int hfx = (int)(260LL * RSIN(oDir) / 4096);
			int hfz = (int)(260LL * RCOS(oDir) / 4096);
			int cx0 = o->hd.where.t[0], cz0 = o->hd.where.t[2];

			d0 = AlleycatSegDist2(ax, az, bx, bz, cx0 + hfx, cz0 + hfz);
			d1 = AlleycatSegDist2(ax, az, bx, bz, cx0 - hfx, cz0 - hfz);
			best = (d0 < d1) ? d0 : d1;

			if (ovx != 0 || ovz != 0)
			{
				int px1 = cx0 + ovx * (tFrames / 2), pz1 = cz0 + ovz * (tFrames / 2);
				int px2 = cx0 + ovx * tFrames,       pz2 = cz0 + ovz * tFrames;

				d0 = AlleycatSegDist2(ax, az, bx, bz, px1 + hfx, pz1 + hfz);
				d1 = AlleycatSegDist2(ax, az, bx, bz, px1 - hfx, pz1 - hfz);
				if (d0 < best) best = d0;
				if (d1 < best) best = d1;

				d0 = AlleycatSegDist2(ax, az, bx, bz, px2 + hfx, pz2 + hfz);
				d2 = AlleycatSegDist2(ax, az, bx, bz, px2 - hfx, pz2 - hfz);
				if (d0 < best) best = d0;
				if (d2 < best) best = d2;
			}
		}

		/* Side-fender guard: never steer toward a car right beside our front fender */
		if (carDist < 540)
		{
			int relCar = AlleycatAngleDiff(ratan2((int)rdx, (int)rdz) & 0xfff, carDir);
			int steerStep = AlleycatAngleDiff(dir, carDir);

			if ((relCar > 0 && steerStep > 80) || (relCar < 0 && steerStep < -80))
			{
				if (carDist2 < (long long)ALLEYCAT_FENDER_RADIUS * ALLEYCAT_FENDER_RADIUS && carDist2 < best)
					best = carDist2;
			}
		}

		if (best < minD2)
			minD2 = best;

		if (best < (long long)ALLEYCAT_DODGE_CAR_RADIUS * ALLEYCAT_DODGE_CAR_RADIUS)
		{
			if (nearestThreatCarD2 < 0 || carDist2 < nearestThreatCarD2)
			{
				nearestThreatCarD2 = carDist2;
				nearestThreatRel = AlleycatAngleDiff(ratan2((int)rdx, (int)rdz) & 0xfff, dir);
			}
		}
	}

	if (minCarD2Out != NULL)
		*minCarD2Out = minD2;
	if (firstThreatRelOut != NULL)
		*firstThreatRelOut = nearestThreatRel;

	return minD2 >= (long long)ALLEYCAT_DODGE_CAR_RADIUS * ALLEYCAT_DODGE_CAR_RADIUS;
}

int AlleycatTrafficAvoid(CAR_DATA* car, int aimDir, int* biasOut, long long* closeD2Out, int* boxedOut)
{
	static const int sOffs[13] = { 0, -112, 112, -224, 224, -336, 336, -448, 448, -576, 576, -704, 704 };
	int worldSpd = AlleycatWorldSpeed(car);
	int baseRange = gAlleycat.avoidDist;
	int corridorLen, carDir;
	int aimReach = 0, noseReach = 0, threatRel = 0, noseThreatRel = 0;
	long long aimMinD2 = -1, noseMinD2 = -1;
	int aimClampedDir, aimClear, noseClear;
	int fenderBusy = 0, i, k;
	long long closestCarAheadD2 = -1;

	if (biasOut != NULL) *biasOut = 0;
	if (closeD2Out != NULL) *closeD2Out = -1;
	if (boxedOut != NULL) *boxedOut = 0;

	if (baseRange > ALLEYCAT_AVOID_MAX)
	{
		static int warned;

		if (!warned && gAlleycat.ctx != NULL)
		{
			gAlleycat.ctx->jer_log(gAlleycat.ctx,
				"[Alleycat] avoid_dist %d exceeds the %d cap; using %d\n",
				baseRange, ALLEYCAT_AVOID_MAX, ALLEYCAT_AVOID_MAX);
			warned = 1;
		}
		baseRange = ALLEYCAT_AVOID_MAX;
	}

	corridorLen = baseRange + worldSpd * 15;
	if (corridorLen < 1300) corridorLen = 1300;
	if (corridorLen > 3200) corridorLen = 3200;

	carDir = car->hd.direction & 0xfff;
	aimClampedDir = aimDir & 0xfff;
	{
		int d = AlleycatAngleDiff(aimClampedDir, carDir);
		if (d > 560) aimClampedDir = (carDir + 560) & 0xfff;
		if (d < -560) aimClampedDir = (carDir - 560) & 0xfff;
	}

	/* Check closest car directly in front of the nose (for pedal backstop)
	 * and whether any car is still alongside our front fenders during a pass. */
	{
		int cx = car->hd.where.t[0], cz = car->hd.where.t[2];
		int fwdX = RSIN(carDir), fwdZ = RCOS(carDir);

		for (i = 0; i < MAX_CARS; i++)
		{
			const CAR_DATA* o = &car_data[i];
			long long dx, dz, d2, fwd;

			if (o == car || o->controlType == CONTROL_TYPE_NONE || i == gAlleycat.followCarId)
				continue;

			dx = (long long)o->hd.where.t[0] - cx;
			dz = (long long)o->hd.where.t[2] - cz;
			d2 = dx * dx + dz * dz;
			if (d2 > (long long)corridorLen * corridorLen)
				continue;

			fwd = (dx * fwdX + dz * fwdZ) / 4096;
			if (fwd > -120 && fwd < 580 && d2 < 560LL * 560LL)
				fenderBusy = 1;

			if (fwd > 0)
			{
				/* Lateral offset from our nose centerline: catches cars slightly
				 * offset from center at close range that an angle cone misses. */
				long long lat = (dx * fwdZ - dz * fwdX) / 4096;
				if (lat < 0) lat = -lat;

				if (lat < 480 && (closestCarAheadD2 < 0 || d2 < closestCarAheadD2))
					closestCarAheadD2 = d2;
			}
		}
	}

	if (closeD2Out != NULL)
		*closeD2Out = closestCarAheadD2;

	aimClear = AlleycatEvalWorldCorridor(car, aimClampedDir, worldSpd, corridorLen, &aimReach, &aimMinD2, &threatRel);
	noseClear = AlleycatEvalWorldCorridor(car, carDir, worldSpd, corridorLen, &noseReach, &noseMinD2, &noseThreatRel);

	/* Only trigger a dodge if our planned path (aimClampedDir) is threatened, a
	 * car is close on our actual nose (<= 1400), or a car is beside our fender.
	 * Prevents unnecessary lane-hopping for distant cars off our planned line. */
	if (aimClear && (noseClear || (closestCarAheadD2 < 0 || closestCarAheadD2 > 1400LL * 1400LL)) && !fenderBusy)
	{
		if (sDodgeHold > 0)
			sDodgeHold--;
		else
			sDodgeSide = 0;

		return 0;
	}

	/* Sweep candidate headings around aimClampedDir in world space */
	{
		int bestFreeDir = -1, bestFreeCost = 0x7fffffff, bestFreeSide = 0;
		int bestPinchDir = aimClampedDir;
		long long bestPinchD2 = -1;
		int primaryRel = !aimClear ? threatRel : noseThreatRel;

		for (k = 0; k < 13; k++)
		{
			int off = sOffs[k];
			int candDir = (aimClampedDir + off) & 0xfff;
			int noseDiff = AlleycatAngleDiff(candDir, carDir);
			int reach = 0, dummyRel = 0;
			long long minD2 = -1;
			int free;

			/* Keep candidate within physically steerable range of current nose */
			if (noseDiff > 720 || noseDiff < -720)
				continue;

			free = AlleycatEvalWorldCorridor(car, candDir, worldSpd, corridorLen, &reach, &minD2, &dummyRel);
			if (reach < 720)
				continue;	/* blocked by immediate wall */

			if (free)
			{
				int absOff = off < 0 ? -off : off;
				int absNose = noseDiff < 0 ? -noseDiff : noseDiff;
				int side = (off > 0) ? 1 : ((off < 0) ? -1 : 0);
				int clearDist = (minD2 >= 1600LL * 1600LL) ? 1600 : (int)sqrt((double)minD2);
				int roomBonus = (clearDist - ALLEYCAT_DODGE_CAR_RADIUS) / 3;
				int cost;

				if (roomBonus > 150) roomBonus = 150;

				cost = absOff * 2 + absNose / 2 + (1450 - reach) * 2 - roomBonus;

				/* Strong side-commitment hysteresis: hold chosen pass side until past */
				if (sDodgeSide != 0 && side == sDodgeSide)
					cost -= 320;
				else if (sDodgeSide == 0 && side != 0 && primaryRel != 0)
				{
					/* Tie-break away from the primary obstacle */
					if ((primaryRel > 0 && side < 0) || (primaryRel < 0 && side > 0))
						cost -= 90;
				}

				if (cost < bestFreeCost)
				{
					bestFreeCost = cost;
					bestFreeDir = candDir;
					bestFreeSide = side;
				}
			}
			else if (ALLEYCAT_ABS(off) <= 576 && minD2 > bestPinchD2)
			{
				bestPinchD2 = minD2;
				bestPinchDir = candDir;
			}
		}

		if (bestFreeDir >= 0)
		{
			if (bestFreeSide != 0)
			{
				sDodgeSide = bestFreeSide;
				sDodgeHold = 22;
			}
			if (biasOut != NULL)
				*biasOut = AlleycatAngleDiff(bestFreeDir, aimDir);
			if (boxedOut != NULL)
				*boxedOut = 0;
			return 1;
		}

		/* Compound pinch: no corridor is 100% car-free; aim for widest scenery-safe
		 * gap and signal `boxed = 1` so the pedal controller scrubs speed immediately. */
		if (bestPinchD2 >= 0)
		{
			int pinchOff = AlleycatAngleDiff(bestPinchDir, aimDir);
			sDodgeSide = (pinchOff > 0) ? 1 : ((pinchOff < 0) ? -1 : sDodgeSide);
			sDodgeHold = 22;
			if (biasOut != NULL)
				*biasOut = pinchOff;
		}
		else if (biasOut != NULL)
		{
			*biasOut = (primaryRel > 0) ? -384 : 384;
		}

		if (boxedOut != NULL)
			*boxedOut = 1;

		return 1;
	}
}
