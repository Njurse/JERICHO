/*
 * alleycat_mappick.c -- picking the Drive-to destination on the engine's fullscreen map, and
 * drawing it there afterwards.
 *
 * The map is the engine's own, scrolled the engine's own way: the d-pad pans it over the
 * whole city (overmap.c), and the picker only adds a FIXED reticle at the centre of the
 * screen - pan the map under it, press Cross. FullscreenMapScreenToWorld (a JERICHO-HOOK in
 * overmap.c) turns the reticle's screen point into a world position, scroll included.
 *
 *   d-pad  pan the map   Cross  drive there   Triangle  cancel
 *
 * The map is kept unrotated while picking (R1 toggles it; the picker puts it back) because
 * the conversion is for the unrotated map. The reticle and the destination are drawn the
 * way the engine draws its own mission targets: a flashing light-texture blip.
 */

#include "alleycat_internal.h"

#include "jer_events.h"

#include "overmap.h"	/* FullscreenMapScreenToWorld, DrawTargetBlip */
#include "pause.h"	/* gShowMap, PauseReturnValue */
#include "pres.h"	/* PrintStringCentred, SetTextColour */
#include "system.h"	/* SCREEN_H */
#include "draw.h"	/* current, POLY_F4, addPrim */
#include "pad.h"

#define ALLEYCAT_PICK_CX	160	/* the 320x256 map viewport's centre: where the reticle is */
#define ALLEYCAT_PICK_CZ	128
#define ALLEYCAT_PICK_TICK	5	/* reticle tick length, px */
#define ALLEYCAT_PICK_GAP	9	/* ...and its distance from the centre */

/* DrawTargetBlip flags (overmap.c): 0x4 draws at once (fullscreen), 0x10 flashes, 0x8 takes a
 * SCREEN position, 0x1 then skips the map scroll. The mission targets on this map are 0x14. */
#define ALLEYCAT_BLIP_WORLD	0x14
#define ALLEYCAT_BLIP_SCREEN	(0x8 | 0x1 | 0x4 | 0x10)

static int sPicking;		/* the picker owns the map */
static int sStartFrame;		/* the frame it started: the Cross that chose the row is still down */
static int sHandledFrame;	/* the INPUT event fires twice a frame; a button is handled once */

int AlleycatMapPickStart(void* userdata, int direction)
{
	extern int FrameCnt;
	extern int map_x_shift;
	extern int map_z_shift;

	(void)userdata;
	(void)direction;

	map_x_shift = 0;
	map_z_shift = 0;
	sPicking = 1;
	sStartFrame = FrameCnt;
	gShowMap = 1;	/* the engine's fullscreen map, and the reticle goes on top */

	return 0;	/* JER_PAUSE_QUIT_NONE: stay in the pause, the map is drawn over it */
}

/* one thin bar, into the nearest ordering bucket (the map's own prims are immediate) */
static void AlleycatPickBar(int x0, int z0, int x1, int z1)
{
	POLY_F4* poly = (POLY_F4*)current->primptr;

	setPolyF4(poly);
	poly->x0 = x0; poly->y0 = z0;
	poly->x1 = x1; poly->y1 = z0;
	poly->x2 = x0; poly->y2 = z1;
	poly->x3 = x1; poly->y3 = z1;
	poly->r0 = 200; poly->g0 = 200; poly->b0 = 200;
	addPrim(current->ot, poly);
	current->primptr += sizeof(POLY_F4);
}

