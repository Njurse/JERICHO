/*
 * alleycat_star.c -- A* over the alleycat_map grid. See alleycat_star.h.
 *
 * Lifted from mp/ai/aistar.c and namespaced (Alleycat*). Deliberately plain: a
 * fixed node pool indexed by sample, a linear scan for the best open node, and
 * an octile heuristic scaled to the cheapest possible step. No allocation, no
 * recursion, no engine calls - which is what lets the self-test drive it against
 * a hand-built grid.
 */

#include <string.h>

#include "alleycat_map.h"
#include "alleycat_star.h"

#define ALLEYCAT_STAR_OPEN		1
#define ALLEYCAT_STAR_CLOSED	2

typedef struct ALLEYCAT_STAR_NODE
{
	int	g;
	int	f;
	int	parent;
	unsigned char state;
} ALLEYCAT_STAR_NODE;

/* The pool is the whole grid: no node is ever visited twice, so nothing has to
 * grow. A local static rather than a struct field because a plan is a
 * short-lived, single-threaded operation and the game loop is single-threaded. */
static ALLEYCAT_STAR_NODE sNodes[ALLEYCAT_STAR_MAX_NODES];

static int AlleycatStarIndex(int ix, int iz)
{
	return iz * ALLEYCAT_MAP_SIZE + ix;
}

/* Octile distance between two samples, in 10/14 units, times the cheapest
 * sample cost. Admissible: no move can cost less than the min sample cost per
 * step, so this can never overestimate and A* stays optimal within its budget. */
#define ALLEYCAT_STAR_COST_MIN	100	/* must match the base cost in AlleycatMapCost */

static int AlleycatStarHeuristic(int ax, int az, int bx, int bz)
{
	int dx = (ax > bx) ? ax - bx : bx - ax;
	int dz = (az > bz) ? az - bz : bz - az;
	int diag = (dx < dz) ? dx : dz;
	int straight = ((dx > dz) ? dx : dz) - diag;

	return (straight * ALLEYCAT_STAR_STEP_STRAIGHT + diag * ALLEYCAT_STAR_STEP_DIAGONAL) * ALLEYCAT_STAR_COST_MIN / 10;
}

/* Is the midpoint of a diagonal step blocked? This is the corner-cut rule: a
 * car that may not clip a wall corner must not be routed through one. */
static int AlleycatStarCornerBlocked(const ALLEYCAT_MAP* map, int ix, int iz, int dx, int dz)
{
	if (dx == 0 || dz == 0)
		return 0;

	return AlleycatMapBlocked(map, ix + dx, iz) || AlleycatMapBlocked(map, ix, iz + dz);
}

int AlleycatStarLineClear(const ALLEYCAT_MAP* map, int fromX, int fromZ, int toX, int toZ)
{
	return AlleycatStarLineClearMargin(map, fromX, fromZ, toX, toZ, 0);
}

