/*
 * sandbox.c — JERICHO sample package: no-damage, time-scale, and the
 * Sandbox Menu (a pause-menu overlay that keeps the world running).
 *
 * Demonstrates the full module surface with ZERO vanilla edits:
 *   - hooks   : JER_EVENT_FRAME, JER_EVENT_DRAW_OVERLAY, JER_EVENT_PAUSE_MENU
 *   - override: JER_OVERRIDE_SLOT_STEP_SIM (the world step) for time-scale
 *   - globals : externs into the game (car_data, player[], InitCar)
 */
#include "jericho.h"
#include "jer_events.h"
#include "jer_config.h"
#include "jer_pause_menu.h"
#include "jer_map.h"		/* jer_map_spool_to: a hop must stream its destination */
#include "jer_carquery.h"	/* the car-source contract: carhacks answers JER_CARQ_* */
#include "jer_session.h"	/* the session contract: mp answers JER_SESSQ_* */
#include "jer_notify.h"

#include "driver2.h"
#include "cars.h"
#include "players.h"
#include "civ_ai.h"
#include "pres.h"
#include "system.h"
#include "overmap.h"		/* fullscreen map (teleport cursor) */
#include "dr2roads.h"		/* RoadInCell / MapHeight (nearest road) */
#include "handling.h"		/* InitCarPhysics (teleport) */
#include "pause.h"		/* gShowMap / PauseReturnValue */
#include "mission.h"
#include "sky.h"
#include "debris.h"
#include "models.h"
#include "camera.h"
#include "draw.h"
#include "glaunch.h"
#include "felony.h"
#include "pad.h"
#include "main.h"
#include "map.h"
#include "overlay.h"
#include "pause.h"
#include "cop_ai.h"
#include "leadai.h"
#include "pedest.h"
#include "engine/mdl.h"
#include "engine/cell.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* custom event: firing this toggles no-damage */
#define SANDBOX_CUSTOM_TOGGLE (JER_EVENT_MODULE_CUSTOM + 10)

static JERICHO_CONTEXT* gCtx;
static int gFrameCount;
static int gNoDamage;
static int gTimeScale = 4096;	/* 4096 = 1.0x */
static void (*gOriginalStepSim)(void);

/* spawn position for the spawn pages: 0 = in front, 1 = at the player's
 * position (warping the player into the car) */
static int gSandboxSpawnMode;

/* hold-to-repeat state for the left/right adjusters */
static int gSandboxHoldDir;		/* -1 left, 1 right, 0 none */
static int gSandboxHoldFrames;	/* frames the direction has been held */
static int gSandboxHoldInterval;	/* current repeat interval (frames) */

extern void StepSim(void);

/* pause.c defines these only in _DEBUG / DEBUG_OPTIONS builds */
#if defined(_DEBUG) || defined(DEBUG_OPTIONS)
extern void SetRightWayUp(int direction);
#endif

/* cars.c exports these but does not declare them in cars.h */
extern void DrawCarObject(CAR_MODEL* car, MATRIX* matrix, VECTOR* pos, int palette, CAR_DATA* cp, int detail);
extern void ComputeCarLightingLevels(CAR_DATA* cp, char detail);	/* cars.c: the world's per-vertex light bake */
extern void DrawCarWheels(CAR_DATA* cp, MATRIX* rearMatrix, VECTOR* pos, int zclip);
extern DENTUVS* gTempCarUVPtr;

/* ------------------------------------------------------------------ */
/* Time-scale: replaces the world-step override slot                   */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* WHERE THE SANDBOX MAY RUN                                            */
/*                                                                     */
/* Take a Ride only: single player GAME_TAKEADRIVE, or a multiplayer    */
/* session whose mode is Take a Ride. Asked of whoever owns the session  */
/* (mp, through jer_session.h); nobody answering means single player.    */
/* In a session the host's Allow cheats rule decides the cheat rows, and */
/* anything that would make this machine's world differ from the others' */
/* (the world step, auto-retry, local-only objects) stays off.          */
/* ------------------------------------------------------------------ */

static JER_SESSQ_STATE_ARGS SandboxSession(void)
{
	JER_SESSQ_STATE_ARGS q;

	memset(&q, 0, sizeof(q));

	if (gCtx != NULL)
		gCtx->jer_fire(gCtx, JER_SESSQ_STATE, &q);

	return q;
}

static int SandboxInSession(void)
{
	return SandboxSession().active;
}

static int SandboxAllowed(void)
{
	JER_SESSQ_STATE_ARGS q = SandboxSession();

	if (q.active)
		return q.takeARide;

	return GameType == GAME_TAKEADRIVE;
}

static int SandboxCheatsOk(void)
{
	JER_SESSQ_STATE_ARGS q = SandboxSession();

	return !q.active || q.cheatsAllowed;
}

static void SandboxSay(const char* text)
{
	jer_notify(text, 2, 3);
	if (gCtx != NULL)
		gCtx->jer_log(gCtx, "[sandbox] %s\n", text);
}

/* may the sandbox touch car_data[slot]? Everything in single player; in a
 * session only this machine's own band -- the rest are other machines' cars
 * (their players, their traffic mirrored here), and pinging one out locally
 * leaves this machine's world different from theirs. */
static int SandboxSlotIsOurs(const JER_SESSQ_STATE_ARGS* q, int slot)
{
	if (!q->active)
		return 1;

	return q->ownFirst >= 0 && slot >= q->ownFirst && slot <= q->ownLast;
}

static void SandboxStepSim(void)
{
	/* in a session every machine steps the world at the same rate */
	if (gTimeScale != 4096 && SandboxInSession())
	{
		if (gOriginalStepSim != NULL)
			gOriginalStepSim();
		else
			StepSim();
		return;
	}

	if (gTimeScale <= 0)
		return;		/* world frozen; the game still renders */

	if (gTimeScale >= 4096 || (gFrameCount % (4096 / gTimeScale)) == 0)
	{
		if (gOriginalStepSim != NULL)
			gOriginalStepSim();
		else
			StepSim();
	}
}

/* ------------------------------------------------------------------ */
/* Spawning helpers                                                    */
/* ------------------------------------------------------------------ */

/* spawn a car with the given internal model in front of the player. Returns the
 * car_data index it built (or -1), so the caller can take it away again: an
 * "In Front" spawn leaves its car where the NEXT one lands, and two overlapping
 * cars is a collision the solver resolves by throwing them both. */
/* Anything already parked where the new car is about to be placed has to go
 * first, or the two end up inside each other and the collision pass flings them
 * both. Only TRAFFIC is removed, and never a car a player is driving -- a car
 * someone is in is theirs, and the caller already deals with the player's own. */
#define SBX_SPAWN_CLEAR_DIST	350	/* world units in x/z: about a car's length */

static int SandboxClearSpawnSpot(const LONGVECTOR4* pos)
{
	JER_SESSQ_STATE_ARGS q = SandboxSession();
	int i, removed = 0;

	for (i = 0; i < MAX_CARS; i++)
	{
		CAR_DATA* cp = &car_data[i];
		long dx, dz;

		if (cp->controlType != CONTROL_TYPE_CIV_AI)
			continue;

		if (!SandboxSlotIsOurs(&q, i))
			continue;

		if (i == player[0].playerCarId || i == player[1].playerCarId)
			continue;

		/* 64-bit: a 32-bit squared distance wraps negative, and a wrapped value
		 * reads as a car that is right on top of us when it is miles away */
		dx = (long)cp->hd.where.t[0] - (long)(*pos)[0];
		dz = (long)cp->hd.where.t[2] - (long)(*pos)[2];

		if ((dx * dx + dz * dz) > (long)SBX_SPAWN_CLEAR_DIST * SBX_SPAWN_CLEAR_DIST)
			continue;

		PingOutCar(cp);
		removed++;
	}

	return removed;
}

/* THE ONE PLACE A SPAWNED CAR GETS ITS car_data SLOT.
 *
 * It used to be "the first slot with nothing in it", and slots 0..15 are the
 * PLAYERS' -- in a session an empty one belongs to someone who has not joined
 * yet, or is between cars, and a sandbox car built there is overwritten (or
 * overwrites them) the moment that player's state arrives.
 *
 * In a session the session owner answers (mp: a slot in this machine's own
 * traffic band, so the car is published to everyone like the rest of our
 * traffic); with no answer there is no slot, never a guess. In single player:
 * the spare managed slots first, then traffic, never a player slot. `reuse` is
 * the slot of our previous spawn, already taken away by the caller. */
static int SandboxFreeSpawnSlot(int reuse)
{
	int i;

	if (SandboxInSession())
	{
		JER_SESSQ_SPAWN_SLOT_ARGS q;
		CAR_DATA* cp;

		memset(&q, 0, sizeof(q));
		q.reuse = reuse;
		q.slot = -1;
		gCtx->jer_fire(gCtx, JER_SESSQ_SPAWN_SLOT, &q);

		if (q.slot < JER_SLOT_MANAGED_FIRST || q.slot >= MAX_CARS)
			return -1;

		if (q.slot == player[0].playerCarId || q.slot == player[1].playerCarId)
			return -1;

		cp = &car_data[q.slot];

		if (cp->controlType == CONTROL_TYPE_CIV_AI)
			PingOutCar(cp);

		return (cp->controlType == CONTROL_TYPE_NONE) ? q.slot : -1;
	}

	for (i = JER_SLOT_MANAGED_FIRST; i < MAX_CARS; i++)
	{
		if (i == player[0].playerCarId || i == player[1].playerCarId)
			continue;

		if (car_data[i].controlType == CONTROL_TYPE_NONE)
			return i;
	}

	return -1;
}

/* take the car we spawned last away, if it is still ours (an AI car nobody is
 * driving). Returns its slot so the next spawn can reuse it, or -1. */
static int SandboxRemoveOwnSpawn(int* tracked)
{
	int slot = *tracked;
	CAR_DATA* old;

	*tracked = -1;

	if (slot < 0 || slot >= MAX_CARS)
		return -1;

	if (slot == player[0].playerCarId || slot == player[1].playerCarId)
		return -1;	/* the player got into it: it is their car now */

	old = &car_data[slot];

	if (old->controlType == CONTROL_TYPE_PURSUER_AI)
	{
		numCopCars--;

		if (old->ai.p.dying == 0)
			numActiveCops--;
	}

	if (old->controlType == CONTROL_TYPE_CIV_AI ||
		old->controlType == CONTROL_TYPE_PURSUER_AI ||
		old->controlType == CONTROL_TYPE_LEAD_AI)
	{
		PingOutCar(old);
		return slot;
	}

	return -1;
}

static int SandboxSpawnCarModel(int model, int palette, int reuse)
{
	CAR_DATA* carCnt;
	CAR_DATA* pNewCar = NULL;
	EXTRA_CIV_DATA civDat;
	LONGVECTOR4 pos;
	CAR_DATA* pc;
	int direction;

	if (player[0].playerCarId < 0)
		return -1;

	pc = &car_data[player[0].playerCarId];

	if (pc->controlType == CONTROL_TYPE_NONE)
		return -1;

	(void)carCnt;

	{
		int slot = SandboxFreeSpawnSlot(reuse);

		if (slot < 0)
		{
			SandboxSay("No free car slot to spawn into");
			return -1;
		}

		pNewCar = &car_data[slot];
	}

	direction = pc->hd.direction;

	/* a session's player car lives in that player's own slot: never move them
	 * into a spawned car there (mp's Vehicle Options swaps cars instead) */
	if (gSandboxSpawnMode == 1 && !SandboxInSession())
	{
		/* teleport-in: the new car replaces the player's, same spot */
		pos[0] = pc->hd.where.t[0];
		pos[1] = pc->hd.where.t[1];
		pos[2] = pc->hd.where.t[2];

		/* extraData must carry the palette: InitCar's CIV_AI branch
		 * force-resets ap.palette = 0 when extraData is NULL */
		memset(&civDat, 0, sizeof(civDat));
		civDat.palette = palette;

		SandboxClearSpawnSpot(&pos);
		InitCar(pNewCar, direction, &pos, CONTROL_TYPE_CIV_AI, model, palette, (char*)&civDat);
		ChangePedPlayerToCar(0, pNewCar);
		PingOutCar(pc);

		return (int)(pNewCar - car_data);
	}

	/* a couple of car-lengths in front of the player */
	pos[0] = pc->hd.where.t[0] + FIXEDH(RSIN(direction) * 250);
	pos[1] = pc->hd.where.t[1];
	pos[2] = pc->hd.where.t[2] + FIXEDH(RCOS(direction) * 250);

	memset(&civDat, 0, sizeof(civDat));
	civDat.palette = palette;

	SandboxClearSpawnSpot(&pos);
	InitCar(pNewCar, direction, &pos, CONTROL_TYPE_CIV_AI, model, palette, (char*)&civDat);

	return (int)(pNewCar - car_data);
}

/* find a valid packed-cell slot for spawned objects (damage_object
 * dereferences pcoplist[pad]; the pad field is a u_char, so 0..255 only) */
static int SandboxFindPcopIndex(void)
{
	int i;

	for (i = 0; i < 256; i++)
	{
		if (pcoplist[i] != NULL)
			return i;
	}

	return -1;
}

/* spawn a smashable object (level model) in front of the player */
static int SandboxSpawnObject(int modelIdx)
{
	CAR_DATA* pc;
	CELL_OBJECT cop;
	VECTOR vel;
	int pad;

	if (player[0].playerCarId < 0)
		return -1;

	pc = &car_data[player[0].playerCarId];

	if (pc->controlType == CONTROL_TYPE_NONE)
		return -1;

	pad = SandboxFindPcopIndex();

	if (pad < 0)
		return -1;

	memset(&cop, 0, sizeof(cop));

	cop.pos.vx = pc->hd.where.t[0] + FIXEDH(RSIN(pc->hd.direction) * 2000);
	cop.pos.vy = pc->hd.where.t[1] - 800;
	cop.pos.vz = pc->hd.where.t[2] + FIXEDH(RCOS(pc->hd.direction) * 2000);
	cop.type = (u_short)modelIdx;
	cop.pad = (u_char)pad;

	vel.vx = 0;
	vel.vy = 200;
	vel.vz = 0;

	damage_object(&cop, &vel);

	return 0;
}

/* ------------------------------------------------------------------ */
/* Sandbox overlay menu                                                */
/* ------------------------------------------------------------------ */

/* pages: main categories + their submenus + the object list */
enum
{
	SBX_PAGE_MAIN = 0,
	SBX_PAGE_VEHICLE,
	SBX_PAGE_SPAWN,
	SBX_PAGE_WORLD,
	SBX_PAGE_CHEATS,
	SBX_PAGE_AICAR,
	SBX_PAGE_OBJECTS,
	SBX_PAGE_TUNE,
	SBX_PAGE_COUNT
};

