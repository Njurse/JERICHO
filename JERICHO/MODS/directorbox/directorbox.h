/*
 * directorbox.h — Director Box internals, shared by the module's files.
 *
 *   directorbox.c   entry, the camera hook, the cut loop, diagnostics
 *   db_cfg.c        config read/save
 *   db_bag.c        shot selection (the shuffled bag) and shot timing
 *   db_cam.c        math, rng, aim, ground clamp, placement helpers
 *   db_menu.c       the pause-menu row
 *   db_shots.c      the shot table (index = shot id)
 *   shot_*.c        ONE file per shot: a DB_SHOTDEF and its placement
 *
 * The design notes (why the maths looks the way it does) are in directorbox.c
 * and db_cam.c.
 *
 * The addon builds through JERICHO/sdk (build.py sdk), which compiles every
 * top-level .c in this folder, and through premake5_mods.lua, which globs
 * "**.c". Keep the files flat so both see them.
 */
#ifndef DIRECTORBOX_H
#define DIRECTORBOX_H

#include "jericho.h"
#include "jer_events.h"
#include "jer_host_api.h"
#include "jer_math.h"
#include "jer_pause_menu.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* --------------------------------------------------------------------------
 * The two engine structs we write through, mirrored (SDK-only).
 *
 * Both are the engine's own, handed to us as void* by JER_ARGS_CAMERA:
 *   cameraPosition -> VECTOR*  (PsyCross/include/psx/libgte.h: int vx,vy,vz,pad)
 *   cameraAngle    -> SVECTOR* (same header: short vx,vy,vz,pad)
 *   basePos        -> LONGVECTOR4 (x, y, z — int[4])
 * They are laid out here rather than included so this module links no engine
 * symbol at all.
 * ------------------------------------------------------------------------ */
typedef struct DB_VEC { int vx, vy, vz, pad; } DB_VEC;	/* VECTOR */
typedef struct DB_ANG { short vx, vy, vz, pad; } DB_ANG;	/* SVECTOR */

#define DB_ID			"directorbox"

/* callable only from the hooks; the context is saved at entry */
#define DB_LOG(st, ...)	do { if ((st) != NULL && (st)->ctx != NULL) (st)->ctx->jer_log((st)->ctx, __VA_ARGS__); } while (0)

/* The game steps its logic at a fixed 30 Hz, so time and camera ticks are the
 * same clock and the cut timer cannot drift. */
#define DB_FPS			30
#define DB_TURN			4096	/* PSX angle units per full turn */
#define DB_PI			3.14159265358979323846

#define DB_DEG2PSX(d)		((int)(((d) * DB_TURN) / 360))
#define DB_PSX2RAD(p)		((p) * (2.0 * DB_PI) / DB_TURN)

/* config re-read cadence, in camera ticks (~1 s) */
#define DB_CFG_EVERY		30

/* shot timing */
#define DB_DEF_SHOT_MS		15000
#define DB_MIN_SHOT_MS		5000
#define DB_MAX_SHOT_MS		60000

/* a shot may end early (DB_SHOTDEF.done) but never before this: two seconds is
 * the least a viewer can read a framing in */
#define DB_MIN_HOLD_TICKS	(2 * DB_FPS)

/* A moving shot spreads its whole move over the shot, so at the old 5 s default
 * the orbit swept 36 degrees a second. A shot with minMs set runs at least that
 * long whatever shot_ms says. */
#define DB_MOVING_MIN_MS	12000

/* config defaults */
#define DB_DEF_TRIPOD		1

/* on-foot framing: a smaller subject needs a tighter shot */
#define DB_PED_SCALE		70

/* every shot is kept at least this far above the ground under the camera */
#define DB_GROUND_CLEARANCE	300

/* chance that a shot's offset is captured in world space at the cut instead
 * of following the subject's heading: 1 in N. The car then rotates under a
 * static camera angle while the aim still tracks it. */
#define DB_DECOUPLE_ONE_IN	3

/* A following shot takes its heading from a low-passed copy of the subject's
 * facing: each tick it closes 1/DB_HEADING_DIV of the gap (about 0.2 s). The
 * raw facing jumps on a collision, a spin or a handbrake turn, and a camera
 * bolted to it whips round with it. */
#define DB_HEADING_DIV		6

/* --------------------------------------------------------------------------
 * Shots. The ids index gDbShots[] (db_shots.c) and the bag.
 * ------------------------------------------------------------------------ */
enum
{
	DB_SHOT_CHASE = 0,
	DB_SHOT_FRONT,
	DB_SHOT_SIDE,
	DB_SHOT_LOW,
	DB_SHOT_HIGHWIDE,
	DB_SHOT_TAIL,
	DB_SHOT_ORBIT,		/* moving: a 180-degree orbit */
	DB_SHOT_CRANE,		/* moving: rise and pull back */
	DB_SHOT_TRIPOD,		/* the optional bag slot */
	DB_SHOT_COUNT
};

