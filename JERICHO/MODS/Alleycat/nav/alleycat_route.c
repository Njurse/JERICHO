/*
 * alleycat_route.c -- PURE city-wide road-graph indexing, snapping and A*
 * routing. See alleycat_road.h and alleycat_route.h.
 *
 * Zero engine headers, zero heap allocations, 64-bit intermediate distance
 * arithmetic (safe on Windows LLP64 where `long` is 32 bits). Linked both into
 * the game and into host-side unit tests (test_alleycat_route.c).
 */

#include <math.h>
#include <string.h>

#include "alleycat_route.h"

#define ALLEYCAT_PI	3.14159265358979323846

/* ------------------------------------------------------------------ */
/* 64-bit integer geometry helpers                                     */
/* ------------------------------------------------------------------ */

static int RouteDist(int ax, int az, int bx, int bz)
{
	double dx = (double)bx - (double)ax;
	double dz = (double)bz - (double)az;

	return (int)(sqrt(dx * dx + dz * dz) + 0.5);
}

static void RouteHeadingVec(int heading, int* outX, int* outZ)
{
	double rad = (double)(heading & 0xfff) * (2.0 * ALLEYCAT_PI / 4096.0);

	*outX = (int)(sin(rad) * 4096.0);
	*outZ = (int)(cos(rad) * 4096.0);
}

/* Cosine between (ax, az) and (bx, bz), scaled to -4096..+4096. */
static int RouteCosScaled(long long ax, long long az, long long bx, long long bz)
{
	double la = sqrt((double)ax * (double)ax + (double)az * (double)az);
	double lb = sqrt((double)bx * (double)bx + (double)bz * (double)bz);
	double dot;

	if (la <= 1e-6 || lb <= 1e-6)
		return 4096;

	dot = ((double)ax * (double)bx + (double)az * (double)bz) / (la * lb);
	if (dot > 1.0) dot = 1.0;
	if (dot < -1.0) dot = -1.0;

	return (int)(dot * 4096.0);
}

static int RoutePointSegDist(int px, int pz, int ax, int az, int bx, int bz,
	int* projX, int* projZ, int* outT, int* outLen)
{
	long long dx = (long long)bx - (long long)ax;
	long long dz = (long long)bz - (long long)az;
	long long len2 = dx * dx + dz * dz;
	int segLen = RouteDist(ax, az, bx, bz);
	int qx = ax, qz = az, tDist = 0;

	if (len2 > 0)
	{
		long long num = ((long long)px - (long long)ax) * dx + ((long long)pz - (long long)az) * dz;

		if (num <= 0)
		{
			qx = ax;
			qz = az;
			tDist = 0;
		}
		else if (num >= len2)
		{
			qx = bx;
			qz = bz;
			tDist = segLen;
		}
		else
		{
			double frac = (double)num / (double)len2;
			qx = ax + (int)((double)dx * frac + (dx >= 0 ? 0.5 : -0.5));
			qz = az + (int)((double)dz * frac + (dz >= 0 ? 0.5 : -0.5));
			tDist = (int)((double)segLen * frac + 0.5);
		}
	}

	if (projX != NULL) *projX = qx;
	if (projZ != NULL) *projZ = qz;
	if (outT != NULL) *outT = tDist;
	if (outLen != NULL) *outLen = segLen;

	return RouteDist(px, pz, qx, qz);
}

/* ------------------------------------------------------------------ */
/* Pure ALLEYCAT_ROAD_GRAPH builders, CSR adjacency & O(1) lookup      */
/* ------------------------------------------------------------------ */

void AlleycatRoadInit(ALLEYCAT_ROAD_GRAPH* g)
{
	int i;

	if (g == NULL)
		return;

	memset(g, 0, sizeof(*g));

	for (i = 0; i < ALLEYCAT_ROAD_SURF_MAX; i++)
	{
		g->straightNode[i] = -1;
		g->curveNode[i] = -1;
		g->junctionNode[i] = -1;
	}

	for (i = 0; i < ALLEYCAT_ROAD_MAX_NODES; i++)
		g->firstEdge[i] = -1;

	for (i = 0; i < ALLEYCAT_ROAD_MAX_EDGES; i++)
		g->nextEdge[i] = -1;
}

int AlleycatRoadAddNode(ALLEYCAT_ROAD_GRAPH* g, const ALLEYCAT_ROAD_NODE* node)
{
	ALLEYCAT_ROAD_NODE* dst;
	int idx, surf;

	if (g == NULL || node == NULL)
		return -1;

	if (g->nodeCount >= ALLEYCAT_ROAD_MAX_NODES)
	{
		g->truncated = 1;
		return -1;
	}

	idx = g->nodeCount++;
	dst = &g->nodes[idx];
	*dst = *node;

	if (dst->dirMask == 0)
		dst->dirMask = ALLEYCAT_ROAD_DIR_BOTH;

	/* Synthetic / junction nodes without explicit endpoints default to (x, z) */
	if (dst->length == 0 && dst->ax == 0 && dst->az == 0 && dst->bx == 0 && dst->bz == 0)
	{
		dst->ax = dst->bx = dst->x;
		dst->az = dst->bz = dst->z;
	}

	surf = dst->surfId;
	if (surf >= 0)
	{
		int slot = surf & 0x1FFF;
		int tag = surf & ~0x1FFF;

		if (tag == 0)
			g->straightNode[slot] = (short)idx;
		else if (tag == 0x2000)
			g->junctionNode[slot] = (short)idx;
		else if (tag == 0x4000)
			g->curveNode[slot] = (short)idx;
	}

	return idx;
}

