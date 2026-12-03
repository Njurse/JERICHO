/*
 * shot_tail.c — Director Box shot: TAIL (just off the rear-left corner).
 * Azimuth -30 deg from the subject's heading (0 = behind, 180 = ahead),
 * 950 units out, 200 up (scaled down for a pedestrian).
 */
#include "directorbox.h"

static void place(DB_STATE* st, JER_ARGS_CAMERA* a)
{
	dbPlaceDirected(st, a, -30, 950, 200);
}

const DB_SHOTDEF gDbShotTail = { "TAIL", NULL, place, NULL, 0 };