static void AlleycatPickDrawReticle(void)
{
	VECTOR centre;
	int cx = ALLEYCAT_PICK_CX, cz = ALLEYCAT_PICK_CZ;
	int g = ALLEYCAT_PICK_GAP, t = ALLEYCAT_PICK_TICK;

	/* four ticks round the centre, and the engine's own flashing light on it */
	AlleycatPickBar(cx - g - t, cz - 1, cx - g, cz + 1);
	AlleycatPickBar(cx + g, cz - 1, cx + g + t, cz + 1);
	AlleycatPickBar(cx - 1, cz - g - t, cx + 1, cz - g);
	AlleycatPickBar(cx - 1, cz + g, cx + 1, cz + g + t);

	centre.vx = cx;
	centre.vy = 0;
	centre.vz = cz;
	DrawTargetBlip(&centre, 64, 64, 64, ALLEYCAT_BLIP_SCREEN);

	/* the engine's own footer row (overmap.c), one line up: \x82 is the Cross glyph */
	SetTextColour(128, 128, 128);
	PrintStringCentred("\x82 Drive here", SCREEN_H - 44);
}

/* JER_EVENT_MAP: scrolling stays the engine's; the picker only takes the buttons (INPUT) and
 * draws the reticle (DRAWN) */
static int AlleycatPickOnMap(void* userdata, void* args)
{
	JER_ARGS_MAP* a = (JER_ARGS_MAP*)args;
	extern int FrameCnt;
	extern int gUseRotatedMap;
	unsigned int buttons;

	(void)userdata;

	if (a->action == JER_MAP_ACTION_DRAWN)
	{
		if (sPicking && gShowMap)
			AlleycatPickDrawReticle();

		return JER_RESULT_CONTINUE;
	}

	if (!sPicking || !gShowMap)
	{
		sPicking = 0;
		return JER_RESULT_CONTINUE;
	}

	/* the world conversion is for the unrotated map */
	gUseRotatedMap = 0;

	buttons = Pads[0].dirnew & (MPAD_CROSS | MPAD_TRIANGLE);

	/* the Cross that chose the menu row is still in dirnew on the first frame */
	if (FrameCnt == sStartFrame)
		return JER_RESULT_STOP;

	/* no button: let the engine scroll the map (the pause's own call would close it only on
	 * Cross or Triangle, which is exactly when this claims the frame) */
	if (!buttons)
		return JER_RESULT_CONTINUE;

	if (sHandledFrame == FrameCnt)
		return JER_RESULT_STOP;

	sHandledFrame = FrameCnt;

	if (buttons & MPAD_CROSS)
	{
		CAR_DATA* car = AlleycatOwnCar();
		int x, z;

		if (car != NULL)
		{
			FullscreenMapScreenToWorld(ALLEYCAT_PICK_CX, ALLEYCAT_PICK_CZ, &x, &z);
			AlleycatDestSet(x, z, car->hd.where.t[1]);
		}

		/* back to the game, driving */
		gShowMap = 0;
		sPicking = 0;
		PauseReturnValue = MENU_QUIT_CONTINUE;
	}
	else
	{
		gShowMap = 0;	/* Triangle: back to the page */
		sPicking = 0;
	}

	return JER_RESULT_STOP;
}

/* JER_EVENT_DRAW_MAP: the destination, on the overhead and the fullscreen map */
static int AlleycatPickOnDrawMap(void* userdata, void* args)
{
	JER_ARGS_DRAW_MAP* m = (JER_ARGS_DRAW_MAP*)args;
	VECTOR p;

	(void)userdata;

	if (m == NULL || !gAlleycat.enabled || !gAlleycat.destSet)
		return JER_RESULT_CONTINUE;

	p.vx = gAlleycat.destX;
	p.vy = 0;
	p.vz = gAlleycat.destZ;

	/* m->flags is the PLAYER DOT's flags (a screen position on the fullscreen map): a
	 * world point needs the mission targets' flags there, and the overhead map's own elsewhere */
	DrawTargetBlip(&p, 96, 76, 20, m->fullscreen ? ALLEYCAT_BLIP_WORLD : m->flags);

	return JER_RESULT_CONTINUE;
}

void AlleycatMapPickRegister(JERICHO_CONTEXT* ctx)
{
	ctx->jer_register_hook(ctx, JER_EVENT_MAP, AlleycatPickOnMap, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_DRAW_MAP, AlleycatPickOnDrawMap, NULL, 0);
}
