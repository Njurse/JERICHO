#include "driver2.h"
#include "handling.h"
#include "cosmetic.h"
#include "mission.h"
#include "dr2roads.h"
#include "cars.h"
#include "main.h"
#include "wheelforces.h"
#include "jericho.h"	// JERICHO-HOOK: mod runtime (inert without modules)
#include "objcoll.h"
#include "denting.h"
#include "jer_events.h"	// JERICHO-HOOK: event argument structs
#include "camera.h"
#include "felony.h"
#include "debris.h"
#include "pad.h"
#include <stdlib.h>	// getenv (JERICHO_HANDBRAKE_AIMODE)
#include "cop_ai.h"
#include "bcollide.h"
#include "bcoll3d.h"
#include "gamesnd.h"
#include "pedest.h"
#include "ai.h"
#include "sound.h"
#include "glaunch.h"
#include "shadow.h"
#include "players.h"
#include "overlay.h"
#include "models.h"	// JERICHO: JerCarSlotDrive (bank drive-wheel override)

struct BOUND_BOX
{
	int x0, y0, z0;
	int x1, y1, z1;
};

BOUND_BOX bbox[MAX_CARS];

VECTOR gCrumpleLastCollisionPoint = { 0.0, 0.0, 0.0 };

inline void UpdateCarDrawMatrix(CAR_DATA* cp)
{
	cp->hd.drawCarMat.m[0][0] = -cp->hd.where.m[0][0];
	cp->hd.drawCarMat.m[0][1] = -cp->hd.where.m[0][1];
	cp->hd.drawCarMat.m[0][2] = -cp->hd.where.m[0][2];

	cp->hd.drawCarMat.m[1][0] = cp->hd.where.m[1][0];
	cp->hd.drawCarMat.m[1][1] = cp->hd.where.m[1][1];
	cp->hd.drawCarMat.m[1][2] = cp->hd.where.m[1][2];

	cp->hd.drawCarMat.m[2][0] = -cp->hd.where.m[2][0];
	cp->hd.drawCarMat.m[2][1] = -cp->hd.where.m[2][1];
	cp->hd.drawCarMat.m[2][2] = -cp->hd.where.m[2][2];
}

// [D] [T]
void InitCarPhysics(CAR_DATA* cp, LONGVECTOR4* startpos, int direction)
{
	int ty;
	int odz;
	int dz;
	int sn, cs;

	dz = car_cosmetics[cp->ap.model].wheelDisp[0].vz + car_cosmetics[cp->ap.model].wheelDisp[1].vz;
	ty = dz / 5;
	odz = dz / 32;

	cp->hd.direction = direction;

	cp->hd.autoBrake = 0;

	sn = RSIN(direction / 2);
	cs = RCOS(direction / 2);

	cp->st.n.orientation[0] = FIXEDH(-cs * ty);
	cp->st.n.orientation[1] = sn;
	cp->st.n.orientation[2] = FIXEDH(sn * ty);
	cp->st.n.orientation[3] = cs;

	cp->st.n.fposition[0] = (*startpos)[0] << 4;
	cp->st.n.fposition[1] = (*startpos)[1] << 4;
	cp->st.n.fposition[2] = (*startpos)[2] << 4;

	cp->st.n.linearVelocity[0] = 0;
	cp->st.n.linearVelocity[1] = 0;
	cp->st.n.linearVelocity[2] = 0;
	cp->st.n.angularVelocity[0] = 0;
	cp->st.n.angularVelocity[1] = 0;
	cp->st.n.angularVelocity[2] = 0;

	cp->hd.aacc[0] = 0;
	cp->hd.aacc[1] = 0;
	cp->hd.aacc[2] = 0;
	cp->hd.acc[0] = 0;
	cp->hd.acc[1] = 0;
	cp->hd.acc[2] = 0;

	RebuildCarMatrix(&cp->st, cp);

	UpdateCarDrawMatrix(cp);

	cp->hd.wheel[0].susCompression = 14 - odz;
	cp->hd.wheel[1].susCompression = odz + 14;
	cp->hd.wheel[2].susCompression = 14 - odz;
	cp->hd.wheel[3].susCompression = odz + 14;

	cp->thrust = 0;
	cp->wheel_angle = 0;
	cp->hd.wheel_speed = 0;
}


// [D] [T]
void TempBuildHandlingMatrix(CAR_DATA* cp, int init)
{
	int dz;
	int sn, cs;

	dz = (car_cosmetics[cp->ap.model].wheelDisp[0].vz + car_cosmetics[cp->ap.model].wheelDisp[1].vz) / 5;

	if (init == 1)
	{
		cp->st.n.fposition[0] = cp->hd.where.t[0] << 4;
		cp->st.n.fposition[1] = cp->hd.where.t[1] << 4;
		cp->st.n.fposition[2] = cp->hd.where.t[2] << 4;
	}

	sn = RSIN(cp->hd.direction / 2);
	cs = RCOS(cp->hd.direction / 2);

	cp->st.n.orientation[0] = FIXEDH(-cs * dz);
	cp->st.n.orientation[1] = sn;
	cp->st.n.orientation[2] = FIXEDH(sn * dz);
	cp->st.n.orientation[3] = cs;

	RebuildCarMatrix(&cp->st, cp);
}


SVECTOR delta = { 0 };
int doWheels = 1;

// [D] [T]
void UpdateCarPoints(CAR_COSMETICS* carCos)
{
	SVECTOR* groundCollPoints;
	SVECTOR* wheelPoints;
	int i;

	groundCollPoints = carCos->cPoints;
	wheelPoints = carCos->wheelDisp;

	for (i = 0; i < 12; i++)
	{
		groundCollPoints->vx += delta.vx;
		groundCollPoints->vy -= delta.vy;
		groundCollPoints->vz += delta.vz;
		groundCollPoints++;
	}

	if (doWheels)
	{
		for (i = 0; i < 4; i++)
		{
			wheelPoints->vx += delta.vx;
			wheelPoints->vy -= delta.vy;
			wheelPoints->vz += delta.vz;
			wheelPoints++;
		}
	}

	carCos->cog.vx += delta.vx;
	carCos->cog.vy += delta.vy;
	carCos->cog.vz -= delta.vz;

	delta.vx = 0;
	delta.vy = 0;
	delta.vz = 0;
}

// [D] [T]
void FixCarCos(CAR_COSMETICS* carCos, int externalModelNumber)
{
	delta.vx = 0;
	delta.vy = 0;
	delta.vz = -(carCos->wheelDisp[0].vz + carCos->wheelDisp[1].vz - 14) / 2;

	doWheels = 1;

	UpdateCarPoints(carCos);

	// NOTE: do NOT scale twistRateZ here. The CRUMPLE work briefly doubled it
	// (carCos->twistRateZ <<= 1) to try to settle damaged cars, but twistRateZ
	// is the ROLL rate consumed by ConvertTorqueToAngularAcceleration
	// (wheelforces.c): doubling it halves the car's effective roll inertia and
	// makes every car — damaged or not, CRUMPLE on or off — tip onto its side
	// after a hit instead of settling back upright. Roll damping for bent
	// wheels already lives inside ConvertTorqueToAngularAcceleration (the
	// bend != NULL branch), so the global scale here must stay stock.
	if (ActiveCheats.cheat10) // [A] cheat for secret car - Fireboyd78
	{
		if (carCos == &car_cosmetics[SPECIAL_CAR_SLOT] && externalModelNumber == 12)
		{
			carCos->powerRatio += (carCos->powerRatio / 2);
			carCos->mass *= 3;
			carCos->traction *= 2;
			carCos->wheelSize += (carCos->wheelSize / 4);
			carCos->cog.vy -= 20;
		}
	}

	// Super mini cars
	if (ActiveCheats.cheat13)
	{
		int i;
		carCos->wheelSize >>= 1;
		carCos->headLight.vx >>= 1;
		carCos->headLight.vy >>= 1;
		carCos->headLight.vz >>= 1;

		carCos->colBox.vx >>= 1;
		carCos->colBox.vy >>= 1;
		carCos->colBox.vz >>= 1;

		carCos->cog.vx >>= 1;
		carCos->cog.vy >>= 1;
		carCos->cog.vz >>= 1;

		carCos->brakeLight.vx >>= 1;
		carCos->brakeLight.vy >>= 1;
		carCos->brakeLight.vz >>= 1;

		carCos->revLight.vx >>= 1;
		carCos->revLight.vy >>= 1;
		carCos->revLight.vz >>= 1;

		carCos->backInd.vx >>= 1;
		carCos->backInd.vy >>= 1;
		carCos->backInd.vz >>= 1;

		carCos->frontInd.vx >>= 1;
		carCos->frontInd.vy >>= 1;
		carCos->frontInd.vz >>= 1;

		carCos->policeLight.vx >>= 1;
		carCos->policeLight.vy >>= 1;
		carCos->policeLight.vz >>= 1;

		carCos->exhaust.vx >>= 1;
		carCos->exhaust.vy >>= 1;
		carCos->exhaust.vz >>= 1;

		carCos->smoke.vx >>= 1;
		carCos->smoke.vy >>= 1;
		carCos->smoke.vz >>= 1;

		carCos->fire.vx >>= 1;
		carCos->fire.vy >>= 1;
		carCos->fire.vz >>= 1;

		carCos->twistRateX <<= 1;
		carCos->twistRateY <<= 1;
		carCos->twistRateZ <<= 1;

		for (i = 0; i < 4; i++)
		{
			carCos->wheelDisp[i].vx >>= 1;
			carCos->wheelDisp[i].vy >>= 1;
			carCos->wheelDisp[i].vz >>= 1;

			//carCos->wheelDisp[i].vy -= 10;
		}

		for (i = 0; i < 12; i++)
		{
			carCos->cPoints[i].vx >>= 1;
			carCos->cPoints[i].vy >>= 1;
			carCos->cPoints[i].vz >>= 1;
		}
	}

	// Caine's compound heavy Vans
	if (carCos == &car_cosmetics[2] && gCurrentMissionNumber == 7)
	{
		car_cosmetics[2].mass *= 3;
	}
}

