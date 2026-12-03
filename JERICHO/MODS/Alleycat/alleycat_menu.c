/*
 * alleycat_menu.c -- the way into the settings page: L2 opens the pause straight on it
 * (jer_pause_menu_open), only while Alleycat is enabled, and the key that CLOSED the
 * pause is kept off the car until it is released.
 *
 * The pause stops the game, so the car gets no input at all while the page is
 * open. The one thing left to guard is the key that CLOSED it: Cross on Close,
 * Triangle or Start would otherwise reach the car on the first frame back (a
 * Triangle edge leaves the car, a handbrake edge cycles the control mode). Those
 * keys are stripped from the car pad until they are released
 * (AlleycatMenuPadMask, applied in alleycat.c's CAR_PAD hook).
 *
 * The pages themselves are alleycat_menu_pages.c; how a row behaves is
 * alleycat_menu_rows.c. L2 itself is still the camera's look-left (and Caine's
 * Crossfire's gun): the camera reads it outside the car-pad hook, out of this
 * module's reach.
 */

#include "alleycat_menu_priv.h"

#include "pad.h"
#include "pause.h"	/* pauseflag */

#define ALLEYCAT_MENU_KEY		MPAD_L2

/* keys that can close the pause from this page: kept off the car until released */
#define ALLEYCAT_MENU_CLOSE_KEYS	(MPAD_CROSS | MPAD_TRIANGLE | MPAD_START | MPAD_L2)

static int sPauseAsked;	/* we opened the pause and have not seen it close yet */
static int sSwallow;	/* close keys still held since the pause closed: kept off the car */

/* ------------------------------------------------------------------ */
/* L2, and the keys that closed the pause                              */
/* ------------------------------------------------------------------ */

/* the pause we opened has closed: whatever close key is still down stays off the car */
static void AlleycatMenuSyncPause(void)
{
	if (sPauseAsked && !pauseflag)
	{
		sPauseAsked = 0;
		sSwallow = Pads[0].mapped & ALLEYCAT_MENU_CLOSE_KEYS;
	}
}

void AlleycatMenuForceOpen(void)
{
	if (jer_pause_menu_open(ALLEYCAT_PAGE_ID))
		sPauseAsked = 1;
}

void AlleycatMenuTick(void)
{
	AlleycatMenuSyncPause();

	/* a released key is no longer swallowed */
	sSwallow &= Pads[0].mapped;

	/* the page belongs to an enabled Alleycat, and L2 only opens it while the shortcut
	 * is on (menu_shortcut): L2 is left alone otherwise. The page itself is always at
	 * Pause -> JERICHO Addons -> Alleycat. */
	if (!gAlleycat.enabled || !gAlleycat.menuShortcut)
		return;

	if ((Pads[0].mapnew & ALLEYCAT_MENU_KEY) && !(sSwallow & ALLEYCAT_MENU_KEY))
		AlleycatMenuForceOpen();
}

unsigned int AlleycatMenuPadMask(void)
{
	AlleycatMenuSyncPause();
	return (unsigned int)sSwallow;
}

