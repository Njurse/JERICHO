/* Host-side tests for Alleycat's MACRO ROUTER (MODS/Alleycat/nav/alleycat_route.c):
 * O(1) surface indexing, CSR adjacency, segment/arc road snapping, binary-heap A*
 * city routing (bridges, turn/U-turn/one-way/dead-end/threat costs, edge blacklists),
 * topological flee, forward wander, and macro-to-micro horizon extraction.
 *
 * Pure engine-free test, built as both C99 and C++ by run_tests.sh:
 *
 *   gcc -std=c99 -Wall -Wextra -I JERICHO/MODS/Alleycat -o /tmp/test_alleycat_route \
 *       src_rebuild/Game/C/JERICHO/test/test_alleycat_route.c \
 *       JERICHO/MODS/Alleycat/nav/alleycat_route.c -lm && /tmp/test_alleycat_route
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../../../../../JERICHO/MODS/Alleycat/nav/alleycat_road.h"
#include "../../../../../JERICHO/MODS/Alleycat/nav/alleycat_route.h"

static int gFails, gChecks;

#define CHECK(cond) do { gChecks++; if (!(cond)) { gFails++; \
	printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

/* Static BSS so the ~500 KB graph never touches the call stack */
static ALLEYCAT_ROAD_GRAPH gGraph;
static ALLEYCAT_ROUTE      gRoute;

static int addStraight(int surfIdx, int ax, int az, int bx, int bz,
	int lanes, int speedLimit, unsigned char dirMask, unsigned char hasAi)
{
	ALLEYCAT_ROAD_NODE n;
	double dx = (double)bx - (double)ax;
	double dz = (double)bz - (double)az;

	memset(&n, 0, sizeof(n));
	n.surfId = surfIdx;
	n.kind = ALLEYCAT_ROAD_STRAIGHT;
	n.x = (ax + bx) / 2;
	n.z = (az + bz) / 2;
	n.ax = ax;
	n.az = az;
	n.bx = bx;
	n.bz = bz;
	n.length = (int)(sqrt(dx * dx + dz * dz) + 0.5);
	n.numLanes = lanes;
	n.speedLimit = speedLimit;
	n.dirMask = dirMask;
	n.hasAiLanes = hasAi;

	return AlleycatRoadAddNode(&gGraph, &n);
}

static int addJunction(int jnIdx, int x, int z)
{
	return AlleycatRoadAddSimpleNode(&gGraph, 0x2000 | jnIdx, ALLEYCAT_ROAD_JUNCTION, x, 0, z, 0, 0);
}

/* ------------------------------------------------------------------ */
/* 1. O(1) surface lookup, edge dedup and CSR adjacency                */
/* ------------------------------------------------------------------ */

static void test_graph_index(void)
{
	int s0, s1, c0, j0;

	AlleycatRoadInit(&gGraph);
	CHECK(gGraph.valid == 0);

	s0 = addStraight(7, 0, 0, 0, 4000, 2, 1, ALLEYCAT_ROAD_DIR_BOTH, 1);
	s1 = addStraight(42, 0, 4000, 4000, 4000, 2, 1, ALLEYCAT_ROAD_DIR_BOTH, 1);
	c0 = AlleycatRoadAddSimpleNode(&gGraph, 0x4000 | 19, ALLEYCAT_ROAD_CURVE, 6000, 0, 6000, 2, 2);
	j0 = addJunction(3, 0, 4000);

	CHECK(AlleycatRoadNodeForSurf(&gGraph, 7) == s0);
	CHECK(AlleycatRoadNodeForSurf(&gGraph, 42) == s1);
	CHECK(AlleycatRoadNodeForSurf(&gGraph, 0x4000 | 19) == c0);
	CHECK(AlleycatRoadNodeForSurf(&gGraph, 0x2000 | 3) == j0);
	CHECK(AlleycatRoadNodeForSurf(&gGraph, 999) == -1);
	CHECK(AlleycatRoadNodeForSurf(&gGraph, -1) == -1);

	/* Duplicate and reversed edges collapse to one undirected edge */
	AlleycatRoadAddEdge(&gGraph, s0, j0);
	AlleycatRoadAddEdge(&gGraph, j0, s0);
	AlleycatRoadAddEdge(&gGraph, s0, j0);
	AlleycatRoadAddEdge(&gGraph, j0, s1);
	AlleycatRoadAddEdge(&gGraph, s1, c0);
	AlleycatRoadAddEdge(&gGraph, s0, s0);	/* self-loop ignored */

	CHECK(AlleycatRoadFinalize(&gGraph) == 1);
	CHECK(gGraph.valid == 1);
	CHECK(gGraph.edgeCount == 3);
	CHECK(gGraph.adjCount == 6);
	CHECK(gGraph.nodes[s0].degree == 1);
	CHECK(gGraph.nodes[j0].degree == 2);
	CHECK(gGraph.nodes[s1].degree == 2);
	CHECK(gGraph.nodes[c0].degree == 1);
}