#define SBX_MAIN_ITEMS 8	/* Vehicle, Spawn, World, Cheats, Replace Pause, Open Pause, Teleport, Close */
#define SBX_VEHICLE_ITEMS 6	/* Repair, Upright, Set Damage, Set Felony, Player AI Mode, Tune Car */
#define SBX_SPAWN_ITEMS 6	/* Position, City, Car, Spawn Car, Object, AI Car */
#define SBX_WORLD_ITEMS 3	/* Time of Day, Weather, Auto-Retry Game Over */
#define SBX_AICAR_ITEMS 7	/* Vehicle, Mode, Param, Position, Spawn, Remove, Back */
#define SBX_CHEATS_ITEMS 9	/* invincibility, immunity, secret car, jericho, mini, bonus, buddha, unlock all, back */
#define SBX_TUNE_ITEMS 13	/* multiplier, power, traction, mass, suspension, cog x/y/z, twist x/y/z, wheelbase, track */

static const char* const gSandboxMainItems[SBX_MAIN_ITEMS] = {
	"Vehicle Properties", "Spawn Menu", "World Settings", "Cheats Menu",
	"Replace Pause Menu: OFF", "Teleport to Map", "Open Pause Menu", "Close"
};
static const char* const gSandboxVehicleItems[SBX_VEHICLE_ITEMS] = {
	"Repair Car", "Make Car Upright", "Set Damage", "Set Felony", "Player AI Mode", "Tune Car"
};
static const char* const gSandboxSpawnItems[SBX_SPAWN_ITEMS] = {
	"Spawn Position", "Source City", "Car", "Spawn Car", "Spawn Object", "AI Car"
};
static const char* const gSandboxWorldItems[SBX_WORLD_ITEMS] = {
	"Set Time of Day", "Set Weather", "Auto-Retry Game Over"
};
static const char* const gSandboxCheatsItems[SBX_CHEATS_ITEMS] = {
	"Invincibility", "Immunity", "Secret Car", "Play as Jericho",
	"Mini Cars", "Unlock Bonus Cars", "Buddha Mode", "Unlock All", "Back"
};
static const char* const gSandboxTuneItems[SBX_TUNE_ITEMS] = {
	"Spec Multiplier", "Power Ratio", "Traction", "Mass", "Suspension", "COG X", "COG Y", "COG Z",
	"Twist X", "Twist Y", "Twist Z", "Wheelbase", "Track Width"
};

static const char* const gSandboxPageTitles[SBX_PAGE_COUNT] = {
	"SANDBOX", "VEHICLE", "SPAWN", "WORLD", "CHEATS", "AI CAR", "SPAWN OBJECT", "TUNE"
};

static int gSandboxMenuOpen;
static int gSandboxReplacePause;	/* START opens the sandbox overlay instead of the engine pause (persisted) */
static int gSandboxAutoRetry;		/* restart the game mode when it hits game over (persisted) */
static int gSandboxPage;		/* current page */
static int gSandboxSubPage;		/* sub-page within the current page */
static int gSandboxCursor;		/* cursor (absolute item index) */
static int gSandboxObjectPage;	/* object-list page (12 per page) */
static int gSandboxObjectCursor;	/* object-list cursor */
static int gSandboxAdjust;		/* 1 = adjusting a SET item */

/* HUD elements hidden while the sandbox menu is open (restored on close) */
static int gSandboxSavedShowMap;
static int gSandboxSavedDoOverlays;

/* input debounce: the press that opened the menu must not select anything */
static int gSandboxInputDebounce;

/* AI car submenu state */
static int gSandboxSpawnModel = -1;	/* car model the Spawn Car button creates
				   (the Car ID item cycles this; -1 = first use,
				   defaults to the player's own car) */
static int gSandboxAIModel;		/* internal car model to spawn */
static int gSandboxAIMode;		/* 0 = civilian, 1 = cop, 2 = lead */
static int gSandboxAIParam;		/* mode-specific parameter */

/* per-model tuning: pristine cosmetics captured ONCE per model per session —
 * the multiplier always scales from these, never from the live (tuned) values */
static CAR_COSMETICS gSandboxOrigCos[MAX_CAR_RESIDENT_MODELS];
static u_char gSandboxOrigValid[MAX_CAR_RESIDENT_MODELS];
static CAR_COSMETICS* gSandboxTunedCos;	/* points at car_cosmetics[model] while tuning */
static int gSandboxTunedActive;
static int gSandboxTunedModel;		/* model the tuning started on */
static int gSandboxTuneMult = 1;	/* spec multiplier (1..16) rescaling the strength specs */
static int gSandboxAIRoadLimit = 56;	/* civ-AI road speed limit (engine-set, recaptured per road) */

/* a private OT for the preview: the model renders on its own layer (between
 * the menu text at ot+0 and the background panel at ot+3) instead of at
 * world depths, where the world geometry cut it off and the panel's
 * semi-transparency flickered over it */
static OTTYPE gSandboxPreviewOt[2048];
static DENTUVS gSandboxCleanUv[MAX_DENTING_UVS];	/* zeroed damage-UV
				   table for clean previews (one entry per denting UV slot —
				   plotCarPoly indexes damageLevel[src->originalindex] for
				   EVERY poly, so a single DENTUVS would read OOB) */
static CAR_DATA gSandboxPreviewCar;	/* scratch car for palette'd model previews */

/* point the scratch car at a model + palette (clean geometry, no damage) */
static void SandboxPreviewScratchCar(int model, int palette)
{
	extern CAR_COSMETICS car_cosmetics[];

	memset(&gSandboxPreviewCar, 0, sizeof(gSandboxPreviewCar));

	/* JERICHO: this scratch car gets DRAWN, so it must not point at a slot the
	 * level has no geometry for -- the same rule as every other site that gives a
	 * car a model (cars.c / JerCarSlotUsable). Substituting a real slot keeps the
	 * preview drawable instead of dereferencing an unbuilt or out-of-range
	 * car_cosmetics entry. */
	if (!JerCarSlotUsable(model))
	{
		int i, fallback = -1;

		for (i = 0; i < MAX_CAR_RESIDENT_MODELS; i++)
		{
			if (JerCarSlotUsable(i))
			{
				fallback = i;
				break;
			}
		}

		if (fallback < 0)
			return;		/* no drawable car in this level at all */

		model = fallback;
	}

	gSandboxPreviewCar.id = -1;	/* no crumple bend/damage lookup */
	gSandboxPreviewCar.ap.model = (u_char)model;
	gSandboxPreviewCar.ap.palette = (u_char)palette;
	gSandboxPreviewCar.ap.carCos = &car_cosmetics[model];
}

/* ------------------------------------------------------------------ */
/* Lighting a preview that has no car_data slot                         */
/*                                                                     */
/* The world lights a car by baking a Gouraud colour into the .pad of    */
/* every vertex of gTempCarVertDump[cp->id] and pointing the model's     */
/* nlist at that array -- cars.c's DrawCar does it, and a preview of the */
/* PLAYER'S car gets it for free because it reuses the same dump (the    */
/* non-scratch path below).                                              */
/*                                                                     */
/* A scratch preview has no slot of its own, so it used to point nlist   */
/* at the model's raw vertices: those carry no baked colour, so the body */
/* drew flat and washed out while everything around it was lit.          */
/*                                                                     */
/* Hand-rolling the bake would mean reproducing cars.c's GTE loop in a   */
/* module. Instead borrow a DUMP KEY: ComputeCarLightingLevels is        */
/* exported, and it only reads our cp's own fields and writes            */
/* gTempCarVertDump[cp->id] -- so a car slot that is NOT IN USE gives us */
/* a private row. Its index is used purely as an array key; nothing is   */
/* written into car_data, and the preview is a -1 again before we return.*/
static int SandboxPreviewDumpSlot(void)
{
	int i;

	for (i = 0; i < MAX_CARS; i++)
	{
		if (car_data[i].controlType == CONTROL_TYPE_NONE)
			return i;
	}

	return -1;
}

static void SandboxLightScratchPreview(CAR_DATA* car, CAR_MODEL* model)
{
	int slot = SandboxPreviewDumpSlot();

	if (slot < 0 || car->ap.model >= MAX_CAR_RESIDENT_MODELS)
		return;		/* nothing spare: leave it on the unlit vertices */

	car->id = slot;

	/* The bake caches its result and skips itself when the car's orientation has
	 * not changed, so nudge the field that decision reads. Without this the
	 * preview would point at a dump that was never written. */
	car->st.n.orientation[1] = 1000;
	ComputeCarLightingLevels(car, 1);
	car->st.n.orientation[1] = 0;

	model->nlist = gTempCarVertDump[slot];

	car->id = -1;		/* the preview is not a car; never leave it looking like one */
}

static const char* const gSandboxAIModeNames[3] = { "Civilian", "Cop", "Lead" };

/* ------------------------------------------------------------------ */
/* THE CAR SOURCE: which CITY a spawned car comes from, and which car   */
/*                                                                     */
/* The sandbox used to spawn by raw model NUMBER. A number is not an    */
/* identity: the same one is a DIFFERENT vehicle in every city, and a   */
/* car from another city -- Driver 1's included -- is not in this        */
/* level's CAR_MODELS lump at all until an import has put it there, so   */
/* building it is a crash rather than a cosmetic glitch.                 */
/*                                                                     */
/* So we ask the two questions the rest of the game asks, as the SAME    */
/* the live-car query contract, a CORE header (JER_CARQ_*, jer_carquery.h): */
/* carhacks answers when it is installed, and its answer is the only one */
/* that can be trusted, because its cross-city import is what decides    */
/* what is really holdable. With nothing to answer -- no carhacks, or    */
/* its cross-city hack off -- the only city a car can come from is the   */
/* LEVEL'S OWN, and the only cars are the ones it already holds.         */
/* ------------------------------------------------------------------ */

#define SBX_CITY_NATIVE		(-1)	/* "unset": resolved to the level's own city */
#define SBX_MAX_CITIES		9	/* 0..3 the Driver 2 four, 4..8 Driver 1's */
#define SBX_MAX_CARS		32

static int gSandboxCity = SBX_CITY_NATIVE;	/* where a spawned car comes from */
static int gSandboxCities[SBX_MAX_CITIES];
static int gSandboxCityCount;
static int gSandboxCarModels[SBX_MAX_CARS];	/* the cars that city offers */
static int gSandboxCarCount;
static int gSandboxCarIdx;
static int gSandboxSpawnedCar = -1;	/* the last car the Spawn Car row built */

/* The city the level being played belongs to -- the pool a player expects to see
 * first, and the only source when there is nothing to ask. */
static int SandboxLevelCity(void)
{
	return (GameLevel >= 0 && GameLevel < CITY_COUNT) ? GameLevel : 0;
}

/* THE CITY THE ROWS ARE ACTUALLY ON: the player's pick, or -- until they make one --
 * the level being played.
 *
 * Resolved on demand rather than stored, because GameLevel is only authoritative
 * once the MISSION has loaded (mission.c sets it from the mission header) and the
 * GAME_START hook fires before that: a pick resolved there lands on index 0, and
 * "keep the pick while the city list still offers it" then keeps it for good,
 * because Chicago is always offered. That is how the row came to say Chicago on a
 * Rio map. -1 in gSandboxCity means exactly "no pick yet, follow the level". */
static int SandboxActiveCity(void)
{
	if (gSandboxCity >= 0 && gSandboxCity < CITY_COUNT)
		return gSandboxCity;

	return SandboxLevelCity();
}

static void SandboxCarListRefresh(void);
static void SandboxCarListCommit(void);

/* a city's name for the menu. LevelNames is the engine's own table and already
 * covers the Driver 1 cities (system.h), so nothing is listed twice. */
static const char* SandboxCityName(int city)
{
	const char* label;

	if (city < 0 || city >= CITY_COUNT || LevelNames[city] == NULL)
		return "this level";

	label = JerCityDisplayName(city);	/* the bank's own label, else its name */

	return label ? label : LevelNames[city];
}

/* The resident slot THIS machine has for (city, model), or -1. A pure lookup:
 * looking at a car never loads it. */
static int SandboxCarSlotFor(int city, int model)
{
	int levelCity = SBX_CITY_NATIVE;
	int i;

	if (model < 0)
		return -1;

	/* Which city index this level's own is. Needed because the two ends spell "the
	 * level's own cars" differently: they have no source city here
	 * (GetCarModelSourceCity < 0), while a menu offers them under the level's city
	 * index. Without it, "RIO model 8" would not match the level's own model 8 on a
	 * Rio map. (Same reasoning as mp's MpResidentSlotForCar.) */
	if (GameLevel >= 0 && LevelNames[GameLevel] != NULL)
	{
		for (i = 0; i < CITY_COUNT; i++)
		{
			if (LevelNames[i] != NULL && strcmp(LevelNames[i], LevelNames[GameLevel]) == 0)
			{
				levelCity = i;
				break;
			}
		}
	}

	for (i = 0; i < MAX_CAR_RESIDENT_MODELS; i++)
	{
		int src;

		if (residentCarModels[i] != model || !JerCarSlotUsable(i))
			continue;

		src = GetCarModelSourceCity(i);

		if (city < 0)
		{
			if (src < 0)
				return i;	/* the level's own car */
		}
		else if (src == city || (src < 0 && city == levelCity))
		{
			return i;	/* the same car, spelled two ways */
		}
	}

	return -1;
}

/* Make (city, model) resident HERE so it can be built, and return the slot to build.
 *
 * carhacks' import/hotload is the only thing that can do it -- another city's car is
 * not in this level's lump until that has run. This is the "make it available" step
 * mp's Change car does, through the same event, so a car the sandbox can spawn is
 * one the rest of the game would make too. Returns -1 when it cannot be had. */
static int SandboxCarMakeResident(int city, int model)
{
	JER_CARQ_LOAD_ARGS la;
	int slot;

	slot = SandboxCarSlotFor(city, model);

	if (slot >= 0)
		return slot;		/* already here: nothing to ask for */

	if (city < 0)
		return -1;		/* the level's own car, and it has no such model */

	memset(&la, 0, sizeof(la));
	la.city = city;
	la.model = model;

	jer_fire(JER_CARQ_LOAD, &la);

	if (!la.ok)
		return -1;

	return SandboxCarSlotFor(city, model);
}

/* Is this city one the row offers? */
static int SandboxCityInList(int city)
{
	int i;

	for (i = 0; i < gSandboxCityCount; i++)
	{
		if (gSandboxCities[i] == city)
			return 1;
	}

	return 0;
}

/* The cities a car can be sourced from, and the cars in one of them.
 *
 * carhacks owns the city answer when it is installed (its cross-city import can hold
 * several cities' car data at once, Driver 1's included). With nothing to ask, the
 * only city this machine can source a car from is the ONE THE LEVEL IS PLAYING -- and
 * that is the city whose pool the row must show, not index 0 (which is Chicago, and
 * which is why the fallback used to offer Chicago's cars on a Rio map). */
static void SandboxCarSourceRefresh(void)
{
	JER_CARQ_CITIES_ARGS ca;
	int n;

	gSandboxCityCount = 0;

	memset(&ca, 0, sizeof(ca));
	ca.cities = gSandboxCities;
	ca.max = SBX_MAX_CITIES;
	jer_fire(JER_CARQ_CITIES, &ca);

	n = (ca.count > 0) ? ca.count : 0;

	if (n > SBX_MAX_CITIES)
		n = SBX_MAX_CITIES;

	gSandboxCityCount = n;

	if (gSandboxCityCount <= 0)
	{
		gSandboxCities[0] = SandboxLevelCity();
		gSandboxCityCount = 1;
	}

	/* A pick that is no longer offered is dropped -- and dropping it means going back
	 * to following the level, not to whichever city happens to be first. */
	if (gSandboxCity >= 0 && !SandboxCityInList(gSandboxCity))
		gSandboxCity = SBX_CITY_NATIVE;

	SandboxCarListRefresh();
}

