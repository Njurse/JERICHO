/*
 * alleycat_roadinfo.c -- the road under the car: its speed limit and its traffic
 * lights (Evade). See alleycat_drive.h.
 */

#include "drive/alleycat_drive_priv.h"

/* The road surface under a world point, probed at the ground there (the same
 * way the occupancy grid reads JerRoadAt). 0 off the level or off the road. */
static int AlleycatRoadUnder(int x, int z, JER_ROAD_INFO* out)
{
	VECTOR v;

	if (x + units_across_halved < 0 || x - units_across_halved >= 0 ||
	    z + units_down_halved < 0 || z - units_down_halved >= 0)
		return 0;

	v.vx = x;
	v.vy = 0;
	v.vz = z;
	v.vy = MapHeight(&v);

	return JerRoadInfoAt(x, v.vy, z, out);
}

int AlleycatDriveRoadLimit(CAR_DATA* car, int fallback)
{
	JER_ROAD_INFO info;
	int id;

	if (car == NULL || !AlleycatRoadUnder(car->hd.where.t[0], car->hd.where.t[2], &info))
		return fallback;

	/* a junction carries no lane data (dr2roads.c JerRoadInfoAt): keep the limit
	 * of the road the car came from */
	if (info.kind == 2)
		return fallback;

	/* the civ AI's own table, indexed the way civ_ai.c / felony.c index it */
	id = info.speedLimit;

	if (id < 0) id = 0;
	if (id > 2) id = 2;

	return speedLimits[id];
}

/* The junction-ahead light test, read the way the engine's own red-light felony
 * reads it (felony.c CheckPlayerMiscFelonies): the junction has lights when
 * `flags & 1`, the exit the car enters by is the one whose ExitIdx is the road it
 * is on, and that exit's phase is junctionLightsPhase[exit & 1] - 3 green, 2
 * amber, 1 red (civ_ai.c TrafficLightCycle). Probes straight down the car's
 * heading in 300-unit steps out to `range`. */
int AlleycatDriveStopLightAhead(CAR_DATA* car, int range, int* distOut)
{
	JER_ROAD_INFO here, ahead;
	int cx, cz, dir, d, i;

	if (distOut != NULL)
		*distOut = 0;

	if (car == NULL)
		return 0;

	cx = car->hd.where.t[0];
	cz = car->hd.where.t[2];
	dir = car->hd.direction & 0xfff;

	/* already in the junction (or off the road): never stop half way across */
	if (!AlleycatRoadUnder(cx, cz, &here) || here.kind == 2)
		return 0;

	for (d = 300; d <= range; d += 300)
	{
		int px = cx + (int)((long long)d * RSIN(dir) / 4096);
		int pz = cz + (int)((long long)d * RCOS(dir) / 4096);
		int exitId = -1, phase;

		if (!AlleycatRoadUnder(px, pz, &ahead))
			continue;

		if (ahead.kind != 2)
			continue;	/* still road: keep looking */

		/* the first junction ahead decides: no lights, or not entered from
		 * this road (a turn across it), is not ours to wait for */
		if (ahead.surfId < 0 || !(GET_JUNCTION(ahead.surfId)->flags & 1))
			return 0;

		for (i = 0; i < 4; i++)
		{
			if (ahead.connect[i] == here.surfId)
			{
				exitId = i;
				break;
			}
		}

		if (exitId < 0)
			return 0;

		phase = junctionLightsPhase[exitId & 1];

		if (phase == 3)
			return 0;	/* green */

		/* amber close to the line: go, the way a driver does */
		if (phase == 2 && d <= 600)
			return 0;

		if (distOut != NULL)
			*distOut = d;

		return 1;
	}

	return 0;
}
