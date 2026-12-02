/*
 * shot_front.c — Director Box shot: FRONT 3/4 (ahead-right, looking back).
 * Azimuth 150 deg from the subject's heading (0 = behind, 180 = ahead),
 * 1050 units out, 300 up (scaled down for a pedestrian).
 */
#include "directorbox.h"

static void place(DB_STATE* st, JER_ARGS_CAMERA* a)
{
	dbPlaceDirected(st, a, 150, 1050, 300);
}

const DB_SHOTDEF gDbShotFront = { "FRONT 3/4", NULL, place, NULL, 0 };
