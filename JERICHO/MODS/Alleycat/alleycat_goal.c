/*
 * alleycat_goal.c -- where the car is going: picking a destination (a wander goal, a
 * bolt-hole away from a threat), knowing when it has arrived, and clamping a far
 * target to what the planner can see. See alleycat_behavior_priv.h.
 *
 * Joyride is the first real behavior: it picks a random road sample somewhere in
 * the window as a destination, plans there with A*, and steers along the plan -
 * so the car drives around and takes the streets. The map's road preference and
 * the pad's traffic/wall handling do the "avoid" part.
 */

#include "alleycat_internal.h"
#include "alleycat_behavior_priv.h"

#include "dr2math.h"	/* RSIN, RCOS */

#include <math.h>

/* ------------------------------------------------------------------ */
/* Joyride                                                             */
/* ------------------------------------------------------------------ */

/* Pick a goal: a random ROAD sample in the window, far enough away to be a
 * drive and near enough to be one plan's worth, AND not behind the car - a
 * destination the car would have to turn around for is exactly the "it keeps
 * U-turning" complaint. Reservoir-sampled, so every eligible road sample has an
 * equal chance. Returns 1 and writes world coords. */
#define ALLEYCAT_JOY_MIN_RING	12	/* samples (~6,000 world units) */
#define ALLEYCAT_JOY_MAX_RING	20	/* samples (~10,000); must stay well inside the
					 * window (radius 24) or the goal falls out of
					 * it on a re-plan and A* cannot plan at all */

/* A candidate must lie in a FORWARD cone of the car's heading (cos > +0.34 ~= within
 * 70 deg). The old gate only rejected goals more than 110 deg off, so a pick to
 * the side made the car turn across the road and one just past perpendicular made
 * it swing back the way it came - the "random U-turn" look. Keeping the cone
 * forward means the wander carries on in the direction it is already driving. */
#define ALLEYCAT_JOY_BEHIND_COS	(1400)

static int AlleycatJoyPickGoal(CAR_DATA* car, int wild, int* gx, int* gz)
{
	int cx, cz, ix, iz;
	int candX = 0, candZ = 0, count = 0;
	int bestX = 0, bestZ = 0, bestCount = 0;	/* the preferred tier: mid-road, and well ahead */
	int cwX = car->hd.where.t[0];
	int cwZ = car->hd.where.t[2];
	int fwdX = RSIN(car->hd.direction);
	int fwdZ = RCOS(car->hd.direction);

	if (!AlleycatMapValid(&gAlleycat.map))
		return 0;

	if (!AlleycatMapSampleIndex(&gAlleycat.map, gAlleycat.map.centreX, gAlleycat.map.centreZ, &cx, &cz))
		return 0;

	for (iz = 0; iz < ALLEYCAT_MAP_SIZE; iz++)
	{
		for (ix = 0; ix < ALLEYCAT_MAP_SIZE; ix++)
		{
			int dx, dz, r, wx, wz;
			long long rx, rz, rlen2, cosScaled;

			if (!AlleycatMapRoad(&gAlleycat.map, ix, iz))
				continue;

			dx = ix - cx;
			dz = iz - cz;
			if (dx < 0) dx = -dx;
			if (dz < 0) dz = -dz;

			r = (dx > dz) ? dx : dz;

			if (wild)
			{
				/* a WILD re-pick after a stutter: anywhere in reach (the whole
				 * window), so the car leaves whatever wedged it instead of niggling
				 * at the same spot - and with no directional gate, either */
				if (r < ALLEYCAT_JOY_MIN_RING)
					continue;
			}
			else if (r < ALLEYCAT_JOY_MIN_RING || r > ALLEYCAT_JOY_MAX_RING)
			{
				continue;
			}

			AlleycatMapWorld(&gAlleycat.map, ix, iz, &wx, &wz);

			rx = wx - cwX;
			rz = wz - cwZ;
			rlen2 = rx * rx + rz * rz;

			if (!wild)
			{
				/* the directional guide: do not pick a destination behind us */
				cosScaled = (rlen2 > 0)
					? ((long long)fwdX * rx + (long long)fwdZ * rz) / (long long)(sqrt((double)rlen2) + 1.0)
					: 4096;

				if (cosScaled < ALLEYCAT_JOY_BEHIND_COS)
					continue;
			}

			count++;

			if (AlleycatRand() % count == 0)
			{
				candX = wx;
				candZ = wz;
			}

			/* PREFER the middle of a road (not a kerb or a random side of it) and
			 * a heading close to the one we have (cos > 0.63): a car that picks
			 * its next point straight on, mid-road, commits to the drive instead
			 * of weaving toward wherever the dice landed. */
			if (!wild && AlleycatMapRoadEdge(&gAlleycat.map, ix, iz) >= 4 && cosScaled >= 2600)
			{
				bestCount++;

				if (AlleycatRand() % bestCount == 0)
				{
					bestX = wx;
					bestZ = wz;
				}
			}
		}
	}

	if (count == 0)
		return 0;

	*gx = bestCount > 0 ? bestX : candX;
	*gz = bestCount > 0 ? bestZ : candZ;

	if (gAlleycat.planLog)
		AlleycatLogGoal(wild ? "joyride-wild" : "joyride", *gx, *gz, bestCount > 0 ? bestCount : -count);

	return 1;
}

