/*
 * db_bag.c — Director Box shot selection and timing.
 *
 * A bag — rather than a random pick per cut — guarantees that every pass shows
 * all six static framings, both moving shots, and the tripod once, in a
 * different order each time. The tripod's vantage is re-sampled whenever its
 * slot comes up.
 */
#include "directorbox.h"

int dbBagCount(const DB_STATE* st)
{
	return DB_BAG_BASE + (st->cfg.tripod ? 1 : 0);
}

void dbShuffleBag(DB_STATE* st)
{
	int i;
	int n = dbBagCount(st);

	for (i = 0; i < n; i++)
		st->bag[i] = i;

	for (i = n - 1; i > 0; i--)
	{
		int j = (int)(dbRand(st) % (unsigned int)(i + 1));
		int t = st->bag[i];

		st->bag[i] = st->bag[j];
		st->bag[j] = t;
	}

	/* never open a pass with the shot that is already on screen: a reshuffle
	 * lands on the last shot of the previous pass 1 time in n, and a cut to the
	 * same framing reads as a glitch rather than a cut */
	if (n > 1 && st->bag[0] == st->curShot)
	{
		int t = st->bag[0];

		st->bag[0] = st->bag[1];
		st->bag[1] = t;
	}

	st->bagCount = n;
	st->bagPos = 0;
	st->ticks = 0;
	st->bagCycle++;
}

int dbShotTicks(const DB_STATE* st)
{
	int ms = st->cfg.shotMs;
	int t;

	if (st->curShot >= 0 && st->curShot < DB_SHOT_COUNT && ms < gDbShots[st->curShot]->minMs)
		ms = gDbShots[st->curShot]->minMs;

	t = (ms * DB_FPS) / 1000;

	return (t < 1) ? 1 : t;
}

/*
 * How far into the current shot we are, 0..1. The ticks are the same 30 Hz
 * clock the cut timer uses, so a moving shot is deterministic and cannot
 * drift over a long pass.
 */
double dbProgress(const DB_STATE* st)
{
	int total = dbShotTicks(st);
	double p = (total > 0) ? (double)st->ticks / (double)total : 0.0;

	if (p < 0.0)
		p = 0.0;

	if (p > 1.0)
		p = 1.0;

	return p;
}

const char* dbShotName(int shot)
{
	if (shot >= 0 && shot < DB_SHOT_COUNT)
		return gDbShots[shot]->name;

	return "?";
}
