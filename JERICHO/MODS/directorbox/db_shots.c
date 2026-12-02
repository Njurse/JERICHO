/*
 * db_shots.c — the shot table. The index is the shot id (DB_SHOT_* in
 * directorbox.h). To add a shot: write shot_<name>.c with a DB_SHOTDEF, add an
 * id before DB_SHOT_TRIPOD, declare it in directorbox.h and list it here.
 */
#include "directorbox.h"

const DB_SHOTDEF* const gDbShots[DB_SHOT_COUNT] =
{
	&gDbShotChase,
	&gDbShotFront,
	&gDbShotSide,
	&gDbShotLow,
	&gDbShotHighWide,
	&gDbShotTail,
	&gDbShotOrbit,
	&gDbShotCrane,
	&gDbShotTripod,
};
