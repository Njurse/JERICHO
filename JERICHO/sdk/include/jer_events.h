/*
 * jer_events.h — game-side argument structs for the JERICHO events.
 *
 * The SDK (jericho.h) stays generic; these structs carry the game's types
 * (as void* so the SDK never depends on game headers) at each hook point.
 * Modules cast the void* members back to the real types.
 *
 * Every call site in the vanilla files is a small tagged block:
 *     // JERICHO-HOOK: <what>
 *     { JER_ARGS_X a; ...; jer_fire(JER_EVENT_X, &a); }
 * With no modules registered the fire is a no-op, so the vanilla build is
 * unchanged without modules.
 */
#ifndef JERICHO_JER_EVENTS_H
#define JERICHO_JER_EVENTS_H

#include "jericho.h"


// To do: Separate CRUMPLE functions from jericho events and try to use vanilla-bound function hooks

/* JER_EVENT_COLLISION — car-car / car-world collision.
 * car0/car1: CAR_DATA* (car1 NULL for world hits); point/normal: VECTOR*;
 * howHard: impact strength; wheelMask: wheels eligible to bend (0xF = all). */
typedef struct JER_ARGS_COLLISION
{
	void* car0;
	void* car1;
	void* point;
	void* normal;
	int howHard;
	int wheelMask;
} JER_ARGS_COLLISION;

/* JER_EVENT_DENT_PASS — the vertex deformation pass.
 * car: CAR_DATA*; damage: short* (per-vertex dent weights).
 * handled: a module that owns the body deformation sets it to 1; when it is
 * left 0 the engine applies the stock (vanilla) clean->damaged vertex blend. */
typedef struct JER_ARGS_DENT_PASS
{
	void* car;
	void* damage;
	int handled;
} JER_ARGS_DENT_PASS;

/* JER_EVENT_RESET_CAR — a car's damage state is being reset. */
typedef struct JER_ARGS_RESET_CAR
{
	int carId;
} JER_ARGS_RESET_CAR;

/* JER_EVENT_GET_WHEEL_BEND — query: per-wheel bend array (SVECTOR*),
 * NULL when nothing is registered. */
typedef struct JER_ARGS_QUERY_PTR
{
	int carId;
	void* result;
} JER_ARGS_QUERY_PTR;

/* JER_EVENT_GET_WHEEL_DAMAGE — query: cumulative wheel damage 0..4096. */
typedef struct JER_ARGS_QUERY_INT
{
	int carId;
	int result;
} JER_ARGS_QUERY_INT;

/* JER_EVENT_GET_IMPACT_INFO — query: newest impact for the debug overlay.
 * point/normal: VECTOR* out; howHard: int* out. */
typedef struct JER_ARGS_IMPACT_INFO
{
	int carId;
	void* point;
	void* normal;
	void* howHard;
} JER_ARGS_IMPACT_INFO;

/* JER_EVENT_DRAW_WHEEL — wheel draw; a module may distort the per-wheel
 * vertex copy (SVECTOR*) for camber/toe, or set hide=1 to skip drawing this
 * wheel entirely (e.g. a totaled wreck with the wheels blown off). */
typedef struct JER_ARGS_DRAW_WHEEL
{
	int carId;
	int wheelnum;
	void* verts;
	int numVerts;
	int hide;		/* out: set 1 to skip drawing this wheel */
} JER_ARGS_DRAW_WHEEL;

/* JER_EVENT_GET_WHEEL_PARAMS — query: wheel-damage physics parameters the
 * engine needs: front/rear steering-deviation scales and the lateral scrub
 * force. All 0 = no wheel-damage influence (stock behavior). */
typedef struct JER_ARGS_WHEEL_PARAMS
{
	int carId;
	int frontScale;
	int rearScale;
	int scrubForce;
} JER_ARGS_WHEEL_PARAMS;

/* JER_EVENT_GET_PHYSICS_PARAMS — query: per-car physics tuning, fired once at
 * the top of StepOneCar (wheelforces.c) before gravity/suspension/angular
 * settling run. All fields are in/out, prefilled with the stock constants so
 * a module edits in place; no handler = stock. */
typedef struct JER_ARGS_PHYSICS_PARAMS
{
	void* car;			/* CAR_DATA* */
	int gravity;		/* in/out: vertical accel (stock -7456; D1 -10922) */
	int angularDamping;	/* in/out: angular velocity damping factor (stock 128;
						   higher settles pitch/roll/yaw faster) */
	int springRate;		/* in/out: suspension spring constant (stock 230) */
	int springDamping;	/* in/out: suspension damper constant (stock 100) */
} JER_ARGS_PHYSICS_PARAMS;

/* JER_EVENT_GET_BUDDHA — query: clamp totalDamage below the totaled
 * threshold for the player car (Buddha mode); 0 = disabled. */
typedef struct JER_ARGS_QUERY_FLAG
{
	int result;
} JER_ARGS_QUERY_FLAG;

/* JER_EVENT_GET_WALL_RESTITUTION — query: restitution scale for a car hitting
 * building/scenery geometry, fired in CarBuildingCollision (bcollide.c) once
 * a hit is detected. result is 0..4096 (4096 = stock bounce); a module that
 * wants TMB-style "walls absorb momentum" (hard stop, little/no bounce)
 * returns a low value. No handler = stock. */
typedef struct JER_ARGS_WALL_RESTITUTION
{
	void* car;		/* CAR_DATA* that hit the building */
	int result;		/* out: restitution scale 0..4096, default 4096 */
} JER_ARGS_WALL_RESTITUTION;

/* JER_EVENT_PAUSE_MENU — pause menu shell <-> module bridge. The engine
 * keeps the Crumple Debug menu items; the module owns their state. */
enum
{
	JER_PAUSE_CRUMPLE_GET_DPAD_TEXT = 0,	/* result: const char* label */
	JER_PAUSE_CRUMPLE_GET_BUDDHA_TEXT,	/* result: const char* label */
	JER_PAUSE_CRUMPLE_GET_COL_TEXT,		/* result: const char* label */
	JER_PAUSE_CRUMPLE_GET_OVERLAY_TEXT,	/* result: const char* label */
	JER_PAUSE_CRUMPLE_TOGGLE_DPAD,
	JER_PAUSE_CRUMPLE_TOGGLE_BUDDHA,
	JER_PAUSE_CRUMPLE_TOGGLE_COL,
	JER_PAUSE_CRUMPLE_TOGGLE_OVERLAY,
	JER_PAUSE_CRUMPLE_REPAIR,

	JER_PAUSE_SANDBOX_GET_LABEL,		/* result: const char* label or NULL */
	JER_PAUSE_SANDBOX_OPEN,			/* handler returns JER_RESULT_STOP if opened */

	/* fired when the player presses START (single-player): a module that
	 * replaces the pause menu (e.g. the sandbox overlay) claims the press
	 * by returning JER_RESULT_STOP, and the engine pause never opens */
	JER_PAUSE_OPEN,

