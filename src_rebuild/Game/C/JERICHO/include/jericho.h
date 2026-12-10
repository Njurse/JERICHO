/*
 * jericho.h -- JERICHO: Just-in-Time Extensible Runtime Interface for
 * Compiled Hooks & Overrides.
 *
 * A tiny, platform-neutral C/C++ API that turns the game into a HOST for
 * modules. Two module kinds exist:
 *
 *   - API addons (mod.toml declares runtime = "dll"): compiled into DLLs
 *     by JERICHO/build_mods.bat (or the in-game "Compile Mods" action) and
 *     LOADED AT RUNTIME by jer_loader.c via LoadLibrary/dlopen — the game
 *     exe is never rebuilt for them. This is the developer-facing model:
 *     write against this API, drop the folder in JERICHO/MODS, done.
 *   - Deep mods (no runtime declaration): source-level patches of game
 *     internals that read/write game globals. MSVC cannot import game
 *     data into a DLL without dllimport, so these are compiled in by
 *     premake's auto-scan (see docs/JERICHO/README.md).
 *
 * ABI: this header is the contract. JERICHO_SDK_VERSION is that contract's
 * version, and a module's manifest says which one it was built against
 * (`interface = N` in mod.toml). MISMATCHES ARE REFUSED WITH A REASON, twice:
 *
 *   - at load, for a loadable addon whose registered sdkVersion differs
 *     (jer_system.c), and
 *   - before activation, from the manifest, which is what catches a bundled
 *     mod from another build (the one case the load check cannot see).
 *
 * BUMP IT WHEN A MOD COULD BREAK, which is any of:
 *   - an event id is added, removed or renumbered, or a JER_ARGS_* struct's
 *     fields change order/size (a module casts through them),
 *   - a contract header's ids or structs change (see docs/interfaces.md),
 *   - MOD_CONTEXT / JERICHO_CONTEXT gains, loses or reorders a member, or
 *     jer_register_module's signature changes.
 *
 * Do NOT bump for a comment, a new engine-internal hook no module can see, or a
 * doc change. The bump is not free: every module must be rebuilt, and every
 * published package must be re-released with the new `interface` value.
 *
 * The custom-event id registry (who owns which JER_EVENT_MODULE_CUSTOM + n) and
 * the full list of what a mod may rely on live in docs/interfaces.md.
 */
#ifndef JERICHO_JERICHO_H
#define JERICHO_JERICHO_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef JERICHO_BUILD_VERSION
#define JERICHO_BUILD_VERSION "0.9.0"
#endif

/* The commit and the build stamp behind JERICHO_BUILD_VERSION. premake5.lua
 * defines both on the command line (jer_common_defines); these fallbacks are for
 * a translation unit built without them, such as a module DLL, which gets no
 * version defines of its own. */
#ifndef JERICHO_GIT_HASH
#define JERICHO_GIT_HASH "unknown"
#endif

#ifndef JERICHO_BUILD_TIME
#define JERICHO_BUILD_TIME "unknown"
#endif

/* The build facts as one line of text: "<version> (<hash>, built <stamp>)". The
 * boot banner (dev builds) and the frontend's version readout both format this,
 * so the two can never disagree about which build is running. */
#define JERICHO_BUILD_INFO_FMT "%s (%s, built %s)"
#define JERICHO_BUILD_INFO_ARGS JERICHO_BUILD_VERSION, JERICHO_GIT_HASH, JERICHO_BUILD_TIME

/* Interface 3 (JERICHO 0.12): a clean-break SDK release. Addons move to the
 * versioned host API table (jer_host_api.h); every module and published
 * package must be rebuilt/re-released against this value. */
#define JERICHO_SDK_VERSION 3

/* Maximum number of compiled-in modules (registry + modlist capacity). */
#define JER_MAX_MODULES 32

/* ------------------------------------------------------------------ */
/* Events                                                              */
/* ------------------------------------------------------------------ */

/*
 * Event IDs fired by the engine at fixed hook points in the vanilla files
 * (and by modules, which may also fire custom events >= JER_EVENT_MODULE_CUSTOM).
 * The argument struct for each event is documented at the engine call sites
 * (search for "JERICHO-HOOK") and in src_rebuild/Game/C/JERICHO/docs/events.md.
 */
