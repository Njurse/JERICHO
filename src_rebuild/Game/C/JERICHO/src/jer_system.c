/*
 * jer_system.c — JERICHO runtime: module table + activation, hook registry,
 * dispatch, override slots, logging.
 *
 * Compiled into the game. Modules are NOT compiled in anymore: the loader
 * (jer_loader.c) scans JERICHO/MODS at runtime, loads each compiled
 * <id>.dll/.so and fills the module table. This file drives them: read
 * JERICHO/CONFIG/modlist.ini (status + load order), activate the enabled
 * modules just-in-time at boot, fire JER_EVENT_BOOT, and dispatch every
 * event the engine fires. Adding a mod = drop folder + compiled binary;
 * no exe rebuild.
 */
#include "jericho.h"
#include "jer_host_api.h"
#include "jer_internal.h"
#include "jer_required_mods.h"	/* compile-time: the required mods must be fetched */
#include "jer_config.h"
#include "jer_pause_menu.h"
#include "jer_frontend.h"
#include "jer_screen.h"
#include "jer_console.h"	/* jer_console_log: mod conflicts print to the console */
#include "jer_modstore.h"	/* the mod store: init before the module scan (see jer_init) */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>	/* GetTickCount: the notice timer */
#else
#include <time.h>	/* clock_gettime: the notice timer */
#endif

#define JER_MAX_HANDLERS 256

/* Generated registry — compiled-in modules (deep mods, auto-scanned by
 * premake). The registry TU is C++-compiled and wraps its definitions in
 * extern "C", so these declarations must match. The runtime merges these
 * with the loader's runtime DLL addons below. */
#if defined(__cplusplus)
extern "C" {
#endif
extern const JER_REGISTRY_ENTRY jer_registry_modules[];
extern const int jer_registry_module_count;
#if defined(__cplusplus)
}
#endif

typedef struct JER_HANDLER
{
	int event;
	JER_HOOK_FN fn;
	void* userdata;
	int priority;
	JER_MODULE* module;	/* owning module (NULL = engine-side handler) */
} JER_HANDLER;

static JER_HANDLER gHandlers[JER_MAX_HANDLERS];
static int gHandlerCount;
static int gHandlerOverflowLogged;	/* table-full drop already logged this pass */

/* Hooks registered while a fire is running are queued here and inserted once
 * the outermost jerCtxFire returns (inserting in place would shift gHandlers[]
 * under the dispatch loop). */
#define JER_MAX_PENDING 32
static JER_HANDLER gPending[JER_MAX_PENDING];
static int gPendingCount;
static int gFireDepth;
static JER_MODULE gModules[JER_MAX_MODULES];
static int gModuleCount;

/* Set by jer_disable_all_modules() before jer_init: hard override that wins
 * over both modlist.ini and every mod.toml default-enabled flag. */
static int gDisableAllModules = 0;

/* Per-module hard overrides (jer_force_module), same rules: they outrank
 * modlist.ini and default-enabled, and gDisableAllModules outranks them. */
/* 40: a server's addon offer (jer_joinmods) can force one per mod a server runs
 * (MP_MAX_MODS = 32), and the debug flags (-testmode, -mod) take a few more. */
#define JER_MAX_FORCED 40
static struct { char id[32]; int enabled; } gForcedModules[JER_MAX_FORCED];
static int gForcedCount = 0;

// [D] [T]
static int jerModuleForced(const char* id)
{
	int i;

	for (i = 0; i < gForcedCount; i++)
	{
		if (strcmp(gForcedModules[i].id, id) == 0)
			return i;
	}

	return -1;
}
static JER_MODULE* gCurrentModule;	/* module whose entry is running */
static void* gOverrideSlots[JER_OVERRIDE_SLOT_COUNT];
static JER_MODULE* gOverrideOwner[JER_OVERRIDE_SLOT_COUNT];	/* who installed each slot (NULL = engine) */
static JERICHO_CONTEXT gCtx;
static int gCtxBuilt;
static void (*gLogger)(const char* msg);
static char gJerichoRoot[512];		/* central JERICHO folder passed to jer_init */
static const char* gLoadOrder[JER_MAX_MODULES];	/* effective load order */
static int gLoadOrderCount;

/* ------------------------------------------------------------------ */
/* Internal helpers                                                    */
/* ------------------------------------------------------------------ */

static void jerEmit(const char* msg)
{
	if (gLogger != NULL)
		gLogger(msg);
	else
		printf("%s", msg);
}

static void jerLog(const char* fmt, ...)
{
	char buf[512];
	va_list va;

	va_start(va, fmt);
	vsnprintf(buf, sizeof(buf), fmt, va);
	va_end(va);

	buf[sizeof(buf) - 1] = 0;
	jerEmit(buf);
}

/* ------------------------------------------------------------------ */
/* Error toasts                                                        */
/*                                                                     */
/* A short-lived, gentle-red notice on the LEFT of the screen, for     */
/* things the player needs to be told about: bad command-line          */
/* arguments (raised by the engine) or anything a module wants to      */
/* report -- "could not join server", "connection to the server        */
/* lost", ...  Anyone can raise one: jer_error("...").                 */
/*                                                                     */
/* Timing uses the frame counter (the engine fires JER_EVENT_FRAME     */
/* every frame, frontend and in game), so there is no clock            */
/* dependency.                                                         */
/* ------------------------------------------------------------------ */
#define JER_ERROR_MAX		8	/* a long message WRAPS into several slots, so leave
					 * room for a wrapped one plus older notices */
#define JER_ERROR_TEXT		96
#define JER_ERROR_WRAP		34	/* characters that fit on one notice row -- both draw
					 * sites print ONE entry per line (x=32 in the frontend,
					 * x=8 in game), so a longer line was clipped at the edge */
#define JER_ERROR_MS		5000	/* on screen for 5 s of WALL time */

typedef struct JER_ERROR_MSG
{
	char text[JER_ERROR_TEXT];
	int  untilFrame;		/* 0 = empty slot, else live */
	unsigned shownMs;		/* when a draw site first asked for it, 0 = not yet */
} JER_ERROR_MSG;

/* Monotonic milliseconds. Notices used to age by JER_EVENT_FRAME count (150 =
 * "~5 s at 30 Hz"), but the frontend ticks at its own rate, so a boot-time notice
 * such as "invalid command line argument" sat there far longer. The clock starts
 * when a notice is first DRAWN, so one raised during the intro is still seen. */
static unsigned jerErrorNowMs(void)
{
#ifdef _WIN32
	return (unsigned)GetTickCount();
#else
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (unsigned)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000);
#endif
}

/* live and (once shown) younger than JER_ERROR_MS; starts the clock on first ask */
static int jerErrorLive(JER_ERROR_MSG* e)
{
	unsigned now;

	if (e->untilFrame == 0)
		return 0;
	now = jerErrorNowMs();
	if (now == 0)
		now = 1;
	if (e->shownMs == 0)
		e->shownMs = now;
	if (now - e->shownMs >= JER_ERROR_MS)
	{
		e->untilFrame = 0;
		return 0;
	}
	return 1;
}

static JER_ERROR_MSG gJerErrors[JER_ERROR_MAX];
static int gJerErrorNext;

