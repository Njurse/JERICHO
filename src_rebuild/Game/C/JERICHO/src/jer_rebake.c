/* jer_rebake.c -- after an update, ask once whether to re-bake the Driver 1 cars.
 *
 * Ported from feature/mod-store (77be5b84) without the store: an update that
 * ships a BAKE_D1_CARS script with a higher BAKE_VERSION than the one stamped
 * beside the bake leaves the cars baked by the old tooling. The bake is the one
 * jer_d1cars.c found from the LEV files (carhacks/D1CARS, the jericho.ini
 * d1cars_path, the legacy DRIVER/D1CARS or a sibling install), the same one
 * the engine loads. On the first main-menu frame we compare the two and raise a
 * jer_prompt. A valid unstamped bake counts as version 0 (older); no valid LEV
 * at all asks nothing.
 *
 * Yes starts the BAKE_D1_CARS script beside the game (the script cds to its own
 * folder and writes JERICHO/MODS/carhacks/D1CARS there). Windows: a console
 * window running BAKE_D1_CARS.bat. Linux: sh BAKE_D1_CARS.sh in the background,
 * output to JERICHO/CONFIG/rebake.log. The new bake is read next time the game
 * starts.
 *
 * First launch: when there is no readable synthetic LEV yet -- no
 * DRIVER2/LEVELS/JMPPED.LEV (peds: stock Tanner + Jericho, built from the
 * player's own HAVANA.LEV) and/or no baked Driver 1 cars -- the same prompt
 * explains why baking is needed and offers Continue / No. No is remembered for
 * the current tooling (first_declined=<BAKE_VERSION> in JERICHO/CONFIG/rebake.ini);
 * first_bake_prompt=0 stops it for good. The Driver 1 cars only count as missing
 * when DRIVER/LEVELS (or EURO43/LEVELS) is there to bake them from, and a bake the
 * script recorded as failed (CONFIG/rebake.result) is not asked about again for
 * the same tooling -- together these ended the prompt -> bake -> relaunch loop.
 *
 * Every startup bake question also offers "Don't ask again", which writes
 * bake_prompt=0 to the same file (in place: the player's other lines stay) and
 * stops all of them. Bake on the Mods menu (ModsBake, jer_modstore.c) still
 * bakes on demand; bake_prompt=1 turns the questions back on.
 *
 * Boot hold: the startup questions (the mod store's update question first,
 * then this one) are decided on the main menu, and the mod store has to fetch
 * the repo index before it knows whether to ask. The menu used to be live and
 * drawn all that time, then a prompt replaced it -- a flash of the frontend
 * before the question. jer_rebake_boot_hold() tells FEmain.c to keep the menu
 * hidden (black) and the pad off it until both are settled, so a question is
 * the first thing on screen and the menu the first thing after it.
 *
 * Both questions are short lines (a newline is a paragraph break): drop
 * Driver 1 files in DRIVER/, and if you have the 16 Dec 1998 proto (the one
 * with the Buick GSX) put LEVELS/ and SOUND/ in EURO43/ so the bake can pull
 * those cars. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#if defined(_WIN32)
#include <windows.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif
#include "../include/jericho.h"
#include "../include/jer_prompt.h"
#include "../include/jer_frontend.h"
#include "../include/jer_modstore.h"	/* the startup mod-update check runs first */
#include "../include/jer_rebake.h"	/* the re-arm hook jer_modstore.c calls */
#include "../include/jer_notify.h"
#include "jer_internal.h"	/* jer_config_set_line: edit rebake.ini in place */

#define RB_PATH_MAX 1024

static char sRebakeScript[RB_PATH_MAX];
static int sRebakePortraitsOnly;	/* encode MIAMI.RAW; do not rebuild the cars */

/* The prompt is one-shot per run. A mod install can bring newer bake tooling
 * after it has already run, so jer_modstore.c calls jer_rebake_rearm() then. */
static int sRebakeAsked;
static int sRebakeSettled;
static int sRebakeAccepted;	/* the player answered Yes: never re-ask this run */

/* Boot hold (see the top of the file). One-shot per run: a mid-session re-arm
 * (a mod install) asks over the live menu as before. The cap bounds a slow or
 * hung index fetch: past it the menu shows and a late question still asks. */
