/*
 * alleycat_feel.c -- the short-range senses: the traffic probe and the feelers.
 *
 * The A* plan is made on a coarse grid that is up to a re-plan old; these look
 * at the REAL scenery and traffic just ahead and turn it into a steering bias and
 * a "nose blocked" flag. See alleycat_drive_priv.h.
 */

#include "alleycat_drive_priv.h"
#include "cosmetic.h"	/* car_cosmetics[].colBox: the car's own width */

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
	int i;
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

/* The car box's height above the local ground (bcollide.c:681 compares oBox.location.vy; collision boxes sit at
 * negative y, so the matching probe y is ground + this). */
void AlleycatProbeLiftUpdate(CAR_DATA* car)
{
	VECTOR g;

	if (!gAlleycat.probeBody || car == NULL)
	{
		gAlleycatProbeLift = 0;
		return;
	}

	g.vx = car->hd.where.t[0];
	g.vz = car->hd.where.t[2];
	g.vy = 0;
	g.vy = MapHeight(&g);
	gAlleycatProbeLift = car->hd.oBox.location.vy - g.vy;
}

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

	v.vy = MapHeight(&v) + gAlleycatProbeLift;	/* the ground THERE, lifted to body height */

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

static int sFeelHold[7];	/* [0..3] the four side feelers, [4] the nose, [5..6] the car-width probes */

static int AlleycatFeelBlocked(int which, int clear)
{
	if (!clear)
	{
		sFeelHold[which] = ALLEYCAT_FEEL_HOLD;
		gAlleycat.feelMask |= 1 << which;
		return 1;
	}

	if (sFeelHold[which] > 0)
	{
		sFeelHold[which]--;
		gAlleycat.feelMask |= 1 << which;
		return 1;
	}

	return 0;
}

/* A probe straight ahead, `lat` to the side (+ = right of the nose): the angled feelers fan out from
 * the nose, but the car is not a point - its flank is as wide as its collision box, and a post that sits
 * just inside the car's width is invisible to a ray that leaves the nose at an angle. */
int AlleycatFeelClearAbeam(CAR_DATA* car, int fwd, int lat, int radius)
{
	int dir = car->hd.direction & 0xfff;
	int sn = RSIN(dir), cs = RCOS(dir);
	VECTOR v;

	v.vx = car->hd.where.t[0] + (int)(((long long)fwd * sn + (long long)lat * cs) / 4096);
	v.vz = car->hd.where.t[2] + (int)(((long long)fwd * cs - (long long)lat * sn) / 4096);

	if (v.vx + units_across_halved < 0 || v.vx - units_across_halved >= 0 ||
	    v.vz + units_down_halved < 0 || v.vz - units_down_halved >= 0)
		return 0;

	v.vy = MapHeight(&v) + gAlleycatProbeLift;

	if (!CellEmpty(&v, radius))
		return 0;

	return !AlleycatMapCellHasSmashable(&v, radius);
}

/* Is the road behind the car clear? Three probes at the tail (centre and both flanks): the reverse burst has no
 * eyes, and 127 of the 209 world contacts in the seed-1 suite were the TAIL meeting something while backing up. */
int AlleycatRearClear(CAR_DATA* car)
{
	int half = car_cosmetics[car->ap.model].colBox.vx;
	int back = car_cosmetics[car->ap.model].colBox.vz + 220;	/* half the car's length, plus room */

	return AlleycatFeelClearAbeam(car, -back, 0, 150) &&
	       AlleycatFeelClearAbeam(car, -back, half, 150) &&
	       AlleycatFeelClearAbeam(car, -back, -half, 150);
}

/* the feelers reach further the faster the car goes: 100% at a standstill, 180% at speed 120+. A fixed 900
 * is 0.4 s of road at 60 and a quarter second at 120 - not enough room to turn, so the bias came when the
 * wall was already there. */
static int AlleycatFeelReach(int base, int spd)
{
	if (!gAlleycat.feelAdv)
		return base;

	if (spd > 120)
		spd = 120;

	return base * (100 + spd * 2 / 3) / 100;
}

int AlleycatFeelers(CAR_DATA* car, int* frontBlocked)
{
	AlleycatProbeLiftUpdate(car);

	int bias = 0;
	int spd = car->hd.speed < 0 ? -car->hd.speed : car->hd.speed;

	*frontBlocked = 0;
	gAlleycat.feelMask = 0;

	/* left feelers push right (negative), right feelers push left (positive) */
	if (AlleycatFeelBlocked(0, AlleycatFeelClear(car, 512, AlleycatFeelReach(900, spd), ALLEYCAT_FEEL_RADIUS_SIDE)))	bias -= 300;
	if (AlleycatFeelBlocked(1, AlleycatFeelClear(car, 256, AlleycatFeelReach(1200, spd), ALLEYCAT_FEEL_RADIUS_SIDE)))	bias -= 150;
	if (AlleycatFeelBlocked(2, AlleycatFeelClear(car, -256, AlleycatFeelReach(1200, spd), ALLEYCAT_FEEL_RADIUS_SIDE)))	bias += 150;
	if (AlleycatFeelBlocked(3, AlleycatFeelClear(car, -512, AlleycatFeelReach(900, spd), ALLEYCAT_FEEL_RADIUS_SIDE)))	bias += 300;

	if (AlleycatFeelBlocked(4, AlleycatFeelClear(car, 0, AlleycatFeelReach(800, spd), ALLEYCAT_FEEL_RADIUS_NOSE)))	*frontBlocked = 1;

	if (gAlleycat.feelAdv)
	{
		int half = car_cosmetics[car->ap.model].colBox.vx;	/* half the car's width */
		int lat = half + 120;
		int fwd = AlleycatFeelReach(700, spd);

		/* + is to the right of the nose (the same sense as a positive `off` above and a positive heading
		 * error): a blocked probe on the right flank pushes the aim left (negative), and the reverse */
		if (AlleycatFeelBlocked(5, AlleycatFeelClearAbeam(car, fwd, lat, 150)))	bias -= 200;
		if (AlleycatFeelBlocked(6, AlleycatFeelClearAbeam(car, fwd, -lat, 150)))	bias += 200;
	}

	return bias;
}

/* SLEW LIMIT on the aim nudge. The hold above ramps a single feeler, but several
 * can still flip in one frame (a gap between two probes opens and closes) and the
 * traffic bias then adds another 220 on top, so the TOTAL is moved toward its new
 * value by at most ALLEYCAT_BIAS_SLEW a frame rather than assigned. A step into the
 * aim is a step into the heading loop, and that is what the wheel saws on. */
#define ALLEYCAT_BIAS_SLEW	120	/* aim units per frame */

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

	for (i = 0; i < 7; i++)
		sFeelHold[i] = 0;

	sBiasApplied = 0;
}
