/*
 * alleycat_internal.h -- glue shared BETWEEN Alleycat's own source files.
 *
 * Included only by the engine-side files (everything except the pure
 * alleycat_mapgrid / alleycat_star / alleycat_local, which deliberately include only
 * alleycat_map.h so a host test can link them with no engine present).
 *
 * FILE MAP
 *
 *   module
 *     alleycat.c             entry: registers the module, the hooks, the shared state
 *     alleycat_config.c      the tunables (read from / written to Alleycat.ini)
 *     alleycat_log.c         the state line and the steer/drive traces
 *     alleycat_hud.c         the top-left HUD corner
 *     alleycat_immune.c      immunity (no damage, no wanted level)
 *     alleycat_viz.c         debug drawing: grid / path / road graph
 *
 *   the world and the planner (the first four are PURE: no engine, host-tested)
 *     alleycat_map.{h,c}     the occupancy grid, built from engine probes (world-anchored)
 *     alleycat_mapgrid.c     the pure grid queries + cost model + polyline geometry
 *     alleycat_star.{h,c}    A* over the grid, smoothed by line of sight
 *     alleycat_local.{h,c}   the local search ("get back to a road", bolt-holes)
 *     alleycat_road.{h,c}    the engine road graph (surfaces + ConnectIdx) as nodes/edges
 *     alleycat_dump.c        writes the road graph to a file
 *
 *   the driver (alleycat_drive.h is what a behavior calls; alleycat_drive_priv.h
 *   is the seams between these)
 *     alleycat_plan.c        the window, the route, the corners ahead, the aim
 *     alleycat_speed.c       corner/braking model + the grip learner
 *     alleycat_feel.c        feelers and the traffic probe
 *     alleycat_pad.c         the pad: steering, throttle, brake, stuck recovery
 *     alleycat_traction.c    counter-steer and traction (what to do about a slide)
 *     alleycat_car.c         the player's car and what it is doing (speed, slip)
 *     alleycat_roadinfo.c    the road under the car: speed limit, traffic lights
 *     alleycat_rand.c        the run RNG
 *     alleycat_drive.c       the per-level reset
 *
 *   the behaviors (alleycat_behavior.h; alleycat_behavior_priv.h is the seams)
 *     alleycat_behavior.c    the table: mode id -> name -> tick
 *     alleycat_goal.c        destinations, bolt-holes, arrival
 *     alleycat_wander.c      Joyride and Pursuit
 *     alleycat_evade.c       Evade
 *     alleycat_driveto.c     Drive to: a map destination, Traffic or Fast
 *     alleycat_lights.c      stopping for a red light (Evade and Drive to)
 *     alleycat_dest.c        the destination: bounds, road snap, arrival
 *     alleycat_mappick.c     the map cursor that picks it, and its blip
 *     alleycat_follow.{h,c}  who the AI chases in multiplayer; the police Evade keeps clear of
 *     alleycat_target.c      the target-player setting: who a player behavior is about
 *
 *   the settings page (alleycat_menu_priv.h)
 *     alleycat_menu.c        L2 opens it (if menu_shortcut is on); the keys that closed it stay off the car
 *     alleycat_menu_pages.c  what is on the pages, in what order
 *     alleycat_menu_rows.c   how a number / switch / choice row behaves
 */

#ifndef ALLEYCAT_INTERNAL_H
#define ALLEYCAT_INTERNAL_H

#include "jericho.h"
#include "driver2.h"	/* CAR_DATA, VECTOR, ... */

#include "alleycat.h"
#include "alleycat_map.h"
#include "alleycat_star.h"
#include "alleycat_local.h"
#include "alleycat_road.h"
#include "alleycat_drive.h"
#include "alleycat_follow.h"

/* ------------------------------------------------------------------ */
/* the module's single live state                                       */
/* ------------------------------------------------------------------ */

