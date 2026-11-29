/*
 * alleycat_traction.c -- what the driver does about a slide: counter-steer, and
 * spending the grip budget by NOT pressing the pedals. Called by alleycat_pad.c;
 * the numbers it reads (slip, wheel angle, speed) come from alleycat_car.c, and
 * the tunables are `slip_gain`, `slip_lift` and `wheel_lift` (alleycat.h).
 */

#include "alleycat_drive_priv.h"

/* SLIDE CORRECTION. A car carries momentum, and its velocity can point somewhere
 * other than its nose: that angle (`slip`) is the slide. Steering only toward the
 * aim makes it worse: in an oversteer slide the nose has already swung past the
 * velocity, and more lock in the same direction spins the car; in understeer the
 * fronts are already past their grip, and more lock changes nothing.
 *
 * Both are cured the same way - steer toward where the car is actually GOING, i.e.
 * add the slip to the heading error (slip is signed the same way as the error, so
 * a velocity to the right of the nose asks for right lock: counter-steer in a tail
 * slide, and a measure of unwinding in a push). Only the slip BEYOND an ordinary
 * cornering slip angle counts, so normal driving steers exactly as before.
 *
 * Below a speed the angle is noise, and past ~90 degrees the car is spinning or
 * reversing and its velocity says nothing about where to point. */
#define ALLEYCAT_SLIP_MIN_SPEED	25
#define ALLEYCAT_SLIP_SOFT		90	/* game units (~8 deg): ordinary cornering slip */
#define ALLEYCAT_SLIP_SPIN		1024	/* game units (90 deg): not a slide any more */
#define ALLEYCAT_SLIP_STEER_MAX	300

int AlleycatSlipSteer(CAR_DATA* car)
{
	int s = gAlleycat.carState.slip;
	int a = s < 0 ? -s : s;
	int term;

	if (gAlleycat.slipGain <= 0 || car->hd.speed < ALLEYCAT_SLIP_MIN_SPEED ||
	    a <= ALLEYCAT_SLIP_SOFT || a >= ALLEYCAT_SLIP_SPIN)
		return 0;

	term = (a - ALLEYCAT_SLIP_SOFT) * gAlleycat.slipGain / 100;

	if (term > ALLEYCAT_SLIP_STEER_MAX)
		term = ALLEYCAT_SLIP_STEER_MAX;

	gAlleycat.slipSteer = (s < 0) ? -term : term;	/* the trace reads this */

	return gAlleycat.slipSteer;
}

/* TRACTION. The pedals are on/off, so the budget is spent by NOT pressing:
 *
 *   - no throttle while the car is sliding (`slip_lift`): power on a slide is
 *     what turns a slide into a spin, and a heavy rear-drive car gets there fast;
 *   - no throttle with the front wheels near lock at speed (`wheel_lift`): the
 *     fronts are already doing all they can, and more drive just pushes the nose
 *     wide. Only while the car is near its corner speed (80%), so a slow hairpin
 *     still gets its power out;
 *   - the brake is released in a deep slide (a locked wheel steers nothing) and
 *     pulsed - two frames in three - when the car is only a little over speed,
 *     so it scrubs speed without loading the nose in one hard stamp.
 *
 * Reversing is left alone: that pad is the stuck recovery's. */
#define ALLEYCAT_WHEEL_LIFT_SPEED	40
#define ALLEYCAT_SLIP_LIFT_MIN_SPEED	40

void AlleycatTraction(CAR_DATA* car, int spd, unsigned int* pad)
{
	int slipAbs, wheelAbs;

	if (car->hd.speed <= 0)
		return;

	/* slip is noise at a crawl: without this a car creeping on a lawn "slides"
	 * forever and its throttle is lifted for good */
	slipAbs = (car->hd.speed < ALLEYCAT_SLIP_LIFT_MIN_SPEED) ? 0 : ALLEYCAT_ABS(gAlleycat.carState.slip);
	wheelAbs = ALLEYCAT_ABS(car->wheel_angle);

	if (*pad & CAR_PAD_ACCEL)
	{
		if (gAlleycat.slipLift > 0 && slipAbs > gAlleycat.slipLift)
			gAlleycat.tractionLift = 1;
		else if (gAlleycat.wheelLift > 0 && wheelAbs > gAlleycat.wheelLift &&
		         spd > ALLEYCAT_WHEEL_LIFT_SPEED && spd * 100 > gAlleycat.targetSpeed * 80)
			gAlleycat.tractionLift = 2;

		if (gAlleycat.tractionLift != 0)
			*pad &= ~(unsigned int)CAR_PAD_ACCEL;
	}
	else if (*pad & CAR_PAD_BRAKE)
	{
		if (gAlleycat.slipLift > 0 && slipAbs > gAlleycat.slipLift * 3 / 2)
		{
			gAlleycat.tractionLift = 3;
			*pad &= ~(unsigned int)CAR_PAD_BRAKE;
		}
		else if (spd - gAlleycat.targetSpeed < ALLEYCAT_BRAKE_BAND * 2 && (gAlleycat.tick % 3) == 0)
		{
			*pad &= ~(unsigned int)CAR_PAD_BRAKE;
		}
	}
}
