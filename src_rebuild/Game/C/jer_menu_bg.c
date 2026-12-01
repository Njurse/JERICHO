// jer_menu_bg.c — JERICHO's own frontend menu background (see jer_menu_bg.h).
//
// The frontend draws this instead of the stock DATA/GFX.RAW art, unless the option is
// switched off or the file will not load. It goes through jer_texture like any other
// custom texture, so it is converted to the engine's colour and capped to a sane size on
// the way in - the file on disk can be any TGA of any size.

#include "driver2.h"
#include "jericho.h"
#include "JERICHO/include/jer_config.h"
#include "JERICHO/include/jer_texture.h"
#include "jer_menu_bg.h"

#include <stdio.h>
#include <string.h>

// One background per stock source file. LoadBackgroundFile() tells us which stock file
// the screen now showing is built from (GFX.RAW for the main menu, CITYBACK.RAW for the
// city screens, ...) and the matching override is drawn instead:
//
//     DATA\\GFX.RAW       custom_frontend/femenu.bmp      (the main menu and its pages)
//     DATA\\CITYBACK.RAW  custom_frontend/cityback.bmp
//     DATA\\CARS\\CARBACK.RAW, DATA\\CUTS\\CUTBACK.RAW, DATA\\VOL.RAW,
//     DATA\\CARCONT.RAW, DATA\\TANCONT.RAW  ->  carback / cutback / vol / carcont / tancont
//
// Each is tried as <name>.bmp then <name>.tga. A screen with no override file draws its
// stock art. femenu additionally falls back to the shipped jericho_background.tga.
#define JER_MENU_BG_KEY	16
#define JER_MENU_BG_SLOTS	24

typedef struct
{
	char key[JER_MENU_BG_KEY];
	JER_TEXTURE tex;
	int tried;
} JER_MENU_BG_SLOT;

static JER_MENU_BG_SLOT gSlots[JER_MENU_BG_SLOTS];
static JER_MENU_BG_SLOT* gCur = NULL;
#define JER_MENU_BG_MOD		"jericho"
#define JER_MENU_BG_OPTION	"custom_menu_background"

static JER_MENU_BG_SLOT* SlotFor(const char* key)
{
	int i;

	for (i = 0; i < JER_MENU_BG_SLOTS; i++)
	{
		if (gSlots[i].key[0] == 0)
		{
			snprintf(gSlots[i].key, sizeof(gSlots[i].key), "%s", key);
			return &gSlots[i];
		}

		if (strcmp(gSlots[i].key, key) == 0)
			return &gSlots[i];
	}

	return NULL;
}

static void KeyOf(const char* rawName, char* key);
static void LoadSlot(JER_MENU_BG_SLOT* slot);

// The custom image for a stock art file name, loaded on first use.
unsigned int jer_menu_bg_art(const char* stockName)
{
	char key[JER_MENU_BG_KEY];
	JER_MENU_BG_SLOT* slot;

	if (!jer_config_get_bool(JER_MENU_BG_MOD, JER_MENU_BG_OPTION, 1))
		return 0;

	KeyOf(stockName, key);
	slot = SlotFor(key);

	if (slot == NULL)
		return 0;

	LoadSlot(slot);
	return (unsigned int)slot->tex;
}

// Called by LoadBackgroundFile with the stock file name ("DATA\\CITYBACK.RAW").
void jer_menu_bg_select(const char* rawName)
{
	char key[JER_MENU_BG_KEY];

	KeyOf(rawName, key);
	gCur = SlotFor(key);
}

static void KeyOf(const char* rawName, char* key)
{
	const char* b = rawName;
	const char* c;
	int n = 0;

	for (c = rawName; *c; c++)
		if (*c == '\\' || *c == '/')
			b = c + 1;

	for (; *b && *b != '.' && n < JER_MENU_BG_KEY - 1; b++)
		key[n++] = (char)((*b >= 'A' && *b <= 'Z') ? *b + 32 : *b);
	key[n] = 0;

	if (strcmp(key, "gfx") == 0)
		snprintf(key, JER_MENU_BG_KEY, "femenu");
}

int jer_menu_bg_ready(void)
{
	return gCur != NULL && gCur->tex != JER_TEX_NONE && jer_texture_valid(gCur->tex);
}

unsigned int jer_menu_bg_texture(void)
{
	return gCur != NULL ? (unsigned int)gCur->tex : 0;
}

static JER_TEXTURE TryLoad(const char* rel)
{
	char path[JER_TEX_NAME_MAX * 4];
	FILE* fp;
	JER_TEXTURE t;

	if (!jer_texture_core_path(rel, path, sizeof(path)))
		return JER_TEX_NONE;

	if ((fp = fopen(path, "rb")) == NULL)
		return JER_TEX_NONE;	// not there: quietly try the next
	fclose(fp);

	t = jer_texture_load_path(path, JER_TEX_TARGET_IMAGE);
	jer_log("jer_menu_bg: %s -> texture %u\n", path, (unsigned)t);
	return t;	// a bad file gives NONE and the caller falls through
}

static void LoadSlot(JER_MENU_BG_SLOT* slot)
{
	char rel[64];
	static const char* const ext[] = { "bmp", "tga" };
	int i;

	// a texture the engine dropped (free_all) is a dead handle: load it again
	if (slot->tex != JER_TEX_NONE && !jer_texture_valid(slot->tex))
	{
		slot->tex = JER_TEX_NONE;
		slot->tried = 0;
	}

	if (slot->tried)
		return;

	slot->tried = 1;

	for (i = 0; i < 2 && slot->tex == JER_TEX_NONE; i++)
	{
		snprintf(rel, sizeof(rel), "custom_frontend/%s.%s", slot->key, ext[i]);
		slot->tex = TryLoad(rel);
	}

	if (slot->tex == JER_TEX_NONE && strcmp(slot->key, "femenu") == 0)
		slot->tex = TryLoad("jericho_background.tga");
}

void jer_menu_bg_tick(void)
{
	if (gCur == NULL)
		gCur = SlotFor("femenu");	// before any LoadBackgroundFile: the main menu

	if (gCur == NULL)
		return;

	// OFF means never load it - but do not mark the attempt done, so turning the option
	// back on (the mods menu rewrites the ini and re-inits the config) takes effect.
	if (!jer_config_get_bool(JER_MENU_BG_MOD, JER_MENU_BG_OPTION, 1))
		return;

	LoadSlot(gCur);
}