#define RB_BOOT_HOLD_MAX_FRAMES 300
static int sBootHoldDone;		/* released: never hold again this run */
static int sBootHoldShown = 1;	/* the main menu is the screen up (else: suspended) */
static int sBootHoldFrames;		/* frames held with no question on screen */

static int RbFileInt(const char* path, const char* afterKey)
{
	char buf[8192];
	const char* p;
	size_t n;
	FILE* f = fopen(path, "rb");

	if (f == NULL)
		return -1;
	n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = 0;

	p = buf;
	if (afterKey != NULL)
	{
		/* The key must be followed by its number on the same line ("BAKE_VERSION=14").
		 * The first hit used to be taken whatever came after it: the script's own
		 * comment says "reads the first BAKE_VERSION= in this file", and the scan then
		 * ran on to the next digit anywhere below. Skip hits that have no number. */
		const char* hit = buf;

		p = NULL;
		while ((hit = strstr(hit, afterKey)) != NULL)
		{
			const char* q = hit + strlen(afterKey);

			while (*q == ' ' || *q == '\t' || *q == '"')
				q++;
			if (isdigit((unsigned char)*q))
			{
				p = q;
				break;
			}
			hit = q;
		}
		if (p == NULL)
			return -1;
		return atoi(p);
	}
	while (*p != 0 && !isdigit((unsigned char)*p))
		p++;
	return *p ? atoi(p) : -1;
}

#if defined(_WIN32)
#define RB_SCRIPT "BAKE_D1_CARS.bat"
#else
#define RB_SCRIPT "BAKE_D1_CARS.sh"
#endif

/* BAKE_VERSION the shipped tooling expects; also remembers the runnable script */
static int RbToolingVersion(void)
{
	const char* root = jer_root_dir();	/* <install>/JERICHO */
	char path[RB_PATH_MAX];
	int v;

	sRebakeScript[0] = 0;
	snprintf(path, sizeof(path), "%s/../%s", root, RB_SCRIPT);
	v = RbFileInt(path, "BAKE_VERSION=");
	if (v >= 0)
	{
		snprintf(sRebakeScript, sizeof(sRebakeScript), "%s", path);
		return v;
	}
	/* the dev tree keeps it here; it can tell us the version but must not be run
	 * from there (it bakes into its own folder) */
	snprintf(path, sizeof(path), "%s/MODS/mp/tools/pack_lan/%s", root, RB_SCRIPT);
	return RbFileInt(path, "BAKE_VERSION=");
}

/* What is baked, judged by the LEV files (jer_d1cars.c): the BAKE_VERSION of the
 * best valid bake in carhacks/D1CARS, the jericho.ini d1cars_path, the legacy
 * DRIVER/D1CARS or a sibling install - the same folder the engine loads the
 * cars from. -1 = no valid LEV anywhere, 0 = valid but unstamped. A stamp beside
 * no readable LEV no longer counts as a bake. */
static int RbBakedVersion(void)
{
	return jer_d1cars_baked_version();
}

/* 1 when the page at model*0x8000 is missing or all zero. That is the
 * sibling RAW the menu reads first. A BAKE_VERSION 11 bank has the cars
 * and does not have this file. */
static int RbPageBlank(const char* path, int model)
{
	FILE* f;
	unsigned char buf[256];
	long need;
	int left, n, i, any;

	if (model < 0)
		return 1;

	need = ((long)model + 1L) * 0x8000L;
	f = fopen(path, "rb");
	if (f == NULL)
		return 1;
	if (fseek(f, 0, SEEK_END) != 0 || ftell(f) < need ||
		fseek(f, (long)model * 0x8000L, SEEK_SET) != 0)
	{
		fclose(f);
		return 1;
	}

	any = 0;
	left = 0x8000;
	while (left > 0 && !any)
	{
		n = left > (int)sizeof(buf) ? (int)sizeof(buf) : left;
		if ((int)fread(buf, 1, (size_t)n, f) != n)
		{
			fclose(f);
			return 1;
		}
		for (i = 0; i < n; i++)
		{
			if (buf[i] != 0)
			{
				any = 1;
				break;
			}
		}
		left -= n;
	}
	fclose(f);
	return !any;
}

/* Forward decl: RbMiamiPortraitMissing (and the ped check below) call this
 * before the definition later in the file. GCC rejects an implicit then
 * static definition; MSVC was more forgiving. */
static int RbLevReadable(const char* path);

