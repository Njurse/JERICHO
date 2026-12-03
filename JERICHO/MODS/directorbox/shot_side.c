/*
 * shot_side.c — Director Box shot: SIDE (flank tracking).
 * Azimuth 90 deg from the subject's heading (0 = behind, 180 = ahead),
 * 1350 units out, 220 up (scaled down for a pedestrian).
 */
#include "directorbox.h"

static void place(DB_STATE* st, JER_ARGS_CAMERA* a)
{
	dbPlaceDirected(st, a, 90, 1350, 220);
}

const DB_SHOTDEF gDbShotSide = { "SIDE", NULL, place, NULL, 0 };
