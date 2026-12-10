/* pedhacks/npc/civs.c: skeleton civilians. See civs.h and docs/NPC_CONVERSION.md. */

#include "jericho.h"
#include "jer_events.h"
#include "jer_npc.h"
#include "jer_ped_palette.h"
#include "jer_pause_menu.h"
#include "jer_config.h"

#include "driver2.h"
#include "main.h"
#include "pedest.h"
#include "pause.h"

#include "civs.h"
#include "../ragdoll/ragdoll.h"

#include <stdio.h>
#include <string.h>

#define CIV_CFG_MOD "pedhacks"
#define CIV_TPS 30			/* game ticks per second */
#define CIV_SETTLE_TICKS (3 * CIV_TPS)	/* at rest this long: stop the sim */
#define CIV_HOLD_TICKS (3 * CIV_TPS)	/* frozen this long: start fading */
#define CIV_FADE_TICKS (2 * CIV_TPS)
#define CIV_HEAR_RADIUS 9000		/* world units, about the same as the traffic's */
#define CIV_PALETTES 8

enum { CP_NONE = 0, CP_RAGDOLL, CP_FROZEN, CP_FADING };

typedef struct
{
	unsigned char phase;
	int since;	/* FrameCnt the phase began */
} CivSlot;

static CivSlot sSlot[MAX_PEDESTRIANS];

static int sOn = 1;		/* civilians wear the skeleton */
static int sDensity = 100;	/* percent of stock */
static int sMax = 4;		/* ragdolls simulating at once */
static int sCarsHit = 1;	/* the stock dodge is skipped, so the car can hit */
static int sPanic = 1;		/* run from gunfire */
static int sApplied = -1;	/* density last given to the engine */
static int sSelected;		/* 1 while this module's palette is the one selected */
static int sHandle[CIV_PALETTES];	/* team handle per outfit; -1 not built yet, -2 VRAM refused it (never retried) */

static const int kOutfit[CIV_PALETTES][3] =
{
	{ 150, 60, 50 }, { 60, 90, 160 }, { 70, 130, 80 }, { 170, 150, 60 },
	{ 120, 70, 150 }, { 190, 110, 50 }, { 60, 140, 150 }, { 130, 130, 130 },
};

static int SlotOf(void* ped)
{
	int s = (int)((LPPEDESTRIAN)ped - pedestrians);

	return (s >= 0 && s < MAX_PEDESTRIANS) ? s : -1;
}

/* ---- engine callbacks ---- */

static int CivDodgeVeto(void* ped, void* car)
{
	(void)ped; (void)car;
	return sCarsHit;
}

static void CivDestroyed(void* ped)
{
	int s = SlotOf(ped);

	if (ragdoll_npc_state(ped) != 0)
		ragdoll_npc_release(ped);

	if (s >= 0)
		memset(&sSlot[s], 0, sizeof(sSlot[s]));
}

/* ---- per-tick management ---- */

static void Manage(LPPEDESTRIAN p)
{
	int s = SlotOf(p);
	int st;
	CivSlot* c;

	if (s < 0)
		return;

	c = &sSlot[s];
	ragdoll_npc_tick(p);
	st = ragdoll_npc_state(p);

	if (st == 0)
	{
		/* the body ended (not drawn for a while, or released): a civilian that had been knocked down
		 * does not walk off again, it goes */
		if (c->phase != CP_NONE)
		{
			memset(c, 0, sizeof(*c));
			jer_civ_remove(p);
		}
		return;
	}

	if (c->phase == CP_NONE)
	{
		c->phase = CP_RAGDOLL;
		c->since = FrameCnt;
	}

	if (c->phase == CP_RAGDOLL)
	{
		if (st == 3 || ragdoll_npc_settled(p) >= CIV_SETTLE_TICKS)
		{
			ragdoll_npc_freeze(p);
			c->phase = CP_FROZEN;
			c->since = FrameCnt;
		}
	}
	else if (c->phase == CP_FROZEN)
	{
		if (FrameCnt - c->since >= CIV_HOLD_TICKS)
		{
			c->phase = CP_FADING;
			c->since = FrameCnt;
		}
	}
	else if (c->phase == CP_FADING)
	{
		int t = FrameCnt - c->since;

		if (t >= CIV_FADE_TICKS)
		{
			memset(c, 0, sizeof(*c));
			ragdoll_npc_release(p);
			jer_civ_remove(p);
		}
		else
		{
			jer_civ_set_fade(p, 8 - t * 8 / CIV_FADE_TICKS);
		}
	}
}

