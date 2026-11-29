/*
 * alleycat.h — public contract of the Alleycat module.
 *
 * Alleycat drives the player's car with A* pathfinding over an engine occupancy
 * grid, plus a small set of modular behaviors (joyride, pursuit, evade).
 * It is a COMPILED-IN (deep) module: it reads the game's car/player globals,
 * the compiled-in road graph (JerRoadInfoAt) and draws 3D debug lines
 * (Debug_AddLineDepth) directly, like the mp module it borrows the AI search
 * code from.
 *
 * Tunables are stored with the JERICHO config API under the "Alleycat"
 * namespace (JERICHO/CONFIG/Alleycat.ini) and are re-read live, so the module's
 * own menu (or any other module) can adjust them with
 * jer_config_set_int("Alleycat", KEY, value).
 */

#ifndef ALLEYCAT_H
#define ALLEYCAT_H

/* master switch: 0 disables all behavior */
#define ALLEYCAT_CFG_ENABLED           "enabled"

/* the active behavior (see alleycat_behavior.h). Manual = 0. */
#define ALLEYCAT_CFG_MODE              "mode"

/* evade: cruise pace above the road's own speed limit (civ_ai.c speedLimits[]
 * for the surface under the car), in percent (25 = +25%). Not applied once the
 * police are actually chasing - then it is flat out. */
#define ALLEYCAT_CFG_PACE_PCT          "pace_pct"

/* every behavior: the overall speed cap (u_char maxSpeed scale, 0..255;
 * 255 = flat out) */
#define ALLEYCAT_CFG_TOP_SPEED         "top_speed"

/* evade: 1 = never stop at traffic lights. 0 = stop for a red (or an amber
 * still more than ~600 units off) on the exit the car is entering by, read the
 * way the engine's red-light felony reads it (felony.c) - unless being chased. */
#define ALLEYCAT_CFG_RUN_LIGHTS        "run_lights"

/* how often a route is refreshed, in ms */
#define ALLEYCAT_CFG_REPLAN_MS         "replan_ms"

/* world units a goal may drift before a replan */
#define ALLEYCAT_CFG_REPLAN_MOVE       "replan_move"

/* steer at the furthest waypoint at least this far out (world units) */
#define ALLEYCAT_CFG_LOOK_AHEAD        "look_ahead"

/* Traffic/wall avoidance: start slowing for a car ahead within this range, in
 * world units. Capped at ALLEYCAT_AVOID_MAX - a car does not brake for traffic half
 * a street away - and a larger value is logged rather than silently ignored. */
#define ALLEYCAT_CFG_AVOID_DIST        "avoid_dist"

/* The hard cap on `avoid_dist`, in world units. See ALLEYCAT_CFG_AVOID_DIST. */
#define ALLEYCAT_AVOID_MAX             1200

/* evade: a police car (pursuer, patrolling cop, MP cop player) closer than this
 * (world units) is a threat to leave; released at 1.25x, so the edge does not
 * flicker */
#define ALLEYCAT_CFG_COP_CLEARANCE     "cop_clearance"

/* evade: a cap on the front wheel angle (wheel_angle units). Alleycat steers at the
 * regular D-pad rate, which the engine tops out at 352 (handling.c), so the
 * default 512 is NO cap; e.g. 200 gives a gentler line. Never applied to the
 * emergency wall-evasion turn or the reverse burst. */
#define ALLEYCAT_CFG_MAX_STEER         "max_steer"

/* the corner-speed model: a lateral-g budget (bigger = the car carries more
 * speed through the same curve), the braking authority used for the
 * braking-distance term, and how far ahead the plan is scanned for corners */
#define ALLEYCAT_CFG_CORNER_G          "corner_g"
#define ALLEYCAT_CFG_BRAKE_GAIN        "brake_gain"
/* fixed-point forms of the two: hundredths (corner_g_c = 250 is 2.5). 0 = use the whole-number key above. */
#define ALLEYCAT_CFG_CORNER_G_C        "corner_g_c"
#define ALLEYCAT_CFG_BRAKE_GAIN_C      "brake_gain_c"
/* corner_geom: 1 = a corner's radius is the arc that fits the turn at its vertex (alleycat_speed.c), 0 = span/angle (default: 1 ran slower and crashed more, see progress.md) */
#define ALLEYCAT_CFG_CORNER_GEOM       "corner_geom"
#define ALLEYCAT_CFG_CORNER_LOOKAHEAD  "corner_lookahead"

/* overall aggression: the corner target speed as a percentage (100 = as the
 * grip model computes it, lower = more cautious) */