/* Push ONE already-wrapped line as its own notice. The engine's draw loops
 * stack live notices (+k*18 in the frontend, +k*12 in game), so a message that
 * occupies several slots is drawn as several rows -- that is the wrap. */
static void jerErrorEmitLine(const char* s, int n)
{
	int slot = gJerErrorNext % JER_ERROR_MAX;

	if (n > JER_ERROR_TEXT - 1)
		n = JER_ERROR_TEXT - 1;

	if (n > 0)
		memcpy(gJerErrors[slot].text, s, (size_t)n);

	gJerErrors[slot].text[n] = 0;
	gJerErrors[slot].untilFrame = 1;
	gJerErrors[slot].shownMs = 0;
	gJerErrorNext = (slot + 1) % JER_ERROR_MAX;
}

int jer_error(const char* fmt, ...)
{
	va_list va;
	char buf[JER_ERROR_TEXT * 2];
	int len, pos, lines;

	if (fmt == NULL)
		return 0;

	va_start(va, fmt);
	vsnprintf(buf, sizeof(buf), fmt, va);
	va_end(va);

	buf[sizeof(buf) - 1] = 0;

	/* the LOG stays the whole message, on one line */
	jerLog("[error] %s\n", buf);

	len = (int)strlen(buf);

	if (len == 0)
	{
		jerErrorEmitLine("", 0);
		return 1;
	}

	/* WRAP: break at the last space in the window so words stay whole, and
	 * hard-break at the window width when there is no usable space (a long
	 * address like "192.168.50.239:1400" must still wrap, not be clipped). */
	for (pos = 0, lines = 0; pos < len && lines < JER_ERROR_MAX; lines++)
	{
		int take = len - pos;

		if (take > JER_ERROR_WRAP)
		{
			int cut = JER_ERROR_WRAP;

			/* only accept a space in the latter half: breaking at a space
			 * near the start would emit a near-empty line */
			while (cut > JER_ERROR_WRAP / 2 && buf[pos + cut] != ' ')
				cut--;

			take = (cut > JER_ERROR_WRAP / 2) ? cut : JER_ERROR_WRAP;
		}

		if (take <= 0)
			take = 1;

		jerErrorEmitLine(buf + pos, take);

		pos += take;

		while (pos < len && buf[pos] == ' ')	/* drop the space we broke at */
			pos++;
	}

	return 1;
}

/* Drop every live notice. The mod loader raises notices at boot and again on
 * each modlist reload, so a conflict the player has since fixed otherwise sat
 * on the screen until it aged out on its own. */
void jer_error_clear(void)
{
	memset(gJerErrors, 0, sizeof(gJerErrors));
	gJerErrorNext = 0;
}

/* The DRAWING lives in the engine (pres.h needs the full PSX type preamble,
 * which this translation unit does not have) -- it asks for the live messages
 * here and prints them itself. */
int jer_error_count(void)
{
	int n = 0, i;

	for (i = 0; i < JER_ERROR_MAX; i++)
	{
		if (jerErrorLive(&gJerErrors[i]))
			n++;
	}

	return n;
}

/* Text of the i-th live message (oldest first), or NULL. */
const char* jer_error_at(int index)
{
	int seen = 0, i;

	for (i = 0; i < JER_ERROR_MAX; i++)
	{
		int idx = (gJerErrorNext + i) % JER_ERROR_MAX;

		if (!jerErrorLive(&gJerErrors[idx]))
			continue;

		if (seen++ == index)
			return gJerErrors[idx].text;
	}

	return NULL;
}


static JER_MODULE* jerFindModule(const char* id)
{
	int i;

	for (i = 0; i < gModuleCount; i++)
	{
		if (gModules[i].id[0] != 0 && strcmp(gModules[i].id, id) == 0)
			return &gModules[i];
	}

	return NULL;
}

/* Release mods that are not join requirements. They load after
 * jerCoreOrder and before store addons and data packs. bake stays out of
 * jerCoreOrder: that list force-enables and fail-closes, and a client must
 * be able to join with bake disabled. crumple ships in the release set and
 * stays togglable. Same prefix as JERICHO_TABLE_ORDER in premake5.lua. */
static const char* const jerSuiteAfterCore[] = { "bake", "crumple" };

static int jerSuiteAfterCoreCount(void)
{
	return (int)(sizeof(jerSuiteAfterCore) / sizeof(jerSuiteAfterCore[0]));
}

static int jerIsSuiteAfterCore(const char* id)
{
	int i;

	if (id == NULL)
		return 0;

	for (i = 0; i < jerSuiteAfterCoreCount(); i++)
	{
		if (strcmp(jerSuiteAfterCore[i], id) == 0)
			return 1;
	}

	return 0;
}

/* Pull one installed id to `dest`, shifting the modules in between up by
 * one so their relative order survives. Returns the next dest. A missing
 * id leaves dest unchanged. */
static int jerMoveIdTo(int dest, const char* id)
{
	int i;

	if (id == NULL || dest < 0 || dest >= gModuleCount)
		return dest;

	for (i = dest; i < gModuleCount; i++)
	{
		JER_MODULE tmp;

		if (gModules[i].id[0] == 0 || strcmp(gModules[i].id, id) != 0)
			continue;

		if (i != dest)
		{
			tmp = gModules[i];
			memmove(&gModules[dest + 1], &gModules[dest],
				(size_t)(i - dest) * sizeof(gModules[0]));
			gModules[dest] = tmp;
		}

		return dest + 1;
	}

	return dest;
}

/* The registry is alphabetical (jericho_scan_mods sorts folder names) and
 * the DLL/data-pack scan is directory order, appended after every compiled
 * module. That left pedhacks and mp at the end of the release table
 * (carhacks, crumple, mp, pedhacks) and a runtime addon such as bake after
 * the optional compiled mods. Missing ids are skipped. Nothing here
 * force-enables or fail-closes; jerActivateModules still does that, and
 * only for jerCoreOrder. */
static void jerPlaceSuiteFirst(void)
{
	int dest = 0;
	int c;

	for (c = 0; c < jer_manager_core_count(); c++)
		dest = jerMoveIdTo(dest, jer_manager_core_id(c));

	for (c = 0; c < jerSuiteAfterCoreCount(); c++)
		dest = jerMoveIdTo(dest, jerSuiteAfterCore[c]);
}

/* (Re)fill the module table: compiled-in modules from the generated
 * registry first, then runtime-loaded DLL addons from the loader that
 * aren't already compiled in. Called at boot and on manager reload.
 * The merged table is then pulled into suite order (see jerPlaceSuiteFirst)
 * so alphabetical registry order and folder scan order cannot put
 * pedhacks or mp after an optional addon. */
