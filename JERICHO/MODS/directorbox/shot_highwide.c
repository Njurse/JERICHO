/*
 * shot_highwide.c — Director Box shot: HIGH WIDE (elevated front-quarter, wide).
 * Azimuth 200 deg from the subject's heading (0 = behind, 180 = ahead),
 * 2100 units out, 1500 up (scaled down for a pedestrian).
 */
#include "directorbox.h"

static void place(DB_STATE* st, JER_ARGS_CAMERA* a)
{
	dbPlaceDirected(st, a, 200, 2100, 1500);
}

const DB_SHOTDEF gDbShotHighWide = { "HIGH WIDE", NULL, place, NULL, 0 };