#define ALLEYCAT_CFG_SPEED_SCALE       "speed_scale"

/* A* route shaping: extra cost for changing direction between grid samples, so
 * the planner prefers straight roads over a wiggly staircase (0 = off) */
#define ALLEYCAT_CFG_TURN_COST         "turn_cost"

/* How much dearer an OFF-ROAD sample is than an on-road one (on-road is 100).
 * The road network is a PREFERENCE, never a wall: the planner takes the roads
 * when they go the same way as the target, and still leaves them to reach a goal
 * that is not on one. */
#define ALLEYCAT_CFG_OFFROAD_COST      "offroad_cost"

/* CAR HANDLING. A car carries momentum and its velocity can point somewhere other
 * than its nose; that angle is the slip, and these knobs say what the driver does
 * about it (alleycat_pad.c, alleycat_traction.c, alleycat_speed.c). Defaults are
 * starting points for a heavy car: tune them live from the Handling page.
 *
 * `slip_gain`: in a slide, the percentage of the slip BEYOND an ordinary cornering
 * angle that is added to the steering error - counter-steer in a tail slide, and a
 * measure of unwinding the lock in a push. 0 = steer only at the aim, as before. */
#define ALLEYCAT_CFG_SLIP_GAIN         "slip_gain"

/* `slip_lift`: the slip angle (game units, 4096 = a full turn; 220 ~ 19 degrees)
 * past which the throttle is lifted, and - at 1.5x - the brake is released.
 * 0 = never lift for a slide. */
#define ALLEYCAT_CFG_SLIP_LIFT         "slip_lift"

/* `wheel_lift`: the front wheel angle past which the throttle is lifted while the
 * car is fast (352 = the engine's regular lock). 0 = never. */
#define ALLEYCAT_CFG_WHEEL_LIFT        "wheel_lift"

/* `fast_steer_max`: the L1 fast steer (64 a frame instead of 32) is used for ordinary
 * corrections only up to this speed; above it only for a heading error well past a
 * normal turn. A heavy car snapped to lock at speed is a spin. */
#define ALLEYCAT_CFG_FAST_STEER_MAX    "fast_steer_max"

/* `handbrake_max`: the wall-evasion handbrake turn is used only up to this speed;
 * faster than that the driver brakes and steers for the open side instead. */
#define ALLEYCAT_CFG_HANDBRAKE_MAX     "handbrake_max"

/* `grip_learn`: 1 = adapt the corner grip budget (`corner_g`) to what the car does:
 * it is cut while the car slides and handed back, slowly, while it corners clean, so
 * a heavy truck and a light coupe each find their own corner speeds. 0 = fixed. */
#define ALLEYCAT_CFG_GRIP_LEARN        "grip_learn"

/* visualization layers (0/1) */
#define ALLEYCAT_CFG_VIZ_GRID          "viz_grid"
#define ALLEYCAT_CFG_VIZ_ROAD          "viz_road"
#define ALLEYCAT_CFG_VIZ_PATH          "viz_path"
#define ALLEYCAT_CFG_VIZ_HUD           "viz_hud"

/* dump the road graph to a file the next chance the world is loaded (0/1);
 * the module clears it back to 0 after writing. */
#define ALLEYCAT_CFG_DUMP_NOW          "dump_now"

/* force the control menu open on the next config refresh (0/1), for a headless
 * capture; the module clears it back to 0. */
#define ALLEYCAT_CFG_MENU_OPEN         "menu_open"

/* while Alleycat is driving: make the player's car immune (no damage totals it,
 * via JER_EVENT_GET_BUDDHA) and keep the wanted level at zero, so the car is not
 * destroyed and no cop sirens chase the test drive (1 = on). OFF by default (0):
 * with it on no pursuit ever starts, so flee_police and Evade's run are inert. */
#define ALLEYCAT_CFG_IMMUNE            "immune"

/* MULTIPLAYER: while a session is live (and this machine is NOT the host), the
 * PURSUIT behavior targets the HOST's car (on a dedicated server, which has no
 * host player, the NEAREST other player's car), so the AI car tails the host
 * around the map and holds a clearance instead of driving into them. 0 keeps
 * the plain random wander (1 = on). See alleycat_follow.c. */
#define ALLEYCAT_CFG_FOLLOW            "follow"

/* the clearance held from the followed car, in world units: within this the AI
 * car stops and idles rather than closing the last stretch into the host. */
#define ALLEYCAT_CFG_FOLLOW_CLEARANCE  "follow_clearance"

