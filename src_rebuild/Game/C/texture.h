#ifndef TEXTURE_H
#define TEXTURE_H

/* JERICHO: for CITY_COUNT - carTpages/specTpages have a row per city, and the
 * Driver 1 car-data cities are rows too. */
#include "system.h"

extern char carTpages[CITY_COUNT][8];
extern char* texturename_buffer;
extern char* palette_lump;
extern int palette_lump_size;	// JERICHO: the LUMP_PALLET segment's byte size (see texture.c)

extern SXYPAIR tpagepos[20];

extern unsigned short texture_pages[JER_TPAGE_SLOTS];
extern unsigned short texture_cluts[JER_TPAGE_SLOTS][32];
extern int tpage_texamts[JER_TPAGE_SLOTS];

extern RECT16 clutpos;
extern RECT16 fontclutpos;
extern RECT16 mapclutpos;

extern unsigned char tpageloaded[JER_TPAGE_SLOTS];
// JERICHO: the base half's SLOT table. 19 entries is the ENGINE's own bound, not a policy
// tuned here: LoadPermanentTPages writes one entry per permanent page, so a level with
// more would already have overrun this array. That is why the slot scans stop at 19 - it
// is an array bound, and "lifting" it would read past the end. What does NOT need the slot
// table is "does the host use this set at all": that is answered from the level's own page
// list (permlist/speclist), which has no such limit.
#define TPAGE_SLOTS 19
extern unsigned char tpageslots[TPAGE_SLOTS];

extern DVECTOR slot_clutpos[19];
extern DVECTOR slot_tpagepos[19];

extern RECT16 tpage;

extern short specialSlot;
extern int slotsused;
extern int nperms;
extern int NoTextureMemory;
extern char specTpages[CITY_COUNT][12];

extern void ProcessPalletLump(char *lump_ptr, int lump_size); // 0x00019F44

// JERICHO: upload an imported city's car texture sets into texture_pages /
// texture_cluts. Called from inside LoadPermanentTPages.
extern void LoadImportedTPages(void);

/* JERICHO cross-city hot load: record (pin) the texture pages an imported car needs for
 * a slot built AFTER the level loaded. Idempotent; the palette rows follow when
 * CarImportPin places the pages. */
extern void JerHotLoadCarTpages(void);

/* JERICHO ped import: record the JERI models' source sets as pool-only pins, place
 * them, and report whether every page and CLUT band landed. Release gives the ped
 * pins back (shared car pins survive). */
extern int JerPedPinTpages(int city, const int* sets, int count);
extern int JerPedPinsReady(void);
extern void JerPedReleasePins(void);
extern void JerPedPageListsReport(int city);

/* Upload one streamed AREA page (17 sectors: CLUT count + CLUTs + compressed
 * 64x256 image) into a lower-half pool page and a stable CLUT band. */
extern int JerPedUploadAreaPage(int set, int dstSet, char* buf);
extern int JerPedUploadBakedPage(int set, int dstSet, int npalettes, const unsigned char* cluts, int clutLen, const unsigned char* image, int imageLen, int compressed);
extern int CarImportPinDstSet(int set, int city);

/* JERICHO: parse one city's page lists, for a city read in MID-LEVEL. The level-load
 * parse covers only the cities held then, and without this a later city's sets are "not
 * in its page list" - their baked index stays empty and the car draws another page. */
extern void CarImportPageListsForCity(int city);

/* JERICHO: the per-slot cross-city resource manifest - what each resident slot holds: its
 * pins, the pool pages behind them, its civ_clut block and its hot-load geometry, keyed by
 * resident slot (the unit that comes and goes). Filled in where each piece is placed and
 * reset with the import state. A release reads it; nothing reads it for behaviour yet. */
extern void CarSlotResNote(int slot, int city);
extern void CarSlotResNoteGeometry(int slot, int bytes);
extern int  CarSlotResReport(void);

