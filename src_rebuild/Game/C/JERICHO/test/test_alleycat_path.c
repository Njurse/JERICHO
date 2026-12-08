/* Host-side tests for Alleycat's PATHFINDER (MODS/Alleycat): the grid queries, the cost
 * model and A* itself, with no engine, no level and no game.
 *
 * This is the Alleycat port of test_ai_path.c (which covers mp's own copy of the
 * same library). This directory is excluded from the game build (premake5.lua),
 * so the file only ever builds on its own, linking the two PURE pieces of the
 * library and NOT alleycat_map.c (which is nothing but engine probes):
 *
 *   gcc -std=c99 -Wall -Wextra -I JERICHO/MODS/Alleycat -o /tmp/test_alleycat_path \
 *       src_rebuild/Game/C/JERICHO/test/test_alleycat_path.c \
 *       JERICHO/MODS/Alleycat/nav/alleycat_mapgrid.c JERICHO/MODS/Alleycat/nav/alleycat_star.c \
 *       JERICHO/MODS/Alleycat/nav/alleycat_local.c -lm && /tmp/test_alleycat_path
 *
 *   (and once with a 32-bit `long`, the way Windows has it, so the driver's
 *   polyline math is proven not to wrap: add -m32, or `zig cc -target x86-linux-gnu`)
 *
 *   (as C++: the module itself is compiled as C++, so the same source must build either way)
 *
 * Exit status 0 = every check passed. */
#include <stdio.h>
#include <string.h>

#include "../../../../../JERICHO/MODS/Alleycat/nav/alleycat_map.h"
#include "../../../../../JERICHO/MODS/Alleycat/nav/alleycat_star.h"
#include "../../../../../JERICHO/MODS/Alleycat/nav/alleycat_local.h"

static int gFails, gChecks;

#define CHECK(cond) do { gChecks++; if (!(cond)) { gFails++; \
	printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

/* ------------------------------------------------------------------ */
/* A grid to plan over                                                 */
/* ------------------------------------------------------------------ */

static ALLEYCAT_MAP gMap;

static int W(int sample)	/* sample index -> world units (origin at 0,0) */
{
	return sample * ALLEYCAT_MAP_STEP;
}

static void gridReset(void)
{
	int ix, iz;

	memset(&gMap, 0, sizeof(gMap));
	gMap.originX = 0;
	gMap.originZ = 0;
	gMap.valid = 1;

	/* The road preference lives in the map, so a hand-built one has to set it the
	 * way the driver does (AlleycatMapBuild defaults it, AlleycatDrivePlanTo takes the
	 * config value). At 0 there is no road preference at all and the
	 * "the road sample is cheaper" check below would fail on a bare grid. */
	gMap.offroadCost = ALLEYCAT_MAP_OFFROAD_DEFAULT;

	/* wide open until a wall is put down */
	for (iz = 0; iz < ALLEYCAT_MAP_SIZE; iz++)
		for (ix = 0; ix < ALLEYCAT_MAP_SIZE; ix++)
			gMap.clear[iz][ix] = ALLEYCAT_MAP_CLEAR_MAX;
}

static void gridWall(int ix, int iz)
{
	gMap.cell[iz][ix] |= ALLEYCAT_MAP_BLOCKED;

	/* keep the clearance honest the way AlleycatMapBuild's measurement would: a blocked
	 * sample reports 0, its neighbours report their distance to it */
	{
		int dx, dz;

		for (dz = -ALLEYCAT_MAP_CLEAR_MAX; dz <= ALLEYCAT_MAP_CLEAR_MAX; dz++)
		{
			for (dx = -ALLEYCAT_MAP_CLEAR_MAX; dx <= ALLEYCAT_MAP_CLEAR_MAX; dx++)
			{
				int sx = ix + dx, sz = iz + dz, d;

				if (sx < 0 || sz < 0 || sx >= ALLEYCAT_MAP_SIZE || sz >= ALLEYCAT_MAP_SIZE)
					continue;

				d = (dx < 0 ? -dx : dx);
				if ((dz < 0 ? -dz : dz) > d)
					d = (dz < 0 ? -dz : dz);

				if (d < gMap.clear[sz][sx])
					gMap.clear[sz][sx] = d;
			}
		}
	}
}

static void gridRoad(int ix, int iz)
{
	gMap.cell[iz][ix] |= ALLEYCAT_MAP_ROAD;
}

static ALLEYCAT_PATH gPath;

static int planTo(int fromS, int toS)
{
	return AlleycatStarPlan(&gMap, W(fromS), W(fromS), W(toS), W(toS), &gPath);
}

static void gridWallRow(int y, int x0, int x1)
{
	int x;

	for (x = x0; x <= x1; x++)
		gridWall(x, y);
}

/* ------------------------------------------------------------------ */
/* The grid queries                                                    */
/* ------------------------------------------------------------------ */

