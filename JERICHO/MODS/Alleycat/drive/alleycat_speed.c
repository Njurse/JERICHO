/*
 * alleycat_speed.c -- how fast the car may go.
 *
 * Two things live here, because they are one question ("what can this car do
 * right now?"):
 *
 *   - the CORNER MODEL: the speed the plan allows, from the radius of the turn
 *     ahead and the braking distance to it (a car carries momentum: slowing only
 *     once the corner arrives is how it ploughs into the outside wall);
 *   - the GRIP LEARNER: a heavy truck and a light coupe do not share one lateral-g
 *     budget, and no table of cars is kept. Instead the budget is measured: the
 *     slip angle (the car's velocity vs its nose) is the honest "am I asking for
 *     more than the tyres have" signal, so grip is taken away while the car slides
 *     and handed back, slowly, while it corners without.
 *
 * See alleycat_drive.h and alleycat_drive_priv.h.
 */

#include "alleycat_drive_priv.h"

/* The slip angle at which the car counts as fully sliding: the grip readout
 * falls from 100 (hooked up) to 0 as |slip| approaches this. */
#define ALLEYCAT_SLIP_LIMIT	300

/* ------------------------------------------------------------------ */
/* the grip learner                                                     */
/* ------------------------------------------------------------------ */

/* The learned scale on the grip budget, in percent: 100 = as configured. Held in
 * 1/16ths so a slow recovery (a fraction of a percent a frame) is not rounded away. */
#define ALLEYCAT_GRIP_NOMINAL	100
#define ALLEYCAT_GRIP_MIN		65	/* never trust a car to less than this fraction of its budget */
#define ALLEYCAT_GRIP_MAX		120	/* ...nor to more */
#define ALLEYCAT_GRIP_SHIFT		16

#define ALLEYCAT_LEARN_MIN_SPEED	40	/* below this the slip angle is noise */
#define ALLEYCAT_LEARN_SLIDE		280	/* game units of slip (~25 deg): the tyres have let go */
#define ALLEYCAT_LEARN_CALM			80	/* game units of slip (~7 deg): hooked up */
#define ALLEYCAT_LEARN_CORNER		120	/* front wheel angle that counts as "cornering" */
#define ALLEYCAT_LEARN_LOSS			10	/* 1/16ths of a percent lost per frame of sliding */
#define ALLEYCAT_LEARN_GAIN			4	/* ...and regained per frame of clean cornering */

static int sGripQ = ALLEYCAT_GRIP_NOMINAL * ALLEYCAT_GRIP_SHIFT;
static int sGripCar = -1;	/* the car the budget was learned on */

void AlleycatSpeedReset(void)
{
	sGripQ = ALLEYCAT_GRIP_NOMINAL * ALLEYCAT_GRIP_SHIFT;
	sGripCar = -1;
	gAlleycat.gripLearned = ALLEYCAT_GRIP_NOMINAL;
}

void AlleycatGripLearn(CAR_DATA* car)
{
	int id, spd, slip, wheel;

	if (car == NULL)
		return;

	id = (int)(car - car_data);

	/* a different car is a different set of tyres: start again */
	if (id != sGripCar)
	{
		sGripCar = id;
		sGripQ = ALLEYCAT_GRIP_NOMINAL * ALLEYCAT_GRIP_SHIFT;
	}

	if (!gAlleycat.gripLearn)
	{
		sGripQ = ALLEYCAT_GRIP_NOMINAL * ALLEYCAT_GRIP_SHIFT;
	}
	else
	{
		spd = car->hd.speed;
		slip = ALLEYCAT_ABS(gAlleycat.carState.slip);
		wheel = ALLEYCAT_ABS(car->wheel_angle);

		if (spd >= ALLEYCAT_LEARN_MIN_SPEED && gAlleycat.recoverFrames == 0)
		{
			if (slip > ALLEYCAT_LEARN_SLIDE)
				sGripQ -= ALLEYCAT_LEARN_LOSS;
			else if (slip < ALLEYCAT_LEARN_CALM && wheel > ALLEYCAT_LEARN_CORNER)
				sGripQ += ALLEYCAT_LEARN_GAIN;	/* only CORNERING proves there is grip to spare */
		}

		if (sGripQ < ALLEYCAT_GRIP_MIN * ALLEYCAT_GRIP_SHIFT)
			sGripQ = ALLEYCAT_GRIP_MIN * ALLEYCAT_GRIP_SHIFT;

		if (sGripQ > ALLEYCAT_GRIP_MAX * ALLEYCAT_GRIP_SHIFT)
			sGripQ = ALLEYCAT_GRIP_MAX * ALLEYCAT_GRIP_SHIFT;
	}

	gAlleycat.gripLearned = sGripQ / ALLEYCAT_GRIP_SHIFT;
}

