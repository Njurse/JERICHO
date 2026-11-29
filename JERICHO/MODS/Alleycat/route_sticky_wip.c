/*
 * alleycat_route.c -- global routing: a goal beyond the planner's window is reached by a route over
 * the engine's ROAD GRAPH (alleycat_road.c), not by aiming the window's edge at it.
 *
 * Without it the far goal is "the point of the window's edge toward the goal" (AlleycatGoalClamp),
 * which is greedy: a goal behind a block or across the river draws the car into a dead end. Here an
 * A* over the road graph's nodes (surface midpoints, edges = ConnectIdx links) gives the sequence of
 * streets to take, and the local grid planner is handed the furthest node of it that sits inside the
 * window. Config `route_global` (default 1) turns it off.
 */

#include "alleycat_internal.h"
#include "alleycat_drive_priv.h"
#include "alleycat_behavior_priv.h"

#include <math.h>

#define ROUTE_MAX_NODES	ALLEYCAT_ROAD_MAX_NODES
#define ROUTE_MAX_LEN	1024
#define ROUTE_OFF_REPLAN	3500	/* the car this far from every node of the route: route again */
#define ROUTE_GOAL_MOVE	1500	/* the goal moved this far: route again */
#define ROUTE_REACH_NUM	17	/* the sub-goal sits within 17/20 of the window's clamp radius */
#define ROUTE_REACH_DEN	20

static int sAdjStart[ROUTE_MAX_NODES + 1];
static int sAdj[ALLEYCAT_ROAD_MAX_EDGES * 2];
static int sAdjKey = 0;

static int sRoute[ROUTE_MAX_LEN];
static int sRouteN = 0;
static int sRouteGoalX, sRouteGoalZ;
static int sRouteBaseD = 0;	/* how far the car was from the route when it was made (nodes are sparse) */
static int sRouteAt = -100;	/* frame it was made on */
static int sRouteOk = 0;	/* 1 = sRoute is the route to (sRouteGoalX, sRouteGoalZ) */

void AlleycatRouteReset(void)
{
	sRouteN = 0;
	sRouteOk = 0;
	sRouteAt = -100;
	sAdjKey = 0;
}

static int RouteKey(const ALLEYCAT_ROAD_GRAPH* g)
{
	return g->nodeCount * 7919 + g->edgeCount * 31 + g->nodes[0].x + g->nodes[g->nodeCount - 1].z + 1;
}

/* CSR adjacency of the (undirected) graph, once per level */
static void RouteBuildAdj(const ALLEYCAT_ROAD_GRAPH* g)
{
	int i, n = g->nodeCount;
	static int fill[ROUTE_MAX_NODES];

	for (i = 0; i <= n; i++)
		sAdjStart[i] = 0;

	for (i = 0; i < g->edgeCount; i++)
	{
		sAdjStart[g->edges[i].a + 1]++;
		sAdjStart[g->edges[i].b + 1]++;
	}

	for (i = 0; i < n; i++)
		sAdjStart[i + 1] += sAdjStart[i];

	for (i = 0; i < n; i++)
		fill[i] = sAdjStart[i];

	for (i = 0; i < g->edgeCount; i++)
	{
		sAdj[fill[g->edges[i].a]++] = g->edges[i].b;
		sAdj[fill[g->edges[i].b]++] = g->edges[i].a;
	}

	sAdjKey = RouteKey(g);
}

static int RouteDist(const ALLEYCAT_ROAD_GRAPH* g, int a, int b)
{
	double dx = (double)(g->nodes[a].x - g->nodes[b].x);
	double dz = (double)(g->nodes[a].z - g->nodes[b].z);

	return (int)sqrt(dx * dx + dz * dz);
}

static int RouteNearest(const ALLEYCAT_ROAD_GRAPH* g, int x, int z)
{
	int i, best = -1;
	long long bestD = 0;

	for (i = 0; i < g->nodeCount; i++)
	{
		long long d = AlleycatDist2(x, z, g->nodes[i].x, g->nodes[i].z);

		if (best < 0 || d < bestD)
		{
			best = i;
			bestD = d;
		}
	}

	return best;
}

/* binary min-heap of (key, node), lazy deletion */
typedef struct { int key, node; } ROUTE_HEAP_ITEM;
static ROUTE_HEAP_ITEM sHeap[ALLEYCAT_ROAD_MAX_EDGES * 2 + ROUTE_MAX_NODES];
static int sHeapN;

static void HeapPush(int key, int node)
{
	int i = sHeapN++;

	while (i > 0)
	{
		int p = (i - 1) / 2;

		if (sHeap[p].key <= key)
			break;

		sHeap[i] = sHeap[p];
		i = p;
	}

	sHeap[i].key = key;
	sHeap[i].node = node;
}

static ROUTE_HEAP_ITEM HeapPop(void)
{
	ROUTE_HEAP_ITEM top = sHeap[0], last = sHeap[--sHeapN];
	int i = 0;

	for (;;)
	{
		int c = i * 2 + 1;

		if (c >= sHeapN)
			break;

		if (c + 1 < sHeapN && sHeap[c + 1].key < sHeap[c].key)
			c++;

		if (sHeap[c].key >= last.key)
			break;

		sHeap[i] = sHeap[c];
		i = c;
	}

	if (sHeapN > 0)
		sHeap[i] = last;

	return top;
}

