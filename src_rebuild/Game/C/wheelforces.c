#include "driver2.h"
#include "wheelforces.h"
#include "cars.h"
#include "main.h"
#include "gamesnd.h"
#include "debris.h"
#include "handling.h"
#include "cosmetic.h"
#include "dr2roads.h"
#include "mission.h"
#include "pad.h"
#include "sound.h"
#include "glaunch.h"
#include "system.h"
#include "cutscene.h"
#include "jericho.h"	// JERICHO-HOOK: mod runtime (inert without modules)
#include "jer_events.h"	// JERICHO-HOOK: event argument structs
#include "handling_probe.h"	// JERICHO: "my car is way too fast" measurement (env-gated, inert)
#include "models.h"	// JERICHO: JerCarSlotDrive (bank drive-wheel override)
#include "draw.h"	// [CHRISTMAS] gSnowIce

#define GRAVITY_FORCE		(-7456)			// D1 has -10922

struct CAR_LOCALS
{
	LONGVECTOR4 vel;
	LONGVECTOR4 avel;
	int extraangulardamping;
	int aggressive;
	int gravity;
	int angularDamping;
	int springRate;
	int springDamping;
};

HANDLING_TYPE handlingType[7] =
{
	// frictionScaleRatio, aggressiveBraking, fourWheelDrive, autoBrakeOn
	{ 32, 1, 0, 1 },
	{ 29, 0, 0, 0 },
	{ 45, 1, 1, 0 },
	{ 55, 1, 1, 0 },
	{ 68, 1, 1, 0 },
	{ 32, 1, 0, 1 },
	{ 29, 0, 0, 0 }
};

// [D] [T]
void StepCars(void)
{
	CAR_DATA** ppCar;
	CAR_DATA** end;

	ppCar = active_car_list;
	end = active_car_list + num_active_cars;

	// step active cars
	while (ppCar < end)
	{
		StepOneCar(*ppCar);
		ControlCarRevs(*ppCar++);
	}
}

// [D] [T]
void GetFrictionScalesDriver1(CAR_DATA* cp, CAR_LOCALS* cl, int* frontFS, int* rearFS)
{
	int autoBrake;
	int q;
	_HANDLING_TYPE* hp;

	hp = &handlingType[cp->hndType];

	if (cp->thrust < 0)
		*frontFS = 1453;
	else if (cp->thrust < 1)
		*frontFS = 937;
	else
		*frontFS = 820;

	autoBrake = cp->hd.autoBrake;

	if (cp->wheelspin == 0 && hp->autoBrakeOn != 0 && autoBrake > 0 && cp->hd.wheel_speed > 0)
	{
		q = autoBrake << 1;

		if (autoBrake > 13)
		{
			autoBrake = 13;
			q = 26;
		}

		*frontFS += (q + autoBrake) * 15;

		D_CHECK_ERROR(hp->autoBrakeOn == 2, "invalid autoBrakeOn");
	}

	if ((cp->thrust < 0 && cp->hd.wheel_speed > 41943 && cp->hndType == 0) ||
		(cp->controlType == CONTROL_TYPE_CIV_AI && cp->ai.c.thrustState == CIV_AI_THRUST_STOP && cp->ai.c.ctrlState != CIV_AI_CTRL_DIED_WITH_MUSIC))
	{
		cp->hd.wheel[3].locked = 1;
		cp->hd.wheel[2].locked = 1;
		cp->hd.wheel[1].locked = 1;
		cp->hd.wheel[0].locked = 1;
	}
	else
	{
		cp->hd.wheel[3].locked = 0;
		cp->hd.wheel[2].locked = 0;
		cp->hd.wheel[1].locked = 0;
		cp->hd.wheel[0].locked = 0;
	}

	if (cp->handbrake == 0)
	{
		if (cp->wheelspin != 0)
			*frontFS += 600;
	}
	else
	{
		if (cp->thrust > -1)
			cp->thrust = 0;

		if (cp->hd.wheel_speed < 1)
			*frontFS -= 375;
		else
			*frontFS += 656;

		cp->hd.wheel[1].locked = 1;
		cp->hd.wheel[3].locked = 1;
		cp->wheelspin = 0;
	}

	if (cp->hd.wheel_speed < 0 && cp->thrust > -1 && cp->handbrake == 0)
	{
		*frontFS -= 400;
	}

	*rearFS = 0x780 - *frontFS;

	// JERICHO: stock wheelspin is a rear-drive burnout - the +600 above moves the
	// lateral grip to the front and the rear lets go. A bank drive override puts
	// that on the driven axle instead: front-drive swaps the split, all-wheel
	// drive undoes the shift. No override = stock.
	if (cp->wheelspin != 0)
	{
		int drive = JerCarSlotDrive(cp->ap.model);

		if (drive == 1)
		{
			int fs = *frontFS;
			*frontFS = *rearFS;
			*rearFS = fs;
		}
		else if (drive == 3)
		{
			*frontFS -= 600;
			*rearFS += 600;
		}
	}

	if (cp->wheelspin != 0)
	{
		cp->thrust = FIXEDH(cp->ap.carCos->powerRatio * 5000);
	}

	if (cp->thrust < 0 && cp->hd.wheel_speed > 41943 && cl->aggressive != 0)
	{
		*frontFS = (*frontFS * 10) / 8;
		*rearFS = (*rearFS * 10) / 8;
	}
	else
	{
		if (cp->hd.wheel[0].onGrass == 0)
			*frontFS = (*frontFS * 36 - *frontFS) / 32;
		else
			*frontFS = (*frontFS * 40 - *frontFS) / 32;
	}

	*frontFS = (*frontFS * hp->frictionScaleRatio) / 32;
	*rearFS = (*rearFS * hp->frictionScaleRatio) / 32;

	if ((cp->hndType == 5) && (cp->ai.l.dstate == 5))
	{
		*frontFS = (*frontFS * 3) / 2;
		*rearFS = (*rearFS * 3) / 2;
	}

	int traction = cp->ap.carCos->traction;

	if (traction != 4096)
	{
		*frontFS = FIXEDH(*frontFS * traction);
		*rearFS = FIXEDH(*rearFS * traction);
	}

	// JERICHO-HOOK: transform front/rear grip after GetFrictionScalesDriver1.
	{
		JER_ARGS_CAR_FRICTION jerArgs;

		jerArgs.car = cp;
		jerArgs.frontFS = *frontFS;
		jerArgs.rearFS = *rearFS;
		jer_fire(JER_EVENT_CAR_FRICTION, &jerArgs);
		*frontFS = jerArgs.frontFS;
		*rearFS = jerArgs.rearFS;
	}

	// JERICHO: the grip the tyres actually resolved this step (probe is inert
	// unless JERICHO_HANDLING_PROBE is set).
	JerHandleProbeGrip(cp, *frontFS, *rearFS);
}