enum
{
	JER_EVENT_BOOT = 0,			/* fired once after all modules are activated */
	JER_EVENT_FRAME,			/* every game frame (global step) */
	JER_EVENT_PRE_SIM,			/* top of the world step (StepSim), BEFORE the
								   car-control loop reads the pads -- the one
								   spot modules may inject/replace pad input or
								   block for external input (e.g. an ML agent in
								   wait-for-input lockstep). JER_EVENT_FRAME
								   fires inside GlobalTimeStep, after the car
								   loop, so it is too late for input. */
	JER_EVENT_INIT,				/* game / damage system (re)initialisation */
	JER_EVENT_COLLISION,		/* car-car / car-world collision */
	JER_EVENT_DENT_PASS,		/* vertex deformation pass */
	JER_EVENT_RESET_CAR,		/* a car's damage state is being reset */
	JER_EVENT_DEBUG_TICK,		/* per-frame debug/tuning tick */
	JER_EVENT_GET_WHEEL_BEND,	/* query: per-wheel damage bend (result slot) */
	JER_EVENT_GET_WHEEL_DAMAGE,	/* query: cumulative wheel damage 0..4096 */
	JER_EVENT_GET_IMPACT_INFO,	/* query: newest impact for the overlay */
	JER_EVENT_GET_WHEEL_PARAMS,	/* query: wheel-damage physics params (scales + scrub) */
	JER_EVENT_GET_PHYSICS_PARAMS,	/* query: gravity + angular settling + suspension
									   rate for a car (see JER_ARGS_PHYSICS_PARAMS) */
	JER_EVENT_GET_BUDDHA,		/* query: damage-total clamp flag (Buddha mode) */
	JER_EVENT_DRAW_WHEEL,		/* wheel draw: allow visual mesh distortion */
	JER_EVENT_PAUSE_MENU,		/* pause menu draw/update */
	JER_EVENT_DRAW_OVERLAY,		/* per-frame overlay draw (menus over the world) */
	JER_EVENT_CAMERA,			/* camera position/angle adjusted by modules */
	JER_EVENT_GAME_START,		/* a level is starting (fresh/restart/next) */
	JER_EVENT_CAMERA_LOOK,		/* per-frame look handling (TurnHead) -- modules
								   may drive/suppress the free-look */
	JER_EVENT_PED_INPUT,		/* on-foot pad input before it drives the ped --
								   modules may remap to camera-relative movement */
	JER_EVENT_PED_MOVE,		/* inside AnimatePed() before the player ped's
								   position advances -- the one spot a module
								   speed write survives (runner re-arms 40/frame) */
	JER_EVENT_PED_POSE,		/* DrawTanner: between SetupTannerSkeleton and
								   newRotateBones (per-bone rotation window) */
	JER_EVENT_FRONTEND,		/* frontend take-a-ride city confirm (defer hook) */
	JER_EVENT_PED_SKELETON,		/* player ped skeleton posed for draw -- modules
								   may override bone rotations (arm holds) and
								   read joint world positions (vJPos) */
	JER_EVENT_MAP,			/* fullscreen map: INPUT claim + DRAWN cursor
								   (see JER_ARGS_MAP in jer_events.h) */
	JER_EVENT_SHUTDOWN,		/* the game is exiting (after the state loop) --
								   modules release resources (sockets, files) */

	JER_EVENT_CAR_PAD,		/* inside ProcessCarPad before the stock pedal
				   assignment: module may take over thrust/handbrake/
				   wheelspin (handled) so original binds do not double-fire
				   (see JER_ARGS_CAR_PAD) */
	JER_EVENT_CAR_ENGINE,		/* end of ProcessCarPad: transform thrust and
								   steering (see JER_ARGS_CAR_ENGINE) */
	JER_EVENT_CAR_FRICTION,		/* end of GetFrictionScalesDriver1: transform
								   front/rear grip (see JER_ARGS_CAR_FRICTION) */
	JER_EVENT_CAR_STEP,		/* top of StepOneCar: observe car state
								   (see JER_ARGS_CAR_STEP) */
	JER_EVENT_CAR_TORQUE,		/* after torque->angular accel: inject yaw
								   (see JER_ARGS_CAR_TORQUE) */
	JER_EVENT_CAR_DRAW,		/* car body draw: visual pitch/roll/yaw on the
								   render matrix (see JER_ARGS_CAR_DRAW) */
	JER_EVENT_CAR_DRAW_COLOR,	/* car body color: module forces a flat black
								   wreck (see JER_ARGS_CAR_DRAW_COLOR) */
	JER_EVENT_GET_WALL_RESTITUTION,	/* query: wall/scenery hit restitution
									   scale 0..4096 (4096 = stock bounce) */