typedef struct ALLEYCAT_STATE
{
	JERICHO_CONTEXT* ctx;
	int	frame;			/* frames since load, for the config refresh */
	int	tick;			/* frames since load, the driver's clock */

	/* tunables, re-read from JERICHO/CONFIG/Alleycat.ini every so often */
	int	enabled;
	int	mode;			/* active behavior id (ALLEYCAT_MODE_*, 0 = manual) */
	int	immune;			/* while driving: no damage, no wanted level */

	/* MULTIPLAYER FOLLOW (alleycat_follow.c): when a session is live and this
	 * machine is not the host, the PURSUIT behavior drives to the HOST's car
	 * instead of a random road sample, then idles within followClearance of it
	 * (or rams it when pursuitRam is on). */
	int	followEnabled;		/* 1 = chase the host (config `follow`) */
	int	followClearance;	/* hold this far from the target (config `follow_clearance`) */
	int	followCar;		/* TEST LEVER: CAR_DATA index to follow, -1 = off */
	int	followRange;		/* give the host up past this distance; 0 = unlimited */
	int	pursuitRam;		/* 1 = no clearance hold, drive into the target */
	int	followActive;		/* last frame: we had a target to follow */
	int	followDist;		/* last frame: distance to it (world units, clamped) */

	/* MULTIPLAYER, the host's half (alleycat_follow.c): the host RUNS FROM the
	 * nearest other player, so a joining follower has something to chase. */
	int	fleeEnabled;		/* 1 = run from the peers when we are the host */
	int	fleeCar;		/* TEST LEVER: CAR_DATA index to run from, -1 = off */
	int	fleeHost;		/* 1 = a CLIENT runs from the HOST (0 = off, so a
					 * joining AI still CHASES the host by default) */
	int	fleeActive;		/* last frame: we were fleeing */
	int	fleePolice;		/* 1 = run from the police when they are after us */
	int	policeActive;		/* last frame: the cop we were running from was police */
	int	panicFlee;		/* last frame: running flat out (police) - see AlleycatSpeedTarget */
	int	panicWheelspin;		/* 1 = may use the wheelspin launch while panicking */
	int	panicOffroad;		/* offroad_cost to use while being chased - see alleycat.h */
	int	panicLookAhead;		/* extra aim look-ahead while being chased (world units) */
	int	followCarId;		/* CAR_DATA index being followed/run from, -1 = none */
	int	targetPlayer;		/* who a player behavior is about (ALLEYCAT_TARGET_*, or a player id) */

	/* DRIVE TO (alleycat_dest.c / alleycat_driveto.c): a point on this level */
	int	destStyle;		/* ALLEYCAT_DEST_TRAFFIC / _FAST */
	int	destSet;		/* 1 = there is a destination */
	int	destX, destZ;		/* it, in world units, already inside the level */
	int	destSnapped;		/* 1 = pulled onto the nearest road sample of the planner's grid */
	int	destArrived;		/* 1 = there: braking to a stop, then handed back to Manual */
	int	destArrivedAt;		/* tick of arrival */
	int	menuShortcut;		/* 1 = L2 opens the Alleycat page */

	int	yawLead;		/* steering damper: frames of yaw the aim leads by */
	int	steerTrace;		/* log a compact steering-loop line every N frames (0 = off) */
	int	lastPred;		/* the damped heading error the steer decision used */
	int	lastWheel;		/* the front wheel angle AFTER the pad was applied (handling.c) */
	int	pacePct;		/* Evade: cruise pace above the road limit (%) */
	int	topSpeed;		/* flat-out speed cap (0..255) */
	int	runLights;		/* Evade: 1 = never stop at lights; 0 = stop for red/amber unless chased */
	int	replanMs;		/* route refresh period */
	int	replanMove;		/* goal drift (world units) that forces a replan */
	int	lookAhead;		/* steer at the first waypoint at least this far out */
	int	avoidDist;		/* start slowing for a car ahead within this range */
	int	copClearance;		/* Evade: a cop closer than this counts as a threat */
	int	maxSteer;		/* Evade: wheel-angle cap (352+ = none, see alleycat.h) */

	/* visualization layers */
	int	vizGrid;
	int	vizRoad;
	int	vizPath;
	int	vizHud;

	/* the current plan. Single-threaded, one plan at a time. */
	ALLEYCAT_MAP	map;
	ALLEYCAT_PATH	path;
	ALLEYCAT_GOAL	goal;
	int	plannedAt;		/* frame the plan was made on */
	int	goalX, goalZ;		/* the goal the plan was made for */
	int	havePlan;		/* 0 before the first successful plan */
	int	incomplete;		/* 1 while the current plan is a partial route */
	int	aimX, aimZ;		/* the point the driver is steering at this frame */
	int	lastDiff;		/* last signed heading error (game units) */
	int	lastBias;		/* last feeler steering bias (game units) */
	int	lastPad;		/* last pad the driver produced */
	int	stuckFrames;		/* frames at a standstill, for the recovery trigger */
	int	recoverFrames;	/* frames left in the reverse burst (0 = not recovering) */
	int	aimLook;		/* the look-ahead distance the aim actually used this frame */
	int	aimDist;		/* how far ahead the chosen aim point sits (world units) */
	int	aimPathDir;		/* the PATH's own direction where the aim sits (0..4095) */
	int	aimOff;		/* how far the car is OFF the planned line (cross-track) */
	int	lastSteerDir;		/* -1/0/+1: hysteresis on the steer command */
	int	wantHandbrake;		/* set for a wall-evasion tight turn (applied via handled) */

	/* car handling (alleycat_pad.c, alleycat_traction.c, alleycat_speed.c) */
	int	slipGain;		/* percent of the slip beyond a normal angle added to the steer error */
	int	slipLift;		/* slip (game units) beyond which the throttle is lifted; 0 = never */
	int	wheelLift;		/* front wheel angle beyond which power is lifted at speed; 0 = never */
	int	fastSteerMax;		/* the L1 fast steer is used for ordinary corrections up to this speed */
	int	handbrakeMax;		/* the wall-evasion handbrake is used only up to this speed */
	int	gripLearn;		/* 1 = adapt the corner grip budget to what the car does */
	int	gripLearned;		/* the learned scale, percent (100 = as configured) */
	int	slipSteer;		/* last frame: the slide correction added to the steer error */
	int	tractionLift;		/* last frame: 0 none, 1 slid, 2 wheel at lock, 3 brake released */
	int	aimClip;		/* last frame: percent of the look-ahead kept after the line-of-sight clip */

	/* corner-speed model (phase: car dynamics) */
	int	cornerG;		/* lateral-g budget: folds grip + units into one knob */
	int	brakeG;			/* braking authority, for the braking-distance term */
	int	cornerGc, brakeGc;	/* the two above in hundredths (fixed point; what the speed model uses) */
	int	cornerGeom;		/* config corner_geom */
	int	cornerLookahead;	/* how far ahead the plan is scanned for corners */
	int	speedScale;		/* the target speed as a percentage (100 = as computed) */
	int	turnCost;		/* A* extra cost for a direction change between samples */
	int	offroadCost;		/* A* extra cost for an off-road sample (the road preference) */
	int	targetSpeed;		/* grip-limited speed the driver may carry now */
	int	gripPct;		/* 100 = hooked up, falling as the car slides */

	/* what the car is actually doing, read every driving frame */
	ALLEYCAT_CARSTATE carState;
	int	prevDir;		/* last frame's heading, for the yaw in game units */
	int	reposition;		/* stuck: pick a WILD new destination, not a near one */

	/* the corner the plan leads into (alleycat_drive.c) */
	ALLEYCAT_CURVE	curve;

	/* a dump the menu / config asked for, serviced when the world is loaded */
	int	dumpRequested;

	/* debug: a fixed aim heading (game units), or -1 to use the plan */
	int	aimTest;

	/* set by the stuck recovery: a behavior should pick a fresh destination
	 * rather than keep driving at one it cannot reach */
	int	forceNewGoal;

	/* the follow behavior's tangential detour: while tanActive, drive to
	 * (tanX, tanZ) -- a spot SIDEWAYS to the target -- before re-routing */
	int	tanX, tanZ;
	int	tanActive;

	/* the engine road graph (built on demand; see alleycat_road.c) */
	ALLEYCAT_ROAD_GRAPH road;
	int	roadBuilt;

	/* the road's own speed limit where the car is (civ_ai.c speedLimits[] for
	 * the surface's ROAD_SPEED_LIMIT id), re-read by Evade every frame; the
	 * cruise pace is this plus pace_pct */
	int	roadLimit;

	/* EVADE (alleycat_behavior.c): keep clear of the police */
	int	speedCap;		/* cruise cap on the target speed, 0 = none (AlleycatSpeedTarget) */
	int	steerCap;		/* wheel-angle cap on the steering pad, 0 = none */
	int	evadeActive;		/* last frame: a cop was inside cop_clearance */
	int	lightHold;		/* last frame: stopped for a light */
	int	evadeCopDist;		/* last frame: distance to the nearest cop (clamped), 0 = none */

	int	mapBuiltAt;		/* tick of the last occupancy build (one per frame) */

	/* what the last driving frame saw and did, for the dev instrumentation
	 * (alleycat_nav.c) and the steering controller (alleycat_pad.c) */
	int	feelMask;		/* feelers that read blocked: bit0 +512, bit1 +256, bit2 -256, bit3 -512, bit4 nose */
	int	aheadDist;		/* distance to the traffic car ahead (world units), -1 = none */
	int	phase;			/* 0 driving, 1 reverse burst, 2 handbrake turn, 3 wall brake */
	int	feelAdv;		/* config feel_adv */
	int	turn3;			/* config turn3: low-speed three-point turn when the aim is far off the nose */
	int	probeBody;		/* config probe_body: scenery probes at the car body's height, not the ground */
	int	stuckAdv;		/* config stuck_adv */
	int	recoverAdv;		/* config recover_adv */
	int	flipRecover;		/* config flip_recover */
	int	routeGlobal;		/* config route_global: far goals routed over the road graph */
	int	steerAnalog;		/* config steer_analog: 1 = proportional steering through the engine's analog path */
	int	steerUse;		/* this frame: the CAR_PAD hook should apply steerS as the analog stick */
	int	steerS;			/* analog stick value (-127..127) the controller asked for */
	int	steerW;			/* the front wheel angle the controller asked for (wheel_angle units) */
} ALLEYCAT_STATE;

