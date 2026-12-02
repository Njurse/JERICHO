#ifndef MODELS_H
#define MODELS_H

enum CarModelType
{
	CAR_MODEL_CLEAN = 1,
	CAR_MODEL_DAMAGED,
	CAR_MODEL_LOWDETAIL
};

extern MODEL dummyModel;

extern char* modelname_buffer;
extern char *car_models_lump;

extern MODEL* modelpointers[MAX_MODEL_SLOTS];
extern MODEL* pLodModels[MAX_MODEL_SLOTS];
extern int litSprites[MAX_MODEL_SLOTS / 32];

extern unsigned short *Low2HighDetailTable;
extern unsigned short *Low2LowerDetailTable;

extern int num_models_in_pack;

extern int CleanSpooledModelSlots();
extern void ProcessModel(int modelIdx);

extern void ProcessMDSLump(char *lump_file, int lump_size); // 0x00064CFC

// JERICHO cross-city car import. InitCarImport() reads whatever another city's
// level file the module asked for (via JER_ARGS_CAR_DATA_SOURCE.modelSource[]) and
// holds it for the level; the getters answer "use the foreign block instead of
// the level's own" for a slot, or NULL for the normal case. Called from
// SetupResidentModels, so both the geometry and the colours are taken from it.
void InitCarImport(void);

// JERICHO: read in the cities the set names WITHOUT disturbing what is already
// loaded -- for adding a city's data to a level that is already running (the hot
// load). InitCarImport() is a level-start function and must never be called
// mid-level: see its sibling's comment in models.c.
void InitCarImportMidLevel(void);
char* GetCarImportModels(int slot);
// JERICHO: body colour count of a held city's model, from its own model and palette
// lump (no census needed); -1 when the city is not held. cars.c CarModelPaletteCount.
int CarImportModelPaletteCount(int city, int model);

// The wheel models an imported city carries in its own wheel segment (the bake
// writes it). `kind` is one of CAR_IMPORT_WHEEL_*; NULL means that variant is
// absent or unusable, and the caller keeps the host level's wheel texture. The
// models are copied out of the import buffer, already FT4 + set-remapped +
// mangled, and are used as the texture/UV source over the host wheel mesh.
//
// TWO segment layouts feed this: LUMP_CAR_WHEELS (200) holds ONE set for the
// whole import, which every imported car wears; LUMP_CAR_WHEELS2 (204) names the
// MODEL each set belongs to, so a bank can carry a wheel set per car. The
// GetCarImportWheelFor / ...TexFor / ...SetsFor accessors ask per model and fall
// back to the default set, so a caller reads the same either way.
#define CAR_IMPORT_WHEEL_CLEAN		0
#define CAR_IMPORT_WHEEL_DAMAGED	1
#define CAR_IMPORT_WHEEL_FAST		2
#define CAR_IMPORT_WHEEL_VARIANTS	3
#define CAR_IMPORT_MODEL_SLOTS		13	// LUMP_CAR_MODELS is a fixed 13-entry table
MODEL* GetCarImportWheel(int city, int kind);

// A D2 city's wheel art is a pair of TEXINF details on a permanent page
// (WHLCLEAN/WHLBOTH; HAVANA calls WHLCLEAN "WHEEL"), not a MODEL. `set` is the
// destination set after CarSetRemap; the caller puts the HOST wheel mesh's UVs
// onto (u0,v0)-(u1,v1) and samples this page/CLUT.
typedef struct JER_WHEEL_TEX
{
	int present;
	int set;
	int clut;
	int hubClut;	// the WHLBOTH-specific row (last row of the source page)
	int u0, v0, u1, v1;
	int hubU0, hubV0, hubU1, hubV1;	// WHLBOTH rect (hubcap/damaged) on the same page
	int reservedClut;	// stable CLUT id in the JERICHO import bank, 0 = use page
	int reservedHubClut;	// D2 WHLBOTH hubcap row, when it has its own (0 = reservedClut)
} JER_WHEEL_TEX;

