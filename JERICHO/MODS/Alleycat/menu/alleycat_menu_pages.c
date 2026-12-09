/*
 * alleycat_menu_pages.c -- Alleycat's settings, as pages of the game's own pause menu
 * (jer_pause_menu.h): Continue -> JERICHO Addons -> Alleycat. L2 opens the pause
 * straight on the main page (alleycat_menu.c).
 *
 *   Alleycat                     Behavior, then one submenu per kind of setting:
 *     Driving                      how hard it drives: a feel preset, speed, cornering, look-ahead
 *     Handling                     what it does about slip and grip (heavy cars)
 *     Players                      who to chase or flee, and the follow / flee / ram settings
 *     Drive to                     pick a destination on the map, and how to drive there
 *     Evade                        the getaway driver's settings
 *     Display                      the debug layers and the HUD
 *     Debug                        the steer trace and the road-graph dump
 *     L2 shortcut                  whether L2 opens this page
 *     Close
 *
 * A row is a descriptor and a table line (alleycat_menu_priv.h), so this file is
 * the whole layout: reorder, add or remove a line and the page follows.
 */

#include "alleycat_menu_priv.h"

/* ------------------------------------------------------------------ */
/* the rows                                                             */
/* ------------------------------------------------------------------ */

/* the descriptors are not const: a menu item carries them as `void*` */

/* Driving */
static ALLEYCAT_MENU_INT sSpeedScale = { "Aggression", ALLEYCAT_CFG_SPEED_SCALE, &gAlleycat.speedScale, 20, 150, 5, "%", NULL };
static ALLEYCAT_MENU_INT sTopSpeed = { "Top speed", ALLEYCAT_CFG_TOP_SPEED, &gAlleycat.topSpeed, 60, 255, 15, "", NULL };
static ALLEYCAT_MENU_INT sCornerG = { "Corner grip", ALLEYCAT_CFG_CORNER_G, &gAlleycat.cornerG, 1, 12, 1, "", NULL };
static ALLEYCAT_MENU_INT sLookAhead = { "Look ahead", ALLEYCAT_CFG_LOOK_AHEAD, &gAlleycat.lookAhead, 400, 4000, 200, "", NULL };
static ALLEYCAT_MENU_TOGGLE sImmune = { "Immunity", ALLEYCAT_CFG_IMMUNE, &gAlleycat.immune, NULL, NULL };

/* Handling */
static ALLEYCAT_MENU_TOGGLE sGripLearn = { "Learn car grip", ALLEYCAT_CFG_GRIP_LEARN, &gAlleycat.gripLearn, NULL, NULL };
static ALLEYCAT_MENU_INT sSlipGain = { "Slide steer", ALLEYCAT_CFG_SLIP_GAIN, &gAlleycat.slipGain, 0, 200, 10, "%", "off" };
static ALLEYCAT_MENU_INT sSlipLift = { "Slide lift", ALLEYCAT_CFG_SLIP_LIFT, &gAlleycat.slipLift, 0, 400, 10, "", "off" };
static ALLEYCAT_MENU_INT sWheelLift = { "Lock lift", ALLEYCAT_CFG_WHEEL_LIFT, &gAlleycat.wheelLift, 0, 511, 20, "", "off" };
static ALLEYCAT_MENU_INT sFastSteer = { "Fast steer to", ALLEYCAT_CFG_FAST_STEER_MAX, &gAlleycat.fastSteerMax, 20, 255, 10, "", NULL };
static ALLEYCAT_MENU_INT sHandbrake = { "Handbrake to", ALLEYCAT_CFG_HANDBRAKE_MAX, &gAlleycat.handbrakeMax, 0, 255, 10, "", "never" };

/* Players */
static ALLEYCAT_MENU_TOGGLE sFollow = { "Follow players", ALLEYCAT_CFG_FOLLOW, &gAlleycat.followEnabled, NULL, NULL };
static ALLEYCAT_MENU_TOGGLE sRam = { "Pursuit: ram", ALLEYCAT_CFG_PURSUIT_RAM, &gAlleycat.pursuitRam, NULL, NULL };
static ALLEYCAT_MENU_TOGGLE sFlee = { "Flee players", ALLEYCAT_CFG_FLEE, &gAlleycat.fleeEnabled, NULL, NULL };
static ALLEYCAT_MENU_TOGGLE sFleePolice = { "Flee police", ALLEYCAT_CFG_FLEE_POLICE, &gAlleycat.fleePolice, NULL, NULL };