/* One instance, defined in alleycat.c, shared by every engine-side file. The game
 * loop is single-threaded, so a plain global is the honest representation. */
extern ALLEYCAT_STATE gAlleycat;

#include "alleycat_nav.h"

/* ------------------------------------------------------------------ */
/* shared helpers                                                       */
/* ------------------------------------------------------------------ */

/* Re-read every tunable from the config cache. Called once at registration and
 * periodically from the frame hook. */
void AlleycatRefreshConfig(void);

/* Once, before the first read: move an old Alleycat.ini's retuned defaults to the new ones. */
void AlleycatMigrateConfig(void);

/* Write the tunables back once at boot so Alleycat.ini materialises with every
 * knob visible (the debugorbit/testmode pattern). */
void AlleycatWriteConfigDefaults(void);

/* Build the engine road graph once, the first time a world is loaded. Returns 1
 * when the graph is available. Logs the counts, and (first build) cross-checks
 * its edges against the engine's own ConnectIdx. */
int AlleycatEnsureRoadGraph(void);

/* The same scenery test CellEmpty makes, with the SMASHABLE branch KEPT - it only
 * ADDS the objects CellEmpty skips (light posts, fencing, chairs), so it can
 * never report something safe as blocked. Defined in alleycat_map.c; used by the
 * occupancy grid (so the A* routes around them) and by the steering feelers. */