static void SandboxCarListRefresh(void)
{
	/* JER_CARQ_SLOTS fills parallel slot/model arrays, but its "slot" is a CITY-LIST
	 * index (carNumLookup[city][slot]), NOT a resident slot -- so only the models
	 * are kept, and the slot is resolved from them when it is needed. Reading one as
	 * the other indexes the wrong table. */
	int offerModels[SBX_MAX_CARS];
	int listSlots[SBX_MAX_CARS];
	JER_CARQ_SLOTS_ARGS sa;
	extern char carNumLookup[CITY_COUNT][10];
	int city = SandboxActiveCity();
	int i, k, n;

	gSandboxCarCount = 0;

	/* 1. THE CITY'S OWN ROSTER, ALWAYS.
	 *
	 * This is what the frontend car screen lists (carNumLookup is the engine's
	 * per-city table), and it is the list a player expects to find under a city's
	 * name. It is read for EVERY city, foreign ones included, because a city's cars
	 * have to be SELECTABLE even when none of them is loaded yet -- picking one is
	 * what imports it (SandboxCarMakeResident). Only ever offering what is already
	 * resident is how a foreign city ends up saying "no cars available". Holes and
	 * "no such car" rows are 0 and -1, and a model may legitimately repeat (Havana's
	 * own list is 1 2 3 3 4), so each model is added once. */
	for (i = 0; i < 10 && gSandboxCarCount < SBX_MAX_CARS; i++)
	{
		int model = (int)(signed char)carNumLookup[city][i];

		if (model <= 0 || model >= CAR_MODEL_LUMP_ENTRIES)
			continue;

		for (k = 0; k < gSandboxCarCount; k++)
		{
			if (gSandboxCarModels[k] == model)
				break;
		}

		if (k < gSandboxCarCount)
			continue;	/* already listed */

		gSandboxCarModels[gSandboxCarCount++] = model;
	}

	/* 2. PLUS whatever carhacks says this machine could offer there, which can name a
	 * car the table above does not (an import it has arranged). */
	memset(&sa, 0, sizeof(sa));
	sa.city = city;
	sa.slots = listSlots;
	sa.models = offerModels;
	sa.max = SBX_MAX_CARS;
	jer_fire(JER_CARQ_SLOTS, &sa);

	n = (sa.count > 0) ? sa.count : 0;

	if (n > SBX_MAX_CARS)
		n = SBX_MAX_CARS;

	for (i = 0; i < n && gSandboxCarCount < SBX_MAX_CARS; i++)
	{
		if (offerModels[i] <= 0 || offerModels[i] >= CAR_MODEL_LUMP_ENTRIES)
			continue;

		for (k = 0; k < gSandboxCarCount; k++)
		{
			if (gSandboxCarModels[k] == offerModels[i])
				break;
		}

		if (k < gSandboxCarCount)
			continue;

		gSandboxCarModels[gSandboxCarCount++] = offerModels[i];
	}

	/* 3. Still nothing at all -- a level whose own list has not been built, and no
	 * carhacks to ask -- so fall back to what this level already holds in a resident
	 * slot. That is the stock sandbox behavior. */
	if (gSandboxCarCount <= 0)
	{
		for (i = 0; i < MAX_CAR_RESIDENT_MODELS && gSandboxCarCount < SBX_MAX_CARS; i++)
		{
			int src;

			if (!JerCarSlotUsable(i))
				continue;

			src = GetCarModelSourceCity(i);

			if (src >= 0 && src != city)
				continue;

			gSandboxCarModels[gSandboxCarCount++] = residentCarModels[i];
		}
	}

	if (gSandboxCarIdx < 0 || gSandboxCarIdx >= gSandboxCarCount)
		gSandboxCarIdx = 0;

	SandboxCarListCommit();

	jer_log("[sandbox] car source: %s - %d car(s)%s\n",
		SandboxCityName(city), gSandboxCarCount,
		(gSandboxCarCount > 0 && gSandboxSpawnModel < 0) ? " (none loaded here yet)" : "");
}

/* point the preview + the spawn at the row's current pick. A car of another city
 * that is not loaded here yet has no slot, and -1 is how that is said: the preview
 * skips it and the spawn loads it first. */
static void SandboxCarListCommit(void)
{
	gSandboxSpawnModel = (gSandboxCarCount > 0)
		? SandboxCarSlotFor(SandboxActiveCity(), gSandboxCarModels[gSandboxCarIdx])
		: -1;
}

/* Spawn Car: make the pick exist here, then build it -- and say so when it cannot
 * be had, rather than building a slot that holds nothing. */
static void SandboxSpawnSelectedCar(CAR_DATA* pc)
{
	int city, model, slot;

	if (gSandboxCarCount <= 0)
	{
		jer_error("[sandbox] spawn car: nothing this level can build\n");
		return;
	}

	if (SandboxInSession() && SandboxSession().spawnLimit <= 0)
	{
		SandboxSay("This session does not allow spawned cars");
		return;
	}

	city = SandboxActiveCity();
	model = gSandboxCarModels[gSandboxCarIdx];

	slot = SandboxCarMakeResident(city, model);

	if (slot < 0)
	{
		jer_error("[sandbox] spawn car: %s model %d could not be loaded here\n",
			SandboxCityName(city), model);
		return;
	}

	/* TAKE AWAY THE ONE WE SPAWNED LAST, first. In "In Front" mode the new car is put
	 * a couple of car-lengths ahead of the player, which is exactly where the previous
	 * one is sitting: the two are inside each other and the collision pass flings them
	 * both. ("Teleport In" has no such problem -- it moves the player into the new car
	 * and pings the old one out itself.) Only a car that is STILL OURS is removed: if
	 * the player has since got into it, it is their car now. */
	{
		int reuse = SandboxRemoveOwnSpawn(&gSandboxSpawnedCar);

		gSandboxSpawnedCar = SandboxSpawnCarModel(slot, pc != NULL ? pc->ap.palette : 0, reuse);
	}

	/* an import may have landed it in a slot the list did not name */
	gSandboxSpawnModel = slot;
}

/* the level-object list for the spawn page (smashable[] with a name) */
#define SBX_SMASHABLE_COUNT 37	/* sizeof(smashable)/sizeof(smashable[0]) in objanim.c */

static int gSandboxObjectCount;
static int gSandboxObjectIdx[SBX_SMASHABLE_COUNT];
static const char* gSandboxObjectNames[SBX_SMASHABLE_COUNT];

/* the per-car tuning helpers (defined below) — the close path needs them */
static void SandboxTuneEnter(void);
static void SandboxTuneRestore(void);

/* the map-teleport starter (defined below) — the main menu opens it */
static int SandboxTeleportStart(void* userdata, int direction);

/* entering the spawn page: refresh what this machine can offer (a level load, or a
 * carhacks answer, may have changed it since last time), then default the pick to
 * the car the player is in -- the historical Spawn Car behavior. */
static void SandboxSpawnPageEnter(CAR_DATA* pc)
{
	SandboxCarSourceRefresh();

	if (pc != NULL)
	{
		/* select the player's own car when the list has it, so the first Spawn Car is
		 * still "one of these, please" */
		int i;

		for (i = 0; i < gSandboxCarCount; i++)
		{
			if (SandboxCarSlotFor(SandboxActiveCity(), gSandboxCarModels[i]) == pc->ap.model)
			{
				gSandboxCarIdx = i;
				SandboxCarListCommit();
				break;
			}
		}
	}

	gSandboxPage = SBX_PAGE_SPAWN;
	gSandboxCursor = 0;
	gSandboxSubPage = 0;
}
static void SandboxMenuClose(void)
{
	gSandboxMenuOpen = 0;
	gSandboxAdjust = 0;
	gStopPadReads = 0;

	/* tuning edits stay live for the gameplay session (see SandboxTuneEnter) */

	/* bring the map + damage/felony bars back */
	gShowMap = gSandboxSavedShowMap;
	gDoOverlays = gSandboxSavedDoOverlays;
}

static CAR_DATA* SandboxPlayerCar(void)
{
	if (player[0].playerCarId < 0)
		return NULL;

	if (car_data[player[0].playerCarId].controlType == CONTROL_TYPE_NONE)
		return NULL;

	return &car_data[player[0].playerCarId];
}

/* rebuild the object list from the level's smashable table */
static void SandboxMenuBuildObjectList(void)
{
	int i;

	gSandboxObjectCount = 0;

	/* skip entry 0 (the unnamed default) */
	for (i = 1; i < SBX_SMASHABLE_COUNT; i++)
	{
		if (smashable[i].name != NULL && smashable[i].name[0] != 0)
		{
			gSandboxObjectIdx[gSandboxObjectCount] = i;
			gSandboxObjectNames[gSandboxObjectCount] = smashable[i].name;
			gSandboxObjectCount++;
		}
	}
}

static void SandboxMenuRepair(void)
{
	CAR_DATA* pc = SandboxPlayerCar();

	if (pc == NULL)
		return;

	pc->totalDamage = 0;
	pc->ap.needsDenting = 0;
	memset(pc->ap.damage, 0, sizeof(pc->ap.damage));

	/* tell the crumple package to reset its per-car state */
	jer_fire(JER_EVENT_RESET_CAR, &player[0].playerCarId);
}

static void SandboxMenuSetFelony(int delta)
{
	CAR_DATA* pc = SandboxPlayerCar();
	int val;

	if (pc != NULL)
	{
		val = pc->felonyRating + delta;

		if (val < 0)
			val = 0;
		else if (val > FELONY_MAX_VALUE)
			val = FELONY_MAX_VALUE;

		pc->felonyRating = (short)val;
	}
	else if (player[0].playerCarId < 0)
	{
		val = pedestrianFelony + delta;

		if (val < 0)
			val = 0;
		else if (val > FELONY_MAX_VALUE)
			val = FELONY_MAX_VALUE;

		pedestrianFelony = (short)val;
	}
}

/* remove every non-player AI car (the ones the sandbox can spawn) */
static void SandboxMenuRemoveAICars(void)
{
	CAR_DATA* pc;
	CAR_DATA* cp;
	int i;

	JER_SESSQ_STATE_ARGS q = SandboxSession();

	pc = SandboxPlayerCar();

	for (i = 0; i < MAX_CARS; i++)
	{
		cp = &car_data[i];

		if (cp == pc)
			continue;

		if (!SandboxSlotIsOurs(&q, i))
			continue;

		if (cp->controlType == CONTROL_TYPE_CIV_AI ||
			cp->controlType == CONTROL_TYPE_PURSUER_AI ||
			cp->controlType == CONTROL_TYPE_LEAD_AI)
		{
			/* keep the spawner counters in sync: PingOutCar only decrements
			 * them for civilian cars — without this, cops and traffic would
			 * stop respawning for the rest of the level */
			if (cp->controlType == CONTROL_TYPE_PURSUER_AI)
			{
				numCopCars--;

				if (cp->ai.p.dying == 0)
					numActiveCops--;
			}

			PingOutCar(cp);
			cp->controlType = CONTROL_TYPE_NONE;
		}
	}
}

/* ---- per-car tuning: edits the model's SHARED cosmetics live. The engine
 * reads most fields from car_cosmetics[model] (wheelDisp, cog, twistRate*), so
 * a private per-car copy never reached the physics — same approach as the
 * engine's own mini-cars cheat (FixCarCos). Tuned values persist for the
 * gameplay session — only a fresh level reload (LoadCosmetics) resets them.
 * ---- */
static void SandboxTuneEnter(void)
{
	extern CAR_COSMETICS car_cosmetics[];
	CAR_DATA* pc = SandboxPlayerCar();

	if (pc == NULL)
		return;

	/* capture the pristine cosmetics once per model per session — never
	 * overwrite them, or the persisted tuning would feed the multiplier
	 * (a feedback loop that makes normal stats unrecoverable) */
	if (!gSandboxOrigValid[pc->ap.model])
	{
		gSandboxOrigCos[pc->ap.model] = car_cosmetics[pc->ap.model];
		gSandboxOrigValid[pc->ap.model] = 1;
	}

	gSandboxTunedCos = &car_cosmetics[pc->ap.model];
	gSandboxTunedModel = pc->ap.model;
	gSandboxTunedActive = 1;
}

static void SandboxTuneRestore(void)
{
	extern CAR_COSMETICS car_cosmetics[];

	if (!gSandboxTunedActive)
		return;

	/* restore the model we tuned to its PRISTINE values (only reached on a
	 * new level/game start — tuning persists within the session) */
	car_cosmetics[gSandboxTunedModel] = gSandboxOrigCos[gSandboxTunedModel];

	gSandboxTunedActive = 0;
}

/* rescale every strength spec (not the geometry: COG / wheelbase / track
 * are positions) from the ORIGINAL values, so changing the multiplier
 * never compounds on top of manual tweaks — it always lands on orig*mult */
static void SandboxTuneApplyMult(void)
{
	CAR_COSMETICS* orig = &gSandboxOrigCos[gSandboxTunedModel];

#define SBX_MULT_FIELD(field) \
	do { \
		int v = orig->field * gSandboxTuneMult; \
		if (v > 32000) v = 32000; \
		else if (v < -32000) v = -32000; \
		gSandboxTunedCos->field = (short)v; \
	} while (0)

	SBX_MULT_FIELD(powerRatio);
	SBX_MULT_FIELD(traction);
	SBX_MULT_FIELD(susCoeff);
	SBX_MULT_FIELD(mass);
	SBX_MULT_FIELD(twistRateX);
	SBX_MULT_FIELD(twistRateY);
	SBX_MULT_FIELD(twistRateZ);

#undef SBX_MULT_FIELD
}