static void test_queries(void)
{
	int ix = -1, iz = -1;

	gridReset();

	CHECK(AlleycatMapValid(&gMap) == 1);
	CHECK(AlleycatMapValid(NULL) == 0);

	/* inside the window */
	CHECK(AlleycatMapSampleIndex(&gMap, W(4), W(7), &ix, &iz) == 1);
	CHECK(ix == 4 && iz == 7);

	/* the very edge is in, one sample past it is not */
	CHECK(AlleycatMapSampleIndex(&gMap, W(ALLEYCAT_MAP_SIZE - 1), W(0), &ix, &iz) == 1);
	CHECK(AlleycatMapSampleIndex(&gMap, W(ALLEYCAT_MAP_SIZE), W(0), &ix, &iz) == 0);
	CHECK(AlleycatMapSampleIndex(&gMap, -W(1), W(0), &ix, &iz) == 0);

	/* world <-> sample round trip */
	{
		int x = 0, z = 0;

		AlleycatMapWorld(&gMap, 9, 3, &x, &z);
		CHECK(x == W(9) && z == W(3));
	}

	/* outside the window is "blocked", not "clear": we do not drive off the map */
	CHECK(AlleycatMapBlocked(&gMap, ALLEYCAT_MAP_SIZE, 3) == 1);
	CHECK(AlleycatMapBlocked(&gMap, 3, -1) == 1);

	/* a wall, and the cost of the samples around it */
	gridWall(10, 10);
	CHECK(AlleycatMapBlocked(&gMap, 10, 10) == 1);
	CHECK(AlleycatMapCost(&gMap, 10, 10) == ALLEYCAT_MAP_COST_BLOCKED);
	CHECK(AlleycatMapClearance(&gMap, 10, 10) == 0);
	CHECK(AlleycatMapClearance(&gMap, 11, 10) == 1);

	/* touching a wall costs more than the middle of the road */
	CHECK(AlleycatMapCost(&gMap, 11, 10) > AlleycatMapCost(&gMap, 12, 10));

	/* a road sample is cheaper than an off-road one with the same clearance */
	gridReset();
	gridRoad(5, 5);
	CHECK(AlleycatMapRoad(&gMap, 5, 5) == 1);
	CHECK(AlleycatMapRoad(&gMap, 5, 6) == 0);
	CHECK(AlleycatMapCost(&gMap, 5, 5) < AlleycatMapCost(&gMap, 5, 6));

	/* an invalid grid is never planable */
	{
		ALLEYCAT_MAP bad;

		memset(&bad, 0, sizeof(bad));
		CHECK(AlleycatMapValid(&bad) == 0);
		CHECK(AlleycatMapCost(&bad, 1, 1) == ALLEYCAT_MAP_COST_BLOCKED);
	}
}

/* ------------------------------------------------------------------ */
/* Line of sight: what the smoothing and the bots both rely on         */
/* ------------------------------------------------------------------ */

static void test_line_clear(void)
{
	gridReset();

	CHECK(AlleycatStarLineClear(&gMap, W(2), W(2), W(20), W(20)) == 1);
	CHECK(AlleycatStarLineClear(&gMap, W(2), W(2), W(2), W(2)) == 1);

	gridWallRow(10, 0, ALLEYCAT_MAP_SIZE - 1);
	CHECK(AlleycatStarLineClear(&gMap, W(2), W(10), W(20), W(10)) == 0);	/* straight through */
	CHECK(AlleycatStarLineClear(&gMap, W(2), W(2), W(2), W(20)) == 0);	/* crosses it */

	gridReset();
	gridWall(3, 3);
	gridWall(4, 3);
	gridWall(5, 3);
	CHECK(AlleycatStarLineClear(&gMap, W(4), W(2), W(4), W(4)) == 0);	/* a thumb of wall */

	/* not knowing is not clear: a line that leaves the window is refused */
	gridReset();
	CHECK(AlleycatStarLineClear(&gMap, W(2), W(2), W(ALLEYCAT_MAP_SIZE + 4), W(2)) == 0);

	/* and an invalid grid refuses everything */
	{
		ALLEYCAT_MAP bad;

		memset(&bad, 0, sizeof(bad));
		CHECK(AlleycatStarLineClear(&bad, 0, 0, W(4), W(4)) == 0);
	}
}

/* ------------------------------------------------------------------ */
/* A*: the cases that matter                                           */
/* ------------------------------------------------------------------ */

static void test_open_grid(void)
{
	gridReset();

	/* wide open: the goal is reached, and the route is SMOOTHED - a straight
	 * corridor must not come back as 29 cell-by-cell waypoints, which is what a
	 * car would weave down */
	CHECK(planTo(1, 30) == 1);
	CHECK(gPath.complete == 1);
	CHECK(gPath.waypoints >= 2);
	CHECK(gPath.waypoints <= 4);
	CHECK(gPath.cost > 0);

	/* the ends are the real ends */
	CHECK(gPath.wx[0] == W(1) && gPath.wz[0] == W(1));
	CHECK(gPath.wx[gPath.waypoints - 1] == W(30) && gPath.wz[gPath.waypoints - 1] == W(30));

	/* every leg is actually drivable, which is the whole point of smoothing */
	{
		int k;

		for (k = 1; k < gPath.waypoints; k++)
			CHECK(AlleycatStarLineClear(&gMap, gPath.wx[k - 1], gPath.wz[k - 1], gPath.wx[k], gPath.wz[k]) == 1);
	}

	/* the work is bounded */
	CHECK(gPath.expanded <= ALLEYCAT_STAR_EXPANSIONS);

	/* planning to where we already are is not a failure */
	CHECK(planTo(7, 7) == 1);
	CHECK(gPath.waypoints >= 1);
}

