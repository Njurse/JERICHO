#include "driver2.h"
#include "texture.h"
#include "system.h"
#include "mission.h"
#include "draw.h"
#include "cars.h"
#include "models.h"	// JERICHO: GetCarImportCity / GetCarImportTextureInfo (cross-city textures)
#include "objanim.h"
#include "ASM/compres.h"
#include "carpinref.h"	// JERICHO: pin owners, CLUT bands, table removal (pure, tested off-engine)
#include "spool.h"		// JERICHO: LoadInAreaTSets / StartSpooling, to put streamed world pages back
#include "jer_console.h"	// JERICHO: tell the player when world VRAM no longer matches the level

#ifndef PSX
#include "PsyX/PsyX_render.h"
// cars.h keeps its own copy of the VRAM size (the lower pool's bounds); fail the build if it
// ever disagrees with PsyCross's buffer.
static_assert(JER_VRAM_TOTAL_ROWS == VRAM_HEIGHT, "cars.h JER_VRAM_TOTAL_ROWS must equal PsyX VRAM_HEIGHT");
static_assert(JER_VRAM_HALF_Y == VRAM_STOCK_HEIGHT, "cars.h JER_VRAM_HALF_Y must equal PsyX VRAM_STOCK_HEIGHT");
#endif

SXYPAIR tpagepos[20] =
{
	{ 640, 0 },
	{ 704, 0 },
	{ 768, 0 },
	{ 832, 0 },
	{ 896, 0 },
	{ 960, 0 },
	{ 512, 256 },
	{ 576, 256 },
	{ 640, 256 },
	{ 704, 256 },
	{ 768, 256 },
	{ 832, 256 },
	{ 896, 256 },
	{ 448, 0 },
	{ 512, 0 },
	{ 576, 0 },
	{ 320, 256 },
	{ 384, 256 },
	{ 448, 256 },

	{ -1, -1 }
};

char specTpages[CITY_COUNT][12] = {
	{
		54, 55, 
		66, 67, 
		56, 57,
		68, 69,
		61, 64, 
		61, 64 
	},
	{ 
		38, 39, 
		38, 39, 
		42, 43, 
		44, 45,
		48, 49, 
		48, 49 
	},
	{ 
		18, 19, 
		65, 66, 
		67, 68, 
		11, 12, 
		63, 64, 
		63, 64
	},
	{ 
		66, 67, 
		77, 78, 
		73, 74, 
		75, 76, 
		69, 70, 
		71, 72 
	}
};

char carTpages[CITY_COUNT][8] = {
	{ 
		01, 58, 65, 62, 50, 63,
		54, 55
	},
	{ 
		10, 36, 35, 20, 37, 51,
		38, 39
	},
	{
		41, 59, 54, 62, 17, 32,
		18, 19 
	},
	{ 
		55, 59, 57, 68, 58, 60,
		66, 67
	}
};

char *palette_lump;

// JERICHO: the LUMP_PALLET segment's own byte size, recorded at load (main.c). The lump
// used to be handed on with a size of 0, which left its walk with nothing to bound
// against: the header's `total_cluts` is a CLUT count (200 on VEGAS), NOT the number of
// 12-byte RECORDS the lump holds (525), so bounding by it silently stopped the walk
// two-thirds of the way - and every car whose palette row lived in the tail (VEGAS rows 5
// and 6, i.e. car pages 32 and 17) kept an empty palette row and drew its panels from
// whatever the fallback found. The real size is what the byte bound was written for.
int palette_lump_size;

char* texturename_buffer = NULL;
int NoTextureMemory = 0;

u_short texture_pages[JER_TPAGE_SLOTS];
u_short texture_cluts[JER_TPAGE_SLOTS][32];
u_char tpageloaded[JER_TPAGE_SLOTS];

int MaxSpecCluts;
int slotsused;

RECT16 clutpos;

// JERICHO: once the strip's remaining budget has been reported, don't repeat it
// until it gets tight.
static int gJerClutReported = 0;
RECT16 fontclutpos;
RECT16 mapclutpos;
DVECTOR slot_clutpos[19];
DVECTOR slot_tpagepos[19];
u_char tpageslots[TPAGE_SLOTS];

TP *tpage_position = NULL;
TEXINF* tpage_ids[JER_TPAGE_SLOTS] = { 0 };
int texamount = 0;
int tpage_amount = 0;
int tpage_texamts[JER_TPAGE_SLOTS];

int nspecpages = 0;
int nperms = 0;
XYPAIR *speclist = NULL;
XYPAIR *permlist = NULL;

RECT16 tpage; // stupid naming, absolute ass

short specialSlot;

// [D] [T]
void IncrementClutNum(RECT16 *clut)
{
	clut->x += 16;

	if (clut->x >= 1024) 
	{
		clut->x = 960;
		clut->y += 1;
	}
}

// ---------------------------------------------------------------------------
// JERICHO: the bottom-half VRAM pool (see JER_VRAM_HALF_Y in cars.h).
//
// Everything JERICHO loads - the cross-city import's pages and palettes, and later the
// custom textures that name a real page - is placed HERE, in rows 512..1023, instead of
// being squeezed into the top half's claims. The top half is full (VRAM.md 2: 19 page
// slots, a 32 KiB CLUT column and the sky = 704 KiB of 704), so an import placed there
// has to TAKE something: that is where INV1 ("pinned to a WORLD-pool rectangle") and the
// font collision come from. Placing below instead makes the question go away.
//
// Pages are two page-rows (Y = 512 and 768) of 64-wide columns, and they start at x=0:
// the top half cannot do that (x0..319 is the display buffers, and its 64-wide grid only
// begins at x=320), but down here the display buffers do not reach. The CLUT column
// mirrors the top half's at x 960..1023, so the page grid stops at x=896.
//
// No stock walk can reach this: tpagepos[] uses Y in {0,256}, the CLUT cursors are
// bounded by CD2_CLUT_SAFE_LAST, and IncrementClutNum is clamped by its callers. The
// pool is therefore "owned" by construction - it is not a mark that could be forgotten,
// it is a row range nothing else addresses.
// ---------------------------------------------------------------------------
#define JER_POOL_PAGE_W			64
#define JER_POOL_PAGE_ROW_H		256
#define JER_POOL_CLUT_X	960									// the CLUT column starts here
#define JER_POOL_PAGES_PER_ROW	(JER_POOL_CLUT_X / JER_POOL_PAGE_W)		// 15 -> x 0..895
#define JER_POOL_PAGE_ROWS		2									// Y = 512 and 768
#define JER_POOL_PAGES		(JER_POOL_PAGES_PER_ROW * JER_POOL_PAGE_ROWS)	// 30 pages, 60 KiB

static u_char sJerLowerPoolPageUsed[JER_POOL_PAGES];
static int sJerLowerPoolPagesUsed;
static u_char sJerModPoolPage[JER_POOL_PAGES];		// 1 = this page was claimed through the host API
static int sJerLowerPoolClutY = JER_VRAM_HALF_Y;	// next free row of the bottom CLUT column
static int sJerLowerPoolClutUsed;					// rows handed out
static int sJerLowerPoolClutDropped;				// asks that found no room

/* Bands given back by a released pin OR a released city palette table. Declared here,
 * before the pool allocator, because the reserve/release pair below is the one place
 * both kinds of claim meet. (carpinref.h: first fit, split/merge, whole rows.) */
static CAR_CLUT_FREE sPinClutFree;

// ---------------------------------------------------------------------------
// JERICHO: the CLUT column ledger - who owns each lower-pool CLUT row (512..1023).
//
// Car palette bands, wheel palettes, pedestrian pages, page pins and the checker
// fallback all take rows from this one column, through the watermark (Advance) or the
// free list (Reserve / Release). Every take is CLAIMED here under the owner the caller
// tagged it with (JerClutLedgerTag), every give-back UNCLAIMS it. A claim on a row that
// is still owned, or a give-back of a row nobody owns, is a COLLISION: two owners would
// write one palette and the second draws in the first one's colours. Those print once
// each; JerClutLedgerReport lists the owners as runs (exit / VRAM report).
static unsigned char sClutOwnKind[JER_VRAM_TOTAL_ROWS - JER_VRAM_HALF_Y];
static short sClutOwnKey[JER_VRAM_TOTAL_ROWS - JER_VRAM_HALF_Y];
static int sClutLedgerKind = JER_CLUT_OWN_OTHER, sClutLedgerKey = -1, sClutLedgerCollisions;
static const char* const sClutOwnName[] = { "free", "car palette", "wheel palette", "ped page", "page pin", "checker", "other", "mod" };

void JerClutLedgerTag(int kind, int key)
{
	sClutLedgerKind = (kind > 0 && kind <= JER_CLUT_OWN_MOD) ? kind : JER_CLUT_OWN_OTHER;
	sClutLedgerKey = key;
}

static void JerClutLedgerClaim(int y, int rows)
{
	int r;

	for (r = y; r < y + rows; r++)
	{
		int i = r - JER_VRAM_HALF_Y;

		if (i < 0 || i >= JER_VRAM_TOTAL_ROWS - JER_VRAM_HALF_Y)
			continue;

		if (sClutOwnKind[i] != 0 && sClutLedgerCollisions++ < 32)
			printWarning("JERICHO-CLUT COLLISION: row %d owned by %s (key %d) is taken again by %s (key %d)\n",
				r, sClutOwnName[sClutOwnKind[i]], sClutOwnKey[i], sClutOwnName[sClutLedgerKind], sClutLedgerKey);

		sClutOwnKind[i] = (unsigned char)sClutLedgerKind;
		sClutOwnKey[i] = (short)sClutLedgerKey;
	}

	// one tag, one take: the next untagged caller is reported as "other"
	sClutLedgerKind = JER_CLUT_OWN_OTHER;
	sClutLedgerKey = -1;
}

static int JerClutLedgerGive(CAR_CLUT_FREE* fl, int y, int rows)
{
	int r;

	for (r = y; r < y + rows; r++)
	{
		int i = r - JER_VRAM_HALF_Y;

		if (i < 0 || i >= JER_VRAM_TOTAL_ROWS - JER_VRAM_HALF_Y)
			continue;

		if (sClutOwnKind[i] == 0 && sClutLedgerCollisions++ < 32)
			printWarning("JERICHO-CLUT COLLISION: row %d given back twice (nobody owns it)\n", r);

		sClutOwnKind[i] = 0;
		sClutOwnKey[i] = -1;
	}

	return CarClutFreeGive(fl, y, rows);
}

void JerImportIndexReport(void);

void JerClutLedgerReport(void)
{
	int i = 0, n = JER_VRAM_TOTAL_ROWS - JER_VRAM_HALF_Y;

	printInfo("JERICHO-CLUT: lower-pool CLUT owners (%d collision(s) this level)\n", sClutLedgerCollisions);

	while (i < n)
	{
		int j = i;

		while (j + 1 < n && sClutOwnKind[j + 1] == sClutOwnKind[i] && sClutOwnKey[j + 1] == sClutOwnKey[i])
			j++;

		if (sClutOwnKind[i] != 0)
			printInfo("JERICHO-CLUT:   rows %d..%d %s (key %d)\n",
				i + JER_VRAM_HALF_Y, j + JER_VRAM_HALF_Y, sClutOwnName[sClutOwnKind[i]], sClutOwnKey[i]);

		i = j + 1;
	}
}

static void JerSnowClutReset(void);

// Drop every pool claim. A level load calls this, so one level's imports cannot make
// the next level's look pre-used.
void JerLowerPoolReset(void)
{
	memset(sJerLowerPoolPageUsed, 0, sizeof(sJerLowerPoolPageUsed));
	memset(sJerModPoolPage, 0, sizeof(sJerModPoolPage));
	sJerLowerPoolPagesUsed = 0;
	sJerLowerPoolClutY = JER_VRAM_HALF_Y;
	sJerLowerPoolClutUsed = 0;
	sJerLowerPoolClutDropped = 0;

	/* The bands were rows of the column this reset just emptied. */
	CarClutFreeReset(&sPinClutFree);
	memset(sClutOwnKind, 0, sizeof(sClutOwnKind));
	memset(sClutOwnKey, 0xFF, sizeof(sClutOwnKey));
	sClutLedgerCollisions = 0;
	JerSnowClutReset();
}

// Where lower half pool page `slot` lives. This is the rectangle a caller uploads into, and what
// the page word it hands the model has to resolve back to (bits 4 and 11 of the tpage Y).
void JerLowerPoolPageRect(int slot, RECT16 *r)
{
	r->x = (short)((slot % JER_POOL_PAGES_PER_ROW) * JER_POOL_PAGE_W);
	r->y = (short)(JER_VRAM_HALF_Y + (slot / JER_POOL_PAGES_PER_ROW) * JER_POOL_PAGE_ROW_H);
	r->w = JER_POOL_PAGE_W;
	r->h = JER_POOL_PAGE_ROW_H;
}

// Take the first free lower half pool page. Returns the slot, or -1 when the half is full.
int JerLowerPoolPageAlloc(void)
{
	int i;

	for (i = 0; i < JER_POOL_PAGES; i++)
	{
		if (!sJerLowerPoolPageUsed[i])
		{
			sJerLowerPoolPageUsed[i] = 1;
			sJerLowerPoolPagesUsed++;
			return i;
		}
	}

	return -1;
}

void JerLowerPoolPageFree(int slot)
{
	if (slot < 0 || slot >= JER_POOL_PAGES)
		return;

	if (sJerLowerPoolPageUsed[slot])
	{
		sJerLowerPoolPageUsed[slot] = 0;
		sJerLowerPoolPagesUsed--;
	}
}

// Is (x,y) the top-left of an ALLOCATED lower half pool page? The lower half is JERICHO's alone, so
// an allocated page there is by construction owned by whoever asked for it - no separate
// claim frame is needed, and none of the base game's ownership bookkeeping (which is
// indexed by tpagepos[] slot) can describe it.
int JerLowerPoolPageOwned(int x, int y)
{
	int i;

	for (i = 0; i < JER_POOL_PAGES; i++)
	{
		RECT16 r;

		if (!sJerLowerPoolPageUsed[i])
			continue;

		JerLowerPoolPageRect(i, &r);

		if (r.x == x && r.y == y)
			return 1;
	}

	return 0;
}

// Does tpage word `page` address lower half pool page `slot`? The decode is the engine's own, the
// same one CarImportPageRect and the shader use (x = (page & 0xf) * 64, y = bit4 * 256 +
// bit11 * 512) - NOT the retired 5-bit form.
int JerLowerPoolPageHolds(int slot, int page)
{
	RECT16 r;
	int px, py;

	if (slot < 0 || slot >= JER_POOL_PAGES)
		return 0;

	JerLowerPoolPageRect(slot, &r);

	px = (page & 0xf) * 64;
	py = (((page >> 4) & 1) * 256) + (((page >> 11) & 1) * 512);

	return (px == r.x) && (py == r.y);
}

// Reserve `rows` rows of the bottom CLUT column and return the first row, or -1 when the
// column cannot hold them. The caller decides the row count - for the import it is the
// same (npal + 3) / 4 + 1 the top half's pin band uses, per set.
// JERICHO: ONE allocator for the lower half pool's CLUT column, the cursor below.
//
// There used to be a second, `JerLowerPoolClutAlloc(rows)` - an up-front block
// reservation - and it is GONE on purpose. Two ways to advance one column is exactly how
// the palettes and the pin's page CLUTs ended up sharing rows 512..: the pin band was
// reserved by size and the palette tables walked a cursor, so neither knew about the
// other. What the column needs is one watermark that everything takes from, in order.
//
// The cursor is the shape the palettes need (walk, then commit). The pin band uses the
// same watermark by taking the cursor and advancing it as it walks (texture.c,
// CarImportPin), so a later taker always starts past the earlier one.

// JERICHO: the lower half pool CLUT column as a CURSOR, for a caller that walks it one CLUT at a
// time (IncrementClutNum) instead of knowing its size up front - the imported cities'
// palette upload is exactly that: it walks a lump and only then knows how many rows it
// used. Take the cursor, walk it, commit the rows.
//
// The x is the same 960 as the base column and IncrementClutNum wraps at 1024, so the
// walk needs no special case: 4 CLUTs to a row, then y++.
//
// The rect is 16x1 and MUST stay 16x1: `LoadImage` is
// `GR_CopyVRAM(p, 0, 0, rect->w, rect->h, rect->x, rect->y)` (LIBGPU.C:64), i.e. it copies
// w*h halfwords from the caller's buffer. This first returned 64x4 - the SHAPE of the
// column instead of the shape of one CLUT - so every CLUT copied 256 halfwords: 16 real
// ones plus 240 read past the source and written over the next three VRAM rows. The base
// column's cursor is 16x1 for the same reason (texture.c, `clutpos` init).
void JerLowerPoolClutCursor(RECT16 *out)
{
	out->x = JER_POOL_CLUT_X;
	out->y = (short)sJerLowerPoolClutY;
	out->w = 16;
	out->h = 1;
}

void JerLowerPoolClutAdvance(int rows)
{
	if (rows <= 0)
		return;

	if (sJerLowerPoolClutY + rows > JER_VRAM_TOTAL_ROWS)
	{
		// The column is full. Pin the cursor at the end rather than letting it walk past
		// VRAM; the upload that overran is dropped and counted, not silently wrapped.
		sJerLowerPoolClutDropped++;
		sJerLowerPoolClutY = JER_VRAM_TOTAL_ROWS;
		sJerLowerPoolClutUsed = JER_VRAM_TOTAL_ROWS - JER_VRAM_HALF_Y;
		return;
	}

	JerClutLedgerClaim(sJerLowerPoolClutY, rows);
	sJerLowerPoolClutY += rows;
	sJerLowerPoolClutUsed += rows;
}

int JerLowerPoolPagesUsed(void)			{ return sJerLowerPoolPagesUsed; }
int JerLowerPoolPagesFree(void)			{ return JER_POOL_PAGES - sJerLowerPoolPagesUsed; }

/* Reserve a contiguous band of `rows` in the bottom CLUT column: a band released by a
 * pin or an unloaded city first, then the untouched tail of the watermark. Returns the
 * first row and writes the exclusive end to `limitY`, or -1 when neither has room.
 * This is the allocation a CITY's palette table needs (it knows an upper bound before
 * walking), and it is what lets an unloaded city's rows be handed to the next city. */
int JerLowerPoolClutReserve(int rows, int* limitY)
{
	int y;

	if (rows <= 0)
		return -1;

	y = CarClutFreeTake(&sPinClutFree, rows);

	if (y >= 0)
	{
		JerClutLedgerClaim(y, rows);

		if (limitY != NULL)
			*limitY = y + rows;

		return y;
	}

	if (sJerLowerPoolClutY + rows <= JER_VRAM_TOTAL_ROWS)
	{
		y = sJerLowerPoolClutY;
		JerLowerPoolClutAdvance(rows);

		if (limitY != NULL)
			*limitY = y + rows;

		return y;
	}

	return -1;
}

/* Give a band back. A city palette table and a pin band are both whole rows in the same
 * column, so they share the free list and a later taker can reuse either. */
void JerLowerPoolClutRelease(int y, int rows)
{
	if (y < JER_VRAM_HALF_Y || rows <= 0 || y + rows > JER_VRAM_TOTAL_ROWS)
		return;

	JerClutLedgerGive(&sPinClutFree, y, rows);
}

/* Rows that are really free = the untouched tail above the watermark PLUS every band
 * given back. The old count only looked at the watermark, so a reclaimed band still read
 * as "used" and the report could not show the city unload doing anything. */
int JerLowerPoolClutRowsFree(void)
{
	int freeRows = (JER_VRAM_TOTAL_ROWS - sJerLowerPoolClutY) + CarClutFreeRows(&sPinClutFree);

	return (freeRows > JER_VRAM_TOTAL_ROWS - JER_VRAM_HALF_Y)
		? JER_VRAM_TOTAL_ROWS - JER_VRAM_HALF_Y : freeRows;
}

int JerLowerPoolClutRowsUsed(void)
{
	return (JER_VRAM_TOTAL_ROWS - JER_VRAM_HALF_Y) - JerLowerPoolClutRowsFree();
}

int JerLowerPoolClutDropped(void)		{ return sJerLowerPoolClutDropped; }

// ---------------------------------------------------------------------------
// JERICHO: the mod-facing pool calls. They exist so a runtime addon can use rows
// 512..1023 without linking engine internals; jer_host_api.c is the only caller.
// Every claim is ledgered as JER_CLUT_OWN_MOD, and a release is refused unless EVERY
// row in the range is a mod claim, so a mod cannot free a car palette or a page pin.
// ---------------------------------------------------------------------------
#define JER_MOD_CLUT_MAX_ROWS	128		// one claim; keeps a bad ask from eating the column

int JerModVramClutReserve(int rows, int key, int* x, int* y)
{
	int first, limit;

	if (x == NULL || y == NULL || rows <= 0 || rows > JER_MOD_CLUT_MAX_ROWS)
		return -1;

	JerClutLedgerTag(JER_CLUT_OWN_MOD, key);
	first = JerLowerPoolClutReserve(rows, &limit);

	if (first < 0)
	{
		sClutLedgerKind = JER_CLUT_OWN_OTHER;	// the tag was not consumed by a claim
		sClutLedgerKey = -1;
		return -1;
	}

	*x = JER_POOL_CLUT_X;
	*y = first;
	return 0;
}

int JerModVramClutRelease(int y, int rows)
{
	int r;

	if (y < JER_VRAM_HALF_Y || rows <= 0 || y + rows > JER_VRAM_TOTAL_ROWS)
		return -1;

	for (r = y; r < y + rows; r++)
	{
		if (sClutOwnKind[r - JER_VRAM_HALF_Y] != JER_CLUT_OWN_MOD)
			return -1;
	}

	JerLowerPoolClutRelease(y, rows);
	return 0;
}

int JerModVramPageAlloc(int* slot, int* x, int* y)
{
	RECT16 r;
	int s;

	if (slot == NULL || x == NULL || y == NULL)
		return -1;

	s = JerLowerPoolPageAlloc();

	if (s < 0)
		return -1;

	sJerModPoolPage[s] = 1;
	JerLowerPoolPageRect(s, &r);
	*slot = s;
	*x = r.x;
	*y = r.y;
	return 0;
}

int JerModVramPageFree(int slot)
{
	if (slot < 0 || slot >= JER_POOL_PAGES || !sJerModPoolPage[slot])
		return -1;

	sJerModPoolPage[slot] = 0;
	JerLowerPoolPageFree(slot);
	return 0;
}

// JERICHO: a white/light-grey checkerboard fallback for a car whose body texture
// never resolved. A dropped or unplaced set keeps the init-time dummy (960,0)/
// (960,16) - inside a live host page - and draws that page's pixels. Upload one
// 4-bit checker page plus a two-colour CLUT into the lower half pool instead, and
// hand the words back for InitTexture's dummy to use. The pool layout is
// deterministic (this always takes page 0 and the first CLUT row), so the words
// stay stable across levels even though the pool itself is reset per level.
static u_short sJerCheckerTpage;
static u_short sJerCheckerClut;

static void JerUploadCheckerFallback(void)
{
	RECT16 pageRect, clutRect;
	u_short clut[16];
	u_short* page;
	int slot, tx, ty, i;

	sJerCheckerTpage = 0;
	sJerCheckerClut = 0;

	slot = JerLowerPoolPageAlloc();
	if (slot < 0)
	{
		printInfo("cross-city: checker fallback skipped - lower half pool has no free page\n");
		return;
	}

	JerLowerPoolPageRect(slot, &pageRect);

	JerLowerPoolClutCursor(&clutRect);
	JerClutLedgerTag(JER_CLUT_OWN_CHECKER, 0);
	JerLowerPoolClutAdvance(1);

	// 16-entry CLUT: 0 = white, 1 = light grey; the rest stay white.
	for (i = 0; i < 16; i++)
		clut[i] = (i == 1) ? (u_short)0x5AD6 : (u_short)0x7FFF;

	// 64x256 4-bit page, 16x16-texel checker squares. One halfword per texel, the
	// 4-bit index in the LOW nibble (the shape LoadImage uploads for a page).
	page = (u_short*)malloc((size_t)pageRect.w * pageRect.h * sizeof(u_short));
	if (page == NULL)
	{
		JerLowerPoolPageFree(slot);
		return;
	}

	for (ty = 0; ty < pageRect.h; ty++)
	{
		for (tx = 0; tx < pageRect.w; tx++)
			page[ty * pageRect.w + tx] = (u_short)(((tx / 16) + (ty / 16)) & 1);
	}

	LoadImage(&pageRect, (u_long*)page);
	LoadImage(&clutRect, (u_long*)clut);

	free(page);

	sJerCheckerTpage = GetTPage(0, 0, pageRect.x, pageRect.y);
	sJerCheckerClut = GetClut(clutRect.x, clutRect.y);

	printInfo("cross-city: checker fallback at page %04x clut %04x\n",
		sJerCheckerTpage, sJerCheckerClut);
}

// JERICHO: read or write a CLUT row IN PLACE, at the address a CLUT id already names.
//
// A live palette editor needs exactly this and nothing else. An in-place write costs NO
// CLUT strip row - `clutpos` is untouched - so it works even when the strip is full, and
// it is full (see VRAM.md 3 and the budget in cars.h). The mechanism is the engine's own,
// already proven at runtime by objanim.c ColourCycle, which rewrites a world CLUT row
// every other frame: read the row, change it, write it back to the SAME address.
//
// Both calls are immediate (StoreImage -> GR_ReadVRAM, LoadImage -> GR_CopyVRAM), so they
// are safe OUTSIDE a render pass - no ordering table, no `current`.
//
// `clut` is a CLUT id as `civ_clut` / `texture_cluts` store it (x = (clut & 0x3f) << 4,
// y = clut >> 6). Only the ONE 16-entry row that id names is touched: a 256-colour CLUT
// is 16 such rows, so writing one row changes one of its palettes.
//
// NOTE for callers: a CLUT row can be SHARED - every car whose poly resolves to the same
// id samples this row. An in-place edit is therefore global. That is what makes it the
// right tool for FINDING OUT which part a row paints, and the wrong one for a per-car
// colour (which needs its own row; JerichoMakeClutRow allocates one).
//
// Return 1 on success, 0 on a zero id or a null buffer.
int JerichoClutReadInPlace(u_short clut, u_short* out16)
{
	RECT16 r;

	if (clut == 0 || out16 == NULL)
		return 0;

	r.x = (clut & 0x3f) << 4;
	r.y = clut >> 6;
	r.w = 16;
	r.h = 1;

	StoreImage(&r, (u_long*)out16);

	return 1;
}

int JerichoClutWriteInPlace(u_short clut, const u_short* in16)
{
	RECT16 r;

	if (clut == 0 || in16 == NULL)
		return 0;

	r.x = (clut & 0x3f) << 4;
	r.y = clut >> 6;
	r.w = 16;
	r.h = 1;

	LoadImage(&r, (u_long*)in16);

	return 1;
}

// JERICHO-HOOK: build a CLUT row that is a recoloured copy of another row.
//
// Used for per-instance pedestrian palettes: the Tanner body's polys all live on
// one texture page but use more than one CLUT entry, so a team colour needs its
// own recoloured row per entry. `sourceClut` is a clut word as it appears in
// texture_cluts[][]; the new row is taken from the clutpos strip and its address
// returned (0 when there was nothing to copy).
//
// `strength` is 0..256: 0 keeps the original colours, 256 takes the team hue
// outright. `floor5` (0..31) lifts the dark end: each entry's brightness is
// remapped to floor5 + ((31 - floor5) * lum) / 31 before the hue is applied, so a
// near-black entry still comes out as a visible dark team colour instead of
// staying black. floor5 = 0 keeps the source brightness, 31 makes it flat.
//
// Colour order note: PSX 16bpp is stp | b<<10 | g<<5 | r - five bits per channel,
// blue in the HIGH bits (the same packing as the rest of this file, not the
// B<<16|G<<8|R used for polygon colour words).
u_short JerichoMakeClutRow(u_short sourceClut, int r, int g, int b, int strength, int floor5)
{
	RECT16 src;
	u_short entries[16];
	u_short out[16];
	u_short addr;
	int i, k;
	int tr, tg, tb;
	int dyR, dyG, dyB;		// per-channel dye scale (the team hue on a mid entry)
	int flR, flG, flB;		// dark-end lift toward the hue

	if (sourceClut == 0)
		return 0;

	// clut word -> VRAM position (PSX GetClut encoding: y << 6 | x >> 4)
	src.x = (short)((sourceClut & 0x3f) * 16);
	src.y = (short)((sourceClut >> 6) & 0x3ff);	// 10-bit Y: the lower half pool sits at 512..1023
	src.w = 16;
	src.h = 1;

	// out of room in the strip at the right of VRAM, OR past the rows the cross-city
	// import reserves above this point (its own palettes and the pin band). Allocating
	// into those overwrote an imported car's colours with a pedestrian's - the runtime
	// cursor and the import share one VRAM column, so this is the boundary between them.
	if (src.y >= JER_VRAM_TOTAL_ROWS || clutpos.y > 511 || clutpos.y > CAR_CLUT_IMPORT_LIMIT)
		return 0;

	StoreImage(&src, (u_long*)entries);

	k = strength;

	if (k < 0)
		k = 0;
	if (k > 256)
		k = 256;

	if (floor5 < 0)
		floor5 = 0;
	if (floor5 > 31)
		floor5 = 31;

	// the team hue in the same 5-bit space
	tr = (r * 31) / 255;
	tg = (g * 31) / 255;
	tb = (b * 31) / 255;

	/* --- the dye -------------------------------------------------------------
	 * The suit must keep the shading the texture had, so an entry is SCALED by
	 * the team hue rather than REPLACED by it. Replacing (what this did first)
	 * turns every entry into "team hue at this entry's brightness": brightness
	 * survives but the difference in hue and chroma between entries does not, and
	 * the fabric reads as a solid colour - which is exactly what was reported.
	 *
	 * dyeX is the per-channel scale that lands a mid-brightness entry on the hue,
	 * so the RELATIVE levels of the entries are preserved along with the absolute
	 * ones. */
	{
		int hueLum = (tr * 77 + tg * 150 + tb * 29) >> 8;

		if (hueLum < 1)
			hueLum = 1;		// a near-black hue would divide by ~0

		dyR = (tr << 8) / hueLum;
		dyG = (tg << 8) / hueLum;
		dyB = (tb << 8) / hueLum;
	}

	/* and the dark end is LIFTED toward the hue, which is what stops a black
	 * outfit staying black (scaling alone cannot: black x anything is black) */
	flR = (tr * floor5) / 31;
	flG = (tg * floor5) / 31;
	flB = (tb * floor5) / 31;

	for (i = 0; i < 16; i++)
	{
		int r5 = entries[i] & 31;
		int g5 = (entries[i] >> 5) & 31;
		int b5 = (entries[i] >> 10) & 31;
		int lum, nr, ng, nb, w;

		/* Skin shares the OUTFIT's CLUT row: measured on the outfit row, entry 9
		 * is [20,14,12] - a warm tone - while the other entries are neutral greys.
		 * A warm entry is skin, not clothing, so it keeps its own colour; only the
		 * neutral entries take the team hue. */
		if (r5 - (g5 + b5) / 2 > 2)
		{
			out[i] = entries[i];
			continue;
		}

		lum = (r5 * 77 + g5 * 150 + b5 * 29) >> 8;	// 0..31 brightness

		/* the dyed colour: scale, then lift the floor */
		nr = ((r5 * dyR) >> 8) + flR;
		ng = ((g5 * dyG) >> 8) + flG;
		nb = ((b5 * dyB) >> 8) + flB;

		if (nr > 31) nr = 31;
		if (ng > 31) ng = 31;
		if (nb > 31) nb = 31;

		/* a gentle lift on the brightest entries, so a light outfit still reads as
		 * light instead of settling onto the hue - deliberately mild, because a
		 * strong pull toward white is the other way this ends up looking flat.
		 * Scaled by strength, so strength 0 is still an exact identity. */
		w = (lum > 22) ? (lum - 22) * 2 : 0;

		if (w > 0)
		{
			w = (w * k) / 256;

			nr += ((31 - nr) * w) / 31;
			ng += ((31 - ng) * w) / 31;
			nb += ((31 - nb) * w) / 31;
		}

		/* mix the dyed entry with the original by the strength */
		nr = (r5 * (256 - k) + nr * k) >> 8;
		ng = (g5 * (256 - k) + ng * k) >> 8;
		nb = (b5 * (256 - k) + nb * k) >> 8;

		if (nr > 31) nr = 31;
		if (ng > 31) ng = 31;
		if (nb > 31) nb = 31;

		out[i] = (u_short)((entries[i] & 0x8000) | (nb << 10) | (ng << 5) | nr);
	}

	/* Evidence that the suit kept its shading, as numbers rather than a claim:
	 * the brightness RANGE across the entries that were dyed (skin excluded)
	 * before and after, and how many DISTINCT colours survived.
	 *
	 * Both matter, and the second is the one that catches the repaint this
	 * replaced: "team hue at this entry's brightness" kept the brightness range
	 * intact - it would have scored fine on that alone - while collapsing every
	 * entry onto a single hue, which is what "it looks like a solid colour" was.
	 * A dye keeps the entries apart. */
	{
		int lo0 = 31, hi0 = 0, lo1 = 31, hi1 = 0;
		int counted = 0, distinct0 = 0, distinct1 = 0;
		int j;

		for (i = 0; i < 16; i++)
		{
			int r5 = entries[i] & 31;
			int g5 = (entries[i] >> 5) & 31;
			int b5 = (entries[i] >> 10) & 31;
			int l0, l1;

			if (r5 - (g5 + b5) / 2 > 2)
				continue;			/* skin: not touched */

			l0 = (r5 * 77 + g5 * 150 + b5 * 29) >> 8;
			l1 = ((out[i] & 31) * 77 + (((out[i] >> 5) & 31)) * 150 + (((out[i] >> 10) & 31)) * 29) >> 8;

			if (l0 < lo0) lo0 = l0;
			if (l0 > hi0) hi0 = l0;
			if (l1 < lo1) lo1 = l1;
			if (l1 > hi1) hi1 = l1;

			counted++;
		}

		/* distinct colours, ignoring the STP bit and the skin entries */
		for (i = 0; i < 16; i++)
		{
			int a, dup0 = 0, dup1 = 0;

			if ((entries[i] & 31) - (((entries[i] >> 5) & 31) + ((entries[i] >> 10) & 31)) / 2 > 2)
				continue;

			for (a = 0; a < i; a++)
			{
				if ((entries[a] & 31) - (((entries[a] >> 5) & 31) + ((entries[a] >> 10) & 31)) / 2 > 2)
					continue;
				if ((entries[a] & 0x7fff) == (entries[i] & 0x7fff)) dup0 = 1;
				if ((out[a] & 0x7fff) == (out[i] & 0x7fff)) dup1 = 1;
			}

			if (!dup0) distinct0++;
			if (!dup1) distinct1++;
		}

		if (counted > 1 && k > 0)
		{
			printInfo("ped palette dye %d,%d,%d @%d floor=%d: %d entry(s), brightness %d..%d (spread %d) -> %d..%d (spread %d), distinct colours %d -> %d\n",
				r, g, b, k, floor5, counted,
				lo0, hi0, hi0 - lo0, lo1, hi1, hi1 - lo1,
				distinct0, distinct1);
		}
	}

	LoadImage(&clutpos, (u_long*)out);

	addr = GetClut(clutpos.x, clutpos.y);
	IncrementClutNum(&clutpos);

	/* JERICHO: the same strip carries the ped team colours, the imported car palettes
	 * and (next) the per-instance car colours, so say what is left the first time a
	 * row is taken and again when it gets tight. A dyed car needs one row per
	 * textured part, so the number to watch is SLOTS, not lines. */
	{
		int free = jer_clut_slots_free();

		if (!gJerClutReported || free < 16)
		{
			gJerClutReported = 1;
			jer_clut_report("after a dyed CLUT row");
		}
	}

	return addr;
}

