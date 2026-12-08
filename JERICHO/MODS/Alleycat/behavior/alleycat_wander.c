/*
 * alleycat_wander.c -- the Joyride and Pursuit behaviors: one body, with the player-follow
 * target switched on for Pursuit. See alleycat_behavior_priv.h.
 */

#include "alleycat_internal.h"
#include "alleycat_behavior_priv.h"
#include "drive/alleycat_drive.h"

#include "pad.h"	/* CAR_PAD_ACCEL: the follow approach eases off the throttle */

#include <math.h>

/* The shared wander/chase body. `pursue` switches on the player-follow target
 * (the Pursuit behavior); Joyride leaves it off and just drives around. */
static unsigned int AlleycatWanderDrive(CAR_DATA* car, int pursue)
{
	int aimX, aimZ;
	int force = 0;
	int targetX = 0, targetZ = 0;
	long long followD2 = 0;
	int following = 0;
	unsigned int pad;

	gAlleycat.fleeActive = 0;
	gAlleycat.policeActive = 0;
	gAlleycat.panicFlee = 0;
	gAlleycat.followCarId = -1;	/* the resolvers below set it when there IS one */
	gAlleycat.speedCap = 0;		/* Evade's caps are Evade's alone */
	gAlleycat.steerCap = 0;
	gAlleycat.evadeActive = 0;
	gAlleycat.lightHold = 0;

	/* The destination, in priority order:
	 *
	 *   1. POLICE - the cops are after us: drop everything, follow included, and run
	 *               from the nearest police car FLAT OUT. Whatever was otherwise
	 *               happening resumes the moment the pursuit ends;
	 *   2. FLEE   - in a session, the HOST runs from the nearest other player, so
	 *               the cars that joined to follow have something to chase (or from
	 *               the TARGET PLAYER, if the menu named one - Joyride only);
	 *   3. FOLLOW - PURSUIT only: in a session, a CLIENT drives to the host's car (or to
	 *               the TARGET PLAYER, if the menu named one - host or client);
	 *   4. wander - a random road sample (single player, a session with nobody
	 *               else in it, or Joyride, which never follows).
	 *
	 * Each resolver answers 0 when its condition does not apply, so exactly one
	 * branch runs and the wander below stays the plain single-player behaviour.
	 *
	 * The police and the host-flee SHARE one body: both want "the furthest
	 * reachable point from a threat" and differ only in who the threat is and in
	 * whether the pace limit is lifted. */
	if (gAlleycat.fleePolice && AlleycatPoliceThreat(car, &targetX, &targetZ))
		gAlleycat.policeActive = 1;	/* panicFlee below lifts the pace limit */

	if (gAlleycat.policeActive ||
	    (gAlleycat.fleeEnabled && !(pursue && AlleycatTargetChosen()) && AlleycatThreatTarget(car, &targetX, &targetZ))
		|| (gAlleycat.fleeHost && AlleycatHostThreatTarget(car, &targetX, &targetZ)))
	{
		long long mdx = (long long)targetX - gGoal.threatX;
		long long mdz = (long long)targetZ - gGoal.threatZ;
		long long move = (long long)gAlleycat.replanMove * 3;	/* a flee commits: 3x the plain re-plan distance */

		gAlleycat.fleeActive = 1;
		gAlleycat.tanActive = 0;	/* the follow detour is not for fleeing */
		gAlleycat.panicFlee = gAlleycat.policeActive;	/* police = flat out, no pace limit */

		/* A CLOSING pursuer covers replan_move almost instantly, so the plain
		 * "the threat moved" trigger redrew the bolt-hole every ~12 frames - and
		 * a destination that is redrawn 2.5 times a second is never DRIVEN TO:
		 * the aim swings, the heading error stays huge and the car looks lazy
		 * while it thrashes. A fleeing car COMMITS to a direction, so the police
		 * case draws a much longer line before reconsidering. */
		if (gAlleycat.policeActive)
			move *= 2;

		AlleycatGoalPickFlee(car, targetX, targetZ, (mdx * mdx + mdz * mdz) > move * move, &force);
	}
	else if (pursue && gAlleycat.followEnabled && AlleycatFollowTarget(car, &targetX, &targetZ, &followD2))
	{
		long long clearance = (long long)gAlleycat.followClearance;

		following = 1;

		int jink = 0;

		/* the once-a-second log reads these; the distance is CLAMPED so a far
		 * target does not wrap on the way into an int */
		gAlleycat.followActive = 1;
		gAlleycat.followDist = (followD2 > 2000000000LL) ? 2000000000 : (int)followD2;

		/* the pad actually handed over this frame; the early exit below leaves it
		 * at 0, so the log never shows a stale pad from an earlier frame */
		gAlleycat.lastPad = 0;

		/* CLEARANCE: close enough. Stop and hold instead of driving into the
		 * host - and hold through AlleycatDriveHoldPad, not the steering pad, so
		 * the stuck detector in there cannot fire a reverse burst at the car we
		 * are keeping clear of. In RAM mode there is no clearance: the whole
		 * point is to drive into it. */
		if (!gAlleycat.pursuitRam && followD2 < clearance * clearance)
			return AlleycatDriveHoldPad(car);

		/* JINK. The stuck recovery has just backed the car off something and
		 * asked for a different destination. Re-stamping the host here would
		 * send it straight back through the same wedge, and the loop would never
		 * break - so for ONE pick, take the recovery's advice and aim at the
		 * nearest reachable open ground instead. The next frame follows the host
		 * again from wherever that leaves the car. */
		if (gAlleycat.forceNewGoal)
		{
			ALLEYCAT_GOAL escape;

			gAlleycat.forceNewGoal = 0;
			gAlleycat.reposition = 0;

			/* TANGENTIAL DETOUR. The stuck recovery just backed the car off
			 * something while following, so re-stamping the host would drive it
			 * straight back into the same wedge and the loop never breaks. Instead
			 * pick a spot SIDEWAYS to the car->host line -- perpendicular to it, so
			 * the wedge is broken rather than rejoined -- and drive TO it before
			 * re-routing. The old jink used the nearest reachable open ground,
			 * which can be back through the very gap the car is wedged in. */
			if (AlleycatDriveBuildMap(car) &&
			    AlleycatLocalTangentialGoal(&gAlleycat.map, car->hd.where.t[0], car->hd.where.t[2],
				    targetX, targetZ, &escape))
			{
				gAlleycat.tanX = escape.x;
				gAlleycat.tanZ = escape.z;
				gAlleycat.tanActive = 1;

				gGoal.x = escape.x;
				gGoal.z = escape.z;
				gGoal.has = 1;
				jink = 1;
			}
		}

		/* HOLD the tangential waypoint until reached, then re-route to the host.
		 * This is the "drive to a tangentially related spot FIRST" half: without
		 * it the detour lasts one frame and the car is back to head-butting the
		 * same obstacle. */
		if (gAlleycat.tanActive && !jink)
		{
			if (AlleycatGoalArrived(car))
				gAlleycat.tanActive = 0;	/* next frame follows the host again */
			else
			{
				gGoal.x = gAlleycat.tanX;
				gGoal.z = gAlleycat.tanZ;
				gGoal.has = 1;
				jink = 1;
			}
		}

		if (!jink)
		{
			/* The goal IS the host, and the host moves: re-stamp it every frame.
			 * Deliberately NOT the repick block below - that rebuilds the
			 * occupancy grid, and it treats an INCOMPLETE plan (a host standing
			 * off the road) as a reason to abandon the goal. AlleycatDrivePlanTo
			 * re-plans on its own once the host has drifted past replan_move.
			 * Clamped to the planner's window, because a host across the city is
			 * beyond what A* can sample. */
			AlleycatGoalClamp(car, &targetX, &targetZ);

			gGoal.x = targetX;
			gGoal.z = targetZ;
			gGoal.has = 1;
			gAlleycat.forceNewGoal = 0;
		}
	}
	else
	{
		gAlleycat.followActive = 0;
		gAlleycat.followDist = 0;
		gAlleycat.tanActive = 0;	/* no host, no detour to it */

		/* A fresh destination when we have none, have arrived, when the plan could
		 * not be made at all, when A* could not REACH the current goal, or when the
		 * stuck recovery asks for one. The last three are the important ones: a goal
		 * that has drifted out of the grid window makes A* refuse, and a goal across
		 * a barrier leaves a partial path the car never completes - without re-picking
		 * it would sit there forever ("glued"). */
		AlleycatGoalPickWander(car, &force);
	}	/* end: the random-wander destination */

	if (!AlleycatDrivePlanTo(car, gGoal.x, gGoal.z, force))
		return 0;	/* no plan: coast, and re-pick the goal next frame */

	if (!AlleycatDriveAim(&aimX, &aimZ))
		return 0;

	gAlleycat.aimX = aimX;
	gAlleycat.aimZ = aimZ;

	pad = AlleycatDriveSteerPad(car, aimX, aimZ);

	if (following)
	{
		long long clearance = (long long)gAlleycat.followClearance;

		/* Ease off on the approach: within twice the clearance, do not power
		 * toward the host, so the stop is a coast-and-brake rather than a lunge
		 * (the pad's own close-traffic brake is the hard backstop). RAM mode
		 * keeps the throttle planted all the way in. */
		if (!gAlleycat.pursuitRam && followD2 < clearance * clearance * 4)
			pad &= ~(unsigned int)CAR_PAD_ACCEL;

		/* lastPad is what the once-a-second log prints, and AlleycatDriveSteerPad set
		 * it to the pad BEFORE that strip - re-stamp it so the line shows the pad
		 * the engine actually received. */
		gAlleycat.lastPad = (int)pad;
	}

	return pad;
}

unsigned int AlleycatJoyride(CAR_DATA* car)
{
	return AlleycatWanderDrive(car, 0);
}

unsigned int AlleycatPursuit(CAR_DATA* car)
{
	return AlleycatWanderDrive(car, 1);
}
