/*
 * alleycat_log.c -- what Alleycat writes to the log, and when.
 *
 * Quiet by default: the boot lines (alleycat.c / alleycat_config.c) and then one
 * `[Alleycat] state` line whenever the drive changes (AlleycatLogState). With
 * `steer_trace` on it also writes the steering-loop line every N frames and the
 * 35-field `drive` line once a second (see tools/alleycat_steer_stats.py).
 */

#include "alleycat_internal.h"
#include "behavior/alleycat_behavior.h"

#include "pad.h"	/* CAR_PAD_* , for the pad probe */

#include <stdio.h>

/* One log line whenever the drive's state changes, nothing in between. The
 * per-behavior flags are only meaningful while a behavior runs, so Manual (and a
 * disabled Alleycat) reads as all-clear rather than whatever the last drive left. */
void AlleycatLogState(const char* why)
{
	static int last[7] = { -2, -2, -2, -2, -2, -2, -2 };
	int driving = gAlleycat.enabled && gAlleycat.mode != ALLEYCAT_MODE_MANUAL;
	int now[7];
	int i, same = 1;

	now[0] = gAlleycat.enabled;
	now[1] = gAlleycat.mode;
	now[2] = driving && gAlleycat.followActive;
	now[3] = driving && gAlleycat.fleeActive;
	now[4] = driving && gAlleycat.panicFlee;
	now[5] = driving && gAlleycat.evadeActive;
	now[6] = driving && gAlleycat.recoverFrames > 0;

	for (i = 0; i < 7; i++)
	{
		if (now[i] != last[i])
			same = 0;

		last[i] = now[i];
	}

	if (same)
		return;

	gAlleycat.ctx->jer_log(gAlleycat.ctx,
		"[Alleycat] state (%s): %s %s follow=%d flee=%d chased=%d cop_near=%d reversing=%d\n",
		why != NULL ? why : "-", now[0] ? "on" : "off", AlleycatBehaviorName(gAlleycat.mode),
		now[2], now[3], now[4], now[5], now[6]);
}

/* STEER TRACE (`steer_trace` = log every N frames, 0 = off). The once-a-second
 * drive line cannot show a saw: it samples 30 frames apart while the wheel is
 * turned on and off in ones and twos. This is the loop itself - the pad, the
 * heading error, the DAMPED error the decision used, the feeler bias, the
 * speed, the look-ahead the aim used, and the ACTUAL front wheel angle, which
 * is where the engine's 64/frame centring shows up.
 *
 * The slide fields (slip, sstr, lift, gl) and the aim clip come last, so a tool
 * reading the earlier fields by name is unaffected. */
void AlleycatTraceSteer(CAR_DATA* car, unsigned int inPad, unsigned int pad)
{
	if (gAlleycat.steerTrace <= 0)
		return;

	if ((gAlleycat.tick % gAlleycat.steerTrace) == 0)
	{
		gAlleycat.ctx->jer_log(gAlleycat.ctx,
			"[Alleycat] steer t=%d pad=%x dir=%d diff=%d pred=%d bias=%d spd=%d tgt=%d wa=%d la=%d aimd=%d pdir=%d off=%d ax=%d az=%d gx=%d gz=%d wp=%d st=%d rec=%d hb=%d slip=%d sstr=%d lift=%d gl=%d clip=%d\n",
			gAlleycat.tick, (int)pad, gAlleycat.lastSteerDir, gAlleycat.lastDiff, gAlleycat.lastPred,
			gAlleycat.lastBias, car->hd.speed, gAlleycat.targetSpeed, gAlleycat.lastWheel,
			gAlleycat.aimLook, gAlleycat.aimDist, gAlleycat.aimPathDir, gAlleycat.aimOff,
			gAlleycat.aimX, gAlleycat.aimZ,
			gAlleycat.goalX, gAlleycat.goalZ, gAlleycat.path.waypoints,
			gAlleycat.stuckFrames, gAlleycat.recoverFrames,
			gAlleycat.wantHandbrake,
			gAlleycat.carState.slip, gAlleycat.slipSteer, gAlleycat.tractionLift,
			gAlleycat.gripLearned, gAlleycat.aimClip);
	}

	/* one-shot probe: the pad the engine offered vs the one we return, so the
	 * bit meanings are never guessed at again */
	{
		static int probed = 0;

		if (probed < 3)
		{
			probed++;
			gAlleycat.ctx->jer_log(gAlleycat.ctx,
				"[Alleycat] pad probe: in=%x out=%x accel=%x brake=%x left=%x right=%x handbrake=%x\n",
				inPad, pad, (unsigned int)CAR_PAD_ACCEL, (unsigned int)CAR_PAD_BRAKE,
				(unsigned int)CAR_PAD_LEFT, (unsigned int)CAR_PAD_RIGHT, (unsigned int)CAR_PAD_HANDBRAKE);
		}
	}
}

/* STEER TRACE ONLY: once a second while driving, every number the drive uses, so
 * a run is legible from the log (and a stalled car shows as an unchanging pos).
 * Off by default - it is ~35 fields a second. */