// [D] [T]
void ConvertTorqueToAngularAcceleration(CAR_DATA* cp, CAR_LOCALS* cl)
{
	int twistY, twistZ;
	int zd;
	int i;
	SVECTOR* bend;

	twistY = car_cosmetics[cp->ap.model].twistRateY;
	twistZ = car_cosmetics[cp->ap.model].twistRateZ;

	zd = (twistZ - twistY) * FIXEDH(cp->hd.where.m[0][2] * cp->hd.aacc[0] + cp->hd.where.m[1][2] * cp->hd.aacc[1] + cp->hd.where.m[2][2] * cp->hd.aacc[2]);

	// Nattdy - crumple: a car with bent wheels no longer sits on the perfect
	// rectangle the stock leveling assumes, so the roll/pitch correction
	// fights the damaged equilibrium and can rock the car. Damp roll (x) and
	// pitch (z) harder for bent cars so the body settles smoothly into the
	// slump; yaw is untouched so steering stays responsive.
	// JERICHO-HOOK: query per-wheel damage bend -> modules (crumple package)
	{
		JER_ARGS_QUERY_PTR jerArgs;

		jerArgs.carId = cp->id;
		jerArgs.result = NULL;
		jer_fire(JER_EVENT_GET_WHEEL_BEND, &jerArgs);
		bend = (SVECTOR*)jerArgs.result;
	}

	for (i = 0; i < 3; i++)
	{
		cp->hd.aacc[i] = cp->hd.aacc[i] * twistY + FIXEDH(cp->hd.where.m[i][2] * zd - cl->avel[i] * cl->angularDamping);

		if (bend != NULL && i != 1 &&
			(bend[0].vx | bend[0].vy | bend[0].vz |
			 bend[1].vx | bend[1].vy | bend[1].vz |
			 bend[2].vx | bend[2].vy | bend[2].vz |
			 bend[3].vx | bend[3].vy | bend[3].vz))
		{
			cp->hd.aacc[i] -= cl->avel[i] / 12;
		}

		if (cl->extraangulardamping == 1)
			cp->hd.aacc[i] -= cl->avel[i] / 8;
	}
}


