/*
 * alleycat_hud.c -- the top-left HUD corner: up to four short lines in
 * jer_hud_panel slots 6-9 (the owner table is in jer_hud.h), refreshed three times
 * a second while `viz_hud` is on. Not the shared notice queue, so nothing else's
 * messages are pushed out and nothing is cut short.
 */

#include "alleycat_internal.h"
#include "alleycat_behavior.h"

#include "jer_hud.h"

#include <stdio.h>
#include <string.h>

/* jer_hud_panel slots, top left (owner table in jer_hud.h); mp's clock is 5 */
#define ALLEYCAT_HUD_SLOT0		6
#define ALLEYCAT_HUD_LINES		4
#define ALLEYCAT_HUD_REFRESH	10	/* frames between text refreshes: readable, not flickery */

/* a distance in world units as a short "850" / "4.2k" */
static void AlleycatFmtDist(char* out, int max, long long d)
{
	if (d < 0)
		d = 0;

	if (d < 1000)
		snprintf(out, max, "%d", (int)d);
	else if (d < 100000)
		snprintf(out, max, "%d.%dk", (int)(d / 1000), (int)((d % 1000) / 100));
	else
		snprintf(out, max, "%dk", (int)(d / 1000));
}

static long long AlleycatIsqrt(long long v)
{
	long long r = 0, b = (long long)1 << 62;

	if (v <= 0)
		return 0;

	while (b > v)
		b >>= 2;

	while (b != 0)
	{
		if (v >= r + b)
		{
			v -= r + b;
			r = (r >> 1) + b;
		}
		else
			r >>= 1;

		b >>= 2;
	}

	return r;
}

void AlleycatHudClear(void)
{
	int i;

	for (i = 0; i < ALLEYCAT_HUD_LINES; i++)
		jer_hud_panel_clear(ALLEYCAT_HUD_SLOT0 + i);
}

static void AlleycatHudLine(int i, const char* text, int r, int g, int b)
{
	if (text != NULL && text[0] != '\0')
		jer_hud_panel(ALLEYCAT_HUD_SLOT0 + i, JER_HUD_ANCHOR_TOP_LEFT, text, r, g, b);
	else
		jer_hud_panel_clear(ALLEYCAT_HUD_SLOT0 + i);
}

/* Up to four short lines:
 *   1  Alleycat <behavior> [what it is doing]   (colour = behavior, red when chased)
 *   2  speed and the speed it is aiming for
 *   3  the route: waypoints and distance to the goal
 *   4  the situation: nearest cop / followed car / the corner ahead */
