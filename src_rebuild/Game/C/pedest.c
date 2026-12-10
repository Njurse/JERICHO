#include "driver2.h"
#include "pedest.h"
#include "players.h"
#include "mission.h"
#include "objcoll.h"
#include "cosmetic.h"
#include "models.h"
#include "dr2roads.h"
#include "motion_c.h"
#include "convert.h"
#include "sound.h"
#include "pad.h"
#include "jericho.h"
#include "jer_events.h"
#include "jer_npc.h"	/* jer_npc_owned: the shared player/owned-ped hook gate */
#include "civ_ai.h"
#include "glaunch.h"
#include "cutscene.h"
#include "camera.h"
#include "pause.h"
#include "ai.h"
#include "cars.h"
#include "felony.h"
#include "job_fx.h"
#include "bcollide.h"
#include "gamesnd.h"
#include "map.h"
#include "system.h"
#include "handling.h"
#include "draw.h"

#include "ASM/rndrasm.h"
#include "texture.h"		/* texture_cluts / clutpos / JerichoMakeClutRow */
#include "jer_ped_palette.h"	/* JERICHO-HOOK: per-instance ped palettes */
#include <stdlib.h>		/* getenv - the palette probe only */

struct CAR_COLLISION_BOX
{
	int min_x, max_x;
	int min_z, max_z;
};

typedef struct SEATED_PEDESTRIANS
{
	int x;
	int z;
	short rotation;
	char index;
	char pad;
} *SEATEDPTR;

MODEL* pmTannerModels[17] = { 0 };
MODEL* pmJerichoModels[JER_PED_MAX_ENTRIES][6] = { 0 };
MODEL* pmJerichoLegModels[JER_PED_MAX_ENTRIES][6] = { 0 };
MODEL* pmJerichoHandModels[JER_PED_MAX_ENTRIES][2] = { 0 };
MODEL* pmJerichoHipsModels[JER_PED_MAX_ENTRIES] = { 0 };

int gJerPedSkeletonGeneration = 1;

int JerPedSkeletonGeneration(void)
{
	return gJerPedSkeletonGeneration;
}

void JerPedSkeletonInvalidate(void)
{
	gJerPedSkeletonGeneration++;
}

void PedDoNothing(LPPEDESTRIAN pPed);
void PedUserWalker(LPPEDESTRIAN pPed);
void PedUserRunner(LPPEDESTRIAN pPed);
void PedGetInCar(LPPEDESTRIAN pPed);
void PedGetOutCar(LPPEDESTRIAN pPed);
void PedCarryOutAnimation(LPPEDESTRIAN pPed);
void CivPedDoNothing(LPPEDESTRIAN pPed);
void CivPedWalk(LPPEDESTRIAN pPed);
void CivPedSit(LPPEDESTRIAN pPed);
void CivPedJump(LPPEDESTRIAN pPed);
void PedPressButton(LPPEDESTRIAN pPed);
void TannerSitDown(LPPEDESTRIAN pPed);
void CopStand(LPPEDESTRIAN pPed);
void CivGetIn(LPPEDESTRIAN pPed);

pedFunc fpPedPersonalityFunctions[] = {
	PedDoNothing,
	PedUserWalker,
	PedUserRunner,
	PedGetInCar,
	PedGetOutCar,
	PedCarryOutAnimation,

	CivPedDoNothing,
	CivPedWalk,
	CivPedSit,
	CivPedJump,

	PedPressButton,
	TannerSitDown,

	CopStand,
	CivGetIn,
};

SVECTOR tannerLookAngle = { 0, 0, 0, 0 };

const int tannerTurnMax = 16;
const int tannerTurnStep = 4;

int bKillTanner = 0;

SEATEDPTR seated_pedestrian;	// lump
int seated_count;
int maxSeated;
static int numTannerPeds = 0;
static int numCopPeds = 0;
int pinginPedAngle = 0;

PEDESTRIAN pedestrians[MAX_PEDESTRIANS];

/* JERICHO: pedestrian density. Stock Driver 2 allows MAX_PLACED_PEDS (15) pedestrians at once and only
 * spawns one where no other ped stands within 4000 units (15999999 = 4000^2 - 1). A module scales both
 * through pedestrian_set_density(); the pool (MAX_PEDESTRIANS) is the hard ceiling. */
int gJerPedMaxPlaced = MAX_PLACED_PEDS;
int gJerPedSpacingSq = 15999999;

void pedestrian_set_density(int percent)
{
	int d;

	if (percent < 25)
		percent = 25;

	if (percent > 400)
		percent = 400;

	gJerPedMaxPlaced = MAX_PLACED_PEDS * percent / 100;

	/* keep room in the pool for the player, cops and module peds */
	if (gJerPedMaxPlaced > MAX_PEDESTRIANS - 12)
		gJerPedMaxPlaced = MAX_PEDESTRIANS - 12;

	if (gJerPedMaxPlaced < 4)
		gJerPedMaxPlaced = 4;

	/* the spawn spacing shrinks more slowly than the crowd grows, so a doubled crowd is not clumped */
	if (percent > 100)
		d = 4000 * 100 / (100 + (percent - 100) * 3 / 4);
	else
		d = 4000 * 100 / percent;

	if (d < 1200)
		d = 1200;

	gJerPedSpacingSq = d * d - 1;
}

LPPEDESTRIAN pUsedPeds = NULL;	// linked list of pedestrians
LPPEDESTRIAN pFreePeds = NULL;
LPPEDESTRIAN pHold = NULL;

int max_pedestrians;
int num_pedestrians;

char ping_in_pedestrians = 0;

int bKilled = 0;

PEDESTRIAN_ROADS pedestrian_roads;

u_int tannerPad;
extern short padd;
SVECTOR camAngle;
static int oldCamView;

int bPower = 0;
int oldWeather = 0;
int powerCounter = 0;

extern int CheckForPlayerCar(LPPEDESTRIAN pedestrian, CAR_COLLISION_BOX* collision_box); // 0x000732C0
extern SEATEDPTR FindSeated(); // 0x00072644
extern SEATEDPTR FindTannerASeat(LPPEDESTRIAN pPed); // 0x000717AC
extern void add_seated(SEATEDPTR seatedptr, int seat_index); // 0x000718C8

/* ---- per-instance pedestrian palettes (JERICHO) ---------------------------
 *
 * See JERICHO/docs/ped-palette.md: the Tanner body is one texture page but two
 * CLUT entries, so a team colour needs a recoloured row per entry, swapped into
 * texture_cluts for the duration of ONE instance's draw. Plotting only captures
 * the CLUT address into each primitive, so nothing leaks to other pedestrians.
 */

#define PED_PAL_MAX_PAIRS 96	/* Tanner (2) + up to JER_PED_MAX_ENTRIES (8) JMPPED entries' part pages */

typedef struct
{
	u_char set;
	u_char id;
	u_char recolour;						/* 1 = outfit, 0 = skin (left stock) */
	u_short stock;							/* the clut word as loaded */
	u_short row[JER_PED_PAL_MAX_TEAMS];		/* recoloured row per team, 0 = unset */
} PED_PAL_PAIR;

static PED_PAL_PAIR gPedPalPairs[PED_PAL_MAX_PAIRS];
static int gPedPalPairCount = 0;
static int gPedPalTeams = 0;
static int gPedPalKey[JER_PED_PAL_MAX_TEAMS][5];	/* r, g, b, strength, floor */
static u_short gPedPalSaved[PED_PAL_MAX_PAIRS];
static int gPedPalCurrent = -1;
static int gPedPalActive = 0;
static int gPedPalFloor = 10;			/* how far the dark end is lifted, 0..31 */

// [D] [T]
// A body row is either the outfit or the skin, and they separate cleanly: the
// outfit is neutral (r ~= g ~= b) while skin is warm (red-biased). Measured on
// Havana, the outfit row averages -0.2 per entry for r - (g + b)/2 and the skin
// row +4.0, so a threshold of 2.5 is not close to either. Near-black entries
// carry no hue information, so they are skipped.
//
// Returns 1 when the row should take the team colour.
static int PedPalRowIsOutfit(const u_short* entries)
{
	int i, sum = 0, n = 0;

	for (i = 0; i < 16; i++)
	{
		int r5 = entries[i] & 31;
		int g5 = (entries[i] >> 5) & 31;
		int b5 = (entries[i] >> 10) & 31;

		if (r5 + g5 + b5 <= 6)
			continue;

		sum += r5 - (g5 + b5) / 2;
		n++;
	}

	return (n == 0) ? 0 : (sum * 2 <= n * 5);		/* average <= 2.5 */
}

// [D] [T]
static const char* PedPalModelName(int i)
{
	static const char* names[17] = {
		"TORSO", "HEAD", "U_ARM_RIGHT", "L_ARM_RIGHT", "HAND_RIGHT",
		"THIGH_RIGHT", "CALF_RIGHT", "FOOT_LEFT", "U_ARM_LEFT", "L_ARM_LEFT",
		"HAND_LEFT", "THIGH_LEFT", "CALF_LEFT", "FOOT_RIGHT", "NECK", "HIPS", "BAG"
	};

	return (i >= 0 && i < 17) ? names[i] : "?";
}

// [D] [T]
void jer_ped_palette_reset(void)
{
	gPedPalPairCount = 0;
	gPedPalTeams = 0;
	gPedPalCurrent = -1;
	gPedPalActive = 0;
}

// JERICHO-HOOK: record which CLUT entries the Tanner body uses, and their stock
// values, so a per-instance palette can be swapped in. Must run before anything
// draws those models - ConvertPolygonTypes rewrites the poly ids in place, so the
// `id & 31` type nibble is only meaningful on a fresh model.
void jer_ped_palette_init(void)
{
	MODEL* m;
	PL_POLYFT4* polys;
	int probe = getenv("JER_PALETTE_PROBE") != NULL;
	int i, j, k, textured;

	jer_ped_palette_reset();

	if (probe)
		jer_log("palette probe: --- Tanner palette footprint ---\n");

	for (i = 0; i < 17; i++)
	{
		m = pmTannerModels[i];
		textured = 0;

		/* the head is drawn by a separate call (DoCivHead) which applies its own
		 * palette, so it is deliberately excluded: a team-coloured body keeps the
		 * stock face. */
		if (i == 1)
			continue;

		if (m == NULL)
		{
			if (probe)
				jer_log("palette probe: %-11s (not in this level)\n", PedPalModelName(i));
			continue;
		}

		polys = GET_MODEL_DATA(PL_POLYFT4, m, poly_block);

		for (j = m->num_polys; j > 0; j--)
		{
			u_char ptype = polys->id & 31;

			if (ptype == 11 || ptype == 21 || ptype == 23)
			{
				for (k = 0; k < gPedPalPairCount; k++)
				{
					if (gPedPalPairs[k].set == polys->texture_set && gPedPalPairs[k].id == polys->texture_id)
						break;
				}

				if (k == gPedPalPairCount && gPedPalPairCount < PED_PAL_MAX_PAIRS)
				{
					RECT16 src;
					u_short entries[16];

					gPedPalPairs[k].set = polys->texture_set;
					gPedPalPairs[k].id = polys->texture_id;
					gPedPalPairs[k].stock = texture_cluts[polys->texture_set][polys->texture_id];
					memset(gPedPalPairs[k].row, 0, sizeof(gPedPalPairs[k].row));

					/* outfit takes the team colour, skin keeps its own */
					src.x = (short)((gPedPalPairs[k].stock & 0x3f) * 16);
					/* 10-bit Y, not 9: a palette may live in the VRAM arena at rows
					 * 512..1023 (cars.h JER_VRAM_HALF_Y), and masking to 0x1ff would
					 * fold such an id back onto a top-half row and read the wrong one. */
					src.y = (short)((gPedPalPairs[k].stock >> 6) & 0x3ff);
					src.w = 16;
					src.h = 1;

					StoreImage(&src, (u_long*)entries);

					gPedPalPairs[k].recolour = (u_char)PedPalRowIsOutfit(entries);

					gPedPalPairCount++;
				}

				textured++;
			}

			polys = (PL_POLYFT4*)((char*)polys + PolySizes[ptype]);
		}

		if (probe)
			jer_log("palette probe: %-11s polys=%d textured=%d\n", PedPalModelName(i), (int)m->num_polys, textured);
	}

	if (probe)
	{
		for (k = 0; k < gPedPalPairCount; k++)
			jer_log("palette probe:    set=%d id=%d stock=0x%04x %s\n",
				gPedPalPairs[k].set, gPedPalPairs[k].id, gPedPalPairs[k].stock,
				gPedPalPairs[k].recolour ? "outfit (recoloured)" : "skin (left stock)");

		/* the stock rows themselves: how dark is the body actually? Each row is
		 * 16 PSX colours, b<<10|g<<5|r - so a "black suit" shows up as entries
		 * whose five-bit channels are all 0. */
		for (k = 0; k < gPedPalPairCount; k++)
		{
			RECT16 src;
			u_short entries[16];
			int e;

			src.x = (short)((gPedPalPairs[k].stock & 0x3f) * 16);
			src.y = (short)((gPedPalPairs[k].stock >> 6) & 0x3ff);
			src.w = 16;
			src.h = 1;

			StoreImage(&src, (u_long*)entries);

			jer_log("palette probe:    row set=%d id=%d:", gPedPalPairs[k].set, gPedPalPairs[k].id);

			for (e = 0; e < 16; e++)
			{
				int r5 = entries[e] & 31;
				int g5 = (entries[e] >> 5) & 31;
				int b5 = (entries[e] >> 10) & 31;
				int lum = (r5 * 77 + g5 * 150 + b5 * 29) >> 8;

				jer_log(" %d[%d,%d,%d/l%d]", e, r5, g5, b5, lum);
			}

			jer_log("\n");
		}

		/* the next free CLUT row: clutpos is the engine's cursor into the
		 * 960..1023 strip, 4 rows per scanline, y = 256..511. Logged BEFORE the
		 * cache check below, which allocates rows of its own. */
		jer_log("palette probe: %d pair(s); next free CLUT row (%d,%d), %d of %d rows used\n",
			gPedPalPairCount, clutpos.x, clutpos.y,
			(clutpos.y - 256) * 4 + (clutpos.x - 960) / 16, (512 - 256) * 4);

		/* the cache key must keep strength 0 and 256 apart: they are opposite
		 * extremes (identity vs outright), so a key that truncates strength to a
		 * byte would hand back the first for the second */
		if (gPedPalPairCount == 0)
		{
			jer_log("palette probe: cache check skipped - no CLUT pairs recorded\n");
		}
		else
		{
			int h0 = jer_ped_palette_team(255, 0, 0, 0);
			int h256 = jer_ped_palette_team(255, 0, 0, 256);

			jer_log("palette probe: cache check - strength 0 -> handle %d, strength 256 -> handle %d (must differ)\n",
				h0, h256);
			jer_log("palette probe: cache check - re-asking 256 -> handle %d (must equal the one above)\n",
				jer_ped_palette_team(255, 0, 0, 256));
		}
	}
}