	/* d2pl (Driver 2 Parallel Lines) settings bridge: one GET_LABEL and one
	 * ADJUST action, multiplexed by the item id in JER_ARGS_PAUSE_MENU.value.
	 * GET_LABEL -> result: const char* label. ADJUST -> value carries the
	 * item id, result carries the direction (-1/0/+1). */
	JER_PAUSE_D2PL_GET_LABEL,
	JER_PAUSE_D2PL_ADJUST,

	/* The engine is about to ARM THE GAME OVER - fired from CheckForPause when the
	 * death fade (gDieWithFade) reaches its end, and from EnablePause when a mission
	 * asks for PAUSEMODE_GAMEOVER.
	 *
	 * A handler that returns JER_RESULT_STOP REFUSES it: the engine then leaves the
	 * game-over pause unarmed and drops the death fade instead of blackening the
	 * screen, and the module owns what happens next. This is the only way to refuse,
	 * and it has to be the ENGINE that honours it, because the fade and the engine's
	 * WantPause are statics a module cannot reach.
	 *
	 * mp uses it so that dying inside a session is a respawn rather than a game over
	 * (a black screen with a module-owned pause menu over it has nothing to press).
	 *
	 * Deliberately APPENDED: the actions above are compile-time values a module
	 * dispatches on, so inserting here would silently renumber them for any module
	 * built against an older header. */
	JER_PAUSE_GAMEOVER
};

/* d2pl settings item ids (JER_ARGS_PAUSE_MENU.value for the d2pl actions).
 * Shared between the pause-menu shell (pause.c) and the d2pl module. */
enum
{
	D2PL_ITEM_SENS_X = 0,	/* view-change sensitivity (horizontal) */
	D2PL_ITEM_SENS_Y,	/* view-change sensitivity (vertical) */
	D2PL_ITEM_JOYSTICK,	/* right-stick orbit/look control on/off */
	D2PL_ITEM_FOOT_DIST,	/* on-foot camera pull-in distance */
	D2PL_ITEM_FOOT_LAT,	/* on-foot shoulder offset */
	D2PL_ITEM_FOOT_HEIGHT,	/* on-foot camera height (below the body) */
	D2PL_ITEM_CAR_DIST,	/* in-car pull-in */
	D2PL_ITEM_CAR_LAT,	/* in-car lateral (% of the car's bbox width) */
	D2PL_ITEM_CAR_HEIGHT,	/* in-car camera height offset (taller cars) */
	D2PL_ITEM_SHOULDER,	/* camera shoulder side */
	D2PL_ITEM_INVERT_H,	/* invert horizontal look */
	D2PL_ITEM_INVERT_V,	/* invert vertical look */
	D2PL_ITEM_FOV,		/* base FOV override (55-90 degrees) */
	D2PL_ITEM_LASER,	/* laser sight color cycle (0 = off) */
	D2PL_ITEM_CAMERA,	/* camera mod on/off (diagnostics kill-switch) */
	D2PL_ITEM_COUNT
};

/* d2pl laser-sight colors (D2PL_ITEM_LASER values) */
enum
{
	D2PL_LASER_OFF = 0,
	D2PL_LASER_RED,
	D2PL_LASER_GREEN,
	D2PL_LASER_BLUE,
	D2PL_LASER_WHITE,
	D2PL_LASER_COUNT
};

typedef struct JER_ARGS_PAUSE_MENU
{
	int action;
	void* result;	/* out: const char* for the GET_*_TEXT actions */
	int value;	/* item id for the d2pl actions (and any future multiplexed ones) */
} JER_ARGS_PAUSE_MENU;

/* JER_EVENT_MAP — fullscreen map hooks. The engine fires it twice while the
 * in-game map (gShowMap) is up; modules return JER_RESULT_STOP on the INPUT
 * action to claim the pad (e.g. a teleport cursor), and draw their cursor on
 * the DRAWN action (after the map, so it lands on top).
 *   action JER_MAP_ACTION_INPUT: value = current pad bits (caller-dependent:
 *     Pads[0].direct in overmap.c, dirnew in pause.c — handlers should read
 *     Pads[0] directly instead of relying on it);
 *   action JER_MAP_ACTION_DRAWN: value = 0 (draw into the display buffer). */
#define JER_MAP_ACTION_INPUT 0
#define JER_MAP_ACTION_DRAWN 1

typedef struct JER_ARGS_MAP
{
	int action;	/* JER_MAP_ACTION_* */
	void* result;	/* unused */
	int value;	/* pad bits on INPUT */
} JER_ARGS_MAP;

/* JER_EVENT_CAMERA — fired at the end of InitCamera once camera_position is
 * set; modules adjust the position/angle in place (stock = no handler).
 * Set override = 1 when a module takes full control: the engine then rebuilds
 * the view matrices from the (possibly changed) camera_angle so nothing
 * downstream (BuildWorldMatrix) fights the module's values. */
typedef struct JER_ARGS_CAMERA
{
	void* player;		/* PLAYER* whose camera was just updated */
	void* cameraPosition;	/* VECTOR* (camera_position) — modules may move it */
	void* cameraAngle;	/* SVECTOR* (camera_angle) — modules may re-aim it */
	int cameraView;		/* the player's camera view */
	int override;		/* out: 1 = rebuild the view matrices from our values */

	/* chase-cam inputs the engine computed this frame — a module that sets
	 * override can use these to run its own full chase-cam math instead of
	 * poking at the stock result */
	void* basePos;		/* LONGVECTOR4* (x,y,z) — where the camera chases */
	int baseDir;		/* the chased object's facing (0..4095) */
	int carSpeed;		/* the chased car's hd.wheel_speed — raw fixed point,
				   FIXEDH() it to get world units (0 on foot) */
	int inCar;		/* 1 when chasing a car, 0 on foot */
} JER_ARGS_CAMERA;

/* JER_EVENT_CAMERA_LOOK — fired at the top of TurnHead() every frame the
 * chase/bumper camera is about to apply look input. A module may drive the
 * look by writing PLAYER.headTarget (smoothed by the engine via headPos) and
 * may set suppress to skip the stock L2/R2 look-left/right/back handling
 * (e.g. while aiming). stickX/stickY are the right-stick analog, signed.
 * gripOrbit = 1 takes over the camera orbit: the engine skips its own
 * "settle back behind the player" lerp on lp->cameraAngle so a module can
 * orbit the camera freely (GTA-style) and only ease it back once released. */
typedef struct JER_ARGS_CAMERA_LOOK
{
	void* player;		/* PLAYER* (write lp->headTarget / headTimer) */
	int paddCamera;		/* in: current camera pad bits (L2/R2/L3 look) */
	int stickX;		/* in: right-stick X analog, signed -128..127 */
	int stickY;		/* in: right-stick Y analog, signed -128..127 */
	int suppress;		/* out: nonzero = skip stock L2/R2 look handling */
	int gripOrbit;		/* out: 1 = module owns the camera orbit (skip the
				   engine's settle-back lerp this frame) */
} JER_ARGS_CAMERA_LOOK;