/* Cars are already baked, the Miami source PNG is in the package, and the
 * sibling RAW the menu opens was never written. Encoding that file does not
 * change BAKE_VERSION and does not rebuild the LEV. */
static int RbMiamiPortraitMissing(void)
{
	char path[RB_PATH_MAX];
	char raw[RB_PATH_MAX];

	snprintf(path, sizeof(path),
		"%s/MODS/carhacks/assets/portraits/MIAMI/portraits/MCARS.RAW_0.RAW.png",
		jer_root_dir());
	{
		FILE* f = fopen(path, "rb");

		if (f == NULL)
			return 0;
		fclose(f);
	}

	snprintf(path, sizeof(path), "%s/MODS/carhacks/D1CARS/MIAMI.LEV", jer_root_dir());
	if (!RbLevReadable(path))
		return 0;

	snprintf(raw, sizeof(raw), "%s/MODS/carhacks/D1CARS/MIAMI.RAW", jer_root_dir());
	return RbPageBlank(raw, 1);
}

/* The running exe, so the script can relaunch THIS game even where the script
 * does not sit beside it (the dev tree keeps BAKE_D1_CARS at the repo root). */
static void RbExePath(char* out, int outSize)
{
	out[0] = 0;
#if defined(_WIN32)
	if (GetModuleFileNameA(NULL, out, outSize) == 0)
		out[0] = 0;
#else
	{
		ssize_t k = readlink("/proc/self/exe", out, outSize - 1);
		if (k > 0)
			out[k] = 0;
		else
			out[0] = 0;
	}
#endif
}

static void RbStartPortraits(void)
{
	sRebakePortraitsOnly = 1;
	jer_rebake_start();
}

void jer_rebake_start(void)
{
	char gameExe[RB_PATH_MAX];
	int portraitsOnly = sRebakePortraitsOnly;

	/* The options-menu Bake button calls this directly. Only the portrait
	 * prompt sets the flag, and it is consumed here so the next bake is a
	 * full one. */
	sRebakePortraitsOnly = 0;

	/* The prompt tick is what normally remembers the script. Bake on the options
	 * menu can run before that tick, so look it up here too. Same function. */
	if (sRebakeScript[0] == 0)
		RbToolingVersion();

	if (sRebakeScript[0] == 0)
	{
		jer_log("[rebake] " RB_SCRIPT " is not beside the game; run it from your JERICHO folder\n");
		return;
	}

	/* Accepted: a later re-arm (a mod install) must not ask again this run. */
	sRebakeAccepted = 1;

	RbExePath(gameExe, sizeof(gameExe));

#if defined(_WIN32)
	{
		char cmd[RB_PATH_MAX * 2 + 64];
		STARTUPINFOA si;
		PROCESS_INFORMATION pi;

		memset(&si, 0, sizeof(si));
		si.cb = sizeof(si);
		/* --from-game: the script bakes, then relaunches the exe passed after it.
		 * A manual run never passes the flag, so it never restarts the game. */
		snprintf(cmd, sizeof(cmd), "cmd.exe /c \"\"%s\" --from-game \"%s\"%s\"",
			sRebakeScript, gameExe, portraitsOnly ? " --portraits-only" : "");
		if (CreateProcessA(NULL, cmd, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, NULL, &si, &pi))
		{
			CloseHandle(pi.hThread);
			CloseHandle(pi.hProcess);
			jer_log("[rebake] started %s --from-game; the game closes and reopens after\n", sRebakeScript);
			exit(0);	/* the engine's own way out (atexit finalises the log) */
		}
		else
			jer_log("[rebake] could not start %s\n", sRebakeScript);
	}
#else
	{
		pid_t pid = fork();

		if (pid == 0)
		{
			char logPath[RB_PATH_MAX];
			FILE* lf;

			snprintf(logPath, sizeof(logPath), "%s/CONFIG/rebake.log", jer_root_dir());
			lf = freopen(logPath, "w", stdout);
			if (lf != NULL)
				dup2(fileno(stdout), 2);
			freopen("/dev/null", "r", stdin);	/* the script's closing read returns at once */
			if (portraitsOnly)
				execl("/bin/sh", "sh", sRebakeScript, "--from-game", gameExe, "--portraits-only", (char*)NULL);
			else
				execl("/bin/sh", "sh", sRebakeScript, "--from-game", gameExe, (char*)NULL);
			_exit(127);
		}
		jer_log(pid > 0 ? "[rebake] started %s --from-game (log: JERICHO/CONFIG/rebake.log); the game closes and reopens after\n"
			: "[rebake] could not start %s\n", sRebakeScript);

		if (pid > 0)
			exit(0);
	}
#endif
}

