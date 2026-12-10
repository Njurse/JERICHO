/* dualstick.c - camera-relative left stick + right-stick / mouse camera orbit, on foot.
 *
 * Hooks, nothing else:
 *   JER_EVENT_PED_INPUT   remap the left stick (or D-pad) into a run-forward
 *                         press and remember the heading the stick points at
 *                         in the camera's frame
 *   JER_EVENT_PED_MOVE    turn the ped to that heading and scale the run
 *                         speed by the stick deflection (the one point where
 *                         a speed write survives the runner re-arm)
 *   JER_EVENT_CAMERA_LOOK right stick / mouse turn the camera orbit
 *   JER_EVENT_CAMERA      the look pitch tilts the view
 *   JER_EVENT_GAME_START  forget per-level state
 *
 * Aim mode (dualstick_set_aiming, driven by a weapon module such as d2pl):
 *   - the look rate halves and the orbit holds still when no stick/mouse input
 *   - standing still, the body turns in place once the aim is more than
 *     DS_TURN_START off its facing (a bounded step per tick)
 *   - pulling the stick back (inside the backpedal cone) backs the ped up at
 *     run speed with the run clip played in reverse, facing the view
 *
 * Headings: the view heading is the direction the camera looks (0..4095,
 * stick up = straight ahead of the view). The engine moves the ped along
 * dir.vy - 2048, so a ped that should travel along h needs dir.vy = h + 2048.
 */

#include "jericho.h"
#include "jer_events.h"
#include "jer_pause_menu.h"
#include "jer_config.h"
#include "jer_npc.h"

#include "driver2.h"
#include "players.h"
#include "main.h"
#include "pad.h"
#include "pedest.h"
#include "dr2roads.h"

#include "dualstick.h"
#include "../ragdoll/ragdoll.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef PSX
#include <SDL.h>
#endif

#define DS_CFG_MOD		"pedhacks"

#define DS_MOVE_DEADZONE	24
#define DS_LOOK_DEADZONE	24
#define DS_TURN_STEP		300		/* max ped turn per tick (~26 degrees) */
#define DS_FULL_DEFLECT		90	/* stick deflection (0..127) that already gives the stock run speed */
#define DS_SPEED_LERP		4		/* speed closes 1/n of the gap per tick */
#define DS_PITCH_MAX		600		/* default look limit, ~53 degrees each way */
#define DS_BASE_PITCH		65		/* level 3rd-person slight downward angle (~5.7 deg) */
#define DS_ORBIT_PITCH_UP	340		/* max upward orbit pitch when not aiming (~30 deg) */
#define DS_ORBIT_PITCH_DOWN	680		/* max downward orbit pitch when not aiming (~60 deg) */
#define DS_PIVOT_HEIGHT		170		/* orbit pivot above ped root (shoulders/upper back) */
#define DS_PIVOT_UP_LIFT	35		/* extra pivot lift when looking up so torso stays out of sky */
#define DS_RUN_PULLBACK		55		/* subtle extra distance at full run speed */
#define DS_GROUND_CLEAR		55		/* min camera clearance above road surface */
#define DS_RESET_RATE		220		/* max yaw step per tick during camera reset */
#define DS_RESET_PITCH_RATE	80		/* max pitch step per tick during camera reset */
#define DS_AUTOCENTER_DELAY	45		/* ticks (~1.5s) after manual look before auto-center */
#define DS_AUTOCENTER_CONE	640		/* ~56 deg from forward: never auto-center when running toward cam */
#define DS_STICK_BASE		16		/* look speed setting that equals the base rate */
#define DS_STICK_RATE_MAX	72		/* camera yaw units per tick at full deflection, base speed */
#define DS_MOUSE_SCALE		16		/* mouse counts: look speed / DS_MOUSE_SCALE = units per count */
#define DS_MOUSE_CLAMP		200		/* one resume after a pause must not whip the camera round */
#define DS_AIM_LOOK_DIV		2		/* look rate divided by this while aiming */
#define DS_TURN_START		228		/* aiming, standing: body turns in place past ~20 degrees */
#define DS_TURN_RATE		160		/* ... at up to ~14 degrees a tick */
#define DS_BACK_CONE		910		/* default backpedal cone half-angle (~80 degrees) */
#define DS_ANGLE_TO_RAD		(6.28318530718f / 4096.0f)