static void jerSnapshotModules(const char* rootDir)
{
	JER_MODULE loaded[JER_MAX_MODULES];
	int loadedCount;
	int i, j;

	jer_loader_unload(gModules, gModuleCount);
	gModuleCount = 0;

	/* 1) compiled-in modules (the game's registry — deep mods) */
	for (i = 0; i < jer_registry_module_count && gModuleCount < JER_MAX_MODULES; i++)
	{
		JER_MODULE* m = &gModules[gModuleCount];

		memset(m, 0, sizeof(*m));
		snprintf(m->id, sizeof(m->id), "%s", jer_registry_modules[i].id != NULL ? jer_registry_modules[i].id : "");
		snprintf(m->name, sizeof(m->name), "%s", m->id);
		m->entry = jer_registry_modules[i].entry;
		m->defaultEnabled = jer_registry_modules[i].defaultEnabled;
		m->valid = 1;

		/* The registry carries no manifest data, so the module's `dependencies` come
		 * from its own mod.toml. Nothing else read them: a deep module could declare
		 * what it needs and the check would still see an empty list. */
		jer_loader_read_deps(rootDir, m->id, m->deps, sizeof(m->deps));

		/* ...and the same for `incompatible`, which the registry cannot carry either. */
		jer_loader_read_incompat(rootDir, m->id, m->incompat, sizeof(m->incompat));

		/* ...and the manifest's name, version and author. Without this a deep mod
		 * reported its folder name as its name and "?" as its version, which left
		 * the store's SOURCE/version columns and any repo comparison blind. */
		jer_loader_read_meta(rootDir, m->id, m->name, sizeof(m->name),
			m->version, sizeof(m->version), m->author, sizeof(m->author));

		gModuleCount++;
	}

	/* 2) runtime DLL addons not already compiled in */
	loadedCount = jer_loader_scan(rootDir, loaded, JER_MAX_MODULES);

	for (i = 0; i < loadedCount && gModuleCount < JER_MAX_MODULES; i++)
	{
		int dup = 0;

		for (j = 0; j < gModuleCount; j++)
		{
			if (strcmp(gModules[j].id, loaded[i].id) == 0)
			{
				dup = 1;
				break;
			}
		}

		if (dup)
		{
			/* already compiled in — drop the loader copy (and its handle) */
			jer_loader_unload(&loaded[i], 1);
			continue;
		}

		gModules[gModuleCount++] = loaded[i];
	}

	jerPlaceSuiteFirst();
}

/* ------------------------------------------------------------------ */
/* MOD_CONTEXT function pointers (called by modules)                   */
/* ------------------------------------------------------------------ */

/* Insert one handler keeping (event, priority) order -- lower priority runs
 * first, equal priorities keep registration order. */
static void jerInsertHandler(int event, JER_HOOK_FN fn, void* userdata, int priority, JER_MODULE* owner)
{
	int i;

	if (gHandlerCount >= JER_MAX_HANDLERS)
	{
		/* Used to return silently: the module simply never saw the event. Say
		 * so once per activation pass, naming who lost the hook. */
		if (!gHandlerOverflowLogged)
		{
			jerLog("[jericho] handler table full (%d): dropped hook for event %d from '%s' "
				"(further drops this pass are not logged)\n",
				JER_MAX_HANDLERS, event, owner != NULL ? owner->id : "engine");
			gHandlerOverflowLogged = 1;
		}
		return;
	}

	for (i = gHandlerCount; i > 0; i--)
	{
		if (gHandlers[i - 1].event < event ||
			(gHandlers[i - 1].event == event && gHandlers[i - 1].priority <= priority))
		{
			break;
		}

		gHandlers[i] = gHandlers[i - 1];
	}

	gHandlers[i].event = event;
	gHandlers[i].fn = fn;
	gHandlers[i].userdata = userdata;
	gHandlers[i].priority = priority;
	gHandlers[i].module = owner;
	gHandlerCount++;
}

/* Add the hooks queued while a fire was running (see jerCtxRegisterHook). */
static void jerFlushPendingHandlers(void)
{
	int i;

	for (i = 0; i < gPendingCount; i++)
	{
		jerInsertHandler(gPending[i].event, gPending[i].fn, gPending[i].userdata,
			gPending[i].priority, gPending[i].module);
	}

	gPendingCount = 0;
}

static void jerCtxRegisterHook(JERICHO_CONTEXT* ctx, int event, JER_HOOK_FN fn, void* userdata, int priority)
{
	(void)ctx;

	if (fn == NULL)
		return;

	/* A handler that registers a hook while jerCtxFire walks gHandlers[] would
	 * shift entries under the loop (insertion sort), so a handler could run twice
	 * or be skipped. Queue it and add it when the outermost fire returns. */
	if (gFireDepth > 0)
	{
		if (gPendingCount >= JER_MAX_PENDING)
		{
			jerLog("[jericho] %d hooks registered during dispatch: dropped hook for event %d from '%s'\n",
				JER_MAX_PENDING, event, gCurrentModule != NULL ? gCurrentModule->id : "engine");
			return;
		}

		gPending[gPendingCount].event = event;
		gPending[gPendingCount].fn = fn;
		gPending[gPendingCount].userdata = userdata;
		gPending[gPendingCount].priority = priority;
		gPending[gPendingCount].module = gCurrentModule;
		gPendingCount++;
		return;
	}

	jerInsertHandler(event, fn, userdata, priority, gCurrentModule);
}

static int jerCtxFire(JERICHO_CONTEXT* ctx, int event, void* args)
{
	int result = JER_RESULT_CONTINUE;
	int i;

	(void)ctx;

	gFireDepth++;

	for (i = 0; i < gHandlerCount; i++)
	{
		if (gHandlers[i].event != event)
			continue;

		/* skip handlers owned by modules that failed validation */
		if (gHandlers[i].module != NULL && !gHandlers[i].module->valid)
			continue;

		result = gHandlers[i].fn(gHandlers[i].userdata, args);

		if (result == JER_RESULT_STOP)
			break;
	}

	if (--gFireDepth == 0 && gPendingCount > 0)
		jerFlushPendingHandlers();

	return result;
}

static void jerCtxOverride(JERICHO_CONTEXT* ctx, int slot, void* fn)
{
	(void)ctx;

	if (slot < 0 || slot >= JER_OVERRIDE_SLOT_COUNT)
		return;

	gOverrideSlots[slot] = fn;
	gOverrideOwner[slot] = gCurrentModule;
}

/* A module refused AFTER its entry ran (SDK mismatch, missing dependency,
 * incompatibility) has its hooks skipped at dispatch, but override slots are
 * read straight by the engine (jer_get_override), so they have to be taken
 * back explicitly (#3). Clearing only the slots it still owns leaves an
 * earlier module's value alone if a later valid module overwrote it. */
static void jerDropRefusedOverrides(void)
{
	int s;

	for (s = 0; s < JER_OVERRIDE_SLOT_COUNT; s++)
	{
		JER_MODULE* owner = gOverrideOwner[s];

		if (owner == NULL || owner->valid)
			continue;

		jerLog("[jericho] override slot %d dropped: \"%s\" was refused\n", s, owner->id);
		gOverrideSlots[s] = NULL;
		gOverrideOwner[s] = NULL;
	}
}

/* The manifest checks that need nothing from the module's own code, so they
 * run BEFORE its entry (#3): a mod built for another interface or a newer host
 * API table must not get to install hooks or override slots at all. */