static void SandboxTuneAdjust(CAR_DATA* pc, int cursor, int step)
{
	short* p;
	int min;
	int max;

	if (pc == NULL || gSandboxTunedActive == 0)
		return;

	/* keep tracking the current car's model in case the player switched */
	{
		extern CAR_COSMETICS car_cosmetics[];

		gSandboxTunedCos = &car_cosmetics[pc->ap.model];
	}

	switch (cursor)
	{
	case 0:	/* Spec Multiplier: rescale all strength specs from the originals */
		gSandboxTuneMult += step;

		if (gSandboxTuneMult < 1)
			gSandboxTuneMult = 16;
		else if (gSandboxTuneMult > 16)
			gSandboxTuneMult = 1;

		SandboxTuneApplyMult();
		return;
	case 1: p = &gSandboxTunedCos->powerRatio; min = 0; max = 32000; break;
	case 2: p = &gSandboxTunedCos->traction; min = 0; max = 32000; break;
	case 3: p = &gSandboxTunedCos->mass; min = 16; max = 32000; break;
	case 4: p = &gSandboxTunedCos->susCoeff; min = 0; max = 32000; break;
	case 5: p = &gSandboxTunedCos->cog.vx; min = -1024; max = 1024; break;
	case 6: p = &gSandboxTunedCos->cog.vy; min = -1024; max = 1024; break;
	case 7: p = &gSandboxTunedCos->cog.vz; min = -1024; max = 1024; break;
	case 8: p = &gSandboxTunedCos->twistRateX; min = 0; max = 32000; break;
	case 9: p = &gSandboxTunedCos->twistRateY; min = 0; max = 32000; break;
	case 10: p = &gSandboxTunedCos->twistRateZ; min = 0; max = 32000; break;
	case 11: p = &gSandboxTunedCos->wheelDisp[0].vz; min = 0; max = 4096; break;
	case 12: p = &gSandboxTunedCos->wheelDisp[0].vx; min = 0; max = 4096; break;
	default: return;
	}

	if (cursor == 11)
	{
		int i;

		/* wheelbase: both axles spread apart symmetrically (front +z, rear -z) */
		gSandboxTunedCos->wheelDisp[0].vz += step * 16;
		gSandboxTunedCos->wheelDisp[1].vz -= step * 16;
		gSandboxTunedCos->wheelDisp[2].vz += step * 16;
		gSandboxTunedCos->wheelDisp[3].vz -= step * 16;

		/* clamp to short range so long holds can't overflow */
		for (i = 0; i < 4; i++)
		{
			if (gSandboxTunedCos->wheelDisp[i].vz > 16000) gSandboxTunedCos->wheelDisp[i].vz = 16000;
			if (gSandboxTunedCos->wheelDisp[i].vz < -16000) gSandboxTunedCos->wheelDisp[i].vz = -16000;
		}

		return;
	}

	if (cursor == 12)
	{
		int i;

		/* track width: left wheels out, right wheels out */
		gSandboxTunedCos->wheelDisp[0].vx -= step * 8;
		gSandboxTunedCos->wheelDisp[1].vx -= step * 8;
		gSandboxTunedCos->wheelDisp[2].vx += step * 8;
		gSandboxTunedCos->wheelDisp[3].vx += step * 8;

		/* clamp to short range so long holds can't overflow */
		for (i = 0; i < 4; i++)
		{
			if (gSandboxTunedCos->wheelDisp[i].vx > 16000) gSandboxTunedCos->wheelDisp[i].vx = 16000;
			if (gSandboxTunedCos->wheelDisp[i].vx < -16000) gSandboxTunedCos->wheelDisp[i].vx = -16000;
		}

		return;
	}

	*p += step * 32;

	if (*p < min)
		*p = max;
	else if (*p > max)
		*p = min;
}

/* count of items on a page (main pages only; the object page is special) */
static int SandboxMenuItemCount(int page)
{
	switch (page)
	{
	case SBX_PAGE_MAIN: return SBX_MAIN_ITEMS;
	case SBX_PAGE_VEHICLE: return SBX_VEHICLE_ITEMS;
	case SBX_PAGE_SPAWN: return SBX_SPAWN_ITEMS;
	case SBX_PAGE_WORLD: return SBX_WORLD_ITEMS;
	case SBX_PAGE_CHEATS: return SBX_CHEATS_ITEMS;
	case SBX_PAGE_AICAR: return SBX_AICAR_ITEMS;
	case SBX_PAGE_TUNE: return SBX_TUNE_ITEMS;
	default: return 0;
	}
}

/* pagination: every submenu is capped at SBX_PAGE_ITEMS visible items */
#define SBX_PAGE_ITEMS 6

static int SandboxPageCount(int page)
{
	int total = SandboxMenuItemCount(page);

	return (total + SBX_PAGE_ITEMS - 1) / SBX_PAGE_ITEMS;
}

static int SandboxPageVisibleStart(int page)
{
	return gSandboxSubPage * SBX_PAGE_ITEMS;
}

static int SandboxPageVisibleCount(int page)
{
	int total = SandboxMenuItemCount(page);
	int start = SandboxPageVisibleStart(page);
	int count = total - start;

	if (count > SBX_PAGE_ITEMS)
		count = SBX_PAGE_ITEMS;

	return count;
}

static const char* SandboxMenuItemLabel(int page, int cursor)
{
	switch (page)
	{
	case SBX_PAGE_MAIN:
		/* the Replace Pause Menu toggle shows its live state */
		if (cursor == 4)
			return gSandboxReplacePause ? "Replace Pause Menu: ON" : "Replace Pause Menu: OFF";
		return gSandboxMainItems[cursor];
	case SBX_PAGE_VEHICLE: return gSandboxVehicleItems[cursor];
	case SBX_PAGE_SPAWN: return gSandboxSpawnItems[cursor];
	case SBX_PAGE_WORLD:
		/* the Auto-Retry toggle shows its live state */
		if (cursor == 2)
			return gSandboxAutoRetry ? "Auto-Retry Game Over: ON" : "Auto-Retry Game Over: OFF";
		return gSandboxWorldItems[cursor];
	case SBX_PAGE_CHEATS: return gSandboxCheatsItems[cursor];
	default: return "";
	}
}

/* cheats page label: the toggle items show their live state */
static const char* SandboxCheatLabel(int cursor)
{
	switch (cursor)
	{
	case 0: return ActiveCheats.cheat3 ? "Invincibility: ON" : "Invincibility: OFF";
	case 1: return ActiveCheats.cheat4 ? "Immunity: ON" : "Immunity: OFF";
	case 2: return ActiveCheats.cheat10 ? "Secret Car: ON" : "Secret Car: OFF";
	case 3: return ActiveCheats.cheat12 ? "Play as Jericho: ON" : "Play as Jericho: OFF";
	case 4: return ActiveCheats.cheat13 ? "Mini Cars: ON" : "Mini Cars: OFF";
	case 5: return (ActiveCheats.cheat5 | ActiveCheats.cheat6 |
			ActiveCheats.cheat7 | ActiveCheats.cheat8) ? "Unlock Bonus Cars: ON" : "Unlock Bonus Cars: OFF";
	case 6: return gNoDamage ? "Buddha Mode: ON" : "Buddha Mode: OFF";
	case 7: return "Unlock All";
	default: return "Back";
	}
}

/* tune page label: each item shows its live value */
static const char* SandboxTuneLabel(int cursor)
{
	static char buf[32];

	if (gSandboxTunedCos == NULL)
		return gSandboxTuneItems[0];	/* defensive: no active tune target */

	switch (cursor)
	{
	case 0: sprintf(buf, "Spec Multiplier: x%d", gSandboxTuneMult); break;
	case 1: sprintf(buf, "Power Ratio: %d", gSandboxTunedCos->powerRatio); break;
	case 2: sprintf(buf, "Traction: %d", gSandboxTunedCos->traction); break;
	case 3: sprintf(buf, "Mass: %d", gSandboxTunedCos->mass); break;
	case 4: sprintf(buf, "Suspension: %d", gSandboxTunedCos->susCoeff); break;
	case 5: sprintf(buf, "COG X: %d", gSandboxTunedCos->cog.vx); break;
	case 6: sprintf(buf, "COG Y: %d", gSandboxTunedCos->cog.vy); break;
	case 7: sprintf(buf, "COG Z: %d", gSandboxTunedCos->cog.vz); break;
	case 8: sprintf(buf, "Twist X: %d", gSandboxTunedCos->twistRateX); break;
	case 9: sprintf(buf, "Twist Y: %d", gSandboxTunedCos->twistRateY); break;
	case 10: sprintf(buf, "Twist Z: %d", gSandboxTunedCos->twistRateZ); break;
	case 11: sprintf(buf, "Wheelbase: %d", gSandboxTunedCos->wheelDisp[0].vz - gSandboxTunedCos->wheelDisp[1].vz); break;
	default: sprintf(buf, "Track: %d", gSandboxTunedCos->wheelDisp[2].vx - gSandboxTunedCos->wheelDisp[0].vx); break;
	}

	return buf;
}

/* unlock every bonus track/car/mission in the save (persists on next save) */
static void SandboxMenuUnlockAll(void)
{
	extern ACTIVE_CHEATS AvailableCheats;
	extern int gFurthestMission;

	AvailableCheats.cheat1 = 1;
	AvailableCheats.cheat2 = 1;
	AvailableCheats.cheat3 = 1;
	AvailableCheats.cheat4 = 1;
	AvailableCheats.cheat5 = 1;
	AvailableCheats.cheat6 = 1;
	AvailableCheats.cheat7 = 1;
	AvailableCheats.cheat8 = 1;
	gFurthestMission = 40;
}

/* switch the player's car between Manual and the AI modes */
static void SandboxSetPlayerAiMode(int mode)
{
	CAR_DATA* pc = SandboxPlayerCar();

	if (pc == NULL)
		return;

	g_PlayerControlMode = mode;

	switch (mode)
	{
	case 0:	/* Manual — restore everything the AI inits clobbered: the union
		 * (ai.padid is read as a char* pointer by the player path, main.c:999;
		 * the LEAD/CIV/COP bytes made it a garbage pointer like 0x00FF0003,
		 * the ~0xFFFFFF access violation) and the handling profile */
		pc->controlType = CONTROL_TYPE_PLAYER;
		pc->hndType = 0;
		pc->ai.padid = &player[0].padid;
		break;

	case 1:	/* Traffic AI */
		/* NULL lets InitCivState query the surface under the car (a zeroed
		 * EXTRA_CIV_DATA would feed surfInd=0, an arbitrary surface) */
		InitCivState(pc, NULL);
		break;

	case 2:	/* Cop AI */
		InitCopState(pc, NULL);
		break;

	case 3:	/* Lead AI */
		InitLead(pc);
		break;
	}
}

/* vehicle page label: the Player AI Mode item shows the live mode */
static const char* SandboxVehicleLabel(int cursor)
{
	if (cursor == 4)
	{
		switch (g_PlayerControlMode)
		{
		case 1: return "Player AI Mode: Traffic";
		case 2: return "Player AI Mode: Cop";
		case 3: return "Player AI Mode: Lead";
		default: return "Player AI Mode: Manual";
		}
	}

	return SandboxMenuItemLabel(SBX_PAGE_VEHICLE, cursor);
}

/* AI car page labels (items 0-2 are dynamic) */
static const char* SandboxAICarLabel(int cursor)
{
	static char buf[32];

	switch (cursor)
	{
	case 0: sprintf(buf, "Vehicle: Car %d", gSandboxAIModel); return buf;
	case 1: sprintf(buf, "Mode: %s", gSandboxAIModeNames[gSandboxAIMode]); return buf;
	case 2:
		switch (gSandboxAIMode)
		{
		case 0: sprintf(buf, "Palette: %d", gSandboxAIParam); break;
		case 1: sprintf(buf, "Desired Speed: %d", gSandboxAIParam); break;
		default: sprintf(buf, "Road Pos: %d", gSandboxAIParam); break;
		}
		return buf;
	case 3: return gSandboxSpawnMode ? "Spawn Position: Teleport In" : "Spawn Position: In Front";
	case 4: return "Spawn AI Car";
	case 5: return "Remove AI Cars";
	default: return "Back";
	}
}

/* spawn page label: the position item shows the live mode, then the two rows that
 * say WHERE the car comes from -- the city, and the car within it. A car is only an
 * identity together with its city, which is why this replaced the raw "Car ID" row
 * (that one could not name a car the level does not ship at all). */
static const char* SandboxSpawnLabel(int cursor)
{
	static char buf[48];

	switch (cursor)
	{
	case 0:
		return gSandboxSpawnMode ? "Spawn Position: Teleport In" : "Spawn Position: In Front";
	case 1:
		sprintf(buf, "Source City: %s", SandboxCityName(SandboxActiveCity()));
		return buf;
	case 2:
		if (gSandboxCarCount <= 0)
			return "Car: (none this level can build)";

		{
			const char* label = JerCarDisplayName(SandboxActiveCity(), gSandboxCarModels[gSandboxCarIdx]);

			if (label)
				sprintf(buf, "Car: %d/%d (%s)", gSandboxCarIdx + 1, gSandboxCarCount, label);
			else
				sprintf(buf, "Car: %d/%d (%s model %d)", gSandboxCarIdx + 1, gSandboxCarCount,
					SandboxCityName(SandboxActiveCity()), gSandboxCarModels[gSandboxCarIdx]);
		}

		return buf;
	default:
		return SandboxMenuItemLabel(SBX_PAGE_SPAWN, cursor);
	}
}

/* spawn an AI car with the chosen model, mode and parameter */
static void SandboxSpawnAICar(void)
{
	CAR_DATA* carCnt;
	CAR_DATA* pNewCar = NULL;
	CAR_DATA* pc;
	EXTRA_CIV_DATA civDat;
	LONGVECTOR4 pos;
	int direction;
	int control;

	pc = SandboxPlayerCar();

	if (pc == NULL)
		return;

	(void)carCnt;

	{
		/* in a session the AI car and the Spawn Car row share ONE spawned car per
		 * player (the session's limit): a new one replaces the last. In single
		 * player AI cars still pile up, as they always did. */
		int reuse = -1, slot;

		if (SandboxInSession())
		{
			if (SandboxSession().spawnLimit <= 0)
			{
				SandboxSay("This session does not allow spawned cars");
				return;
			}

			reuse = SandboxRemoveOwnSpawn(&gSandboxSpawnedCar);
		}

		slot = SandboxFreeSpawnSlot(reuse);

		if (slot < 0)
		{
			SandboxSay("No free car slot to spawn into");
			return;
		}

		pNewCar = &car_data[slot];

		if (SandboxInSession())
			gSandboxSpawnedCar = slot;
	}

	direction = pc->hd.direction;

	if (gSandboxSpawnMode == 1 && !SandboxInSession())
	{
		/* teleport-in: the new car spawns at the player's position and the
		 * player is warped inside — the chosen AI routine takes over */
		pos[0] = pc->hd.where.t[0];
		pos[1] = pc->hd.where.t[1];
		pos[2] = pc->hd.where.t[2];

		/* extraData must carry the palette: InitCar's CIV_AI branch
		 * force-resets ap.palette = 0 when extraData is NULL */
		if (gSandboxAIMode == 0)
		{
			memset(&civDat, 0, sizeof(civDat));
			civDat.palette = (u_char)gSandboxAIParam;
		}

		InitCar(pNewCar, direction, &pos, CONTROL_TYPE_CIV_AI, gSandboxAIModel,
			gSandboxAIMode == 0 ? gSandboxAIParam : 0,
			gSandboxAIMode == 0 ? (char*)&civDat : NULL);

		ChangePedPlayerToCar(0, pNewCar);
		PingOutCar(pc);

		if (gSandboxAIMode == 0)
			InitCivState(pNewCar, NULL);
		else if (gSandboxAIMode == 1)
			InitCopState(pNewCar, NULL);
		else
			InitLead(pNewCar);

		return;
	}

	pos[0] = pc->hd.where.t[0] + FIXEDH(RSIN(direction) * 2500);
	pos[1] = pc->hd.where.t[1];
	pos[2] = pc->hd.where.t[2] + FIXEDH(RCOS(direction) * 2500);

	control = (gSandboxAIMode == 1) ? CONTROL_TYPE_PURSUER_AI
		: (gSandboxAIMode == 2) ? CONTROL_TYPE_LEAD_AI
		: CONTROL_TYPE_CIV_AI;

	if (gSandboxAIMode == 0)
	{
		memset(&civDat, 0, sizeof(civDat));
		civDat.palette = (u_char)gSandboxAIParam;
	}

	InitCar(pNewCar, direction, &pos, (u_char)control, gSandboxAIModel,
		gSandboxAIMode == 0 ? gSandboxAIParam : 0,
		gSandboxAIMode == 0 ? (char*)&civDat : NULL);

	/* mode-specific parameters applied after the init */
	if (gSandboxAIMode == 1)
		pNewCar->ai.p.desiredSpeed = (short)gSandboxAIParam;
	else if (gSandboxAIMode == 2)
		pNewCar->ai.l.roadPosition = gSandboxAIParam;
}