// [D] [T]
int jer_ped_palette_pairs(void)
{
	return gPedPalPairCount;
}

// JERICHO-HOOK: build (or reuse) the palette for a team colour. Returns a handle
// >= 0, or -1 when nothing was recorded or VRAM is exhausted.
int jer_ped_palette_team_colour(JER_COLOUR colour, int strength)
{
	JER_COLOUR c = jer_colour_make(colour.r, colour.g, colour.b);	/* clamp 0..255 */
	u_short rows[PED_PAL_MAX_PAIRS];
	int r = c.r, g = c.g, b = c.b;
	int t, i, n = 0;

	if (gPedPalPairCount == 0)
		return -1;

	/* clamp to what the row builder accepts, so the cache key is the value actually
	 * used rather than the caller's raw one (a strength of 300 would otherwise
	 * allocate a second slot with byte-identical output) */
	if (strength < 0)
		strength = 0;
	if (strength > 256)
		strength = 256;

	/* The cache key is the whole request, floor included. Packing it into an int
	 * would collide strength 256 with 0 (they are opposite extremes: outright vs
	 * identity), and leaving the floor out would hand back rows built at the old
	 * floor after jer_ped_palette_set_floor. */
	for (t = 0; t < gPedPalTeams; t++)
	{
		if (gPedPalKey[t][0] == r && gPedPalKey[t][1] == g && gPedPalKey[t][2] == b &&
			gPedPalKey[t][3] == strength && gPedPalKey[t][4] == gPedPalFloor)
			return t;
	}

	if (gPedPalTeams >= JER_PED_PAL_MAX_TEAMS)
		return -1;

	/* build every row before committing: a half-built team would leave the body
	 * with a mix of team and stock palettes. Only the outfit rows are recoloured -
	 * skin keeps its own colours. */
	for (i = 0; i < gPedPalPairCount; i++)
	{
		if (!gPedPalPairs[i].recolour)
			continue;

		rows[i] = JerichoMakeClutRow(gPedPalPairs[i].stock, r, g, b, strength, gPedPalFloor);

		if (rows[i] == 0)
		{
			jer_log("ped palette: no VRAM row for %d,%d,%d (entry %d)\n", r, g, b, i);
			return -1;
		}

		n++;
	}

	if (n == 0)
		return -1;		/* no outfit row to recolour */

	jer_log("ped palette: team %d,%d,%d @%d floor=%d ->", r, g, b, strength, gPedPalFloor);

	for (i = 0; i < gPedPalPairCount; i++)
	{
		if (!gPedPalPairs[i].recolour)
			continue;

		jer_log(" set=%d id=%d stock=0x%04x row=0x%04x",
			gPedPalPairs[i].set, gPedPalPairs[i].id, gPedPalPairs[i].stock, rows[i]);
	}

	jer_log("\n");

	for (i = 0; i < gPedPalPairCount; i++)
	{
		if (!gPedPalPairs[i].recolour)
			continue;

		gPedPalPairs[i].row[gPedPalTeams] = rows[i];
	}

	gPedPalKey[gPedPalTeams][0] = r;
	gPedPalKey[gPedPalTeams][1] = g;
	gPedPalKey[gPedPalTeams][2] = b;
	gPedPalKey[gPedPalTeams][3] = strength;
	gPedPalKey[gPedPalTeams][4] = gPedPalFloor;

	return gPedPalTeams++;
}

// JERICHO-HOOK: add the CLUT pairs named by the imported Jericho models to the
// live palette table WITHOUT resetting it. Existing cached teams keep their rows;
// each new recolourable pair gets a row per existing team. The head is skipped
// for the same reason Tanner's is: it is drawn separately and keeps skin.
//
// Returns 0 when the pair table or the CLUT strip is full, so the caller can
// refuse the character import rather than promise a colour it cannot apply.
static int jer_ped_palette_extend_model(MODEL* m, int mi);

int jer_ped_palette_extend_jericho(void)
{
	int e, mi;

	/* Every JMPPED entry, and its baked legs + hands too: those polys carry the
	 * entry's own page sets, so a pair left out here is a part that never takes
	 * the team colour (the "only the hips tint" / "everything but the hips" bug). */
	for (e = 0; e < JER_PED_MAX_ENTRIES; e++)
	{
		if (pmJerichoModels[e][0] == NULL)
			continue;

		for (mi = 0; mi < 6; mi++)
		{
			if (mi == 1)		/* JERI_HEAD: drawn by DoCivHead, keeps skin */
				continue;
			if (!jer_ped_palette_extend_model(pmJerichoModels[e][mi], mi))
				return 0;
		}

		for (mi = 0; mi < 6; mi++)
			if (!jer_ped_palette_extend_model(pmJerichoLegModels[e][mi], 6 + mi))
				return 0;

		for (mi = 0; mi < 2; mi++)
			if (!jer_ped_palette_extend_model(pmJerichoHandModels[e][mi], 12 + mi))
				return 0;

		if (!jer_ped_palette_extend_model(pmJerichoHipsModels[e], 14))
			return 0;
	}

	return 1;
}

static int jer_ped_palette_extend_model(MODEL* m, int mi)
{
	{
		PL_POLYFT4* polys;
		int j;


		if (m == NULL)
			return 1;

		polys = GET_MODEL_DATA(PL_POLYFT4, m, poly_block);

		for (j = m->num_polys; j > 0; j--)
		{
			u_char ptype = polys->id & 31;

			if (ptype == 11 || ptype == 21 || ptype == 23)
			{
				int set = polys->texture_set;
				int id = polys->texture_id;
				int k;

				for (k = 0; k < gPedPalPairCount; k++)
				{
					if (gPedPalPairs[k].set == set && gPedPalPairs[k].id == id)
						break;
				}

				if (k == gPedPalPairCount)
				{
					RECT16 src;
					u_short entries[16];
					u_short rows[JER_PED_PAL_MAX_TEAMS];
					int t;

					if (gPedPalPairCount >= PED_PAL_MAX_PAIRS)
					{
						jer_log("ped palette: pair table full at part %d - left stock colour\n", mi);
						return 1;	/* non-fatal: that part just keeps its stock colour */
					}

					for (t = 0; t < gPedPalTeams; t++)
						rows[t] = 0;

					/* Read the stock row after the page pin, so this is the
					 * imported page's CLUT, not the host's. */
					src.x = (short)((texture_cluts[set][id] & 0x3f) * 16);
					src.y = (short)((texture_cluts[set][id] >> 6) & 0x3ff);
					src.w = 16;
					src.h = 1;

					StoreImage(&src, (u_long*)entries);

					gPedPalPairs[k].set = (u_char)set;
					gPedPalPairs[k].id = (u_char)id;
					gPedPalPairs[k].stock = texture_cluts[set][id];
					memset(gPedPalPairs[k].row, 0, sizeof(gPedPalPairs[k].row));
					gPedPalPairs[k].recolour = (u_char)PedPalRowIsOutfit(entries);

					if (gPedPalPairs[k].recolour)
					{
						for (t = 0; t < gPedPalTeams; t++)
						{
							rows[t] = JerichoMakeClutRow(gPedPalPairs[k].stock,
								gPedPalKey[t][0], gPedPalKey[t][1], gPedPalKey[t][2],
								gPedPalKey[t][3], gPedPalKey[t][4]);

							if (rows[t] == 0)
							{
								jer_log("ped palette: no CLUT row extending pair set=%d id=%d for team %d\n",
									set, id, t);
								return 0;
							}
						}
					}

					for (t = 0; t < gPedPalTeams; t++)
						gPedPalPairs[k].row[t] = rows[t];

					gPedPalPairCount++;
				}
			}

			polys = (PL_POLYFT4*)((char*)polys + PolySizes[ptype]);
		}
	}

	return 1;
}

/* JERICHO: install the imported six models into the live skeleton pipeline.
 * Refuses unless every one is present, so SetSkelModelPointers can never be
 * called with a NULL pModel. StoreVertexLists runs BEFORE the rebind because the
 * draw reads cJerichoVNumbers/vJerichoList, not the model blobs directly. */
int JerPedInstallModels(void)
{
	int i, e, entries = 0;

	for (e = 0; e < JER_PED_MAX_ENTRIES; e++)
	{
		if (pmJerichoModels[e][0] != NULL)
			entries = e + 1;
	}

	if (entries == 0)
		return 0;

	if (!jer_ped_palette_extend_jericho())
		return 0;

	for (e = 0; e < entries; e++)
	{
		for (i = 0; i < 6; i++)
		{
			if (pmJerichoModels[e][i] == NULL)
				return 0;
		}

		StoreVertexLists(e);
	}

	SetSkelModelPointersForEntry(OTHER_MODEL, 0);
	gJerPedSkeletonGeneration++;

	return 1;
}

// The (r,g,b) form of the same call. It only unpacks into the colour type, so
// there is ONE implementation and ONE cache; new code should use the _colour
// form. Kept because cainescrossfire (and older callers) use it.
int jer_ped_palette_team(int r, int g, int b, int strength)
{
	return jer_ped_palette_team_colour(jer_colour_make(r, g, b), strength);
}

// JERICHO-HOOK: how far the dark end of the palette is lifted (0..31). 0 keeps
// the source brightness, 31 is a flat team colour.
void jer_ped_palette_set_floor(int floor5)
{
	if (floor5 < 0)
		floor5 = 0;
	if (floor5 > 31)
		floor5 = 31;

	gPedPalFloor = floor5;
}

// [D] [T]
int jer_ped_palette_floor(void)
{
	return gPedPalFloor;
}

// [D] [T]
void jer_ped_palette_select(int handle)
{
	gPedPalCurrent = (handle >= 0 && handle < gPedPalTeams) ? handle : -1;
}

// [D] [T]
int jer_ped_palette_selected(void)
{
	return gPedPalCurrent;
}

// JERICHO-HOOK: swap the selected team's rows into texture_cluts for one draw.
// Balanced with jer_ped_palette_leave; no-ops when nothing is selected.
void jer_ped_palette_enter(void)
{
	int i;

	if (gPedPalCurrent < 0 || gPedPalActive)
		return;

	for (i = 0; i < gPedPalPairCount; i++)
	{
		int set, id;

		if (!gPedPalPairs[i].recolour)
			continue;

		set = gPedPalPairs[i].set;
		id = gPedPalPairs[i].id;

		gPedPalSaved[i] = texture_cluts[set][id];

		/* the table must still hold the stock row: if it does not, a previous
		 * draw's swap leaked out of its bracket */
		if (gPedPalSaved[i] != gPedPalPairs[i].stock)
		{
			jer_log("ped palette: LEAK set=%d id=%d expected 0x%04x found 0x%04x\n",
				set, id, gPedPalPairs[i].stock, gPedPalSaved[i]);
		}

		texture_cluts[set][id] = gPedPalPairs[i].row[gPedPalCurrent];
	}

	gPedPalActive = 1;
}

// JERICHO-HOOK: put the stock rows back.
void jer_ped_palette_leave(void)
{
	int i;

	if (!gPedPalActive)
		return;

	for (i = 0; i < gPedPalPairCount; i++)
	{
		if (!gPedPalPairs[i].recolour)
			continue;

		texture_cluts[gPedPalPairs[i].set][gPedPalPairs[i].id] = gPedPalSaved[i];
	}

	gPedPalActive = 0;
}

// [D] [T]
void InitTanner(void)
{
	JerPedImportReset();

	pmTannerModels[0] = FindModelPtrWithName("TORSO");
	pmTannerModels[1] = FindModelPtrWithName("HEAD");
	pmTannerModels[2] = FindModelPtrWithName("U_ARM_RIGHT");
	pmTannerModels[3] = FindModelPtrWithName("L_ARM_RIGHT");
	pmTannerModels[4] = FindModelPtrWithName("HAND_RIGHT");
	pmTannerModels[5] = FindModelPtrWithName("THIGH_RIGHT");
	pmTannerModels[6] = FindModelPtrWithName("CALF_RIGHT");
	pmTannerModels[7] = FindModelPtrWithName("FOOT_LEFT");
	pmTannerModels[8] = FindModelPtrWithName("U_ARM_LEFT");
	pmTannerModels[9] = FindModelPtrWithName("L_ARM_LEFT");
	pmTannerModels[10] = FindModelPtrWithName("HAND_LEFT");
	pmTannerModels[11] = FindModelPtrWithName("THIGH_LEFT");
	pmTannerModels[12] = FindModelPtrWithName("CALF_LEFT");
	pmTannerModels[13] = FindModelPtrWithName("FOOT_RIGHT");
	pmTannerModels[14] = FindModelPtrWithName("NECK");
	pmTannerModels[15] = FindModelPtrWithName("HIPS");
	pmTannerModels[16] = FindModelPtrWithName("BAG");

	pmJerichoModels[0][0] = FindModelPtrWithName("JERI_TORSO");
	pmJerichoModels[0][1] = FindModelPtrWithName("JERI_HEAD");
	pmJerichoModels[0][2] = FindModelPtrWithName("JERI_U_ARM_LEFT");
	pmJerichoModels[0][3] = FindModelPtrWithName("JERI_L_ARM_LEFT");
	pmJerichoModels[0][4] = FindModelPtrWithName("JERI_U_ARM_RIGHT");
	pmJerichoModels[0][5] = FindModelPtrWithName("JERI_L_ARM_RIGHT");

	jer_ped_palette_init();

	SetSkelModelPointers(TANNER_MODEL);
	vStored = 0;	/* fresh level models: the only time the Tanner rest snapshot is valid */
	StoreVertexLists(0);

	numTannerPeds = 0;
	bKillTanner = 0;
	bKilled = 0;
}