/* how far (world units) the followed car may get before the AI gives it up and
 * goes back to wandering. 0 (the default) = NO LIMIT: the chase is CHUNKED, not
 * truncated - the plan goal is clamped to the planner's window and re-planned as
 * the car closes, so an unlimited chase still crosses a whole city. */
#define ALLEYCAT_CFG_FOLLOW_RANGE      "follow_range"

/* PURSUIT: what to do when it reaches the target. 0 (the default) = hold
 * follow_clearance and idle. 1 = no clearance hold: drive straight at the
 * target to ram/destroy it (the target is never treated as traffic, so the
 * driver does not brake for it). */
#define ALLEYCAT_CFG_PURSUIT_RAM       "pursuit_ram"

/* TEST LEVER: a CAR_DATA index to follow with NO session at all (-1 = off), so
 * the approach + clearance + idle can be exercised in single player. */
#define ALLEYCAT_CFG_FOLLOW_CAR        "follow_car"

/* MULTIPLAYER, the other half: while a session is live and this machine IS the
 * host, run FROM the nearest other player instead of wandering - the host-side
 * counterpart of the follow, so a joining AI car has something to chase. 0 turns
 * it off (1 = on). */
#define ALLEYCAT_CFG_FLEE              "flee"

/* TEST LEVER: a CAR_DATA index to run FROM with no session (-1 = off). */
#define ALLEYCAT_CFG_FLEE_CAR          "flee_car"

/* The CLIENT half of the multiplayer flee: while a session is live and this machine
 * is a CLIENT, run FROM the host instead of driving to it. Off by default (0), so a
 * joining AI car still chases the host unless it is asked for. */
#define ALLEYCAT_CFG_FLEE_HOST         "flee_host"

/* Police: when the engine says the cops are after us (a pursuit is running or one
 * has line of sight), drop everything - follow included - and run from the nearest
 * police car FLAT OUT, then resume what we were doing once they are gone. 0 = off.
 * Needs `immune = 0` (the default), because immunity keeps the wanted level at
 * zero and so no pursuit ever starts. */
#define ALLEYCAT_CFG_FLEE_POLICE       "flee_police"

/* debug: override the aim with a FIXED heading (game units, -1 = off). Used to
 * settle the steering sign in isolation from a moving plan. */
#define ALLEYCAT_CFG_AIM_TEST          "aim_test"

/* How much the steering leads the heading error by the car's own yaw rate
 * (frames of yaw). It is the damper that stops the wheel sawing at the wheel and
 * the car oscillating up a straight - but too much of it and the wheel straightens
 * the moment the car starts turning, which reads as "it steers far too slowly". */
#define ALLEYCAT_CFG_YAW_LEAD          "yaw_lead"

/* STEER ANALOG: 1 = steer proportionally through the engine's analog stick path (alleycat_steer.c):
 * the wheel angle the path needs, held, instead of the digital bang-bang that ramps the wheel to a
 * stop and recentres it. 0 = the digital steering (kept as the fallback and for emergency maneuvers). */
#define ALLEYCAT_CFG_STEER_ANALOG      "steer_analog"
#define ALLEYCAT_CFG_PROBE_BODY        "probe_body"	/* 1 = scenery probes at the car body height (default) */
#define ALLEYCAT_CFG_TURN3             "turn3"	/* 1 = low-speed reverse-and-turn manoeuvre (default) */
#define ALLEYCAT_CFG_FEEL_ADV          "feel_adv"	/* 1 = feelers reach with speed + car-width probes (default) */
#define ALLEYCAT_CFG_STUCK_ADV         "stuck_adv"	/* 1 = progress-based stuck detection (scrape/circle/no progress) */
#define ALLEYCAT_CFG_RECOVER_ADV       "recover_adv"	/* 1 = the reverse burst checks behind it and drives out forward when it is blocked */
#define ALLEYCAT_CFG_FLIP_RECOVER      "flip_recover"	/* 1 = a car left on its roof is set back on its wheels */
#define ALLEYCAT_CFG_ROUTE_GLOBAL      "route_global"	/* 1 = far goals are routed over the road graph (default) */

/* STEER TRACE: log a compact line about the STEERING LOOP itself every N frames
 * (0 = off). The once-a-second drive line is too coarse to see a saw - this
 * prints the pad, the heading error, the damped error, the feeler bias, the
 * speed, the look-ahead and the ACTUAL front wheel angle, which is the number
 * that shows the engine yanking the wheel to centre between corrections. */
#define ALLEYCAT_CFG_STEER_TRACE       "steer_trace"

