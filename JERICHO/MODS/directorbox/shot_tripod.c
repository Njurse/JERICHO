/*
 * shot_tripod.c — Director Box shot: TRIPOD, the random roadside camera.
 *
 * Sampled from the subject's current heading into the front/side arc, so the
 * shot usually sees them approaching or passing. Each candidate is grounded
 * with map_height() and tested with cell_empty(); a point inside a wall or
 * over an unloaded region is rejected. The first DB_TRIPOD_TRIES tries are
 * restricted to the subject's own map region (the area the engine is already
 * streaming), then DB_TRIPOD_TRIES_ANY more are allowed anywhere that has
 * ground.
 *
 * The camera never moves, only its aim pans, and the SDK has no zoom. A car
 * that drives away therefore shrinks to a dot and stays one until the shot's
 * timer runs out, so done() asks the director to cut once the subject is past
 * DB_TRIPOD_LEAVE_DIST.
 */
#include "directorbox.h"

#define DB_TRIPOD_TRIES		24	/* same-region candidates first */
#define DB_TRIPOD_TRIES_ANY	16	/* then candidates anywhere loaded */
#define DB_TRIPOD_MIN_DIST	1200
#define DB_TRIPOD_MAX_DIST	2200
#define DB_TRIPOD_MIN_HEIGHT	550
#define DB_TRIPOD_MAX_HEIGHT	700
#define DB_TRIPOD_CLEAR_RADIUS	80	/* keep the lens out of scenery */
#define DB_TRIPOD_AZ_MIN	120	/* ahead/side arc, degrees from the subject */
#define DB_TRIPOD_AZ_MAX	240

/* horizontal distance at which the subject is too small to be worth holding.
 * An estimate (the farthest sampled vantage is 2200), not measured in play. */
#define DB_TRIPOD_LEAVE_DIST	3200

static int tryCandidate(DB_STATE* st, JER_ARGS_CAMERA* a, int requireRegion,
	int* outX, int* outY, int* outZ, int* outGround, int* outDist, int* outHeight)
{
	const JER_HOST_CAR_API* car = (st->api != NULL) ? st->api->car : NULL;
	const JER_HOST_WORLD_API* world = (st->api != NULL) ? st->api->world : NULL;
	int* base = (int*)a->basePos;
	int baseRegion = -1;
	int scale = dbSubjectScale(a);
	int azDeg, dist, height, yaw;
	int x, z, ground, camY;
	double yawRad;
	JER_VEC query;
	JER_VEC clear;

	if (car == NULL || car->map_height == NULL || car->cell_empty == NULL)
		return 0;

	if (world != NULL && world->region_of != NULL)
		baseRegion = world->region_of(base[0], base[2]);

	azDeg = DB_TRIPOD_AZ_MIN + (int)(dbRand(st) % (unsigned int)(DB_TRIPOD_AZ_MAX - DB_TRIPOD_AZ_MIN + 1));
	dist = (DB_TRIPOD_MIN_DIST + (int)(dbRand(st) % (unsigned int)(DB_TRIPOD_MAX_DIST - DB_TRIPOD_MIN_DIST + 1))) * scale / 100;
	height = (DB_TRIPOD_MIN_HEIGHT + (int)(dbRand(st) % (unsigned int)(DB_TRIPOD_MAX_HEIGHT - DB_TRIPOD_MIN_HEIGHT + 1))) * scale / 100;

	yaw = dbWrapAngle(a->baseDir + DB_DEG2PSX(azDeg));
	yawRad = DB_PSX2RAD(yaw);

	x = base[0] + (int)lround((double)dist * sin(yawRad));
	z = base[2] + (int)lround((double)dist * cos(yawRad));

	/* MapHeight only needs x/z; a 0 answer means no loaded ground plane */
	query.x = x;
	query.y = 0;
	query.z = z;
	query.pad = 0;

	ground = car->map_height(&query);

	if (ground == 0)
		return 0;

	if (requireRegion && baseRegion >= 0 && world != NULL && world->region_of != NULL)
	{
		if (world->region_of(x, z) != baseRegion)
			return 0;
	}

	camY = -ground - height;

	/* CellEmpty wants the engine's positive-down world y */
	clear.x = x;
	clear.y = -camY;
	clear.z = z;
	clear.pad = 0;

	if (!car->cell_empty(&clear, DB_TRIPOD_CLEAR_RADIUS))
		return 0;

	*outX = x;
	*outY = camY;
	*outZ = z;
	*outGround = ground;
	*outDist = dist;
	*outHeight = height;

	return 1;
}

/* once, at the cut: find a vantage and keep it for the whole shot */
static int begin(DB_STATE* st, JER_ARGS_CAMERA* a)
{
	int attempt;
	int x = 0, y = 0, z = 0, ground = 0, dist = 0, height = 0;

	for (attempt = 0; attempt < DB_TRIPOD_TRIES + DB_TRIPOD_TRIES_ANY; attempt++)
	{
		int sameRegion = attempt < DB_TRIPOD_TRIES;

		if (tryCandidate(st, a, sameRegion, &x, &y, &z, &ground, &dist, &height))
		{
			st->tripodX = x;
			st->tripodY = y;
			st->tripodZ = z;
			st->tripodGround = ground;
			st->tripodDistance = dist;
			st->tripodHeight = height;
			st->tripodAttempts = attempt + 1;
			return 1;
		}
	}

	st->tripodAttempts = DB_TRIPOD_TRIES + DB_TRIPOD_TRIES_ANY;

	DB_LOG(st, "[directorbox] tripod: no clear vantage after %d attempts - using a fallback shot\n",
		st->tripodAttempts);

	return 0;
}

static void place(DB_STATE* st, JER_ARGS_CAMERA* a)
{
	DB_VEC* cam = (DB_VEC*)a->cameraPosition;

	cam->vx = st->tripodX;
	cam->vy = st->tripodY;
	cam->vz = st->tripodZ;

	dbFinishPlacement(st, a, cam);
}

static int done(DB_STATE* st, const JER_ARGS_CAMERA* a)
{
	const int* base = (const int*)a->basePos;
	double dx = (double)(st->tripodX - base[0]);
	double dz = (double)(st->tripodZ - base[2]);
	double leave = (double)DB_TRIPOD_LEAVE_DIST * (double)dbSubjectScale(a) / 100.0;

	return (dx * dx + dz * dz) > leave * leave;
}

const DB_SHOTDEF gDbShotTripod = { "TRIPOD", begin, place, done, 1 };