	JER_EVENT_CAR_GEARBOX,		/* inside GetEngineRevs (gamesnd.c): retune
				   the gear/rev model per car (see JER_ARGS_CAR_GEARBOX) */
	JER_EVENT_CAR_ENGINE_SOUND,	/* SoundTasks: scale/offset the player's
				   rev + idle engine channel pitch/volume */

	JER_EVENT_CAR_REVS,		/* top of ControlCarRevs (gamesnd.c): scale
				   how fast engine pitch slews to its target revs
				   (see JER_ARGS_CAR_REVS) */

	JER_EVENT_LEVEL_LAUNCH,		/* end of State_GameStart, after the pending
				   level/gametype/player count/mission number are
				   finalised but before the level loads -- modules
				   may rewrite them (e.g. swap a take-a-ride
				   mission for its multiplayer-map variant) */

	JER_EVENT_DRAW_WORLD,		/* mid-render world pass: fired inside
				   RenderGame2 after DrawAllTheCars, while the
				   camera matrices (inv_camera_matrix, ...) are
				   live -- modules draw world-space extras
				   (projectiles, pickups) into the real OT */

	JER_EVENT_GET_DAMAGE_SCALE,	/* query: scale 0..4096 (4096 = stock) applied
				   to the damage a car takes from hitting solid
				   scenery (buildings/walls), fired in DamageCar
				   (bcollide.c) before ApplyDamage (see
				   JER_ARGS_DAMAGE_SCALE) */

	JER_EVENT_CAR_VS_CAR,		/* fired in DamageCar3D (bcollide.c) when two
				   cars collide, before ApplyDamage: a module
				   may retune the damage two cars exchange,
				   e.g. give a non-player car the player damage
				   model or scale the exchange (see
				   JER_ARGS_CAR_VS_CAR) */

	JER_EVENT_DRAW_MAP,		/* fired while the overhead/fullscreen map is
				   drawn (overmap.c), after the player blip:
				   a module plots its own markers with
				   DrawTargetBlip/DrawPlayerDot using the same
				   flags (see JER_ARGS_DRAW_MAP) */

	JER_EVENT_EXPLOSION_SPAWN,	/* an explosion slot was armed
				   (AddExplosion, job_fx.c): a module may
				   attach a parametric FX profile -- resize
				   (speed/hscale/rscale), tint, spin rate,
				   collision on/off -- and rewrite `type`
				   (see JER_ARGS_EXPLOSION_SPAWN) */
	JER_EVENT_EXPLOSION_DRAW,	/* an explosion is drawn (DrawExplosion,
				   job_fx.c): a module may tint/spin the
				   stock bang, or set override to draw its
				   own mesh (see JER_ARGS_EXPLOSION_DRAW) */
	JER_EVENT_EXPLOSION_COLLIDE,	/* query: may this explosion push/damage
				   this car, and at what box scale
				   (ExplosionCollisionCheck, bomberman.c).
				   result 0 = visual only
				   (see JER_ARGS_EXPLOSION_COLLIDE) */

	JER_EVENT_CAR_AVAILABILITY,	/* query: fired while the frontend builds a
					   level's car list (CarSelectScreen). A module
					   sets result = 1 to offer the normally-locked
					   extra vehicles (fire truck / buses / truck) for
					   that level, lifting the progression gate and the
					   single-player restriction. 0 = stock. */

	JER_EVENT_CAR_DATA_SOURCE,	/* query: fired at the start of a level's car
					   model processing, before any CARMODEL_*
					   file is read. A module sets sourceLevel to
					   another city (0..3) so this level loads that
					   city's vehicles; -1 = the level's own city. */

