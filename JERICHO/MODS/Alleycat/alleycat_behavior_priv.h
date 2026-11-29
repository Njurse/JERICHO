#ifndef ALLEYCAT_BEHAVIOR_PRIV_H
#define ALLEYCAT_BEHAVIOR_PRIV_H

/* ------------------------------------------------------------------
 * alleycat_behavior_priv.h -- the seams BETWEEN the behavior files.
 *
 *   alleycat_behavior.c  the table (mode id -> name -> tick)
 *   alleycat_goal.c      destinations: wander goals, bolt-holes, arrival, clamping
 *   alleycat_wander.c    Joyride and Pursuit
 *   alleycat_evade.c     Evade
 *   alleycat_driveto.c   Drive to (the destination itself is alleycat_dest.c)
 *   alleycat_lights.c    stopping for a red light
 *
 * Nothing outside the behaviors should include this.
 * ------------------------------------------------------------------ */

#include "alleycat_behavior.h"
#include "driver2.h"	/* CAR_DATA */

/* ---- alleycat_goal.c ---- */

/* The destination the driver is heading for, and the threat it was picked against. */
typedef struct ALLEYCAT_GOAL_STATE
{
	int	x, z;			/* the current destination, in world units */
	int	has;			/* 1 once a destination has been picked */
	int	threatX, threatZ;	/* where the threat was when the bolt-hole was picked */
} ALLEYCAT_GOAL_STATE;

extern ALLEYCAT_GOAL_STATE gGoal;

/* Within ~1,600 units of the destination. */
int  AlleycatGoalArrived(CAR_DATA* car);

/* The planner's window is ~12,000 units across: clamp a far target to its edge in
 * the target's direction, so the car drives as far toward it as it can plan. */
void AlleycatGoalClamp(CAR_DATA* car, int* x, int* z);

/* alleycat_route.c: the goal for the local planner on the way to a far one (road-graph route) */
void AlleycatRouteGoal(CAR_DATA* car, int goalX, int goalZ, int* outX, int* outZ);
void AlleycatRouteReset(void);

/* A fresh bolt-hole when we have none, have arrived, the plan failed, the stuck
 * recovery asks for one, or the threat moved far enough (`threatMoved`). */
void AlleycatGoalPickFlee(CAR_DATA* car, int targetX, int targetZ, int threatMoved, int* force);

/* A fresh wander destination when we have none, have arrived, the plan failed, A*
 * could not REACH the goal, or the stuck recovery asks for one. */
void AlleycatGoalPickWander(CAR_DATA* car, int* force);

void AlleycatGoalReset(void);

/* ---- alleycat_lights.c ---- */

/* A red light ahead? With `force` 0 the run_lights setting decides; with 1 the car
 * stops regardless. Returns 1 and the hold pad when the car must stand at it (and
 * sets gAlleycat.lightHold either way a light is ahead); on 0 the caller drives on and,
 * if gAlleycat.lightHold is set, passes its pad through AlleycatLightsCoast. */
int  AlleycatLightsCheck(CAR_DATA* car, int force, unsigned int* holdPad);
unsigned int AlleycatLightsCoast(unsigned int pad);

/* ---- the behaviors (one pad per frame) ---- */

unsigned int AlleycatJoyride(CAR_DATA* car);
unsigned int AlleycatPursuit(CAR_DATA* car);
unsigned int AlleycatEvade(CAR_DATA* car);
unsigned int AlleycatDriveTo(CAR_DATA* car);
void         AlleycatEvadeReset(void);

#endif /* ALLEYCAT_BEHAVIOR_PRIV_H */
