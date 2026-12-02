/*
 * db_menu.c — Director Box pause menu.
 *
 * One row, registered through the host UI table (the runtime-DLL-safe route;
 * the engine-side jer_pause_menu_register() is not in the host table). The row
 * writes `enabled` through the config table and returns QUIT_CONTINUE so the
 * pause closes on the press and the director cut is visible immediately.
 */
#include "directorbox.h"

static void dbMenuLabel(void* ud, char* out, int max)
{
	DB_STATE* st = (DB_STATE*)ud;

	if (out == NULL || max <= 0)
		return;

	snprintf(out, (size_t)max, "Director camera: %s",
		(st != NULL && st->cfg.enabled) ? "ON" : "OFF");
}

static int dbMenuToggle(void* ud, int direction)
{
	DB_STATE* st = (DB_STATE*)ud;

	(void)direction;

	if (st == NULL)
		return JER_PAUSE_QUIT_NONE;

	st->cfg.enabled = st->cfg.enabled ? 0 : 1;
	dbSaveConfig(st);

	if (st->cfg.enabled)
	{
		dbShuffleBag(st);
		st->active = 0;
		st->logCountdown = 0;
		DB_LOG(st, "[directorbox] menu: ON - unpausing into the director camera\n");
	}
	else
	{
		st->active = 0;
		DB_LOG(st, "[directorbox] menu: OFF - stock camera restored\n");
	}

	return JER_PAUSE_QUIT_CONTINUE;
}

static const JER_PAUSE_MENU_ITEM kDirectorBoxItems[] =
{
	{ NULL, dbMenuLabel, dbMenuToggle, &gDirectorBox, NULL, 0 },
};

const JER_PAUSE_MENU kDirectorBoxMenu =
{
	"DIRECTOR BOX",
	kDirectorBoxItems,
	(int)(sizeof(kDirectorBoxItems) / sizeof(kDirectorBoxItems[0])),
	"directorbox.main"
};