// JERICHO: free CLUT slots in the strip, before CAR_CLUT_IMPORT_LIMIT. The x cursor
// walks 0..960 in steps of 16 (64 CLUTs to a strip line) and wraps one line down, so
// what is left is whole lines plus the slot the x cursor is sitting on.
int jer_clut_slots_free(void)
{
	int lines = CAR_CLUT_IMPORT_LIMIT - clutpos.y;

	if (lines < 0)
		return 0;

	return lines * 64 - (clutpos.x / 16);
}

void jer_clut_report(const char* why)
{
	printInfo("[jericho] CLUT strip: y=%d/%d x=%d -> %d free slot(s)%s%s\n",
		clutpos.y, CAR_CLUT_IMPORT_LIMIT, clutpos.x, jer_clut_slots_free(),
		why ? " -- " : "", why ? why : "");
}

// [D] [T]
void IncrementTPageNum(RECT16 *tpage)
{
	int i = 0;

	while (++i)
	{
		// proper tpage position?
		if ((tpage->x == tpagepos[i - 1].x) && 
			(tpage->y == tpagepos[i - 1].y))
		{
			if (tpagepos[i].x == -1)
			{
				// out of tpages
				NoTextureMemory = 100;
			}
			else
			{
				// increment the tpage
				tpage->x = tpagepos[i].x;
				tpage->y = tpagepos[i].y;
			}

			// bust 'outta here, real fly
			break;
		}
		else
		{
			// last tpage?
			if (tpagepos[i].x == -1)
				break;
		}
	}
}

#ifndef PSX
// [A] - loads TIM files as level textures
void LoadTPageFromTIMs(int tpage2send)
{
	int i, j;
	RECT16 tmptpage;
	RECT16 tmpclut;
	SXYPAIR tpage;
	int tpn;
	
	char filename[64];
	TEXINF* details = tpage_ids[tpage2send];

	tpn = texture_pages[tpage2send];

	tpage.x = tpn << 6 & 0x3c0;
	tpage.y = (tpn << 4 & 0x100) + (tpn >> 2 & 0x200);
	
	// try loading TIMs directly
	for(i = 0; i < tpage_texamts[tpage2send]; i++)
	{
		TIMIMAGEHDR* timClut;
		TIMIMAGEHDR* timData;
		char* textureName;
		char* citytypeStr;
		int j;

		switch (GetCityType())
		{
			case CITYTYPE_NIGHT:
				citytypeStr = "N";
				break;
			case CITYTYPE_MULTI_DAY:
				citytypeStr = "M";
				break;
			case CITYTYPE_MULTI_NIGHT:
				citytypeStr = "MN";
				break;
			default:
				citytypeStr = "D";
				break;
			}

		textureName = texturename_buffer + details[i].nameoffset;

		sprintf(filename, "LEVELS\\%s\\%sPAGE_%d\\%s_%d.TIM", LevelNames[GameLevel], citytypeStr, tpage2send, textureName, i);

		if (!FileExists(filename))
			sprintf(filename, "LEVELS\\%s\\PAGE_%d\\%s_%d.TIM", LevelNames[GameLevel], tpage2send, textureName, i);

		if(!FileExists(filename))
			continue;
		
		Loadfile(filename, (char*)_other_buffer);

		// get TIM data
		timClut = (TIMIMAGEHDR*)(_other_buffer + sizeof(TIMHDR));
		timData = (TIMIMAGEHDR*)((char*)timClut + timClut->len);

		// replace tpage
		// upload it to ram
		tmptpage.x = tpage.x + (details[i].x >> 2);
		tmptpage.y = tpage.y + details[i].y;
		tmptpage.w = timData->width;
		tmptpage.h = timData->height;

		LoadImage(&tmptpage, (u_long*)((char*)timData + sizeof(TIMIMAGEHDR)));

		// get through all it's CLUTs
		// and replace
		for (j = 0; j < timClut->height; j++)
		{
			int cpal = GetCarPalIndex(tpage2send);
			int clutN;

			if (j > 0 && cpal > 0)
				clutN = civ_clut[cpal][i][j];
			else
				clutN = texture_cluts[tpage2send][i];

#if 0
			// FIXME:
			// this is a wasteful way handling multiple palettes
			// we just allocate new palettes to ensure that it would not glitch
			if(clutN == 0 || j > 0 && cpal > 0)
			{
				// add new CLUT
				clutN = GetClut(clutpos.x, clutpos.y);
				IncrementClutNum(&clutpos);
				civ_clut[cpal][i][j] = clutN;
			}
#endif
			
			tmpclut.x = (clutN & 0x3f) << 4;
			tmpclut.y = (clutN >> 6);
			tmpclut.w = 16;
			tmpclut.h = 1;

			LoadImage(&tmpclut, (u_long*)((char*)timClut + sizeof(TIMIMAGEHDR) + j * 32));
		}
	}
}
#endif

// [D] [T]
// JERICHO: imported pages take precedence over whatever the engine streams.
//
// Every page upload - the level's own, the world's re-streaming, and ours - funnels
// through LoadTPageAndCluts. So this is the one choke point where "enforce our
// materials over whatever vehicle we are replacing" can be made absolute: an upload
// aimed at a rectangle an imported page already occupies is simply refused.
//
// Brutish on purpose, as asked. The cost is that a world stream landing on that
// rectangle goes nowhere, and the world draws a stale page there - which is the price
// of the imported car keeping its own. Inert unless an import is active: with no
// import, nothing is owned, the guard never fires, and VRAM behaves exactly as before.
static int sCarPageUploading;			// set while WE upload, so ours is not refused

// JERICHO: imported-page claims, kept as a small POOL. A claim records the frame the
// pin last confirmed that slot's rectangle for an imported set (0 = no claim).
// CarPageRectOwned refuses a world upload only while the claim is FRESH - the car has
// been drawn within CAR_PAGE_CLAIM_FRAMES. Once it has not, the world may take the
// rectangle back: the page re-streams from disk (cheap - there is no CD budget on PC),
// and CarImportPin re-uploads the car's page the next time the car IS drawn. A frame
// stamp per slot, rather than a bare owned flag, is what lets this grow into a real
// pool over the host's own car pages too (see the pool note in HACK.md).
#define CAR_PAGE_CLAIM_FRAMES 8

extern int FrameCnt;			// JERICHO: frame clock for the imported-page claim pool

static int sCarPageClaimFrame[19];
static unsigned int sJerTookSlotMask;		// JERICHO: resident slots an import ever wrote a page into
						// (JerWorldSelfRepair puts the level's page back)
static int sCarPageGiveBacks;		// world uploads that reclaimed a stale claim

/* JERICHO: what LoadPermanentTPages put in the world, so it can be put back.
 * Permanent pages and the host palette rows are read once from the level file.
 * A later upload into those rectangles (a custom bank, a pin that missed the
 * lower half pool) is not undone by clearing a claim: the pixels stay until
 * something reads the file again. Streamed slots are the spool's; they come
 * back only when they are asked for again. */
static int sWorldReloadReady;
static int sWorldPageSector = -1;
static int sWorldSpecPage1 = -1;
static int sWorldSpecPage2 = -1;
static RECT16 sWorldClutBeforePal;
static RECT16 sWorldClutAtPages;
static RECT16 sWorldTpageAtPages;
static int sWorldOrigCount;
static u_char sWorldOrigSet[TPAGE_SLOTS];
static int sWorldDirtyLogged;
static int sWorldSlotTaken;
static int sWorldStreamPending;
static int sWorldReloading;

static_assert(TPAGE_SLOTS == JER_WORLD_SLOTS, "world reload helpers use TPAGE_SLOTS");

extern int LoadedArea;			/* map.c: the area whose pages are on screen */
extern int tsetcounter;			/* spool.c */
extern int tsetpos;

// JERICHO: is this VRAM rectangle one an imported page owns? Exported so the spool's
// own upload paths can respect it too - they write texture_pages[] and call LoadImage
// directly, bypassing the LoadTPageAndCluts guard entirely, which is how the host's
// special-car pages kept landing on top of an imported player car.
int CarPageRectOwned(int x, int y)
{
	int i;

	// JERICHO: anything in the lower half pool half is JERICHO's. Rows 512..1023 are space no stock
	// path computes - tpagepos[] holds Y in {0,256} - so an upload aimed there is either
	// one of our own pin uploads (which bypass the guard via sCarPageUploading) or a stray
	// that must be refused. Checked before the slot table, which cannot describe it.
	if (y >= JER_VRAM_HALF_Y)
		return JerLowerPoolPageOwned(x, y);

	for (i = 0; i < 19; i++)
	{
		if (sCarPageClaimFrame[i] == 0 || tpagepos[i].x != x || tpagepos[i].y != y)
			continue;

		if (FrameCnt - sCarPageClaimFrame[i] <= CAR_PAGE_CLAIM_FRAMES)
			return 1;			// still the car's: refuse the world

		// Stale: the car has not been drawn for a while, so let the world have the
		// rectangle back. CarImportPin re-uploads the car's page when it is drawn again.
		sCarPageClaimFrame[i] = 0;
		sCarPageGiveBacks++;
	}

	return 0;
}

// JERICHO: the same question asked by SLOT, which is exact where a rectangle is not.
// `slot_tpagepos[]` (what the streamer uploads to) and `tpagepos[]` (what the pin
// places at) are two views that are not guaranteed to agree, so the streamer asks by
// slot - otherwise it could offer a rectangle the pin owns and upload a world page
// over the car.
int CarPageSlotOwned(int slot)
{
	if (slot < 0 || slot >= 19)
		return 0;

	if (sCarPageClaimFrame[slot] == 0)
		return 0;

	if (FrameCnt - sCarPageClaimFrame[slot] <= CAR_PAGE_CLAIM_FRAMES)
		return 1;

	sCarPageClaimFrame[slot] = 0;
	sCarPageGiveBacks++;

	return 0;
}

int LoadTPageAndCluts(RECT16 *tpage, RECT16 *cluts, int tpage2send, char *tpageaddress)
{
	return LoadTPageAndClutsN(tpage, cluts, tpage2send, tpageaddress, -1);
}

// JERICHO: LoadTPageAndCluts on a buffer of `len` bytes (len < 0 = the stock, unbounded
// path). An imported entry is refused (0) if its CLUTs or its compressed image would
// read past the buffer.
int LoadTPageAndClutsN(RECT16 *tpage, RECT16 *cluts, int tpage2send, char *tpageaddress, int len)
{
	int npalettes;
	int i;
	RECT16 temptpage;

	char* tempBuf;

	// JERICHO-HOOK: an imported page lives at this VRAM rectangle - the engine does
	// not get to replace it. See sCarPageOwned.
	if (!sCarPageUploading && CarPageRectOwned(tpage->x, tpage->y))
		return 0;

	if (len >= 0 && len < 4)
		return 0;

	npalettes = *(int *)tpageaddress;
	tpageaddress += 4;

	if (len >= 0 && (npalettes < 0 || npalettes > (len - 4) / 32))
		return 0;

	for (i = 0; i < npalettes; i++)
	{
		LoadImage(cluts, (u_long*)tpageaddress);
		tpageaddress += 32;

		texture_cluts[tpage2send][i] = GetClut(cluts->x, cluts->y);
		
		IncrementClutNum(cluts);
	}

	temptpage.x = tpage->x;
	temptpage.y = tpage->y;
	temptpage.w = tpage->w;
	temptpage.h = 256;

	if (len < 0)
		decomp_asm((char*)_other_buffer, tpageaddress);
	else if (decomp_asm_n((char*)_other_buffer, tpageaddress, len - 4 - npalettes * 32) == NULL)
	{
		printInfo("JERICHO-WARN: texture page %d: compressed image runs past its %d-byte entry - not uploaded\n", tpage2send, len);
		return 0;
	}

	LoadImage(&temptpage, (u_long*)_other_buffer);

	texture_pages[tpage2send] = GetTPage(0, 0, tpage->x, tpage->y);
	IncrementTPageNum(tpage);

	return 1;
}

// UNUSED
int Find_TexID(MODEL *model, int t_id)
{
	char *polylist;
	polylist = GET_MODEL_DATA(char, model, poly_block);

	for (int i = 0; i < model->num_polys; i++)
	{
		switch (*polylist & 0x1F)
		{
			case 4:
			case 5:
			case 6:
			case 7:
			case 20:
			case 21:
			case 22:
			case 23:
				if (polylist[2] == t_id)
					return 1;
		}

		polylist += PolySizes[*polylist];
	}
	
	return 0;
}

// [D] [T]
TEXINF* GetTEXINFName(char *name, int *tpagenum, int *texturenum)
{
	char *nametable;
	int i, j;
	nametable = texturename_buffer;

	for (i = 0; i < tpage_amount; i++)
	{
		int texamt = tpage_texamts[i];
		TEXINF *texinf = tpage_ids[i];

		for (j = 0; j < texamt; j++)
		{
			if (!strcmp(nametable + texinf->nameoffset, name))
			{
				*tpagenum = i;
				*texturenum = j;

				return texinf;
			}

			texinf++;
		}
	}

	return NULL;
}

// [D] [T]
TEXINF* GetTextureInfoName(char *name, TPAN *result)
{
	TEXINF *tex;
	int tpagenum;
	int texturenum;

	tex = GetTEXINFName(name, &tpagenum, &texturenum);

	result->texture_page = tpagenum;
	result->texture_number = texturenum;

	return tex;
}

// [D] [T]
// JERICHO: note the two encodings of `tpageloaded[]` in this file and leave them alone.
// This writes it 0-based (the slot number) while SendTPage writes `slot + 1` and compares
// `slot != tpageloaded[set] - 1`. The mismatch only ever makes SendTPage re-upload a set
// this function loaded (a redundant upload, which the import guard then refuses if the
// rectangle is a car's) - it cannot mis-point a page. Changing it would touch the
// streamer's skip logic for no gain, so the inconsistency is documented instead.
void update_slotinfo(int tpage, int slot, RECT16 *pos)
{
	tpageslots[slot] = tpage;
	tpageloaded[tpage] = slot;
	slot_tpagepos[slot].vx = pos->x;
	slot_tpagepos[slot].vy = pos->y;
}

// [D] [T]
/* JERICHO: the host's permanent/special page lists, KEPT.
 *
 * ProcessTextureInfo points permlist/speclist straight into the lump it is handed, and
 * that lump lives in _primTab1 - the renderer's primitive buffer (main.c reads DATA1
 * there and calls ProcessLumps on it). The lists are therefore valid only for the rest
 * of the level load: by the first drawn frame the ordering tables have written over
 * them. tpage_ids and texturename_buffer are already copied out for exactly this
 * reason; these two were not.
 *
 * Everything that reads them LATER was reading whatever the renderer last left there:
 *   - WorldPageBlockBytes summed garbage strides, so the re-read after an import let a
 *     world rectangle go measured zero bytes and printed "could not re-read the level's
 *     texture pages". The world page was never put back - the corrupted buildings after
 *     a few car changes.
 *   - WorldReplayPages walked those same strides and set ids.
 *   - CarImportHostOwnsSet asked "is this one of the level's own pages?" of noise.
 *
 * So snapshot them here, while the lump is still the lump, and point the globals at the
 * copy. permlist is a fixed 16-entry region in the format; speclist is bounded by the
 * same cap the level loader uses for spec pages. */
#define JER_PERMLIST_MAX	16
#define JER_SPECLIST_MAX	64

static XYPAIR sJerPermList[JER_PERMLIST_MAX];
static XYPAIR sJerSpecList[JER_SPECLIST_MAX];

static void JerKeepHostPageLists(void)
{
	int n;

	if (permlist != NULL && nperms > 0)
	{
		n = (nperms > JER_PERMLIST_MAX) ? JER_PERMLIST_MAX : nperms;

		if (n != nperms)
			printInfo("JERICHO-VRAM: the level names %d permanent pages but the list holds %d - keeping %d\n",
				nperms, JER_PERMLIST_MAX, n);

		memcpy(sJerPermList, permlist, sizeof(XYPAIR) * n);
		permlist = sJerPermList;
		nperms = n;
	}
	else
	{
		permlist = sJerPermList;
		nperms = 0;
	}

	if (speclist != NULL && nspecpages > 0)
	{
		n = (nspecpages > JER_SPECLIST_MAX) ? JER_SPECLIST_MAX : nspecpages;

		if (n != nspecpages)
			printInfo("JERICHO-VRAM: the level names %d special pages but the list holds %d - keeping %d\n",
				nspecpages, JER_SPECLIST_MAX, n);

		memcpy(sJerSpecList, speclist, sizeof(XYPAIR) * n);
		speclist = sJerSpecList;
		nspecpages = n;
	}
	else
	{
		speclist = sJerSpecList;
		nspecpages = 0;
	}
}

void ProcessTextureInfo(char *lump_ptr)
{
	int i;
	char* ptr;
	tpage_amount =  *(int *)lump_ptr;
	texamount = *(int *)(lump_ptr + 4);
	tpage_position = (TP *)(lump_ptr + 8);

	ptr = (char *)&tpage_position[tpage_amount + 1];

	for (i = 0; i < tpage_amount; i++)
	{
		texamount = *(int *)ptr;
		ptr += 4;

#ifndef PSX
		tpage_ids[i] = (TEXINF *)D_MALLOC(sizeof(TEXINF) * texamount);
		memcpy(tpage_ids[i], ptr, sizeof(TEXINF) * texamount);
#else
		tpage_ids[i] = (TEXINF *)ptr;
#endif

		ptr += (texamount * sizeof(TEXINF));

		tpage_texamts[i] = texamount;
	}

	nperms = *(int *)ptr;
	permlist = (XYPAIR *)(ptr + 4);

	ptr = (char *)&permlist[16];

	nspecpages = *(int *)ptr;
	speclist = (XYPAIR *)(ptr + 4);

	/* JERICHO: ...and off the lump, before the renderer reuses it (see above). */
	JerKeepHostPageLists();

	// initialize here on PSX
	InitCyclingPals();
}

#ifndef PSX
extern char g_CurrentLevelFileName[64];

// [A] one-shot texture replacement
void LoadPermanentTPagesFromTIM()
{
	int slot;

	for (slot = 0; slot < 19; slot++)
	{
		if(tpageslots[slot] != 0xFF)
		{
			int tpage = tpageslots[slot];
			LoadTPageFromTIMs(tpage);

#if 0
			// initialize ALL texture palettes
			// this makes damaged textures appear properly
			int pal = GetCarPalIndex(tpage);
			
			if (pal)
			{
				int carpal = GetCarPalIndex(tpage);

				if(carpal > 0)
				{
					for (int i = 0; i < 32; i++)
						civ_clut[carpal][i][0] = texture_cluts[tpage][i];
				}

			}
#endif
		}
	}
}

#endif // !PSX

void load_civ_palettes(RECT16 *cluts)
{
	return;
}

// ---------------------------------------------------------------------------
// JERICHO cross-city textures
//
// A vehicle imported from another city names ITS city's texture sets in its
// polygons. This level never loaded those pages, so their texture_pages[] and
// texture_cluts[] entries are still the dummy (960,0)/(960,16) values
// LoadPermanentTPages fills in first - which is why a foreign car renders as
// nothing at all. An imported city's page lists come from its own
// LUMP_TEXTUREINFO lump, which models.c located while reading that city's level
// file.
//
// This mirrors ProcessTextureInfo's walk but writes into import-side state: the
// host level's own tables are never taken over.
#define CAR_IMPORT_MAX_SETS	16

typedef struct
{
	int count;			// entries used
	int set[CAR_IMPORT_MAX_SETS];	// texture-set index (XYPAIR.x)
	int bytes[CAR_IMPORT_MAX_SETS];	// byte size of that set's data (XYPAIR.y)
} CAR_IMPORT_SETS;

// ONE list per city: a level can hold more than one city's car data, and each
// city's page list is its own (the same set number means a different page in
// another city). Indexed by city, so a set is resolved against ITS OWN list.
static CAR_IMPORT_SETS gCarImportPerms[CITY_COUNT];

/* JERICHO: what cross-city resources each resident SLOT holds.
 *
 * Nothing mapped a slot to what it owns, which is why a car's resources could not be
 * given back: the pin table is keyed by set (a record, not a car), the pool pages by
 * pin, the palette block by CITY, and the hot-load geometry by nothing at all. This is
 * that map, filled in where each piece is placed (CarSlotResNote after the pin walk,
 * CarSlotResNoteGeometry from the build) and reset with the rest of the import state.
 * A release needs it; nothing reads it for behaviour yet.
 *
 * Keyed by resident slot, because that is the unit that comes and goes: a player picks,
 * a peer joins, a peer leaves - each is a slot acquiring or giving up these. */
typedef struct
{
	int	used;			/* 0 = nothing cross-city on this slot */
	int	city;			/* -1 = the level's own car */
	int	pins;			/* pins recorded for this slot */
	int	poolPages;		/* of those, how many hold a lower-half pool page */
	int	clutRowBase;		/* this city's civ_clut block, -1 = none */
	int	clutRows;
	int	geometryBytes;		/* the hot-load pool block, 0 = built at level load */
} CAR_SLOT_RES;

static CAR_SLOT_RES sCarSlotRes[MAX_CAR_RESIDENT_MODELS];
static CAR_IMPORT_SETS gCarImportSpecs[CITY_COUNT];
static int gCarImportTexParsed[CITY_COUNT];

static void CopyImportSetList(const XYPAIR* list, int n, CAR_IMPORT_SETS* out)
{
	int i;

	out->count = 0;

	if (list == NULL || n <= 0)
		return;

	if (n > CAR_IMPORT_MAX_SETS)
		n = CAR_IMPORT_MAX_SETS;

	for (i = 0; i < n; i++)
	{
		out->set[i] = list[i].x;
		out->bytes[i] = list[i].y;
	}

	out->count = n;
}

// Parse the imported city's page lists. Same layout as ProcessTextureInfo:
// [tpage_amount][texamount][TP array][one length-prefixed TEXINF array per
// tpage][nperms][permlist][16-entry region][nspecpages][speclist].
// A no-op when nothing is imported, and it fails safe on anything malformed.
// Parse ONE city's page lists. Same layout as ProcessTextureInfo:
// [tpage_amount][texamount][TP array][one length-prefixed TEXINF array per
// tpage][nperms][permlist][16-entry region][nspecpages][speclist].
// A no-op when that city is not held, and it fails safe on anything malformed.
// JERICHO: give a guest city the page numbers its own imported data uses.
//
// carTpages is a static table and only the four Driver 2 rows are initialised, so a
// guest city's slots 1..7 read ZERO. The palette walk matches the imported lump's
// tpage against this table, so with zeros in those slots only a tpage of 0 could ever
// resolve - and it resolved to the block's first row, because slot 0 happens to hold 0
// too. Every other entry fell through and the whole palette lump landed on one row:
// measured as "rows 9..15 are READ by the built model but the lump wrote nothing to
// them", which is a car drawn in a single colour.
//
// The numbers come from the city's OWN lists, just parsed by the caller: six static
// permanent entries then the two the host level takes at run time - the same layout
// Driver 2's own rows use, and the order CarPalIndexInCity assumes.
//
// Never touches the host: carTpages[GameLevel] is the level's own and its 6/7 are
// written by the level loader.
static void CarImportFillCarTpages(int city)
{
	int i, have = 0;

	if (city < 0 || city >= CITY_COUNT || city == GameLevel)
		return;

	/* JERICHO: a city the static table ALREADY describes keeps its own row.
	 *
	 * Measured 2026-10-10 (JERICHO_DIAG_PALBAKE): the imported palette lump is keyed by
	 * these very pages. HAVANA's lump holds 10,35,20,37,51 and its static row is
	 * {10,36,35,20,37,51,...}; CHICAGO's lump holds 1,65,62,50,63 against its static
	 * {1,58,65,62,50,63,...}; VEGAS's holds 41,54,62,17,32 against {41,59,54,62,17,32,...}.
	 * Three cities, every lump page a static-table page and not one of them in the row
	 * this function used to write.
	 *
	 * That row came from gCarImportPerms, which is parsed from the city's PERMLIST --
	 * its permanent page list (texture.c, "permlist IS the host's own page list"), so
	 * XYPAIR.x there is a page, just not a CAR page: HAVANA's parses to 0,1,2,3,4,10.
	 * Refilling carTpages from it pointed every lookup at pages the lump does not use,
	 * so a model's bake AND the palette walk both failed to classify the pages they were
	 * given and fell to the block base row -- which is the city's own first car row --
	 * and overwrote each other there. Several imported cars sharing one wrong palette is
	 * exactly what that looks like.
	 *
	 * The refill exists for a guest the static table has NO row for, which is the case
	 * below: those eight slots read zero and this still fills them. */
	for (i = 0; i < 8; i++)
	{
		if (carTpages[city][i] != 0)
			have = 1;
	}

	if (have)
		return;

	for (i = 0; i < 8; i++)
		carTpages[city][i] = 0;

	for (i = 0; i < 6 && i < gCarImportPerms[city].count; i++)
	{
		int set = gCarImportPerms[city].set[i];

		// carTpages is a char[8], and the comparison reads it as an int. A set
		// number that does not fit would silently become another page, so leave
		// the slot zero and say so rather than store a truncated number.
		if (set < 0 || set > 127)
		{
			printInfo("cross-city: %s set %d does not fit carTpages (%d..127) - leaving slot %d empty\n",
				LevelNames[city], set, 0, i);
			continue;
		}

		carTpages[city][i] = (char)set;
	}

	for (i = 0; i < 2 && i < gCarImportSpecs[city].count; i++)
	{
		int set = gCarImportSpecs[city].set[i];

		if (set < 0 || set > 127)
			continue;

		carTpages[city][6 + i] = (char)set;
	}
}

static void ParseImportedTextureInfoForCity(int city)
{
	char* lump;
	char* ptr;
	char* end;
	int size = 0;
	int tpageAmount;
	int i;

	gCarImportPerms[city].count = 0;
	gCarImportSpecs[city].count = 0;
	gCarImportTexParsed[city] = 0;

	if (!CarImportCityHeld(city))
		return;

	lump = GetCarImportTextureInfoForCity(city, &size);

	if (lump == NULL || size < 16)
		return;

	end = lump + size;
	tpageAmount = *(int*)lump;

	ptr = (char*)&((TP*)(lump + 8))[tpageAmount + 1];

	// one length-prefixed TEXINF array per texture page
	for (i = 0; i < tpageAmount; i++)
	{
		int texamount;

		if (ptr + 4 > end)
			return;

		texamount = *(int*)ptr;
		ptr += 4;

		if (texamount < 0 || ptr + (size_t)texamount * sizeof(TEXINF) > end)
			return;

		ptr += texamount * sizeof(TEXINF);
	}

	if (ptr + 4 > end)
		return;

	{
		int nperms = *(int*)ptr;

		ptr += 4;

		if (nperms < 0 || ptr + (size_t)nperms * sizeof(XYPAIR) > end)
			return;

		CopyImportSetList((XYPAIR*)ptr, nperms, &gCarImportPerms[city]);
	}

	// the permanent list occupies a fixed 16-entry region
	ptr = (char*)&((XYPAIR*)ptr)[16];

	if (ptr + 4 > end)
		return;

	{
		int nspec = *(int*)ptr;

		ptr += 4;

		if (nspec < 0 || ptr + (size_t)nspec * sizeof(XYPAIR) > end)
			return;

		CopyImportSetList((XYPAIR*)ptr, nspec, &gCarImportSpecs[city]);
	}

	gCarImportTexParsed[city] = 1;

	// both lists are parsed now, so the guest's page numbers are known
	CarImportFillCarTpages(city);

	// Say whether this city's CAR sets are among the loaded page lists - those
	// are the sets an imported vehicle's polygons name. Entries 6..7 of
	// carTpages are filled in at run time for the CURRENT level, so only the
	// six static ones can be checked here.
	//
	// Also prove the bytes are reachable: the permanent page data is
	// concatenated after DATA1 in that city's file, one entry per listing, each
	// sector-aligned - so a set's offset is the running total of the aligned
	// sizes before it, which is exactly how LoadPermanentTPages carves them.
	{
		int base = GetCarImportPageBaseForCity(city);
		int wanted = 0;
		int found = 0;

		for (i = 0; i < 6; i++)
		{
			int set = carTpages[city][i];
			int j;
			int offset = 0;

			if (set == 0)
				continue;

			wanted++;

			for (j = 0; j < gCarImportPerms[city].count; j++)
			{
				if (gCarImportPerms[city].set[j] == set)
				{
					int cluts = 0;

					found++;

					if (base >= 0 && ReadCarImportFileForCity(city, base + offset, &cluts, sizeof(cluts)))
						printInfo("cross-city: %s set %d at +%d, %d bytes, %d clut rows\n",
							LevelNames[city], set, offset, gCarImportPerms[city].bytes[j], cluts);

					break;
				}

				offset += (gCarImportPerms[city].bytes[j] + CDSECTOR_SIZE - 1) & -CDSECTOR_SIZE;
			}
		}

		printInfo("cross-city: %s page lists - %d permanent sets, %d special sets, %d/%d car sets present\n",
			LevelNames[city], gCarImportPerms[city].count, gCarImportSpecs[city].count, found, wanted);
	}
}

// Parse EVERY held city's page list. A set is resolved against ITS OWN city's
// list, because the same set number means a different page in another city - so
// one city's list cannot stand in for another's.
static void ParseImportedTextureInfo(void)
{
	int city;

	for (city = 0; city < CITY_COUNT; city++)
		ParseImportedTextureInfoForCity(city);
}

// JERICHO: parse ONE city's page list, for a city read in MID-LEVEL (the hot load).
//
// ParseImportedTextureInfo runs once, at level load, for the cities held THEN. A city
// read in later never got its lists, so the pin walk could not find its sets' pages and
// skipped them ("HAVANA set 37 is not in its page list - skipped") - the index stayed
// baked with nothing behind it, so the model drew whatever that page held: "the palette
// is correct but the texture still seems wrong ... for havana". Called from
// InitCarImportMidLevel, next to the read that makes the city held in the first place.
void CarImportPageListsForCity(int city)
{
	ParseImportedTextureInfoForCity(city);
}