static int jerManifestRefused(JER_MODULE* m)
{
	if (m->interfaceVersion != 0 && m->interfaceVersion != JERICHO_SDK_VERSION)
	{
		snprintf(m->refusal, sizeof(m->refusal),
			"%s was built for JERICHO interface v%d; this build is v%d. Reinstall or update the mod.",
			m->name[0] != 0 ? m->name : m->id, m->interfaceVersion, JERICHO_SDK_VERSION);

		jerLog("[jericho] module \"%s\" declares interface v%d but host is v%d - DISABLED\n",
			m->id, m->interfaceVersion, JERICHO_SDK_VERSION);

		jer_console_log("%s", m->refusal);
		m->valid = 0;
		return 1;
	}

	/* A runtime addon built against a newer host table must be refused
	 * BEFORE its entry runs: the subtable-size check in jerHostApiGet()
	 * then returns NULL instead of allowing a read past the host's table. */
	if (m->hostApiVersion > (int)JER_HOST_API_GENERATION)
	{
		snprintf(m->refusal, sizeof(m->refusal),
			"%s needs host API v%d; this build has v%d. Update JERICHO or install an older mod.",
			m->name[0] != 0 ? m->name : m->id, m->hostApiVersion,
			(int)JER_HOST_API_GENERATION);

		jerLog("[jericho] module \"%s\" needs host API v%d but host is v%d - DISABLED\n",
			m->id, m->hostApiVersion, (int)JER_HOST_API_GENERATION);

		jer_console_log("%s", m->refusal);
		m->valid = 0;
		return 1;
	}

	return 0;
}

/* the global (non-context) logger: same body as jerCtxLog, used by legacy
 * module code that predates the context API -- delegate to keep one copy */
static void jerLogV(const char* fmt, va_list va)
{
	char buf[512];

	vsnprintf(buf, sizeof(buf), fmt, va);
	buf[sizeof(buf) - 1] = 0;
	jerEmit(buf);
}

static void jerCtxLog(JERICHO_CONTEXT* ctx, const char* fmt, ...)
{
	va_list va;

	(void)ctx;

	va_start(va, fmt);
	jerLogV(fmt, va);
	va_end(va);
}

static void jerCtxRegisterModule(JERICHO_CONTEXT* ctx,
	const char* id, const char* name, const char* version,
	const char* author, const char* description, const char* deps,
	int sdkVersion)
{
	JER_MODULE* m;

	(void)ctx;

	m = jerFindModule(id);

	if (m == NULL)
	{
		jerLog("[jericho] warning: module \"%s\" registered itself but is not in the runtime table\n", id);
		return;
	}

	/* copy into the owned buffers: the strings live in the DLL image and
	 * would dangle after a reload unloads the binary */
	if (name != NULL)
		snprintf(m->name, sizeof(m->name), "%s", name);

	if (version != NULL)
		snprintf(m->version, sizeof(m->version), "%s", version);

	if (author != NULL)
		snprintf(m->author, sizeof(m->author), "%s", author);

	/* ...and then the MANIFEST wins for all three, exactly as it does for
	 * dependencies just below. A module that hardcodes "0.1.0" in its entry used to
	 * shadow the version it actually ships as -- mp's mod.toml said 0.12.0 while the
	 * module table, the inventory and the mod store's SOURCE column all said 0.1.0.
	 * mod.toml is the record; the registration call is the fallback. */
	jer_loader_read_meta(jer_root_dir(), id, m->name, sizeof(m->name),
		m->version, sizeof(m->version), m->author, sizeof(m->author));

	if (description != NULL)
		snprintf(m->description, sizeof(m->description), "%s", description);

	/* mod.toml's `dependencies` WINS. The loader read it before the module ever
	 * registered, and this used to copy unconditionally - so a module that declares
	 * its needs in mod.toml and passes "" here (the usual case) had them wiped the
	 * moment it registered. That is why the dependency check below never fired for
	 * anything: by the time it ran, every module looked dependency-free. The
	 * argument is the module's own compile-time declaration and is only used when
	 * the manifest is silent. */
	if (deps != NULL && deps[0] != 0)
		snprintf(m->deps, sizeof(m->deps), "%s", deps);

	m->sdkVersion = sdkVersion;
	m->metadataSet = 1;
}

/* ------------------------------------------------------------------ */
/* Boot inventory                                                      */
/* ------------------------------------------------------------------ */

/* Human-readable names for the engine-defined events (diagnostics). */
static const char* jerEventName(int event)
{
	switch (event)
	{
	case JER_EVENT_BOOT:			return "BOOT";
	case JER_EVENT_FRAME:			return "FRAME";
	case JER_EVENT_PRE_SIM:			return "PRE_SIM";
	case JER_EVENT_INIT:			return "INIT";
	case JER_EVENT_COLLISION:		return "COLLISION";
	case JER_EVENT_DENT_PASS:		return "DENT_PASS";
	case JER_EVENT_RESET_CAR:		return "RESET_CAR";
	case JER_EVENT_DEBUG_TICK:		return "DEBUG_TICK";
	case JER_EVENT_GET_WHEEL_BEND:	return "GET_WHEEL_BEND";
	case JER_EVENT_GET_WHEEL_DAMAGE:return "GET_WHEEL_DAMAGE";
	case JER_EVENT_GET_IMPACT_INFO:	return "GET_IMPACT_INFO";
	case JER_EVENT_GET_WHEEL_PARAMS:return "GET_WHEEL_PARAMS";
	case JER_EVENT_GET_BUDDHA:		return "GET_BUDDHA";
	case JER_EVENT_DRAW_WHEEL:		return "DRAW_WHEEL";
	case JER_EVENT_PAUSE_MENU:		return "PAUSE_MENU";
	case JER_EVENT_DRAW_OVERLAY:	return "DRAW_OVERLAY";
	case JER_EVENT_CAMERA:			return "CAMERA";
	case JER_EVENT_GAME_START:		return "GAME_START";
	case JER_EVENT_CAMERA_LOOK:		return "CAMERA_LOOK";
	case JER_EVENT_PED_INPUT:		return "PED_INPUT";
	case JER_EVENT_PED_MOVE:		return "PED_MOVE";
	case JER_EVENT_PED_POSE:		return "PED_POSE";
	case JER_EVENT_FRONTEND:		return "FRONTEND";
	case JER_EVENT_PED_SKELETON:	return "PED_SKELETON";
	case JER_EVENT_PED_DRAW:		return "PED_DRAW";
	case JER_EVENT_SHUTDOWN:		return "SHUTDOWN";
	case JER_EVENT_LEVEL_LAUNCH:	return "LEVEL_LAUNCH";
	case JER_EVENT_DRAW_WORLD:		return "DRAW_WORLD";
	case JER_EVENT_GET_DAMAGE_SCALE:	return "GET_DAMAGE_SCALE";
	case JER_EVENT_CAR_AVAILABILITY:	return "CAR_AVAILABILITY";
	case JER_EVENT_CAR_DATA_SOURCE:		return "CAR_DATA_SOURCE";
	case JER_EVENT_CAR_VS_CAR:	return "CAR_VS_CAR";
	case JER_EVENT_DRAW_MAP:	return "DRAW_MAP";
	case JER_EVENT_EXPLOSION_SPAWN:	return "EXPLOSION_SPAWN";
	case JER_EVENT_EXPLOSION_DRAW:	return "EXPLOSION_DRAW";
	case JER_EVENT_EXPLOSION_COLLIDE:return "EXPLOSION_COLLIDE";
	case JER_EVENT_GET_PHYSICS_PARAMS:	return "GET_PHYSICS_PARAMS";
	case JER_EVENT_CAR_PAD:			return "CAR_PAD";
	case JER_EVENT_CAR_ENGINE:		return "CAR_ENGINE";
	case JER_EVENT_CAR_FRICTION:	return "CAR_FRICTION";
	case JER_EVENT_CAR_STEP:		return "CAR_STEP";
	case JER_EVENT_CAR_TORQUE:		return "CAR_TORQUE";
	case JER_EVENT_CAR_DRAW:		return "CAR_DRAW";
	case JER_EVENT_CAR_DRAW_COLOR:	return "CAR_DRAW_COLOR";
	case JER_EVENT_GET_WALL_RESTITUTION:	return "GET_WALL_RESTITUTION";
	case JER_EVENT_CAR_GEARBOX:		return "CAR_GEARBOX";
	case JER_EVENT_CAR_ENGINE_SOUND:	return "CAR_ENGINE_SOUND";
	case JER_EVENT_CAR_REVS:		return "CAR_REVS";
	case JER_EVENT_MP_FRONTEND:		return "MP_FRONTEND";
	case JER_EVENT_NET_INPUT:		return "NET_INPUT";
	case JER_EVENT_NET_CAR_STATE:	return "NET_CAR_STATE";
	case JER_EVENT_NET_PLAYERS:		return "NET_PLAYERS";
	case JER_EVENT_NET_RECV:		return "NET_RECV";
	case JER_EVENT_NET_SPAWN:		return "NET_SPAWN";
	case JER_EVENT_CMDLINE:			return "CMDLINE";
	case JER_EVENT_FRONTEND_MAIN_MENU:	return "FRONTEND_MAIN_MENU";
	case JER_EVENT_FRONTEND_ENTERED:	return "FRONTEND_ENTERED";
	case JER_EVENT_FRONTEND_IDLE:	return "FRONTEND_IDLE";
	case JER_EVENT_CAR_PEER_DRAW:	return "CAR_PEER_DRAW";
	case JER_EVENT_CAR_DAMAGE_FX:	return "CAR_DAMAGE_FX";
	case JER_EVENT_GET_UPSIDE_DOWN_FRAMES:	return "GET_UPSIDE_DOWN_FRAMES";
	case JER_EVENT_GET_DEATH_HELD:	return "GET_DEATH_HELD";
	case JER_EVENT_GET_SNOW_TINT:	return "GET_SNOW_TINT";
	case JER_EVENT_TYRE_FX:	return "TYRE_FX";
	default:
		if (event >= JER_EVENT_MODULE_CUSTOM)
		{
			static char customName[24];

			snprintf(customName, sizeof(customName), "CUSTOM(%d)", event);
			return customName;
		}

		return "UNKNOWN";
	}
}