/* see handling.h: a module's leave-the-car switch */
int gBlockPlayerExit = 0;

// JERICHO: bail out of a moving car (pedhacks ragdoll). The module sets the option; the
// exit path raises the request and the car's travel for it to pick up.
int gJerBailOutAtSpeed = 0;
int gJerBailRequest = 0;
int gJerBailVel[3];
int gJerBailPos[3];
int gJerCarVel[3];
int gJerCarYawRate;	/* player car: change of hd.direction per tick (4096 = a turn) */
int gJerBailDir;	/* car heading at the bail */
int gJerBailYawRate;
int gJerBailHalfW;	/* car colBox half width */
int gJerBailCarId = -1;
int gJerBailCoast = 1;	/* option: the abandoned car coasts (no brake / handbrake) */
int gJerCoastCarId = -1;
int gJerCoastUntil;
int gJerBailHalfL;	/* car colBox half length */

int ghost_mode = 0;
int playerghost = 0;
int playerhitcopsanyway = 0;

// [D] [T]
void GlobalTimeStep(void)
{
	static RigidBodyState _tp[MAX_CARS]; // offset 0x0
	static RigidBodyState _d0[MAX_CARS]; // offset 0x410
	static RigidBodyState _d1[MAX_CARS]; // offset 0x820

	unsigned int mayBeCollidingBits;
	int tmp;
	RigidBodyState* thisState_i, *thisState_j, * thisDelta;
	CAR_DATA* cp, * c1;
	RigidBodyState* st, *tp;
	RigidBodyState* d0, *d1;
	LONGVECTOR4 AV;
	LONGQUATERNION delta_orientation;
	LONGVECTOR4 normal, collisionpoint, lever0, lever1, torque, pointVel0;
	VECTOR velocity;
	int subframe, RKstep;
	int i, j;
	int howHard, depth, strikeVel, strength;
	int do1, do2;
	int m1, m2;
	int carsDentedThisFrame;
	short *felony;

	// JERICHO-HOOK: every-frame event (modules observe the game loop).
	jer_fire(JER_EVENT_FRAME, NULL);

	felony = GetPlayerFelony(&MainPlayer);

	StepCars();
	CheckCarToCarCollisions();

	// step car forces (when no collisions with them)
	for (i = 0; i < num_active_cars; i++)
	{
		cp = active_car_list[i];

		st = &cp->st;

		st->n.linearVelocity[0] += cp->hd.acc[0];
		st->n.linearVelocity[1] += cp->hd.acc[1];
		st->n.linearVelocity[2] += cp->hd.acc[2];

		st->n.angularVelocity[0] += cp->hd.aacc[0];
		st->n.angularVelocity[1] += cp->hd.aacc[1];
		st->n.angularVelocity[2] += cp->hd.aacc[2];

		cp->hd.aacc[0] = 0;
		cp->hd.aacc[1] = 0;
		cp->hd.aacc[2] = 0;

		if (st->n.linearVelocity[1] > 200000) // reduce vertical velocity
			st->n.linearVelocity[1] = (st->n.linearVelocity[1] * 3) / 4;

		if (cp->hd.speed == 0)
		{
			if (ABS(st->n.linearVelocity[0]) + ABS(st->n.linearVelocity[1]) + ABS(st->n.linearVelocity[2]) < 1000)
			{
				st->n.linearVelocity[0] = 0;
				st->n.linearVelocity[1] = 0;
				st->n.linearVelocity[2] = 0;
				st->n.angularVelocity[0] = 0;
				st->n.angularVelocity[1] = 0;
				st->n.angularVelocity[2] = 0;
			}
			else
			{
				cp->hd.speed = 1;
			}
		}

		// limit angular velocity
		tmp = 0x800000;
		if ((tmp < st->n.angularVelocity[0]) || (tmp = -tmp, st->n.angularVelocity[0] < tmp))
			st->n.angularVelocity[0] = tmp;

		tmp = 0x800000;
		if ((tmp < st->n.angularVelocity[1]) || (tmp = -tmp, st->n.angularVelocity[1] < tmp))
			st->n.angularVelocity[1] = tmp;

		tmp = 0x800000;
		if ((tmp < st->n.angularVelocity[2]) || (tmp = -tmp, st->n.angularVelocity[2] < tmp))
			st->n.angularVelocity[2] = tmp;

		/* JERICHO: a player-handled car (hndType 0) is ALWAYS integrated by the
		 * precise RK pass below (both of its skip tests read hndType), so it must
		 * never ALSO take this Euler move. Stock expressed that with a sentinel bit
		 * in mayBeColliding; d016e42f retired the sentinel (bit 31 is car 31 now)
		 * and moved the rule into the two RK skip tests but not into this one, so a
		 * player car with no pair was moved TWICE per step ("fast-forward physics")
		 * and went back to normal the moment another car came near. All three tests
		 * must agree. */
		if (cp->hd.mayBeColliding || cp->hndType == 0)
		{
			continue;
		}

		int* orient = st->n.orientation;	// LONGQUATERNION

		st->n.fposition[0] += st->n.linearVelocity[0] >> 8;
		st->n.fposition[1] += st->n.linearVelocity[1] >> 8;
		st->n.fposition[2] += st->n.linearVelocity[2] >> 8;

		AV[0] = FixHalfRound(st->n.angularVelocity[0], 13);
		AV[1] = FixHalfRound(st->n.angularVelocity[1], 13);
		AV[2] = FixHalfRound(st->n.angularVelocity[2], 13);

		delta_orientation[0] = -orient[1] * AV[2] + orient[2] * AV[1] + orient[3] * AV[0];
		delta_orientation[1] = orient[0] * AV[2] - orient[2] * AV[0] + orient[3] * AV[1];
		delta_orientation[2] = -orient[0] * AV[1] + orient[1] * AV[0] + orient[3] * AV[2];
		delta_orientation[3] = -orient[0] * AV[0] - orient[1] * AV[1] - orient[2] * AV[2];

		orient[0] += FIXEDH(delta_orientation[0]);
		orient[1] += FIXEDH(delta_orientation[1]);
		orient[2] += FIXEDH(delta_orientation[2]);
		orient[3] += FIXEDH(delta_orientation[3]);

		RebuildCarMatrix(st, cp);
	}

	// do collision interactions
	for(subframe = 0; subframe < 4; subframe++) 
	{
		for (RKstep = 0; RKstep < 2; RKstep++)
		{
			for (i = 0; i < num_active_cars; i++)
			{
				cp = active_car_list[i];

				// check collisions with buildings
				if (RKstep != 0 && (subframe & 1) != 0 && cp->controlType == CONTROL_TYPE_PLAYER)
				{
					CheckScenaryCollisions(cp);
				}

				mayBeCollidingBits = cp->hd.mayBeColliding;

				// if has any collision, process with double precision (a player-
				// handled car always does -- see the note in GlobalTimeStep)
				if (mayBeCollidingBits == 0 && cp->hndType != 0)
				{
					continue;
				}

				if (RKstep == 0)
				{
					thisState_i = &cp->st;
					thisDelta = _d0;
				}
				else
				{
					thisState_i = &_tp[i];
					thisDelta = _d1;
				}

				int* orient = thisState_i->n.orientation;	// LONGQUATERNION

				thisDelta[i].n.fposition[0] = thisState_i->n.linearVelocity[0] >> 8;
				thisDelta[i].n.fposition[1] = thisState_i->n.linearVelocity[1] >> 8;
				thisDelta[i].n.fposition[2] = thisState_i->n.linearVelocity[2] >> 8;

				AV[0] = FixHalfRound(thisState_i->n.angularVelocity[0], 13);
				AV[1] = FixHalfRound(thisState_i->n.angularVelocity[1], 13);
				AV[2] = FixHalfRound(thisState_i->n.angularVelocity[2], 13);

				thisDelta[i].n.orientation[0] = FIXEDH(-orient[1] * AV[2] + orient[2] * AV[1] + orient[3] * AV[0]);
				thisDelta[i].n.orientation[1] = FIXEDH(orient[0] * AV[2] - orient[2] * AV[0] + orient[3] * AV[1]);
				thisDelta[i].n.orientation[2] = FIXEDH(-orient[0] * AV[1] + orient[1] * AV[0] + orient[3] * AV[2]);
				thisDelta[i].n.orientation[3] = FIXEDH(-orient[0] * AV[0] - orient[1] * AV[1] - orient[2] * AV[2]);

				thisDelta[i].n.linearVelocity[0] = 0;
				thisDelta[i].n.linearVelocity[1] = 0;
				thisDelta[i].n.linearVelocity[2] = 0;
				thisDelta[i].n.angularVelocity[0] = 0;
				thisDelta[i].n.angularVelocity[1] = 0;
				thisDelta[i].n.angularVelocity[2] = 0;

				for (j = 0; j < i; j++)
				{
					c1 = active_car_list[j];

					// [A] optimized run to not use the box checking
					// as it has already composed bitfield / pairs
					if ((mayBeCollidingBits & (1u << CAR_INDEX(c1))) == 0 || (c1->hd.speed == 0 && cp->hd.speed == 0))
					{
						continue;
					}

					if (CarCarCollision3(cp, c1, &depth, (VECTOR*)collisionpoint, (VECTOR*)normal) == 0)
					{
						continue;
					}
							
					if (RKstep > 0)
						thisState_j = &_tp[j];
					else
						thisState_j = &c1->st;
								
					int c1InfiniteMass;
					int c2InfiniteMass;

					collisionpoint[1] -= 0;

					lever0[0] = collisionpoint[0] - cp->hd.where.t[0];
					lever0[1] = collisionpoint[1] - cp->hd.where.t[1];
					lever0[2] = collisionpoint[2] - cp->hd.where.t[2];

					lever1[0] = collisionpoint[0] - c1->hd.where.t[0];
					lever1[1] = collisionpoint[1] - c1->hd.where.t[1];
					lever1[2] = collisionpoint[2] - c1->hd.where.t[2];
					// Nattdy - current trigger for updating the collision point that can be used for the vertex deformation
					if (mayBeCollidingBits)
					{
						gCrumpleLastCollisionPoint.vx = ((VECTOR*)collisionpoint)->vx;
						gCrumpleLastCollisionPoint.vy = ((VECTOR*)collisionpoint)->vy;
						gCrumpleLastCollisionPoint.vz = ((VECTOR*)collisionpoint)->vz;
					}
					strength = 47 - (lever0[1] + lever1[1]) / 2;

					lever0[1] += strength;
					lever1[1] += strength;

					strikeVel = depth * 0xc000;

					pointVel0[0] = (FIXEDH(thisState_i->n.angularVelocity[1] * lever0[2] - thisState_i->n.angularVelocity[2] * lever0[1]) + thisState_i->n.linearVelocity[0]) -
						(FIXEDH(thisState_j->n.angularVelocity[1] * lever1[2] - thisState_j->n.angularVelocity[2] * lever1[1]) + thisState_j->n.linearVelocity[0]);

					pointVel0[1] = (FIXEDH(thisState_i->n.angularVelocity[2] * lever0[0] - thisState_i->n.angularVelocity[0] * lever0[2]) + thisState_i->n.linearVelocity[1]) -
						(FIXEDH(thisState_j->n.angularVelocity[2] * lever1[0] - thisState_j->n.angularVelocity[0] * lever1[2]) + thisState_j->n.linearVelocity[1]);

					pointVel0[2] = (FIXEDH(thisState_i->n.angularVelocity[0] * lever0[1] - thisState_i->n.angularVelocity[1] * lever0[0]) + thisState_i->n.linearVelocity[2]) -
						(FIXEDH(thisState_j->n.angularVelocity[0] * lever1[1] - thisState_j->n.angularVelocity[1] * lever1[0]) + thisState_j->n.linearVelocity[2]);

					howHard =	(pointVel0[0] / 256) * (normal[0] / 32) +
								(pointVel0[1] / 256) * (normal[1] / 32) +
								(pointVel0[2] / 256) * (normal[2] / 32);

					if (howHard > 0)
					{
						if (DamageCar3D(c1, &lever1, howHard >> 1, cp))
							c1->ap.needsDenting = 1;

						if (DamageCar3D(cp, &lever0, howHard >> 1, c1))
							cp->ap.needsDenting = 1;

						// JERICHO-HOOK: collision (car-car) -> modules (crumple package)
						{
							JER_ARGS_COLLISION jerArgs;

							jerArgs.car0 = cp;
							jerArgs.car1 = c1;
							jerArgs.point = (VECTOR*)collisionpoint;
							jerArgs.normal = (VECTOR*)normal;
							jerArgs.howHard = howHard;
							jerArgs.wheelMask = 0xF;

							jer_fire(JER_EVENT_COLLISION, &jerArgs);
						}

						if (howHard > 0x32000)
						{
							if (cp->controlType == CONTROL_TYPE_CIV_AI)
								cp->ai.c.carMustDie = 1;

							if (c1->controlType == CONTROL_TYPE_CIV_AI)
								c1->ai.c.carMustDie = 1;
						}

						// wake up cops if they've ben touched
						// [A] check player felony.
						// If player touch them without felony player will be charged with felony (hit cop car)
						if (numCopCars < 4 && numActiveCops < maxCopCars && GameType != GAME_GETAWAY && *felony >= FELONY_PURSUIT_MIN_VALUE)
						{
							if (cp->controlType == CONTROL_TYPE_PLAYER && IS_ROADBLOCK_CAR(c1))
							{
								InitCopState(c1, NULL);
								c1->ai.p.justPinged = 0;
							}

							if (c1->controlType == CONTROL_TYPE_PLAYER && IS_ROADBLOCK_CAR(cp))
							{
								InitCopState(cp, NULL);
								cp->ai.p.justPinged = 0;
							}
						}

						if (howHard > 0x1b00)
						{
							velocity.vy = -17;
							velocity.vx = FIXED(cp->st.n.linearVelocity[0]);
							velocity.vz = FIXED(cp->st.n.linearVelocity[2]);

							collisionpoint[1] = -collisionpoint[1];

							if (cp->controlType == CONTROL_TYPE_PLAYER || c1->controlType == CONTROL_TYPE_PLAYER)
							{
								Setup_Sparks((VECTOR*)collisionpoint, &velocity, 6, 0);

								if (cp->controlType == CONTROL_TYPE_PLAYER)
									SetPadVibration(*cp->ai.padid, 1);

								if (c1->controlType == CONTROL_TYPE_PLAYER)
									SetPadVibration(*c1->ai.padid, 1);
							}

							if (howHard > 0x2400)
							{
								int debris1;
								int debris2;

								debris1 = GetDebrisColour(cp);
								debris2 = GetDebrisColour(c1);

								Setup_Debris((VECTOR*)collisionpoint, &velocity, 3, 0);
								Setup_Debris((VECTOR*)collisionpoint, &velocity, 6, debris1 << 0x10);
								Setup_Debris((VECTOR*)collisionpoint, &velocity, 2, debris2 << 0x10);
							}
						}
					}

					strikeVel += (howHard * 9) / 4;

					if (strikeVel > 0x69000)
						strikeVel = 0x69000;

					m1 = cp->ap.carCos->mass;
					m2 = c1->ap.carCos->mass;

					if (m2 < m1)
					{
						do1 = (m2 * 4096) / m1;
						do2 = 4096;
					}
					else
					{
						do2 = (m1 * 4096) / m2;
						do1 = 4096;
					}

					c1InfiniteMass = cp->controlType == CONTROL_TYPE_CUTSCENE || m1 == 0x7fff;
					c2InfiniteMass = c1->controlType == CONTROL_TYPE_CUTSCENE || m2 == 0x7fff;

					// [A] if any checked cars has infinite mass, reduce bouncing
					// TODO: very easy difficulty
					if (c1InfiniteMass || c2InfiniteMass)
						strikeVel = strikeVel * 10 >> 2;

					// apply force to car 0
					if (!c1InfiniteMass)
					{
						int twistY, strength1;

						if (cp->controlType == CONTROL_TYPE_PURSUER_AI && c1->controlType != CONTROL_TYPE_LEAD_AI && c1->hndType != 0)
							strength1 = (strikeVel * (7 - gCopDifficultyLevel)) / 8;
						else if (cp->controlType == CONTROL_TYPE_LEAD_AI && c1->hndType != 0)
							strength1 = (strikeVel * 5) / 8;
						else
							strength1 = strikeVel;

						strength1 = FIXEDH(strength1) * do1 >> 3;

						velocity.vx = (normal[0] >> 3) * strength1 >> 6;
						velocity.vz = (normal[2] >> 3) * strength1 >> 6;
						velocity.vy = (normal[1] >> 3) * strength1 >> 6;

						thisDelta[i].n.linearVelocity[0] -= velocity.vx;
						thisDelta[i].n.linearVelocity[1] -= velocity.vy;
						thisDelta[i].n.linearVelocity[2] -= velocity.vz;

						twistY = car_cosmetics[cp->ap.model].twistRateY / 2;

						torque[0] = FIXEDH(velocity.vy * lever0[2] - velocity.vz * lever0[1]) * twistY;
						torque[1] = FIXEDH(velocity.vz * lever0[0] - velocity.vx * lever0[2]) * twistY;
						torque[2] = FIXEDH(velocity.vx * lever0[1] - velocity.vy * lever0[0]) * twistY;

						if (c1->controlType == CONTROL_TYPE_LEAD_AI)
						{
							torque[0] = 0;
							torque[2] = 0;
						}

						thisDelta[i].n.angularVelocity[0] += torque[0];
						thisDelta[i].n.angularVelocity[1] += torque[1];
						thisDelta[i].n.angularVelocity[2] += torque[2];
					}

					// apply force to car 1
					if (!c2InfiniteMass)
					{
						int twistY, strength2;

						if (cp->controlType == CONTROL_TYPE_PURSUER_AI && c1->controlType != CONTROL_TYPE_LEAD_AI && c1->hndType != 0)
							strength2 = (strikeVel * (7 - gCopDifficultyLevel)) / 8;
						else if (c1->controlType == CONTROL_TYPE_LEAD_AI && cp->hndType != 0)
							strength2 = (strikeVel * 5) / 8;
						else
							strength2 = strikeVel;

						strength2 = FIXEDH(strength2) * do2 >> 3;

						velocity.vx = (normal[0] >> 3) * strength2 >> 6;
						velocity.vy = (normal[1] >> 3) * strength2 >> 6;
						velocity.vz = (normal[2] >> 3) * strength2 >> 6;

						thisDelta[j].n.linearVelocity[0] += velocity.vx;
						thisDelta[j].n.linearVelocity[1] += velocity.vy;
						thisDelta[j].n.linearVelocity[2] += velocity.vz;

						twistY = car_cosmetics[c1->ap.model].twistRateY / 2;

						torque[0] = FIXEDH(lever1[1] * velocity.vz - lever1[2] * velocity.vy) * twistY;
						torque[1] = FIXEDH(lever1[2] * velocity.vx - lever1[0] * velocity.vz) * twistY;
						torque[2] = FIXEDH(lever1[0] * velocity.vy - lever1[1] * velocity.vx) * twistY;

						if (c1->controlType == CONTROL_TYPE_LEAD_AI)
						{
							torque[0] = 0;
							torque[2] = 0;
						}

						thisDelta[j].n.angularVelocity[0] += torque[0];
						thisDelta[j].n.angularVelocity[1] += torque[1];
						thisDelta[j].n.angularVelocity[2] += torque[2];
					}

					if (cp->id == MainPlayer.playerCarId || c1->id == MainPlayer.playerCarId)
						RegisterChaseHit(cp->id, c1->id);

					if (cp->id == MainPlayer.playerCarId)
						CarHitByPlayer(c1, howHard);

					if (c1->id == MainPlayer.playerCarId)
						CarHitByPlayer(cp, howHard);

				} // j loop
			} // i loop

			// update forces and rebuild matrix of the cars
			for (i = 0; i < num_active_cars; i++)
			{
				cp = active_car_list[i];

				// if has any collision, process with double precision. A player-
				// handled car is ALWAYS done precisely, even with no pair: that used
				// to be expressed by writing a sentinel bit into mayBeColliding
				// (1 << 31), which stopped being a sentinel the moment MAX_CARS
				// reached 32 -- bit 31 is then a real car and the pair got tested
				// against it. The rule lives in the test now, not in the bitmask.
				if (cp->hd.mayBeColliding == 0 && cp->hndType != 0)
				{
					continue;
				}

				st = &cp->st;
				tp = &_tp[i];
				d0 = &_d0[i];
				d1 = &_d1[i];

				if (RKstep == 0)
				{
					for (j = 0; j < 13; j++)
					{
						tp->v[j] = st->v[j] + (d0->v[j] >> 2);
					}

					RebuildCarMatrix(tp, cp);
				}
				else if (RKstep == 1)
				{
					for (j = 0; j < 13; j++)
					{
						st->v[j] += d0->v[j] + d1->v[j] >> 3;
					}

					RebuildCarMatrix(st, cp);
				}
			}
		}
	}

	// second sub frame passed, update matrices and physics direction
	// dent cars - no more than 5 cars in per frame
	carsDentedThisFrame = 0;

	// JERICHO-HOOK: per-frame debug/tuning tick -> modules
	jer_fire(JER_EVENT_DEBUG_TICK, NULL);

	// (the crumple d-pad simulation + repair animation moved into the
	//  crumple JERICHO package; this tick feeds it)

	// JERICHO-HOOK: the step is done; a module holding a car re-pins it now.
	jer_fire(JER_EVENT_POST_STEP, NULL);

	for (i = 0; i < num_active_cars; i++)
	{
		cp = active_car_list[i];

		UpdateCarDrawMatrix(cp);

		if (cp->ap.needsDenting != 0 && ((CameraCnt + i & 3U) == 0 || carsDentedThisFrame < 5))
		{
			gCrumpleLastCollisionPoint.vx = collisionpoint[0];
			gCrumpleLastCollisionPoint.vy = collisionpoint[1];
			gCrumpleLastCollisionPoint.vz = collisionpoint[2];
			DentCarDirectional(cp, gCrumpleLastCollisionPoint);

			cp->ap.needsDenting = 0;
			carsDentedThisFrame++;
		}

		cp->hd.direction = ratan2(cp->hd.where.m[0][2], cp->hd.where.m[2][2]);
	}
}