int AlleycatRoadAddSimpleNode(ALLEYCAT_ROAD_GRAPH* g, int surfId, int kind,
	int x, int y, int z, int lanes, int speedLimit)
{
	ALLEYCAT_ROAD_NODE n;

	memset(&n, 0, sizeof(n));
	n.surfId = surfId;
	n.kind = kind;
	n.x = x;
	n.y = y;
	n.z = z;
	n.ax = n.bx = x;
	n.az = n.bz = z;
	n.numLanes = lanes;
	n.speedLimit = speedLimit;
	n.dirMask = ALLEYCAT_ROAD_DIR_BOTH;
	n.hasAiLanes = 1;

	return AlleycatRoadAddNode(g, &n);
}

int AlleycatRoadNodeForSurf(const ALLEYCAT_ROAD_GRAPH* g, int surfId)
{
	int slot, tag, i;

	if (g == NULL || surfId < 0)
		return -1;

	slot = surfId & 0x1FFF;
	tag = surfId & ~0x1FFF;

	if (tag == 0)
	{
		int n = g->straightNode[slot];
		if (n >= 0 && n < g->nodeCount && g->nodes[n].surfId == surfId)
			return n;
	}
	else if (tag == 0x2000)
	{
		int n = g->junctionNode[slot];
		if (n >= 0 && n < g->nodeCount && g->nodes[n].surfId == surfId)
			return n;
	}
	else if (tag == 0x4000)
	{
		int n = g->curveNode[slot];
		if (n >= 0 && n < g->nodeCount && g->nodes[n].surfId == surfId)
			return n;
	}

	/* Fallback only for non-standard synthetic surface ids in tests */
	for (i = 0; i < g->nodeCount; i++)
	{
		if (g->nodes[i].surfId == surfId)
			return i;
	}

	return -1;
}

void AlleycatRoadAddEdge(ALLEYCAT_ROAD_GRAPH* g, int a, int b)
{
	int u, v, e, idx;

	if (g == NULL || a < 0 || b < 0 || a == b || a >= g->nodeCount || b >= g->nodeCount)
		return;

	u = (a < b) ? a : b;
	v = (a < b) ? b : a;

	/* O(degree) dedup along u's outgoing canonical chain */
	for (e = g->firstEdge[u]; e >= 0; e = g->nextEdge[e])
	{
		if (g->edges[e].b == v)
			return;
	}

	if (g->edgeCount >= ALLEYCAT_ROAD_MAX_EDGES)
	{
		g->truncated = 1;
		return;
	}

	idx = g->edgeCount++;
	g->edges[idx].a = u;
	g->edges[idx].b = v;
	g->nextEdge[idx] = g->firstEdge[u];
	g->firstEdge[u] = (short)idx;
}

static int sAdjWrite[ALLEYCAT_ROAD_MAX_NODES];

int AlleycatRoadFinalize(ALLEYCAT_ROAD_GRAPH* g)
{
	int i, total = 0;

	if (g == NULL)
		return 0;

	for (i = 0; i < g->nodeCount; i++)
		g->nodes[i].degree = 0;

	for (i = 0; i < g->edgeCount; i++)
	{
		int a = g->edges[i].a;
		int b = g->edges[i].b;

		if (a >= 0 && a < g->nodeCount && b >= 0 && b < g->nodeCount)
		{
			g->nodes[a].degree++;
			g->nodes[b].degree++;
		}
	}

	for (i = 0; i < g->nodeCount; i++)
	{
		g->adjStart[i] = total;
		sAdjWrite[i] = total;
		total += (int)g->nodes[i].degree;
	}
	g->adjStart[g->nodeCount] = total;

	if (total > ALLEYCAT_ROAD_MAX_ADJ)
	{
		g->truncated = 1;
		total = ALLEYCAT_ROAD_MAX_ADJ;
	}
	g->adjCount = total;

	for (i = 0; i < g->edgeCount; i++)
	{
		int a = g->edges[i].a;
		int b = g->edges[i].b;
		const ALLEYCAT_ROAD_NODE* na;
		const ALLEYCAT_ROAD_NODE* nb;
		int euclid, arcHalf, dist, wa, wb;

		if (a < 0 || a >= g->nodeCount || b < 0 || b >= g->nodeCount)
			continue;

		na = &g->nodes[a];
		nb = &g->nodes[b];

		euclid = RouteDist(na->x, na->z, nb->x, nb->z);
		arcHalf = (na->length + nb->length) / 2;
		dist = (arcHalf > euclid) ? arcHalf : euclid;
		if (dist < 1)
			dist = 1;

		wa = sAdjWrite[a]++;
		if (wa < ALLEYCAT_ROAD_MAX_ADJ)
		{
			g->adjTo[wa] = (short)b;
			g->adjEdge[wa] = (short)i;
			g->adjDist[wa] = dist;
		}

		wb = sAdjWrite[b]++;
		if (wb < ALLEYCAT_ROAD_MAX_ADJ)
		{
			g->adjTo[wb] = (short)a;
			g->adjEdge[wb] = (short)i;
			g->adjDist[wb] = dist;
		}
	}

	g->valid = (g->nodeCount > 0);
	return g->valid;
}

/* ------------------------------------------------------------------ */
/* Blacklist & default options                                         */
/* ------------------------------------------------------------------ */

void AlleycatRouteClear(ALLEYCAT_ROUTE* route)
{
	if (route == NULL)
		return;

	memset(route, 0, sizeof(*route));
	route->goalNode = -1;
}

void AlleycatRouteDefaultOpts(ALLEYCAT_ROUTE_OPTS* opts)
{
	if (opts == NULL)
		return;

	memset(opts, 0, sizeof(*opts));
	opts->startHeading = -1;
	opts->uturnPenalty = 4500;
	opts->turnPenalty = 600;
	opts->deadEndPenalty = 9000;
	opts->wrongWayPenalty = 7500;
	opts->speedWeight = 1;
	opts->threatRadius = 0;
	opts->threatPenalty = 24000;
}