/*
 * Emit the boot diagnostics: one line per compiled-in module (state + reason)
 * and one per registered hook handler. Re-emitted whenever modules are
 * (re)activated, so a manager reload also re-reports what is actually live.
 */
static void jerLogInventory(void)
{
	int i;

	jerLog("[jericho] --- module inventory (%d loaded) ---\n", gModuleCount);

	for (i = 0; i < gModuleCount; i++)
	{
		JER_MODULE* m = &gModules[i];
		const char* state;
		const char* src;

		if (!m->enabled)
			state = "disabled";
		else if (!m->activated)
			state = "not-activated";
		else if (!m->valid)
			state = "INVALID";
		else
			state = "active";

		/* where the enable decision came from: this is what makes a silently
		 * default-enabled module visible (modlist.ini never mentioned it). */
		if (gDisableAllModules)
			src = "nomods";
		else if (gForcedCount > 0 && jerModuleForced(m->id) >= 0)
			src = "forced";
		else if (m->enabledFromModlist)
			src = "modlist";
		else
			src = "default";

		jerLog("[jericho]   %-10s v%-6s enabled=%d src=%-7s state=%-14s author=\"%s\" deps=\"%s\"\n",
			m->id,
			m->version[0] != 0 ? m->version : "?",
			m->enabled,
			src,
			state,
			m->author[0] != 0 ? m->author : "?",
			m->deps[0] != 0 ? m->deps : "-");
	}

	jerLog("[jericho] --- hook inventory (%d handler(s)) ---\n", gHandlerCount);

	for (i = 0; i < gHandlerCount; i++)
	{
		JER_HANDLER* h = &gHandlers[i];

		jerLog("[jericho]   event=%-20s module=%-10s priority=%d\n",
			jerEventName(h->event),
			h->module != NULL ? h->module->id : "(engine)",
			h->priority);
	}
}

/* ------------------------------------------------------------------ */
/* Activation                                                          */
/* ------------------------------------------------------------------ */