static int CivOnFrame(void* ud, void* args)
{
	LPPEDESTRIAN p, next;

	(void)ud; (void)args;

	if (sApplied != sDensity)
	{
		pedestrian_set_density(sDensity);
		sApplied = sDensity;
	}

	gJerCivSkeletonOn = sOn;
	gJerCivDodgeVeto = CivDodgeVeto;
	gJerCivDestroyCb = CivDestroyed;
	ragdoll_npc_set_max(sMax);

	if (pauseflag)
		return JER_RESULT_CONTINUE;

	for (p = pUsedPeds; p != NULL; p = next)
	{
		next = p->pNext;	/* Manage may destroy the ped */

		if (p->pedType != CIVILIAN)
			continue;

		if (!sOn)
		{
			if (jer_civ_skeletal(p))
			{
				if (ragdoll_npc_state(p) != 0)
					ragdoll_npc_release(p);

				jer_civ_demote(p);
			}
			continue;
		}

		if (!jer_civ_skeletal(p) && jer_civ_can_promote(p))
			jer_civ_promote(p);

		if (jer_civ_skeletal(p))
			Manage(p);
	}

	return JER_RESULT_CONTINUE;
}

static int CivOnGameStart(void* ud, void* args)
{
	(void)ud; (void)args;
	memset(sSlot, 0, sizeof(sSlot));
	memset(sHandle, 0xFF, sizeof(sHandle));	/* -1: the level's palette table was rebuilt */
	sApplied = -1;
	return JER_RESULT_CONTINUE;
}

/* recolour: each civilian keeps one of a few outfit colours by pool slot */
static int CivOnPedDraw(void* ud, void* args)
{
	JER_ARGS_PED_DRAW* a = (JER_ARGS_PED_DRAW*)args;

	(void)ud;

	if (a->ped != NULL && jer_civ_skeletal(a->ped))
	{
		int k = SlotOf(a->ped);

		if (k >= 0)
		{
			k = (k * 5 + 3) % CIV_PALETTES;

			if (sHandle[k] == -1)
			{
				sHandle[k] = jer_ped_palette_team(kOutfit[k][0], kOutfit[k][1], kOutfit[k][2], 200);

				if (sHandle[k] < 0)
					sHandle[k] = -2;	/* the CLUT strip is full: stock colours, and stop retrying every frame */
			}

			jer_ped_palette_select(sHandle[k] >= 0 ? sHandle[k] : -1);
			sSelected = 1;
		}
	}
	else if (sSelected)
	{
		jer_ped_palette_select(-1);
		sSelected = 0;
	}

	return JER_RESULT_CONTINUE;
}

/* ---- panic ---- */

void civs_alarm(int x, int z, int radius)
{
	LPPEDESTRIAN p;
	long long r2;

	if (!sPanic)
		return;

	if (radius <= 0)
		radius = CIV_HEAR_RADIUS;

	r2 = (long long)radius * radius;

	for (p = pUsedPeds; p != NULL; p = p->pNext)
	{
		long long dx, dz;

		if (p->pedType != CIVILIAN)
			continue;

		dx = p->position.vx - x;
		dz = p->position.vz - z;

		if (dx * dx + dz * dz <= r2 && ragdoll_npc_state(p) == 0)
			jer_civ_flee(p, x, z);
	}
}

/* ---- menu ---- */

enum { CM_ON, CM_DENSITY, CM_MAX, CM_CARS, CM_PANIC, CM_COUNT };
static int kCmIds[CM_COUNT] = { CM_ON, CM_DENSITY, CM_MAX, CM_CARS, CM_PANIC };