// [D] [T]
void SetShadowPoints(CAR_DATA* c0, VECTOR* outpoints)
{
	int i;
	CAR_COSMETICS* car_cos;

	sdPlane* surfacePtr;
	surfacePtr = NULL;

	gte_SetRotMatrix(&c0->hd.where);
	gte_SetTransMatrix(&c0->hd.where);

	car_cos = &car_cosmetics[c0->ap.model];

	for (i = 0; i < 4; i++)
	{
		gte_ldv0(&car_cos->cPoints[i]);
		gte_rtv0tr();
		gte_stlvnl(&outpoints[i]);
		outpoints[i].vy = MapHeight(&outpoints[i]);
	}
}

// [D] [T]
void LongQuaternion2Matrix(LONGQUATERNION *qua, MATRIX* m)
{
	int qx = (*qua)[0];
	int qy = (*qua)[1];
	int qz = (*qua)[2];
	int qw = (*qua)[3];

	int yy = FixHalfRound(qy * qy, 11);
	int zz = FixHalfRound(qz * qz, 11);
	int xx = FixHalfRound(qx * qx, 11);
	int zw = FixHalfRound(qz * qw, 11);
	int xy = FixHalfRound(qx * qy, 11);
	int xz = FixHalfRound(qx * qz, 11);
	int yw = FixHalfRound(qy * qw, 11);
	int xw = FixHalfRound(qx * qw, 11);
	int yz = FixHalfRound(qy * qz, 11);

	m->m[0][0] = ONE - (yy + zz);
	m->m[1][1] = ONE - (xx + zz);
	m->m[2][2] = ONE - (xx + yy);
	m->m[0][1] = xy - zw;
	m->m[0][2] = xz + yw;
	m->m[1][0] = xy + zw;
	m->m[2][0] = xz - yw;
	m->m[1][2] = yz - xw;
	m->m[2][1] = yz + xw;
}

