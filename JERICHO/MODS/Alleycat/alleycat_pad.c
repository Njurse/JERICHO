/*
 * alleycat_pad.c -- the pad: steering, throttle, brake, the stuck recovery.
 *
 * Turns the plan's aim point and the speed model into a CAR_PAD_* bitmask for the
 * engine's own input path (see alleycat_drive.h). CAR_PAD_HANDBRAKE is deliberately
 * never emitted: handling.c cycles g_PlayerControlMode on a handbrake press edge,
 * which would hand the car to the engine's AI. The wall-evasion handbrake is asked
 * for through gAlleycat.wantHandbrake and applied by the CAR_PAD hook instead.
 */

#include "alleycat_drive_priv.h"
#include "cosmetic.h"
#include "handling.h"	/* TempBuildHandlingMatrix: the flip recovery */

/* Stuck recovery. A car wedged against scenery (or spun so its aim is behind
 * it) will sit at ~0 speed forever if left to steer forward; after a moment of
 * that, back up while turning, which frees it and lets the next plan take.
 *
 * THE STEER BIT IS INVERTED IN A BURST, and that is not a typo. CAR_PAD_BRAKE
 * at a standstill is REVERSE thrust (handling.c: `-rws < 23` -> a fixed -5000),
 * and steering while reversing rotates the nose the OPPOSITE way to the same
 * bit going forward. Steering "toward the aim side" with the forward sign while
 * backing up therefore swings the nose AWAY from where the car wants to go, so
 * every burst left the heading error worse than it found it and the car
 * re-wedged - the observed 15-second reverse loop. */
#define ALLEYCAT_STUCK_FRAMES	40	/* ~1.3 s at the fixed 30 Hz logic rate */
#define ALLEYCAT_RECOVER_FRAMES	25

/* TIGHT TURN (CAR_PAD_FASTSTEER = L1): handling.c doubles the lock rate (64 vs
 * 32 a frame) and raises the stop from 352 to 511 while that bit is held. The
 * driver asks for it when the damped heading error is a real turn's worth, so
 * straight-line corrections keep the slower, smoother rate. 128 game units is
 * about 11 degrees. Never on the emergency paths below (handbrake turn, reverse
 * burst): those return an explicit pad before this is reached. */
#define ALLEYCAT_FASTSTEER_BAND	128

static int sStuckFrames;
static int sRecoverFrames;
static int sHasMoved;	/* only start counting "stuck" once the car has driven */

/* PROGRESS-BASED stuck detection (config stuck_adv). The speed test above only sees a car that has STOPPED;
 * a car grinding along a wall at 20, sawing back and forth, or driving circles reads as moving and sat there
 * for the rest of the 75 s. So the last PROG_WIN frames of where the car was and which way it faced are kept,
 * and the car counts as stuck when it is not going anywhere it was told to:
 *   scrape   moving (speed >= 15) but 60 frames moved it under 450 units net
 *   circle   150 frames under 1200 units net while the heading swung through 2,800+ (about 0.7 of a turn)
 *   noprog   240 frames under 1500 units net
 * (the speed target must be 25+: a car holding at a light, or ramping down to the destination, is not stuck).
 * The event carries the cause: 0 speed, 1 scrape, 2 circle, 3 noprog. */
#define ALLEYCAT_PROG_WIN	240
#define ALLEYCAT_CAUSE_SPEED	0
#define ALLEYCAT_CAUSE_SCRAPE	1
#define ALLEYCAT_CAUSE_CIRCLE	2
#define ALLEYCAT_CAUSE_NOPROG	3

static int sHistX[ALLEYCAT_PROG_WIN], sHistZ[ALLEYCAT_PROG_WIN], sHistTurn[ALLEYCAT_PROG_WIN];
static int sHistN, sHistHead, sHistPrevDir = -1;
static int sFlipFrames;
static int sFwdBurst;	/* frames of the forward drive-out left (recover_adv) */
static int sStuckCause;	/* what the next stuck event reports */

static void AlleycatHistClear(void)
{
	sHistN = 0;
	sHistHead = 0;
	sHistPrevDir = -1;
}

