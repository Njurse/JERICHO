#ifndef JERICHO_JER_HOST_API_H
#define JERICHO_JER_HOST_API_H

/*
 * jer_host_api.h -- the stable JERICHO host API (interface 3 / API v1).
 *
 * One exported resolver returns a versioned table of function pointers. An
 * addon resolves it at runtime (GetProcAddress / dlsym), so it links no game
 * symbols and works in JERICHO.exe and JERICHO_dev.exe alike. The table is the
 * only thing an addon may rely on: engine structs are never exposed here.
 *
 * Versioning is append-only. `size` lets an old addon use the prefix it knows;
 * a new function goes at the end of a subtable and the host publishes the new
 * size. `abi` is the build/layout contract for the views in this header.
 */

#include <stddef.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <dlfcn.h>
/* glibc hides RTLD_DEFAULT without _GNU_SOURCE; its value is fixed. */
#ifndef RTLD_DEFAULT
#define RTLD_DEFAULT ((void*)0)
#endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define JER_HOST_API_VERSION 1u
/* Bump when a host subtable gains a function/field. Addons may declare
 * `host_api = N` in mod.toml; the loader refuses a manifest from a newer
 * generation with a player-facing message. The `size` check below is the
 * real append-only guard (an addon never reads past the host's table). */
#define JER_HOST_API_GENERATION 2u
/* "JH01": bump whenever a view/field this header defines changes. */
#define JER_HOST_ABI_V1 0x4A483031u

typedef struct JER_VEC
{
	int x, y, z, pad;
} JER_VEC;

typedef struct JER_SVEC
{
	short x, y, z, pad;
} JER_SVEC;

typedef struct JER_QUAT
{
	int x, y, z, w;
} JER_QUAT;

typedef struct JER_CVEC
{
	unsigned char r, g, b, code;
} JER_CVEC;

/* A car as the host sees it. `size` is sizeof(JER_CAR_STATE) at the caller's
 * build; the host fills the prefix it knows. */
typedef struct JER_CAR_STATE
{
	unsigned int size;
	int carId;
	JER_VEC position;			/* world position, fixed point */
	JER_QUAT orientation;			/* body quaternion */
	JER_VEC velocity;			/* linear velocity */
	JER_VEC angularVelocity;		/* angular velocity */
	int speed;				/* hd.speed */
	int wheelSpeed;				/* hd.wheel_speed */
	int wheelMask;				/* 1 bit per wheel on the ground */
	int controlType;			/* CONTROL_TYPE_* */
	int controlFlags;			/* CONTROL_FLAG_* */
	int model;				/* ap.model */
	int palette;				/* ap.palette */
	int damage;				/* totalDamage */
	int playerId;				/* owning player, -1 if none */
	JER_SVEC wheelAngle;			/* front wheel steering angle */
	int thrust;
	int revs;
	int gear;
} JER_CAR_STATE;

typedef struct JER_PLAYER_STATE
{
	unsigned int size;
	int playerId;
	int playerCarId;
	int cameraCarId;
	int cameraAngle;
	int targetCarId;
	int padid;
	int playerType;				/* PLAYER_TYPE_* */
	int horn;				/* 1 while the horn is held */
	JER_VEC position;
	int dir;
} JER_PLAYER_STATE;

typedef struct JER_CAMERA_STATE
{
	unsigned int size;
	int angle;				/* PLAYER.cameraAngle */
	int baseAngle;				/* gCameraAngle */
	int defaultScrZ;			/* gCameraDefaultScrZ */
	JER_VEC position;			/* camera_position */
} JER_CAMERA_STATE;

typedef struct JER_MATRIX
{
	unsigned int size;
	int m[3][3];			/* 12.12 car rotation matrix */
	JER_VEC t;			/* world translation */
} JER_MATRIX;

typedef struct JER_WHEEL_STATE
{
	unsigned int size;
	int compression;		/* susCompression */
	int locked;
	int onGrass;
	int surface;
} JER_WHEEL_STATE;

typedef struct JER_COSMETIC_INFO
{
	unsigned int size;
	JER_VEC cog;
	JER_VEC colBox;
	int mass;
	int twistRateX;
	int twistRateY;
	int twistRateZ;
	int cbYoffset;
	int susCoeff;
	int traction;
	int wheelSize;
} JER_COSMETIC_INFO;

typedef struct JER_HOST_ROAD_INFO
{
	int surfId;				/* < 0 = no surface here */
	int kind;				/* 0 straight, 1 curve, 2 junction */
	int numLanes;
	int speedLimit;
	unsigned char laneDirs;
	unsigned char aiLanes;
	int connect[4];
} JER_HOST_ROAD_INFO;

