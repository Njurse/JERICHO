/*
 * alleycat_plan.c -- planning: the occupancy window, the route to a goal, where the
 * car sits along it, the corners ahead, and the point to steer at.
 * See alleycat_drive.h.
 */

#include "alleycat_drive_priv.h"

/* ------------------------------------------------------------------ */
/* the window and the route                                             */
/* ------------------------------------------------------------------ */

int AlleycatDriveBuildMap(CAR_DATA* car)
{
	if (car == NULL)
		return 0;

	/* One build per frame: a behavior that re-picks its goal builds the window
	 * to choose on, and the forced re-plan right after it used to build the
	 * same window again - 2 x 2,401 engine probes in one frame. */
	if (gAlleycat.mapBuiltAt == gAlleycat.tick && AlleycatMapValid(&gAlleycat.map))
		return 1;

	AlleycatProbeLiftUpdate(car);

	if (!AlleycatMapBuild(&gAlleycat.map, car->hd.where.t[0], car->hd.where.t[1], car->hd.where.t[2]))
		return 0;

	gAlleycat.mapBuiltAt = gAlleycat.tick;

	return 1;
}

int AlleycatDrivePlanTo(CAR_DATA* car, int toX, int toZ, int force)
{
	int cx, cz, age, stale;

	if (car == NULL)
		return 0;

	cx = car->hd.where.t[0];
	cz = car->hd.where.t[2];

	age = gAlleycat.tick - gAlleycat.plannedAt;

	stale = force || !gAlleycat.havePlan ||
		age >= (gAlleycat.replanMs * 30) / 1000 ||
		ALLEYCAT_ABS(toX - gAlleycat.goalX) >= gAlleycat.replanMove ||
		ALLEYCAT_ABS(toZ - gAlleycat.goalZ) >= gAlleycat.replanMove;

	if (!stale)
		return 1;

	/* Rebuild the window around the car and re-plan. A build that fails means
	 * the world is not there (frontend, between levels): keep any plan we had. */
	if (!AlleycatDriveBuildMap(car))
		return gAlleycat.havePlan;

	gAlleycat.map.turnCost = gAlleycat.turnCost;

	/* Keep to the route we are on unless another is clearly better (see
	 * ALLEYCAT_MAP_STICK_COST): only for a plan that reached its goal, to a goal that has
	 * not gone anywhere, and not when this plan is asked for BECAUSE the old one failed
	 * (force) or while running for it (panic). */
	if (!force && !gAlleycat.panicFlee && gAlleycat.havePlan && !gAlleycat.incomplete &&
	    gAlleycat.path.waypoints >= 2 &&
	    ALLEYCAT_ABS(toX - gAlleycat.goalX) < gAlleycat.replanMove * 3 &&
	    ALLEYCAT_ABS(toZ - gAlleycat.goalZ) < gAlleycat.replanMove * 3)
		AlleycatMapStickPath(&gAlleycat.map, gAlleycat.path.wx, gAlleycat.path.wz, gAlleycat.path.waypoints,
			ALLEYCAT_MAP_STICK_COST);

	/* While being CHASED, the pull back to the road is what makes the car lose
	 * its line and its speed, so it is weakened (see ALLEYCAT_CFG_PANIC_OFFROAD). */
	gAlleycat.map.offroadCost = gAlleycat.panicFlee ? gAlleycat.panicOffroad : gAlleycat.offroadCost;
	gAlleycat.incomplete = !AlleycatStarPlan(&gAlleycat.map, cx, cz, toX, toZ, &gAlleycat.path);
	gAlleycat.plannedAt = gAlleycat.tick;
	gAlleycat.goalX = toX;
	gAlleycat.goalZ = toZ;
	gAlleycat.havePlan = (gAlleycat.path.waypoints > 0);

	return gAlleycat.havePlan;
}

static long long AlleycatSegLen(long long ax, long long az, long long bx, long long bz)
{
	double dx = (double)(bx - ax);
	double dz = (double)(bz - az);

	return (long long)sqrt(dx * dx + dz * dz);
}