/* how far the car is from where it was `k` frames ago (0 when the history is not that long) */
static int AlleycatHistDisp(int k, int x, int z)
{
	int i;

	if (sHistN <= k)
		return 0x7fffffff;

	i = (sHistHead - 1 - k + ALLEYCAT_PROG_WIN * 2) % ALLEYCAT_PROG_WIN;

	return (int)sqrt((double)AlleycatDist2(x, z, sHistX[i], sHistZ[i]));
}

static int AlleycatHistTurn(int k)
{
	int i, sum = 0;

	for (i = 0; i < k && i < sHistN; i++)
		sum += sHistTurn[(sHistHead - 1 - i + ALLEYCAT_PROG_WIN * 2) % ALLEYCAT_PROG_WIN];

	return sum;
}

/* the cause of a not-going-anywhere car, or -1 */
static int AlleycatProgressStuck(CAR_DATA* car, int spd)
{
	int x = car->hd.where.t[0], z = car->hd.where.t[2], dir = car->hd.direction & 0xfff;
	int turn = 0;

	if (sHistPrevDir >= 0)
	{
		turn = ((dir - sHistPrevDir + 2048) & 0xfff) - 2048;
		turn = turn < 0 ? -turn : turn;
	}

	sHistPrevDir = dir;
	sHistX[sHistHead] = x;
	sHistZ[sHistHead] = z;
	sHistTurn[sHistHead] = turn;
	sHistHead = (sHistHead + 1) % ALLEYCAT_PROG_WIN;

	if (sHistN < ALLEYCAT_PROG_WIN)
		sHistN++;

	/* a car that was not asked to go anywhere (light, arrival ramp, hold) is not stuck */
	if (gAlleycat.targetSpeed < 25 || gAlleycat.lightHold || !sHasMoved)
		return -1;

	if (AlleycatHistDisp(150, x, z) < 1200 && AlleycatHistTurn(150) > 2800)
		return ALLEYCAT_CAUSE_CIRCLE;

	if (spd >= 15 && AlleycatHistDisp(60, x, z) < 450)
		return ALLEYCAT_CAUSE_SCRAPE;

	if (AlleycatHistDisp(239, x, z) < 1500)
		return ALLEYCAT_CAUSE_NOPROG;

	return -1;
}

/* A car on its roof (hd.where.m[1][1] < 100: cars.c:4588-4589, cosmetic.c:592, ai.c:30) cannot drive and the stock
 * rule ends the game after 180 such frames (mission.c, see JER_EVENT_GET_UPSIDE_DOWN_FRAMES in jer_events.h).
 * Set it back on its wheels where it lies: the same orientation the engine builds from a heading
 * (TempBuildHandlingMatrix, handling.c:114-137), with the spin and the velocity taken out
 * (handling.c:84-89). Returns 1 on the frame it did it. */
static int AlleycatFlipCheck(CAR_DATA* car)
{
	if (!gAlleycat.flipRecover)
		return 0;

	if (car->hd.where.m[1][1] >= 100)
	{
		sFlipFrames = 0;
		return 0;
	}

	if (++sFlipFrames < 30)
		return 0;

	TempBuildHandlingMatrix(car, 1);

	car->st.n.linearVelocity[0] = car->st.n.linearVelocity[1] = car->st.n.linearVelocity[2] = 0;
	car->st.n.angularVelocity[0] = car->st.n.angularVelocity[1] = car->st.n.angularVelocity[2] = 0;

	AlleycatNavEvent("flip", sFlipFrames, car->hd.where.m[1][1]);
	sFlipFrames = 0;
	AlleycatHistClear();

	gAlleycat.havePlan = 0;
	gAlleycat.forceNewGoal = 1;

	return 1;
}

static unsigned int AlleycatFwdBurstPad(CAR_DATA* car, int diff)
{
	int half = car_cosmetics[car->ap.model].colBox.vx + 120;
	int rightClear = AlleycatFeelClearAbeam(car, 600, half, 150), leftClear = AlleycatFeelClearAbeam(car, 600, -half, 150);
	int right = (rightClear != leftClear) ? rightClear : (diff > 0);

	sFwdBurst--;
	gAlleycat.phase = 1;
	gAlleycat.lastSteerDir = 0;

	return CAR_PAD_ACCEL | CAR_PAD_FASTSTEER | (right ? CAR_PAD_RIGHT : CAR_PAD_LEFT);
}