/* JER_EVENT_PED_INPUT — fired in the ped-input loop right before
 * ProcessTannerPad(), after the engine synthesized D-pad bits from the left
 * stick. A module may rewrite pad (in/out) to implement camera-relative
 * movement: combine stickX/stickY with cameraYaw to produce movement.
 * stickX is in/out too: its final value is fed to ProcessTannerPad as the
 * analog steer, so a module that owns the heading writes 0 to stop the stock
 * TURNLEFT/TURNRIGHT from being re-added behind it. */
typedef struct JER_ARGS_PED_INPUT
{
	void* player;		/* PLAYER* whose pad is being processed */
	int pad;		/* in/out: tannerPad bits (TANNER_PAD_*) */
	int stickX;		/* in/out: left-stick X analog, signed -128..127;
				   the host feeds the final value to ProcessTannerPad */
	int stickY;		/* in: left-stick Y analog, signed -128..127 */
	int cameraYaw;		/* in: current camera facing, 0..4095 (PSX angle) */
} JER_ARGS_PED_INPUT;

/* JER_EVENT_PED_MOVE — fired inside AnimatePed() for the player ped,
 * right before its position is advanced by pPed->speed. This is the ONE
 * point where a module write to pPed->speed survives: ProcessTannerPad
 * AND the runner state (PedUserRunner) re-arm speed = MAXRUNSPEED every
 * frame, and the position advance uses the final value. A module may
 * scale the run speed here (e.g. analog deflection magnitude, lerped for
 * stand-start momentum). */
typedef struct JER_ARGS_PED_MOVE
{
	void* ped;		/* LPPEDESTRIAN whose position is about to move */
	int padId;		/* the pad driving this ped (>= 0 = player) */
} JER_ARGS_PED_MOVE;

/* JER_EVENT_PED_POSE — fired in DrawTanner() between SetupTannerSkeleton
 * and newRotateBones for the player ped (TANNER_MODEL + padId >= 0).
 * Modules mutate the per-bone ROTATION here: each Skel[i].pvRotation
 * points into the raw motion frame bytes, and newRotateBones reads them
 * immediately after the hook — a write made here is the last word on that
 * frame's bone rotation (PED_SKELETON phase-0 remains the POSITION
 * channel). Use the jer_anim helpers (jer_anim.h) to resolve bones. */
/* PED_POSE fires on BOTH skeleton draw paths (DrawTanner and DrawCharacter),
 * main pass only, for the player's ped (padId >= 0: TANNER_MODEL or mp's
 * OTHER_MODEL character) or a jer_npc_owned ped - never for ambient peds and
 * not gated on a model id. Under mp the DRAWN ped can be a different pointer
 * from the PED_MOVE ped: identify the pose target from this hook. */
typedef struct JER_ARGS_PED_POSE
{
	void* ped;		/* LPPEDESTRIAN being drawn (the DRAWN ped) */
	void* skel;		/* BONE* Skel[] (index with JER_LIMB_*) */
	int dir;		/* the DRAWN ped's dir.vy (0..4095); may differ from
				   the PED_MOVE/movement ped under mp/pedhacks */
	int isTanner;	/* 1: TANNER_MODEL skeleton; 0: another model (mp's
				   OTHER_MODEL character) - use a reduced, yaw-only pose */
} JER_ARGS_PED_POSE;

/* JER_EVENT_FRONTEND — fired in the frontend's take-a-ride CITY CONFIRM: both
 * city screens can reach one, so it fires on the Take-a-Ride city list (screen
 * 1, from the generic button path, after SetVariable has written the picked
 * city into GameLevel) and on the mission/cutscene city screen
 * (CutSceneCitySelectScreen). A module may set defer = 1 to take over the
 * start -- its own menu runs over the frozen frontend, and the engine then
 * leaves the stock screen switch to it; otherwise it may rewrite
 * gameLevel/gameType/numPlayers and the stock flow continues. */
typedef struct JER_ARGS_FRONTEND
{
	int gameLevel;		/* in/out: the pending level */
	int gameType;		/* in/out: the pending gametype */
	int numPlayers;		/* in/out */
	int defer;		/* out: 1 = the module handles the start itself */
} JER_ARGS_FRONTEND;

/* JER_EVENT_PED_SKELETON — fired while the player ped is being drawn
 * (newShowTanner), after the skeleton was posed from motion data. A module
 * may override bone rotations in skel (BONE*) to force poses (e.g. an arm
 * holding a weapon) and may read jointPos (SVECTOR* vJPos[NUM_BONES]) for
 * the world offsets of joints such as RHAND (add playerPos for world pos).
 * phase 0 = before the joint positions are accumulated (pose overrides land
 * here, in skel[i].vCurrPos); phase 1 = after accumulation (hand positions
 * are valid, draw the weapon mesh). shadow = 1 while drawing the ped's
 * shadow (modules usually skip extra meshes then). All pointers are the
 * engine's own structures cast to void*. */
typedef struct JER_ARGS_PED_SKELETON
{
	void* ped;		/* LPPEDESTRIAN being drawn */
	void* skel;		/* BONE* Skel[NUM_BONES] — writeable rotations/positions */
	void* jointPos;		/* SVECTOR* vJPos[NUM_BONES] — absolute joint offsets */
	void* playerPos;	/* VECTOR* model origin in world space */
	void* cameraPos;	/* VECTOR* camera_position */
	int phase;		/* 0 = pre-accumulation (pose), 1 = post (draw) */
	int shadow;		/* 1 while the ped's shadow is being drawn */
} JER_ARGS_PED_SKELETON;

/* JER_EVENT_PED_DRAW — fired in newShowTanner just before a ped's bones are
 * rendered. A module may force a flat body colour, exactly like the car
 * JER_EVENT_CAR_DRAW_COLOR hook: flatBlack = 1 renders the whole ped solid
 * black (a burning / bailed-out body), or set any of tintR/G/B to >= 0 for a
 * flat full-brightness tint (unset channels default to 255). Colours are 0..255
 * per channel; the engine packs them B<<16 | G<<8 | R. With no handler (or all
 * fields 0/-1) the ped renders stock.
 *
 * The same handler may also select a per-instance PALETTE (jer_ped_palette.h),
 * which is a real CLUT swap on the ped's outfit rather than a flat colour: the
 * engine swaps the recoloured rows in for this one ped's draw, so a module can
 * put individual characters in team colours.
 *
 * CAVEAT on the flat/tint fields: the engine applies them by holding
 * plotContext.planeColours at one value, which only feeds the shaded colour
 * table. The skeleton body is plotted with PLOT_NO_SHADE and takes its colour
 * from combointensity instead (draw.c: "if (ptype == 21 || (pc->flags &
 * PLOT_NO_SHADE)) pc->colour = combo...", around draw.c:1097), so flatBlack /
 * tintR/G/B are currently inert on the body - `combointensity` is the lever that
 * works there, which is what the head does for night (DoCivHead,
 * motion_c.c:2240). Left as-is deliberately: changing the contract is a
 * behaviour change, and the palette path above is the one used by cainescrossfire.
 */
