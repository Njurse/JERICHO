/*
 * directorbox.c — JERICHO Director Box: entry, camera hook and cut loop.
 * (File map: directorbox.h. One shot per shot_*.c; the camera maths and the
 * y-is-inverted notes are in db_cam.c.)
 *
 * A camera-only addon, switched on from one row in the in-game pause menu
 * (Pause -> JERICHO Addons -> DIRECTOR BOX). While it is on, the camera cuts
 * between framed static shots of whatever the engine's chase camera is
 * chasing — the player's car, or Tanner on foot — two moving shots (a slow
 * orbit and a rising crane), and now and then a random roadside tripod that
 * stays put while its aim pans with the subject.
 *
 * Design notes (the reasons, not just the what):
 *
 *  - The takeover goes through JER_EVENT_CAMERA and sets override = 1
 *    (src_rebuild/Game/C/camera.c:195-216). The engine then rebuilds the view
 *    matrices from our camera_angle, and the camera_position we write is the
 *    one the renderer, the frustum culling and the region streaming use.
 *    That hook only fires while events.cameraEvent == NULL, so a scripted
 *    cutscene camera still wins and the director camera resumes afterwards.
 *
 *  - It registers at priority 1000 (lower runs first, jer_system.c:343), so it
 *    is the LAST writer of camera_position/camera_angle and wins over any other
 *    module that nudges the chase camera.
 *
 *  - It is SDK-ONLY (jericho.h and friends; no game headers, no engine
 *    symbols). A module DLL that imports engine symbols is bound to the exe
 *    name baked into its import library (JERICHO.exe in the SDK copy,
 *    JERICHO_dev.exe in the dev tree), so it would fail to load under any
 *    other build; calling nothing but the context's function pointers and the
 *    host API table keeps this addon loadable everywhere. The cost is that the
 *    two engine structs it writes through are mirrored below instead of
 *    included.
 *
 *  - The host API's car table already exposes map_height() and cell_empty(),
 *    which is what makes a real roadside tripod possible without compiling
 *    into the game: the sampled vantage can be grounded and kept out of
 *    scenery. No FOV/zoom is available through the SDK, so framing is done with
 *    distance and height only.
 *
 *
 *  - Watchability. These made the first cut hard to watch, all fixed here or
 *    in the shot files:
 *      * a following shot read the subject's raw facing every tick, so a spin or
 *        a collision whipped the camera round (db_cam.c dbSmoothHeading);
 *      * the moving shots spread their move over shot_ms, so at the 5 s the
 *        shipped ini carries the orbit swept 36 degrees a second
 *        (DB_SHOTDEF.minMs, db_bag.c dbShotTicks);
 *      * the tripod never moves and has no zoom, so a passing car shrank to a
 *        dot for the rest of a 15 s shot (shot_tripod.c done(), cut early,
 *        never before DB_MIN_HOLD_TICKS);
 *      * a reshuffle could open a pass with the shot that had just played, and
 *        a failed tripod fell back to CHASE even when CHASE was on screen or
 *        came next (db_bag.c dbShuffleBag, dbPickFallback below).
 */
#include "directorbox.h"

DB_STATE gDirectorBox;

/* --------------------------------------------------------------------------
 * Diagnostics: a run has to be checkable from the log alone.
 * ------------------------------------------------------------------------ */
static void dbLogShot(DB_STATE* st, JER_ARGS_CAMERA* a, int shot)
{
	DB_VEC* cam = (DB_VEC*)a->cameraPosition;
	DB_ANG* ang = (DB_ANG*)a->cameraAngle;
	int* base = (int*)a->basePos;
	int dx = cam->vx - base[0];
	int dz = cam->vz - base[2];
	int horiz = (int)lround(sqrt((double)dx * (double)dx + (double)dz * (double)dz));
	int above = base[1] - cam->vy;
	int ground = dbGroundAt(st, cam->vx, cam->vz);
	const char* basis = st->decoupled ? "world" : "car";
	int dir = dbDegrees(a->baseDir);

	if (shot == DB_SHOT_TRIPOD)
	{
		DB_LOG(st, "[directorbox] shot %d/%d TRIPOD vantage=(%d,%d) ground=%d height=%d dist=%d attempts=%d gnd=%d clamp=%d basis=world dir=%d%s\n",
			st->bagPos + 1, st->bagCount, st->tripodX, st->tripodZ, st->tripodGround,
			st->tripodHeight, st->tripodDistance, st->tripodAttempts,
			ground, st->clampLift, dir, a->inCar ? "" : " (on foot)");
	}
	else
	{
		DB_LOG(st, "[directorbox] shot %d/%d %s pct=%d: cam=(%d,%d,%d) target=(%d,%d,%d) "
			"look=(%d,%d) ang=(%d,%d,%d) gnd=%d clamp=%d basis=%s dir=%d%s\n",
			st->bagPos + 1, st->bagCount, dbShotName(shot),
			(int)lround(dbProgress(st) * 100.0),
			cam->vx, cam->vy, cam->vz, base[0], base[1], base[2], horiz, above,
			(int)ang->vx, (int)ang->vy, (int)ang->vz,
			ground, st->clampLift, basis, dir,
			a->inCar ? "" : " (on foot)");
	}
}