	/* ---- Multiplayer (the mp module drives these) ---- */
	JER_EVENT_MP_FRONTEND,		/* the frontend is about to enter a
					   multiplayer menu point (the main-menu
					   "Multiplayer" entry or the multiplayer
					   gamemode screen): a module may claim it
					   (claimed) and run its own menu
					   (see JER_ARGS_MP_FRONTEND) */
	JER_EVENT_NET_INPUT,		/* per player car per frame, before the pad
					   drives it: a module may substitute a remote
					   player's input (see JER_ARGS_NET_INPUT) */
	JER_EVENT_NET_CAR_STATE,	/* per player car per frame: capture (read)
					   or apply (write) a synced transform for the
					   host state-resync fallback
					   (see JER_ARGS_NET_CAR_STATE) */
	JER_EVENT_NET_PLAYERS,		/* query: enumerate the local player slots
					   (pad ids) so a module can map them to
					   network peers (see JER_ARGS_NET_PLAYERS) */
	JER_EVENT_NET_RECV,		/* the addon net bridge delivered an inbound
					   channel payload (see JER_ARGS_NET_RECV and
					   jer_net.h) */
	JER_EVENT_NET_SPAWN,		/* fired when a level's player cars are
					   about to be created: a network module adds
					   the remote players here
					   (see JER_ARGS_NET_SPAWN) */

	JER_EVENT_CMDLINE,		/* fired once after the engine parsed its own
					   command line, so a module can pick up its own
					   shortcuts (see JER_ARGS_CMDLINE) */

	JER_EVENT_PED_DRAW,		/* ped body colour: a module forces a flat black
					   (a burning/bailed-out ped) or a full-brightness
					   tint on a ped the skeleton path is drawing
					   (see JER_ARGS_PED_DRAW) */

	JER_EVENT_FRONTEND_MAIN_MENU,	/* fired once per row while the frontend MAIN
					   menu is built: a module may rename a row,
					   redirect it to its own menu, disable or hide
					   it (see JER_ARGS_FRONTEND_ENTRY) */

	JER_EVENT_FRONTEND_ENTERED,	/* fired when the game (re)enters the frontend
					   (State_InitFrontEnd), i.e. on the way back from a
					   match: a module drops its per-run gameplay state -
					   the player's forced car, live weapons, sounds -
					   so nothing lingers or plays in the menus. No args. */

	JER_EVENT_FRONTEND_IDLE,	/* the frontend's idle timer is about to start the
				   attract demo: a module may suppress it (see
				   JER_ARGS_FRONTEND_IDLE). A multiplayer lobby
				   is idle by definition, so left alone the demo
				   launches a level nobody asked for and blocks
				   the main thread for the whole load. */

	JER_EVENT_CAR_DAMAGE_FX,	/* the per-frame damage smoke/fire decision for a
				   drawn car (DrawCar): in/out smoke type and sizes
				   plus the engine fire, so a module can put the
				   ladder on its own rule - health rather than the
				   stock per-zone damage (see JER_ARGS_CAR_DAMAGE_FX) */

	JER_EVENT_CAR_PEER_DRAW,	/* a remote player's car is about to be drawn with
				   the data its owner sent: a module may correct the
				   palette when this machine does not actually hold
				   that player's vehicle (JER_ARGS_CAR_PEER_DRAW) */

	JER_EVENT_GAME_QUIT,		/* the game is about to ACT on a pause-menu quit
				   code -- restart the level, leave for the
				   frontend, film director, quick replay. A module may
				   take the action over by returning JER_RESULT_STOP,
				   which stops the engine doing any of it
				   (JER_ARGS_GAME_QUIT) */

	JER_EVENT_FRONTEND_DRAW,	/* the frontend has drawn the current screen
				   (menu box, rows, highlight): modules draw
				   their own text/rows HERE. Fired once per
				   frontend frame, AFTER DrawScreen, so
				   anything drawn lands on top of the menu
				   rather than under it (see
				   JER_ARGS_FRONTEND_DRAW) */

	JER_EVENT_GET_UPSIDE_DOWN_FRAMES,	/* query: consecutive frames a player
					   car may rest upside down before the stock
					   forced total, fired in HandleGameOver
					   (mission.c). `frames` is in/out, 180 =
					   stock (see JER_ARGS_UPSIDE_DOWN) */

	JER_EVENT_GET_DEATH_HELD,	/* query: has a module already answered this
					   player car's death? fired in HandleGameOver
					   (mission.c) before the wreck / upside-down
					   test; `held` = 1 skips it, so a car left
					   wrecked on purpose does not re-arm the
					   "wrecked" banner and game over every few
					   seconds (see JER_ARGS_DEATH_HELD) */

	JER_EVENT_POST_STEP,		/* end of GlobalTimeStep, after every car has been
					   integrated and collided, before the draw matrices
					   are built. No args. For modules that hold a car
					   in place (the physics gun): re-pin it here so the
					   step's gravity/collisions leave no trace. */

