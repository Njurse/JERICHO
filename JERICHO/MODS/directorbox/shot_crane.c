/*
 * shot_crane.c — Director Box shot: CRANE, a moving shot.
 *
 * Starts low and close behind the subject, then rises while pulling back and
 * swinging round to the front quarter. Smoothstep over the shot keeps the start
 * and end gentle; the aim tracks the car throughout.
 */
#include "directorbox.h"

#define CRANE_START_AZ		0	/* degrees from the subject's heading */
#define CRANE_END_AZ		160
#define CRANE_START_DIST	950	/* world units */
#define CRANE_END_DIST		2300
#define CRANE_START_HEIGHT	180
#define CRANE_END_HEIGHT	1400

static void place(DB_STATE* st, JER_ARGS_CAMERA* a)
{
	double p = dbProgress(st);
	double e = p * p * (3.0 - 2.0 * p);
	int az = CRANE_START_AZ + (int)lround((double)(CRANE_END_AZ - CRANE_START_AZ) * e);
	int dist = CRANE_START_DIST + (int)lround((double)(CRANE_END_DIST - CRANE_START_DIST) * e);
	int height = CRANE_START_HEIGHT + (int)lround((double)(CRANE_END_HEIGHT - CRANE_START_HEIGHT) * e);

	dbPlaceDirected(st, a, az, dist, height);
}

const DB_SHOTDEF gDbShotCrane = { "CRANE", NULL, place, NULL, 0, DB_MOVING_MIN_MS };