/* Where the car sits ALONG the plan: the arc length to the closest point of the
 * polyline. 0 when there is no plan. The math is the pure, 64-bit
 * AlleycatPathProjectArc (alleycat_mapgrid.c): with a 32-bit `long` (Windows) the old
 * inline copy wrapped on any segment past ~1,300 units. */
static long long AlleycatProjectArc(int cx, int cz, long long* crossD2)
{
	return AlleycatPathProjectArc(gAlleycat.path.wx, gAlleycat.path.wz, gAlleycat.path.waypoints, cx, cz, crossD2);
}

/* ------------------------------------------------------------------ */
/* the corners ahead                                                    */
/* ------------------------------------------------------------------ */

ALLEYCAT_CURVE AlleycatScanCurve(int cx, int cz, int horizon)
{
	ALLEYCAT_CURVE c;
	int n = gAlleycat.path.waypoints, k;
	long long startArc, arc = 0;
	int sharp = 0, sharpDist = 0, sharpSign = 0, sharpSpan = 0, haveCurrent = 0;
	int limitV = 0x7fffffff;	/* the lowest speed any corner within the horizon allows */

	c.sharp = 0;
	c.dist = 0;
	c.sign = 0;
	c.current = 0;
	c.span = 0;

	if (!gAlleycat.havePlan || n < 3)
		return c;

	startArc = AlleycatProjectArc(cx, cz, NULL);

	/* At each interior waypoint, the turn is the heading change from the leg in
	 * to the leg out. Track the one that allows the LEAST speed within the horizon
	 * (so the speed model slows for the real corner, not a kink), and the very next
	 * one ahead. */
	for (k = 1; k < n - 1; k++)
	{
		int ax = gAlleycat.path.wx[k - 1], az = gAlleycat.path.wz[k - 1];
		int bx = gAlleycat.path.wx[k], bz = gAlleycat.path.wz[k];
		int ex = gAlleycat.path.wx[k + 1], ez = gAlleycat.path.wz[k + 1];
		long long legIn = AlleycatSegLen(ax, az, bx, bz);
		long long legOut = AlleycatSegLen(bx, bz, ex, ez);
		int inDir = ratan2(bx - ax, bz - az) & 0xfff;
		int outDir = ratan2(ex - bx, ez - bz) & 0xfff;
		int turn = ((outDir - inDir + 2048) & 0xfff) - 2048;
		long long distAhead;

		arc += legIn;
		distAhead = arc - startArc;

		if (distAhead < 0)
			distAhead = 0;

		if (!haveCurrent && arc >= startArc)
		{
			c.current = turn;
			haveCurrent = 1;
		}

		if (distAhead <= horizon)
		{
			/* The corner that LIMITS the speed, not merely the sharpest one: a
			 * moderate bend 1,500 units off can allow less speed than a hairpin
			 * 5,000 units off, because the braking distance to the far one is long.
			 * Ties (gentle bends that all allow top speed) go to the sharper turn,
			 * so the HUD still names the corner that matters. */
			/* the length the corner model gets: twice the SHORTER leg with corner_geom (the arc can use half of
			 * it), else the old sum of both */
			int span = gAlleycat.cornerGeom ? (int)(2 * (legIn < legOut ? legIn : legOut)) : (int)(legIn + legOut);
			int v = AlleycatCornerSpeed(turn, span, (int)distAhead);

			if (v < limitV || (v == limitV && (turn < 0 ? -turn : turn) > (sharp < 0 ? -sharp : sharp)))
			{
				limitV = v;
				sharp = turn;
				sharpDist = (int)distAhead;
				sharpSign = turn > 0 ? 1 : (turn < 0 ? -1 : 0);
				sharpSpan = span;
			}
		}
	}

	c.sharp = sharp;
	c.dist = sharpDist;
	c.sign = sharpSign;
	c.span = sharpSpan;

	return c;
}

/* ------------------------------------------------------------------ */
/* the aim                                                              */
/* ------------------------------------------------------------------ */