ALLEYCAT_GOAL_STATE gGoal;

static int sLastPickTick;	/* throttle: a re-pick costs a grid build */

int AlleycatGoalArrived(CAR_DATA* car)
{
	/* 64-bit on purpose: a 32-bit squared world distance WRAPS NEGATIVE past
	 * ~46,000 units, so a goal on the far side of the level would read as
	 * "arrived" and the pick would spin, re-choosing a destination every 10
	 * frames while the car merely looked close to it. */
	long long dx = (long long)gGoal.x - (long long)car->hd.where.t[0];
	long long dz = (long long)gGoal.z - (long long)car->hd.where.t[2];

	return (dx * dx + dz * dz) < (1600LL * 1600LL);
}

/* Time to choose the NEXT goal: a few blocks short of this one, so the car keeps
 * rolling toward somewhere instead of easing off into a point and then deciding.
 * (Arrived, above, is the tight test - a detour waypoint is held until that.) */
static int AlleycatGoalNearlyThere(CAR_DATA* car)
{
	long long dx = (long long)gGoal.x - (long long)car->hd.where.t[0];
	long long dz = (long long)gGoal.z - (long long)car->hd.where.t[2];

	return (dx * dx + dz * dz) < (3600LL * 3600LL);
}

/* The A* window is ALLEYCAT_MAP_SIZE samples of ALLEYCAT_MAP_STEP units, centred on
 * the car - so a goal further than ~12,000 world units cannot even be SAMPLED,
 * and AlleycatStarPlan refuses outright (no waypoints at all). A chase target is
 * routinely further than that: the host drives off and is gone. Clamp the PLAN
 * goal to the window edge in the target's direction, so the car drives as far
 * toward them as it can plan; every re-plan recentres the window further along,
 * so it keeps closing the gap. The REAL distance (below) still drives the
 * clearance hold and the log, so the clamp changes nothing about the hold. */
void AlleycatGoalClamp(CAR_DATA* car, int* x, int* z)
{
	long long dx = (long long)*x - (long long)car->hd.where.t[0];
	long long dz = (long long)*z - (long long)car->hd.where.t[2];
	long long d2 = dx * dx + dz * dz;
	long long limit = (long long)(ALLEYCAT_MAP_SIZE / 2 - 2) * ALLEYCAT_MAP_STEP;
	double d;

	if (d2 <= limit * limit)
		return;

	d = sqrt((double)d2);

	if (d <= 0.0)
		return;

	*x = car->hd.where.t[0] + (int)((double)dx * (double)limit / d);
	*z = car->hd.where.t[2] + (int)((double)dz * (double)limit / d);
}