// [D] [T]
void initOBox(CAR_DATA* cp)
{
	SVECTOR boxDisp;
	CAR_COSMETICS* car_cos;

	short length;

	gte_SetRotMatrix(&cp->hd.where);
	gte_SetTransMatrix(&cp->hd.where);

	car_cos = &car_cosmetics[cp->ap.model];

	boxDisp.vx = -car_cos->cog.vx;
	boxDisp.vy = -car_cos->cog.vy;
	boxDisp.vz = -car_cos->cog.vz;

	gte_ldv0(&boxDisp);
	gte_rtv0tr();

	if (cp->controlType == CONTROL_TYPE_PURSUER_AI)
	{
		length = (car_cos->colBox.vx * 14) / 16;
		cp->hd.oBox.length[0] = length;
	}
	else
	{
		length = car_cos->colBox.vx;
		cp->hd.oBox.length[0] = length;
	}

	gte_stlvnl(&cp->hd.oBox.location);

	SVECTOR svx = { length, 0 ,0 };
	SVECTOR svy = { 0, car_cos->colBox.vy ,0 };
	SVECTOR svz = { 0, 0 ,car_cos->colBox.vz };

	gte_ldsv(&svx);

	gte_rtir();
	cp->hd.oBox.length[1] = car_cos->colBox.vy;
	gte_stsv(&cp->hd.oBox.radii[0]);

	gte_ldsv(&svy);
	gte_rtir();
	cp->hd.oBox.length[2] = car_cos->colBox.vz;
	gte_stsv(&cp->hd.oBox.radii[1]);

	gte_ldsv(&svz);
	gte_rtir();
	gte_stsv(&cp->hd.oBox.radii[2]);
}


// [D] [T]
void RebuildCarMatrix(RigidBodyState* st, CAR_DATA* cp)
{
	int sm, osm;
	int qw, qz, qy, qx;

	cp->hd.where.t[0] = st->n.fposition[0] >> 4;
	cp->hd.where.t[1] = st->n.fposition[1] >> 4;
	cp->hd.where.t[2] = st->n.fposition[2] >> 4;

	qx = st->n.orientation[0];
	qy = st->n.orientation[1];
	qz = st->n.orientation[2];
	qw = st->n.orientation[3];

	osm = qx * qx + qy * qy + qz * qz + qw * qw;
	sm = 4096;

	if (osm < 1024)
	{
		st->n.orientation[2] = 0;
		st->n.orientation[1] = 0;
		st->n.orientation[0] = 0;
	}
	else
	{
		sm = 0x1800 - (osm >> 13);

		st->n.orientation[0] = FIXEDH(sm * qx);
		st->n.orientation[1] = FIXEDH(sm * qy);
		st->n.orientation[2] = FIXEDH(sm * qz);

		sm = FIXEDH(sm * qw);
	}
	st->n.orientation[3] = sm;

	LongQuaternion2Matrix(&st->n.orientation, &cp->hd.where);

	initOBox(cp);
}


