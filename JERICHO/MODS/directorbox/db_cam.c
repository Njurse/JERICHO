/*
 * db_cam.c — Director Box camera maths: angles, the module rng, the aim, the
 * ground clamp and the ring placement every following shot shares.
 *
 * The part that is easy to get wrong is the height, because y is INVERTED in
 * this engine's camera/world frame: a SMALLER y is HIGHER. Measured, not
 * guessed: in one frame of a stock Chicago run the car's basePos[1] was 114
 * while the engine's own chase camera sat at y = -305 — a chase camera looks
 * slightly down at the car, so it is ~419 units above it at a LOWER y. The
 * directed shots therefore use `basePos[1] - height` (debugorbit proved this;
 * `-basePos[1] + height` puts the camera under the road). Horizontal placement
 * and the aim are the engine's own:
 *   - camera sits at basePos + (sin(a), cos(a)) * distance, as the chase camera
 *     does (camera.c:646-648);
 *   - camera_angle.vy = -(a + 2048) is the engine's own yaw for a camera at
 *     that offset (camera.c:619, and through ratan2, camera.c:621);
 *   - camera_angle.vx is the pitch in PSX units, positive down (the chase
 *     camera's vx = 25, camera.c:542).
 * The tripod's y is derived from the sampled ground instead: Ant Farm's
 * working form is `-MapHeight(x,z) - height`, which is why the map_height query
 * returns render-space ground for a world-space point.
 *
 * A shot's height is relative to the SUBJECT, not to the ground under the
 * camera. A shallow shot over a bank, an embankment or a raised junction can
 * therefore end up below the local surface even when the subject-relative
 * math is right. EVERY placement is clamped with MapHeight(x,z) afterwards, so
 * the lens is at least DB_GROUND_CLEARANCE above the terrain under it.
 *
 * The offset normally follows the subject's heading (low-passed, see
 * dbSmoothHeading). At the cut, one shot in DB_DECOUPLE_ONE_IN freezes the
 * heading instead: the camera holds a static world angle while the car rotates
 * under it, and only the aim keeps tracking. The log reports that as
 * basis=world.
 */
#include "directorbox.h"

/* PSX angles are 0..4095 per turn; ratan2 is scaled the same way. */
int dbWrapAngle(int a)
{
	a &= (DB_TURN - 1);

	if (a < 0)
		a += DB_TURN;

	return a;
}

/* PSX angle -> whole degrees (for the log; the maths stays in PSX units) */
int dbDegrees(int psx)
{
	return (dbWrapAngle(psx) * 360) / DB_TURN;
}

/* atan2(dx, dz) in PSX units, matching the engine's ratan2 convention */
int dbRatan2(int dx, int dz)
{
	double a = atan2((double)dx, (double)dz);

	return dbWrapAngle((int)lround(a * (double)DB_TURN / (2.0 * DB_PI)));
}

/*
 * A module-local LCG, seeded once per run. Random2() is a pure function of the
 * engine frame counter, so it returns the same value for every call in one
 * frame; a shot sampler that used it would produce correlated picks. The seed
 * is drawn from the wall clock and the state address so two launches do not
 * play the same sequence, and it is kept in the module so a later sample does
 * not depend on the engine's counter.
 */
unsigned int dbRand(DB_STATE* st)
{
	if (!st->rngInit)
	{
		unsigned int seed = (unsigned int)time(NULL) ^ (unsigned int)(size_t)st;

		if (seed == 0)
			seed = 0x9E3779B9u;

		st->rng = seed;
		st->rngInit = 1;
	}

	st->rng = st->rng * 1103515245u + 12345u;

	return (st->rng >> 16) & 0x7fffu;
}

/* shot distances and heights are written for a car; Tanner gets a tighter frame */
int dbSubjectScale(const JER_ARGS_CAMERA* a)
{
	return a->inCar ? 100 : DB_PED_SCALE;
}

/*
 * Close 1/DB_HEADING_DIV of the gap to the subject's facing, once per tick,
 * along the short way round. dbOnCamera snaps smoothDir to the facing at the
 * cut, so a new shot always starts square to the subject.
 */
void dbSmoothHeading(DB_STATE* st, int baseDir)
{
	int diff = ((baseDir - st->smoothDir + DB_TURN / 2) & (DB_TURN - 1)) - DB_TURN / 2;

	st->smoothDir = dbWrapAngle(st->smoothDir + diff / DB_HEADING_DIV);
}

