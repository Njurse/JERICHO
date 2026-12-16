/*
 * jer_internal.h — shared between jer_system.c, jer_manager.c and
 * jer_loader.c. Not part of the public SDK surface (modules only see
 * jericho.h).
 */
#ifndef JERICHO_JER_INTERNAL_H
#define JERICHO_JER_INTERNAL_H

#include "jericho.h"
#include "jer_config.h"

/*
 * Layout of the central JERICHO framework folder (the path passed to
 * jer_init — next to the game's data files at runtime, and mirrored there
 * from the repo's JERICHO/ by premake's postbuild step):
 *
 *   JERICHO/
 *     MODS/<id>/      installed module folders: mod.toml + <id>.dll (or .so)
 *     CONFIG/modlist.ini   module status + load order (this file)
 *     CONFIG/<id>.ini      per-module settings (jer_config store)
 *
 * Modules are loaded at runtime (not compiled in): the loader scans
 * MODS/, loads each compiled <id>.dll/.so and resolves its entry symbol.
 * A folder without a compiled binary is still listed (so the frontend can
 * show "not compiled"), but is skipped at activation.
 */
#define JER_MODLIST_PATH "modlist.ini"

/* Shared whitespace trimmer (in place; returns the new start). Used by the
 * modlist parser, the mod.toml parser and the ini config loader. */
char* jerTrim(char* s);

/* Set one key in <root>/CONFIG/<mod>.ini IN PLACE, keeping every other line
 * (comments included) as it was, and update the jer_config cache. For files a
 * player documents by hand, where jer_config_set_*'s whole-file rewrite would
 * drop the comments. Returns 1 when written. (jer_config.c) */
int jer_config_set_line(const char* mod, const char* key, const char* value);

/* jer_update.c: non-zero while the update question is still ahead of the player
 * (check not yet decided, or its notes on screen). Startup prompts from the mod
 * store and the bake wait on it so the update prompt is always answered first. */
#ifdef __cplusplus
extern "C" {
#endif
int jer_update_pending(void);
#ifdef __cplusplus
}
#endif

/* Parsed JERICHO/CONFIG/modlist.ini state (module id + enabled flag, in
 * file order = load order). */
typedef struct JER_MODLIST_ITEM
{
	char id[40];
	int enabled;
} JER_MODLIST_ITEM;

typedef struct JER_MODLIST_STATE
{
	int count;
	JER_MODLIST_ITEM items[JER_MAX_MODULES];
} JER_MODLIST_STATE;

/*
 * One runtime module. Strings are OWNED buffers (filled from mod.toml by
 * the loader, then possibly overridden by the module's own
 * ctx->jer_register_module during activation) — never pointers into the
 * DLL image, so unloading/reloading a DLL can't leave dangling metadata.
 */
typedef struct JER_MODULE
{
	char id[40];
	char name[64];
	char version[16];
	char author[64];
	char description[128];
	char deps[128];
	char incompat[128];		/* mod.toml `incompatible`: mods this one cannot run BESIDE (comma list).
					 * A conflict is reported the same way a missing dependency is -- the
					 * declaring module is refused, and the reason names the other mod. */
	void* handle;			/* DLL/.so handle (NULL when not compiled) */
	JER_MODULE_ENTRY entry;	/* resolved entry point (NULL when not compiled) */
	int defaultEnabled;		/* mod.toml default-enabled (used when modlist omits) */
	int hidden;			/* mod.toml hidden = true: left out of the mod manager list */
	int enabled;			/* effective enable flag (modlist wins) */
	int activated;			/* entry ran this cycle */
	int metadataSet;		/* module registered metadata via ctx */
	int sdkVersion;			/* from ctx->jer_register_module */
	int interfaceVersion;	/* mod.toml `interface`: the SDK version this mod was BUILT
							 * against. 0 = the manifest does not say (old mods). Checked
							 * before activation so a mod from another build is refused
							 * with a reason instead of half-working. */
	int hostApiVersion;		/* mod.toml `host_api`: the JER_HOST_API generation the
							 * addon expects. 0 = pre-generation manifest (accepted);
							 * a value newer than JER_HOST_API_GENERATION is refused
							 * before its entry can dereference a missing function. */
	int valid;				/* passes SDK + dependency validation */
	char refusal[96];		/* WHY valid==0, in player-facing words - empty when fine.
					 * This is what the notice and the Mods screen say, so a
					 * refusal is legible from the menu rather than only in the
					 * log (where it used to be, and nobody reads the log). */
	int enabledFromModlist;	/* 1 = modlist.ini decided, 0 = mod.toml default */
	int isDllAddon;			/* mod.toml declares runtime = "dll" (loaded, not compiled in) */
	int fromLoader;			/* found by the MODS/ scan (not the compiled-in registry): its
					 * binary is opened by jer_loader_load_binary once the module is
					 * known to be enabled, never during the scan (#4) */
} JER_MODULE;

/* ------------------------------------------------------------------ */
/* Loader (jer_loader.c)                                               */
/* ------------------------------------------------------------------ */

/*
 * Scan <root>/MODS and fill table (up to max entries) with every installed
 * module. Metadata comes from each mod.toml; NO binary is opened here, so
 * entry/handle stay NULL until jer_loader_load_binary (a disabled module's
 * DLL is never mapped into the process). Returns the number of modules.
 */
int jer_loader_scan(const char* rootDir, JER_MODULE* table, int max);

/* Open a scanned module's <id>.dll(.so) and resolve its entry symbol. Only for
 * modules from jer_loader_scan; call it once the module is known to run.
 * Returns 1 when m->entry is set. */
int jer_loader_load_binary(const char* rootDir, JER_MODULE* m);

/* The `dependencies` a compiled-in (deep) module declares in its own mod.toml. The
 * generated registry cannot carry them, so without this a deep module's manifest was
 * never read and its dependency check could never fire. Returns 1 when a list was
 * found. */
/* name/version/author from the module's own mod.toml (see jer_loader_read_meta) */
int jer_loader_read_meta(const char* rootDir, const char* id,
	char* name, int nameMax, char* version, int versionMax, char* author, int authorMax);
int jer_loader_read_deps(const char* rootDir, const char* id, char* out, int max);

/* The same, for `incompatible`. Read from the manifest for every module, deep or
 * DLL, so no exported signature has to change to carry it. Returns 1 when a list
 * was found. */
int jer_loader_read_incompat(const char* rootDir, const char* id, char* out, int max);

/* Unload every loaded binary (FreeLibrary/dlclose). Call before rescan. */
void jer_loader_unload(JER_MODULE* table, int count);

/* ------------------------------------------------------------------ */
/* Manager (jer_manager.c)                                             */
/* ------------------------------------------------------------------ */

/*
 * Read <root>/CONFIG/modlist.ini into st. Returns 0 on success (a missing
 * file yields an empty state, i.e. "everything enabled by default"). Returns
 * -1 on a parse error.
 */
int jer_manager_read(const char* rootDir, JER_MODLIST_STATE* st);

/* Write st out to <root>/CONFIG/modlist.ini. Returns 0 on success. */
int jer_manager_write(const char* rootDir, const JER_MODLIST_STATE* st);

#endif /* JERICHO_JER_INTERNAL_H */