/* ------------------------------------------------------------------ */
/* 2. Segment, curve-arc and heading-aware road snapping               */
/* ------------------------------------------------------------------ */

static void test_snap(void)
{
	int mainRd, sideRd, crossRd, curveNode, picked = -1;
	ALLEYCAT_ROAD_NODE cn;

	AlleycatRoadInit(&gGraph);

	/* Long north-south main street (0,0)->(0,20000); midpoint is at (0,10000).
	 * Short side street sits at (2200, 1500)->(4200, 1500); midpoint at (3200, 1500).
	 * A point at (150, 1500) is 8,500 units from mainRd's midpoint vs 3,050 from
	 * sideRd's midpoint, yet sits right on mainRd's pavement! */
	mainRd = addStraight(0, 0, 0, 0, 20000, 2, 2, ALLEYCAT_ROAD_DIR_BOTH, 1);
	sideRd = addStraight(1, 2200, 1500, 4200, 1500, 1, 0, ALLEYCAT_ROAD_DIR_BOTH, 1);
	crossRd = addStraight(2, -5000, 10000, 5000, 10000, 2, 2, ALLEYCAT_ROAD_DIR_BOTH, 1);

	/* Quarter-circle curve (start=0 -> end=1024, radius=10000 around centre (-20000, 0)) */
	memset(&cn, 0, sizeof(cn));
	cn.surfId = 0x4000 | 0;
	cn.kind = ALLEYCAT_ROAD_CURVE;
	cn.centerX = -20000;
	cn.centerZ = 0;
	cn.radius = 10000;
	cn.startAngle = 0;
	cn.endAngle = 1024;
	cn.x = -20000 + 7071;
	cn.z = 7071;
	cn.ax = -20000;
	cn.az = 10000;
	cn.bx = -10000;
	cn.bz = 0;
	cn.length = 15708;
	cn.numLanes = 2;
	cn.speedLimit = 2;
	cn.dirMask = ALLEYCAT_ROAD_DIR_BOTH;
	cn.hasAiLanes = 1;
	curveNode = AlleycatRoadAddNode(&gGraph, &cn);

	AlleycatRoadFinalize(&gGraph);
	(void)sideRd;

	CHECK(AlleycatRouteSnap(&gGraph, 150, 1500, 0, &picked) == 1);
	CHECK(picked == mainRd);

	/* Curve centre (-20000, 0) is 10,000 units off the pavement: maxDist 2000 rejects it */
	CHECK(AlleycatRouteSnap(&gGraph, -20000, 0, 2000, &picked) == 0);
	/* Point on the curve arc (-20000 + 7071, 7071) snaps directly to curveNode */
	CHECK(AlleycatRouteSnap(&gGraph, -12929, 7071, 1000, &picked) == 1);
	CHECK(picked == curveNode);

	/* At the (0, 10000) intersection, heading north (0) picks mainRd; heading east (1024) picks crossRd */
	CHECK(AlleycatRouteSnapEx(&gGraph, 0, 10000, 0, 0, &picked) == 1);
	CHECK(picked == mainRd);
	CHECK(AlleycatRouteSnapEx(&gGraph, 0, 10000, 1024, 0, &picked) == 1);
	CHECK(picked == crossRd);
}