void AlleycatRouteBlacklistClear(ALLEYCAT_ROUTE_BLACKLIST* bl)
{
	int i;

	if (bl == NULL)
		return;

	for (i = 0; i < ALLEYCAT_ROUTE_BLACKLIST_MAX; i++)
	{
		bl->edgeIdx[i] = -1;
		bl->untilTick[i] = 0;
	}
	bl->cursor = 0;
}

void AlleycatRouteBlacklistAdd(ALLEYCAT_ROUTE_BLACKLIST* bl, int edgeIdx, int untilTick)
{
	int i;

	if (bl == NULL || edgeIdx < 0)
		return;

	for (i = 0; i < ALLEYCAT_ROUTE_BLACKLIST_MAX; i++)
	{
		if (bl->edgeIdx[i] == edgeIdx)
		{
			bl->untilTick[i] = untilTick;
			return;
		}
	}

	bl->edgeIdx[bl->cursor] = edgeIdx;
	bl->untilTick[bl->cursor] = untilTick;
	bl->cursor = (bl->cursor + 1) % ALLEYCAT_ROUTE_BLACKLIST_MAX;
}

int AlleycatRouteBlacklistHas(const ALLEYCAT_ROUTE_BLACKLIST* bl, int edgeIdx, int nowTick)
{
	int i;

	if (bl == NULL || edgeIdx < 0)
		return 0;

	for (i = 0; i < ALLEYCAT_ROUTE_BLACKLIST_MAX; i++)
	{
		if (bl->edgeIdx[i] == edgeIdx && bl->untilTick[i] > nowTick)
			return 1;
	}

	return 0;
}

/* ------------------------------------------------------------------ */
/* City-wide surface snapping                                          */
/* ------------------------------------------------------------------ */

/* True 2D distance from (x, z) to a road surface's centreline geometry. */
static int RouteNodeCentreDist(const ALLEYCAT_ROAD_NODE* n, int x, int z)
{
	if (n->kind == ALLEYCAT_ROAD_CURVE && n->radius > 0)
	{
		double dx = (double)x - (double)n->centerX;
		double dz = (double)z - (double)n->centerZ;
		int ang = (int)(atan2(dx, dz) * (4096.0 / (2.0 * ALLEYCAT_PI)));
		int span = (n->endAngle - n->startAngle) & 0xfff;
		int off;

		ang &= 0xfff;
		off = (ang - n->startAngle) & 0xfff;

		if (span > 0 && off <= span)
		{
			int r = (int)(sqrt(dx * dx + dz * dz) + 0.5);
			int diff = r - n->radius;
			return diff < 0 ? -diff : diff;
		}
		else
		{
			int da = RouteDist(x, z, n->ax, n->az);
			int db = RouteDist(x, z, n->bx, n->bz);
			return da < db ? da : db;
		}
	}

	if (n->ax != n->bx || n->az != n->bz)
		return RoutePointSegDist(x, z, n->ax, n->az, n->bx, n->bz, NULL, NULL, NULL, NULL);

	return RouteDist(x, z, n->x, n->z);
}

int AlleycatRouteSnapEx(const ALLEYCAT_ROAD_GRAPH* g, int x, int z, int heading, int maxDist, int* outNode)
{
	int i, bestNode = -1;
	long long bestScore = -1;
	int hVecX = 0, hVecZ = 0;

	if (outNode != NULL)
		*outNode = -1;

	if (g == NULL || !g->valid || g->nodeCount <= 0)
		return 0;

	if (heading >= 0)
		RouteHeadingVec(heading, &hVecX, &hVecZ);

	for (i = 0; i < g->nodeCount; i++)
	{
		const ALLEYCAT_ROAD_NODE* n = &g->nodes[i];
		int halfW = (n->numLanes > 0) ? (n->numLanes * 512) : 512;
		int centreDist = RouteNodeCentreDist(n, x, z);
		int paveDist = (centreDist > halfW) ? (centreDist - halfW) : 0;
		long long score;

		if (maxDist > 0 && paveDist > maxDist)
			continue;

		/* Primarily nearest pavement, breaking ties inside the road width by
		 * centreline proximity, real road surfaces over abstract junctions,
		 * and alignment with the caller's heading at intersections/overpasses. */
		score = (long long)paveDist * 8LL + (long long)centreDist;

		if (n->kind == ALLEYCAT_ROAD_JUNCTION)
			score += 400;

		if (heading >= 0 && n->kind != ALLEYCAT_ROAD_JUNCTION && (n->ax != n->bx || n->az != n->bz))
		{
			int abX = n->bx - n->ax;
			int abZ = n->bz - n->az;
			int c = RouteCosScaled(hVecX, hVecZ, abX, abZ);
			int ac = c < 0 ? -c : c;

			if ((n->dirMask & ALLEYCAT_ROAD_DIR_BOTH) == ALLEYCAT_ROAD_DIR_AB)
				ac = (c > 0) ? c : 0;
			else if ((n->dirMask & ALLEYCAT_ROAD_DIR_BOTH) == ALLEYCAT_ROAD_DIR_BA)
				ac = (c < 0) ? -c : 0;

			/* Up to +1200 penalty when perpendicular/opposite at a crossing */
			score += (long long)(4096 - ac) * 1200LL / 4096LL;
		}

		if (bestNode < 0 || score < bestScore)
		{
			bestScore = score;
			bestNode = i;
		}
	}

	if (bestNode < 0)
		return 0;

	if (outNode != NULL)
		*outNode = bestNode;

	return 1;
}

int AlleycatRouteSnap(const ALLEYCAT_ROAD_GRAPH* g, int x, int z, int maxDist, int* outNode)
{
	return AlleycatRouteSnapEx(g, x, z, -1, maxDist, outNode);
}

/* ------------------------------------------------------------------ */
/* Static binary min-heap search pool (no allocation, deterministic)   */
/* ------------------------------------------------------------------ */

#define ROUTE_STATE_NONE	0
#define ROUTE_STATE_OPEN	1
#define ROUTE_STATE_CLOSED	2

