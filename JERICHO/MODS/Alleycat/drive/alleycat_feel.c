/*
 * alleycat_feel.c -- the short-range senses: the traffic probe and the feelers.
 *
 * The A* plan is made on a coarse grid that is up to a re-plan old; these look
 * at the REAL scenery and traffic just ahead and turn it into a steering bias and
 * a "nose blocked" flag. See alleycat_drive_priv.h.
 */

#include "alleycat_drive_priv.h"

/* ------------------------------------------------------------------ */
/* traffic                                                              */
/* ------------------------------------------------------------------ */

/* is a car roughly ahead of us, close enough to matter? returns its heading
 * offset (signed) when it is, or a sentinel when it is not. Only the cars that
 * are truly close, and roughly in our lane, count: a wider net brakes for
 * oncoming traffic and makes the car crawl. Also reports the CLOSEST one's
 * squared distance and which side it sits on, for steering around it. */
int AlleycatCarAhead(CAR_DATA* car, long long* dist2Out, int* relOut)
{
	int i, spd;
	int cx = car->hd.where.t[0];
	int cz = car->hd.where.t[2];
	int range = gAlleycat.avoidDist;
	long long range2;
	long long bestD2 = -1;
	int bestRel = 0;

	if (dist2Out) *dist2Out = -1;
	if (relOut) *relOut = 0;

	if (range > ALLEYCAT_AVOID_MAX)
	{
		/* The cap is deliberate - a car does not brake for traffic half a street
		 * away - but it used to be SILENT, so `avoid_dist = 1800` in the config
		 * did nothing at all and looked broken. Say so once. */
		static int warned;

		if (!warned && gAlleycat.ctx != NULL)
		{
			gAlleycat.ctx->jer_log(gAlleycat.ctx,
				"[Alleycat] avoid_dist %d exceeds the %d cap; using %d\n",
				range, ALLEYCAT_AVOID_MAX, ALLEYCAT_AVOID_MAX);
			warned = 1;
		}

		range = ALLEYCAT_AVOID_MAX;
	}

	/* Scale forward detection with speed so a fast car spots traffic early
	 * enough to swerve around it instead of reacting 6 frames before impact. */
	spd = car->hd.speed < 0 ? -car->hd.speed : car->hd.speed;
	range += spd * 12;

	range2 = (long long)range * range;

	for (i = 0; i < MAX_CARS; i++)
	{
		CAR_DATA* o = &car_data[i];
		int ox, oz, rel;
		long long d2;

		if (o == car || o->controlType == CONTROL_TYPE_NONE)
			continue;

		/* A car we are FOLLOWING (or running from) is the destination, not
		 * traffic: swerving around it and braking for it is what made a follower
		 * try to overtake the car it was told to tail. The follow clearance is
		 * what keeps the two apart. */
		if (i == gAlleycat.followCarId)
			continue;

		ox = o->hd.where.t[0] - cx;
		oz = o->hd.where.t[2] - cz;
		/* 64-bit: with a 32-bit long a car ~46,000+ units away wrapped NEGATIVE,
		 * passed this gate and counted as right in front (phantom brake/swerve) */
		d2 = (long long)ox * ox + (long long)oz * oz;

		if (d2 > range2)
			continue;

		rel = ((ratan2(ox, oz) - car->hd.direction + 2048) & 0xfff) - 2048;

		if (rel <= -450 || rel >= 450)
			continue;	/* not within ~40 deg of our nose */

		/* keep the CLOSEST one, not the first found */
		if (bestD2 < 0 || d2 < bestD2)
		{
			bestD2 = d2;
			bestRel = rel;
		}
	}

	if (bestD2 < 0)
		return ALLEYCAT_AHEAD_NONE;

	if (dist2Out) *dist2Out = bestD2;
	if (relOut) *relOut = bestRel;

	return bestRel;
}

/* ------------------------------------------------------------------ */
/* feelers                                                             */
/* ------------------------------------------------------------------ */
/* Short, fresh, thin CellEmpty probes fanned in front of the car. The A* grid is
 * coarse (512-unit samples), the window is only rebuilt every replan_ms, and
 * CellEmpty deliberately ignores smashables - so there are places the plan does
 * not have the full picture. These feelers look at the REAL scenery just ahead
 * and produce a steering bias (and a nose-blocked flag), which nudges the pursuit
 * aim around what the plan missed. They are short on purpose: a long probe reacts
 * to walls the car would have turned before reaching.
 *
 * A wall on the LEFT pushes the aim RIGHT (a negative angle) and the reverse,
 * so a street with walls both sides cancels out and only a genuine drift toward
 * one is corrected. */