// [D] [T]
void AddWheelForcesDriver1(CAR_DATA* cp, CAR_LOCALS* cl)
{
	int oldCompression, newCompression;
	int dir;
	int forcefac;
	int angle;
	int lfx, lfz;
	int sidevel, slidevel;
	int susForce;
	int chan;
	WHEEL* wheel;
	int friction_coef;
	int oldSpeed, wheelspd;
	LONGVECTOR4 wheelPos, surfacePoint, surfaceNormal;
	LONGVECTOR4 leverPos;	// un-bent hub position: force/torque lever arm
	VECTOR force;
	LONGVECTOR4 pointVel;
	int frontFS, rearFS;
	JER_ARGS_WHEEL_PARAMS wheelParams;
	sdPlane* SurfacePtr;
	int i;
	int cdx, cdz;
	int sdx, sdz;
	CAR_COSMETICS* car_cos;
	int player_id;
	int oldCutRoughness;
	int drive;	// JERICHO: bank drive-wheel override, 0 = stock rule

	oldSpeed = cp->hd.speed * 3 >> 1;

	if (oldSpeed < 32)
		oldSpeed = oldSpeed * -72 + 3696;
	else
		oldSpeed = 1424 - oldSpeed;

	dir = cp->hd.direction;
	cdx = RSIN(dir);
	cdz = RCOS(dir);

	dir += cp->wheel_angle;
	sdx = RSIN(dir);
	sdz = RCOS(dir);

	player_id = GetPlayerId(cp);
	car_cos = &car_cosmetics[cp->ap.model];
	drive = JerCarSlotDrive(cp->ap.model);
	oldCutRoughness = gInGameCutsceneActive && gCurrentMissionNumber == 23 && gInGameCutsceneID == 0; // [A] hack moved here

	GetFrictionScalesDriver1(cp, cl, &frontFS, &rearFS);
	cp->hd.front_vel = 0;
	cp->hd.rear_vel = 0;

	if (oldSpeed > 3300)
		oldSpeed = 3300;

	i = 3;
	wheel = cp->hd.wheel + 3;

	// JERICHO-HOOK: wheel-damage physics params (deviation scales + scrub)
	{
		JER_ARGS_WHEEL_PARAMS jerParams;

		jerParams.carId = cp->id;
		jerParams.frontScale = 0;
		jerParams.rearScale = 0;
		jerParams.scrubForce = 0;
		jer_fire(JER_EVENT_GET_WHEEL_PARAMS, &jerParams);

		wheelParams = jerParams;
	}

	do {
		// JERICHO-HOOK: query per-wheel damage bend -> modules (crumple package)
		SVECTOR* bend;
		{
			JER_ARGS_QUERY_PTR jerArgs;

			jerArgs.carId = cp->id;
			jerArgs.result = NULL;
			jer_fire(JER_EVENT_GET_WHEEL_BEND, &jerArgs);
			bend = (SVECTOR*)jerArgs.result;
		}

		// Nattdy - crumple wheel damage: a hard impact near a wheel bends it
		// permanently (local-space offset). Offsetting the raycast origin makes
		// the suspension read a displaced contact point, so a crooked wheel
		// scrubs and naturally resists steering/thrust. The vertical (vy)
		// bend IS included now so the raycast height follows the wheel; the
		// compression then backs the bend back out (below) so the BODY droops
		// toward the damaged wheel instead of jacking/stilting. The force/
		// torque lever arm stays on the UN-bent hub so the suspension geometry
		// never wanders (that was tipping cars onto their sides).
		{
			SVECTOR wheelDispBent = car_cos->wheelDisp[i];

			if (bend != NULL)
			{
				wheelDispBent.vx += bend[i].vx;
				wheelDispBent.vy += bend[i].vy;
				wheelDispBent.vz += bend[i].vz;
			}

			gte_ldv0(&wheelDispBent);
		}

		gte_rtv0tr();
		gte_stlvnl(wheelPos);

		// un-bent hub in world space: the suspension force and its torque are
		// applied here, so a bent wheel changes the contact (compression) but
		// not the vehicle's roll/pitch geometry
		gte_ldv0(&car_cos->wheelDisp[i]);
		gte_rtv0tr();
		gte_stlvnl(leverPos);

		FindSurfaceD2((VECTOR*)&wheelPos, (VECTOR*)&surfaceNormal, (VECTOR*)&surfacePoint, &SurfacePtr);

		if (SurfacePtr && SurfacePtr->surface == SURF_GRASS)
		{
			int roughness;
			roughness = RSIN((surfacePoint[0] + surfacePoint[2]) * 2) >> 8;

			// Nattdy - crumple: screwed-up wheels transmit more of the surface
			// roughness to the body (up to ~2x at full wheel damage); pristine
			// cars are unaffected
			// JERICHO-HOOK: query cumulative wheel damage -> modules
			{
				JER_ARGS_QUERY_INT jerArgs;

				jerArgs.carId = cp->id;
				jerArgs.result = 0;
				jer_fire(JER_EVENT_GET_WHEEL_DAMAGE, &jerArgs);
				roughness = FIXEDH(roughness * (4096 + jerArgs.result));
			}

			surfacePoint[1] += oldCutRoughness ? (roughness >> 1) : (roughness / 3);

			forcefac = 2048;
		}
		else
		{
			forcefac = 4096;
		}

		friction_coef = (forcefac * (32400 - wetness) >> 15) + 500;
		if (gSnowIce)
			friction_coef = (friction_coef * 3) >> 2;

		if (SurfacePtr != NULL)
			wheel->onGrass = SurfacePtr->surface == SURF_GRASS;
		else
			wheel->onGrass = 0;

		if (SurfacePtr)
		{
			switch (SurfacePtr->surface)
			{
				case SURF_GRASS:
				case SURF_WATER:
				case SURF_DEEPWATER:
				case SURF_SAND:
					wheel->surface = 0x80;
					break;
				default:
					wheel->surface = 0;
			}

			// [A] indication of Event surface which means we can't add tyre tracks for that wheel
			if (SurfacePtr->surface - 16U < 16)
				wheel->surface |= 0x8;

			switch (SurfacePtr->surface)
			{
				case SURF_ALLEY:
					wheel->surface |= 0x2;
					break;
				case SURF_WATER:
				case SURF_DEEPWATER:
					wheel->surface |= 0x1;
					break;
				case SURF_SAND:
					wheel->surface |= 0x3;
					break;
			}
		}
		else
		{
			wheel->surface = 0;
		}

		oldCompression = wheel->susCompression;
		newCompression = FIXEDH((surfacePoint[1] - wheelPos[1]) * surfaceNormal[1]) + 14;

		// Nattdy - wheel damage slump: the raycast height already followed the
		// wheel's vertical displacement (vy included above), which alone would
		// JACK the corner for a wheel pushed DOWN (longer leg) and UNLOAD it
		// for one pushed UP. Back the displacement out of the compression so
		// the body droops toward the damaged wheel either way: net effect is
		// always -|vy| of compression at that corner (bounded by the floor).
		if (bend != NULL && bend[i].vy != 0)
			newCompression += bend[i].vy - ABS(bend[i].vy);

		if (newCompression < 0)
			newCompression = 0;

		// NOTE: no minimum-compression floor for bent wheels here anymore.
		// Forcing compression to 4 when the corner unloads turned the damaged
		// wheel into a pogo stick — every bounce top injected a spring push
		// that sustained side-to-side / pitch rocking on parked cars (seen
		// when exiting a vehicle). The droop compensation above keeps the
		// vertical unload bounded, so the plain 0-clamp suffices.

		if (newCompression > 800)
			newCompression = 12;

		// play wheel collision sound
		// and apply vibration to player controller
		if (cp->controlType == CONTROL_TYPE_PLAYER)
		{
			if (ABS(newCompression - oldCompression) > 12 && (i & 1U) != 0)
			{
				chan = GetFreeChannel(0);
				if(chan > -1)
				{
					if (NumPlayers > 1 && NoPlayerControl == 0)
						SetPlayerOwnsChannel(chan, player_id);

					Start3DSoundVolPitch(chan, SOUND_BANK_SFX, 1, cp->hd.where.t[0], cp->hd.where.t[1], cp->hd.where.t[2], -2500, 400);
					SetChannelPosition3(chan, (VECTOR*)cp->hd.where.t, NULL, -2500, 400, 0);
				}
			}

			if (newCompression >= 65)
				SetPadVibration(*cp->ai.padid, 1);
			else if (newCompression >= 35)
				SetPadVibration(*cp->ai.padid, 2);
			else if (newCompression > 25)
				SetPadVibration(*cp->ai.padid, 3);
		}

		if (newCompression > 42)
			newCompression = 42;

		if (newCompression == 0 && oldCompression == 0)
		{
			wheel->susCompression = 0;
		}
		else
		{
			leverPos[2] = leverPos[2] - cp->hd.where.t[2];
			leverPos[1] = leverPos[1] - cp->hd.where.t[1];
			leverPos[0] = leverPos[0] - cp->hd.where.t[0];

			force.vz = 0;
			force.vx = 0;

			pointVel[0] = FIXEDH(cl->avel[1] * leverPos[2] - cl->avel[2] * leverPos[1]) + cl->vel[0];
			pointVel[2] = FIXEDH(cl->avel[0] * leverPos[1] - cl->avel[1] * leverPos[0]) + cl->vel[2];

			// that's our spring
			susForce = newCompression * cl->springRate - oldCompression * cl->springDamping;

			if (wheel->locked)
			{
				dir = ratan2(pointVel[0] >> 6, pointVel[2] >> 6);

				lfx = RSIN(dir);
				lfz = RCOS(dir);

				if (ABS(pointVel[0]) + ABS(pointVel[2]) < 8000)
				{
					surfaceNormal[0] = 0;
					surfaceNormal[1] = ONE;
					surfaceNormal[2] = 0;
				}
			}
			else
			{
				// base heading: cp->hd.direction, NOT the loop's `dir` —
				// dir has already had wheel_angle folded in above (it feeds
				// sdx/sdz), so using it here would steer the REAR wheels too
				// (all four wheels pushing the same way). Rears stay on the
				// unsteered direction; only the front axle adds the input.
				int wdir = cp->hd.direction;

				// front axle follows the steering input
				if (!(i & 1))
					wdir += cp->wheel_angle;

				// Nattdy - crumple: a bent wheel deviates from its normal
				// heading by its lateral-bend steering deviation, so a broken
				// wheel physically scrubs and drags the car — front damage
				// pulls the nose. Same scale as the draw (wheelSteerScale),
				// so it looks as crooked as it behaves. Rear wheels use a
				// much smaller scale: they twist but must not steer the car
				// or distort the drive nearly as much as the fronts.
				// JERICHO-HOOK: scales come from the wheel-damage module
				if (bend != NULL)
					wdir += FIXEDH(bend[i].vx * ((i & 1) ? wheelParams.rearScale
														 : wheelParams.frontScale));

				lfz = -RSIN(wdir);
				lfx = RCOS(wdir);
			}

			slidevel = (pointVel[0] / 64) * (lfx / 64) + (pointVel[2] / 64) * (lfz / 64);
			wheelspd = ABS((oldSpeed / 64) * (slidevel / 64));

			if (slidevel > 50000)
			{
				slidevel = 12500;
			}
			else if (slidevel < -50000)
			{
				slidevel = -12500;
			}
			else
			{
				slidevel = FIXEDH(oldSpeed * slidevel);

				if (slidevel > 12500)
					slidevel = 12500;

				if (slidevel < -12500)
					slidevel = -12500;
			}
			
			if ((i & 1U) != 0)
			{
				// rear wheels
				if (wheel->locked == 0)
				{
					sidevel = FIXEDH(rearFS * slidevel);

					if (handlingType[cp->hndType].autoBrakeOn != 0 && 0 < sidevel * cp->wheel_angle)
						cp->hd.autoBrake = -1;

					// JERICHO: stock always drives the rear; a bank override
					// drives it only when bit1 (rear) is set
					if (drive == 0 || (drive & 2))
					{
						force.vx = -lfz * cp->thrust;
						force.vz = lfx * cp->thrust;
					}
				}
				else
				{
					sidevel = FixHalfRound(frontFS * slidevel, 14);
				}

				if (cp->hd.rear_vel < wheelspd)
					cp->hd.rear_vel = wheelspd;
			}
			else
			{
				// front wheels
				sidevel = frontFS * slidevel + 2048 >> 12;
				
				if (wheel->locked)
				{
					sidevel = (frontFS * slidevel + 2048 >> 13) + sidevel >> 1;
					
					forcefac = FixHalfRound(FIXEDH(-sidevel * lfx) * sdz - FIXEDH(-sidevel * lfz) * sdx, 11);
					
					force.vx = forcefac * sdz;
					force.vz = -forcefac * sdx;
				}
				else
				{
					// JERICHO: stock drives the front only for pursuer AI; a bank
					// override drives it when bit0 (front) is set, same force
					if (drive == 0 ? cp->controlType == CONTROL_TYPE_PURSUER_AI : (drive & 1))
					{
						force.vx = sdx * cp->thrust;
						force.vz = sdz * cp->thrust;
					}
				}

				if (cp->hd.front_vel < wheelspd)
					cp->hd.front_vel = wheelspd;

			}

			force.vx += (susForce * surfaceNormal[0] - sidevel * lfx) - cl->vel[0] * 12;
			force.vz += (susForce * surfaceNormal[2] - sidevel * lfz) - cl->vel[2] * 12;

			// bent wheels scrub: the misaligned contact patch resists lateral
			// motion, scaled by the bend magnitude (wheelScrubForce per unit)
			// JERICHO-HOOK: scrub force comes from the wheel-damage module
			if (bend != NULL && (bend[i].vx != 0 || bend[i].vz != 0) && wheelParams.scrubForce != 0)
			{
				int scrub = (ABS(bend[i].vx) + ABS(bend[i].vz)) * wheelParams.scrubForce;

				force.vx -= (cl->vel[0] >> 4) * scrub >> 8;
				force.vz -= (cl->vel[2] >> 4) * scrub >> 8;
			}

			// apply speed reduction by water
			if ((wheel->surface & 7) == 1)
			{
				force.vx -= cl->vel[0] * 75;
				force.vz -= cl->vel[2] * 75;
			}

			angle = cp->hd.where.m[1][1];

			if (angle < 2048)
			{
				angle = 4096 - angle;

				if (angle <= 4096)
					angle = 4096 - FIXEDH(angle * angle);
				else
					angle = 0;

				friction_coef = FIXEDH(friction_coef * angle);
			}

			if (surfaceNormal[1] < 3276)
				friction_coef = friction_coef * surfaceNormal[1] * 5 >> 0xe;

			force.vy = FIXEDH(susForce * surfaceNormal[1] - cl->vel[1] * 12);
			force.vx = FIXEDH(force.vx) * friction_coef >> 0xc;
			force.vz = FIXEDH(force.vz) * friction_coef >> 0xc;

			// pursuer cars have more stability
			if (cp->controlType == CONTROL_TYPE_PURSUER_AI)
			{
				if (gCopDifficultyLevel == 2)
					leverPos[1] = (leverPos[1] * 12) / 32;
				else
					leverPos[1] = (leverPos[1] * 19) / 32;
			}

			cp->hd.acc[0] += force.vx;
			cp->hd.acc[1] += force.vy;
			cp->hd.acc[2] += force.vz;

			cp->hd.aacc[0] += FIXEDH(leverPos[1] * force.vz - leverPos[2] * force.vy);
			cp->hd.aacc[1] += FIXEDH(leverPos[2] * force.vx - leverPos[0] * force.vz);
			cp->hd.aacc[2] += FIXEDH(leverPos[0] * force.vy - leverPos[1] * force.vx);

			wheel->susCompression = newCompression;
		}
		wheel--;
		i--;
	} while (i >= 0);

	if (cp->hd.wheel[1].susCompression == 0 && cp->hd.wheel[3].susCompression == 0)
	{
		if (cp->thrust >= 1)
			cp->hd.wheel_speed = 1703936 + 0x4000;
		else if (cp->thrust <= -1)
			cp->hd.wheel_speed = -1245184 + 0x4000;
		else
			cp->hd.wheel_speed = 0;
	}
	else
	{
		cp->hd.wheel_speed = cdz / 64 * (cl->vel[2] / 64) + cdx / 64 * (cl->vel[0] / 64);
	}
}