/* ------------------------------------------------------------------ */
/* 3. City-wide routing across a river bridge + horizon advancement     */
/* ------------------------------------------------------------------ */

static void test_river_bridge_and_horizon(void)
{
	/* West island (x = 0) and East island (x = 20000) separated by a river.
	 * Direct dead-end pier at (5000, 0) tempting a straight-line clamp;
	 * North bridge at z = 30000 and South bridge at z = -35000. */
	int wSouth, wStart, wMid, wNorth, pierDeadEnd;
	int nBridge, sBridge;
	int eNorth, eMid, eGoal, eSouth;
	int jWS, jW0, jWM, jWN, jEN, jEM, jE0, jES;
	int northBridgeEdge = -1, i;
	ALLEYCAT_ROUTE_BLACKLIST bl;
	ALLEYCAT_ROUTE_OPTS opts;

	AlleycatRoadInit(&gGraph);

	jWS = addJunction(0, 0, -35000);
	jW0 = addJunction(1, 0, 0);
	jWM = addJunction(2, 0, 15000);
	jWN = addJunction(3, 0, 30000);

	jEN = addJunction(4, 20000, 30000);
	jEM = addJunction(5, 20000, 15000);
	jE0 = addJunction(6, 20000, 0);
	jES = addJunction(7, 20000, -35000);

	wSouth = addStraight(0, 0, -35000, 0, 0, 2, 2, ALLEYCAT_ROAD_DIR_BOTH, 1);
	wStart = addStraight(1, 0, 0, 0, 15000, 2, 2, ALLEYCAT_ROAD_DIR_BOTH, 1);
	wMid   = addStraight(2, 0, 15000, 0, 30000, 2, 2, ALLEYCAT_ROAD_DIR_BOTH, 1);
	wNorth = jWN;
	pierDeadEnd = addStraight(3, 0, 0, 8000, 0, 1, 0, ALLEYCAT_ROAD_DIR_BOTH, 1);

	nBridge = addStraight(4, 0, 30000, 20000, 30000, 2, 2, ALLEYCAT_ROAD_DIR_BOTH, 1);
	sBridge = addStraight(5, 0, -35000, 20000, -35000, 2, 2, ALLEYCAT_ROAD_DIR_BOTH, 1);

	eNorth = addStraight(6, 20000, 30000, 20000, 15000, 2, 2, ALLEYCAT_ROAD_DIR_BOTH, 1);
	eMid   = addStraight(7, 20000, 15000, 20000, 0, 2, 2, ALLEYCAT_ROAD_DIR_BOTH, 1);
	eGoal  = jE0;
	eSouth = addStraight(8, 20000, 0, 20000, -35000, 2, 2, ALLEYCAT_ROAD_DIR_BOTH, 1);
	(void)wNorth;

	AlleycatRoadAddEdge(&gGraph, jWS, wSouth);
	AlleycatRoadAddEdge(&gGraph, wSouth, jW0);
	AlleycatRoadAddEdge(&gGraph, jW0, pierDeadEnd);
	AlleycatRoadAddEdge(&gGraph, jW0, wStart);
	AlleycatRoadAddEdge(&gGraph, wStart, jWM);
	AlleycatRoadAddEdge(&gGraph, jWM, wMid);
	AlleycatRoadAddEdge(&gGraph, wMid, jWN);
	AlleycatRoadAddEdge(&gGraph, jWN, nBridge);
	AlleycatRoadAddEdge(&gGraph, nBridge, jEN);
	AlleycatRoadAddEdge(&gGraph, jEN, eNorth);
	AlleycatRoadAddEdge(&gGraph, eNorth, jEM);
	AlleycatRoadAddEdge(&gGraph, jEM, eMid);
	AlleycatRoadAddEdge(&gGraph, eMid, eGoal);
	AlleycatRoadAddEdge(&gGraph, eGoal, eSouth);
	AlleycatRoadAddEdge(&gGraph, eSouth, jES);
	AlleycatRoadAddEdge(&gGraph, jWS, sBridge);
	AlleycatRoadAddEdge(&gGraph, sBridge, jES);

	AlleycatRoadFinalize(&gGraph);

	/* Plan from jW0 (0,0) across the river to eGoal (20000,0): must take the shorter North bridge */
	CHECK(AlleycatRoutePlan(&gGraph, jW0, eGoal, NULL, &gRoute) == 1);
	CHECK(gRoute.complete == 1);
	CHECK(gRoute.nodes[0] == jW0);
	CHECK(gRoute.nodes[gRoute.count - 1] == eGoal);

	{
		int usedNorth = 0, usedPier = 0;

		for (i = 0; i < gRoute.count; i++)
		{
			if (gRoute.nodes[i] == nBridge)
			{
				usedNorth = 1;
				if (i > 0)
					northBridgeEdge = gRoute.edges[i - 1];
			}
			if (gRoute.nodes[i] == pierDeadEnd)
				usedPier = 1;
		}
		CHECK(usedNorth == 1);
		CHECK(usedPier == 0);
		CHECK(northBridgeEdge >= 0);
	}

	/* Walk the horizon step-by-step along the route: cursor must never decrease,
	 * every horizon point must sit within maxRadius (4600), and remaining distance drops */
	{
		int carX = 0, carZ = 0, lastCursor = 0, prevRem = AlleycatRouteRemainingDist(&gRoute, 0, 0);
		int step;

		CHECK(prevRem > 60000);

		for (step = 0; step < 40; step++)
		{
			int hx = 0, hz = 0, s0 = -1, s1 = -1;
			long long dx, dz, d2;

			CHECK(AlleycatRouteHorizon(&gRoute, carX, carZ, 4600, &hx, &hz, &s0, &s1) == 1);
			CHECK(gRoute.cursor >= lastCursor);
			CHECK(s0 == gRoute.cursor && s1 >= s0);
			lastCursor = gRoute.cursor;

			dx = (long long)hx - carX;
			dz = (long long)hz - carZ;
			d2 = dx * dx + dz * dz;
			CHECK(d2 <= 4605LL * 4605LL);

			/* Drive 3,000 units toward the horizon target */
			if (d2 <= 3000LL * 3000LL)
			{
				carX = hx;
				carZ = hz;
			}
			else
			{
				double d = sqrt((double)d2);
				carX += (int)((double)dx * 3000.0 / d);
				carZ += (int)((double)dz * 3000.0 / d);
			}
		}

		CHECK(carX == 20000 && carZ == 0);
		CHECK(AlleycatRouteRemainingDist(&gRoute, carX, carZ) == 0);
	}

	/* Blacklist the north bridge until tick 500: at tick 100 it reroutes via sBridge;
	 * at tick 600 (expired) it uses nBridge again! */
	AlleycatRouteBlacklistClear(&bl);
	AlleycatRouteBlacklistAdd(&bl, northBridgeEdge, 500);

	AlleycatRouteDefaultOpts(&opts);
	opts.blacklist = &bl;
	opts.nowTick = 100;

	CHECK(AlleycatRoutePlan(&gGraph, jW0, eGoal, &opts, &gRoute) == 1);
	{
		int usedSouth = 0;
		for (i = 0; i < gRoute.count; i++)
			if (gRoute.nodes[i] == sBridge)
				usedSouth = 1;
		CHECK(usedSouth == 1);
	}

	opts.nowTick = 600;
	CHECK(AlleycatRoutePlan(&gGraph, jW0, eGoal, &opts, &gRoute) == 1);
	{
		int usedNorth = 0;
		for (i = 0; i < gRoute.count; i++)
			if (gRoute.nodes[i] == nBridge)
				usedNorth = 1;
		CHECK(usedNorth == 1);
	}
}