typedef struct JER_ARGS_PED_DRAW
{
	void* ped;		/* LPPEDESTRIAN being drawn */
	int flatBlack;		/* out: 1 = draw the ped flat black */
	int tintR, tintG, tintB;	/* out: flat tint, -1 = unset (stock) */
} JER_ARGS_PED_DRAW;

/* JER_EVENT_CAR_PAD — fired inside ProcessCarPad right before the stock
 * face-button assignment (handbrake/wheelspin/thrust). A module may take
 * over the car's pedal semantics: set handled = 1 and write cp->thrust,
 * cp->handbrake and cp->wheelspin directly — the stock binds are then
 * SKIPPED for that car this frame, so a physical button never double-fires
 * its original action. pad may also be rewritten in/out for pure input
 * transforms. Engine steering (wheel_angle) is not affected by handled.
 * live = 1 only while this is genuine live player input (not AI/lead/
 * cutscene/replay pad, and not the clamped locked-car state). */
typedef struct JER_ARGS_CAR_PAD
{
	void* car;		/* CAR_DATA* being controlled */
	int pad;		/* in/out: CAR_PAD_* action bits for this car */
	int padSteer;		/* in/out: analog steering input (-128..127) */
	int useAnalogue;	/* in/out: 1 = analog steering (analogue stick) */
	int live;		/* in: 1 = live player pad (override allowed) */
	int handled;		/* out: set 1 to skip the stock pedal assignment */
} JER_ARGS_CAR_PAD;

/* JER_EVENT_CAR_GEARBOX — fired inside GetEngineRevs (gamesnd.c) once per
 * active car per frame, right before the gear is selected from wheel speed.
 * Fields default to the stock gear-table row for this car (units match the
 * stock table: ws = wheel_speed>>11). A module may rewrite the four gears to
 * retune the rev model (e.g. shorter gears, and a tall top gear whose ratio
 * levels the pitch at the car's top speed instead of revving away) and/or set
 * revCeiling to clamp the returned revs. wheelSpeed/thrust/type are inputs. */
typedef struct JER_ARGS_CAR_GEARBOX
{
	void* car;		/* CAR_DATA* */
	int type;		/* in: stock gear-table row (0/1) in use */
	int wheelSpeed;		/* in: scaled wheel speed ws (wheel_speed>>11) */
	int thrust;		/* in: accel state (cp->thrust) */
	int lowIdleWs[4];	/* in/out per gear: downshift point while coasting */
	int lowWs[4];		/* in/out per gear: downshift point while accelerating */
	int hiWs[4];		/* in/out per gear: upshift point */
	int ratioAc[4];		/* in/out: revs per ws while accelerating */
	int ratioIdle[4];	/* in/out: revs per ws while coasting */
	int revCeiling;		/* in/out: clamp returned revs when > 0 */
} JER_ARGS_CAR_GEARBOX;

/* JER_EVENT_CAR_ENGINE_SOUND — fired in SoundTasks (gamesnd.c) once per
 * player's car, right before the rev and idle engine channels are placed.
 * pitch values are the SPU pitches about to be used (4096 = normal speed);
 * volume is in PSX volume units (negative; -10000 = silent). A module may
 * scale/offset them for engine-audio tuning. */
typedef struct JER_ARGS_CAR_ENGINE_SOUND
{
	void* car;		/* CAR_DATA* of the player's car */
	int playerId;		/* in: player index (0/1) driving this car */
	int revPitch;		/* in/out: rev channel pitch */
	int revVolume;		/* in/out: rev channel volume */
	int idlePitch;		/* in/out: idle channel pitch */
	int idleVolume;		/* in/out: idle channel volume */
} JER_ARGS_CAR_ENGINE_SOUND;

/* JER_EVENT_CAR_REVS — fired at the top of ControlCarRevs (gamesnd.c) once
 * per active car per frame. A module may change how fast the engine pitch
 * slews toward its target revs: revRise is the maximum the pitch can climb
 * per frame, revDrop the maximum it can fall (stock file constants:
 * maxrevrise = 1600, maxrevdrop = 1440). No handler = exactly stock. */
typedef struct JER_ARGS_CAR_REVS
{
	void* car;		/* CAR_DATA* whose revs are being slewed */
	int revRise;		/* in/out: max revs gained per frame */
	int revDrop;		/* in/out: max revs lost per frame */
} JER_ARGS_CAR_REVS;

/* JER_EVENT_CAR_ENGINE — fired at the end of ProcessCarPad, after the engine
 * force (thrust) and steering (wheel_angle) are computed. A module scales
 * them in place to overclock acceleration / widen steering. handbrake/
 * wheelspin are read-only input state. */
typedef struct JER_ARGS_CAR_ENGINE
{
	void* car;		/* CAR_DATA* */
	int thrust;		/* in/out: engine force (fixed point) */
	int wheelAngle;		/* in/out: steering angle (fixed point) */
	int handbrake;		/* in: 1 while the handbrake is held */
	int wheelspin;		/* in: 1 while burnout/wheelspin is active */
	int speed;		/* in: cp->hd.speed */
	int wheelSpeed;		/* in: cp->hd.wheel_speed */
} JER_ARGS_CAR_ENGINE;

/* JER_EVENT_CAR_FRICTION — fired at the end of GetFrictionScalesDriver1.
 * A module scales the front/rear friction scales in place (e.g. drop rear
 * grip to induce oversteer/drift). */
typedef struct JER_ARGS_CAR_FRICTION
{
	void* car;		/* CAR_DATA* */
	int frontFS;		/* in/out: front friction scale */
	int rearFS;		/* in/out: rear friction scale */
} JER_ARGS_CAR_FRICTION;

/* JER_EVENT_CAR_STEP — fired at the top of StepOneCar once per car per
 * physics frame. Observation only; a module reads state for drift detection
 * and G-force capture. */
typedef struct JER_ARGS_CAR_STEP
{
	void* car;		/* CAR_DATA* */
	int speed;		/* in: cp->hd.speed */
	int velX;		/* in: linear velocity X (fixed point) */
	int velZ;		/* in: linear velocity Z (fixed point) */
	int avelY;		/* in: angular velocity Y (fixed point) */
} JER_ARGS_CAR_STEP;

/* JER_EVENT_CAR_TORQUE — fired after ConvertTorqueToAngularAcceleration.
 * A module adds yaw torque (angular acceleration about Y) for drift kicks. */
typedef struct JER_ARGS_CAR_TORQUE
{
	void* car;		/* CAR_DATA* */
	int yawTorque;		/* in/out: added to cp->hd.aacc[1] */
	int extraDamping;	/* in: 1 = ConvertTorque applied the lift -avel/8 */
} JER_ARGS_CAR_TORQUE;

/* JER_EVENT_CAR_DRAW — fired in DrawCar before the body matrix is built.
 * A module rotates the render-only matrix (pitch/roll/yaw) without touching
 * physics or collision. */
typedef struct JER_ARGS_CAR_DRAW
{
	void* car;		/* CAR_DATA* */
	void* matrix;		/* MATRIX* — render matrix to rotate in place */
	int view;		/* in: camera view */
	int rigidWheels;	/* out: set 1 to give the wheels this same matrix. The
				 * default (0) keeps them on the un-rotated one, which is
				 * right for a body lean and wrong for anything that is
				 * supposed to move the whole car - a knock. */
} JER_ARGS_CAR_DRAW;