/*
 * The heading a shot's offset is measured from. A following shot uses the
 * smoothed facing, so a chase/side/crane shot keeps its relation to the car
 * without whipping with every wobble. A decoupled shot freezes the heading at
 * the cut instead, so the car can rotate under a static camera angle; the aim
 * still tracks it.
 */
int dbShotHeading(const DB_STATE* st)
{
	return st->decoupled ? st->shotBaseDir : st->smoothDir;
}

/*
 * The camera is placed in world space and then aimed at the subject, so every
 * shot shares one aim path. The aim is what makes the tripod "pan": its
 * position never changes, but its yaw and pitch are recomputed every frame from
 * the moving basePos.
 */
static void dbAimAtSubject(JER_ARGS_CAMERA* a, int camX, int camY, int camZ)
{
	DB_ANG* ang = (DB_ANG*)a->cameraAngle;
	int* base = (int*)a->basePos;
	int dx = camX - base[0];
	int dz = camZ - base[2];
	int above = base[1] - camY;	/* positive when the camera is above the subject */
	double horiz = sqrt((double)dx * (double)dx + (double)dz * (double)dz);
	int pitchDeg;

	if (horiz < 1.0)
		horiz = 1.0;

	pitchDeg = (int)lround(atan2((double)above, horiz) * 180.0 / DB_PI);

	ang->vx = (short)DB_DEG2PSX(pitchDeg);	/* positive = looking down */
	ang->vy = (short)dbWrapAngle(-(dbRatan2(dx, dz) + 2048));
	ang->vz = 0;
}

int dbGroundAt(const DB_STATE* st, int x, int z)
{
	const JER_HOST_CAR_API* car = (st->api != NULL) ? st->api->car : NULL;
	JER_VEC query;

	if (car == NULL || car->map_height == NULL)
		return 0;

	query.x = x;
	query.y = 0;
	query.z = z;
	query.pad = 0;

	return car->map_height(&query);
}

/*
 * Keep the lens above the terrain.
 *
 * The shot tables place the camera relative to the SUBJECT, which says nothing
 * about the ground a thousand units away. The engine's ground plane is
 * MapHeight(x,z) and its render y is -MapHeight; y is inverted, so raising the
 * camera means making y SMALLER. Returns how far the camera was raised (0 when
 * it was already clear).
 */
static int dbClampAboveGround(DB_STATE* st, DB_VEC* cam)
{
	int ground = dbGroundAt(st, cam->vx, cam->vz);
	int ceilY;

	if (ground == 0)
		return 0;

	ceilY = -ground - DB_GROUND_CLEARANCE;

	if (cam->vy > ceilY)
	{
		int lift = cam->vy - ceilY;

		cam->vy = ceilY;
		return lift;
	}

	return 0;
}

/*
 * Ground-clamp first, then aim: the clamp moves the camera vertically, so the
 * pitch has to be computed from the final position.
 */
void dbFinishPlacement(DB_STATE* st, JER_ARGS_CAMERA* a, DB_VEC* cam)
{
	st->clampLift = dbClampAboveGround(st, cam);
	dbAimAtSubject(a, cam->vx, cam->vy, cam->vz);
}

/*
 * Place the camera on a ring around the subject, then aim back at it. The
 * azimuth is degrees from the subject's heading (dbShotHeading): 0 is directly
 * behind it, 180 directly ahead, +90/-90 the flanks — the chase camera's own
 * offset at 0. Distance and height are world units for a car and are scaled
 * for a pedestrian here, so a shot file states them once.
 */
void dbPlaceDirected(DB_STATE* st, JER_ARGS_CAMERA* a, int azimuth, int distance, int height)
{
	DB_VEC* cam = (DB_VEC*)a->cameraPosition;
	int* base = (int*)a->basePos;
	int scale = dbSubjectScale(a);
	int dist = distance * scale / 100;
	int high = height * scale / 100;
	int yaw = dbWrapAngle(dbShotHeading(st) + DB_DEG2PSX(azimuth));
	double yawRad = DB_PSX2RAD(yaw);

	cam->vx = base[0] + (int)lround((double)dist * sin(yawRad));
	cam->vy = base[1] - high;	/* Y is INVERTED here: a smaller y is HIGHER */
	cam->vz = base[2] + (int)lround((double)dist * cos(yawRad));

	dbFinishPlacement(st, a, cam);
}