/* ------------------------------------------------------------------ */
/* 4. Speed/one-way/U-turn penalties & disconnected partial fallback    */
/* ------------------------------------------------------------------ */

static void test_penalties_and_partial(void)
{
	int jA, jB, oneWayWrong, twoWayClean, islandA, islandB, i;

	AlleycatRoadInit(&gGraph);

	jA = addJunction(0, 0, 0);
	jB = addJunction(1, 0, 10000);

	/* Direct street is strictly one-way B->A (southbound: DIR_BA along (0,0)->(0,10000)) */
	oneWayWrong = addStraight(0, 0, 0, 0, 10000, 2, 2, ALLEYCAT_ROAD_DIR_BA, 1);
	/* slightly longer parallel northbound avenue */
	twoWayClean = addStraight(1, 1500, 0, 1500, 10000, 2, 2, ALLEYCAT_ROAD_DIR_AB, 1);

	/* Disconnected island */
	islandA = addJunction(2, 50000, 50000);
	islandB = addStraight(2, 50000, 50000, 50000, 60000, 2, 1, ALLEYCAT_ROAD_DIR_BOTH, 1);

	AlleycatRoadAddEdge(&gGraph, jA, oneWayWrong);
	AlleycatRoadAddEdge(&gGraph, oneWayWrong, jB);
	AlleycatRoadAddEdge(&gGraph, jA, twoWayClean);
	AlleycatRoadAddEdge(&gGraph, twoWayClean, jB);
	AlleycatRoadAddEdge(&gGraph, islandA, islandB);
	AlleycatRoadFinalize(&gGraph);

	/* Northbound jA -> jB takes twoWayClean (with flow), avoiding wrong-way oneWayWrong */
	CHECK(AlleycatRoutePlan(&gGraph, jA, jB, NULL, &gRoute) == 1);
	{
		int tookClean = 0;
		for (i = 0; i < gRoute.count; i++)
			if (gRoute.nodes[i] == twoWayClean)
				tookClean = 1;
		CHECK(tookClean == 1);
	}

	/* Southbound jB -> jA takes oneWayWrong (which flows B->A!) */
	CHECK(AlleycatRoutePlan(&gGraph, jB, jA, NULL, &gRoute) == 1);
	{
		int tookSouth = 0;
		for (i = 0; i < gRoute.count; i++)
			if (gRoute.nodes[i] == oneWayWrong)
				tookSouth = 1;
		CHECK(tookSouth == 1);
	}

	/* Disconnected goal returns 0 with a valid partial route toward islandB */
	CHECK(AlleycatRoutePlan(&gGraph, jA, islandB, NULL, &gRoute) == 0);
	CHECK(gRoute.complete == 0);
	CHECK(gRoute.count >= 2);
	CHECK(gRoute.nodes[0] == jA);
}