// [D] [T]
void SetTannerPosition(VECTOR* pVec)
{
	LPPEDESTRIAN pPed;

	pPed = pUsedPeds;
	while (pPed)
	{
		if (pPed->pedType == TANNER_MODEL || ActiveCheats.cheat12 && pPed->pedType == OTHER_MODEL)
		{
			pPed->position.vx = pVec->vx;
			pPed->position.vy = -pVec->vy;
			pPed->position.vz = pVec->vz;

			MainPlayer.pos[0] = pVec->vx;
			MainPlayer.pos[1] = pVec->vy;
			MainPlayer.pos[2] = pVec->vz;
		}

		pPed = pPed->pNext;
	}
}

// [D] [T]
void InitPedestrians(void)
{
	int loop;
	SEATEDPTR seatedptr;

	memset((u_char*)pedestrians, 0, sizeof(pedestrians));
	jer_civ_reset_all();	/* JERICHO: the pool was wiped, so every skeleton flag with it */
	DestroyPedestrians();

	LPPEDESTRIAN lastPed = &pedestrians[0];

	lastPed->pPrev = NULL;

	for (loop = 1; loop < MAX_PEDESTRIANS; loop++)
	{
		LPPEDESTRIAN currPed = &pedestrians[loop];

		lastPed->pNext = currPed;
		currPed->pPrev = lastPed++;
	}

	lastPed->pNext = NULL;

	pUsedPeds = NULL;
	pFreePeds = pedestrians;

	seated_count = 0;

	seatedptr = seated_pedestrian;
	if (seatedptr != NULL)
	{
		while (seatedptr->rotation != 9999)
		{
			seatedptr->index = 0;

			seated_count++;
			seatedptr++;
		}
	}

	maxSeated = seated_count;
	numTannerPeds = 0;
	pinginPedAngle = 0;
	seated_count = 0;
	ping_in_pedestrians = 1;
	numCopPeds = 0;
}

// [D] [T]
void DestroyPedestrians(void)
{
	while (pUsedPeds)
	{
		if (pUsedPeds->pedType == TANNER_MODEL || ActiveCheats.cheat12 && pUsedPeds->pedType == OTHER_MODEL)
			numTannerPeds--;

		DestroyPedestrian(pUsedPeds);
	}

	num_pedestrians = 0;
}

// [D] [T]
void DestroyCivPedestrians(void)
{
	LPPEDESTRIAN pPed;
	LPPEDESTRIAN pHPed;

	pPed = pUsedPeds;
	while (pPed != NULL)
	{
		pHPed = pPed->pNext;

		if (pPed->pedType == CIVILIAN)
		{
			DestroyPedestrian(pUsedPeds);
			num_pedestrians--;
		}

		pPed = pHPed;
	}
}


// [D] [T]
void DestroyPedestrian(LPPEDESTRIAN pPed)
{
	jer_civ_destroyed(pPed);	/* JERICHO: a skeleton civilian's module state and flag go with it */

	if (pPed->flags & 8)
		numCopPeds--; // or road block pedestrians

	pPed->flags = 0;
	pPed->dir.vz = 0;
	pPed->dir.vy = 0;
	pPed->dir.vx = 0;

	if (pPed == pUsedPeds)
	{
		pUsedPeds = pPed->pNext;

		if (pUsedPeds)	// [A] is this valid? Or it was by Reflections?
			pUsedPeds->pPrev = NULL;

		pPed->pNext = pFreePeds;

		if (pFreePeds)
			pFreePeds->pPrev = pPed;
	}
	else
	{
		if (pPed->pPrev)
			pPed->pPrev->pNext = pPed->pNext;

		if (pPed->pNext)
			pPed->pNext->pPrev = pPed->pPrev;

		pPed->pNext = pFreePeds;
		if (pFreePeds)
			pFreePeds->pPrev = pPed;
		pPed->pPrev = NULL;
	}

	pFreePeds = pPed;

	if (pPed->type == PED_ACTION_CIVSIT)
		seated_pedestrian[pPed->seat_index].index = 0;		// [A] removed check

	pPed->doing_turn = 0;

	num_pedestrians--;
}

// [D] [T]
int PedSurfaceType(VECTOR* ped_pos)
{
	sdPlane* sfc_ptr;
	sfc_ptr = sdGetCell(ped_pos);

	if (!sfc_ptr)
		return 0;

	return sfc_ptr->surface;
}

// [D] [T]
LPPEDESTRIAN CreatePedestrian(void)
{
	LPPEDESTRIAN pNewPed;
	pNewPed = pFreePeds;

	if (pFreePeds != NULL)
	{
		if (pFreePeds->pNext != NULL)
			pFreePeds->pNext->pPrev = NULL;

		pFreePeds = pFreePeds->pNext;
		if (pUsedPeds != NULL)
			pUsedPeds->pPrev = pNewPed;

		pNewPed->pPrev = NULL;
		pNewPed->pNext = pUsedPeds;
		pNewPed->pedEntry = 0;

		// [JERICHO] a pooled slot kept its previous padId (InitPedestrians memsets the pool
		// to 0 and DestroyPedestrian never clears it), so every ambient civilian read as
		// "player 0's ped": PED_MOVE fired for it and a module learned a civilian as the
		// player (the d2pl follower trailed the nearest pedestrian), jer_npc_nearest skipped
		// it as "a player", and ActivatePlayerPedestrian could adopt it as the player's own.
		// -1 = no player. Player peds set padId right after this call.
		pNewPed->padId = -1;

		num_pedestrians++;
		pUsedPeds = pNewPed;

		return pNewPed;
	}

	return NULL;
}


// [D] [T]
void PlaceRoadBlockCops(void)
{
	int wbody;
	int lbody;
	int cs, sn;
	u_int dir;
	CAR_DATA* cp;
	CAR_DATA* pCar;
	int i;
	int numCops;
	CAR_DATA* pCopCars[16];
	LONGVECTOR4 disp;

	if (numCopPeds >= 8)
		return;

	numCops = 0;

	cp = car_data;
	do {
		if (cp->controlFlags & CONTROL_FLAG_COP_SLEEPING)
			pCopCars[numCops++] = cp;

		cp++;
	} while (cp < &car_data[MAX_CARS]);

	for (i = 0; i < numCops; i++)
	{
		pCar = pCopCars[i];

		sn = rsin(pCar->hd.direction);
		cs = rcos(pCar->hd.direction);

		disp[0] = pCar->hd.where.t[0] - MainPlayer.pos[0];
		disp[1] = MainPlayer.pos[1] - pCar->hd.where.t[1];
		disp[2] = pCar->hd.where.t[2] - MainPlayer.pos[2];

		lbody = car_cosmetics[pCar->ap.model].colBox.vz - 120;
		wbody = car_cosmetics[pCar->ap.model].colBox.vx + 400;

		if (FIXED(cs * 0x1000) * disp[0] - FIXED(sn * 0x1000) * disp[2] + 0x800 < 0)
			wbody = -wbody;

		dir = pCar->hd.direction + 2048;
		cs = RCOS(dir);
		sn = RSIN(dir);

		disp[0] = pCar->hd.where.t[0] - (FIXED(wbody * cs) - FIXED(lbody * sn));
		disp[1] = -pCar->hd.where.t[1];
		disp[2] = pCar->hd.where.t[2] + FIXED(wbody * sn) + FIXED(lbody * cs);

		if (CreatePedAtLocation(&disp, 12) != 0)
			numCopPeds++;

		disp[0] = pCar->hd.where.t[0] - (FIXED(wbody * cs) - FIXED(-lbody * sn));
		disp[1] = -pCar->hd.where.t[1];
		disp[2] = pCar->hd.where.t[2] + FIXED(wbody * sn) + FIXED(-lbody * cs);

		if (CreatePedAtLocation(&disp, 13) != 0)
			numCopPeds++;
	}
}

// [D] [T]
int CreatePedAtLocation(LONGVECTOR4* pPos, int pedType)
{
	LPPEDESTRIAN pPed;

	if (num_pedestrians >= gJerPedMaxPlaced)
		return 0;

	pPed = CreatePedestrian();

	if (pPed == NULL)
		return 0;

	pPed->position.vx = (*pPos)[0];
	pPed->position.vy = (*pPos)[1];
	pPed->position.vz = (*pPos)[2];

	pPed->pedType = CIVILIAN;

	pPed->dir.vz = 0;
	pPed->dir.vx = 0;
	pPed->dir.vy = 0;
	pPed->type = (PED_ACTION_TYPE)pedType;
	pPed->flags = 0;

	pPed->fpRestState = fpPedPersonalityFunctions[12];

	if (pedType == 8)
	{
		pPed->flags = 0;
		pPed->fpRestState = fpPedPersonalityFunctions[7];
	}
	else if (pedType >= 8 && pedType <= 13)
	{
		pPed->flags = 8;
		pPed->pallet = 85;
	}

	pPed->fpAgitatedState = NULL;
	SetupPedMotionData(pPed);

	if (pPed->type == PED_ACTION_COPSTAND)
	{
		pPed->position.vy = -(*pPos)[1];
		pPed->position.vy = -98 - MapHeight((VECTOR*)&pPed->position);
	}
	else  if (pPed->type == PED_ACTION_COPCROUCH)
	{
		pPed->position.vy = -(*pPos)[1];
		pPed->position.vy = -62 - MapHeight((VECTOR*)&pPed->position);
	}

	return 1;
}


// [D] [T]
void DrawAllPedestrians(void)
{
	LPPEDESTRIAN pPed;

	pPed = pUsedPeds;
	while (pPed != NULL)
	{
		if (PositionVisible((VECTOR*)&pPed->position) &&
			FrustrumCheck((VECTOR*)&pPed->position, 60) != -1)
		{
			if (pPed->pedType == TANNER_MODEL)
			{
				if (!bKillTanner)
					DrawTanner(pPed);
			}
			else if (pPed->pedType == OTHER_MODEL)
			{
				if (!bKillTanner)
					DrawCharacter(pPed);
			}
			else if (pPed->pedType == OTHER_SPRITE)
			{
				DrawCharacter(pPed);
			}
			else if (gJerCivSkeletonOn && jer_civ_skeletal(pPed))
			{
				/* JERICHO: a promoted civilian wears the Tanner skeleton (jer_civ_promote) */
				DrawSkelCiv(pPed);
			}
			else
			{
				DrawCiv(pPed);
			}
		}

		pPed = pPed->pNext;
	}

	/*
	pPed = pUsedPeds;
	while (pPed != NULL)
	{
		if (pPed->pedType < OTHER_SPRITE && PedVisible(pPed, 60))
		{
			if (!bKillTanner)
				DrawTanner(pPed);
		}

		pPed = pPed->pNext;
	}*/
}

// [D] [T]
int TannerActionHappening(void)
{
	LPPEDESTRIAN pPed = MainPlayer.pPed;

	if (pPed && pPed->type == PED_ACTION_PRESSBUTTON)
		return pPed->frame1 == 14;

	return 0;
}

int bAvoidTanner = 0;
int bAvoidBomb = -1;

// [D] [T]
void ControlPedestrians(void)
{
	CAR_DATA* pCar;
	LPPEDESTRIAN pPed;
	LPPEDESTRIAN pPedNext;

	pPed = pUsedPeds;

	while (pPed)
	{
		pPedNext = pPed->pNext;	// in case if ped gets removed

		if (pPed->pedType == CIVILIAN)
		{
			CalculatePedestrianInterest(pPed);

			if (pPed->fpAgitatedState == NULL)
				(*pPed->fpRestState)(pPed);
			else
				(*pPed->fpAgitatedState)(pPed);

			if (pPed->type != PED_ACTION_GETINCAR)
			{
				pCar = CheckForCar(pPed);

				/* JERICHO: a skeleton civilian may be left for the car to hit (jer_civ_dodge_vetoed) */
				if (pCar && !jer_civ_dodge_vetoed(pPed, pCar))
					SetupCivJump(pPed, pCar);
			}

			if (bAvoidTanner == 0)
			{
				if (bAvoidBomb != -1)
				{
					SetupCivJump(pPed, NULL);
					bAvoidBomb = -1;
				}
			}
			else
			{
				SetupCivJump(pPed, NULL);
				bAvoidTanner = 0;
			}
		}

		pPed = pPedNext;
	}

	pPed = pUsedPeds;

	// remove peds with PingOut
	while (pPed)
	{
		if (pPed->pedType == CIVILIAN && (PingOutPed(pPed) != 0 || (pPed->flags & 1U) != 0))
		{
			pHold = pPed->pNext;
			DestroyPedestrian(pPed);
			pPed = pHold;
		}
		else
		{
			pPed = pPed->pNext;
		}
	}
}