/* Drive to */
static ALLEYCAT_MENU_TOGGLE sDestStyle = { "Style", ALLEYCAT_CFG_DEST_STYLE, &gAlleycat.destStyle, "Fast", "Traffic" };

/* the page's own */
static ALLEYCAT_MENU_TOGGLE sShortcut = { "L2 shortcut", ALLEYCAT_CFG_MENU_SHORTCUT, &gAlleycat.menuShortcut, NULL, NULL };

/* Evade */
static ALLEYCAT_MENU_INT sPace = { "Pace", ALLEYCAT_CFG_PACE_PCT, &gAlleycat.pacePct, 0, 100, 5, "% over limit", NULL };
static ALLEYCAT_MENU_TOGGLE sLights = { "Red lights", ALLEYCAT_CFG_RUN_LIGHTS, &gAlleycat.runLights, "Run", "Stop" };
static ALLEYCAT_MENU_INT sCopClearance = { "Cop clearance", ALLEYCAT_CFG_COP_CLEARANCE, &gAlleycat.copClearance, 1000, 20000, 500, "", NULL };

/* Display */
static ALLEYCAT_MENU_TOGGLE sRoadView = { "Road view", ALLEYCAT_CFG_VIZ_ROAD, &gAlleycat.vizRoad, NULL, NULL };
static ALLEYCAT_MENU_TOGGLE sPathView = { "Path view", ALLEYCAT_CFG_VIZ_PATH, &gAlleycat.vizPath, NULL, NULL };
static ALLEYCAT_MENU_TOGGLE sFeelView = { "Feelers & dodge", ALLEYCAT_CFG_VIZ_FEEL, &gAlleycat.vizFeel, NULL, NULL };
static ALLEYCAT_MENU_TOGGLE sGridView = { "Grid view", ALLEYCAT_CFG_VIZ_GRID, &gAlleycat.vizGrid, NULL, NULL };
static ALLEYCAT_MENU_TOGGLE sHud = { "HUD lines", ALLEYCAT_CFG_VIZ_HUD, &gAlleycat.vizHud, NULL, NULL };

/* Debug */
static ALLEYCAT_MENU_TOGGLE sPlanLog = { "Plan log", ALLEYCAT_CFG_PLAN_LOG, &gAlleycat.planLog, NULL, NULL };

/* ------------------------------------------------------------------ */
/* the pages                                                            */
/* ------------------------------------------------------------------ */

#define ROW_INT(desc)		{ NULL, AlleycatMenuLabelInt, AlleycatMenuActInt, &desc, NULL, 1 }
#define ROW_TOGGLE(desc)	{ NULL, AlleycatMenuLabelToggle, AlleycatMenuActToggle, &desc, NULL, 0 }
#define ROW_BACK			{ "Back", NULL, AlleycatMenuActBack, NULL, NULL, 0 }
#define ROW_SUB(title, page)	{ title, NULL, NULL, NULL, &page, 0 }

#define PAGE(var, title, items, id)	\
	static const JER_PAUSE_MENU var = { title, items, (int)(sizeof(items) / sizeof(items[0])), id }

static const JER_PAUSE_MENU_ITEM sDrivingItems[] =
{
	{ NULL, AlleycatMenuLabelFeel, AlleycatMenuActFeel, NULL, NULL, 1 },
	ROW_INT(sSpeedScale),
	ROW_INT(sTopSpeed),
	ROW_INT(sCornerG),
	ROW_INT(sLookAhead),
	ROW_TOGGLE(sImmune),
	ROW_BACK,
};
PAGE(sDrivingMenu, "Driving", sDrivingItems, "alleycat.driving");