/* ------------------------------------------------------------------ */
/* Subtables                                                          */
/* ------------------------------------------------------------------ */

typedef struct JER_HOST_CORE_API
{
	unsigned int size;
	unsigned int version;
	void (*log)(const char* fmt, ...);
	int  (*fire)(int event, void* args);
	void (*override)(int slot, void* fn);
} JER_HOST_CORE_API;

typedef struct JER_HOST_CONFIG_API
{
	unsigned int size;
	unsigned int version;
	int  (*get_int)(const char* mod, const char* key, int def);
	void (*set_int)(const char* mod, const char* key, int value);
	int  (*get_bool)(const char* mod, const char* key, int def);
	void (*set_bool)(const char* mod, const char* key, int value);
	const char* (*get_str)(const char* mod, const char* key, const char* def);
	void (*set_str)(const char* mod, const char* key, const char* value);
} JER_HOST_CONFIG_API;

/* One collision box from cell_scan(). Box axes: x = (cos t, -sin t), z = (sin t, cos t),
 * t = theta * 2*pi / 4096. flags bit 0 = smashable (pole, lamp post, chair). */
typedef struct JER_HOST_OBSTACLE
{
	int x, z;		/* world position of the box centre */
	int halfX, halfZ;	/* half extents along the box's x and z axes */
	int theta;		/* 0..4095 */
	int flags;
} JER_HOST_OBSTACLE;

typedef struct JER_HOST_CAR_API
{
	unsigned int size;
	unsigned int version;
	int  (*count)(void);
	void* (*at)(int slot);				/* opaque CAR_DATA token */
	int  (*slot_usable)(int slot);
	int  (*get_state)(void* car, JER_CAR_STATE* out);
	int  (*set_state)(void* car, const JER_CAR_STATE* in);
	int  (*wheel_mask)(void* car);
	void* (*model)(void* car);			/* clean MODEL* */
	void* (*cosmetic)(void* car);			/* CAR_COSMETICS* */
	int  (*model_index)(void* car);
	int  (*init)(int slot, int model, const JER_VEC* position, const JER_SVEC* orientation);
	int  (*map_height)(const JER_VEC* position);
	int  (*road_info)(int x, int y, int z, JER_HOST_ROAD_INFO* out);
	int  (*cell_empty)(const JER_VEC* position, int flags);
	int  (*active_slots)(int* out, int max);
	int  (*get_matrix)(void* car, JER_MATRIX* out);
	int  (*rebuild_matrix)(void* car);
	int  (*add_angular_accel)(void* car, const JER_VEC* aacc);
	int  (*wheel_state)(void* car, int wheel, JER_WHEEL_STATE* out);
	int  (*cosmetic_info)(void* car, JER_COSMETIC_INFO* out);
	int  (*set_motion)(void* car, const JER_VEC* position, const JER_QUAT* orientation,
					  const JER_VEC* velocity, const JER_VEC* angularVelocity);
	int  (*set_speed)(void* car, int speed);
	int  (*mark_collision)(void* car, int otherId);
	int  (*draw_vertices)(void* car, JER_SVEC** out, int* capacity);
	/* Collision boxes within `range` of `centre`, neighbouring map cells and smashables
	 * (poles, lamp posts) included - things cell_empty() skips. Fills up to `max`
	 * JER_HOST_OBSTACLE entries and returns how many. Appended at the END of the table:
	 * check `size` covers it before calling (older hosts end earlier). */
	int  (*cell_scan)(const JER_VEC* centre, int range, JER_HOST_OBSTACLE* out, int max);
} JER_HOST_CAR_API;

typedef struct JER_HOST_PLAYER_API
{
	unsigned int size;
	unsigned int version;
	int  (*count)(void);
	void* (*at)(int playerId);			/* opaque PLAYER token */
	int  (*get_state)(void* player, JER_PLAYER_STATE* out);
	int  (*felony)(void* player);			/* car felony rating, or pedestrianFelony */
	int  (*set_camera_angle)(void* player, int angle);
	int  (*set_horn)(void* player, int on);
	int  (*pad)(int playerId, int* out, int max);	/* raw PAD words */
	int  (*pad_direct)(int playerId);	/* raw Pads[].direct word */
	void* (*main)(void);			/* the local MainPlayer token */
} JER_HOST_PLAYER_API;

typedef struct JER_HOST_CAMERA_API
{
	unsigned int size;
	unsigned int version;
	int  (*get_state)(JER_CAMERA_STATE* out);
	int  (*angle)(void);
	void (*set_angle)(int angle);
	void (*set_base_angle)(int angle);
} JER_HOST_CAMERA_API;