int AlleycatStarLineClearMargin(const ALLEYCAT_MAP* map, int fromX, int fromZ, int toX, int toZ, int margin)
{
	int dx, dz, span, k;
	int ix, iz, fix, fiz;
	int need = 0;

	if (!AlleycatMapValid(map))
		return 0;

	/* both ends have to be inside the window: off it we know nothing, and "I do
	 * not know" must never be reported as clear */
	if (!AlleycatMapSampleIndex(map, fromX, fromZ, &fix, &fiz))
		return 0;

	if (!AlleycatMapSampleIndex(map, toX, toZ, &ix, &iz))
		return 0;

	/* the clearance the line must keep: the margin asked for, but never more than
	 * either end already has (a start or goal in a tight spot must still be able to
	 * leave or arrive). Samples are 1 (open, touching a blocked one) and up. */
	if (margin > 0)
	{
		int cf = AlleycatMapClearance(map, fix, fiz);
		int ct = AlleycatMapClearance(map, ix, iz);

		need = margin;

		if (cf < need) need = cf;
		if (ct < need) need = ct;
	}

	dx = toX - fromX;
	dz = toZ - fromZ;

	if (dx == 0 && dz == 0)
		return !AlleycatMapBlocked(map, ix, iz);

	/* sampled at half a grid step, so a thin obstacle lying across the line cannot
	 * slip between two tests */
	{
		int adx = (dx < 0) ? -dx : dx;
		int adz = (dz < 0) ? -dz : dz;

		span = ((adx > adz) ? adx : adz) / (ALLEYCAT_MAP_STEP / 2);
	}

	if (span < 1)
		span = 1;

	for (k = 0; k <= span; k++)
	{
		int x = fromX + (int)(((long)dx * k) / span);
		int z = fromZ + (int)(((long)dz * k) / span);

		if (!AlleycatMapSampleIndex(map, x, z, &ix, &iz))
			return 0;

		if (AlleycatMapBlocked(map, ix, iz))
			return 0;

		if (need > 0 && AlleycatMapClearance(map, ix, iz) < need)
			return 0;
	}

	return 1;
}

/* Samples of a straight line that are NOT road: a smoothing shortcut must not
 * trade road for open ground, or the car cuts across lawns the A* avoided. */
static int StarLineOffRoad(const ALLEYCAT_MAP* map, int fx, int fz, int tx, int tz)
{
	int dx = tx - fx, dz = tz - fz, n, k, off = 0;
	int adx = dx < 0 ? -dx : dx, adz = dz < 0 ? -dz : dz;

	n = ((adx > adz) ? adx : adz) / (ALLEYCAT_MAP_STEP / 2);
	if (n < 1) n = 1;

	for (k = 0; k <= n; k++)
	{
		int ix, iz;

		if (AlleycatMapSampleIndex(map, fx + (int)(((long)dx * k) / n), fz + (int)(((long)dz * k) / n), &ix, &iz) &&
		    !AlleycatMapRoad(map, ix, iz))
			off++;
	}

	return off;
}

/* Reconstruct from a node back to the start, then smooth: keep a waypoint only
 * where the straight run to the following kept one stops being clear. */
static int AlleycatStarBuildPath(const ALLEYCAT_MAP* map, int goalNode, int fromX, int fromZ, ALLEYCAT_PATH* path)
{
	int chain[ALLEYCAT_STAR_MAX_NODES];
	int count = 0;
	int node = goalNode;
	int i, kept;

	/* walk the parents to the start */
	while (node >= 0 && count < ALLEYCAT_STAR_MAX_NODES)
	{
		chain[count++] = node;

		if (sNodes[node].parent == node)
			break;

		node = sNodes[node].parent;
	}

	if (count == 0)
		return 0;

	/* Waypoint 0 is where the car REALLY is, not the centre of the sample nearest it:
	 * the lattice is anchored to the world now, so those differ by up to half a
	 * sample, and a first leg that began off the car would read as cross-track
	 * error from the first frame. After that the chain is walked with a jump as far
	 * as line of sight allows - that IS the smoothing: a car steers at the next
	 * turning point, not at every grid step. */
	{
		path->wx[0] = fromX;
		path->wz[0] = fromZ;

		if (AlleycatMapRoad(map, chain[count - 1] % ALLEYCAT_MAP_SIZE, chain[count - 1] / ALLEYCAT_MAP_SIZE))
			path->onRoad++;

		kept = 1;
	}

	i = count - 1;	/* the start is already emitted */

	while (i > 0 && kept < ALLEYCAT_STAR_MAX_WAYPOINTS)
	{
		int ix = chain[i] % ALLEYCAT_MAP_SIZE;
		int iz = chain[i] / ALLEYCAT_MAP_SIZE;
		int j, best = i - 1;	/* at worst the next node along: always a legal move */

		for (j = i - 1; j >= 0; j--)
		{
			int nx = chain[j] % ALLEYCAT_MAP_SIZE;
			int nz = chain[j] / ALLEYCAT_MAP_SIZE;
			int ax, az, bx, bz;

			AlleycatMapWorld(map, ix, iz, &ax, &az);
			AlleycatMapWorld(map, nx, nz, &bx, &bz);

			/* the first leg leaves from the car itself, not from its sample */
			if (i == count - 1)
			{
				ax = fromX;
				az = fromZ;
			}

			if (!AlleycatStarLineClearMargin(map, ax, az, bx, bz, ALLEYCAT_STAR_SMOOTH_MARGIN))
				break;

			/* keep to the road the A* chose: the chain's own off-road count
			 * (two line samples per node) is the most the shortcut may have */
			{
				int k, chainOff = 0;

				for (k = j; k <= i; k++)
					if (!AlleycatMapRoad(map, chain[k] % ALLEYCAT_MAP_SIZE, chain[k] / ALLEYCAT_MAP_SIZE))
						chainOff++;

				if (StarLineOffRoad(map, ax, az, bx, bz) > chainOff * 2 + 1)
					continue;
			}

			best = j;
		}

		{
			int wx, wz;

			AlleycatMapWorld(map, chain[best] % ALLEYCAT_MAP_SIZE, chain[best] / ALLEYCAT_MAP_SIZE, &wx, &wz);

			path->wx[kept] = wx;
			path->wz[kept] = wz;

			if (AlleycatMapRoad(map, chain[best] % ALLEYCAT_MAP_SIZE, chain[best] / ALLEYCAT_MAP_SIZE))
				path->onRoad++;

			kept++;
		}

		i = best;
	}

	path->waypoints = kept;
	path->goalX = path->wx[kept > 0 ? kept - 1 : 0];
	path->goalZ = path->wz[kept > 0 ? kept - 1 : 0];

	return kept > 0;
}