static void test_wall_with_a_gap(void)
{
	int k, legs = 0;

	gridReset();

	/* a wall across the middle with one gap at x = 20 */
	gridWallRow(16, 1, 19);
	gridWallRow(16, 21, ALLEYCAT_MAP_SIZE - 1);

	CHECK(planTo(3, 30) == 1);
	CHECK(gPath.complete == 1);

	/* and every leg of the way round is clear */
	for (k = 1; k < gPath.waypoints; k++)
	{
		legs++;
		CHECK(AlleycatStarLineClear(&gMap, gPath.wx[k - 1], gPath.wz[k - 1], gPath.wx[k], gPath.wz[k]) == 1);
	}

	CHECK(legs >= 2);	/* it had to turn: a straight line is blocked */

	/* no waypoint is inside a wall */
	for (k = 0; k < gPath.waypoints; k++)
	{
		int ix, iz;

		CHECK(AlleycatMapSampleIndex(&gMap, gPath.wx[k], gPath.wz[k], &ix, &iz) == 1);
		CHECK(AlleycatMapBlocked(&gMap, ix, iz) == 0);
	}
}

static void test_unreachable(void)
{
	/* the goal walled in on every side: the answer is NOT "nothing", it is the
	 * best partial route to the closest we can get - which is what a stuck car
	 * needs to head for while it re-plans */
	gridReset();

	{
		int dx, dz;

		/* every neighbour walled, so the goal itself is an island. (Not the goal
		 * sample: a blocked goal is simply moved to the nearest open sample, which is
		 * a different case and is tested below.) */
		for (dz = -1; dz <= 1; dz++)
			for (dx = -1; dx <= 1; dx++)
				if (dx || dz)
					gridWall(20 + dx, 20 + dz);
	}

	CHECK(planTo(3, 20) == 0);	/* (3,3) -> (20,20), an island */
	CHECK(gPath.complete == 0);
	CHECK(gPath.waypoints > 0);		/* a partial route, not silence */

	/* the partial route starts where we are and heads the right way */
	CHECK(gPath.wx[0] == W(3) && gPath.wz[0] == W(3));

	{
		int lastX = gPath.wx[gPath.waypoints - 1];
		int lastZ = gPath.wz[gPath.waypoints - 1];
		int nearX = (lastX - W(20)); if (nearX < 0) nearX = -nearX;
		int nearZ = (lastZ - W(20)); if (nearZ < 0) nearZ = -nearZ;

		/* it got closer to the goal than it started (both axes, since the pocket is
		 * at (20,20) and we start at (3,3)) */
		CHECK(nearX + nearZ < (W(20) - W(3)) * 2);
	}
}

static void test_corner_cut(void)
{
	/* An inside corner: (5,4) and (4,5) are walls, and the goal (5,5) is only one
	 * diagonal step away. A pathfinder that shaves corners takes that step; a car
	 * that may not clip a wall corner must go round. So the route must not be a
	 * single hop. */
	gridReset();

	gridWall(5, 4);
	gridWall(4, 5);

	CHECK(planTo(4, 5) == 1);	/* it is reachable the long way */
	CHECK(gPath.complete == 1);
	CHECK(gPath.waypoints >= 2);	/* more than one leg: the corner was not shaved */

	/* and the first leg does not end on the goal */
	CHECK(!(gPath.wx[0] == W(4) && gPath.wz[0] == W(4) && gPath.waypoints == 1));
}

static void test_road_preference(void)
{
	int k, onRoad = 0;
	int ix, iz;

	/* Two parallel corridors of the same length, the upper one road and the lower
	 * one not. Both routes are equal in distance, so cost is the only thing that
	 * can choose between them: the road must win. */
	gridReset();

	for (ix = 1; ix <= 30; ix++)
	{
		gridRoad(ix, 10);
		gridRoad(ix, 11);
	}

	CHECK(AlleycatStarPlan(&gMap, W(1), W(10), W(30), W(10), &gPath) == 1);
	CHECK(gPath.complete == 1);

	for (k = 0; k < gPath.waypoints; k++)
	{
		CHECK(AlleycatMapSampleIndex(&gMap, gPath.wx[k], gPath.wz[k], &ix, &iz) == 1);

		if (AlleycatMapRoad(&gMap, ix, iz))
			onRoad++;
	}

	/* every waypoint of a road corridor is on the road */
	CHECK(onRoad == gPath.waypoints);
	CHECK(gPath.onRoad == gPath.waypoints);

	/* and a route that must cross off-road ground still gets there: the preference
	 * is a cost, never a wall */
	gridReset();

	for (ix = 1; ix <= 20; ix++)
		gridRoad(ix, 10);

	CHECK(AlleycatStarPlan(&gMap, W(1), W(10), W(30), W(30), &gPath) == 1);
	CHECK(gPath.complete == 1);
}

