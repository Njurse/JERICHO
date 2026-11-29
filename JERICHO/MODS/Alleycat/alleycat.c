/*
 * alleycat.c -- module entry point for Alleycat.
 *
 * Registers the module and its engine hooks, and owns the shared state (gAlleycat).
 * Everything else lives in a part of its own - see the file map in
 * alleycat_internal.h:
 *
 *   alleycat_config.c    the tunables             alleycat_hud.c     the HUD corner
 *   alleycat_log.c       the log and the traces   alleycat_immune.c  immunity
 *   alleycat_menu*.c     the settings page        alleycat_viz.c     the debug drawing
 *   alleycat_drive*.c    the driver               alleycat_behavior.c the behaviors
 *
 * Driving is pad injection: the module produces a CAR_PAD_* bitmask in
 * JER_EVENT_CAR_PAD and the engine's own input path applies it, so the car stays
 * the player's own. See alleycat_drive.h.
 */

#include "alleycat_internal.h"
#include "alleycat_drive.h"
#include "alleycat_behavior.h"

#include "jer_config.h"
#include "jer_events.h"

#include "players.h"
#include "cars.h"
#include "pad.h"	/* CAR_PAD_* */
#include "dr2roads.h"	/* NumDriver2Straights/Curves/Junctions, for the graph log */

#if defined(_MSC_VER)
#include <intrin.h>	/* __rdtsc, for a per-run RNG seed */
#endif

#include <stdint.h>	/* uintptr_t, for the clock-less seed */
#include <stdio.h>
#include <string.h>

/* the single shared state */
ALLEYCAT_STATE gAlleycat;

/* how often (frames) the tunables are re-read from the config cache */
#define ALLEYCAT_CONFIG_REFRESH 30

/* ------------------------------------------------------------------ */
/* the engine road graph, built on demand                              */
/* ------------------------------------------------------------------ */

int AlleycatEnsureRoadGraph(void)
{
	if (gAlleycat.roadBuilt)
		return 1;

	if (!AlleycatMapWorldLoaded())
		return 0;

	if (!AlleycatRoadBuild(&gAlleycat.road))
		return 0;

	gAlleycat.roadBuilt = 1;

	/* the extractor's counts against what the engine says it holds: they must
	 * agree, or a surface kind is being misread */
	gAlleycat.ctx->jer_log(gAlleycat.ctx,
		"[Alleycat] road graph: nodes=%d edges=%d (straights=%d/%d curves=%d/%d junctions=%d/%d)%s\n",
		gAlleycat.road.nodeCount, gAlleycat.road.edgeCount,
		gAlleycat.road.straights, NumDriver2Straights,
		gAlleycat.road.curves, NumDriver2Curves,
		gAlleycat.road.junctions, NumDriver2Junctions,
		gAlleycat.road.truncated ? " TRUNCATED" : "");

	return 1;
}

/* ------------------------------------------------------------------ */
/* hooks                                                               */
/* ------------------------------------------------------------------ */

/* CAR_PAD: the engine is about to turn the player's pad into pedals/steering.
 * For the live player's car, replace the pad with the active behavior's. */