static void jerActivateModules(const char* rootDir)
{
	JER_MODLIST_STATE modlist;
	const char* order[JER_MAX_MODULES];
	int orderCount = 0;
	int active = 0;
	int complaints = 0;	/* refusals raised this pass (see the tail of the fn) */
	int coreMissing = 0;	/* a mandatory core addon had no entry */
	int i, j;

	/*
	 * Resolve the load order: modlist.ini entries first (in file order),
	 * then any modules not mentioned (enabled by default, in scan
	 * order). Modules listed with enabled=0 are skipped.
	 *
	 * THE CORE SUITE IS NORMALISED FIRST. carhacks, pedhacks and mp are one product
	 * (bake is optional tooling, not part of this list).
	 * (see jer_manager.c): they are mandatory and first. Rewriting the file here
	 * means the order survives a later hand edit, and the order the player sees in
	 * Options -> JERICHO is the order the engine actually uses.
	 */
	if (!gDisableAllModules)
	{
		int moved = jer_manager_normalize_core(rootDir);

		if (moved > 0)
			jerLog("[jericho] module order normalised: carhacks, pedhacks, mp, then bake, crumple\n");
	}

	if (jer_manager_read(rootDir, &modlist) != 0)
	{
		jerLog("[jericho] warning: could not read %s/%s/modlist.ini — defaulting to all-enabled\n", rootDir, JER_CONFIG_PATH);
		memset(&modlist, 0, sizeof(modlist));	/* error: treat as empty state */
	}

	/* module-provided pause menus / frontend menus / presentation screens
	 * re-register during activation: clear the registries first so a Mods-menu
	 * reload doesn't accumulate duplicates.
	 *
	 * The override slots are cleared for the same reason: a module that is
	 * disabled on reload would otherwise leave its handler installed, and the
	 * engine would keep calling a function whose module no longer runs. Every
	 * enabled module re-installs its slots in its entry. */
	memset(gOverrideSlots, 0, sizeof(gOverrideSlots));
	memset(gOverrideOwner, 0, sizeof(gOverrideOwner));
	jer_pause_menu_reset();
	jer_frontend_reset();
	jer_screen_reset();

	/* apply the modlist enable flags to the module table */
	for (i = 0; i < modlist.count; i++)
	{
		JER_MODULE* m = jerFindModule(modlist.items[i].id);

		if (m == NULL)
		{
			jerLog("[jericho] modlist references unknown module \"%s\" (not installed)\n", modlist.items[i].id);
			continue;
		}

		m->enabled = modlist.items[i].enabled;
		m->enabledFromModlist = 1;

		if (m->enabled && orderCount < JER_MAX_MODULES)
			order[orderCount++] = m->id;
	}

	/* unlisted modules default to their mod.toml defaultEnabled */
	for (i = 0; i < gModuleCount; i++)
	{
		int listed = 0;

		for (j = 0; j < modlist.count; j++)
		{
			if (gModules[i].id[0] != 0 && strcmp(gModules[i].id, modlist.items[j].id) == 0)
			{
				listed = 1;
				break;
			}
		}

		if (!listed && orderCount < JER_MAX_MODULES)
		{
			gModules[i].enabled = gModules[i].defaultEnabled;

			if (gModules[i].enabled)
				order[orderCount++] = gModules[i].id;
		}
	}

	/* hard override: -nomods / jer_disable_all_modules() beats both the
	 * modlist and every mod.toml default. The resolve log below still shows
	 * exactly which modules WOULD have run, so nothing stays hidden. */
	if (gDisableAllModules)
	{
		int wouldRun = 0;

		for (i = 0; i < gModuleCount; i++)
			wouldRun += gModules[i].enabled != 0;

		for (i = 0; i < gModuleCount; i++)
			gModules[i].enabled = 0;

		orderCount = 0;

		jerLog("[jericho] -nomods: %d module(s) force-disabled (modlist + mod.toml defaults ignored)\n", wouldRun);
	}
	else
	{
		/* per-module overrides (jer_force_module) - e.g. -testmode arming the
		 * testmode module without the player having enabled it. Applied here, so
		 * they change the enable decision itself, not just the log. */
		int f;

		for (f = 0; f < gForcedCount; f++)
		{
			for (i = 0; i < gModuleCount; i++)
			{
				int was;

				if (strcmp(gModules[i].id, gForcedModules[f].id) != 0)
					continue;

				was = gModules[i].enabled;
				gModules[i].enabled = gForcedModules[f].enabled;

				if (was != gModules[i].enabled)
				{
					jerLog("[jericho] %s: force-%s for this boot\n", gModules[i].id,
						gModules[i].enabled ? "ENABLED" : "disabled");

					/* a newly enabled module becomes an activation */
					if (gModules[i].enabled && orderCount < JER_MAX_MODULES)
						order[orderCount++] = gModules[i].id;
				}
			}
		}
	}

	/* Open DLL addons only now that the enable decision is made (#4): a module
	 * modlist.ini (or -nomods) switched off never has its binary mapped, so its
	 * DllMain and static initialisers do not run. Core modules are opened even
	 * when listed off, because the block below force-enables them. */
	if (!gDisableAllModules)
	{
		for (i = 0; i < gModuleCount; i++)
		{
			JER_MODULE* m = &gModules[i];
			int wanted = m->enabled;
			int c;

			if (!m->fromLoader || m->entry != NULL)
				continue;

			for (c = 0; !wanted && c < jer_manager_core_count(); c++)
			{
				const char* id = jer_manager_core_id(c);

				if (id != NULL && strcmp(id, m->id) == 0)
					wanted = 1;
			}

			if (wanted)
				jer_loader_load_binary(rootDir, m);
		}
	}

	/* MANDATORY CORE, FIRST IN LINE. The suite is enforced in memory as well as in
	 * modlist.ini: a release ships no modlist, and a player can hand-edit one. An
	 * installed core module is enabled whether or not the file said so, and it goes
	 * ahead of every optional module. A core module that is not installed is simply
	 * absent; it does not create a phantom entry. bake is optional tooling and is
	 * not part of this set. */
	if (!gDisableAllModules)
	{
		const char* ordered[JER_MAX_MODULES];
		int n = 0, c;

		for (c = 0; c < jer_manager_core_count(); c++)
		{
			const char* id = jer_manager_core_id(c);
			JER_MODULE* m = (id != NULL) ? jerFindModule(id) : NULL;

			if (m == NULL || m->entry == NULL)
			{
				/* The core suite (carhacks, pedhacks, mp) is mandatory. A release
				 * with a missing core DLL must not quietly run a partial suite;
				 * optional addons are refused below and the failure is named. */
				jerLog("[jericho] core module \"%s\" is missing or has no entry - optional addons will be refused\n",
					id != NULL ? id : "?");
				jer_console_log("JERICHO core addon %s is missing; optional addons are disabled.",
					id != NULL ? id : "?");
				coreMissing = 1;
				continue;
			}

			if (!m->enabled)
			{
				m->enabled = 1;
				jerLog("[jericho] core module \"%s\" is mandatory - enabled\n", m->id);
			}

			ordered[n++] = m->id;
		}

		/* bake and crumple stay optional (no force-enable, no fail-closed)
		 * but an enabled one still initializes before store addons and data
		 * packs. Alphabetical modlist/scan order had been leaving pedhacks
		 * and mp after those. */
		for (c = 0; c < jerSuiteAfterCoreCount(); c++)
		{
			for (i = 0; i < orderCount; i++)
			{
				if (strcmp(order[i], jerSuiteAfterCore[c]) == 0)
				{
					ordered[n++] = order[i];
					break;
				}
			}
		}

		for (i = 0; i < orderCount; i++)
		{
			int earlier = 0;

			for (c = 0; c < jer_manager_core_count(); c++)
			{
				const char* id = jer_manager_core_id(c);

				if (id != NULL && strcmp(order[i], id) == 0)
				{
					earlier = 1;
					break;
				}
			}

			if (!earlier && jerIsSuiteAfterCore(order[i]))
				earlier = 1;

			if (!earlier)
				ordered[n++] = order[i];
		}

		orderCount = n;

		for (i = 0; i < orderCount; i++)
			order[i] = ordered[i];
	}

	/* A duplicate modlist line used to put the same module in the order twice,
	 * which activated it twice: two pause-menu pages and two copies of every
	 * hook (the FULL TWIST duplicate). Deduplicate the final order, first
	 * occurrence wins, so the class is fixed whether the duplicate came from
	 * modlist.ini, a forced module, or the unlisted-default pass. */
	{
		int unique = 0;

		for (i = 0; i < orderCount; i++)
		{
			int duplicate = 0;

			for (j = 0; j < unique; j++)
			{
				if (strcmp(order[i], order[j]) == 0)
				{
					duplicate = 1;
					break;
				}
			}

			if (duplicate)
			{
				jerLog("[jericho] modlist: duplicate entry \"%s\" ignored\n", order[i]);
				continue;
			}

			order[unique++] = order[i];
		}

		orderCount = unique;
	}

	/* activate in order */
	for (i = 0; i < orderCount; i++)
	{
		JER_MODULE* m = jerFindModule(order[i]);

		if (m == NULL || !m->enabled)
			continue;

		if (m->entry == NULL)
		{
			jerLog("[jericho] \"%s\" enabled but no compiled binary found (compile it first)\n", order[i]);
			continue;
		}

		if (jerManifestRefused(m))
		{
			complaints++;
			continue;
		}

		jerLog("[jericho] activating \"%s\"\n", order[i]);
		gCurrentModule = m;
		m->entry(&gCtx);
		gCurrentModule = NULL;
		m->activated = 1;
		active++;
	}

	/* validate: SDK-version match + dependency resolution. Modules that
	 * fail are marked invalid; their handlers are skipped at dispatch and
	 * they are reported with a clear reason. */
	for (i = 0; i < gModuleCount; i++)
	{
		JER_MODULE* m = &gModules[i];

		if (!m->activated)
			continue;

		/* Fail closed when a core addon is missing: a partial core suite must
		 * not be papered over by optional addons whose contracts assume it. */
		if (coreMissing)
		{
			int isCore = 0;
			int c;

			for (c = 0; c < jer_manager_core_count(); c++)
			{
				const char* id = jer_manager_core_id(c);

				if (id != NULL && strcmp(id, m->id) == 0)
				{
					isCore = 1;
					break;
				}
			}

			if (!isCore)
			{
				snprintf(m->refusal, sizeof(m->refusal),
					"%s needs the JERICHO core suite, which is missing or incomplete.",
					m->name[0] != 0 ? m->name : m->id);
				jerLog("[jericho] module \"%s\" refused: core suite incomplete\n", m->id);
				jer_console_log("%s", m->refusal);
				complaints++;
				m->valid = 0;
				continue;
			}
		}

		if (m->sdkVersion != 0 && m->sdkVersion != JERICHO_SDK_VERSION)
		{
			snprintf(m->refusal, sizeof(m->refusal), "%s needs a newer JERICHO (it wants SDK v%d, this build is v%d).",
				m->name[0] != 0 ? m->name : m->id, m->sdkVersion, JERICHO_SDK_VERSION);

			jerLog("[jericho] module \"%s\" needs SDK v%d but host is v%d — DISABLED\n",
				m->id, m->sdkVersion, JERICHO_SDK_VERSION);

			/* A module that will not load (a conflict, a version mismatch or a
			 * missing dependency) is a modding-time problem, not something the
			 * player can act on mid-game, so it goes to the CONSOLE status stream;
			 * the reason also stays on the Mods screen, which is where it gets
			 * fixed. It used to be a screen toast that the next modlist reload
			 * re-popped. */
			jer_console_log("%s", m->refusal);
			complaints++;

			m->valid = 0;
			continue;
		}

		/* interface / host_api come from the manifest and are checked BEFORE
		 * the entry runs (jerManifestRefused), so a refused mod never got here. */

		if (m->deps[0] != 0)
		{
			char dep[40];
			char missingName[40];	/* WHICH dependency was missing, for the refusal */
			const char* p = m->deps;
			int missing = 0;

			missingName[0] = 0;

			while (*p != 0 && !missing)
			{
				const char* comma = strchr(p, ',');
				int len = comma != NULL ? (int)(comma - p) : (int)strlen(p);

				if (len > 0 && len < (int)sizeof(dep))
				{
					JER_MODULE* depModule;

					memcpy(dep, p, (size_t)len);
					dep[len] = 0;

					depModule = jerFindModule(dep);

					if (depModule == NULL || !depModule->enabled || !depModule->activated)
					{
						missing = 1;
						snprintf(missingName, sizeof(missingName), "%s", dep);
					}
				}

				p = comma != NULL ? comma + 1 : p + strlen(p);
			}

			if (missing)
			{
				snprintf(m->refusal, sizeof(m->refusal), "%s cannot load without %s.",
					m->name[0] != 0 ? m->name : m->id, missingName);

				jerLog("[jericho] module \"%s\" DISABLED: missing dependency (\"%s\")\n", m->id, m->deps);
				jer_console_log("%s", m->refusal);
				complaints++;

				m->valid = 0;
				continue;
			}
		}

		/* Incompatibility: this module declared mods it cannot run BESIDE. Refuse it --
		 * naming the other one -- when any of them is actually active, in exactly the
		 * way a missing dependency is refused above: the reason is player-facing (an
		 * error on the screen and a line on the Mods screen), not just a log line.
		 *
		 * One-sided on purpose. A module marks ITSELF incompatible with another, and
		 * it is the one that stands down: two mods that each declare the other both
		 * stand down, and each says why. Nothing is silently disabled by a third
		 * party's manifest. */
		if (m->incompat[0] != 0)
		{
			char other[40];
			char clashName[40];	/* WHICH conflicting mod was active, for the refusal */
			const char* p = m->incompat;
			int clash = 0;

			clashName[0] = 0;

			while (*p != 0 && !clash)
			{
				const char* comma = strchr(p, ',');
				int len = comma != NULL ? (int)(comma - p) : (int)strlen(p);

				if (len > 0 && len < (int)sizeof(other))
				{
					JER_MODULE* otherModule;

					memcpy(other, p, (size_t)len);
					other[len] = 0;

					/* Only an ACTIVE other module conflicts: one that is switched off,
					 * or itself refused, is not running beside us. */
					otherModule = jerFindModule(other);

					if (otherModule != NULL && otherModule != m && otherModule->enabled && otherModule->activated)
					{
						clash = 1;
						snprintf(clashName, sizeof(clashName), "%s",
							otherModule->name[0] != 0 ? otherModule->name : otherModule->id);
					}
				}

				p = comma != NULL ? comma + 1 : p + strlen(p);
			}

			if (clash)
			{
				snprintf(m->refusal, sizeof(m->refusal), "%s will not run with %s.",
					m->name[0] != 0 ? m->name : m->id, clashName);

				jerLog("[jericho] module \"%s\" DISABLED: incompatible with \"%s\"\n", m->id, m->incompat);
				jer_console_log("%s", m->refusal);
				complaints++;

				m->valid = 0;
				continue;
			}
		}
	}

	jerDropRefusedOverrides();

	jerLog("[jericho] %d module(s) active (SDK v%d)\n", active, JERICHO_SDK_VERSION);

	/* A pass that found nothing wrong drops any notice an earlier pass left on
	 * the screen: a mod conflict the player has just fixed should disappear
	 * when the Mods menu reloads, not sit there until it ages out. */
	if (complaints == 0)
		jer_error_clear();

	/* record the effective load order for the manager UI */
	gLoadOrderCount = 0;

	for (i = 0; i < orderCount && gLoadOrderCount < JER_MAX_MODULES; i++)
	{
		JER_MODULE* m = jerFindModule(order[i]);

		if (m != NULL && m->enabled)
			gLoadOrder[gLoadOrderCount++] = m->id;
	}

	/* boot diagnostics: what is built in, what is live, and which hooks
	 * are registered (re-emitted on manager reload too) */
	jerLogInventory();
}