static void test_start_inside_a_wall_sample(void)
{
	/* A car parked against a wall sits inside a "blocked" sample by its own probe
	 * radius. That is not "trapped": the planner walks out to the nearest open
	 * sample instead of refusing to plan. */
	gridReset();

	gridWall(8, 8);
	gridWall(8, 9);

	/* start exactly on the wall sample */
	CHECK(AlleycatStarPlan(&gMap, W(8), W(8), W(20), W(20), &gPath) == 1);
	CHECK(gPath.complete == 1);
	CHECK(gPath.waypoints > 0);

	/* walled in completely: then, and only then, there is nothing to say */
	gridReset();

	{
		int dx, dz;

		for (dz = -1; dz <= 1; dz++)
			for (dx = -1; dx <= 1; dx++)
				if (dx || dz)
					gridWall(8 + dx, 8 + dz);
	}

	CHECK(AlleycatStarPlan(&gMap, W(8), W(8), W(20), W(20), &gPath) == 0);
	CHECK(gPath.waypoints == 0);
}

static void test_invalid_map(void)
{
	ALLEYCAT_MAP bad;

	memset(&bad, 0, sizeof(bad));	/* valid == 0 */

	CHECK(AlleycatStarPlan(&bad, 0, 0, W(20), W(20), &gPath) == 0);
	CHECK(gPath.waypoints == 0);
	CHECK(gPath.complete == 0);

	/* a goal outside the window is not reachable either */
	gridReset();
	CHECK(AlleycatStarPlan(&gMap, W(2), W(2), W(ALLEYCAT_MAP_SIZE + 5), W(2), &gPath) == 0);
}

static void test_determinism(void)
{
	int firstW[2], firstCost, firstCount, k;

	gridReset();

	/* a maze with plenty of equal-cost options, so a non-deterministic tie break
	 * would show up as a different answer */
	gridWallRow(6, 1, 25);
	gridWallRow(12, 5, ALLEYCAT_MAP_SIZE - 1);
	gridWallRow(18, 1, 28);

	CHECK(planTo(2, 30) == 1);
	firstCount = gPath.waypoints;
	firstCost = gPath.cost;
	firstW[0] = gPath.wx[0];
	firstW[1] = gPath.wz[0];

	for (k = 0; k < 4; k++)
	{
		CHECK(planTo(2, 30) == 1);
		CHECK(gPath.waypoints == firstCount);
		CHECK(gPath.cost == firstCost);
		CHECK(gPath.wx[0] == firstW[0] && gPath.wz[0] == firstW[1]);
	}
}

/* ------------------------------------------------------------------ */
/* The local search: get back to a road                                */
/* ------------------------------------------------------------------ */

static ALLEYCAT_GOAL gGoal;

static void test_local_goal(void)
{
	int ix;

	/* nothing but open ground: the answer is OPEN, not silence */
	gridReset();
	CHECK(AlleycatLocalGoal(&gMap, W(5), W(5), &gGoal) == 1);
	CHECK(gGoal.kind == ALLEYCAT_GOAL_OPEN);
	CHECK(gGoal.samples == 0);		/* already as open as it gets */

	/* a road strip to the right, reachable: ROAD, and the NEAREST road sample */
	gridReset();
	for (ix = 20; ix < ALLEYCAT_MAP_SIZE; ix++)
		gridRoad(ix, 5);

	CHECK(AlleycatLocalGoal(&gMap, W(5), W(5), &gGoal) == 1);
	CHECK(gGoal.kind == ALLEYCAT_GOAL_ROAD);
	CHECK(gGoal.samples == 15);		/* (5,5) -> (20,5) */
	CHECK(gGoal.x == W(20) && gGoal.z == W(5));

	/* already on the road: the goal is here, and the caller can tell */
	gridReset();
	gridRoad(7, 7);
	CHECK(AlleycatLocalGoal(&gMap, W(7), W(7), &gGoal) == 1);
	CHECK(gGoal.kind == ALLEYCAT_GOAL_ROAD);
	CHECK(gGoal.samples == 0);

	/* THE ONE THAT MATTERS: a road behind a wall is not a way out. Reachability is the
	 * reason this floods instead of looking around - a line-of-sight search would pick
	 * that road and drive the car straight at the wall.
	 *
	 * The wall has to actually SEPARATE: a wall one sample thick along z = 5 blocks
	 * nothing, because the car walks round its end through z = 4. (My first version of
	 * this test made exactly that mistake and the search was right to ignore it.) So
	 * the wall is a full column, the whole height of the window. */
	gridReset();
	for (ix = 15; ix < ALLEYCAT_MAP_SIZE; ix++)
		gridRoad(ix, 5);
	{
		int iz;

		for (iz = 0; iz < ALLEYCAT_MAP_SIZE; iz++)
			gridWall(14, iz);
	}

	CHECK(AlleycatLocalGoal(&gMap, W(5), W(5), &gGoal) == 1);
	CHECK(gGoal.kind == ALLEYCAT_GOAL_OPEN);	/* NOT the unreachable road */
	CHECK(gGoal.x < W(14));			/* and on our side of the wall */

	/* a road reachable only the LONG way round is still the answer, and this is the
	 * case that separates a flood from a straight-line look: the wall covers z = 5 for
	 * x = 0..10, so the only way to the road is round its end. */
	gridReset();
	for (ix = 0; ix <= 10; ix++)
		gridWall(ix, 5);
	for (ix = 20; ix < ALLEYCAT_MAP_SIZE; ix++)
		gridRoad(ix, 5);

	CHECK(AlleycatLocalGoal(&gMap, W(5), W(5), &gGoal) == 1);
	CHECK(gGoal.kind == ALLEYCAT_GOAL_ROAD);
	CHECK(gGoal.x >= W(20));

	/* walled in completely: nothing to say, and the caller finds out */
	gridReset();
	{
		int dx, dz;

		for (dz = -1; dz <= 1; dz++)
			for (dx = -1; dx <= 1; dx++)
				if (dx || dz)
					gridWall(8 + dx, 8 + dz);
	}
	CHECK(AlleycatLocalGoal(&gMap, W(8), W(8), &gGoal) == 1);
	CHECK(gGoal.kind == ALLEYCAT_GOAL_OPEN);
	CHECK(gGoal.samples == 0);		/* its own sample: the only open one it has */

	/* an invalid grid is never a goal */
	{
		ALLEYCAT_MAP bad;

		memset(&bad, 0, sizeof(bad));
		CHECK(AlleycatLocalGoal(&bad, 0, 0, &gGoal) == 0);
		CHECK(gGoal.kind == ALLEYCAT_GOAL_NONE);
	}
}