// Whether the level's own page load already claimed this texture set. Scans the
// slot table rather than tpageloaded, because slot 0 is a valid slot and so
// indistinguishable from "not loaded" in that array.
static int LevelTookTPage(int tpage)
{
	int i;

	// TPAGE_SLOTS, not a policy limit: tpageslots is 19 entries and this is the array
	// bound. It is NOT the reason a host set could read as unused - HostUsesTPage asks the
	// level's own page list (permlist), which covers every permanent page regardless of
	// how many slots the table can hold.
	for (i = 0; i < slotsused && i < TPAGE_SLOTS; i++)
	{
		if (tpageslots[i] == tpage)
			return 1;
	}

	return 0;
}

// JERICHO: where a set is in a collected list, or -1. LoadImportedTPages needs the
// position, not just the answer, to add a second owner to a set it already took.
static int SetIndexInList(int* sets, int n, int set)
{
	int i;

	for (i = 0; i < n; i++)
	{
		if (sets[i] == set)
			return i;
	}

	return -1;
}

// JERICHO: the same, for the pin walk's parallel sets[]/setCity[] arrays. A set NUMBER is
// per-city: NEWYORK set 1 and MIAMI set 1 are different pages, so merging them by number
// alone pinned only the first city's copy. That left every later city's set 1 (and any
// other number two cities share) with no pin, while its polys still baked an index - the
// readiness gate now reports exactly that, and this is the lookup that keeps them apart.
static int SetIndexInCityList(const int* sets, const int* cities, int n, int set, int city)
{
	int i;

	for (i = 0; i < n; i++)
	{
		if (sets[i] == set && cities[i] == city)
			return i;
	}

	return -1;
}

// Whether a set is already in a collected list.
static int SetInList(int* sets, int n, int set)
{
	int i;

	for (i = 0; i < n; i++)
	{
		if (sets[i] == set)
			return 1;
	}

	return 0;
}

// The distinct texture sets a car model paints with. polyList[1] is the set - the
// draw path indexes texture_pages[texture_set] with it (cars.c) - and only the
// textured poly types carry one. PolySizes walks the packed list exactly as the
// renderer does.
static int CollectModelSets(MODEL* model, int* sets, int n, int max)
{
	char* polylist;
	int i;

	extern int PolySizes[56];

	if (model == NULL)
		return n;

	polylist = GET_MODEL_DATA(char, model, poly_block);

	for (i = 0; i < model->num_polys && n < max; i++)
	{
		switch (*polylist & 0x1F)
		{
			case 4: case 5: case 6: case 7:
			case 20: case 21: case 22: case 23:
			{
				int set = (u_char)polylist[1];

				if (set != 0 && !SetInList(sets, n, set))
					sets[n++] = set;

				break;
			}
		}

		polylist += PolySizes[*polylist & 0x1f];
	}

	return n;
}

// Whether a texture set belongs to the level's own city. Its car pages are loaded,
// or streamed on demand, by the level itself, so an import must never take one.
// specTpages is checked because carTpages[GameLevel][6..7] are only filled in
// further down LoadPermanentTPages - specTpages[GameLevel] covers those numbers.
static int HostOwnsCarTPage(int tpage)
{
	int i;

	for (i = 0; i < 8; i++)
	{
		if (carTpages[GameLevel][i] == tpage)
			return 1;
	}

	for (i = 0; i < 12; i++)
	{
		if (specTpages[GameLevel][i] == tpage)
			return 1;
	}

	return 0;
}

// JERICHO: does the HOST level draw with this texture set AT ALL?
//
// This is the question an import must ask before it writes a page, and the old test was
// narrower in two ways that both left the host repainted:
//
//   - it knew only the host's CAR pages (carTpages/specTpages), so a set the host uses for
//     a PEDESTRIAN or a scenery prop read as "the host does not use this" and the import
//     wrote its page IN PLACE. Pedestrians read texture_pages[]/texture_cluts[] with no
//     city awareness at all (draw.c, and their colour row is civ_clut[0], motion_c.c), so
//     those peds came out with the imported car's pixels - the "the host's own pedestrians
//     and regional traffic are mangled" report. Consistently, not occasionally: a set the
//     host shares with the guest city ALWAYS collides.
//   - LevelTookTPage only scanned the resolved slot table, whose loop caps at 19, so a
//     permanent page past slot 19 also read as unused.
//
// permlist IS the host's own page list (LoadPermanentTPages loads exactly those, and
// update_slotinfo puts them in tpageslots), and speclist is its special-page list, so
// with the car tables this answers for every set the host draws with - and it subsumes
// LevelTookTPage, whose only other sources are those two lists plus a spool special.
// JERICHO: WHICH of the host's lists says it uses this set - ordered so the answer says
// whether the OLD test would have caught it:
//
//   "host car page" / "resolved slot"  -> the narrow test (LevelTookTPage, whose loop caps
//                                         at 19, or HostOwnsCarTPage) already said yes.
//                                         No behaviour change for these.
//   "specs" / "perms/ped-scenery"      -> ONLY the wide test catches it. perms is the
//                                         level's own page list, where PEDESTRIANS and
//                                         scenery live; specs is its special-page list.
//                                         These are the sets the import used to write IN
//                                         PLACE, repainting the host's pedestrians with the
//                                         imported car's pixels - measured as common: 1-4
//                                         of every 9 candidates, host-dependent.
//
// The union is the same either way; the order only makes the *reason* readable.
static const char *HostUseReason(int tpage)
{
	int i;

	// JERICHO: the level's FULL page space is 0..tpage_amount-1 — the permanent pages AND
	// the region-streamed building pages the spool loads on demand. The checks below see
	// only the permanent/spec ones (permlist/speclist), so an imported set that collided
	// with a STREAMED page kept its number and the spool later overwrote it — scenery
	// wearing a car texture, or the car wearing a building. Treat every level page as
	// host-owned so such a set is remapped off it (CarImportDstSetCore).
	if (tpage >= 0 && tpage < tpage_amount)
		return "level page";

	if (HostOwnsCarTPage(tpage))
		return "host car page";

	if (LevelTookTPage(tpage))
		return "resolved slot";

	for (i = 0; i < nspecpages; i++)
	{
		if (speclist[i].x == tpage)
			return "specs";
	}

	for (i = 0; i < nperms; i++)
	{
		if (permlist[i].x == tpage)
			return "perms/ped-scenery";
	}

	return "-";
}

static int HostUsesTPage(int tpage)
{
	return HostUseReason(tpage)[0] != '-';
}

// JERICHO: index remap for imported vehicles.
//
// A texture set number can only mean one thing at a time, and the host city already
// means something by some of the numbers the source city uses. Rather than skip
// those sets - which left an imported car drawing host textures on part of its body
// - the imported page goes to a free set index and the car's own polygons are
// translated onto it as they are converted into engine form (cars.c, in
// plotNewCarModel). Nothing of the host's is touched.
// Enough for BOTH imported cities: each contributes its own sets that the level
// already resolved, so one city's six was the old ceiling and a second city
// overflows 8. These are small int arrays - the cost is a few hundred bytes.
#define CAR_REMAP_MAX 96	/* one entry per (city, set) now that every import set gets its own handle */

static int sRemapFrom[CAR_REMAP_MAX];
static int sRemapTo[CAR_REMAP_MAX];
static int sRemapCity[CAR_REMAP_MAX];	// JERICHO (D3): the SOURCE CITY the entry is for - see CarImportDstSetCore
static int sRemapCount;

// JERICHO (D3): which source city an import index belongs to, as city + 1 (0 = no import
// holds it, so the zero-initialised table is already "all free").
// A set number means one page per CITY, so two guest cities that both name set 20 must not
// both write texture_pages[20]: the second one is given an index of its own.
static int sIndexCity[JER_TPAGE_SLOTS];

// Set while an imported vehicle's polys are being converted, so CarSetRemap only
// applies to THAT car. It has to be per-car: the remap maps e.g. 54 -> 110 because
// the imported car's 54 means the source city's page, but a HOST car whose set 54
// means the host's own page must still read 54. Chicago's own car set list contains
// 54, so a global remap would have retextured host cars with the imported city's
// pages - the same class of bug as the civ_clut clobber.
static int sCarSetRemapActive;
static int sCarSetRemapCity;		// JERICHO (D3): the source city of the car being converted

void CarSetRemapEnable(int on, int city)
{
	sCarSetRemapActive = on;
	sCarSetRemapCity = city;
}

// Translate a source-city set number to the index its page was loaded at. Identity
// unless we are converting an imported car, so host cars and import-free levels are
// unaffected.
//
// The index is decided HERE, once, and shared by the two places that need it: the model
// BUILD (which bakes it into every poly - CAR_BAKE_TPAGE) and the PIN (which fills
// texture_pages at draw time). They must agree, because the polys read
// texture_pages[that index]. They used to be computed separately, and that is why a
// special body's third set was baked as the host's index 1 while the pin filled index
// 110: measured, 48 of 254 polys read the host's page (704,0) instead of the imported one.
int CarImportDstSet(int set);	// defined below, once the free-index allocator is in scope
int CarImportPinDstSet(int set, int city);	// the same decision, for the pin (outside the build)

int CarSetRemap(int set)
{
	return CarImportDstSet(set);
}

// First set index above everything a city uses that is still free. City car sets
// live in the low numbers (10..68 in all four), so the top of the 128-entry table is
// unused - and tpageloaded stays zero for any index never loaded. The host's car and
// special sets are excluded explicitly as well, so a destination can never collide
// with a meaning the host needs.
//
// JERICHO: reservation matters. `tpageloaded[]` only becomes non-zero when a page is
// PLACED, and placement is draw-time - so two sets imported during one load both saw
// 110 free and BOTH took it. That collapsed the car's two pages onto one index: the
// second's pixels and CLUTs replaced the first's, and the car sampled one page for both
// parts (the "broken textures on the modded car" report). The reservation list is what
// makes the answer stable between the re-index and the placement.
static int sReservedSet[CAR_REMAP_MAX];
static int sReservedCount;

static int SetIndexReserved(int i)
{
	int k;

	for (k = 0; k < sReservedCount; k++)
	{
		if (sReservedSet[k] == i)
			return 1;
	}

	return 0;
}

/* JERICHO: one line per (city,set) when no page number is left - the call repeats on every
 * spawn attempt (1500+ identical lines in one session). Cleared when the city is forgotten or
 * the import state resets, so the next failure after a release is reported again. */
static unsigned char sNoIndexLogged[CITY_COUNT][128];

/* Remove remap entry `r` and the reservation its index holds. The caller decides what
 * becomes of sIndexCity[index]. (Was copied three times: ped give-back, slot release,
 * city forget.) */
static void CarRemapDropAt(int r)
{
	int k, to = sRemapTo[r];

	for (k = 0; k < sReservedCount; k++)
	{
		if (sReservedSet[k] != to)
			continue;

		for (; k < sReservedCount - 1; k++)
			sReservedSet[k] = sReservedSet[k + 1];

		sReservedCount--;
		break;
	}

	for (k = r; k < sRemapCount - 1; k++)
	{
		sRemapFrom[k] = sRemapFrom[k + 1];
		sRemapTo[k] = sRemapTo[k + 1];
		sRemapCity[k] = sRemapCity[k + 1];
	}

	sRemapCount--;
}

/* JERICHO: the page-number pool's own check, printed next to the CLUT ledger. A city that is
 * not held but still owns numbers is a leak (the "no free import index" bug): say so in the
 * console, once per report, instead of letting later cars fail. */
void JerImportIndexReport(void)
{
	int i, held = 0, leaked = 0, peds = 0;

	for (i = JER_IMPORT_PAGE_FIRST; i <= JER_IMPORT_PAGE_LAST; i++)
	{
		int c = sIndexCity[i] - 1;

		if (sIndexCity[i] == 0)
			continue;

		held++;

		if (c >= CITY_COUNT)		/* a baked-ped key (models.c JER_PED_BAKED_KEY) */
		{
			peds++;
			continue;
		}

		if (c < 0 || !CarImportCityHeld(c))
		{
			leaked++;
			printInfo("JERICHO-INDEX: handle %d is claimed by %s, which holds no car data - leaked\n",
				i, (c >= 0) ? LevelNames[c] : "?");
		}
	}

	printInfo("JERICHO-INDEX: import handles %d..%d: %d held (%d by baked peds), %d free, %d leaked\n",
		JER_IMPORT_PAGE_FIRST, JER_IMPORT_PAGE_LAST, held, peds, JER_IMPORT_PAGE_COUNT - held, leaked);

	if (leaked > 0)
		jer_console_log("[carimport] warning: %d import handle(s) are held by cities with no cars (%d of %d free)",
			leaked, JER_IMPORT_PAGE_COUNT - held, JER_IMPORT_PAGE_COUNT);
}

static int FindFreeSetIndex(void)
{
	int i;

	for (i = JER_IMPORT_PAGE_FIRST; i <= JER_IMPORT_PAGE_LAST; i++)
	{
		if (tpageloaded[i] != 0 || SetIndexReserved(i) || sIndexCity[i] != 0)
			continue;

		// JERICHO: never hand an import an index the HOST draws with.
		//
		// The two car-table loops that used to be here were the whole test, and they left
		// the level's OWN page list unasked (permlist/speclist - scenery and pedestrians).
		// HostUsesTPage asks all of it, so this is the invariant stated where the index is
		// actually chosen, rather than relying on tpageloaded's bookkeeping above being
		// complete. If an import ever ends up on a host set, this is the line that should
		// have stopped it.
		if (HostUsesTPage(i))
			continue;

		return i;
	}

	return 0;
}

// The decision itself, shared by the build (which bakes it) and the pin (which fills it).
// The `sCarSetRemapActive` guard lives in CarImportDstSet, NOT here: the pin runs long
// after the build has finished, and the first cut of this had the guard here - so the
// pin's lookup returned the set unchanged, recorded index 1 while the polys had baked
// 110, and the 32 polys that name set 1 kept reading the host's page.
static int CarImportDstSetCore(int set, int city)
{
	int i, free;

	for (i = 0; i < sRemapCount; i++)
	{
		if (sRemapFrom[i] == set && sRemapCity[i] == city)
			return sRemapTo[i];
	}

	// A set the level has already resolved keeps its meaning (the host city owns that
	// number), so the imported page goes to a free index instead - allocated at BUILD
	// time so the bake cannot disagree with the pin. A set the level never resolved is
	// left as it is: the pin replaces texture_pages[set] with the imported page, and the
	// polys read exactly that.
	//
	// REVERTED FROM "always take an import index", and the reason matters more than the
	// code: that version was meant to stop an imported car landing on a world page (the
	// HAVANA "0 in the pool" case), and instead the user came back with "the frontend
	// completely fails to work correctly and is still accepting input but visually does
	// not update at all after returning to the frontend menu". Taking a remap index for
	// every set put imported pages into the index space the FRONTEND draws from (the
	// attract screen and the menus draw cars), so the menus stopped updating while the
	// input still worked. The imported-page problem needs a fix that cannot reach the
	// frontend's pages - see the pool/authority notes in MP_ADAPTER.md - not a wider grab.
	//
	// JERICHO: the test is HostUsesTPage - "does the host draw with this set at all?" -
	// not the old "is it one of the 19 resolved slots, or one of the host's car pages".
	// See HostUsesTPage for what the narrow version cost (repainted pedestrians).
	//
	// JERICHO (D3): ...and only for ONE guest city. The decision used to be keyed by the set
	// number alone, so two guest cities naming the same set (common: the civilian lists
	// overlap) got the same index and both pins wrote texture_pages[that index] - last
	// writer won, and once one city's car was released the other drew a freed pool page.
	// The first city to name a free number keeps it; any other city is re-indexed exactly
	// like a host-used set.
	if (set < 0 || set >= 128)
		return set;

	/* JERICHO: EVERY import set takes a handle of its own (JER_IMPORT_PAGE_FIRST..LAST), even one
	 * the host does not use. It used to keep its own number when the host left it free, which
	 * made the import a tenant of the host's number space: a later level page, a frontend page or
	 * another guest city naming the same number was a conflict to resolve after the fact. A
	 * handle range nothing else names cannot conflict. */
	free = FindFreeSetIndex();

	// no room: keep the host's page for this part, as before. The pins refuse an
	// unremapped host set (CarImportPinIsHostSet), so the host page is never overwritten.
	if (free == 0 || sRemapCount >= CAR_REMAP_MAX)
	{
		if (city >= 0 && city < CITY_COUNT && !sNoIndexLogged[city][set])
		{
			sNoIndexLogged[city][set] = 1;

			printInfo("carimport: %s set %d -> no free import index (host reserved: %s) - the part keeps the host page\n",
				LevelNames[city], set, HostUsesTPage(set) ? HostUseReason(set) : "another guest city");
			jer_console_log("[carimport] %s set %d: no free page number (all %d import handles are held by other cities' cars) - cars needing it will not load until one is released",
				LevelNames[city], set, JER_IMPORT_PAGE_COUNT);
		}
		else if (city < 0 || city >= CITY_COUNT)
			printInfo("carimport: ? set %d -> no free import index\n", set);

		return set;
	}

	sRemapFrom[sRemapCount] = set;
	sRemapTo[sRemapCount] = free;
	sRemapCity[sRemapCount] = city;
	sRemapCount++;
	sIndexCity[free] = city + 1;

	if (sReservedCount < CAR_REMAP_MAX)
		sReservedSet[sReservedCount++] = free;	// keep the next set out of it

	printInfo("carimport: %s%s set %d -> %d (host reserved: %s; host sets 0..%d; decided once, so the bake and the pin agree)\n",
		(city >= CITY_COUNT && city < 2 * CITY_COUNT) ? "baked peds of " : "",
		(city >= 0 && city < CITY_COUNT) ? LevelNames[city] :
		(city >= CITY_COUNT && city < 2 * CITY_COUNT) ? LevelNames[city - CITY_COUNT] : "?", set, free,
		HostUsesTPage(set) ? HostUseReason(set) : "another guest city", tpage_amount - 1);

	return free;
}

// What the imported car's polys are baked with, and what the pin fills.
int CarImportDstSet(int set)
{
	return sCarSetRemapActive ? CarImportDstSetCore(set, sCarSetRemapCity) : set;
}

// For the pin, which runs outside the build: the mapping is the same one the build used,
// so the page it fills is the page the polys read.
int CarImportPinDstSet(int set, int city)
{
	return CarImportDstSetCore(set, city);
}

// JERICHO: public face of HostUsesTPage, for GetCarPalIndex (cars.c): a page the host draws
// with must never be answered from an imported city's table.
int JerHostUsesTPage(int tpage)
{
	return HostUsesTPage(tpage);
}

// JERICHO: the invariant every pin checks before it writes texture_pages[dst]: an
// import may never land on a set the host draws with. Only true when the remap ran
// out of room and handed the host's own number back.
static int CarImportPinIsHostSet(int set, int dst)
{
	return dst == set && HostUsesTPage(set);
}


// JERICHO: pinning for imported pages.
//
// The slot table does not stay as the import left it: a later load pass memsets
// tpageloaded and resets tpageslots, after which the imported pages are unclaimed -
// and they sit at tpagepos[slot], the very VRAM rectangles the engine's own slots
// stream into. So a region page overwrites their pixels while the imported car keeps
// sampling the coordinates, which reads as wrong UVs or wrong colours.
//
// So each imported page is remembered, and re-uploaded whenever the slot table no
// longer shows it as ours. The page bytes come back from the source city's level
// file, which is already open-able (ReadCarImportFile) - no need to hold megabytes.
// JERICHO: how many imported pages can be pinned at once. A 3-city mashup asks for 13
// (measured: 8 pinned + 5 DROPPED), and a dropped pin is not a miss - the index was
// already allocated by CarImportDstSetCore and baked into the model's polys, so its
// polys read the dummy (960,0), a live host slot.
//
// The ceiling is NOT the free-index window (110..127, 18 indices): that window only
// bounds the sets the HOST owns and that are therefore RE-INDEXED. A set the host
// never resolved keeps its own index (e.g. HAVANA 35/21), so it does not come out of
// that window at all -- which is how a 3-guest-city lobby can want more than 18 pins.
// Three guest cities each contributing up to 8 sets (a full civilian carTpages list
// plus two spec pages) is 24, so the ORIGINAL table sized for that. The D1 registry
// made it 9 source cities, and a multi-city cycle can hold pages for more than three
// cities at once (pages go to the lower half pool, not the 3-block civ_clut column),
// so the ceiling is raised to the pool's own size. The deeper fix - releasing a city's
// pins/palette tables when its last car is released - is TODO(#14); this headroom is
// the safe stopgap, not the cure. The hard ceiling is JER_POOL_PAGES.
#define CAR_PIN_MAX 30
#define JER_PED_PIN_OWNER 30		/* the pin-owner bit used by the imported on-foot character */
/* A pin's owners are a 32-bit mask; every resident slot must fit in it or a released
 * car's page would stay owned by a bit that does not exist. */
#if CAR_PIN_OWNERS_MAX < MAX_CAR_RESIDENT_MODELS
#error "CAR_PIN_OWNERS_MAX must cover every resident model slot"
#endif

// JERICHO: the pool must be able to hold EVERY pin. That is what makes the world-side
// fallback in CarPageFindSlot unreachable rather than merely unlikely: a pin takes a lower
// half pool page first, and there are never more pins than pool pages (24 <= 30). If this
// ever stops holding, an import would have to evict a WORLD texture for its own page - the
// "buildings show the car's texture" corruption - so fail the build rather than ship it.
#if CAR_PIN_MAX > JER_POOL_PAGES
#error "CAR_PIN_MAX exceeds the lower half pool (JER_POOL_PAGES): an import could evict a world page"
#endif

static int sPinCount;
static int sPinDropped;			// JERICHO: pages asked for after the table filled - see CarPinRecord

// JERICHO: the sets CarPinRecord had to DROP, because the table was full.
//
// A dropped set still has an index that CarImportDstSetCore allocated and the model's
// polys baked, so the POLYS STILL READ ITS PALETTE ROW. That row is marked for upload from
// `sPinSet[]` - which a dropped set never enters - so before this, a drop meant a
// `civ_clut` row that nothing wrote, and the car wore whatever was there. The page is lost
// either way; the colour is not, so the drops are recorded and not merely counted.
#define CAR_DROP_MAX	16
static int sPinDroppedSet[CAR_DROP_MAX];
static int sPinDroppedCity[CAR_DROP_MAX];
static int sPinDroppedOwners[CAR_DROP_MAX];	// JERICHO: resident slots (bitmask) whose model names it
static int sPinDroppedKept;		// recorded (vs counted only, once CAR_DROP_MAX is reached)
static int sPalDone;			// JERICHO: the deferred palette upload has run for THIS level
static unsigned char sPalRowsDone[CIV_CLUT_ROWS];	// JERICHO: which civ_clut rows are already
							// IN VRAM this level. The upload used to be a
							// one-shot latch, so a pin recorded after the
							// first call never got its rows; it is now
							// driven by "needed and not yet done".
static int sPalUploaded;		// JERICHO: how many CLUT slots it wrote (0 = nothing, the interesting failure)
static int sPalRowsForgotten;		// JERICHO: rows a slot release gave back, so the next user re-uploads them
static int sPinSet[CAR_PIN_MAX];		// the set number the CAR asks for
static int sPinIndex[CAR_PIN_MAX];		// the index its page is loaded at
// JERICHO: the old `sPinSlot` meant TWO things - the resident slot that owned the pin
// (CarPinRecord, the manifest, the release) and the world TEXTURE slot the page was placed in
// (CarImportPin's fallback). The placement overwrote the owner, so a release could miss the
// pin or remove someone else's. Split into the two arrays below.
static int sPinOwners[CAR_PIN_MAX];		// resident slots (bitmask, see carpinref.h) whose models
						// name this set. The page is given back only when this
						// reaches 0 - two imported cars can share a page.
static int sPinTexSlot[CAR_PIN_MAX];		// the WORLD texture slot (tpagepos[]) it lives in, -1 while
						// unplaced or when it is in the lower half pool
static int sPinPool[CAR_PIN_MAX];		// JERICHO: the lower half pool page it lives in
						// instead, or -1 when it is in the base half. An
						// lower half pool pin has no slot: rows 512..1023 are not
						// tpagepos[] and must stay out of tpageslots /
						// tpageloaded / slot_clutpos, which are the world
						// streamer's slot space (spool.c indexes
						// slot_clutpos with tpageloaded[x] - 1).
static int sPinOffset[CAR_PIN_MAX];		// where its bytes are in the source city's file
static int sPinSize[CAR_PIN_MAX];
static int sPinCity[CAR_PIN_MAX];		// WHICH city's level file those bytes come from --
						// a level can hold more than one city's car data now,
						// so the page must be read from ITS OWN file
static int sPinPreferred[CAR_PIN_MAX];		// the rectangle the REPLACED car's page used, or -1
static int sPinClutY[CAR_PIN_MAX];		// JERICHO: first row of this pin's CLUT band in the lower
						// half pool column (always starting at x=960), -1 = none
static int sPinClutRows[CAR_PIN_MAX];		// its height in whole rows
static int sPinPoolOnly[CAR_PIN_MAX];		// JERICHO: this pin must live in the lower half pool;
						// no world-page fallback
static int sPinForcePool;			// set while recording a pool-only pin
static int sPinEvicted[CAR_PIN_MAX];		// JERICHO: its pool page was given to another import
						// (CarPinEvictIdlePool); placed again only once a car
						// is on one of its owner slots, so idle pins do not
						// take turns evicting each other every frame
static int sJerPedPinsRecorded;
static int sJerPedPinFailed;
static int sPinClutStarted;			// the first band has been taken this level (for the log)
static int sPinClutReused;			// bands served from the free list
static int sPinClutReclaimed;			// rows given back by released pins
static int sPinPagesReclaimed;			// pool pages given back by released pins
static int sPinEvictions;			// world pages taken back this run, for the dump
static int sPinUnusedTakes;			// wasted host car pages taken instead - the #3 win
static int sJerPinPoolFull;			// JERICHO: pins that found the lower half pool full
static int sJerPinNoPage;			// JERICHO: pins refused a world rectangle (should stay 0 - see CAR_PIN_MAX)
static int sPinReloads;				// times we re-uploaded a page we had already placed - the thrash meter
static int sPinRowLeaks;			// imported sets whose row came back a HOST row (refused, and logged)
static int sPinBandSafe;			// the pin band starts inside the CLUT-safe area (above the font)

// JERICHO: the texture sets each imported model's OWN polygons name. buildNewCarFromModel
// collects them as it walks the poly stream (the engine's own, reliable PolySizes walk);
// LoadImportedTPages then imports only these instead of a whole city's six civilian sets.
// Without it a civilian import asks for 6 pages while the level leaves 5, so one page
// stays unplaced - and an unplaced page leaves texture_pages/texture_cluts at the DUMMY
// (960,0)/(960,16), which is inside a live page, so the car shows another page's pixels.
#define CAR_MODEL_SETS_MAX 16

static int sModelSetCount[MAX_CAR_RESIDENT_MODELS];
static unsigned char sModelSet[MAX_CAR_RESIDENT_MODELS][CAR_MODEL_SETS_MAX];

void CarModelSetsClear(int slot)
{
	if (slot < 0 || slot >= MAX_CAR_RESIDENT_MODELS)
		return;

	sModelSetCount[slot] = 0;
}

void CarModelSetsAdd(int slot, int set)
{
	int i;

	if (slot < 0 || slot >= MAX_CAR_RESIDENT_MODELS || set <= 0 || set > 127)
		return;

	for (i = 0; i < sModelSetCount[slot]; i++)
	{
		if (sModelSet[slot][i] == set)
			return;		// already have it
	}

	if (sModelSetCount[slot] >= CAR_MODEL_SETS_MAX)
		return;

	sModelSet[slot][sModelSetCount[slot]++] = (unsigned char)set;
}

// JERICHO-DIAG: read back the sets a built model named. The store is file-static, so a
// diagnostic that wants to compare "what the model names" against "what the city's page
// table claims" needs these two accessors rather than poking the arrays.
int CarModelSetsCount(int slot)
{
	if (slot < 0 || slot >= MAX_CAR_RESIDENT_MODELS)
		return 0;

	return sModelSetCount[slot];
}

int CarModelSetsGet(int slot, int i)
{
	if (slot < 0 || slot >= MAX_CAR_RESIDENT_MODELS)
		return -1;

	if (i < 0 || i >= sModelSetCount[slot])
		return -1;

	return sModelSet[slot][i];
}

int CarModelSetCount(int slot)
{
	if (slot < 0 || slot >= MAX_CAR_RESIDENT_MODELS)
		return 0;

	return sModelSetCount[slot];
}

int CarModelSet(int slot, int k)
{
	if (slot < 0 || slot >= MAX_CAR_RESIDENT_MODELS || k < 0 || k >= sModelSetCount[slot])
		return 0;

	return sModelSet[slot][k];
}

// JERICHO: is this texture set named by ANY built model (host or imported)? A loaded
// car page no model names is wasted VRAM - the first thing the pool should take.
int CarModelSetUsed(int set)
{
	int s, k;

	for (s = 0; s < MAX_CAR_RESIDENT_MODELS; s++)
	{
		for (k = 0; k < sModelSetCount[s]; k++)
		{
			if (sModelSet[s][k] == set)
				return 1;
		}
	}

	return 0;
}

static void CarPinRecord(int set, int index, int offset, int size, int preferred, int city, int owners)
{
	/* Idempotent: a set of a city is pinned ONCE. The level load records every imported
	 * car's sets, and a hot load re-runs that same walk (a car added after the level was
	 * built has a slot and its own sets, but no pin record) -- so without this the second
	 * pass would pin each existing set twice, and CarImportPin would place two copies.
	 *
	 * JERICHO: but the OWNERS are merged. A second car that names the same page is a second
	 * reason to keep it; recording only the first meant releasing the first car freed a page
	 * the second was still drawing with. */
	{
		int p;

		for (p = 0; p < sPinCount; p++)
		{
			if (sPinSet[p] == set && sPinCity[p] == city)
			{
				sPinOwners[p] |= owners;
				return;		/* already recorded: the pool copy is the one in use */
			}
		}
	}

	if (sPinCount >= CAR_PIN_MAX)
	{
		int p;

		// JERICHO: a set already dropped is the same drop again (a hot load re-walks every
		// slot): add the owner, do not count it twice.
		for (p = 0; p < sPinDroppedKept; p++)
		{
			if (sPinDroppedSet[p] == set && sPinDroppedCity[p] == city)
			{
				sPinDroppedOwners[p] |= owners;
				return;
			}
		}

		// JERICHO: this used to return silently, which is what turned "the import ran out
		// of pins" into "this car wears the host's page": CarImportDstSetCore had already
		// allocated `index` and the model's polys baked it, so an index nothing fills keeps
		// the initialisation dummy GetTPage(0,0,960,0) - VRAM (960,0), which is a LIVE
		// slot. Say so, and count it, so the gap between what is asked for and what the
		// table holds is a number rather than a guess.
		sPinDropped++;

		if (sPinDroppedKept < CAR_DROP_MAX)
		{
			sPinDroppedSet[sPinDroppedKept] = set;
			sPinDroppedCity[sPinDroppedKept] = city;
			sPinDroppedOwners[sPinDroppedKept] = owners;
			sPinDroppedKept++;
		}

		if (sPinDropped <= 4)
		{
			int drow = CarPalIndexInCityFor(set, city);

			printInfo("cross-city: NO PIN LEFT for %s set %d (index %d) - the table holds %d; its polys will read the dummy page (960,0), which is a live host slot, but its PALETTE ROW (%d) still gets uploaded\n",
				LevelNames[city], set, index, CAR_PIN_MAX, drow);
		}

		return;
	}

	sPinSet[sPinCount] = set;
	sPinIndex[sPinCount] = index;
	sPinOwners[sPinCount] = owners;		// which CARS this page belongs to (the manifest's key)
	sPinTexSlot[sPinCount] = -1;		// not placed yet
	sPinPool[sPinCount] = -1;
	sPinOffset[sPinCount] = offset;
	sPinSize[sPinCount] = size;
	sPinCity[sPinCount] = city;
	sPinPreferred[sPinCount] = preferred;
	sPinClutY[sPinCount] = -1;		// no CLUT band until it is placed
	sPinClutRows[sPinCount] = 0;
	/* JERICHO: EVERY import pin lives in the lower half pool now, cars as well as peds
	 * (sPinForcePool used to make this the ped-only rule). A car pin that found the pool
	 * full used to fall back to space the original game owns: the rectangle of the car it
	 * replaced, a free resident slot, or a host car page "named by no model". That last
	 * test only knows car MODELS - the sun flare, the map dot, car undersides and the
	 * pedestrians are drawn from those pages BY TEXTURE NAME, so an "unused" page was in
	 * use, and an imported page uploaded over it is what drew wheel art on the sun glare.
	 * Imports and the original game no longer share texture pages: a full pool evicts an
	 * idle import page (CarPinEvictIdlePool) and otherwise leaves the pin unplaced, which
	 * the readiness check reports - a car that cannot be drawn instead of a world that is
	 * drawn wrong. */
	sPinPoolOnly[sPinCount] = 1;
	sPinEvicted[sPinCount] = 0;
	(void)sPinForcePool;
	sPinCount++;
}

