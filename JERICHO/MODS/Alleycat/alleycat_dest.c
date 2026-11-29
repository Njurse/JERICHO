/*
 * alleycat_dest.c -- the Drive-to destination: where it may be, and getting it onto a road.
 *
 * A point comes off the map as a raw world position. Three things make it one the car can
 * drive to:
 *
 *   1. INSIDE THE LEVEL. Clamped a couple of cells off the edge (the level's bounds are
 *      units_across_halved / units_down_halved, as in alleycat_map.c), so a pick at the
 *      border neither sends the car out of the world nor leaves the planner nothing to
 *      sample around the goal.
 *   2. ON A ROAD, where the engine can say. RoadInCell is answered for the ground that is
 *      streamed in around the car; for a far pick it says nothing, and the point stays as
 *      picked until...
 *   3. ...it enters the planner's window. AlleycatDestRefine then pulls it onto the nearest
 *      road SAMPLE of the planner's own grid, once - so the car arrives on the same road
 *      surface the plan runs on.
 */

#include "alleycat_internal.h"
#include "alleycat_behavior.h"

#include "dr2roads.h"	/* RoadInCell */
#include "map.h"	/* units_across_halved, units_down_halved, MAP_CELL_SIZE */

#include "jer_config.h"

#define ALLEYCAT_DEST_EDGE	(2 * MAP_CELL_SIZE)	/* kept this far inside the level */
#define ALLEYCAT_DEST_ROAD_REACH	6000		/* how far the engine road search looks */
#define ALLEYCAT_DEST_ROAD_STEP	150
#define ALLEYCAT_DEST_SAMPLE_REACH	16		/* samples the grid search looks around */

static int AlleycatDestClamp(int v, int halved)
{
	int lim = halved - ALLEYCAT_DEST_EDGE;

	if (lim < 0)
		lim = 0;

	return v < -lim ? -lim : (v > lim - 1 ? lim - 1 : v);
}

/* the nearest road the ENGINE can see: expanding rings, as the sandbox's map teleport does */
static int AlleycatDestEngineRoad(int* x, int* z, int y)
{
	static const int DX[8] = { 1, 1, 0, -1, -1, -1, 0, 1 };
	static const int DZ[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
	int r, i;

	for (r = 0; r <= ALLEYCAT_DEST_ROAD_REACH; r += ALLEYCAT_DEST_ROAD_STEP)
	{
		for (i = 0; i < 8; i++)
		{
			VECTOR p;
			int d = (DX[i] != 0 && DZ[i] != 0) ? (r * 7) / 10 : r;

			p.vx = AlleycatDestClamp(*x + DX[i] * d, units_across_halved);
			p.vz = AlleycatDestClamp(*z + DZ[i] * d, units_down_halved);
			p.vy = y;

			if (RoadInCell(&p))
			{
				*x = p.vx;
				*z = p.vz;
				return 1;
			}
		}
	}

	return 0;
}

void AlleycatDestSet(int x, int z, int y)
{
	x = AlleycatDestClamp(x, units_across_halved);
	z = AlleycatDestClamp(z, units_down_halved);

	AlleycatDestEngineRoad(&x, &z, y);

	gAlleycat.destX = x;
	gAlleycat.destZ = z;
	gAlleycat.destSet = 1;
	gAlleycat.destSnapped = 0;
	gAlleycat.destArrived = 0;

	jer_config_set_int("Alleycat", ALLEYCAT_CFG_MODE, ALLEYCAT_MODE_DRIVETO);
	gAlleycat.mode = ALLEYCAT_MODE_DRIVETO;
	AlleycatLogState("destination");
}

void AlleycatDestCancel(void)
{
	gAlleycat.destSet = 0;
	gAlleycat.destSnapped = 0;
	gAlleycat.destArrived = 0;

	/* Drive to with nowhere to go would only hold the car still: give it back */
	if (gAlleycat.mode == ALLEYCAT_MODE_DRIVETO)
	{
		gAlleycat.mode = ALLEYCAT_MODE_MANUAL;
		jer_config_set_int("Alleycat", ALLEYCAT_CFG_MODE, ALLEYCAT_MODE_MANUAL);
	}
}

void AlleycatDestRefine(void)
{
	int cx, cz, dx, dz, r, bx = 0, bz = 0, best = -1;

	if (!gAlleycat.destSet || gAlleycat.destSnapped || !AlleycatMapValid(&gAlleycat.map))
		return;

	/* still beyond the window: the clamp in the behavior is steering for its edge */
	if (!AlleycatMapSampleIndex(&gAlleycat.map, gAlleycat.destX, gAlleycat.destZ, &cx, &cz))
		return;

	for (dz = -ALLEYCAT_DEST_SAMPLE_REACH; dz <= ALLEYCAT_DEST_SAMPLE_REACH; dz++)
	{
		for (dx = -ALLEYCAT_DEST_SAMPLE_REACH; dx <= ALLEYCAT_DEST_SAMPLE_REACH; dx++)
		{
			int ix = cx + dx, iz = cz + dz;

			if (ix < 0 || iz < 0 || ix >= ALLEYCAT_MAP_SIZE || iz >= ALLEYCAT_MAP_SIZE)
				continue;

			if (!AlleycatMapRoad(&gAlleycat.map, ix, iz))
				continue;

			r = dx * dx + dz * dz;

			if (best < 0 || r < best)
			{
				best = r;
				AlleycatMapWorld(&gAlleycat.map, ix, iz, &bx, &bz);
			}
		}
	}

	if (best >= 0)
	{
		gAlleycat.destX = bx;
		gAlleycat.destZ = bz;
	}

	gAlleycat.destSnapped = 1;	/* once, found or not: no road near it means it is open ground */
}