int AlleycatFeelClear(CAR_DATA* car, int off, int dist, int radius)
{
	int dir = (car->hd.direction + off) & 0xfff;
	VECTOR v;

	v.vx = car->hd.where.t[0] + (int)((long long)dist * RSIN(dir) / 4096);
	v.vz = car->hd.where.t[2] + (int)((long long)dist * RCOS(dir) / 4096);

	/* OUTSIDE the loaded level is never "clear": CellEmpty reads an out-of-level
	 * cell as EMPTY, so a feeler beyond the map edge would otherwise wave the car
	 * straight off it. The ground is only read once we know it is in-bounds. */
	if (v.vx + units_across_halved < 0 || v.vx - units_across_halved >= 0 ||
	    v.vz + units_down_halved < 0 || v.vz - units_down_halved >= 0)
		return 0;

	v.vy = MapHeight(&v);	/* probe at the ground THERE, not at our own height */

	if (!CellEmpty(&v, radius))
		return 0;

	/* ...and the SAME probe again, this time also counting the smashable props
	 * CellEmpty skips (light posts, fencing). SHARED with the occupancy grid: the
	 * grid marks a sample with those in it as blocked, so the A* routes around
	 * them and the feelers are the short-range backstop for anything the grid is
	 * too coarse to see. */
	if (AlleycatMapCellHasSmashable(&v, radius))
		return 0;

	return 1;
}

/* RELEASE HYSTERESIS - the obstacle response needs its own, and this is where.
 *
 * A probe that has read blocked keeps counting for a few frames after it first
 * reads clear. Without it the bias has hard edges: pass a pole and the 300 (or
 * 150) that feeler contributed vanishes the SAME frame the probe clears, which
 * steps the aim by up to 26 deg and hands the heading loop a step input - the
 * wheel saws and the car fishtails. Holding the edge turns the step into a ramp.
 *
 * The NOSE is held too, on purpose: its only consumer is a brake, and a brake
 * that outlives the obstacle by 0.2 s is strictly safer than stamping back on
 * the throttle the instant the grille clears. (The wall-evasion and the
 * nose-on-scenery-at-a-standstill probes below are deliberately NOT held - they
 * are the emergency paths, and there a fresh reading is the honest one.) */
#define ALLEYCAT_FEEL_HOLD	6	/* frames a cleared feeler keeps counting */

static int sFeelHold[5];	/* [0..3] the four side feelers, [4] the nose */

static int AlleycatFeelBlocked(int which, int clear)
{
	if (!clear)
	{
		sFeelHold[which] = ALLEYCAT_FEEL_HOLD;
		return 1;
	}

	if (sFeelHold[which] > 0)
	{
		sFeelHold[which]--;
		return 1;
	}

	return 0;
}

int AlleycatFeelers(CAR_DATA* car, int* frontBlocked)
{
	int bias = 0;

	*frontBlocked = 0;

	/* left feelers push right (negative), right feelers push left (positive) */
	if (AlleycatFeelBlocked(0, AlleycatFeelClear(car, 512, 900, ALLEYCAT_FEEL_RADIUS_SIDE)))	bias -= 300;
	if (AlleycatFeelBlocked(1, AlleycatFeelClear(car, 256, 1200, ALLEYCAT_FEEL_RADIUS_SIDE)))	bias -= 150;
	if (AlleycatFeelBlocked(2, AlleycatFeelClear(car, -256, 1200, ALLEYCAT_FEEL_RADIUS_SIDE)))	bias += 150;
	if (AlleycatFeelBlocked(3, AlleycatFeelClear(car, -512, 900, ALLEYCAT_FEEL_RADIUS_SIDE)))	bias += 300;

	if (AlleycatFeelBlocked(4, AlleycatFeelClear(car, 0, 800, ALLEYCAT_FEEL_RADIUS_NOSE)))	*frontBlocked = 1;

	return bias;
}

/* SLEW LIMIT on the aim nudge. The hold above ramps a single feeler, but several
 * can still flip in one frame (a gap between two probes opens and closes) and the
 * traffic bias then adds another 220 on top, so the TOTAL is moved toward its new
 * value by at most ALLEYCAT_BIAS_SLEW a frame rather than assigned. A step into the
 * aim is a step into the heading loop, and that is what the wheel saws on. */
#define ALLEYCAT_BIAS_SLEW	150	/* aim units per frame */

static int sBiasApplied;

int AlleycatBiasSlew(int want)
{
	int d = want - sBiasApplied;

	if (d > ALLEYCAT_BIAS_SLEW)
		d = ALLEYCAT_BIAS_SLEW;
	else if (d < -ALLEYCAT_BIAS_SLEW)
		d = -ALLEYCAT_BIAS_SLEW;

	sBiasApplied += d;

	return sBiasApplied;
}

/* A new level (JER_EVENT_GAME_START): the held readings describe the last one. */
void AlleycatFeelReset(void)
{
	int i;

	for (i = 0; i < 5; i++)
		sFeelHold[i] = 0;

	sBiasApplied = 0;
}

/* ------------------------------------------------------------------ */
/* the dodge sweep                                                      */
/* ------------------------------------------------------------------ */

/* The feelers above read SCENERY: a car is not scenery, so "room to the right" used
 * to mean "no wall there" while a car sat in it. This sweeps candidate headings
 * either side of the nose - narrow first - and takes the first that is clear of
 * BOTH scenery and other cars along its corridor. The offset it returns is the
 * dodge: a small one is a gentle veer, a big one a sharp swerve. */