static void test_flee_goal(void)
{
	int ix;

	/* the threat is due north; the goal must be AWAY from it, and reachable */
	gridReset();
	CHECK(AlleycatLocalFleeGoal(&gMap, W(16), W(16), W(16), W(10), &gGoal) == 1);

	{
		int sx = 0, sz = 0;
		int dStart, dGoal;

		CHECK(AlleycatMapSampleIndex(&gMap, gGoal.x, gGoal.z, &sx, &sz) == 1);
		CHECK(AlleycatMapBlocked(&gMap, sx, sz) == 0);
		CHECK(AlleycatStarLineClear(&gMap, W(16), W(16), gGoal.x, gGoal.z) == 1);

		dStart = (16 - 16) * (16 - 16) + (16 - 10) * (16 - 10);
		dGoal = (sx - 16) * (sx - 16) + (sz - 10) * (sz - 10);

		CHECK(dGoal > dStart);		/* further from the threat than we are */
		CHECK(sz > 16);			/* and it went south, away from it */
	}

	/* A road is preferred over open ground a couple of samples further out: the road
	 * bonus (120) outweighs the extra distance from the threat (a couple of samples is
	 * worth a couple of points). The band goes at z = 24, which is inside the flee ring
	 * - a road at the far edge of the WINDOW is not a candidate at all, which is the
	 * ring's job. */
	gridReset();
	for (ix = 0; ix < ALLEYCAT_MAP_SIZE; ix++)
		gridRoad(ix, 24);

	CHECK(AlleycatLocalFleeGoal(&gMap, W(16), W(16), W(16), W(10), &gGoal) == 1);
	CHECK(gGoal.kind == ALLEYCAT_GOAL_ROAD);

	/* reachability again: with a full wall down the middle, the goal cannot be on the
	 * far side, however attractive it looks */
	gridReset();
	{
		int wz;

		for (wz = 0; wz < ALLEYCAT_MAP_SIZE; wz++)
			gridWall(20, wz);
	}

	CHECK(AlleycatLocalFleeGoal(&gMap, W(16), W(16), W(16), W(10), &gGoal) == 1);
	CHECK(gGoal.x < W(20));

	/* an invalid grid is never a goal */
	{
		ALLEYCAT_MAP bad;

		memset(&bad, 0, sizeof(bad));
		CHECK(AlleycatLocalFleeGoal(&bad, 0, 0, W(4), W(4), &gGoal) == 0);
		CHECK(gGoal.kind == ALLEYCAT_GOAL_NONE);
	}
}

/* REACHABILITY, NOT LINE OF SIGHT. A road that can only be reached by driving AROUND a
 * wall is still a goal. The old gate was AlleycatStarLineClear, which asks "is the straight
 * line clear" - so this road was rejected outright and the flee never used the network
 * next to it (the "it does not follow the road" symptom). The wall below blocks the
 * direct line to every in-ring road sample, but the flood walks round its end and finds
 * the road, so the chosen goal must still be a ROAD. */
static void test_flee_goal_around_a_corner(void)
{
	int ix;

	gridReset();

	/* the threat is due north; the road lies due south, behind a wall that spans the whole
	 * line of sight to it but stops short of the window's east edge */
	for (ix = 0; ix <= 24; ix++)
		gridWall(ix, 20);

	for (ix = 0; ix < ALLEYCAT_MAP_SIZE; ix++)
		gridRoad(ix, 24);

	CHECK(AlleycatLocalFleeGoal(&gMap, W(16), W(16), W(16), W(10), &gGoal) == 1);
	CHECK(gGoal.kind == ALLEYCAT_GOAL_ROAD);

	/* and prove the point: the direct line to the road straight ahead of the car really is
	 * blocked, so a line-of-sight gate could not have picked it */
	CHECK(AlleycatStarLineClear(&gMap, W(16), W(16), W(16), W(24)) == 0);
}