void AlleycatHudUpdate(void)
{
	static int shown;
	char line[ALLEYCAT_HUD_LINES][48];
	char d1[16], d2[16];
	CAR_DATA* car;
	int r = 230, g = 230, b = 230;
	int driving;

	if (!gAlleycat.enabled || !gAlleycat.vizHud)
	{
		if (shown)
			AlleycatHudClear();

		shown = 0;
		return;
	}

	if (shown && (gAlleycat.tick % ALLEYCAT_HUD_REFRESH) != 0)
		return;

	shown = 1;
	memset(line, 0, sizeof(line));
	car = AlleycatOwnCar();
	driving = gAlleycat.mode != ALLEYCAT_MODE_MANUAL && car != NULL;

	if (!driving)
	{
		AlleycatHudLine(0, gAlleycat.menuShortcut ? "Alleycat Manual  (L2: settings)" : "Alleycat Manual  (Pause > Addons)",
			170, 170, 170);

		int i;

		for (i = 1; i < ALLEYCAT_HUD_LINES; i++)
			AlleycatHudLine(i, NULL, 0, 0, 0);

		return;
	}

	/* line 1: what it is doing */
	{
		const char* doing = "";

		if (gAlleycat.recoverFrames > 0)
			doing = " - reversing";
		else if (gAlleycat.mode == ALLEYCAT_MODE_DRIVETO && !gAlleycat.destSet)
			doing = " - no destination";
		else if (gAlleycat.mode == ALLEYCAT_MODE_DRIVETO && gAlleycat.destArrived)
			doing = " - arrived";
		else if (gAlleycat.panicFlee)
			doing = " - CHASED";
		else if (gAlleycat.evadeActive)
			doing = " - leaving cop";
		else if (gAlleycat.fleeActive)
			doing = " - fleeing";
		else if (gAlleycat.followActive)
			doing = gAlleycat.pursuitRam ? " - ramming" : " - following";
		else if (gAlleycat.lightHold)
			doing = " - red light";
		else if (gAlleycat.mode == ALLEYCAT_MODE_DRIVETO)
			doing = gAlleycat.destStyle == ALLEYCAT_DEST_FAST ? " - fast" : " - traffic";

		snprintf(line[0], sizeof(line[0]), "Alleycat %s%s", AlleycatBehaviorName(gAlleycat.mode), doing);

		if (gAlleycat.panicFlee)
			r = 255, g = 90, b = 90;
		else if (gAlleycat.mode == ALLEYCAT_MODE_EVADE)
			r = 255, g = 200, b = 80;
		else if (gAlleycat.mode == ALLEYCAT_MODE_DRIVETO)
			r = 140, g = 255, b = 160;
		else
			r = 120, g = 220, b = 255;
	}

	/* line 2: speed, and why the power is off when the driver is lifting for grip */
	{
		static const char* const lift[4] = { "", "  slide", "  lock", "  brk off" };

		if (gAlleycat.speedCap > 0)
			snprintf(line[1], sizeof(line[1]), "Speed %d / %d  cap %d%s", car->hd.speed, gAlleycat.targetSpeed,
				gAlleycat.speedCap, lift[gAlleycat.tractionLift & 3]);
		else
			snprintf(line[1], sizeof(line[1]), "Speed %d / %d%s", car->hd.speed, gAlleycat.targetSpeed,
				lift[gAlleycat.tractionLift & 3]);
	}

	/* line 3: the route */
	{
		/* Drive to: the DESTINATION, not the plan's goal (which is clamped to the window) */
		int toDest = gAlleycat.mode == ALLEYCAT_MODE_DRIVETO && gAlleycat.destSet;
		long long dx = (long long)(toDest ? gAlleycat.destX : gAlleycat.goalX) - car->hd.where.t[0];
		long long dz = (long long)(toDest ? gAlleycat.destZ : gAlleycat.goalZ) - car->hd.where.t[2];

		AlleycatFmtDist(d1, sizeof(d1), AlleycatIsqrt(dx * dx + dz * dz));

		if (gAlleycat.havePlan)
			snprintf(line[2], sizeof(line[2]), "Route %d pts%s, %s %s", gAlleycat.path.waypoints,
				gAlleycat.path.complete ? "" : " (part)", toDest ? "dest" : "goal", d1);
		else
			snprintf(line[2], sizeof(line[2]), "Route: planning");
	}

	/* line 4: the situation */
	if (gAlleycat.mode == ALLEYCAT_MODE_EVADE)
	{
		if (gAlleycat.evadeCopDist > 0)
		{
			AlleycatFmtDist(d1, sizeof(d1), gAlleycat.evadeCopDist);
			snprintf(line[3], sizeof(line[3]), "Cop %s  limit %d", d1, gAlleycat.roadLimit);
		}
		else
			snprintf(line[3], sizeof(line[3]), "No cop near  limit %d", gAlleycat.roadLimit);
	}
	else if (gAlleycat.followActive || gAlleycat.fleeActive)
	{
		AlleycatFmtDist(d1, sizeof(d1), gAlleycat.followDist);
		snprintf(line[3], sizeof(line[3]), "%s %s", gAlleycat.fleeActive ? "Chaser" : "Target", d1);
	}
	else if (gAlleycat.curve.sharp != 0)
	{
		/* heading change in game units (4096 = a full turn), shown in degrees */
		int deg = (gAlleycat.curve.sharp < 0 ? -gAlleycat.curve.sharp : gAlleycat.curve.sharp) * 360 / 4096;

		AlleycatFmtDist(d2, sizeof(d2), gAlleycat.curve.dist);
		snprintf(line[3], sizeof(line[3]), "Corner %d deg in %s  grip %d%%", deg, d2, gAlleycat.gripPct);
	}
	else
		snprintf(line[3], sizeof(line[3]), "Grip %d%%  (car %d%%)", gAlleycat.gripPct, gAlleycat.gripLearned);

#ifdef JER_DEV_BUILD
	if (AlleycatNavHudOn())
		AlleycatNavHudLines(line);	/* dev: the nav numbers in place of the drive readout */
#endif

	AlleycatHudLine(0, line[0], r, g, b);
	if (gAlleycat.tractionLift != 0)
		AlleycatHudLine(1, line[1], 255, 200, 80);	/* amber: lifting for grip */
	else
		AlleycatHudLine(1, line[1], 230, 230, 230);
	AlleycatHudLine(2, line[2], 230, 230, 230);
	AlleycatHudLine(3, line[3], 230, 230, 230);
}