typedef struct ROUTE_SEARCH_NODE
{
	int	g;
	int	f;
	int	dist;		/* true geometric distance accumulated from start */
	short	parent;
	short	parentEdge;
	unsigned char state;
} ROUTE_SEARCH_NODE;

static ROUTE_SEARCH_NODE sNodes[ALLEYCAT_ROAD_MAX_NODES];
static int   sHeap[ALLEYCAT_ROAD_MAX_NODES];
static short sHeapPos[ALLEYCAT_ROAD_MAX_NODES];
static int   sHeapSize;
static int   sChain[ALLEYCAT_ROAD_MAX_NODES];
static int   sChainEdges[ALLEYCAT_ROAD_MAX_NODES];

static int HeapLess(int nodeA, int nodeB)
{
	if (sNodes[nodeA].f != sNodes[nodeB].f)
		return sNodes[nodeA].f < sNodes[nodeB].f;

	return nodeA < nodeB;	/* deterministic tie-break */
}

static void HeapSwap(int i, int j)
{
	int a = sHeap[i];
	int b = sHeap[j];

	sHeap[i] = b;
	sHeap[j] = a;
	sHeapPos[b] = (short)i;
	sHeapPos[a] = (short)j;
}

static void HeapSiftUp(int i)
{
	while (i > 0)
	{
		int p = (i - 1) / 2;

		if (!HeapLess(sHeap[i], sHeap[p]))
			break;

		HeapSwap(i, p);
		i = p;
	}
}

static void HeapSiftDown(int i)
{
	for (;;)
	{
		int l = i * 2 + 1;
		int r = l + 1;
		int best = i;

		if (l < sHeapSize && HeapLess(sHeap[l], sHeap[best]))
			best = l;

		if (r < sHeapSize && HeapLess(sHeap[r], sHeap[best]))
			best = r;

		if (best == i)
			break;

		HeapSwap(i, best);
		i = best;
	}
}

static void HeapReset(int nodeCount)
{
	int i;

	sHeapSize = 0;

	for (i = 0; i < nodeCount; i++)
	{
		sNodes[i].g = 0;
		sNodes[i].f = 0;
		sNodes[i].dist = 0;
		sNodes[i].parent = -1;
		sNodes[i].parentEdge = -1;
		sNodes[i].state = ROUTE_STATE_NONE;
		sHeapPos[i] = -1;
	}
}

static void HeapPushOrUpdate(int nodeIdx)
{
	int pos = sHeapPos[nodeIdx];

	if (pos >= 0)
	{
		HeapSiftUp(pos);
		HeapSiftDown(sHeapPos[nodeIdx]);
		return;
	}

	pos = sHeapSize++;
	sHeap[pos] = nodeIdx;
	sHeapPos[nodeIdx] = (short)pos;
	HeapSiftUp(pos);
}

static int HeapPop(void)
{
	int top;

	if (sHeapSize <= 0)
		return -1;

	top = sHeap[0];
	sHeapPos[top] = -1;
	sHeapSize--;

	if (sHeapSize > 0)
	{
		sHeap[0] = sHeap[sHeapSize];
		sHeapPos[sHeap[0]] = 0;
		HeapSiftDown(0);
	}

	return top;
}

/* 1 when moving along (stepDx, stepDz) goes against a strictly one-way road. */
static int RouteIsWrongWay(const ALLEYCAT_ROAD_NODE* n, int stepDx, int stepDz)
{
	unsigned char dm = (unsigned char)(n->dirMask & ALLEYCAT_ROAD_DIR_BOTH);
	long long abX, abZ, dot;

	if (dm == 0 || dm == ALLEYCAT_ROAD_DIR_BOTH || n->kind == ALLEYCAT_ROAD_JUNCTION)
		return 0;

	abX = (long long)n->bx - (long long)n->ax;
	abZ = (long long)n->bz - (long long)n->az;
	if (abX == 0 && abZ == 0)
		return 0;

	dot = (long long)stepDx * abX + (long long)stepDz * abZ;
	if (dm == ALLEYCAT_ROAD_DIR_AB && dot < 0)
		return 1;
	if (dm == ALLEYCAT_ROAD_DIR_BA && dot > 0)
		return 1;

	return 0;
}

/* Weighted edge cost for stepping u -> v along edgeIdx of length `dist`.
 * Always >= `dist`, so the Euclidean heuristic remains strictly admissible. */
