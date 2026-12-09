/*
 * alleycat_road.c -- enumerate the engine's road tables into a routing-ready
 * node/edge/CSR graph. See alleycat_road.h.
 *
 * Reads the three engine globals (dr2roads.h):
 *
 *   Driver2StraightsPtr[NumDriver2Straights]   Midx/Midz (on-road centre), length, angle, ConnectIdx[4]
 *   Driver2CurvesPtr[NumDriver2Curves]         Midx/Midz (CIRCLE CENTRE), start/end, inside, ConnectIdx[4]
 *   Driver2JunctionsPtr[NumDriver2Junctions]   ExitIdx[4] (placed from connected road endpoints)
 *
 * Engine connection convention (civ_ai.c GetNextRoadInfo / CreateRoadSegment):
 *   ConnectIdx[0..1] attach at End B (+length/2 on straights, `end` angle on curves)
 *   ConnectIdx[2..3] attach at End A (-length/2 on straights, `start` angle on curves)
 */

#include <string.h>

#include "jericho.h"
#include "driver2.h"
#include "dr2roads.h"
#include "dr2math.h"	/* RSIN, RCOS, FIXEDH */

#include "alleycat_road.h"

static int       sAccN[ALLEYCAT_ROAD_MAX_NODES];
static long long sAccX[ALLEYCAT_ROAD_MAX_NODES];
static long long sAccZ[ALLEYCAT_ROAD_MAX_NODES];

static int AlleycatRoadHeight(int x, int z)
{
	VECTOR v;

	v.vx = x;
	v.vy = 0;
	v.vz = z;

	return MapHeight(&v);
}

/* Scan a straight or curve's packed lane bytes using the civ AI bit layout to
 * record whether AI traffic uses this road and which way(s) along A->B it flows. */
static void AlleycatRoadReadLaneBits(unsigned char numLanesByte, unsigned char laneDirsByte,
	unsigned char aiLanesByte, unsigned char* outDirMask, unsigned char* outHasAi)
{
	int lanePairs = (int)(numLanesByte & 15);
	int widthLanes = lanePairs * 2;
	int leftPark = (numLanesByte & 0x40) != 0;
	int rightPark = (numLanesByte & 0x80) != 0;
	int lane;
	unsigned char mask = 0;
	unsigned char hasAi = 0;

	for (lane = 0; lane < widthLanes; lane++)
	{
		int isAi = (aiLanesByte >> (lane / 2)) & 1;
		int isPark = (leftPark && lane == 0) || (rightPark && lane == widthLanes - 1);
		int dirBit;

		if (!isAi || isPark)
			continue;

		hasAi = 1;
		dirBit = (laneDirsByte == 0xFF && numLanesByte == 1)
			? (lane & 1)
			: ((laneDirsByte >> (lane / 2)) & 1);

		/* civ_ai.c: dirBit == 0 travels 0 -> segmentEnd (End A -> End B);
		 * dirBit != 0 travels segmentEnd -> 0 (End B -> End A). */
		if (dirBit == 0)
			mask |= ALLEYCAT_ROAD_DIR_AB;
		else
			mask |= ALLEYCAT_ROAD_DIR_BA;
	}

	/* A surface with no AI lanes (alley, closed bridge, service strip) is kept
	 * bidirectional with hasAiLanes = 0 so the router penalises it gently
	 * without falsely treating it as a one-way ramp. */
	if (mask == 0)
		mask = ALLEYCAT_ROAD_DIR_BOTH;

	*outDirMask = mask;
	*outHasAi = hasAi;
}

/* Accumulate the endpoint of road node `roadNode` that meets junction `jnSurf`
 * through ConnectIdx[slot] (slots 0..1 = End B, slots 2..3 = End A). */
static void AlleycatRoadAccumJunctionEnd(const ALLEYCAT_ROAD_GRAPH* g, int roadNode, int slot, int connSurf)
{
	int jnNode;
	const ALLEYCAT_ROAD_NODE* rn;

	if (roadNode < 0 || !IS_JUNCTION_SURFACE(connSurf))
		return;

	jnNode = AlleycatRoadNodeForSurf(g, connSurf);
	if (jnNode < 0)
		return;

	rn = &g->nodes[roadNode];

	if (slot < 2)
	{
		sAccX[jnNode] += rn->bx;
		sAccZ[jnNode] += rn->bz;
	}
	else
	{
		sAccX[jnNode] += rn->ax;
		sAccZ[jnNode] += rn->az;
	}

	sAccN[jnNode]++;
}

