/*
 * alleycat_evade.c -- the Evade behavior: wander at a pace, keep clear of the police,
 * run when they are after the car. See alleycat_behavior_priv.h.
 */

#include "alleycat_internal.h"
#include "alleycat_behavior_priv.h"
#include "drive/alleycat_drive.h"

#include "cop_ai.h"	/* copsAreInPursuit - Evade's "they are after us" */
#include "felony.h"	/* CopsCanSeePlayer */

#include <math.h>


/* Evade: drive around like a careful getaway driver. The settings it is built
 * from (Alleycat.ini, see alleycat.h):
 *
 *   cop_clearance  a police car (pursuer, patrolling cop, MP cop player) inside
 *                  this many world units is a threat: leave for the reachable
 *                  point furthest from it (the same bolt-hole the Joyride flee
 *                  uses), and go back to wandering once it is a quarter further
 *                  off again (hysteresis, so the edge does not flicker);
 *   pace_pct       the cruise pace: the road's own limit (`roadLimit`, re-read
 *                  under the car from civ_ai.c speedLimits[]) plus this percent.
 *                  Held even while keeping clear of a cop that is NOT chasing -
 *                  speeding past one is how a pursuit starts;
 *   run_lights     1 = never stop at lights. 0 = stop for a red (or an amber
 *                  that is still far enough off) the way the engine's red-light
 *                  felony reads it, again unless already chased;
 *   max_steer      a wheel-angle cap on the steering, for a smoother line
 *                  (352 or more = none: that is the engine's regular lock);
 *   top_speed      the overall cap, as for every behavior.
 *
 * Once the police are actually after the car (a pursuit is running or one has
 * line of sight) it is the Joyride police flee: flat out, no pace, no lights. */
static int sEvadeHot;	/* last frame a cop was inside the clearance (the release edge) */

unsigned int AlleycatEvade(CAR_DATA* car)
{
	int targetX = 0, targetZ = 0, aimX, aimZ;
	int force = 0, threat, pursued, radius;
	long long copD2 = -1;
	unsigned int pad;

	gAlleycat.followActive = 0;
	gAlleycat.followDist = 0;
	gAlleycat.tanActive = 0;
	gAlleycat.fleeActive = 0;
	gAlleycat.lightHold = 0;
	gAlleycat.followCarId = -1;

	/* the road's own limit under the car, and the pace over it */
	gAlleycat.roadLimit = AlleycatDriveRoadLimit(car, gAlleycat.roadLimit);

	pursued = (copsAreInPursuit || CopsCanSeePlayer) ? 1 : 0;

	radius = gAlleycat.copClearance;

	if (sEvadeHot)
		radius += radius / 4;

	threat = AlleycatCopNear(car, radius, &targetX, &targetZ, &copD2);

	/* chased by a pursuer outside the clearance still counts: run */
	if (!threat && pursued)
		threat = AlleycatPoliceThreat(car, &targetX, &targetZ);

	sEvadeHot = threat;
	gAlleycat.evadeActive = threat;
	{
		double d = (copD2 < 0) ? 0.0 : sqrt((double)copD2);

		gAlleycat.evadeCopDist = (d > 1.0e9) ? 1000000000 : (int)d;	/* the readout only */
	}
	gAlleycat.policeActive = pursued;
	gAlleycat.panicFlee = (threat && pursued) ? 1 : 0;

	gAlleycat.speedCap = gAlleycat.panicFlee ? 0 : gAlleycat.roadLimit * (100 + gAlleycat.pacePct) / 100;
	gAlleycat.steerCap = gAlleycat.maxSteer;

	if (gAlleycat.speedCap < 8 && !gAlleycat.panicFlee)
		gAlleycat.speedCap = 8;	/* a silly pace_pct must not park the car */

	if (threat)
	{
		long long mdx = (long long)targetX - gGoal.threatX;
		long long mdz = (long long)targetZ - gGoal.threatZ;
		long long move = (long long)gAlleycat.replanMove * 3;	/* a flee commits: 3x the plain re-plan distance */

		gAlleycat.fleeActive = 1;

		if (gAlleycat.panicFlee)
			move *= 2;	/* see Joyride: a chased car commits to a line */

		AlleycatGoalPickFlee(car, targetX, targetZ, (mdx * mdx + mdz * mdz) > move * move, &force);
	}
	else
	{
		AlleycatGoalPickWander(car, &force);
	}

	if (!AlleycatDrivePlanTo(car, gGoal.x, gGoal.z, force))
		return 0;

	if (!AlleycatDriveAim(&aimX, &aimZ))
		return 0;

	gAlleycat.aimX = aimX;
	gAlleycat.aimZ = aimZ;

	/* lights: only while nobody is chasing (a chased car runs them) */
	if (!gAlleycat.panicFlee && AlleycatLightsCheck(car, 0, &pad))
		return pad;

	pad = AlleycatDriveSteerPad(car, aimX, aimZ);

	if (gAlleycat.lightHold)
		pad = AlleycatLightsCoast(pad);	/* a light further off: coast toward it */

	return pad;
}

/* A new level (JER_EVENT_GAME_START): no cop was near on the last one. */
void AlleycatEvadeReset(void)
{
	sEvadeHot = 0;
}