void AlleycatTraceDrive(void)
{
	CAR_DATA* car;
	const ALLEYCAT_BEHAVIOR* b;

	if (gAlleycat.steerTrace <= 0 || !gAlleycat.enabled || gAlleycat.mode == ALLEYCAT_MODE_MANUAL ||
	    (gAlleycat.tick % 30) != 0)
		return;

	car = AlleycatOwnCar();

	if (car == NULL)
		return;

	b = AlleycatBehaviorFor(gAlleycat.mode);

	gAlleycat.ctx->jer_log(gAlleycat.ctx,
		"[Alleycat] drive mode=%s pos=(%d,%d) speed=%d dir=%d slip=%d yaw=%d tgt=%d grip=%d sharp=%d at=%d wp=%d complete=%d diff=%d bias=%d steer=%d hb=%d pad=%x goal=(%d,%d) aim=(%d,%d) la=%d aimd=%d stuck=%d rec=%d vizlines=%d follow=%d fdist=%d flee=%d police=%d evade=%d cop=%d limit=%d cap=%d light=%d\n",
		b != NULL ? b->name : "?",
		car->hd.where.t[0], car->hd.where.t[2], car->hd.speed, car->hd.direction,
		gAlleycat.carState.slip, gAlleycat.carState.yawRate,
		gAlleycat.targetSpeed, gAlleycat.gripPct,
		gAlleycat.curve.sharp, gAlleycat.curve.dist,
		gAlleycat.path.waypoints, gAlleycat.path.complete, gAlleycat.lastDiff, gAlleycat.lastBias,
		gAlleycat.lastSteerDir, gAlleycat.wantHandbrake, gAlleycat.lastPad,
		gAlleycat.goalX, gAlleycat.goalZ, gAlleycat.aimX, gAlleycat.aimZ,
		gAlleycat.aimLook, gAlleycat.aimDist, gAlleycat.stuckFrames, gAlleycat.recoverFrames,
		AlleycatVizLines(),
		gAlleycat.followActive, gAlleycat.followDist, gAlleycat.fleeActive, gAlleycat.policeActive,
		gAlleycat.evadeActive, gAlleycat.evadeCopDist, gAlleycat.roadLimit, gAlleycat.speedCap, gAlleycat.lightHold);
}

/* PLAN LOG (`plan_log` = 1). One line per plan, one per goal pick: enough to see WHERE
 * the car decided to go and what the route to it looked like. `tier` on a goal is the
 * number of preferred (mid-road, ahead) candidates, or minus the plain candidates when
 * there were none. A plan line lists the waypoints with each one's lane flow (f=. none,
 * f=+ with the traffic flow of the segment into it, f=- against it). */
void AlleycatLogGoal(const char* kind, int x, int z, int tier)
{
	CAR_DATA* car = AlleycatOwnCar();

	gAlleycat.ctx->jer_log(gAlleycat.ctx, "[Alleycat] goal %s (%d,%d) from (%d,%d) cands=%d tick=%d\n",
		kind, x, z, car ? car->hd.where.t[0] : 0, car ? car->hd.where.t[2] : 0, tier, gAlleycat.tick);
}

void AlleycatLogPlan(int force)
{
	char buf[256];
	int i, n = gAlleycat.path.waypoints, len = 0;

	buf[0] = '\0';

	for (i = 0; i < n && i < 8 && len < (int)sizeof(buf) - 24; i++)
	{
		int ix, iz;
		char f = '.';

		if (i > 0 && AlleycatMapSampleIndex(&gAlleycat.map, (gAlleycat.path.wx[i] + gAlleycat.path.wx[i - 1]) / 2,
			(gAlleycat.path.wz[i] + gAlleycat.path.wz[i - 1]) / 2, &ix, &iz) &&
		    (gAlleycat.map.flowX[iz][ix] != 0 || gAlleycat.map.flowZ[iz][ix] != 0))
		{
			long long d = (long long)(gAlleycat.path.wx[i] - gAlleycat.path.wx[i - 1]) * gAlleycat.map.flowX[iz][ix] +
				(long long)(gAlleycat.path.wz[i] - gAlleycat.path.wz[i - 1]) * gAlleycat.map.flowZ[iz][ix];

			f = d >= 0 ? '+' : '-';
		}

		len += snprintf(buf + len, sizeof(buf) - len, " (%d,%d)%c", gAlleycat.path.wx[i], gAlleycat.path.wz[i], f);
	}

	gAlleycat.ctx->jer_log(gAlleycat.ctx, "[Alleycat] plan %s%s goal=(%d,%d) wp=%d road=%d%s cost=%d exp=%d:%s\n",
		AlleycatBehaviorName(gAlleycat.mode), force ? " forced" : "", gAlleycat.goalX, gAlleycat.goalZ, n,
		gAlleycat.path.onRoad, gAlleycat.incomplete ? " INCOMPLETE" : "", gAlleycat.path.cost,
		gAlleycat.path.expanded, buf);
}