static int AlleycatOnCarPad(void* userdata, void* args)
{
	JER_ARGS_CAR_PAD* p = (JER_ARGS_CAR_PAD*)args;
	const ALLEYCAT_BEHAVIOR* b;
	CAR_DATA* car;
	unsigned int pad, inPad;

	(void)userdata;

	if (p == NULL || !gAlleycat.enabled)
		return JER_RESULT_CONTINUE;

	if (!p->live)
		return JER_RESULT_CONTINUE;	/* only the live player's own car */

	car = AlleycatOwnCar();

	if (car == NULL || (void*)car != p->car)
		return JER_RESULT_CONTINUE;

	/* The key that closed the settings page is still the page's until it is
	 * let go: without this, Cross on Close accelerated and Triangle left the car
	 * (or, as a handbrake edge, cycled the control mode) on the first frame back. */
	p->pad &= ~(int)AlleycatMenuPadMask();

	b = AlleycatBehaviorFor(gAlleycat.mode);

	if (b == NULL)
		return JER_RESULT_CONTINUE;	/* Manual */

	/* the wall-evasion handbrake is asked for fresh by this frame's tick: a
	 * behavior that returns early (no plan / no aim) must not inherit the last
	 * frame's request and sit there held at thrust 0 */
	gAlleycat.wantHandbrake = 0;

	inPad = (unsigned int)p->pad;	/* what the engine offered, kept for the pad probe */
	pad = b->tick(car);

	p->pad = (int)pad;
	/* Feed the engine a DIGITAL pad: steering from CAR_PAD_LEFT/RIGHT is only
	 * read when use_analogue == 0 (handling.c). Leaving the physical pad's
	 * analogue flag set is why the car accelerated but never turned. */
	p->padSteer = 0;
	p->useAnalogue = 0;

	/* steer_analog: the controller (alleycat_steer.c) asked for a wheel angle; hand the engine the stick
	 * that makes it. Emergency maneuvers (reverse burst, handbrake turn, wall brake) never set steerUse. */
	if (gAlleycat.steerUse)
	{
		p->padSteer = gAlleycat.steerS;
		p->useAnalogue = 1;
	}
	/* handled stays 0 for normal driving: the stock path turns the pad into
	 * pedals and steering, which is exactly the point - we feed it a synthetic
	 * pad. It is set to 1 only for the wall-evasion handbrake below. */

	/* Wall-evasion handbrake, applied through the HANDLED side door: setting the
	 * pad's HANDBRAKE bit would make handling.c cycle g_PlayerControlMode (its
	 * press edge does), handing the car to the engine's AI. Writing cp->handbrake
	 * with handled = 1 skips the stock block entirely, so the mode is untouched. */
	if (gAlleycat.wantHandbrake)
	{
		p->handled = 1;
		car->handbrake = 1;
		car->thrust = 0;
		car->wheelspin = 0;
	}

	AlleycatTraceSteer(car, inPad, pad);
	AlleycatNavTick(car, inPad, pad);

	return JER_RESULT_CONTINUE;
}

static int AlleycatOnFrame(void* userdata, void* args)
{
	(void)userdata;
	(void)args;

	gAlleycat.tick++;

	/* the menu reads the PHYSICAL pad, so it works while Alleycat drives */
	AlleycatMenuTick();

	/* a destination belongs to Drive to: change the behavior (the menu row, the ini) and it is gone */
	if (gAlleycat.destSet && gAlleycat.mode != ALLEYCAT_MODE_DRIVETO)
		AlleycatDestCancel();

	/* immunity: keep the wanted level at zero so no cop sirens chase the drive
	 * (the damage half is JER_EVENT_GET_BUDDHA, below) */
	if (AlleycatImmuneActive())
		AlleycatClearWanted();

	if (++gAlleycat.frame % ALLEYCAT_CONFIG_REFRESH == 0)
		AlleycatRefreshConfig();

	/* the road graph is valid only while a level is loaded; drop it between
	 * levels so it is rebuilt for the next one */
	if (!AlleycatMapWorldLoaded())
		gAlleycat.roadBuilt = 0;

	/* the road-graph layer needs the graph: build it once per level when that
	 * layer is on (it used to be built only by a dump, so the layer - on by
	 * default - never drew). A failed build retries twice a second, not every
	 * frame. */
	if (gAlleycat.enabled && gAlleycat.vizRoad && !gAlleycat.roadBuilt && (gAlleycat.tick % 15) == 0)
		AlleycatEnsureRoadGraph();

	/* a dump the menu or the config asked for. Handled before the enabled gate:
	 * asking for a graph is not a driving behavior. */
	if (gAlleycat.dumpRequested)
	{
		if (AlleycatEnsureRoadGraph() && AlleycatDumpRoadGraph(&gAlleycat.road))
			gAlleycat.ctx->jer_log(gAlleycat.ctx,
				"[Alleycat] wrote Alleycat_roadgraph.json/.obj (%d nodes, %d edges)\n",
				gAlleycat.road.nodeCount, gAlleycat.road.edgeCount);
		else
			gAlleycat.ctx->jer_log(gAlleycat.ctx, "[Alleycat] dump requested but no road data yet\n");

		gAlleycat.dumpRequested = 0;
	}

	/* dev only: the nav log, the fixed-route suite, the one-shot destination */
	if (gAlleycat.enabled)
		AlleycatNavFrame();

	/* the state line (on change only) and the HUD corner */
	AlleycatLogState("drive");
	AlleycatHudUpdate();

	AlleycatTraceDrive();

	return JER_RESULT_CONTINUE;
}