static int RouteStepCost(const ALLEYCAT_ROAD_GRAPH* g, int startNode, int goalNode,
	int uIdx, int vIdx, int edgeIdx, int dist, const ALLEYCAT_ROUTE_OPTS* opts,
	int startFwdX, int startFwdZ)
{
	const ALLEYCAT_ROAD_NODE* u = &g->nodes[uIdx];
	const ALLEYCAT_ROAD_NODE* v = &g->nodes[vIdx];
	const ALLEYCAT_ROAD_NODE* ref = (v->kind == ALLEYCAT_ROAD_JUNCTION) ? u : v;
	int mult = 100;
	int cost;
	int outX = v->x - u->x;
	int outZ = v->z - u->z;

	if (opts->speedWeight)
	{
		int spd = ref->speedLimit;

		if (spd <= 0 && ref->kind != ALLEYCAT_ROAD_JUNCTION)
			mult = 130;
		else if (spd == 1)
			mult = 115;
		else
			mult = 100;

		if (ref->kind != ALLEYCAT_ROAD_JUNCTION)
		{
			if (ref->numLanes <= 1)
				mult += 10;
			if (!ref->hasAiLanes)
				mult += 45;
		}
	}

	cost = (int)(((long long)dist * (long long)mult) / 100LL);
	if (cost < dist)
		cost = dist;

	/* Turn / U-turn penalty against incoming travel direction */
	if (outX != 0 || outZ != 0)
	{
		int inX = 0, inZ = 0, haveIn = 0;

		if (uIdx == startNode && opts->startHeading >= 0)
		{
			inX = startFwdX;
			inZ = startFwdZ;
			haveIn = 1;
		}
		else if (sNodes[uIdx].parent >= 0 && sNodes[uIdx].parent != uIdx)
		{
			const ALLEYCAT_ROAD_NODE* p = &g->nodes[sNodes[uIdx].parent];
			inX = u->x - p->x;
			inZ = u->z - p->z;
			haveIn = (inX != 0 || inZ != 0);
		}

		if (haveIn)
		{
			int c = RouteCosScaled(inX, inZ, outX, outZ);

			if (c < -2048)
				cost += opts->uturnPenalty;
			else if (c < 1024)
				cost += opts->turnPenalty;
		}
	}

	if (opts->wrongWayPenalty > 0 &&
	    (RouteIsWrongWay(u, outX, outZ) || RouteIsWrongWay(v, outX, outZ)))
		cost += opts->wrongWayPenalty;

	if (vIdx != goalNode && v->degree <= 1)
		cost += opts->deadEndPenalty;

	if (AlleycatRouteBlacklistHas(opts->blacklist, edgeIdx, opts->nowTick))
		cost += ALLEYCAT_ROUTE_BLACKLIST_COST;

	if (opts->threatRadius > 0 && opts->threatPenalty > 0)
	{
		int td = RouteDist(v->x, v->z, opts->threatX, opts->threatZ);

		if (td < opts->threatRadius)
			cost += (int)((long long)opts->threatPenalty * (opts->threatRadius - td) / opts->threatRadius);
	}

	return cost;
}

static int RouteReconstruct(const ALLEYCAT_ROAD_GRAPH* g, int endNode, int goalNode,
	int reachedGoal, int expanded, ALLEYCAT_ROUTE* route)
{
	int len = 0, cur = endNode, k, keep, complete;

	while (cur >= 0 && len < ALLEYCAT_ROAD_MAX_NODES)
	{
		sChain[len] = cur;
		sChainEdges[len] = sNodes[cur].parentEdge;
		len++;

		if (sNodes[cur].parent == cur)
			break;

		cur = sNodes[cur].parent;
	}

	if (len <= 0)
		return 0;

	keep = (len > ALLEYCAT_ROUTE_MAX_NODES) ? ALLEYCAT_ROUTE_MAX_NODES : len;
	complete = reachedGoal && (keep == len);

	for (k = 0; k < keep; k++)
	{
		int revIdx = len - 1 - k;
		int nodeIdx = sChain[revIdx];

		route->nodes[k] = nodeIdx;
		route->wx[k] = g->nodes[nodeIdx].x;
		route->wz[k] = g->nodes[nodeIdx].z;
		route->edges[k] = (k + 1 < keep) ? sChainEdges[revIdx - 1] : -1;
	}

	route->count = keep;
	route->complete = complete ? 1 : 0;
	route->expanded = expanded;
	route->totalDist = sNodes[route->nodes[keep - 1]].dist;
	route->totalCost = sNodes[route->nodes[keep - 1]].g;
	route->cursor = 0;
	route->goalNode = goalNode;

	return route->complete;
}

/* ------------------------------------------------------------------ */
/* Public planners: Plan, Flee, Wander                                 */
/* ------------------------------------------------------------------ */

int AlleycatRoutePlan(const ALLEYCAT_ROAD_GRAPH* g, int startNode, int goalNode,
	const ALLEYCAT_ROUTE_OPTS* inOpts, ALLEYCAT_ROUTE* route)
{
	ALLEYCAT_ROUTE_OPTS opts;
	int startFwdX = 0, startFwdZ = 0;
	int expanded = 0;
	int bestPartial, bestPartialH;
	int found = 0;

	AlleycatRouteClear(route);

	if (g == NULL || !g->valid || route == NULL)
		return 0;

	if (startNode < 0 || startNode >= g->nodeCount || goalNode < 0 || goalNode >= g->nodeCount)
		return 0;

	if (inOpts != NULL)
		opts = *inOpts;
	else
		AlleycatRouteDefaultOpts(&opts);

	if (opts.startHeading >= 0)
		RouteHeadingVec(opts.startHeading, &startFwdX, &startFwdZ);

	HeapReset(g->nodeCount);

	bestPartialH = RouteDist(g->nodes[startNode].x, g->nodes[startNode].z,
		g->nodes[goalNode].x, g->nodes[goalNode].z);
	bestPartial = startNode;

	sNodes[startNode].parent = (short)startNode;
	sNodes[startNode].parentEdge = -1;
	sNodes[startNode].g = 0;
	sNodes[startNode].dist = 0;
	sNodes[startNode].f = bestPartialH;
	sNodes[startNode].state = ROUTE_STATE_OPEN;
	HeapPushOrUpdate(startNode);

	while (sHeapSize > 0)
	{
		int u = HeapPop();
		int h, k;

		if (u < 0)
			break;

		if (u == goalNode)
		{
			found = 1;
			break;
		}

		sNodes[u].state = ROUTE_STATE_CLOSED;
		expanded++;

		h = RouteDist(g->nodes[u].x, g->nodes[u].z, g->nodes[goalNode].x, g->nodes[goalNode].z);
		if (h < bestPartialH)
		{
			bestPartialH = h;
			bestPartial = u;
		}

		for (k = g->adjStart[u]; k < g->adjStart[u + 1]; k++)
		{
			int v = g->adjTo[k];
			int edgeIdx = g->adjEdge[k];
			int dist = g->adjDist[k];
			int stepCost, newG;

			if (v < 0 || v >= g->nodeCount || sNodes[v].state == ROUTE_STATE_CLOSED)
				continue;

			stepCost = RouteStepCost(g, startNode, goalNode, u, v, edgeIdx, dist, &opts, startFwdX, startFwdZ);
			newG = sNodes[u].g + stepCost;

			if (sNodes[v].state == ROUTE_STATE_OPEN && newG >= sNodes[v].g)
				continue;

			sNodes[v].parent = (short)u;
			sNodes[v].parentEdge = (short)edgeIdx;
			sNodes[v].g = newG;
			sNodes[v].dist = sNodes[u].dist + dist;
			sNodes[v].f = newG + RouteDist(g->nodes[v].x, g->nodes[v].z,
				g->nodes[goalNode].x, g->nodes[goalNode].z);
			sNodes[v].state = ROUTE_STATE_OPEN;
			HeapPushOrUpdate(v);
		}
	}

	if (found)
		return RouteReconstruct(g, goalNode, goalNode, 1, expanded, route);

	if (bestPartial >= 0 && bestPartial != startNode)
	{
		RouteReconstruct(g, bestPartial, goalNode, 0, expanded, route);
		return 0;
	}

	return 0;
}