static int sEnabled;			/* the pause-menu setting */
static int sRequired;			/* DUALSTICK_REQ_* bits from a module */
static int sLookSpeed = 16;		/* 4..64 */
static int sInvertX;
static int sInvertY;
static int sAutoCenter;			/* optional gentle follow behind forward movement (off by default) */
static int sMouse;			/* the pause-menu setting */
static int sLookHold;

/* aim mode (module-driven) */
static int sAiming;
static int sBackOK;
static int sBackCone = DS_BACK_CONE;
static int sCamExternal;
static int sPitchMax = DS_PITCH_MAX;

/* per-tick state */
static int sMoveFrame = -100;	/* FrameCnt of the last tick PED_INPUT remapped */
static int sLastLookFrame = -100;
static int sLastStickHeading;	/* stick angle relative to camera, 0..4095 */
static int sDesired;		/* movement heading, 0..4095 */
static int sDeflect;		/* 0..127 */
static int sRunSpeed;		/* smoothed ped speed */
static int sViewHeading;
static int sPitch;
static int sWasOnFoot;
static int sPivotY;			/* damped vertical orbit pivot (render Y-down) */
static int sPivotInit;
static int sSmoothDist;		/* instant wall pull-in, smooth pull-out recovery */
static int sResetting;		/* smooth camera reset behind ped in progress */
static int sResetBtnPrev;	/* edge-detect for camera reset button */
static int sBackpedal;		/* PED_INPUT chose backpedal this tick */
static void* sReversePed;	/* ped whose reverse-anim bit we set, or NULL */

static int Active(void)
{
	return sEnabled || (sRequired & DUALSTICK_REQ_ENABLE);
}

static int MouseOn(void)
{
	return sMouse || (sRequired & DUALSTICK_REQ_MOUSE);
}

int dualstick_enabled(void) { return Active(); }
int dualstick_moving(void) { return FrameCnt - sMoveFrame <= 2; }
int dualstick_view_heading(void) { return sViewHeading; }
int dualstick_look_pitch(void) { return sPitch; }
void dualstick_require(int flags) { sRequired = flags; }
void dualstick_set_look_hold(int hold) { sLookHold = hold; }
void dualstick_set_aiming(int aiming) { sAiming = aiming != 0; }
int dualstick_aiming(void) { return sAiming; }
void dualstick_set_backpedal(int allowed, int coneHalfAngle) { sBackOK = allowed != 0; sBackCone = coneHalfAngle; }
int dualstick_backing_up(void) { return sReversePed != NULL; }
void dualstick_set_camera_external(int external) { sCamExternal = external != 0; }

void dualstick_set_pitch_limit(int units)
{
	sPitchMax = units < 100 ? 100 : (units > 1000 ? 1000 : units);

	if (sPitch > sPitchMax) sPitch = sPitchMax;
	if (sPitch < -sPitchMax) sPitch = -sPitchMax;
}

static int Atan2Angle(int y, int x)
{
	if (x == 0 && y == 0)
		return 0;

	return (int)(atan2f((float)y, (float)x) / DS_ANGLE_TO_RAD) & 0xfff;
}

static int AngleDiff(int to, int from)
{
	return (((to - from) + 2048) & 0xfff) - 2048;
}

static int OnFoot(PLAYER* pl)
{
	return pl != NULL && pl->playerCarId < 0 && pl->pPed != NULL;
}

/* The reverse-frames bit is also the car door side: only clear it if this
 * module set it, and before the engine reads the action press. */
static void ReleaseReverse(void)
{
	if (sReversePed != NULL)
		jer_npc_set_reverse_anim((JerNpc*)sReversePed, 0);

	sReversePed = NULL;
}

/* ------------------------------------------------------------------ */
/* left stick                                                          */
/* ------------------------------------------------------------------ */