int GetCarImportWheelTex(int city, int kind, JER_WHEEL_TEX* out);

// JERICHO: the same three questions, asked about ONE model of the import. A bank
// may carry a wheel set per car (LUMP_CAR_WHEELS2); `model` is the source bank's
// model slot, which is what the import record puts in a resident slot. A model
// the segment does not name - and every model of a v1 bank - answers from the
// bank default above, so a caller needs no special case for the old layout.
MODEL* GetCarImportWheelFor(int city, int model, int kind);
int GetCarImportWheelTexFor(int city, int model, int kind, JER_WHEEL_TEX* out);
int GetCarImportWheelSetsFor(int city, int model, int kind, unsigned char* out,
                             int max);
void CarImportSetWheelPageCluts(int city, int sourceSet, int cluts);
int CarImportIsWheelSet(int city, int sourceSet);
void CarImportSetWheelPaletteClut(int city, int sourceSet, int clut, int hub);
int CarImportReserveWheelPalette(int city, int sourceSet, int hub, const unsigned char* colors);
int CarImportWheelPaletteRow(int city, int cluts);
int CarImportDeriveWheelPaletteRow(int city, int sourceSet, const unsigned char* page, int size, int hub);
void CarImportReserveFastWheelPalette(int city, int sourceSet, const unsigned char* page, int size, int tyreRow, int hubRow);
// JERICHO: a baked bank's wheel records each take the palette of their own page row
// (several wheel designs can share one page). Runs after the set-level pass; D2 no-op.
void CarImportReserveRecordWheelPalettes(int city, int sourceSet, const unsigned char* page, int size);
void CarImportReserveDamagedWheelPalette(int city, int sourceSet, const unsigned char* page, int size, int tyreRow, int hubRow);

// The wheel's source-city texture sets, before CarSetRemap. LoadImportedTPages
// maps these to the page it pins; the MODEL carries the remapped draw index.
int GetCarImportWheelSets(int city, int kind, unsigned char* out, int max);

// JERICHO cross-city HOT LOAD: build resident `slot`'s geometry at RUNTIME from the
// import data its source city asked for -- for a car added to the resident set
// AFTER the level loaded (mp: a joiner's picked car), which the level's own build
// cannot cover because it happens against the level's heap while it loads.
// Returns the bytes used, or 0 when nothing was built: no import source, already
// built, or it does not fit the pool -- and then the slot is left as it was, since
// a half-built car is worse than a substitute. Call InitCarImport() first, so the
// city's data is actually there.
int JerHotLoadCarModel(int slot);

// JERICHO cross-city UNLOAD: give back the geometry a hot-loaded slot holds and return its pool
// block, so the slot can be built again later. Returns 1 when something was given back, 0 when
// the slot held no hot-load geometry (it was built at level load, or never built) - in which
// case the caller has nothing to release on this side. Anything still driving that slot must be
// rebuilt afterwards; mp does that through its own swap path.
int JerReleaseCarGeometry(int slot);
extern int gJerHotRefusedNoPages[];	// JERICHO: slot's last hot load refused for texture pool room

// JERICHO cross-city unload, all of it: hand back the imported cities' buffers and the hot-load
// pool. Called when no map is loaded (the frontend, after leaving a session) - a level load does
// the same work through InitCarImport, so this exists for the case where no level will come along
// to clean up. Returns how many city buffers were freed.
int JerReleaseCarImport(void);

// JERICHO: give ONE imported city back when no resident slot names it any more. Clears its
// page lists, palette rows/CLUT bands and deferred lump, frees its buffer, and repairs the
// single-city cache. A later pick from that city reloads it on demand. Returns 1 if freed.
int JerReleaseCarImportForCity(int city);

// ...and every held city in that state. Called after a slot release / hot load and before
// the fold allocates a new city's resources. Returns how many were freed.
int JerReleaseUnusedCarImports(void);

char* GetCarImportCosmetics(int slot);