/* JER_EVENT_CAR_DRAW_COLOR — fired in DrawCarObject before the body model is
 * plotted. A module may render the body flat:
 *   flatBlack = 1 -> flat solid black (a totaled / burned-out wreck);
 *   tintR/G/B >= 0 -> a flat body colour at full brightness, e.g. an icy cyan
 *                     for a frozen car (overrides the model's shading).
 * Tint is ignored when flatBlack is set. */
typedef struct JER_ARGS_CAR_DRAW_COLOR
{
	void* car;		/* CAR_DATA* */
	int flatBlack;		/* out: 1 = draw the body flat black */
	int tintR;		/* out: -1 = unset; else a flat body colour 0..255 */
	int tintG;
	int tintB;
} JER_ARGS_CAR_DRAW_COLOR;

/* JER_EVENT_CAR_DAMAGE_FX — fired in DrawCar, once per drawn car per frame, at
 * the point where the engine decides the damage smoke and the engine fire. The
 * stock rule is per-zone damage (ap.damage above 2000 white / 3000 black) and
 * it only lights the fire on a car that is totaled AND nearly stopped, which
 * cannot express "smoke from half health, fire from a quarter".
 *
 * The engine fires this with the values the stock rule would have used, so a
 * module may:
 *   - rewrite them (type and sizes), and set handled = 1 to have them used; or
 *   - leave handled = 0, in which case the stock values stand and the car is
 *     emitted exactly as it would have been without any module.
 *
 * The engine still applies its own speed gates (smoke only under ~98 speed
 * units, the fire only under ~7 and never in reverse) even when handled = 1:
 * those limits are the smoke pool's budget (MAX_SMOKE particles), not part of
 * the ladder. A module that wants fire on a wreck that is still sliding cannot
 * get it through this hook alone - the gate would drop it. */
typedef struct JER_ARGS_CAR_DAMAGE_FX
{
	void* car;		/* in: CAR_DATA* being drawn */
	int health;		/* in: 0..100, the car's health against its own cap
				   (its MaxPlayerDamage), i.e. 100 - damage/cap. The
				   per-pad cap logic of cars.c is already applied, so
				   the value is directly comparable to a % threshold. */
	int smokeType;		/* in/out: SMOKE_* type to emit, 0 = none. In = what
				   the stock rule would emit this frame. */
	int smokeStart;		/* in/out: smoke start width (stock 100) */
	int smokeEnd;		/* in/out: smoke final width (stock 400 white /
				   500 black) */
	int flame;		/* in/out: 1 = the engine fire emits this frame.
				   In = the stock decision (totaled and slow). */
	int flameStart;		/* in/out: fire start width (stock 50) */
	int flameEnd;		/* in/out: fire final width (stock 100) - raise
				   both for a bigger fire, e.g. a wreck */
	int handled;		/* out: 1 = use the values above instead of the
				   stock decision for this car this frame */
} JER_ARGS_CAR_DAMAGE_FX;

/* JER_EVENT_LEVEL_LAUNCH — fired at the end of State_GameStart after the
 * pending level/gametype/player count/mission number are finalised but
 * before the level is loaded. All fields are in/out: a module rewrites them
 * to redirect the launch (e.g. bump a take-a-ride mission number into the
 * multiplayer-map range so gMultiplayerLevels ends up set). */
typedef struct JER_ARGS_LEVEL_LAUNCH
{
	int gameLevel;		/* in/out: pending level (GameLevel) */
	int gameType;		/* in/out: pending gametype (GAMETYPE) */
	int numPlayers;		/* in/out: player count */
	int missionNumber;	/* in/out: computed mission (gCurrentMissionNumber) */
	int timeOfDay;		/* in/out: TIME_* override, -1 = mission default */
	int weather;		/* in/out: WEATHER_* override, -1 = mission default */
} JER_ARGS_LEVEL_LAUNCH;

/* JER_EVENT_GET_DAMAGE_SCALE — query: scale (0..4096; 4096 = stock) applied to
 * the damage a car takes from hitting solid scenery (buildings/walls), fired in
 * DamageCar (bcollide.c) just before ApplyDamage. A module returning a lower
 * value softens scenery hits. No handler = stock (4096).
 *
 * `impact` is the raw strike velocity — the same term JER_EVENT_CAR_VS_CAR
 * reports as strikeVel (clamped to 2048000) — so a module can ignore light
 * scrapes altogether (e.g. zero the result below a threshold). The engine
 * already skips the hit entirely below strikeVel 20480. */
typedef struct JER_ARGS_DAMAGE_SCALE
{
	void* car;	/* CAR_DATA* */
	int impact;	/* in: raw strike velocity (bcollide strikeVel, <= 2048000) */
	int result;	/* in/out: damage scale, 4096 = stock */
} JER_ARGS_DAMAGE_SCALE;

/* JER_EVENT_CAR_AVAILABILITY — query fired while the frontend builds a level's
 * car list (CarSelectScreen). Set result = 1 to offer the normally-locked extra
 * vehicles (fire truck / buses / truck) for `level`, bypassing the stock
 * gFurthestMission == 40 && NumPlayers == 1 gate. Leave 0 for stock behaviour.
 * The engine still refuses a vehicle whose model data is missing (that check
 * exists to avoid a load crash), so this cannot make a data-less model appear.
 *
 * Set own_list = 1 to say the module has written CarAvailability for every city
 * and slot itself, and the engine must not re-gate it. The stock gates are
 * computed AFTER this hook returns, so a table written here is overwritten
 * without the flag - and the stock code has no notion of another city's row at
 * all (every one of its own reads is CarAvailability[GameLevel][...]). A module
 * that sets it is responsible for clearing every slot it does not mean to offer,
 * because the engine will not do that for it. */
typedef struct JER_ARGS_CAR_AVAILABILITY
{
	int level;	/* in: GameLevel whose car list is being built */
	int result;	/* in/out: 1 = unlock the extra vehicles, 0 = stock */
	int own_list;	/* in: 1 = the module wrote the whole table; do not re-gate */
} JER_ARGS_CAR_AVAILABILITY;


/* JER_EVENT_CAR_DATA_SOURCE — query fired once per level at the end of
 * SetupResidentModels, BEFORE the model files are read for those slots
 * (ProcessCarModelLump runs after it). Set sourceLevel to a city index
 * (0 = chicago, 1 = havana, 2 = vegas, 3 = rio) so this level loads THAT city's
 * car data, i.e. cross-city vehicles; leave -1 for stock (the level's own city).
 * models[] is the live residentCarModels array: writing a model number into a
 * slot puts that vehicle in the level for real. Ambient traffic draws its model
 * from slots 0..4 (see modelRandomList in civ_ai.c), so a foreign car put there
 * shows up in traffic; slots 5.. up to count-2 are extra capacity that stock
 * levels leave as -1 ("no model"). */
