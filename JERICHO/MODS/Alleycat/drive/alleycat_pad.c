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
#define ALLEYCAT_STEER_DEAD	40	/* game units of error below which the wheel is left to centre */

static int sStuckFrames;
static int sRecoverFrames;
static int sCornered;	/* frames spent crawling with a car in the way */

static int sHasMoved;	/* only start counting "stuck" once the car has driven */

/* COMMITMENT. Three emergency manoeuvres pick a turn side from what the feelers
 * see THAT FRAME, and at a building corner the feelers alternate frame to frame -
 * so the car swung one way, then the other, and ended up spun across the street.
 * A side, once chosen, is now held for ALLEYCAT_TURN_COMMIT frames (a wall turn)
 * or for the whole reverse burst. */
#define ALLEYCAT_TURN_COMMIT	14
#define ALLEYCAT_RECOVER_MIN	12	/* a burst may end early after this, once it points the right way */

static int sTurnFrames;		/* >0: the wall-turn side below is held */
static unsigned int sTurnPad;
static unsigned int sRecoverPad;	/* the steer bit held for the reverse burst */

static unsigned int AlleycatTurnSide(int diff, int rightClear, int leftClear)
{
	if (sTurnFrames <= 0)
	{
		if (rightClear && !leftClear)
			sTurnPad = CAR_PAD_RIGHT;
		else if (leftClear && !rightClear)
			sTurnPad = CAR_PAD_LEFT;
		else
			sTurnPad = (diff > 0) ? CAR_PAD_RIGHT : CAR_PAD_LEFT;

		sTurnFrames = ALLEYCAT_TURN_COMMIT;
	}

	return sTurnPad;
}

/* the steer bit for a reverse burst: inverted (see above), and chosen ONCE */
static unsigned int AlleycatStartRecover(int diff)
{
	sRecoverFrames = ALLEYCAT_RECOVER_FRAMES;
	sRecoverPad = (diff > 0) ? CAR_PAD_LEFT : CAR_PAD_RIGHT;

	return CAR_PAD_BRAKE | sRecoverPad;
}