/* ------------------------------------------------------------------ */
/* 5. Topological Flee & Continuous Wander                             */
/* ------------------------------------------------------------------ */

static void test_flee_and_wander(void)
{
	/* A 5x5 city grid (spacing 6,000 -> 24,000 x 24,000 world units), plus a
	 * tempting southern dead-end alley sticking out to z = -12,000. */
	int jn[5][5];
	int ix, iz, surf = 0, deadMouth, deadStub, startJn;

	AlleycatRoadInit(&gGraph);

	for (iz = 0; iz < 5; iz++)
		for (ix = 0; ix < 5; ix++)
			jn[iz][ix] = addJunction(iz * 5 + ix, ix * 6000, iz * 6000);

	for (iz = 0; iz < 5; iz++)
	{
		for (ix = 0; ix < 4; ix++)
		{
			int s = addStraight(surf++, ix * 6000, iz * 6000, (ix + 1) * 6000, iz * 6000,
				2, 2, ALLEYCAT_ROAD_DIR_BOTH, 1);
			AlleycatRoadAddEdge(&gGraph, jn[iz][ix], s);
			AlleycatRoadAddEdge(&gGraph, s, jn[iz][ix + 1]);
		}
	}

	for (ix = 0; ix < 5; ix++)
	{
		for (iz = 0; iz < 4; iz++)
		{
			int s = addStraight(surf++, ix * 6000, iz * 6000, ix * 6000, (iz + 1) * 6000,
				2, 2, ALLEYCAT_ROAD_DIR_BOTH, 1);
			AlleycatRoadAddEdge(&gGraph, jn[iz][ix], s);
			AlleycatRoadAddEdge(&gGraph, s, jn[iz + 1][ix]);
		}
	}

	/* Tempting 2-segment cul-de-sac extending south from jn[0][2] (12000, 0) */
	deadMouth = addJunction(90, 12000, -6000);
	deadStub  = addStraight(surf++, 12000, -6000, 12000, -12000, 1, 0, ALLEYCAT_ROAD_DIR_BOTH, 1);
	{
		int link = addStraight(surf++, 12000, 0, 12000, -6000, 1, 0, ALLEYCAT_ROAD_DIR_BOTH, 1);
		AlleycatRoadAddEdge(&gGraph, jn[0][2], link);
		AlleycatRoadAddEdge(&gGraph, link, deadMouth);
		AlleycatRoadAddEdge(&gGraph, deadMouth, deadStub);
	}

	AlleycatRoadFinalize(&gGraph);

	/* Start in the middle jn[2][2] (12000, 12000); police threat is north at (12000, 18000).
	 * Flee must run south/east/west away from the threat AND refuse the cul-de-sac! */
	startJn = jn[2][2];
	CHECK(AlleycatRouteFlee(&gGraph, startJn, 2048, 12000, 18000, NULL, 0, &gRoute) == 1);
	CHECK(gRoute.complete == 1);
	CHECK(gRoute.count >= 3);
	{
		int endNode = gRoute.nodes[gRoute.count - 1];
		int endX = gGraph.nodes[endNode].x;
		int endZ = gGraph.nodes[endNode].z;
		long long dStart = 0LL + (12000LL - 18000LL) * (12000LL - 18000LL);
		long long dEnd = (long long)(endX - 12000) * (endX - 12000) + (long long)(endZ - 18000) * (endZ - 18000);

		CHECK(dEnd > dStart);
		CHECK(endNode != deadStub && endNode != deadMouth);
		CHECK(gGraph.nodes[endNode].degree >= 2);
	}

	/* Wander from jn[0][0] facing north-east (512): multi-block, non-dead-end, deterministic */
	{
		ALLEYCAT_ROUTE r2;

		CHECK(AlleycatRouteWander(&gGraph, jn[0][0], 512, 0xCAFEBABEu, NULL, 0, &gRoute) == 1);
		CHECK(gRoute.complete == 1);
		CHECK(gRoute.totalDist >= 12000);
		CHECK(gGraph.nodes[gRoute.nodes[gRoute.count - 1]].degree >= 2);

		CHECK(AlleycatRouteWander(&gGraph, jn[0][0], 512, 0xCAFEBABEu, NULL, 0, &r2) == 1);
		CHECK(r2.count == gRoute.count);
		CHECK(r2.nodes[r2.count - 1] == gRoute.nodes[gRoute.count - 1]);
	}
}

int main(void)
{
	test_graph_index();
	test_snap();
	test_river_bridge_and_horizon();
	test_penalties_and_partial();
	test_flee_and_wander();

	printf("%d check(s), %d failed\n", gChecks, gFails);
	return gFails ? 1 : 0;
}