/* A synthetic LEV is "readable" when it opens and is more than a stub. */
static int RbLevReadable(const char* path)
{
	long size;
	FILE* f = fopen(path, "rb");

	if (f == NULL)
		return 0;
	fseek(f, 0, SEEK_END);
	size = ftell(f);
	fclose(f);
	return size >= 2048;
}

static void RbIniPath(char* out, int outSize)
{
	snprintf(out, outSize, "%s/CONFIG/rebake.ini", jer_root_dir());
}

/* first_bake_prompt=0 in CONFIG/rebake.ini: never show the first-launch prompt */
static int RbFirstPromptOptedOut(void)
{
	char path[RB_PATH_MAX];

	RbIniPath(path, sizeof(path));
	return RbFileInt(path, "first_bake_prompt=") == 0;
}

/* bake_prompt=0 in CONFIG/rebake.ini ("Don't ask again"): no startup bake
 * question at all -- first launch, re-bake, or portraits. Read through
 * jer_config like the store's modstore.ini keys; default 1 = ask. */
static int RbPromptsOff(void)
{
	return jer_config_get_int("rebake", "bake_prompt", 1) == 0;
}

/* CONFIG/rebake.ini with its comments, the first time it is needed. Never
 * overwrites: an existing file is the player's. Returns 1 when it wrote it. */
static int RbIniEnsure(void)
{
	char path[RB_PATH_MAX];
	FILE* f;

	RbIniPath(path, sizeof(path));
	f = fopen(path, "rb");
	if (f != NULL)
	{
		fclose(f);
		return 0;
	}
	f = fopen(path, "wb");
	if (f == NULL)
		return 0;
	fputs("; JERICHO startup bake prompts (cars + peds).\n"
		"; bake_prompt: 1 = ask at startup when the bake is missing or older than\n"
		";   the tooling; 0 = never ask (\"Don't ask again\"). Mods -> Bake still bakes.\n"
		"; first_bake_prompt: 1 = ask at startup while JMPPED.LEV / the Driver 1 cars\n"
		";   are not baked; 0 = never ask that one (bake any time with BAKE_D1_CARS)\n"
		"bake_prompt=1\n"
		"first_bake_prompt=1\n", f);
	fclose(f);
	return 1;
}

/* No: remember it for THIS tooling version (first_declined=<BAKE_VERSION> in
 * CONFIG/rebake.ini), so the question does not come back every launch. A newer
 * bake tooling asks once more; Mods -> Bake bakes any time. */
static void RbFirstNo(void)
{
	char path[RB_PATH_MAX];
	char v[16];
	int wanted = RbToolingVersion();

	RbIniPath(path, sizeof(path));
	RbIniEnsure();
	snprintf(v, sizeof(v), "%d", wanted);

	if (wanted >= 0 && jer_config_set_line("rebake", "first_declined", v))
		jer_log("[rebake] first-launch bake declined; not asking again until the bake tooling is newer than %d (Mods -> Bake bakes any time)\n", wanted);
	else
		jer_log("[rebake] first-launch bake skipped; set first_bake_prompt=0 in %s to stop asking\n", path);
}

/* The player said No to the first-launch bake for this tooling version (or newer). */
static int RbFirstDeclined(int wanted)
{
	int d = jer_config_get_int("rebake", "first_declined", -1);

	return wanted >= 0 && d >= wanted;
}

/* Is there anything for the CAR bake to read? The script skips the Driver 1 cars
 * without DRIVER/LEVELS (or the Euro Demo 43), so asking for them without it was
 * the endless prompt -> bake -> relaunch -> prompt loop. */
static int RbDriver1Present(void)
{
	static const char* const kProbe[] = { "DRIVER/LEVELS/MIAMI.LEV", "EURO43/LEVELS/MIAMI.LEV" };
	char path[RB_PATH_MAX];
	int i;

	for (i = 0; i < 2; i++)
	{
		FILE* f;

		snprintf(path, sizeof(path), "%s/../%s", jer_root_dir(), kProbe[i]);
		if ((f = fopen(path, "rb")) != NULL)
		{
			fclose(f);
			return 1;
		}
	}
	return 0;
}