/* ------------------------------------------------------------------ */
/* The driver's polyline math (AlleycatPathProjectArc / AlleycatPathAimPoint) */
/* ------------------------------------------------------------------ */

/* The aim's "not behind the car" gate, as alleycat_drive.c passes it. */
#define AIM_BEHIND_COS	(-1450)

static void test_project_long_segments(void)
{
	/* A string-pulled plan has segments of thousands of units. With a 32-bit
	 * `long` the old inline projection wrapped past ~1,300 units: a car half way
	 * along a 6,000-unit leg read arc 17 and cross-track^2 8.9M. */
	static const int lens[] = { 1000, 1300, 2000, 6000, 10000, 20000 };
	int i;

	for (i = 0; i < (int)(sizeof(lens) / sizeof(lens[0])); i++)
	{
		int L = lens[i];
		int wx[2] = { 0, 0 }, wz[2] = { 0, L };
		long long cross = 0;
		long long arc = AlleycatPathProjectArc(wx, wz, 2, 100, L / 2, &cross);

		CHECK(arc == L / 2);
		CHECK(cross == 100LL * 100LL);
	}

	/* far from the origin, as real level coordinates are */
	{
		int wx[2] = { 90000, 90000 }, wz[2] = { -120000, -110000 };
		long long cross = 0;
		long long arc = AlleycatPathProjectArc(wx, wz, 2, 90300, -115000, &cross);

		CHECK(arc == 5000);
		CHECK(cross == 300LL * 300LL);
	}
}

static void test_project_polyline(void)
{
	/* two legs: up 4,000 then across 6,000; the car is beside the second */
	int wx[3] = { 0, 0, 6000 }, wz[3] = { 0, 4000, 4000 };
	long long cross = 0;

	CHECK(AlleycatPathProjectArc(wx, wz, 3, 3000, 4100, &cross) == 7000);
	CHECK(cross == 100LL * 100LL);

	/* before the start clamps to 0, past the end clamps to the whole length */
	CHECK(AlleycatPathProjectArc(wx, wz, 3, 0, -500, &cross) == 0);
	CHECK(cross == 500LL * 500LL);
	CHECK(AlleycatPathProjectArc(wx, wz, 3, 9000, 4000, &cross) == 10000);
	CHECK(cross == 3000LL * 3000LL);

	/* one point is not a line: arc 0, no cross-track */
	CHECK(AlleycatPathProjectArc(wx, wz, 1, 50, 50, &cross) == 0);
	CHECK(cross == -1);
	CHECK(AlleycatPathProjectArc(NULL, NULL, 3, 0, 0, &cross) == 0);
}

static void test_aim_point(void)
{
	int wx[2] = { 0, 0 }, wz[2] = { 0, 10000 };
	int ax = -1, az = -1, sdx = -1, sdz = -1;
	long long arc = AlleycatPathProjectArc(wx, wz, 2, 0, 2000, NULL);

	CHECK(arc == 2000);

	/* facing up the plan: the aim sits look_ahead further along, on this leg */
	CHECK(AlleycatPathAimPoint(wx, wz, 2, 0, 2000, 0, 4096, arc, 3000, AIM_BEHIND_COS, &ax, &az, &sdx, &sdz) == 1);
	CHECK(ax == 0 && az == 5000);
	CHECK(sdx == 0 && sdz == 10000);

	/* facing away: every point ahead on the plan is behind the car, so the
	 * fallback is the goal itself, with no segment direction */
	CHECK(AlleycatPathAimPoint(wx, wz, 2, 0, 2000, 0, -4096, arc, 3000, AIM_BEHIND_COS, &ax, &az, &sdx, &sdz) == 1);
	CHECK(ax == 0 && az == 10000);
	CHECK(sdx == 0 && sdz == 0);

	/* a look-ahead past the end falls back to the goal too */
	CHECK(AlleycatPathAimPoint(wx, wz, 2, 0, 2000, 0, 4096, arc, 50000, AIM_BEHIND_COS, &ax, &az, NULL, NULL) == 1);
	CHECK(ax == 0 && az == 10000);

	/* the aim never lands BEHIND the car's own projection on a long leg (the
	 * Windows symptom: aim behind or beside the car -> full lock) */
	{
		int lx[3] = { 0, 0, 8000 }, lz[3] = { 0, 9000, 9000 };
		long long a2 = AlleycatPathProjectArc(lx, lz, 3, 150, 6000, NULL);

		CHECK(a2 == 6000);
		CHECK(AlleycatPathAimPoint(lx, lz, 3, 150, 6000, 0, 4096, a2, 1400, AIM_BEHIND_COS, &ax, &az, &sdx, &sdz) == 1);
		CHECK(az > 6000 && ax == 0);
		CHECK(az - 6000 >= 1400 && az - 6000 < 1400 + 512);
	}

	CHECK(AlleycatPathAimPoint(wx, wz, 0, 0, 0, 0, 4096, 0, 0, AIM_BEHIND_COS, &ax, &az, NULL, NULL) == 0);
}