/* ------------------------------------------------------------------ */
/* Public host-side API                                                */
/* ------------------------------------------------------------------ */

#ifdef __cplusplus
extern "C"
#endif
void jer_update_start(void);	/* jer_update.c */

void jer_init(const char* rootDir)
{
	if (!gCtxBuilt)
	{
		gCtx.sdkVersion = JERICHO_SDK_VERSION;
		gCtx.jer_register_hook = jerCtxRegisterHook;
		gCtx.jer_fire = jerCtxFire;
		gCtx.jer_override = jerCtxOverride;
		gCtx.jer_log = jerCtxLog;
		gCtx.jer_register_module = jerCtxRegisterModule;
		gCtxBuilt = 1;
	}

	if (rootDir != NULL)
	{
		snprintf(gJerichoRoot, sizeof(gJerichoRoot), "%s", rootDir);
	}
	else
	{
		gJerichoRoot[0] = 0;
	}

	/* The boot banner names the BUILD - the first thing to read when a player's
	 * log does not match the release they think they are running. It reports the
	 * app version, not the SDK ABI number: "v2" is not a JERICHO release, and
	 * reading it as one is exactly how a log gets mistaken for the wrong build.
	 * A release keeps it - the log is the only build record a player can send -
	 * so only the frontend's on-screen stamps are hidden there (see FEmain.c). */
	jerLog("== JERICHO " JERICHO_BUILD_INFO_FMT " == Just-in-Time Extensible Runtime Interface for Compiled Hooks & Overrides\n",
		JERICHO_BUILD_INFO_ARGS);

	/* persistent module config lives under <root>/CONFIG/ */
	jer_config_init(rootDir);

	/* the mod store: its own config, its records, and the cached repo index.
	 * BEFORE jerSnapshotModules, deliberately -- a mod the store was asked to
	 * remove (or one a core update replaced) must be settled before the loader
	 * looks at MODS/, or this boot would load a half-removed folder. */
	jer_modstore_init(rootDir);

	/* the update check: spawns one curl and returns at once (jer_update.c) */
	jer_update_start();

	jerSnapshotModules(rootDir);
	jerActivateModules(rootDir);

	jer_fire(JER_EVENT_BOOT, NULL);
}

