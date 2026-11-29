#ifndef ALLEYCAT_NAV_H
#define ALLEYCAT_NAV_H

/* ------------------------------------------------------------------
 * alleycat_nav.h -- dev-only navigation instrumentation (alleycat_nav.c).
 *
 * Everything here exists only in a Release_dev build (JER_DEV_BUILD); in any
 * other build the calls compile to nothing, so the driver carries no cost and no
 * log traffic. What it gives:
 *
 *   nav_log N     one CSV row every N frames:  "[AcNav] <fields>"  (header: "[AcNav] cols ...")
 *   events        "[AcNavEvt] ..." lines: stuck, recover, noprogress, contact, route start/end
 *   nav_viz 1     overlay: feeler rays, heading, cross-track line, destination
 *   nav_hud 1     the top-left HUD slots 6-9 show the nav numbers instead
 *   dest_set 1    one-shot: drive to (dest_x, dest_z) with Drive to
 *   test_routes N a fixed, seeded suite of N routes over the road graph
 *                 (teleport, Drive to, timeout, summary), see alleycat_nav.c
 *
 * tools/alleycat_nav_stats.py turns the log into numbers.
 * ------------------------------------------------------------------ */

#ifdef JER_DEV_BUILD

void AlleycatNavRefreshConfig(void);		/* every config refresh */
void AlleycatNavFrame(void);			/* JER_EVENT_FRAME */
void AlleycatNavTick(CAR_DATA* car, unsigned int inPad, unsigned int pad);	/* after each driven frame */
void AlleycatNavReset(void);			/* JER_EVENT_GAME_START */
void AlleycatNavRegister(JERICHO_CONTEXT* ctx);	/* module entry: the collision hook */
void AlleycatNavEvent(const char* type, int a, int b);	/* "[AcNavEvt]" line */
int  AlleycatNavVizOn(void);
int  AlleycatNavHudOn(void);
int  AlleycatNavHudLines(char lines[4][48]);	/* fills the four HUD lines, returns 1 */

#else

#define AlleycatNavRefreshConfig()		((void)0)
#define AlleycatNavFrame()			((void)0)
#define AlleycatNavTick(car, inPad, pad)	((void)0)
#define AlleycatNavReset()			((void)0)
#define AlleycatNavRegister(ctx)		((void)0)
#define AlleycatNavEvent(type, a, b)		((void)0)
#define AlleycatNavVizOn()			(0)
#define AlleycatNavHudOn()			(0)

#endif

#endif /* ALLEYCAT_NAV_H */