#define ALLEYCAT_DODGE_CAR_RADIUS	480	/* a car's half-width plus ours, with room */

/* Returns 1 if corridor `off` is clear of scenery and both current &
 * short-horizon predicted positions of other cars (using exact world-unit
 * velocity = linearVelocity >> 12). Writes min squared car distance. */
static int AlleycatCorridorClear(CAR_DATA* car, int off, long long* minCarD2Out)
{
	int spd = car->hd.speed < 0 ? -car->hd.speed : car->hd.speed;
	int reach = (spd > 60) ? (spd - 60) * 5 : 0;
	int wvx = FIXEDH(car->st.n.linearVelocity[0]);
	int wvz = FIXEDH(car->st.n.linearVelocity[2]);
	int worldSpd = (wvx < 0 ? -wvx : wvx) + (wvz < 0 ? -wvz : wvz);
	int probe[3];
	int dir = (car->hd.direction + off) & 0xfff;
	int p, i;
	long long minD2 = 1000000000000LL;
	int clear = 1;

	if (worldSpd < 32)
		worldSpd = 32;

	probe[0] = 600;
	probe[1] = 1000 + reach / 2;
	probe[2] = 1400 + reach;

	for (p = 0; p < 3; p++)
	{
		int x = car->hd.where.t[0] + (int)((long long)probe[p] * RSIN(dir) / 4096);
		int z = car->hd.where.t[2] + (int)((long long)probe[p] * RCOS(dir) / 4096);
		int tFrames = probe[p] / worldSpd;

		if (tFrames < 1) tFrames = 1;
		if (tFrames > 8) tFrames = 8;

		if (!AlleycatFeelClear(car, off, probe[p], ALLEYCAT_FEEL_RADIUS_SIDE))
		{
			if (minCarD2Out) *minCarD2Out = -1;
			return 0;
		}

		for (i = 0; i < MAX_CARS; i++)
		{
			const CAR_DATA* o = &car_data[i];
			long long dx, dz, d2;
			int ovx, ovz;

			if (o == car || o->controlType == CONTROL_TYPE_NONE || i == gAlleycat.followCarId)
				continue;

			dx = (long long)o->hd.where.t[0] - x;
			dz = (long long)o->hd.where.t[2] - z;
			d2 = dx * dx + dz * dz;
			if (d2 < minD2)
				minD2 = d2;
			if (d2 < (long long)ALLEYCAT_DODGE_CAR_RADIUS * ALLEYCAT_DODGE_CAR_RADIUS)
				clear = 0;

			/* Exact world-units/frame = linearVelocity >> 12 (FIXEDH) */
			ovx = FIXEDH(o->st.n.linearVelocity[0]);
			ovz = FIXEDH(o->st.n.linearVelocity[2]);
			if (ovx != 0 || ovz != 0)
			{
				dx = (long long)(o->hd.where.t[0] + ovx * tFrames) - x;
				dz = (long long)(o->hd.where.t[2] + ovz * tFrames) - z;
				d2 = dx * dx + dz * dz;
				if (d2 < minD2)
					minD2 = d2;
				if (d2 < (long long)ALLEYCAT_DODGE_CAR_RADIUS * ALLEYCAT_DODGE_CAR_RADIUS)
					clear = 0;
			}
		}
	}

	if (minCarD2Out) *minCarD2Out = minD2;
	return clear;
}

int AlleycatDodgeBias(CAR_DATA* car, int aheadRel)
{
	/* Fine-grained angles (~11..56 deg) so the car can thread between vehicles
	 * with minimal swerve when a narrow gap is open, or veer firmly when needed. */
	static const int offs[5] = { 128, 256, 384, 512, 640 };
	int k;
	int bestOff = (aheadRel > 0) ? -512 : 512;
	long long bestD2 = -1;

	/* If the trigger car is off-centre and straight ahead is clear of all cars
	 * (e.g. threading a gap between a passed car and a crossing car), hold straight. */
	if ((aheadRel >= 180 || aheadRel <= -180) && AlleycatCorridorClear(car, 0, NULL))
		return 0;

	for (k = 0; k < 5; k++)
	{
		long long rD2 = -1, lD2 = -1;
		int r = AlleycatCorridorClear(car, offs[k], &rD2);
		int l = AlleycatCorridorClear(car, -offs[k], &lD2);

		if (r && !l)
			return offs[k];

		if (l && !r)
			return -offs[k];

		if (r && l)
			return (aheadRel > 0) ? -offs[k] : offs[k];	/* both open: away from the car */

		if (offs[k] <= 512)
		{
			if (rD2 > bestD2) { bestD2 = rD2; bestOff = offs[k]; }
			if (lD2 > bestD2) { bestD2 = lD2; bestOff = -offs[k]; }
		}
	}

	return bestOff;	/* compound squeeze: widest scenery-clear corridor (<= 512) */
}