// [D] [T]
void AnimatePed(LPPEDESTRIAN pPed)
{
	int dir;
	VECTOR vec;

	if (pauseflag)
		return;

	vec.vx = pPed->position.vx;
	vec.vz = pPed->position.vz;
	vec.vy = -pPed->position.vy;

	if (pPed->type != PED_ACTION_SIT)
	{
		if (pPed->pedType == CIVILIAN && (pPed->flags & 0x8000U) != 0)
			pPed->position.vy = -60 - MapHeight(&vec);
		else
			pPed->position.vy = -130 - MapHeight(&vec);
	}

	// JERICHO-HOOK: the module's final word on the run speed before the
	// position advances — ProcessTannerPad and the runner re-armed
	// MAXRUNSPEED above, so only a write made HERE survives the advance.
	// Gate on the JERICHO ped ownership rule (the player's ped or a
	// module-owned ped), NOT on a model id: the player can be the other
	// player model (mp's custom character) and still be driven here.
	if (pPed->padId >= 0 || jer_npc_owned(pPed))
	{
		JER_ARGS_PED_MOVE jerMove;

		jerMove.ped = pPed;
		jerMove.padId = pPed->padId;
		jer_fire(JER_EVENT_PED_MOVE, &jerMove);
	}

	if (pPed->speed < 0)
	{
		dir = pPed->dir.vy;
		pPed->position.vx -= FIXED(pPed->speed * RSIN(dir));
		pPed->position.vz -= FIXED(pPed->speed * RCOS(-dir));
	}
	else
	{
		dir = pPed->dir.vy - 2048;
		pPed->position.vx += FIXED(pPed->speed * RSIN(dir));
		pPed->position.vz += FIXED(pPed->speed * RCOS(dir));
	}

	if (pPed->type != PED_ACTION_SIT &&
		pPed->type != PED_ACTION_COPCROUCH &&
		pPed->type != PED_ACTION_COPSTAND)
	{
		pPed->velocity.vy = 10;
	}

	if ((pPed->flags & 4) /*&& pPed->pedType == TANNER_MODEL*/)
	{
		if (pPed->frame1 == 0)
			pPed->frame1 = 15;

		pPed->frame1--;
	}
	else
	{
		int g_cdNumFrames;
		pPed->frame1++;

		if (pPed->type - 8U < 3)	// [A] TODO: figure out what type it is to have extended frames
			g_cdNumFrames = 31;
		else
			g_cdNumFrames = 16;

		if (pPed->frame1 >= g_cdNumFrames)
			pPed->frame1 = 0;
	}

	if ((pPed->pedType == TANNER_MODEL || (ActiveCheats.cheat12 && pPed->pedType == OTHER_MODEL)) && pPed->type < PED_ACTION_BACK)
	{
		int surfId;
		surfId = PedSurfaceType(&vec);

		// play footstep sounds
		if (surfId != SURF_GRASS && 
			surfId != SURF_WATER && 
			surfId != SURF_SAND && 
			surfId != SURF_DEEPWATER)
		{
			if (pPed->frame1 == 3)
				Start3DSoundVolPitch(-1, SOUND_BANK_TANNER, 0, pPed->position.vx, -pPed->position.vy, pPed->position.vz, -5000, 0x1000);

			if (pPed->frame1 == 11)
				Start3DSoundVolPitch(-1, SOUND_BANK_TANNER, 1, pPed->position.vx, -pPed->position.vy, pPed->position.vz, -5000, 0x1000);
		}
	}

	// [JERICHO] a module stand-in (padId < 0, e.g. mp's remote on-foot player)
	// is nobody's player: ABS(-1) wrote its pose into player[1], which in MP is
	// the first remote player's CAR slot. Skip the write for those.
	if (pPed->pedType != CIVILIAN && !(pPed->padId < 0 && jer_npc_owned(pPed)))
	{
		int padId;
		padId = ABS(pPed->padId);

		player[padId].pos[0] = pPed->position.vx;
		player[padId].pos[1] = -pPed->position.vy;
		player[padId].pos[2] = pPed->position.vz;
	}
}


// [D] [T]
void SetupDoNowt(LPPEDESTRIAN pPed)
{
	pPed->speed = 0;
	pPed->dir.vz = 0;
	pPed->type = PED_ACTION_BACK;

	SetupPedMotionData(pPed);

	pPed->flags |= 0x10;
}

// [D] [T]
void SetupWalker(LPPEDESTRIAN pPed)
{
	pPed->type = PED_ACTION_WALK;
	pPed->speed = 14;
	SetupPedMotionData(pPed);

	pPed->flags |= 0x10;
}

// [D] [T]
void SetupRunner(LPPEDESTRIAN pPed)
{
	pPed->type = PED_ACTION_RUN;
	pPed->frame1 = 0;
	pPed->speed = 40;
	SetupPedMotionData(pPed);

	pPed->flags |= 0x10;
}

// [D] [T]
void SetupBack(LPPEDESTRIAN pPed)
{
	pPed->type = PED_ACTION_WALK;
	pPed->frame1 = 0;
	pPed->speed = -10;
	SetupPedMotionData(pPed);

	pPed->flags |= 0x10;
}

CAR_DATA* pCivCarToGetIn = NULL;

// [D] [T]
void CivGetIn(LPPEDESTRIAN pPed)		// [A] UNUSED
{
	u_int padid;
	DRIVER2_CURVE* curve;
	DRIVER2_STRAIGHT* straight;

	straight = NULL;
	curve = NULL;

	InitCivState(pCivCarToGetIn, NULL);

	if (IS_STRAIGHT_SURFACE(pCivCarToGetIn->ai.c.currentRoad))
		straight = GET_STRAIGHT(pCivCarToGetIn->ai.c.currentRoad);
	else
		curve = GET_CURVE(pCivCarToGetIn->ai.c.currentRoad);

	pCivCarToGetIn->ai.c.currentLane = CheckChangeLanes(straight, curve, pCivCarToGetIn->ai.c.targetRoute[0].distAlongSegment, pCivCarToGetIn, 0);

	DestroyPedestrian(pPed);
}

// [D] [T]
void CopStand(LPPEDESTRIAN pPed)
{
	VECTOR v;
	v.vx = pPed->position.vx - MainPlayer.pos[0];
	v.vz = pPed->position.vz - MainPlayer.pos[2];

	pPed->frame1 = 0;
	pPed->dir.vy = (1024 - ratan2(v.vz, v.vx)) & 0xfff;
}

int iAllowWatch = 0;

// [D] [T]
void PedDoNothing(LPPEDESTRIAN pPed)
{
	pPed->speed = 0;

	if ((pPed->flags & 0x10) == 0)
	{
		SetupDoNowt(pPed);
		pPed->flags |= 0x10;
	}

	if (tannerPad & TANNER_PAD_GOFORWARD)
	{
		// run forward
		pPed->interest = 0;
		pPed->flags &= ~0x10;
		pPed->fpAgitatedState = fpPedPersonalityFunctions[2];

		SetupRunner(pPed);
	}
	else if (tannerPad & TANNER_PAD_GOBACK)
	{
		// walk back
		pPed->interest = 0;
		pPed->flags &= ~0x10;
		pPed->fpAgitatedState = fpPedPersonalityFunctions[1];

		SetupBack(pPed);
	}
	else if (tannerPad & TANNER_PAD_TURNRIGHT)
	{
		pPed->interest = 0;

		pPed->doing_turn -= 2;

		if (pPed->doing_turn < -tannerTurnMax)
			pPed->doing_turn = -tannerTurnMax;

		pPed->dir.vy = (pPed->dir.vy + 64 - (pPed->doing_turn + tannerTurnMax) * tannerTurnStep) & 0xfff;

		if (pPed->frame1 == 0)
			pPed->frame1 = 15;
		else
			pPed->frame1--;

		pPed->head_rot = 0;
	}
	else if (tannerPad & TANNER_PAD_TURNLEFT)
	{
		pPed->interest = 0;

		pPed->doing_turn += 2;

		if (pPed->doing_turn > tannerTurnMax)
			pPed->doing_turn = tannerTurnMax;

		pPed->dir.vy = (pPed->dir.vy - 64 + (tannerTurnMax - pPed->doing_turn) * tannerTurnStep) & 0xfff;

		if (pPed->frame1 > 14)
			pPed->frame1 = 0;
		else
			pPed->frame1++;

		pPed->head_rot = 0;
	}
	else
	{
		pPed->frame1 = 0;
		pPed->interest += 1;

		if (pPed->doing_turn < 0)
		{
			pPed->doing_turn += 2;

			if (pPed->doing_turn > 0)
				pPed->doing_turn = 0;
		}

		if (pPed->doing_turn > 0)
		{
			pPed->doing_turn -= 2;

			if (pPed->doing_turn < 0)
				pPed->doing_turn = 0;
		}

		if (pPed->doing_turn != 0)
		{
			if (pPed->doing_turn < 0)
				pPed->dir.vy = (pPed->dir.vy + 64 - (pPed->doing_turn + tannerTurnMax) * tannerTurnStep) & 0xfff;
			else
				pPed->dir.vy = (pPed->dir.vy - 64 + (tannerTurnMax - pPed->doing_turn) * tannerTurnStep) & 0xfff;
		}
	}

	if (pPed->interest > 119)
	{
		pPed->frame1 = 0;
		pPed->type = PED_ACTION_TIME;

		SetupPedMotionData(pPed);

		pPed->flags |= 0x10;
		pPed->fpAgitatedState = fpPedPersonalityFunctions[5];
		pPed->interest = -2;

		if (pPed->type == PED_ACTION_TIME)
			iAllowWatch = 3;

		if (iAllowWatch != 0)
			iAllowWatch--;
	}
}

// [D] [T]
void PedUserRunner(LPPEDESTRIAN pPed)
{
	if ((pPed->flags & 0x10U) == 0)
	{
		SetupRunner(pPed);
	}

	if (tannerPad & TANNER_PAD_GOFORWARD)
	{
		if (bStopTanner == 0)
			pPed->speed = 40 - (tannerDeathTimer >> 1);
		else
			pPed->speed = 0;
	}
	else
	{
		pPed->dir.vz = 0;
		pPed->speed = 0;
		pPed->fpAgitatedState = NULL;
		pPed->flags &= ~0x10;
	}

	if (tannerPad & TANNER_PAD_TURNRIGHT)
	{
		if (pPed->dir.vz > -80)
			pPed->dir.vz -= 20;

		pPed->doing_turn -= 2;

		if (pPed->doing_turn < -tannerTurnMax)
			pPed->doing_turn = -tannerTurnMax;

		pPed->head_rot = 0;
		pPed->dir.vy = (pPed->dir.vy + 64 - (pPed->doing_turn + tannerTurnMax) * tannerTurnStep) & 0xfff;
	}
	else if (tannerPad & TANNER_PAD_TURNLEFT)
	{
		if (pPed->dir.vz < 80)
			pPed->dir.vz += 20;

		pPed->doing_turn += 2;

		if (pPed->doing_turn > tannerTurnMax)
			pPed->doing_turn = tannerTurnMax;

		pPed->head_rot = 0;
		pPed->dir.vy = (pPed->dir.vy - 64 + (tannerTurnMax - pPed->doing_turn) * tannerTurnStep) & 0xfff;
	}
	else
	{
		if (pPed->dir.vz < 0)
			pPed->dir.vz += 40;

		if (pPed->dir.vz > 0)
			pPed->dir.vz -= 40;

		if (pPed->doing_turn < 0)
		{
			pPed->doing_turn += 2;
			if (pPed->doing_turn > 0)
				pPed->doing_turn = 0;
		}

		if (pPed->doing_turn > 0)
		{
			pPed->doing_turn -= 2;

			if (pPed->doing_turn < 0)
				pPed->doing_turn = 0;
		}

		pPed->dir.vy = (pPed->dir.vy - 64 + (tannerTurnMax - pPed->doing_turn) * tannerTurnStep) & 0xfff;
	}

	AnimatePed(pPed);
}

// [D] [T]
void PedUserWalker(LPPEDESTRIAN pPed)
{
	if ((pPed->flags & 0x10) == 0)
	{
		SetupWalker(pPed);
	}

	if (tannerPad & TANNER_PAD_GOBACK)
	{
		pPed->speed = -10;
	}
	else
	{
		pPed->type = PED_ACTION_STOPPING;
		pPed->frame1 = 0;
		pPed->speed = 0;
		pPed->fpAgitatedState = NULL;
		pPed->flags &= ~0x10;
	}

	if (tannerPad & TANNER_PAD_TURNRIGHT)
	{
		pPed->head_rot = 0;
		pPed->dir.vy = (pPed->dir.vy + 20) & 0xfff;
	}

	if (tannerPad & TANNER_PAD_TURNLEFT)
	{
		pPed->head_rot = 0;
		pPed->dir.vy = (pPed->dir.vy - 20) & 0xfff;
	}

	AnimatePed(pPed);
}

int iFreezeTimer = 0;
int bFreezeAnimation = 0;
int allreadydone = 0;

// [D] [T]
void PedCarryOutAnimation(LPPEDESTRIAN pPed)
{
	pPed->speed = 0;

	if (tannerPad != 0)
	{
		pPed->frame1 = 0;
		pPed->fpAgitatedState = NULL;
		pPed->flags &= ~0x10;

		bFreezeAnimation = 0;
		pPed->flags &= ~4;
		allreadydone = 0;
	}

	if (bFreezeAnimation == 0)
	{
		AnimatePed(pPed);
	}
	else
	{
		if (iFreezeTimer == 0)
		{
			bFreezeAnimation = 0;
			pPed->flags |= 4;
			iFreezeTimer = 0;
		}

		iFreezeTimer--;
	}

	if ((pPed->flags & 4) == 0)
	{
		if (pPed->frame1 > 14 && bFreezeAnimation == 0)
		{
			if (pPed->type == PED_ACTION_TIME)
			{
				bFreezeAnimation = 1;
				iFreezeTimer = 12;
			}
			else
			{
				pPed->frame1 = 0;
				pPed->fpAgitatedState = NULL;
				pPed->flags &= ~0x10;
			}
		}
	}
	else if (pPed->frame1 == 0)
	{
		pPed->frame1 = 0;
		pPed->fpAgitatedState = NULL;
		pPed->flags &= ~0x10;

		bFreezeAnimation = 0;
		pPed->flags &= ~4;
		allreadydone = 0;
	}
}

CAR_DATA* carToGetIn;
int bReverseYRotation = 0;

// [D] [T]
void PedGetOutCar(LPPEDESTRIAN pPed)
{
	int playerId;

	playerId = pPed->padId;

	pPed->speed = 0;
	pPed->frame1++;

	player[playerId].pos[0] = pPed->position.vx;
	player[playerId].pos[1] = -pPed->position.vy;
	player[playerId].pos[2] = pPed->position.vz;

	if (pPed->frame1 > 14)
	{
		ChangeCarPlayerToPed(playerId);

		pPed->speed = 0;
		pPed->fpAgitatedState = NULL;
		pPed->flags &= ~0x10;
		pPed->dir.vy = (carToGetIn->hd.direction - 2048) & 0xfff;

		bReverseYRotation = 0;
	}
}


