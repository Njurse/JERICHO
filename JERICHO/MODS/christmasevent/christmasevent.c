/*
 * christmasevent.c — Christmas Event testbed. Step 1: falling snow.
 *
 * SDK-only DLL. Flakes live in a box around the camera and are drawn as
 * billboard cards from JER_EVENT_DRAW_WORLD. Camera position is captured from
 * JER_EVENT_CAMERA (same raw world frame the cards use). Y is inverted in this
 * engine: a smaller y is HIGHER, so falling = y increasing.
 */
#include "jericho.h"
#include "jer_events.h"
#include "jer_config.h"
#include "jer_pause_menu.h"

#include <string.h>
#include <math.h>


#include "jer_host_api.h"

/* Everything goes through the host API table (the exe exports only jer_host_api). */
static const JER_HOST_API* H;

static int cfgBool(const char* k, int d) { return H->config->get_bool("christmasevent", k, d); }
static int cfgInt(const char* k, int d) { return H->config->get_int("christmasevent", k, d); }

#define CE_ID		"christmasevent"
#define MAX_FLAKES	800
#define BOX_XZ		3000	/* half-width of the snow box around the camera */
#define BOX_UP		2200	/* how far above the camera flakes spawn */
#define BOX_DOWN	800	/* how far below the camera they die */
#define MAX_OBS		256
#define OBS_TOP_DEF	300	/* ASSUMED object height (units above ground): cell_scan boxes are 2D footprints only */

typedef struct { int x, y, z, vy, ph, gy, life; } FLAKE;	/* gy: cached ground y (-Y is up); life>0: settled puff */

static struct
{
	JERICHO_CONTEXT* ctx;
	int enabled, scenery, ice, grip, count, have, seeded, tick;
	int tintR, tintG, tintB;	/* snow-cover tint, palette steps (0,0,0 = neutral white) */
	int spray, spraySpeed;		/* tyre snow spray on/off, speed threshold */
	int sceneNow, cfgTick;		/* scenery flag as core sees it; handler call counter for ini refresh */
	int cx, cy, cz;
	int obsTop, nObs;
	int dn;	/* +1 / -1: sign of "down" in the y we draw in (ini: flip = 1 reverses) */
	JER_HOST_OBSTACLE obs[MAX_OBS];
	float obsC[MAX_OBS], obsS[MAX_OBS];
	unsigned seed;
	FLAKE f[MAX_FLAKES];
} S;

static int rnd(int n)
{
	S.seed = S.seed * 1664525u + 1013904223u;
	return (int)((S.seed >> 8) % (unsigned)n);
}

/* Is (x,z) inside any cached scenery footprint? */
static int insideObstacle(int x, int z)
{
	int i;
	for (i = 0; i < S.nObs; i++)
	{
		const JER_HOST_OBSTACLE* o = &S.obs[i];
		float dx = (float)(x - o->x), dz = (float)(z - o->z);
		float u = dx * S.obsC[i] - dz * S.obsS[i];	/* box x axis = (cos,-sin) */
		float v = dx * S.obsS[i] + dz * S.obsC[i];	/* box z axis = (sin, cos) */
		if (u > -o->halfX && u < o->halfX && v > -o->halfZ && v < o->halfZ)
			return 1;
	}
	return 0;
}

static void refreshObstacles(void)
{
	JER_VEC c = { S.cx, 0, S.cz, 0 };
	int i;

	if (H->car->size < sizeof(JER_HOST_CAR_API) || H->car->cell_scan == NULL) { S.nObs = 0; return; }
	S.nObs = H->car->cell_scan(&c, BOX_XZ, S.obs, MAX_OBS);
	if (S.nObs < 0) S.nObs = 0;
	if (S.nObs > MAX_OBS) S.nObs = MAX_OBS;
	for (i = 0; i < S.nObs; i++)
	{
		float t = (float)S.obs[i].theta * 6.2831853f / 4096.0f;
		S.obsC[i] = cosf(t);
		S.obsS[i] = sinf(t);
	}
}

static void respawn(FLAKE* f, int anyHeight)
{
	f->x = S.cx + rnd(BOX_XZ * 2) - BOX_XZ;
	f->z = S.cz + rnd(BOX_XZ * 2) - BOX_XZ;
	f->y = anyHeight ? S.cy - S.dn * BOX_UP + S.dn * rnd(BOX_UP + BOX_DOWN) : S.cy - S.dn * BOX_UP;
	f->vy = 14 + rnd(14);
	f->ph = rnd(4096);
	f->gy = S.cy + S.dn * BOX_DOWN;	/* until the first ground query */
	f->life = 0;
}