	JER_EVENT_GET_SNOW_TINT,	/* query: tint of the snow-cover pass. Fired once a
					   frame from the main loop (main.c) while the
					   scenery-snow flag is on. A module edits the world
					   CLUT bias and the ambient light in place; no handler
					   = the stock cold snow look (see JER_ARGS_SNOW_TINT) */

	JER_EVENT_TYRE_FX,		/* per wheel, per frame: tyre smoke / track request.
					   Fired from AddTyreTrack (shadow.c) for a skidding
					   wheel and from handling.c for a wheel that is rolling.
					   No handler = stock (see JER_ARGS_TYRE_FX) */

	JER_EVENT_MODULE_CUSTOM = 1000	/* modules define custom ids from here */
};

/* Common return values from hook handlers. */
enum
{
	JER_RESULT_CONTINUE = 0,	/* keep going: let the next handler run */
	JER_RESULT_STOP = 1			/* stop dispatching to further handlers */
};

/* ------------------------------------------------------------------ */
/* Hook handlers                                                       */
/* ------------------------------------------------------------------ */

/*
 * A hook handler. `args` points to the event's argument struct; for query
 * events the struct carries a result slot the handler fills in. Return
 * JER_RESULT_CONTINUE or JER_RESULT_STOP.
 */
typedef int (*JER_HOOK_FN)(void* userdata, void* args);

/*
 * Function-pointer override slots. The engine keeps a table of swappable
 * pointers (default = the builtin behavior); a module may replace any slot
 * via MOD_CONTEXT::jer_override to take over whole behaviors, and call the
 * previous pointer if it saved it. Slot meaning is defined by the engine
 * (see the "Override slots" section of src_rebuild/Game/C/JERICHO/docs/events.md).
 */
enum
{
	JER_OVERRIDE_SLOT_COUNT = 8,

	/* Slot meanings (engine-defined): */
	JER_OVERRIDE_SLOT_STEP_SIM = 0,	/* the world step (StepSim) -- modules may
								   time-scale or replace it */

	JER_OVERRIDE_SLOT_SCENERY_COLLISION = 1,	/* CarBuildingCollision (bcollide.c):
								   the car-vs-static-world check for
								   BUILDING_BOXes (buildings, bridges,
								   overhangs, smashables). A handler may
								   reject a false 2D hit or replace its
								   point/normal; see
								   JER_ARGS_SCENERY_COLLISION */

	/* Legacy spellings, kept so modules built against the old header still
	 * compile. Use the canonical names in new code. */
	JER_OVERRIDE_SLOTS = JER_OVERRIDE_SLOT_COUNT,
	JER_OVERRIDE_SLOT_SIM = JER_OVERRIDE_SLOT_STEP_SIM
};

/*
 * Arguments for JER_OVERRIDE_SLOT_SCENERY_COLLISION.
 *
 * The engine calls this after bcollide.c's 2D XZ test and the coarse vertical
 * gate have produced a hit, and before any error correction, damage or impulse.
 * `point` and `normal` are VECTOR* in world space and are IN/OUT: a handler may
 * replace them, and the stock response then uses the replacement. Set
 * `handled = 1` to claim the hit: the engine restores the car's pre-collision
 * position and skips its whole response. That is how a module rejects a false
 * ceiling/underside contact -- there is no separate "skip" flag because a
 * module that rejects a hit and one that replaces the response are the same
 * hand-off.
 *
 * `building` is the engine's BUILDING_BOX: the collision box of any static
 * scenery object (a building, bridge, overhang or smashable), not necessarily
 * a literal building. `car` is CAR_DATA*. Both are void* so this header keeps
 * no game-type dependency.
 */
typedef struct JER_ARGS_SCENERY_COLLISION
{
	void* car;		/* CAR_DATA* that hit the scenery */
	void* building;		/* BUILDING_BOX* -- pos/xsize/zsize/theta/height */
	int flags;		/* CollisionCheckFlag_* passed to CarBuildingCollision */
	void* point;		/* VECTOR* -- in/out world contact point */
	void* normal;		/* VECTOR* -- in/out world surface normal */
	int penetration;	/* in: collision depth from bFindCollisionPoint */
	int handled;		/* out: 1 = module consumed/rejected; stock skips */
} JER_ARGS_SCENERY_COLLISION;