/* 1 when `u` is a dead-end or only leads immediately into degree-1 stubs. */
static int RouteIsCulDeSac(const ALLEYCAT_ROAD_GRAPH* g, int u, int parent)
{
	int k;

	if (g->nodes[u].degree <= 1)
		return 1;

	for (k = g->adjStart[u]; k < g->adjStart[u + 1]; k++)
	{
		int w = g->adjTo[k];

		if (w != parent && w >= 0 && w < g->nodeCount && g->nodes[w].degree >= 2)
			return 0;
	}

	return 1;
}

static void RouteBoundedSearch(const ALLEYCAT_ROAD_GRAPH* g, int startNode,
	const ALLEYCAT_ROUTE_OPTS* opts, int maxDist, int* outExpanded)
{
	int startFwdX = 0, startFwdZ = 0;
	int expanded = 0;

	if (opts->startHeading >= 0)
		RouteHeadingVec(opts->startHeading, &startFwdX, &startFwdZ);

	HeapReset(g->nodeCount);

	sNodes[startNode].parent = (short)startNode;
	sNodes[startNode].parentEdge = -1;
	sNodes[startNode].g = 0;
	sNodes[startNode].dist = 0;
	sNodes[startNode].f = 0;
	sNodes[startNode].state = ROUTE_STATE_OPEN;
	HeapPushOrUpdate(startNode);

	while (sHeapSize > 0)
	{
		int u = HeapPop();
		int k;

		if (u < 0)
			break;

		sNodes[u].state = ROUTE_STATE_CLOSED;
		expanded++;

		if (sNodes[u].dist >= maxDist)
			continue;

		for (k = g->adjStart[u]; k < g->adjStart[u + 1]; k++)
		{
			int v = g->adjTo[k];
			int edgeIdx = g->adjEdge[k];
			int dist = g->adjDist[k];
			int stepCost, newG;

			if (v < 0 || v >= g->nodeCount || sNodes[v].state == ROUTE_STATE_CLOSED)
				continue;

			/* Pass goalNode = -1 so degree-1 stubs carry their full dead-end penalty */
			stepCost = RouteStepCost(g, startNode, -1, u, v, edgeIdx, dist, opts, startFwdX, startFwdZ);
			newG = sNodes[u].g + stepCost;

			if (sNodes[v].state == ROUTE_STATE_OPEN && newG >= sNodes[v].g)
				continue;

			sNodes[v].parent = (short)u;
			sNodes[v].parentEdge = (short)edgeIdx;
			sNodes[v].g = newG;
			sNodes[v].dist = sNodes[u].dist + dist;
			sNodes[v].f = newG;
			sNodes[v].state = ROUTE_STATE_OPEN;
			HeapPushOrUpdate(v);
		}
	}

	if (outExpanded != NULL)
		*outExpanded = expanded;
}

#define ALLEYCAT_FLEE_MIN_DIST	7000
#define ALLEYCAT_FLEE_MAX_DIST	28000

int AlleycatRouteFlee(const ALLEYCAT_ROAD_GRAPH* g, int startNode, int startHeading,
	int threatX, int threatZ, const ALLEYCAT_ROUTE_BLACKLIST* blacklist, int nowTick,
	ALLEYCAT_ROUTE* route)
{
	ALLEYCAT_ROUTE_OPTS opts;
	int expanded = 0, i, bestNode = -1;
	long long bestScore = -1000000000000LL;
	int sx, sz, fwdX = 0, fwdZ = 0;

	AlleycatRouteClear(route);

	if (g == NULL || !g->valid || route == NULL || startNode < 0 || startNode >= g->nodeCount)
		return 0;

	AlleycatRouteDefaultOpts(&opts);
	opts.startHeading = startHeading;
	opts.threatX = threatX;
	opts.threatZ = threatZ;
	opts.threatRadius = 9000;
	opts.threatPenalty = 32000;
	opts.blacklist = blacklist;
	opts.nowTick = nowTick;

	if (startHeading >= 0)
		RouteHeadingVec(startHeading, &fwdX, &fwdZ);

	RouteBoundedSearch(g, startNode, &opts, ALLEYCAT_FLEE_MAX_DIST, &expanded);

	sx = g->nodes[startNode].x;
	sz = g->nodes[startNode].z;

	for (i = 0; i < g->nodeCount; i++)
	{
		const ALLEYCAT_ROAD_NODE* n = &g->nodes[i];
		int roadDist = sNodes[i].dist;
		int threatDist, straightDist;
		long long score;

		if (i == startNode || sNodes[i].state != ROUTE_STATE_CLOSED)
			continue;

		if (roadDist < ALLEYCAT_FLEE_MIN_DIST)
			continue;

		threatDist = RouteDist(n->x, n->z, threatX, threatZ);
		straightDist = RouteDist(sx, sz, n->x, n->z);

		/* Maximise distance from threat + straight-line displacement (no tight loops),
		 * while penalising paths that blew budget on reversals/threat proximity. */
		score = (long long)threatDist * 4LL + (long long)straightDist * 2LL - (long long)sNodes[i].g;

		if (RouteIsCulDeSac(g, i, sNodes[i].parent))
			score -= 200000LL;

		if (n->kind != ALLEYCAT_ROAD_JUNCTION)
		{
			score += (long long)n->speedLimit * 1500LL + (long long)n->numLanes * 800LL;
			if (n->hasAiLanes)
				score += 2000LL;
		}

		if (startHeading >= 0)
		{
			int c = RouteCosScaled(fwdX, fwdZ, n->x - sx, n->z - sz);
			score += (long long)c * 2LL;	/* up to +-8192 bonus for keeping momentum */
		}

		if (bestNode < 0 || score > bestScore)
		{
			bestScore = score;
			bestNode = i;
		}
	}

	/* Small networks (or boxed-in islands) where nothing reaches FLEE_MIN_DIST:
	 * fall back to the best reachable non-start node at any distance. */
	if (bestNode < 0)
	{
		for (i = 0; i < g->nodeCount; i++)
		{
			long long score;

			if (i == startNode || sNodes[i].state != ROUTE_STATE_CLOSED)
				continue;

			score = (long long)RouteDist(g->nodes[i].x, g->nodes[i].z, threatX, threatZ) * 4LL - sNodes[i].g;
			if (RouteIsCulDeSac(g, i, sNodes[i].parent))
				score -= 200000LL;

			if (bestNode < 0 || score > bestScore)
			{
				bestScore = score;
				bestNode = i;
			}
		}
	}

	if (bestNode < 0)
		return 0;

	return RouteReconstruct(g, bestNode, bestNode, 1, expanded, route);
}

