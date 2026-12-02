/*
 * db_cfg.c — Director Box config, through the stable host API (no engine
 * import).
 */
#include "directorbox.h"

void dbReadConfig(DB_STATE* st)
{
	const JER_HOST_CONFIG_API* c = (st->api != NULL) ? st->api->config : NULL;

	if (c == NULL || c->get_int == NULL || c->get_bool == NULL)
	{
		/* no config surface: the safe defaults still leave the module idle */
		st->cfg.enabled = 0;
		st->cfg.shotMs = DB_DEF_SHOT_MS;
		st->cfg.tripod = DB_DEF_TRIPOD;
		return;
	}

	st->cfg.enabled = c->get_bool(DB_ID, "enabled", 0) ? 1 : 0;
	st->cfg.shotMs = jer_clamp_int(c->get_int(DB_ID, "shot_ms", DB_DEF_SHOT_MS),
		DB_MIN_SHOT_MS, DB_MAX_SHOT_MS);
	st->cfg.tripod = c->get_bool(DB_ID, "tripod", DB_DEF_TRIPOD) ? 1 : 0;
}

/*
 * Write the resolved values once at boot so CONFIG/directorbox.ini
 * materialises with every knob visible and editable (the debugorbit pattern).
 * Reading first means a value the player edited is written back unchanged.
 */
void dbSaveConfig(DB_STATE* st)
{
	const JER_HOST_CONFIG_API* c = (st->api != NULL) ? st->api->config : NULL;

	if (c == NULL)
		return;

	if (c->set_bool != NULL)
		c->set_bool(DB_ID, "enabled", st->cfg.enabled ? 1 : 0);

	if (c->set_int != NULL)
		c->set_int(DB_ID, "shot_ms", st->cfg.shotMs);

	if (c->set_bool != NULL)
		c->set_bool(DB_ID, "tripod", st->cfg.tripod ? 1 : 0);
}

void dbLogOptions(DB_STATE* st, const char* when)
{
	DB_LOG(st, "[directorbox] options (%s): %s, shot_ms=%d, tripod=%s\n",
		when, st->cfg.enabled ? "ENABLED" : "idle", st->cfg.shotMs,
		st->cfg.tripod ? "on" : "off");
}