/* A fresh bolt-hole when we have none, have arrived, the plan failed, the stuck
 * recovery asks for one, or the threat has moved far enough (`threatMoved`) that
 * "away from it" is now somewhere else. Shared by Joyride's flee and Evade. */
void AlleycatGoalPickFlee(CAR_DATA* car, int targetX, int targetZ, int threatMoved, int* force)
{
	ALLEYCAT_GOAL goal;

	if (!((!gGoal.has || AlleycatGoalNearlyThere(car) || !gAlleycat.havePlan || gAlleycat.forceNewGoal || threatMoved) &&
	      gAlleycat.tick - sLastPickTick >= 10))
		return;

	sLastPickTick = gAlleycat.tick;
	gAlleycat.forceNewGoal = 0;
	gAlleycat.reposition = 0;	/* a fresh bolt-hole IS the relocation */
	gGoal.threatX = targetX;
	gGoal.threatZ = targetZ;

	/* Fleeing is scored on the SAME grid the plan uses: the goal is a sample the
	 * car can actually REACH that is furthest from the threat, not a straight
	 * line away from it through a building. */
	if (AlleycatDriveBuildMap(car) &&
	    AlleycatLocalFleeGoal(&gAlleycat.map, car->hd.where.t[0], car->hd.where.t[2], targetX, targetZ, &goal))
	{
		gGoal.x = goal.x;
		gGoal.z = goal.z;
		gGoal.has = 1;
		*force = 1;
	}
	else
	{
		/* nowhere to bolt to: get back to a road and try again next frame */
		gGoal.has = 0;

		if (AlleycatLocalGoal(&gAlleycat.map, car->hd.where.t[0], car->hd.where.t[2], &goal))
		{
			gGoal.x = goal.x;
			gGoal.z = goal.z;
			gGoal.has = 1;
			*force = 1;
		}
	}
}

/* A fresh wander destination when we have none, have arrived, when the plan could
 * not be made at all, when A* could not REACH the current goal, or when the stuck
 * recovery asks for one. The last three are the important ones: a goal that has
 * drifted out of the grid window makes A* refuse, and a goal across a barrier
 * leaves a partial path the car never completes - without re-picking it would sit
 * there forever ("glued"). Shared by Joyride and Evade. */
void AlleycatGoalPickWander(CAR_DATA* car, int* force)
{
	if (!((!gGoal.has || AlleycatGoalNearlyThere(car) || !gAlleycat.havePlan || gAlleycat.incomplete || gAlleycat.forceNewGoal) &&
	      gAlleycat.tick - sLastPickTick >= 10))
		return;

	sLastPickTick = gAlleycat.tick;
	AlleycatDriveBuildMap(car);
	gAlleycat.forceNewGoal = 0;

	if (AlleycatJoyPickGoal(car, gAlleycat.reposition, &gGoal.x, &gGoal.z))
	{
		gGoal.has = 1;
		gAlleycat.reposition = 0;
		*force = 1;
	}
	else
	{
		/* no road in the window (e.g. off-map): fall back to the local search so
		 * the car heads back toward a road rather than idling */
		ALLEYCAT_GOAL goal;

		gGoal.has = 0;

		if (AlleycatLocalGoal(&gAlleycat.map, car->hd.where.t[0], car->hd.where.t[2], &goal))
		{
			gGoal.x = goal.x;
			gGoal.z = goal.z;
			gGoal.has = 1;
			*force = 1;
		}
	}
}


/* Forget the per-level goal and the threat it was picked against: they are
 * coordinates on the LAST level (JER_EVENT_GAME_START). */
void AlleycatGoalReset(void)
{
	gGoal.x = gGoal.z = 0;
	gGoal.has = 0;
	gGoal.threatX = gGoal.threatZ = 0;
	sLastPickTick = -1000;
}