int lastCarCameraView = 0;

// [D] [T]
void SetupGetOutCar(LPPEDESTRIAN pPed, CAR_DATA* pCar, int side)
{
	bool entrySide;
	int sn, cs;
	u_int carDir;
	int xOfs;
	int playerId;

	playerId = pPed->padId;

	lastCarCameraView = player[playerId].cameraView;
	pPed->speed = 0;

	sn = rsin(pCar->hd.direction);
	cs = rcos(pCar->hd.direction);

	entrySide = cs * (pCar->hd.where.t[0] - pPed->position.vx) - FIXED(sn * 0x1000) * (pCar->hd.where.t[2] - pPed->position.vz) + 0x800 > -1;

	if (entrySide)
		pPed->dir.vy = (pCar->hd.direction - 1024) & 0xfff;
	else
		pPed->dir.vy = (pCar->hd.direction + 1024) & 0xfff;

	bReverseYRotation = !entrySide;

	if (side == 1)
		xOfs = -400;
	else
		xOfs = 400;

	carDir = pCar->hd.direction + 2048;

	if (NoPlayerControl == 0)
	{
		player[playerId].cameraView = 5;

		player[playerId].cameraPos.vx = pCar->hd.where.t[0] - (FIXED(xOfs * RCOS(carDir)) - FIXED(RSIN(carDir) * 800));
		player[playerId].cameraPos.vy = -200 - pCar->hd.where.t[1];
		player[playerId].cameraPos.vz = pCar->hd.where.t[2] + (FIXED(xOfs * RSIN(carDir)) + FIXED(RCOS(carDir) * 800));
	}

	pPed->frame1 = 0;
	carToGetIn = pCar;
}


// [D] [T]
void SetupGetInCar(LPPEDESTRIAN pPed)
{
	int sn, cs;
	int carDir;
	int xOfs;
	int playerId;
	int entrySide;

	LONGVECTOR4 pos;

	pPed->flags &= ~4;
	pPed->speed = 0;
	pPed->frame1 = 0;

	playerId = pPed->padId;

	sn = rsin(carToGetIn->hd.direction);
	cs = rcos(carToGetIn->hd.direction);

	entrySide = cs * (carToGetIn->hd.where.t[0] - pPed->position.vx) - FIXED(sn * ONE) * (carToGetIn->hd.where.t[2] - pPed->position.vz) + 2048 < 0;

	if (entrySide)
		pPed->dir.vy = (carToGetIn->hd.direction + 1024) & 0xfff;
	else
		pPed->dir.vy = (carToGetIn->hd.direction - 1024) & 0xfff;

	if (pPed->dir.vy > carToGetIn->hd.direction)
		xOfs = -400;
	else
		xOfs = 400;

	carDir = carToGetIn->hd.direction + 2048;

	if (NoPlayerControl == 0 && gInGameCutsceneActive == 0)
	{
		player[playerId].cameraView = 5;
		player[playerId].cameraPos.vx = carToGetIn->hd.where.t[0] - (FIXED(xOfs * RCOS(carDir)) - FIXED(RSIN(carDir) * 800));
		player[playerId].cameraPos.vy = -200 - carToGetIn->hd.where.t[1];
		player[playerId].cameraPos.vz = carToGetIn->hd.where.t[2] + (FIXED(xOfs * RSIN(carDir)) + FIXED(RCOS(carDir) * 800));
	}

	if ((carToGetIn->controlFlags & CONTROL_FLAG_WAS_PARKED) == 0)
	{
		if (carToGetIn->controlType == CONTROL_TYPE_CIV_AI && carToGetIn->ai.c.thrustState == CIV_AI_THRUST_STOP && carToGetIn->ai.c.ctrlState == CIV_AI_CTRL_PARKED)
		{
			carToGetIn->controlFlags |= CONTROL_FLAG_WAS_PARKED;
		}
		else
		{
			pos[0] = player[playerId].pos[0];
			pos[1] = -player[playerId].pos[1];
			pos[2] = player[playerId].pos[2];

			// HEY!
			CreatePedAtLocation(&pos, 8);
			Start3DSoundVolPitch(-1, SOUND_BANK_TANNER, 5, pos[0], pos[1], pos[2], 0, 0x1000);

			carToGetIn->controlFlags |= CONTROL_FLAG_WAS_PARKED;
		}
	}
}

// [D] [T]
void PedGetInCar(LPPEDESTRIAN pPed)
{
	int playerID;

	pPed->speed = 0;

	if (pPed->frame1 < 0xf)
	{
		AnimatePed(pPed);
	}
	else
	{
		playerID = ABS(pPed->padId);

		pPed->speed = 0;
		pPed->fpAgitatedState = NULL;

		pPed->flags &= ~0x10;

		ChangePedPlayerToCar(playerID, carToGetIn);
		DestroyPedestrian(pPed);

		numTannerPeds--;
	}
}

// JERICHO: put the player's own pedestrian away when something OTHER than the walk-up
// path takes them back into a car - mp's pause-menu car change is the case. PedGetInCar
// above does the same three things inline, and all three matter:
//
//   * ChangePedPlayerToCar only stops the PLAYER pointing at the ped (players.c sets
//     pPed = NULL). The ped is a real object in the world, so without DestroyPedestrian
//     the Tanner stays standing exactly where they got out - the "you put me back in the
//     car but did not remove my Tanner" report.
//   * without the counter the destroyed ped still occupies a Tanner slot for good
//     (CreatePedestrian refuses once numTannerPeds > 7), so a session that changes cars a
//     few times while on foot stops being able to produce a ped at all.
//
// Only the caller's OWN player ped is passed in; a remote player's is a stand-in (jer_npc)
// and is not ours to remove here.
void RemovePlayerPedestrian(LPPEDESTRIAN pPed)
{
	if (pPed == NULL)
		return;

	if (pPed->pedType == TANNER_MODEL || (ActiveCheats.cheat12 && pPed->pedType == OTHER_MODEL))
		numTannerPeds--;

	DestroyPedestrian(pPed);
}

// [D] [T]
void SetupPressButton(LPPEDESTRIAN pPed)
{
	pPed->type = PED_ACTION_PRESSBUTTON;
	SetupPedMotionData(pPed);

	pPed->dir.vz = 0;
	pPed->speed = 0;
	pPed->frame1 = 0;
	pPed->fpAgitatedState = PedPressButton;
}

// [D] [T]
void PedPressButton(LPPEDESTRIAN pPed)
{
	if (pPed->frame1 < 15)
	{
		AnimatePed(pPed);
	}
	else
	{
		pPed->type = PED_ACTION_BACK;
		pPed->fpAgitatedState = NULL;
		pPed->frame1 = 0;

		SetupPedMotionData(pPed);
	}
}


// [D] [T]
void SetupTannerSitDown(LPPEDESTRIAN pPed)
{
	pPed->type = PED_ACTION_SIT;
	SetupPedMotionData(pPed);

	pPed->dir.vz = 0;
	pPed->speed = 0;
	pPed->frame1 = 0;
	pPed->fpAgitatedState = TannerSitDown;
}

// [D] [T]
void TannerCameraHandler(LPPEDESTRIAN pPed)
{
	int value;
	int padSteer;
	int padid;

	padid = pPed->padId;

	if (Pads[padid].type == 4)
	{
		padSteer = Pads[padid].mapanalog[0];

		if (padSteer < -32 || padSteer > 32)
		{
			if (padSteer < 0)
				value = -padSteer;
			else
				value = padSteer;

			if (padSteer < 0)
				tannerLookAngle.vy = (value - 32) * -11;
			else
				tannerLookAngle.vy = (value - 32) * 11;
		}
		else
		{
			tannerLookAngle.vy = 0;
		}

		tannerLookAngle.vx = -Pads[padid].mapanalog[1] * 2;

		if (tannerLookAngle.vx < -60)
			tannerLookAngle.vx -= 128;
		else if (tannerLookAngle.vx < 60)
			tannerLookAngle.vx = 0;
	}
	else
	{
		tannerLookAngle.vx = 0;
		tannerLookAngle.vy = 0;
		tannerLookAngle.vz = 0;
	}

	// [A] old non-functioning code bloat removed
}



// [D] [T]
void TannerSitDown(LPPEDESTRIAN pPed)
{
	if (oldCamView != 2 && player[pPed->padId].cameraView == 2)
	{
		camAngle.vx = camera_angle.vx;
		camAngle.vy = camera_angle.vy;
		camAngle.vz = camera_angle.vz;
	}

	// if sit down/standup animation playing
	if (pPed->flags & 4)
	{
		if (pPed->frame1 == 0)
		{
			pPed->frame1 = 0;
			pPed->fpAgitatedState = NULL;
			pPed->flags &= ~0x10;

			tannerLookAngle.vx = 0;
			tannerLookAngle.vy = 0;
			tannerLookAngle.vz = 0;

			bFreezeAnimation = 0;
			pPed->flags &= ~4;
			return;
		}

		pPed->position.vy -= 3;
	}
	else
	{
		if (pPed->frame1 == 15)
		{
			oldCamView = player[pPed->padId].cameraView;
			bFreezeAnimation = 1;

			if (tannerPad & TANNER_PAD_ACTION)
			{
				tracking_car = 1;
				pPed->flags |= 4; // new reverse animation flag
				bFreezeAnimation = 0;

				oldCamView = -1;
			}
			return;
		}

		pPed->position.vy += 3;
	}

	AnimatePed(pPed);
}

// [D] [T]
void CivPedDoNothing(LPPEDESTRIAN pPed)
{
}

// [D] [T]
void SetupCivPedRouteData(VECTOR* pPos)
{
	VECTOR baseLoc;

	baseLoc.vx = pPos->vx;
	baseLoc.vy = pPos->vy;
	baseLoc.vz = pPos->vz;

	pedestrian_roads.pos = GetSurfaceIndex(&baseLoc);

	baseLoc.vz = pPos->vz - 128;
	pedestrian_roads.north = GetSurfaceIndex(&baseLoc);

	baseLoc.vz = pPos->vz + 128;
	pedestrian_roads.south = GetSurfaceIndex(&baseLoc);

	baseLoc.vz = pPos->vz;
	baseLoc.vx = pPos->vx - 128;
	pedestrian_roads.east = GetSurfaceIndex(&baseLoc);

	baseLoc.vx = pPos->vx + 128;
	pedestrian_roads.west = GetSurfaceIndex(&baseLoc);
}

// [D] [T]
void PingInPedestrians(void)
{
	int bFound;
	LPPEDESTRIAN pPed;
	int rnd;
	int pingInDist;
	int i;
	int dx, dz;
	VECTOR randomLoc;
	VECTOR baseLoc;

	if (num_pedestrians >= gJerPedMaxPlaced || pFreePeds == NULL || pFreePeds->pNext == NULL)
		return;

	baseLoc.vx = MainPlayer.pos[0];
	baseLoc.vy = MainPlayer.pos[1];
	baseLoc.vz = MainPlayer.pos[2];

	if (gWeather == WEATHER_NONE && FindSeated() != NULL)
		return;

	for (i = 0; i < 50; i++)
	{
		pinginPedAngle += 81;

		pingInDist = Random2(0) % 128 + 1536;

		randomLoc.vy = baseLoc.vy;
		randomLoc.vx = baseLoc.vx + pingInDist * FIXEDH(RSIN(pinginPedAngle) * 8);
		randomLoc.vz = baseLoc.vz + pingInDist * FIXEDH(RCOS(pinginPedAngle) * 8);

		randomLoc.vy = -MapHeight(&randomLoc);

		if (baseLoc.vy - 512 <= -randomLoc.vy &&
			baseLoc.vy + 512 >= -randomLoc.vy &&
			IsPavement(randomLoc.vx, randomLoc.vy, randomLoc.vz, NULL))
		{
			if (pUsedPeds != NULL)
			{
				pPed = pUsedPeds;

				dx = pPed->position.vx - randomLoc.vx;
				dz = pPed->position.vz - randomLoc.vz;

				bFound = 0;

				while (dx * dx + dz * dz > gJerPedSpacingSq)
				{
					pPed = pPed->pNext;

					if (pPed == NULL)
					{
						bFound = 1;
						break;
					}

					dx = pPed->position.vx - randomLoc.vx;
					dz = pPed->position.vz - randomLoc.vz;
				}
			}
			else
			{
				bFound = 1;
			}

			if (!bFound)
				return;

			if (pFreePeds->pNext == NULL)
				return;

			pPed = CreatePedestrian();

			pPed->flags = 0;
			pPed->position.vx = randomLoc.vx;
			pPed->position.vy = randomLoc.vy;
			pPed->pedType = CIVILIAN;
			pPed->dir.vz = 0;
			pPed->dir.vx = 0;
			pPed->dir.vy = 0;
			pPed->position.vz = randomLoc.vz;

			baseLoc.vx = randomLoc.vx;
			baseLoc.vy = pPed->position.vy;
			baseLoc.vz = pPed->position.vz;

			baseLoc.vy = -MapHeight(&baseLoc);

			SetupCivPedRouteData(&baseLoc);
			PedestrianActionInit_WalkToTarget(pPed);

			pPed->type = PED_ACTION_CIVRUN;

			if (pedestrian_roads.north != -28 &&
				(pPed->type = PED_ACTION_CIVRUN, pedestrian_roads.south != -28) &&
				(pPed->type = PED_ACTION_CIVRUN, pedestrian_roads.east != -28) &&
				(pPed->type = PED_ACTION_CIVWALK, pedestrian_roads.west == -28))
			{
				pPed->type = PED_ACTION_CIVRUN;
			}

			// it might not be correct
			pPed->pallet = (Random2(-28) % 5) + (Random2(-28) % 5) * 16;

			SetupPedMotionData(pPed);

			pPed->fpAgitatedState = NULL;
			pPed->dir.vy = 0;
			pPed->fpRestState = fpPedPersonalityFunctions[7];
			pPed->speed = 0;

			rnd = Random2(0);

			if ((rnd / 6) * 6 != rnd - 3)
				return;

			pPed->flags |= 0x4000;
			return;
		}
	}
}