/*
 * The override slot's function type. It returns nothing: the answer is carried
 * in JER_ARGS_SCENERY_COLLISION.handled, which keeps "reject this false hit"
 * and "I have replaced the response" one hand-off instead of overloading
 * JER_RESULT_STOP (that value means "stop dispatching to further handlers").
 * A NULL slot is the stock behaviour.
 */
typedef void (*JER_SCENERY_COLLISION_FN)(JER_ARGS_SCENERY_COLLISION* args);

/* Opaque host context handed to every module. */
typedef struct JERICHO_CONTEXT JERICHO_CONTEXT;

struct JERICHO_CONTEXT
{
	/* SDK version this host implements; modules should check it. */
	int sdkVersion;

	/* Register a handler for an event. priority: lower runs first. */
	void (*jer_register_hook)(JERICHO_CONTEXT* ctx, int event, JER_HOOK_FN fn, void* userdata, int priority);

	/* Fire an event to all registered handlers. Returns the last result. */
	int (*jer_fire)(JERICHO_CONTEXT* ctx, int event, void* args);

	/* Replace (or restore with NULL) an engine function-pointer slot. */
	void (*jer_override)(JERICHO_CONTEXT* ctx, int slot, void* fn);

	/* Log through the engine's console/log (printf-style). */
	void (*jer_log)(JERICHO_CONTEXT* ctx, const char* fmt, ...);

	/* Register this module's metadata (id must match the build id). */
	void (*jer_register_module)(JERICHO_CONTEXT* ctx,
		const char* id, const char* name, const char* version,
		const char* author, const char* description, const char* deps,
		int sdkVersion);
};

/*
 * Module entry point. Every compiled-in module exports
 *     void jer_module_<id>_entry(JERICHO_CONTEXT* ctx);
 * which the generated registry (Game/C/JERICHO/gen/jer_registry.c) calls at
 * boot, in modlist.ini load order, only for enabled modules. Inside, the
 * module registers its metadata and its hook handlers.
 */
typedef void (*JER_MODULE_ENTRY)(JERICHO_CONTEXT* ctx);

/*
 * Declare a module entry point with the right C/C++ linkage and export
 * visibility. Modules are compiled as C++ (like the game) into a DLL/.so;
 * when built as a loadable module (JERICHO_MODULE_BUILD defined — see the
 * SDK build script and premake5_mods.lua) the symbol is exported so the
 * host's loader (jer_loader.c) can resolve it with GetProcAddress/dlsym:
 *
 *     extern "C" __declspec(dllexport) void jer_module_<id>_entry(JERICHO_CONTEXT* ctx) { ... }
 *
 * This macro expands to exactly that in C++, and to a plain definition in C.
 */
#if defined(__cplusplus)
	#if defined(_WIN32) && defined(JERICHO_MODULE_BUILD)
		#define JER_MODULE_ENTRY(name) extern "C" __declspec(dllexport) void name
	#elif defined(JERICHO_MODULE_BUILD) && (defined(__GNUC__) || defined(__clang__))
		#define JER_MODULE_ENTRY(name) extern "C" __attribute__((visibility("default"))) void name
	#else
		#define JER_MODULE_ENTRY(name) extern "C" void name
	#endif
#else
	#if defined(_WIN32) && defined(JERICHO_MODULE_BUILD)
		#define JER_MODULE_ENTRY(name) __declspec(dllexport) void name
	#elif defined(JERICHO_MODULE_BUILD) && (defined(__GNUC__) || defined(__clang__))
		#define JER_MODULE_ENTRY(name) __attribute__((visibility("default"))) void name
	#else
		#define JER_MODULE_ENTRY(name) void name
	#endif
#endif

/* One row of the generated module registry. */
typedef struct JER_REGISTRY_ENTRY
{
	const char* id;
	JER_MODULE_ENTRY entry;
	int defaultEnabled;	/* enabled by default when modlist.ini omits it */
} JER_REGISTRY_ENTRY;

/* ------------------------------------------------------------------ */
/* Host-side API (called by the engine, not by modules)                */
/* ------------------------------------------------------------------ */

/*
 * Initialise JERICHO: read <root>/CONFIG/modlist.ini, activate the enabled
 * compiled-in modules in load order, then fire JER_EVENT_BOOT. rootDir is
 * the central JERICHO folder (the game passes "<dataFolder>JERICHO"). Safe
 * to call once per game boot; call again after modules were toggled to
 * re-apply.
 */
