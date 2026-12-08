/*
 * alleycat_immune.c -- immunity while Alleycat drives (`immune`, off by default):
 * the damage half is JER_EVENT_GET_BUDDHA, the wanted-level half is
 * AlleycatClearWanted, called every frame by the frame hook.
 */

#include "alleycat_internal.h"
#include "behavior/alleycat_behavior.h"

#include "jer_events.h"

#include "players.h"
#include "cars.h"
#include "felony.h"	/* pedestrianFelony */
#include "cop_ai.h"	/* copsAreInPursuit, CopsCanSeePlayer */

/* While Alleycat is driving, the car is invulnerable and the wanted level stays at
 * zero: no damage totals it (see JER_EVENT_GET_BUDDHA) and no cop sirens chase
 * the test drive. Gated on an active, enabled drive so Manual play is normal. */
int AlleycatImmuneActive(void)
{
	return gAlleycat.enabled && gAlleycat.immune && gAlleycat.mode != ALLEYCAT_MODE_MANUAL;
}

int AlleycatOnGetBuddha(void* userdata, void* args)
{
	JER_ARGS_QUERY_FLAG* q = (JER_ARGS_QUERY_FLAG*)args;

	(void)userdata;

	if (q != NULL && AlleycatImmuneActive())
		q->result = 1;

	return JER_RESULT_CONTINUE;
}

void AlleycatClearWanted(void)
{
	int id = player[0].playerCarId;

	if (id >= 0 && id < MAX_CARS)
		car_data[id].felonyRating = 0;

	copsAreInPursuit = 0;
	CopsCanSeePlayer = 0;
	pedestrianFelony = 0;
}