/* WHICH ROWS A SESSION TURNS OFF, and why -- the one list both the press and the
 * left/right paths consult. NULL = the row works. Single player: everything. */
static const char* SandboxRowBlocked(int page, int cursor)
{
	JER_SESSQ_STATE_ARGS q = SandboxSession();
	int cheats;

	if (!q.active)
		return NULL;

	cheats = q.cheatsAllowed;

	switch (page)
	{
	case SBX_PAGE_MAIN:
		if (cursor == 3 || cursor == 5)		/* Cheats page, Teleport to Map */
			return cheats ? NULL : "The host has not allowed cheats";
		break;

	case SBX_PAGE_VEHICLE:
		if (cursor == 0 || cursor == 2 || cursor == 3 || cursor == 5)	/* Repair, Damage, Felony, Tune */
			return cheats ? NULL : "The host has not allowed cheats";
		break;

	case SBX_PAGE_CHEATS:
	case SBX_PAGE_TUNE:
		return cheats ? NULL : "The host has not allowed cheats";

	case SBX_PAGE_WORLD:
		if (cursor == 2)
			return "Auto-retry is off in multiplayer";
		return cheats ? NULL : "The host has not allowed cheats";

	case SBX_PAGE_SPAWN:
		if (cursor == 0)
			return "Teleport In is off in multiplayer: use Vehicle Options";
		if (cursor == 4)
			return "Objects are not shared in multiplayer yet";
		break;

	case SBX_PAGE_AICAR:
		if (cursor == 3)
			return "Teleport In is off in multiplayer: use Vehicle Options";
		break;
	}

	return NULL;
}

static void SandboxMenuDoAction(int page, int cursor)
{
	CAR_DATA* pc = SandboxPlayerCar();
	const char* blocked = SandboxRowBlocked(page, cursor);

	if (blocked != NULL)
	{
		SandboxSay(blocked);
		return;
	}

	switch (page)
	{
	case SBX_PAGE_MAIN:
		switch (cursor)
		{
		case 0: gSandboxPage = SBX_PAGE_VEHICLE; gSandboxCursor = 0; gSandboxSubPage = 0; break;
		case 1:
			SandboxSpawnPageEnter(pc);
			break;
		case 2: gSandboxPage = SBX_PAGE_WORLD; gSandboxCursor = 0; gSandboxSubPage = 0; break;
		case 3: gSandboxPage = SBX_PAGE_CHEATS; gSandboxCursor = 0; gSandboxSubPage = 0; break;
		case 4:
			/* toggle whether START opens the sandbox overlay instead of the
			 * engine pause menu (persisted via the JERICHO config API) */
			gSandboxReplacePause ^= 1;
			jer_config_set_bool("sandbox", "replace_pause", gSandboxReplacePause);
			break;
		case 5:
			/* close the overlay and open the fullscreen map teleport (the
			 * world keeps running; the map hook takes over the pad) */
			SandboxMenuClose();
			SandboxTeleportStart(NULL, 0);
			break;
		case 6:
			/* close the sandbox overlay and open the normal pause menu */
			SandboxMenuClose();
			ShowPauseMenu(PAUSEMODE_PAUSE);
			break;
		case 7: SandboxMenuClose(); break;
		}
		break;

	case SBX_PAGE_VEHICLE:
		switch (cursor)
		{
		case 0: SandboxMenuRepair(); break;
#if defined(_DEBUG) || defined(DEBUG_OPTIONS)
		case 1: SetRightWayUp(1); break;
#else
		case 1: break;	/* debug-only action in Release builds */
#endif
		case 2: gSandboxAdjust = 1; gNoDamage = 0; break;	/* Set Damage — switch the no-damage protection off so it sticks */
		case 3: gSandboxAdjust = 1; break;				/* Set Felony */
		case 4: SandboxSetPlayerAiMode((g_PlayerControlMode + 1) & 3); break;
		case 5:	/* Tune Car — edit a private cosmetic copy of this car */
			if (pc != NULL)
			{
				SandboxTuneEnter();
				gSandboxPage = SBX_PAGE_TUNE;
				gSandboxCursor = 0;
				gSandboxSubPage = 0;
			}
			break;
		}
		break;

	case SBX_PAGE_SPAWN:
		switch (cursor)
		{
		case 0: gSandboxSpawnMode ^= 1; break;	/* spawn position */
		case 1: break;				/* source city -- cycled with L/R */
		case 2: break;				/* car         -- cycled with L/R */
		case 3:
			/* spawn the car the two rows above name, clean, in the player's palette.
			 * It goes through the load handshake first: a car from another city (Driver
			 * 1's included) is not in this level's lump until carhacks' import has put
			 * it there, and building a slot that holds nothing is the crash this menu
			 * used to be able to invite. */
			SandboxSpawnSelectedCar(pc);
			break;
		case 4:
			SandboxMenuBuildObjectList();
			gSandboxObjectPage = 0;
			gSandboxObjectCursor = 0;
			gSandboxPage = SBX_PAGE_OBJECTS;
			break;
		case 5:
			gSandboxPage = SBX_PAGE_AICAR;
			gSandboxCursor = 0;
			gSandboxSubPage = 0;
			break;
		}
		break;

	case SBX_PAGE_CHEATS:
		switch (cursor)
		{
		case 0: ActiveCheats.cheat3 ^= 1; break;	/* invincibility */
		case 1: ActiveCheats.cheat4 ^= 1; break;	/* immunity */
		case 2: ActiveCheats.cheat10 ^= 1; break;	/* secret car */
		case 3: ActiveCheats.cheat12 ^= 1; break;	/* play as Jericho */
		case 4: ActiveCheats.cheat13 ^= 1; break;	/* mini cars */
		case 5:	/* bonus cars */
		{
			int on = !(ActiveCheats.cheat5 | ActiveCheats.cheat6 |
				ActiveCheats.cheat7 | ActiveCheats.cheat8);

			ActiveCheats.cheat5 = (u_char)on;
			ActiveCheats.cheat6 = (u_char)on;
			ActiveCheats.cheat7 = (u_char)on;
			ActiveCheats.cheat8 = (u_char)on;
			break;
		}
		case 6: gNoDamage ^= 1; break;	/* Buddha mode */
		case 7: SandboxMenuUnlockAll(); break;
		default: gSandboxPage = SBX_PAGE_MAIN; gSandboxCursor = 0; gSandboxSubPage = 0; break;
		}
		break;

	case SBX_PAGE_AICAR:
		switch (cursor)
		{
		case 3: gSandboxSpawnMode ^= 1; break;	/* spawn position */
		case 4: SandboxSpawnAICar(); break;
		case 5: SandboxMenuRemoveAICars(); break;
		case 6: SandboxSpawnPageEnter(SandboxPlayerCar()); break;
		default: break;	/* items 0-2 adjust via left/right */
		}
		break;

	default:
		break;
	}

	(void)pc;
}

/* left/right adjust for the current page + cursor. Shared by the edge
 * press and the hold-to-repeat path. */
static void SandboxAdjustItem(int dir)
{
	CAR_DATA* pc = SandboxPlayerCar();
	const char* blocked = SandboxRowBlocked(gSandboxPage, gSandboxCursor);

	if (blocked != NULL)
	{
		/* only the rows that DO something on left/right speak up */
		if (gSandboxPage == SBX_PAGE_TUNE || gSandboxAdjust ||
			(gSandboxPage == SBX_PAGE_AICAR && gSandboxCursor == 3))
			SandboxSay(blocked);
		gSandboxAdjust = 0;
		return;
	}

	if (gSandboxPage == SBX_PAGE_TUNE)
	{
		SandboxTuneAdjust(pc, gSandboxCursor, dir);
		return;
	}

	if (gSandboxPage == SBX_PAGE_AICAR && gSandboxCursor <= 3)
	{
		switch (gSandboxCursor)
		{
		case 0:
			gSandboxAIModel += dir;

			if (gSandboxAIModel < 0)
				gSandboxAIModel = MAX_CAR_RESIDENT_MODELS - 1;
			else if (gSandboxAIModel >= MAX_CAR_RESIDENT_MODELS)
				gSandboxAIModel = 0;
			break;

		case 1:
			gSandboxAIMode = (gSandboxAIMode + dir + 3) % 3;
			break;

		case 2:
		{
			int maxParam = (gSandboxAIMode == 0) ? 7
				: (gSandboxAIMode == 1) ? 2048 : 1024;
			int minParam = 0;
			int stepSize = (gSandboxAIMode == 0) ? 1 : 64;	/* palette is 0..7 */

			gSandboxAIParam += dir * stepSize;

			if (gSandboxAIParam < minParam)
				gSandboxAIParam = maxParam;
			else if (gSandboxAIParam > maxParam)
				gSandboxAIParam = minParam;
			break;
		}

		case 3:	/* spawn position */
			gSandboxSpawnMode ^= 1;
			break;
		}

		return;
	}

	if (gSandboxPage == SBX_PAGE_SPAWN && gSandboxCursor == 1)
	{
		/* source city: cycle the list, and bring that city's cars with it. The cycle
		 * starts from the city actually in use, which is the level's own until the
		 * player picks one. */
		if (gSandboxCityCount > 0)
		{
			int active = SandboxActiveCity();
			int idx = 0, i;

			for (i = 0; i < gSandboxCityCount; i++)
			{
				if (gSandboxCities[i] == active)
					idx = i;
			}

			idx = (idx + dir + gSandboxCityCount) % gSandboxCityCount;
			gSandboxCity = gSandboxCities[idx];	/* an explicit pick from here on */
		}

		gSandboxCarIdx = 0;
		SandboxCarListRefresh();	/* the new city brings its own cars */
		return;
	}

	if (gSandboxPage == SBX_PAGE_SPAWN && gSandboxCursor == 2)
	{
		/* car: cycle this city's list (left/right) */
		if (gSandboxCarCount > 0)
		{
			gSandboxCarIdx = (gSandboxCarIdx + dir + gSandboxCarCount) % gSandboxCarCount;
			SandboxCarListCommit();
		}

		return;
	}

	if (gSandboxPage == SBX_PAGE_VEHICLE && gSandboxCursor == 4)
	{
		/* Player AI Mode cycles on either direction */
		SandboxSetPlayerAiMode((g_PlayerControlMode + 1) & 3);
		return;
	}

	if (!gSandboxAdjust)
		return;

	if (gSandboxPage == SBX_PAGE_VEHICLE && gSandboxCursor == 2)
	{
		int nd;

		if (pc != NULL)
		{
			nd = pc->totalDamage + dir * 512;

			if (nd < 0)
				nd = 0;
			else if (nd > 65535)
				nd = 65535;

			pc->totalDamage = (u_short)nd;
		}

		return;
	}

	if (gSandboxPage == SBX_PAGE_VEHICLE && gSandboxCursor == 3)
	{
		SandboxMenuSetFelony(dir * 64);
		return;
	}

	if (gSandboxPage == SBX_PAGE_WORLD && gSandboxCursor == 0)
	{
		if (dir < 0)
		{
			if (gTimeOfDay > TIME_DAWN)
			{
				gTimeOfDay--;
				wantedTimeOfDay = gTimeOfDay;
				LoadSky();
			}
		}
		else if (gTimeOfDay < TIME_NIGHT)
		{
			gTimeOfDay++;
			wantedTimeOfDay = gTimeOfDay;
			LoadSky();
		}

		return;
	}

	if (gSandboxPage == SBX_PAGE_WORLD && gSandboxCursor == 1)
	{
		if (dir < 0)
		{
			if (gWeather > WEATHER_NONE)
				gWeather--;
		}
		else if (gWeather < WEATHER_WET)
			gWeather++;

		wantedWeather = gWeather;
	}

	if (gSandboxPage == SBX_PAGE_WORLD && gSandboxCursor == 2)
	{
		/* Auto-Retry Game Over: restart the game mode when it fails */
		gSandboxAutoRetry ^= 1;
		jer_config_set_bool("sandbox", "auto_retry", gSandboxAutoRetry);
	}
}