/* The pad for a recovery. The stock answer is a reverse burst; with recover_adv, a car that cannot back up
 * (something at its tail) is driven out FORWARD instead, on full lock to the side that is open, because
 * reversing into the thing behind only wedged it a second time. */
static unsigned int AlleycatRecoverPad(CAR_DATA* car, int diff)
{
	if (gAlleycat.recoverAdv && !AlleycatRearClear(car))
	{
		sRecoverFrames = 0;
		sFwdBurst = 20;
		AlleycatNavEvent("recover_fwd", 0, 0);

		return AlleycatFwdBurstPad(car, diff);
	}

	sRecoverFrames = ALLEYCAT_RECOVER_FRAMES;

	return CAR_PAD_BRAKE | ((diff > 0) ? CAR_PAD_LEFT : CAR_PAD_RIGHT);
}

/* THREE-POINT TURN (config turn3). 52 speed-cause stalls in the seed-1 suite were a car creeping with the aim
 * more than ~90 degrees off its nose: the pursuit just circled on full lock at walking pace into the kerb. When
 * that has held for a few frames, the car shuffles instead: forward on lock toward the aim while the nose is
 * clear, then reverse on the opposite lock (reversing inverts the wheel, so both legs swing the nose toward the
 * aim) while the tail probes (AlleycatRearClear) are clear, alternating until the aim is within ~50 degrees, a
 * leg finds no room, or the manoeuvre has run its cap. */
#define ALLEYCAT_T3_DIFF	1000	/* trigger: |aim - heading| (4096 = 360 deg) */
#define ALLEYCAT_T3_DONE	560
#define ALLEYCAT_T3_SPEED	20
#define ALLEYCAT_T3_HOLD	10
#define ALLEYCAT_T3_LEG		50
#define ALLEYCAT_T3_CAP		300

static int sT3Phase, sT3Frames, sT3Total, sT3Hold, sT3Legs;

static int AlleycatT3Front(CAR_DATA* car)
{
	int half = car_cosmetics[car->ap.model].colBox.vx + 60;

	return AlleycatFeelClear(car, 0, 600, ALLEYCAT_FEEL_RADIUS_NOSE) &&
		AlleycatFeelClearAbeam(car, 600, half, 100) && AlleycatFeelClearAbeam(car, 600, -half, 100);
}

/* returns 0 when no manoeuvre is running (the caller carries on), else the pad */
static int AlleycatThreePoint(CAR_DATA* car, int diff, int spd, unsigned int* padOut)
{
	int adiff = diff < 0 ? -diff : diff;

	if (!gAlleycat.turn3)
		return 0;

	if (sT3Phase == 0)
	{
		if (adiff > ALLEYCAT_T3_DIFF && spd < ALLEYCAT_T3_SPEED && sRecoverFrames == 0 && sFwdBurst == 0)
			sT3Hold++;
		else
			sT3Hold = 0;

		if (sT3Hold < ALLEYCAT_T3_HOLD)
			return 0;

		sT3Hold = 0;
		sT3Total = 0;
		sT3Legs = 0;
		sT3Frames = 0;

		if (AlleycatT3Front(car))
			sT3Phase = 1;
		else if (AlleycatRearClear(car))
			sT3Phase = 2;
		else
			return 0;

		AlleycatNavEvent("turn3", adiff, sT3Phase);
	}

	sT3Total++;
	sT3Frames++;

	{
		int done = adiff < ALLEYCAT_T3_DONE || sT3Total > ALLEYCAT_T3_CAP;
		int blocked = sT3Phase == 1 ? !AlleycatT3Front(car) : (car->hd.speed < 5 && !AlleycatRearClear(car));

		if (!done && (blocked || sT3Frames > ALLEYCAT_T3_LEG) && sT3Frames > 4)
		{
			/* swap legs, but only into a leg that has room */
			int nextFront = sT3Phase == 2;

			if (nextFront ? AlleycatT3Front(car) : AlleycatRearClear(car))
			{
				sT3Phase = nextFront ? 1 : 2;
				sT3Frames = 0;
				sT3Legs++;
			}
			else
				done = 1;
		}

		if (done)
		{
			AlleycatNavEvent("turn3_end", sT3Legs, adiff < ALLEYCAT_T3_DONE);
			sT3Phase = 0;
			sT3Hold = 0;
			sStuckFrames = 0;
			return 0;
		}
	}

	sStuckFrames = 0;
	gAlleycat.phase = 1;
	gAlleycat.lastSteerDir = 0;

	if (sT3Phase == 1)
		*padOut = CAR_PAD_ACCEL | CAR_PAD_FASTSTEER | ((diff > 0) ? CAR_PAD_RIGHT : CAR_PAD_LEFT);
	else
		*padOut = CAR_PAD_BRAKE | ((diff > 0) ? CAR_PAD_LEFT : CAR_PAD_RIGHT);

	return 1;
}