/* JERICHO: how many live cars are drawn from resident `slot` this frame. */
static int CarPinSlotCars(int slot)
{
	int i, n = 0;

	for (i = 0; i < MAX_CARS; i++)
	{
		if (car_data[i].controlType != CONTROL_TYPE_NONE && car_data[i].ap.model == slot)
			n++;
	}

	return n;
}

/* JERICHO: does any resident slot in `owners` have a car on it? */
static int CarPinOwnersLive(int owners)
{
	int s;

	for (s = 0; s < MAX_CAR_RESIDENT_MODELS; s++)
	{
		if (CarPinOwnersHas(owners, s) && CarPinSlotCars(s) > 0)
			return 1;
	}

	return 0;
}

static int CarPinOwnersOverlap(int a, int b)
{
	int s;

	for (s = 0; s < MAX_CAR_RESIDENT_MODELS; s++)
	{
		if (CarPinOwnersHas(a, s) && CarPinOwnersHas(b, s))
			return 1;
	}

	return 0;
}

static int sPinPoolEvictions;			/* JERICHO: idle import pages pushed out of the pool */
static int CarPinEvictable(int p);

/* JERICHO: the lower half pool is full and pin `want` needs a page. Take one from an
 * import pin whose cars are all gone (no live car on any owner slot), so the pool cycles
 * between imports instead of anything spilling into the original game's pages.
 *
 * Skipped: a pin of the same car (placing it would just push its sibling out next frame),
 * and a pin whose handle another pin shares (the handle's page would go with it). The
 * evicted pin keeps its CLUT band and its handle; it reads the checker page until a car
 * is on it again, when the pin walk places it once more - evicting some other idle page
 * if it must. Returns the pool page now free for `want`, or -1. */
/* JERICHO: may pin `p`'s pool page be handed to another import right now? It has a page,
 * no car is on any of its owner slots, and no other pin shares its handle. (The "not the
 * same car as the asker" rule is the caller's: CarPinEvictIdlePool knows the asker.) */
static int CarPinEvictable(int p)
{
	int q;

	if (p < 0 || p >= sPinCount || sPinPool[p] < 0)
		return 0;

	if (CarPinOwnersLive(sPinOwners[p]))
		return 0;

	for (q = 0; q < sPinCount; q++)
	{
		if (q != p && sPinIndex[q] == sPinIndex[p])
			return 0;
	}

	return 1;
}

/* JERICHO: STEP 6 - can an import from `city` that names `sets` get a pool page for each of
 * them, before anything is built for it?
 *
 *   need  = its sets with no pin of that city yet (a set another car of the city already
 *           pinned is shared, not paid for again)
 *   avail = free pool pages
 *         + pages of import pins with no car on them (evictable)
 *         - pins already recorded but not yet placed (cars loaded this frame and not drawn
 *           yet; they are owed a page first)
 *
 * Returns 1 when need <= avail. *needOut / *availOut get the numbers for the message.
 * The answer is a forecast, not a reservation: a car that passes can still find the pool
 * busier at its first draw, which leaves its pages unplaced (and the car undrawn) rather
 * than spilling - this is what turns most of those into a refusal with a reason. */
int JerImportPoolHeadroom(int city, const int* sets, int n, int* needOut, int* availOut)
{
	int i, p, need = 0, avail, owed = 0, evictable = 0;

	for (i = 0; i < n; i++)
	{
		for (p = 0; p < sPinCount; p++)
		{
			if (sPinCity[p] == city && sPinSet[p] == sets[i])
				break;
		}

		if (p == sPinCount)
			need++;
	}

	for (p = 0; p < sPinCount; p++)
	{
		if (sPinPool[p] < 0 && sPinTexSlot[p] < 0 && !sPinEvicted[p])
			owed++;
		else if (CarPinEvictable(p))
			evictable++;
	}

	avail = (JER_POOL_PAGES - sJerLowerPoolPagesUsed) + evictable - owed;

	if (avail < 0)
		avail = 0;

	if (needOut != NULL)
		*needOut = need;

	if (availOut != NULL)
		*availOut = avail;

	return need <= avail;
}

static int CarPinEvictIdlePool(int want)
{
	int p, j, page;

	for (p = 0; p < sPinCount; p++)
	{
		int idx;

		if (p == want || !CarPinEvictable(p))
			continue;

		if (CarPinOwnersOverlap(sPinOwners[p], sPinOwners[want]))
			continue;

		idx = sPinIndex[p];

		page = sPinPool[p];
		sPinPool[p] = -1;
		sPinEvicted[p] = 1;

		texture_pages[idx] = (sJerCheckerTpage != 0) ? sJerCheckerTpage : GetTPage(0, 0, 960, 0);

		for (j = 0; j < 32; j++)
			texture_cluts[idx][j] = (sJerCheckerClut != 0) ? sJerCheckerClut : GetClut(960, 16);

		sPinPoolEvictions++;

		if (sPinPoolEvictions <= 8 || (sPinPoolEvictions % 50) == 0)
			printInfo("cross-city: pool full - %s set %d (index %d) has no car on it; its page goes to %s set %d (%d eviction(s) so far)\n",
				LevelNames[sPinCity[p]], sPinSet[p], idx, LevelNames[sPinCity[want]], sPinSet[want], sPinPoolEvictions);

		return page;
	}

	return -1;
}

// Called from the game loop. Cheap when nothing is wrong - a handful of compares -
// and only re-reads the file when a page really has been taken.
// Which slot an imported page should live in: a genuinely free one if there is one,
// otherwise a streamed WORLD page to evict.
//
// Evicting the world is safe because the world is demand-paged - it re-streams
// whatever it needs whenever it needs it - but the eviction has to CLEAR
// tpageloaded[held], because that is the engine's own "this is not loaded" marker and
// what makes it reload on next use. Without that the world would keep rendering the
// rectangle we just took.
//
// Never taken: slots below nperms (the level's permanent pages) and anything a host
// car or the host's special car needs. Breaking those is the thing this work exists
// to fix.
static int CarPageFindSlot(int allowWorld)
{
	int i, k;
	static int sVictim;

	// JERICHO: a slot free outright - but only one inside the LEVEL's own range. The free
	// slots in [slotsused,19) are the WORLD's stream pool: LoadInAreaTSets treats any
	// slot not already holding a set it needs as available, so taking one there makes the
	// world stream into a rectangle we hold. A free slot below nperms is a permanent page
	// and must never be taken either. That leaves [nperms, slotsused).
	for (i = 0; i < 19; i++)
	{
		int idx = (sVictim + i) % 19;

		if (idx >= nperms && idx < slotsused && tpageslots[idx] == 0xFF)
		{
			sVictim = idx;
			return idx;		// free outright, and not a rectangle the world will want
		}
	}

	// JERICHO: FIRST choice - a HOST car page that no built model names. The level
	// loads its whole carTpages/specTpages list up front, but a model only draws the
	// sets IT names, so a car page nothing names is pure waste (measured: Rio wastes
	// 2 of its 8). Taking one costs the world and the traffic nothing at all.
	//
	// This pass deliberately ignores nperms: the wasted pages sit in the level's own
	// range (Rio's were slots 5 and 9), which is exactly where the world-eviction pass
	// below refuses to look.
	for (i = 0; i < 19; i++)
	{
		int idx = (sVictim + i) % 19;
		int held = tpageslots[idx];
		int iscar = 0;

		if (held == 0xFF)
			continue;

		for (k = 0; k < 8; k++)
			if (carTpages[GameLevel][k] == held) { iscar = 1; break; }
		if (!iscar)
		{
			for (k = 0; k < 12; k++)
				if (specTpages[GameLevel][k] == held) { iscar = 1; break; }
		}

		if (!iscar || CarModelSetUsed(held))
			continue;

		tpageloaded[held] = 0;

		sVictim = idx;
		sPinUnusedTakes++;

		if (sPinUnusedTakes <= 6)
			printInfo("cross-city: paging - taking UNUSED host car page set %d from slot %d for an imported page\n", held, idx);

		return idx;
	}

	// JERICHO: the LAST resort - evict a world texture for an imported page. The import
	// never asks for this (see the call site): it is here so the placement rules live in
	// one place, and it is unreachable while CAR_PIN_MAX <= JER_POOL_PAGES.
	if (!allowWorld)
		return -1;

	for (i = 0; i < 19; i++)
	{
		int idx = (sVictim + i) % 19;
		int held = tpageslots[idx];

		if (idx < nperms || held == 0xFF)
			continue;

		// JERICHO: never evict a page WE imported. Our own sets would otherwise fight
		// each other for one rectangle - the model-9 run logged 'evicting world set 66'
		// where 66 was a page we had just placed - and a page swapped out from under the
		// car that needs it is exactly what "the UVs are bleeding" looks like.
		for (k = 0; k < sPinCount; k++)
		{
			if (sPinIndex[k] == held)
				break;
		}

		if (k != sPinCount)
			continue;

		for (k = 0; k < 8; k++)
		{
			if (carTpages[GameLevel][k] == held)
				break;
		}

		if (k != 8)
			continue;		// a host car needs it

		for (k = 0; k < 12; k++)
		{
			if (specTpages[GameLevel][k] == held)
				break;
		}

		if (k != 12)
			continue;		// the host's special car needs it

		tpageloaded[held] = 0;	// tell the engine to re-stream this one when it next wants it

		sVictim = idx;
		sPinEvictions++;

		if (sPinEvictions <= 6)
			printInfo("cross-city: paging - evicting world set %d from slot %d for an imported page\n", held, idx);

		return idx;
	}

	return -1;
}

// JERICHO: may an imported page take this rectangle as its PREFERRED one? Only if it
// currently holds one of the HOST SPECIAL car's own two pages (`carTpages[GameLevel][6]`
// and `[7]`, set at load) - the rectangle of the car an import replaces, which nothing
// else needs.
//
// This check is the fix for a real leak: the preferred slot used to be taken blindly,
// and it was `SPECIAL_CAR_SLOT + k` - the RESIDENT-MODEL constant (7), not the runtime
// texture slot the special pages actually live in (11-13 depending on the level). So the
// car's page was pinned onto two of the level's PERMANENT page rectangles and a building
// drew the car's texture. Anything that is not the replaced car's own page now goes
// through CarPageFindSlot, which knows the placement rules.
static int CarPinPreferredAllowed(int slot)
{
	int held;

	if (slot < 0 || slot >= 19)
		return 0;

	held = tpageslots[slot];

	if (held == 0xFF)
		return 0;

	return (held == carTpages[GameLevel][6] || held == carTpages[GameLevel][7]);
}

static void VramAccountReport(void);
static int LevelClutRowsNeeded(void);		// JERICHO: the level's own max CLUT rows

/* JERICHO: fill in the manifest for `slot` from the live tables. Called after the pin
 * walk, which is when that slot's pins and their pool pages are known. */
void CarSlotResNote(int slot, int city)
{
	CAR_SLOT_RES* r;
	int p;

	if (slot < 0 || slot >= MAX_CAR_RESIDENT_MODELS)
		return;

	r = &sCarSlotRes[slot];

	r->used = 1;
	r->city = city;
	r->pins = 0;
	r->poolPages = 0;

	for (p = 0; p < sPinCount; p++)
	{
		if (!CarPinOwnersHas(sPinOwners[p], slot))
			continue;

		r->pins++;

		if (sPinPool[p] >= 0)
			r->poolPages++;
	}

	r->clutRowBase = (city >= 0) ? CarImportPaletteBlockBase(city) : -1;
	r->clutRows = (r->clutRowBase >= 0) ? CarImportCityRowCount(city) : 0;

	printInfo("cross-city: slot %d holds %s: %d pin(s) (%d in the pool), civ_clut %s, geometry %d bytes\n",
		slot, (city >= 0) ? LevelNames[city] : "the level's own car",
		r->pins, r->poolPages,
		(r->clutRowBase >= 0) ? "blocked" : "none", r->geometryBytes);
}

/* JERICHO: the geometry side of the manifest, from the build that made it. */
void CarSlotResNoteGeometry(int slot, int bytes)
{
	if (slot < 0 || slot >= MAX_CAR_RESIDENT_MODELS)
		return;

	sCarSlotRes[slot].used = 1;
	sCarSlotRes[slot].geometryBytes = bytes;
}

/* JERICHO: the whole manifest, for the log at level end and for anything that needs to
 * know what is still held. Returns how many slots hold cross-city resources. */
int CarSlotResReport(void)
{
	int slot, n = 0, p, shared = 0, unplaced = 0;

	for (slot = 0; slot < MAX_CAR_RESIDENT_MODELS; slot++)
	{
		CAR_SLOT_RES* r = &sCarSlotRes[slot];

		// JERICHO: the pin counts are recomputed from the live table, not read from the
		// note taken at load: a release (of this slot or of a slot that shared its pages)
		// changes them, and a report that repeats the load-time number hides exactly the
		// leak it exists to show.
		r->pins = 0;
		r->poolPages = 0;

		for (p = 0; p < sPinCount; p++)
		{
			if (!CarPinOwnersHas(sPinOwners[p], slot))
				continue;

			r->pins++;

			if (sPinPool[p] >= 0)
				r->poolPages++;
		}

		if (!r->used || (r->pins == 0 && r->geometryBytes == 0))
			continue;

		n++;
		printInfo("cross-city: held - slot %d (%s): %d pin(s), %d pool page(s), civ_clut %s, geometry %d bytes\n",
			slot, (r->city >= 0) ? LevelNames[r->city] : "the level's own car",
			r->pins, r->poolPages,
			(r->clutRowBase >= 0) ? "blocked" : "none", r->geometryBytes);
	}

	for (p = 0; p < sPinCount; p++)
	{
		if (CarPinOwnersCount(sPinOwners[p]) > 1)
			shared++;

		if (sPinPool[p] < 0 && sPinTexSlot[p] < 0)
			unplaced++;
	}

	// JERICHO: the pool as a whole, so a leak shows up as a number that only goes one way
	// across switches (pages used, CLUT watermark) rather than as a feeling.
	printInfo("cross-city: pool - %d pin(s) (%d shared, %d unplaced), pages %d used / %d free, CLUT watermark %d rows used / %d free, %d row(s) on the free list (%d lost), %d band(s) reused, %d row(s) and %d page(s) reclaimed\n",
		sPinCount, shared, unplaced,
		JerLowerPoolPagesUsed(), JerLowerPoolPagesFree(),
		JerLowerPoolClutRowsUsed(), JerLowerPoolClutRowsFree(),
		CarClutFreeRows(&sPinClutFree), sPinClutFree.lost,
		sPinClutReused, sPinClutReclaimed, sPinPagesReclaimed);

	return n;
}

/* JERICHO cross-city hot load: record (and therefore pin) the texture pages an imported
 * car needs, for a slot built AFTER the level loaded.
 *
 * LoadImportedTPages is the level-load walk that does this for every slot. A slot that
 * appeared later has a city and its own sets (buildNewCarFromModel filled them) but no
 * pin record, so CarImportPin has nothing to place for it and its polys read whatever
 * their baked index happens to hold -- measured as "the model retained the local city's
 * materials". Re-running that walk is exactly the right unit of work: it derives each
 * slot's sets from the model, and CarPinRecord is now idempotent, so the cars already
 * pinned are left alone. The rows follow by themselves -- CarImportPin uploads a page's
 * CLUT rows when it places the page. */
void JerHotLoadCarTpages(void)
{
	LoadImportedTPages();
}

// JERICHO: give one import-bank civ_clut row BACK to the pool.
//
// A row is recycled by CarAllocSetRow (the lowest free row is handed out again), but the
// upload state is keyed by ROW and used to outlive its owner: a slot released while its
// rows were marked done left `sPalRowsDone[row]` set, so the next (city,set) that took the
// row never re-uploaded and drew the previous car's colours. That is the "wrong colours
// after a car switch" failure. Clearing the flag here makes CarImportPin's
// "needed and not yet done" test see the row again, and zeroing the row means a draw in
// between falls back to slot 0 (the page's own CLUT) instead of a stale foreign palette.
void CarImportPaletteRowForget(int row)
{
	if (row < CIV_CLUT_IMPORT_ROW || row >= CIV_CLUT_ROWS)
		return;

	if (sPalRowsDone[row])
	{
		sPalRowsDone[row] = 0;
		sPalRowsForgotten++;
	}

	memset(&civ_clut[row][0][0], 0, sizeof(civ_clut[0]));
}

static void WorldVramNoteIfDirty(void);
static int WorldQueueStreamed(void);
static void WorldRestoreSlotsAfterRelease(const int* slots, int n);

void CarImportPin(void)
{
	int i;
	// JERICHO: the import's car palettes are uploaded HERE, not during the level load.
	//
	// The palette lump is a whole foreign city's (228 CLUTs, 57 column rows) and the rows
	// to keep are the ones the BUILT model draws from - which do not exist until its poly
	// stream has been walked. Deferring the upload to this point is what lets it be
	// filtered: measured, the model uses 2 of the import bank's 8 rows, so ~43 of the 57
	// rows are given back, which is more than the 19 the CLUT column is short of the level
	// font (cars.h, VRAM.md §6).
	//
	// Once per LEVEL, not once per process: this used to be a function-static that
	// CarImportResetState never cleared, so a second level in the same session never
	// uploaded a guest city's palettes at all - and its deferred lumps were the previous
	// level's. See sPalDone at file scope.
	{
		unsigned char rowNeeded[CIV_CLUT_ROWS];
		unsigned char fresh[CIV_CLUT_ROWS];
		int r, nfresh = 0;

		memset(rowNeeded, 0, sizeof(rowNeeded));

		for (i = 0; i < sPinCount; i++)
		{
			// JERICHO: the pin knows which city this page came from (sPinCity), so ask
			// that city's table directly. GetCarPalIndex would instead search every
			// held city and take the first that has the page number - which with
			// three cities is the first city, leaving the others' blocks empty.
			int row = CarPalIndexInCityFor(sPinSet[i], sPinCity[i]);

			if (row >= CIV_CLUT_IMPORT_ROW && row < CIV_CLUT_ROWS)
				rowNeeded[row] = 1;
		}

		// JERICHO: AND the sets CarPinRecord had to DROP for want of table room. Their
		// page is lost - the polys will read the dummy page - but the model's polys still
		// baked an index whose CLUT comes from civ_clut, so the ROW is still read. Leaving
		// it unmarked is what made a drop show up as a car wearing a colour nothing wrote.
		for (i = 0; i < sPinDroppedKept; i++)
		{
			int drow = CarPalIndexInCityFor(sPinDroppedSet[i], sPinDroppedCity[i]);

			if (drow >= CIV_CLUT_IMPORT_ROW && drow < CIV_CLUT_ROWS)
				rowNeeded[drow] = 1;
		}

		// JERICHO: AND every row of every held city's block, not only the rows the models
		// built so far happen to name. The import is as-needed, and a city's block is 8 of
		// the column's 32 rows, so uploading all of it is affordable - and it is what makes
		// a spawned car's COLOUR VARIANT reachable, because a variant is a COLUMN within a
		// row: civ_ai picks ap.palette 0..5 on spawn, and the car built first is not
		// necessarily the one that ends up wearing that row. With only the named rows kept,
		// exactly the columns some earlier model happened to name exist, and the row filter
		// was solving a space problem the lower half pool no longer has.
		//
		// This is NOT what fixes a colourless imported special: that car reads rows whose
		// data is absent from its lump entirely (see PALETTES.md). It fixes variants.
		// JERICHO: every city, not the first four.
		//
		// This read `i < 4` - CHICAGO/HAVANA/VEGAS/RIO. Correct when those were all the
		// cities there were, and silently wrong the moment the registry grew: a Driver 1
		// city is 4 or above, so its rows were never marked here, never uploaded, and its
		// cars had no colours - while every log line about it looked reasonable.
		// CarImportPaletteBlockBase returns -1 for a city with no block, which the guard
		// below already handles, so widening the bound costs nothing.
		for (i = 0; i < CITY_COUNT; i++)
		{
			// JERICHO: mark every ROW this city has allocated (the per-(city, set)
			// dictionary, PALETTES.md §7), not a fixed 8-row block. A city with no
			// allocated row contributes nothing.
			int n = CarImportCityRowCount(i), r2;

			for (r2 = 0; r2 < n; r2++)
			{
				int row = CarImportCityRowAt(i, r2);

				if (row >= CIV_CLUT_IMPORT_ROW && row < CIV_CLUT_ROWS)
					rowNeeded[row] = 1;
			}
		}

		// JERICHO: what is needed that has NOT already been uploaded.
		//
		// This used to be gated by a one-shot latch (`if (!sPalDone && sPinCount > 0)`), so
		// a pin recorded AFTER the first call never got its rows at all: the latch was
		// already set and the new row was simply never asked for. Driving on "needed and not
		// yet done" instead means a late pin costs a re-upload of the rows it adds - and
		// nothing when it adds none, which is the common case and why this stays cheap.
		for (r = 0; r < CIV_CLUT_ROWS; r++)
		{
			fresh[r] = (rowNeeded[r] && !sPalRowsDone[r]) ? 1 : 0;
			nfresh += fresh[r];
		}

		if (nfresh > 0)
		{
			// JERICHO: how many rows this level asked for. A zero here was the signature of
			// the 2-row-band bug (rows fell outside the band and the upload wrote nothing),
			// so it belongs in the census rather than being inferred from a column total
			// that has lied before.
			sPalDone = 1;

			for (r = 0; r < CIV_CLUT_ROWS; r++)
				if (rowNeeded[r])
					sPalUploaded += 1;

			// Remember what is now in VRAM BEFORE the upload, so a row that is asked for
			// again later is not re-uploaded (and does not consume a second lower half pool row).
			memcpy(sPalRowsDone, rowNeeded, sizeof(sPalRowsDone));

			ProcessImportedPaletteRows(sPalRowsDone);

			// JERICHO: re-run the census NOW. LoadPermanentTPages reports the CLUT column
			// during the level load, which is before this upload - so it would keep saying
			// "no overflow" about a column that this upload then ran past. The number to
			// read is the one after everything the import puts in the column is in it.
			VramAccountReport();

			printInfo("cross-city: palette rows needed %d, newly uploaded %d (the rest were already in VRAM)\n",
				sPalUploaded, nfresh);
			CarImportPaletteUsageReport();
		}
	}

	// JERICHO-DIAG: once, what the 19 VRAM slots actually hold. #3 may only take a
	// rectangle without hurting the world if it holds a CAR page no live model is
	// using - everything else is a streamed world page. This is the map for that.
	{
		static int sDumped;

		if (!sDumped && sPinCount > 0)
		{
			int s, k, carpages = 0, unused = 0;

			sDumped = 1;

			for (s = 0; s < 19; s++)
			{
				int held = tpageslots[s];
				int iscar = 0;

				if (held == 0xFF)
				{
					printInfo("cross-city: slot %2d at (%3d,%3d): FREE\n", s, tpagepos[s].x, tpagepos[s].y);
					continue;
				}

				for (k = 0; k < 6; k++)
					if (carTpages[GameLevel][k] == held) { iscar = 1; break; }
				for (k = 0; k < 12; k++)
					if (specTpages[GameLevel][k] == held) { iscar = 1; break; }

				printInfo("cross-city: slot %2d at (%3d,%3d): set %3d %s (loaded=%d%s)\n",
					s, tpagepos[s].x, tpagepos[s].y, held,
					iscar ? "HOST CAR PAGE" : "world       ", tpageloaded[held] != 0,
					(iscar && !CarModelSetUsed(held)) ? " UNUSED" : "");

				if (iscar)
				{
					carpages++;
					if (!CarModelSetUsed(held))
						unused++;
				}
			}

			printInfo("cross-city: %d of 19 slots hold host car pages, %d of them named by no model\n", carpages, unused);
		}
	}

	for (i = 0; i < sPinCount; i++)
	{
		char* buf;
		RECT16 tpage, clut;
		int slot;
		int pool = -1;

		// JERICHO: a lower half pool pin cannot be taken back. Rows 512..1023 are not
		// tpagepos[], so the world streamer cannot target them and no host page can
		// land on one - there is nothing to refresh and nothing to re-upload.
		if (sPinPool[i] >= 0)
			continue;

		/* JERICHO: an evicted page comes back when a car needs it, not before. */
		if (sPinEvicted[i] && !CarPinOwnersLive(sPinOwners[i]))
			continue;

		if (sPinTexSlot[i] >= 0 && tpageslots[sPinTexSlot[i]] == sPinIndex[i] && tpageloaded[sPinIndex[i]] != 0)
		{
			// Still ours: refresh the claim so a car that keeps being drawn keeps its
			// rectangle, while one that stops being drawn is released (CarPageRectOwned).
			sCarPageClaimFrame[sPinTexSlot[i]] = FrameCnt;
			continue;
		}

		// JERICHO: THE LOWER HALF POOL FIRST. Rows 512..1023 are space nothing else in the engine
		// computes - not the world streamer (tpagepos[] holds Y in {0,256}), not the
		// CLUT cursors (bounded by CD2_CLUT_SAFE_LAST) - so a page placed here takes
		// nothing from the world and nothing from a host car. That IS the fix: INV1
		// ("pinned to a WORLD-pool rectangle") and "buildings show the car's texture"
		// are both what happens when an import has to TAKE a rectangle. The slot passes
		// below stay as the fallback for when the lower half pool is full (30 pages, and an import
		// needs a handful per set).
		//
		// This choice belongs here rather than in CarPageFindSlot: that returns a
		// tpagepos[] INDEX and the rectangle is derived from it, so a lower half pool page has no
		// index to return.
		pool = JerLowerPoolPageAlloc();

		if (pool < 0)
			pool = CarPinEvictIdlePool(i);

		if (pool < 0 && sPinPoolOnly[i])
		{
			/* JERICHO: no import pin takes a world or host rectangle (see the pin record).
			 * Pool full and nothing idle to evict: leave it unplaced; the readiness check
			 * refuses the car or character rather than drawing it on the game's pages. */
			sJerPinPoolFull++;

			if (sJerPinPoolFull <= 4 || (sJerPinPoolFull % 200) == 0)
				printInfo("cross-city: pin - lower half pool FULL (%d of %d pages) and every page has a car on it; %s set %d stays unplaced (%d time(s))\n",
					sJerLowerPoolPagesUsed, JER_POOL_PAGES, LevelNames[sPinCity[i]], sPinSet[i], sJerPinPoolFull);
			continue;
		}

		if (pool >= 0)
		{
			JerLowerPoolPageRect(pool, &tpage);
			slot = -1;
		}
		else
		{
			// JERICHO: the pool is FULL, so this page has to come out of space the WORLD also
			// knows about. That is exactly the long-body worry: a model that names more pages
			// than the pool has free can put a car page on a rectangle the world streams into,
			// and the world then draws the car's texture. Counted here, and the slot passes
			// below try the import's OWN rectangles (its previous one, else the replaced car's)
			// first, so a genuine world slot stays the last resort rather than the first guess.
			sJerPinPoolFull++;

			if (sJerPinPoolFull <= 4)
			{
				printInfo("cross-city: pin - lower half pool FULL (%d of %d pages in use); set %d must come from world-side space\n",
					sJerLowerPoolPagesUsed, JER_POOL_PAGES, sPinSet[i]);
			}

			// Where to put it: the slot it had before (taking that rectangle back), else the
			// rectangle the REPLACED car's page used, else a free one, else a world stream to
			// evict.
			//
			// That middle option is the important one. Picking merely the first free slot -
			// which is by definition a slot the world streams into - put imported textures on
			// rectangles buildings were using, so buildings showed the car's texture. An
			// import REPLACES a car, so it should take that car's own rectangles and leave the
			// world alone.
			slot = sPinTexSlot[i];

			if (!CarPinPreferredAllowed(slot))
				slot = sPinPreferred[i];

			if (!CarPinPreferredAllowed(slot))
			{
				// JERICHO: NOT the world. CarPageFindSlot's last resort evicts a WORLD texture for
				// the import's page, and that is what makes a building draw a car's colours. It is
				// unreachable while CAR_PIN_MAX <= JER_POOL_PAGES - every pin fits in the pool, and
				// the pool is tried first - and passing 0 keeps it that way even if those numbers
				// move: an import gets the pool page, a wasted host car page, or a free slot, and
				// never a world rectangle. Refusing costs a wrong-looking car; taking one costs the
				// world.
				slot = CarPageFindSlot(0);

				if (slot < 0)
				{
					sJerPinNoPage++;

					if (sJerPinNoPage <= 6)
					{
						printInfo("cross-city: pin - set %d has no rectangle it may take (pool full, no wasted car page free): leaving it for a later frame rather than evicting a world page\n",
							sPinSet[i]);
					}
				}
			}

			if (slot < 0)
				continue;		// nothing evictable this frame; try again next frame
		}

		buf = (char*)malloc(sPinSize[i]);

		if (buf == NULL)
		{
			if (pool >= 0)
				JerLowerPoolPageFree(pool);

			continue;
		}

		/* The page's bytes come from ITS OWN city's level file -- a level can hold
		 * more than one city's car data, so neither the file nor the page base may
		 * come from the level-wide singleton. */
		if (!ReadCarImportFileForCity(sPinCity[i], GetCarImportPageBaseForCity(sPinCity[i]) + sPinOffset[i], buf, sPinSize[i]))
		{
			free(buf);

			if (pool >= 0)
				JerLowerPoolPageFree(pool);

			continue;
		}

		if (pool < 0)
		{
			tpage.x = tpagepos[slot].x;
			tpage.y = tpagepos[slot].y;
			tpage.w = 64;
			tpage.h = 256;
		}

		// CLUT rows: a BAND of whole rows in the lower half pool's CLUT column (x960..1023,
		// rows 512..1023), one band per pin, starting at x=960 of a fresh row.
		//
		// History, because every one of these was a measured fault: slot_clutpos[slot] was
		// never assigned for the replaced special car's slots ('crazy colors'); a walker from
		// clutpos collided with the streamed slots' own band (palette MISMATCH); and the base
		// half's strip ran out on a 3-city mix. The lower half pool column has none of those
		// problems, and it is shared with the guest palette tables - so a band comes from ONE
		// watermark (JerLowerPoolClutCursor/Advance) that both take from in order.
		//
		// JERICHO (release): a band is now the PIN'S, not a stretch of a walking cursor.
		//  - A page placed again (a world-slot pin the streamer took back) reuses its own band:
		//    the old cursor walked on and took new rows on every re-upload.
		//  - A band a released pin gave back is reused before the watermark moves
		//    (sPinClutFree), so switching cars does not walk the column to its end.
		//  - The watermark is advanced by WHOLE rows. The old cursor carried a mid-row x into
		//    the next band and advanced by the row delta only, so the row a walk stopped in was
		//    not counted - and the next palette upload (which starts at a fresh row) could land
		//    on it.
		{
			int npal = *(int*)buf;
			int rows = CarClutRowsFor(npal);
			int bandY = -1, fromPool = 0, used;

			// D1: the compressed image must also end inside the entry (a dry run of the
			// bounded decomp) - refused here, before any band or slot is taken for it.
			if (!CarPageEntryFits(sPinSize[i], npal) ||
				decomp_asm_n((char*)_other_buffer, buf + 4 + npal * 32, sPinSize[i] - 4 - npal * 32) == NULL)
			{
				printInfo("cross-city: %s set %d left unplaced - its entry says %d CLUT rows in %d bytes (corrupt?)\n",
					LevelNames[sPinCity[i]], sPinSet[i], npal, sPinSize[i]);

				free(buf);

				if (pool >= 0)
					JerLowerPoolPageFree(pool);

				continue;
			}

			if (!sPinClutStarted)
			{
				RECT16 poolClut;

				JerLowerPoolClutCursor(&poolClut);
				sPinClutStarted = 1;
				sPinBandSafe = 0;	// the lower half pool column, not the base half's strip: nothing to overflow into

				printInfo("cross-city: imported CLUT rows start at y=%d (level layout ends at %d, %d slots spare, safe area ends at %d)\n",
					poolClut.y, clutpos.y, 19 - slotsused, CD2_CLUT_SAFE_LAST);
			}

			if (sPinClutY[i] >= 0 && sPinClutRows[i] >= rows)
			{
				bandY = sPinClutY[i];		// placed before: its own band
			}
			else
			{
				if (sPinClutY[i] >= 0)
				{
					// too small for what the entry now says (cannot happen for one set's
					// entry, but never write past a band): give it back and take another
					JerClutLedgerGive(&sPinClutFree, sPinClutY[i], sPinClutRows[i]);
					sPinClutY[i] = -1;
					sPinClutRows[i] = 0;
				}

				bandY = CarClutFreeTake(&sPinClutFree, rows);

				if (bandY >= 0)
				{
					JerClutLedgerTag(JER_CLUT_OWN_PIN, sPinIndex[i]);
					JerClutLedgerClaim(bandY, rows);
					sPinClutReused++;
				}
				else
				{
					RECT16 poolClut;

					JerLowerPoolClutCursor(&poolClut);

					// JERICHO: the boundary is the END OF VRAM. The column wraps at the
					// bottom (IncrementClutNum), so a band that would run off it is left
					// unplaced rather than carried back into a real texture page.
					if (poolClut.y + rows > JER_VRAM_TOTAL_ROWS)
					{
						printInfo("cross-city: %s set %d left unplaced - %d CLUT rows from y=%d would %s\n",
							LevelNames[sPinCity[i]], sPinSet[i], npal, poolClut.y,
							sPinBandSafe ? "reach the level font (the safe area ends there)" : "wrap into a texture page");

						free(buf);

						if (pool >= 0)
							JerLowerPoolPageFree(pool);

						continue;
					}

					bandY = poolClut.y;
					fromPool = 1;
				}

				sPinClutY[i] = bandY;
				sPinClutRows[i] = rows;
			}

			clut.x = 960;
			clut.y = (short)bandY;
			clut.w = 16;
			clut.h = 1;

			// Ours to write: bypass the ownership guard for this upload, then mark the
			// rectangle owned so the engine's own uploads to it are refused from here on.
			sCarPageUploading = 1;
			sPinReloads++;	// counts re-uploads, i.e. how often the engine took a page back
			LoadTPageAndClutsN(&tpage, &clut, sPinIndex[i], buf, sPinSize[i]);
			sCarPageUploading = 0;

			// Commit what the walk really used, in whole rows. It is `rows` by construction
			// (LoadTPageAndCluts walks exactly npal CLUTs from x=960); say so if it ever is not.
			used = CarClutRowsUsed(960, bandY, clut.x, clut.y);

			if (used > sPinClutRows[i])
			{
				printInfo("cross-city: %s set %d's CLUTs took %d row(s), its band has %d - the next band may overlap it\n",
					LevelNames[sPinCity[i]], sPinSet[i], used, sPinClutRows[i]);
			}

			if (fromPool)
			{
				JerClutLedgerTag(JER_CLUT_OWN_PIN, sPinIndex[i]);
				JerLowerPoolClutAdvance((used > rows) ? used : rows);
			}
		}

		if (pool >= 0)
		{
			// An lower half pool pin. Deliberately NOT recorded in tpageslots / tpageloaded /
			// slot_clutpos - those describe the world streamer's slot space, and a page in
			// rows 512..1023 is not one of its slots. CarPageRectOwned knows the lower half pool
			// separately, so the engine's own uploads are still refused.
			sPinPool[i] = pool;
			sPinEvicted[i] = 0;
		}
		else
		{
			sCarPageClaimFrame[slot] = FrameCnt;

			tpageslots[slot] = (u_char)sPinIndex[i];
			sJerTookSlotMask |= 1u << slot;
			tpageloaded[sPinIndex[i]] = (u_char)slot;

			sPinTexSlot[i] = slot;
			sWorldSlotTaken++;
		}

		// JERICHO: buildNewCarFromModel caches each set's palette-0 CLUT into its
		// civ_clut row - but that build runs at load time, before this upload, so for
		// an imported set it cached the (960,16) dummy. The page's CLUTs are only
		// really in VRAM now, so re-point the row's base entry at them. Without this
		// the car renders with whatever the dummy area happens to hold.
		{
			int row = CarPalIndexInCityFor(sPinSet[i], sPinCity[i]);
			int j;

			// JERICHO: never write a HOST row for an imported set. A row below the import
			// bank means the set IS a host page (0..7) - re-pointing then hands a host
			// palette the imported page's CLUTs, i.e. the import repaints a local car - and
			// that is still refused and said out loud.
			//
			// A set with NO row at all (-1, in neither of the source city's tables) is a
			// DIFFERENT case now: the build already resolved it to the source city's own
			// block base row (CarPalIndexForBuild, cars.c) rather than bake a wild index, so
			// the pin must re-point to THAT row - refusing left the baked row 8 reading a
			// civ_clut column nothing wrote (the "corrupted colours" on a set the city has
			// no table entry for). The two must agree, or the bake and the pin disagree.
			// A page only the wheels name (MIAMI's wheel art in another D1 city's
			// bake) has no car row; the wheels read its CLUTs through their own
			// reserved rows, so it must not land on the block base row - that is
			// the city's first CAR row, and its body would draw in wheel colours.
			if (row < 0 && CarImportIsWheelSet(sPinCity[i], sPinSet[i]))
			{
				free(buf);
				continue;
			}

			if (row < 0)
			{
				int base = CarImportPaletteBlockBase(sPinCity[i]);

				row = (base >= 0) ? base : 0;
			}

			if (row < CIV_CLUT_IMPORT_ROW)
			{
				// JERICHO: log EVERY refusal, and count them.
				//
				// This was capped at four lines, which made the FIFTH set's refusal
				// invisible - and tools/crosscheck.py's INV2 reads refusals from this very
				// log, so it reported "the pin did NOT refuse a host row" for a set the
				// engine had just correctly refused (measured: the 3-city mix's set 1, which
				// is pinned last and was therefore the fifth). An assertion that can be
				// suppressed by volume is not an assertion. The volume is a handful of lines
				// per level.
				sPinRowLeaks++;

				printInfo("cross-city: pin - set %d resolves to civ_clut row %d (below the import bank: a host row): not re-pointing, palette leak avoided\n",
					sPinSet[i], row);
			}
			else
			{
				for (j = 0; j < 32; j++)
					civ_clut[row][j][0] = texture_cluts[sPinIndex[i]][j];
			}
		}

		free(buf);
	}

	if (sWorldStreamPending)
		WorldQueueStreamed();

	WorldVramNoteIfDirty();
}

