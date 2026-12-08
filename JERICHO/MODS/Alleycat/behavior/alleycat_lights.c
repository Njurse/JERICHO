/*
 * alleycat_lights.c -- stopping for a red light, shared by Evade and Drive to. See
 * alleycat_behavior_priv.h.
 */

#include "alleycat_internal.h"
#include "alleycat_behavior_priv.h"
#include "drive/alleycat_drive.h"

#include "pad.h"	/* CAR_PAD_ACCEL / CAR_PAD_WHEELSPIN, for the coast */

#define ALLEYCAT_LIGHT_RANGE	1800	/* how far ahead a light is looked for */
#define ALLEYCAT_LIGHT_STOP	900	/* inside this, brake to a stop; outside, coast */

int AlleycatLightsCheck(CAR_DATA* car, int force, unsigned int* holdPad)
{
	int lightD = 0;

	if (!force && gAlleycat.runLights)
		return 0;

	if (!AlleycatDriveStopLightAhead(car, ALLEYCAT_LIGHT_RANGE, &lightD))
		return 0;

	gAlleycat.lightHold = 1;

	if (lightD > ALLEYCAT_LIGHT_STOP)
		return 0;

	*holdPad = AlleycatDriveHoldPad(car);

	return 1;
}

/* a light further off: coast toward it rather than power on */
unsigned int AlleycatLightsCoast(unsigned int pad)
{
	pad &= ~(unsigned int)(CAR_PAD_ACCEL | CAR_PAD_WHEELSPIN);
	gAlleycat.lastPad = (int)pad;

	return pad;
}