static void dbLogDiag(DB_STATE* st, JER_ARGS_CAMERA* a, int shot)
{
	DB_VEC* cam = (DB_VEC*)a->cameraPosition;
	DB_ANG* ang = (DB_ANG*)a->cameraAngle;
	int* base = (int*)a->basePos;
	int dx = cam->vx - base[0];
	int dz = cam->vz - base[2];
	int horiz = (int)lround(sqrt((double)dx * (double)dx + (double)dz * (double)dz));
	int above = base[1] - cam->vy;
	int ground = dbGroundAt(st, cam->vx, cam->vz);
	const char* basis = (gDbShots[shot]->world || st->decoupled) ? "world" : "car";
	int dir = dbDegrees(a->baseDir);

	DB_LOG(st, "[directorbox] t=%d %s pct=%d cam=(%d,%d,%d) target=(%d,%d,%d) "
		"look=(%d,%d) ang=(%d,%d,%d) gnd=%d clamp=%d basis=%s dir=%d\n",
		st->ticks, dbShotName(shot), (int)lround(dbProgress(st) * 100.0),
		cam->vx, cam->vy, cam->vz, base[0], base[1], base[2], horiz, above,
		(int)ang->vx, (int)ang->vy, (int)ang->vz, ground, st->clampLift, basis, dir);
}

/* --------------------------------------------------------------------------
 * Hooks.
 * ------------------------------------------------------------------------ */

/*
 * JER_EVENT_GAME_START — a level is starting (fresh launch, restart or the next
 * mission). Rebuild the bag so the first cut of the new level is a fresh pass.
 */
static int dbOnGameStart(void* ud, void* args)
{
	DB_STATE* st = (DB_STATE*)ud;

	(void)args;

	if (st == NULL)
		return JER_RESULT_CONTINUE;

	dbReadConfig(st);

	st->active = 0;
	st->cfgCountdown = DB_CFG_EVERY;
	st->logCountdown = 0;
	dbShuffleBag(st);

	DB_LOG(st, "[directorbox] level start: %s\n",
		st->cfg.enabled ? "armed for the next camera frame" : "idle");

	return JER_RESULT_CONTINUE;
}

/* a slot's shot could not run (no tripod vantage): show a static framing that is
 * neither the one just on screen nor the one the bag shows next */
static int dbPickFallback(const DB_STATE* st)
{
	int next = (st->bagPos + 1 < st->bagCount) ? st->bag[st->bagPos + 1] : -1;
	int shot;

	for (shot = DB_SHOT_CHASE; shot <= DB_SHOT_SIDE; shot++)
	{
		if (shot != st->curShot && shot != next)
			return shot;
	}

	return DB_SHOT_CHASE;
}

/*
 * JER_EVENT_CAMERA — fired at the end of InitCamera with the engine's own
 * placement for this frame. This is where the director camera replaces it.
 */
