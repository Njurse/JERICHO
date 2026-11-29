/*
 * alleycat_drive.c -- the driver as one thing.
 *
 * The driver is a handful of small parts (see alleycat_drive_priv.h for the list);
 * what a behavior calls is declared in alleycat_drive.h. This file is only what
 * belongs to none of them: waking them all for a new level.
 */

#include "alleycat_drive_priv.h"
#include "alleycat_behavior_priv.h"

/* A new level (JER_EVENT_GAME_START): everything here describes the LAST one. */
void AlleycatDriveResetRun(void)
{
	AlleycatFeelReset();
	AlleycatSteerReset();
	AlleycatRouteReset();
	AlleycatPadReset();
	AlleycatSpeedReset();

	gAlleycat.havePlan = 0;
	gAlleycat.incomplete = 0;
	gAlleycat.path.waypoints = 0;
	gAlleycat.path.complete = 0;
	gAlleycat.plannedAt = 0;
	gAlleycat.goalX = gAlleycat.goalZ = 0;
	gAlleycat.aimX = gAlleycat.aimZ = 0;
	gAlleycat.map.valid = 0;
	gAlleycat.mapBuiltAt = -1;
	gAlleycat.prevDir = -1;		/* no last heading: the first frame has no yaw */
	gAlleycat.forceNewGoal = 0;
	gAlleycat.reposition = 0;
	gAlleycat.tanActive = 0;
	gAlleycat.followCarId = -1;
	gAlleycat.panicFlee = 0;
	gAlleycat.speedCap = 0;
	gAlleycat.steerCap = 0;
}
