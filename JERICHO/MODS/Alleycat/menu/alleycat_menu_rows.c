/*
 * alleycat_menu_rows.c -- how a row behaves. See alleycat_menu_priv.h.
 *
 * Every row writes its value straight to Alleycat.ini through jer_config, so a
 * change survives a reload and the .ini always shows the live state.
 */

#include "alleycat_menu_priv.h"
#include "behavior/alleycat_behavior.h"

#include "jer_config.h"
#include "jer_net.h"	/* jer_net_is_active: the target row only exists in a session */

#include <stdio.h>

/* steer_trace when the row is switched on with Cross: the rate the stats tool
 * suggests (tools/alleycat_steer_stats.py) */
#define ALLEYCAT_TRACE_DEFAULT	3
#define ALLEYCAT_TRACE_MAX		30

static void AlleycatSetInt(const char* key, int* field, int value)
{
	*field = value;
	jer_config_set_int("Alleycat", key, value);
}

static int AlleycatClamp(int v, int lo, int hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

/* ------------------------------------------------------------------ */
/* a number, a switch                                                   */
/* ------------------------------------------------------------------ */

void AlleycatMenuLabelInt(void* ud, char* out, int max)
{
	const ALLEYCAT_MENU_INT* r = (const ALLEYCAT_MENU_INT*)ud;

	if (r->zeroText != NULL && *r->field == 0)
		snprintf(out, max, "%s: %s", r->label, r->zeroText);
	else
		snprintf(out, max, "%s: %d%s", r->label, *r->field, r->suffix != NULL ? r->suffix : "");
}

/* Cross steps forward, like right: a row you cannot nudge down by accident */
int AlleycatMenuActInt(void* ud, int dir)
{
	const ALLEYCAT_MENU_INT* r = (const ALLEYCAT_MENU_INT*)ud;

	AlleycatSetInt(r->key, r->field, AlleycatClamp(*r->field + (dir < 0 ? -r->step : r->step), r->lo, r->hi));

	return JER_PAUSE_QUIT_NONE;
}

void AlleycatMenuLabelToggle(void* ud, char* out, int max)
{
	const ALLEYCAT_MENU_TOGGLE* r = (const ALLEYCAT_MENU_TOGGLE*)ud;

	snprintf(out, max, "%s: %s", r->label,
		*r->field ? (r->onText != NULL ? r->onText : "On") : (r->offText != NULL ? r->offText : "Off"));
}

int AlleycatMenuActToggle(void* ud, int dir)
{
	const ALLEYCAT_MENU_TOGGLE* r = (const ALLEYCAT_MENU_TOGGLE*)ud;

	(void)dir;
	AlleycatSetInt(r->key, r->field, !*r->field);

	return JER_PAUSE_QUIT_NONE;
}

/* ------------------------------------------------------------------ */
/* behavior                                                             */
/* ------------------------------------------------------------------ */

static int AlleycatBehaviorIndex(void)
{
	int i, n = AlleycatBehaviorCount();

	for (i = 0; i < n; i++)
	{
		if (AlleycatBehaviorIdAt(i) == gAlleycat.mode)
			return i;
	}

	return 0;
}

void AlleycatMenuLabelBehavior(void* ud, char* out, int max)
{
	(void)ud;
	snprintf(out, max, "Behavior: < %s >", AlleycatBehaviorName(gAlleycat.mode));
}

int AlleycatMenuActBehavior(void* ud, int dir)
{
	int n = AlleycatBehaviorCount();
	int i = AlleycatBehaviorIndex() + (dir < 0 ? -1 : 1);	/* Cross steps forward */

	(void)ud;

	if (n <= 0)
		return JER_PAUSE_QUIT_NONE;

	i = (i % n + n) % n;
	AlleycatSetInt(ALLEYCAT_CFG_MODE, &gAlleycat.mode, AlleycatBehaviorIdAt(i));
	AlleycatLogState("menu");

	return JER_PAUSE_QUIT_NONE;
}

/* ------------------------------------------------------------------ */
/* debug                                                                */
/* ------------------------------------------------------------------ */

void AlleycatMenuLabelTrace(void* ud, char* out, int max)
{
	(void)ud;

	if (gAlleycat.steerTrace > 0)
		snprintf(out, max, "Steer trace: every %d frame%s", gAlleycat.steerTrace,
			gAlleycat.steerTrace == 1 ? "" : "s");
	else
		snprintf(out, max, "Steer trace: Off");
}

/* Cross switches it on at the stats tool's rate or off; left/right set the rate */
int AlleycatMenuActTrace(void* ud, int dir)
{
	int v;

	(void)ud;

	if (dir == 0)
		v = gAlleycat.steerTrace > 0 ? 0 : ALLEYCAT_TRACE_DEFAULT;
	else
		v = AlleycatClamp(gAlleycat.steerTrace + dir, 0, ALLEYCAT_TRACE_MAX);

	AlleycatSetInt(ALLEYCAT_CFG_STEER_TRACE, &gAlleycat.steerTrace, v);

	return JER_PAUSE_QUIT_NONE;
}

void AlleycatMenuLabelDump(void* ud, char* out, int max)
{
	(void)ud;
	snprintf(out, max, gAlleycat.dumpRequested ? "Dump road graph: queued" : "Dump road graph");
}

int AlleycatMenuActDump(void* ud, int dir)
{
	(void)ud; (void)dir;
	gAlleycat.dumpRequested = 1;	/* serviced by the frame hook once the game runs */
	return JER_PAUSE_QUIT_NONE;
}

/* ------------------------------------------------------------------ */
/* Evade's odd ones, and the readouts                                   */
/* ------------------------------------------------------------------ */

/* 352 and up is the engine's own lock (alleycat.h ALLEYCAT_CFG_MAX_STEER), i.e. no cap */
void AlleycatMenuLabelMaxSteer(void* ud, char* out, int max)
{
	(void)ud;

	if (gAlleycat.maxSteer >= 352)
		snprintf(out, max, "Max steer: no cap");
	else
		snprintf(out, max, "Max steer: %d", gAlleycat.maxSteer);
}

int AlleycatMenuActMaxSteer(void* ud, int dir)
{
	int v = gAlleycat.maxSteer >= 352 ? 352 : gAlleycat.maxSteer;

	(void)ud;
	v = AlleycatClamp(v + (dir < 0 ? -32 : 32), 64, 352);
	AlleycatSetInt(ALLEYCAT_CFG_MAX_STEER, &gAlleycat.maxSteer, v >= 352 ? 512 : v);	/* 512 = the shipped "no cap" */

	return JER_PAUSE_QUIT_NONE;
}

/* a readout: the limit of the road under the car, and the cruise Evade makes of it
 * (alleycat_evade.c: roadLimit * (100 + pace_pct) / 100) */
void AlleycatMenuLabelRoadLimit(void* ud, char* out, int max)
{
	(void)ud;
	snprintf(out, max, "Road limit: %d, cruise %d", gAlleycat.roadLimit,
		gAlleycat.roadLimit * (100 + gAlleycat.pacePct) / 100);
}

/* a readout: what the grip learner currently thinks of this car */
void AlleycatMenuLabelCarGrip(void* ud, char* out, int max)
{
	(void)ud;
	snprintf(out, max, "This car's grip: %d%%", gAlleycat.gripLearned);
}

void AlleycatMenuLabelDebugSteer(void* ud, char* out, int max)
{
	const char* dodge = "off";

	(void)ud;
	if (gAlleycat.dodgeBoxed)
		dodge = "BOXED";
	else if (gAlleycat.dodgeActive)
		dodge = gAlleycat.dodgeSide > 0 ? "right" : (gAlleycat.dodgeSide < 0 ? "left" : "active");

	snprintf(out, max, "Steer: diff %d  bias %d  dodge %s",
		gAlleycat.lastDiff, gAlleycat.lastBias, dodge);
}

void AlleycatMenuLabelDebugAim(void* ud, char* out, int max)
{
	(void)ud;
	snprintf(out, max, "Aim: dist %d  off %d  clip %d%%",
		gAlleycat.aimDist, gAlleycat.aimOff, gAlleycat.aimClip);
}

void AlleycatMenuLabelDebugViz(void* ud, char* out, int max)
{
	(void)ud;
	if (gAlleycat.roadBuilt)
		snprintf(out, max, "Viz: %d/512 lines  graph %d/%d",
			AlleycatVizLines(), gAlleycat.road.nodeCount, gAlleycat.road.edgeCount);
	else
		snprintf(out, max, "Viz: %d/512 lines  graph not built", AlleycatVizLines());
}

/* ------------------------------------------------------------------ */
/* driving feel: a five-step skill ladder over the tunables that already exist     */
/* ------------------------------------------------------------------ */

/* How hard it drives, in one row: a preset writes the five settings that decide it, and the
 * row reads "Custom" the moment any of them is changed by hand. Balanced is the defaults. */
typedef struct ALLEYCAT_FEEL
{
	const char*	name;
	int		speedScale, cornerG, slipLift, wheelLift, slipGain, lookAhead, maxSteer;
} ALLEYCAT_FEEL;

/* Calibrated five-step skill ladder (Balanced matches boot defaults in alleycat_config.c):
 *   - cornerG & speedScale progress smoothly (90-deg turn speeds ~36 -> 41 -> 45 -> 58 -> 64)
 *     so Novice never stalls near the stuck threshold and Inhuman does not overshoot 90-deg walls;
 *   - slipGain INCREASES with skill (40% -> 90%) so higher-slip drifts get stronger counter-steer;
 *   - base lookAhead tightens slightly as speed rises (1600 -> 1200) so `lookAhead + speed*8`
 *     stays in the ~2050..2400 sweet spot instead of twitching at 900 or cutting blocks at 2000;
 *   - maxSteer on Novice/Casual (288/320) sits below regular engine lock (352) on exact 32-unit
 *     menu stops, and wheelLift stays aligned to real regular/fast-steer lock ranges. */
static const ALLEYCAT_FEEL sFeels[] =
{
	/* name       speed g  slip  wheel gain  look steer   (Balanced is the defaults) */
	{ "Novice",    80,  2, 150,  220,  40,  1600, 288 },
	{ "Casual",    90,  2, 180,  280,  50,  1400, 320 },
	{ "Balanced", 100,  2, 220,  320,  60,  1400, 512 },
	{ "Expert",   105,  3, 270,  340,  80,  1200, 512 },
	{ "Inhuman",  115,  3, 330,  380,  90,  1200, 512 },
};

#define ALLEYCAT_FEEL_COUNT	((int)(sizeof(sFeels) / sizeof(sFeels[0])))

/* the preset the live settings match, or -1 for a mix */
static int AlleycatFeelIndex(void)
{
	int i;

	for (i = 0; i < ALLEYCAT_FEEL_COUNT; i++)
	{
		const ALLEYCAT_FEEL* f = &sFeels[i];

		if (gAlleycat.speedScale == f->speedScale && gAlleycat.cornerG == f->cornerG &&
		    gAlleycat.slipLift == f->slipLift && gAlleycat.wheelLift == f->wheelLift &&
		    gAlleycat.slipGain == f->slipGain && gAlleycat.lookAhead == f->lookAhead &&
		    gAlleycat.maxSteer == f->maxSteer)
			return i;
	}

	return -1;
}

void AlleycatMenuLabelFeel(void* ud, char* out, int max)
{
	int i = AlleycatFeelIndex();

	(void)ud;
	snprintf(out, max, "Skill: < %s >", i < 0 ? "Custom" : sFeels[i].name);
}

/* from Custom the next press starts at the first preset (the last, going back) */
int AlleycatMenuActFeel(void* ud, int dir)
{
	int i = AlleycatFeelIndex();
	const ALLEYCAT_FEEL* f;

	(void)ud;

	if (i < 0)
		i = dir < 0 ? 0 : ALLEYCAT_FEEL_COUNT - 1;

	i = ((i + (dir < 0 ? -1 : 1)) % ALLEYCAT_FEEL_COUNT + ALLEYCAT_FEEL_COUNT) % ALLEYCAT_FEEL_COUNT;
	f = &sFeels[i];

	AlleycatSetInt(ALLEYCAT_CFG_SPEED_SCALE, &gAlleycat.speedScale, f->speedScale);
	AlleycatSetInt(ALLEYCAT_CFG_CORNER_G, &gAlleycat.cornerG, f->cornerG);
	AlleycatSetInt(ALLEYCAT_CFG_SLIP_LIFT, &gAlleycat.slipLift, f->slipLift);
	AlleycatSetInt(ALLEYCAT_CFG_WHEEL_LIFT, &gAlleycat.wheelLift, f->wheelLift);
	AlleycatSetInt(ALLEYCAT_CFG_SLIP_GAIN, &gAlleycat.slipGain, f->slipGain);
	AlleycatSetInt(ALLEYCAT_CFG_LOOK_AHEAD, &gAlleycat.lookAhead, f->lookAhead);
	AlleycatSetInt(ALLEYCAT_CFG_MAX_STEER, &gAlleycat.maxSteer, f->maxSteer);

	return JER_PAUSE_QUIT_NONE;
}

/* ------------------------------------------------------------------ */
/* the target player, and Drive to                                      */
/* ------------------------------------------------------------------ */

/* the row exists only in a session (an empty label hides it, jer_pause_menu.h) */
void AlleycatMenuLabelTarget(void* ud, char* out, int max)
{
	(void)ud;

	if (!jer_net_is_active())
		out[0] = '\0';
	else
		AlleycatTargetLabel(out, max);
}

int AlleycatMenuActTarget(void* ud, int dir)
{
	(void)ud;
	AlleycatSetInt(ALLEYCAT_CFG_TARGET_PLAYER, &gAlleycat.targetPlayer, AlleycatTargetStep(dir));

	return JER_PAUSE_QUIT_NONE;
}

/* a readout: where it is going and how far */
void AlleycatMenuLabelDest(void* ud, char* out, int max)
{
	CAR_DATA* car = AlleycatOwnCar();

	(void)ud;

	if (!gAlleycat.destSet)
		snprintf(out, max, "Destination: none");
	else if (car == NULL)
		snprintf(out, max, "Destination: set");
	else
	{
		long long d2 = AlleycatDist2(gAlleycat.destX, gAlleycat.destZ, car->hd.where.t[0], car->hd.where.t[2]);
		int d = 0;

		while ((long long)d * d < d2 && d < 1000000)
			d += 100;

		snprintf(out, max, "Destination: %d away", d);
	}
}

int AlleycatMenuActDestCancel(void* ud, int dir)
{
	(void)ud; (void)dir;
	AlleycatDestCancel();

	return JER_PAUSE_QUIT_NONE;
}

int AlleycatMenuActClose(void* ud, int dir)
{
	(void)ud; (void)dir;
	return JER_PAUSE_QUIT_CONTINUE;
}

int AlleycatMenuActBack(void* ud, int dir)
{
	(void)ud; (void)dir;
	return JER_PAUSE_QUIT_BACKMENU;
}
