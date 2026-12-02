/*
 * shot_chase.c — Director Box shot: CHASE (behind and slightly above).
 * Azimuth 0 deg from the subject's heading (0 = behind, 180 = ahead),
 * 1150 units out, 400 up (scaled down for a pedestrian).
 */
#include "directorbox.h"

static void place(DB_STATE* st, JER_ARGS_CAMERA* a)
{
	dbPlaceDirected(st, a, 0, 1150, 400);
}

const DB_SHOTDEF gDbShotChase = { "CHASE", NULL, place, NULL, 0 };