void jer_init(const char* rootDir);

/*
 * Hard-disable every module for this boot: no module is activated and no hook
 * is registered, regardless of modlist.ini or any mod.toml default-enabled
 * flag. Must be called BEFORE jer_init (the engine's -nomods flag does exactly
 * this). This is the "provably zero modules" switch — the only way to be sure
 * no silently default-enabled module is influencing the sim.
 */
void jer_disable_all_modules(void);

/* Non-zero when every module was force-disabled via jer_disable_all_modules. */
int jer_modules_disabled(void);

/* Non-zero when module `id` is ON THIS BOOT: the decision after modlist.ini, the
 * mod.toml default, -mod / -nomod and -nomods, for a module that passed
 * validation and (when it has code) whose entry ran. jer_module_list reports what
 * modlist.ini SAYS - the Mods menu's state - so anything that must describe what
 * is actually running (a multiplayer manifest, a row that calls a module) asks
 * this instead. */
int jer_module_running(const char* id);

/*
 * Force ONE module on (or off) for this boot, before jer_init: a hard override
 * that beats both modlist.ini and the module's own `default-enabled`. Used by the
 * engine's diagnostic/test flags so `-testmode` works without editing the user's
 * modlist first. `-nomods` still wins over it.
 *
 * The override belongs to the PROCESS, not to one activation pass: it is not
 * cleared afterwards, so jer_manager_reload (the Mods menu) re-applies it and the
 * module comes back even if the player just turned it off. A boot flag owns the
 * boot; both the set and the re-apply are logged.
 */
void jer_force_module(const char* id, int enabled);

/* Fire an event through the runtime (the engine's thin entry point). */
int jer_fire(int event, void* args);

/* Log through the JERICHO logger (defaults to printf). */
void jer_log(const char* fmt, ...);

/* Raise a short-lived error notice. It is drawn in a gentle red down the
 * LEFT of the screen for about five seconds -- in the frontend and in
 * game. Use it for anything the player needs to be told: bad
 * command-line arguments, a failed join, a lost connection, ... */
int jer_error(const char* fmt, ...);

/* Drop every live notice (the mod loader uses this when a pass finds nothing
 * wrong, so a fixed conflict stops lingering on the screen). */
void jer_error_clear(void);

/* Block the game's pad/keyboard input (driving, horn, camera, pause, every
 * bound action) while a mod's text prompt owns the keyboard -- e.g. the MP
 * chat. Buttons still held when the block lifts stay ignored until they are
 * released, so the key that closed the prompt never fires or sticks. */
void jer_input_block(int on);

/* The live error notices, oldest first -- the ENGINE asks for these and
 * prints them itself (it owns the text primitives). */
int         jer_error_count(void);
const char* jer_error_at(int index);

/* Set a custom logger (NULL restores the default printf). */
void jer_set_logger(void (*fn)(const char* msg));

/* Replace a function-pointer override slot (engine-side; NULL = restore). */
void jer_override(int slot, void* fn);

/* Get the current function pointer for an override slot (engine-side). */
void* jer_get_override(int slot);

/*
 * Module manager (jer_manager.c): enable/disable and load-order state,
 * persisted to <root>/CONFIG/modlist.ini. Toggling needs no rebuild.
 */

/* Re-read modlist.ini and re-activate modules (used after toggles). */
void jer_manager_reload(const char* rootDir);

/* Set a module's enabled state; persists to modlist.ini. Returns 0 on ok. */
int jer_manager_set_enabled(const char* rootDir, const char* id, int enabled);

/* Move a module up/down in the load order; persists. Returns 0 on ok. */
int jer_manager_move(const char* rootDir, const char* id, int direction);

/* The multiplayer core suite, in mandatory load order: carhacks, pedhacks, mp.
 * bake is optional tooling and is not in this list. bake and crumple, when
 * present, are placed next and keep their enabled flag. Everything else
 * follows in the player's own order. */
int jer_manager_core_count(void);
const char* jer_manager_core_id(int i);

/* Move the core suite to the front of modlist.ini and enable it, preserving the
 * relative order of every other entry. 1 = the file changed, 0 = already right or
 * no file, -1 = write error. Safe to call at any time; the new order applies at the
 * NEXT boot (modules are loaded once), which is why a join reports it. */