/* Ground height under a flake. MapHeight is positive-UP, the engine's y is -Y-UP,
 * so the ground sits at y = -MapHeight. Cheap guard: never trust a result that is
 * wildly off the camera (unloaded cell) - fall back to the camera-relative floor. */
static void queryGround(FLAKE* f)
{
	JER_VEC p = { f->x, 0, f->z, 0 };
	int gy = -S.dn * H->car->map_height(&p);

	if ((gy - S.cy) * S.dn > -200 && (gy - S.cy) * S.dn < 3000)
		f->gy = gy;
	else
		f->gy = S.cy + S.dn * BOX_DOWN;
}

static int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* Re-read the tint / spray keys (cheap; the core re-reads "scenery" the same way). */
static void loadTintSpray(void)
{
	S.tintR = clampInt(cfgInt("tint_r", 1), -8, 8);
	S.tintG = clampInt(cfgInt("tint_g", 0), -8, 8);
	S.tintB = clampInt(cfgInt("tint_b", -1), -8, 8);
	S.spray = cfgBool("spray", 1);
	S.spraySpeed = clampInt(cfgInt("spray_speed", 20), 0, 200);
	S.sceneNow = cfgBool("scenery", 1);
}

/* Pause menu -> Modules -> Christmas Event -> Snow: On/Off */
static void snowLabel(void* ud, char* out, int max)
{
	(void)ud;
	strncpy(out, S.enabled ? "Snow: ON" : "Snow: OFF", (size_t)max - 1);
	out[max - 1] = 0;
}

static int snowToggle(void* ud, int dir)
{
	(void)ud; (void)dir;
	S.enabled = !S.enabled;
	S.seeded = 0;
	H->config->set_bool(CE_ID, "snow", S.enabled);
	return JER_PAUSE_QUIT_NONE;
}

/* "Scenery snow" - the core reads this flag (draw.c/main.c, ~1/s) */
static void sceneLabel(void* ud, char* out, int max)
{
	(void)ud;
	strncpy(out, cfgBool("scenery", 1) ? "Scenery snow: ON" : "Scenery snow: OFF", (size_t)max - 1);
	out[max - 1] = 0;
}

static int sceneToggle(void* ud, int dir)
{
	(void)ud; (void)dir;
	S.scenery = !cfgBool("scenery", 1);
	H->config->set_bool(CE_ID, "scenery", S.scenery);
	return JER_PAUSE_QUIT_NONE;
}

/* "Icy roads" - scales front/rear tyre grip via JER_EVENT_CAR_FRICTION */
static void iceLabel(void* ud, char* out, int max)
{
	(void)ud;
	strncpy(out, S.ice ? "Icy roads: ON" : "Icy roads: OFF", (size_t)max - 1);
	out[max - 1] = 0;
}

static int iceToggle(void* ud, int dir)
{
	(void)ud; (void)dir;
	S.ice = !S.ice;
	H->config->set_bool(CE_ID, "ice", S.ice);
	return JER_PAUSE_QUIT_NONE;
}

/* "Tyre spray" - snow kicked up by the tyres (JER_EVENT_TYRE_FX) */
static void sprayLabel(void* ud, char* out, int max)
{
	(void)ud;
	strncpy(out, S.spray ? "Tyre spray: ON" : "Tyre spray: OFF", (size_t)max - 1);
	out[max - 1] = 0;
}

static int sprayToggle(void* ud, int dir)
{
	(void)ud; (void)dir;
	S.spray = !S.spray;
	H->config->set_bool(CE_ID, "spray", S.spray);
	return JER_PAUSE_QUIT_NONE;
}

static const JER_PAUSE_MENU_ITEM ceItems[] = {
	{ NULL, snowLabel, snowToggle, NULL, NULL, 0 },
	{ NULL, sceneLabel, sceneToggle, NULL, NULL, 0 },
	{ NULL, iceLabel, iceToggle, NULL, NULL, 0 },
	{ NULL, sprayLabel, sprayToggle, NULL, NULL, 0 },
};
static const JER_PAUSE_MENU ceMenu = { "Christmas Event", ceItems, 4 };

#define CE_SMOKE_WHITE	2	/* engine SMOKE_WHITE (see JER_ARGS_TYRE_FX) */