// JERICHO: report where the imported sets' pages actually ended up, by decoding the
// tpage/clut values the draw path will read back into VRAM coordinates.
//
// This is the streaming check. Imported pages are uploaded during the level load,
// and the engine streams region pages into the same slot table as you drive - so a
// page can be replaced by something else entirely, which a car sampling it looks
// exactly like wrong UVs or wrong colours. Logging the values at the end of a run
// says whether what was placed is still what is there.
//
// tpage packing (libgpu.h): x = ((v)      & 0xf) << 6; y = ((v >> 4) & 1) * 256 + ((v >> 11) & 1) * 512.
// clut packing:  x = ((v) & 0x3f) << 4;  y = v >> 6.
static void CarImportDumpPageRefs(void);
static void CarImportPageRect(unsigned int page, int* px, int* py);	// defined below, used by the dump above
void CarPalRowReport(void);		// JERICHO: the civ_clut row ownership map (cars.c)

// Is ANY city held for this level? The per-city replacement for "is there a guest
// city at all" - the old single-city test (GetCarImportCity() < 0) only answered
// for the FIRST held city.
static int CarImportAnyHeld(void)
{
	int c;

	for (c = 0; c < CITY_COUNT; c++)
		if (CarImportCityHeld(c))
			return 1;

	return 0;
}

/* JERICHO: the ped import's texture pins.
 *
 * Same table and the same CarImportPin placement as an imported car, but the
 * pins are owned by a dedicated owner bit and are required to land in the lower
 * half pool. A ped page that would have to evict a world rectangle is left
 * unplaced, and the import is refused rather than letting the world show the
 * character's texture.
 */
static void CarPinRemoveAt(int i);
static void CarPinIndexFreed(int idx);	/* D3, defined with the slot release */

static int JerPedPinOffset(int city, int set, int* offset, int* size)
{
	int i, off = 0;

	if (city < 0 || city >= CITY_COUNT)
		return 0;

	for (i = 0; i < gCarImportPerms[city].count; i++)
	{
		if (gCarImportPerms[city].set[i] == set)
		{
			*offset = off;
			*size = gCarImportPerms[city].bytes[i];
			return (*size > 0);
		}

		off += (gCarImportPerms[city].bytes[i] + CDSECTOR_SIZE - 1) & -CDSECTOR_SIZE;
	}

	/* Pedestrian pages (the JERI models use these) are not in the car perm
	 * list; the special list follows it in the same page-data region. */
	for (i = 0; i < gCarImportSpecs[city].count; i++)
	{
		if (gCarImportSpecs[city].set[i] == set)
		{
			*offset = off;
			*size = gCarImportSpecs[city].bytes[i];

			printInfo("ped import: %s set %d is a special/pedestrian page (+%d, %d bytes)\n",
				LevelNames[city], set, off, *size);

			return (*size > 0);
		}

		off += (gCarImportSpecs[city].bytes[i] + CDSECTOR_SIZE - 1) & -CDSECTOR_SIZE;
	}

	return 0;
}

int JerPedPinTpages(int city, const int* sets, int count)
{
	int i, p, offset = 0, size = 0;

	if (city < 0 || city >= CITY_COUNT || sets == NULL || count <= 0)
		return 0;

	CarImportPageListsForCity(city);

	sJerPedPinsRecorded = 0;
	sJerPedPinFailed = 0;

	for (i = 0; i < count; i++)
	{
		int dst;

		if (!JerPedPinOffset(city, sets[i], &offset, &size))
		{
			/* Not a permanent/special page: the JERI models use streamed AREA
			 * pages. Read that page from Havana's spool and place it now. */
			dst = CarImportPinDstSet(sets[i], city);

			if (CarImportPinIsHostSet(sets[i], dst))
			{
				printInfo("ped import: %s set %d refused - host reserved (%s) and no import index\n",
					LevelNames[city], sets[i], HostUseReason(sets[i]));
				sJerPedPinFailed = 1;
				continue;
			}

			if (JerPedAreaPage(city, sets[i], dst))
			{
				sJerPedPinsRecorded++;
				continue;
			}

			printInfo("ped import: %s set %d is in neither page list nor an area page - refusing\n",
				LevelNames[city], sets[i]);
			sJerPedPinFailed = 1;
			continue;
		}

		dst = CarImportPinDstSet(sets[i], city);

		if (CarImportPinIsHostSet(sets[i], dst))
		{
			printInfo("ped import: %s set %d refused - host reserved (%s) and no import index\n",
				LevelNames[city], sets[i], HostUseReason(sets[i]));
			sJerPedPinFailed = 1;
			continue;
		}

		sPinForcePool = 1;
		CarPinRecord(sets[i], dst, offset, size, -1, city, CarPinOwnerBit(JER_PED_PIN_OWNER));
		sPinForcePool = 0;

		sJerPedPinsRecorded++;
	}

	CarImportPin();

	for (p = 0; p < sPinCount; p++)
	{
		if (!CarPinOwnersHas(sPinOwners[p], JER_PED_PIN_OWNER))
			continue;

		if (sPinPoolOnly[p] ? (sPinPool[p] < 0) : (sPinPool[p] < 0 && sPinTexSlot[p] < 0))
		{
			printInfo("ped import: %s set %d could not be placed in the lower half pool\n",
				LevelNames[sPinCity[p]], sPinSet[p]);
			sJerPedPinFailed = 1;
		}

		if (sPinClutY[p] < 0)
		{
			printInfo("ped import: %s set %d has no CLUT band\n",
				LevelNames[sPinCity[p]], sPinSet[p]);
			sJerPedPinFailed = 1;
		}
	}

	for (i = 0; i < sPinDroppedKept; i++)
	{
		if (sPinDroppedOwners[i] & CarPinOwnerBit(JER_PED_PIN_OWNER))
		{
			printInfo("ped import: %s set %d was dropped from the pin table\n",
				LevelNames[sPinDroppedCity[i]], sPinDroppedSet[i]);
			sJerPedPinFailed = 1;
		}
	}

	if (sJerPedPinsRecorded != count)
		sJerPedPinFailed = 1;

	return (sJerPedPinsRecorded == count && !sJerPedPinFailed);
}

int JerPedPinsReady(void)
{
	return (sJerPedPinsRecorded > 0 && !sJerPedPinFailed);
}

/* Diagnostic: what the city's two page lists actually contain. */
void JerPedPageListsReport(int city)
{
	int i;

	if (city < 0 || city >= CITY_COUNT)
		return;

	CarImportPageListsForCity(city);

	printInfo("ped import: %s permanent pages:", LevelNames[city]);
	for (i = 0; i < gCarImportPerms[city].count; i++)
		printInfo(" %d/%d", gCarImportPerms[city].set[i], gCarImportPerms[city].bytes[i]);

	printInfo("\nped import: %s special/pedestrian pages:", LevelNames[city]);
	for (i = 0; i < gCarImportSpecs[city].count; i++)
		printInfo(" %d/%d", gCarImportSpecs[city].set[i], gCarImportSpecs[city].bytes[i]);

	printInfo("\n");
}

/* One entry per lower-pool page a ped page holds, so the table can never be shorter than
 * the pool: a page past the 16th used to be allocated but never recorded (or released). */
#define JER_PED_AREA_MAX	JER_POOL_PAGES
static int sJerPedAreaPool[JER_PED_AREA_MAX];
static int sJerPedAreaClutY[JER_PED_AREA_MAX];
static int sJerPedAreaClutRows[JER_PED_AREA_MAX];
static int sJerPedAreaDst[JER_PED_AREA_MAX];	/* D3: the set number the page took, given back on release */
static int sJerPedAreaPoolCount;

/* Upload one streamed AREA page into the lower-half pool. The page data is the
 * spool's 17-sector unit: an int CLUT count, the CLUT rows, then the compressed
 * 64x256 image. LoadTPageAndCluts writes texture_pages/dstSet and its CLUTs. */
int JerPedUploadAreaPage(int set, int dstSet, char* buf)
{
	RECT16 tpage, clut;
	int pool, npal, rows, used, startY;

	if (buf == NULL)
		return 0;

	npal = *(int*)buf;

	if (npal <= 0 || npal > 32)
		return 0;

	rows = CarClutRowsFor(npal);

	if (JerLowerPoolClutRowsFree() < rows)
		return 0;

	/* the compressed image must end inside the 17-sector unit models.c read - checked
	 * (dry run of the bounded decomp) before a page is taken */
	if (decomp_asm_n((char*)_other_buffer, buf + 4 + npal * 32, 17 * CDSECTOR_SIZE - 4 - npal * 32) == NULL)
		return 0;

	pool = JerLowerPoolPageAlloc();

	if (pool < 0)
		return 0;

	JerLowerPoolPageRect(pool, &tpage);
	JerLowerPoolClutCursor(&clut);
	startY = clut.y;

	sCarPageUploading = 1;

	if (!LoadTPageAndCluts(&tpage, &clut, dstSet, buf))
	{
		sCarPageUploading = 0;
		JerLowerPoolPageFree(pool);
		return 0;
	}

	sCarPageUploading = 0;
	used = CarClutRowsUsed(960, startY, clut.x, clut.y);
	JerClutLedgerTag(JER_CLUT_OWN_PED, dstSet);
	JerLowerPoolClutAdvance((used > rows) ? used : rows);

	if (sJerPedAreaPoolCount < JER_PED_AREA_MAX)
	{
		sJerPedAreaPool[sJerPedAreaPoolCount] = pool;
		sJerPedAreaClutY[sJerPedAreaPoolCount] = startY;
		sJerPedAreaClutRows[sJerPedAreaPoolCount] = (used > rows) ? used : rows;
		sJerPedAreaDst[sJerPedAreaPoolCount] = dstSet;
		sJerPedAreaPoolCount++;
	}

	printInfo("ped import: set %d -> page set %d from an area page (%d CLUTs, %d row(s))\n",
		set, dstSet, npal, rows);

	return 1;
}

int JerPedUploadBakedPage(int set, int dstSet, int npalettes, const unsigned char* cluts, int clutLen, const unsigned char* image, int imageLen, int compressed)
{
	RECT16 tpage, clut;
	int pool, rows, i;
	unsigned int* clutptr;

	if (dstSet < 0 || dstSet >= JER_TPAGE_SLOTS)
		return 0;

	if (CarImportPinIsHostSet(set, dstSet))
	{
		printInfo("ped import: baked set %d refused - host reserved (%s) and no import index\n",
			set, HostUseReason(set));
		return 0;
	}

	/* A permanent page from the archive: the engine's own LoadTPageAndCluts
	 * layout (ncluts, CLUT rows, compressed 64x256 image). */
	if (compressed)
	{
		int npal, used, startY;

		if (image == NULL || imageLen < 4)
			return 0;

		npal = *(int*)image;

		/* texture_cluts[] holds 32 palettes per set; LoadTPageAndCluts packs
		 * four palettes per 64-wide row. */
		if (npal <= 0 || npal > 32)
		{
			printInfo("ped import: baked set %d claims %d CLUTs (max 32)\n", set, npal);
			return 0;
		}

		rows = CarClutRowsFor(npal);

		if (JerLowerPoolClutRowsFree() < rows)
		{
			printInfo("ped import: baked set %d needs %d CLUT rows, none free\n", set, rows);
			return 0;
		}

		/* D2: the CLUTs and the compressed image must end inside imageLen - checked
		 * (dry run of the bounded decomp) before a page or CLUT row is taken. */
		if (imageLen < 4 + npal * 32 ||
			decomp_asm_n((char*)_other_buffer, (char*)image + 4 + npal * 32, imageLen - 4 - npal * 32) == NULL)
		{
			printInfo("ped import: baked set %d page is %d bytes, short for %d CLUTs and its image\n", set, imageLen, npal);
			return 0;
		}

		pool = JerLowerPoolPageAlloc();

		if (pool < 0)
		{
			printInfo("ped import: baked set %d has no lower-half page\n", set);
			return 0;
		}

		JerLowerPoolPageRect(pool, &tpage);
		JerLowerPoolClutCursor(&clut);
		startY = clut.y;

		tpage.w = 64;
		tpage.h = 256;
		clut.w = 16;
		clut.h = 1;

		sCarPageUploading = 1;
		if (!LoadTPageAndClutsN(&tpage, &clut, dstSet, (char*)image, imageLen))
		{
			sCarPageUploading = 0;
			JerLowerPoolPageFree(pool);
			return 0;
		}
		sCarPageUploading = 0;

		used = CarClutRowsUsed(960, startY, clut.x, clut.y);
		if (used > rows)
			rows = used;

		JerClutLedgerTag(JER_CLUT_OWN_PED, dstSet);
		JerLowerPoolClutAdvance(rows);

		if (sJerPedAreaPoolCount < JER_PED_AREA_MAX)
		{
			sJerPedAreaPool[sJerPedAreaPoolCount] = pool;
			sJerPedAreaClutY[sJerPedAreaPoolCount] = startY;
			sJerPedAreaClutRows[sJerPedAreaPoolCount] = rows;
			sJerPedAreaDst[sJerPedAreaPoolCount] = dstSet;
			sJerPedAreaPoolCount++;
		}

		printInfo("ped import: baked set %d -> page set %d (%d CLUTs compressed, page %d,%d)\n",
			set, dstSet, npal, tpage.x, tpage.y);

		return 1;
	}

	if (cluts == NULL || image == NULL || npalettes <= 0 || npalettes > 32)
		return 0;

	rows = CarClutRowsFor(npalettes);

	/* D2: LoadImage below reads a whole 64x256 page and `rows` 64-wide CLUT rows. */
	if (imageLen < 64 * 256 * 2 || clutLen < rows * 64 * 2)
	{
		printInfo("ped import: baked set %d raw page is %d/%d bytes (image/CLUT), needs %d/%d\n",
			set, imageLen, clutLen, 64 * 256 * 2, rows * 64 * 2);
		return 0;
	}

	if (JerLowerPoolClutRowsFree() < rows)
	{
		printInfo("ped import: baked set %d needs %d CLUT rows, none free\n", set, rows);
		return 0;
	}

	pool = JerLowerPoolPageAlloc();

	if (pool < 0)
	{
		printInfo("ped import: baked set %d has no lower-half page\n", set);
		return 0;
	}

	JerLowerPoolPageRect(pool, &tpage);
	JerLowerPoolClutCursor(&clut);

	tpage.w = 64;
	tpage.h = 256;
	clut.w = 64;
	clut.h = rows;

	sCarPageUploading = 1;
	LoadImage(&tpage, (u_long*)image);
	LoadImage(&clut, (u_long*)cluts);
	sCarPageUploading = 0;

	texture_pages[dstSet] = getTPage(0, 0, tpage.x, tpage.y);

	clutptr = (unsigned int*)texture_cluts[dstSet];

	for (i = 0; i < npalettes; i += 4)
	{
		clutptr[0] = getClut(clut.x + 16, clut.y) << 16 | getClut(clut.x, clut.y);
		clutptr[1] = getClut(clut.x + 48, clut.y) << 16 | getClut(clut.x + 32, clut.y);
		clutptr += 2;
		clut.y++;
	}

	JerClutLedgerTag(JER_CLUT_OWN_PED, dstSet);
	JerLowerPoolClutAdvance(rows);

	if (sJerPedAreaPoolCount < JER_PED_AREA_MAX)
	{
		sJerPedAreaPool[sJerPedAreaPoolCount] = pool;
		sJerPedAreaClutY[sJerPedAreaPoolCount] = clut.y - rows;
		sJerPedAreaClutRows[sJerPedAreaPoolCount] = rows;
		sJerPedAreaDst[sJerPedAreaPoolCount] = dstSet;
		sJerPedAreaPoolCount++;
	}

	printInfo("ped import: baked set %d -> page set %d (%d CLUTs, %d row(s), page %d,%d)\n",
		set, dstSet, npalettes, rows, tpage.x, tpage.y);

	return 1;
}

/* D3: give back the set number a released ped page held for `city`, as JerReleaseCarSlot
 * does for cars - unless a pin still draws from it. A re-indexed number also drops its
 * remap entry and reservation. */
static void JerPedIndexGiveBack(int idx, int city)
{
	int k, r;

	if (idx < 0 || idx >= JER_TPAGE_SLOTS || city < 0 || sIndexCity[idx] != city + 1)
		return;

	for (k = 0; k < sPinCount; k++)
	{
		if (sPinIndex[k] == idx)
			return;
	}

	for (r = 0; r < sRemapCount; r++)
	{
		if (sRemapTo[r] != idx || sRemapCity[r] != city)
			continue;

		CarRemapDropAt(r);
		break;
	}

	sIndexCity[idx] = 0;
}

void JerPedReleasePins(void)
{
	int i;

	for (i = sJerPedAreaPoolCount - 1; i >= 0; i--)
	{
		JerLowerPoolPageFree(sJerPedAreaPool[i]);

		if (sJerPedAreaClutRows[i] > 0)
			JerClutLedgerGive(&sPinClutFree, sJerPedAreaClutY[i], sJerPedAreaClutRows[i]);

		{
			int dst = sJerPedAreaDst[i];

			if (dst >= 0 && dst < JER_TPAGE_SLOTS)
				JerPedIndexGiveBack(dst, sIndexCity[dst] - 1);
		}
	}

	sJerPedAreaPoolCount = 0;

	for (i = sPinCount - 1; i >= 0; i--)
	{
		if (!CarPinOwnersHas(sPinOwners[i], JER_PED_PIN_OWNER))
			continue;

		sPinOwners[i] &= ~CarPinOwnerBit(JER_PED_PIN_OWNER);

		if (sPinOwners[i] != 0)
			continue;

		if (sPinPool[i] >= 0)
			JerLowerPoolPageFree(sPinPool[i]);

		if (sPinClutY[i] >= 0 && sPinClutRows[i] > 0)
			JerClutLedgerGive(&sPinClutFree, sPinClutY[i], sPinClutRows[i]);

		{
			int idx = sPinIndex[i];
			int city = sPinCity[i];

			CarPinRemoveAt(i);
			CarPinIndexFreed(idx);	/* D3 */
			JerPedIndexGiveBack(idx, city);
		}
	}

	for (i = sPinDroppedKept - 1; i >= 0; i--)
	{
		if (sPinDroppedOwners[i] & CarPinOwnerBit(JER_PED_PIN_OWNER))
		{
			sPinDroppedOwners[i] &= ~CarPinOwnerBit(JER_PED_PIN_OWNER);

			if (sPinDroppedOwners[i] == 0)
			{
				int n = sPinDroppedKept;

				CarPinArrayRemove(sPinDroppedSet, n, i);
				CarPinArrayRemove(sPinDroppedCity, n, i);
				CarPinArrayRemove(sPinDroppedOwners, n, i);
				sPinDroppedKept = n - 1;
			}
		}
	}

	sJerPedPinsRecorded = 0;
	sJerPedPinFailed = 0;
}

void CarImportDumpState(void)
{
	int i, k;

	if (CarImportAnyHeld() == 0 && sRemapCount == 0)
		return;

	printInfo("cross-city: final page state (%d pinned, %d wasted car pages taken, %d world pages evicted, %d page re-uploads, %d claims given back, %d pins DROPPED, %d palette rows uploaded, %d palette rows REFUSED)\n", sPinCount, sPinUnusedTakes, sPinEvictions, sPinReloads, sCarPageGiveBacks, sPinDropped, sPalUploaded, sPinRowLeaks);

	// JERICHO: the pool budget against what the models actually ask for.
	//
	// The lower half pool is 30 pages at rows 512..1023, and an import places its pages
	// THERE precisely so it takes nothing from the world. So "can an import exhaust it?" is
	// answered by two numbers: how many pages each BUILT model names (its sets - the pages
	// that must be resident together), and how much of the pool the run used. A long body
	// names more sets than a short one, which is why a limo or a bus would be first to run out.
	{
		char setbuf[160];
		int pos;

		for (i = 0; i < MAX_CAR_RESIDENT_MODELS; i++)
		{
			if (sModelSetCount[i] == 0)
				continue;

			pos = 0;
			setbuf[0] = 0;

			for (k = 0; k < sModelSetCount[i]; k++)
			{
				int n = snprintf(setbuf + pos, sizeof(setbuf) - pos, "%s%d", (pos > 0) ? "," : "", sModelSet[i][k]);

				if (n <= 0 || pos + n >= (int)sizeof(setbuf))
					break;

				pos += n;
			}

			printInfo("cross-city: model sets - resident slot %d names %d set(s): %s\n",
				i, sModelSetCount[i], setbuf);
		}

		printInfo("cross-city: lower half pool at exit: %d of %d pages used (%d free); %d pin(s) had to leave the pool, %d pin(s) refused a world rectangle (want 0)\n",
			sJerLowerPoolPagesUsed, JER_POOL_PAGES, JER_POOL_PAGES - sJerLowerPoolPagesUsed,
			sJerPinPoolFull, sJerPinNoPage);
	}

	// JERICHO: which of the import bank's rows the imported model actually uses.
	//
	// This is the number that sizes the CLUT reclaim (VRAM.md §6). The palette lump is a
	// WHOLE foreign city's table - 228 CLUTs, 57 column rows - and it is uploaded for
	// every row in the bank whether the imported model draws from that row or not. The
	// bank is 8 rows (8..15, one per car slot in that city) and an import is ONE model,
	// so the rows below are what a partial upload would have to keep. If this ever says
	// 8 of 8 the reclaim is worth nothing and that has to be known before writing it.
	{
		int seen[CIV_CLUT_ROWS];
		int nrow = 0, r, k2;

		memset(seen, 0, sizeof(seen));

		for (k2 = 0; k2 < sPinCount; k2++)
		{
			int row = CarPalIndexInCityFor(sPinSet[k2], sPinCity[k2]);

			if (row >= CIV_CLUT_IMPORT_ROW && row < CIV_CLUT_ROWS && !seen[row])
			{
				seen[row] = 1;
				nrow++;
			}
		}

		if (nrow > 0)
		{
			char list[64];
			int at = 0;

			list[0] = 0;

			for (r = CIV_CLUT_IMPORT_ROW; r < CIV_CLUT_ROWS; r++)
			{
				if (seen[r])
					at += snprintf(list + at, sizeof(list) - at, "%s%d", (at > 0) ? "," : "", r);
			}

			printInfo("cross-city: the imported model uses %d of the import bank's %d civ_clut rows (rows %s, bank is %d..%d) - %d idle\n",
				nrow, CIV_CLUT_ROWS - CIV_CLUT_IMPORT_ROW, list, CIV_CLUT_IMPORT_ROW, CIV_CLUT_ROWS - 1,
				(CIV_CLUT_ROWS - CIV_CLUT_IMPORT_ROW) - nrow);
		}
	}

	// Every pinned set and the rectangle it occupies, decoded from the tpage/clut values
	// the draw path will read. This is what the VRAM dump is aimed at: run with
	// JERICHO_DUMPVRAM=1 and feed these rectangles to tools/vramdump.py. If the car's
	// rectangle no longer looks like a page, something streamed over it.
	for (k = 0; k < sPinCount; k++)
	{
		int pslot = sPinTexSlot[k];
		unsigned int page = texture_pages[sPinIndex[k]];
		unsigned int clut = texture_cluts[sPinIndex[k]][0];

		// Decode the rectangle from the page word the DRAW path will read, rather than from
		// tpagepos[slot]: a lower half pool pin has no slot (rows 512..1023 are not tpagepos[]), and
		// this is what the car actually samples, so it reports the truth for both halves.
		{
			int px = -1, py = -1;

			CarImportPageRect(page, &px, &py);

			printInfo("cross-city:   pinned set %d index %d: slot=%d%s, rect=(%d,%d), page=%04x, clut0=%04x=(%d,%d)\n",
				sPinSet[k], sPinIndex[k], pslot,
				(sPinPool[k] >= 0) ? " (pool)" : "",
				px, py,
				page, clut, (int)((clut & 0x3f) << 4), (int)(clut >> 6));
		}
	}

	for (k = 0; k < sRemapCount; k++)
	{
		unsigned int page = texture_pages[sRemapTo[k]];
		unsigned int clut = texture_cluts[sRemapTo[k]][0];

		printInfo("cross-city:   set %d is at index %d: page=%04x => (%d,%d), clut0=%04x => (%d,%d)\n",
			sRemapFrom[k], sRemapTo[k], page,
			(int)((page & 0xf) << 6), (int)(((page >> 4) & 1) * 256 + ((page >> 11) & 1) * 512),
			clut, (int)((clut & 0x3f) << 4), (int)(clut >> 6));
	}

	// and the pages we imported under their own numbers. Iterating the PINS, not the
	// remaps: a remap can exist for a set whose upload was refused for want of a spare
	// slot, and calling that 'replaced' was a false report (it was never placed).
	for (i = 0; i < sPinCount; i++)
	{
		// An lower half pool pin keeps tpageloaded[] clear ON PURPOSE - rows 512..1023 are not the
		// world streamer's slot space - so this test would report every one of them as
		// replaced. Nothing can replace a lower half pool page; check it first.
		if (sPinPool[i] >= 0)
			continue;

		if (tpageloaded[sPinIndex[i]] == 0)
			printInfo("cross-city:   index %d no longer looks loaded - something replaced it\n", sPinIndex[i]);
	}

	// The decisive one: which slot index each imported page occupies, and whether the
	// slot table still says that slot is ours. An imported page sits at tpagepos[slot]
	// - the same VRAM rectangle the engine's own slot occupies - so if streaming has
	// taken that slot back, the next streamed page lands on our pixels while the car
	// keeps sampling the coordinates. That is what 'the UVs look off' actually is.
	for (i = 0; i < slotsused; i++)
	{
		if (tpageloaded[tpageslots[i]] != 0 && tpageslots[i] >= JER_IMPORT_PAGE_FIRST)
			printInfo("cross-city:   slot %d still holds imported set %d - intact\n", i, tpageslots[i]);
	}

	for (i = 0; i < sRemapCount; i++)
		printInfo("cross-city:   imported index %d <- set %d of %s\n", sRemapTo[i], sRemapFrom[i],
			(sRemapCity[i] >= 0 && sRemapCity[i] < CITY_COUNT) ? LevelNames[sRemapCity[i]] : "baked peds");

	// JERICHO: the per-slot set -> row -> page map, at exit. This is the gate's audit:
	// every imported slot that still has a body set without a live pin, a mapped row, a
	// placed page or an uploaded row is named, and the summary line is what a rig fails on.
	{
		int slot, miss = 0, nslots = 0;
		int verbose = (getenv("JERICHO_DIAG_SLOT_MAP") != NULL);

		for (slot = 0; slot < MAX_CAR_RESIDENT_MODELS; slot++)
		{
			if (GetCarModelSourceCity(slot) < 0 || sModelSetCount[slot] == 0)
				continue;

			nslots++;
			miss += CarImportSlotMapReport(slot, verbose);
		}

		if (miss > 0)
			printInfo("cross-city: slotmap: %d body set(s) across %d imported slot(s) are NOT READY\n",
				miss, nslots);
		else if (verbose && nslots > 0)
			printInfo("cross-city: slotmap: all %d imported slot(s) ready\n", nslots);
	}

	CarImportDumpPageRefs();
	CarPalRowReport();
}