/* CONFIG/rebake.result, written by BAKE_D1_CARS: "result=ok|failed|skipped-no-driver1"
 * and "version=<BAKE_VERSION>". A failed bake for the CURRENT tooling must not be
 * asked about again at startup: the script relaunches the game after a failure,
 * so asking again was a loop the player could only leave with "Don't ask again". */
static int RbLastBakeFailed(int wanted)
{
	char path[RB_PATH_MAX];
	char buf[256];
	size_t n;
	FILE* f;

	snprintf(path, sizeof(path), "%s/CONFIG/rebake.result", jer_root_dir());
	f = fopen(path, "rb");
	if (f == NULL)
		return 0;
	n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = 0;

	if (strstr(buf, "result=failed") == NULL)
		return 0;
	return RbFileInt(path, "version=") == wanted;
}

/* The last bake with this tooling finished with result=ok. If the first-launch check
 * still finds something missing after that, running the bake again cannot add it (the
 * player's files do not have it, or it is written somewhere the game does not read):
 * asking again is the prompt -> bake -> relaunch -> prompt loop. */
static int RbLastBakeOk(int wanted)
{
	char path[RB_PATH_MAX];
	char buf[256];
	size_t n;
	FILE* f;

	snprintf(path, sizeof(path), "%s/CONFIG/rebake.result", jer_root_dir());
	f = fopen(path, "rb");
	if (f == NULL)
		return 0;
	n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = 0;

	if (strstr(buf, "result=ok") == NULL)
		return 0;
	return wanted >= 0 && RbFileInt(path, "version=") == wanted;
}

/* Has BAKE_D1_CARS already run for this tooling (any result)? Its Vegas step is not
 * fatal, so a run that could not build the maps (a non-retail MISSIONS.BLK) must not
 * make the startup check ask again for them. */
static int RbBakeRanFor(int wanted)
{
	char path[RB_PATH_MAX];

	snprintf(path, sizeof(path), "%s/CONFIG/rebake.result", jer_root_dir());
	return wanted >= 0 && RbFileInt(path, "version=") == wanted;
}

/* Vegas MP 2/3 (mp 0.25): the bake writes DRIVER2/MISSIONS/M942.D2MS and three
 * more from the player's MISSIONS.BLK. Missing, with a BLK to build them from? */
static int RbVegasArenasMissing(void)
{
	char path[RB_PATH_MAX];
	FILE* f;

	snprintf(path, sizeof(path), "%s/../DRIVER2/MISSIONS/M1383.D2MS", jer_root_dir());
	if ((f = fopen(path, "rb")) != NULL)
	{
		fclose(f);
		return 0;
	}
	snprintf(path, sizeof(path), "%s/../DRIVER2/MISSIONS/MISSIONS.BLK", jer_root_dir());
	if ((f = fopen(path, "rb")) == NULL)
		return 0;	/* nothing to build them from */
	fclose(f);
	return 1;
}

/* "Don't ask again" on any startup bake question */
static void RbNeverAsk(void)
{
	RbIniEnsure();
	if (jer_config_set_line("rebake", "bake_prompt", "0"))
	{
		jer_log("[rebake] bake prompts off (CONFIG/rebake.ini bake_prompt=0); Mods -> Bake still bakes\n");
		jer_notify("Bake prompts off. Mods -> Bake bakes any time.", 1, 6);
	}
	else
		jer_log("[rebake] could not write bake_prompt=0 to CONFIG/rebake.ini\n");
}

#define RB_NEVER_LABEL "Don't ask again"

/* FEmain.c: keep the main menu hidden and the pad off it this frame? */
int jer_rebake_boot_hold(void)
{
	return !sBootHoldDone && sBootHoldShown;
}

static void RbBootHoldRelease(const char* why)
{
	if (sBootHoldDone)
		return;
	sBootHoldDone = 1;
	jer_log("[rebake] boot hold released after %d frame(s): %s\n", sBootHoldFrames, why);
}

