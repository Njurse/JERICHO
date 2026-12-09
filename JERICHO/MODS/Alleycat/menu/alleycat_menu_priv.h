#ifndef ALLEYCAT_MENU_PRIV_H
#define ALLEYCAT_MENU_PRIV_H

/* ------------------------------------------------------------------
 * alleycat_menu_priv.h -- the seams BETWEEN the menu files.
 *
 *   alleycat_menu.c        L2 opens the page; the keys that closed it stay off the car
 *   alleycat_menu_pages.c  the pages: what is on them, in what order
 *   alleycat_menu_rows.c   the rows: how a number, a switch, a choice behaves
 *
 * A row is DATA, not a function pair: a descriptor says which config key and which
 * field it edits, and the shared row code does the rest. Adding a setting to a page
 * is one descriptor and one table line.
 * ------------------------------------------------------------------ */

#include "alleycat_internal.h"

#include "jer_pause_menu.h"

/* A number: Cross / right steps up, left steps down, clamped to [lo, hi]. Shown as
 * "label: <value><suffix>", or "label: <zeroText>" when the value is 0 and a zeroText is given. */
typedef struct ALLEYCAT_MENU_INT
{
	const char*	label;
	const char*	key;		/* jer_config key (alleycat.h) */
	int*		field;		/* the live copy in gAlleycat */
	int		lo, hi, step;
	const char*	suffix;		/* "%", "", ... */
	const char*	zeroText;	/* shown instead of 0, or NULL */
} ALLEYCAT_MENU_INT;

/* A switch: Cross toggles. Shown as "label: <onText|offText>". */
typedef struct ALLEYCAT_MENU_TOGGLE
{
	const char*	label;
	const char*	key;
	int*		field;
	const char*	onText;		/* NULL = "On" */
	const char*	offText;	/* NULL = "Off" */
} ALLEYCAT_MENU_TOGGLE;

void AlleycatMenuLabelInt(void* ud, char* out, int max);
int  AlleycatMenuActInt(void* ud, int dir);
void AlleycatMenuLabelToggle(void* ud, char* out, int max);
int  AlleycatMenuActToggle(void* ud, int dir);

/* the rows that are more than a number or a switch */
void AlleycatMenuLabelBehavior(void* ud, char* out, int max);
int  AlleycatMenuActBehavior(void* ud, int dir);
void AlleycatMenuLabelTrace(void* ud, char* out, int max);
int  AlleycatMenuActTrace(void* ud, int dir);
void AlleycatMenuLabelDump(void* ud, char* out, int max);
int  AlleycatMenuActDump(void* ud, int dir);
void AlleycatMenuLabelMaxSteer(void* ud, char* out, int max);
int  AlleycatMenuActMaxSteer(void* ud, int dir);
void AlleycatMenuLabelRoadLimit(void* ud, char* out, int max);
void AlleycatMenuLabelCarGrip(void* ud, char* out, int max);
void AlleycatMenuLabelDebugSteer(void* ud, char* out, int max);
void AlleycatMenuLabelDebugAim(void* ud, char* out, int max);
void AlleycatMenuLabelDebugViz(void* ud, char* out, int max);
void AlleycatMenuLabelFeel(void* ud, char* out, int max);
int  AlleycatMenuActFeel(void* ud, int dir);
void AlleycatMenuLabelTarget(void* ud, char* out, int max);
int  AlleycatMenuActTarget(void* ud, int dir);
void AlleycatMenuLabelDest(void* ud, char* out, int max);
int  AlleycatMenuActDestCancel(void* ud, int dir);
int  AlleycatMenuActClose(void* ud, int dir);
int  AlleycatMenuActBack(void* ud, int dir);

/* the page's stable ids (jer_pause_menu_open, jer_pause_menu_add_items) */
#define ALLEYCAT_PAGE_ID		"alleycat"

#endif /* ALLEYCAT_MENU_PRIV_H */