/* DEV INSTRUMENTATION (Release_dev only; alleycat_nav.c). All off by default.
 *   nav_log N        one "[AcNav]" CSV row every N driven frames (0 = off); events always log
 *   nav_viz 1        overlay: feeler rays, heading, cross-track line, destination cross
 *   nav_hud 1        HUD slots 6-9 show the nav numbers (needs viz_hud 1)
 *   dest_set 1       one-shot: Drive to (dest_x, dest_z); the module clears it
 *   test_routes N    a fixed seeded suite of N road-graph routes (teleport, Drive to, summary)
 *   test_seed, test_min, test_max (world units between a route's ends), test_timeout (seconds),
 *   test_delay (frames after level start before the first route). For a 7x faster suite
 *   set the environment variable JERICHO_FF_LATCH=1 when launching (the engine's own test latch).  */
#define ALLEYCAT_CFG_NAV_LOG           "nav_log"
#define ALLEYCAT_CFG_NAV_VIZ           "nav_viz"
#define ALLEYCAT_CFG_NAV_HUD           "nav_hud"
#define ALLEYCAT_CFG_DEST_SET          "dest_set"
#define ALLEYCAT_CFG_DEST_X            "dest_x"
#define ALLEYCAT_CFG_DEST_Z            "dest_z"
#define ALLEYCAT_CFG_TEST_ROUTES       "test_routes"
#define ALLEYCAT_CFG_TEST_SEED         "test_seed"
#define ALLEYCAT_CFG_TEST_MIN          "test_min"
#define ALLEYCAT_CFG_TEST_MAX          "test_max"
#define ALLEYCAT_CFG_TEST_TIMEOUT      "test_timeout"
#define ALLEYCAT_CFG_FLIP_TEST         "flip_test"	/* dev: roll the car onto its roof N frames into route 1 */
#define ALLEYCAT_CFG_TEST_DELAY        "test_delay"
#define ALLEYCAT_CFG_TEST_EXIT         "test_exit"	/* 1 (default) = leave the game when the suite is done */

/* WHEELSPIN launch: while panicking (running from the police), get off the line
 * with the engine's wheelspin (the Circle bind) rather than plain throttle - it
 * applies maximum thrust regardless of the pedal. It also starves the rear tyre
 * force, so it is only used STRAIGHT (see the guard in the driver). 0 = off. */
#define ALLEYCAT_CFG_PANIC_WHEELSPIN   "panic_wheelspin"

/* While being CHASED (the police case), the road preference is a liability: a car
 * that keeps snapping back onto the road loses whatever line it had, and its
 * speed with it. Two knobs answer that - weaken the pull toward the road, and
 * aim FURTHER down it so the car commits to a line instead of twitching on and
 * off it.
 *
 * `panic_offroad` replaces `offroad_cost` while panicking (0 = no road
 * preference at all, i.e. take the direct line across the ground). */
#define ALLEYCAT_CFG_PANIC_OFFROAD     "panic_offroad"

/* `panic_lookahead` is ADDED to the aim's look-ahead while panicking, in world
 * units, so the aim sits much further down the road: the car holds its speed
 * through the turn instead of correcting short and often. */
#define ALLEYCAT_CFG_PANIC_LOOKAHEAD   "panic_lookahead"

/* TARGET PLAYER: who a multiplayer behavior is about. Pursuit chases them, and
 * Joyride runs from them when `flee` is on - the behavior picks the verb, this picks
 * the player.
 *   -1  auto (the default): the host for a client, the nearest player for the host
 *   -2  the nearest other player with a car
 *   >=0 that player's id (a session's ids belong to that session: one that is not
 *       here answers "nobody", and the AI wanders) */
#define ALLEYCAT_CFG_TARGET_PLAYER     "target_player"
#define ALLEYCAT_TARGET_AUTO           (-1)
#define ALLEYCAT_TARGET_NEAREST        (-2)

/* DRIVE TO: how the Drive-to behavior drives. 0 = TRAFFIC (the road's own limit plus
 * pace_pct, stops at red lights), 1 = FAST (no pace limit, runs the lights - the swerving,
 * dodging way the game drives). The destination itself is picked on the map (menu) and
 * is not stored: it is a point in this level. */
#define ALLEYCAT_CFG_DEST_STYLE        "dest_style"
#define ALLEYCAT_DEST_TRAFFIC          0
#define ALLEYCAT_DEST_FAST             1

/* The L2 shortcut that opens the Alleycat page. 1 = on (the default). With it off the
 * page is still reached through Pause -> JERICHO Addons -> Alleycat. */
#define ALLEYCAT_CFG_MENU_SHORTCUT     "menu_shortcut"

#endif /* ALLEYCAT_H */
