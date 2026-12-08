/*
 * alleycat_driveto.c -- the Drive-to behavior: go to the point picked on the map, then stop.
 *
 * The destination is alleycat_dest.c's; the route, the aim and the pad are the same
 * driver every behavior uses. What this adds is the STYLE:
 *
 *   TRAFFIC  the road's own limit plus pace_pct, a wheel-angle cap for a smooth line, and a
 *            stop at every red light - how a civilian drives;
 *   FAST     no pace limit and no lights: the driver's own swerving and dodging at top_speed.
 *
 * Either way the speed target comes down as the car closes on the destination, so it
 * arrives at a walking pace instead of braking from flat out at the last moment, and on
 * arrival the car holds until it has stopped and is then handed back to Manual.
 */

#include "alleycat_internal.h"
#include "alleycat_behavior_priv.h"
#include "drive/alleycat_drive.h"

#include <math.h>

#define ALLEYCAT_DT_ARRIVE	1200		/* within this of the destination: arrived */
#define ALLEYCAT_DT_RAMP	6000		/* inside this the speed target comes down */
#define ALLEYCAT_DT_RAMP_DIV	30		/* target = distance / this (never below _MIN) */
#define ALLEYCAT_DT_RAMP_MIN	12
#define ALLEYCAT_DT_STOPPED	3		/* speed at which "arrived" is handed back */
#define ALLEYCAT_DT_SETTLE	180		/* ...or this many frames after arriving */

static int sLastX, sLastZ;	/* the destination the plan was last made for */

/* A far destination is clamped to the window's rim, which is arbitrary ground: a
 * pavement, a building face. Steering for that sends the car off the streets for
 * no reason, so the rim goal moves to the nearest ROAD sample close to it. Only a
 * nudge (ALLEYCAT_DT_RIM_REACH samples): with no road near, open ground stays. */
#define ALLEYCAT_DT_RIM_REACH	6

static void AlleycatGoalToRoad(int* x, int* z)
{
	int cx, cz, dx, dz, best = -1, bx = *x, bz = *z;

	if (!AlleycatMapValid(&gAlleycat.map) || !AlleycatMapSampleIndex(&gAlleycat.map, *x, *z, &cx, &cz))
		return;

	for (dz = -ALLEYCAT_DT_RIM_REACH; dz <= ALLEYCAT_DT_RIM_REACH; dz++)
		for (dx = -ALLEYCAT_DT_RIM_REACH; dx <= ALLEYCAT_DT_RIM_REACH; dx++)
		{
			int r = dx * dx + dz * dz;

			if (cx + dx < 0 || cz + dz < 0 || cx + dx >= ALLEYCAT_MAP_SIZE || cz + dz >= ALLEYCAT_MAP_SIZE ||
			    !AlleycatMapRoad(&gAlleycat.map, cx + dx, cz + dz))
				continue;

			if (best < 0 || r < best)
			{
				best = r;
				AlleycatMapWorld(&gAlleycat.map, cx + dx, cz + dz, &bx, &bz);
			}
		}

	*x = bx;
	*z = bz;
}

unsigned int AlleycatDriveTo(CAR_DATA* car)
{
	int tx, tz, aimX, aimZ, force = 0, cap;
	long long d2;
	double d;
	unsigned int pad;

	gAlleycat.followActive = 0;
	gAlleycat.followDist = 0;
	gAlleycat.followCarId = -1;
	gAlleycat.tanActive = 0;
	gAlleycat.fleeActive = 0;
	gAlleycat.policeActive = 0;
	gAlleycat.panicFlee = 0;
	gAlleycat.evadeActive = 0;
	gAlleycat.lightHold = 0;
	gAlleycat.speedCap = 0;
	gAlleycat.steerCap = 0;

	/* picked with the menu's Behavior row, with nowhere to go: stand still */
	if (!gAlleycat.destSet)
		return AlleycatDriveHoldPad(car);

	d2 = AlleycatDist2(gAlleycat.destX, gAlleycat.destZ, car->hd.where.t[0], car->hd.where.t[2]);

	/* ARRIVED: brake to a stop, then give the car back */
	if (gAlleycat.destArrived || d2 < (long long)ALLEYCAT_DT_ARRIVE * ALLEYCAT_DT_ARRIVE)
	{
		if (!gAlleycat.destArrived)
		{
			gAlleycat.destArrived = 1;
			gAlleycat.destArrivedAt = gAlleycat.tick;
		}

		if (AlleycatReadCar(car).speed <= ALLEYCAT_DT_STOPPED ||
		    gAlleycat.tick - gAlleycat.destArrivedAt > ALLEYCAT_DT_SETTLE)
		{
			AlleycatDestCancel();
			return 0;
		}

		return AlleycatDriveHoldPad(car);
	}

	/* the pace */
	if (gAlleycat.destStyle == ALLEYCAT_DEST_TRAFFIC)
	{
		gAlleycat.roadLimit = AlleycatDriveRoadLimit(car, gAlleycat.roadLimit);
		gAlleycat.speedCap = gAlleycat.roadLimit * (100 + gAlleycat.pacePct) / 100;
		gAlleycat.steerCap = gAlleycat.maxSteer;

		if (gAlleycat.speedCap < 8)
			gAlleycat.speedCap = 8;
	}

	/* ...coming down toward the destination */
	d = sqrt((double)d2);

	if (d < (double)ALLEYCAT_DT_RAMP)
	{
		cap = (int)(d / ALLEYCAT_DT_RAMP_DIV);

		if (cap < ALLEYCAT_DT_RAMP_MIN)
			cap = ALLEYCAT_DT_RAMP_MIN;

		if (gAlleycat.speedCap == 0 || cap < gAlleycat.speedCap)
			gAlleycat.speedCap = cap;
	}

	/* the goal: the destination, clamped to what the planner can see. It is NOT
	 * forced every frame - the clamped point slides along with the car, and the plan
	 * re-makes itself once the goal has moved replan_move (as for the pursuit). */
	AlleycatDestRefine();

	tx = gAlleycat.destX;
	tz = gAlleycat.destZ;
	{
		int ox = tx, oz = tz;

		AlleycatGoalClamp(car, &tx, &tz);

		if (tx != ox || tz != oz)
			AlleycatGoalToRoad(&tx, &tz);
	}

	if (!gGoal.has || sLastX != gAlleycat.destX || sLastZ != gAlleycat.destZ)
		force = 1;	/* a new destination */

	/* the stuck recovery has backed the car off something: plan again from here */
	if (gAlleycat.forceNewGoal)
	{
		gAlleycat.forceNewGoal = 0;
		gAlleycat.reposition = 0;
		force = 1;
	}

	sLastX = gAlleycat.destX;
	sLastZ = gAlleycat.destZ;
	gGoal.x = tx;
	gGoal.z = tz;
	gGoal.has = 1;

	if (!AlleycatDrivePlanTo(car, gGoal.x, gGoal.z, force))
		return 0;	/* no plan: coast, and plan again next frame */

	if (!AlleycatDriveAim(&aimX, &aimZ))
		return 0;

	gAlleycat.aimX = aimX;
	gAlleycat.aimZ = aimZ;

	/* TRAFFIC stops at a red whatever run_lights says; FAST never does */
	if (gAlleycat.destStyle == ALLEYCAT_DEST_TRAFFIC && AlleycatLightsCheck(car, 1, &pad))
		return pad;

	pad = AlleycatDriveSteerPad(car, aimX, aimZ);

	if (gAlleycat.lightHold)
		pad = AlleycatLightsCoast(pad);

	return pad;
}