/* cos(angle) fixed-point: a point is "not behind" the car when the cosine
 * between the car's heading and the direction to the point exceeds this
 * (-0.35 ~= 110 deg, so a perpendicular intersection turn still counts). */
#define ALLEYCAT_AIM_BEHIND_COS	(-1450)

/* How much further up the plan the aim looks per unit of speed. A fixed
 * look-ahead makes a fast car chase every wiggle of the path and saw at the
 * wheel; stretching it with speed is the cheapest cure for that oscillation. */
#define ALLEYCAT_AIM_SPEED_GAIN	8

/* The steering lead is configurable (`yaw_lead`, default 4): the number of frames
 * of the car's own yaw the aim leads the heading error by. It damps the wheel so
 * the car does not saw at it or oscillate up a straight, but too much of it
 * straightens the wheel as soon as the car begins turning - which reads as "it
 * steers far too slowly". See ALLEYCAT_CFG_YAW_LEAD. */

/* Can the car see the aim point? The occupancy window is the truth the plan was
 * made on, so the same line-of-sight test the planner smooths with is asked of the
 * line from the car to the aim. "Unknown" is NOT a reason to shorten it: with no
 * window, the car outside it, or the car standing in a blocked sample (hugging a
 * wall), there is nothing trustworthy to test against, so the aim stands. */
static int AlleycatAimVisible(int cx, int cz, int ax, int az)
{
	int ix, iz;

	if (!AlleycatMapValid(&gAlleycat.map))
		return 1;

	if (!AlleycatMapSampleIndex(&gAlleycat.map, cx, cz, &ix, &iz) || AlleycatMapBlocked(&gAlleycat.map, ix, iz))
		return 1;

	if (!AlleycatMapSampleIndex(&gAlleycat.map, ax, az, &ix, &iz))
		return 1;

	return AlleycatStarLineClear(&gAlleycat.map, cx, cz, ax, az);
}

/* the share of the look-ahead the aim is using (percent), slewed: see AlleycatDriveAim */
#define ALLEYCAT_AIM_CLIP_RECOVER	3	/* percentage points back per frame */
static int sAimClip = 100;

