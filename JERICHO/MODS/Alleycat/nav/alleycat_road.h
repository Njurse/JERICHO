#ifndef ALLEYCAT_ROAD_H
#define ALLEYCAT_ROAD_H

/* ------------------------------------------------------------------
 * alleycat_road.h -- the engine's road GRAPH, as nodes, edges and CSR
 * adjacency for city-wide routing.
 *
 * Pure header (no engine includes), so host-side tests and the pure macro
 * router (alleycat_route.c) can construct and traverse graphs without the
 * game exe.
 *
 *   - a NODE is a road surface (straight, curve or junction).
 *     * Straights sit at (Midx, Midz) with endpoints A (-length/2) and
 *       B (+length/2) along `angle`.
 *     * Curves sit on the TRUE ARC MIDPOINT at centreline radius
 *       `inside * 1024 + numLanes * 512` around circle centre (centerX,
 *       centerZ) -- NOT at (Midx, Midz), which in Driver 2 is the circle's
 *       centre of curvature off the road. Endpoints A and B sit at
 *       `startAngle` and `endAngle`.
 *     * Junctions carry no position in DRIVER2_JUNCTION; each is placed at
 *       the average of the exact road ENDPOINTS (ConnectIdx[0..1] -> End B,
 *       ConnectIdx[2..3] -> End A) that enter the intersection.
 *   - an EDGE is a deduplicated undirected connection between two surfaces,
 *     indexed into a bidirectional CSR adjacency table (`adjStart`, `adjTo`,
 *     `adjEdge`, `adjDist`) by AlleycatRoadFinalize().
 * ------------------------------------------------------------------ */

#ifdef __cplusplus
extern "C" {
#endif

#define ALLEYCAT_ROAD_MAX_NODES	4096
#define ALLEYCAT_ROAD_MAX_EDGES	8192
#define ALLEYCAT_ROAD_MAX_ADJ	(ALLEYCAT_ROAD_MAX_EDGES * 2)
#define ALLEYCAT_ROAD_SURF_MAX	8192	/* engine surface index mask is 0x1FFF */

/* node kinds, matching the engine's surface encoding */
#define ALLEYCAT_ROAD_STRAIGHT	0
#define ALLEYCAT_ROAD_CURVE	1
#define ALLEYCAT_ROAD_JUNCTION	2

/* traffic flow flags along the surface's End A -> End B axis */
#define ALLEYCAT_ROAD_DIR_AB	0x01	/* AI traffic flows End A -> End B */
#define ALLEYCAT_ROAD_DIR_BA	0x02	/* AI traffic flows End B -> End A */
#define ALLEYCAT_ROAD_DIR_BOTH	0x03

typedef struct ALLEYCAT_ROAD_NODE
{
	int	surfId;			/* engine surface id (index | kind bits) */
	int	kind;			/* ALLEYCAT_ROAD_* */
	int	x, y, z;		/* world units: on-road midpoint or intersection centre */
	int	ax, az;			/* End A world coords (-length/2 or startAngle) */
	int	bx, bz;			/* End B world coords (+length/2 or endAngle) */
	int	length;			/* segment / arc length in world units (0 for junction) */
	int	angle;			/* tangent heading at midpoint along A->B (0..4095) */
	int	centerX, centerZ;	/* curve circle centre (0 for straight/junction) */
	int	radius;			/* curve centreline radius in world units (0 otherwise) */
	int	startAngle, endAngle;	/* curve arc angles 0..4095 (0 otherwise) */
	int	numLanes;		/* ROAD_LANES_COUNT (lane pairs; 0 for junction) */
	int	speedLimit;		/* 0..3 (ROAD_SPEED_LIMIT; 0 for junction) */
	unsigned char	dirMask;	/* ALLEYCAT_ROAD_DIR_* */
	unsigned char	hasAiLanes;	/* 1 if >=1 non-parking AI lane (or junction) */
	unsigned short	degree;		/* neighbor count, filled by AlleycatRoadFinalize */
} ALLEYCAT_ROAD_NODE;

typedef struct ALLEYCAT_ROAD_EDGE
{
	int	a, b;		/* node indices (canonical: a < b) */
} ALLEYCAT_ROAD_EDGE;

typedef struct ALLEYCAT_ROAD_GRAPH
{
	int	valid;
	int	nodeCount;
	int	edgeCount;
	int	adjCount;

	/* what the engine reported, for the log / dump cross-check */
	int	straights;
	int	curves;
	int	junctions;

	ALLEYCAT_ROAD_NODE	nodes[ALLEYCAT_ROAD_MAX_NODES];
	ALLEYCAT_ROAD_EDGE	edges[ALLEYCAT_ROAD_MAX_EDGES];

	/* O(1) surface-id -> node index tables (-1 when unmapped) */
	short	straightNode[ALLEYCAT_ROAD_SURF_MAX];
	short	curveNode[ALLEYCAT_ROAD_SURF_MAX];
	short	junctionNode[ALLEYCAT_ROAD_SURF_MAX];

	/* O(1) per-node edge dedup chain used during graph construction */
	short	firstEdge[ALLEYCAT_ROAD_MAX_NODES];
	short	nextEdge[ALLEYCAT_ROAD_MAX_EDGES];

	/* CSR bidirectional adjacency, built by AlleycatRoadFinalize():
	 * neighbors of node u live at k = adjStart[u] .. adjStart[u + 1] - 1 */
	int	adjStart[ALLEYCAT_ROAD_MAX_NODES + 1];
	short	adjTo[ALLEYCAT_ROAD_MAX_ADJ];
	short	adjEdge[ALLEYCAT_ROAD_MAX_ADJ];
	int	adjDist[ALLEYCAT_ROAD_MAX_ADJ];	/* travel distance in world units (>= Euclidean) */

	int	truncated;	/* 1 when a table hit its cap and entries were dropped */
} ALLEYCAT_ROAD_GRAPH;

/* Pure graph construction & lookup helpers (defined in alleycat_route.c so host
 * tests can build synthetic graphs with no engine linked). */
void AlleycatRoadInit(ALLEYCAT_ROAD_GRAPH* graph);
int  AlleycatRoadAddNode(ALLEYCAT_ROAD_GRAPH* graph, const ALLEYCAT_ROAD_NODE* node);
int  AlleycatRoadAddSimpleNode(ALLEYCAT_ROAD_GRAPH* graph, int surfId, int kind,
	int x, int y, int z, int lanes, int speedLimit);
void AlleycatRoadAddEdge(ALLEYCAT_ROAD_GRAPH* graph, int a, int b);
int  AlleycatRoadFinalize(ALLEYCAT_ROAD_GRAPH* graph);

/* O(1) node index lookup for an engine surface id, or -1. Pure. */
int  AlleycatRoadNodeForSurf(const ALLEYCAT_ROAD_GRAPH* graph, int surfId);

/* Enumerate the engine's road tables into `graph` and finalize CSR adjacency.
 * Returns 1 when a level's road data is loaded and the graph was built, 0
 * otherwise (frontend, no level). Defined in alleycat_road.c. */
int  AlleycatRoadBuild(ALLEYCAT_ROAD_GRAPH* graph);

/* Write `graph` to Alleycat_roadgraph.json + Alleycat_roadgraph.obj in the working
 * directory (the OBJ in world/4096, X mirrored). Returns 1 when something was
 * written. Defined in alleycat_dump.c. */
int  AlleycatDumpRoadGraph(const ALLEYCAT_ROAD_GRAPH* graph);

#ifdef __cplusplus
}
#endif

#endif /* ALLEYCAT_ROAD_H */
