/*
 * alleycat_steer.c -- proportional steering through the engine's ANALOG path.
 *
 * The digital path (alleycat_pad.c, steer_analog = 0) is a bang-bang: the pad bit is on or
 * off and the engine ramps the wheel +/-32 a frame (+/-64 with FASTSTEER) toward its stop
 * (handling.c:1358-1403), then recentres it 64 a frame the moment no bit is set (:1427-1436).
 * The result is a wheel that is always travelling to a stop or home, never at the angle the
 * path needs, so the car weaves about the line and cannot hold a constant-radius arc.
 *
 * The analog path (ProcessCarPad with use_analogue = 1, handling.c:1405-1425) sets the wheel
 * straight from the stick: s' = s*(s*s/80), angle = ((s' * 0x66666667) >> 32 >> 5) + (s'<0),
 * wheel_angle = angle & 0xfffc  (FASTSTEER: /60 and 0x88888889). There is no ramp and no clamp,
 * so this module asks for the wheel angle it wants, inverts that map exactly (a table built
 * from the same expressions, so the stick returned reproduces the wanted angle to the map's own
 * resolution) and passes the stick in the CAR_PAD hook (padSteer, useAnalogue = 1).
 * "center steering" (:1427) still runs unless LEFT or RIGHT is in the pad, so a wheel that is
 * wanted off-centre keeps the matching bit set.
 *
 * THE CONTROLLER is pure pursuit with yaw lead. The aim point sits aimDist ahead at heading
 * error `pred` (the damped error the digital path also uses: heading error minus the yaw the
 * car is already carrying, plus the slide correction). A car steering an arc that reaches the
 * aim point turns 2*pred over the aimDist it travels, so the yaw it must make per frame is
 *
 *     yawWant = 2 * pred * dPerFrame / aimDist          (game units per frame)
 *
 * where dPerFrame is the distance the car really moved this frame. What wheel makes that yaw
 * depends on the car, its speed and its tyres, so it is MEASURED: gain[] holds yaw / (wheel *
 * speed) per speed band (EMA, from frames where the wheel is meaningfully off-centre), and
 *
 *     wheel = yawWant / (gain * speed)
 *
 * is limited to what the tyres keep at this speed and slewed so one frame cannot snap it.
 */

#include "alleycat_drive_priv.h"

#define STEER_GAIN_SCALE	1000000		/* gain[] is yaw/(wheel*speed) * 1e6 */
#define STEER_GAIN_DEFAULT	1300		/* measured on the stock car: ~1.3e-3 */
#define STEER_GAIN_MIN		400
#define STEER_GAIN_MAX		4000
#define STEER_BANDS		4

static int sGain[STEER_BANDS] = { STEER_GAIN_DEFAULT, STEER_GAIN_DEFAULT, STEER_GAIN_DEFAULT, STEER_GAIN_DEFAULT };
static int sTableBuilt;
static int sWheelN[256];	/* wheel angle for stick s (index s + 128), non-fast map */
static int sWheelF[256];	/* the same under CAR_PAD_FASTSTEER */
static int sPrevX, sPrevZ, sHavePrev;
static int sPrevW;
static int sStepDist;		/* distance moved last frame */

/* the engine's own expressions, handling.c:1405-1423, verbatim */
static int SteerEngineWheel(int stick, int fast)
{
	int int_steer = stick;
	int analog_angle;

	if (fast)
	{
		int_steer *= (int_steer * int_steer) / 60;
		analog_angle = (int)(((long long)int_steer * 0x88888889) >> 32);
	}
	else
	{
		int_steer *= (int_steer * int_steer) / 80;
		analog_angle = (int)(((long long)int_steer * 0x66666667) >> 32);
	}

	analog_angle = (analog_angle >> 5) - (int_steer >> 0x1f);

	/* wheel_angle is a short (cars.h): 0xfffc keeps the low 16 bits, so a negative angle wraps through it */
	return (short)(analog_angle & 0xfffc);
}

static void SteerBuildTable(void)
{
	int s;

	for (s = -128; s <= 127; s++)
	{
		sWheelN[s + 128] = SteerEngineWheel(s, 0);
		sWheelF[s + 128] = SteerEngineWheel(s, 1);
	}

	sTableBuilt = 1;
}

/* the stick whose wheel is closest to `wheel` (same sign), and the wheel it gives */
static int SteerStickFor(int wheel, int fast, int* got)
{
	const int* t = fast ? sWheelF : sWheelN;
	int s, best = 0, bestErr = 0x7fffffff;

	for (s = -128; s <= 127; s++)
	{
		int e = t[s + 128] - wheel;

		if (e < 0)
			e = -e;

		if (e < bestErr)
		{
			bestErr = e;
			best = s;
		}
	}

	*got = t[best + 128];
	return best;
}