// JERICHO-HOOK: what the IMPORTED MODEL actually samples, poly by poly.
//
// The palette survives a pin because the CLUT is re-pointed at draw time: CarImportPin
// writes civ_clut and the car reads it through pciv_clut on every draw. A PAGE has no such
// indirection. buildNewCarFromModel BAKES the page id into every poly from
// texture_pages[CarSetRemap(set)] at build time (cars.c:1293-1375), and CarImportPin only
// fills texture_pages[sPinIndex] later, at draw time. So "the palette is right but the
// texture is wrong" is exactly the shape of a stale page id: the poly keeps the id it was
// built with, while the pixels that id decodes to are whatever is at that rectangle now.
//
// For every imported slot this prints the three things that decide it: the distinct page
// ids the polys carry and the VRAM rectangle each decodes to; the u/v window the model
// addresses (so a window sitting in the wrong band of a page - wheel wells across the body
// - is numbers rather than a screenshot); and what the pin actually put in texture_pages
// for that set, and where. A poly page id matching no pinned set is the fault; one whose
// rectangle a live slot now owns is the other half of it.
static void CarImportPageRect(unsigned int page, int* px, int* py)
{
	// PSX tpage id: bits 0-3 = x in 64-texel units, bit 4 = y bit 8, bit 11 = y bit 9.
	if (px) *px = (int)(page & 0xf) * 64;
	if (py) *py = (int)(((page >> 4) & 1) * 256 + ((page >> 11) & 1) * 512);
}

/* JERICHO: the numbers behind carhacks' "is this imported car garbled?" retry
 * (chkImportVerifySlot in carimport.c).
 *
 * polys       - polys walked in the slot's built model, detail + low LOD
 * onPinned    - how many of them name a tpage INDEX the import actually PINNED
 *               (sPinIndex). An imported model that was built but reads NONE of them
 *               is drawing with the LEVEL's materials and palette - the "0 of 254
 *               polys read the imported page" failure in the cross-city notes.
 * palUploaded - palette CLUT slots this level has uploaded (sPalUploaded; 0 means
 *               the deferred upload wrote nothing at all).
 *
 * Returns 0 when the slot has no built model yet, so a caller can tell "not yet"
 * from "built wrong" and leave the former alone. */
int CarImportSlotMissingSets(int slot, int forDraw, int* missing, int max)
{
	int city, k, n = 0;

	if (slot < 0 || slot >= MAX_CAR_RESIDENT_MODELS)
		return 0;

	city = GetCarModelSourceCity(slot);

	if (city < 0)
		return 0;			/* the level's own car: no import sets to wait for */

	for (k = 0; k < sModelSetCount[slot]; k++)
	{
		int set = sModelSet[slot][k];
		int row = CarPalIndexInCityFor(set, city);
		int p, pinned = 0, placed = 0, uploaded = 0, ok;

		for (p = 0; p < sPinCount; p++)
		{
			if (sPinSet[p] != set || sPinCity[p] != city)
				continue;

			pinned = 1;

			if (sPinPool[p] >= 0 || sPinTexSlot[p] >= 0)
				placed = 1;

			break;
		}

		if (row >= CIV_CLUT_IMPORT_ROW && row < CIV_CLUT_ROWS)
			uploaded = (sPalRowsDone[row] != 0);

		ok = pinned && row >= CIV_CLUT_IMPORT_ROW && row < CIV_CLUT_ROWS;

		if (forDraw)
			ok = ok && placed && uploaded;

		if (!ok)
		{
			if (missing != NULL && n < max)
				missing[n] = set;

			n++;
		}
	}

	return n;
}

/* JERICHO: the set -> civ_clut row -> pinned page map for ONE imported resident slot.
 *
 * This is the opt-in answer to "why is this car's colour/texture wrong": every set its
 * built model names, the row that set resolved to, the page index the pin holds, whether
 * that pin is placed (pool or world slot), and whether the row was uploaded. Run with
 * JERICHO_DIAG_SLOT_MAP=1; the per-slot NOT READY line is always printed when a body set is
 * missing, so a failed gate is visible even without the lever.
 *
 * Returns the number of body sets that are not ready (no pin, no import-bank row, unplaced
 * page, or unuploaded row). Called on a readiness transition and for every imported slot in
 * CarImportDumpState. */
int CarImportSlotMapReport(int slot, int verbose)
{
	int city, k, sets = 0, missing = 0;

	if (slot < 0 || slot >= MAX_CAR_RESIDENT_MODELS)
		return 0;

	city = GetCarModelSourceCity(slot);

	if (city < 0)
		return 0;

	for (k = 0; k < sModelSetCount[slot]; k++)
	{
		int set = sModelSet[slot][k];
		int row = CarPalIndexInCityFor(set, city);
		int p, pinned = 0, placed = 0, uploaded = 0, page = -1;
		const char* where = "unplaced";
		char rowbuf[16], pagebuf[16];

		sets++;

		for (p = 0; p < sPinCount; p++)
		{
			if (sPinSet[p] != set || sPinCity[p] != city)
				continue;

			pinned = 1;
			page = sPinIndex[p];

			if (sPinPool[p] >= 0)
				where = "pool";
			else if (sPinTexSlot[p] >= 0)
				where = "world";

			if (sPinPool[p] >= 0 || sPinTexSlot[p] >= 0)
				placed = 1;

			break;
		}

		if (row >= CIV_CLUT_IMPORT_ROW && row < CIV_CLUT_ROWS)
			uploaded = (sPalRowsDone[row] != 0);

		snprintf(rowbuf, sizeof(rowbuf), "%d", row);
		snprintf(pagebuf, sizeof(pagebuf), "%d", page);

		if (!pinned || row < CIV_CLUT_IMPORT_ROW || row >= CIV_CLUT_ROWS || !placed || !uploaded)
			missing++;

		if (verbose)
			printInfo("cross-city: slotmap - slot %d (%s model %d): set %d -> civ_clut row %s -> page %s (%s%s; row %s)\n",
				slot, LevelNames[city], residentCarModels[slot], set,
				(row >= CIV_CLUT_IMPORT_ROW && row < CIV_CLUT_ROWS) ? rowbuf : "UNMAPPED",
				(pinned && page >= 0) ? pagebuf : "MISSING",
				where,
				pinned ? "" : ", no live pin",
				uploaded ? "uploaded" : "NOT uploaded");
	}

	if (missing > 0)
		printInfo("cross-city: slotmap - slot %d (%s model %d): %d of %d body set(s) NOT READY\n",
			slot, LevelNames[city], residentCarModels[slot], missing, sets);
	else if (verbose)
		printInfo("cross-city: slotmap - slot %d (%s model %d): all %d body set(s) ready\n",
			slot, LevelNames[city], residentCarModels[slot], sets);

	return missing;
}

int JerCarImportHealth(int slot, int* outPolys, int* outOnPinned, int* outPalUploaded, int* outPalBad)
{
	CAR_MODEL* models[2];
	int npoly = 0, nOnPinned = 0, nPalBad = 0;
	int mi, list, k, i;

	if (slot < 0 || slot >= MAX_CAR_RESIDENT_MODELS)
		return 0;

	models[0] = &NewCarModel[slot];
	models[1] = &NewLowCarModel[slot];

	for (mi = 0; mi < 2; mi++)
	{
		CAR_MODEL* m = models[mi];

		for (list = 0; list < 3; list++)
		{
			CAR_POLY* polys = (list == 0) ? m->pFT3 : (list == 1) ? m->pGT3 : m->pB3;
			int num = (list == 0) ? m->numFT3 : (list == 1) ? m->numGT3 : m->numB3;

			for (k = 0; k < num; k++)
			{
				/* the bake stores the INDEX, so resolve it against the pin table the
				 * way the draw path does (CAR_TPAGE_OF) - see CarImportDumpOneModel */
				unsigned int id = (unsigned int)((polys[k].tpage_uv1 >> 16) & 0xffff);
				int n;

				npoly++;

				for (n = 0; n < sPinCount; n++)
				{
					if ((unsigned int)sPinIndex[n] == id)
					{
						nOnPinned++;
						break;
					}
				}
			}
		}
	}

	// JERICHO: palette-row health. Each PINNED set resolves to a civ_clut row; a row
	// below the import bank is a HOST row (a leak: the import repaints a local car), and
	// an import-bank row whose slot 0 CLUT is still 0 was never re-pointed by the pin (the
	// car draws nothing). Either is a corrupted palette, distinct from a missing page.
	for (i = 0; i < sPinCount; i++)
	{
		int row = CarPalIndexInCityFor(sPinIndex[i], sPinCity[i]);

		if (row < 0)
			continue;

		if (row < CIV_CLUT_IMPORT_ROW)
			nPalBad++;
		else if (row < CIV_CLUT_ROWS && civ_clut[row][0][0] == 0)
			nPalBad++;
	}

	if (outPolys) *outPolys = npoly;
	if (outOnPinned) *outOnPinned = nOnPinned;
	if (outPalUploaded) *outPalUploaded = sPalUploaded;
	if (outPalBad) *outPalBad = nPalBad;

	return 1;
}

static void CarImportDumpOneModel(const char* which, int slot, CAR_MODEL* m)
{
	unsigned int seen[8];
	int count[8], pinnedCount[8];
	int nseen = 0, npoly = 0, k, list, nOnPinned = 0;
	int umin = 0xffff, umax = -1, vmin = 0xffff, vmax = -1;

	if (m == NULL)
		return;

	for (k = 0; k < 8; k++)
		seen[k] = 0, count[k] = 0, pinnedCount[k] = 0;

	for (list = 0; list < 3; list++)
	{
		CAR_POLY* polys = (list == 0) ? m->pFT3 : (list == 1) ? m->pGT3 : m->pB3;
		int num = (list == 0) ? m->numFT3 : (list == 1) ? m->numGT3 : m->numB3;

		for (k = 0; k < num; k++)
		{
			CAR_POLY* poly = &polys[k];
			unsigned int id = (unsigned int)((poly->tpage_uv1 >> 16) & 0xffff);
			int j, u, v;

			npoly++;

			for (j = 0; j < nseen; j++)
				if (seen[j] == id)
					break;
			if (j == nseen && nseen < 8)
			{
				seen[nseen] = id;
				count[nseen] = 0;
				nseen++;
			}
			if (j < nseen)
				count[j]++;

			u = poly->clut_uv0 & 0xff;			if (u < umin) umin = u; if (u > umax) umax = u;
			v = (poly->clut_uv0 >> 8) & 0xff;	if (v < vmin) vmin = v; if (v > vmax) vmax = v;
			u = poly->uv3_uv2 & 0xff;			if (u < umin) umin = u; if (u > umax) umax = u;
			v = (poly->uv3_uv2 >> 8) & 0xff;	if (v < vmin) vmin = v; if (v > vmax) vmax = v;
		}
	}

	printInfo("cross-city: imported slot %d %s model: %d polys, u=%d..%d v=%d..%d\n",
		slot, which, npoly, umin, umax, vmin, vmax);

	for (k = 0; k < nseen; k++)
	{
		unsigned int page = texture_pages[seen[k] & 0xff];
		int px, py, pinned = -1, j;

		// An imported model bakes the INDEX (CAR_BAKE_TPAGE), so seen[k] is an index into
		// texture_pages - resolve it the way the draw path does (CAR_TPAGE_OF) and compare
		// against the index the pin filled. If those agree, the car reads the imported page.
		CarImportPageRect(page, &px, &py);

		for (j = 0; j < sPinCount; j++)
			if ((unsigned int)sPinIndex[j] == (seen[k] & 0xff))
				pinned = j;

		if (pinned >= 0)
			nOnPinned += count[k];

		pinnedCount[k] = (pinned >= 0);

		printInfo("cross-city:   poly tpage index %d -> texture_pages=%04x rect (%d,%d), %d poly(s) - %s\n",
			(int)(seen[k] & 0xff), page, px, py, count[k],
			(pinned >= 0) ? "a pinned index"
			: "NOT a pinned index - the model names a set the import never took");

		if (pinned >= 0 && sPinTexSlot[pinned] >= 0)
			printInfo("cross-city:     ...pinned into slot %d at (%d,%d) - %s\n",
				sPinTexSlot[pinned], tpagepos[sPinTexSlot[pinned]].x, tpagepos[sPinTexSlot[pinned]].y,
				(tpagepos[sPinTexSlot[pinned]].x == px && tpagepos[sPinTexSlot[pinned]].y == py)
					? "THE SAME RECTANGLE the poly resolves to"
					: "a DIFFERENT rectangle (the table moved after this frame's draw)");

		// JERICHO: WHICH set is it, and why did nothing fill it? The index alone cannot
		// say, because CarImportDstSetCore folds a source set into its destination. Ask
		// the three places that decide: the import's own remap table (it meant to take
		// this set), a guest city's page list (the loader should have loaded it), the
		// host's own resolution (the import deliberately kept the host's page), or
		// nothing at all (which is the fault).
		if (pinned < 0)
		{
			int r, c, s2, found = 0;

			for (r = 0; r < sRemapCount; r++)
			{
				// Both directions matter: seen[k] is usually a DESTINATION the import
				// allocated (110..127), which is the interesting case - the import
				// decided to take this set, so an unfilled index means the pin never
				// got to it.
				if (sRemapTo[r] == (int)(seen[k] & 0xff))
				{
					printInfo("cross-city:     index %d IS an index the import allocated, for source set %d\n",
						(int)(seen[k] & 0xff), sRemapFrom[r]);
					found = 1;
				}
				else if (sRemapFrom[r] == (int)(seen[k] & 0xff))
				{
					printInfo("cross-city:     index %d is a source set the import remapped -> %d\n",
						(int)(seen[k] & 0xff), sRemapTo[r]);
					found = 1;
				}
			}

			for (c = 0; c < 4; c++)
			{
				for (s2 = 0; s2 < gCarImportPerms[c].count; s2++)
					if (gCarImportPerms[c].set[s2] == (int)(seen[k] & 0xff))
					{ printInfo("cross-city:     source set %d: in %s's page list at perms[%d]\n",
						(int)(seen[k] & 0xff), LevelNames[c], s2); found = 1; }

				for (s2 = 0; s2 < gCarImportSpecs[c].count; s2++)
					if (gCarImportSpecs[c].set[s2] == (int)(seen[k] & 0xff))
					{ printInfo("cross-city:     source set %d: in %s's SPECIAL list at specs[%d]\n",
						(int)(seen[k] & 0xff), LevelNames[c], s2); found = 1; }
			}

			if (HostOwnsCarTPage((int)(seen[k] & 0xff)))
				printInfo("cross-city:     index %d is a page the HOST already resolved\n", (int)(seen[k] & 0xff));

			if (!found)
				printInfo("cross-city:     index %d is in NO city's page list and was never remapped - nothing could ever fill it\n",
					(int)(seen[k] & 0xff));
		}
	}

	// the one-line regression check: a poly whose index is not a pinned one is drawing a
	// rectangle the import never filled, which is exactly the fault this instrument exists
	// to catch (before the fix this read 0 of 254)
	if (npoly > 0)
		printInfo("cross-city: page check - slot %d %s: %d of %d polys resolve to a pinned imported page%s\n",
			slot, which, nOnPinned, npoly,
			(nOnPinned == npoly) ? " (all of them)"
			: " - the rest name a set the import has no page for");
}

static void CarImportDumpPageRefs(void)
{
	int slot, n;

	for (slot = 0; slot < MAX_CAR_RESIDENT_MODELS; slot++)
	{
		if (GetCarModelSourceCity(slot) < 0)
			continue;

		CarImportDumpOneModel("clean", slot, &NewCarModel[slot]);
		CarImportDumpOneModel("low", slot, &NewLowCarModel[slot]);
	}

	for (n = 0; n < sPinCount; n++)
	{
		int px, py;

		if (sPinIndex[n] < 0 || sPinIndex[n] >= JER_TPAGE_SLOTS || sPinSet[n] < 0)
			continue;

		CarImportPageRect(texture_pages[sPinIndex[n]], &px, &py);
		printInfo("cross-city:   pinned set %d index %d: texture_pages=%04x => (%d,%d)%s\n",
			sPinSet[n], sPinIndex[n], texture_pages[sPinIndex[n]], px, py,
			(sPinPool[n] >= 0) ? " [pool]" : (sPinTexSlot[n] >= 0) ? " [placed]" : " [NOT PLACED]");
	}
}
// from that city's level file draws with its own textures instead of the host's.
// Called from LoadPermanentTPages while its tpage/clutpos/slotsused accounting is
// live, so the imported sets are treated exactly like the level's permanent
// pages: they take the next VRAM page position and the next CLUT rows, and the
// streamed slots are pushed along behind them. No-op without an import.
// JERICHO-HOOK: upload the imported city's car texture sets so a vehicle built
// from that city's level file draws with its own textures instead of the host's.
//
// One page per car set, recovered from the imported file at the offset the page
// list gives it (entries concatenated, each sector-aligned). Anything doubtful is
// skipped and logged - a texture is never worth a crash or a corrupted VRAM.
// JERICHO: cross-city state is PER LEVEL, and it used to survive a level change.
// sPinCount/sRemapCount only ever appended, sCarPageOwned kept its 1s, and
// the pin CLUT cursor stayed where the last level left it. So a second level loaded in
// the same process inherited the first level's imported rectangles as "owned":
// CarPageRectOwned then returned 1 for them and LoadTPageAndCluts / the two spool
// sites refused the WORLD's uploads at exactly those rectangles - the world drew
// stale pages there. Clear everything here, once per level.
//
// Called from InitCarImport (models.c), which runs BEFORE the level's car models are
// built - so the per-slot set lists start empty and buildNewCarFromModel fills them
// for the imported slots.
// JERICHO: take pin `i` out of the table - EVERY parallel array, through one helper, so an
// array cannot be forgotten (the old inline loop skipped sPinPreferred, and a later pin then
// inherited the removed pin's preferred rectangle).
static void CarPinRemoveAt(int i)
{
	int n = sPinCount;

	if (i < 0 || i >= n)
		return;

	CarPinArrayRemove(sPinSet, n, i);
	CarPinArrayRemove(sPinIndex, n, i);
	CarPinArrayRemove(sPinOwners, n, i);
	CarPinArrayRemove(sPinTexSlot, n, i);
	CarPinArrayRemove(sPinPool, n, i);
	CarPinArrayRemove(sPinOffset, n, i);
	CarPinArrayRemove(sPinSize, n, i);
	CarPinArrayRemove(sPinCity, n, i);
	CarPinArrayRemove(sPinPreferred, n, i);
	CarPinArrayRemove(sPinClutY, n, i);
	CarPinArrayRemove(sPinClutRows, n, i);
	CarPinArrayRemove(sPinPoolOnly, n, i);
	CarPinArrayRemove(sPinEvicted, n, i);

	sPinCount = n - 1;
}

// JERICHO: the civ_clut row a pin re-points (CarImportPin), or -1 for a host row it refuses.
static int CarPinCivRow(int i)
{
	int row = CarPalIndexInCityFor(sPinSet[i], sPinCity[i]);

	if (row < 0)
	{
		int base = CarImportPaletteBlockBase(sPinCity[i]);

		row = (base >= 0) ? base : 0;
	}

	return (row >= CIV_CLUT_IMPORT_ROW && row < CIV_CLUT_ROWS) ? row : -1;
}

// JERICHO: does an imported slot OTHER than `except` still name source set `set` of `city` -
// in the sets its polys name, or as one of its special body's two pages? Its polys baked the
// set's index, so the remap/reservation must outlive the slot being released. (D3: another
// city's slot naming the same number baked a DIFFERENT index, so it does not count.)
static int CarSetNamedByOtherImport(int set, int city, int except)
{
	int s, k;

	for (s = 0; s < MAX_CAR_RESIDENT_MODELS; s++)
	{
		int src, body;

		if (s == except)
			continue;

		src = GetCarModelSourceCity(s);

		if (src < 0 || src != city)
			continue;

		for (k = 0; k < sModelSetCount[s]; k++)
		{
			if (sModelSet[s][k] == set)
				return 1;
		}

		body = residentCarModels[s];

		if (body > 5)
		{
			int spec = (body - 8) * 2;

			for (k = 0; k < 2; k++)
			{
				if (spec + k >= 0 && spec + k < 12 && specTpages[src][spec + k] == set)
					return 1;
			}
		}
	}

	return 0;
}

// JERICHO (D3): pin(s) at texture_pages[idx] were just given back. Car draw is indirect
// (CAR_TPAGE_OF reads texture_pages[] at draw time), so the entry must not keep naming the
// freed pool page or rectangle:
//  - no pin left on the index: point it at the checker fallback, the same dummy InitTexture
//    gives an index nothing filled;
//  - a pin still shares the index (only when the free index window ran out): the entry may
//    hold the freed pin's page (last writer), so make the survivor upload again - its pool
//    page is given back (CarImportPin takes a page and re-uploads, keeping its CLUT band),
//    or its world slot is marked not loaded.
// An index the HOST draws with is left alone: it is not the import's to reset.
static void CarPinIndexFreed(int idx)
{
	int p, j, shared = 0;

	if (idx < 0 || idx >= JER_TPAGE_SLOTS)
		return;

	for (p = 0; p < sPinCount; p++)
	{
		if (sPinIndex[p] != idx)
			continue;

		shared++;

		if (sPinPool[p] >= 0)
		{
			JerLowerPoolPageFree(sPinPool[p]);
			sPinPool[p] = -1;
		}
		else if (sPinTexSlot[p] >= 0)
		{
			tpageloaded[idx] = 0;
		}
	}

	if (shared > 0)
	{
		printInfo("cross-city: index %d was shared - %d remaining pin(s) re-upload their page\n", idx, shared);
		return;
	}

	if (HostUsesTPage(idx))
		return;

	texture_pages[idx] = (sJerCheckerTpage != 0) ? sJerCheckerTpage : GetTPage(0, 0, 960, 0);

	for (j = 0; j < 32; j++)
		texture_cluts[idx][j] = (sJerCheckerClut != 0) ? sJerCheckerClut : GetClut(960, 16);
}

// JERICHO cross-city UNLOAD, for ONE slot: give back what ONLY that slot holds, so it can be
// used again (a peer leaving, or a player replacing their car).
//
// "Only" is the whole point (#12). A pinned page, its CLUT band and its baked index can be
// shared: two imported cars of one city name the same sets, and the loader pins each set once.
// So the slot is taken out of each pin's OWNERS, and a pin is given back only when no owner is
// left; a set's remap/reservation is given back only when no remaining pin pages it in and no
// other imported slot's model names it. Freeing unconditionally (the old behaviour) dropped
// pages and indices another car was still drawing with.
//
// The caller decides WHETHER to release (the module's release routine: nobody names the car
// and nothing is driving the slot - carhacks/net.c, chkNetReleaseSlotIfUnused). This is the
// HOW, and it is safe on its own terms: nothing still in use is given back.
//
// Order matters: owners first (the pins say which sets the slot had), then the remap (needs
// the remaining pins), then the slot's own set list and the geometry.
//
// TODO(#14 follow-up): NOT given back here - a guest CITY's palette table (cars.c, taken from
// the same lower-pool watermark when that city is read in) and its civ_clut block. Both are per
// CITY, not per slot, so no single slot's release may free them; they stay until the level goes.
// The "cross-city: pool" line of CarSlotResReport prints the watermark, so the growth is visible.
// Level-built geometry is likewise only un-pointed (JerReleaseCarGeometry), not compacted.
int JerReleaseCarSlot(int slot)
{
	int sets[CAR_PIN_MAX + CAR_DROP_MAX];
	int setCities[CAR_PIN_MAX + CAR_DROP_MAX];	// D3: the city of each - a set number is per city
	int idxs[CAR_PIN_MAX];
	int rows[CAR_PIN_MAX];
	int freed[CAR_PIN_MAX];
	int i, k, f, nfreed, nsets = 0, nrows = 0, nidxs = 0, released = 0;
	int shared = 0, pages = 0, bandRows = 0, indices = 0;
	int restoreSlots[TPAGE_SLOTS];
	int nrestore = 0;

	if (slot < 0 || slot >= MAX_CAR_RESIDENT_MODELS)
		return 0;

	/* 1. the slot's pins: drop its ownership; give back a pin no car owns any more (from the
	 * last index down, so a removal does not move the next one) */
	nfreed = CarPinDropOwner(sPinOwners, sPinCount, slot, freed, CAR_PIN_MAX, &shared);

	for (f = nfreed - 1; f >= 0; f--)
	{
		i = freed[f];

		if (sPinPool[i] >= 0)
		{
			JerLowerPoolPageFree(sPinPool[i]);
			sPinPagesReclaimed++;
			pages++;
		}

		/* a world-slot pin (pool was full): drop the claim now. The pixels and the
		 * slot id stay wrong until WorldRestoreSlotsAfterRelease re-reads the level
		 * page (resident) or asks the spool again (streamed). Clearing the claim
		 * alone left the car's texture on the building. */
		if (sPinTexSlot[i] >= 0 && sPinTexSlot[i] < TPAGE_SLOTS && tpageslots[sPinTexSlot[i]] == sPinIndex[i])
		{
			sCarPageClaimFrame[sPinTexSlot[i]] = 0;

			if (nrestore < TPAGE_SLOTS)
				restoreSlots[nrestore++] = sPinTexSlot[i];
		}

		if (sPinClutY[i] >= 0 && sPinClutRows[i] > 0)
		{
			JerClutLedgerGive(&sPinClutFree, sPinClutY[i], sPinClutRows[i]);
			sPinClutReclaimed += sPinClutRows[i];
			bandRows += sPinClutRows[i];
		}

		if (sPinPool[i] >= 0 || sPinTexSlot[i] >= 0)
		{
			int row = CarPinCivRow(i);

			if (row >= 0 && nrows < CAR_PIN_MAX)
				rows[nrows++] = row;
		}

		if (nsets < CAR_PIN_MAX + CAR_DROP_MAX)
		{
			setCities[nsets] = sPinCity[i];
			sets[nsets++] = sPinSet[i];
		}

		if (nidxs < CAR_PIN_MAX)
			idxs[nidxs++] = sPinIndex[i];

		released++;
		CarPinRemoveAt(i);
	}

	/* D3: the freed pins' indices must not keep naming the pages just given back */
	for (f = 0; f < nidxs; f++)
		CarPinIndexFreed(idxs[f]);

	/* ...and the sets it had DROPPED (table full): same rule */
	nfreed = CarPinDropOwner(sPinDroppedOwners, sPinDroppedKept, slot, freed, CAR_DROP_MAX, NULL);

	for (f = nfreed - 1; f >= 0; f--)
	{
		int n = sPinDroppedKept;

		i = freed[f];

		if (nsets < CAR_PIN_MAX + CAR_DROP_MAX)
		{
			setCities[nsets] = sPinDroppedCity[i];
			sets[nsets++] = sPinDroppedSet[i];
		}

		CarPinArrayRemove(sPinDroppedSet, n, i);
		CarPinArrayRemove(sPinDroppedCity, n, i);
		CarPinArrayRemove(sPinDroppedOwners, n, i);
		sPinDroppedKept = n - 1;
	}

	/* 2. the baked index each of those sets was given (and its reservation, which exists
	 * precisely so the next import does not take the same index) - only once nothing left
	 * uses it: no remaining pin of THAT city (the remap is keyed by (city, set) - D3), no
	 * remaining dropped set, no other imported model of that city naming it */
	for (i = 0; i < nsets; i++)
	{
		int r, found = 0, other = CarSetNamedByOtherImport(sets[i], setCities[i], slot);

		for (k = 0; k < sPinDroppedKept && !other; k++)
		{
			if (sPinDroppedSet[k] == sets[i] && sPinDroppedCity[k] == setCities[i])
				other = 1;
		}

		if (!CarRemapReleasable(sets[i], setCities[i], sPinSet, sPinCity, sPinCount, other))
			continue;

		for (r = 0; r < sRemapCount; r++)
		{
			if (sRemapFrom[r] != sets[i] || sRemapCity[r] != setCities[i])
				continue;

			found = 1;
			sIndexCity[sRemapTo[r]] = 0;

			CarRemapDropAt(r);	/* also drops the reservation this set's index holds */
			indices++;
			released++;
			break;
		}

		/* D3: a set the city kept its own number for - free that number for another city,
		 * once no pin is left on it */
		if (!found && sets[i] >= 0 && sets[i] < 128 && sIndexCity[sets[i]] == setCities[i] + 1)
		{
			for (k = 0; k < sPinCount; k++)
			{
				if (sPinIndex[k] == sets[i])
					break;
			}

			if (k == sPinCount)
				sIndexCity[sets[i]] = 0;
		}
	}

	/* 3. a civ_clut row the removed pages re-pointed may be shared by a page that stays
	 * (same city, same row): point it back at a page that is still there */
	for (i = 0; i < sPinCount && nrows > 0; i++)
	{
		int row, j;

		if (sPinPool[i] < 0 && sPinTexSlot[i] < 0)
			continue;		/* not placed: CarImportPin points the row when it is */

		row = CarPinCivRow(i);

		if (row < 0)
			continue;

		for (k = 0; k < nrows; k++)
		{
			if (rows[k] != row)
				continue;

			for (j = 0; j < 32; j++)
				civ_clut[row][j][0] = texture_cluts[sPinIndex[i]][j];

			break;
		}
	}

	/* 4. the slot's own set list (the next model built here starts empty: nothing called
	 * CarModelSetsClear before, so a reused slot accumulated every car it ever held), the
	 * geometry, and the manifest entry that described it */
	CarModelSetsClear(slot);

	if (JerReleaseCarGeometry(slot))
		released++;

	sCarSlotRes[slot].used = 0;
	sCarSlotRes[slot].city = -1;
	sCarSlotRes[slot].pins = 0;
	sCarSlotRes[slot].poolPages = 0;
	sCarSlotRes[slot].clutRowBase = -1;
	sCarSlotRes[slot].clutRows = 0;
	sCarSlotRes[slot].geometryBytes = 0;

	/* 5. the guest (city, set) palette rows this car's model was the last live user of.
	 * The set list is now empty, so none of them is counted against it. Without this the
	 * row dictionary only ever grew and cycling across cities exhausted the 24-row pool. */
	{
		int reclaimed = CarImportReclaimRows();

		if (reclaimed > 0)
			printInfo("cross-city: reclaimed %d palette row(s) after releasing slot %d - their contents and upload flags are cleared, so the next (city,set) that takes a row re-uploads it; per-city wheel CLUT ids stay cached (their VRAM rows are in the lower pool's write-once cursor region)\n",
				reclaimed, slot);
	}

	if (released > 0 || shared > 0)
		printInfo("cross-city: released slot %d - %d pool page(s), %d CLUT row(s), %d baked index(es) given back; %d page(s) kept (another car still names them)\n",
			slot, pages, bandRows, indices, shared);

	if (nrestore > 0)
		WorldRestoreSlotsAfterRelease(restoreSlots, nrestore);

	return released;
}

// JERICHO cross-city UNLOAD, everything: the state a level installs, given back while there is
// NO level -- the frontend, after leaving a session. CarImportResetState covers the pins, the
// remap, the reservations and the pool, but NOT the two things that are per CITY: the parsed
// page lists and the deferred palette lumps (pointers INTO the import buffer). Those are
// exactly the state that outlives a level, and reading them with no map loaded is the reported
// access violation when a player leaves and rejoins with a car from another city.
/* JERICHO: forget ONE city's cross-city state when its last live car goes. The caller
 * (models.c) has already proved no resident slot names it, and gives the import buffer
 * back immediately after this - so every pointer into that buffer must go here: the parsed
 * page lists, the deferred palette lump and the pin-dropped records. The palette rows,
 * wheel CLUT ids and lower-pool CLUT band are cars.c's; it releases them in one place. */