/* How much grip is left: 100 when hooked up, falling as the car slides. The slip
 * angle is the honest "am I asking for more than the tyres have" measure. */
int AlleycatGripPct(void)
{
	int s = gAlleycat.carState.slip;

	if (s < 0)
		s = -s;

	if (s >= ALLEYCAT_SLIP_LIMIT)
		return 0;

	return 100 - s * 100 / ALLEYCAT_SLIP_LIMIT;
}

/* ------------------------------------------------------------------ */
/* the corner model                                                     */
/* ------------------------------------------------------------------ */

#define ALLEYCAT_CORNER_SPAN_CAP	1600	/* world units of leg that count toward a corner's radius */
#define ALLEYCAT_BRAKE_LEAD		400	/* world units of reaction + brake ramp before braking bites */

/* The speed that keeps the car inside the lateral-g budget through a corner of
 * radius r. corner_g folds the grip and the unit conversions into one knob:
 * bigger = the car carries more speed through the same curve. The budget is the
 * configured one scaled by what the learner has seen this car do. */
static int AlleycatSpeedForRadius(int r)
{
	int v, learned = gAlleycat.gripLearned > 0 ? gAlleycat.gripLearned : ALLEYCAT_GRIP_NOMINAL;

	if (r <= 0)
		return gAlleycat.topSpeed;

	v = (int)sqrt((double)gAlleycat.cornerG * (double)learned / 100.0 * (double)r);

	if (v > gAlleycat.topSpeed) v = gAlleycat.topSpeed;
	if (v < 8) v = 8;

	return v;
}

/* The speed the driver may carry RIGHT NOW so it can still be down to the corner
 * speed by the time it reaches the corner: v^2 = vCorner^2 + 2*aBrake*dist.
 * This is the momentum term - slowing only once the corner arrives is exactly
 * how a car ploughs into the outside wall. */
int AlleycatCornerSpeed(int turn, int span, int dist)
{
	int r, vCorner, vNow;
	double turnRad;

	if (span <= 0)
		return gAlleycat.topSpeed;

	turnRad = (double)(turn < 0 ? -turn : turn) * 6.283185307 / 4096.0;

	if (turnRad < 0.02)
		return gAlleycat.topSpeed;

	/* The radius is what the CAR can turn on, not how far apart the waypoints are:
	 * a 90-degree junction turn between two long legs is still a junction-wide
	 * turn, and span/turn called it a sweeping 3,800-unit bend - so the car never
	 * lifted for an intersection. Capping the span keeps a long leg from relaxing a
	 * sharp corner; gentle bends (a small turn) are barely affected. */
	if (span > ALLEYCAT_CORNER_SPAN_CAP)
		span = ALLEYCAT_CORNER_SPAN_CAP;

	r = (int)((double)span / turnRad);
	vCorner = AlleycatSpeedForRadius(r);

	/* braking distance: the brake is PULSED (two frames in three, see the traction
	 * code) and takes a moment to bite, so the usable distance is shorter than the
	 * gap to the corner */
	dist = dist * 2 / 3 - ALLEYCAT_BRAKE_LEAD;

	if (dist < 0)
		dist = 0;

	vNow = (int)sqrt((double)vCorner * (double)vCorner + 2.0 * (double)gAlleycat.brakeG * (double)dist);

	/* the aggression dial: scale the whole thing, then cap at the car's limit */
	if (gAlleycat.speedScale > 0 && gAlleycat.speedScale != 100)
		vNow = vNow * gAlleycat.speedScale / 100;

	if (vNow > gAlleycat.topSpeed) vNow = gAlleycat.topSpeed;

	return vNow;
}

/* The corner/brake model's speed, under the behavior's own cruise cap when it
 * has one (Evade's pace over the road limit; 0 = no cap). */
int AlleycatSpeedTarget(void)
{
	const ALLEYCAT_CURVE* c = &gAlleycat.curve;
	int v;

	/* PANIC: running from the police, the point is to be gone, not to be tidy.
	 * Ignore the corner model and the aggression dial entirely and ask for the
	 * car's whole top speed - the steering, the feelers and the stuck recovery
	 * still keep it off the walls. */
	if (gAlleycat.panicFlee || !gAlleycat.havePlan || c->sharp == 0 || c->span <= 0)
		v = gAlleycat.topSpeed;
	else
		v = AlleycatCornerSpeed(c->sharp, c->span, c->dist);

	if (gAlleycat.speedCap > 0 && v > gAlleycat.speedCap)
		v = gAlleycat.speedCap;

	return v;
}