// JERICHO: re-claim and re-upload imported pages whose slot has been taken back by
// streaming. Called from the game loop; cheap unless something actually went wrong.
extern void CarImportPin(void);

// JERICHO: report where the imported sets' pages actually ended up, decoding the
// draw path's tpage/clut values back into VRAM coordinates. Called at the end of a
// debug run - the check that says whether streaming replaced them.
extern void CarImportDumpState(void);

// JERICHO: the texture sets one imported model's own polygons name. Cleared per slot
// before the level's car models are built; buildNewCarFromModel records into it as it
// walks the polys, and LoadImportedTPages imports only what it holds.
extern void CarModelSetsClear(int slot);
extern void CarModelSetsAdd(int slot, int set);
extern int CarModelSetsCount(int slot);	/* JERICHO-DIAG: how many sets a built model named */
extern int CarModelSetsGet(int slot, int i);	/* JERICHO-DIAG: the i-th of those sets */
extern int  CarModelSetCount(int slot);
extern int  CarModelSet(int slot, int k);
extern int  CarModelSetUsed(int set);

// JERICHO: clear every bit of cross-city state for a new level - pins, remaps, page
// ownership, the CLUT cursor and the per-slot set lists. Called from InitCarImport,
// which runs before the level's car models are built.
extern void CarImportResetState(void);
extern void CarImportForgetCity(int city);	// one city's page lists/palette state, for an unload
// JERICHO cross-city UNLOAD (texture.c):
//  - JerReleaseCarSlot(slot): give back one slot's pins, pool pages, baked index and geometry, so
//    the slot can be used again. Returns what was given back. Anything still driving that slot
//    must be rebuilt afterwards (mp does it through its swap path).
//  - JerReleaseAllCrossCity(): give back everything, for when NO map is loaded - the status a
//    level installs is dropped, including the per-city state a level load would otherwise clear
//    (the parsed page lists and the deferred palette lumps: pointers that outlive a level).
extern int JerReleaseCarSlot(int slot);
extern void JerReleaseAllCrossCity(void);

// JERICHO: whether a VRAM rectangle (a tpage position) is owned by an imported page.
// The spool's own upload paths must respect this - they bypass LoadTPageAndCluts.
extern int CarPageRectOwned(int x, int y);
extern int CarPageSlotOwned(int slot);

// JERICHO: translate an imported vehicle's source-city set number to the index its
// page was actually loaded at (identity when it was not re-indexed). Applied where
// a car's polys are converted into engine form, in cars.c's plotNewCarModel.
extern int CarSetRemap(int set);

// JERICHO: arm/disarm the remap for the car being converted. Must be on only for an
// imported car - a host car whose set number collides with a remapped one needs its
// own page, not the imported city's.
extern void CarSetRemapEnable(int on, int city);

// JERICHO-HOOK: merge a cross-city import's car palettes (civ_clut) so its
// vehicles read their own colours. No-op unless a module asked for an import.
extern void ProcessImportedPalette(void);

// JERICHO: the mid-level counterpart, for ONE city read in after the level loaded (the
// hot load). Defers that city's car-palette lump; the rows still upload lazily on the
// first draw of a car that names them. Touches no other city, and clears nothing --
// ProcessImportedPalette must not be used for this (see cars.c).
extern int CarImportApplyPaletteForCity(int city);
// JERICHO-HOOK: the same merge, but uploading ONLY these civ_clut rows (indexed by row,
// CIV_CLUT_ROWS entries). The import's whole table is 228 CLUTs = 57 column rows, most
// of which belong to car slots the imported model never draws from. Called from
// CarImportPin, the first point the built model's rows exist.
// Returns 1 when a deferred lump was uploaded, 0 when there was none.
extern int ProcessImportedPaletteRows(const unsigned char* rowNeeded);
// JERICHO: a row was given back to the import pool. Clear its upload flag and contents so
// the next (city,set) that takes the row re-uploads instead of drawing the old car's
// palette (cars.c's CarImportReclaimRows calls this).
extern void CarImportPaletteRowForget(int row);