static int DualOnPedInput(void* userdata, void* args)
{
	JER_ARGS_PED_INPUT* a = (JER_ARGS_PED_INPUT*)args;
	PLAYER* pl = (PLAYER*)a->player;
	int sx, sy, mag, stickHeading;

	(void)userdata;

	sBackpedal = 0;

	if (!Active() || pl != &player[0] || !OnFoot(pl))
	{
		ReleaseReverse();
		return JER_RESULT_CONTINUE;
	}

	/* ragdolled: the ragdoll owns the ped */
	if (ragdoll_get_state() != RAGDOLL_NONE)
		return JER_RESULT_CONTINUE;

	/* car entry and the like keep their stock behaviour */
	if (a->pad & (TANNER_PAD_ACTION | MPAD_L3))
	{
		ReleaseReverse();
		return JER_RESULT_CONTINUE;
	}

	sViewHeading = a->cameraYaw & 0xfff;

	sx = a->stickX;
	sy = a->stickY;

	/* Cross is repurposed as camera reset on foot while dualstick owns
	 * movement, and stickX is always zeroed so stock ProcessTannerPad
	 * never steers Tanner behind our back (even inside the deadzone). */
	a->pad &= ~MPAD_CROSS;
	a->stickX = 0;
	mag = abs(sx) > abs(sy) ? abs(sx) : abs(sy);

	if (mag <= DS_MOVE_DEADZONE)
	{
		/* stick centred: D-pad / keyboard arrows get the same remap */
		int dx = 0, dy = 0;

		if (a->pad & MPAD_D_UP)		dy -= 127;
		if (a->pad & MPAD_D_DOWN)	dy += 127;
		if (a->pad & MPAD_D_LEFT)	dx -= 127;
		if (a->pad & MPAD_D_RIGHT)	dx += 127;

		if (dx == 0 && dy == 0)
			return JER_RESULT_CONTINUE;

		sx = dx;
		sy = dy;
		mag = 127;
	}

	/* stick up (negative Y) = 0, right = 1024 */
	stickHeading = Atan2Angle(sx, -sy);
	sLastStickHeading = stickHeading;
	sDesired = (sViewHeading + stickHeading) & 0xfff;
	sDeflect = mag > 127 ? 127 : mag;
	sMoveFrame = FrameCnt;

	/* aiming and pulling back: back up instead of turning round */
	sBackpedal = sAiming && sBackOK && abs((stickHeading & 0xfff) - 2048) < sBackCone;

	/* always run forward; the heading is applied in PED_MOVE. Zero the
	 * analog steer so ProcessTannerPad does not turn the ped behind us. */
	a->pad &= ~(TANNER_PAD_GOFORWARD | TANNER_PAD_GOBACK | TANNER_PAD_TURNLEFT | TANNER_PAD_TURNRIGHT);
	a->pad |= TANNER_PAD_GOFORWARD;
	a->stickX = 0;

	return JER_RESULT_CONTINUE;
}