static unsigned int AlleycatSteerPadImpl(CAR_DATA* car, int aimX, int aimZ)
{
	int dx = aimX - car->hd.where.t[0];
	int dz = aimZ - car->hd.where.t[2];
	int want = ratan2(dx, dz) & 0xfff;
	int frontBlocked = 0;
	int bias = AlleycatFeelers(car, &frontBlocked);
	int diff, spd;
	int ahead;
	long long aheadD2 = -1;
	int aheadRel = 0;
	unsigned int pad = 0;

	/* what the car is doing right now - speed, yaw rate, slide. The controller
	 * reads this; it is the difference between driving and walking a line. */
	gAlleycat.carState = AlleycatReadCar(car);
	gAlleycat.wantHandbrake = 0;
	gAlleycat.slipSteer = 0;
	gAlleycat.tractionLift = 0;
	gAlleycat.phase = 0;
	gAlleycat.steerUse = 0;

	/* adapt the grip budget to what this car has just shown it can do */
	AlleycatGripLearn(car);

	/* and what the plan is about to do - the corner ahead and how far off */
	gAlleycat.curve = AlleycatScanCurve(car->hd.where.t[0], car->hd.where.t[2], gAlleycat.cornerLookahead);

	/* the grip-limited speed the car may carry into that corner, and how much
	 * grip is left right now */
	gAlleycat.targetSpeed = AlleycatSpeedTarget();
	gAlleycat.gripPct = AlleycatGripPct();

	/* Another car close ahead in our lane: steer around it AND be ready to brake.
	 * The steer bias picks the side with room (or the side AWAY from the car), so
	 * it goes around rather than into it; the brake in the pedal section below is
	 * the backstop for when there is no room to go around at all. */
	ahead = AlleycatCarAhead(car, &aheadD2, &aheadRel);
	gAlleycat.aheadDist = (ahead != ALLEYCAT_AHEAD_NONE && aheadD2 >= 0) ? (int)sqrt((double)aheadD2) : -1;

	if (ahead != ALLEYCAT_AHEAD_NONE)
	{
		int rightClear = AlleycatFeelClear(car, 512, 1400, ALLEYCAT_FEEL_RADIUS_SIDE);
		int leftClear = AlleycatFeelClear(car, -512, 1400, ALLEYCAT_FEEL_RADIUS_SIDE);

		if (rightClear && !leftClear)
			bias += 220;		/* room to the right -> aim right */
		else if (leftClear && !rightClear)
			bias -= 220;		/* room to the left -> aim left */
		else
			bias += (aheadRel > 0) ? -220 : 220;	/* else away from the car */

	}

	/* nudge the aim around what the plan could not see (the feelers + traffic).
	 * SLEWED, not assigned - see AlleycatBiasSlew. */
	bias = AlleycatBiasSlew(bias);
	gAlleycat.lastBias = bias;

	want = (want + bias) & 0xfff;

	diff = ((want - car->hd.direction + 2048) & 0xfff) - 2048;
	spd = car->hd.speed;

	gAlleycat.lastDiff = diff;

	if (spd < 0)
		spd = -spd;

	/* --- stuck detection and the reverse burst it triggers --- */
	if (spd >= 15)
	{
		sHasMoved = 1;
		sStuckFrames = 0;
	}
	else if (sHasMoved)
	{
		sStuckFrames++;
	}

	if (gAlleycat.stuckAdv && sRecoverFrames == 0)
	{
		int cause = AlleycatProgressStuck(car, spd);

		if (cause >= 0)
		{
			/* the same hand-off as the speed test below, with the cause on the event */
			sStuckFrames = ALLEYCAT_STUCK_FRAMES;
			sStuckCause = cause;
		}
	}

	AlleycatFlipCheck(car);

	gAlleycat.stuckFrames = sStuckFrames;
	gAlleycat.recoverFrames = sRecoverFrames;

	if (sFwdBurst > 0)
		return AlleycatFwdBurstPad(car, diff);

	if (sRecoverFrames > 0)
	{
		/* backing into something: stop, and drive out forward */
		if (gAlleycat.recoverAdv && car->hd.speed < -5 && !AlleycatRearClear(car))
		{
			sRecoverFrames = 0;
			sFwdBurst = 20;
			AlleycatNavEvent("recover_fwd", 1, 0);
			return AlleycatFwdBurstPad(car, diff);
		}

		sRecoverFrames--;

		/* back up, steering so the NOSE swings toward the aim (the bit is
		 * inverted because we are reversing - see ALLEYCAT_RECOVER_FRAMES) */
		gAlleycat.recoverFrames = sRecoverFrames;
		gAlleycat.phase = 1;

		return CAR_PAD_BRAKE | ((diff > 0) ? CAR_PAD_LEFT : CAR_PAD_RIGHT);
	}

	{
		unsigned int t3pad = 0;

		if (AlleycatThreePoint(car, diff, spd, &t3pad))
			return t3pad;
	}

	if (sStuckFrames >= ALLEYCAT_STUCK_FRAMES)
	{
		unsigned int recoverPad;

		AlleycatNavEvent("stuck", sStuckFrames, sStuckCause);
		sStuckCause = ALLEYCAT_CAUSE_SPEED;
		AlleycatHistClear();
		gAlleycat.phase = 1;
		sStuckFrames = 0;
		sRecoverFrames = 0;
		recoverPad = AlleycatRecoverPad(car, diff);

		gAlleycat.stuckFrames = 0;
		gAlleycat.recoverFrames = sRecoverFrames;

		/* the plan is what led us here: throw it away so the next frame re-plans
		 * from wherever the reverse burst leaves us, and ask the behavior for a
		 * destination it can actually reach - WILD, i.e. anywhere in the window,
		 * so the car relocates instead of niggling at the same wedge */
		gAlleycat.havePlan = 0;
		gAlleycat.forceNewGoal = 1;
		gAlleycat.reposition = 1;

		return recoverPad;
	}

	/* --- wall evasion: a tight handbrake turn when the nose gets close -----
	 * The handbrake is NOT sent as a pad bit: handling.c cycles
	 * g_PlayerControlMode on that bit's press edge (manual -> traffic -> cop ->
	 * lead), which would hand the car to the engine's AI. The CAR_PAD hook's
	 * handled path sets cp->handbrake directly, so the mode is never touched. */
	if (spd > 12 && spd <= gAlleycat.handbrakeMax && !AlleycatFeelClear(car, 0, 1100, ALLEYCAT_FEEL_RADIUS_NOSE))
	{
		int rightClear = AlleycatFeelClear(car, 512, 1100, ALLEYCAT_FEEL_RADIUS_SIDE);
		int leftClear = AlleycatFeelClear(car, -512, 1100, ALLEYCAT_FEEL_RADIUS_SIDE);

		gAlleycat.wantHandbrake = 1;
		gAlleycat.phase = 2;
		pad = 0;	/* a handbrake turn drives no throttle */

		/* turn toward whichever side is open; if neither clearly is, toward the
		 * aim */
		if (rightClear && !leftClear)
			pad |= CAR_PAD_RIGHT;
		else if (leftClear && !rightClear)
			pad |= CAR_PAD_LEFT;
		else
			pad |= (diff > 0) ? CAR_PAD_RIGHT : CAR_PAD_LEFT;

		gAlleycat.lastSteerDir = 0;

		return pad;
	}

	/* TOO FAST FOR THE HANDBRAKE. A handbrake turn at speed throws a heavy car
	 * sideways into whatever it was avoiding. Above `handbrake_max` the answer to a
	 * wall on the nose is to scrub speed and steer for the open side - no handbrake,
	 * no fast-steer lock - and to let the brake go if the car is already sliding
	 * (a locked wheel steers nothing). */
	if (spd > gAlleycat.handbrakeMax && !AlleycatFeelClear(car, 0, 1100, ALLEYCAT_FEEL_RADIUS_NOSE))
	{
		int rightClear = AlleycatFeelClear(car, 512, 1100, ALLEYCAT_FEEL_RADIUS_SIDE);
		int leftClear = AlleycatFeelClear(car, -512, 1100, ALLEYCAT_FEEL_RADIUS_SIDE);

		pad = 0;
		gAlleycat.phase = 3;

		if (rightClear && !leftClear)
			pad |= CAR_PAD_RIGHT;
		else if (leftClear && !rightClear)
			pad |= CAR_PAD_LEFT;
		else
			pad |= (diff > 0) ? CAR_PAD_RIGHT : CAR_PAD_LEFT;

		if (ALLEYCAT_ABS(gAlleycat.carState.slip) < gAlleycat.slipLift * 3 / 2)
			pad |= CAR_PAD_BRAKE;

		gAlleycat.lastSteerDir = 0;

		return pad;
	}

	/* Scenery right on the nose AND barely moving: back up NOW rather than wait
	 * out the whole stuck timer - the earlier the car peels off, the less it
	 * grinds along the wall. */
	if (spd < 15 && !AlleycatFeelClear(car, 0, 480, ALLEYCAT_FEEL_RADIUS_NOSE))
	{
		AlleycatNavEvent("recover", 1, 0);
		gAlleycat.phase = 1;
		gAlleycat.lastSteerDir = 0;

		return AlleycatRecoverPad(car, diff);
	}

	/* --- speed: brake into the corner, power out of it --------------------
	 * target_speed already folds in the corner AND the braking distance to it,
	 * so simply tracking it is what makes the car slow BEFORE the corner rather
	 * than at it. That is the momentum term the old driver had no idea about. */
	if (car->hd.speed < 0)
	{
		pad = CAR_PAD_ACCEL;		/* reversing: power back out */
	}
	else if (spd > gAlleycat.targetSpeed + ALLEYCAT_BRAKE_BAND)
	{
		pad = CAR_PAD_BRAKE;		/* well over the corner speed: brake */
	}
	else if (spd > gAlleycat.targetSpeed)
	{
		pad = 0;			/* a little over: just lift off */
	}
	else if (spd < gAlleycat.targetSpeed - 12)
	{
		pad = CAR_PAD_ACCEL;		/* under it: power out */
	}
	else
	{
		pad = 0;			/* on the target: hold steady */
	}

	/* steer with hysteresis, so it does not saw at the wheel: start turning when
	 * the error passes START, keep turning until it falls back under HOLD, and
	 * never flip sides on noise. */
	{
		int startBand = 70;
		int holdBand = 30;
		/* Lead the heading error with where the nose is ABOUT to be. Heavy cars
		 * carry real rotational momentum, so chasing the current error overshoots;
		 * subtracting yaw*lead lets the wheel straighten - and countersteer - before
		 * the error closes, which is what stops the up-the-street oscillation. */
		int pred = diff - gAlleycat.carState.yaw * gAlleycat.yawLead + AlleycatSlipSteer(car);
		int apred = pred < 0 ? -pred : pred;
		int dir = pred > 0 ? 1 : -1;

		gAlleycat.lastPred = pred;	/* the steer trace reads this */

		if (gAlleycat.steerAnalog)
		{
			/* proportional: the wheel angle the path needs, through the engine's analog stick */
			AlleycatSteerAnalog(car, pred, spd, &pad);
		}
		else if (gAlleycat.lastSteerDir == dir && apred > holdBand)
			;					/* stay on it */
		else if (apred > startBand)
			gAlleycat.lastSteerDir = dir;
		else
			gAlleycat.lastSteerDir = 0;

		/* TIGHT TURN: a real heading error gets the fast lock rate (see
		 * ALLEYCAT_FASTSTEER_BAND). Added here, where `apred` is the damped
		 * error the decision actually used. */
		if (!gAlleycat.steerAnalog && gAlleycat.lastSteerDir != 0 && apred > ALLEYCAT_FASTSTEER_BAND &&
		    (spd <= gAlleycat.fastSteerMax || apred > ALLEYCAT_FASTSTEER_BAND * 3))
			pad |= (unsigned int)CAR_PAD_FASTSTEER;
	}

	if (!gAlleycat.steerAnalog)
	{
		if (gAlleycat.lastSteerDir > 0)
			pad |= CAR_PAD_RIGHT;
		else if (gAlleycat.lastSteerDir < 0)
			pad |= CAR_PAD_LEFT;
	}

	AlleycatTraction(car, spd, &pad);

	/* No brake for a heading error alone: the engine already adds autoBrake while
	 * the wheel is turned (handling.c), and stopping the car is what stops it
	 * turning. The brake above is only ever for genuine over-speed. */

	/* A car close ahead in our lane: lift off the throttle. NO brake - braking
	 * for traffic is what made the car crawl down a street with oncoming cars.
	 * The engine handles any contact; this only stops us driving into it. */
	/* Another car in our lane: lift, and brake if it is genuinely close. Going
	 * around is the steer bias above; this is the "absolutely do not hit it"
	 * backstop for when there is nowhere to go around. */
	if (ahead != ALLEYCAT_AHEAD_NONE)
	{
		pad &= ~(unsigned int)CAR_PAD_ACCEL;

		if (aheadD2 >= 0 && aheadD2 < 750LL * 750LL)
			pad |= CAR_PAD_BRAKE;
	}

	/* The nose is genuinely blocked - a FRESH probe, not the coarse grid: brake.
	 * The feeler bias above steers around it; this is the backstop for when there
	 * is nothing to steer around. */
	if (frontBlocked)
	{
		pad &= ~(unsigned int)CAR_PAD_ACCEL;
		pad |= CAR_PAD_BRAKE;
	}

	/* Walls are the A* path's job: it routes around blocked samples, and it
	 * re-plans every replan_ms. A forward wall probe here only fought the plan -
	 * braking for corners the path was about to take, and (with the old
	 * turn-to-the-roomier-side) steering the car into the wall it was braking
	 * for. If the plan is ever wrong and the car wedges, the stuck recovery
	 * above backs it out. */

	return pad;
}