// [D] [T]
void TannerCollision(LPPEDESTRIAN pPed)
{
	CAR_DATA* pcdTanner;

	if (pPed->type == PED_ACTION_SIT)
		return;

	pcdTanner = &car_data[TANNER_COLLIDER_CARID];

	ClearMem((char*)pcdTanner, sizeof(CAR_DATA));

	pcdTanner->id = TANNER_COLLIDER_CARID;
	pcdTanner->controlType = 6;

	pcdTanner->hd.direction = pPed->dir.vy - 2048 & 4095;

	pcdTanner->hd.oBox.location.vx = pPed->position.vx;
	pcdTanner->hd.where.t[0] = pPed->position.vx;

	pcdTanner->hd.oBox.location.vy = -pPed->position.vy;
	pcdTanner->hd.where.t[1] = -pPed->position.vy;

	pcdTanner->hd.oBox.location.vz = pPed->position.vz;
	pcdTanner->hd.where.t[2] = pPed->position.vz;

	pcdTanner->st.n.linearVelocity[0] = 0;
	pcdTanner->st.n.linearVelocity[1] = 0;
	pcdTanner->st.n.linearVelocity[2] = 0;

	CheckScenaryCollisions(pcdTanner);
	TannerCarCollisionCheck((VECTOR*)&pPed->position, pPed->dir.vy, 0);

	pPed->position.vx = pcdTanner->hd.where.t[0];
	pPed->position.vz = pcdTanner->hd.where.t[2];
}

// [D] [T]
int FindPointOfCollision(CAR_DATA* pCar, LPPEDESTRIAN pPed)
{
	int dx, dz;
	int minZ;
	int maxZ;
	int minX;
	int maxX;

	CDATA2D cd[2];
	static CRET2D collisionResult;
	CAR_COSMETICS* car_cos;

	car_cos = &car_cosmetics[pCar->ap.model];

	cd[0].length[0] = 120;
	cd[0].length[1] = 12;

	cd[0].x.vx = pPed->position.vx;
	cd[0].x.vz = pPed->position.vz;
	cd[0].theta = pPed->dir.vy - 0x800U & 0xfff;

	cd[1].length[0] = car_cos->colBox.vz;
	cd[1].length[1] = car_cos->colBox.vx;

	cd[1].x.vx = pCar->hd.where.t[0];
	cd[1].x.vz = pCar->hd.where.t[2];
	cd[1].theta = pCar->hd.direction;

	if (!bcollided2d(cd))
		return 0;

	bFindCollisionPoint(cd, &collisionResult);

#if defined(COLLISION_DEBUG) && !defined(PSX)
	extern int gShowCollisionDebug;
	if (gShowCollisionDebug)
	{
		extern void Debug_AddLine(VECTOR & pointA, VECTOR & pointB, CVECTOR & color);
		extern void Debug_AddLineOfs(VECTOR & pointA, VECTOR & pointB, VECTOR & ofs, CVECTOR & color);

		CVECTOR bbcv = { 0, 0, 250 };
		CVECTOR rrcv = { 250, 0, 0 };
		CVECTOR yycv = { 250, 250, 0 };

		VECTOR _zero = { 0, 100, 0 };
		VECTOR up = { 0, 200, 0 };

		Debug_AddLineOfs(_zero, up, cd[0].x, rrcv);

		Debug_AddLineOfs(_zero, up, cd[1].x, yycv);

		Debug_AddLineOfs(_zero, up, collisionResult.hit, bbcv);
	}
#endif


	dx = FIXED((collisionResult.hit.vx - cd[1].x.vx) * RCOS(cd[1].theta)) -
		 FIXED((collisionResult.hit.vz - cd[1].x.vz) * RSIN(cd[1].theta));

	dz = FIXED((collisionResult.hit.vx - cd[1].x.vx) * RSIN(cd[1].theta)) +
		 FIXED((collisionResult.hit.vz - cd[1].x.vz) * RCOS(cd[1].theta));

	minX = car_cos->colBox.vx + 96;
	maxX = car_cos->colBox.vx - 96;

	minZ = car_cos->colBox.vz - 480;
	maxZ = car_cos->colBox.vz - 200;

	if (dz > minZ && dz < maxZ &&
		(dx > maxX && dx < minX || dx < -maxX && dx > -minX))
	{
		return 1;
	}

	return 0;
}

// [D] [T]
int TannerCarCollisionCheck(VECTOR* pPos, int dir, int bQuick)
{
	CAR_DATA* cp1;
	LONGVECTOR4 pointVel;
	LONGVECTOR4 reaction;
	LONGVECTOR4 lever;
	int strikeVel;
	SVECTOR boxDisp;
	CAR_COSMETICS* car_cos;
	CAR_DATA* pcdTanner;

	CRET2D collisionResult; // offset 0x30
	CDATA2D cd[2];

	pcdTanner = &car_data[TANNER_COLLIDER_CARID];

	cd[0].length[0] = 60;
	cd[0].length[1] = 60;

	cd[0].x.vx = pPos->vx;
	cd[0].x.vz = pPos->vz;
	cd[0].theta = dir;

	cp1 = &car_data[MAX_CARS - 1];

	do {
		car_cos = &car_cosmetics[cp1->ap.model];

		cd[1].length[0] = car_cos->colBox.vz;
		cd[1].length[1] = car_cos->colBox.vx;
		cd[1].theta = cp1->hd.direction;

		// [A] fix bug with offset box collision
		gte_SetRotMatrix(&cp1->hd.where);
		gte_SetTransMatrix(&cp1->hd.where);

		boxDisp.vx = -car_cos->cog.vx;
		boxDisp.vy = -car_cos->cog.vy;
		boxDisp.vz = -car_cos->cog.vz;

		gte_ldv0(&boxDisp);

		gte_rtv0tr();

		gte_stlvnl(&cd[1].x);

		if (cp1->controlType != CONTROL_TYPE_NONE &&
			ABS(cp1->hd.where.t[1] + pPos->vy) < 500 &&
			bcollided2d(cd))
		{
			if (bQuick != 0)
				return 1;

			if (FIXEDH(cp1->hd.wheel_speed) > 50)
				return 1;

			bFindCollisionPoint(cd, &collisionResult);

			collisionResult.surfNormal.vy = 0;
			collisionResult.hit.vy = pcdTanner->hd.where.t[1] + 60;

			pcdTanner->hd.where.t[0] += FIXEDH(collisionResult.penetration * -collisionResult.surfNormal.vx);
			pcdTanner->hd.where.t[2] += FIXEDH(collisionResult.penetration * -collisionResult.surfNormal.vz);

			lever[0] = collisionResult.hit.vx - pcdTanner->hd.where.t[0];
			lever[1] = collisionResult.hit.vy - pcdTanner->hd.where.t[1];
			lever[2] = collisionResult.hit.vz - pcdTanner->hd.where.t[2];

			pointVel[0] = FIXEDH(pcdTanner->st.n.angularVelocity[1] * lever[2] - pcdTanner->st.n.angularVelocity[2] * lever[1]) + pcdTanner->st.n.linearVelocity[0];
			pointVel[2] = FIXEDH(pcdTanner->st.n.angularVelocity[0] * lever[1] - pcdTanner->st.n.angularVelocity[1] * lever[0]) + pcdTanner->st.n.linearVelocity[2];

			strikeVel = (pointVel[0] / 256) * (-collisionResult.surfNormal.vx / 16) + 
				        (pointVel[2] / 256) * (-collisionResult.surfNormal.vz / 16);

			if (strikeVel < 0)
			{
				int lever_dot_n; // $a0
				int displacementsquared; // $a1
				int denom; // $a0
				int twistRateY;

				twistRateY = car_cos->twistRateY;
				
				lever_dot_n = FIXEDH(lever[0] * -collisionResult.surfNormal.vx + lever[2] * -collisionResult.surfNormal.vz);
				displacementsquared = FIXEDH(((lever[0] * lever[0] + lever[2] * lever[2]) - lever_dot_n * lever_dot_n) * twistRateY) + ONE;

				if (-strikeVel < 520193)
					denom = (strikeVel * -ONE) / displacementsquared;
				else
					denom = -strikeVel / displacementsquared * ONE;

				denom /= 64;
				
				reaction[0] = denom * (-collisionResult.surfNormal.vx / 64);
				reaction[2] = denom * (-collisionResult.surfNormal.vz / 64);
				
				pcdTanner->st.n.linearVelocity[0] += pcdTanner->st.n.linearVelocity[0] + reaction[0];
				pcdTanner->st.n.linearVelocity[2] += pcdTanner->st.n.linearVelocity[2] + reaction[2];

				pcdTanner->hd.aacc[2] -= FIXEDH(lever[1] * reaction[0]);
				pcdTanner->hd.aacc[0] += FIXEDH(lever[1] * reaction[2]);
				pcdTanner->hd.aacc[1] += FIXEDH(lever[2] * reaction[0]) - FIXEDH(lever[0] * reaction[2]);
			}

			pcdTanner->hd.where.t[0] -= FIXEDH(pcdTanner->st.n.linearVelocity[0]);
			pcdTanner->hd.where.t[2] -= FIXEDH(pcdTanner->st.n.linearVelocity[2]);
		}
		cp1--;
	} while (cp1 >= car_data);

	return 0;
}

// [D] [T]
int PingOutPed(LPPEDESTRIAN pPed)
{
	int pz;
	int px;
	int ps;

	px = pPed->position.vx - MainPlayer.pos[0];
	pz = pPed->position.vz - MainPlayer.pos[2];

	ps = px * px + pz * pz;

	if (ps <= 20496 * 20496)
		return (-MainPlayer.pos[1] - pPed->position.vy < 513) ^ 1;

	return 1;
}

// [D] [T]
void SetupCivJump(LPPEDESTRIAN pPed, CAR_DATA* cp)
{
	int dz;
	short scale;
	int dx;
	short angle;
	LONGVECTOR4 dir;

	if (pPed->type != PED_ACTION_JUMP)
	{
		pPed->frame1 = 0;
		pPed->speed = 30;

		// if player horns make scare box bigger and give player felony
		if (cp == &car_data[MainPlayer.playerCarId])
		{
			if (MainPlayer.horn.on != 0)
				scale = 2048;
			else
				scale = 4096;

			NoteFelony(&felonyData, 1, scale);
		}
	}

	pPed->type = PED_ACTION_JUMP;
	pPed->flags |= 0x10;
	pPed->fpAgitatedState = CivPedJump;

	SetupPedMotionData(pPed);

	if (cp == NULL)
	{
		if (bAvoidTanner == 0)
		{
			angle = ratan2(pPed->position.vx - explosion[bAvoidBomb].pos.vx, pPed->position.vz - explosion[bAvoidBomb].pos.vz) - 2048;
		}
		else
		{
			int d;
			
			dx = MainPlayer.pPed->position.vx - pPed->position.vx;
			dz = MainPlayer.pPed->position.vz - pPed->position.vz;

			d = MainPlayer.pPed->dir.vy - 2048;

			dir[0] = MainPlayer.pPed->speed * RCOS(d);
			dir[2] = MainPlayer.pPed->speed * RSIN(d);
			
			// [A] fuck....
			if (FIXED(-dir[0]) * dx + FIXED(dir[2]) * dz + 2048 < 0)
				angle = -1024;
			else
				angle = 1024;

			angle += MainPlayer.pPed->dir.vy;
		}
	}
	else
	{
		dx = cp->hd.where.t[0] - pPed->position.vx;
		dz = cp->hd.where.t[2] - pPed->position.vz;

		if (cp->st.n.linearVelocity[2] != 0 || cp->st.n.linearVelocity[0] != 0)
		{
			int carVelDisp;
			carVelDisp = (cp->st.n.linearVelocity[2] * dx - cp->st.n.linearVelocity[0] * dz + 2048);
			
			angle = ((short)~(ushort)(carVelDisp >> 0x1c) >> 0xf & 0x800U) - ratan2(cp->st.n.linearVelocity[2], cp->st.n.linearVelocity[0]);
		}
		else
		{
			angle = ratan2(dz, dx);;
		}
	}

	pPed->dir.vy = angle & 0xfff;
}

// [D] [T]
void CivPedJump(LPPEDESTRIAN pPed)
{
	if (pPed->frame1 == 2)
		pPed->speed *= 2;
	else if (pPed->frame1 == 14)
		pPed->speed /= 2;

	AnimatePed(pPed);

	if (pPed->frame1 > 29)
	{
		pPed->frame1 = 0;
		pPed->type = PED_ACTION_CIVWALK;
		pPed->fpRestState = CivPedWalk;

		SetupPedMotionData(pPed);

		pPed->fpAgitatedState = NULL;
		pPed->flags &= ~0x10;
	}
}

// [D] [T]
void SetupCivPedWalk(LPPEDESTRIAN pPed)
{
	pPed->flags |= 0x10;

	if (pPed->type == PED_ACTION_CIVRUN)
		pPed->speed = 30;
	else
		pPed->speed = 10;

	SetupPedMotionData(pPed);

	pPed->frame1 = 0;
}