static int DualOnPedMove(void* userdata, void* args)
{
	JER_ARGS_PED_MOVE* a = (JER_ARGS_PED_MOVE*)args;
	LPPEDESTRIAN ped = (LPPEDESTRIAN)a->ped;
	int cur, diff, target, delta, maxSpeed;

	(void)userdata;

	/* PED_MOVE also fires for civilians (their padId is 0 too): only the player's
	 * own ped may touch the shared run-speed state, or every pedestrian on screen
	 * drags sRunSpeed around and the player crawls. (mp: the moved ped need not be
	 * player[0].pPed, so also accept the one standing at the player's position.) */
	if (ped == NULL || a->padId != 0 || ped->pedType > OTHER_MODEL)
		return JER_RESULT_CONTINUE;

	if ((void*)ped != (void*)player[0].pPed &&
		!(ped->position.vx == player[0].pos[0] && ped->position.vz == player[0].pos[2]))
		return JER_RESULT_CONTINUE;

	/* the reverse-run bit lives only while backpedalling */
	if (sReversePed != NULL && !(Active() && dualstick_moving() && sBackpedal))
		ReleaseReverse();

	if (!Active())
		return JER_RESULT_CONTINUE;

	if (!dualstick_moving())
	{
		/* stick released: bleed the smoothed speed off for the next start */
		sRunSpeed -= sRunSpeed / 4;

		if (sRunSpeed < 1)
			sRunSpeed = 0;

		/* aiming while standing: turn the whole body toward the aim once the
		 * twist passes DS_TURN_START, so a spine twist never has to carry
		 * more than its limit (no 180-degree torso) */
		if (sAiming && ragdoll_get_state() == RAGDOLL_NONE)
		{
			cur = (ped->dir.vy - 2048) & 0xfff;
			diff = AngleDiff(sViewHeading, cur);

			if (abs(diff) > DS_TURN_START)
			{
				if (diff > DS_TURN_RATE)
					diff = DS_TURN_RATE;
				else if (diff < -DS_TURN_RATE)
					diff = -DS_TURN_RATE;

				ped->dir.vy = (short)((cur + diff + 2048) & 0xfff);
			}
		}

		return JER_RESULT_CONTINUE;
	}

	if (ragdoll_get_state() != RAGDOLL_NONE)
		return JER_RESULT_CONTINUE;

	if (sBackpedal)
	{
		/* face the view and back up: the run clip plays in reverse (the
		 * reverse-frames bit), a fast backpedal instead of the stock slow
		 * walk-back */
		ped->dir.vy = (short)((sViewHeading + 2048) & 0xfff);
	}
	else
	{
		/* turn toward the stick heading, a bounded step per tick */
		cur = (ped->dir.vy - 2048) & 0xfff;
		diff = AngleDiff(sDesired, cur);

		if (diff > DS_TURN_STEP)
			diff = DS_TURN_STEP;
		else if (diff < -DS_TURN_STEP)
			diff = -DS_TURN_STEP;

		ped->dir.vy = (short)((cur + diff + 2048) & 0xfff);
	}

	/* the runner re-armed speed to its maximum: scale it by the deflection */
	maxSpeed = ped->speed;

	if (maxSpeed > 0)
	{
		target = (sDeflect - DS_MOVE_DEADZONE) * maxSpeed / (DS_FULL_DEFLECT - DS_MOVE_DEADZONE);

		if (target < 0)
			target = 0;
		if (target > maxSpeed)
			target = maxSpeed;

		/* a slow turn onto a new heading should not slide sideways */
		if (!sBackpedal && abs(AngleDiff(sDesired, (ped->dir.vy - 2048) & 0xfff)) > 1024)
			target = target / 4;

		delta = target - sRunSpeed;

		if (abs(delta) < DS_SPEED_LERP)
			sRunSpeed = target;
		else
			sRunSpeed += delta / DS_SPEED_LERP;

		if (sBackpedal)
		{
			ped->speed = -sRunSpeed;
			jer_npc_set_reverse_anim((JerNpc*)ped, 1);
			sReversePed = ped;
		}
		else
		{
			ped->speed = sRunSpeed;
		}
	}

	return JER_RESULT_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* right stick + mouse                                                 */
/* ------------------------------------------------------------------ */

/* deadzoned magnitude 0..4096, squared, sign kept: fine near centre, fast at the edge */
static int StickCurve(int raw)
{
	int mag = abs(raw);
	int m, c;

	if (mag <= DS_LOOK_DEADZONE)
		return 0;

	m = (mag - DS_LOOK_DEADZONE) * 4096 / (127 - DS_LOOK_DEADZONE);
	c = (m * m) >> 12;
	return raw < 0 ? -c : c;
}

static int Clamp(int v, int lo, int hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

static int ResetButtonDown(PLAYER* lp)
{
	int down = 0;

	if (lp != NULL && lp->padid >= 0 && (Pads[lp->padid].mapped & MPAD_CROSS))
		down = 1;

#ifndef PSX
	{
		const Uint8* keys = SDL_GetKeyboardState(NULL);
		if (keys != NULL && keys[SDL_SCANCODE_C])
			down = 1;
	}

	if (MouseOn() && (SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_MMASK))
		down = 1;
#endif

	return down;
}

static int DualOnCameraLook(void* userdata, void* args)
{
	JER_ARGS_CAMERA_LOOK* a = (JER_ARGS_CAMERA_LOOK*)args;
	PLAYER* lp = (PLAYER*)a->player;
	int cx, cy, yaw = 0, pitch = 0, div, mdx = 0, mdy = 0;
	int resetDown, resetEdge;

	(void)userdata;

	if (!Active() || lp != &player[0] || !OnFoot(lp))
	{
		if (lp == &player[0] && sWasOnFoot)
		{
			sWasOnFoot = 0;
			sPitch = 0;
			sPivotInit = 0;
			sSmoothDist = 0;
			sResetting = 0;
			sResetBtnPrev = 0;
		}
		return JER_RESULT_CONTINUE;
	}

	if (!sWasOnFoot)
	{
		sWasOnFoot = 1;
		sPitch = 0;
		sPivotInit = 0;
		sSmoothDist = 0;
		sResetting = 0;
		sResetBtnPrev = ResetButtonDown(lp);
		sLastLookFrame = FrameCnt;
	}

	/* Modern third-person free-orbit: always own the orbit on foot so the
	 * stock chase cam never fights lookaround or whips around into a spin
	 * when running sideways or towards the camera. */
	a->suppress = 1;
	a->gripOrbit = 1;

	if (sLookHold)
	{
		sResetting = 0;
		return JER_RESULT_CONTINUE;
	}

#ifndef PSX
	if (MouseOn())
	{
		int dx = 0, dy = 0;

		SDL_GetRelativeMouseState(&dx, &dy);
		mdx = Clamp(dx, -DS_MOUSE_CLAMP, DS_MOUSE_CLAMP);
		mdy = Clamp(dy, -DS_MOUSE_CLAMP, DS_MOUSE_CLAMP);
	}
#endif

	cx = StickCurve(a->stickX);
	cy = StickCurve(a->stickY);

	resetDown = ResetButtonDown(lp);
	resetEdge = resetDown && !sResetBtnPrev;
	sResetBtnPrev = resetDown;

	if (cx != 0 || cy != 0 || mdx != 0 || mdy != 0)
	{
		/* Manual look input immediately cancels any camera reset */
		sResetting = 0;
		sLastLookFrame = FrameCnt;

		div = sAiming ? DS_AIM_LOOK_DIV : 1;

		/* stick: rate control, one shared curve and max rate on both axes */
		yaw = cx * sLookSpeed * DS_STICK_RATE_MAX / (4096 * DS_STICK_BASE * div);
		pitch = cy * sLookSpeed * DS_STICK_RATE_MAX / (4096 * DS_STICK_BASE * div);

		/* mouse: position control, 1:1 per count on both axes */
		yaw += mdx * sLookSpeed / (DS_MOUSE_SCALE * div);
		pitch += mdy * sLookSpeed / (DS_MOUSE_SCALE * div);

		if (sInvertX)
			yaw = -yaw;

		if (yaw != 0)
			lp->cameraAngle = (lp->cameraAngle + yaw) & 0xfff;

		{
			int pitchMin = sAiming ? -sPitchMax : -(DS_ORBIT_PITCH_UP + DS_BASE_PITCH);
			int pitchMax = sAiming ? sPitchMax : (DS_ORBIT_PITCH_DOWN - DS_BASE_PITCH);
			if (pitchMin < -sPitchMax) pitchMin = -sPitchMax;
			if (pitchMax > sPitchMax) pitchMax = sPitchMax;
			sPitch = Clamp(sPitch + (sInvertY ? -pitch : pitch), pitchMin, pitchMax);
		}

		return JER_RESULT_CONTINUE;
	}

	if (sAiming)
	{
		sResetting = 0;
		return JER_RESULT_CONTINUE;
	}

	if (resetEdge)
		sResetting = 1;

	if (sResetting)
	{
		/* Smoothly ease both yaw (behind Tanner) and pitch (level) */
		int targetYaw = (lp->dir + 2048) & 0xfff;
		int curYaw = lp->cameraAngle & 0xfff;
		int yawDiff = AngleDiff(targetYaw, curYaw);
		int pitchDiff = -sPitch;

		if (abs(yawDiff) <= 12 && abs(pitchDiff) <= 8)
		{
			lp->cameraAngle = targetYaw;
			sPitch = 0;
			sResetting = 0;
		}
		else
		{
			int yStep = yawDiff / 4;
			int pStep = pitchDiff / 4;

			if (yStep == 0 && yawDiff != 0) yStep = yawDiff > 0 ? 1 : -1;
			if (pStep == 0 && pitchDiff != 0) pStep = pitchDiff > 0 ? 1 : -1;

			yStep = Clamp(yStep, -DS_RESET_RATE, DS_RESET_RATE);
			pStep = Clamp(pStep, -DS_RESET_PITCH_RATE, DS_RESET_PITCH_RATE);

			lp->cameraAngle = (curYaw + yStep) & 0xfff;
			sPitch += pStep;
		}

		return JER_RESULT_CONTINUE;
	}

	/* Optional gentle auto-center: ONLY when running forward-ish and after a
	 * quiet window following manual look; NEVER when running towards the cam. */
	if (sAutoCenter && dualstick_moving() && (FrameCnt - sLastLookFrame > DS_AUTOCENTER_DELAY))
	{
		int fwdOff = abs(AngleDiff(sLastStickHeading, 0));

		if (fwdOff < DS_AUTOCENTER_CONE)
		{
			int targetYaw = (lp->dir + 2048) & 0xfff;
			int curYaw = lp->cameraAngle & 0xfff;
			int yawDiff = AngleDiff(targetYaw, curYaw);
			int yStep = Clamp(yawDiff / 24, -24, 24);

			if (yStep != 0)
				lp->cameraAngle = (curYaw + yStep) & 0xfff;

			if (sPitch != 0)
				sPitch -= sPitch / 24;
		}
	}

	return JER_RESULT_CONTINUE;
}

int dualstick_apply_orbit(void* cameraArgs)
{
	JER_ARGS_CAMERA* a = (JER_ARGS_CAMERA*)cameraArgs;
	PLAYER* lp;
	VECTOR* pos;
	SVECTOR* ang;
	int* base;
	int camAngle, dist, totalPitch, cp, sp, hdist;
	int pivotX, pivotY, pivotZ;
	VECTOR probe;
	int groundY;

	if (a == NULL || !Active() || a->cameraView != 0 || a->inCar != 0)
		return 0;

	if (a->cameraPosition == NULL || a->cameraAngle == NULL || a->basePos == NULL)
		return 0;

	lp = (PLAYER*)a->player;
	if (lp == NULL || lp != &player[0] || !OnFoot(lp))
		return 0;

	pos = (VECTOR*)a->cameraPosition;
	ang = (SVECTOR*)a->cameraAngle;
	base = (int*)a->basePos;

	camAngle = lp->cameraAngle & 0xfff;
	totalPitch = DS_BASE_PITCH + sPitch;
	totalPitch = Clamp(totalPitch, -DS_ORBIT_PITCH_UP, DS_ORBIT_PITCH_DOWN);

	/* Rockstar-style framing:
	 *  - looking up pulls the orbit in and lifts the pivot slightly toward the head
	 *    so the character doesn't block the skyline and ground clearance stays smooth
	 *  - looking down widens slightly for spatial awareness
	 *  - running adds a subtle kinetic pullback
	 *  - wall collision snaps inward immediately, then recovers smoothly */
	{
		int baseDist = lp->cameraDist > 120 ? lp->cameraDist : 120;
		int wantDist = baseDist;
		int pivotLift = 0;

		if (totalPitch < 0)
		{
			int upFrac = (-totalPitch * 4096) / DS_ORBIT_PITCH_UP;
			wantDist -= (baseDist * 28 * upFrac) / (100 * 4096);
			pivotLift = (DS_PIVOT_UP_LIFT * upFrac) >> 12;
		}
		else if (totalPitch > 200)
		{
			int dnFrac = ((totalPitch - 200) * 4096) / (DS_ORBIT_PITCH_DOWN - 200);
			wantDist += (baseDist * 12 * dnFrac) / (100 * 4096);
		}

		if (dualstick_moving() && sRunSpeed > 0 && !sAiming)
		{
			int spFrac = sRunSpeed > 40 ? 40 : sRunSpeed;
			wantDist += (DS_RUN_PULLBACK * spFrac) / 40;
		}

		if (wantDist < 120)
			wantDist = 120;

		if (sSmoothDist <= 0 || wantDist < sSmoothDist)
			sSmoothDist = wantDist;				/* instant inward clamp on walls */
		else
			sSmoothDist += (wantDist - sSmoothDist + 5) / 6;

		dist = sSmoothDist;

		/* Damped vertical follow-pivot (render Y is inverted: smaller = higher).
		 * Filters footstep/curb jitter while snapping cleanly across teleports. */
		pivotX = base[0];
		pivotZ = base[2];
		{
			int wantPivotY = -base[1] - DS_PIVOT_HEIGHT - pivotLift;

			if (!sPivotInit || abs(wantPivotY - sPivotY) > 300)
			{
				sPivotY = wantPivotY;
				sPivotInit = 1;
			}
			else
			{
				sPivotY += (wantPivotY - sPivotY) / 3;
			}
			pivotY = sPivotY;
		}
	}

	cp = RCOS(totalPitch);
	sp = RSIN(totalPitch);
	hdist = (dist * cp) >> 12;

	pos->vx = pivotX + ((hdist * RSIN(camAngle)) >> 12);
	pos->vz = pivotZ + ((hdist * RCOS(camAngle)) >> 12);
	pos->vy = pivotY - ((dist * sp) >> 12);

	/* Keep the camera above the road surface when looking up */
	probe.vx = pos->vx;
	probe.vy = base[1];
	probe.vz = pos->vz;
	groundY = -MapHeight(&probe) - DS_GROUND_CLEAR;

	if (pos->vy > groundY)
		pos->vy = groundY;

	ang->vx = (short)totalPitch;
	ang->vy = (short)(-(camAngle + 2048));
	ang->vz = 0;

	sViewHeading = (-ang->vy) & 0xfff;
	a->override = 1;
	return 1;
}

static int DualOnCamera(void* userdata, void* args)
{
	JER_ARGS_CAMERA* a = (JER_ARGS_CAMERA*)args;
	SVECTOR* ang;

	(void)userdata;

	if (!Active() || a->cameraView != 0 || a->inCar != 0 || a->cameraAngle == NULL)
		return JER_RESULT_CONTINUE;

	if (!OnFoot(&player[0]))
		return JER_RESULT_CONTINUE;

	if (sCamExternal)
	{
		ang = (SVECTOR*)a->cameraAngle;
		sViewHeading = (-ang->vy) & 0xfff;
		return JER_RESULT_CONTINUE;
	}

	dualstick_apply_orbit(a);
	return JER_RESULT_CONTINUE;
}

static int DualOnGameStart(void* userdata, void* args)
{
	(void)userdata;
	(void)args;

	sPitch = 0;
	sRunSpeed = 0;
	sMoveFrame = -100;
	sLastLookFrame = -100;
	sLastStickHeading = 0;
	sWasOnFoot = 0;
	sPivotY = 0;
	sPivotInit = 0;
	sSmoothDist = 0;
	sResetting = 0;
	sResetBtnPrev = 0;
	sLookHold = 0;
	sAiming = 0;
	sBackpedal = 0;
	sReversePed = NULL;

	return JER_RESULT_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* pause menu: Pause -> JERICHO Addons -> Dual analog                  */
/* (one registration serves the classic and the tabbed layout)         */
/* ------------------------------------------------------------------ */

enum { DM_ENABLED, DM_SPEED, DM_INVERT_X, DM_INVERT_Y, DM_AUTOCENTER, DM_MOUSE, DM_RESET_HINT, DM_COUNT };
static int kDmIds[DM_COUNT] = { DM_ENABLED, DM_SPEED, DM_INVERT_X, DM_INVERT_Y, DM_AUTOCENTER, DM_MOUSE, DM_RESET_HINT };

static void DmSave(void)
{
	jer_config_set_bool(DS_CFG_MOD, "dualstick_enabled", sEnabled);
	jer_config_set_int(DS_CFG_MOD, "dualstick_look_speed", sLookSpeed);
	jer_config_set_bool(DS_CFG_MOD, "dualstick_invert_x", sInvertX);
	jer_config_set_bool(DS_CFG_MOD, "dualstick_invert_y", sInvertY);
	jer_config_set_bool(DS_CFG_MOD, "dualstick_autocenter", sAutoCenter);
	jer_config_set_bool(DS_CFG_MOD, "dualstick_mouse", sMouse);
}

static void DmLabel(void* ud, char* out, int max)
{
	switch (*(int*)ud)
	{
	case DM_ENABLED:
		snprintf(out, max, "Dual analog (on foot): %s%s", sEnabled ? "ON" : "OFF",
			(!sEnabled && (sRequired & DUALSTICK_REQ_ENABLE)) ? " (on: a mod needs it)" : "");
		break;
	case DM_SPEED:		snprintf(out, max, "Look speed: < %d >", sLookSpeed); break;
	case DM_INVERT_X:	snprintf(out, max, "Invert look X: %s", sInvertX ? "ON" : "OFF"); break;
	case DM_INVERT_Y:	snprintf(out, max, "Invert look Y: %s", sInvertY ? "ON" : "OFF"); break;
	case DM_AUTOCENTER:	snprintf(out, max, "Auto-center camera: %s", sAutoCenter ? "ON" : "OFF"); break;
	case DM_MOUSE:
		snprintf(out, max, "Mouse look: %s%s", sMouse ? "ON" : "OFF",
			(!sMouse && (sRequired & DUALSTICK_REQ_MOUSE)) ? " (on: a mod needs it)" : "");
		break;
	case DM_RESET_HINT:	snprintf(out, max, "Reset camera: Cross / C / Middle-click"); break;
	default:		out[0] = 0; break;
	}
}

static int DmActivate(void* ud, int dir)
{
	switch (*(int*)ud)
	{
	case DM_ENABLED:
		sEnabled = !sEnabled;
		if (!Active())
		{
			sPitch = 0;
			sRunSpeed = 0;
			sMoveFrame = -100;
			sResetting = 0;
		}
		break;
	case DM_SPEED:
		sLookSpeed += (dir ? dir : 1) * 4;
		if (sLookSpeed < 4) sLookSpeed = 4;
		if (sLookSpeed > 64) sLookSpeed = 64;
		break;
	case DM_INVERT_X:
		sInvertX = !sInvertX;
		break;
	case DM_INVERT_Y:
		sInvertY = !sInvertY;
		break;
	case DM_AUTOCENTER:
		sAutoCenter = !sAutoCenter;
		break;
	case DM_MOUSE:
		sMouse = !sMouse;
		break;
	default:
		return JER_PAUSE_QUIT_NONE;
	}

	DmSave();
	return JER_PAUSE_QUIT_NONE;
}

static const JER_PAUSE_MENU_ITEM kDmItems[] =
{
	{ NULL, DmLabel, DmActivate, &kDmIds[DM_ENABLED], NULL, 0 },
	{ NULL, DmLabel, DmActivate, &kDmIds[DM_SPEED], NULL, 1 },
	{ NULL, DmLabel, DmActivate, &kDmIds[DM_INVERT_X], NULL, 0 },
	{ NULL, DmLabel, DmActivate, &kDmIds[DM_INVERT_Y], NULL, 0 },
	{ NULL, DmLabel, DmActivate, &kDmIds[DM_AUTOCENTER], NULL, 0 },
	{ NULL, DmLabel, DmActivate, &kDmIds[DM_MOUSE], NULL, 0 },
	{ NULL, DmLabel, NULL,       &kDmIds[DM_RESET_HINT], NULL, 0 },
};

static const JER_PAUSE_MENU kDmMenu = { "Dual analog", kDmItems, (int)(sizeof(kDmItems) / sizeof(kDmItems[0])), "pedhacks.dualstick" };

void dualstick_register(JERICHO_CONTEXT* ctx)
{
	sEnabled = jer_config_get_bool(DS_CFG_MOD, "dualstick_enabled", 0);
	sLookSpeed = jer_config_get_int(DS_CFG_MOD, "dualstick_look_speed", 16);
	sInvertX = jer_config_get_bool(DS_CFG_MOD, "dualstick_invert_x", 0);
	sInvertY = jer_config_get_bool(DS_CFG_MOD, "dualstick_invert_y", 0);
	sAutoCenter = jer_config_get_bool(DS_CFG_MOD, "dualstick_autocenter", 0);
	sMouse = jer_config_get_bool(DS_CFG_MOD, "dualstick_mouse", 0);

	if (sLookSpeed < 4) sLookSpeed = 4;
	if (sLookSpeed > 64) sLookSpeed = 64;

	sRequired = 0;
	sMoveFrame = -100;
	sLastLookFrame = -100;
	sLastStickHeading = 0;
	sRunSpeed = 0;
	sPitch = 0;
	sWasOnFoot = 0;
	sPivotY = 0;
	sPivotInit = 0;
	sSmoothDist = 0;
	sResetting = 0;
	sResetBtnPrev = 0;
	sLookHold = 0;
	sAiming = 0;
	sBackpedal = 0;
	sReversePed = NULL;

	jer_pause_menu_register(&kDmMenu);

	/* after the ragdoll's input hook (-10000), which owns the ped when ragdolled */
	ctx->jer_register_hook(ctx, JER_EVENT_PED_INPUT, DualOnPedInput, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_MOVE, DualOnPedMove, NULL, 10);
	ctx->jer_register_hook(ctx, JER_EVENT_CAMERA_LOOK, DualOnCameraLook, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_CAMERA, DualOnCamera, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_GAME_START, DualOnGameStart, NULL, 0);
	ctx->jer_log(ctx, "[pedhacks/dualstick] registered (%s)\n", sEnabled ? "on" : "off; enable in Pause > JERICHO Addons > Dual analog");
}