static const JER_PAUSE_MENU_ITEM sHandlingItems[] =
{
	ROW_TOGGLE(sGripLearn),
	{ NULL, AlleycatMenuLabelCarGrip, NULL, NULL, NULL, 0 },
	ROW_INT(sSlipGain),
	ROW_INT(sSlipLift),
	ROW_INT(sWheelLift),
	ROW_INT(sFastSteer),
	ROW_INT(sHandbrake),
	ROW_BACK,
};
PAGE(sHandlingMenu, "Handling", sHandlingItems, "alleycat.handling");

static const JER_PAUSE_MENU_ITEM sPlayersItems[] =
{
	{ NULL, AlleycatMenuLabelTarget, AlleycatMenuActTarget, NULL, NULL, 1 },
	ROW_TOGGLE(sFollow),
	ROW_TOGGLE(sRam),
	ROW_TOGGLE(sFlee),
	ROW_TOGGLE(sFleePolice),
	ROW_BACK,
};
PAGE(sPlayersMenu, "Players", sPlayersItems, "alleycat.players");

static const JER_PAUSE_MENU_ITEM sDriveToItems[] =
{
	{ "Pick destination on map", NULL, AlleycatMapPickStart, NULL, NULL, 0 },
	ROW_TOGGLE(sDestStyle),
	{ NULL, AlleycatMenuLabelDest, NULL, NULL, NULL, 0 },
	{ "Cancel destination", NULL, AlleycatMenuActDestCancel, NULL, NULL, 0 },
	ROW_BACK,
};
PAGE(sDriveToMenu, "Drive to", sDriveToItems, "alleycat.driveto");

static const JER_PAUSE_MENU_ITEM sEvadeItems[] =
{
	ROW_INT(sPace),
	ROW_TOGGLE(sLights),
	ROW_INT(sCopClearance),
	{ NULL, AlleycatMenuLabelMaxSteer, AlleycatMenuActMaxSteer, NULL, NULL, 1 },
	{ NULL, AlleycatMenuLabelRoadLimit, NULL, NULL, NULL, 0 },
	ROW_BACK,
};
PAGE(sEvadeMenu, "Evade settings", sEvadeItems, "alleycat.evade");

static const JER_PAUSE_MENU_ITEM sDisplayItems[] =
{
	ROW_TOGGLE(sRoadView),
	ROW_TOGGLE(sPathView),
	ROW_TOGGLE(sFeelView),
	ROW_TOGGLE(sGridView),
	ROW_TOGGLE(sHud),
	ROW_BACK,
};
PAGE(sDisplayMenu, "Display", sDisplayItems, "alleycat.display");

static const JER_PAUSE_MENU_ITEM sDebugItems[] =
{
	{ NULL, AlleycatMenuLabelTrace, AlleycatMenuActTrace, NULL, NULL, 1 },
	ROW_TOGGLE(sPlanLog),
	{ NULL, AlleycatMenuLabelDump, AlleycatMenuActDump, NULL, NULL, 0 },
	{ NULL, AlleycatMenuLabelDebugSteer, NULL, NULL, NULL, 0 },
	{ NULL, AlleycatMenuLabelDebugAim, NULL, NULL, NULL, 0 },
	{ NULL, AlleycatMenuLabelDebugViz, NULL, NULL, NULL, 0 },
	ROW_BACK,
};
PAGE(sDebugMenu, "Debug", sDebugItems, "alleycat.debug");

static const JER_PAUSE_MENU_ITEM sMainItems[] =
{
	{ NULL, AlleycatMenuLabelBehavior, AlleycatMenuActBehavior, NULL, NULL, 1 },
	ROW_SUB("Driving", sDrivingMenu),
	ROW_SUB("Handling", sHandlingMenu),
	ROW_SUB("Players", sPlayersMenu),
	ROW_SUB("Drive to", sDriveToMenu),
	ROW_SUB("Evade settings", sEvadeMenu),
	ROW_SUB("Display", sDisplayMenu),
	ROW_SUB("Debug", sDebugMenu),
	ROW_TOGGLE(sShortcut),
	{ "Close", NULL, AlleycatMenuActClose, NULL, NULL, 0 },
};
PAGE(sMainMenu, "Alleycat", sMainItems, ALLEYCAT_PAGE_ID);

void AlleycatMenuRegister(void)
{
	jer_pause_menu_register(&sMainMenu);
}