/* pad input for the overlay menu (world keeps running underneath) */
static void SandboxMenuInput(int padnew)
{
	int pageCount;
	int itemCount;

	/* ignore the pad for a couple of frames after opening — the press that
	 * selected 'Sandbox Menu' in the pause menu must not also navigate */
	if (gSandboxInputDebounce > 0)
	{
		gSandboxInputDebounce--;
		return;
	}
	if (gSandboxPage == SBX_PAGE_TUNE)
	{
		/* tuning page: left/right adjust (via SandboxAdjustItem below),
		 * up/down move (generic navigation), cross/triangle exits back to
		 * the vehicle page and restores the shared cosmetics */
		CAR_DATA* pc = SandboxPlayerCar();

		if (gSandboxTunedActive == 0 && pc != NULL)
			SandboxTuneEnter();	/* belt: entered some other way */

		if (padnew & (MPAD_CROSS | MPAD_TRIANGLE))
		{
			/* leave the tuned cosmetics in place — they persist this session */
			gSandboxPage = SBX_PAGE_VEHICLE;
			gSandboxCursor = 0;
			gSandboxSubPage = 0;
			return;
		}
	}
	if (gSandboxPage == SBX_PAGE_OBJECTS)
	{
		/* object list: L1/R1 flip pages, up/down/left/right move, cross spawns */
		int pageSize = 12;

		if (padnew & MPAD_L1)
		{
			if (gSandboxObjectPage > 0)
			{
				gSandboxObjectPage--;
				gSandboxObjectCursor = gSandboxObjectPage * pageSize;
			}
		}

		if (padnew & MPAD_R1)
		{
			if ((gSandboxObjectPage + 1) * pageSize < gSandboxObjectCount)
			{
				gSandboxObjectPage++;
				gSandboxObjectCursor = gSandboxObjectPage * pageSize;
			}
		}

		if (padnew & MPAD_TRIANGLE)
		{
			SandboxSpawnPageEnter(SandboxPlayerCar());
			return;
		}

		if (padnew & (MPAD_D_UP | MPAD_D_LEFT))
		{
			if (gSandboxObjectCursor > gSandboxObjectPage * pageSize)
				gSandboxObjectCursor--;
		}

		if (padnew & (MPAD_D_DOWN | MPAD_D_RIGHT))
		{
			int pageEnd = gSandboxObjectPage * pageSize + pageSize;

			if (gSandboxObjectCursor < gSandboxObjectCount - 1 && gSandboxObjectCursor < pageEnd - 1)
				gSandboxObjectCursor++;
		}

		if (padnew & MPAD_CROSS)
		{
			int idx = gSandboxObjectIdx[gSandboxObjectCursor];
			int modelIdx = FindModelIdxWithName(smashable[idx].name);

			/* never feed a missing model (FindModelIdxWithName returns -1)
			 * into the object spawner — cop.type would become 0xFFFF and the
			 * sprite draw would index modelpointers out of bounds */
			if (modelIdx >= 0 && modelIdx < MAX_MODEL_SLOTS)
				SandboxSpawnObject(modelIdx);
		}

		return;
	}

	/* left/right edge: adjust the current item (Tune, AI-car params, the
	 * SET items, the AI-mode cycle) */
	if (padnew & (MPAD_D_LEFT | MPAD_D_RIGHT))
		SandboxAdjustItem((padnew & MPAD_D_LEFT) ? -1 : 1);

	/* page navigation: L1/R1 flip this page's sub-pages (the main page has
	 * 8 items now, so it paginates like the submenus), then cycle the
	 * category pages from a single-page submenu; Triangle goes back
	 * (closes from the main page) */
	if (padnew & MPAD_TRIANGLE)
	{
		if (gSandboxPage == SBX_PAGE_MAIN)
		{
			SandboxMenuClose();
			return;
		}

		gSandboxPage = SBX_PAGE_MAIN;
		gSandboxCursor = 0;
		gSandboxSubPage = 0;
		return;
	}

	if (padnew & (MPAD_L1 | MPAD_R1))
	{
		int subPageCount = SandboxPageCount(gSandboxPage);

		if (subPageCount > 1)
		{
			if (padnew & MPAD_L1)
			{
				if (gSandboxSubPage > 0)
					gSandboxSubPage--;
			}
			else if (gSandboxSubPage < subPageCount - 1)
				gSandboxSubPage++;

			gSandboxCursor = SandboxPageVisibleStart(gSandboxPage);
		}
		else
		{
			pageCount = SBX_PAGE_OBJECTS - SBX_PAGE_VEHICLE;	/* 4 submenus */

			if (padnew & MPAD_L1)
				gSandboxPage = SBX_PAGE_VEHICLE + ((gSandboxPage - SBX_PAGE_VEHICLE - 1 + pageCount) % pageCount);
			else
				gSandboxPage = SBX_PAGE_VEHICLE + ((gSandboxPage - SBX_PAGE_VEHICLE + 1) % pageCount);

			gSandboxCursor = 0;
			gSandboxSubPage = 0;
		}

		return;
	}

	itemCount = SandboxPageVisibleCount(gSandboxPage);
	{
		int start = SandboxPageVisibleStart(gSandboxPage);

		if (padnew & MPAD_D_UP)
		{
			if (gSandboxCursor > start)
				gSandboxCursor--;
			else
				gSandboxCursor = start + itemCount - 1;
		}

		if (padnew & MPAD_D_DOWN)
		{
			if (gSandboxCursor < start + itemCount - 1)
				gSandboxCursor++;
			else
				gSandboxCursor = start;
		}
	}

	if (padnew & MPAD_CROSS)
		SandboxMenuDoAction(gSandboxPage, gSandboxCursor);

	/* hold-to-repeat: a held left/right starts repeating after ~1s and the
	 * interval shrinks (8 -> 6 -> 4 -> 2 frames) so big value swings are
	 * fast. Uses the pad's held (level) state, not the edge. */
	{
		int heldLeft = Pads[0].mapped & MPAD_D_LEFT;
		int heldRight = Pads[0].mapped & MPAD_D_RIGHT;
		int dir = heldLeft ? -1 : (heldRight ? 1 : 0);

		if (dir != 0)
		{
			if (gSandboxHoldDir == dir)
				gSandboxHoldFrames++;
			else
			{
				gSandboxHoldDir = dir;
				gSandboxHoldFrames = 0;
				gSandboxHoldInterval = 8;
			}

			if (gSandboxHoldFrames > 60)
			{
				if (gSandboxHoldFrames > 180)
					gSandboxHoldInterval = 2;
				else if (gSandboxHoldFrames > 120)
					gSandboxHoldInterval = 4;
				else if (gSandboxHoldFrames > 90)
					gSandboxHoldInterval = 6;

				if (gSandboxHoldFrames % gSandboxHoldInterval == 0)
					SandboxAdjustItem(dir);
			}
		}
		else
		{
			gSandboxHoldDir = 0;
			gSandboxHoldFrames = 0;
		}
	}
}

/* ------------------------------------------------------------------ */
/* Game-start hook: the level (re)launched — the sandbox menu must not   */
/* carry over, and the pad/HUD state must be restored                  */
/* ------------------------------------------------------------------ */

static int SandboxOnGameStart(void* userdata, void* args)
{
	(void)userdata;
	(void)args;

	if (gSandboxMenuOpen)
	{
		gSandboxMenuOpen = 0;
		gSandboxAdjust = 0;
		gSandboxInputDebounce = 0;
		gStopPadReads = 0;

		SandboxTuneRestore();

		/* bring the map + damage/felony bars back */
		gShowMap = gSandboxSavedShowMap;
		gDoOverlays = gSandboxSavedDoOverlays;
	}

	/* A new level means a new set of cars: the level's own differ, and an import from
	 * before it may no longer be there. The pick goes back to FOLLOWING the level --
	 * see SandboxActiveCity for why it must not be resolved to a city here. */
	gSandboxCity = SBX_CITY_NATIVE;
	SandboxCarSourceRefresh();

	/* a new level has none of our cars in it */
	gSandboxSpawnedCar = -1;

	/* new level = new session: drop the pristine-cosmetics cache and the
	 * multiplier so the next tune session starts from the level's values */
	memset(gSandboxOrigValid, 0, sizeof(gSandboxOrigValid));
	gSandboxTuneMult = 1;

	return JER_RESULT_CONTINUE;
}

/* camera look hook: while the sandbox AI is at the wheel, suppress the
 * stock L2/R2 look so stray pad bits can't flick the camera view */