static int CmClamp(int v, int lo, int hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

static void CmLabel(void* ud, char* out, int max)
{
	switch (*(int*)ud)
	{
	case CM_ON:		snprintf(out, (size_t)max, "Skeleton civilians: %s", sOn ? "On" : "Off"); break;
	case CM_DENSITY:	snprintf(out, (size_t)max, "Pedestrian density: %d%%", sDensity); break;
	case CM_MAX:		snprintf(out, (size_t)max, "Ragdolls at once: %d", sMax); break;
	case CM_CARS:		snprintf(out, (size_t)max, "Cars hit civilians: %s", sCarsHit ? "On" : "Off"); break;
	case CM_PANIC:		snprintf(out, (size_t)max, "Panic at gunfire: %s", sPanic ? "On" : "Off"); break;
	}
}

static int CmActivate(void* ud, int dir)
{
	switch (*(int*)ud)
	{
	case CM_ON:	sOn = !sOn; jer_config_set_bool(CIV_CFG_MOD, "civs_skeleton", sOn); break;
	case CM_DENSITY:
		sDensity = CmClamp(sDensity + (dir == 0 ? 25 : dir * 25), 25, 400);
		jer_config_set_int(CIV_CFG_MOD, "civs_density_pct", sDensity);
		break;
	case CM_MAX:
		sMax = CmClamp(sMax + (dir == 0 ? 1 : dir), 1, 7);
		jer_config_set_int(CIV_CFG_MOD, "civs_ragdoll_max", sMax);
		break;
	case CM_CARS:	sCarsHit = !sCarsHit; jer_config_set_bool(CIV_CFG_MOD, "civs_cars_hit", sCarsHit); break;
	case CM_PANIC:	sPanic = !sPanic; jer_config_set_bool(CIV_CFG_MOD, "civs_panic", sPanic); break;
	}

	return 0;
}

static const JER_PAUSE_MENU_ITEM kCmItems[] =
{
	{ NULL, CmLabel, CmActivate, &kCmIds[CM_ON], NULL, 0 },
	{ NULL, CmLabel, CmActivate, &kCmIds[CM_DENSITY], NULL, 1 },
	{ NULL, CmLabel, CmActivate, &kCmIds[CM_MAX], NULL, 1 },
	{ NULL, CmLabel, CmActivate, &kCmIds[CM_CARS], NULL, 0 },
	{ NULL, CmLabel, CmActivate, &kCmIds[CM_PANIC], NULL, 0 },
};

static const JER_PAUSE_MENU kCmMenu = { "Civilians", kCmItems, (int)(sizeof(kCmItems) / sizeof(kCmItems[0])), "pedhacks.civs" };

void civs_register(JERICHO_CONTEXT* ctx)
{
	sOn = jer_config_get_bool(CIV_CFG_MOD, "civs_skeleton", 1);
	sDensity = CmClamp(jer_config_get_int(CIV_CFG_MOD, "civs_density_pct", 100), 25, 400);
	sMax = CmClamp(jer_config_get_int(CIV_CFG_MOD, "civs_ragdoll_max", 4), 1, 7);
	sCarsHit = jer_config_get_bool(CIV_CFG_MOD, "civs_cars_hit", 1);
	sPanic = jer_config_get_bool(CIV_CFG_MOD, "civs_panic", 1);
	sApplied = -1;
	memset(sSlot, 0, sizeof(sSlot));
	memset(sHandle, 0xFF, sizeof(sHandle));

	jer_pause_menu_register(&kCmMenu);

	ctx->jer_register_hook(ctx, JER_EVENT_FRAME, CivOnFrame, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_GAME_START, CivOnGameStart, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_DRAW, CivOnPedDraw, NULL, 0);
	ctx->jer_log(ctx, "[pedhacks/civs] registered (skeleton civilians %s, density %d%%)\n", sOn ? "on" : "off", sDensity);
}
