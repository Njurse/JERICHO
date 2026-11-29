/*
 * alleycat_config.c -- the tunables: read from JERICHO/CONFIG/Alleycat.ini (jer_config
 * namespace "Alleycat", key names in alleycat.h), and written back once at boot so
 * the file shows every knob.
 */

#include "alleycat_internal.h"
#include "alleycat_behavior.h"

#include "jer_config.h"
#include "jer_events.h"

/* The handling defaults changed in 0.6.1 (0.5.0 cut the power too eagerly), but 0.5.0 had already
 * WRITTEN its values into Alleycat.ini, where they would shadow the new defaults for ever. So an
 * ini from before `tune_rev` 1 gets the two thresholds that moved set to the new values, once;
 * after that the file's values are the player's own and are never touched. */
#define ALLEYCAT_TUNE_REV	1

void AlleycatMigrateConfig(void)
{
	if (jer_config_get_int("Alleycat", "tune_rev", 0) >= ALLEYCAT_TUNE_REV)
		return;

	jer_config_set_int("Alleycat", ALLEYCAT_CFG_SLIP_LIFT, 220);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_WHEEL_LIFT, 320);
	jer_config_set_int("Alleycat", "tune_rev", ALLEYCAT_TUNE_REV);
}

void AlleycatRefreshConfig(void)
{
	gAlleycat.enabled = jer_config_get_int("Alleycat", ALLEYCAT_CFG_ENABLED, 1);
	gAlleycat.mode = jer_config_get_int("Alleycat", ALLEYCAT_CFG_MODE, 0);
	/* OFF by default: immunity zeroes the wanted level every frame, so with it on
	 * the police never chase and flee_police / Evade's run never fire */
	gAlleycat.immune = jer_config_get_int("Alleycat", ALLEYCAT_CFG_IMMUNE, 0);
	gAlleycat.followEnabled = jer_config_get_int("Alleycat", ALLEYCAT_CFG_FOLLOW, 1);
	gAlleycat.followClearance = jer_config_get_int("Alleycat", ALLEYCAT_CFG_FOLLOW_CLEARANCE, 1500);
	gAlleycat.followCar = jer_config_get_int("Alleycat", ALLEYCAT_CFG_FOLLOW_CAR, -1);
	gAlleycat.followRange = jer_config_get_int("Alleycat", ALLEYCAT_CFG_FOLLOW_RANGE, 0);
	gAlleycat.pursuitRam = jer_config_get_int("Alleycat", ALLEYCAT_CFG_PURSUIT_RAM, 0);
	gAlleycat.fleeEnabled = jer_config_get_int("Alleycat", ALLEYCAT_CFG_FLEE, 1);
	gAlleycat.fleeCar = jer_config_get_int("Alleycat", ALLEYCAT_CFG_FLEE_CAR, -1);
	gAlleycat.fleeHost = jer_config_get_int("Alleycat", ALLEYCAT_CFG_FLEE_HOST, 0);
	gAlleycat.fleePolice = jer_config_get_int("Alleycat", ALLEYCAT_CFG_FLEE_POLICE, 1);
	gAlleycat.panicWheelspin = jer_config_get_int("Alleycat", ALLEYCAT_CFG_PANIC_WHEELSPIN, 1);
	gAlleycat.panicOffroad = jer_config_get_int("Alleycat", ALLEYCAT_CFG_PANIC_OFFROAD, 30);
	gAlleycat.panicLookAhead = jer_config_get_int("Alleycat", ALLEYCAT_CFG_PANIC_LOOKAHEAD, 1600);
	gAlleycat.yawLead = jer_config_get_int("Alleycat", ALLEYCAT_CFG_YAW_LEAD, 4);
	gAlleycat.steerTrace = jer_config_get_int("Alleycat", ALLEYCAT_CFG_STEER_TRACE, 0);
	gAlleycat.steerAnalog = jer_config_get_int("Alleycat", ALLEYCAT_CFG_STEER_ANALOG, 1);
	gAlleycat.turn3 = jer_config_get_int("Alleycat", ALLEYCAT_CFG_TURN3, 1);
	gAlleycat.feelAdv = jer_config_get_int("Alleycat", ALLEYCAT_CFG_FEEL_ADV, 1);
	gAlleycat.probeBody = jer_config_get_int("Alleycat", ALLEYCAT_CFG_PROBE_BODY, 1);
	gAlleycat.stuckAdv = jer_config_get_int("Alleycat", ALLEYCAT_CFG_STUCK_ADV, 1);
	gAlleycat.recoverAdv = jer_config_get_int("Alleycat", ALLEYCAT_CFG_RECOVER_ADV, 1);
	gAlleycat.flipRecover = jer_config_get_int("Alleycat", ALLEYCAT_CFG_FLIP_RECOVER, 1);
	gAlleycat.routeGlobal = jer_config_get_int("Alleycat", ALLEYCAT_CFG_ROUTE_GLOBAL, 1);
	gAlleycat.aimTest = jer_config_get_int("Alleycat", ALLEYCAT_CFG_AIM_TEST, -1);
	gAlleycat.pacePct = jer_config_get_int("Alleycat", ALLEYCAT_CFG_PACE_PCT, 25);
	gAlleycat.topSpeed = jer_config_get_int("Alleycat", ALLEYCAT_CFG_TOP_SPEED, 255);
	gAlleycat.runLights = jer_config_get_int("Alleycat", ALLEYCAT_CFG_RUN_LIGHTS, 1);
	gAlleycat.replanMs = jer_config_get_int("Alleycat", ALLEYCAT_CFG_REPLAN_MS, 700);
	gAlleycat.replanMove = jer_config_get_int("Alleycat", ALLEYCAT_CFG_REPLAN_MOVE, 700);
	gAlleycat.lookAhead = jer_config_get_int("Alleycat", ALLEYCAT_CFG_LOOK_AHEAD, 1400);
	gAlleycat.avoidDist = jer_config_get_int("Alleycat", ALLEYCAT_CFG_AVOID_DIST, ALLEYCAT_AVOID_MAX);
	gAlleycat.copClearance = jer_config_get_int("Alleycat", ALLEYCAT_CFG_COP_CLEARANCE, 6000);
	gAlleycat.maxSteer = jer_config_get_int("Alleycat", ALLEYCAT_CFG_MAX_STEER, 512);
	gAlleycat.cornerG = jer_config_get_int("Alleycat", ALLEYCAT_CFG_CORNER_G, 2);
	gAlleycat.brakeG = jer_config_get_int("Alleycat", ALLEYCAT_CFG_BRAKE_GAIN, 1);
	{
		int c = jer_config_get_int("Alleycat", ALLEYCAT_CFG_CORNER_G_C, 0);
		int b = jer_config_get_int("Alleycat", ALLEYCAT_CFG_BRAKE_GAIN_C, 0);

		gAlleycat.cornerGc = c > 0 ? c : gAlleycat.cornerG * 100;
		gAlleycat.brakeGc = b > 0 ? b : gAlleycat.brakeG * 100;
		gAlleycat.cornerGeom = jer_config_get_int("Alleycat", ALLEYCAT_CFG_CORNER_GEOM, 0);
	}
	gAlleycat.cornerLookahead = jer_config_get_int("Alleycat", ALLEYCAT_CFG_CORNER_LOOKAHEAD, 6000);
	gAlleycat.speedScale = jer_config_get_int("Alleycat", ALLEYCAT_CFG_SPEED_SCALE, 100);
	gAlleycat.turnCost = jer_config_get_int("Alleycat", ALLEYCAT_CFG_TURN_COST, 80);

	/* car handling: how the driver reads slip and grip (alleycat_pad.c / alleycat_speed.c) */
	gAlleycat.slipGain = jer_config_get_int("Alleycat", ALLEYCAT_CFG_SLIP_GAIN, 60);
	gAlleycat.slipLift = jer_config_get_int("Alleycat", ALLEYCAT_CFG_SLIP_LIFT, 220);
	gAlleycat.wheelLift = jer_config_get_int("Alleycat", ALLEYCAT_CFG_WHEEL_LIFT, 320);
	gAlleycat.fastSteerMax = jer_config_get_int("Alleycat", ALLEYCAT_CFG_FAST_STEER_MAX, 90);
	gAlleycat.handbrakeMax = jer_config_get_int("Alleycat", ALLEYCAT_CFG_HANDBRAKE_MAX, 90);
	gAlleycat.targetPlayer = jer_config_get_int("Alleycat", ALLEYCAT_CFG_TARGET_PLAYER, ALLEYCAT_TARGET_AUTO);
	gAlleycat.destStyle = jer_config_get_int("Alleycat", ALLEYCAT_CFG_DEST_STYLE, ALLEYCAT_DEST_TRAFFIC);
	gAlleycat.menuShortcut = jer_config_get_int("Alleycat", ALLEYCAT_CFG_MENU_SHORTCUT, 1);
	gAlleycat.gripLearn = jer_config_get_int("Alleycat", ALLEYCAT_CFG_GRIP_LEARN, 1);
	gAlleycat.offroadCost = jer_config_get_int("Alleycat", ALLEYCAT_CFG_OFFROAD_COST, ALLEYCAT_MAP_OFFROAD_DEFAULT);

	gAlleycat.vizGrid = jer_config_get_int("Alleycat", ALLEYCAT_CFG_VIZ_GRID, 0);
	gAlleycat.vizRoad = jer_config_get_int("Alleycat", ALLEYCAT_CFG_VIZ_ROAD, 1);
	gAlleycat.vizPath = jer_config_get_int("Alleycat", ALLEYCAT_CFG_VIZ_PATH, 1);
	gAlleycat.vizHud = jer_config_get_int("Alleycat", ALLEYCAT_CFG_VIZ_HUD, 1);

	/* a one-shot dump request: latch it and clear the key so it fires once */
	if (jer_config_get_int("Alleycat", ALLEYCAT_CFG_DUMP_NOW, 0) != 0)
	{
		gAlleycat.dumpRequested = 1;
		jer_config_set_int("Alleycat", ALLEYCAT_CFG_DUMP_NOW, 0);
	}

	/* the same for forcing the menu open (a headless capture lever). Only with a
	 * level running: the pause it opens has nothing to stand on before that. */
	if (AlleycatMapWorldLoaded() && jer_config_get_int("Alleycat", ALLEYCAT_CFG_MENU_OPEN, 0) != 0)
	{
		AlleycatMenuForceOpen();
		jer_config_set_int("Alleycat", ALLEYCAT_CFG_MENU_OPEN, 0);
	}

	AlleycatNavRefreshConfig();
}