// [D] [T]
void CivPedWalk(LPPEDESTRIAN pPed)
{
	int dir;
	int turn;

	if ((pPed->flags & 0x10) == 0)
		SetupCivPedWalk(pPed);

	if (pPed->finished_turn == 9)
		dir = pPed->dir.vy + 2048;
	else
		dir = pPed->dir.vy + 1850;

	if ((pPed->flags & 2U) != 0)
	{
		pPed->speed = 0;
		pPed->dir.vy = (pPed->dir.vy + pPed->head_rot) & 0xfff;
	}
	else
	{
		if (IsPavement(
			pPed->position.vx + (RSIN(dir) >> 5),
			pPed->position.vy,
			pPed->position.vz + (RCOS(dir) >> 5), pPed) == 0)
		{
			if (pPed->finished_turn == 9)
			{
				dir = pPed->dir.vy + 2560;

				if (IsPavement(
					pPed->position.vx + FIXED(RSIN(dir) * 128),
					pPed->position.vy,
					pPed->position.vz + FIXED(RCOS(dir) * 128), NULL) == 0)

					pPed->flags &= ~0x2000;
				else
					pPed->flags |= 0x2000;
			}

			if (pPed->flags & 0x2000)
				turn = 128;
			else
				turn = -128;

			if (pPed->doing_turn < 32)
			{
				SetPedestrianTurn(pPed, turn);
				pPed->doing_turn++;
			}
			else
			{
				dir = pPed->dir.vy + 2048;

				pPed->velocity.vx = FIXED(pPed->speed * RSIN(dir));
				pPed->velocity.vz = FIXED(pPed->speed * RCOS(dir));
			}
			pPed->finished_turn = 0;
		}
		else
		{
			pPed->doing_turn = 0;

			if (pPed->finished_turn++ > 8)
			{
				/* snap to the nearest cardinal and stay inside 12 bits:
				 * (vy + 512) & 0xfc00 can land on 4096 */
				pPed->dir.vy = ((pPed->dir.vy + 512) & 0xfc00) & 0xfff;

				dir = pPed->dir.vy + 2048 & 0xfff;

				pPed->velocity.vx = FIXED(pPed->speed * RSIN(dir));
				pPed->velocity.vz = FIXED(pPed->speed * RCOS(dir));

				pPed->finished_turn = 9;
			}
		}
	}

	AnimatePed(pPed);
}

// [D] [T]
void CivPedSit(LPPEDESTRIAN pPed)
{
	pPed->frame1 = 0;
}

// [D] [T]
void HandlePedestrians(void)
{
	if (gInGameCutsceneActive != 0 || NumPlayers != 1)
		return;

	BuildCarCollisionBox();
	ControlPedestrians();
	PingInPedestrians();
}

// [D] [T]
void PedestrianActionInit_WalkToTarget(LPPEDESTRIAN pPed)
{
	int dir;
	dir = CalcPedestrianDirection(0, (pPed->position).vx, (pPed->position).vz, &pPed->target);

	if (dir == 0)
		return;

	pPed->last_dir = dir;

	if (dir == 1)
		pPed->dir.vy = 1024;
	else if (dir == 2)
		pPed->dir.vy = 3072;
	else if (dir == 4)
		pPed->dir.vy = 0;
	else if (dir == 8)
		pPed->dir.vy = 2048;

	CorrectPathPosition(pPed, (VECTOR*)&pPed->position);
}

// [D] [T]
void CorrectPathPosition(LPPEDESTRIAN pedestrian, VECTOR* position)
{
}


// [D] [T]
int CalcPedestrianDirection(int last_dir, int wx, int wz, VECTOR* target)
{
	int num;
	int rx;
	int rz;
	int dir;
	int mask;
	int cnt;
	
	mask = pedestrian_roads.west == -20;
	dir = mask;

	if (pedestrian_roads.east == -20)
	{
		mask |= 2;
		dir++;
	}

	if (pedestrian_roads.north == -20)
	{
		mask |= 4;
		dir++;
	}

	if (pedestrian_roads.south == -20)
	{
		mask |= 8;
		dir++;
	}

	num = mask & last_dir;

	if (num == 0)
	{
		if(dir > 1)
		{
			num = 16;

			cnt = Random2(0) % dir + 1;

			while (cnt != 0)
			{
				num >>= 1;

				if (mask & num)
					cnt--;
			}

			num = mask & num;
		}
		else
		{
			num = mask;
		}
	}

	rx = wx & ~1023;
	rz = wz & ~1023;

	if (num == 1)
	{
		target->vx = rx - 512;
		target->vz = rz + 512;
	}
	else if (num == 2)
	{
		target->vx = rx + 1536;
		target->vz = rz + 512;
	}
	else if (num == 4)
	{
		target->vx = rx + 512;
		target->vz = rz + 1536;
	}
	else if (num == 8)
	{
		target->vx = rx + 512;
		target->vz = rz - 512;
	}

	target->vy = 0;

	return num;
}

// [D] [T]
int IsPavement(int x, int y, int z, LPPEDESTRIAN pPed)
{
	int r;
	VECTOR v;

	v.vy = -y;
	v.vx = x;
	v.vz = z;
	r = GetSurfaceIndex(&v);

	if (r == -20)
		return (RoadInCell(&v) != 0);

	if (pPed)
	{
		if (r != -26 && r != -23 && r != -32)
			return 0;

		pPed->flags |= 1;
	}

	return 0;
}

// [D] [T]
void SetPedestrianTurn(LPPEDESTRIAN pedestrian, int turn)
{
	int speed;
	int dir;

	dir = pedestrian->dir.vy + turn & 0xfff;

	pedestrian->dir.vy = dir;

	dir += 2048;

	pedestrian->position.vz -= pedestrian->velocity.vz;
	pedestrian->position.vx -= pedestrian->velocity.vx;

	speed = pedestrian->speed;
	
	pedestrian->velocity.vx = FIXEDH(speed * RSIN(dir));
	pedestrian->velocity.vz = FIXEDH(speed * RCOS(dir));
}

// [D] [T]
SEATEDPTR FindSeated(void)
{
	int dz;
	int dx;
	int count1;
	SEATEDPTR seatedptr;

	if (!seated_pedestrian)
		return NULL;

	if (seated_pedestrian->rotation == 9999)
		return NULL;

	count1 = 3;

	do
	{
		seatedptr = seated_pedestrian + seated_count;
		seated_count++;

		if (seatedptr->rotation == 9999)
		{
			seated_count = 0;
			seatedptr = seated_pedestrian;
		}

		dx = FIXED(seatedptr->x - MainPlayer.pos[0]);
		dz = FIXED(seatedptr->z - MainPlayer.pos[2]);

		if (seatedptr->index == 0)
		{
			count1--;
		
			if((dx * dx + dz * dz) - 11U < 29)
			{
				add_seated(seatedptr, seated_count);
				return seatedptr;
			}
		}

	} while (count1 != 0);

	return NULL;
}

// [D] [T]
SEATEDPTR FindTannerASeat(LPPEDESTRIAN pPed)
{
	int dx, dz;
	int distSqr;
	int bestSqr;
	SEATEDPTR seatedptr;
	SEATEDPTR theOne;
	
	theOne = NULL;
	bestSqr = 4096;
	seated_count = 0;

	if (seated_pedestrian->rotation != 9999)
	{
		seatedptr = seated_pedestrian;
		seated_count = 0;

		do
		{
			dx = ABS(seatedptr->x - pPed->position.vx);
			dz = ABS(seatedptr->z - pPed->position.vz);
			
			seated_count++;

			if (dx < 900 && dz < 900)
			{
				distSqr = FIXED(dx * dx + dz * dz);
	
				if(distSqr < bestSqr)
				{
					theOne = seatedptr;
					bestSqr = distSqr;
				}
			}

			seatedptr++;
		} while (seatedptr->rotation != 9999);
	}

	if (bestSqr < 6 && theOne)
	{
		pPed->dir.vy = theOne->rotation;
		pPed->position.vx = theOne->x;
		pPed->position.vz = theOne->z;

		return theOne;
	}

	return NULL;
}

// [D] [T]
void add_seated(SEATEDPTR seatedptr, int seat_index)
{
	LPPEDESTRIAN pedptr;
	int rnd;

	if (num_pedestrians < MAX_SEATED_PEDS)
	{
		pedptr = CreatePedestrian();

		if (!pedptr)
			return;

		seatedptr->index = 2;
	
		pedptr->type = PED_ACTION_CIVSIT;
		pedptr->speed = 0;
		pedptr->velocity.vx = 0;
		pedptr->velocity.vy = 0;
		pedptr->velocity.vz = 0;
		pedptr->dir.vy = seatedptr->rotation;
		pedptr->position.vx = seatedptr->x;
		pedptr->position.vz = seatedptr->z;
		pedptr->position.vy = MainPlayer.pos[1];
		
		pedptr->position.vy = -75 - MapHeight((VECTOR*)&pedptr->position);

		pedptr->index = 1;
		pedptr->seat_index = seat_index;
		pedptr->pedType = CIVILIAN;
	
		SetupPedestrian(pedptr);

		pedptr->fpAgitatedState = NULL;
		pedptr->fpRestState = CivPedSit;

		pedptr->pallet = (Random2(0) % 5) + (Random2(0) % 5) * 16;
		rnd = Random2(0);

		if ((rnd / 6) * 6 == rnd - 3)
			pedptr->flags |= 0x4000;
	}
}

CAR_COLLISION_BOX collision_box[8];
CAR_DATA* collision_car_ptr[8];

// [D] [T]
void set_coll_box(int index, CAR_DATA* cp, int offset)
{
	int isPlayerCar;
	int boxSize;

	VECTOR BoxCentre;

	if (index >= 8)
		return;

	boxSize = 400;

	isPlayerCar = (cp == &car_data[MainPlayer.playerCarId]);
	
	if (MainPlayer.horn.on)
	{
		if (isPlayerCar)
			boxSize = 1200;
		else
			boxSize = 260;
	}

	if (!isPlayerCar)
		boxSize -= 140;

	collision_car_ptr[index] = cp;

	BoxCentre.vx = cp->hd.where.t[0] + (cp->st.n.linearVelocity[0] >> (offset & 0x1fU));
	BoxCentre.vz = cp->hd.where.t[2] + (cp->st.n.linearVelocity[2] >> (offset & 0x1fU));

	collision_box[index].min_x = BoxCentre.vx - boxSize;
	collision_box[index].min_z = BoxCentre.vz - boxSize;
	collision_box[index].max_x = BoxCentre.vx + boxSize;
	collision_box[index].max_z = BoxCentre.vz + boxSize;
}

CAR_COLLISION_BOX extra_collision_boxes[5];
CAR_COLLISION_BOX tanner_collision_box;
int num_extra_boxes_set;
int collision_boxes_set;

// [D] [T]
void BuildCarCollisionBox(void)
{
	CAR_COLLISION_BOX* cbox;
	int dir;
	int vx, vz;
	int index;
	EXOBJECT* expl;
	CAR_DATA* cp;

	if (MainPlayer.playerCarId != -1) // [A] ASan bug fix
	{
		set_coll_box(0, &car_data[MainPlayer.playerCarId], 8);
		set_coll_box(1, &car_data[MainPlayer.playerCarId], 9);
	}

	cp = &car_data[(CameraCnt & 3)];

	collision_boxes_set = 2;

	while (cp < &car_data[MAX_CARS])
	{
		if (cp != &car_data[MainPlayer.playerCarId] && cp->controlType != CONTROL_TYPE_NONE)
		{
			set_coll_box(collision_boxes_set, cp, 8);
			collision_boxes_set++;
		}

		cp += 4; // [A] WTF?
	}

	if (MainPlayer.playerType == PLAYER_TYPE_PEDESTRIAN)
	{
		dir = MainPlayer.pPed->dir.vy - 2048;

		vx = FIXED(MainPlayer.pPed->speed * RSIN(dir) * 4);
		vz = FIXED(MainPlayer.pPed->speed * RCOS(dir) * 4);
		
		tanner_collision_box.min_x = MainPlayer.pPed->position.vx + vx - 148;
		tanner_collision_box.max_x = MainPlayer.pPed->position.vx + vx + 148;
		tanner_collision_box.min_z = MainPlayer.pPed->position.vz + vz - 148;
		tanner_collision_box.max_z = MainPlayer.pPed->position.vz + vz + 148;
	}

	num_extra_boxes_set = 0;
	expl = explosion;
	
	index = 4;
	do
	{
		if (expl->time >= 2048)
		{
			cbox = extra_collision_boxes + num_extra_boxes_set;
			
			cbox->min_x = expl->pos.vx - 1952;
			cbox->max_x = expl->pos.vx + 1952;

			cbox->min_z = expl->pos.vz - 1952;
			cbox->max_z = expl->pos.vz + 1952;

			num_extra_boxes_set++;
		}

		index--;
		expl++;
	} while (index > -1);
}

// [D] [T]
CAR_DATA* CheckForCar(LPPEDESTRIAN pedestrian)
{
	int count;

	count = 0;

	while (count < collision_boxes_set)
	{
		if (CheckForPlayerCar(pedestrian, &collision_box[count]) != 0)
			return collision_car_ptr[count];

		count++;
	}

	count = 0;
	while (count < num_extra_boxes_set)
	{
		if (CheckForPlayerCar(pedestrian, &extra_collision_boxes[count]))
		{
			bAvoidBomb = count;
			break;
		}

		count++;
	}


	if (MainPlayer.playerType == PLAYER_TYPE_PEDESTRIAN && CheckForPlayerCar(pedestrian, &tanner_collision_box) != 0)
		bAvoidTanner = 1;

	return NULL;
}

// [D] [T]
int CheckForPlayerCar(LPPEDESTRIAN pedestrian, CAR_COLLISION_BOX* collision_box)
{
	if (pedestrian->position.vx >= collision_box->min_x && 
		pedestrian->position.vx <= collision_box->max_x &&
		pedestrian->position.vz >= collision_box->min_z && 
		pedestrian->position.vz <= collision_box->max_z)
	{
		return 1;
	}

	return 0;
}

int basic_car_interest;

// [D] [T]
void CalculatePedestrianInterest(LPPEDESTRIAN pPed)
{
	CAR_DATA* pCar;
	int carId;
	int interest;
	VECTOR v1;
	VECTOR v2;

	carId = MainPlayer.playerCarId;

	if (carId == -1) // [A] ASan bug fix
	{
		pPed->head_rot = 0;
		return;
	}

	pCar = &car_data[carId];

	basic_car_interest = (pCar->hd.wheel_speed >> 10) + pCar->totalDamage;

	v1.vx = pPed->position.vx - pCar->hd.where.t[0];
	v1.vz = pPed->position.vz - pCar->hd.where.t[2];

	v2.vx = (v1.vx < 0) ? -v1.vx : v1.vx;
	v2.vz = (v1.vz < 0) ? -v1.vz : v1.vz;

	int dist = (v2.vx + v2.vz);

	if (dist < 6001)
		interest = 6000 - dist;
	else
		interest = 0;

	if (pPed->type == PED_ACTION_JUMP)
	{
		pPed->head_rot = pPed->dir.vy + ratan2(v1.vz, v1.vx) + 3072 & 0xfff;
		return;
	}

	if (interest + basic_car_interest > 2999)
	{
		pPed->interest = interest + basic_car_interest;
		pPed->head_rot = pPed->dir.vy + ratan2(v1.vz, v1.vx) + 3072 & 0xfff;

		if (pPed->head_rot - 897U > 2302)
			return;
	}

	pPed->head_rot = 0;
}