typedef struct JER_HOST_MODEL_API
{
	unsigned int size;
	unsigned int version;
	void* (*clean)(int slot);			/* MODEL* */
	void* (*damaged)(int slot);			/* MODEL* */
	void* (*low)(int slot);				/* MODEL* */
	void* (*cosmetic)(int slot);			/* CAR_COSMETICS* */
	const JER_SVEC* (*vertices)(void* model);	/* model vertex array (SVECTOR layout) */
	int  (*vertex_count)(void* model);
	int  (*cosmetic_info)(int slot, JER_COSMETIC_INFO* out);
} JER_HOST_MODEL_API;

typedef struct JER_HOST_WORLD_API
{
	unsigned int size;
	unsigned int version;
	int  (*cells_across)(void);
	int  (*units_across_halved)(void);
	int  (*num_roads)(int kind);			/* 0 straight, 1 curve, 2 junction */
	int  (*region)(void);
	int  (*region_of)(int x, int z);
	int  (*spool_to)(int x, int z);
} JER_HOST_WORLD_API;

typedef struct JER_HOST_GAME_API
{
	unsigned int size;
	unsigned int version;
	int  (*level)(void);
	int  (*game_type)(void);
	int  (*num_players)(void);
	int  (*cops_allowed)(void);
	int  (*max_player_damage)(void);
	int  (*pedestrian_felony)(void);
	int  (*frame)(void);
} JER_HOST_GAME_API;

typedef struct JER_HOST_UI_API
{
	unsigned int size;
	unsigned int version;
	void (*hud_message)(const char* text, int frames);
	void (*hud_message_segs)(const void* segs, int count, int frames);
	void (*hud_clear)(void);
	void (*console_log)(const char* fmt, ...);
	void (*notify)(const char* text, int kind, int seconds);
	void (*pause_menu_register)(const void* menu);
	void (*frontend_register_menu)(const void* menu);
	void (*text_draw_at)(int x, int y, const char* text, int colour, int scale);
	int  (*text_width)(const char* text, int scale);
	int  (*sound_lock)(int channel);
	void (*sound_unlock)(int voice);
} JER_HOST_UI_API;

typedef struct JER_HOST_DEBUG_API
{
	unsigned int size;
	unsigned int version;
	void (*line)(const JER_VEC* a, const JER_VEC* b, int colour);
	void (*line_depth)(const JER_VEC* a, const JER_VEC* b, const JER_CVEC* colour);
} JER_HOST_DEBUG_API;

/* The extended VRAM pool (rows 512..1023, JERICHO's half; the base game never
 * addresses it). Filled by JER_HOST_CARDATA_API.vram_pool_info. */
typedef struct JER_HOST_VRAM_INFO
{
	unsigned int size;			/* sizeof(JER_HOST_VRAM_INFO) the caller was built with */
	int base_y;					/* first row of the pool (512) */
	int pages_total;			/* 64x256 pages (30) */
	int pages_free;
	int clut_rows_total;		/* rows of the CLUT column at x960..1023 (512) */
	int clut_rows_free;
	int clut_rows_dropped;		/* asks the column had no room for, this level */
} JER_HOST_VRAM_INFO;

/* Car-data source / import / car-list surface. Opaque slot and city numbers
 * only; the engine keeps ownership of the loaded model, cosmetics, palette and
 * VRAM pages. */
typedef struct JER_HOST_CARDATA_API
{
	unsigned int size;
	unsigned int version;
	int  (*model_source)(int slot);				/* source city for a resident slot, -1 = level's own */
	void (*set_model_source)(int slot, int city);
	int  (*resident_model)(int slot);			/* residentCarModels[slot] */
	void (*set_resident_model)(int slot, int model);
	int  (*palette_count)(int city, int model);
	int  (*hot_load_model)(int slot);
	int  (*hot_load_cosmetics)(int slot);
	int  (*apply_palette)(int city);
	int  (*release_imports)(void);
	int  (*slot_res_report)(void);
	void (*init_import)(void);					/* level-start import */
	void (*init_import_mid_level)(void);		/* import after the level is live */
	int  (*availability)(int city, int slot);	/* CarAvailability[city][slot] */
	void (*set_availability)(int city, int slot, int available);
	int  (*list_model)(int city, int slot);		/* carNumLookup[city][slot] */
	void (*set_list_model)(int city, int slot, int model);
	/* Extended VRAM pool. Everything claimed here is tagged "mod" in the engine's
	 * CLUT ledger, may only be given back by the same calls, and is dropped on
	 * every level load (re-claim after JER_EVENT level load). Return 0 on
	 * success, -1 when there is no room, bad arguments or the rows are not
	 * mod-owned. */
	int  (*vram_pool_info)(JER_HOST_VRAM_INFO* out);
	/* `rows` contiguous CLUT rows (4 CLUTs of 16 entries per row, x = 960..1023).
	 * `key` is only a label for the ledger report. Writes the first row to *y. */
	int  (*vram_clut_reserve)(int rows, int key, int* x, int* y);
	int  (*vram_clut_release)(int y, int rows);
	/* One 64x256 page. Writes its VRAM rectangle origin and returns the slot in
	 * *slot; upload with the engine's usual LoadImage. */
	int  (*vram_page_alloc)(int* slot, int* x, int* y);
	int  (*vram_page_free)(int slot);
} JER_HOST_CARDATA_API;