/* The public entry: wraps the implementation so the last pad is available for
 * the once-a-second log without threading it out by hand. */
unsigned int AlleycatDriveSteerPad(CAR_DATA* car, int aimX, int aimZ)
{
	unsigned int pad = AlleycatSteerPadImpl(car, aimX, aimZ);

	gAlleycat.lastPad = (int)pad;

	/* WHEELSPIN launch. CAR_PAD_WHEELSPIN makes the engine apply MAXIMUM thrust
	 * regardless of the pedal (wheelforces.c: thrust = powerRatio * 5000), which
	 * is how a chased car gets off the line. It buys that by loading the front
	 * tyre force and starving the rear (`*rearFS = 0x780 - *frontFS`), so a
	 * wheelspun car has little rear grip and spins out the moment it is asked to
	 * turn - and Circle is the handbrake's opposite rather than a free button.
	 *
	 * So it is used ONLY to get going in a straight line while running for it,
	 * and the pad goes back to plain throttle the moment the car has to point
	 * anywhere. The guard is the FRONT WHEEL ANGLE and the heading error, not
	 * the pad bits: the bits lead the wheel by a frame or two, so requiring "no
	 * steering bit" as well asked for something that almost never holds and made
	 * the whole thing a no-op. The engine also cancels wheelspin by itself above
	 * a wheel speed, which is the last line of defence. */
	if (gAlleycat.panicFlee && gAlleycat.panicWheelspin && car != NULL &&
	    (pad & CAR_PAD_ACCEL) && ALLEYCAT_ABS(gAlleycat.lastDiff) < 150 &&
	    ALLEYCAT_ABS(car->wheel_angle) < 80 && ALLEYCAT_ABS(gAlleycat.carState.slip) < gAlleycat.slipLift)
	{
		pad = (pad & ~(unsigned int)CAR_PAD_ACCEL) | (unsigned int)CAR_PAD_WHEELSPIN;
		gAlleycat.lastPad = (int)pad;
	}

	/* STEERING CAP (Evade's `max_steer`): stop adding lock once the front wheel
	 * is at the cap. Alleycat steers with the regular D-pad rate, which the engine
	 * tops out at 352 (handling.c), so a cap of 352 or more changes nothing. Not
	 * applied to the emergency paths (the wall-evasion handbrake turn, the
	 * reverse burst), which need the whole lock. */
	if (car != NULL && gAlleycat.steerCap > 0 && gAlleycat.steerCap < 352 &&
	    !gAlleycat.wantHandbrake && gAlleycat.recoverFrames == 0)
	{
		if ((pad & CAR_PAD_RIGHT) && car->wheel_angle >= gAlleycat.steerCap)
			pad &= ~(unsigned int)CAR_PAD_RIGHT;

		if ((pad & CAR_PAD_LEFT) && car->wheel_angle <= -gAlleycat.steerCap)
			pad &= ~(unsigned int)CAR_PAD_LEFT;

		gAlleycat.lastPad = (int)pad;
	}

	/* the ACTUAL front wheel angle, read back after the engine applied the pad
	 * (30 Hz logic, one frame behind). This is the readout that shows the wheel
	 * being centred between corrections - see ALLEYCAT_CFG_STEER_TRACE. */
	if (car != NULL)
		gAlleycat.lastWheel = car->wheel_angle;

	return pad;
}