// [D] [T]
void ProcessChairLump(char* lump_file, int lump_size)
{
	seated_pedestrian = (SEATEDPTR)lump_file;
}

// [D] [T]
// Havana easter egg.
void IHaveThePower(void)
{
	CAR_DATA* cp;
	LONGVECTOR4 force = { 0x9000, 0, 0, 0 };
	LONGVECTOR4 point = { 0, 0, 90, 0 };

	if (GameLevel != 1)
		return;

	if (MainPlayer.pos[0] > -231749 || MainPlayer.pos[0] < -232147 ||
		MainPlayer.pos[2] < -236229 || MainPlayer.pos[2] > -235831)
	{
		// if player gets out the zone, restore weather back
		if (bPower != 0)
		{
			bPower = 0;
			gWeather = oldWeather;
		}

		return;
	}

	if (tannerPad & TANNER_PAD_POWER)
	{
		if (bPower == 0)
		{
			oldWeather = gWeather;
			bPower = 1;
			gWeather = WEATHER_RAIN;
		}

		powerCounter++;

		// make cars go crazy
		if (powerCounter < 20)
		{
			cp = car_data;

			do {
				if (cp->controlType != CONTROL_TYPE_NONE)
				{
					cp->hd.acc[0] += force[0];
					cp->hd.acc[1] += force[1];
					cp->hd.acc[2] += force[2];

					cp->hd.aacc[0] += FIXEDH(point[1] * force[2] - point[2] * force[1]);
					cp->hd.aacc[1] += FIXEDH(point[2] * force[0] - point[0] * force[2]);
					cp->hd.aacc[2] += FIXEDH(point[0] * force[1] - point[1] * force[0]);
				}

				cp++;
			} while (cp < &car_data[MAX_CARS]);
		}

		if (powerCounter > 48)
			powerCounter = 0;
	}
}

// [D] [T]
void ProcessTannerPad(LPPEDESTRIAN pPed, u_int pad, char PadSteer, char use_analogue)
{
	int mapheight[2];

	sdPlane* SurfacePtr;
	int direction, diff;
	VECTOR vec, normal, out, tVec;
	sdPlane* plane;
	PLAYER* lcp;

	int padId;

	padId = ABS(pPed->padId);
	plane = NULL;

	lcp = &player[padId];

	// don't move dead Tanner
	if (lcp->dying != 0)
		tannerPad = 0;
	else
		tannerPad = pad;

	if (use_analogue)
	{
		tannerPad = pad;

		if (PadSteer != 0)
			tannerPad |= (PadSteer < 0) ? TANNER_PAD_TURNLEFT : TANNER_PAD_TURNRIGHT;
	}

	IHaveThePower();	// process Havana easter egg near the entrance cemetery

	vec.vx = pPed->position.vx;
	vec.vy = -pPed->position.vy;
	vec.vz = pPed->position.vz;

	direction = pPed->dir.vy - 2048;

	tVec.vx = vec.vx + (RSIN(direction) * 5 >> 9);
	tVec.vy = vec.vy;
	tVec.vz = vec.vz + (RCOS(direction) * 5 >> 9);

	bStopTanner = 0;

	mapheight[0] = -130 - MapHeight(&vec);
	mapheight[1] = -130 - MapHeight(&tVec);

	diff = ABS(mapheight[1] - mapheight[0]);

	// check slope
	if (diff <= 1010)
	{
		SurfacePtr = sdGetCell(&tVec);

		if (SurfacePtr != NULL)
		{
			diff = ABS(DIFF_ANGLES((SurfacePtr->b >> 2), 0)); //ABS(((SurfacePtr->b >> 2) - 2048 & 0xfff) - 2048);

			if (diff <= 1100)
			{
				switch (SurfacePtr->surface)
				{
				case -32:
					break;
					//case 6:	// water. We allow to walk on water in Rio a little bit. Then he drowns
				case 9:		// water with fade out
				default:
					diff = -1;
					break;
				}
			}
		}
	}

	// can't walk in water
	if (diff != -1)
		bStopTanner = 1;

	if (pPed->type != PED_ACTION_SIT && !bStopTanner)
		pPed->position.vy = mapheight[0];

	// "Car Bomb" cutscene
	if (gInGameCutsceneActive && gCurrentMissionNumber == 23 &&
		gInGameCutsceneID == 0 && CameraCnt == 459 && pPed->pedType != TANNER_MODEL &&
		(!ActiveCheats.cheat12 || pPed->pedType != OTHER_MODEL))
	{
		lcp->pPed = NULL;
		lcp->playerType = PLAYER_TYPE_NONE;

		DestroyPedestrian(pPed);
		return;
	}

	// do actions
	if (tannerPad & TANNER_PAD_ACTION)
	{
		if (gTannerActionNeeded)
		{
			// attempt to push a button
			switch (pPed->type)
			{
			case PED_ACTION_GETINCAR:
			case PED_ACTION_GETOUTCAR:
				// do not attempt
				break;
			default:
				// hey, wait -- TANNER!
				SetupPressButton(pPed);
				break;
			}
		}
		else
		{
			// priority. Try to get into car first
			// attempt to get into a car
			switch (pPed->type)
			{
			case PED_ACTION_GETINCAR:
			case PED_ACTION_GETOUTCAR:
				// do not attempt
				break;
			default:
				// enter the nearest car if possible
				if (!gCantDrive)
				{
					DeActivatePlayerPedestrian(pPed);
					break;
				}

				break;
			}

			// attempt to sit down
			switch (pPed->type)
			{
			case PED_ACTION_GETINCAR:
			case PED_ACTION_GETOUTCAR:
			case PED_ACTION_SIT:
				// do not attempt
				break;
			default:
				// sit his ass down
				if (FindTannerASeat(pPed) != NULL)
				{
					SetupTannerSitDown(pPed);
					break;
				}
			}
		}
	}

	if (pPed->fpAgitatedState != NULL)
		(*pPed->fpAgitatedState)(pPed);
	else
		(*pPed->fpRestState)(pPed);

	if (lcp->cameraView == 2 && pPed->type != PED_ACTION_GETINCAR)
	{
		if (oldCamView != lcp->cameraView)
		{
			camAngle.vx = camera_angle.vx;
			camAngle.vz = camera_angle.vz;
		}

		camAngle.vy = lcp->headPos - MainPlayer.dir & 0xfff;
		TannerCameraHandler(pPed);
	}

	oldCamView = lcp->cameraView;
	TannerCollision(pPed);

	// chicago bridge slope
	if (GameLevel == 0)
	{
		FindSurfaceD2((VECTOR*)lcp->pos, &normal, &out, &plane);

		if (plane && plane->surface != -1 && plane->surface < 32 && (plane->surface & 16))
		{
			pPed->position.vx += (normal.vx >> 6);
			pPed->position.vz += (normal.vz >> 6);
			pPed->position.vy = mapheight[0];
		}
	}
}


// [D] [T]
int ActivatePlayerPedestrian(CAR_DATA* pCar, char* padId, int direction, LONGVECTOR4* position, PED_MODEL_TYPES playerType)
{
	int wbody;
	int side;
	int dir;
	LPPEDESTRIAN pedptr;
	int playerId;
	VECTOR* pos;
	VECTOR v;
	int d, y;
	PLAYER* lp;
	int x, z;

	if (numTannerPeds > 7)
		return 0;

	if (padId == NULL)
	{
		playerId = GetPlayerId(pCar);
		lp = &player[playerId];
	}
	else
	{
		playerId = ABS(*padId);

		pedptr = pUsedPeds;

		while (pedptr != NULL)
		{
			if (ABS(pedptr->padId) == playerId)
			{
				player[playerId].pPed = pedptr;
				return 0;
			}

			pedptr = pedptr->pNext;
		}

		lp = &player[playerId];
	}

	if (pCar == NULL)
	{
		x = (*position)[0];
		z = (*position)[2];

		wbody = 1;

		d = direction;
		y = 0;
	}
	else
	{
		x = pCar->hd.where.t[0];
		z = pCar->hd.where.t[2];

		y = pCar->hd.where.t[1];
		d = pCar->hd.direction;

		wbody = car_cosmetics[pCar->ap.model].colBox.vx;
	}

	wbody += 90;

	dir = d - 2048;

	v.vy = y;
	v.vx = x - FIXED(wbody * RCOS(d));
	v.vz = z + FIXED(wbody * RSIN(d));

	side = 0;

	if (pCar != NULL)
	{
		if (QuickBuildingCollisionCheck(&v, dir, 10, 10, 10) || 
			TannerCarCollisionCheck(&v, d, 1))
		{
			side = 1;

			v.vy = y;

			v.vx = x - FIXED(-wbody * RCOS(d));
			v.vz = z + FIXED(-wbody * RSIN(d));

			if (QuickBuildingCollisionCheck(&v, dir, 10, 10, 10))
				return 0;
			
			if (TannerCarCollisionCheck(&v, d, 1))
				return 0;
		}
	}

	pedptr = CreatePedestrian();
	numTannerPeds++;

	pedptr->interest = 0;		// idle timer
	pedptr->flags &= ~4;		// reverse animation

	if (padId == NULL)
		pedptr->padId = playerId;
	else
		pedptr->padId = *padId;

	if (pedptr)
		pos = (VECTOR*)&pedptr->position;
	else
		pos = NULL;

	if (pCar == NULL)
	{
		pedptr->type = PED_ACTION_BACK;
		pedptr->fpAgitatedState = NULL;
		pedptr->fpRestState = fpPedPersonalityFunctions[0];
	}
	else
	{
		pedptr->type = PED_ACTION_GETOUTCAR;
		pedptr->fpRestState = fpPedPersonalityFunctions[0];
		pedptr->fpAgitatedState = PedGetOutCar;
	}

	pedptr->position.vx = v.vx;
	pedptr->position.vz = v.vz;

	if (pCar != NULL)
		pedptr->position.vy = pCar->hd.where.t[1];

	pedptr->position.vy = -130 - MapHeight(pos);
	pedptr->dir.vz = 0;
	pedptr->dir.vx = 0;
	pedptr->dir.vy = dir;
	pedptr->head_rot = 0;
	lp->headTimer = 0;
	pedptr->pedType = playerType;
	SetupPedestrian(pedptr);

	if (pCar == NULL)
	{
		lp->cameraView = 0;
		lp->headPos = 0;
		lp->headTarget = 0;
		lp->headTimer = 0;
		lp->playerType = PLAYER_TYPE_PEDESTRIAN;
		lp->cameraAngle = dir;
		lp->cameraCarId = -1;
		lp->worldCentreCarId = -1;

		lp->pos[0] = pedptr->position.vx;
		lp->pos[1] = pedptr->position.vy;
		lp->pos[2] = pedptr->position.vz;

		lp->spoolXZ = pos;
		lp->pPed = pedptr;
		lp->onGrass = 0;
		lp->dir = d;

		pedptr->frame1 = 0;
		pedptr->speed = 0;

		if (playerType == OTHER_SPRITE)
		{
			if (gCurrentMissionNumber == 9)
			{
				pedptr->pallet = 68;
			}
			else
			{
				int rnd1 = Random2(0);
				int rnd2 = Random2(0);
				
				pedptr->pallet = rnd1 - rnd1 / 3 * 3 + (rnd2 - rnd2 / 3 * 3) * 16;
			}
		}
	}
	else
	{
		MakeTheCarShutUp(playerId);
		Start3DSoundVolPitch(-1, SOUND_BANK_TANNER, 2, lp->pos[0], lp->pos[1], lp->pos[2], 0, 0x1000);
		SetupGetOutCar(pedptr, pCar, side);

		//pedptr->padId = 0;
		lp->pPed = pedptr;

		SetConfusedCar(lp->playerCarId);
		StopPadVibration(0);
		StopPadVibration(1);

		lp->onGrass = 0;
	}

	pedptr->doing_turn = 0;

	gGotInStolenCar = 0;
	bKillTanner = 0;
	bKilled = 0;

	if (gCurrentMissionNumber == 23 && playerType != TANNER_MODEL)
	{
		pedptr->doing_turn = 16;
		pedptr->dir.vy = ((pedptr->dir.vy - (tannerTurnMax + 16) * tannerTurnStep) + 294) & 0xfff;
	}

	return 1;
}

// [D] [T]
void DeActivatePlayerPedestrian(LPPEDESTRIAN pPed)
{
	CAR_DATA* cp;
	int playerId;
	int getIn;
	int distToCarSq;

	getIn = 0;
	playerId = pPed->padId;

	if (playerId < 0)
		playerId = -playerId;

	cp = FindClosestCar(player[playerId].pos[0], player[playerId].pos[1], player[playerId].pos[2], &distToCarSq);

	if (!cp)
		return;

	if (cp->ap.model == SPECIAL_CAR_SLOT)
		getIn = FindPointOfCollision(cp, pPed);
	else if (cp && TannerCanEnterCar(cp, distToCarSq))
		getIn = 1;

	if (getIn != 0)
	{
		carToGetIn = cp;
		pPed->type = PED_ACTION_GETINCAR;
		pPed->fpAgitatedState = PedGetInCar;

		Start3DSoundVolPitch(-1, SOUND_BANK_TANNER, 2, MainPlayer.pos[0], MainPlayer.pos[1], MainPlayer.pos[2], 0, 0x1000);
		SetupPedestrian(pPed);
		SetupGetInCar(pPed);
	}
}