// Which city the level is importing from (-1 = none), and that city's car
// palettes. cars.c needs both: a foreign vehicle's texture pages must map to the
// palette slots its own city's palettes were stored in, not the host's.
//
// These are the SINGLE-CITY forms: they answer with the FIRST city the level
// holds, which is what a level naming one city (the normal case) means. A set may
// name MORE than one city (gCarImports[4] in models.c), so a caller that has a
// SLOT in hand should use the ForCity forms with GetCarModelSourceCity(slot) and
// the two agree. CarImportCityHeld says whether a city is loaded at all.
int GetCarImportCity(void);
int CarImportCityHeld(int city);

// The models `city`'s car data actually carries, as a bitmask: bit N = model N.
// The "list what was imported" door - see models.c.
unsigned JerCarImportModels(int city);

// JERICHO: the same answer for a city that may not be loaded yet - it loads the
// city's car data first. What a runtime bank's roster needs, since a bank has no
// generated model table; 0 = offer no cars from this city.
unsigned JerCityCarModels(int city);

// Load a city's car data NOW into its own import slot, and answer whether it is
// held. Needed at FRONTEND time: the car-select list is built before the level's
// data is read, so an unheld import offers no cars at all. A no-op when held.
int JerLoadCarImportForCity(int city);

// JERICHO: is Old Havana's model table available and does it contain all six
// JERI_* models? This is the frontend/selection preflight and does not touch VRAM.
int JerPedImportProbe(int city);

// JERICHO: copy those six models into a level-lifetime block. Returns 1 when all
// six are self-contained copies; 0 leaves the previous import untouched.
int JerPedImportBuild(int city);
int JerPedImportBaked(int city);
int JerPedBakedAvailable(void);
MODEL* JerPedModel(int index);
int JerPedImportReady(void);
int JerPedTextureSetCount(void);
int JerPedTextureSet(int index);
void JerPedImportReset(void);
int JerPedAreaPage(int city, int set, int dstSet);

char* GetCarImportPallet(int* size);
char* GetCarImportPalletForCity(int city, int* size);

// JERICHO: the embedded car-sound bank from a D1 city's synthetic LEV.
// Every D1 car shares one generic engine/idle bank, so `model` is not used. The
// body is a D2 dynamic-bank blob (int num_samples, SAMPLE_DATA[], VAG data);
// returns 0 when the city has no usable sound segment (the caller falls back).
int GetCarImportSoundBank(int city, int model, char** bank, int* size);
int GetCarImportSiren(int city, int model);

// JERICHO: police radio lines. GetCarImportPoliceVoices: `city`'s baked
// LUMP_POLICE_VOICES (203) body, a 17-sample dynamic bank (6 heading clips, then 11
// chatter lines), or 0 when the city is not held or has none. JerPoliceVoiceCity:
// the city whose lines a cop from `sourceCity` uses - a D2 city is itself; any other
// city is its own lump 203, else Driver 1 Miami's (CITY_D2_COUNT), else -1 (keep the
// host city's lines). Neither loads anything.
int GetCarImportPoliceVoices(int city, char** bank, int* size);
int JerPoliceVoiceCity(int sourceCity);
// JERICHO: a bank's menu labels (bake display_name), NULL = use the fallback name.
const char* JerCityDisplayName(int city);
const char* JerCarDisplayName(int city, int model);

// JERICHO: police cars. JerCityPoliceModels: bit N = `city`'s model N is a police
// car (Driver 2: model 0; any other city: the bake's LUMP_CAR_SIRENS flags, which a
// bank sets with `sounds.cop`). Loads the city's car data when it is not held, as
// JerCityCarModels does. JerCarIsPolice is one bit of it; JerCarSlotIsPolice asks
// for the car in a resident slot (cp->ap.model), from that slot's source city.
unsigned JerCityPoliceModels(int city);
int JerCarIsPolice(int city, int model);
int JerCarSlotIsPolice(int slot);

