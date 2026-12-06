/*
 * shot_chase.c — Director Box shot: CHASE (behind and slightly above).
 * Azimuth 0 deg from the subject's heading (0 = behind, 180 = ahead),
 * 1150 units out, 400 up (scaled down for a pedestrian).
 *
 * The camera sits 1150 units back, so traffic sliding between it and the
 * subject put a car through the lens (seen in the 2 Dec test). place() checks
 * the camera-to-subject line against every active car; when something sits on
 * it for DB_CHASE_BLOCK_TICKS in a row, done() asks the director to cut. The
 * minimum hold still applies. Positions are JER_CAR_STATE.position, which is
 * the engine's fposition (world units << 4, handling.c:80).
 */
#include "directorbox.h"

#define DB_CHASE_CLEAR		260	/* how close a car may be to the line, world units (car ~ 220 half-length) */
#define DB_CHASE_SUBJECT_R	150	/* a car this near basePos is the subject itself */
#define DB_CHASE_BLOCK_TICKS	10	/* a third of a second, so a car passing through the line is not a cut */
#define DB_CHASE_MAX_SLOTS	32

static int sBlockedTicks;

/* 1 when a car other than the subject is on the segment camera -> subject */
static int lineHasCar(const DB_STATE* st, const JER_ARGS_CAMERA* a, int scale)
{
	const JER_HOST_CAR_API* car = (st->api != NULL) ? st->api->car : NULL;
	const DB_VEC* cam = (const DB_VEC*)a->cameraPosition;
	const int* base = (const int*)a->basePos;
	double cx = cam->vx, cz = cam->vz;
	double sx = base[0] - cx, sz = base[2] - cz;
	double len2 = sx * sx + sz * sz;
	double clear = (double)DB_CHASE_CLEAR * scale / 100.0;
	double selfR = (double)DB_CHASE_SUBJECT_R * scale / 100.0;
	int slots[DB_CHASE_MAX_SLOTS];
	int n, i;

	if (car == NULL || car->active_slots == NULL || car->at == NULL || car->get_state == NULL || len2 < 1.0)
		return 0;

	n = car->active_slots(slots, DB_CHASE_MAX_SLOTS);

	for (i = 0; i < n; i++)
	{
		JER_CAR_STATE cs;
		double px, pz, t, dx, dz, ex, ez;

		if (!car->get_state(car->at(slots[i]), &cs))
			continue;

		px = (double)(cs.position.x >> 4);
		pz = (double)(cs.position.z >> 4);

		ex = px - base[0];
		ez = pz - base[2];

		if (ex * ex + ez * ez < selfR * selfR)
			continue;	/* the subject */

		t = ((px - cx) * sx + (pz - cz) * sz) / len2;
		t = (t < 0.0) ? 0.0 : (t > 1.0 ? 1.0 : t);

		dx = px - (cx + t * sx);
		dz = pz - (cz + t * sz);

		if (dx * dx + dz * dz < clear * clear)
			return 1;
	}

	return 0;
}

static int begin(DB_STATE* st, JER_ARGS_CAMERA* a)
{
	(void)st;
	(void)a;
	sBlockedTicks = 0;
	return 1;
}

static void place(DB_STATE* st, JER_ARGS_CAMERA* a)
{
	dbPlaceDirected(st, a, 0, 1150, 400);

	if (lineHasCar(st, a, dbSubjectScale(a)))
		sBlockedTicks++;
	else
		sBlockedTicks = 0;
}

static int done(DB_STATE* st, const JER_ARGS_CAMERA* a)
{
	(void)st;
	(void)a;
	return sBlockedTicks >= DB_CHASE_BLOCK_TICKS;
}

const DB_SHOTDEF gDbShotChase = { "CHASE", begin, place, done, 0 };