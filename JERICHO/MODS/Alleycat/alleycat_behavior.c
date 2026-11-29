/*
 * alleycat_behavior.c -- the behavior table: which mode is which behavior, and what
 * each is called. The behaviors themselves are one file each (alleycat_wander.c,
 * alleycat_evade.c); adding one is a function (`CAR_DATA* -> pad`) plus one row here
 * - the menu and the config pick it up automatically.
 */

#include "alleycat_internal.h"
#include "alleycat_behavior_priv.h"

/* Forget the per-level behavior state (JER_EVENT_GAME_START): the goal and the
 * threat it was picked against are coordinates on the LAST level. */
void AlleycatBehaviorResetRun(void)
{
	AlleycatGoalReset();
	AlleycatEvadeReset();
	AlleycatDestCancel();	/* a point on the last level means nothing on this one */

	gAlleycat.followActive = 0;
	gAlleycat.followDist = 0;
	gAlleycat.fleeActive = 0;
	gAlleycat.policeActive = 0;
	gAlleycat.evadeActive = 0;
	gAlleycat.evadeCopDist = 0;
	gAlleycat.lightHold = 0;
}

/* ------------------------------------------------------------------ */
/* the table                                                            */
/* ------------------------------------------------------------------ */

/* index 0 is Manual (no tick); the rest are the drive behaviors */
static const ALLEYCAT_BEHAVIOR gAlleycatBehaviors[] =
{
	{ ALLEYCAT_MODE_MANUAL,  "Manual",  NULL },
	{ ALLEYCAT_MODE_JOYRIDE, "Joyride", AlleycatJoyride },
	{ ALLEYCAT_MODE_PURSUIT, "Pursuit", AlleycatPursuit },
	{ ALLEYCAT_MODE_EVADE,   "Evade",   AlleycatEvade },
	{ ALLEYCAT_MODE_DRIVETO, "Drive to", AlleycatDriveTo },
};

#define ALLEYCAT_BEHAVIOR_COUNT ((int)(sizeof(gAlleycatBehaviors) / sizeof(gAlleycatBehaviors[0])))

const ALLEYCAT_BEHAVIOR* AlleycatBehaviorFor(int mode)
{
	int i;

	for (i = 0; i < ALLEYCAT_BEHAVIOR_COUNT; i++)
	{
		if (gAlleycatBehaviors[i].id == mode && gAlleycatBehaviors[i].tick != NULL)
			return &gAlleycatBehaviors[i];
	}

	return NULL;
}

int AlleycatBehaviorCount(void)
{
	return ALLEYCAT_BEHAVIOR_COUNT;
}

int AlleycatBehaviorIdAt(int index)
{
	if (index < 0 || index >= ALLEYCAT_BEHAVIOR_COUNT)
		return ALLEYCAT_MODE_MANUAL;

	return gAlleycatBehaviors[index].id;
}

const char* AlleycatBehaviorNameAt(int index)
{
	if (index < 0 || index >= ALLEYCAT_BEHAVIOR_COUNT)
		return "?";

	return gAlleycatBehaviors[index].name;
}

const char* AlleycatBehaviorName(int mode)
{
	int i;

	for (i = 0; i < ALLEYCAT_BEHAVIOR_COUNT; i++)
	{
		if (gAlleycatBehaviors[i].id == mode)
			return gAlleycatBehaviors[i].name;
	}

	return "Manual";
}