void AlleycatWriteConfigDefaults(void)
{
	/* Reading first means a value the player edited is written back unchanged;
	 * deliberately NOT re-saved later, or a live edit would be clobbered. */
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_ENABLED, gAlleycat.enabled);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_MODE, gAlleycat.mode);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_IMMUNE, gAlleycat.immune);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_FOLLOW, gAlleycat.followEnabled);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_FOLLOW_CLEARANCE, gAlleycat.followClearance);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_FOLLOW_CAR, gAlleycat.followCar);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_FOLLOW_RANGE, gAlleycat.followRange);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_PURSUIT_RAM, gAlleycat.pursuitRam);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_FLEE, gAlleycat.fleeEnabled);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_FLEE_CAR, gAlleycat.fleeCar);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_FLEE_HOST, gAlleycat.fleeHost);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_FLEE_POLICE, gAlleycat.fleePolice);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_PANIC_WHEELSPIN, gAlleycat.panicWheelspin);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_PANIC_OFFROAD, gAlleycat.panicOffroad);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_PANIC_LOOKAHEAD, gAlleycat.panicLookAhead);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_YAW_LEAD, gAlleycat.yawLead);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_STEER_TRACE, gAlleycat.steerTrace);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_STEER_ANALOG, gAlleycat.steerAnalog);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_TURN3, gAlleycat.turn3);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_FEEL_ADV, gAlleycat.feelAdv);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_PROBE_BODY, gAlleycat.probeBody);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_STUCK_ADV, gAlleycat.stuckAdv);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_RECOVER_ADV, gAlleycat.recoverAdv);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_FLIP_RECOVER, gAlleycat.flipRecover);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_ROUTE_GLOBAL, gAlleycat.routeGlobal);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_PACE_PCT, gAlleycat.pacePct);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_TOP_SPEED, gAlleycat.topSpeed);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_RUN_LIGHTS, gAlleycat.runLights);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_REPLAN_MS, gAlleycat.replanMs);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_REPLAN_MOVE, gAlleycat.replanMove);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_LOOK_AHEAD, gAlleycat.lookAhead);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_AVOID_DIST, gAlleycat.avoidDist);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_COP_CLEARANCE, gAlleycat.copClearance);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_MAX_STEER, gAlleycat.maxSteer);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_CORNER_G, gAlleycat.cornerG);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_BRAKE_GAIN, gAlleycat.brakeG);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_CORNER_GEOM, gAlleycat.cornerGeom);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_CORNER_LOOKAHEAD, gAlleycat.cornerLookahead);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_SPEED_SCALE, gAlleycat.speedScale);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_TURN_COST, gAlleycat.turnCost);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_SLIP_GAIN, gAlleycat.slipGain);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_SLIP_LIFT, gAlleycat.slipLift);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_WHEEL_LIFT, gAlleycat.wheelLift);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_FAST_STEER_MAX, gAlleycat.fastSteerMax);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_HANDBRAKE_MAX, gAlleycat.handbrakeMax);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_GRIP_LEARN, gAlleycat.gripLearn);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_TARGET_PLAYER, gAlleycat.targetPlayer);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_DEST_STYLE, gAlleycat.destStyle);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_MENU_SHORTCUT, gAlleycat.menuShortcut);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_OFFROAD_COST, gAlleycat.offroadCost);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_VIZ_GRID, gAlleycat.vizGrid);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_VIZ_ROAD, gAlleycat.vizRoad);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_VIZ_PATH, gAlleycat.vizPath);
	jer_config_set_int("Alleycat", ALLEYCAT_CFG_VIZ_HUD, gAlleycat.vizHud);
}