static int dbOnCamera(void* ud, void* args)
{
	DB_STATE* st = (DB_STATE*)ud;
	JER_ARGS_CAMERA* a = (JER_ARGS_CAMERA*)args;
	const DB_SHOTDEF* def;
	int shot;
	int cut = 0;

	if (st == NULL || a == NULL)
		return JER_RESULT_CONTINUE;

	/* re-read the config surface: the pause-menu row writes through it, and
	 * turning `enabled` off hands the camera straight back to the engine.
	 * (The host caches a hand-edited ini for the run.) */
	if (--st->cfgCountdown <= 0)
	{
		st->cfgCountdown = DB_CFG_EVERY;
		dbReadConfig(st);
	}

	if (!st->cfg.enabled)
	{
		if (st->active)
		{
			st->active = 0;
			DB_LOG(st, "[directorbox] idle: stock camera restored\n");
		}

		return JER_RESULT_CONTINUE;
	}

	if (a->cameraPosition == NULL || a->cameraAngle == NULL || a->basePos == NULL)
		return JER_RESULT_CONTINUE;

	if (!st->active)
	{
		dbShuffleBag(st);
		st->active = 1;
		st->logCountdown = 0;

		DB_LOG(st, "[directorbox] armed: %d-shot bag (%s), shot %d ms\n",
			st->bagCount, st->cfg.tripod ? "6 static + 2 moving + tripod" : "6 static + 2 moving",
			st->cfg.shotMs);
	}

	/* the tripod slot may have been enabled or disabled: rebuild the bag */
	if (st->bagCount != dbBagCount(st))
		dbShuffleBag(st);

	/* cut when the shot's time is up, or earlier when the shot says its
	 * framing is spent (never inside the minimum hold) */
	def = (st->curShot >= 0) ? gDbShots[st->curShot] : NULL;

	if (st->ticks >= dbShotTicks(st)
		|| (def != NULL && def->done != NULL && st->ticks >= DB_MIN_HOLD_TICKS && def->done(st, a)))
	{
		if (st->ticks < dbShotTicks(st))
			DB_LOG(st, "[directorbox] %s: framing spent (subject out of frame or view blocked) - cutting early at t=%d\n",
				def->name, st->ticks);

		st->bagPos++;

		if (st->bagPos >= st->bagCount)
		{
			dbShuffleBag(st);
			DB_LOG(st, "[directorbox] new pass: %d shots reshuffled\n", st->bagCount);
		}
		else
		{
			st->ticks = 0;
		}

		cut = 1;
		st->logCountdown = 0;
	}

	if (st->ticks == 0)
	{
		/* a new shot: pick it, freeze or follow the heading, and let it set up */
		shot = (st->bagPos >= 0 && st->bagPos < st->bagCount) ? st->bag[st->bagPos] : DB_SHOT_CHASE;

		if (shot == DB_SHOT_TRIPOD && !st->cfg.tripod)
			shot = DB_SHOT_CHASE;	/* tripod was switched off between cuts */

		st->shotBaseDir = a->baseDir;
		st->smoothDir = a->baseDir;
		st->decoupled = (dbRand(st) % DB_DECOUPLE_ONE_IN) == 0;

		if (gDbShots[shot]->begin != NULL && !gDbShots[shot]->begin(st, a))
			shot = dbPickFallback(st);

		st->curShot = shot;
	}
	else
	{
		dbSmoothHeading(st, a->baseDir);
		shot = st->curShot;
	}

	st->clampLift = 0;
	gDbShots[shot]->place(st, a);

	/* full control: the engine rebuilds the view matrices from camera_angle */
	a->override = 1;

	if (cut || st->ticks == 0)
		dbLogShot(st, a, shot);

	if (++st->logCountdown >= DB_CFG_EVERY)
	{
		st->logCountdown = 0;
		dbLogDiag(st, a, shot);
	}

	st->ticks++;

	return JER_RESULT_CONTINUE;
}

/*
 * JER_EVENT_SHUTDOWN — the game is going away; nothing to hand back (the camera
 * is re-placed by the engine every frame), but say so in the log.
 */
static int dbOnShutdown(void* ud, void* args)
{
	DB_STATE* st = (DB_STATE*)ud;

	(void)args;

	if (st != NULL)
	{
		st->active = 0;
		DB_LOG(st, "[directorbox] shutdown (no camera state to restore)\n");
	}

	return JER_RESULT_CONTINUE;
}

/* --------------------------------------------------------------------------
 * Entry.
 * ------------------------------------------------------------------------ */
JER_MODULE_ENTRY(jer_module_directorbox_entry)(JERICHO_CONTEXT* ctx)
{
	DB_STATE* st = &gDirectorBox;

	memset(st, 0, sizeof(*st));
	st->ctx = ctx;
	st->api = jerHostApiGet();
	st->cfgCountdown = DB_CFG_EVERY;
	st->logCountdown = 0;
	st->curShot = -1;

	dbReadConfig(st);
	dbSaveConfig(st);
	dbShuffleBag(st);

	ctx->jer_register_module(ctx,
		DB_ID,
		"Director Box",
		"0.1.0",
		"Jaret Ludvik",
		"A cinematic director camera toggled from the pause menu: cuts between "
		"static chase/front/side/low/high/tail framings, two moving shots, and a "
		"randomly placed roadside tripod, with some angles decoupled from the car "
		"so it rotates under a static view.",
		"",
		JERICHO_SDK_VERSION);

	/* priority 1000: lower runs first, so the director camera is the last word
	 * on the camera this frame and no other module's chase-cam nudge survives
	 * it */
	ctx->jer_register_hook(ctx, JER_EVENT_GAME_START, dbOnGameStart, st, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_CAMERA, dbOnCamera, st, 1000);
	ctx->jer_register_hook(ctx, JER_EVENT_SHUTDOWN, dbOnShutdown, st, 0);

	if (st->api != NULL && st->api->ui != NULL && st->api->ui->pause_menu_register != NULL)
	{
		st->api->ui->pause_menu_register(&kDirectorBoxMenu);
		DB_LOG(st, "[directorbox] pause menu registered: DIRECTOR BOX -> directorbox.main\n");
	}
	else
	{
		DB_LOG(st, "[directorbox] warning: host UI API unavailable - pause menu not registered\n");
	}

	dbLogOptions(st, "boot");

	if (!st->cfg.enabled)
		DB_LOG(st, "[directorbox] idle: enable the addon in Options -> JERICHO, then flip "
			"Director camera in the pause menu\n");

	DB_LOG(st, "[directorbox] registered (SDK v%d)\n", ctx->sdkVersion);
}