/* JERICHO: how a resident slot's built model reads its materials - the numbers
 * behind carhacks' garbled-import retry. Fills polys / polys-on-a-pinned-page /
 * uploaded palette rows; returns 0 when the slot has no model built yet. */
extern int JerCarImportHealth(int slot, int* outPolys, int* outOnPinned, int* outPalUploaded, int* outPalBad);

/* JERICHO: how far a resident slot's imported model is from being drawable.
 *
 * A model's polys bake a page INDEX and a civ_clut ROW at build time. Until the pin that
 * owns that page exists (CarPinRecord) and the row exists (CarAllocSetRow), those polys
 * resolve to nothing or to the level's own materials. `forDraw` additionally requires the
 * two things only CarImportPin does: the row uploaded and the page placed.
 *
 * Returns the number of the model's sets that are not ready; copies up to `max` of them
 * into `missing` when it is not NULL. 0 = ready. Host slots always return 0. */
extern int CarImportSlotMissingSets(int slot, int forDraw, int* missing, int max);
/* JERICHO: the opt-in set -> civ_clut row -> pin/page map for one imported slot. Prints the
 * detail when verbose, always prints a NOT READY line when a body set is missing, and
 * returns how many are missing. JERICHO_DIAG_SLOT_MAP=1 turns the detail on. */
extern int CarImportSlotMapReport(int slot, int verbose);
extern void load_civ_palettes(RECT16 *cluts); // 0x0001A094

extern void IncrementClutNum(RECT16 *clut); // 0x00080DDC

// JERICHO-HOOK: allocate a CLUT row that is a recoloured copy of another row
// (per-instance pedestrian palettes). `floor5` (0..31) lifts the dark end so a
// dark outfit still reads as the team colour. Entries that are themselves warm
// (red-biased) are copied through untouched, because skin shares the outfit's
// CLUT row - see pedest.c's PedPalRowIsOutfit. Returns the new clut word, or 0.
extern u_short JerichoMakeClutRow(u_short sourceClut, int r, int g, int b, int strength, int floor5);
// JERICHO-HOOK: read/write a CLUT row IN PLACE at the address a CLUT id already names.
// Costs no CLUT strip row (clutpos is untouched), so it works with the strip full. The
// row may be SHARED by every car that resolves to the same id, so an in-place edit is
// global - which is what makes it the way to find out which part a row paints.
// Both are immediate (GR_ReadVRAM / GR_CopyVRAM), safe outside a render pass.
// Return 1 on success, 0 on a zero id or null buffer.
extern int JerichoClutReadInPlace(u_short clut, u_short* out16);
extern int JerichoClutWriteInPlace(u_short clut, const u_short* in16);

/* JERICHO: the CLUT-strip budget, shared by the ped team colours, the imported car
 * palettes and the per-instance car colours. One dyed row = one 16-entry CLUT, and a
 * dyed car takes one per textured part, so these answer "how many custom-coloured
 * cars still fit" before anything is written. */
extern int jer_clut_slots_free(void);
extern void jer_clut_report(const char* why);
extern void IncrementTPageNum(RECT16 *tpage); // 0x00080528

extern int LoadTPageAndCluts(RECT16 *tpage, RECT16 *cluts, int tpage2send, char *tpageaddress); // 0x00080E14
extern int LoadTPageAndClutsN(RECT16 *tpage, RECT16 *cluts, int tpage2send, char *tpageaddress, int len);	// bounded: 0 if the entry is short

extern int Find_TexID(MODEL *model, int t_id); // 0x000805EC
extern TEXINF* GetTEXINFName(char *name, int *tpagenum, int *texturenum); // 0x00080F3C
extern TEXINF* GetTextureInfoName(char *name, TPAN *result); // 0x00080DA0
extern void GetTextureDetails(char *name, TEXTURE_DETAILS *info, int defaultToSea = 1); // 0x00080BB0