void CarImportForgetCity(int city)
{
	int i;

	if (city < 0 || city >= CITY_COUNT)
		return;

	gCarImportPerms[city].count = 0;
	gCarImportSpecs[city].count = 0;
	gCarImportTexParsed[city] = 0;

	/* A dropped pin's set/city are the only records left pointing at this city's page
	 * list. Remove them as a group; the parallel-array helper keeps them aligned. */
	for (i = 0; i < sPinDroppedKept; )
	{
		int n = sPinDroppedKept;

		if (sPinDroppedCity[i] != city)
		{
			i++;
			continue;
		}

		CarPinArrayRemove(sPinDroppedSet, n, i);
		CarPinArrayRemove(sPinDroppedCity, n, i);
		CarPinArrayRemove(sPinDroppedOwners, n, i);
		sPinDroppedKept = n - 1;
	}

	/* JERICHO: give back the page INDICES this city held. The per-slot release frees an
	 * index only when nothing else names it; a city whose last car went by another route
	 * (menu swap, failed build, hot-load that never placed) kept its remap entries and
	 * sIndexCity claims for good. The 18-index pool (110..127) filled and later cars logged
	 * "no free import index" and drew host pages (refused cars, wrong textures). The caller
	 * has proved no resident slot names the city, so each claim is dead unless a pin still
	 * draws from that index. */
	for (i = 0; i < sRemapCount; )
	{
		int to = sRemapTo[i], k, pinned = 0;

		for (k = 0; k < sPinCount; k++)
		{
			if (sPinIndex[k] == to)
				pinned = 1;
		}

		if (sRemapCity[i] != city || pinned)
		{
			i++;
			continue;
		}

		if (to >= 0 && to < JER_TPAGE_SLOTS && sIndexCity[to] == city + 1)
			sIndexCity[to] = 0;

		CarRemapDropAt(i);
	}

	memset(sNoIndexLogged[city], 0, sizeof(sNoIndexLogged[city]));

	for (i = 0; i < JER_TPAGE_SLOTS; i++)
	{
		int k, pinned = 0;

		if (sIndexCity[i] != city + 1)
			continue;

		for (k = 0; k < sPinCount; k++)
		{
			if (sPinIndex[k] == i)
				pinned = 1;
		}

		if (!pinned)
			sIndexCity[i] = 0;
	}

	CarImportForgetCityPalette(city);

	printInfo("cross-city: %s city state forgotten - page lists, deferred palette lump, pin-dropped records and palette rows released; reloadable on demand\n",
		LevelNames[city]);
}

void JerReleaseAllCrossCity(void)
{
	int slot, city;
	JerPedImportReset();

	for (slot = 0; slot < MAX_CAR_RESIDENT_MODELS; slot++)
	{
		if (sCarSlotRes[slot].used)
			JerReleaseCarSlot(slot);
	}

	CarImportResetState();

	/* the per-city state CarImportResetState does not know about */
	CarImportPaletteReset();

	for (city = 0; city < CITY_COUNT; city++)
	{
		gCarImportPerms[city].count = 0;
		gCarImportSpecs[city].count = 0;
		gCarImportTexParsed[city] = 0;
	}

	JerReleaseCarImport();

	printInfo("cross-city: released everything - no map is loaded, so nothing cross-city is held\n");
}

void CarImportResetState(void)
{
	int i;

	sPinCount = 0;

	/* the manifest describes what was placed, so it goes with the placement state */
	memset(sCarSlotRes, 0, sizeof(sCarSlotRes));
	sRemapCount = 0;
	sReservedCount = 0;

	memset(sIndexCity, 0, sizeof(sIndexCity));	/* D3: no import index is held by any city */
	memset(sNoIndexLogged, 0, sizeof(sNoIndexLogged));

	sPinEvictions = 0;
	sPinUnusedTakes = 0;
	sPinReloads = 0;

	// JERICHO: the bottom-half pool is per LEVEL. Its pages and CLUT rows are handed out
	// by the pins above, so a new level must start with all of them free, or the lower half pool
	// would fill up across a session and quietly push later imports back into the base
	// half (or refuse them).
	JerLowerPoolReset();

	// ...and the checker fallback is re-uploaded right after the reset, so it always
	// owns pool page 0 + the first CLUT row before any import pin takes a page.
	JerUploadCheckerFallback();

	// JERICHO: the guest palette blocks are per level too - a city keeps the block it
	// was handed for the whole level (see CarImportCityBand), so a new level starts
	// with every block free again.
	CarImportCityBandReset();

	// JERICHO: the palette upload's own lifecycle. These were never cleared, so the upload
	// ran once per PROCESS rather than once per level: a second level kept sPalDone set,
	// never re-uploaded, and dereferenced the previous level's deferred lumps. The
	// counters were the same - they accumulated across levels and read as churn.
	sPalDone = 0;
	memset(sPalRowsDone, 0, sizeof(sPalRowsDone));
	sPalUploaded = 0;
	sPinDropped = 0;
	sPinDroppedKept = 0;		// the recorded subsets (and their cities) go with it
	sPinRowLeaks = 0;
	sPinBandSafe = 0;
	CarImportPaletteReset();

	for (i = 0; i < 19; i++)
		sCarPageClaimFrame[i] = 0;

	sCarPageGiveBacks = 0;

	for (i = 0; i < MAX_CAR_RESIDENT_MODELS; i++)
		sModelSetCount[i] = 0;

	// JERICHO: the CLUT bands and their free list go with the pool they live in.
	CarClutFreeReset(&sPinClutFree);
	sPinClutStarted = 0;
	sPinClutReused = 0;
	sPinClutReclaimed = 0;
	sPinPagesReclaimed = 0;
}

void LoadImportedTPages(void)
{
	int city = GetCarImportCity();
	int base = GetCarImportPageBaseForCity(city);
	int sets[64];
	int setMask[64];		// WHICH resident slots ask for it (bitmask): the manifest is per
					// slot, and a set two cars name is owned by both (a release of one
					// must not free the page the other draws with)
	int setCity[64];		// WHICH city each set belongs to: a page list is per city, and
					// the same set number means a different page in another
	int pref[64];		// preferred slot per set: the rectangle the replaced car used, or -1
	int nsets = 0;
	int i, j;
	int wc, wk, model;

	// (placement moved to draw time - see CarImportPin/CarPageFindSlot - so the load
	// no longer tracks slots, positions or CLUT rows)

	// JERICHO-DIAG: what the walk actually sees, one line per resident slot. Local
	// slots are the control - their cars render textured today, so if the walk finds
	// no sets for THOSE, the walk is wrong rather than the import being absent.
	// Runs before the no-import early-out on purpose, so a stock level gives the
	// control in a single run.
	for (i = 0; i < MAX_CAR_RESIDENT_MODELS; i++)
	{
		MODEL* m = gCarCleanModelPtr[i];

		if (m == NULL)
		{
			printInfo("cross-city: scan slot %d: no model (src=%d)\n", i, GetCarModelSourceCity(i));
			continue;
		}

		{
			char* pb = GET_MODEL_DATA(char, m, poly_block);
			int found[64];
			int n, k;

			// Run the SAME walk the import uses, on every slot including local ones.
			// A local model that renders textured must yield sets here; if it does
			// not, the walk is what is broken, not the import.
			n = CollectModelSets(m, found, 0, 64);

			printInfo("cross-city: scan slot %d: model=%p polys=%d polyblock=%p src=%d -> %d set(s):",
				i, (void*)m, m->num_polys, (void*)pb, GetCarModelSourceCity(i), n);

			for (k = 0; k < n && k < 12; k++)
				printInfo(" %d", found[k]);

			printInfo("   [bytes %02x %02x %02x %02x]\n",
				(u_char)pb[0], (u_char)pb[1], (u_char)pb[2], (u_char)pb[3]);

			// JERICHO-DIAG: the RAW structure, so the real encoding can be read off
			// instead of assumed. First 40 bytes, then the first 10 polygons as the walk
			// sees them - type byte, the step PolySizes gives it, and the running total.
			// If the total runs past the model's own data the advance is wrong, and the
			// pattern of type bytes says what the mask should have been.
			if (i == 0 && pb != NULL && m->num_polys > 0)
			{
				int total = 0;

				printInfo("cross-city:   raw:");
				for (k = 0; k < 40; k++)
					printInfo(" %02x", (u_char)pb[k]);
				printInfo("\n");

				printInfo("cross-city:   walk:");
				for (k = 0; k < 10; k++)
				{
					int step = PolySizes[(u_char)(pb[total] & 0x1f)];
					printInfo(" [%d:t=%02x step=%d]", k, (u_char)pb[total], step);
					total += step;
				}
				printInfo("  -> 10 polys span %d bytes; block end guess %d\n", total, sizeof(void*) * 0);
			}
		}
	}

	if (city < 0 || base < 0)
		return;

	// Which sets to bring across: the ENGINE'S OWN ANSWER, not a guess.
	//
	// The engine never scans polygons to decide this. For its own cars it loads the
	// whole carTpages list for the level - six civilian sets - and for a special
	// body it takes that body's two entries out of specTpages. Do exactly the same
	// for the source city, which is what makes a cross-city vehicle load like the
	// city's own vehicles do.
	//
	// The polygon walk (CollectModelSets) is no longer a source of truth: run against
	// LOCAL models, whose cars render textured, it reported sets that do not exist in
	// that city (12 and 255 against Havana's {10,20,35,36,37,38,39,51}), so it
	// misreads the layout. It survives only as the diagnostic that shows this.
	for (i = 0; i < MAX_CAR_RESIDENT_MODELS; i++)
	{
		int src = GetCarModelSourceCity(i);
		int body, k;

		if (src < 0)
			continue;

		body = residentCarModels[i];

		if (body > 5)
		{
			// Special body: its own two pages, taken the same way LoadPermanentTPages
			// takes them for the host level's special car.
			int spec = (body - 8) * 2;

			for (k = 0; k < 2; k++)
			{
				int set = (spec + k >= 0 && spec + k < 12) ? specTpages[src][spec + k] : 0;

				int at = (set != 0) ? SetIndexInCityList(sets, setCity, nsets, set, src) : -1;

				if (at >= 0)
					setMask[at] |= CarPinOwnerBit(i);	// taken already: this car owns it too
				else if (set != 0 && nsets < 64)
				{
					// This page replaces the host's special car's OWN rectangle, so nothing has
					// to be evicted for it. Picking a mere free slot instead is what put
					// imported textures onto rectangles buildings were using. `specialSlot` is
					// the runtime TEXTURE slot the host special pages were loaded into - not
					// SPECIAL_CAR_SLOT, which is a resident-MODEL index (7) and lands on the
					// level's permanent pages.
					pref[nsets] = (specialSlot + k < 19) ? (specialSlot + k) : -1;
					setCity[nsets] = src;
					setMask[nsets] = CarPinOwnerBit(i);
					sets[nsets++] = set;
				}
			}

			// ...AND the sets the model's own polygons name, on top of the body's two.
			//
			// A special body's polys can name more than its specTpages pair: measured on
			// an imported body, 48 of 254 polys carried tpage indices that were NOT the
			// body's two - they resolved to the HOST's pages (704,0) and (640,0) - because
			// those polys name small set numbers the source city resolves through its own
			// tables. Taking them here means every poly the model paints with gets an
			// imported page instead of a host one, which is what the loud line below
			// reports when it still cannot.
			{
				int count = CarModelSetCount(i);
				int own = 0;

				for (k = 0; k < count; k++)
				{
					int set = CarModelSet(i, k);
					int at = (set != 0) ? SetIndexInCityList(sets, setCity, nsets, set, src) : -1;

					if (at >= 0)
						setMask[at] |= CarPinOwnerBit(i);
					else if (set != 0 && nsets < 64)
					{
						pref[nsets] = -1;	// no natural rectangle: a spare slot, as for civilians
						setCity[nsets] = src;
						setMask[nsets] = CarPinOwnerBit(i);
						sets[nsets++] = set;
						own++;
					}
				}

				if (count > 0)
					printInfo("cross-city:   special body %d (slot %d) names %d set(s) of its own; %d beyond its two spec pages\n",
						body, i, count, own);
			}
		}
		else
		{
			// Civilian body: only the sets THIS model's own polygons name, collected by
			// buildNewCarFromModel as it walked them. Pulling the whole carTpages list (6
			// sets) asked for 6 pages where the level leaves 5, so one stayed unplaced -
			// and an unplaced page leaves texture_pages/texture_cluts at the DUMMY,
			// which sits inside a live page, so the car showed another page's pixels.
			int count = CarModelSetCount(i);
			int useTable = 0;

			if (count <= 0)
			{
				// Walk found nothing (or the model was not built yet): keep the old
				// whole-list behaviour rather than import nothing at all.
				count = 6;
				useTable = 1;
			}

			for (k = 0; k < count; k++)
			{
				int set = useTable ? carTpages[src][k] : CarModelSet(i, k);
				int at = (set != 0) ? SetIndexInCityList(sets, setCity, nsets, set, src) : -1;

				if (at >= 0)
					setMask[at] |= CarPinOwnerBit(i);
				else if (set != 0 && nsets < 64)
				{
					pref[nsets] = -1;	// civilian body: no single natural rectangle, so the
										// level's spare slots are used as before
					setCity[nsets] = src;
					setMask[nsets] = CarPinOwnerBit(i);
					sets[nsets++] = set;
				}
			}
		}
	}

	// JERICHO: an imported city's wheel models are NOT in a resident slot, so the
	// walk above cannot see their pages. Register them against the slots that
	// would draw them (every resident slot sourced from that city), so the pin /
	// release bookkeeping is the same as for a car page.
	for (wc = 0; wc < CITY_COUNT; wc++)
	{
		int owners = 0;

		for (i = 0; i < MAX_CAR_RESIDENT_MODELS; i++)
		{
			if (GetCarModelSourceCity(i) == wc)
				owners |= CarPinOwnerBit(i);
		}

		if (owners == 0)
			continue;

		for (wk = 0; wk < CAR_IMPORT_WHEEL_VARIANTS; wk++)
		{
			unsigned char found[64];
			int n = 0, k;
			int warned = 0;

			/* JERICHO: ask EVERY model this bank carries, not only the one
			 * resident in a slot now. A car bank may hold several cars and the
			 * player can switch between them without reloading the level; a
			 * wheel page planned only for the model selected at load is never
			 * pinned or given a CLUT when another car is chosen, so its wheels
			 * fall back to the body page's CLUT. Models the v2 segment does not
			 * name return the bank default, so a v1 bank is unchanged. */
			for (model = 0; model < CAR_IMPORT_MODEL_SLOTS; model++)
			{
				unsigned char one[8];
				int got, m;

				got = GetCarImportWheelSetsFor(wc, model, wk, one, 8);

				for (m = 0; m < got; m++)
				{
					int dup = 0, d;

					for (d = 0; d < n; d++)
						if (found[d] == one[m])
							dup = 1;

					if (dup)
						continue;

					if (n >= (int)sizeof(found))
					{
						if (!warned)
						{
							printWarning("cross-city: %s has more wheel sets than the pin plan can hold; further sets are not planned\n",
								LevelNames[wc]);
							warned = 1;
						}
						break;
					}

					found[n++] = one[m];
				}
			}

			for (k = 0; k < n; k++)
			{
				int set = found[k];
				int at = -1;

				if (set == 0)
					continue;

				for (j = 0; j < nsets; j++)
				{
					if (sets[j] == set && setCity[j] == wc)
					{
						at = j;
						break;
					}
				}

				if (at >= 0)
				{
					setMask[at] |= owners;
				}
				else if (nsets < 64)
				{
					pref[nsets] = -1;
					setCity[nsets] = wc;
					setMask[nsets] = owners;
					sets[nsets++] = set;
				}
				else
				{
					printWarning("cross-city: %s wheel set %d is not planned - the 64-set pin plan is full\n",
						LevelNames[wc], set);
				}
			}
		}
	}

	printInfo("cross-city: %s - %d set(s) wanted from carTpages/specTpages/wheels\n", LevelNames[city], nsets);

	// Each set goes into a slot the level left FREE, at that slot's own already
	// assigned position - and now at DRAW time rather than load time: the load only
	// records what each imported car needs (CarPinRecord), and CarImportPin pages it in
	// before the cars are drawn, evicting a world slot if none is free. So nothing of
	// the level's moves: not a page position, not a CLUT row, not the tpage/clutpos
	// cursors. Walking those cursors is what corrupted walls and car colours before.

	for (i = 0; i < nsets; i++)
	{
		int set = sets[i];
		int sc = setCity[i];		// THIS set's city: its page list is THAT city's
		int dstSet = set;
		int offset = 0;
		int size = 0;
		int npalettes;
		char* buf;

		// Every entry is unique by (set, city) - the car and wheel loops use
		// SetIndexInCityList - so this walk must NOT skip a set number that an earlier
		// city already contributed: MIAMI set 1 and NEWYORK set 1 are different pages.
		if (set == 0)
			continue;

		// JERICHO-DIAG: every candidate, before any guard can hide it - which slot it
		// would take, the position that slot resolves to, and whether the host owns
		// the set. This is what tells a genuine capacity wall from a bogus refusal.
		printInfo("cross-city: candidate %s set %d hostOwns=%d (%s)\n",
			LevelNames[sc], set, HostUsesTPage(set) ? 1 : 0, HostUseReason(set));

		// The host city keeps its own meaning for a set number: a set index holds one
		// meaning at a time. So a set the level already resolved goes to a free index and
		// the car's polys are translated onto it (CarSetRemap, applied in
		// buildNewCarFromModel as the polys are converted). Without this the part kept the
		// host's texture.
		//
		// The decision is NOT made here: CarImportDstSet owns it, and the build already
		// called it - so the index the polys were baked with is the index filled below.
		// Making the choice twice is what left a special body's third set baked as the
		// host's index while the pin filled a different one.
		dstSet = CarImportPinDstSet(set, sc);

		if (CarImportPinIsHostSet(set, dstSet))
		{
			printInfo("carimport: %s set %d refused - host reserved (%s) and no import index; the host page is kept\n",
				LevelNames[sc], set, HostUseReason(set));
			continue;
		}

		if (dstSet != set)
		{
			// CarImportDstSet allocated and recorded it at build time; nothing to record here.
			printInfo("cross-city: %s set %d -> index %d, taken from the build-time remap (the car's polys already point at it)\n",
				LevelNames[sc], set, dstSet);
		}
		else
		{
			printInfo("cross-city: %s set %d keeps its own index (the level never resolved it)\n",
				LevelNames[sc], set);
		}



		// locate it in THAT city's page list
		for (j = 0; j < gCarImportPerms[sc].count; j++)
		{
			if (gCarImportPerms[sc].set[j] == set)
			{
				size = gCarImportPerms[sc].bytes[j];
				break;
			}

			offset += (gCarImportPerms[sc].bytes[j] + CDSECTOR_SIZE - 1) & -CDSECTOR_SIZE;
		}

		// Not among the permanent pages? Then it may be a SPECIAL page - and those are
		// exactly what a special body needs: carTpages gives a civilian car six sets,
		// but a special body takes its own two out of specTpages. Their data follows
		// the perm block in the file, each entry sector-aligned, so the walk simply
		// continues where the perm block ends. Without this the player's imported car
		// loaded no textures at all: 'set 77 -> slot 14' twice, nothing uploaded,
		// because 77/78 are in the spec list and the search never looked there.
		if (size <= 8 && gCarImportSpecs[sc].count > 0)
		{
			int specOffset = 0;

			for (j = 0; j < gCarImportPerms[sc].count; j++)
				specOffset += (gCarImportPerms[sc].bytes[j] + CDSECTOR_SIZE - 1) & -CDSECTOR_SIZE;

			for (j = 0; j < gCarImportSpecs[sc].count; j++)
			{
				if (gCarImportSpecs[sc].set[j] == set)
				{
					size = gCarImportSpecs[sc].bytes[j];
					offset = specOffset;
					break;
				}

				specOffset += (gCarImportSpecs[sc].bytes[j] + CDSECTOR_SIZE - 1) & -CDSECTOR_SIZE;
			}
		}

		if (size <= 8)
		{
			printInfo("cross-city: %s set %d is not in its page list - skipped\n", LevelNames[sc], set);
			continue;
		}

		buf = (char*)malloc(size);

		// The page's bytes come from THIS set's city, so neither the file nor the page
		// base may come from the level-wide singleton.
		if (buf == NULL || !ReadCarImportFileForCity(sc, GetCarImportPageBaseForCity(sc) + offset, buf, size))
		{
			printInfo("cross-city: %s set %d could not be read (%d bytes) - skipped\n", LevelNames[sc], set, size);

			if (buf)
				free(buf);

			continue;
		}

		// An entry starts with its CLUT-row count; anything outside the 32 rows
		// texture_cluts can hold means a bad offset, and uploading it would smear VRAM.
		// So the bytes are read here to VALIDATE the entry only: placement happens at
		// draw time (CarImportPin), which is what frees the load from needing a spare
		// slot at all - and lets a page take a world slot back when there is none.
		npalettes = *(int*)buf;

		/* Reserve the wheel page's last CLUT row in the JERICHO half before the
		 * page buffer is released. A later page upload can take the page's own
		 * CLUT, but not this civ_clut row. */
		if (CarPageEntryFits(size, npalettes) && CarImportIsWheelSet(sc, set))
		{
			int tableRow = CarImportWheelPaletteRow(sc, npalettes);
			int hubRow = CarImportDeriveWheelPaletteRow(sc, set, (const unsigned char*)buf, size, 1);
			int tyreRow = CarImportDeriveWheelPaletteRow(sc, set, (const unsigned char*)buf, size, 0);
			int wheelRow;
			int wheelClut;

			/* The measured table was taken from the hubcap sprite; it stays the
			 * fallback for both when a sprite's row cannot be derived. */
			if (hubRow < 0)
				hubRow = tableRow;

			wheelRow = (tyreRow >= 0) ? tyreRow : hubRow;

			printInfo("cross-city: %s wheel palette source rows tyre %d, hubcap %d of %d (%s; table row %d)\n",
				LevelNames[sc], wheelRow, hubRow, npalettes,
				tyreRow >= 0 ? "derived from the sprites" : "table", tableRow);

			if (hubRow != wheelRow)
			{
				int hubClut = CarImportReserveWheelPalette(sc, set, 1,
					(const unsigned char*)buf + 4 + hubRow * 32);

				if (hubClut != 0)
					CarImportSetWheelPaletteClut(sc, set, hubClut, 1);
			}

			wheelClut = CarImportReserveWheelPalette(sc, set, 0,
				(const unsigned char*)buf + 4 + wheelRow * 32);

			if (wheelClut != 0)
			{
				CarImportSetWheelPaletteClut(sc, set, wheelClut, 0);
				CarImportReserveDamagedWheelPalette(sc, set, (const unsigned char*)buf, size, wheelRow, hubRow);
				CarImportReserveFastWheelPalette(sc, set, (const unsigned char*)buf, size, wheelRow, hubRow);
			}

			// last, so a page carrying several wheel designs gives each its own row
			CarImportReserveRecordWheelPalettes(sc, set, (const unsigned char*)buf, size);
		}

		free(buf);

		if (!CarPageEntryFits(size, npalettes))
		{
			printInfo("cross-city: %s set %d looks corrupt (%d clut rows in %d bytes) - skipped\n", LevelNames[sc], set, npalettes, size);
			continue;
		}

		/* The WHLBOTH/hubcap palette is the last row on the source wheel page.
		 * Record it for the wheel structs that name this source set, so the
		 * renderer can use the hubcap row rather than the tyre row. */
		CarImportSetWheelPageCluts(sc, set, npalettes);

		CarPinRecord(set, dstSet, offset, size, pref[i], sc, setMask[i]);

		printInfo("cross-city: %s set %d -> index %d, %d bytes at +%d, %d clut rows (paged in at draw time, evicting the world if needed)\n",
			LevelNames[sc], set, dstSet, size, offset, npalettes);
	}

	/* The manifest (CAR_SLOT_RES): now that every slot's pins are recorded, say what
	 * each imported slot holds. This is the map a release needs -- nothing reads it for
	 * behaviour yet. */
	for (i = 0; i < MAX_CAR_RESIDENT_MODELS; i++)
	{
		int src = GetCarModelSourceCity(i);

		if (src >= 0)
			CarSlotResNote(i, src);
	}
}

// ---------------------------------------------------------------------------
// JERICHO VRAM accounting (measurement only - it changes no upload)
//
// The engine has no allocator and no free-space query: every upload is a hard-coded or
// slot-walk rectangle, and `NoTextureMemory` is only a lockout for when the page walk
// runs off `tpagepos[]` (texture.c:354-386). So "how much VRAM is left" was
// unanswerable - which is how a reserved region sits empty for years and how a
// CLUT-strip squeeze stays invisible. tools/vrammap.py is the offline version of this;
// this is the same answer, in the run.
//
// The dynamic claims (page slots, the level's CLUT column) are READ from the engine's
// own state - `slot_tpagepos[]` and `clutpos`, the same variables the uploads use - so
// they cannot drift from reality the way a hand-maintained list would. Only rectangles
// that are fixed no matter what a level loads are listed as constants.
// ---------------------------------------------------------------------------

#define VRAM_CELL	64							// accounting granularity: 64x64 texels
#define VRAM_COLS	(1024 / VRAM_CELL)
#define VRAM_ROWS	(JER_VRAM_TOTAL_ROWS / VRAM_CELL)	// 16: the whole 1024-row buffer, not just the top half
#define VRAM_CELL_KB	(VRAM_CELL * VRAM_CELL * 2 / 1024)	// 8 KiB

typedef struct
{
	const char *name;
	int x, y, w, h;
	const char *why;
} VRAM_FIXED;

static const VRAM_FIXED sVramFixed[] =
{
	{ "framebuffer A", 0,   0,   320, 256, "system.c:724-725 - a display buffer, not texture memory" },
	{ "framebuffer B", 0,   256, 320, 256, "system.c:724-725 - double buffered, so 320 KiB of the 1 MiB" },
	{ "sky",           320, 0,   128, 256, "sky.c:280-282 - two page widths" },
	{ "level font",    960, 466, 64,  46,  "pres.c:584-589" },
	{ "font clut",     976, 256, 16,  1,   "pres.c:550-553" },
	{ "map clut",      960, 256, 16,  1,   "texture.c:2074-2077" },
	{ "CD icon",       960, 433, 16,  32,  "spool.c:333-348" },
};

#define JERICHO_PAL_DIAG(_what) printInfo("cross-city: clut cursor after %s: y=%d (the level font image owns 466..511, cars.h)\n", _what, clutpos.y)

static void VramAccountReport(void)
{
	static unsigned char cells[VRAM_ROWS][VRAM_COLS];	// static: this is not a small stack
	int used = 0, texused = 0, freecells, i, x, y;
	int bw = 0, bh = 0, bx = 0, by = 0, best = 0;
	const int texcol = 320 / VRAM_CELL;			// the display buffers own x0..319

	memset(cells, 0, sizeof(cells));

// mark every cell a rectangle touches (rounded up: a partial cell is not free)
#define VRAM_MARK(px, py, pw, ph)												\
	do {																		\
		int _x0 = (px) / VRAM_CELL, _y0 = (py) / VRAM_CELL;						\
		int _x1 = ((px) + (pw) + VRAM_CELL - 1) / VRAM_CELL;					\
		int _y1 = ((py) + (ph) + VRAM_CELL - 1) / VRAM_CELL;					\
		for (y = _y0; y < _y1 && y < VRAM_ROWS; y++)							\
			for (x = _x0; x < _x1 && x < VRAM_COLS; x++)						\
				if (x >= 0 && y >= 0) cells[y][x] = 1;							\
	} while (0)

	// the page slots, read from the array the streamer itself uploads to
	for (i = 0; i < 19; i++)
		VRAM_MARK(slot_tpagepos[i].vx, slot_tpagepos[i].vy, 64, 256);

	// the CLUT column the level committed (its own cursor, rounded up to the cell)
	if (clutpos.y > 256)
		VRAM_MARK(960, 256, 64, clutpos.y - 256);

	for (i = 0; i < (int)(sizeof(sVramFixed) / sizeof(sVramFixed[0])); i++)
		VRAM_MARK(sVramFixed[i].x, sVramFixed[i].y, sVramFixed[i].w, sVramFixed[i].h);

	for (y = 0; y < VRAM_ROWS; y++)
		for (x = 0; x < VRAM_COLS; x++)
			if (cells[y][x])
			{
				used++;
				if (x >= texcol) texused++;		// inside the texture area (x320..1023)
			}

	freecells = VRAM_ROWS * VRAM_COLS - used;

	// the largest free rectangle INSIDE the texture area: whole-VRAM 'free' is always 0
	// here (the display buffers see to that), so the useful answer is the texture pool's
	{
		int r0, r1, c0, c1, r, c;

		for (r0 = 0; r0 < VRAM_ROWS; r0++)
			for (r1 = r0; r1 < VRAM_ROWS; r1++)
				for (c0 = texcol; c0 < VRAM_COLS; c0++)
					for (c1 = c0; c1 < VRAM_COLS; c1++)
					{
						int ok = 1;

						for (r = r0; r <= r1 && ok; r++)
							for (c = c0; c <= c1 && ok; c++)
								if (cells[r][c]) ok = 0;

						if (ok && (r1 - r0 + 1) * (c1 - c0 + 1) > best)
						{
							best = (r1 - r0 + 1) * (c1 - c0 + 1);
							bx = c0 * VRAM_CELL; by = r0 * VRAM_CELL;
							bw = (c1 - c0 + 1) * VRAM_CELL; bh = (r1 - r0 + 1) * VRAM_CELL;
						}
					}
	}

#undef VRAM_MARK

	// One line, because this is read in a log next to the page state. The texture area is
	// the half that can be argued about: the framebuffers are 320 KiB nobody can use.
	//
	// JERICHO: the CLUT column is reported against its SAFE area (rows 256..CD2_CLUT_SAFE_LAST),
	// not against the whole 256-row column. The area below CD2_CLUT_SAFE_LAST is the level
	// font image, so counting it as "free" is what let a 19-row overflow look like spare
	// room - the numbers said 84 free while the glyphs were being painted over. When the
	// layout does overflow, say by how much; that is the number to drive to zero.
	{
		int clutrows = (clutpos.y > CD2_CLUT_SAFE_FIRST) ? (clutpos.y - CD2_CLUT_SAFE_FIRST) : 0;
		int clutfree = CD2_CLUT_SAFE_LAST + 1 - clutpos.y;
		int clutover = -clutfree;

		if (clutfree < 0)
			clutfree = 0;

		printInfo("JERICHO-VRAM: texture used=%d/%d KiB (slots %d + clut %d + sky %d); clut strip %d rows used, %d safe free%s; vram free=%d KiB of %d; largest free in texture area=(%d,%d) %dx%d = %d KiB\n",
			texused * VRAM_CELL_KB, (VRAM_COLS - texcol) * VRAM_ROWS * VRAM_CELL_KB,
			19 * 32, 64 * 256 * 2 / 1024, 64,
			clutrows, clutfree,
			(clutover > 0) ? " - OVERFLOW into the level font" : ", no overflow",
			freecells * VRAM_CELL_KB, VRAM_ROWS * VRAM_COLS * VRAM_CELL_KB, bx, by, bw, bh, best * VRAM_CELL_KB);

		if (clutover > 0)
			printInfo("JERICHO-VRAM: WARNING - the CLUT column reaches y=%d, %d row(s) into the level font image (%d..511). See cars.h CD2_CLUT_SAFE_LAST and VRAM.md 6.\n",
				clutpos.y, clutover, CD2_CLUT_SAFE_LAST + 1);

		// JERICHO: the bottom-half pool, next to the top half's answer. Rows 512..1023 are
		// space no stock path addresses, so the whole budget is free until JERICHO content
		// claims it - this line is the "did anything land in the new half, and is it full?"
		// measurement.
		printInfo("JERICHO-VRAM: lower half pool rows %d..%d: pages %d used of %d (%d free), clut rows %d used (%d free)%s\n",
			JER_VRAM_HALF_Y, JER_VRAM_TOTAL_ROWS - 1,
			JerLowerPoolPagesUsed(), JerLowerPoolPagesUsed() + JerLowerPoolPagesFree(),
			JerLowerPoolPagesFree(),
			JerLowerPoolClutRowsUsed(), JerLowerPoolClutRowsFree(),
			(JerLowerPoolClutDropped() > 0) ? " - DROPPED asks" : "");

		JerClutLedgerReport();
		JerImportIndexReport();
	}

	// JERICHO: how many CLUT rows ONE streamed slot can need -- the max over the
	// level's own pages of (palettes / 4 + 1), which is exactly what SendTPage
	// writes into a slot's band (spool.c:495). The band reserves a flat 8 per slot;
	// this is the number that says whether it can reserve less (VRAM.md 6, option 1)
	// -- and whether 8 was ever enough.
	{
		int reserve = LevelClutRowsNeeded();
		int minRows = 0, ti;

		for (ti = 0; ti < tpage_amount; ti++)
		{
			int rows;

			if (tpage_texamts[ti] <= 0)
				continue;

			rows = tpage_texamts[ti] / 4 + 1;

			if (minRows == 0 || rows < minRows)
				minRows = rows;
		}

		printInfo("JERICHO-CLUT: the level's pages need %d..%d CLUT rows each; the streamed-slot band reserves %d\n",
			minRows, reserve, (reserve < 1) ? 8 : reserve);
	}
}

// JERICHO: the most CLUT rows ANY of the level's own pages needs -- i.e. the widest
// thing a streamed slot can be asked to hold. spool.c orders exactly
// (npalettes / 4 + 1) rows per slot, so reserving less than this lets one slot's
// CLUTs write over the next slot's. The band used to reserve a flat 8, which is one
// short for LASVEGAS (its own pages need 9) -- VRAM.md 6.
static int LevelClutRowsNeeded(void)
{
	int ti, rows, maxRows = 0;

	for (ti = 0; ti < tpage_amount; ti++)
	{
		if (tpage_texamts[ti] <= 0)
			continue;

		rows = tpage_texamts[ti] / 4 + 1;

		if (rows > maxRows)
			maxRows = rows;
	}

	return maxRows;
}