int AlleycatStarPlan(const ALLEYCAT_MAP* map, int fromX, int fromZ, int toX, int toZ, ALLEYCAT_PATH* path)
{
	int six, siz, gix, giz;
	int startNode, goalNode;
	int expanded = 0;
	int bestPartial = -1, bestPartialH = 0;
	int found = 0;
	int i;

	if (path == NULL)
		return 0;

	path->waypoints = 0;
	path->complete = 0;
	path->expanded = 0;
	path->cost = 0;
	path->onRoad = 0;
	path->goalX = fromX;
	path->goalZ = fromZ;

	if (!AlleycatMapValid(map))
		return 0;

	if (!AlleycatMapSampleIndex(map, fromX, fromZ, &six, &siz))
		return 0;

	if (!AlleycatMapSampleIndex(map, toX, toZ, &gix, &giz))
		return 0;

	if (!AlleycatMapNearestOpen(map, six, siz, &six, &siz))
		return 0;	/* walled in: genuinely nowhere to go */

	if (AlleycatMapBlocked(map, gix, giz))
		AlleycatMapNearestOpen(map, gix, giz, &gix, &giz);

	startNode = AlleycatStarIndex(six, siz);
	goalNode = AlleycatStarIndex(gix, giz);

	for (i = 0; i < ALLEYCAT_STAR_MAX_NODES; i++)
	{
		sNodes[i].g = 0;
		sNodes[i].f = 0;
		sNodes[i].state = 0;
		sNodes[i].parent = -1;
	}

	sNodes[startNode].parent = startNode;	/* its own parent marks the start */
	sNodes[startNode].g = 0;
	sNodes[startNode].f = AlleycatStarHeuristic(six, siz, gix, giz);
	sNodes[startNode].state = ALLEYCAT_STAR_OPEN;

	bestPartial = startNode;
	bestPartialH = sNodes[startNode].f;

	while (expanded < ALLEYCAT_STAR_EXPANSIONS)
	{
		int current = -1;
		int bestF = 0;
		int cx, cz, dx, dz;

		/* the best open node. A linear scan: the pool is ~2400 entries, so a heap
		 * would be more code for no measurable gain, and a scan on the node index
		 * breaks ties the same way every time. */
		for (i = 0; i < ALLEYCAT_STAR_MAX_NODES; i++)
		{
			if (sNodes[i].state != ALLEYCAT_STAR_OPEN)
				continue;

			if (current < 0 || sNodes[i].f < bestF)
			{
				current = i;
				bestF = sNodes[i].f;
			}
		}

		if (current < 0)
			break;	/* nothing left to expand */

		if (current == goalNode)
		{
			found = 1;
			break;
		}

		sNodes[current].state = ALLEYCAT_STAR_CLOSED;
		expanded++;

		cx = current % ALLEYCAT_MAP_SIZE;
		cz = current / ALLEYCAT_MAP_SIZE;

		/* remember the closest we ever got, for the incomplete case */
		{
			int h = AlleycatStarHeuristic(cx, cz, gix, giz);

			if (h < bestPartialH)
			{
				bestPartialH = h;
				bestPartial = current;
			}
		}

		for (dz = -1; dz <= 1; dz++)
		{
			for (dx = -1; dx <= 1; dx++)
			{
				int nx, nz, n, step, g;

				if (dx == 0 && dz == 0)
					continue;

				nx = cx + dx;
				nz = cz + dz;

				if (nx < 0 || nz < 0 || nx >= ALLEYCAT_MAP_SIZE || nz >= ALLEYCAT_MAP_SIZE)
					continue;

				n = AlleycatStarIndex(nx, nz);

				if (sNodes[n].state == ALLEYCAT_STAR_CLOSED)
					continue;

				if (AlleycatMapBlocked(map, nx, nz))
					continue;

				if (AlleycatStarCornerBlocked(map, cx, cz, dx, dz))
					continue;

				step = (dx != 0 && dz != 0) ? ALLEYCAT_STAR_STEP_DIAGONAL : ALLEYCAT_STAR_STEP_STRAIGHT;

				/* the step costs both ends, so a route pays for entering a bad
				 * sample as well as leaving one */
				g = sNodes[current].g +
					step * (AlleycatMapCost(map, cx, cz) + AlleycatMapCost(map, nx, nz)) / 20 +
					AlleycatMapMoveCost(map, nx, nz, dx, dz);

				/* turn penalty: a route that changes direction between samples is a
				 * staircase through the grid, i.e. a wiggly drive. Charging for the
				 * turn makes the planner prefer straight, fast roads even when the
				 * wiggly route is otherwise marginally shorter. */
				if (map->turnCost > 0 && sNodes[current].parent >= 0)
				{
					int px = sNodes[current].parent % ALLEYCAT_MAP_SIZE;
					int pz = sNodes[current].parent / ALLEYCAT_MAP_SIZE;

					if (cx - px != dx || cz - pz != dz)
						g += map->turnCost;
				}

				if (sNodes[n].state == ALLEYCAT_STAR_OPEN && g >= sNodes[n].g)
					continue;

				sNodes[n].parent = current;
				sNodes[n].g = g;
				sNodes[n].f = g + AlleycatStarHeuristic(nx, nz, gix, giz);
				sNodes[n].state = ALLEYCAT_STAR_OPEN;
			}
		}
	}

	path->expanded = expanded;
	path->complete = found;

	if (found)
	{
		if (!AlleycatStarBuildPath(map, goalNode, fromX, fromZ, path))
			return 0;

		path->cost = sNodes[goalNode].g;
		return 1;
	}

	/* Out of budget, or the goal is walled off. Either way the useful answer is
	 * the closest point we did reach: a car that needs to be somewhere else
	 * drives there and re-plans. */
	if (bestPartial >= 0 && bestPartial != startNode)
	{
		if (AlleycatStarBuildPath(map, bestPartial, fromX, fromZ, path))
		{
			path->cost = sNodes[bestPartial].g;
			return 0;
		}
	}

	return 0;
}