#define ALLEYCAT_WANDER_MIN_DIST	12000
#define ALLEYCAT_WANDER_MAX_DIST	32000

static unsigned int RouteNextRng(unsigned int* state)
{
	unsigned int x = *state ? *state : 0x9e3779b9u;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	*state = x;
	return x;
}

int AlleycatRouteWander(const ALLEYCAT_ROAD_GRAPH* g, int startNode, int startHeading,
	unsigned int seed, const ALLEYCAT_ROUTE_BLACKLIST* blacklist, int nowTick,
	ALLEYCAT_ROUTE* route)
{
	ALLEYCAT_ROUTE_OPTS opts;
	int expanded = 0, i;
	int sx, sz, fwdX = 0, fwdZ = 0;
	int prefNode = -1, prefWeight = 0;
	int anyNode = -1, anyWeight = 0;
	unsigned int rng = seed ? seed : 1u;

	AlleycatRouteClear(route);

	if (g == NULL || !g->valid || route == NULL || startNode < 0 || startNode >= g->nodeCount)
		return 0;

	AlleycatRouteDefaultOpts(&opts);
	opts.startHeading = startHeading;
	opts.blacklist = blacklist;
	opts.nowTick = nowTick;

	if (startHeading >= 0)
		RouteHeadingVec(startHeading, &fwdX, &fwdZ);

	RouteBoundedSearch(g, startNode, &opts, ALLEYCAT_WANDER_MAX_DIST, &expanded);

	sx = g->nodes[startNode].x;
	sz = g->nodes[startNode].z;

	for (i = 0; i < g->nodeCount; i++)
	{
		const ALLEYCAT_ROAD_NODE* n = &g->nodes[i];
		int roadDist = sNodes[i].dist;
		int straightDist, w, inCone = 1;

		if (i == startNode || sNodes[i].state != ROUTE_STATE_CLOSED)
			continue;

		if (n->kind == ALLEYCAT_ROAD_JUNCTION)
			continue;

		/* Fallback pool: any reachable non-cul-de-sac road segment */
		if (!RouteIsCulDeSac(g, i, sNodes[i].parent))
		{
			anyWeight++;
			if ((int)(RouteNextRng(&rng) % (unsigned int)anyWeight) == 0)
				anyNode = i;
		}

		if (roadDist < ALLEYCAT_WANDER_MIN_DIST || RouteIsCulDeSac(g, i, sNodes[i].parent))
			continue;

		/* Avoid coiled loops that double back next to start */
		straightDist = RouteDist(sx, sz, n->x, n->z);
		if (straightDist * 2 < roadDist)
			continue;

		if (startHeading >= 0)
			inCone = (RouteCosScaled(fwdX, fwdZ, n->x - sx, n->z - sz) >= 800);

		if (!inCone)
			continue;

		w = 1 + (n->hasAiLanes ? 2 : 0) + (n->numLanes >= 2 ? 2 : 0) + n->speedLimit;
		prefWeight += w;
		if ((int)(RouteNextRng(&rng) % (unsigned int)prefWeight) < w)
			prefNode = i;
	}

	if (prefNode < 0)
		prefNode = anyNode;

	if (prefNode < 0)
		return 0;

	return RouteReconstruct(g, prefNode, prefNode, 1, expanded, route);
}

/* ------------------------------------------------------------------ */
/* Macro-to-micro horizon extraction                                   */
/* ------------------------------------------------------------------ */

static void RouteClampRadius(int carX, int carZ, int maxRadius, int* ioX, int* ioZ)
{
	long long dx = (long long)*ioX - (long long)carX;
	long long dz = (long long)*ioZ - (long long)carZ;
	long long d2 = dx * dx + dz * dz;
	long long lim2 = (long long)maxRadius * (long long)maxRadius;

	if (maxRadius <= 0 || d2 <= lim2)
		return;

	{
		double d = sqrt((double)d2);
		*ioX = carX + (int)((double)dx * (double)maxRadius / d);
		*ioZ = carZ + (int)((double)dz * (double)maxRadius / d);
	}
}