static int SandboxOnCameraLook(void* userdata, void* args)
{
	JER_ARGS_CAMERA_LOOK* look = (JER_ARGS_CAMERA_LOOK*)args;
	static int announced = 0;

	(void)userdata;

	if (g_PlayerControlMode != 0)
	{
		look->suppress = 1;

		/* Say so ONCE per suppression: this takes look-left/right AND
		 * look-back (R3) away for as long as the AI mode is not Manual, which
		 * is impossible to tell from the driver's seat. It used to be reachable
		 * by a single handbrake press (the engine cycled the mode, now gated
		 * behind JERICHO_HANDBRAKE_AIMODE) and it failed silently. */
		if (!announced)
		{
			announced = 1;

			jer_log("[sandbox] look suppressed: Player AI mode %d owns the camera "
				"(L2/R2/R3 look is off until the mode is Manual)\n", g_PlayerControlMode);
		}
	}
	else
	{
		announced = 0;
	}

	return JER_RESULT_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* Frame hook: no-damage + sandbox-menu input                          */
/* ------------------------------------------------------------------ */

/* TEST LEVER -- inert unless SANDBOX_TEST_SPAWN=<frames>[,<city>[,<model>]].
 *
 * Drives the Spawn Car path with no pad: after <frames> frames with the player in a
 * car, it makes the named car resident and builds it, exactly as the menu row does
 * (SandboxCarMakeResident -> SandboxSpawnCarModel). That handshake is the half that
 * can fail quietly, and the menu needs a human at a pad, so without this it would
 * only ever be looked at by hand.
 *
 * <city> defaults to -1 (this level). <model> defaults to the first car the spawn
 * page would offer for that city. */
static void SandboxTestSpawnTick(void)
{
	/* city/model/wait are STATIC on purpose: this runs once per frame and the parse
	 * below happens only on the first call, so automatics would be back at their
	 * initialisers on every later call -- which is how this lever once spawned "this
	 * level" whatever city it had been asked for. */
	static int armed, reached, waited, wait, spawned, gap;
	static int city = SBX_CITY_NATIVE, model = -1;
	const char* s;
	CAR_DATA* pc;
	char work[64];
	char* p;

	if (!armed)
	{
		s = getenv("SANDBOX_TEST_SPAWN");

		if (s == NULL || *s == '\0')
			return;

		armed = 1;
		snprintf(work, sizeof(work), "%s", s);

		p = strchr(work, ',');

		if (p != NULL)
		{
			*p++ = '\0';
			city = atoi(p);

			p = strchr(p, ',');

			if (p != NULL)
				model = atoi(p + 1);
		}

		wait = atoi(work);

		jer_log("[sandbox] test: SANDBOX_TEST_SPAWN=%s armed (%d frame(s), city %d model %d)\n",
			s, wait, city, model);
	}

	if (spawned >= 2)
		return;

	pc = SandboxPlayerCar();

	if (pc == NULL)
		return;

	if (!reached)
	{
		if (++waited < wait)
			return;

		reached = 1;

		/* Dump what EVERY offered city now lists, so "a foreign city says no cars" is
		 * a log line rather than a memory. This runs once the level is up, because the
		 * per-city roster tables are built with the level. */
		{
			int c, keep = gSandboxCity;

			for (c = 0; c < gSandboxCityCount; c++)
			{
				gSandboxCity = gSandboxCities[c];
				SandboxCarListRefresh();
			}

			gSandboxCity = keep;
		}

		/* Point the page at the pick the lever was given, then spawn through the SAME
		 * path the Spawn Car row uses -- so what is under test is the menu's behaviour
		 * and not a second implementation of it. */
		gSandboxCity = (city >= 0 && city < CITY_COUNT) ? city : SandboxLevelCity();
		gSandboxCarIdx = 0;

		SandboxCarListRefresh();

		if (model >= 0 && gSandboxCarCount > 0)
		{
			int i;

			for (i = 0; i < gSandboxCarCount; i++)
			{
				if (gSandboxCarModels[i] == model)
				{
					gSandboxCarIdx = i;
					break;
				}
			}

			if (i >= gSandboxCarCount)
				jer_log("[sandbox] test: %s does not list model %d - using the first car\n",
					SandboxCityName(gSandboxCity), model);
		}

		SandboxCarListCommit();
	}

	if (spawned > 0 && ++gap < 40)
		return;				/* let the last one settle */

	jer_log("[sandbox] test: spawn %d from %s, pick %d/%d (model %d)\n",
		spawned + 1, SandboxCityName(gSandboxCity), gSandboxCarIdx + 1, gSandboxCarCount,
		(gSandboxCarCount > 0) ? gSandboxCarModels[gSandboxCarIdx] : -1);

	SandboxSpawnSelectedCar(pc);

	++spawned;
	gap = 0;

	jer_log("[sandbox] test: spawn %d -> car_data %d\n", spawned, gSandboxSpawnedCar);
}

static int SandboxOnFrame(void* userdata, void* args)
{
	CAR_DATA* playerCar;
	int z;

	(void)userdata;
	(void)args;

	gFrameCount++;

	/* OFF OUTSIDE TAKE A RIDE: nothing below runs, and an overlay left open (a
	 * session changing mode under it) is closed */
	if (!SandboxAllowed())
	{
		if (gSandboxMenuOpen)
			SandboxMenuClose();
		return JER_RESULT_CONTINUE;
	}

	/* the host can turn cheats off mid-session: Buddha mode goes with them */
	if (gNoDamage && !SandboxCheatsOk())
		gNoDamage = 0;

	SandboxTestSpawnTick();

	if (gSandboxMenuOpen)
		SandboxMenuInput(Pads[0].mapnew);

	if (gNoDamage && player[0].playerCarId >= 0)
	{
		playerCar = &car_data[player[0].playerCarId];

		/* undo the frame's damage: keep the body pristine */
		playerCar->totalDamage = 0;
		playerCar->ap.needsDenting = 0;

		for (z = 0; z < 6; z++)
			playerCar->ap.damage[z] = 0;
	}

	/* Player Traffic-AI: drive like a player learning the car — keep a pace
	 * above the traffic, but let the cornering demand (how hard the AI has
	 * to steer) pull the pace back, so the car's own handling — not the
	 * walls — decides how fast a turn can be taken. The engine rewrites
	 * maxSpeed to the road's limit (56/97/138) whenever the civ state
	 * re-inits; only then is the base recaptured, so the boost never
	 * compounds on itself. */
	if (g_PlayerControlMode == 1)
	{
		CAR_DATA* pc = SandboxPlayerCar();

		if (pc != NULL && pc->controlType == CONTROL_TYPE_CIV_AI)
		{
			int steer = pc->wheel_angle;		/* 0..maxSteer (512) */
			if (steer < 0)
				steer = -steer;

			if (pc->ai.c.maxSpeed == 56 || pc->ai.c.maxSpeed == 97 || pc->ai.c.maxSpeed == 138)
				gSandboxAIRoadLimit = pc->ai.c.maxSpeed;

			/* a confident pace: a quarter over the road's traffic limit */
			pc->ai.c.maxSpeed = gSandboxAIRoadLimit + gSandboxAIRoadLimit / 4;

			/* back off as the steering demand climbs: straight roads keep
			 * the boosted pace, a full-lock corner halves it */
			pc->ai.c.maxSpeed -= (pc->ai.c.maxSpeed * steer) / (2 * 512);

			if (pc->ai.c.maxSpeed < 0)
				pc->ai.c.maxSpeed = 0;
		}
	}

	/* Auto-Retry: when the game is over, restart the game mode immediately
	 * instead of sitting on the failed/finished screen — same exit the
	 * 'Retry Mission' / 'Play Again' items trigger (MENU_QUIT_RESTART) */
	if (gSandboxAutoRetry && !SandboxInSession())
	{
		extern MR_MISSION Mission;

		/* mission failure: restart as soon as the game-over flow starts */
		if (Mission.gameover_delay != -1 && Mission.gameover_mode == PAUSEMODE_GAMEOVER)
			EndGame(GAMEMODE_RESTART);

		/* any game-over / finished pause screen (chase, driving game,
		 * take-a-ride...): auto-confirm the restart */
		if (gDrawPauseMenus && gMissionCompletionState == PAUSEMODE_GAMEOVER)
			PauseReturnValue = MENU_QUIT_RESTART;
	}

	return JER_RESULT_CONTINUE;
}

/* sandbox menu text: scaled HQ font so much more fits per page */
#define SBX_TEXT_SCALE 0.20f
#define SBX_LINE 9		/* line step in PSX pixels */

static void SandboxPrint(int x, int y, const char* text)
{
	PrintStringHiresScaled((char*)text, x, y, SBX_TEXT_SCALE);
}

/* HQ font metrics (defined in pres.c) — used to centre the scaled title */
struct FONT_QUAD
{
	float x0, y0, s0, t0;
	float x1, y1, s1, t1;
};
extern void GetHiresBakedQuadScaled(int char_index, float* xpos, float* ypos, struct FONT_QUAD* q, float scale);

/* print a scaled line centred on the 320-wide viewport */
static void SandboxPrintCentred(int y, const char* text)
{
	const char* p = text;
	struct FONT_QUAD q;
	float fx = 0.0f;
	float fy = 0.0f;
	u_char chr;

	while ((chr = (u_char)*p++) != 0)
	{
		if (chr >= 128 && chr <= 138)
			fx += 24.0f * SBX_TEXT_SCALE;
		else
			GetHiresBakedQuadScaled((chr >= 32 && chr < 128 || chr > 138) ? chr : '?', &fx, &fy, &q, SBX_TEXT_SCALE);
	}

	SandboxPrint((int)(160.0f - fx * 0.5f), y, text);
}

/* semi-transparent panel behind the whole sandbox overlay (same style as the
 * pause menu's box: dark, half-transparent). A centered box capped at ~66%
 * of the screen height, at OT level 3 so it draws behind the menu text. */
static void SandboxDrawPanel(void)
{
	POLY_F4* poly;

	poly = (POLY_F4*)current->primptr;

	setPolyF4(poly);

	/* centered on the 320-wide PSX viewport; vertically centered too (the
	 * 240-tall screen, capped at ~66% height) */
	poly->x0 = 30;
	poly->y0 = 42;
	poly->x1 = 290;
	poly->y1 = 42;
	poly->x2 = 30;
	poly->y2 = 198;
	poly->x3 = 290;
	poly->y3 = 198;

	poly->r0 = 6;
	poly->g0 = 6;
	poly->b0 = 6;

	setSemiTrans(poly, 1);

	addPrim(current->ot + 3, poly);
	current->primptr += sizeof(POLY_F4);
}

/* ------------------------------------------------------------------ */
/* Preview: the player's car, drawn with the FINAL geometry            */
/* (crumple-deformed verts + damage UVs) and a turntable camera,       */
/* straight into the display buffer like the pause menu                */
/* ------------------------------------------------------------------ */

/* the common 'draw a 3D model in HUD space' helper. Callers say WHAT
 * (a MODEL*, or a CAR_DATA* for a palette'd/damaged car — pass one, NULL
 * the other), WHERE (the target screen point) and HOW BIG (target pixels
 * + the model's extent). It computes the auto-centred view-space position,
 * the spinning turntable, draws into the private OT (spliced over the
 * world, under the menu text), and — for preview cars — calculates the
 * vehicle lights (a preview car lives OUTSIDE car_data, so the per-frame
 * FX loop never lit it). */
/* measure a model's actual vertex bbox: the extent (largest X/Y span)
 * and the Y center offset. The model ORIGIN is rarely the visual center
 * (the head model pivots at the neck and hangs down), so the auto-centre
 * must offset by it or the preview lands off-target. */
static void SandboxModelBBox(MODEL* model, int* centerY, int* extent)
{
	SVECTOR* verts = GET_MODEL_DATA(SVECTOR, model, vertices);
	int n = model->num_vertices;
	int i;
	int minY = 32767;
	int maxY = -32768;
	int minX = 32767;
	int maxX = -32768;

	*centerY = 0;
	*extent = 90;

	if (verts == NULL || n <= 0)
		return;

	for (i = 0; i < n; i++)
	{
		if (verts[i].vx < minX) minX = verts[i].vx;
		if (verts[i].vx > maxX) maxX = verts[i].vx;
		if (verts[i].vy < minY) minY = verts[i].vy;
		if (verts[i].vy > maxY) maxY = verts[i].vy;
	}

	*extent = (maxX - minX) > (maxY - minY) ? (maxX - minX) : (maxY - minY);
	*centerY = (minY + maxY) / 2;
}

static void SandboxDrawHudModel(MODEL* model, CAR_DATA* car, int screenX, int screenY, int targetPixels, int extent, int scratch)
{
	MATRIX turntable;
	VECTOR pos;
	OTTYPE* savedOt;
	int z;
	int angle;

	if (extent < 16)
		extent = 16;
	if (targetPixels < 8)
		targetPixels = 8;

	z = (256 * extent) / targetPixels;

	if (z < 512)
		z = 512;

	pos.vx = ((screenX - 160) * z) / 256;
	pos.vy = -((screenY - 120) * z) / 256;	/* view Y is up */
	pos.vz = z;

	InitMatrix(turntable);
	angle = (gFrameCount * 24) & 4095;
	RotMatrixY(angle, &turntable);

	savedOt = current->ot;

	ClearOTagR((u_long*)gSandboxPreviewOt, 2048);
	current->ot = gSandboxPreviewOt;

	if (car != NULL)
	{
		CAR_MODEL* CarModelPtr = &NewCarModel[car->ap.model];

		if (scratch)
		{
			/* clean geometry + zeroed damage UVs (the spawn target).
			 * NOTE: the preview car's LIGHT POLYS are not calculated here —
			 * the scratch car is outside car_data, so AddNightLights would
			 * position its polys from the zeroed hd.where (the world
			 * origin) and smear them across the screen. The headlight/brake
			 * polys are skipped. */
			SVECTOR* cleanVerts = GET_MODEL_DATA(SVECTOR, gCarCleanModelPtr[car->ap.model], vertices);

			CarModelPtr->vlist = cleanVerts;
			CarModelPtr->nlist = cleanVerts;

			/* ...but the BODY must still be lit, or the preview draws flat
			 * and washed out next to the world's own cars. Borrow a dump
			 * key and run the engine's own bake -- see
			 * SandboxLightScratchPreview. */
			SandboxLightScratchPreview(car, CarModelPtr);

			gTempCarUVPtr = gSandboxCleanUv;
		}
		else
		{
			/* the player's car with its final (crumpled) geometry */
			CarModelPtr->vlist = gTempCarVertDump[car->id];
			CarModelPtr->nlist = gTempCarVertDump[car->id];
			gTempCarUVPtr = gTempHDCarUVDump[car->id];
		}

		DrawCarObject(CarModelPtr, &turntable, &pos, car->ap.palette, car, 1);

		/* the wheels are skipped for the scratch car: CAR_INDEX() derives
		 * the slot from cp - car_data, and the scratch static is not in
		 * car_data (a wild index into the wheel-rotation arrays) */
		if (!scratch)
			DrawCarWheels(car, &turntable, &pos, 0);
	}
	else
	{
		/* the GTE is already set to the turntable + view-space trans;
		 * RenderModel skips its matrix setup */
		gte_SetRotMatrix(&turntable);
		gte_SetTransVector(&pos);
		RenderModel(model, NULL, NULL, 0, PLOT_NO_CULL, 1, 0);
	}

	current->ot = savedOt;

	/* Splice the private OT into the main chain at bucket 0 — the NEAREST
	 * layer: the world (any depth) and the panel (bucket 3) draw before
	 * it, so the model can never sit behind world geometry. The main
	 * entry points at the preview's HEAD (entry 2047 — ClearOTagR threads
	 * i -> i-1, so the head is the far end, drawn first), and the TAIL
	 * (entry 0) carries on into the ORIGINAL bucket-0 chain (the menu
	 * text, captured BEFORE the splice overwrites the entry) so the
	 * labels render on top — and the walk never loops. */
	{
		OTTYPE* textChain = (OTTYPE*)getaddr(&savedOt[0]);

		setaddr(&savedOt[0], &gSandboxPreviewOt[2047]);
		setaddr(&gSandboxPreviewOt[0], textChain);
	}
}

static void SandboxDrawPreview(void)
{
	CAR_DATA* cp = NULL;
	CAR_MODEL* CarModelPtr;
	MODEL* model = NULL;
	MATRIX turntable;
	VECTOR pos;
	OTTYPE* savedOt;
	int angle;
	int scratch = 0;	/* 1 = the scratch car (clean model + palette) */

	/* The preview is persistent: while the sandbox menu is open, every page
	 * shows a spinning model — the player's car (final crumpled geometry),
	 * the player ped when on foot, the object/car the spawn pages will
	 * create (clean, in the chosen palette). Every lookup is bounds- and
	 * NULL-checked; an unsafe lookup simply skips the preview instead of
	 * drawing garbage. */
	if (gSandboxPage == SBX_PAGE_OBJECTS)
	{
		/* the selected spawn object */
		if (gSandboxObjectCursor >= 0 && gSandboxObjectCursor < gSandboxObjectCount)
		{
			int sIdx = gSandboxObjectIdx[gSandboxObjectCursor];
			int mIdx;

			if (sIdx >= 0 && sIdx < SBX_SMASHABLE_COUNT &&
				smashable[sIdx].name != NULL && smashable[sIdx].name[0] != 0)
			{
				mIdx = FindModelIdxWithName(smashable[sIdx].name);

				if (mIdx >= 0 && mIdx < MAX_MODEL_SLOTS)
					model = modelpointers[mIdx];
			}
		}

		if (model == NULL)
			return;
	}
	else if (gSandboxPage == SBX_PAGE_AICAR)
	{
		/* the AI car about to be spawned: model + chosen palette */
		if (JerCarSlotUsable(gSandboxAIModel))
		{
			SandboxPreviewScratchCar(gSandboxAIModel,
				gSandboxAIMode == 0 ? gSandboxAIParam : 0);
			cp = &gSandboxPreviewCar;
			scratch = 1;
		}
		else
			return;
	}
	else if (gSandboxPage == SBX_PAGE_SPAWN)
	{
		/* the car the Spawn Car button will create: the model selected with
		 * the Car ID item, clean, in the player's palette */
		CAR_DATA* pc = SandboxPlayerCar();
		int model = gSandboxSpawnModel;
		int palette = pc != NULL ? pc->ap.palette : 0;

		if (!JerCarSlotUsable(model))
			return;

		SandboxPreviewScratchCar(model, palette);
		cp = &gSandboxPreviewCar;
		scratch = 1;
	}
	else
	{
		cp = SandboxPlayerCar();

		if (cp == NULL)
		{
			/* on foot: the player ped's HEAD model (pmTannerModels[1];
			 * index 0 is the torso/hips) — the head reads best at a glance */
			model = pmTannerModels[1];

			if (model == NULL)
				return;
		}
	}

	/* WHAT/WHERE/HOW-BIG: hand the selection to the common HUD-model
	 * helper (auto-centre + turntable + lights + OT splice). The car
	 * preview sits centre-right inside the panel at ~72px; the head at
	 * ~44px. */
	{
		int extent = 90;		/* the head model ~90 units */
		int targetPixels = 44;

		if (cp != NULL && cp->ap.carCos != NULL)
		{
			/* the car's full extent: the collision box is the FULL box
			 * (the engine halves it for the half-lengths) */
			int hx = cp->ap.carCos->colBox.vx;
			int hy = cp->ap.carCos->colBox.vy;
			int hz = cp->ap.carCos->colBox.vz;

			extent = hx > hy ? (hx > hz ? hx : hz) : (hy > hz ? hy : hz);
			targetPixels = 72;	/* the car ~72px tall inside the panel */
		}

		if (cp != NULL)
			SandboxDrawHudModel(model, cp, 220, 112, targetPixels, extent, scratch);
		else
		{
			/* the ped head: measure its real bbox so the auto-centre lands on
			 * the head's VISUAL center (its origin is the neck pivot) */
			int centerY = 0;

			SandboxModelBBox(model, &centerY, &extent);
			SandboxDrawHudModel(model, NULL, 220, 112, 44, extent, 0);

			(void)centerY;
		}
	}
}

static int SandboxOnDrawOverlay(void* userdata, void* args)
{
	int i;
	char text[64];
	CAR_DATA* pc;

	(void)userdata;

	/* the overlay draws ONLY while the menu is open — the DRAW_OVERLAY
	 * hook fires every frame, so without this gate the menu text and the
	 * live preview would render over the game constantly and never go
	 * away (the close button only flips gSandboxMenuOpen) */
	if (!gSandboxMenuOpen)
		return JER_RESULT_CONTINUE;

	/* the semi-transparent shadow backdrop behind the whole overlay */
	SandboxDrawPanel();

	pc = SandboxPlayerCar();

	if (gSandboxPage == SBX_PAGE_OBJECTS)
	{
		SandboxDrawPreview();
		return JER_RESULT_CONTINUE;
	}

	/* header + current-vehicle readouts (mockup: model / damage / felony /
	 * AI mode), shown on the main page so it reads as a status block */
	SetTextColour(255, 255, 0);
	sprintf(text, "%s", gSandboxPageTitles[gSandboxPage]);
	SandboxPrintCentred(50, text);

	if (pc != NULL)
	{
		sprintf(text, "Car %d", pc->ap.model);
		SetTextColour(255, 255, 255);
		SandboxPrint(34, 60, text);

		sprintf(text, "DAMAGE: %d", pc->totalDamage);
		SandboxPrint(34, 69, text);

		sprintf(text, "FELONY: %d", pc->felonyRating);
		SandboxPrint(34, 78, text);

		sprintf(text, "AI: %s",
			g_PlayerControlMode == 1 ? "Traffic" :
			g_PlayerControlMode == 2 ? "Cop" :
			g_PlayerControlMode == 3 ? "Lead" : "Manual");
		SandboxPrint(34, 87, text);
	}
	else
	{
		SandboxPrint(34, 60, "(on foot)");
	}

	/* items */
	{
		int itemCount = SandboxPageVisibleCount(gSandboxPage);
		int start = SandboxPageVisibleStart(gSandboxPage);

		for (i = 0; i < itemCount; i++)
		{
			int idx = start + i;
			const char* label;

			if (gSandboxPage == SBX_PAGE_CHEATS)
				label = SandboxCheatLabel(idx);
			else if (gSandboxPage == SBX_PAGE_VEHICLE)
				label = SandboxVehicleLabel(idx);
			else if (gSandboxPage == SBX_PAGE_AICAR)
				label = SandboxAICarLabel(idx);
			else if (gSandboxPage == SBX_PAGE_SPAWN)
				label = SandboxSpawnLabel(idx);
			else if (gSandboxPage == SBX_PAGE_TUNE)
				label = SandboxTuneLabel(idx);
			else
				label = SandboxMenuItemLabel(gSandboxPage, idx);

			sprintf(text, "%s %s", idx == gSandboxCursor ? ">" : " ", label);

			if (idx == gSandboxCursor)
				SetTextColour(gSandboxAdjust ? 0 : 255, 255, gSandboxAdjust ? 255 : 0);
			else
				SetTextColour(255, 255, 255);

			SandboxPrint(34, 98 + i * SBX_LINE, text);
		}

		int subPages = SandboxPageCount(gSandboxPage);

		if (gSandboxPage != SBX_PAGE_MAIN || subPages > 1)
		{
			if (subPages > 1)
			{
				if (gSandboxPage == SBX_PAGE_MAIN)
					sprintf(text, "(L1/R1: page %d/%d, Triangle: close)", gSandboxSubPage + 1, subPages);
				else
					sprintf(text, "(L1/R1: page %d/%d, Triangle: back)", gSandboxSubPage + 1, subPages);
			}
			else
				sprintf(text, "(L1/R1: menu page %d/5, Triangle: back)", gSandboxPage - SBX_PAGE_VEHICLE + 1);

			SetTextColour(180, 180, 180);
			SandboxPrint(34, 98 + itemCount * SBX_LINE + 4, text);
		}
	}

	SandboxDrawPreview();
	return JER_RESULT_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* Pause-menu hook: the 'Sandbox Menu' item                           */
/* ------------------------------------------------------------------ */

/* open the sandbox overlay: hide the HUD, grab the pad, run the world */
static void SandboxOpenOverlay(void)
{
	gSandboxSavedShowMap = gShowMap;
	gSandboxSavedDoOverlays = gDoOverlays;
	gShowMap = 0;
	gDoOverlays = 0;

	gSandboxMenuOpen = 1;
	gSandboxInputDebounce = 4;
	gSandboxPage = 0;
	gSandboxSubPage = 0;
	gSandboxCursor = 0;
	gSandboxAdjust = 0;
	gStopPadReads = 1;	/* the pad drives the menu, not the car */
}

static int SandboxOnPauseMenu(void* userdata, void* args)
{
	JER_ARGS_PAUSE_MENU* jerArgs = (JER_ARGS_PAUSE_MENU*)args;

	(void)userdata;

	if (jerArgs->action == JER_PAUSE_SANDBOX_GET_LABEL)
	{
		jerArgs->result = SandboxAllowed() ? (void*)"Sandbox Menu" : NULL;
		return JER_RESULT_CONTINUE;
	}

	/* outside Take a Ride the sandbox claims nothing: START is the game's own */
	if (!SandboxAllowed())
		return JER_RESULT_CONTINUE;

	/* START pressed: when "replace pause menu" is on, open the overlay
	 * instead of the engine pause (claimed with JER_RESULT_STOP so the
	 * engine pause never opens) */
	if (jerArgs->action == JER_PAUSE_OPEN)
	{
		if (gSandboxReplacePause)
		{
			SandboxOpenOverlay();
			return JER_RESULT_STOP;
		}

		return JER_RESULT_CONTINUE;
	}

	if (jerArgs->action == JER_PAUSE_SANDBOX_OPEN)
	{
		SandboxOpenOverlay();

		return JER_RESULT_STOP;	/* claim the press: unpause + world runs */
	}

	return JER_RESULT_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* Pause menu item — opens the Sandbox overlay. Registered via         */
/* jer_pause_menu.h, so nothing is hardcoded into the game's pause.    */
/* ------------------------------------------------------------------ */

static int SandboxActivateMenu(void* userdata, int direction)
{
	JER_ARGS_PAUSE_MENU jerArgs;

	(void)userdata;
	(void)direction;

	jerArgs.action = JER_PAUSE_SANDBOX_OPEN;
	jerArgs.result = NULL;
	jerArgs.value = 0;

	/* if the overlay opened (module claimed the event), unpause so the
	 * world keeps running; otherwise stay in the pause menu */
	if (gCtx->jer_fire(gCtx, JER_EVENT_PAUSE_MENU, &jerArgs) == JER_RESULT_STOP)
		return JER_PAUSE_QUIT_CONTINUE;

	return JER_PAUSE_QUIT_NONE;
}

/* the rows are labelled each time the pause opens: an empty label hides the row,
 * and a page with every row hidden is left out (jer_pause_menu.h), so outside
 * Take a Ride there is no Sandbox page at all */
static void SandboxLabelOpen(void* userdata, char* out, int max)
{
	(void)userdata;
	snprintf(out, max, "%s", SandboxAllowed() ? "Open Sandbox Menu" : "");
}

static void SandboxLabelTeleport(void* userdata, char* out, int max)
{
	(void)userdata;
	snprintf(out, max, "%s", (SandboxAllowed() && SandboxCheatsOk()) ? "Teleport to Map" : "");
}

static const JER_PAUSE_MENU_ITEM SandboxMenuItems[] =
{
	{ NULL, SandboxLabelOpen, SandboxActivateMenu, NULL, NULL, 0 },
	{ NULL, SandboxLabelTeleport, SandboxTeleportStart, NULL, NULL, 0 },
};

static const JER_PAUSE_MENU SandboxPauseMenu =
{ "Sandbox", SandboxMenuItems, 2 };

/* ------------------------------------------------------------------ */
/* Map teleport: opens the fullscreen map, moves a cursor, teleports   */
/* the player car to the nearest road under the cursor.                */
/* ------------------------------------------------------------------ */

static int gSandboxTeleportActive;	/* cursor mode on the map */
static int gSandboxTpCursorX;		/* cursor offset from screen centre (px) */
static int gSandboxTpCursorZ;
static int gSandboxMapHandledFrame;	/* dedupe the two per-frame INPUT hooks */
static int gSandboxTpStartFrame;	/* frame the teleport mode started (debounce) */

/* the game's road network is baked into the region BSP: RoadInCell is the
 * node query, so find the nearest road by sampling expanding rings around
 * the target until one lands on a road surface */
static int SandboxNearestRoad(const VECTOR* from, VECTOR* out)
{
	static const int RING_DX[8] = { 1, 1, 0, -1, -1, -1, 0, 1 };
	static const int RING_DZ[8] = { 0, 1, 1, 1, 0, -1, -1, -1 };
	int r, i;

	for (r = 0; r <= 2000; r += 50)
	{
		for (i = 0; i < 8; i++)
		{
			VECTOR p;
			int diag = (RING_DX[i] != 0 && RING_DZ[i] != 0);
			int d = diag ? (r * 7) / 10 : r;

			p.vx = from->vx + RING_DX[i] * d;
			p.vz = from->vz + RING_DZ[i] * d;
			p.vy = from->vy;

			if (RoadInCell(&p))
			{
				*out = p;
				return 1;
			}
		}
	}

	return 0;
}

static void SandboxTeleportToCursor(void)
{
	CAR_DATA* pc = SandboxPlayerCar();
	VECTOR cursorPos;
	VECTOR road;
	VECTOR ground;
	LONGVECTOR4 pos;
	int scale;

	if (pc == NULL)
		return;

	scale = FullscreenMapScale();

	/* cursor offset (screen px from centre) -> world offset: the fullscreen
	 * map is unrotated and drawn at `scale` world units per px; screen down
	 * is -Z */
	cursorPos.vx = pc->hd.where.t[0] + gSandboxTpCursorX * scale;
	cursorPos.vz = pc->hd.where.t[2] - gSandboxTpCursorZ * scale;
	cursorPos.vy = pc->hd.where.t[1];

	if (!SandboxNearestRoad(&cursorPos, &road))
		return;

	/* Land the car on the road the same way InitCar does. SPOOL THE DESTINATION
	 * FIRST: MapHeight answers 0 for a point whose region is not resident, so
	 * teleporting to a spot the player is not standing in used to drop the car at
	 * ground 0 -- into the void. This is the same trap as any other hop. */
	jer_map_spool_to(road.vx, road.vz);

	ground.vx = road.vx;
	ground.vz = road.vz;
	ground.vy = 100;

	pos[0] = road.vx;
	pos[1] = MapHeight(&ground) - pc->ap.carCos->wheelDisp[0].vy;
	pos[2] = road.vz;
	pos[3] = 0;

	pc->hd.where.t[0] = pos[0];
	pc->hd.where.t[1] = pos[1];
	pc->hd.where.t[2] = pos[2];

	InitCarPhysics(pc, &pos, pc->hd.direction);

	/* back to the game, driving */
	gShowMap = 0;
	gSandboxTeleportActive = 0;
	PauseReturnValue = MENU_QUIT_CONTINUE;
}

static void SandboxDrawTeleportCursor(void)
{
	POLY_F4* poly;
	int cx = 160 + gSandboxTpCursorX;
	int cz = 128 + gSandboxTpCursorZ;
	char buf[64];

	/* crosshair: two thin bars. Both go into the NEAREST OT bucket (0) —
	 * the map tiles/compass/targets draw at bucket 1+ or immediate, so
	 * without this the cursor would sit under them. */
	poly = (POLY_F4*)current->primptr;
	setPolyF4(poly);
	poly->x0 = cx - 10; poly->y0 = cz - 1;
	poly->x1 = cx + 10; poly->y1 = cz - 1;
	poly->x2 = cx - 10; poly->y2 = cz + 1;
	poly->x3 = cx + 10; poly->y3 = cz + 1;
	poly->r0 = 128; poly->g0 = 255; poly->b0 = 128;
	addPrim(current->ot, poly);
	current->primptr += sizeof(POLY_F4);

	poly = (POLY_F4*)current->primptr;
	setPolyF4(poly);
	poly->x0 = cx - 1; poly->y0 = cz - 10;
	poly->x1 = cx + 1; poly->y1 = cz - 10;
	poly->x2 = cx - 1; poly->y2 = cz + 10;
	poly->x3 = cx + 1; poly->y3 = cz + 10;
	poly->r0 = 128; poly->g0 = 255; poly->b0 = 128;
	addPrim(current->ot, poly);
	current->primptr += sizeof(POLY_F4);

	snprintf(buf, sizeof(buf), "Teleport: X=%d Z=%d   O = go   /\\ = cancel", gSandboxTpCursorX, gSandboxTpCursorZ);
	SandboxPrint(8, 6, buf);
}

static int SandboxOnMap(void* userdata, void* args)
{
	JER_ARGS_MAP* a = (JER_ARGS_MAP*)args;
	extern int FrameCnt;
	extern int gUseRotatedMap;
	extern int map_x_shift;
	extern int map_z_shift;

	(void)userdata;

	if (a->action == JER_MAP_ACTION_DRAWN)
	{
		if (gSandboxTeleportActive && gShowMap)
			SandboxDrawTeleportCursor();

		return JER_RESULT_CONTINUE;
	}

	/* INPUT — fired twice per frame (pause loop + map draw): dedupe */
	if (!gSandboxTeleportActive || !gShowMap)
	{
		gSandboxTeleportActive = 0;
		return JER_RESULT_CONTINUE;
	}

	/* keep the map unrotated + un-scrolled so the cursor maps 1:1. Runs on
	 * every INPUT call (even the deduped second one) so an R1 press inside
	 * DrawFullscreenMap can't leave the map rotated for a frame. */
	gUseRotatedMap = 0;
	map_x_shift = 0;
	map_z_shift = 0;

	if (gSandboxMapHandledFrame == FrameCnt)
		return JER_RESULT_STOP;

	gSandboxMapHandledFrame = FrameCnt;

	/* the frame the mode just started: the pause-menu CROSS that selected
	 * "Teleport to Map" is still in dirnew — swallow it so we don't
	 * instantly teleport to the map centre */
	if (FrameCnt == gSandboxTpStartFrame)
		return JER_RESULT_STOP;

	/* cursor movement: held d-pad, 8 px/frame (matches the map scroll) */
	if (Pads[0].direct & MPAD_D_LEFT) gSandboxTpCursorX -= 8;
	if (Pads[0].direct & MPAD_D_RIGHT) gSandboxTpCursorX += 8;
	if (Pads[0].direct & MPAD_D_UP) gSandboxTpCursorZ -= 8;
	if (Pads[0].direct & MPAD_D_DOWN) gSandboxTpCursorZ += 8;

	if (gSandboxTpCursorX < -160) gSandboxTpCursorX = -160;
	if (gSandboxTpCursorX > 160) gSandboxTpCursorX = 160;
	if (gSandboxTpCursorZ < -128) gSandboxTpCursorZ = -128;
	if (gSandboxTpCursorZ > 128) gSandboxTpCursorZ = 128;

	/* CROSS = teleport to the nearest road under the cursor */
	if (Pads[0].dirnew & MPAD_CROSS)
	{
		SandboxTeleportToCursor();
		return JER_RESULT_STOP;
	}

	/* TRIANGLE = cancel */
	if (Pads[0].dirnew & MPAD_TRIANGLE)
	{
		gShowMap = 0;
		gSandboxTeleportActive = 0;
		return JER_RESULT_STOP;
	}

	return JER_RESULT_STOP;	/* claim while active: no map scroll / close */
}

static int SandboxTeleportStart(void* userdata, int direction)
{
	extern int FrameCnt;

	(void)userdata;
	(void)direction;

	gSandboxTpCursorX = 0;
	gSandboxTpCursorZ = 0;
	gSandboxTeleportActive = 1;
	gSandboxTpStartFrame = FrameCnt;
	gShowMap = 1;	/* open the fullscreen map; the cursor takes over */

	return JER_PAUSE_QUIT_NONE;
}

/* ------------------------------------------------------------------ */
/* Custom event: firing SANDBOX_CUSTOM_TOGGLE flips no-damage          */
/* ------------------------------------------------------------------ */

static int SandboxOnToggle(void* userdata, void* args)
{
	(void)userdata;
	(void)args;

	gNoDamage ^= 1;

	gCtx->jer_log(gCtx, "[sandbox] no-damage %s\n", gNoDamage ? "ON" : "OFF");
	return JER_RESULT_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* Module entry                                                        */
/* ------------------------------------------------------------------ */

JER_MODULE_ENTRY(jer_module_sandbox_entry)(JERICHO_CONTEXT* ctx)
{
	gCtx = ctx;
	gNoDamage = 0;	/* the Buddha-mode no-damage toggle must be OFF by default:
			   the frame hook otherwise zeroes the player car's damage
			   EVERY frame, which reads as default invulnerability in a
			   car. It is only applied once the player toggles it in the
			   sandbox menu (or fires the toggle event). */

	/* persisted setting: does START open the sandbox overlay? */
	gSandboxReplacePause = jer_config_get_bool("sandbox", "replace_pause", 0);
	gSandboxAutoRetry = jer_config_get_bool("sandbox", "auto_retry", 0);

	/* the sandbox must never default to opening: clear a stale persisted
	 * flag once so START opens the engine pause, not this overlay */
	jer_config_set_bool("sandbox", "replace_pause", gSandboxReplacePause);
	jer_config_set_bool("sandbox", "auto_retry", gSandboxAutoRetry);

	ctx->jer_register_module(ctx,
		"sandbox",			/* id */
		"Sandbox",			/* name */
		"0.2.0",			/* version */
		"DeepSeek",			/* author */
		"Demo package: no-damage, time-scale (world-step override), and the Sandbox Menu overlay.",	/* description */
		"",					/* dependencies */
		JERICHO_SDK_VERSION);	/* SDK this module was built against */

	gOriginalStepSim = (void (*)(void))jer_get_override(JER_OVERRIDE_SLOT_STEP_SIM);
	ctx->jer_override(ctx, JER_OVERRIDE_SLOT_STEP_SIM, (void*)SandboxStepSim);

	ctx->jer_register_hook(ctx, JER_EVENT_FRAME, SandboxOnFrame, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_CAMERA_LOOK, SandboxOnCameraLook, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_GAME_START, SandboxOnGameStart, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_DRAW_OVERLAY, SandboxOnDrawOverlay, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_PAUSE_MENU, SandboxOnPauseMenu, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_MAP, SandboxOnMap, NULL, 0);
	ctx->jer_register_hook(ctx, SANDBOX_CUSTOM_TOGGLE, SandboxOnToggle, NULL, 0);

	/* pause menu: provided by this module, not hardcoded in the game */
	jer_pause_menu_register(&SandboxPauseMenu);

	ctx->jer_log(ctx, "[sandbox] registered — no-damage ON, time-scale 1.0x\n");
}