/* Hold: come to a stop and stay there. See alleycat_drive.h for why this is a
 * separate primitive rather than a flag on the steering pad. */
unsigned int AlleycatDriveHoldPad(CAR_DATA* car)
{
	int spd;
	unsigned int pad;

	if (car == NULL)
		return 0;

	spd = car->hd.speed;

	if (spd < 0)
		spd = -spd;

	/* The once-a-second log prints carState and the last-* fields, and this path
	 * never reaches AlleycatSteerPadImpl to fill them - so refresh them here or the
	 * readout freezes at whatever the last real steering frame left. */
	gAlleycat.carState = AlleycatReadCar(car);
	gAlleycat.targetSpeed = 0;
	gAlleycat.lastDiff = 0;
	gAlleycat.lastBias = 0;
	gAlleycat.lastSteerDir = 0;
	gAlleycat.wantHandbrake = 0;
	gAlleycat.slipSteer = 0;
	gAlleycat.tractionLift = 0;

	/* parked on purpose is not wedged: the stop itself must not count toward the
	 * stuck timer, or pulling away again (a light going green, the followed car
	 * leaving) starts most of the way to a reverse burst */
	sStuckFrames = 0;
	gAlleycat.stuckFrames = 0;

	pad = (spd > 8) ? CAR_PAD_BRAKE : 0;

	gAlleycat.lastPad = (int)pad;

	return pad;
}

/* A new level (JER_EVENT_GAME_START): the stuck timers and the held steering describe the last one. */
void AlleycatPadReset(void)
{
	sStuckFrames = 0;
	sRecoverFrames = 0;
	sHasMoved = 0;
	sFlipFrames = 0;
	sFwdBurst = 0;
	sT3Phase = 0;
	sT3Hold = 0;
	sStuckCause = 0;
	AlleycatHistClear();

	gAlleycat.lastSteerDir = 0;
	gAlleycat.lastDiff = gAlleycat.lastBias = gAlleycat.lastPred = 0;
	gAlleycat.wantHandbrake = 0;
	gAlleycat.stuckFrames = gAlleycat.recoverFrames = 0;
	gAlleycat.slipSteer = 0;
	gAlleycat.tractionLift = 0;
}