/* JER_EVENT_GET_SNOW_TINT: core asks once a frame while scenery snow is on.
 * The CLUT bias is relative to the stock cold recolour, so (tint, tint - 1, tint - 3)
 * cancels the stock blue lean: tint 0,0,0 = neutral white. The light is a neutral
 * grey of the ambient plus 4 per tint step. */
static int onSnowTint(void* ud, void* args)
{
	JER_ARGS_SNOW_TINT* a = (JER_ARGS_SNOW_TINT*)args;
	int base;

	(void)ud;
	if ((S.cfgTick++ & 31) == 0)
		loadTintSpray();

	a->clutR = S.tintR;
	a->clutG = S.tintG - 1;
	a->clutB = S.tintB - 3;

	base = a->ambient > 165 ? 165 : a->ambient;
	a->lightR = base + 4 * S.tintR;
	a->lightG = base + 4 * S.tintG;
	a->lightB = base + 4 * S.tintB;
	return JER_RESULT_CONTINUE;
}

/* JER_EVENT_TYRE_FX: with scenery snow on, tyres throw white snow. A skidding wheel
 * keeps its size but turns white with no sparks (also on grass); a rolling wheel
 * gets a small puff once it is above spray_speed. */
static int onTyreFx(void* ud, void* args)
{
	JER_ARGS_TYRE_FX* a = (JER_ARGS_TYRE_FX*)args;

	(void)ud;
	if ((S.cfgTick++ & 31) == 0)
		loadTintSpray();

	if (!S.spray || !S.sceneNow)
		return JER_RESULT_CONTINUE;

	if (a->skidding)
	{
		a->spawn = 1;
		a->smokeType = CE_SMOKE_WHITE;
		a->sparks = 0;
	}
	else if (a->speed >= S.spraySpeed)
	{
		a->spawn = 1;
		a->smokeType = CE_SMOKE_WHITE;
		a->startW = 30;
		a->endW = 240;
		a->sparks = 0;
	}
	return JER_RESULT_CONTINUE;
}

static int onCamera(void* ud, void* args)
{
	JER_ARGS_CAMERA* a = (JER_ARGS_CAMERA*)args;
	const int* p = (const int*)a->cameraPosition;	/* VECTOR: vx,vy,vz */

	(void)ud;
	if (p != NULL) { S.cx = p[0]; S.cy = p[1]; S.cz = p[2]; S.have = 1; }
	return JER_RESULT_CONTINUE;
}

static int onCarFriction(void* ud, void* args)
{
	JER_ARGS_CAR_FRICTION* a = (JER_ARGS_CAR_FRICTION*)args;

	(void)ud;
	if (!S.ice)
		return JER_RESULT_CONTINUE;

	a->frontFS = (a->frontFS * S.grip) / 100;
	a->rearFS = (a->rearFS * S.grip) / 100;
	if (a->frontFS < 140) a->frontFS = 140;
	if (a->rearFS < 140) a->rearFS = 140;
	return JER_RESULT_CONTINUE;
}

static int onGameStart(void* ud, void* args)
{
	(void)ud; (void)args;
	S.enabled = cfgBool("snow", 1);
	S.scenery = cfgBool("scenery", 1);
	H->config->set_bool(CE_ID, "scenery", S.scenery);
	S.ice = cfgBool("ice", 1);
	H->config->set_bool(CE_ID, "ice", S.ice);
	S.grip = cfgInt("grip", 36);
	if (S.grip < 10) S.grip = 10;
	if (S.grip > 100) S.grip = 100;
	loadTintSpray();
	S.count = cfgInt("flakes", 450);
	if (S.count < 1) S.count = 1;
	if (S.count > MAX_FLAKES) S.count = MAX_FLAKES;
	S.obsTop = cfgInt("objtop", OBS_TOP_DEF);
	S.dn = cfgBool("flip", 1) ? -1 : 1;
	S.seeded = 0;
	return JER_RESULT_CONTINUE;
}