/* A* from node `s` to node `t`; fills sRoute (start..goal) and returns its length, 0 = no route */
static int RouteSearch(const ALLEYCAT_ROAD_GRAPH* g, int s, int t)
{
	static int cost[ROUTE_MAX_NODES], par[ROUTE_MAX_NODES];
	static unsigned char closed[ROUTE_MAX_NODES];
	int i, n = g->nodeCount, len = 0, tmp[ROUTE_MAX_LEN];

	for (i = 0; i < n; i++)
	{
		cost[i] = 0x7fffffff;
		par[i] = -1;
		closed[i] = 0;
	}

	sHeapN = 0;
	cost[s] = 0;
	HeapPush(RouteDist(g, s, t), s);

	while (sHeapN > 0)
	{
		ROUTE_HEAP_ITEM it = HeapPop();
		int u = it.node, k;

		if (closed[u])
			continue;

		closed[u] = 1;

		if (u == t)
			break;

		for (k = sAdjStart[u]; k < sAdjStart[u + 1]; k++)
		{
			int v = sAdj[k], c;

			if (closed[v])
				continue;

			c = cost[u] + RouteDist(g, u, v);

			if (c < cost[v])
			{
				cost[v] = c;
				par[v] = u;
				HeapPush(c + RouteDist(g, v, t), v);
			}
		}
	}

	if (!closed[t])
		return 0;

	for (i = t; i >= 0 && len < ROUTE_MAX_LEN; i = par[i])
		tmp[len++] = i;

	for (i = 0; i < len; i++)
		sRoute[i] = tmp[len - 1 - i];

	return len;
}

/* The point to hand the local planner as its goal. Falls back to the plain clamp whenever there is
 * no graph, no route, or the goal is already inside the window. */
void AlleycatRouteGoal(CAR_DATA* car, int goalX, int goalZ, int* outX, int* outZ)
{
	const ALLEYCAT_ROAD_GRAPH* g = &gAlleycat.road;
	int cx = car->hd.where.t[0], cz = car->hd.where.t[2];
	long long reach = (long long)(ALLEYCAT_MAP_SIZE / 2 - 2) * ALLEYCAT_MAP_STEP;
	long long goalD2 = AlleycatDist2(goalX, goalZ, cx, cz);
	int i, near = -1, nearAt = 0;
	long long nearD = 0, lim;

	*outX = goalX;
	*outZ = goalZ;

	if (!gAlleycat.routeGlobal || goalD2 <= reach * reach)
		return;

	if (!AlleycatEnsureRoadGraph() || g->nodeCount < 2)
		goto clamp;

	if (sAdjKey != RouteKey(g))
		RouteBuildAdj(g);

	/* where the car is on the current route: the nearest SEGMENT (a straight can be longer than any
	 * sensible off-route threshold, so the nodes alone say "lost" in the middle of one) */
	if (sRouteOk)
	{
		for (i = 0; i + 1 < sRouteN; i++)
		{
			const ALLEYCAT_ROAD_NODE* a = &g->nodes[sRoute[i]];
			const ALLEYCAT_ROAD_NODE* b = &g->nodes[sRoute[i + 1]];
			long long abx = (long long)b->x - a->x, abz = (long long)b->z - a->z;
			long long apx = (long long)cx - a->x, apz = (long long)cz - a->z;
			long long len2 = abx * abx + abz * abz, t = apx * abx + apz * abz, d;
			double f;

			if (len2 <= 0 || t <= 0)
				f = 0.0;
			else if (t >= len2)
				f = 1.0;
			else
				f = (double)t / (double)len2;

			d = AlleycatDist2(cx, cz, a->x + (int)(abx * f), a->z + (int)(abz * f));

			if (near < 0 || d < nearD)
			{
				near = i;
				nearAt = i;
				nearD = d;
			}
		}

		if (near < 0)
			nearD = 0x7fffffffffffLL;
	}

	{
		long long offLim = (long long)ROUTE_OFF_REPLAN + sRouteBaseD;
		int goalMoved = ALLEYCAT_ABS(goalX - sRouteGoalX) > ROUTE_GOAL_MOVE || ALLEYCAT_ABS(goalZ - sRouteGoalZ) > ROUTE_GOAL_MOVE;
		int lost = nearD > offLim * offLim && gAlleycat.tick - sRouteAt >= 45;

	if (!sRouteOk || goalMoved || lost)
	{
		int s = RouteNearest(g, cx, cz), t = RouteNearest(g, goalX, goalZ);

		sRouteOk = 0;
		sRouteN = 0;

		if (s >= 0 && t >= 0 && (sRouteN = RouteSearch(g, s, t)) > 0)
		{
			sRouteOk = 1;
			sRouteGoalX = goalX;
			sRouteGoalZ = goalZ;
			sRouteAt = gAlleycat.tick;
			sRouteBaseD = (int)sqrt((double)AlleycatDist2(cx, cz, g->nodes[s].x, g->nodes[s].z));
			nearAt = 0;
			AlleycatNavEvent("route_graph", sRouteN, s == t ? 0 : RouteDist(g, s, t));
		}
		else
			AlleycatNavEvent("route_graph_fail", s, t);
	}
	}

	if (!sRouteOk)
		goto clamp;

	/* the furthest node ahead that still sits inside the window, as long as every node on the way does */
	lim = reach * ROUTE_REACH_NUM / ROUTE_REACH_DEN;
	{
		int pick = -1;

		for (i = nearAt + 1; i < sRouteN; i++)
		{
			const ALLEYCAT_ROAD_NODE* nd = &g->nodes[sRoute[i]];

			if (AlleycatDist2(cx, cz, nd->x, nd->z) > lim * lim)
				break;

			pick = i;
		}

		if (pick < 0)
			pick = nearAt + 1 < sRouteN ? nearAt + 1 : sRouteN - 1;

		*outX = g->nodes[sRoute[pick]].x;
		*outZ = g->nodes[sRoute[pick]].z;

		/* the last node is the one beside the goal: once the window can hold the goal itself it is used */
	}

	return;

clamp:
	*outX = goalX;
	*outZ = goalZ;
}