static unsigned int AlleycatSteerPadImpl(CAR_DATA* car, int aimX, int aimZ)
{
	int dx = aimX - car->hd.where.t[0];
	int dz = aimZ - car->hd.where.t[2];
	int want = ratan2(dx, dz) & 0xfff;
	int frontBlocked = 0;
	int wallBias = AlleycatFeelers(car, &frontBlocked);
	int bias = wallBias;
	int carBias = 0, dodging = 0, boxed = 0;
	int diff, spd;
	int squeeze;
	long long aheadD2 = -1;
	unsigned int pad = 0;

	/* what the car is doing right now - speed, yaw rate, slide. The controller
	 * reads this; it is the difference between driving and walking a line. */
	gAlleycat.carState = AlleycatReadCar(car);
	gAlleycat.wantHandbrake = 0;
	gAlleycat.slipSteer = 0;
	gAlleycat.tractionLift = 0;

	/* adapt the grip budget to what this car has just shown it can do */
	AlleycatGripLearn(car);

	/* and what the plan is about to do - the corner ahead and how far off */
	gAlleycat.curve = AlleycatScanCurve(car->hd.where.t[0], car->hd.where.t[2], gAlleycat.cornerLookahead);

	/* the grip-limited speed the car may carry into that corner, and how much
	 * grip is left right now */
	gAlleycat.targetSpeed = AlleycatSpeedTarget();
	gAlleycat.gripPct = AlleycatGripPct();

	/* World-frame multi-car capsule avoidance: evaluates candidate swerve corridors
	 * around `want` against scenery and all nearby cars' current + predicted paths. */
	dodging = AlleycatTrafficAvoid(car, want, &carBias, &aheadD2, &boxed);

	/* SQUEEZE. Scenery is a hard no; a car is not. Chased, or boxed in by cars
	 * (crawling with one in the way for ~2/3 s), the bigger win is the gap even if it
	 * costs a clipped bumper - so the car stops yielding to traffic: it still steers
	 * for the gap, but no longer lifts or brakes for the car in the way. */
	{
		int aspd = car->hd.speed < 0 ? -car->hd.speed : car->hd.speed;

		if ((dodging || aheadD2 >= 0) && aspd < 20)
			sCornered++;
		else if ((!dodging && aheadD2 < 0) || aspd >= 40)
			sCornered = 0;

		squeeze = gAlleycat.panicFlee || sCornered >= 20;
	}

	if (dodging)
	{
		int effCarBias = squeeze ? (carBias * 3 / 4) : carBias;

		/* AlleycatTrafficAvoid already verified scenery clearance along effCarBias's
		 * chosen corridor, so do not overwrite it with a mild opposing wall feeler.
		 * Only blend when both push the same way or an immediate wall emergency hits. */
		if ((wallBias >= 420 && effCarBias < 0) || (wallBias <= -420 && effCarBias > 0))
			bias = (wallBias + effCarBias) / 2;
		else if (wallBias > 0 && effCarBias >= 0)
			bias = (wallBias > effCarBias) ? wallBias : effCarBias;
		else if (wallBias < 0 && effCarBias <= 0)
			bias = (wallBias < effCarBias) ? wallBias : effCarBias;
		else
			bias = effCarBias;
	}

	/* nudge the aim around what the plan could not see (the feelers + traffic).
	 * SLEWED, not assigned - see AlleycatBiasSlew. */
	bias = AlleycatBiasSlew(bias, dodging);
	gAlleycat.lastBias = bias;
	gAlleycat.lastWant = want;
	gAlleycat.dodgeActive = dodging;
	gAlleycat.dodgeSide = (bias > 20) ? 1 : ((bias < -20) ? -1 : 0);
	gAlleycat.dodgeBoxed = boxed;

	want = (want + bias) & 0xfff;

	diff = ((want - car->hd.direction + 2048) & 0xfff) - 2048;
	spd = car->hd.speed;

	gAlleycat.lastDiff = diff;

	if (spd < 0)
		spd = -spd;

	if (sTurnFrames > 0)
		sTurnFrames--;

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

	gAlleycat.stuckFrames = sStuckFrames;
	gAlleycat.recoverFrames = sRecoverFrames;

	if (sRecoverFrames > 0)
	{
		sRecoverFrames--;

		/* back up, steering so the NOSE swings toward the aim (the bit is
		 * inverted because we are reversing - see ALLEYCAT_RECOVER_FRAMES) on the
		 * side chosen when the burst began. Once it has backed far enough to point
		 * roughly at the aim with the nose open, stop: more reverse only backs it
		 * into whatever is behind. */
		if (ALLEYCAT_RECOVER_FRAMES - sRecoverFrames >= ALLEYCAT_RECOVER_MIN && ALLEYCAT_ABS(diff) < 256 &&
		    AlleycatFeelClear(car, 0, 900, ALLEYCAT_FEEL_RADIUS_NOSE))
			sRecoverFrames = 0;

		/* ...and never reverse into something: a feeler BEHIND the car (the probe
		 * takes a negative distance), so a burst ends as the tail nears a wall
		 * instead of trading one wedge for another */
		if (sRecoverFrames > 0 && car->hd.speed < 0 && !AlleycatFeelClear(car, 0, -650, ALLEYCAT_FEEL_RADIUS_NOSE))
			sRecoverFrames = 0;

		gAlleycat.recoverFrames = sRecoverFrames;

		if (sRecoverFrames > 0)
			return CAR_PAD_BRAKE | sRecoverPad;
	}

	if (sStuckFrames >= ALLEYCAT_STUCK_FRAMES)
	{
		sStuckFrames = 0;

		gAlleycat.stuckFrames = 0;
		gAlleycat.recoverFrames = sRecoverFrames;

		/* the plan is what led us here: throw it away so the next frame re-plans
		 * from wherever the reverse burst leaves us, and ask the behavior for a
		 * destination it can actually reach - WILD, i.e. anywhere in the window,
		 * so the car relocates instead of niggling at the same wedge */
		gAlleycat.havePlan = 0;
		gAlleycat.forceNewGoal = 1;
		gAlleycat.reposition = 1;

		return AlleycatStartRecover(diff);
	}

	/* --- wall evasion: a tight handbrake turn when the nose gets close -----
	 * The handbrake is NOT sent as a pad bit: handling.c cycles
	 * g_PlayerControlMode on that bit's press edge (manual -> traffic -> cop ->
	 * lead), which would hand the car to the engine's AI. The CAR_PAD hook's
	 * handled path sets cp->handbrake directly, so the mode is never touched. */
	/* the wall has to be CLOSE for the speed (a corner passing at the edge of the
	 * feeler at walking pace is not worth a handbrake turn) */
	if (spd > 12 && spd <= gAlleycat.handbrakeMax && !AlleycatFeelClear(car, 0, 500 + spd * 8, ALLEYCAT_FEEL_RADIUS_NOSE))
	{
		int rightClear = AlleycatFeelClear(car, 320, 1050, ALLEYCAT_FEEL_RADIUS_SIDE) &&
			AlleycatFeelClear(car, 512, 950, ALLEYCAT_FEEL_RADIUS_SIDE);
		int leftClear = AlleycatFeelClear(car, -320, 1050, ALLEYCAT_FEEL_RADIUS_SIDE) &&
			AlleycatFeelClear(car, -512, 950, ALLEYCAT_FEEL_RADIUS_SIDE);

		gAlleycat.wantHandbrake = 1;
		pad = 0;	/* a handbrake turn drives no throttle */

		/* turn toward whichever side is open; if neither clearly is, toward the
		 * aim - and stay with that side for a moment */
		pad |= AlleycatTurnSide(diff, rightClear, leftClear);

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
		int rightClear = AlleycatFeelClear(car, 320, 1050, ALLEYCAT_FEEL_RADIUS_SIDE) &&
			AlleycatFeelClear(car, 512, 950, ALLEYCAT_FEEL_RADIUS_SIDE);
		int leftClear = AlleycatFeelClear(car, -320, 1050, ALLEYCAT_FEEL_RADIUS_SIDE) &&
			AlleycatFeelClear(car, -512, 950, ALLEYCAT_FEEL_RADIUS_SIDE);

		pad = AlleycatTurnSide(diff, rightClear, leftClear);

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
		gAlleycat.lastSteerDir = 0;

		return AlleycatStartRecover(diff);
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
	else if (spd < gAlleycat.targetSpeed)
	{
		/* just under it: THROTTLE AS A DUTY CYCLE, the pad's stand-in for a
		 * part-pressed pedal. A heavy car holds speed on a trickle of power; full
		 * on / full off here made it surge and bleed speed in turn. 0..3 frames of
		 * every 4, by how far under. */
		pad = ((int)(gAlleycat.tick & 3) < (gAlleycat.targetSpeed - spd) / 3) ? CAR_PAD_ACCEL : 0;
	}
	else
	{
		pad = 0;
	}

	/* STEERING. Lead the heading error with where the nose is ABOUT to be: heavy cars
	 * carry real rotational momentum, so chasing the current error overshoots, and
	 * subtracting yaw*lead lets the wheel straighten (and countersteer) before the
	 * error closes. The slip term adds the slide.
	 *
	 * `steer_mode` 1 (default) steers by WHEEL ANGLE, like an analogue stick. The pad
	 * is digital, but handling.c turns it into an integrator: a held bit winds the
	 * wheel +-32 a frame (+-64 with the fast bit) and a released one centres it 64 a
	 * frame. So the error becomes a TARGET angle (less lock the faster the car goes),
	 * and the pad is tapped only while the wheel is short of it - the release does
	 * the rest. 0 is the old hysteresis relay: lock until the error closes. */
	{
		int lead = (dodging && !boxed) ? (gAlleycat.yawLead / 2) : gAlleycat.yawLead;
		int pred = diff - gAlleycat.carState.yaw * lead + AlleycatSlipSteer(car);
		int apred = pred < 0 ? -pred : pred;
		int dir = pred > 0 ? 1 : -1;
		int fast = 0;

		gAlleycat.lastPred = pred;	/* the steer trace reads this */

		if (gAlleycat.steerMode)
		{
			int wheel = car->wheel_angle;
			int absBias = ALLEYCAT_ABS(bias);
			int evadeFloor = 160 + absBias / 2;
			int lim = 511 - (spd > 30 ? (spd - 30) * 3 : 0);
			int wantAngle = apred < ALLEYCAT_STEER_DEAD ? 0 : apred * 3 / 2;
			int aw = wheel < 0 ? -wheel : wheel;
			int signedWheel = (wheel * dir < 0) ? -aw : aw;

			/* Unlock front-wheel lock authority during active obstacle/vehicle swerves
			 * so high-speed `lim = 160` does not starve an urgent dodge of steering. */
			if (evadeFloor > 352) evadeFloor = 352;
			if (lim < evadeFloor) lim = evadeFloor;
			if (gAlleycat.steerCap > 0 && !dodging && absBias < 180 && lim > gAlleycat.steerCap)
				lim = gAlleycat.steerCap;
			if (wantAngle > lim) wantAngle = lim;

			/* short of the target, or on the wrong side of centre: tap toward it */
			if (wantAngle > 0 && (wheel * dir < 0 || aw < wantAngle))
			{
				int gap = wantAngle - signedWheel;
				gAlleycat.lastSteerDir = dir;
				fast = gap > ALLEYCAT_FASTSTEER_BAND || (absBias >= 180 && gap > 96);
			}
			else
				gAlleycat.lastSteerDir = 0;
		}
		else
		{
			if (gAlleycat.lastSteerDir == dir && apred > 30)
				;					/* stay on it */
			else if (apred > 70)
				gAlleycat.lastSteerDir = dir;
			else
				gAlleycat.lastSteerDir = 0;

			fast = apred > ALLEYCAT_FASTSTEER_BAND;
		}

		/* TIGHT TURN: a real error (or an active obstacle dodge when not sliding)
		 * gets the fast lock rate (64/frame instead of 32/frame). */
		if (gAlleycat.lastSteerDir != 0 && fast &&
		    (spd <= gAlleycat.fastSteerMax || apred > ALLEYCAT_FASTSTEER_BAND * 3 ||
		     (ALLEYCAT_ABS(bias) >= 180 && ALLEYCAT_ABS(gAlleycat.carState.slip) < gAlleycat.slipLift)))
			pad |= (unsigned int)CAR_PAD_FASTSTEER;
	}

	if (gAlleycat.lastSteerDir > 0)
		pad |= CAR_PAD_RIGHT;
	else if (gAlleycat.lastSteerDir < 0)
		pad |= CAR_PAD_LEFT;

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
	/* Traffic pedal discipline:
	 *   - when a clean swerve corridor exists (!boxed), keep momentum through the
	 *     dodge and only lift/brake if a car gets very close on the actual nose;
	 *   - when pinched by compound traffic (boxed), scrub speed immediately so the
	 *     gap opens and the car can thread it cleanly. */
	if (!squeeze)
	{
		if (dodging && boxed)
		{
			pad &= ~(unsigned int)CAR_PAD_ACCEL;

			if ((aheadD2 < 0 || aheadD2 < 1250LL * 1250LL) &&
			    ALLEYCAT_ABS(gAlleycat.carState.slip) < gAlleycat.slipLift * 3 / 2)
				pad |= CAR_PAD_BRAKE;
		}
		else if (aheadD2 >= 0)
		{
			long long liftR = dodging ? 580LL : (long long)(gAlleycat.avoidDist > ALLEYCAT_AVOID_MAX ? ALLEYCAT_AVOID_MAX : gAlleycat.avoidDist);
			long long brakeR = dodging ? 420LL : 750LL;

			if (aheadD2 <= liftR * liftR)
				pad &= ~(unsigned int)CAR_PAD_ACCEL;

			if (aheadD2 < brakeR * brakeR)
				pad |= CAR_PAD_BRAKE;
		}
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
	    !gAlleycat.wantHandbrake && gAlleycat.recoverFrames == 0 &&
	    ALLEYCAT_ABS(gAlleycat.lastBias) < 180)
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
	sTurnFrames = 0;
	sCornered = 0;
	sHasMoved = 0;

	gAlleycat.lastSteerDir = 0;
	gAlleycat.lastDiff = gAlleycat.lastBias = gAlleycat.lastPred = 0;
	gAlleycat.wantHandbrake = 0;
	gAlleycat.stuckFrames = gAlleycat.recoverFrames = 0;
	gAlleycat.slipSteer = 0;
	gAlleycat.tractionLift = 0;
}