int jer_fire(int event, void* args)
{
	if (!gCtxBuilt || gHandlerCount == 0)
		return JER_RESULT_CONTINUE;

	return jerCtxFire(&gCtx, event, args);
}

void jer_log(const char* fmt, ...)
{
	va_list va;

	va_start(va, fmt);
	jerLogV(fmt, va);
	va_end(va);
}

void jer_set_logger(void (*fn)(const char* msg))
{
	gLogger = fn;
}

void jer_override(int slot, void* fn)
{
	jerCtxOverride(&gCtx, slot, fn);
}

void* jer_get_override(int slot)
{
	if (slot < 0 || slot >= JER_OVERRIDE_SLOT_COUNT)
		return NULL;

	return gOverrideSlots[slot];
}

/*
 * Hard "no modules" switch (engine -nomods). Set BEFORE jer_init so the
 * activation pass skips every module regardless of modlist.ini / mod.toml.
 * Idempotent; safe to call from anywhere in the boot sequence.
 */
void jer_disable_all_modules(void)
{
	gDisableAllModules = 1;
	jerLog("[jericho] -nomods requested: every module will be skipped this boot\n");
}

int jer_modules_disabled(void)
{
	return gDisableAllModules;
}

/* Is `id` ON this boot? jer_module_list answers with what modlist.ini (or the
 * mod.toml default) SAYS, which is what the Mods menu must show and toggle. This
 * answers with what RUNS: the decision after -mod, -nomod and -nomods, for a
 * module that passed validation. Code counts once its entry ran; a module with
 * no code of its own (a data pack) counts when it is enabled, and a DLL addon
 * whose DLL is missing does not. */
int jer_module_running(const char* id)
{
	JER_MODULE* m;

	if (id == NULL || id[0] == 0 || gDisableAllModules)
		return 0;

	m = jerFindModule(id);

	if (m == NULL || !m->enabled || !m->valid)
		return 0;

	if (m->entry != NULL)
		return m->activated;

	return !m->isDllAddon;
}

/*
 * Hard per-module switch (engine test/diagnostic flags). Set BEFORE jer_init so
 * the activation pass honours it regardless of modlist.ini / mod.toml, which is
 * what lets `-testmode` arm a module the player never enabled.
 */
void jer_force_module(const char* id, int enabled)
{
	int i;

	if (id == NULL || id[0] == 0)
		return;

	i = jerModuleForced(id);	/* after the check: it strcmp()s the id */

	/* a repeat of the same id just overwrites */
	if (i >= 0)
	{
		gForcedModules[i].enabled = enabled != 0;
		return;
	}

	if (gForcedCount >= JER_MAX_FORCED)
	{
		jerLog("[jericho] jer_force_module: out of slots, ignoring '%s'\n", id);
		return;
	}

	snprintf(gForcedModules[gForcedCount].id, sizeof(gForcedModules[gForcedCount].id), "%s", id);
	gForcedModules[gForcedCount].enabled = enabled != 0;
	gForcedCount++;

	jerLog("[jericho] module '%s' force-%s for this boot\n", id, enabled ? "ENABLED" : "disabled");
}

/* Re-read JERICHO/CONFIG/modlist.ini and re-activate (used after toggles). */
void jer_manager_reload(const char* rootDir)
{
	/* deactivate by clearing handlers; also drop all override slots so a
	 * module disabled from the Mods menu can't leave its override behind */
	gHandlerCount = 0;
	gPendingCount = 0;
	gHandlerOverflowLogged = 0;
	memset(gOverrideSlots, 0, sizeof(gOverrideSlots));
	memset(gOverrideOwner, 0, sizeof(gOverrideOwner));

	jerSnapshotModules(rootDir);
	jerActivateModules(rootDir);
}

/* ------------------------------------------------------------------ */
/* Module inventory                                                    */
/* ------------------------------------------------------------------ */

int jer_module_count(void)
{
	/* all compiled-in modules (the full manager list, disabled included) */
	return gModuleCount;
}

int jer_module_list(JER_MODULE_INFO* out, int max)
{
	JER_MODLIST_STATE modlist;
	int n = 0;
	int i, j;

	memset(&modlist, 0, sizeof(modlist));

	/* the manager shows the FULL list in modlist.ini order (disabled
	 * modules included, so they can be re-enabled), with unlisted modules
	 * appended per their default-enabled state */
	if (jer_manager_read(gJerichoRoot, &modlist) == 0)
	{
		for (i = 0; i < modlist.count && n < max; i++)
		{
			JER_MODULE* m = jerFindModule(modlist.items[i].id);

			if (m == NULL || m->hidden)
				continue;

			out[n].id = m->id;
			out[n].name = m->name != NULL ? m->name : m->id;
			out[n].version = m->version[0] != 0 ? m->version : "?";
			out[n].refusal = m->refusal[0] != 0 ? m->refusal : NULL;
			out[n].enabled = modlist.items[i].enabled && m->valid;
			n++;
		}
	}

	for (i = 0; i < gModuleCount && n < max; i++)
	{
		int listed = 0;

		for (j = 0; j < modlist.count; j++)
		{
			if (gModules[i].id[0] != 0 && strcmp(gModules[i].id, modlist.items[j].id) == 0)
			{
				listed = 1;
				break;
			}
		}

		if (!listed && !gModules[i].hidden)
		{
			out[n].id = gModules[i].id;
			out[n].name = gModules[i].name != NULL ? gModules[i].name : gModules[i].id;
			out[n].version = gModules[i].version[0] != 0 ? gModules[i].version : "?";
			out[n].refusal = gModules[i].refusal[0] != 0 ? gModules[i].refusal : NULL;
			out[n].enabled = gModules[i].defaultEnabled && gModules[i].valid;
			n++;
		}
	}

	return n;
}

/* The central JERICHO folder passed to jer_init ("JERICHO" in the game's
 * call site — contains MODS/ and CONFIG/). */
const char* jer_root_dir(void)
{
	return gJerichoRoot[0] != 0 ? gJerichoRoot : "JERICHO";
}

/* jer_input_block: read by UpdatePadData (system.c) every frame. */
int gJerInputBlocked = 0;

void jer_input_block(int on)
{
	gJerInputBlocked = on ? 1 : 0;
}