// [D] [T]
void StepCarPhysics(CAR_DATA* cp)
{
	HANDLING_TYPE* hp;
	int car_id;

	int frontWheelSpeed;
	int backWheelSpeed;

	if (cp->controlType == CONTROL_TYPE_NONE)
		return;

	hp = &handlingType[cp->hndType];

	if (cp->hndType == 1)
		hp->aggressiveBraking = 0;
	else
		hp->aggressiveBraking = 1;

#ifdef _DEBUG
	extern int gStopCivCars;
	if (!(gStopCivCars && cp->controlType == CONTROL_TYPE_CIV_AI))
	{
		active_car_list[num_active_cars] = cp;
		num_active_cars++;
	}
#else
	active_car_list[num_active_cars] = cp;
	num_active_cars++;
#endif

	// [A] update wheel rotation - fix for multiplayer outside cameras
	car_id = CAR_INDEX(cp);

	frontWheelSpeed = cp->hd.wheel_speed / 256;
	backWheelSpeed = frontWheelSpeed;

	// JERICHO: a burnout spins the driven axle - the rear in stock, or what the
	// bank's drive override names (JerCarSlotDrive)
	if (cp->wheelspin != 0)
	{
		int drive = JerCarSlotDrive(cp->ap.model);

		if (drive == 0 || (drive & 2))
			backWheelSpeed = 700;

		if (drive & 1)
			frontWheelSpeed = 700;
	}

	if (cp->hd.wheel[0].locked == 0)
	{
		FrontWheelRotation[car_id] += frontWheelSpeed;
		FrontWheelRotation[car_id] &= 0xfff;
	}

	if (cp->hd.wheel[3].locked == 0)
	{
		BackWheelRotation[car_id] += backWheelSpeed;
		BackWheelRotation[car_id] &= 0xfff;
	}
}


// [D] [T]
void InitialiseCarHandling(void)
{
	return;
}

// [D] [T]
void CheckCarToCarCollisions(void)
{
	int fx, fz;
	int sx, sz;

	int loop1, loop2;
	int lbod, wbod, hbod;
	int xx, zz;

	BOUND_BOX* bb, *bb1, *bb2;
	CAR_DATA* cp;
	SVECTOR* colBox;
	static unsigned int noCosLogged = 0;

	if (ghost_mode == 1)
		return;

	bb = bbox;
	cp = car_data;
	loop1 = 0;

	// build boxes
	do {
		if (cp->controlType == CONTROL_TYPE_NONE ||
			cp->controlType == CONTROL_TYPE_PLAYER && playerghost && !playerhitcopsanyway) // [A] required as game crashing
		{
			bb->y1 = INT_MAX;
			
			cp++;
			bb++;
			loop1++;
			continue;
		}

		/* A live traffic car can sit in car_data with no cosmetics: the civ
		 * collision setup already skips those, but this box build used to
		 * dereference carCos unconditionally. Skip it and drop stale pair
		 * bits so the RK pass cannot hand it to CarCarCollision3. */
		if (cp->ap.carCos == NULL)
		{
			int k;

			if ((noCosLogged & (1u << loop1)) == 0)
			{
				noCosLogged |= 1u << loop1;
				printInfo("[handling] car slot %d is live but has no cosmetics - car-car collision skipped\n", loop1);
			}

			cp->hd.mayBeColliding = 0;

			for (k = 0; k < MAX_CARS; k++)
				car_data[k].hd.mayBeColliding &= ~(1u << loop1);

			bb->y1 = INT_MAX;

			cp++;
			bb++;
			loop1++;
			continue;
		}

		colBox = &cp->ap.carCos->colBox;

		hbod = colBox->vy;
		lbod = colBox->vz * 9;
		wbod = colBox->vx * 9;

		sx = cp->hd.where.m[0][0] * wbod / 8;
		sz = cp->hd.where.m[0][2] * lbod / 8;

		fx = cp->hd.where.m[2][0] * wbod / 8;
		fz = cp->hd.where.m[2][2] * lbod / 8;

		xx = FIXEDH(ABS(sz) + ABS(sx)) + hbod;
		zz = FIXEDH(ABS(fz) + ABS(fx)) + hbod;

		bb->x0 = (cp->hd.where.t[0] - xx) / 16;
		bb->z0 = (cp->hd.where.t[2] - zz) / 16;
		bb->x1 = (cp->hd.where.t[0] + xx) / 16;
		bb->z1 = (cp->hd.where.t[2] + zz) / 16;

		if (cp->st.n.linearVelocity[0] < 0)
			bb->x0 = (cp->hd.where.t[0] - xx) / 16 + FIXEDH(cp->st.n.linearVelocity[0]) / 8;
		else
			bb->x1 = (cp->hd.where.t[0] + xx) / 16 + FIXEDH(cp->st.n.linearVelocity[0]) / 8;

		if (cp->st.n.linearVelocity[2] < 0)
			bb->z0 = bb->z0 + (FIXEDH(cp->st.n.linearVelocity[2]) / 8);
		else
			bb->z1 = bb->z1 + (FIXEDH(cp->st.n.linearVelocity[2]) / 8);

		// [A] 2400 for box size - bye bye collision check performance under bridges
		bb->y0 = (cp->hd.where.t[1] - colBox->vy * 2) / 16;
		bb->y1 = (cp->hd.where.t[1] + colBox->vy * 4) / 16;

		/* No "player cars are always precise" sentinel here any more: the two
		 * skip tests read cp->hndType directly (see GlobalTimeStep), so this field
		 * is purely a pair bitmask and bit 31 stays usable for car 31. */

		loop1++;
		bb++;
		cp++;
	} while (loop1 < MAX_CARS);

	bb1 = bbox;
	loop1 = 0;

	// check boxes intersection with each other
	do
	{
		bb2 = bb1 + 1;
		loop2 = loop1 + 1;

		while (loop2 < MAX_CARS)
		{
			if (bb1->y1 != INT_MAX && bb2->y1 != INT_MAX &&
				bb2->x0 < bb1->x1 && bb2->z0 < bb1->z1 && bb1->x0 < bb2->x1 &&
				bb1->z0 < bb2->z1 && bb2->y0 < bb1->y1 && bb1->y0 < bb2->y1)
			{
				car_data[loop1].hd.mayBeColliding |= (1u << loop2);
				car_data[loop2].hd.mayBeColliding |= (1u << loop1);
			}

			loop2++;
			bb2++;
		}

#if defined(COLLISION_DEBUG) && !defined(PSX)
		extern int gShowCollisionDebug;
		if (gShowCollisionDebug == 2 && car_data[loop1].controlType != CONTROL_TYPE_NONE)
		{
			extern void Debug_AddLine(VECTOR & pointA, VECTOR & pointB, CVECTOR & color);

			CVECTOR bbcv = { 0, 0, 250 };
			CVECTOR rrcv = { 250, 0, 0 };
			CVECTOR yycv = { 250, 250, 0 };

			CVECTOR bbcol = car_data[loop1].hd.mayBeColliding ? rrcv : yycv;

			VECTOR box_pointsy0[4] = {
				{bb1->x0 * 16, bb1->y0 * 16, bb1->z0 * 16, 0},	// front left
				{bb1->x1 * 16, bb1->y0 * 16, bb1->z0 * 16, 0},	// front right
				{bb1->x1 * 16, bb1->y0 * 16, bb1->z1 * 16, 0},	// back right
				{bb1->x0 * 16, bb1->y0 * 16, bb1->z1 * 16, 0},	// back left
			};

			Debug_AddLine(box_pointsy0[0], box_pointsy0[1], bbcol);
			Debug_AddLine(box_pointsy0[1], box_pointsy0[2], bbcol);
			Debug_AddLine(box_pointsy0[2], box_pointsy0[3], bbcol);
			Debug_AddLine(box_pointsy0[3], box_pointsy0[0], bbcol);

			VECTOR box_pointsy1[4] = {
				{bb1->x0 * 16, bb1->y1 * 16, bb1->z0 * 16, 0},	// front left
				{bb1->x1 * 16, bb1->y1 * 16, bb1->z0 * 16, 0},	// front right
				{bb1->x1 * 16, bb1->y1 * 16, bb1->z1 * 16, 0},	// back right
				{bb1->x0 * 16, bb1->y1 * 16, bb1->z1 * 16, 0},	// back left
			};

			Debug_AddLine(box_pointsy1[0], box_pointsy1[1], bbcol);
			Debug_AddLine(box_pointsy1[1], box_pointsy1[2], bbcol);
			Debug_AddLine(box_pointsy1[2], box_pointsy1[3], bbcol);
			Debug_AddLine(box_pointsy1[3], box_pointsy1[0], bbcol);

			Debug_AddLine(box_pointsy0[0], box_pointsy1[0], bbcol);
			Debug_AddLine(box_pointsy0[1], box_pointsy1[1], bbcol);
			Debug_AddLine(box_pointsy0[2], box_pointsy1[2], bbcol);
			Debug_AddLine(box_pointsy0[3], box_pointsy1[3], bbcol);
		}
#endif

		bb1++;
		loop1++;

	} while (loop1 < MAX_CARS);
}