int AlleycatRoadBuild(ALLEYCAT_ROAD_GRAPH* g)
{
	int i, j;

	if (g == NULL)
		return 0;

	AlleycatRoadInit(g);

	/* No level: the tables are empty until the level lumps load. */
	if ((NumDriver2Straights <= 0 && NumDriver2Curves <= 0 && NumDriver2Junctions <= 0) ||
	    (Driver2StraightsPtr == NULL && Driver2CurvesPtr == NULL && Driver2JunctionsPtr == NULL))
		return 0;

	g->straights = NumDriver2Straights;
	g->curves = NumDriver2Curves;
	g->junctions = NumDriver2Junctions;

	/* 1) straights: (Midx, Midz) is the true centre; endpoints sit +-length/2 along `angle` */
	if (Driver2StraightsPtr != NULL)
	{
		for (i = 0; i < NumDriver2Straights; i++)
		{
			DRIVER2_STRAIGHT* s = &Driver2StraightsPtr[i];
			ALLEYCAT_ROAD_NODE n;
			int angle = s->angle & 0xfff;
			int len = (int)s->length;
			int half = len / 2;
			int dx = FIXEDH(half * RSIN(angle));
			int dz = FIXEDH(half * RCOS(angle));

			memset(&n, 0, sizeof(n));
			n.surfId = i;
			n.kind = ALLEYCAT_ROAD_STRAIGHT;
			n.x = s->Midx;
			n.z = s->Midz;
			n.y = AlleycatRoadHeight(n.x, n.z);
			n.ax = s->Midx - dx;
			n.az = s->Midz - dz;
			n.bx = s->Midx + dx;
			n.bz = s->Midz + dz;
			n.length = len;
			n.angle = angle;
			n.numLanes = (int)ROAD_LANES_COUNT(s);
			n.speedLimit = (int)ROAD_SPEED_LIMIT(s);
			AlleycatRoadReadLaneBits((unsigned char)s->NumLanes, (unsigned char)s->LaneDirs,
				(unsigned char)s->AILanes, &n.dirMask, &n.hasAiLanes);

			AlleycatRoadAddNode(g, &n);
		}
	}

	/* 2) curves: (Midx, Midz) is the circle's CENTRE OF CURVATURE, not on the road.
	 * Place the node on the true arc midpoint at the road's centreline radius, and
	 * endpoints A/B at `start` and `end`. */
	if (Driver2CurvesPtr != NULL)
	{
		for (i = 0; i < NumDriver2Curves; i++)
		{
			DRIVER2_CURVE* c = &Driver2CurvesPtr[i];
			ALLEYCAT_ROAD_NODE n;
			int lanes = (int)ROAD_LANES_COUNT(c);
			int inside = (c->inside > 0) ? (int)c->inside : 0;
			int radius = inside * 1024 + lanes * 512;
			int startA = c->start & 0xfff;
			int endA = c->end & 0xfff;
			int spanA = (endA - startA) & 0xfff;
			int midA = (startA + spanA / 2) & 0xfff;

			memset(&n, 0, sizeof(n));
			n.surfId = 0x4000 | i;
			n.kind = ALLEYCAT_ROAD_CURVE;
			n.centerX = c->Midx;
			n.centerZ = c->Midz;
			n.radius = radius;
			n.startAngle = startA;
			n.endAngle = endA;
			n.x = c->Midx + FIXEDH(radius * RSIN(midA));
			n.z = c->Midz + FIXEDH(radius * RCOS(midA));
			n.y = AlleycatRoadHeight(n.x, n.z);
			n.ax = c->Midx + FIXEDH(radius * RSIN(startA));
			n.az = c->Midz + FIXEDH(radius * RCOS(startA));
			n.bx = c->Midx + FIXEDH(radius * RSIN(endA));
			n.bz = c->Midz + FIXEDH(radius * RCOS(endA));
			n.length = (int)(((long long)spanA * (long long)radius * 6283LL) / (4096LL * 1000LL));
			n.angle = (midA + 1024) & 0xfff;	/* tangent along start -> end at midA */
			n.numLanes = lanes;
			n.speedLimit = (int)ROAD_SPEED_LIMIT(c);
			AlleycatRoadReadLaneBits((unsigned char)c->NumLanes, (unsigned char)c->LaneDirs,
				(unsigned char)c->AILanes, &n.dirMask, &n.hasAiLanes);

			AlleycatRoadAddNode(g, &n);
		}
	}

	/* 3) junctions: average the exact road ENDPOINTS entering each intersection */
	if (Driver2JunctionsPtr != NULL)
	{
		for (i = 0; i < NumDriver2Junctions; i++)
		{
			ALLEYCAT_ROAD_NODE n;

			memset(&n, 0, sizeof(n));
			n.surfId = 0x2000 | i;
			n.kind = ALLEYCAT_ROAD_JUNCTION;
			n.dirMask = ALLEYCAT_ROAD_DIR_BOTH;
			n.hasAiLanes = 1;

			AlleycatRoadAddNode(g, &n);
		}

		memset(sAccN, 0, sizeof(sAccN));
		memset(sAccX, 0, sizeof(sAccX));
		memset(sAccZ, 0, sizeof(sAccZ));

		if (Driver2StraightsPtr != NULL)
		{
			for (i = 0; i < NumDriver2Straights; i++)
			{
				DRIVER2_STRAIGHT* s = &Driver2StraightsPtr[i];
				int rn = AlleycatRoadNodeForSurf(g, i);

				for (j = 0; j < 4; j++)
					AlleycatRoadAccumJunctionEnd(g, rn, j, s->ConnectIdx[j]);
			}
		}

		if (Driver2CurvesPtr != NULL)
		{
			for (i = 0; i < NumDriver2Curves; i++)
			{
				DRIVER2_CURVE* c = &Driver2CurvesPtr[i];
				int rn = AlleycatRoadNodeForSurf(g, 0x4000 | i);

				for (j = 0; j < 4; j++)
					AlleycatRoadAccumJunctionEnd(g, rn, j, c->ConnectIdx[j]);
			}
		}

		/* Fallback for any junction referenced only via its own ExitIdx[] */
		for (i = 0; i < NumDriver2Junctions; i++)
		{
			int jnNode = AlleycatRoadNodeForSurf(g, 0x2000 | i);

			if (jnNode < 0 || sAccN[jnNode] > 0)
				continue;

			for (j = 0; j < 4; j++)
			{
				int en = AlleycatRoadNodeForSurf(g, Driver2JunctionsPtr[i].ExitIdx[j]);

				if (en >= 0 && g->nodes[en].kind != ALLEYCAT_ROAD_JUNCTION)
				{
					sAccX[jnNode] += g->nodes[en].x;
					sAccZ[jnNode] += g->nodes[en].z;
					sAccN[jnNode]++;
				}
			}
		}

		for (i = 0; i < g->nodeCount; i++)
		{
			ALLEYCAT_ROAD_NODE* jn = &g->nodes[i];

			if (jn->kind != ALLEYCAT_ROAD_JUNCTION || sAccN[i] <= 0)
				continue;

			jn->x = (int)(sAccX[i] / sAccN[i]);
			jn->z = (int)(sAccZ[i] / sAccN[i]);
			jn->y = AlleycatRoadHeight(jn->x, jn->z);
			jn->ax = jn->bx = jn->x;
			jn->az = jn->bz = jn->z;
		}
	}

	/* 4) edges: every surface's connects, and every junction's exits (O(1) dedup) */
	if (Driver2StraightsPtr != NULL)
	{
		for (i = 0; i < NumDriver2Straights; i++)
		{
			DRIVER2_STRAIGHT* s = &Driver2StraightsPtr[i];
			int a = AlleycatRoadNodeForSurf(g, i);

			for (j = 0; j < 4; j++)
				AlleycatRoadAddEdge(g, a, AlleycatRoadNodeForSurf(g, s->ConnectIdx[j]));
		}
	}

	if (Driver2CurvesPtr != NULL)
	{
		for (i = 0; i < NumDriver2Curves; i++)
		{
			DRIVER2_CURVE* c = &Driver2CurvesPtr[i];
			int a = AlleycatRoadNodeForSurf(g, 0x4000 | i);

			for (j = 0; j < 4; j++)
				AlleycatRoadAddEdge(g, a, AlleycatRoadNodeForSurf(g, c->ConnectIdx[j]));
		}
	}

	if (Driver2JunctionsPtr != NULL)
	{
		for (i = 0; i < NumDriver2Junctions; i++)
		{
			DRIVER2_JUNCTION* jn = &Driver2JunctionsPtr[i];
			int a = AlleycatRoadNodeForSurf(g, 0x2000 | i);

			for (j = 0; j < 4; j++)
				AlleycatRoadAddEdge(g, a, AlleycatRoadNodeForSurf(g, jn->ExitIdx[j]));
		}
	}

	return AlleycatRoadFinalize(g);
}
