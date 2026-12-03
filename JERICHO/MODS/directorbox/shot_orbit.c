/*
 * shot_orbit.c — Director Box shot: ORBIT, a moving shot.
 *
 * The camera carries the framing around the subject through 180 degrees, from
 * the rear quarter to the front quarter, at a constant radius and height. The
 * aim is recomputed every frame, so the subject stays centred while the world
 * sweeps past behind it.
 */
#include "directorbox.h"

#define ORBIT_START_AZ	60	/* degrees from the subject's heading */
#define ORBIT_SWEEP	-180
#define ORBIT_DIST	1450
#define ORBIT_HEIGHT	450

static void place(DB_STATE* st, JER_ARGS_CAMERA* a)
{
	int az = ORBIT_START_AZ + (int)lround((double)ORBIT_SWEEP * dbProgress(st));

	dbPlaceDirected(st, a, az, ORBIT_DIST, ORBIT_HEIGHT);
}

const DB_SHOTDEF gDbShotOrbit = { "ORBIT", NULL, place, NULL, 0, DB_MOVING_MIN_MS };