// JERICHO: is the sandbox-era handbrake -> Player AI mode cycle enabled? Read
// once -- the lever is a run-wide switch, not a per-frame knob. See the note at
// its single use in ProcessCarPad for why it is off by default.
static int HandbrakeAiModeEnabled(void)
{
	static int enabled = -1;

	if (enabled < 0)
		enabled = (getenv("JERICHO_HANDBRAKE_AIMODE") != NULL) ? 1 : 0;

	return enabled;
}

// [D] [T]
void ProcessCarPad(CAR_DATA* cp, u_int pad, char PadSteer, char use_analogue)
{
	int player_id;
	int int_steer;
	int analog_angle;
	int padIdx;
	PED_MODEL_TYPES whoExit;
	JER_ARGS_CAR_PAD jerPadArgs;
	int carPadHandled;

	whoExit = TANNER_MODEL;

	int_steer = PadSteer;
	player_id = GetPlayerId(cp);

	/* JERICHO: the index this car's damage cap may be read with.
	 *
	 * A REMOTE player car has a NEGATIVE pad id (main.c's spawn loop gives slots
	 * >= NumPlayers `padid = -i`), so indexing MaxPlayerDamage[*cp->ai.padid] read
	 * BEFORE the array and could land on anything. Clamp ONCE, here, and use this
	 * everywhere in this function: the lock test below and the CAR_PAD hook's
	 * `live` flag both needed it and only the first one had it. */
	/* ai is a union: only a player (or cutscene) car has a padid in it. A Lead AI car
	 * (traffic panic, getaway) also reaches here and its union bytes are not a pointer. */
	padIdx = ((cp->controlType == CONTROL_TYPE_PLAYER || cp->controlType == CONTROL_TYPE_CUTSCENE) &&
		cp->ai.padid != NULL && *cp->ai.padid >= 0 && *cp->ai.padid < 2) ? *cp->ai.padid : 0;

	// Handle player car controls...
	if (cp->controlType == CONTROL_TYPE_PLAYER)
	{
		// JERICHO: remember the player car's real per-tick travel (for a bail-out)
		if (player_id == 0)
		{
			static int velFrame = -1000;
			static int prevPos[3];
			static int prevDir;

			if (FrameCnt == velFrame + 1)
			{
				gJerCarYawRate = ((cp->hd.direction - prevDir + 2048) & 0xfff) - 2048;
				gJerCarVel[0] = cp->hd.where.t[0] - prevPos[0];
				gJerCarVel[1] = cp->hd.where.t[1] - prevPos[1];
				gJerCarVel[2] = cp->hd.where.t[2] - prevPos[2];
			}

			prevPos[0] = cp->hd.where.t[0];
			prevPos[1] = cp->hd.where.t[1];
			prevPos[2] = cp->hd.where.t[2];
			prevDir = cp->hd.direction;
			velFrame = FrameCnt;
		}

		// handle car leaving
		if ((pad & CAR_PAD_LEAVECAR) == CAR_PAD_LEAVECAR && player_id > -1 && gBlockPlayerExit == 0)
		{
			// JERICHO: BAIL OUT AT SPEED (pedhacks ragdoll option). The stock exit refuses
			// to leave a moving car (TannerStuckInCar's speed check); with the option on,
			// the player is thrown out at once instead -- no door animation -- and the
			// module ragdolls them with the car's velocity.
			int bail = gJerBailOutAtSpeed && player_id == 0 && ABS(FIXEDH(cp->hd.wheel_speed)) > 6;

			if (bail || !TannerStuckInCar(1, player_id))
			{
				if (player[player_id].dying == 0)
				{
					if (ActiveCheats.cheat12 && (GameLevel == 1 || GameLevel == 2))		// [A] play as Jericho cheat
						whoExit = OTHER_MODEL;

					if (ActivatePlayerPedestrian(cp, NULL, 0, NULL, whoExit) && bail)
					{
						LPPEDESTRIAN pp = player[player_id].pPed;

						if (pp != NULL)
						{
							pp->frame1 = 15;
							ChangeCarPlayerToPed(player_id);
							pp->speed = 0;
							pp->fpAgitatedState = NULL;
							pp->flags &= ~0x10;
							pp->dir.vy = (cp->hd.direction - 2048) & 0xfff;
							bReverseYRotation = 0;

							gJerBailVel[0] = gJerCarVel[0];
							gJerBailVel[1] = gJerCarVel[1];
							gJerBailVel[2] = gJerCarVel[2];
							gJerBailPos[0] = cp->hd.where.t[0];
							gJerBailPos[1] = cp->hd.where.t[1];
							gJerBailPos[2] = cp->hd.where.t[2];
							gJerBailDir = cp->hd.direction;
							gJerBailCarId = cp->id;

							/* the car just lost its driver: ChangeCarPlayerToPed made it civilian AI with
							 * thrust STOP (that brakes it to a halt). Keep it coasting instead; main.c skips
							 * CivControl for it until it has nearly stopped or a timeout. */
							if (gJerBailCoast)
							{
								gJerCoastCarId = cp->id;
								gJerCoastUntil = FrameCnt + 360;
								cp->thrust = 0;
								cp->handbrake = 0;
							}
							gJerBailYawRate = gJerCarYawRate;
							gJerBailHalfW = car_cosmetics[cp->ap.model].colBox.vx;
							gJerBailHalfL = car_cosmetics[cp->ap.model].colBox.vz;
							gJerBailRequest = 1;
						}
					}
				}
			}
			else if (lockAllTheDoors != 0)
			{
				// this is to show message
				gLockPickingAttempted = 1;
			}
		}

		// Lock car if it has mission lock or fully damaged
		// JERICHO: a REMOTE player car has a NEGATIVE pad id (main.c's spawn loop
		// gives slots >= NumPlayers `padid = -i`), so indexing MaxPlayerDamage
		// with *cp->ai.padid read BEFORE the array and could land on a value that
		// trips this lock -- which forces the handbrake and leaves a remote car
		// unable to move at all. padIdx (top of the function) clamps it.
		{
			if (gStopPadReads != 0 || MaxPlayerDamage[padIdx] <= cp->totalDamage || gCantDrive != 0)
			{
				pad = CAR_PAD_HANDBRAKE;

				// apply brakes
				if (cp->hd.wheel_speed > 36864)
					pad = CAR_PAD_BRAKE;

				int_steer = 0;
				use_analogue = 1;
			}
		}

		// turn of horning
		if (player_id > -1)
		{
			if (CarHasSiren(cp->ap.model) == 0)
				player[player_id].horn.on = (pad >> 3) & 1;
			else if ((cp->lastPad & 8U) == 0 && (pad & 8) != 0)
				player[player_id].horn.on ^= 8;
		}
	}

	if (cp->hd.autoBrake > 90)
		cp->hd.autoBrake = 90;

	// JERICHO-HOOK: car pad override. A module may take over this car's
	// pedal semantics (thrust/handbrake/wheelspin) by setting handled = 1
	// and writing those fields itself; the stock face-button assignment is
	// then SKIPPED, so the physical buttons never double-fire their original
	// binds. Steering below is unaffected. pad may also be edited in/out.
	jerPadArgs.car = cp;
	jerPadArgs.pad = pad;
	jerPadArgs.padSteer = int_steer;
	jerPadArgs.useAnalogue = use_analogue;
	jerPadArgs.live = (cp->controlType == CONTROL_TYPE_PLAYER && NoPlayerControl == 0 &&
		gStopPadReads == 0 && gCantDrive == 0 && cp->ai.padid != NULL &&
		MaxPlayerDamage[padIdx] > cp->totalDamage) ? 1 : 0;
	jerPadArgs.handled = 0;
	jer_fire(JER_EVENT_CAR_PAD, &jerPadArgs);
	pad = (u_int)jerPadArgs.pad;
	int_steer = jerPadArgs.padSteer;
	use_analogue = (char)jerPadArgs.useAnalogue;
	carPadHandled = jerPadArgs.handled;

	if (carPadHandled == 0)
	{
	// handle burnouts or handbrake
	if (pad & CAR_PAD_HANDBRAKE)
	{
		cp->handbrake = 1;

		// [A] DEV CONVENIENCE, OFF BY DEFAULT: a handbrake edge cycling the
		// player's AI mode (manual -> traffic -> cop -> lead) is not a game rule,
		// and as an implicit one it was invisible AND destructive -- sandbox keys
		// its CAMERA_LOOK suppression off g_PlayerControlMode, so one Triangle
		// press silently killed look-left/right (and look-back on R3) for the rest
		// of the level with nothing on screen to say why. Ask for it with
		// JERICHO_HANDBRAKE_AIMODE=1; sandbox's own Vehicle page has the cycler.
		// Edge-triggered, so holding the handbrake does not spin it per frame.
		if ((cp->lastPad & CAR_PAD_HANDBRAKE) == 0 && HandbrakeAiModeEnabled())
		{
			g_PlayerControlMode = (g_PlayerControlMode + 1) & 3;

			jer_log("[pad] handbrake cycled the player AI mode to %d (JERICHO_HANDBRAKE_AIMODE is on)\n",
				g_PlayerControlMode);
		}
	}
	else
	{
		cp->handbrake = 0;

		if (pad & CAR_PAD_WHEELSPIN)
			cp->wheelspin = 1;
		else
			cp->wheelspin = 0;

		// continue without burnout
		if (cp->wheelspin != 0 && cp->hd.wheel_speed > 452952)
		{
			cp->wheelspin = 0;
			pad |= CAR_PAD_ACCEL;
		}
	}

	}
	// handle steering
	if (use_analogue == 0)
	{
		if (pad & CAR_PAD_FASTSTEER)
		{
			// fast steer
			if (pad & CAR_PAD_RIGHT)
			{
				cp->wheel_angle += 64;

				if (cp->wheel_angle > 511)
					cp->wheel_angle = 511;
			}

			if (pad & CAR_PAD_LEFT)
			{
				cp->wheel_angle -= 64;

				if (cp->wheel_angle < -511)
					cp->wheel_angle = -511;
			}
		}
		else
		{
			// regular steer
			if (pad & CAR_PAD_RIGHT)
			{
				cp->wheel_angle += 32;

				if (cp->wheel_angle > 352)
					cp->wheel_angle = 352;
			}

			if (pad & CAR_PAD_LEFT)
			{
				cp->wheel_angle -= 32;

				if (cp->wheel_angle < -352)
					cp->wheel_angle = -352;
			}
		}

		if (pad & (CAR_PAD_LEFT | CAR_PAD_RIGHT))
			cp->hd.autoBrake++;
		else
			cp->hd.autoBrake = 0;
	}
	else
	{
		if (pad & CAR_PAD_FASTSTEER)
		{
			int_steer *= (int_steer * int_steer) / 60;
			analog_angle = ((long long)int_steer * 0x88888889) >> 32;		// int_steer * 0.6
		}
		else
		{
			int_steer *= (int_steer * int_steer) / 80;
			analog_angle = ((long long)int_steer * 0x66666667) >> 32;		// int_steer * 0.4
		}

		analog_angle = (analog_angle >> 5) - (int_steer >> 0x1f);

		cp->wheel_angle = analog_angle & 0xfffc;

		if (analog_angle + 270U < 541)
			cp->hd.autoBrake = 0;
		else
			cp->hd.autoBrake++;
	}

	// center steering
	if ((pad & (CAR_PAD_LEFT | CAR_PAD_RIGHT)) == 0)
	{
		if (cp->wheel_angle < -64)
			cp->wheel_angle += 64;
		else if (cp->wheel_angle < 65)
			cp->wheel_angle = 0;
		else
			cp->wheel_angle -= 64;
	}

	if (carPadHandled == 0)
	{
	cp->thrust = 0;

	//if (gTimeInWater != 0)
	{
		if (pad & CAR_PAD_BRAKE)
		{
			int rws;

			// brakes
			rws = FIXEDH(cp->hd.wheel_speed * 1500 / 1024);

			if (-rws < 23)
				rws = -5000;
			else
				rws = ((rws + 278) * -4778) >> 8;

			cp->thrust = FIXEDH(cp->ap.carCos->powerRatio * rws);
		}
		else if (pad & CAR_PAD_ACCEL)
		{
			if (cp->hndType == 5)
			{
				// rubber band freeroamer.
				// accelerate faster if closer to player
				int dx, dz, dist;

				dx = car_data[MainPlayer.playerCarId].hd.where.t[0] - cp->hd.where.t[0] >> 10;
				dz = car_data[MainPlayer.playerCarId].hd.where.t[2] - cp->hd.where.t[2] >> 10;

				dist = dx * dx + dz * dz;

				if (dist > 40)
					cp->thrust = 3000;
				else if (dist > 20)
					cp->thrust = 4000;
				else if (dist > 9)
					cp->thrust = 4900;
				else
					cp->thrust = 6000;
			}
			else
			{
				cp->thrust = FIXEDH(cp->ap.carCos->powerRatio * 4915);
			}

			if (cp->controlType == CONTROL_TYPE_PLAYER)
			{
				CAR_DATA* tp;
				int targetCarId, cx, cz, chase_square_dist;

				if (MainPlayer.playerCarId == cp->id)
					targetCarId = MainPlayer.targetCarId;
				else if (SecondPlayer.playerCarId == cp->id)
					targetCarId = SecondPlayer.targetCarId;
				else
					targetCarId = -1;

				// apply rubber banding to player car depending on distance from target car
				if (targetCarId != -1)
				{
					tp = &car_data[targetCarId];

					if (3050 < cp->ap.carCos->powerRatio)
						cp->thrust = FIXEDH(tp->ap.carCos->powerRatio * 4915);

					cx = cp->hd.where.t[0] - tp->hd.where.t[0] >> 10;
					cz = cp->hd.where.t[2] - tp->hd.where.t[2] >> 10;

					chase_square_dist = cx * cx + cz * cz;

					if (chase_square_dist > 20)
						cp->thrust = (cp->thrust * 8000) / 7000;
					else if (chase_square_dist > 6)
						cp->thrust = (cp->thrust * 7400) / 7000;
					else
						cp->thrust = (cp->thrust * 6700) / 7000;
				}
			}

			if (cp->hndType == 0 && cp->hd.changingGear != 0)
				cp->thrust = 1;
		}
	}

	}
	// JERICHO-HOOK: transform engine force / steering after ProcessCarPad.
	{
		JER_ARGS_CAR_ENGINE jerArgs;

		jerArgs.car = cp;
		jerArgs.thrust = cp->thrust;
		jerArgs.wheelAngle = cp->wheel_angle;
		jerArgs.handbrake = cp->handbrake;
		jerArgs.wheelspin = cp->wheelspin;
		jerArgs.speed = cp->hd.speed;
		jerArgs.wheelSpeed = cp->hd.wheel_speed;
		jer_fire(JER_EVENT_CAR_ENGINE, &jerArgs);
		cp->thrust = (short)jerArgs.thrust;
		cp->wheel_angle = (short)jerArgs.wheelAngle;
	}

	cp->lastPad = pad;
}