/* Once per frontend frame, before the question below is considered. */
static void RbBootHoldTick(int onMainMenu, int upd)
{
	if (sBootHoldDone)
		return;

	/* another screen owns the frontend (the updater's notes, a module menu):
	 * never black it out. Back on the main menu, the hold resumes. */
	sBootHoldShown = onMainMenu && !(upd >= 0 && jer_frontend_current_menu() == upd);
	if (!sBootHoldShown)
		return;

	if (jer_modstore_startup_update_off())
	{
		RbBootHoldRelease("this run asks no startup question (store test run)");
		return;
	}

	/* a question on screen is what the hold is for; only count the wait */
	if (jer_prompt_active())
		return;

	/* both questions settled and answered (or nothing to ask) */
	if (sRebakeAsked)
	{
		RbBootHoldRelease("startup questions settled");
		return;
	}

	if (++sBootHoldFrames >= RB_BOOT_HOLD_MAX_FRAMES)
		RbBootHoldRelease("timed out waiting for the mod index; a late question still asks");
}

/* Frontend, once per frame on the main menu. Asks at most once per run. */
void jer_rebake_frontend_tick(int onMainMenu)
{
	int upd = jer_frontend_find("jericho.update");
	int baked, wanted;

	RbBootHoldTick(onMainMenu, upd);

	if (sRebakeAsked)
		return;

	/* The game's own update question comes before every other startup prompt:
	 * wait until it is answered (or there is none), then ask as usual. */
	if (jer_update_pending())
	{
		sRebakeSettled = 0;
		return;
	}

	/* The store's startup update question comes first, and may still be fetching
	 * the repo index or applying an update. Do not raise "re-bake your D1 cars?"
	 * on top of it: an update can bring the newer bake tooling this is about to
	 * ask about. */
	if (jer_modstore_startup_update_pending())
	{
		sRebakeSettled = 0;
		return;
	}

	/* let the updater have its say first: its notes page owns the screen, and a
	 * prompt over it is two screens at once. Ask after a few quiet main-menu
	 * frames, i.e. once the player is back on the main menu. */
	if (!onMainMenu || jer_prompt_active() || (upd >= 0 && jer_frontend_current_menu() == upd))
	{
		sRebakeSettled = 0;
		return;
	}
	/* The quiet frames keep a mid-session re-ask off the screen the player is
	 * leaving. At boot the menu is held hidden (above), so there is nothing to
	 * settle: waiting here was 30 frames of live menu before the question. */
	if (++sRebakeSettled < 30 && sBootHoldDone)
		return;
	sRebakeAsked = 1;

	if (RbPromptsOff())
	{
		jer_log("[rebake] startup bake prompts are off (CONFIG/rebake.ini bake_prompt=0)\n");
		return;
	}

	baked = RbBakedVersion();
	wanted = RbToolingVersion();

	/* The last bake with this tooling failed: say so once, do not ask again (the
	 * script relaunched us; asking again is the loop). A manual run or Mods -> Bake
	 * overwrites rebake.result. */
	if (wanted >= 0 && RbLastBakeFailed(wanted))
	{
		jer_log("[rebake] the last bake (tooling %d) failed - not asking at startup. "
			"Run BAKE_D1_CARS by hand to see the error, or Mods -> Bake to retry (JERICHO/CONFIG/rebake.result)\n", wanted);
		jer_notify("The last bake failed. Run BAKE_D1_CARS by hand to see why, or Mods > Bake to retry.", 1, 8);
		return;
	}

	/* first launch: no readable synthetic LEV yet (peds and/or cars) */
	if (wanted >= 0 && !RbFirstPromptOptedOut() && !RbFirstDeclined(wanted))
	{
		char ped[RB_PATH_MAX];
		int pedsOk, carsOk, vegasOk;

		snprintf(ped, sizeof(ped), "%s/MODS/mp/JMPPED.LEV", jer_root_dir());
		pedsOk = RbLevReadable(ped);
		if (!pedsOk)
		{
			snprintf(ped, sizeof(ped), "%s/../DRIVER2/LEVELS/JMPPED.LEV",
				jer_root_dir());
			pedsOk = RbLevReadable(ped);
		}
		/* no Driver 1 data: there are no cars to bake, so they are not "missing" */
		carsOk = baked >= 0 || !RbDriver1Present();
		/* asked once per tooling version: a run that could not build them is final */
		vegasOk = !RbVegasArenasMissing() || RbBakeRanFor(wanted);
		if ((!pedsOk || !carsOk || !vegasOk) && RbLastBakeOk(wanted))
		{
			/* The bake for this tooling already finished fine and these are still not
			 * where the game reads them. Say so once and stop asking until the tooling
			 * changes (Mods -> Bake and BAKE_D1_CARS still run on demand). */
			char v[16];

			snprintf(v, sizeof(v), "%d", wanted);
			RbIniEnsure();
			jer_config_set_line("rebake", "first_declined", v);
			jer_log("[rebake] the bake finished but peds %s, Driver 1 cars %s, Vegas MP 2/3 %s - not asking again for tooling %d. "
				"Check JERICHO/DRIVER2/LEVELS/JMPPED.LEV and the bake output, or run BAKE_D1_CARS by hand.\n",
				pedsOk ? "ok" : "missing", carsOk ? "ok" : "missing", vegasOk ? "ok" : "missing", wanted);
			jer_notify("The bake finished but some content is still missing. Run BAKE_D1_CARS by hand to see why.", 1, 8);
			return;
		}
		if (!pedsOk || !carsOk || !vegasOk)
		{
			jer_log("[rebake] first launch: peds %s, Driver 1 cars %s, Vegas MP 2/3 %s\n",
				pedsOk ? "ok" : "missing", carsOk ? "ok" : "missing", vegasOk ? "ok" : "missing");
			jer_prompt_begin3("First start: bake cars and peds from your files.\n"
				"The game restarts after.\n"
				"Drop Driver 1 files in DRIVER/.\n"
				"If you have the 16 Dec 1998 proto with the Buick GSX,\n"
				"put LEVELS/ and SOUND/ in EURO43/\n"
				"so the bake can pull those cars.",
				"Continue", "No", RB_NEVER_LABEL, jer_rebake_start, RbFirstNo, RbNeverAsk);
			return;
		}
	}

	if (baked < 0 || wanted < 0 || baked >= wanted)
	{
		/* The cars are current. BAKE_VERSION does not know about MIAMI.RAW,
		 * so a version-11 bank is not stale as a car bank. The pictures are
		 * a separate file. Encoding them does not rebuild the LEV. */
		if (baked >= 0 && RbMiamiPortraitMissing())
		{
			jer_log("[rebake] Driver 1 cars are current; MIAMI.RAW is missing\n");
			jer_prompt_begin3("Add Driver 1 car-select pictures?\n"
				"The cars stay as they are.\n"
				"The pictures are encoded into MIAMI.RAW\n"
				"beside the baked level.",
				NULL, NULL, RB_NEVER_LABEL, RbStartPortraits, NULL, RbNeverAsk);
		}
		return;
	}
	sRebakePortraitsOnly = 0;

	/* This tooling already baked successfully, yet the cars read as older: the bake
	 * landed somewhere the game does not load from, or a stale bake elsewhere wins.
	 * Asking again repeats the same run forever. */
	if (RbLastBakeOk(wanted))
	{
		jer_log("[rebake] Driver 1 bake reads as version %d (expected %d) although the last bake with this tooling finished ok - not asking again. "
			"See the [d1cars] lines above for which folder the game chose.\n", baked, wanted);
		return;
	}

	/* the re-bake needs the Driver 1 data again; without it the script skips the
	 * cars and the bake would stay old -- the same loop as above */
	if (!RbDriver1Present())
	{
		jer_log("[rebake] Driver 1 bake is older than the tooling (baked %d, expected %d), but DRIVER/LEVELS is gone - not asking\n", baked, wanted);
		return;
	}

	jer_log("[rebake] Driver 1 bake is older than the tooling (baked %d, expected %d)\n", baked, wanted);
	jer_prompt_begin3("Re-bake Driver 1 cars to pick up body colours?\n"
		"An older bake left those shades out of the palette,\n"
		"so the paint swap cannot show them.\n"
		"Drop Driver 1 files in DRIVER/.\n"
		"If you have the 16 Dec 1998 proto with the Buick GSX,\n"
		"put LEVELS/ and SOUND/ in EURO43/\n"
		"so the bake can pull those cars.",
		NULL, NULL, RB_NEVER_LABEL, jer_rebake_start, NULL, RbNeverAsk);
}

/* The one-shot prompt already ran (or the player declined). A mod install may
 * have brought newer bake tooling, so allow the question again. */
void jer_rebake_rearm(void)
{
	/* A mod install can bring newer bake tooling, but never re-ask a player who
	 * already said Yes this run -- that was the "asked twice" report. */
	if (sRebakeAccepted)
		return;

	sRebakeAsked = 0;
	sRebakeSettled = 0;
}