// [D] [T]
void LoadPermanentTPages(int *sector)
{
	int nsectors;
	char *tpagebuffer;
	int tloop, tset, i;
	int specmodel;
	int page1, page2;

	// init tpage and cluts
	MaxSpecCluts = 0;

	/* JERICHO: remember where these pages live in the level file before *sector
	 * advances. A reload reads the same span back. Not ready until the snapshot
	 * at the bottom of this function has the slot ids. */
	sWorldReloadReady = 0;
	sWorldDirtyLogged = 0;
	sWorldSlotTaken = 0;
	sWorldStreamPending = 0;
	sJerTookSlotMask = 0;		// a new level: nothing of ours is in its slots yet
	sWorldPageSector = (sector != NULL) ? *sector : -1;
	sWorldOrigCount = 0;

	// JERICHO-HOOK: read the imported city's page lists (no-op with no import) so
	// its car sets can be registered below.
	ParseImportedTextureInfo();

	// JERICHO: a set that never gets pinned reads these init-time dummy values, so make
	// the dummy the checker fallback when one was uploaded (a dropped/unplaced page, or a
	// car with no texture at all, then shows the checker instead of a live host page's pixels).
	for (tloop = 0; tloop < JER_TPAGE_SLOTS; tloop++)
		texture_pages[tloop] = (sJerCheckerTpage != 0) ? sJerCheckerTpage : GetTPage(0, 0, 960, 0);

	for (tloop = 0; tloop < JER_TPAGE_SLOTS; tloop++)
	{
		for (tset = 0; tset < 32; tset++)
			texture_cluts[tloop][tset] = (sJerCheckerClut != 0) ? sJerCheckerClut : GetClut(960, 16);
	}

	slotsused = 0;
	memset(tpageloaded, 0, sizeof(tpageloaded));

	clutpos.x = 960;
	clutpos.y = 256;
	clutpos.w = 16;
	clutpos.h = 1;

	mapclutpos.x = 960;
	mapclutpos.y = 256;
	mapclutpos.w = 16;
	mapclutpos.h = 1;

	tpage.x = tpagepos[0].x;
	tpage.y = tpagepos[0].y;
	tpage.w = 64;
	tpage.h = 256;

	IncrementClutNum(&clutpos);
	fontclutpos = clutpos;
	
	IncrementClutNum(&clutpos);
	sWorldClutBeforePal = clutpos;
	ProcessPalletLump(palette_lump, palette_lump_size);
	JERICHO_PAL_DIAG("host palettes");
	ProcessImportedPalette();	// JERICHO-HOOK: a cross-city import's own palettes
	JERICHO_PAL_DIAG("import palettes");

	load_civ_palettes(&clutpos);
	JERICHO_PAL_DIAG("load_civ_palettes");

	/* The permanent-page walk starts from these cursors. A reload replays it
	 * with copies, so the global cursors (and every CLUT allocated after this)
	 * stay where the rest of the session left them. */
	sWorldClutAtPages = clutpos;
	sWorldTpageAtPages = tpage;

	tpagebuffer = (char*)mallocptr;
	nsectors = 0;

	// JERICHO: state the invariant the slot table depends on, out loud. The loop below
	// writes ONE slot per permanent page and tpageslots holds TPAGE_SLOTS, so a level with
	// more would overrun it - silently, because the write is an index into a fixed array
	// two hundred lines from the bound. It has never happened (nperms is far below), and
	// saying so here means the next reader does not have to infer it from a loop bound.
	if (nperms > TPAGE_SLOTS)
		printInfo("JERICHO-WARN: level has %d permanent pages but tpageslots holds %d - the load will overrun the slot table\n", nperms, TPAGE_SLOTS);

	for (i = 0; i < nperms; i++)
		nsectors += (permlist[i].y + 2047) / CDSECTOR_SIZE;

	loadsectors(tpagebuffer, *sector, nsectors);

	*sector += nsectors;

	for (i = 0; i < nperms; i++)
	{
		int tp = permlist[i].x;

		update_slotinfo(tp, slotsused, &tpage);
		LoadTPageAndCluts(&tpage, &clutpos, tp, tpagebuffer);
		slotsused++;

		tpagebuffer += (permlist[i].y + 2047) & -CDSECTOR_SIZE;
	}

	// JERICHO-HOOK: the imported city's car texture sets are brought in later, by
	// LoadImportedTPages() from LoadGameLevel. They cannot go here: the models
	// have to exist before we can ask them which sets they paint with, and the .TIM
	// override pass after this rewrites every slot that is not 0xFF. Claims belong
	// after that, not before it.
	tpagebuffer = (char*)mallocptr;

	slot_clutpos[slotsused].vx = clutpos.x;
	slot_clutpos[slotsused].vy = clutpos.y;

	// init special slot texture
	specmodel = (residentCarModels[SPECIAL_CAR_SLOT] - 8) * 2;
	specialSlot = (short)slotsused;

	// get special slot tpage
	page1 = specTpages[GameLevel][specmodel];
	page2 = specTpages[GameLevel][specmodel + 1];

	carTpages[GameLevel][6] = page1;
	carTpages[GameLevel][7] = page2;
	sWorldSpecPage1 = page1;
	sWorldSpecPage2 = page2;

	if (nspecpages != 0)
	{
		int temp, clutsloaded;
		
		temp = 0;
		clutsloaded = 0;

		nsectors = 0;

		for (i = 0; i < nspecpages; i++)
			nsectors += (speclist[i].y + 2047) / CDSECTOR_SIZE;

		loadsectors(tpagebuffer, *sector, nsectors);

		*sector += nsectors;
		
		for (i = 0; i < nspecpages; i++)
		{
			int tp, npalettes;
			npalettes = *(int *)tpagebuffer;

			temp += npalettes;

			if ((i & 1) != 0)
			{
				if (temp > MaxSpecCluts)
					MaxSpecCluts = temp;

				temp = 0;
			}

			tp = speclist[i].x;

			// find a special car TPAGEs
			if (page1 == tp || page2 == tp)
			{
				update_slotinfo(tp, slotsused, &tpage);
				LoadTPageAndCluts(&tpage, &clutpos, tp, tpagebuffer);
				slotsused++;

				clutsloaded += npalettes;
			}

			tpagebuffer += (speclist[i].y + 2047) & -CDSECTOR_SIZE;
		}

		while (clutsloaded < MaxSpecCluts)
		{
			// JERICHO: stop at the last row above the level font image rather than
			// ticking the cursor into the glyphs (CD2_CLUT_SAFE_LAST, VRAM.md 6).
			if (clutpos.y >= CD2_CLUT_SAFE_LAST)
				break;

			IncrementClutNum(&clutpos);
			clutsloaded++;
		}
	}

	if (clutpos.x != 960) 
	{
		clutpos.x = 960;

		// JERICHO: same ceiling. The band below is clamped too, but a cursor already
		// sitting at the ceiling must not step into the level font.
		if (clutpos.y < CD2_CLUT_SAFE_LAST)
			clutpos.y++;
	}

	// init all slots
	// JERICHO: reserve what this level's widest page actually needs rather than a
	// flat 8 rows, and never past the last row above the level font image.
	int slotRows = LevelClutRowsNeeded();
	if (slotRows < 1)
		slotRows = 8;			// no page data at all: keep the historic reserve
	if (slotRows > CD2_CLUT_SAFE_LAST - clutpos.y + 1)
		slotRows = CD2_CLUT_SAFE_LAST - clutpos.y + 1;
	if (slotRows < 0)
		slotRows = 0;

	for (i = slotsused; i < 19; i++)
	{
		tpageslots[i] = 0xFF;

		slot_clutpos[i].vx = clutpos.x;
		slot_clutpos[i].vy = clutpos.y;

		slot_tpagepos[i].vx = tpage.x;
		slot_tpagepos[i].vy = tpage.y;

		IncrementTPageNum(&tpage);
		clutpos.y += slotRows;
	}
	JERICHO_PAL_DIAG("level slot walk (the level's own max rows per streamed slot)");

	// JERICHO-HOOK: the level's own page state, for the cross-city invariant. An
	// import must leave every one of these exactly as it is here - measured with an
	// import on and off, and compared. This line is what proves it.
	//
	// The civ_clut checksums are the same idea for the palette table
	// (u_short civ_clut[CIV_CLUT_ROWS][32][6], CIV_CLUT_ROWS 16 and the last eight rows
	// an import's - PALETTES.md §1): those rows hold the colours every car in the level
	// draws with, so an import must not disturb a single entry.
	//
	// TWO sums, deliberately. `civclut` covers rows 0..7 - the HOST's rows - and is the
	// number to compare ACROSS builds, because it has meant the same thing since it was
	// introduced (a stock run must print the same value before and after a change).
	// `civclut16` covers all CIV_CLUT_ROWS rows so the import bank is visible too, but it
	// is only comparable within one build: widening a hash changes its value without
	// anything being wrong. Skipping this split is how "the hash moved" nearly got read
	// as a regression.
	{
		unsigned int clutSum = 0;
		unsigned int clutSum16 = 0;

		for (i = 0; i < CIV_CLUT_ROWS * 32 * 6; i++)
		{
			if (i < 8 * 32 * 6)
				clutSum = clutSum * 31 + ((u_short*)civ_clut)[i];

			clutSum16 = clutSum16 * 31 + ((u_short*)civ_clut)[i];
		}

		printInfo("cross-city: level page state - slotsused=%d nperms=%d nspecpages=%d tpage=(%d,%d) clutpos=(%d,%d) civclut=%08x civclut16=%08x\n",
			slotsused, nperms, nspecpages, tpage.x, tpage.y, clutpos.x, clutpos.y, clutSum, clutSum16);
	}

	// JERICHO-HOOK: and where that left VRAM (measurement only). The fixed claims in the
	// table above are committed a little later in a level's life (sky, font, CD icon), so
	// they are counted here from their constants rather than waited for.
	VramAccountReport();

	/* JERICHO: the resident slots this load actually filled. Streamed slots
	 * (slotsused..18) change as the player drives, so they are not recorded;
	 * a reload asks the spool for the current area instead. */
	sWorldOrigCount = slotsused;

	if (sWorldOrigCount > TPAGE_SLOTS)
		sWorldOrigCount = TPAGE_SLOTS;

	for (i = 0; i < sWorldOrigCount; i++)
		sWorldOrigSet[i] = tpageslots[i];

	sWorldReloadReady = (permlist != NULL && sWorldPageSector >= 0 && (nperms > 0 || nspecpages > 0)) ? 1 : 0;
}

/* The same sector stride LoadPermanentTPages uses, so a reload walks the same bytes. */
static int WorldPageStride(int bytes)
{
	if (bytes < 0)
		return 0;

	return (bytes + (CDSECTOR_SIZE - 1)) & -CDSECTOR_SIZE;
}

static int WorldPageBlockBytes(void)
{
	int i, n = 0;

	if (permlist == NULL || nperms < 0)
		return 0;

	for (i = 0; i < nperms; i++)
		n += WorldPageStride(permlist[i].y);

	if (speclist != NULL && nspecpages > 0)
	{
		for (i = 0; i < nspecpages; i++)
			n += WorldPageStride(speclist[i].y);
	}

	return n;
}

static char* WorldReadPageBlock(int* outBytes)
{
	int bytes, sectors;
	char* buf;

	*outBytes = 0;
	bytes = WorldPageBlockBytes();

	if (bytes <= 0 || sWorldPageSector < 0)
		return NULL;

	buf = (char*)malloc((size_t)bytes);

	if (buf == NULL)
		return NULL;

	sectors = bytes / CDSECTOR_SIZE;

	if (sectors <= 0)
	{
		free(buf);
		return NULL;
	}

	loadsectors(buf, sWorldPageSector, sectors);
	*outBytes = bytes;
	return buf;
}

/* Advance the local cursors the way LoadTPageAndCluts would have, without writing.
 * Used when a rectangle is still an import's and must not be overwritten. */
static void WorldSkipPageAdvance(RECT16* page, RECT16* clut, char* entry)
{
	int npal = *(int*)entry;
	int i;

	if (npal < 0)
		npal = 0;

	if (npal > 32)
		npal = 32;

	for (i = 0; i < npal; i++)
		IncrementClutNum(clut);

	IncrementTPageNum(page);
}

static int WorldUploadResidentEntry(RECT16* page, RECT16* clut, int slot, int set, char* entry)
{
	if (slot < 0 || slot >= TPAGE_SLOTS)
	{
		WorldSkipPageAdvance(page, clut, entry);
		return 0;
	}

	if (slot < sWorldOrigCount && (u_char)set != sWorldOrigSet[slot])
	{
		printInfo("JERICHO-VRAM: slot %d file set %d, level load recorded %d\n",
			slot, set, sWorldOrigSet[slot]);
	}

	if (CarPageRectOwned(page->x, page->y))
	{
		printInfo("JERICHO-VRAM: slot %d still held by an imported page - set %d left in place\n",
			slot, set);
		WorldSkipPageAdvance(page, clut, entry);
		return 0;
	}

	update_slotinfo(set, slot, page);

	if (!LoadTPageAndCluts(page, clut, set, entry))
	{
		/* Returned before writing: the cursors did not move. Keep the walk aligned. */
		printInfo("JERICHO-VRAM: set %d did not upload into slot %d\n", set, slot);
		WorldSkipPageAdvance(page, clut, entry);
		return 0;
	}

	return 1;
}

/* Replay the permanent pages and the special-car pages LoadPermanentTPages
 * uploaded, into the same rectangles and CLUT rows. Local cursor copies: the
 * live clutpos is whatever later allocations have walked to. */
static int WorldReplayPages(char* buf, int bytes)
{
	char* p = buf;
	char* end = buf + bytes;
	RECT16 page = sWorldTpageAtPages;
	RECT16 clut = sWorldClutAtPages;
	int i, uploaded = 0, slot = 0;

	page.w = 64;
	page.h = 256;
	clut.w = 16;
	clut.h = 1;

	for (i = 0; i < nperms && permlist != NULL; i++)
	{
		int stride = WorldPageStride(permlist[i].y);
		int set = permlist[i].x;

		if (stride <= 0 || p + stride > end)
		{
			printInfo("JERICHO-VRAM: permanent page %d runs past the texture block - stopped\n", i);
			return uploaded;
		}

		if (WorldUploadResidentEntry(&page, &clut, slot, set, p))
			uploaded++;

		p += stride;
		slot++;
	}

	if (speclist != NULL)
	{
		for (i = 0; i < nspecpages; i++)
		{
			int stride = WorldPageStride(speclist[i].y);
			int set = speclist[i].x;

			if (stride <= 0 || p + stride > end)
			{
				printInfo("JERICHO-VRAM: special page %d runs past the texture block - stopped\n", i);
				return uploaded;
			}

			if (set == sWorldSpecPage1 || set == sWorldSpecPage2)
			{
				if (WorldUploadResidentEntry(&page, &clut, slot, set, p))
					uploaded++;

				slot++;
			}

			p += stride;
		}
	}

	return uploaded;
}

static void WorldReplayHostPalettes(void)
{
	RECT16 live;

	if (palette_lump == NULL || palette_lump_size <= 0)
		return;

	/* Same start the level load used, then put the cursor back. The walk writes
	 * the host's civ_clut rows and the CLUT pixels those ids name. It does not
	 * touch a guest city's table: that lives in the lower half pool. */
	live = clutpos;
	clutpos = sWorldClutBeforePal;
	ProcessPalletLump(palette_lump, palette_lump_size);
	clutpos = live;
}

static void WorldReapplyTims(void)
{
#ifndef PSX
	extern int gContentOverride;
	int s;

	if (!gContentOverride)
		return;

	for (s = 0; s < sWorldOrigCount && s < TPAGE_SLOTS; s++)
		LoadTPageFromTIMs((int)sWorldOrigSet[s]);
#else
	(void)0;
#endif
}

static int WorldResidentMismatches(void)
{
	int i, n = 0;

	if (!sWorldReloadReady)
		return 0;

	for (i = 0; i < sWorldOrigCount && i < TPAGE_SLOTS; i++)
	{
		if (tpageslots[i] != sWorldOrigSet[i])
			n++;
	}

	return n;
}

/* JERICHO: SELF-REPAIR, limited to what JERICHO itself broke.
 *
 * A blanket "re-read every resident page" is not safe to run unasked: the game swaps
 * resident pages on its own (the special-car spool), and reverting those would be the
 * corruption. So only a slot JERICHO wrote into - recorded when a pin took it, or now
 * holding an import handle - and that no pin holds any more is put back from the level
 * file, together with the level's own palette CLUTs. New imports no longer take world
 * slots at all (every pin is pool-only), so this is the net for a level that was dirtied
 * before that, or by a path not yet found: the log line says which slots it restored.
 * At most once a second. */
static int sJerSelfRepairFrame = -100000;
static int sJerSelfRepairs;
static void WorldReplayHostPalettes(void);

static void JerWorldSelfRepair(void)
{
	int slots[TPAGE_SLOTS];
	int i, p, n = 0;

	if (!sWorldReloadReady || sWorldReloading)
		return;

	if (FrameCnt >= sJerSelfRepairFrame && FrameCnt - sJerSelfRepairFrame < 60)
		return;

	for (i = 0; i < sWorldOrigCount && i < TPAGE_SLOTS && i < 19; i++)
	{
		int held = tpageslots[i];
		int ours = ((sJerTookSlotMask >> i) & 1) || (held != 0xFF && held >= JER_IMPORT_PAGE_FIRST);

		if (!ours || held == sWorldOrigSet[i])
			continue;

		for (p = 0; p < sPinCount; p++)
		{
			if (sPinTexSlot[p] == i)
				break;
		}

		if (p < sPinCount)
			continue;		// an import still lives there; its release restores it

		slots[n++] = i;
	}

	if (n == 0)
		return;

	sJerSelfRepairFrame = FrameCnt;
	sJerSelfRepairs++;

	for (i = 0; i < n; i++)
	{
		int slot = slots[i];
		int held = tpageslots[slot];

		if (held != 0xFF && held >= JER_IMPORT_PAGE_FIRST && held < JER_TPAGE_SLOTS)
		{
			tpageslots[slot] = 0xFF;
			tpageloaded[held] = 0;
		}

		sCarPageClaimFrame[slot] = 0;
		sJerTookSlotMask &= ~(1u << slot);

		printInfo("JERICHO-VRAM: self-repair - resident slot %d held %d, the level put set %d there; restoring it (repair #%d)\n",
			slot, held, sWorldOrigSet[slot], sJerSelfRepairs);
	}

	WorldRestoreSlotsAfterRelease(slots, n);
	WorldReplayHostPalettes();

	if (sJerSelfRepairs <= 3)
		jer_console_log("world textures repaired (%d page(s))", n);
}

static void WorldVramNoteIfDirty(void)
{
	int n;

	if (sWorldReloading || !sWorldReloadReady)
		return;

	JerWorldSelfRepair();

	n = WorldResidentMismatches();

	if (n <= 0)
	{
		sWorldDirtyLogged = 0;
		return;
	}

	if (sWorldDirtyLogged)
		return;

	sWorldDirtyLogged = 1;
	printInfo("JERICHO-VRAM: world pages no longer match level load (%d resident slot(s), %d world-slot placement(s)). Pause and choose \"Reload world textures\".\n",
		n, sWorldSlotTaken);
}

/* Drop import pins that are sitting on a world slot so the level's page can
 * be written there. Pool pins stay. A detached pin is placed again by
 * CarImportPin, which asks the lower half pool first. */
static int WorldDetachSlotPins(void)
{
	int i, n = 0;

	for (i = 0; i < sPinCount; i++)
	{
		int slot, idx;

		if (!jer_world_reload_detach_pin(sPinPool[i], sPinTexSlot[i]))
			continue;

		slot = sPinTexSlot[i];
		idx = sPinIndex[i];
		sCarPageClaimFrame[slot] = 0;
		sPinTexSlot[i] = -1;

		if (idx >= 0 && idx < JER_TPAGE_SLOTS)
			tpageloaded[idx] = 0;

		n++;
	}

	if (n == 0)
		return 0;

	for (i = 0; i < sPinCount; i++)
	{
		int idx = sPinIndex[i];
		int p, placed = 0;

		if (idx < 0 || idx >= JER_TPAGE_SLOTS)
			continue;

		for (p = 0; p < sPinCount; p++)
		{
			if (sPinIndex[p] == idx && (sPinPool[p] >= 0 || sPinTexSlot[p] >= 0))
			{
				placed = 1;
				break;
			}
		}

		if (placed || HostUsesTPage(idx))
			continue;

		texture_pages[idx] = (sJerCheckerTpage != 0) ? sJerCheckerTpage : GetTPage(0, 0, 960, 0);

		for (p = 0; p < 32; p++)
			texture_cluts[idx][p] = (sJerCheckerClut != 0) ? sJerCheckerClut : GetClut(960, 16);
	}

	return n;
}

static int WorldQueueStreamed(void)
{
	int slot, n = 0;

	if (!sWorldReloadReady || LoadedArea < 0)
		return 0;

	if (spoolactive || tsetcounter != 0 || tsetpos != 0)
	{
		sWorldStreamPending = 1;
		printInfo("JERICHO-VRAM: streamed world pages will reload when the spool is idle\n");
		return 0;
	}

	for (slot = 0; slot < TPAGE_SLOTS; slot++)
	{
		int held;

		if (!jer_world_reload_stream_slot(slot, sWorldOrigCount))
			continue;

		held = tpageslots[slot];

		if (held != 0xFF && held < JER_TPAGE_SLOTS)
			tpageloaded[held] = 0;

		tpageslots[slot] = 0xFF;
		n++;
	}

	sWorldStreamPending = 0;
	LoadInAreaTSets(LoadedArea);
	StartSpooling();
	return n;
}

static int WorldReplayResidentPages(void)
{
	char* buf;
	int bytes = 0;
	int pages;

	buf = WorldReadPageBlock(&bytes);

	if (buf == NULL)
	{
		printInfo("JERICHO-VRAM: could not re-read the level's texture pages\n");
		return 0;
	}

	pages = WorldReplayPages(buf, bytes);
	free(buf);
	WorldReapplyTims();
	return pages;
}

static void WorldRestoreSlotsAfterRelease(const int* slots, int n)
{
	int i, resident = 0, stream = 0;

	if (!sWorldReloadReady || sWorldReloading || slots == NULL || n <= 0)
		return;

	for (i = 0; i < n; i++)
	{
		if (jer_world_reload_resident_slot(slots[i], sWorldOrigCount))
			resident = 1;
		else if (jer_world_reload_stream_slot(slots[i], sWorldOrigCount))
			stream = 1;
	}

	sWorldReloading = 1;

	if (resident)
	{
		int pages = WorldReplayResidentPages();

		printInfo("JERICHO-VRAM: pin release put %d resident page(s) back\n", pages);
	}

	if (stream)
		WorldQueueStreamed();

	sWorldReloading = 0;

	if (WorldResidentMismatches() == 0)
		sWorldDirtyLogged = 0;
}

int JerReloadWorldVram(void)
{
	int pages = 0, detached = 0, streamed = 0, mismatched, taken;

	if (!sWorldReloadReady || permlist == NULL)
	{
		printInfo("JERICHO-VRAM: reload skipped - no level texture pages are loaded\n");
		return 0;
	}

	if (sWorldReloading)
		return 0;

	sWorldReloading = 1;
	mismatched = WorldResidentMismatches();
	taken = sWorldSlotTaken;

	detached = WorldDetachSlotPins();
	WorldReplayHostPalettes();
	pages = WorldReplayResidentPages();
	streamed = WorldQueueStreamed();

	sWorldSlotTaken = 0;
	sWorldDirtyLogged = (WorldResidentMismatches() == 0) ? 0 : 1;
	sWorldReloading = 0;

	printInfo("JERICHO-VRAM: reloaded world assets - %d resident page(s), %d streamed slot(s) queued, %d import pin(s) moved off world slots, %d resident slot(s) had differed (%d world-slot placement(s)). Host palette CLUTs rewritten. Lower-half pool left in place.\n",
		pages, streamed, detached, mismatched, taken);
	jer_console_log("world textures reloaded");

	return pages + streamed;
}

// [D] [T]
void ReloadIcons(void)
{
	ReportMode(0);
	ReportMode(1);
}

// [D] [T]
void GetTextureDetails(char *name, TEXTURE_DETAILS *info, int defaultToSea)
{
	int i, j;
	int texamt;
	char *nametable;
	TEXINF *texinf;
	
	nametable = texturename_buffer;

	for (i = 0; i < tpage_amount; i++)
	{
		texamt = tpage_texamts[i];
		texinf = tpage_ids[i];

		for (j = 0; j < texamt; j++)
		{
			if (!strcmp(nametable + texinf->nameoffset, name))
			{
				info->tpageid = texture_pages[i];
				info->clutid = texture_cluts[i][j];
				info->texture_number = j;
				info->texture_page = i;

				setUVWH(&info->coords, texinf->x, texinf->y, texinf->width - 1, texinf->height - 1);

				// bust 'outta here, real fly
				return;
			}

			texinf++;
		}
	}

	info->tpageid = 0;
	info->clutid = 0;
	info->texture_number = 0;
	info->texture_page = 0;
	if (defaultToSea)
		GetTextureDetails("SEA", info);	// weird but ok, ok...
}

// ---------------------------------------------------------------------------
// [CHRISTMAS] Snow & frost CLUT banks for world textures.
//
// Stock world CLUTs live in the 64x256 VRAM strip at x=960..1023, y=256..511.
// Instead of drawing semi-transparent overlay quads (which break cutout alpha
// and blow MAX_DRAW_SPLITS), we mirror that 64x256 strip into two lower-pool
// 64x256 pages:
//   - sSnowPageSlot:  horizontal faces (roads, grass, sidewalks, rooftops)
//   - sFrostPageSlot: vertical faces & sprites (frosted foliage + dusted walls)
// Zero extra primitives, zero extra GPU splits, cutout alpha (c == 0) intact.
// ---------------------------------------------------------------------------
int gSnowWorldActive = 0;
static int sSnowPageSlot = -1;
static int sFrostPageSlot = -1;
static int sSnowCacheValid = 0;
static int sSnowTint[3] = { 0, 0, 0 };	// JER_EVENT_GET_SNOW_TINT clut bias (r,g,b), 0 = stock
static unsigned short sSnowSrcNow[256][64];
static unsigned short sSnowSrcPrev[256][64];

static void JerSnowClutReset(void)
{
	sSnowPageSlot = -1;
	sFrostPageSlot = -1;
	sSnowCacheValid = 0;
}

static int JerLowerPoolPageAllocBack(void)
{
	int i;

	for (i = JER_POOL_PAGES - 1; i >= 0; i--)
	{
		if (!sJerLowerPoolPageUsed[i])
		{
			sJerLowerPoolPageUsed[i] = 1;
			sJerLowerPoolPagesUsed++;
			return i;
		}
	}
	return -1;
}

static unsigned short SnowifyClutPixel(unsigned short c, int flat)
{
	int r, g, b, lum, nr, ng, nb;
	int tint = 1;
	unsigned short stp;

	if (c == 0)
		return 0;	// keep PSX cutout transparency untouched

	r = c & 31;
	g = (c >> 5) & 31;
	b = (c >> 10) & 31;
	stp = c & 0x8000;
	lum = (r * 3 + g * 6 + b + 5) / 10;

	if (flat)
	{
		if (g > r + 2 && g >= b + 2)
		{
			// Grass / parks / lawns -> fluffy blanket of white snow
			int s = 22 + (lum * 8) / 31;
			nr = s;
			ng = s + 1;
			nb = s + 2;
		}
		else if (lum >= 23)
		{
			// White / yellow road lane markings -> keep subtle stripe readability
			nr = (r + 30) >> 1;
			ng = (g + 30) >> 1;
			nb = (b + 31) >> 1;
		}
		else
		{
			// Asphalt roads, sidewalks, dirt, rooftops -> packed snow cover
			int s = 17 + (lum * 13) / 31;
			nr = s;
			ng = s + 1;
			nb = s + 3;
		}
	}
	else
	{
		if (g > r + 2 && g > b + 2)
		{
			// Tree / bush foliage -> snow-laden winter branches
			int s = 17 + (lum * 11) / 31;
			nr = s;
			ng = s + 1;
			nb = s + 3;
		}
		else if (lum >= 23)
		{
			// Lit windows & signs -> keep warm glow
			tint = 0;
			nr = r;
			ng = g;
			nb = b;
		}
		else
		{
			// Building walls, tree trunks, bridges, icy water -> cool wintry frost
			int mr = (r * 2 + lum) / 3;
			int mg = (g * 2 + lum) / 3;
			int mb = (b * 2 + lum) / 3;
			nr = (mr * 3 + 23) / 4;
			ng = (mg * 3 + 24) / 4;
			nb = (mb * 3 + 27) / 4;
		}
	}

	if (tint)
	{
		nr += sSnowTint[0];
		ng += sSnowTint[1];
		nb += sSnowTint[2];
	}

	if (nr > 31) nr = 31;
	if (ng > 31) ng = 31;
	if (nb > 31) nb = 31;
	if (nr < 0) nr = 0;
	if (ng < 0) ng = 0;
	if (nb < 0) nb = 0;

	return (unsigned short)(stp | (nb << 10) | (ng << 5) | nr);
}

// JERICHO: the snow-cover tint (JER_EVENT_GET_SNOW_TINT). A change drops the
// row cache so JerSnowClutSync re-uploads the recoloured palettes next frame.
void JerSnowTintSet(int r, int g, int b)
{
	if (r == sSnowTint[0] && g == sSnowTint[1] && b == sSnowTint[2])
		return;

	sSnowTint[0] = r;
	sSnowTint[1] = g;
	sSnowTint[2] = b;
	sSnowCacheValid = 0;
}

void JerSnowClutSync(int enable)
{
	RECT16 srcRect, snowBase, frostBase, rowRect;
	unsigned short snowRow[64], frostRow[64];
	int x, y;

	if (!enable)
	{
		if (sSnowPageSlot >= 0) { JerLowerPoolPageFree(sSnowPageSlot); sSnowPageSlot = -1; }
		if (sFrostPageSlot >= 0) { JerLowerPoolPageFree(sFrostPageSlot); sFrostPageSlot = -1; }
		sSnowCacheValid = 0;
		return;
	}

	if (sSnowPageSlot < 0)
	{
		sSnowPageSlot = JerLowerPoolPageAllocBack();
		sSnowCacheValid = 0;
	}
	if (sFrostPageSlot < 0)
	{
		sFrostPageSlot = JerLowerPoolPageAllocBack();
		sSnowCacheValid = 0;
	}
	if (sSnowPageSlot < 0)
		return;

	srcRect.x = 960;
	srcRect.y = 256;
	srcRect.w = 64;
	srcRect.h = 256;
	StoreImage(&srcRect, (u_long*)sSnowSrcNow);

	JerLowerPoolPageRect(sSnowPageSlot, &snowBase);
	if (sFrostPageSlot >= 0)
		JerLowerPoolPageRect(sFrostPageSlot, &frostBase);

	for (y = 0; y < 256; y++)
	{
		if (sSnowCacheValid && memcmp(sSnowSrcNow[y], sSnowSrcPrev[y], sizeof(snowRow)) == 0)
			continue;

		memcpy(sSnowSrcPrev[y], sSnowSrcNow[y], sizeof(snowRow));

		for (x = 0; x < 64; x++)
			snowRow[x] = SnowifyClutPixel(sSnowSrcNow[y][x], 1);

		rowRect.x = snowBase.x;
		rowRect.y = (short)(snowBase.y + y);
		rowRect.w = 64;
		rowRect.h = 1;
		LoadImage(&rowRect, (u_long*)snowRow);

		if (sFrostPageSlot >= 0)
		{
			for (x = 0; x < 64; x++)
				frostRow[x] = SnowifyClutPixel(sSnowSrcNow[y][x], 0);

			rowRect.x = frostBase.x;
			rowRect.y = (short)(frostBase.y + y);
			rowRect.w = 64;
			rowRect.h = 1;
			LoadImage(&rowRect, (u_long*)frostRow);
		}
	}

	sSnowCacheValid = 1;
}

unsigned short JerWorldSnowClut(unsigned short clut, int flat)
{
	int cx, cy, slot;
	RECT16 r;

	if (!gSnowWorldActive)
		return clut;

	cx = (clut & 0x3f) << 4;
	cy = (clut >> 6) & 0x3ff;

	if (cx < 960 || cy < 256 || cy >= 512)
		return clut;

	slot = flat ? sSnowPageSlot : sFrostPageSlot;
	if (slot < 0)
		slot = sSnowPageSlot;
	if (slot < 0)
		return clut;

	JerLowerPoolPageRect(slot, &r);
	return (unsigned short)getClut(r.x + (cx - 960), r.y + (cy - 256));
}