/* JER_EVENT_GAME_START args: a level is starting.
 *
 * seed - the run seed from the debug/test -seed flag, or 0 when none was given.
 *        A module that wants a reproducible run derives its own randomness from
 *        this instead of the clock or ASLR, so two runs with the same seed can be
 *        compared field by field. With 0, keep doing whatever you do today - the
 *        engine deliberately does not choose a seed for you.
 *
 * This used to fire with no args at all. Passing a struct instead of NULL is
 * compatible with handlers that ignore args, which is why it is done here rather
 * than as a new event. */
typedef struct JER_ARGS_GAME_START
{
	int seed;
} JER_ARGS_GAME_START;

typedef struct JER_ARGS_CAR_DATA_SOURCE
{
	int level;		/* in: GameLevel being set up */
	int sourceLevel;	/* in/out: city whose LEVELS folder to read; -1 = own */
	int* models;		/* in/out: residentCarModels[count] */
	int count;		/* in: length of models[] */
	int* modelSource;	/* in/out: per-slot city whose LEVEL file supplies that
				 * slot's model, -1 = the level's own (count entries) */
} JER_ARGS_CAR_DATA_SOURCE;


/* JER_EVENT_CAR_VS_CAR — fired in DamageCar3D (bcollide.c) when two cars
 * collide, right before ApplyDamage. `value` is the stock damage this car would
 * take; `playerValue` is what a player-controlled car would take for the SAME
 * impact (the non-player stock branch applies a harsher multiplier, which is
 * what traffic/civ cars get). A module may set `value` — e.g. give an owned
 * opponent the player model, or scale all car-to-car damage. No handler =
 * stock. */
typedef struct JER_ARGS_CAR_VS_CAR
{
	void* car;		/* CAR_DATA* taking the damage */
	void* other;		/* CAR_DATA* it collided with */
	int strikeVel;		/* impact velocity term (post-scale) */
	int region;		/* 0..5 damage region */
	int value;		/* in/out: damage to apply */
	int playerValue;	/* in: damage a player car would take */
} JER_ARGS_CAR_VS_CAR;

/* JER_EVENT_DRAW_MAP — fired from overmap.c while the overhead map (and the
 * fullscreen map) is being drawn, right after the player's own blip. Plot extra
 * markers with DrawTargetBlip(pos, r, g, b, flags) using the same `flags` value
 * so they land in the right place; `fullscreen` distinguishes the two. */
typedef struct JER_ARGS_DRAW_MAP
{
	int flags;		/* flags the player blip was drawn with */
	int fullscreen;		/* 1 = fullscreen map, 0 = overhead map */
	int suppressStockBlip;	/* in/out: 1 = the module draws every player
				 * itself, so skip the engine's own blip. Fired BEFORE that
				 * loop, because with NumPlayers held at 1 in a multiplayer
				 * session it draws only the LOCAL player -- leaving a module
				 * unable to do anything but add to it, and every player with
				 * an arrow stuck on themselves. */
} JER_ARGS_DRAW_MAP;

/* JER_EVENT_EXPLOSION_SPAWN — an explosion slot was just armed in
 * AddExplosion (job_fx.c). The engine seeds the stock values first; a module
 * may override ANY of them and/or rewrite `type`. A custom `type` id
 * (>= 1000) is free for modules to define; the engine has no size defaults for
 * an unknown type, so a module MUST fill in speed/hscale/rscale for one.
 *   fxId        : module profile id (out; the engine does not interpret it)
 *   type        : in/out ExplosionType — rewrite to a stock bang
 *                 (BIG_BANG / LITTLE_BANG / HEY_MOMMA) to keep the stock
 *                 sound + collision branches
 *   speed       : time units added per frame (bigger = shorter life)
 *   hscale      : vertical mesh scale (1024 small / 4096 big / 16384 huge)
 *   rscale      : radial mesh scale
 *   tintR/G/B   : -1 = stock colour, else a 0..255 per-channel tint
 *   yawRate     : extra spin, PSX angle units per frame (0 = none)
 *   collide     : 1 = stock car push/damage, 0 = visual only
 *   colScale    : fixed point collision-box scale (4096 = stock) */
typedef struct JER_ARGS_EXPLOSION_SPAWN
{
	void* pos;	/* VECTOR* (world) — read only */
	int type;	/* in/out: ExplosionType */
	int fxId;	/* out: module profile id */
	int speed;	/* in/out */
	int hscale;	/* in/out */
	int rscale;	/* in/out */
	int tintR;	/* in/out: -1 = stock colour */
	int tintG;
	int tintB;
	int yawRate;	/* in/out */
	int collide;	/* in/out */
	int colScale;	/* in/out */
} JER_ARGS_EXPLOSION_SPAWN;

/* JER_EVENT_EXPLOSION_DRAW — fired once per explosion per frame from
 * DrawAllExplosions (job_fx.c), with the live camera matrices set. A module
 * may tint/spin the stock hemisphere, or set `override` to 1 and draw its own
 * effect (the engine then skips its stock mesh for this explosion). */
typedef struct JER_ARGS_EXPLOSION_DRAW
{
	int time;	/* 0..0xfff life (in) */
	void* pos;	/* VECTOR* (world) — read only */
	int hscale;	/* in/out */
	int rscale;	/* in/out */
	int tintR;	/* in/out: -1 = stock colour */
	int tintG;
	int tintB;
	int yaw;	/* in/out: extra spin applied this draw (PSX units) */
	int fxId;	/* in: module profile id */
	int override;	/* out: 1 = module drew its own, skip the stock mesh */
} JER_ARGS_EXPLOSION_DRAW;

/* JER_EVENT_EXPLOSION_COLLIDE — query fired in ExplosionCollisionCheck
 * (bomberman.c) for every (car, explosion) pair. `result` defaults to 1 (the
 * stock push/damage); colScale scales the collision box (fixed point,
 * 4096 = stock). Set result = 0 for a visual-only explosion, or a smaller
 * colScale for a tighter blast. */
typedef struct JER_ARGS_EXPLOSION_COLLIDE
{
	void* car;	/* CAR_DATA* being tested */
	void* explosion;	/* EXOBJECT* */
	int result;	/* in/out: 1 = apply the stock push/damage */
	int colScale;	/* in/out: collision-box scale, 4096 = stock */
} JER_ARGS_EXPLOSION_COLLIDE;

/* ------------------------------------------------------------------ */
/* Multiplayer (mp module)                                             */
/* ------------------------------------------------------------------ */

/* JER_EVENT_MP_FRONTEND — the frontend is about to enter a multiplayer menu
 * point (the main-menu "Multiplayer" entry, or the multiplayer gamemode
 * screen). `action` is JER_MP_FE_*. Setting `claimed = 1` makes the module
 * own the flow: the engine does not schedule the stock navigation, so the
 * module can run its own menu over the frozen frontend. No handler = stock. */
enum
{
	JER_MP_FE_ENTER_MENU = 0,	/* the main-menu Multiplayer entry activated */
	JER_MP_FE_GAMEMODE = 1,		/* the multiplayer gamemode screen confirmed */
	JER_MP_FE_START = 2		/* the frontend's START GAME was pressed (BTN_START_GAME) */
};

