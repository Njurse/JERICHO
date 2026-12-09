#ifndef ALLEYCAT_ROUTE_H
#define ALLEYCAT_ROUTE_H

/* ------------------------------------------------------------------
 * alleycat_route.h -- PURE city-wide road-graph router (macro navigation).
 *
 * Engine-free, zero heap allocation, C99 and C++ compatible. Operates over
 * ALLEYCAT_ROAD_GRAPH (alleycat_road.h) to bridge city-scale destinations
 * down to the local 12,544-unit occupancy-grid A* planner:
 *
 *   - AlleycatRouteSnap / Ex   snap any city-wide point to a road surface
 *   - AlleycatRoutePlan        binary-heap A* across the road graph
 *   - AlleycatRouteFlee        multi-block topological escape away from threats
 *   - AlleycatRouteWander      continuous multi-block forward joyride route
 *   - AlleycatRouteHorizon     advance cursor & extract the micro-window goal
 * ------------------------------------------------------------------ */

#include <stddef.h>
#include "alleycat_road.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ALLEYCAT_ROUTE_MAX_NODES	256
#define ALLEYCAT_ROUTE_BLACKLIST_MAX	16
#define ALLEYCAT_ROUTE_BLACKLIST_COST	250000

typedef struct ALLEYCAT_ROUTE_BLACKLIST
{
	int	edgeIdx[ALLEYCAT_ROUTE_BLACKLIST_MAX];
	int	untilTick[ALLEYCAT_ROUTE_BLACKLIST_MAX];
	int	cursor;
} ALLEYCAT_ROUTE_BLACKLIST;

typedef struct ALLEYCAT_ROUTE_OPTS
{
	int	startHeading;		/* 0..4095 game heading (0=+Z, 1024=+X), or -1 */
	int	uturnPenalty;		/* surcharge for >120 deg reversals (default 4500) */
	int	turnPenalty;		/* surcharge for ~75..120 deg turns (default 600) */
	int	deadEndPenalty;		/* surcharge for non-goal degree-1 nodes (default 9000) */
	int	wrongWayPenalty;	/* surcharge for stepping against a one-way road (default 7500) */
	int	speedWeight;		/* 1 = weight distance by speedLimit/lanes (default 1) */
	int	threatX, threatZ;	/* optional threat position to avoid */
	int	threatRadius;		/* <=0 = off; >0 = repulse nodes inside this radius */
	int	threatPenalty;		/* max cost added at threat centre (default 24000) */
	int	nowTick;		/* current frame tick for blacklist expiry */
	const ALLEYCAT_ROUTE_BLACKLIST* blacklist;
} ALLEYCAT_ROUTE_OPTS;

typedef struct ALLEYCAT_ROUTE
{
	int	count;					/* waypoints in nodes[] (0 = empty) */
	int	nodes[ALLEYCAT_ROUTE_MAX_NODES];	/* road graph node indices, start -> goal */
	int	edges[ALLEYCAT_ROUTE_MAX_NODES];	/* graph edge index nodes[k]->nodes[k+1] (-1 at end) */
	int	wx[ALLEYCAT_ROUTE_MAX_NODES];		/* cached node world X */
	int	wz[ALLEYCAT_ROUTE_MAX_NODES];		/* cached node world Z */
	int	complete;				/* 1 = reached goalNode, 0 = partial/truncated */
	int	expanded;				/* A* / Dijkstra nodes expanded */
	int	totalDist;				/* geometric polyline length (world units) */
	int	totalCost;				/* weighted A* cost */
	int	cursor;					/* monotonic progress segment index (0..count-1) */
	int	goalNode;				/* target road node index */
} ALLEYCAT_ROUTE;

/* Reset a route or blacklist. */
void AlleycatRouteClear(ALLEYCAT_ROUTE* route);
void AlleycatRouteDefaultOpts(ALLEYCAT_ROUTE_OPTS* opts);

void AlleycatRouteBlacklistClear(ALLEYCAT_ROUTE_BLACKLIST* bl);
void AlleycatRouteBlacklistAdd(ALLEYCAT_ROUTE_BLACKLIST* bl, int edgeIdx, int untilTick);
int  AlleycatRouteBlacklistHas(const ALLEYCAT_ROUTE_BLACKLIST* bl, int edgeIdx, int nowTick);

/* Find the nearest road-graph surface to (x, z) across the entire city, using
 * true segment/arc geometry (not just midpoints). `heading` (0..4095, or -1)
 * breaks ties at intersections/overpasses; `maxDist` (<=0 = unlimited) caps
 * the centreline distance. Returns 1 and writes *outNode, or 0 when none. */
int  AlleycatRouteSnap(const ALLEYCAT_ROAD_GRAPH* graph, int x, int z, int maxDist, int* outNode);
int  AlleycatRouteSnapEx(const ALLEYCAT_ROAD_GRAPH* graph, int x, int z, int heading, int maxDist, int* outNode);

/* Plan a city-wide route from `startNode` to `goalNode` with binary-heap A*.
 * `opts` may be NULL for defaults. Returns 1 when `goalNode` was reached, 0
 * when disconnected/truncated (in which case `route` still holds the best
 * partial route toward `goalNode` whenever `route->count > 0`). */
int  AlleycatRoutePlan(const ALLEYCAT_ROAD_GRAPH* graph, int startNode, int goalNode,
	const ALLEYCAT_ROUTE_OPTS* opts, ALLEYCAT_ROUTE* route);

/* Multi-block topological escape away from (threatX, threatZ): searches outward
 * along the road network, avoids driving through the threat or into dead-end
 * cul-de-sacs, and builds a committed escape route. Returns 1 when a route was built. */
int  AlleycatRouteFlee(const ALLEYCAT_ROAD_GRAPH* graph, int startNode, int startHeading,
	int threatX, int threatZ, const ALLEYCAT_ROUTE_BLACKLIST* blacklist, int nowTick,
	ALLEYCAT_ROUTE* route);

/* Multi-block continuous wander route (14k..34k units ahead in a forward cone,
 * avoiding U-turns and dead-ends). Deterministic for a given `seed`. */
int  AlleycatRouteWander(const ALLEYCAT_ROAD_GRAPH* graph, int startNode, int startHeading,
	unsigned int seed, const ALLEYCAT_ROUTE_BLACKLIST* blacklist, int nowTick,
	ALLEYCAT_ROUTE* route);

/* Advance `route->cursor` monotonically from (carX, carZ) and walk forward up
 * to `maxRadius` world units along the macro route polyline to produce the
 * micro-planner's local horizon target (*outX, *outZ), guaranteed within
 * `maxRadius` of the car. Optional *outSegStart / *outSegEnd receive the
 * active macro node range inside the window. Returns 1 when valid. */
int  AlleycatRouteHorizon(ALLEYCAT_ROUTE* route, int carX, int carZ, int maxRadius,
	int* outX, int* outZ, int* outSegStart, int* outSegEnd);

/* The graph edge index currently being traversed at `route->cursor`, or -1. */
int  AlleycatRouteActiveEdge(const ALLEYCAT_ROUTE* route);

/* Remaining polyline distance from the car's projection at/after `route->cursor`
 * to the final node of `route` (world units). */
int  AlleycatRouteRemainingDist(const ALLEYCAT_ROUTE* route, int carX, int carZ);

#ifdef __cplusplus
}
#endif

#endif /* ALLEYCAT_ROUTE_H */