// [D] [T]
void StepOneCar(CAR_DATA* cp)
{
	static int frictionLimit[6] = {
		1005 * ONE, 6030 * ONE,
		1005 * ONE, 5025 * ONE,
		1884 * ONE, 5025 * ONE
	};

	volatile int impulse;
	CAR_COSMETICS* car_cos;
	int friToUse;
	int lift;
	int a, b, speed;
	int count, i;
	CAR_LOCALS _cl;
	LONGVECTOR4 deepestNormal, deepestLever, deepestPoint;
	LONGVECTOR4 pointPos, surfacePoint, surfaceNormal;
	LONGVECTOR4 lever, reaction;
	VECTOR direction;
	sdPlane* SurfacePtr;

	if (cp->controlType == CONTROL_TYPE_NONE)
		return;

	/* A live car with no cosmetics has no cPoints/colBox to step. The
	 * collision setup skips such traffic cars; do not dereference carCos. */
	if (cp->ap.carCos == NULL)
		return;

	SurfacePtr = NULL;
	_cl.aggressive = handlingType[cp->hndType].aggressiveBraking;
	_cl.extraangulardamping = 0;

	// JERICHO-HOOK: per-car physics tuning (gravity / angular settle / springs).
	// Prefilled with the stock constants; no handler = stock.
	_cl.gravity = GRAVITY_FORCE;
	_cl.angularDamping = 128;
	_cl.springRate = 230;
	_cl.springDamping = 100;
	{
		JER_ARGS_PHYSICS_PARAMS jer;

		jer.car = cp;
		jer.gravity = _cl.gravity;
		jer.angularDamping = _cl.angularDamping;
		jer.springRate = _cl.springRate;
		jer.springDamping = _cl.springDamping;
		jer_fire(JER_EVENT_GET_PHYSICS_PARAMS, &jer);
		_cl.gravity = jer.gravity;
		_cl.angularDamping = jer.angularDamping;
		_cl.springRate = jer.springRate;
		_cl.springDamping = jer.springDamping;
	}

	for (i = 0; i < 3; i++)
	{
		_cl.vel[i] = cp->st.n.linearVelocity[i];
		_cl.avel[i] = cp->st.n.angularVelocity[i];
		
		cp->st.n.fposition[i] = (cp->st.n.fposition[i] & 0xF) + cp->hd.where.t[i] * 16;
	}

	cp->hd.acc[0] = 0;
	cp->hd.acc[1] = _cl.gravity; // apply gravity
	cp->hd.acc[2] = 0;

	// calculate car speed
	a = ABS(FIXEDH(_cl.vel[0]));
	b = ABS(FIXEDH(_cl.vel[2]));

	if (a < b)
		speed = b + a / 2;
	else
		speed = a + b / 2;

	cp->hd.speed = speed;

	// JERICHO: sample the local player's car for the handling report. Sits here
	// because this is the one place per step where speed, thrust, steering and
	// the resolved cosmetics are all in hand. Inert without JERICHO_HANDLING_PROBE.
	JerHandleProbeStep(cp);

	// JERICHO-HOOK: observe car state at the top of StepOneCar.
	{
		JER_ARGS_CAR_STEP jerArgs;

		jerArgs.car = cp;
		jerArgs.speed = speed;
		jerArgs.velX = _cl.vel[0];
		jerArgs.velZ = _cl.vel[2];
		jerArgs.avelY = _cl.avel[1];
		jer_fire(JER_EVENT_CAR_STEP, &jerArgs);
	}

	// JERICHO-HOOK: capture/apply a player car's transform for network
	// state-resync (see JER_ARGS_NET_CAR_STATE).
	if (cp->controlType == CONTROL_TYPE_PLAYER)
	{
		JER_ARGS_NET_CAR_STATE jerNetCar;

		jerNetCar.car = cp;
		jerNetCar.padId = (cp->ai.padid != NULL) ? *cp->ai.padid : -1;
		jerNetCar.frame = 0;
		jerNetCar.x = cp->hd.where.t[0];
		jerNetCar.y = cp->hd.where.t[1];
		jerNetCar.z = cp->hd.where.t[2];
		jerNetCar.heading = cp->hd.direction;
		jerNetCar.apply = 0;
		jerNetCar.handled = 0;
		jer_fire(JER_EVENT_NET_CAR_STATE, &jerNetCar);

		if (jerNetCar.apply)
		{
			cp->hd.where.t[0] = jerNetCar.x;
			cp->hd.where.t[1] = jerNetCar.y;
			cp->hd.where.t[2] = jerNetCar.z;
			cp->hd.direction = jerNetCar.heading;
		}
	}

	car_cos = cp->ap.carCos;
	lift = 0;

	gte_SetRotMatrix(&cp->hd.where);
	gte_SetTransMatrix(&cp->hd.where);

	count = 12;

	if (cp->hd.where.m[1][1] > 2048)
	{
		if(cp->controlType == CONTROL_TYPE_CIV_AI)
			count = (cp->totalDamage != 0) * 4;
		else
			count = 4;
	}

	count--;

	// calculate lifting factor
	while (count >= 0)
	{
		gte_ldv0(&car_cos->cPoints[count]);

		gte_rtv0tr();

		gte_stlvnl(pointPos);

		lever[0] = pointPos[0] - cp->hd.where.t[0];
		lever[1] = pointPos[1] - cp->hd.where.t[1];
		lever[2] = pointPos[2] - cp->hd.where.t[2];

		FindSurfaceD2((VECTOR*)pointPos, (VECTOR*)surfaceNormal, (VECTOR*)&surfacePoint, &SurfacePtr);

		if (SurfacePtr && SurfacePtr->surface == SURF_GRASS)
		{
			int roughness = (RSIN((surfacePoint[0] + surfacePoint[2]) * 2) >> 8) / 3;

			// Nattdy - crumple: damaged wheels transmit more surface roughness
			// JERICHO-HOOK: query cumulative wheel damage -> modules
			{
				JER_ARGS_QUERY_INT jerArgs;

				jerArgs.carId = cp->id;
				jerArgs.result = 0;
				jer_fire(JER_EVENT_GET_WHEEL_DAMAGE, &jerArgs);
				roughness = FIXEDH(roughness * (4096 + jerArgs.result));
			}

			surfacePoint[1] += roughness;
		}

		if ((surfacePoint[1] - pointPos[1]) - 1U < 799)
		{
			int newLift;

			newLift = FIXEDH((surfacePoint[1] - pointPos[1]) * surfaceNormal[1]);

			if (lift < newLift)
			{
				friToUse = 0;

				deepestNormal[0] = surfaceNormal[0];
				deepestNormal[1] = surfaceNormal[1];
				deepestNormal[2] = surfaceNormal[2];

				deepestLever[0] = lever[0];
				deepestLever[1] = lever[1];
				deepestLever[2] = lever[2];

				deepestPoint[0] = surfacePoint[0];
				deepestPoint[1] = surfacePoint[1];
				deepestPoint[2] = surfacePoint[2];

				lift = newLift;

				if (count > 3)
					friToUse = 3;
			}
		}

		count--;
	}

	// do lifting
	if (lift != 0)
	{
		int strikeVel;
		int componant;

		int lever_dot_n;
		int twistY;
		int displacementsquared;

		lever[0] = FIXEDH(_cl.avel[1] * deepestLever[2] - _cl.avel[2] * deepestLever[1]) + _cl.vel[0];
		lever[1] = FIXEDH(_cl.avel[2] * deepestLever[0] - _cl.avel[0] * deepestLever[2]) + _cl.vel[1];
		lever[2] = FIXEDH(_cl.avel[0] * deepestLever[1] - _cl.avel[1] * deepestLever[0]) + _cl.vel[2];

		twistY = car_cos->twistRateY;

		lever_dot_n = FIXEDH(deepestLever[0] * deepestNormal[0] + deepestLever[1] * deepestNormal[1] + deepestLever[2] * deepestNormal[2]);
		displacementsquared = FIXEDH(((deepestLever[0] * deepestLever[0] + deepestLever[1] * deepestLever[1] + deepestLever[2] * deepestLever[2]) - lever_dot_n * lever_dot_n) * twistY) + 4096;

		strikeVel = (lever[0] >> 6) * (deepestNormal[0] >> 6) + (lever[1] >> 6) * (deepestNormal[1] >> 6) + (lever[2] >> 6) * (deepestNormal[2] >> 6);
		impulse = (strikeVel / displacementsquared) * -2048;

		// apply friction
		componant = 2;
		do {
			int loss;
			int limit;

			limit = frictionLimit[friToUse + 2 - componant];
			loss = lever[componant] * 67;

			if (loss <= limit)
			{
				if (loss < -limit)
					limit = -limit;
				else
					limit = loss;
			}

			reaction[componant] = FIXEDH(impulse * deepestNormal[componant] - limit);
			componant--;
		} while (componant >= 0);

		if (impulse > 20000)
		{
			if (gNight == 1)
			{
				direction.vx = 0;
				direction.vy = 50;
				direction.vz = 0;

				Setup_Sparks((VECTOR*)&deepestPoint, &direction, 15, 1);
			}
			else
			{
				direction.vx = 0;
				direction.vy = 40;
				direction.vz = 0;

				Setup_Debris((VECTOR*)&deepestPoint, &direction, 10, 0);
			}

			if (SurfacePtr && (SurfacePtr->surface != SURF_DEEPWATER) && (SurfacePtr->surface != SURF_WATER))
			{
				CollisionSound(GetPlayerId(cp), cp, (impulse / 6 + (impulse >> 0x1f) >> 3) - (impulse >> 0x1f), 0);
			}
		}

		cp->hd.acc[0] += reaction[0];
		cp->hd.acc[1] += reaction[1];
		cp->hd.acc[2] += reaction[2];

		cp->hd.aacc[0] += FIXEDH(deepestLever[1] * reaction[2] - deepestLever[2] * reaction[1]);
		cp->hd.aacc[1] += FIXEDH(deepestLever[2] * reaction[0] - deepestLever[0] * reaction[2]);
		cp->hd.aacc[2] += FIXEDH(deepestLever[0] * reaction[1] - deepestLever[1] * reaction[0]);

		//if (lift != 0)
		{
			lever[0] = FIXEDH(lift * deepestNormal[0]);
			lever[1] = FIXEDH(lift * deepestNormal[1]);
			lever[2] = FIXEDH(lift * deepestNormal[2]);

			cp->hd.where.t[0] += lever[0];
			cp->hd.where.t[1] += lever[1];
			cp->hd.where.t[2] += lever[2];

			cp->st.n.fposition[0] += lever[0] * 16;
			cp->st.n.fposition[1] += lever[1] * 16;
			cp->st.n.fposition[2] += lever[2] * 16;

			gte_SetTransMatrix(&cp->hd.where);

			_cl.extraangulardamping = 1;

			if (lift > 120)
				cp->st.n.linearVelocity[1] = 0;
		}
	}

	AddWheelForcesDriver1(cp, &_cl);
	ConvertTorqueToAngularAcceleration(cp, &_cl);

	// JERICHO-HOOK: inject yaw torque after ConvertTorqueToAngularAcceleration.
	{
		JER_ARGS_CAR_TORQUE jerArgs;

		jerArgs.car = cp;
		jerArgs.yawTorque = 0;
		jerArgs.extraDamping = _cl.extraangulardamping;
		jer_fire(JER_EVENT_CAR_TORQUE, &jerArgs);
		cp->hd.aacc[1] += jerArgs.yawTorque;
	}

	cp->hd.mayBeColliding = 0;
}