int jer_manager_normalize_core(const char* rootDir);

/* ------------------------------------------------------------------ */
/* Module inventory (for the frontend Mods manager)                    */
/* ------------------------------------------------------------------ */

/* One compiled-in module's info (id/name/version + current enabled state). */
typedef struct JER_MODULE_INFO
{
	const char* id;
	const char* name;
	const char* version;
	int enabled;

	/* Non-NULL when the module was REFUSED this boot - a missing dependency or an
	 * SDK mismatch - and carries the reason in player-facing words. A refused
	 * module always lists as disabled: enabling it again cannot help until the
	 * thing it needs is there, so the manager shows why instead of offering it. */
	const char* refusal;
} JER_MODULE_INFO;

/* Number of compiled-in modules (the generated registry). */
int jer_module_count(void);

/* Fill up to max entries with the compiled-in modules. Returns count. */
int jer_module_list(JER_MODULE_INFO* out, int max);

/* The central JERICHO folder passed to jer_init (used by the manager). */
const char* jer_root_dir(void);

/* ------------------------------------------------------------------ */
/* Deep-mod builds (host side)                                         */
/* ------------------------------------------------------------------ */

#define JER_MOD_ID_MAX 40

/* One module that must be compiled INTO the game (a "deep" mod): its
 * mod.toml does not declare runtime = "dll". Changing or adding one of
 * these needs the game exe rebuilt, which is what a restart is for. */
typedef struct JER_DEEP_MOD
{
	char id[JER_MOD_ID_MAX];
	char name[64];
} JER_DEEP_MOD;

/*
 * Host-side: list the installed deep mods, in build order, so a caller can
 * report "<name> [i/n]" progress while they are compiled. Returns the count
 * (up to max), or 0 when there is nothing to compile. Does no loading.
 */
int jer_deep_mod_list(JER_DEEP_MOD* out, int max);

/*
 * Host-side: has a deep-mod rebuild been requested? Set by "Compile Mods"
 * (see jer_build_mark_pending), consumed at the next boot by
 * jer_build_run_pending(). The flag lives in <root>/CONFIG/.
 */
int jer_build_pending(void);
void jer_build_mark_pending(void);
void jer_build_clear_pending(void);

/*
 * Host-side: compile the deep mods into a fresh game exe (premake + MSBuild),
 * driving a presentation screen (jer_screen.h) whose body is
 * "<name> [i/n]". Does nothing when no build is pending.
 *
 * Split so the engine stays in charge of drawing:
 *
 *     if (jer_build_begin())          // clears the marker, raises the screen
 *     {
 *         JerichoRunBootScreens();    // the engine pumps it
 *         jer_build_finish();         // logs the outcome + raises a notice
 *     }
 *
 * The running exe is renamed aside first (Windows locks the image), so the
 * freshly built exe lands under the normal name and is what runs next time --
 * hence "restart to run them". jer_build_begin() returns non-zero when a build
 * was attempted, so the caller knows to pump the screen. Windows only (else
 * both return 0).
 */
int jer_build_begin(void);
void jer_build_finish(void);

/*
 * Host-side: compile every installed runtime "dll" addon into a loadable
 * module using the game's own toolchain (JERICHO/build_mods.bat). The game
 * exe is never rebuilt. Returns 1 on success. Windows only (the loader
 * that consumes the result is Windows/Linux; on other platforms this is a
 * no-op returning 0). Used by the in-game "Compile Mods" action.
 */
int jer_compile_mods(void);

/*
 * Host-side: what "Compile Mods" does once the player confirms -- and what the
 * mod store calls from its exit prompt. Closes the game and lets a detached
 * helper rebuild it (runtime "dll" addons and the deep modules), then starts the
 * new exe, so the player comes back with the mods in it. Where there is no
 * helper/toolchain (a shipped install, another platform), it builds the runtime
 * addons now and defers the deep rebuild to the next boot. Safe to use as a
 * jer_prompt.h Yes action.
 */
void jer_compile_request(void);

/*
 * Host-side: 1 when this install can run an in-game build -- a src_rebuild
 * tree and the build_game shim are reachable from the exe. A shipped package
 * has neither, which keeps "Compile Mods" out of a player's menu. Used by the
 * frontend's Compile Mods availability check.
 */
int jer_build_can_compile(void);

#ifdef __cplusplus
}
#endif

#endif /* JERICHO_JERICHO_H */