#define DB_BAG_BASE		DB_SHOT_TRIPOD	/* static + moving shots */
#define DB_BAG_MAX		DB_SHOT_COUNT

/* --------------------------------------------------------------------------
 * State.
 * ------------------------------------------------------------------------ */
typedef struct DB_CFG
{
	int enabled;		/* the camera switch, written by the pause-menu row */
	int shotMs;		/* milliseconds per shot */
	int tripod;		/* include the random tripod slot in the bag */
} DB_CFG;

typedef struct DB_STATE
{
	JERICHO_CONTEXT* ctx;
	const JER_HOST_API* api;

	DB_CFG cfg;

	int cfgCountdown;	/* camera ticks until the next live config re-read */
	int logCountdown;	/* camera ticks until the next diagnostic line */

	int active;		/* we overrode the camera last frame */
	int ticks;		/* camera ticks into the current shot */
	int bag[DB_BAG_MAX];	/* shot ids, shuffled */
	int bagCount;		/* DB_BAG_BASE, plus 1 when the tripod is on */
	int bagPos;		/* index into bag[] */
	int bagCycle;		/* completed passes, for the log */
	int curShot;		/* the shot on screen (-1 before the first) */
	int clampLift;		/* units the ground clamp raised the camera this frame */
	int shotBaseDir;	/* heading captured at the cut, for a decoupled shot */
	int smoothDir;		/* low-passed subject heading, for a following shot */
	int decoupled;		/* this shot uses shotBaseDir, not smoothDir */

	/* the current tripod, valid while curShot == DB_SHOT_TRIPOD */
	int tripodX, tripodY, tripodZ;	/* camera position, render y */
	int tripodGround;		/* map height at the vantage */
	int tripodDistance;		/* sampled distance from the subject */
	int tripodHeight;		/* sampled height above the ground */
	int tripodAttempts;		/* candidates tried before one passed */

	unsigned int rng;	/* module-local LCG */
	int rngInit;
} DB_STATE;

extern DB_STATE gDirectorBox;

/* --------------------------------------------------------------------------
 * The shot interface. A shot is one DB_SHOTDEF in its own shot_*.c.
 * ------------------------------------------------------------------------ */
typedef struct DB_SHOTDEF
{
	const char* name;

	/* optional, once at the cut: pick anything the shot needs to hold for its
	 * whole length. Return 0 when the shot cannot run (the director then uses
	 * a fallback for this slot). */
	int (*begin)(DB_STATE* st, JER_ARGS_CAMERA* a);

	/* every tick: write cameraPosition and cameraAngle (via dbFinishPlacement) */
	void (*place)(DB_STATE* st, JER_ARGS_CAMERA* a);

	/* optional, every tick once the minimum hold has passed: return 1 when the
	 * framing has stopped working and the director should cut now */
	int (*done)(DB_STATE* st, const JER_ARGS_CAMERA* a);

	int world;		/* anchored in world space (the log's basis=) */

	int minMs;		/* optional: runs at least this long (0 = shot_ms) */
} DB_SHOTDEF;

extern const DB_SHOTDEF gDbShotChase;
extern const DB_SHOTDEF gDbShotFront;
extern const DB_SHOTDEF gDbShotSide;
extern const DB_SHOTDEF gDbShotLow;
extern const DB_SHOTDEF gDbShotHighWide;
extern const DB_SHOTDEF gDbShotTail;
extern const DB_SHOTDEF gDbShotOrbit;
extern const DB_SHOTDEF gDbShotCrane;
extern const DB_SHOTDEF gDbShotTripod;

extern const DB_SHOTDEF* const gDbShots[DB_SHOT_COUNT];

/* db_cfg.c */
void dbReadConfig(DB_STATE* st);
void dbSaveConfig(DB_STATE* st);
void dbLogOptions(DB_STATE* st, const char* when);

/* db_bag.c */
int dbBagCount(const DB_STATE* st);
void dbShuffleBag(DB_STATE* st);
int dbShotTicks(const DB_STATE* st);
double dbProgress(const DB_STATE* st);
const char* dbShotName(int shot);

/* db_cam.c */
int dbWrapAngle(int a);
int dbDegrees(int psx);
int dbRatan2(int dx, int dz);
unsigned int dbRand(DB_STATE* st);
int dbGroundAt(const DB_STATE* st, int x, int z);
int dbSubjectScale(const JER_ARGS_CAMERA* a);
void dbSmoothHeading(DB_STATE* st, int baseDir);
int dbShotHeading(const DB_STATE* st);
void dbPlaceDirected(DB_STATE* st, JER_ARGS_CAMERA* a, int azimuth, int distance, int height);
void dbFinishPlacement(DB_STATE* st, JER_ARGS_CAMERA* a, DB_VEC* cam);

/* db_menu.c */
extern const JER_PAUSE_MENU kDirectorBoxMenu;

#endif /* DIRECTORBOX_H */
