/*
 * alleycat_target.c -- the TARGET PLAYER setting (alleycat.h target_player): who a
 * multiplayer behavior is about. The behavior picks the verb (Pursuit chases, Joyride
 * runs), this picks the player; alleycat_follow.c asks AlleycatChosenSlot before its
 * own automatic host / nearest logic, and the menu row is built from Label and Step.
 */

#include "alleycat_internal.h"
#include "alleycat_follow.h"

#include "cars.h"	/* car_data, MAX_CARS */
#include "jer_net.h"	/* jer_net_is_active */

#include <stdio.h>

#include "mp/mp.h"	/* MpGetPlayer, MP_PLAYER - the compiled-in mp module */

/* The menu's TARGET PLAYER (alleycat.h target_player), when it names one: 1 and the car
 * slot (-1 = that player has no car we can see), so the answer is final and the automatic
 * host/nearest logic is skipped. 0 for auto. In single player there is nobody. */
int AlleycatChosenSlot(CAR_DATA* car, int* slot)
{
	int t = gAlleycat.targetPlayer;
	MP_PLAYER* p;

	if (t == ALLEYCAT_TARGET_AUTO || t < ALLEYCAT_TARGET_NEAREST)
		return 0;

	*slot = -1;

	if (!jer_net_is_active())
		return 1;

	if (t == ALLEYCAT_TARGET_NEAREST)
	{
		*slot = AlleycatNearestPeerCar(car);
		return 1;
	}

	p = MpGetPlayer(t);

	if (p != NULL && !p->isLocal && p->connected && !p->onFoot && p->carId >= 0 && p->carId < MAX_CARS &&
	    &car_data[p->carId] != car)
		*slot = p->carId;

	return 1;
}

int AlleycatTargetChosen(void)
{
	return gAlleycat.targetPlayer != ALLEYCAT_TARGET_AUTO && gAlleycat.targetPlayer >= ALLEYCAT_TARGET_NEAREST;
}

/* The menu's row: the options are Auto, Nearest, then each other connected player, in id order */
void AlleycatTargetLabel(char* out, int max)
{
	int t = gAlleycat.targetPlayer;

	if (t == ALLEYCAT_TARGET_AUTO || t < ALLEYCAT_TARGET_NEAREST)
		snprintf(out, max, "Target: < Auto >");
	else if (t == ALLEYCAT_TARGET_NEAREST)
		snprintf(out, max, "Target: < Nearest >");
	else
	{
		MP_PLAYER* p = MpGetPlayer(t);

		if (p != NULL && p->connected)
			snprintf(out, max, "Target: < %s >", p->name);
		else
			snprintf(out, max, "Target: < player %d (not here) >", t);
	}
}

int AlleycatTargetStep(int dir)
{
	int opt[MP_MAX_PLAYERS + 2];
	int n = 0, i, cur = 0;

	opt[n++] = ALLEYCAT_TARGET_AUTO;
	opt[n++] = ALLEYCAT_TARGET_NEAREST;

	for (i = 0; i < MP_MAX_PLAYERS; i++)
	{
		MP_PLAYER* p = MpGetPlayer(i);

		if (p != NULL && !p->isLocal && p->connected)
			opt[n++] = i;
	}

	for (i = 0; i < n; i++)
	{
		if (opt[i] == gAlleycat.targetPlayer)
			cur = i;
	}

	return opt[((cur + (dir < 0 ? -1 : 1)) % n + n) % n];
}