int AlleycatRouteHorizon(ALLEYCAT_ROUTE* route, int carX, int carZ, int maxRadius,
	int* outX, int* outZ, int* outSegStart, int* outSegEnd)
{
	int cur, searchEnd, k;
	int bestSeg, bestDist = 0x7fffffff, bestPx = 0, bestPz = 0, bestT = 0, bestLen = 0;
	int walkLeft, hx, hz, endSeg;

	if (route == NULL || route->count <= 0 || maxRadius <= 0)
		return 0;

	if (route->count == 1)
	{
		hx = route->wx[0];
		hz = route->wz[0];
		RouteClampRadius(carX, carZ, maxRadius, &hx, &hz);

		if (outX != NULL) *outX = hx;
		if (outZ != NULL) *outZ = hz;
		if (outSegStart != NULL) *outSegStart = 0;
		if (outSegEnd != NULL) *outSegEnd = 0;
		route->cursor = 0;
		return 1;
	}

	cur = route->cursor;
	if (cur < 0) cur = 0;
	if (cur > route->count - 2) cur = route->count - 2;

	/* Local forward window first so self-crossing loops never skip ahead */
	searchEnd = cur + 6;
	if (searchEnd > route->count - 2)
		searchEnd = route->count - 2;

	bestSeg = cur;
	for (k = cur; k <= searchEnd; k++)
	{
		int px, pz, t, len;
		int d = RoutePointSegDist(carX, carZ, route->wx[k], route->wz[k],
			route->wx[k + 1], route->wz[k + 1], &px, &pz, &t, &len);

		if (d < bestDist)
		{
			bestDist = d;
			bestSeg = k;
			bestPx = px;
			bestPz = pz;
			bestT = t;
			bestLen = len;
		}
	}

	/* If far from the local window, check remaining segments forward */
	if (bestDist > 4000 && searchEnd < route->count - 2)
	{
		for (k = searchEnd + 1; k <= route->count - 2; k++)
		{
			int px, pz, t, len;
			int d = RoutePointSegDist(carX, carZ, route->wx[k], route->wz[k],
				route->wx[k + 1], route->wz[k + 1], &px, &pz, &t, &len);

			if (d < bestDist)
			{
				bestDist = d;
				bestSeg = k;
				bestPx = px;
				bestPz = pz;
				bestT = t;
				bestLen = len;
			}
		}
	}

	/* Monotonic cursor advance */
	route->cursor = bestSeg;
	if (bestSeg < route->count - 2 &&
	    ((bestLen > 0 && bestT >= bestLen - 400) ||
	     RouteDist(carX, carZ, route->wx[bestSeg + 1], route->wz[bestSeg + 1]) < 1200))
	{
		route->cursor = bestSeg + 1;
	}

	/* If the car itself is already further than maxRadius from the route, head
	 * straight toward the closest projected point on the route, clamped. */
	if (bestDist >= maxRadius)
	{
		hx = bestPx;
		hz = bestPz;
		RouteClampRadius(carX, carZ, maxRadius, &hx, &hz);

		if (outX != NULL) *outX = hx;
		if (outZ != NULL) *outZ = hz;
		if (outSegStart != NULL) *outSegStart = route->cursor;
		if (outSegEnd != NULL) *outSegEnd = bestSeg + 1;
		return 1;
	}

	/* Walk forward along the route polyline by `maxRadius` from (bestPx, bestPz) */
	walkLeft = maxRadius;
	hx = route->wx[route->count - 1];
	hz = route->wz[route->count - 1];
	endSeg = route->count - 1;

	for (k = bestSeg; k <= route->count - 2; k++)
	{
		int sx = (k == bestSeg) ? bestPx : route->wx[k];
		int sz = (k == bestSeg) ? bestPz : route->wz[k];
		int ex = route->wx[k + 1];
		int ez = route->wz[k + 1];
		int rem = RouteDist(sx, sz, ex, ez);

		if (rem >= walkLeft && rem > 0)
		{
			double frac = (double)walkLeft / (double)rem;
			hx = sx + (int)(((double)ex - (double)sx) * frac);
			hz = sz + (int)(((double)ez - (double)sz) * frac);
			endSeg = k + 1;
			break;
		}

		walkLeft -= rem;
		endSeg = k + 1;
	}

	/* Ensure Euclidean distance from the car is strictly within maxRadius too */
	RouteClampRadius(carX, carZ, maxRadius, &hx, &hz);

	if (outX != NULL) *outX = hx;
	if (outZ != NULL) *outZ = hz;
	if (outSegStart != NULL) *outSegStart = route->cursor;
	if (outSegEnd != NULL) *outSegEnd = endSeg;

	return 1;
}

int AlleycatRouteActiveEdge(const ALLEYCAT_ROUTE* route)
{
	if (route == NULL || route->count < 2 || route->cursor < 0 || route->cursor >= route->count - 1)
		return -1;

	return route->edges[route->cursor];
}

int AlleycatRouteRemainingDist(const ALLEYCAT_ROUTE* route, int carX, int carZ)
{
	int cur, px, pz, k, total;

	if (route == NULL || route->count <= 0)
		return 0;

	if (route->count == 1)
		return RouteDist(carX, carZ, route->wx[0], route->wz[0]);

	cur = route->cursor;
	if (cur < 0) cur = 0;
	if (cur > route->count - 2) cur = route->count - 2;

	RoutePointSegDist(carX, carZ, route->wx[cur], route->wz[cur],
		route->wx[cur + 1], route->wz[cur + 1], &px, &pz, NULL, NULL);

	total = RouteDist(carX, carZ, px, pz) + RouteDist(px, pz, route->wx[cur + 1], route->wz[cur + 1]);

	for (k = cur + 1; k <= route->count - 2; k++)
		total += RouteDist(route->wx[k], route->wz[k], route->wx[k + 1], route->wz[k + 1]);

	return total;
}