int AlleycatDriveAim(int* aimX, int* aimZ)
{
	CAR_DATA* car = AlleycatOwnCar();
	int n, cx, cz, dir, fwdX, fwdZ;
	int bestX = 0, bestZ = 0, segDx = 0, segDz = 0;
	long long bestD2 = -1, bestArc;
	long long la;

	if (car == NULL || !gAlleycat.havePlan || gAlleycat.path.waypoints <= 0)
	{
		sAimClip = 100;
		return 0;
	}

	/* a longer look-ahead at speed: smoother, no sawing */
	la = (long long)gAlleycat.lookAhead + (long long)ALLEYCAT_ABS(car->hd.speed) * ALLEYCAT_AIM_SPEED_GAIN;

	/* ...and a MUCH longer one while being chased: aiming further down the road
	 * is what lets the car commit to a line and keep its speed up, instead of
	 * correcting short and often (see ALLEYCAT_CFG_PANIC_LOOKAHEAD). */
	if (gAlleycat.panicFlee)
		la += gAlleycat.panicLookAhead;

	gAlleycat.aimLook = (int)la;   /* the once-a-second log reads this */

	n = gAlleycat.path.waypoints;
	cx = car->hd.where.t[0];
	cz = car->hd.where.t[2];
	dir = car->hd.direction;
	fwdX = RSIN(dir);
	fwdZ = RCOS(dir);

	/* debug override: a fixed aim heading, to test the steering in isolation */
	if (gAlleycat.aimTest >= 0)
	{
		int d = gAlleycat.aimTest & 0xfff;

		gAlleycat.aimX = cx + (int)(4000LL * RSIN(d) / 4096);
		gAlleycat.aimZ = cz + (int)(4000LL * RCOS(d) / 4096);

		if (aimX) *aimX = gAlleycat.aimX;
		if (aimZ) *aimZ = gAlleycat.aimZ;

		return 1;
	}

	/* where the car is ALONG the plan: the closest point on the polyline */
	bestArc = AlleycatProjectArc(cx, cz, &bestD2);

	/* cross-track: how far the car sits off the planned line - the term that
	 * turns a small lateral error into a large bearing error when the look-ahead
	 * is short. Magnitude only; the steer trace reads it. */
	gAlleycat.aimOff = (bestD2 > 0) ? (int)sqrt((double)bestD2 + 0.5) : 0;

	/* Walk FORWARD from there and take the first point that is both at least
	 * look_ahead further along AND not behind the car (the DIRECTIONAL GUIDE).
	 * Skimming the segment in ~512-unit steps means a point behind the car is
	 * stepped over rather than aimed at, so the car never turns back for a
	 * waypoint it has already passed. Falls through to the goal if the whole
	 * remaining plan is behind - then a turn really is the only way on. The
	 * walk is the pure AlleycatPathAimPoint (alleycat_mapgrid.c, host-tested). */
	{
		/* ...and one the car can actually SEE. A long look-ahead at speed puts the
		 * aim point well past a corner, and the line from the car to it then cuts
		 * straight across the block on the inside - the "aims at the wrong part of
		 * the block" fault, which the feelers only half cure. So a look-ahead whose
		 * line to the car crosses a blocked sample is shortened (to 70, 50, then
		 * 35 percent) until the car has line of sight to the aim. */
		static const int frac[4] = { 100, 70, 50, 35 };
		int f, want = frac[3];

		for (f = 0; f < 4; f++)
		{
			AlleycatPathAimPoint(gAlleycat.path.wx, gAlleycat.path.wz, n, cx, cz, fwdX, fwdZ,
				bestArc, la * frac[f] / 100, ALLEYCAT_AIM_BEHIND_COS, &bestX, &bestZ, &segDx, &segDz);

			if (AlleycatAimVisible(cx, cz, (int)bestX, (int)bestZ))
			{
				want = frac[f];
				break;
			}
		}

		/* SHORTEN AT ONCE, LENGTHEN SLOWLY. Line of sight comes and goes as the car moves
		 * along a wall, and the aim point jumping from 100% to 35% of its look-ahead and
		 * back is the aim swinging across the road - the car reads it as "the way on has
		 * changed" and saws at the wheel. A slewed fraction moves the aim smoothly. */
		if (want < sAimClip)
			sAimClip = want;
		else
		{
			sAimClip += ALLEYCAT_AIM_CLIP_RECOVER;

			if (sAimClip > want)
				sAimClip = want;
		}

		AlleycatPathAimPoint(gAlleycat.path.wx, gAlleycat.path.wz, n, cx, cz, fwdX, fwdZ,
			bestArc, la * sAimClip / 100, ALLEYCAT_AIM_BEHIND_COS, &bestX, &bestZ, &segDx, &segDz);

		gAlleycat.aimClip = sAimClip;
	}

	if (aimX) *aimX = bestX;
	if (aimZ) *aimZ = bestZ;
	gAlleycat.aimX = bestX;
	gAlleycat.aimZ = bestZ;

	/* how far ahead the aim actually landed - the once-a-second log prints it,
	 * and it is the honest readout for "is it aiming down the road or at its own
	 * bumper" (a look-ahead the plan cannot satisfy falls back to the goal). */
	gAlleycat.aimDist = (int)sqrt((double)AlleycatDist2(bestX, bestZ, cx, cz) + 0.5);

	/* the PATH's own direction where the aim sits - the bearing of the plan
	 * segment that carries it, NOT the bearing from the car to it (that is
	 * `want`, and using it here would make the readout tautological). With
	 * aimOff this splits the heading error into "the car is not aligned with
	 * the path" and "the aim sits off to one side of the car". */
	gAlleycat.aimPathDir = (segDx != 0 || segDz != 0) ? (ratan2(segDx, segDz) & 0xfff) : 0;

	return 1;
}