// JERICHO: the bank's drive-wheel override for the car in resident slot `slot`
// (LUMP_CAR_DRIVE, 205): 0 = stock rule, else bit0 front / bit1 rear axle driven.
int JerCarSlotDrive(int slot);

// JERICHO: the bank's police light layout for the car in resident slot `slot`
// (LUMP_CAR_LIGHTS, 206; bank handling.policeLights). NULL = the bank says
// nothing and AddCopCarLight keeps its source-city style, so every existing car
// is untouched. Otherwise `mode` is one of:
//   JER_COPLIGHTS_STYLE  - wear a stock Driver 2 pattern: `style` is the city
//                          0..3 (CHICAGO HAVANA VEGAS RIO) or JER_COPLIGHT_HOST
//                          for "whichever city the level is".
//   JER_COPLIGHTS_CUSTOM - draw exactly `light[0..count-1]`, one lamp each.
// Light positions are relative to the car's COG, in the same engine units as
// CAR_COSMETICS.policeLight.
#define JER_COP_LIGHTS_MAX		8
#define JER_COPLIGHTS_STYLE		1
#define JER_COPLIGHTS_CUSTOM	2
#define JER_COPLIGHT_HOST		255
#define JER_COPLIGHT_MIRROR		1	// light.flags: also draw it at -x

typedef struct JER_COP_LIGHT
{
	short x, y, z;					// relative to the COG
	unsigned char r, g, b;			// colour at full flash
	unsigned char phase;			// 0..255 offset into the flash cycle (128 = opposite)
	unsigned char flags;			// JER_COPLIGHT_MIRROR
	unsigned char size;				// percent of the stock lamp size, 0 = 100
} JER_COP_LIGHT;

typedef struct JER_COP_LIGHTS
{
	unsigned char mode;				// 0 = none, else JER_COPLIGHTS_*
	unsigned char style;			// STYLE: city 0..3 or JER_COPLIGHT_HOST
	unsigned char count;			// CUSTOM: lights in use
	unsigned char speed;			// CUSTOM: flash cycle advance per frame, 0 = 16
	JER_COP_LIGHT light[JER_COP_LIGHTS_MAX];
} JER_COP_LIGHTS;

const JER_COP_LIGHTS* JerCarSlotCopLights(int slot);
// JERICHO: per-car police radio (bank handling.policeVoice, LUMP_CAR_VOICE): the
// Driver 2 city 0..3 whose stock lines the car speaks, JER_POLICE_VOICE_HOST, or -1
// for the source-city rule (JerPoliceVoiceCity).
#define JER_POLICE_VOICE_HOST	255
int JerCarSlotPoliceVoice(int slot);
// JERICHO: a held city's per-model damage table (LUMP_CAR_DENTING, .DEN block layout), or NULL.
const unsigned char* GetCarImportDenting(int city, int model);

// The imported city's LUMP_TEXTUREINFO body - the page lists LoadPermanentTPages
// walks. texture.c parses it (the TP/TEXINF types the layout needs live there).
char* GetCarImportTextureInfo(int* size);
char* GetCarImportTextureInfoForCity(int city, int* size);

// Where the imported city's permanent page data starts in its level file (-1 if
// none), and a raw ranged read of that file. texture.c uses both to carve out a
// page: the entries are concatenated there, each sector-aligned, which is exactly
// how LoadPermanentTPages walks them.
int GetCarImportPageBase(void);
int GetCarImportPageBaseForCity(int city);
int ReadCarImportFile(int offset, void* dst, int len);
int ReadCarImportFileForCity(int city, int offset, void* dst, int len);

extern int ProcessCarModelLump(char *lump_ptr, int lump_size); // 0x00064E6C

extern MODEL* FindModelPtrWithName(char *name); // 0x0005D40C

extern int FindModelIdxWithName(char *name); // 0x0005D4C4

#endif

/* JMPPED v5: the baked archive can carry several selectable characters. */
int JerPedEntryCount(void);
const char* JerPedEntryName(int entry);
MODEL* JerPedModelForEntry(int entry, int slot);