// [D] [T]
void InitSkidding(void)
{
	int i;

	for(i = 0; i < MAX_PLAYERS; i++)
	{
		player[i].wheelnoise.sound = -1;
		player[i].wheelnoise.chan = -1;
		player[i].skidding.sound = -1;
		player[i].skidding.chan = -1;
	}
}


// [D] [T]
void TerminateSkidding(int player_id)
{
	int channel;

	if (player_id < 2)
	{
		channel = player[player_id].skidding.chan;

		if (channel > -1)
		{
			StopChannel(channel);
			UnlockChannel(player[player_id].skidding.chan);

			player[player_id].skidding.sound = -1;
			player[player_id].skidding.chan = -1;
		}

		channel = player[player_id].wheelnoise.chan;

		if (channel > -1)
		{
			StopChannel(channel);
			UnlockChannel(player[player_id].wheelnoise.chan);

			player[player_id].wheelnoise.sound = -1;
			player[player_id].wheelnoise.chan = -1;
		}
	}
}

char DebrisTimer = 0;

// [D] [T]
void nose_down(CAR_DATA* cp)
{
	cp->st.n.angularVelocity[0] += cp->hd.where.m[0][0] * 50;
	cp->st.n.angularVelocity[1] += cp->hd.where.m[1][0] * 50;
	cp->st.n.angularVelocity[2] += cp->hd.where.m[2][0] * 50;
}

// [D] [T]
void jump_debris(CAR_DATA* cp)
{
	WHEEL* wheel;
	int count;
	VECTOR position;
	VECTOR velocity;

	wheel = cp->hd.wheel;

	for(count = 0; count < 4; count++)
	{
		if (wheel->susCompression != 0)
		{
			DebrisTimer = 0;
			cp->wasOnGround = 1;
			return;
		}

		wheel++;
	}

	if (cp->wasOnGround == 1)
	{
		cp->wasOnGround = 0;
		DebrisTimer = 80;

		nose_down(cp);
	}

	if (DebrisTimer != 0 && --DebrisTimer < 75)
	{
		memset((u_char*)&velocity, 0, sizeof(velocity));

		velocity.vx = cp->hd.where.t[0] + ((rand() & 0x1ff) - 256);
		velocity.vy = 200 - cp->hd.where.t[1];

		position.vz = cp->hd.where.t[2] + ((rand() & 0x1ff) - 256);
		position.vx = velocity.vx;
		position.vy = velocity.vy;
		position.pad = velocity.pad;

		velocity.vz = position.vz;

		memset((u_char*)&velocity, 0, sizeof(velocity));
		Setup_Debris(&position, &velocity, 5, 0xb);
	}
}

