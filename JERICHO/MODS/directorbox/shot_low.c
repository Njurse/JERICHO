/*
 * shot_low.c — Director Box shot: LOW (close, low rear-quarter, raised clear of the road by the ground clamp).
 * Azimuth 35 deg from the subject's heading (0 = behind, 180 = ahead),
 * 650 units out, 180 up (scaled down for a pedestrian).
 */
#include "directorbox.h"

static void place(DB_STATE* st, JER_ARGS_CAMERA* a)
{
	dbPlaceDirected(st, a, 35, 650, 180);
}

const DB_SHOTDEF gDbShotLow = { "LOW", NULL, place, NULL, 0 };