typedef struct JER_ARGS_MP_FRONTEND
{
	int action;	/* in: JER_MP_FE_* */
	int query;	/* in: 1 = engine probing (screen setup), just report
			   claimed so the entry is enabled; 0 = the button was pressed */
	int claimed;	/* out: 1 = the module handles the navigation */
	int passthrough;	/* out: with claimed, run the STOCK navigation instead
				   (e.g. the stock split-screen flow) */
} JER_ARGS_MP_FRONTEND;

/* JER_EVENT_FRONTEND_DRAW -- fired in State_FrontEnd once the current screen has
 * been drawn (FEmain.c, right after DrawScreen), every frontend frame.
 *
 * This is the module's one chance to put text ON a menu row. JER_EVENT_FRAME is
 * fired earlier in the same function, BEFORE DrawScreen, so anything drawn there
 * is covered by the menu box that follows -- which is why the status console
 * (bottom-left, clear of the menu) could use FRAME and a table on the rows could
 * not. See jer_text.h for measuring and placing text, and
 * jer_frontend_row_rect() (jer_frontend.h) for the row a menu will highlight. */
typedef struct JER_ARGS_FRONTEND_DRAW
{
	int menu;	/* in: the menu on screen, as jer_frontend_current_menu()
			   reports it (-1 = not a module menu) */
} JER_ARGS_FRONTEND_DRAW;

/* JER_EVENT_NET_INPUT — per player car per frame, before the pad drives it.
 * A module may write `pad` (engine-native mapped bits, MPAD_*) and set
 * `handled = 1` to substitute a remote player's input for this car. No
 * handler = the stock pad source. */
typedef struct JER_ARGS_NET_INPUT
{
	void* car;	/* CAR_DATA* */
	int padId;	/* the engine pad id bound to this car */
	int pad;	/* in/out: mapped pad bits */
	int handled;	/* out: 1 = use `pad` instead of the stock source */
} JER_ARGS_NET_INPUT;

/* JER_EVENT_NET_CAR_STATE — per player car per frame, the capture/apply
 * channel for the host state-resync fallback. With apply = 0 the module
 * READS the car's transform (capture); with apply = 1 the module WRITES it
 * from these fields (a client snapping to the host's authoritative state). */
typedef struct JER_ARGS_NET_CAR_STATE
{
	void* car;	/* CAR_DATA* */
	int padId;
	unsigned int frame;
	int x, y, z;	/* in/out: world units */
	int heading;	/* in/out: 0..4095 */
	int apply;	/* in: 1 = write the transform from these fields */
	int handled;	/* out (capture): 1 = a player car was captured */
} JER_ARGS_NET_CAR_STATE;

/* JER_EVENT_NET_PLAYERS — query: fill `padIds[]` with the pad ids of the
 * local player-controlled cars (the slots a module maps to network peers).
 * `count` reports how many were written. */
typedef struct JER_ARGS_NET_PLAYERS
{
	int* padIds;	/* out: up to `max` pad ids */
	int max;	/* in: capacity of padIds[] */
	int count;	/* out: number written */
} JER_ARGS_NET_PLAYERS;

/* JER_EVENT_NET_RECV — the addon net bridge (jer_net.h) delivered an inbound
 * channel payload. A module handles the channels it registered. `peer` is the
 * sending player id (0 = host). */
typedef struct JER_ARGS_NET_RECV
{
	const char* channel;	/* in: registered channel name */
	int peer;		/* in: sending player id (0 = host) */
	const void* data;	/* in: payload bytes */
	int len;		/* in: payload length */
} JER_ARGS_NET_RECV;

/* JER_EVENT_CAR_PEER_DRAW — a remote player's car is being drawn with the data
 * its owner sent. mp carries a resident SLOT, not a city, so only a module can
 * tell whether this machine actually holds that player's vehicle: set
 * `handled` = 1 and `paletteOut` to the palette the car ACTUALLY drawn here
 * supports, and that is the one the renderer uses. Without an answer the owner's
 * palette is taken as-is, which paints the wrong colours onto a car that is not
 * the owner's (see carhacks' MP_ADAPTER.md). */
/* JER_EVENT_GAME_QUIT - the game is about to ACT on a pause-menu quit code.
 * `code` is the engine's own MENU_QUIT_* value (Game/C/pause.h): restart, quit to
 * the frontend, film director, quick replay, next mission. A module that wants
 * something else to happen for one of them returns JER_RESULT_STOP, and then the
 * engine runs NONE of its endings -- the module owns what happens next, including
 * unpausing, because the pause menu itself has already been closed by the time
 * this fires. (Multiplayer uses it to turn Restart into a soft reset: respawn the
 * player at the world start, repair the car, clear the felony, and keep the
 * session, instead of tearing the level down under everyone else.) */
typedef struct JER_ARGS_GAME_QUIT
{
	int code;	/* in: the engine's MENU_QUIT_* code */
} JER_ARGS_GAME_QUIT;

typedef struct JER_ARGS_CAR_PEER_DRAW
{
	int player;		/* in: the owning player id (0 = host) */
	void* car;		/* in: CAR_DATA* this machine draws for them */
	int model;		/* in: the resident model (slot) drawn here */
	int sourceCity;		/* in: that slot's city, -1 = the level's own */
	int paletteIn;		/* in: the palette the owner reports */
	int paletteOut;		/* out: the palette to use instead (handled = 1) */
	int handled;		/* out: 1 = use paletteOut */
} JER_ARGS_CAR_PEER_DRAW;

/* JER_EVENT_CMDLINE — fired once, right after the engine has parsed its own
 * command line, so a module can pick up its OWN shortcuts (e.g. mp's
 * -host / -join) without the engine knowing about them. `argv` is owned by
 * the engine; read only. */
typedef struct JER_ARGS_CMDLINE
{
	int    argc;
	char** argv;
} JER_ARGS_CMDLINE;

/* JER_EVENT_FRONTEND_IDLE -- fired from the frontend's idle timer, the one that
 * boots the attract demo after ~30 s of no input. A multiplayer host sitting in a
 * lobby waiting for players is idle by definition, so the demo launched a level
 * nobody asked for; that load blocks the main thread for its whole duration and
 * every player who was joining times out and drops.
 *
 * Set suppress = 1 to push the timer back. */
typedef struct JER_ARGS_FRONTEND_IDLE
{
	int suppress;	/* in/out: 1 = do not start the attract demo */
} JER_ARGS_FRONTEND_IDLE;

/* JER_EVENT_NET_SPAWN — fired in InitGameVariables (main.c) just after the
 * stock player start positions are set up and before the cars are created.
 * A network module adds the REMOTE players here: for each extra slot fill
 * PlayerStartInfo[slot] (and ReplayStreams[slot].SourceType), set the car
 * position/model, and report the count via `added`. Slots >= numPlayers get a
 * negative pad id in the spawn loop, so they are driven by network input, not
 * a local pad. */