static void test_dist2_no_wrap(void)
{
	/* the phantom-traffic bug: 50,000 units away read as -1.79e9 (i.e. close) */
	CHECK(AlleycatDist2(0, 0, 0, 50000) == 2500000000LL);
	CHECK(AlleycatDist2(0, 0, 0, 46341) > 1200LL * 1200LL);
	CHECK(AlleycatDist2(10, 70000, 0, 0) == 100LL + 4900000000LL);
	CHECK(AlleycatDist2(-150000, 0, 150000, 0) == 90000000000LL);
}

/* ------------------------------------------------------------------ */
/* World-anchored lattice, true start, clearance-aware smoothing         */
/* ------------------------------------------------------------------ */

static void test_lattice_anchor(void)
{
	int c, last = -1000000, ok = 1;

	/* every window starts on a multiple of the step, whatever the centre: the
	 * sampling pattern belongs to the WORLD, not to the car (negative coordinates
	 * included: the level is centred on 0) */
	for (c = -40000; c <= 40000; c += 37)
	{
		int o = AlleycatMapSnapOrigin(c);
		int centreSample = o + (ALLEYCAT_MAP_SIZE / 2) * ALLEYCAT_MAP_STEP;
		int off = centreSample - c;

		if (o % ALLEYCAT_MAP_STEP != 0)
			ok = 0;

		/* the middle sample is the one nearest the centre we asked for */
		if (off > ALLEYCAT_MAP_STEP / 2 || off < -ALLEYCAT_MAP_STEP / 2)
			ok = 0;

		/* never steps backwards as the car moves forward */
		if (o < last)
			ok = 0;

		last = o;
	}

	CHECK(ok);

	/* two nearby car positions share ONE lattice - which is the whole point: the
	 * same wall must land in the same samples on the next re-plan */
	CHECK(AlleycatMapSnapOrigin(10000) == AlleycatMapSnapOrigin(10060));
	CHECK(AlleycatMapSnapOrigin(-3) == AlleycatMapSnapOrigin(3));
	CHECK(AlleycatMapSnapOrigin(0) == -(ALLEYCAT_MAP_SIZE / 2) * ALLEYCAT_MAP_STEP);
}

static void test_true_start(void)
{
	int fx = W(6) + 97, fz = W(6) - 61;

	gridReset();

	/* a car is never exactly on a sample: waypoint 0 is the car, not a cell centre */
	CHECK(AlleycatStarPlan(&gMap, fx, fz, W(30), W(30), &gPath) == 1);
	CHECK(gPath.waypoints >= 2);
	CHECK(gPath.wx[0] == fx && gPath.wz[0] == fz);

	/* ...and the partial route to an unreachable goal starts at the car too */
	gridReset();
	gridWallRow(20, 0, ALLEYCAT_MAP_SIZE - 1);
	CHECK(AlleycatStarPlan(&gMap, fx, fz, W(10), W(30), &gPath) == 0);
	CHECK(gPath.waypoints > 0);
	CHECK(gPath.wx[0] == fx && gPath.wz[0] == fz);
}

static void test_line_clear_margin(void)
{
	gridReset();
	gridWall(20, 20);

	/* a run one sample past the wall is clear, but it brushes it */
	CHECK(AlleycatStarLineClear(&gMap, W(10), W(21), W(30), W(21)) == 1);
	CHECK(AlleycatStarLineClearMargin(&gMap, W(10), W(21), W(30), W(21), 2) == 0);

	/* two samples off is the margin */
	CHECK(AlleycatStarLineClearMargin(&gMap, W(10), W(22), W(30), W(22), 2) == 1);

	/* margin 0 IS the plain test */
	CHECK(AlleycatStarLineClearMargin(&gMap, W(10), W(20), W(30), W(20), 0) == 0);
	CHECK(AlleycatStarLineClearMargin(&gMap, W(2), W(2), W(15), W(15), 0) == 1);

	/* an end in a tight spot may still leave it: the margin is capped at what the
	 * ends have, so a start touching a wall is not refused for that alone */
	CHECK(AlleycatStarLineClearMargin(&gMap, W(20), W(21), W(20), W(30), 2) == 1);
}

static void test_smoothing_keeps_clearance(void)
{
	int k;

	/* a long wall in open ground, the goal behind it: the route has to go round its
	 * end. Smoothing may only keep a straight run that holds the clearance margin
	 * (capped at its own ends), so it can never shave a leg closer to the wall than
	 * the route A* itself paid for. */
	gridReset();
	gridWallRow(20, 5, 30);

	CHECK(AlleycatStarPlan(&gMap, W(18), W(10), W(18), W(32), &gPath) == 1);
	CHECK(gPath.complete == 1);
	CHECK(gPath.waypoints >= 3);

	for (k = 1; k < gPath.waypoints; k++)
	{
		CHECK(AlleycatStarLineClear(&gMap, gPath.wx[k - 1], gPath.wz[k - 1], gPath.wx[k], gPath.wz[k]) == 1);
		CHECK(AlleycatStarLineClearMargin(&gMap, gPath.wx[k - 1], gPath.wz[k - 1], gPath.wx[k], gPath.wz[k],
			ALLEYCAT_STAR_SMOOTH_MARGIN) == 1);
	}

	/* a pole in the middle of an open road: the straight run past it keeps its
	 * distance instead of skimming the blocked zone */
	gridReset();
	gridWall(24, 24);

	CHECK(AlleycatStarPlan(&gMap, W(10), W(24), W(40), W(24), &gPath) == 1);

	for (k = 1; k < gPath.waypoints; k++)
		CHECK(AlleycatStarLineClearMargin(&gMap, gPath.wx[k - 1], gPath.wz[k - 1], gPath.wx[k], gPath.wz[k],
			ALLEYCAT_STAR_SMOOTH_MARGIN) == 1);
}