/* a per-run seed so the wander is not identical every launch (Random2 is
 * frame-deterministic). JER_EVENT_GAME_START carries the debug -seed. */
static unsigned int AlleycatSeedFromClock(void)
{
#if defined(_MSC_VER)
	return (unsigned int)__rdtsc();
#else
	static int marker;
	/* uintptr_t, not unsigned long: a pointer does not fit a 32-bit long on
	 * Win64 (mingw/clang refuse the cast) */
	return (unsigned int)(uintptr_t)&marker;
#endif
}

static int AlleycatOnGameStart(void* userdata, void* args)
{
	JER_ARGS_GAME_START* gs = (JER_ARGS_GAME_START*)args;
	unsigned int seed;

	(void)userdata;

	seed = (gs != NULL && gs->seed != 0) ? (unsigned int)gs->seed : AlleycatSeedFromClock();

	AlleycatRandSeed(seed);

	/* a new level: the plan, the goal and the stuck/feeler state all describe the
	 * last one (its coordinates, its heading), so start clean. The road graph
	 * belongs to the level too. */
	AlleycatDriveResetRun();
	AlleycatBehaviorResetRun();
	gAlleycat.roadBuilt = 0;
	AlleycatHudClear();
	AlleycatNavReset();

	gAlleycat.ctx->jer_log(gAlleycat.ctx, "[Alleycat] run seed = %u\n", seed);

	return JER_RESULT_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* module entry                                                        */
/* ------------------------------------------------------------------ */

JER_MODULE_ENTRY(jer_module_Alleycat_entry)(JERICHO_CONTEXT* ctx)
{
	memset(&gAlleycat, 0, sizeof(gAlleycat));
	gAlleycat.ctx = ctx;
	gAlleycat.roadLimit = 56;		/* civ_ai.c speedLimits[0], until Evade reads the road */
	gAlleycat.mapBuiltAt = -1;
	gAlleycat.prevDir = -1;	/* no last heading yet: the first frame has no yaw */
	gAlleycat.gripLearned = 100;	/* the learner starts from the configured grip */
	AlleycatRandSeed(0x12345678u);

	ctx->jer_register_module(ctx,
		"Alleycat",			/* id */
		"Alleycat",			/* name */
		"0.6.1",			/* version (= mod.toml) */
		"Nattdy",			/* author */
		"General-purpose AI driver for the player's car: A* pathfinding over a world-anchored grid, slip- and grip-aware driving, road-graph extraction, joyride, pursuit (follow or ram another player) and cop-evade behaviors, debug visualization and a pause-menu settings page.",	/* description */
		"",				/* dependencies */
		JERICHO_SDK_VERSION);		/* SDK this module was built against */

	AlleycatMigrateConfig();
	AlleycatRefreshConfig();
	AlleycatWriteConfigDefaults();
	AlleycatMenuRegister();

	ctx->jer_register_hook(ctx, JER_EVENT_CAR_PAD, AlleycatOnCarPad, &gAlleycat, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_FRAME, AlleycatOnFrame, &gAlleycat, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_GAME_START, AlleycatOnGameStart, &gAlleycat, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_GET_BUDDHA, AlleycatOnGetBuddha, &gAlleycat, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_DRAW_WORLD, AlleycatOnDrawWorld, &gAlleycat, 0);
	AlleycatMapPickRegister(ctx);
	AlleycatNavRegister(ctx);

	ctx->jer_log(ctx, "[Alleycat] registered - enabled=%d mode=%d (%s) immune=%d pace=%d pct\n",
		gAlleycat.enabled, gAlleycat.mode, AlleycatBehaviorName(gAlleycat.mode), gAlleycat.immune, gAlleycat.pacePct);
}