typedef struct JER_HOST_API
{
	unsigned int size;
	unsigned int version;
	unsigned int abi;
	const JER_HOST_CORE_API* core;
	const JER_HOST_CONFIG_API* config;
	const JER_HOST_CAR_API* car;
	const JER_HOST_PLAYER_API* player;
	const JER_HOST_CAMERA_API* camera;
	const JER_HOST_MODEL_API* model;
	const JER_HOST_WORLD_API* world;
	const JER_HOST_GAME_API* game;
	const JER_HOST_UI_API* ui;
	const JER_HOST_DEBUG_API* debug;
	const JER_HOST_CARDATA_API* cardata;
} JER_HOST_API;

/* The host implementation. This is the only symbol an addon needs.
 * JERICHO_HOST_BUILD is defined by the host translation unit only. */
#if defined(JERICHO_HOST_BUILD) && defined(_WIN32)
#define JER_HOST_API_EXPORT __declspec(dllexport)
#elif defined(JERICHO_HOST_BUILD) && defined(__GNUC__)
#define JER_HOST_API_EXPORT __attribute__((visibility("default")))
#else
#define JER_HOST_API_EXPORT
#endif

JER_HOST_API_EXPORT const JER_HOST_API* jer_host_api(void);

/* Resolve the table at runtime. The addon links no game symbols, so this works
 * in any exe name/config and on both platforms. */
#if defined(_MSC_VER)
#define JER_HOST_INLINE static __inline
#else
#define JER_HOST_INLINE static inline
#endif

/* A subtable may only be used by an addon when the host published at least the
 * size this addon was compiled against. This is the append-only compatibility
 * check: a newer addon on an older host gets NULL instead of reading past the
 * host's table and crashing. */
#define JER_HOST_SUBTABLE_OK(tbl, type) \
	((tbl) != 0 && (tbl)->size >= (unsigned int)sizeof(type))

JER_HOST_INLINE const JER_HOST_API* jerHostApiGet(void)
{
	static const JER_HOST_API* cached = 0;

	if (cached == 0)
	{
		typedef const JER_HOST_API* (*JER_HOST_API_FN)(void);
		JER_HOST_API_FN fn = 0;

#if defined(_WIN32)
		HMODULE host = GetModuleHandleA(0);

		if (host != 0)
			fn = (JER_HOST_API_FN)(void*)GetProcAddress(host, "jer_host_api");
#else
		fn = (JER_HOST_API_FN)dlsym(RTLD_DEFAULT, "jer_host_api");
#endif
		if (fn != 0)
			cached = fn();
	}

	if (cached == 0 || cached->size < sizeof(JER_HOST_API) ||
		cached->version != JER_HOST_API_VERSION || cached->abi != JER_HOST_ABI_V1)
		return 0;

	if (!JER_HOST_SUBTABLE_OK(cached->core, JER_HOST_CORE_API) ||
		!JER_HOST_SUBTABLE_OK(cached->config, JER_HOST_CONFIG_API) ||
		!JER_HOST_SUBTABLE_OK(cached->car, JER_HOST_CAR_API) ||
		!JER_HOST_SUBTABLE_OK(cached->player, JER_HOST_PLAYER_API) ||
		!JER_HOST_SUBTABLE_OK(cached->camera, JER_HOST_CAMERA_API) ||
		!JER_HOST_SUBTABLE_OK(cached->model, JER_HOST_MODEL_API) ||
		!JER_HOST_SUBTABLE_OK(cached->world, JER_HOST_WORLD_API) ||
		!JER_HOST_SUBTABLE_OK(cached->game, JER_HOST_GAME_API) ||
		!JER_HOST_SUBTABLE_OK(cached->ui, JER_HOST_UI_API) ||
		!JER_HOST_SUBTABLE_OK(cached->debug, JER_HOST_DEBUG_API) ||
		!JER_HOST_SUBTABLE_OK(cached->cardata, JER_HOST_CARDATA_API))
		return 0;

	return cached;
}

#ifdef __cplusplus
}
#endif

#endif /* JERICHO_JER_HOST_API_H */