// [D] [T]
void CheckCarEffects(CAR_DATA* cp, int player_id)
{
	static char last_track_state[MAX_TYRE_PLAYERS][MAX_TYRE_TRACK_WHEELS] = { -1 };
	int skidsound, cnt;

	char wheels_on_ground;
	char lay_down_tracks;
	char tracks_and_smoke;
	char channel, desired_skid, desired_wheel;

	if (cp->controlType != CONTROL_TYPE_PLAYER && 
		cp->controlType != CONTROL_TYPE_LEAD_AI && 
		cp->controlType != CONTROL_TYPE_CUTSCENE)
	{
		TerminateSkidding(player_id);
		return;
	}

	// PHYSICS! jumping effects, also make car nose down
	jump_debris(cp);

	// [A] do hubcaps here
	HandlePlayerHubcaps(player_id);

	wheels_on_ground = 0;
	lay_down_tracks = 0;
	tracks_and_smoke = 0;

	for (cnt = 0; cnt < 4; cnt++)
	{
		if (cp->hd.wheel[cnt].susCompression != 0)
			wheels_on_ground |= 1 << cnt;
	}

	skidsound = 0;

	// totaled wreck: wheels are gone, so it never lays rubber or screeches.
	// NB: leave skidding.sound alone here. The "play skid sound" block below
	// only acts when desired_skid != skidding.sound, so pre-setting it to -1
	// (which is what desired_skid will be for a wreck) made the two equal and
	// skipped the block entirely - leaving a screech that was ALREADY playing
	// ringing forever. Leaving it untouched lets desired_skid (-1) differ from
	// the live value and stop/release the channel.
	if (cp->totalDamage < MaxPlayerDamage[0])
	{
	// make tyre tracks and skid sound if needed
	if (wheels_on_ground)
	{
		int rear_vel, front_vel;
		rear_vel = ABS(cp->hd.rear_vel);
		front_vel = ABS(cp->hd.front_vel);

		const int front_wh = 0x1 | 0x4;
		const int rear_wh = 0x2 | 0x8;

		// JERICHO: burnout tracks/smoke/screech follow the driven axle (stock:
		// the rear; a bank drive override can name the front, or both)
		int drive = cp->wheelspin ? JerCarSlotDrive(cp->ap.model) : 0;
		int spinRear = cp->wheelspin && (drive == 0 || (drive & 2));
		int spinFront = cp->wheelspin && (drive & 1);

		if ((wheels_on_ground & 10) && (rear_vel > 15000 || spinRear))
		{
			lay_down_tracks |= 1;

			if (spinRear == 0)
				skidsound = (rear_vel - 11100) / 2 + 1;
			else
				skidsound = 13000;

			if (skidsound > 13000)
				skidsound = 13000;
		}
		
		if ((wheels_on_ground & 5) && (front_vel > 15000 || spinFront))
		{
			lay_down_tracks |= 2;

			if (spinFront)
				skidsound = 13000;
		}

		tracks_and_smoke = (player_id < MAX_TYRE_TRACK_PLAYERS) && !(cp->hd.wheel[1].surface & 0x8) && !(cp->hd.wheel[3].surface & 0x8);
	}
	}	// end if (not a totaled wreck)

	desired_skid = -1;

	// should be on asphalt
	if (skidsound != 0 && ((cp->hd.wheel[1].surface & 0x80) == 0 || (cp->hd.wheel[3].surface & 0x80) == 0))
	{
		if (gWeather - 1U < 2)
			desired_skid = -1;
		else
			desired_skid = 7;
	}

	// play skid sound
	if (desired_skid != player[player_id].skidding.sound)
	{
		player[player_id].skidding.sound = desired_skid;

		if (player[player_id].skidding.chan > -1)
		{
			StopChannel(player[player_id].skidding.chan);
			UnlockChannel(player[player_id].skidding.chan);

			player[player_id].skidding.chan = -1;
		}

		if (player[player_id].skidding.sound > -1)
		{
			channel = StartSound(-1, SOUND_BANK_SFX, player[player_id].skidding.sound, skidsound - 10000, 4096);

			player[player_id].skidding.chan = channel;
			LockChannel(channel);

			if (NumPlayers > 1 && NoPlayerControl == 0)
				SetPlayerOwnsChannel(player[player_id].skidding.chan, player_id);
		}
	}

	// update skidding sound
	if (player[player_id].skidding.sound > -1 && 
		player[player_id].skidding.chan > -1)
	{
		SetChannelPosition3(player[player_id].skidding.chan,
			(VECTOR*)cp->hd.where.t,
			(LONGVECTOR3*)cp->st.n.linearVelocity,
			(skidsound - 10000) * 3 / 4 - 5000,
			skidsound * 1024 / 13000 + 3072 + player_id * 8, 0);
	}

	// pick best wheel
	desired_wheel = -1;

	// a totaled wreck has no wheels left to make surface noise either
	if (wheels_on_ground && cp->hd.speed > 10 && cp->totalDamage < MaxPlayerDamage[0])
	{
		int wnse, wheel2;

		wnse = cp->hd.wheel[3].surface & 7;
		wheel2 = cp->hd.wheel[1].surface & 7;

		if (wheel2 > wnse)
			wnse = wheel2;

		if (gWeather - 1U > 1)
		{
			if (wnse != 0)
				desired_wheel = wnse + 8;
			else
				desired_wheel = -1;
		}
		else
			desired_wheel = 13 - 4;
	}

	// play noise sound
	if (desired_wheel != player[player_id].wheelnoise.sound)
	{
		player[player_id].wheelnoise.sound = desired_wheel;

		if (player[player_id].wheelnoise.chan > -1)
		{
			StopChannel(player[player_id].wheelnoise.chan);
			UnlockChannel(player[player_id].wheelnoise.chan);

			player[player_id].wheelnoise.chan = -1;
		}

		if (player[player_id].wheelnoise.sound > -1)
		{
			channel = StartSound(-1, SOUND_BANK_SFX, player[player_id].wheelnoise.sound, -200, 4096);

			player[player_id].wheelnoise.chan = channel;
			LockChannel(channel);

			if (NumPlayers > 1 && NoPlayerControl == 0)
				SetPlayerOwnsChannel(player[player_id].wheelnoise.chan, player_id);
		}
	}

	// update wheel noise
	if (player[player_id].wheelnoise.sound > -1 && 
		player[player_id].wheelnoise.chan > -1)
	{
		int pitch, spd;

		spd = cp->hd.speed;
		if (spd > 100)
			spd = 100;

		pitch = spd * 27;

		if (pitch > 3584)
			pitch = 3584;

		SetChannelPosition3(player[player_id].wheelnoise.chan,
			(VECTOR*)cp->hd.where.t, 
			(LONGVECTOR3*)cp->st.n.linearVelocity,
			spd * 50 - 10000,
			pitch + player_id * 8, 0);
	}

	player[player_id].onGrass = 0;

	// make tyre tracks
	GetTyreTrackPositions(cp, player_id);

#define ADD_WHEEL_TYRE_TRACK(wheelNum, trackIdx) \
	if (wheels_on_ground & (1 << wheelNum)) { \
		AddTyreTrack(trackIdx, tracks_and_smoke, player_id, last_track_state[player_id][trackIdx] != -1); \
		last_track_state[player_id][trackIdx] = 1; \
	} else \
		last_track_state[player_id][trackIdx] = -1;

#if MAX_TYRE_TRACK_WHEELS == 4
	// JERICHO-HOOK: remember which wheels were laying a track, the block below resets it
	int jerPrevTrack[4];
	for (cnt = 0; cnt < 4; cnt++)
		jerPrevTrack[cnt] = last_track_state[player_id][cnt];
#endif

	if (lay_down_tracks & 1) // rear
	{
#if MAX_TYRE_TRACK_WHEELS == 4
		ADD_WHEEL_TYRE_TRACK(1, 1)
		ADD_WHEEL_TYRE_TRACK(3, 3)
#else
		ADD_WHEEL_TYRE_TRACK(1, 0)
		ADD_WHEEL_TYRE_TRACK(3, 1)
#endif
	}
	else
	{
#if MAX_TYRE_TRACK_WHEELS == 4
		last_track_state[player_id][1] = -1;
		last_track_state[player_id][3] = -1;
#else
		last_track_state[player_id][0] = -1;
		last_track_state[player_id][1] = -1;
#endif
	}

#if MAX_TYRE_TRACK_WHEELS == 4
	if (lay_down_tracks & 2) // front
	{
		ADD_WHEEL_TYRE_TRACK(0, 0)
		ADD_WHEEL_TYRE_TRACK(2, 2)
	}
	else
	{
		last_track_state[player_id][0] = -1;
		last_track_state[player_id][2] = -1;
	}
#endif

#undef ADD_WHEEL_TYRE_TRACK

#if MAX_TYRE_TRACK_WHEELS == 4
	// JERICHO-HOOK: JER_EVENT_TYRE_FX for every wheel that is on the ground and NOT
	// skidding (rear wheels 1,3 = lay_down_tracks bit 1, front 0,2 = bit 2), so a
	// module can ask for smoke or a track at cruising speed. No handler = nothing.
	if (wheels_on_ground && cp->totalDamage < MaxPlayerDamage[0])
	{
		for (cnt = 0; cnt < 4; cnt++)
		{
			if ((wheels_on_ground & (1 << cnt)) && !(lay_down_tracks & ((cnt & 1) ? 1 : 2)))
			{
				if (JerTyreRolling(cnt, tracks_and_smoke, player_id, jerPrevTrack[cnt] != -1))
					last_track_state[player_id][cnt] = 1;
			}
		}
	}
#endif

	SetTyreTrackOldPositions(player_id);
}

// [D] [T]
int GetPlayerId(CAR_DATA* cp)
{
	int i;
	int p_id;

	for (i = 0; i < 3; i++)
	{
		p_id = player[i].playerCarId;

		if (&car_data[p_id] == cp)
			return i;
	}

	return -1;
}





