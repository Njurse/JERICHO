/*
 * alleycat_dest.c -- the Drive-to destination: where it may be, and getting it onto a road.
 *
 * A point comes off the map as a raw world position. Clamp it inside the level, then
 * snap it to the nearest node in the engine road graph. The graph contains the actual
 * road surfaces for the whole loaded level, so this works for distant map picks too;
 * it does not depend on the occupancy grid's current window or RoadInCell's streamed area.
 *
 * If the graph is not available, the existing planner-window refinement remains as a
 * fallback once the destination enters the occupancy grid.
 */

#include "alleycat_internal.h"
#include "alleycat_behavior.h"

#include "map.h"	/* units_across_halved, units_down_halved, MAP_CELL_SIZE */

#include "jer_config.h"

#define ALLEYCAT_DEST_EDGE	(2 * MAP_CELL_SIZE)	/* kept this far inside the level */
#define ALLEYCAT_DEST_SAMPLE_REACH	16		/* samples the grid fallback looks around */

static int AlleycatDestClamp(int v, int halved)
{
	int lim = halved - ALLEYCAT_DEST_EDGE;

	if (lim < 0)
		lim = 0;

	return v < -lim ? -lim : (v > lim - 1 ? lim - 1 : v);
}

void AlleycatDestSet(int x, int z, int y)
{
	int snapped = 0;
	int node;

	(void)y; /* graph nodes already carry their own world-space road height */

	x = AlleycatDestClamp(x, units_across_halved);
	z = AlleycatDestClamp(z, units_down_halved);

	/* Unlike RoadInCell, the extracted graph covers the entire loaded level.
	 * Compare real world-space distances so the selected node is genuinely nearest,
	 * regardless of which direction a ring search happens to visit first. */
	if (AlleycatEnsureRoadGraph())
	{
		node = AlleycatRoadNearestNode(&gAlleycat.road, x, z);
		if (node >= 0)
		{
			x = gAlleycat.road.nodes[node].x;
			z = gAlleycat.road.nodes[node].z;
			snapped = 1;
		}
	}

	gAlleycat.destX = x;
	gAlleycat.destZ = z;
	gAlleycat.destSet = 1;
	gAlleycat.destSnapped = snapped;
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