typedef struct JER_ARGS_NET_SPAWN
{
	int numPlayers;		/* in: local player slots (numPlayersToCreate) */
	int maxPlayers;		/* in: PlayerStartInfo[] capacity */
	int padIdBase;		/* in: first negative pad id for added slots */
	int added;		/* out: extra player cars the module created */
} JER_ARGS_NET_SPAWN;

/* JER_EVENT_FRONTEND_MAIN_MENU — fired once for EVERY row of the frontend's
 * MAIN menu while it is being built (FEmain.c MainScreen), so a module can
 * reshape the title screen: rename a row, point it at one of the module's own
 * menus (jer_frontend.h), disable it, or hide it entirely (the "omit an element
 * so you can put something else in its place" case). The engine applies the
 * outputs after all handlers have run; `index` is the row (0 = the first). */
typedef struct JER_ARGS_FRONTEND_ENTRY
{
	int  index;		/* in: which main-menu row (0-based) */
	char label[32];		/* in/out: the row's text (in = the stock label) */
	int  hidden;		/* out: 1 = do not draw this row */
	int  disabled;		/* out: 1 = draw it but make it unselectable */
	int  openMenu;		/* out: >= 0 = open this registered module menu */
} JER_ARGS_FRONTEND_ENTRY;

/* JER_EVENT_GET_UPSIDE_DOWN_FRAMES — query fired in HandleGameOver
 * (mission.c) every frame a player car is upside down
 * (hd.where.m[1][1] < 100). `frames` is the number of consecutive upside-down
 * frames the engine allows before it forces the car to its damage cap; stock is
 * 180. A module may extend (or shorten) it, e.g. FULL TWIST sets 720 (4x) while
 * enabled. With no handler, or a handler that leaves it alone, the stock rule
 * is unchanged. The counter itself is PLAYER.upsideDown; the engine clamps
 * `frames` to 1..65535 because that field is a u_short. */
typedef struct JER_ARGS_UPSIDE_DOWN
{
	void* car;		/* in: CAR_DATA* for the upside-down player car */
	int playerId;	/* in: player slot that owns it */
	int frames;		/* in/out: allowed consecutive upside-down frames, 180 = stock */
} JER_ARGS_UPSIDE_DOWN;

/* JER_EVENT_GET_DEATH_HELD — query fired in HandleGameOver (mission.c) once a
 * frame for each player in a car, BEFORE the wreck test (totalDamage at the
 * cap) and the upside-down count.
 *
 * Why it exists: a module that refuses the game over (JER_PAUSE_GAMEOVER) may
 * want to leave the car WRECKED for a while -- a respawn delay with the camera
 * on the wreck, a round that is over, a player who is out until the next
 * round. The engine's death test only looks at the car, so the next frame it
 * sees the damage still at the cap, sets PLAYER.dying again, shows "You
 * wrecked your vehicle" again and asks for the game over again, every ~3 s,
 * for as long as the wreck stays. `held` = 1 says "this death is answered,
 * do not count it again": the test is skipped and the player's dying and
 * upside-down counters stay at 0. No handler, or held left 0 = stock. */
typedef struct JER_ARGS_DEATH_HELD
{
	void* car;		/* in: CAR_DATA* the player is in */
	int playerId;	/* in: player slot */
	int held;		/* out: 1 = skip the death test this frame */
} JER_ARGS_DEATH_HELD;

/* JER_EVENT_GET_SNOW_TINT — query fired once a frame from the main loop
 * (main.c, next to the ambient-light line) while the scenery-snow flag is on.
 * Everything is in/out and pre-filled with the stock values, so no handler (or
 * one that leaves it alone) is the unchanged cold-blue snow look.
 *
 * clutR/G/B: added to each channel of the snow-cover recolour of the world
 * palette (texture.c, SnowifyClutPixel), in 5-bit palette steps (0..31 per
 * channel), after the stock formula, for every class of surface except lit
 * windows and signs. Stock 0; the engine clamps the sum to 0..31 and the bias
 * to -16..16. Changing it re-uploads the recoloured palettes on the next frame.
 *
 * lightR/G/B: the ambient light for the frame, 0..255 per channel. Pre-filled
 * with the stock snow light (red lowered and blue raised on `ambient`, capped at
 * 160 / 175; green = red). The engine clamps each to 0..255. */
typedef struct JER_ARGS_SNOW_TINT
{
	int ambient;	/* in: NightAmbient this frame */
	int clutR;		/* in/out: red bias, stock 0 */
	int clutG;		/* in/out: green bias, stock 0 */
	int clutB;		/* in/out: blue bias, stock 0 */
	int lightR;		/* in/out: ambient red */
	int lightG;		/* in/out: ambient green */
	int lightB;		/* in/out: ambient blue */
} JER_ARGS_SNOW_TINT;

/* JER_EVENT_TYRE_FX — per wheel, per frame, for a player car's tyre.
 *
 * Two call sites: AddTyreTrack (shadow.c) for a wheel on a skidding or
 * wheelspinning axle (skidding = 1), and handling.c, after the skid code, for
 * every wheel that is on the ground and NOT skidding (skidding = 0). The skid
 * wheel is fired every frame, but the engine still puffs smoke only on the
 * 1-in-4 frames it always has; a rolling wheel's `spawn` is rate-limited the
 * same way.
 *
 * The out fields are pre-filled with stock: a skidding wheel spawns white
 * smoke (50 -> 500) on road when it is dry, brown smoke plus sparks on grass;
 * a rolling wheel spawns nothing and lays no track. A module may change any
 * of them: spawn smoke on a rolling wheel, swap the colour, shrink the puff,
 * drop the sparks, or ask a rolling wheel to lay a tyre track. No handler = stock.
 *
 * surface: 1 = road, 2 = grass (water never fires). smokeType uses the engine's
 * SMOKE_* values: 1 black, 2 white, 3 brown; anything else becomes white.
 * startW/endW are clamped to 1..4096. `tracks` is only honoured for a rolling
 * wheel, and only where the engine lays tracks at all (not on a wreck or a
 * surface flagged 0x8). */
typedef struct JER_ARGS_TYRE_FX
{
	void* car;		/* in: CAR_DATA* (NULL if the player has none) */
	int playerId;	/* in: player slot */
	int wheel;		/* in: tyre-track index (0/2 front, 1/3 rear) */
	int x, y, z;	/* in: tyre contact point, tyre_new_positions (y is map height, +up) */
	int surface;	/* in: 1 road, 2 grass */
	int skidding;	/* in: 1 = axle is skidding / wheelspinning */
	int speed;		/* in: cp->hd.speed */
	int wetness;	/* in: engine wetness (0 = dry) */
	int tracks;		/* in/out: lay a tyre track (stock: 1 when skidding, 0 else) */
	int spawn;		/* in/out: puff smoke this frame (engine rate-limits to 1 in 4) */
	int smokeType;	/* in/out: SMOKE_* (stock: white, brown on grass) */
	int startW;		/* in/out: puff start width (stock 50) */
	int endW;		/* in/out: puff end width (stock 500) */
	int sparks;		/* in/out: sparks with the puff (stock: grass only) */
} JER_ARGS_TYRE_FX;

#endif /* JERICHO_JER_EVENTS_H */