int AlleycatMapCellHasSmashable(VECTOR* p, int radius);

/* JER_EVENT_DRAW_WORLD handler (alleycat_viz.c): draws the enabled debug layers. */
int AlleycatOnDrawWorld(void* userdata, void* args);

/* lines drawn by the last AlleycatOnDrawWorld, for the readout */
int AlleycatVizLines(void);

/* the settings page (alleycat_menu.c): a jer_pause_menu page, registered from the
 * module entry. AlleycatMenuTick watches L2 (the PHYSICAL pad) and opens the pause
 * on the page; AlleycatMenuForceOpen does that directly. */
void AlleycatMenuRegister(void);
void AlleycatMenuTick(void);
void AlleycatMenuForceOpen(void);

/* ---- Drive to (alleycat_dest.c): the destination, its bounds and its road ---- */

/* Take a world point from the map: clamp it inside the level (a margin off the edge, so
 * the planner has ground to sample), pull it onto the nearest road where the engine can
 * answer for it, store it and switch to the Drive-to behavior. */
void AlleycatDestSet(int x, int z, int y);

/* Forget the destination; if Drive to is the behavior, hand the car back to Manual. */
void AlleycatDestCancel(void);

/* Once the destination is inside the planner's window, pull it onto the nearest road
 * sample of THAT grid, once (the engine could not say where a far road was). */
void AlleycatDestRefine(void);

/* alleycat_mappick.c: the map cursor that picks the destination, and the destination's blip
 * on the map. The row action (a pause menu item) opens the fullscreen map. */
int  AlleycatMapPickStart(void* userdata, int direction);
void AlleycatMapPickRegister(JERICHO_CONTEXT* ctx);

/* CAR_PAD_* / MPAD_* bits the live car must not see this frame: the keys that
 * closed the pause from the page, while they are still held. 0 otherwise. */
unsigned int AlleycatMenuPadMask(void);

/* alleycat_log.c: one log line when the drive's state changes (nothing otherwise),
 * and the steer_trace lines (the steering loop every N frames; the 35-field drive
 * line once a second). `inPad` is the pad the engine offered, `pad` the one returned. */
void AlleycatLogState(const char* why);
void AlleycatTraceSteer(CAR_DATA* car, unsigned int inPad, unsigned int pad);
void AlleycatTraceDrive(void);

/* alleycat_hud.c: the top-left HUD lines (jer_hud_panel slots 6-9, while viz_hud is on) */
void AlleycatHudUpdate(void);
void AlleycatHudClear(void);

/* alleycat_immune.c: while Alleycat drives with `immune` on, no damage totals the car
 * (the GET_BUDDHA hook) and the wanted level is held at zero (called every frame). */
int  AlleycatImmuneActive(void);
void AlleycatClearWanted(void);
int  AlleycatOnGetBuddha(void* userdata, void* args);

#endif /* ALLEYCAT_INTERNAL_H */