static int onFrame(void* ud, void* args)
{
	int i;

	(void)ud; (void)args;
	if (!S.enabled || !S.have)
		return JER_RESULT_CONTINUE;

	if (!S.seeded)
	{
		for (i = 0; i < S.count; i++) respawn(&S.f[i], 1);
		S.seeded = 1;
	}

	S.tick++;
	if ((S.tick & 15) == 1)
		refreshObstacles();
	for (i = 0; i < S.count; i++)
	{
		FLAKE* f = &S.f[i];

		if (f->life > 0)	/* settled: a short puff, then recycle at the top */
		{
			if (--f->life == 0) respawn(f, 0);
			continue;
		}
		f->y += S.dn * f->vy;	/* S.dn = which way is down in the drawn y */
		f->ph = (f->ph + 40) & 4095;
		f->x += (f->ph < 2048 ? 3 : -3);	/* lazy sideways drift */
		if (((S.tick + i) & 7) == 0)
			queryGround(f);	/* staggered: ~1/8 of the flakes per frame */
		if ((f->y - f->gy) * S.dn >= 0 ||
		    (insideObstacle(f->x, f->z) && (f->y - (f->gy - S.dn * S.obsTop)) * S.dn >= 0))
		{
			f->y = ((f->y - f->gy) * S.dn >= 0) ? f->gy : f->gy - S.dn * S.obsTop;
			f->life = 6;	/* touch down: brief puff */
			continue;
		}
		/* recycle when the camera has moved away from it */
		if (f->x < S.cx - BOX_XZ || f->x > S.cx + BOX_XZ ||
		    f->z < S.cz - BOX_XZ || f->z > S.cz + BOX_XZ)
			respawn(f, 1);
	}
	return JER_RESULT_CONTINUE;
}

static int onDrawWorld(void* ud, void* args)
{
	/* Change this to change the snow color, remaining hardcoded as snow is generally going to be the same color as IRL unless something goes really wrong. */
	static const JER_CVEC white = { 242, 240, 234, 0 };
	int i;

	(void)ud; (void)args;
	if (!S.enabled || !S.have || H->debug == NULL || H->debug->line_depth == NULL)
		return JER_RESULT_CONTINUE;

	for (i = 0; i < S.count; i++)
	{
		const FLAKE* f = &S.f[i];

		if (f->life > 0)	/* landing: a tiny flat X that fades by shrinking */
		{
			int r = f->life;
			JER_VEC a = { f->x - r, f->y - S.dn, f->z, 0 }, b = { f->x + r, f->y - S.dn, f->z, 0 };
			JER_VEC c = { f->x, f->y - S.dn, f->z - r, 0 }, d = { f->x, f->y - S.dn, f->z + r, 0 };
			H->debug->line_depth(&a, &b, &white);
			H->debug->line_depth(&c, &d, &white);
		}
		else	/* falling: streak trails ABOVE the flake (smaller y = higher) */
		{
			JER_VEC a = { f->x, f->y - S.dn * 14, f->z, 0 };
			JER_VEC b = { f->x, f->y, f->z, 0 };
			H->debug->line_depth(&a, &b, &white);
		}
	}
	return JER_RESULT_CONTINUE;
}

JER_MODULE_ENTRY(jer_module_christmasevent_entry)(JERICHO_CONTEXT* ctx)
{
	memset(&S, 0, sizeof(S));
	H = jerHostApiGet();
	if (H == NULL || H->config == NULL || H->ui == NULL || H->debug == NULL || H->car == NULL || H->car->map_height == NULL)
	{
		ctx->jer_log(ctx, "[christmasevent] host exports missing - not loading\n");
		return;
	}
	S.ctx = ctx;
	S.seed = 0xC0FFEE;
	S.enabled = 1;
	S.scenery = cfgBool("scenery", 1);
	H->config->set_bool(CE_ID, "scenery", S.scenery);
	S.ice = cfgBool("ice", 1);
	H->config->set_bool(CE_ID, "ice", S.ice);
	S.grip = cfgInt("grip", 36);
	if (S.grip < 10) S.grip = 10;
	if (S.grip > 100) S.grip = 100;
	S.count = 220;
	S.obsTop = OBS_TOP_DEF;
	S.dn = -1;
	loadTintSpray();

	ctx->jer_register_module(ctx, CE_ID, "Christmas Event", "0.1.0", "Jaret Ludvik",
		"Holiday testbed: snow weather (falling snow) and more to come.", "",
		JERICHO_SDK_VERSION);

	H->ui->pause_menu_register(&ceMenu);
	ctx->jer_register_hook(ctx, JER_EVENT_GAME_START, onGameStart, &S, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_CAMERA, onCamera, &S, 2000);
	ctx->jer_register_hook(ctx, JER_EVENT_FRAME, onFrame, &S, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_DRAW_WORLD, onDrawWorld, &S, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_CAR_FRICTION, onCarFriction, &S, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_GET_SNOW_TINT, onSnowTint, &S, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_TYRE_FX, onTyreFx, &S, 0);

	ctx->jer_log(ctx, "[christmasevent] registered (snow %s, tint hook, tyre spray hook)\n", "ready");
}