void AlleycatSteerReset(void)
{
	int i;

	sHavePrev = 0;
	sPrevW = 0;
	sStepDist = 0;

	for (i = 0; i < STEER_BANDS; i++)
		sGain[i] = STEER_GAIN_DEFAULT;

	gAlleycat.steerUse = 0;
}

static int SteerBand(int spd)
{
	return spd < 30 ? 0 : (spd < 60 ? 1 : (spd < 90 ? 2 : 3));
}

/* what the tyres keep: the lock the driver may ask for falls with speed (a full-lock wheel
 * at 100 is a spin, not a turn) */
static int SteerWheelCap(int spd)
{
	int cap = 480 - spd * 3;

	if (cap < 110)
		cap = 110;

	if (gAlleycat.steerCap > 0 && cap > gAlleycat.steerCap)
		cap = gAlleycat.steerCap;

	return cap;
}

/* learn the car's yaw per wheel-angle per speed from what it just did */
static void SteerLearn(CAR_DATA* car, int spd)
{
	int w = car->wheel_angle;
	int aw = w < 0 ? -w : w;
	long long sample;
	int yaw = gAlleycat.carState.yaw;

	if (spd < 15 || aw < 60)
		return;

	/* yaw has to be the way the wheel points, or this frame is a slide / a bump */
	if ((yaw < 0) != (w < 0) || yaw == 0)
		return;

	sample = (long long)(yaw < 0 ? -yaw : yaw) * STEER_GAIN_SCALE / ((long long)aw * spd);

	if (sample < STEER_GAIN_MIN) sample = STEER_GAIN_MIN;
	if (sample > STEER_GAIN_MAX) sample = STEER_GAIN_MAX;

	{
		int* g = &sGain[SteerBand(spd)];

		*g += ((int)sample - *g) / 16;
	}
}

/* Decide this frame's steering. `pred` is the damped heading error (game units, + = steer right).
 * Writes gAlleycat.steerUse / steerS / steerW and the LEFT/RIGHT/FASTSTEER bits of *pad. */
void AlleycatSteerAnalog(CAR_DATA* car, int pred, int spd, unsigned int* pad)
{
	int x = car->hd.where.t[0], z = car->hd.where.t[2];
	int aimD = gAlleycat.aimDist > 600 ? gAlleycat.aimDist : (gAlleycat.lookAhead > 600 ? gAlleycat.lookAhead : 600);
	int gain, cap, want, fast, got, stick, slew;
	long long yawWant1000;

	if (!sTableBuilt)
		SteerBuildTable();

	if (sHavePrev)
	{
		long long d = AlleycatDist2(x, z, sPrevX, sPrevZ);

		sStepDist = (int)sqrt((double)d);
	}

	sPrevX = x;
	sPrevZ = z;
	sHavePrev = 1;

	SteerLearn(car, spd);

	/* the yaw the arc to the aim point needs per frame, x1000; a car that is nearly stopped moves
	 * little per frame, so its yaw comes from the speed (3/8 of a unit per speed unit per frame is
	 * the measured ratio at low speed) */
	{
		int step = sStepDist > spd * 3 / 8 ? sStepDist : spd * 3 / 8;

		yawWant1000 = 2LL * pred * step * 1000 / aimD;
	}

	gain = sGain[SteerBand(spd)];

	if (spd < 6)
		spd = 6;

	want = (int)(yawWant1000 * 1000 / ((long long)gain * spd));

	cap = SteerWheelCap(spd);

	/* a wrong-way heading is not a corner to take at grip: give it the whole lock (the speed model
	 * already slows the car for a big heading error) */
	{
		int ap = pred < 0 ? -pred : pred;

		if (ap > 250)
		{
			int full = 300 + (ap - 250) * 340 / 450;

			if (full > 640) full = 640;
			if (full > cap) cap = full;
		}
	}

	if (want > cap) want = cap;
	if (want < -cap) want = -cap;

	/* slew: no more than this per frame, so a noisy aim cannot snap the wheel (the digital path moves
	 * 32-64 a frame; this is deliberately quicker, the point of the analog path) */
	slew = 128;

	if (want > sPrevW + slew) want = sPrevW + slew;
	if (want < sPrevW - slew) want = sPrevW - slew;

	fast = (want > 300 || want < -300);
	stick = SteerStickFor(want, fast, &got);

	sPrevW = got;

	gAlleycat.steerUse = 1;
	gAlleycat.steerS = stick;
	gAlleycat.steerW = got;

	*pad &= ~(unsigned int)(CAR_PAD_LEFT | CAR_PAD_RIGHT | CAR_PAD_FASTSTEER);

	/* a LEFT/RIGHT bit keeps handling.c's "center steering" off; with no wheel wanted, none */
	if (got > 0)
		*pad |= CAR_PAD_RIGHT;
	else if (got < 0)
		*pad |= CAR_PAD_LEFT;

	if (fast)
		*pad |= CAR_PAD_FASTSTEER;

	gAlleycat.lastSteerDir = got > 0 ? 1 : (got < 0 ? -1 : 0);
}