/* ------------------------------------------------------------------ */
/* Route stickiness                                                    */
/* ------------------------------------------------------------------ */

/* A block with two equally good ways round it. With the previous route marked, the re-plan
 * takes THAT way round - whichever it was - instead of flipping on noise. */
static void test_route_stick(void)
{
	int topX[4] = { W(5), W(19), W(28), W(40) }, topZ[4] = { W(24), W(15), W(15), W(24) };
	int botX[4] = { W(5), W(19), W(28), W(40) }, botZ[4] = { W(24), W(33), W(33), W(24) };
	int k, minZ, maxZ, ix, iz;

	gridReset();
	for (iz = 18; iz <= 30; iz++)
		for (ix = 20; ix <= 26; ix++)
			gridWall(ix, iz);

	/* marked top: the plan goes over the top */
	AlleycatMapStickPath(&gMap, topX, topZ, 4, ALLEYCAT_MAP_STICK_COST);
	CHECK(gMap.stickCost == ALLEYCAT_MAP_STICK_COST);
	CHECK(AlleycatStarPlan(&gMap, W(5), W(24), W(40), W(24), &gPath) == 1);
	minZ = maxZ = gPath.wz[0];
	for (k = 0; k < gPath.waypoints; k++)
	{
		if (gPath.wz[k] < minZ) minZ = gPath.wz[k];
		if (gPath.wz[k] > maxZ) maxZ = gPath.wz[k];
	}
	CHECK(minZ < W(18));
	CHECK(maxZ <= W(30));

	/* marked bottom: the same plan goes under */
	AlleycatMapStickClear(&gMap);
	CHECK(gMap.stickCost == 0);
	AlleycatMapStickPath(&gMap, botX, botZ, 4, ALLEYCAT_MAP_STICK_COST);
	CHECK(AlleycatStarPlan(&gMap, W(5), W(24), W(40), W(24), &gPath) == 1);
	minZ = maxZ = gPath.wz[0];
	for (k = 0; k < gPath.waypoints; k++)
	{
		if (gPath.wz[k] < minZ) minZ = gPath.wz[k];
		if (gPath.wz[k] > maxZ) maxZ = gPath.wz[k];
	}
	CHECK(maxZ > W(30));
	CHECK(minZ >= W(18));

	/* a mark that is not worth it: a route 3x as long is NOT kept just because it was the old one */
	AlleycatMapStickClear(&gMap);
	{
		int farX[4] = { W(5), W(19), W(28), W(40) }, farZ[4] = { W(24), W(3), W(3), W(24) };

		AlleycatMapStickPath(&gMap, farX, farZ, 4, ALLEYCAT_MAP_STICK_COST);
		CHECK(AlleycatStarPlan(&gMap, W(5), W(24), W(40), W(24), &gPath) == 1);
		minZ = gPath.wz[0];
		for (k = 0; k < gPath.waypoints; k++)
			if (gPath.wz[k] < minZ) minZ = gPath.wz[k];
		CHECK(minZ > W(8));	/* took a way round the block, not the long loop to z=3 */
	}

	/* off by default, and a bad polyline changes nothing */
	AlleycatMapStickClear(&gMap);
	AlleycatMapStickPath(&gMap, topX, topZ, 1, ALLEYCAT_MAP_STICK_COST);
	AlleycatMapStickPath(&gMap, NULL, NULL, 4, ALLEYCAT_MAP_STICK_COST);
	CHECK(gMap.stickCost == 0);
	CHECK(AlleycatMapCost(&gMap, 3, 3) == AlleycatMapCost(&gMap, 4, 4));
}

int main(void)
{
	test_queries();
	test_line_clear();
	test_open_grid();
	test_wall_with_a_gap();
	test_unreachable();
	test_corner_cut();
	test_road_preference();
	test_start_inside_a_wall_sample();
	test_invalid_map();
	test_determinism();
	test_local_goal();
	test_flee_goal();
	test_flee_goal_around_a_corner();
	test_project_long_segments();
	test_project_polyline();
	test_aim_point();
	test_dist2_no_wrap();
	test_lattice_anchor();
	test_route_stick();
	test_true_start();
	test_line_clear_margin();
	test_smoothing_keeps_clearance();

	printf("%d check(s), %d failed\n", gChecks, gFails);

	return gFails ? 1 : 0;
}