extern void update_slotinfo(int tpage, int slot, RECT16 *pos); // 0x00081038

// JERICHO: the bottom-half VRAM pool (rows 512..1023) - the space the base game never
// addresses. Everything JERICHO loads is placed here rather than taken from the top
// half's claims. See texture.c and JER_VRAM_HALF_Y in cars.h.
void JerLowerPoolReset(void);
void JerLowerPoolPageRect(int slot, RECT16 *r);
int  JerLowerPoolPageAlloc(void);
void JerLowerPoolPageFree(int slot);
int  JerLowerPoolPageHolds(int slot, int page);
int  JerLowerPoolPageOwned(int x, int y);
void JerLowerPoolClutCursor(RECT16 *out);	// walk it (IncrementClutNum), then Advance
void JerLowerPoolClutAdvance(int rows);
int  JerLowerPoolClutReserve(int rows, int* limitY);	// contiguous band, or -1
void JerLowerPoolClutRelease(int y, int rows);		// give a band back to the free list
// JERICHO: the CLUT column ledger (texture.c). Tag the NEXT take with its owner; a take
// of a still-owned row or a double give-back prints a JERICHO-CLUT COLLISION line.
#define JER_CLUT_OWN_CARPAL	1	// a city's palette table band (key = city)
#define JER_CLUT_OWN_WHEEL	2	// a wheel palette (key = city * 128 + source set)
#define JER_CLUT_OWN_PED	3	// a pedestrian page's CLUTs (key = destination set)
#define JER_CLUT_OWN_PIN	4	// a pinned imported page's CLUTs (key = destination set)
#define JER_CLUT_OWN_CHECKER	5
#define JER_CLUT_OWN_OTHER	6
#define JER_CLUT_OWN_MOD	7	// a mod's claim through the host API (key = the mod's label)
void JerClutLedgerTag(int kind, int key);
void JerClutLedgerReport(void);
void JerImportIndexReport(void);	// import page handles: held / free / leaked (also run by the level-load report)
/* JERICHO: step 6 - can an import of `city` naming `sets` get its pool pages? (texture.c) */
int JerImportPoolHeadroom(int city, const int* sets, int n, int* needOut, int* availOut);
// JERICHO: the mod-facing side of the pool, reached ONLY through the host API
// (jer_host_api.c, JER_HOST_CARDATA_API.vram_*). A mod can free only what it reserved.
int  JerModVramClutReserve(int rows, int key, int* x, int* y);
int  JerModVramClutRelease(int y, int rows);
int  JerModVramPageAlloc(int* slot, int* x, int* y);
int  JerModVramPageFree(int slot);
int  JerLowerPoolPagesUsed(void);
int  JerLowerPoolPagesFree(void);
int  JerLowerPoolClutRowsUsed(void);
int  JerLowerPoolClutRowsFree(void);
int  JerLowerPoolClutDropped(void);

extern void ProcessTextureInfo(char *lump_ptr); // 0x00081080
extern void LoadPermanentTPages(int *sector); // 0x00080688

/* Re-upload the level's own texture pages and CLUTs after something else has
 * written world VRAM (a custom bank, an import that took a world slot, a bake).
 * Returns how many resident pages were uploaded plus how many streamed slots
 * were queued. 0 when no level pages are loaded. See JerReloadWorldVram. */
extern int JerReloadWorldVram(void);

extern void ReloadIcons(); // 0x00081118

#ifndef PSX
 // [A] - loads TIM files as level textures
void LoadTPageFromTIMs(int tpage2send);
void LoadPermanentTPagesFromTIM();
#endif

// [CHRISTMAS] snow & frost lower-pool CLUT banks for world textures
extern int gSnowWorldActive;
extern void JerSnowClutSync(int enable);
extern void JerSnowTintSet(int r, int g, int b);	// JER_EVENT_GET_SNOW_TINT clut bias, 0,0,0 = stock
extern unsigned short JerWorldSnowClut(unsigned short clut, int flat);

#endif
