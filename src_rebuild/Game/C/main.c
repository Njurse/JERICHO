#include "driver2.h"
#include "main.h"
#include "jericho.h"	// JERICHO-HOOK: mod runtime (inert without modules)
#include "jer_events.h"	// JERICHO-HOOK: event argument structs
#include "jer_hud.h"	// JERICHO-HOOK: on-screen HUD messages
#include "jer_arrow.h"	// JERICHO-HOOK: module target arrows (stock Draw3DTarget)
#include "jer_console.h"
#include "jer_config.h"	// [CHRISTMAS] scenery snow flag	// JERICHO-HOOK: unified status console stream
#include "jer_texture.h"	// JERICHO-HOOK: custom texture injection (reload/free)
#include "jer_car_palette.h"	// JERICHO-HOOK: per-instance car colour (inert table)
#include "jer_joinmods.h"	// JERICHO-HOOK: a refused join's addon offer (-joinmods relaunch)
#include "handling_probe.h"	// JERICHO: "my car is way too fast" measurement (env-gated, inert)
#include <string.h>		// JERICHO-HOOK: strstr() for the log bridge

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>	// JERICHO: AllocConsole() for the -console live log window
#endif

// JERICHO: debug/test run controls, defined here because the command line is
// parsed above State_GameLoop and State_GameInit:
//   -frames N  exit after N gameplay frames, cleanly, so a test run terminates
//              itself with a complete log instead of being killed (a kill
//              discards the log buffer, and the log is the evidence)
//   -seed N    pin module randomness, so two runs are directly comparable
// Both are 0 (off) in a normal launch, so shipping behaviour is untouched.
// Declarations only - the definitions sit with the other option state, and these
// are here because the command line is parsed before that point in the file.
extern int gExitAfterFrames;
extern int gRunFrames;
extern int gDebugSeed;

#include "ASM/rndrasm.h"
#include "ASM/d2mapasm.h"

#include "system.h"
#include "pad.h"
#include "sound.h"
#include "fmvplay.h"
#include "E3stuff.h"
#include "gamesnd.h"
#include "scores.h"
#include "glaunch.h"
#include "loadview.h"
#include "replays.h"
#include "event.h"
#include "mission.h"
#include "cutscene.h"
#include "texture.h"
#include "sky.h"
#include "pres.h"
#include "draw.h"
#include "denting.h"
#include "cosmetic.h"
#include "pedest.h"
#include "spool.h"
#include "map.h"
#include "objanim.h"
#include "handling.h"
#include "drivinggames.h"
#include "bomberman.h"
#include "players.h"
#include "ai.h"
#include "civ_ai.h"
#include "cop_ai.h"
#include "camera.h"
#include "overlay.h"
#include "debris.h"
#include "job_fx.h"
#include "director.h"
#include "convert.h"
#include "tile.h"
#include "overmap.h"
#include "motion_c.h"
#include "dr2roads.h"
#include "models.h"
#include "cars.h"
#include "objcoll.h"
#include "mc_snd.h"
#include "felony.h"
#include "leadai.h"
#include "loadsave.h"
#include "Frontend/FEmain.h"
#include "xaplay.h"
#include "shadow.h"
#include "pause.h"
#include "sysclock.h"
#include "platform.h"
#include "state.h"
#include "cutrecorder.h"

int levelstartpos[8][4] = {
	{ 4785, -1024, -223340, 0},
	{ -223276, 2048, -235167, 0},
	{ 230347, -1024, 704030, 0},
	{ 91631, -1024, -347175, 0},

	// what?
	{ 148808, 6163, -112000, 0},
	{ -170000, 6163, 361000, 0},
	{ -10500, -6163, -22144, 0},
	{ -8995, -6163, 63655, 0},
};

XZPAIR gStartPos = { 0 };

enum LevLumpType
{
	// known lumps indexes
	LUMP_MODELS = 1,			// level models
	LUMP_MAP = 2,				// map info

	LUMP_TEXTURENAMES = 5,		// texture name strings

	LUMP_ROADMAP = 7,			// unused lump in Driver 2
	LUMP_ROADS = 8,				// unused lump in Driver 2
	LUMP_JUNCTIONS = 9,			// unused lump in Driver 2
	LUMP_ROADSURF = 10,			// unused lump in Driver 2

	LUMP_MODELNAMES = 12,		// model name strings

	LUMP_ROADBOUNDS = 16,		// unused lump in Driver 2
	LUMP_JUNCBOUNDS = 17,		// unused lump in Driver 2

	LUMP_SUBDIVISION = 20,
	LUMP_LOWDETAILTABLE = 21,	// LOD tables for models
	LUMP_MOTIONCAPTURE = 22,	// motion capture/animation data for peds and Tanner
	LUMP_OVERLAYMAP = 24,		// overlay map
	LUMP_PALLET = 25,			// car palettes
	LUMP_SPOOLINFO = 26,		// level region spooling
	LUMP_CAR_MODELS = 28,		// car models

	LUMP_CHAIR = 33,
	LUMP_TEXTUREINFO = 34,		// texture page info and details (atlases)

	LUMP_LEVELDESC = 35,
	LUMP_LEVELDATA = 36,
	LUMP_LUMPDESC = 37,

	LUMP_STRAIGHTS2 = 40,		// road straights (AI)
	LUMP_CURVES2 = 41,

	LUMP_JUNCTIONS2 = 42,		// previously LUMP_JUNCTIONS2
	LUMP_JUNCTIONS2_NEW = 43,	// Only appear in release Driver2
};

int gStopPadReads = 0;
int gDieWithFade = 0;

// Set to 0 to skip the boot splash screens and the intro FMV, jumping
// straight to the main menu.
int gPlayBootFMV = 1;

int game_over = 0;
int saved_counter = 0;
int saved_leadcar_pos = 0;

int DawnCount = 0;
int current_camera_angle = 2048;

int scr_z = 0;
int FrameCnt = 0;

static int WantPause = 0;
static PAUSEMODE PauseMode = PAUSEMODE_PAUSE;

u_char defaultPlayerModel[2] = { 0 }; // offset 0xAA604
u_char defaultPlayerPalette = 0; // offset 0xAA606

u_int* transparent_buffer;

// system?
int gameinit = 0;
int xa_timeout = 0;

int IconsLoaded = 0;

// OVERLAY
int gLoadedOverlay = 0;

// MOTION_C
int gLoadedMotionCapture = 0;

// DRAWGAME.C ???
int FrAng = 0;
int wetness = 0;

extern SPEECH_QUEUE gSpeechQueue;

// [D] [T]
void InitModelNames(void)
{
	gHubcapModelPtr = FindModelPtrWithName("HUBCAP1");
	gCleanWheelModelPtr = FindModelPtrWithName("CLEANWHEEL");
	gFastWheelModelPtr = FindModelPtrWithName("FASTWHEEL");
	gDamWheelModelPtr = FindModelPtrWithName("DAMWHEEL");
	gPed1HeadModelPtr = FindModelPtrWithName("PEDHEAD1");
	gPed2HeadModelPtr = FindModelPtrWithName("HEAD");
	gPed3HeadModelPtr = FindModelPtrWithName("HEAD");
	gPed4HeadModelPtr = FindModelPtrWithName("HEAD");

	//gBoxModelPtr = FindModelPtrWithName("CRATE");
	//gRotorPtr = FindModelPtrWithName("ROTOR");
	gTrailblazerConeModel = FindModelPtrWithName("GREENCONE");
	gBombModel = FindModelPtrWithName("BOMB");

	MangleWheelModels();
	InitTanner();
	InitAnimatingObjects();
}

int gDemoLevel = 0;

// [D] [T]
void ProcessLumps(char* lump_ptr, int lump_size)
{
	int quit;

	int lump_type;
	int seg_size;
	int* ptr;

	int numLumps = -1;

	quit = 0;
	do {
		lump_type = *(int*)lump_ptr;
		seg_size = *(int*)(lump_ptr + 4);
		ptr = (int*)(lump_ptr + 8);

		if (lump_type == LUMP_LOWDETAILTABLE)
		{
			printInfo("LUMP_LOWDETAILTABLE: size: %d\n", seg_size);
			ProcessLowDetailTable((char*)ptr, seg_size);
		}
		else if (lump_type == LUMP_CHAIR)
		{
			printInfo("LUMP_CHAIR: size: %d\n", seg_size);
			ProcessChairLump((char*)ptr, seg_size);
		}
		else if (lump_type == LUMP_MOTIONCAPTURE)
		{
			printInfo("LUMP_MOTIONCAPTURE: size: %d\n", seg_size);
			ProcessMotionLump((char*)ptr, seg_size);
			gLoadedMotionCapture = 1;
		}
		else if (lump_type == LUMP_OVERLAYMAP)
		{
			printInfo("LUMP_OVERLAYMAP: size: %d\n", seg_size);
			ProcessOverlayLump((char*)ptr, seg_size);
			gLoadedOverlay = 1;
		}
		else if (lump_type == LUMP_MAP)
		{
			map_lump = (char*)ptr;
		}
		else if (lump_type == LUMP_SPOOLINFO)
		{
			printInfo("LUMP_SPOOLINFO: size: %d\n", seg_size);
			ProcessSpoolInfoLump((char*)ptr, lump_size);
			ProcessMapLump(map_lump, 0);

			// [A] only used in alpha 1.6
			region_buffer_xor = (cells_down >> 5 & 2U | cells_across >> 6 & 1U) << 2;
			sdSelfModifyingCode = sdSelfModifyingCode ^ (sdSelfModifyingCode ^ region_buffer_xor) & 12;
		}
		else if (lump_type == LUMP_CURVES2)
		{
			printInfo("LUMP_CURVES2: size: %d\n", seg_size);
			ProcessCurvesDriver2Lump((char*)ptr, seg_size);
		}
		else if (lump_type == LUMP_TEXTURENAMES)
		{
			printInfo("LUMP_TEXTURENAMES: size: %d\n", seg_size);
#ifndef PSX
			// we need to copy texture names
			texturename_buffer = D_MALLOC(seg_size);
			memcpy(texturename_buffer, ptr, seg_size);
#else
			// we need to copy texture names
			texturename_buffer = (char*)ptr;
#endif
		}
		else if (lump_type == LUMP_PALLET)
		{
			printInfo("LUMP_PALLET: size: %d\n", seg_size);
			palette_lump = (char*)ptr;
			palette_lump_size = seg_size;	// JERICHO: the walk's bound (see texture.c)
		}
		else if (lump_type == LUMP_TEXTUREINFO)
		{
			printInfo("LUMP_TEXTUREINFO: size: %d\n", seg_size);
			ProcessTextureInfo((char*)ptr);
		}
		else if (lump_type == LUMP_STRAIGHTS2)
		{
			printInfo("LUMP_STRAIGHTS2: size: %d\n", seg_size);
			ProcessStraightsDriver2Lump((char*)ptr, seg_size);
		}
		else if (lump_type == LUMP_JUNCTIONS2_NEW)
		{
			int cnt;

			printInfo("LUMP_JUNCTIONS2_NEW: size: %d\n", seg_size);
			ProcessJunctionsDriver2Lump((char*)ptr, seg_size, 0);

			// put junction flags if any
			cnt = 0;

			while (cnt < NumTempJunctions)
			{
				Driver2JunctionsPtr[cnt].flags = Driver2TempJunctionsPtr[cnt];
				cnt++;
			}

			gDemoLevel = 0; // [A]
		}
		else if (lump_type == LUMP_JUNCTIONS2)
		{
			int cnt;

			printInfo("LUMP_JUNCTIONS2: size: %d\n", seg_size);
			ProcessJunctionsDriver2Lump((char*)ptr, seg_size, 1);

			// put junction flags if any
			cnt = 0;

			while (cnt < NumTempJunctions)
			{
				Driver2JunctionsPtr[cnt].flags = Driver2TempJunctionsPtr[cnt];
				cnt++;
			}

			gDemoLevel = 1; // [A]
			gLoadedMotionCapture = 0;
		}
		else if (lump_type == LUMP_JUNCTIONS)
		{
			printInfo("LUMP_JUNCTIONS: size: %d\n", seg_size);
			ProcessJunctionsLump((char*)ptr, seg_size);
		}
		else if (lump_type == LUMP_CAR_MODELS)
		{
			printInfo("LUMP_CAR_MODELS: size: %d\n", seg_size);
			car_models_lump = (char*)ptr;
		}
		else if (lump_type == LUMP_MODELS)
		{
			printInfo("LUMP_MODELS: size: %d\n", seg_size);
			ProcessMDSLump((char*)ptr, seg_size);
			ProcessCarModelLump(car_models_lump, 0);
			
			InitModelNames();

			SetUpEvents(1);
		}
		else if (lump_type == LUMP_ROADMAP)
		{
			printInfo("LUMP_ROADMAP: size: %d\n", seg_size);
			NewProcessRoadMapLump(&roadMapLumpData, (char*)ptr);
		}
		else if (lump_type == LUMP_ROADS)
		{
			printInfo("LUMP_ROADS: size: %d\n", seg_size);
			ProcessRoadsLump((char*)ptr, seg_size);
		}
		else if (lump_type == LUMP_ROADBOUNDS)
		{
			printInfo("LUMP_ROADBOUNDS: size: %d\n", seg_size);
			ProcessRoadBoundsLump((char*)ptr, seg_size);
		}
		else if (lump_type == LUMP_JUNCBOUNDS)
		{
			printInfo("LUMP_JUNCBOUNDS: size: %d\n", seg_size);
			ProcessJuncBoundsLump((char*)ptr, seg_size);
		}
		else if (lump_type == LUMP_SUBDIVISION)
		{
			printInfo("LUMP_SUBDIVISION: size: %d\n", seg_size);
			ProcessSubDivisionLump((char*)ptr, seg_size);
		}
		else if (lump_type == LUMP_ROADSURF)
		{
			printInfo("LUMP_ROADSURF: size: %d\n", seg_size);
		}
		else if (lump_type == LUMP_MODELNAMES)
		{
			printInfo("LUMP_MODELNAMES: size: %d\n", seg_size);
			modelname_buffer = (char*)ptr;
		}
		else if (lump_type == 0xff)
		{
			quit = true;
		}
		else
		{
			printInfo("ERROR - unknown lump type %d\n", lump_type);
			numLumps = lump_type;

			lump_ptr += 4;
			continue;
		}

		lump_ptr = (char*)ptr + ((seg_size + 3) & ~0x3); // aligned to 4-byte boundary

		if (quit)
			return;

		numLumps--;
	} while (numLumps != 0);
}

// [D] [T]
void LoadGameLevel(void)
{
	char* malloc_lump;
	int nsectors;
	int sector;

	seated_pedestrian = NULL;
	LoadCosmetics(GameLevel);

	if (gMultiplayerLevels == 0)
	{
		if (gTimeOfDay == TIME_NIGHT)
			SetCityType(CITYTYPE_NIGHT);
		else
			SetCityType(CITYTYPE_DAY);
	}
	else
	{
		if (gTimeOfDay == TIME_NIGHT)
			SetCityType(CITYTYPE_MULTI_NIGHT);
		else
			SetCityType(CITYTYPE_MULTI_DAY);
	}

	ReportMode(0);

	sector = citylumps[GameLevel][CITYLUMP_DATA1].x / CDSECTOR_SIZE;
	nsectors = citylumps[GameLevel][CITYLUMP_DATA1].y / CDSECTOR_SIZE;

	loadsectors((char*)_primTab1, sector, nsectors);

	sector += nsectors;

	// CITYLUMP_DATA1 - load-time lump
	ProcessLumps((char*)_primTab1 + 8, nsectors * CDSECTOR_SIZE);
	
	// CITYLUMP_TPAGE is right next after DATA1
	LoadPermanentTPages(&sector);

	sector = citylumps[GameLevel][CITYLUMP_DATA2].x / CDSECTOR_SIZE;
	nsectors = citylumps[GameLevel][CITYLUMP_DATA2].y / CDSECTOR_SIZE;

	D_MALLOC_BEGIN();
	malloc_lump = D_MALLOC(nsectors * CDSECTOR_SIZE);
	D_MALLOC_END();

	loadsectors(malloc_lump, sector, nsectors);

	sector += nsectors;
	
	// CITYLUMP_DATA2 - in-memory lump
	ProcessLumps(malloc_lump + 8, (nsectors * CDSECTOR_SIZE));	

	SpoolLumpOffset = citylumps[GameLevel][CITYLUMP_SPOOL].x;

	//Init_Reflection_Mapping();	// [A] I know that this is obsolete and used NOWHERE
	InitDebrisNames();
	InitShadow();
	//InitTextureNames();			// [A] I know that this is obsolete and used NOWHERE
	
#if USE_PC_FILESYSTEM
	extern int gContentOverride;

	if (gContentOverride)
	{
		// [A] override textures
		LoadPermanentTPagesFromTIM();
	}
#endif

	// JERICHO-HOOK: an imported city's car textures go in last, after the .TIM
	// override pass has rewritten every slot that is not 0xFF - so nothing can
	// rewrite the slots they claim. No-op without an import.
	LoadImportedTPages();

	ReportMode(1);
}

// [D] [T]
void State_GameInit(void* param)
{
	STREAM_SOURCE* plStart;
	int i, musicType;
	char padid;

	if (NewLevel)
	{
#if USE_CRT_MALLOC
		sys_freeall();
		malloctab = D_MALLOC(0x200000);
#endif // USE_CRT_MALLOC
		
		mallocptr = (char*)malloctab;

		// 4 regions, 1024 packed cell pointers
		D_MALLOC_BEGIN();
		packed_cell_pointers = D_MALLOC(1024 * 4);
		D_MALLOC_END();
	}
	else
	{
		SetPleaseWait(NULL);
	}

	gameinit = 1;

	InitGameVariables();
	InitEvents();
	InitPadRecording();
	InitSpeechQueue(&gSpeechQueue);

	if (NewLevel)
	{
		leadAIRequired = 0;
		leadAILoaded = 0;
		pathAILoaded = 0;
	}

	LoadMission(gCurrentMissionNumber);

	if (gCurrentMissionNumber == 38)
		residentCarModels[SPECIAL_CAR_SLOT] = 9;

	if (GameType == GAME_MISSION)
		SetupFadePolys();

	if (NewLevel)
		ShowLoadingScreen(LoadingScreenNames[GameLevel], 1, 36);

	if (AttractMode)
	{
		TriggerInGameCutscene(0);
		NoPlayerControl = 1;
	}

	ResetSound();

	LockChannel(0);
	LockChannel(1);
	LockChannel(2);

	if (NumPlayers == 2)
	{
		LockChannel(3);
		LockChannel(4);
		LockChannel(5);
#ifdef DEBUG
		printInfo("*---LOCKED P2 CHANS---*\n");
#endif
	}

	if (NewLevel != 0)
	{
		ShowLoading();
		LoadLevelSFX(gCurrentMissionNumber);
	}

	PauseSound();
	ThisMotion = 0;

	// [A] Driver 1 music support
#ifndef PSX
	if (gDriver1Music)
	{
		if (GameType == GAME_TAKEADRIVE)
		{
			if(GameLevel == 0)
				musicType = 0 + (gCurrentMissionNumber & 1);
			else if (GameLevel == 1)
				musicType = 5 + (gCurrentMissionNumber & 1);
			else if (GameLevel == 2)
				musicType = 2 + (gCurrentMissionNumber & 1) * 5;
			else if (GameLevel == 3)
				musicType = 3 + (gCurrentMissionNumber & 1);
		}
		else
		{
			musicType = gCurrentMissionNumber % 8;
		}
	}
	else 
#endif
	if (GameLevel == 1)
	{
		musicType = 1;

		if ((gCurrentMissionNumber & 1U) != 0)
			musicType = 5;
	}
	else if (GameLevel == 0)
	{
		musicType = 2;

		if ((gCurrentMissionNumber & 1U) != 0)
			musicType = 6;
	}
	else if (GameLevel == 2)
	{
		musicType = 0;

		if ((gCurrentMissionNumber & 1U) == 0)
			musicType = 3;
	}
	else if (GameLevel == 3)
	{
		musicType = 4;

		if ((gCurrentMissionNumber & 1U) != 0)
			musicType = 7;
	}

	InitMusic(musicType);

	if (NewLevel == 0)
	{
		if (IconsLoaded == 0)
			ReloadIcons();

		IconsLoaded = 1;
		SetUpEvents(0);
	}
	else
	{
		LoadGameLevel();
		IconsLoaded = 1;
		gSnowScenery = jer_config_get_bool("christmasevent", "scenery", 0);
		gSnowIce = jer_config_get_bool("christmasevent", "ice", 0);
		LoadSky();
		LoadFont(NULL);
	}

	ClearMem((char*)car_data, sizeof(car_data));
	jer_car_palette_init();	// JERICHO: per-instance car colours are all inert again

	MainPlayer.spoolXZ = (VECTOR*)car_data[0].hd.where.t;
	car_data[0].hd.where.t[0] = PlayerStartInfo[0]->position.vx;
	car_data[0].hd.where.t[2] = PlayerStartInfo[0]->position.vz;

	CalcObjectRotationMatrices();
	InitialiseDenting();

	cameraview = 0;

	if (gLoadedMotionCapture != 0)
		InitPedestrians();

	InitSpooling();
	InitMap();
	InitSpecSpool();

	if (NewLevel == 0 && allowSpecSpooling == 1)
	{
		QuickSpoolSpecial();
	}

	int_garage_door();
	SpoolSYNC();

	InitialiseCarHandling();
	ClearMem((char*)player, sizeof(player));

	InitDrivingGames();
	InitThrownBombs();

	for (i = 0; i < numPlayersToCreate; i++)
	{
		plStart = PlayerStartInfo[i];
		padid = -i;

		gStartOnFoot = (plStart->type == 2);

		if (i < NumPlayers)
			padid = i;

		InitPlayer(&player[i], &car_data[i], plStart->controlType, plStart->rotation, (LONGVECTOR4 *)&plStart->position, plStart->model, plStart->palette, &padid);

		if (!(plStart->type == 2))
		{
			car_data[i].ap.damage[0] = plStart->damage[0];
			car_data[i].ap.damage[1] = plStart->damage[1];
			car_data[i].ap.damage[2] = plStart->damage[2];
			car_data[i].ap.damage[3] = plStart->damage[3];
			car_data[i].ap.damage[4] = plStart->damage[4];
			car_data[i].ap.damage[5] = plStart->damage[5];

			car_data[i].totalDamage = plStart->totaldamage;

			car_data[i].ap.needsDenting = 1;
		}
	}

	if (pathAILoaded)
		InitCops();

	// JERICHO: say whether the pursuit system is up. The small multiplayer maps (region != 0)
	// open it in LoadMission, but InitCops - and so ControlCops each frame - only runs when
	// the path AI loaded. If cops never ping in on an mp map, this line says which gate.
	printInfo("JERICHO: pursuit setup - pathAILoaded=%d CopsAllowed=%d maxCopCars=%d gMinimumCops=%d gDontPingInCops=%d\n",
		pathAILoaded, CopsAllowed, maxCopCars, gMinimumCops, gDontPingInCops);

	InitCamera(&MainPlayer);

	if (gLoadedOverlay && NoPlayerControl == 0)
	{
		InitOverlays();
		IconsLoaded = 0;
	}

	SetupRain();
	InitExObjects();

	if (NewLevel)
	{
		// alloc pointer list
		// [A] use model_tile_ptrs for this since it is only used for drawing purposes
		coplist = (CELL_OBJECT**)(model_tile_ptrs);
		pcoplist = (PACKED_CELL_OBJECT**)(model_tile_ptrs + 160);
	}

	if (NoPlayerControl == 0)
	{
		if (!_CutRec_IsOn())
			DeleteAllCameras();
	}
	else
	{
		FindNextChange(CameraCnt);
	}

	FrAng = 512;

	if (gWeather == WEATHER_RAIN)
		wetness = 7000;
	else
		wetness = 0;

	if (gTimeOfDay == TIME_DUSK)
	{
		for ( i = 0; i < MAX_CARS; i++)
			lightsOnDelay[i] = (i * 11);
	}

	tracking_car = 1;

	if (NoPlayerControl == 0)
		StoreGameFlags();

	SetReverbState(0);

	for (i = 0; i < 2; i++)
	{
		player[i].horn.request = 0;
		player[i].horn.time = 0;
		player[i].horn.on = 0;
	}

#if defined(DEBUG) || defined(PSX)
	printInfo("malloctab 0x%08x to 0x%08x (%d bytes) (Final: 0x%08x)\n", &malloctab, mallocptr, mallocptr - malloctab, mallocptr);

	if (mallocptr < malloctab + PSX_MALLOC_SIZE)
		printInfo("COOL: Level fits on blue station by %d bytes!\n", malloctab + PSX_MALLOC_SIZE - mallocptr);
	else
		printWarning("WARNING: Level too big to fit on blue station by %d bytes!\n", mallocptr - (malloctab + PSX_MALLOC_SIZE));
#endif

	gShowPlayerDamage = 1;
	InitThunder();
	GetXAData(-1);
	SetXAVolume(0);

	switch (gCurrentMissionNumber)
	{
		case 2:
		case 3:
		case 6:
		case 11:
		case 13:
		case 14:
		case 19:
		case 26:
		case 28:
		case 34:
		case 38:
			FunkUpDaBGMTunez(1);
	}

	xa_timeout = 0;

	//-------------------------
	// GameLoop start part

	if (NewLevel)
	{
#ifdef PSX
		CloseShutters(2, 320, 512);
#else
		CloseShutters(16, 320, 512);
#endif // PSX
	}

	DisableDisplay();
	SetupDrawBuffers();
	EnableDisplay();

	srand(0x1234);

	cameraview = 0;
	FrameCnt = 0;
	NoTextureMemory = 0;
	WantPause = 0;
	gDrawPauseMenus = 0;

	SpoolSYNC();

	if (CurrentGameMode != GAMEMODE_DIRECTOR)
		UnPauseSound();

	StartGameSounds();

	SetMasterVolume(gMasterVolume);
	SetXMVolume(gMusicVolume);

	CloseControllers();
	InitControllers();
	VSync(0);

	// JERICHO-HOOK: a level is starting (fresh launch, restart, or next
	// mission) — modules reset their transient state here (e.g. the sandbox
	// menu must close so it doesn't reopen unprompted). The debug run seed rides
	// along, so a module can be reproducible across runs when we ask for it.
	{
		JER_ARGS_GAME_START jerStart;

		// jer_texture: re-read every loaded texture from disk first, so art edited
		// between runs is picked up without a restart (see jer_texture.h).
		jer_texture_reload_all();

		jerStart.seed = gDebugSeed;
		jer_fire(JER_EVENT_GAME_START, &jerStart);
	}

	for (i = 0; i < 5; i++)
	{
		ReadControllers();
		VSync(0);
	}
	
#ifdef PSX
	inittimer(120);
	Clock_SystemStartUp();
#endif

	// switch to STATE_GAMELOOP
	SetState(STATE_GAMELOOP);

#ifndef PSX
	// set to 30 FPS VSync
	PsyX_SetSwapInterval(2);
	PsyX_EnableSwapInterval(1);
#endif
}

extern short paddp;
extern short padd;
unsigned short controller_bits = 0;

VECTOR lis_pos;

int gLightsOn = 0;
int NightAmbient = 0;

char CameraChanged = 0;
char CamerasSaved = 0;
char paused = 0;

char gRightWayUp = 0;	// cheat

int num_active_cars = 0;
u_int lead_pad = 0;

int numInactiveCars = 0;

VECTOR leadcar_pos;

// [D] [T]
void StepSim(void)
{
	static u_int t0; // offset 0x0
	static char t1; // offset 0x4
	static char t2; // offset 0x5

	char padAcc;
	short* playerFelony;
	int stream;
	CAR_DATA* cp;
	PLAYER* pl;
	int i, j;
	int car;
	int timeOfDay;

	if (M_BIT(gTimeOfDay) & (M_BIT(TIME_DAWN) | M_BIT(TIME_DUSK)))
	{
		DawnCount++;
	}

	// JERICHO-HOOK: top of the world step, BEFORE the car-control loop
	// reads the pads (Pads[]) and before the traffic/AI work. Modules may
	// inject/replace pad input here or block for external input (an ML
	// agent in wait-for-input lockstep); the pads they write are what the
	// CONTROL_TYPE_PLAYER branch passes to ProcessCarPad below.
	jer_fire(JER_EVENT_PRE_SIM, NULL);

	// JERICHO-HOOK: announce the local player slots (pad ids) so a network
	// module can map them to peers (see JER_ARGS_NET_PLAYERS).
	{
		JER_ARGS_NET_PLAYERS jerNetPlayers;
		int jerPadIds[MAX_PLAYERS];
		int k;

		for (k = 0; k < MAX_PLAYERS; k++)
			jerPadIds[k] = k;

		jerNetPlayers.padIds = jerPadIds;
		jerNetPlayers.max = MAX_PLAYERS;
		jerNetPlayers.count = NumPlayers;
		jer_fire(JER_EVENT_NET_PLAYERS, &jerNetPlayers);
	}

	SetUpTrafficLightPhase();
	MoveSmashable_object();
	//animate_garage_door();
	StepEvents();
	HandleMission();
	HandleInGameCutscene();
	HandleDrivingGames();

	num_active_cars = 0;

	if (NoPlayerControl && ReplayParameterPtr->RecordingEnd - 2 < CameraCnt)
	{
		ReleaseInGameCutscene();
		pauseflag = 1;
	}

	lead_pad = (u_int)controller_bits;

	playerFelony = GetPlayerFelony(&MainPlayer);

	// control cop roadblocks
	if (*playerFelony <= FELONY_ROADBLOCK_MIN_VALUE || numRoadblockCars != 0)
	{
		if (roadblockCount != 0)
		{
			roadblockCount--;
		}
	}
	else
	{
		if (roadblockCount != 0)
		{
			roadblockCount--;
		}
		else
		{
			if (copsAreInPursuit != 0 && residentCarModels[3] == 0 && gCurrentMissionNumber != 26)
				requestRoadblock = 1;

			if (roadblockCount != 0)
				roadblockCount--;
		}
	}

	// control civcars pingin/pingout
	if (requestStationaryCivCar != 1 && requestRoadblock == 0)
	{
		if (gInGameChaseActive || _CutRec_IsPlaying())
		{
			// it will use ping buffer
			// checks are done internally
			for (i = 0; i < 10; i++)
				PingInCivCar(15900);
		}
		else if (numCivCars < maxCivCars && (NumPlayers == 1 || (NumPlayers == 2 && GameType == GAME_COPSANDROBBERS)))
		{
			// make 5 tries
			for (i = 0; i < 5; i++)
			{
				if (PingInCivCar(15900))
					break;
			}
		}

		SetUpCivCollFlags();
	}
	else
	{
		distFurthestCivCarSq = 0;
	}

	numRoadblockCars = 0;
	numInactiveCars = 0;
	numParkedCars = 0;
	numActiveCops = 0;
	numCopCars = 0;
	numCivCars = 0;

	cp = car_data;

	// count cars
	while (cp < &car_data[MAX_CARS])
	{
		if (cp->controlType == CONTROL_TYPE_CIV_AI)
		{
			numCivCars++;

			if (cp->controlFlags & CONTROL_FLAG_COP)
				numCopCars++;

			if (cp->ai.c.thrustState == CIV_AI_THRUST_STOP && cp->ai.c.ctrlState == CIV_AI_CTRL_PARKED)
				numParkedCars++;

			if (cp->controlFlags & CONTROL_FLAG_COP_SLEEPING)
				numRoadblockCars++;
		}
		else if (cp->controlType == CONTROL_TYPE_PURSUER_AI)
		{
			numCopCars++;

			if (cp->ai.p.dying == 0)
			{
				numActiveCops++;
			}
		}
		else if (cp->controlType == CONTROL_TYPE_NONE)
		{
			numInactiveCars++;
		}

		cp++;
	}

	if (numRoadblockCars != 0)
		roadblockCount = roadblockDelay;

	if (requestStationaryCivCar == 0 && requestRoadblock != 0 && numRoadblockCars == 0 && maxCivCars - numCivCars > 4)
	{
		CreateRoadblock();
	}

	if (gInGameCutsceneActive == 0)
	{
		CheckSpecialSpool();
	}

	// update cars
	cp = car_data;
	while (cp < &car_data[MAX_CARS])
	{
		switch (cp->controlType)
		{
			case CONTROL_TYPE_PLAYER:
			{
				/* A slot with a NEGATIVE pad id is a REMOTE player car: the
				 * stock spawn loop gives slots >= NumPlayers a negative id
				 * (main.c: padid = -i). There is no local pad for it -- PAD
				 * Pads[] only has the two local pads -- and the replay ring
				 * must not be indexed with a negative id either, so skip
				 * both. Network input drives these cars (hook below). */
				int padId = *cp->ai.padid;

				if (padId < 0)
				{
					t0 = 0;
					t1 = 0;
					t2 = 1;
				}
				else
				{
					t0 = Pads[padId].mapped;	// [A] padid might be wrong
					t1 = Pads[padId].mapanalog[2];
					t2 = Pads[padId].type & 4;
				}

				// JERICHO-HOOK: a network session may substitute this player
				// car's input with a remote player's (see JER_ARGS_NET_INPUT).
				{
					JER_ARGS_NET_INPUT jerNetIn;
					jerNetIn.car = cp;
					jerNetIn.padId = padId;
					jerNetIn.pad = (int)t0;
					jerNetIn.handled = 0;
					jer_fire(JER_EVENT_NET_INPUT, &jerNetIn);
					if (jerNetIn.handled)
					{
						t0 = (u_int)jerNetIn.pad;

						/* t1/t2 are ProcessCarPad's (PadSteer, use_analogue)
						 * pair, and the values here have to match what a local
						 * car gets for a pointer of the same kind. A replicated
						 * pad is DIGITAL, so t2 = 0 makes the engine read t0;
						 * the old t2 = 1 said "this is an analogue pad" and
						 * paired it with t1 = 0, i.e. an analogue stick held at
						 * centre, which made a remote car ignore t0 completely
						 * -- no throttle, no steering, however hard its owner
						 * pressed. */
						t1 = 0;
						t2 = 0;
					}
				}

				// [A] handle REDRIVER2 dedicated car exit button
				if(t0 & CAR_PAD_LEAVECAR_DED)
				{
					t0 &= ~CAR_PAD_LEAVECAR_DED;
					t0 |= CAR_PAD_LEAVECAR;
				}

				/* the replay ring only covers the two LOCAL pads */
				if (padId >= 0)
				{
					if (NoPlayerControl == 0)
					{
						if (gStopPadReads)
						{
							t0 = CAR_PAD_BRAKE;

							if (cp->hd.wheel_speed <= 0x9000)
								t0 = CAR_PAD_HANDBRAKE;

							t1 = 0;
							t2 = 1;
						}

						cjpRecord(padId, &t0, &t1, &t2);
					}
					else
					{
						cjpPlay(padId, &t0, &t1, &t2);
					}
				}

				ProcessCarPad(cp, t0, t1, t2);
				break;
			}
			case CONTROL_TYPE_CIV_AI:
				/* JERICHO: a car the player bailed out of coasts (no brake, no handbrake, steering as
				 * left) until it is nearly stopped or 12 s pass, then the normal civilian AI takes it */
				if (gJerCoastCarId == cp->id && FrameCnt < gJerCoastUntil && ABS(FIXEDH(cp->hd.wheel_speed)) > 3)
				{
					cp->thrust = 0;
					cp->handbrake = 0;
				}
				else
				{
					if (gJerCoastCarId == cp->id)
						gJerCoastCarId = -1;

					CivControl(cp);
				}
				break;
			case CONTROL_TYPE_PURSUER_AI:
				CopControl(cp);
				break;
			case CONTROL_TYPE_LEAD_AI:
				t2 = 0;
				t1 = 0;
				t0 = 0;

				t0 = FreeRoamer(cp);

				if (t0 == 0)
				{
					cp->handbrake = 1;
					cp->wheel_angle = 0;
				}
				else
				{
					ProcessCarPad(cp, t0, t1, t2);
				}

				break;
			case CONTROL_TYPE_CUTSCENE:
				if (!_CutRec_RecordCarPad(cp, &t0, &t1, &t2))
					cjpPlay(-*cp->ai.padid, &t0, &t1, &t2);
			
				ProcessCarPad(cp, t0, t1, t2);
		}

		StepCarPhysics(cp);
		cp++;
	}

	// Update players
	for (i = 0; i < MAX_PLAYERS; i++)
	{
		pl = &player[i];

		if (pl->playerType != PLAYER_TYPE_PEDESTRIAN)
			continue;

		stream = pl->padid;

		if (stream < 0) // Is cutscene stream?
		{
			if (!_CutRec_RecordPad(pl, &t0, &t1, &t2) && cjpPlay(-stream, &t0, &t1, &t2) != 0)
				ProcessTannerPad(pl->pPed, t0, t1, t2);

			continue;
		}

		if (Pads[stream].type == 4)
		{
			padAcc = Pads[stream].mapanalog[3];

			// walk back
			if (padAcc < -64)
			{
				if(padAcc < -100)
					Pads[stream].mapped |= 0x1000;
				else
					Pads[stream].mapped |= 0x1008;
			}
			else if (padAcc > 32)
			{
				stream = pl->padid;
				Pads[stream].mapped |= 0x4000;
			}
		}

		t0 = Pads[stream].mapped;
		t1 = Pads[stream].mapanalog[2];
		t2 = Pads[stream].type & 4;

		// [A] handle REDRIVER2 dedicated car entry button
		if (t0 & TANNER_PAD_ACTION_DED)
		{
			t0 &= ~TANNER_PAD_ACTION_DED;
			t0 |= TANNER_PAD_ACTION;
		}

		if (NoPlayerControl == 0)
		{
			if (gStopPadReads)
			{
				t2 = 0;
				t1 = 0;
				t0 = 0;
			}

			cjpRecord(stream, &t0, &t1, &t2);
		}
		else
		{
			if (cjpPlay(stream, &t0, &t1, &t2) == 0)
				continue;
		}

		// JERICHO-HOOK: modules may rewrite the on-foot pad before it drives
		// the ped (camera-relative movement, aim gating). pad is in/out; the
		// analog sticks are signed -128..127; cameraYaw is the current camera
		// facing (0..4095) so movement can be remapped relative to the view.
		{
			JER_ARGS_PED_INPUT jerPad;

			jerPad.player = pl;
			jerPad.pad = t0;
			/* the movement channels are mapanalog[2]/[3] in BOTH swap
			 * configurations (analog[2]/[3] are the left stick per
			 * PsyX_pad.cpp; swap_analog just feeds the physical right
			 * stick into those channels) — read them from the pad struct
			 * DIRECTLY: t1 was the left-stick X but cjpRecord() overwrites
			 * it (steering nibble / 0) before we get here, which is
			 * exactly why left/right analog presses were never detected
			 * on foot */
			jerPad.stickX = Pads[stream].mapanalog[2];	/* left-stick X */
			jerPad.stickY = Pads[stream].mapanalog[3];	/* left-stick Y */
			/* camera_angle.vy is the engine's signed view angle; the event
			 * documents a 0..4095 camera FACING, so hand it the forward
			 * heading (-vy), not the raw signed value */
			jerPad.cameraYaw = (-camera_angle.vy) & 0xfff;

			jer_fire(JER_EVENT_PED_INPUT, &jerPad);

			t0 = jerPad.pad;
			/* stickX is in/out: modules that own the on-foot heading zero
			 * it so ProcessTannerPad does not re-add analog steering (which
			 * turns dir.vy behind the module's back, even with the stick
			 * inside the movement deadzone) */
			t1 = (char)jerPad.stickX;
		}

		ProcessTannerPad(pl->pPed, t0, t1, t2);
	}

	if (requestStationaryCivCar == 1 && (numCivCars < maxCivCars || (PingOutCar(&car_data[furthestCivID]), numCivCars < maxCivCars)))
	{
		requestStationaryCivCar = 0;
	}

	if (!game_over)
	{
		if(pathAILoaded)
			ControlCops();

		if (gLoadedMotionCapture)
			HandlePedestrians();
	}

	GlobalTimeStep();
	UpdatePlayers();
	DoScenaryCollisions();
	CheckPlayerMiscFelonies();

	CameraCnt++;

	pl = player;

	// deal with car horns
	for (i = 0; i < NumPlayers; i++)
	{
		int playerCarId;

		playerCarId = pl->playerCarId;

		if (playerCarId >= 0)
		{
			if (pl->horn.on == 0)
			{
				if (CarHasSiren(car_data[playerCarId].ap.model) == 0 && pl->pPed == NULL)
				{
					stream = i != 0 ? 5 : 2;
					StopChannel(stream);

					pl->horn.request = 0;
					pl->horn.time = 0;
				}
			}
			else
			{
				int spuKeys;

				spuKeys = SPU_KEYCH(i != 0 ? 5 : 2);

				if (SpuGetKeyStatus(spuKeys) == 0)
				{
					if (CarHasSiren(car_data[pl->playerCarId].ap.model) == 0 && pl->pPed == NULL && pl->horn.request == 0)
						pl->horn.request = 1;

					pl->horn.time = 11;
				}

			}

			DealWithHorn(&pl->horn.request, i);
		}
		pl++;
	}

	SoundTasks();

	static int stupid_logic[4];

#if MAX_TYRE_TRACK_PLAYERS > 2
	if (gInGameCutsceneActive != 0)
	{
		for (i = 0; i < 4; i++)
		{
			stupid_logic[i] = player[i + NumPlayers].playerCarId;
		}
	}
	else
#endif
	{
		// "Car Bomb"?
		if (gInGameCutsceneActive != 0 && gCurrentMissionNumber == 23 && gInGameCutsceneID == 0)
			stupid_logic[0] = 2;
		else
			stupid_logic[0] = MainPlayer.playerCarId;

		stupid_logic[1] = SecondPlayer.playerCarId;
		stupid_logic[2] = gThePlayerCar;
		stupid_logic[3] = MainPlayer.targetCarId; // [A]
	}

	for (i = 0; i < 3; i++)
	{
		for (j = i+1; j < 4; j++)
		{
			if (stupid_logic[i] == stupid_logic[j])
				stupid_logic[j] = -1;
		}
	}

	for (car = 0, i = 0; car < 4; car++)
	{
		if (stupid_logic[car] != -1 && SilenceThisCar(car) == 0)
		{
			CheckCarEffects(&car_data[stupid_logic[car]], i);
			SwirlLeaves(&car_data[stupid_logic[car]]);
			
			i++;
		}
	}

	// save car positions
	if (gStopPadReads == 1 && lead_car != 0)
	{
		saved_counter++;

		if (saved_counter > 20 && saved_leadcar_pos == 0)
		{
			leadcar_pos.vx = car_data[lead_car].hd.where.t[0];
			leadcar_pos.vy = car_data[lead_car].hd.where.t[1];
			leadcar_pos.vz = car_data[lead_car].hd.where.t[2];

			saved_leadcar_pos = 1;
		}
	}

	// XA playback timeout
	if (gInGameCutsceneActive == 0 && XAPrepared())
	{
		xa_timeout--;

		if (xa_timeout == 0)
		{
			StopXA();
			UnprepareXA();
			StartSpooling();
		}
	}
}

// [A] checks VSync if can time step
// JERICHO: times the PC step gate gave up a backlog (3+ steps behind) and
// resynced to now; the handling probe reports it per second.
unsigned int gJerStepGateResyncs = 0;

int FilterFrameTime()
{
#ifdef PSX
	static int frame = 0;

	// always stay 30 FPS (2 vblanks)
	if (VSync(-1) - frame < 2)
		return 0;

	frame = VSync(-1);

	return 1;
#else
	// JERICHO: gate the SIM on real milliseconds, not on the vblank counter.
	//
	// The counter is a simulation of PSX vblanks: PsyCross advances it from a
	// spinning interrupt thread, and the BACKSPACE debug fast-forward advances it
	// EXTRA times per call. Two consequences, both measured:
	//
	//   * a latched fast-forward ran the sim at 355 steps/second instead of 30,
	//     which reads from the driver's seat as "my car drives way too fast" and
	//     "the handling model is broken";
	//   * because the counter's fidelity depends on that thread keeping up, the
	//     step rate could also WANDER (the reported "fast forward and normal speed
	//     flip every 1-3 seconds"), with nothing in the physics changing.
	//
	// Wall-clock milliseconds have neither problem: 33 ms per step is 30 steps a
	// second no matter what the renderer is doing, and a frame skip can only make
	// the game draw less, never step more. The engine's own fast-forward still
	// works -- it multiplies STEPS PER FRAME (State_GameLoop: cnt = 7), which this
	// gate does not touch, so a deliberate fast-forward stays deliberate.
	//
	// PSX keeps the vblank gate: it has real vblanks and no PsyX_GetTicks.
	//
	// JERICHO: exact 30 Hz, no drift. The gate used to set "last = now" on every
	// step, which threw away the part of each frame past 33 ms: steps then landed on
	// whole presented frames (34.7 ms at 144 Hz = 28.8 steps/s) and two machines with
	// different refresh rates ran the sim at different speeds. It now counts steps
	// against an anchor: step n is due at anchor + n*1000/30 ms (integer maths, no
	// rounding to 33), so the remainder carries. No catch-up: at most ONE step per
	// call, as before. If the game falls 3+ steps behind (a stall, loading, a
	// debugger, alt-tab) the anchor resyncs to now instead of owing a burst.
	static unsigned int anchor;
	static unsigned int stepsSinceAnchor;
	static int started;
	unsigned int now = PsyX_GetTicks();
	unsigned int elapsed, owed;

	if (!started)
	{
		started = 1;
		anchor = now;
		stepsSinceAnchor = 0;
	}

	elapsed = now - anchor;
	owed = (unsigned int)(((unsigned long long)elapsed * 30) / 1000) + 1;	// step 0 is due at the anchor

	if (stepsSinceAnchor >= owed)
		return 0;

	if (owed - stepsSinceAnchor > 3)
	{
		gJerStepGateResyncs++;
		anchor = now;
		stepsSinceAnchor = 0;
	}

	stepsSinceAnchor++;

	// keep elapsed far from 32-bit wrap: 30000 steps is exactly 1000000 ms
	if (stepsSinceAnchor > 30000 && elapsed >= 1000000)
	{
		anchor += 1000000;
		stepsSinceAnchor -= 30000;
	}

	return 1;
#endif
}

// [D] [T]
void StepGame(void)
{
	int i;
	PLAYER* pl;

	// JERICHO: the sim-rate counter for the handling probe (inert unless
	// JERICHO_HANDLING_PROBE is set). Counted here, not per frame: State_GameLoop
	// runs this 1x normally and 7x under FastForward, which is exactly the
	// difference the probe has to be able to see.
	JerHandleProbeStepGame();

	if (CameraCnt == 3 && !pauseflag)
		StartXM(gDriver1Music);

	if (doSpooling)
	{
		CheckValidSpoolData();
		ControlMap();
	}

	if (gTimeOfDay == TIME_NIGHT)
		PreLampStreak();

	if ((padd & 0x2000U) && (padd & 0x8000U))
		padd &= ~0xA000;

	controller_bits = padd;

	for (i = 0; i < NumPlayers; i++)
	{
		pl = &player[i];
		if (pl->horn.time == 0 || pl->horn.on == 0)
			pl->horn.time = 0;
		else
			pl->horn.time--;
	}

	ModifyCamera();

	lis_pos = camera_position;

	// update colours of ambience
	if (gTimeOfDay == TIME_DAWN)
	{
		NightAmbient = (DawnCount >> 7) + 26;
		gLightsOn = (DawnCount < 4000);

		if (NightAmbient > 96)
			NightAmbient = 96;
	}
	else if (gTimeOfDay == TIME_DAY)
	{
		gLightsOn = 0;

		if (gWeather - 1U > 1)
			NightAmbient = 128;
		else
			NightAmbient = 78;
	}
	else if (gTimeOfDay == TIME_DUSK)
	{
		if (DawnCount < 3000)
		{
			gLightsOn = 0;
		}
		else
		{
			gLightsOn = 1;

			for (i = 0; i < MAX_CARS; i++)
			{
				if (lightsOnDelay[i] > 0)
					lightsOnDelay[i]--;
			}
		}

		if (gWeather - 1U < 2)
			NightAmbient = 78 - (DawnCount >> 7);
		else
			NightAmbient = 96 - (DawnCount >> 5);

		if (NightAmbient < 45)
			NightAmbient = 45;
	}
	else if (gTimeOfDay == TIME_NIGHT)
	{
		gLightsOn = 1;
		NightAmbient = 128;
	}

	if (gWeather == WEATHER_RAIN)
	{
		DoLightning();
		DoThunder();
	}

	HandleExplosion();

	combointensity = NightAmbient | NightAmbient << 8 | NightAmbient << 0x10;

	// [CHRISTMAS] static snow cover & icy roads: re-read the mod's flags ~1/s, lift + cool the light
	if ((CameraCnt & 31) == 0)
	{
		int prevSnow = gSnowScenery;
		gSnowScenery = jer_config_get_bool("christmasevent", "scenery", 0);
		gSnowIce = jer_config_get_bool("christmasevent", "ice", 0);
		if (gSnowScenery != prevSnow)
			LoadSky();
	}

	if (gSnowScenery)
	{
		int r = NightAmbient - (NightAmbient >> 4);	// slightly cold, desaturated: small red-down / blue-up
		int b = NightAmbient + (NightAmbient >> 4) + 4;
		JER_ARGS_SNOW_TINT jerTint;

		if (r > 160) r = 160;
		if (b > 175) b = 175;

		// JERICHO-HOOK: let a module tint the snow cover (world CLUT bias + ambient light).
		// Pre-filled with the stock values above; no handler leaves them untouched.
		jerTint.ambient = NightAmbient;
		jerTint.clutR = jerTint.clutG = jerTint.clutB = 0;
		jerTint.lightR = r;
		jerTint.lightG = r;
		jerTint.lightB = b;
		jer_fire(JER_EVENT_GET_SNOW_TINT, &jerTint);

#define JER_CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))
		JerSnowTintSet(JER_CLAMP(jerTint.clutR, -16, 16), JER_CLAMP(jerTint.clutG, -16, 16), JER_CLAMP(jerTint.clutB, -16, 16));
		r = JER_CLAMP(jerTint.lightR, 0, 255);
		b = JER_CLAMP(jerTint.lightB, 0, 255);
		combointensity = r | JER_CLAMP(jerTint.lightG, 0, 255) << 8 | b << 0x10;	// CVECTOR order: r | g<<8 | b<<16
#undef JER_CLAMP
	}

	if (NoPlayerControl && AttractMode == 0)
		ShowReplayOptions();

	// process fast forward
	if (FastForward != 0 && CameraCnt < ReplayParameterPtr->RecordingEnd - 1)
	{
		int color;
		color = CameraCnt & 0x1f;

		if (color > 15)
			color = 32 - color;

		SetTextColour((color & 0x1f) << 3, 0, 0);
		PrintStringFeature(G_LTXT(GTXT_Fastforward), 100, 0x1e, 0x1000, 0x1000, 0);
	}

	if (NoPlayerControl == 0)
	{
		if (pad_connected < 1 && FrameCnt > 2 && bMissionTitleFade == 0 && gInGameCutsceneActive == 0)
		{
			pauseflag = 1;
			PauseSound();
		}

		if (NoPlayerControl == 0 && NoTextureMemory != 0)
			NoTextureMemory--;
	}

	CameraChanged = 0;
	old_camera_change = camera_change;

	// do camera changes
	if (gInGameCutsceneActive != 0)
		camera_change = CutsceneCameraChange(CameraCnt);
	else if (pauseflag == 0 && NoPlayerControl != 0)
		camera_change = CheckCameraChange(CameraCnt);
	else
		camera_change = 0;

	// step physics engine
	if (pauseflag)
	{
		if (!NoPlayerControl && !AttractMode && !game_over)
		{
			if (pad_connected < 1)
				EnablePause(PAUSEMODE_PADERROR);
			else
				EnablePause(PAUSEMODE_PAUSE);
		}
		else if(quick_replay && !paused)
		{
			WantPause = 1;
			PauseMode = (PAUSEMODE)gMissionCompletionState;
		}

		paused = 1;
	}
	else
	{
		// JERICHO-HOOK: the world step is an override slot, so modules can
		// time-scale or replace it (default = the builtin StepSim).
		{
			void (*stepSim)(void) = (void (*)(void))jer_get_override(JER_OVERRIDE_SLOT_STEP_SIM);

			if (stepSim != NULL)
				stepSim();
			else
				StepSim();
		}

		UpdatePlayerInformation();

		if (FastForward == 0)
			ColourCycle();

		if (gDieWithFade != 0)
			gDieWithFade++;

		if (paused)
		{
			CamerasSaved = 1;
			paused = 0;
		}
	}

	if (NoPlayerControl && AttractMode == 0)
		ControlReplay();

	// player flip cheat
	if (gRightWayUp)
	{
		TempBuildHandlingMatrix(&car_data[MainPlayer.playerCarId], 0);
		gRightWayUp = 0;
	}

	if (AttractMode && (paddp || ReplayParameterPtr->RecordingEnd <= CameraCnt))
		EndGame(GAMEMODE_QUIT);
}

// JERICHO: ask the modules whether the game over may be armed, and cancel the engine's own
// game-over bookkeeping when one refuses. Returns 1 when it was refused.
//
// The refusal has to be the ENGINE's to honour, and cancelling the engine's own game-over
// state is what makes it a real refusal rather than a pause nobody opens:
//
//   * Mission.gameover_delay - the mission's death route calls
//     SetMissionOver(PAUSEMODE_GAMEOVER) (gameover_delay = 60) and then HandleGameOver calls
//     EnablePause EVERY frame once the delay reaches 0, so a refusal that left it set would
//     refuse forever, and a handler that respawns would respawn forever with it.
//   * gStopPadReads - HandleGameOver sets the game-over LOCK on the controls on its way to
//     the pause, and nothing clears it when the pause never opens (the normal path clears it
//     leaving the pause menu). Left set, the player respawns into a car they cannot drive:
//     "the controls were never released from the game over lock".
//
// The DEATH FADE is not this function's to drop: CheckForPause owns gDieWithFade.
static int JerGameOverRefused(void)
{
	JER_ARGS_PAUSE_MENU jerOver;

	jerOver.action = JER_PAUSE_GAMEOVER;
	jerOver.result = NULL;
	jerOver.value = 0;

	if (jer_fire(JER_EVENT_PAUSE_MENU, &jerOver) != JER_RESULT_STOP)
		return 0;

	Mission.gameover_delay = -1;
	gStopPadReads = 0;

	// Logged once per refusal, and a refusal happens once per death now that the delay is
	// cancelled above - so this is the line that says the whole refusal landed (fade dropped
	// by the caller, delay cancelled and controls released here), rather than leaving "why
	// can I not drive" to be rediscovered.
	printInfo("JERICHO: game over REFUSED by a module - the game-over delay is cancelled and the control lock released\n");

	return 1;
}

// [D] [T]
void CheckForPause(void)
{
	int ret;

	if (gDieWithFade == 16 && (quick_replay || !NoPlayerControl))
	{
		/* The player is dead (or dying in a way the mission asked for): the
		 * pursuit is over, whoever ends up handling the game over. A module that
		 * refuses it turns this into a RESPAWN, and the cops must not still be
		 * ramming the spot they put the car back on. */
		ReleasePursuingCopsToTraffic();

		if (JerGameOverRefused())
		{
			// Not a game over: the fade is what blackens the screen, so it goes with the
			// refusal, and gDieWithFade == 0 lets the car's own state decide if it re-arms
			// (which a handler that respawned has already fixed).
			gDieWithFade = 0;
		}
		else
		{
			PauseMode = PAUSEMODE_GAMEOVER;
			WantPause = 1;

			gDieWithFade = 32;
		}
	}

	// check pads for pause here
	if (AttractMode == 0 && pauseflag == 0)
	{
		if (FrameCnt > 2)
		{
			if (NumPlayers == 1)
			{
				if (paddp == MPAD_START && bMissionTitleFade == 0) // [A] && gInGameCutsceneActive == 0)		// allow pausing during cutscene
				{
					// JERICHO-HOOK: a module may replace the engine pause menu
					// (e.g. the sandbox overlay). It claims the START press by
					// returning JER_RESULT_STOP, and the engine pause never opens.
					JER_ARGS_PAUSE_MENU jerPause;

					jerPause.action = JER_PAUSE_OPEN;
					jerPause.result = NULL;
					jerPause.value = 0;

					if (jer_fire(JER_EVENT_PAUSE_MENU, &jerPause) != JER_RESULT_STOP)
						EnablePause(PAUSEMODE_PAUSE);
				}
			}
			else if (paddp == MPAD_START)
			{
				EnablePause(PAUSEMODE_PAUSEP1);
			}
			else if (NumPlayers == 2 && (Pads[1].dirnew & 0x800))
			{
				EnablePause(PAUSEMODE_PAUSEP2);
			}
		}
	}
	
	if (WantPause)
	{
		WantPause = 0;
		pauseflag = 1;

		PauseSound();
		ShowPauseMenu(PauseMode);
	}

	if (gDrawPauseMenus)
	{
		ret = UpdatePauseMenu(PauseMode);

		// JERICHO-HOOK: a module may TAKE OVER what the pause menu's answer does.
		// Multiplayer uses this to turn Restart into a soft reset -- respawn the
		// player at the world start with their car repaired, and keep the session
		// -- instead of tearing the level down under the other players. Returning
		// JER_RESULT_STOP means "I handled it": none of the endings below run, and
		// the module owns what happens next, INCLUDING unpausing, because the pause
		// menu has already closed itself. With no modules registered the fire is a
		// no-op and the vanilla behaviour is unchanged.
		if (ret != 0)
		{
			JER_ARGS_GAME_QUIT jerQuit;

			jerQuit.code = ret;

			if (jer_fire(JER_EVENT_GAME_QUIT, &jerQuit) == JER_RESULT_STOP)
				ret = 0;
		}

		switch (ret)
		{
		case MENU_QUIT_CONTINUE:
			pauseflag = 0;
			break;
		case MENU_QUIT_QUIT:
			EndGame(GAMEMODE_QUIT);
			break;
		case MENU_QUIT_RESTART:
			EndGame(GAMEMODE_RESTART);
			break;
		case MENU_QUIT_DIRECTOR:
			EndGame(GAMEMODE_DIRECTOR);
			break;
		case MENU_QUIT_QUICKREPLAY:
			EndGame(GAMEMODE_REPLAY);
			break;
		case MENU_QUIT_NEXTMISSION:
			EndGame(GAMEMODE_NEXTMISSION);
			break;
		}

		if (ret != 0 && !game_over)
		{
			UnPauseSound();
		}
	}
}

int gMultiStep = 0;

	// JERICHO: debug/test - run N gameplay frames and exit cleanly. exit() runs
	// atexit(PsyX_Shutdown) (PsyX_main.cpp), which finalises the log, so a test run
	// ends with a complete log and an exit code instead of being killed - a kill
	// discards the whole buffer and loses exactly the evidence the run existed for.
	// 0 = run forever, i.e. the normal game.
	int gExitAfterFrames = 0;
	int gRunFrames = 0;

	// JERICHO: debug/test - the run seed, passed to modules on JER_EVENT_GAME_START
	// so a module can make itself reproducible (cainescrossfire's opponent AI derives its
	// roles and roam goals from it). 0 = none given, modules seed themselves.
	int gDebugSeed = 0;

	// JERICHO: debug/test - write a screenshot (SCREENSHOT.BMP) on gameplay frame N,
	// so a visual feature can be verified headlessly instead of by pressing F12 in a
	// live session: the frame budget (-frames) ends the run, this captures one frame
	// of it on the way. -1 = never. Captured just after the frame is presented (see
	// State_GameLoop), which is where the F12 handler reads the window too.
	int gScreenshotFrame = -1;

	// JERICHO: debug/test - request the engine's own pause-menu restart on gameplay
	// frame N, so the restart lifecycle (and the palette reload bug) can be tested
	// without driving the pause menu. -1 = never. Pair with -frames M where M > N.
	int gRestartFrame = -1;

	// JERICHO: debug/test - the other two same-level re-entries the pause menu offers,
	// on gameplay frame N. They take the SAME NewLevel == 0 path as -restart
	// (glaunch.c State_GameComplete), but through GAMEMODE_REPLAY / GAMEMODE_DIRECTOR,
	// so the car/ped lifecycle can be exercised for each without a pad. -1 = never.
	int gQuickReplayFrame = -1;
	int gDirectorFrame = -1;

	// JERICHO: debug/test - the same, for FRONTEND frames. -shot counts gameplay frames
	// (gRunFrames), which never advance while the menus are up, so a menu can only be
	// captured with this. Set by -shotfront <frame>; consumed in FEmain.c.
	int gScreenshotFrameFront = -1;
	int gFrontendFrames = 0;

// JERICHO: PsyCross's VRAM dump, declared to match PsyX_render.h:183 and with C
// linkage because this project compiles its .c files as C++ - and PsyCross exports it
// from an extern "C" block. Two things cost attempts here: declaring it int (it is
// void) and declaring it without extern "C", which made the linker look for the
// mangled ?GR_SaveVRAM@@YAX... that does not exist.
#ifdef __cplusplus
extern "C"
#endif
void GR_SaveVRAM(const char* outputFileName, int x, int y, int width, int height, int bReadFromFrameBuffer);

#ifdef __cplusplus
extern "C"
#endif
int GR_ShowVRAMDebug(int scale, int rx, int ry, int rw, int rh);

// JERICHO: PsyCross's live-window screenshot (PsyX_main.cpp PsyX_TakeScreenshot) --
// glReadPixels of the window into SCREENSHOT.BMP. Declared WITHOUT extern "C" on
// purpose: unlike GR_SaveVRAM, PsyX_TakeScreenshot lives OUTSIDE PsyCross's extern "C"
// block, so the linker wants its C++-mangled name (?PsyX_TakeScreenshot@@YAXXZ). A
// plain declaration in this C++-compiled file produces exactly that.
void PsyX_TakeScreenshot(void);

// JERICHO: jer_texture.c's "a render pass is live" flag. Set around the DRAW_WORLD /
// DRAW_OVERLAY fires below so jer_texture can refuse a draw made from the wrong hook
// (see Game/C/jer_texture.c).
extern int gJerTextureRenderPass;

// JERICHO: -vramview [interval] [scale] [x y w h] - open a SECOND window showing
// the live VRAM, refreshed every frame, so a page/CLUT can be watched as it moves.
// [scale] is an integer zoom and [x y w h] the VRAM region to show (omit for the
// whole buffer - e.g. '0 512 1024 512' for just the JERICHO bottom half). Also
// re-dumps vram_live.tga every <interval> frames (default 15) for tools/vramdump.py.
int gVramViewInterval = 0;
int gVramViewCounter = 0;
int gVramViewWindowReported = 0;
int gVramViewScale = 1;
int gVramViewRegion[4] = { 0, 0, 0, 0 };

void JerichoVramViewTick(void)
{
	if (gVramViewInterval <= 0)
		return;

	// The live window, every frame.
	if (GR_ShowVRAMDebug(gVramViewScale, gVramViewRegion[0], gVramViewRegion[1],
			gVramViewRegion[2], gVramViewRegion[3]) && gVramViewWindowReported == 0)
	{
		gVramViewWindowReported = 1;
		printInfo("[vramview] live VRAM window open\n");
	}

	// The file, every N frames, for the offline palette check.
	if (++gVramViewCounter < gVramViewInterval)
		return;

	gVramViewCounter = 0;

	GR_SaveVRAM("vram_live.tga", 0, 0, 1024, 1024, 0);
}

// JERICHO: the -frames check, shared by every per-frame entry point so a debug run
// self-terminates in the FRONTEND as well as in gameplay. It used to be
// gameplay-only, which left frontend runs with no way to end except a kill - and a
// kill discards the log, which is the whole reason -frames exists.
//
// Called after each entry point's own frame guard, so the count is real frames.
void JerichoFrameTick(void)
{
	// JERICHO: -vramview - live VRAM re-dump, first thing so it runs every frame
	// (before the frame-budget early-return below).
	JerichoVramViewTick();

	// JERICHO-DIAG: on the first frame, what the player's car actually IS versus what
	// was asked for. Distinguishes "the choice never took" from "something replaced it
	// after the level start".
	//
	// ONCE, by a flag of its own. The condition used to be `gRunFrames == 0`, which is
	// only a "first frame" test when -frames set a budget: without it the counter is 0
	// for the whole run, so this printed EVERY FRAME and a normal session logged tens of
	// thousands of lines of it (which is how a leave/rejoin log becomes unreadable).
	{
		static int diagDone;

		if (!diagDone)
		{
			int resident = -1, pc;

			diagDone = 1;

			if (MainPlayer.playerCarId >= 0 && MainPlayer.playerCarId < MAX_CARS)
				resident = car_data[MainPlayer.playerCarId].ap.model;

			printInfo("JERICHO-DIAG: player slot=%d (model=%d, want=%d, startinfo[0]=%d) residents=",
				resident,
				(resident >= 0 && resident < MAX_CAR_RESIDENT_MODELS) ? residentCarModels[resident] : -1,
				wantedCar[0], (PlayerStartInfo[0] != NULL) ? PlayerStartInfo[0]->model : -9);

			for (pc = 0; pc < MAX_CAR_RESIDENT_MODELS; pc++)
				printInfo(" %d", residentCarModels[pc]);

			printInfo("\n");
		}
	}

	if (gExitAfterFrames <= 0 || ++gRunFrames < gExitAfterFrames)
		return;

	// JERICHO: one machine-readable line so a harness reads named fields instead of
	// guessing a verdict from log prose. status=ok means the run reached its frame
	// budget; a run that dies or hangs never prints this at all, which is how failure
	// is detected.
	//
	// NOTE the field names, because the old ones caused a false alarm: ap.model is a
	// RESIDENT SLOT index (it indexes gCarCleanModelPtr[MAX_CAR_RESIDENT_MODELS]), not
	// a model number. Reporting it as "car" made a player in the imported special slot
	// look domestic to anyone matching it against 'geometry from <CITY> model <n>'.
	// So: carslot is that slot, model is the model number the level has in it.
	{
		int carslot = -1;
		int model = -1;

		if (MainPlayer.playerCarId >= 0 && MainPlayer.playerCarId < MAX_CARS)
		{
			carslot = car_data[MainPlayer.playerCarId].ap.model;

			if (carslot >= 0 && carslot < MAX_CAR_RESIDENT_MODELS)
				model = residentCarModels[carslot];
		}

		printInfo("JERICHO-RUN: level=%s carslot=%d model=%d frames=%d seed=%d status=ok\n",
			LevelNames[GameLevel], carslot, model, gRunFrames, gDebugSeed);
	}

	// JERICHO: the handling verdict (steps/second + the fastest the player's car
	// got). Off unless JERICHO_HANDLING_PROBE is set. This is what separates "the
	// car is over-powered" from "the sim is running at 7x": 30 steps_per_sec is
	// stock, ~210 is FastForward.
	JerHandleProbeSummary();

	// JERICHO: the LEVEL HEAP and the car-poly arena, at the end of a run. main.c's
	// own malloctab print is behind #if DEBUG||PSX, so a release build never shows
	// it -- and the cross-city import's per-city geometry has to fit THIS heap. The
	// numbers in CROSS_CITY.md's budget come from here. whichCP is the shared car-poly
	// counter: carPolyBuffer is a fixed cap, so a second city's cars compete with
	// the level's own for it.
	if (malloctab != NULL && mallocptr != NULL)
	{
		long heapUsed = (long)(mallocptr - malloctab);

		printInfo("JERICHO-HEAP: level heap %ld/%d bytes used, %ld free; car polys %d/%d used; hot-load poly blocks %d/8 held\n",
			heapUsed, PSX_MALLOC_SIZE, (long)PSX_MALLOC_SIZE - heapUsed,
			whichCP, (200 * 2) * MAX_CAR_RESIDENT_MODELS, JerHotPolyBlocksUsed());
	}

	// JERICHO: the pixel artefact, so 'where did this page land and is it intact' can be
	// decoded rather than inferred from log lines. Gated by an environment variable so it
	// needs no option-block plumbing: JERICHO_DUMPVRAM=1.
	if (getenv("JERICHO_DUMPVRAM") != NULL)
	{
		GR_SaveVRAM("vram_dump.tga", 0, 0, 1024, 1024, 0);
		printInfo("JERICHO-RUN: wrote vram_dump.tga (1024x1024, bReadFromFrameBuffer=0)\n");
	}

	// JERICHO: where the imported pages ended up, after the level has streamed.
	CarImportDumpState();

	// JERICHO: flush before leaving. When stdout is a file (a scripted run) it is
	// fully buffered, and exit() was losing the tail - including the JERICHO-RUN
	// summary just above - so a healthy run looked like it had died early.
	fflush(stdout);
	fflush(stderr);

	exit(0);
}

// [D] [T]
void State_GameLoop(void* param)
{
	int cnt;

	/* JERICHO: TEST-ONLY (JERICHO_SKIP_CUTSCENE). The cutscene-skip branch below is
	 * taken only while a cutscene is being skipped, and the level-start cutscene clears
	 * the flag, so setting it once cannot exercise the branch. Hold it here instead --
	 * the lever is resolved once, and the per-poll cost is a single int test. */
	{
		static int jerSkipCutsceneLever = -1;

		if (jerSkipCutsceneLever < 0)
			jerSkipCutsceneLever = (getenv("JERICHO_SKIP_CUTSCENE") != NULL) ? 1 : 0;

		if (jerSkipCutsceneLever)
			gSkipInGameCutscene = 1;
	}

	if (gSkipInGameCutscene)
	{
		/* JERICHO: cutscene skipping steps the sim TOO, so it goes through the same
		 * wall-clock budget as normal play. It used to call StepGame() unconditionally
		 * -- once per iteration of the state machine, i.e. as fast as the machine could
		 * spin -- which is a second way for the sim rate to escape the 30 Hz gate. On
		 * PSX the unthrottled step was indistinguishable from the intended one; here it
		 * is whatever the CPU can do. A skipped cutscene should still run at 30 Hz,
		 * just without waiting on the character animation. */
		if (FilterFrameTime())
		{
			StepGame();
			ClearCurrentDrawBuffers();

			/* the rate line must keep reporting on this path too, or a latched-skip run
			 * would look like "no data" instead of "held at 30"; -frames must also still
			 * terminate a run that spends its whole time here. */
			JerHandleProbeFrame();
			JerichoFrameTick();
		}

		return;
	}

	if (!FilterFrameTime())
		return;

	// JERICHO-HOOK: -frames. Counted here, after the 30 fps guard, so the number is
	// real stepped gameplay frames rather than iterations of the state machine. Shared
	// with State_FrontEnd, so a frontend run self-terminates too.
	JerichoFrameTick();

	// JERICHO-HOOK: imported pages sit in slots the engine streams into, and a later
	// load pass resets the slot table - so re-claim and re-upload any that were taken
	// back. This is the fix for imported cars sampling whatever streamed in over their
	// pages, which looks like wrong UVs. A handful of compares when nothing is wrong.
	CarImportPin();

	/* JERICHO-HOOK: mirror the engine's fast-forward lock into PsyX, which owns the
	 * SECOND fast-forward path (its own BACKSPACE key handler latches a frame skip
	 * that runs the sim at render rate). Turning off only the engine's handler left
	 * that one live, and a client running the sim fast is a desync by definition --
	 * so a module that owns the clock takes BOTH. */
	PsyX_SetFastForwardLocked(FastForwardLocked);

	// JERICHO: one rate line per real second plus a line per clock-flag change, when
	// JERICHO_HANDLING_PROBE is set. Inert otherwise. Called here, after the step gate:
	// the state machine itself is polled millions of times a second and returns
	// immediately when the gate refuses, so anything per-poll would be both meaningless
	// and a measurable cost. Once per GATED frame is once per presented frame.
	JerHandleProbeFrame();

	UpdatePadData();
	CheckForPause();

	// moved from StepGame
	if (FrameCnt == 5)
		SetDispMask(1);

#ifdef PSX
	static int lastTime32Hz = 0;

	int curTime = clock_realTime.time32Hz;
	int numFrames = curTime - lastTime32Hz;

	if (FastForward)
		cnt = 7;
	else
		cnt = gMultiStep ? numFrames : 1;

	if (cnt)
		lastTime32Hz = curTime;

	// don't do more than 3 frames in non-fastforward mode
	if (!FastForward && cnt > 3)
		cnt = 0;

	while (--cnt >= 0)
	{
		if(cnt != 0)
			InitCamera(&MainPlayer);

		StepGame();
	}
#else
	/* JERICHO: BACKSPACE is a HELD key, and DisplayOverlays clears FastForward at
	 * the end of every frame (that is how the map turns its own fast-forward off).
	 * The key-down alone therefore buys exactly ONE frame; re-assert the engine
	 * flag for as long as PsyX says the key is down. PsyX owns the release (key-up,
	 * focus loss, the mp lock), so this cannot latch on after the key is released. */
	if (FastForwardLocked == 0 && PsyX_GetFastForwardHeld())
		FastForward = 1;

	cnt = FastForward ? 7 : 1;
	while (--cnt >= 0)
		StepGame();
#endif

	_CutRec_Draw();
	DrawGame();
	
	if (game_over)
		SetState(STATE_GAMECOMPLETE);

	_CutRec_Step();
}

int ObjectDrawnValue = 0;

// [D] [T]
void DrawGame(void)
{
	if (NumPlayers == 1 || NoPlayerControl)
	{
		ObjectDrawnValue = FrameCnt;
		DrawPauseMenus();

		// JERICHO-HOOK: HUD messages (jer_hud.h), drawn with the pause menu so
		// they land in the display buffer before the module overlays below.
		// JERICHO: off with the rest of the overlays (pause -> JERICHO Settings -> HUD)
		if (gDoOverlays)
			jer_hud_draw();

		// JERICHO-HOOK: the status console (jer_console.h) -- the unified
		// bottom-left stream, in-game half of the two draw sites (the other is
		// the frontend, State_FrontEnd). Single-view only, exactly like
		// jer_hud_draw and the JER_EVENT_DRAW_OVERLAY block below: NumPlayers > 1
		// is LOCAL split-screen, which neither the mp mod nor these HUDs use.
		jer_console_draw(0);

		// JERICHO-HOOK: module overlays (e.g. the sandbox menu) draw here,
		// into the display buffer like the pause menu
		gJerTextureRenderPass = 1;
		jer_fire(JER_EVENT_DRAW_OVERLAY, NULL);
		gJerTextureRenderPass = 0;

		// JERICHO-HOOK: error notices (engine + modules) -- gentle red, left
		// of the screen, for jer_error's ~5 s lifetime
		{
			int jerN = jer_error_count(), jerK;

			for (jerK = 0; jerK < jerN; jerK++)
			{
				const char* jerMsg = jer_error_at(jerK);

				if (jerMsg == NULL)
					continue;

				SetTextColour(215, 70, 70);
				PrintString((char*)jerMsg, 8, 92 + jerK * 12);
			}
		}

		RenderGame2(0);
		SwapDrawBuffers();
	}
	else
	{
		ObjectDrawnValue = FrameCnt;
		RenderGame2(0);
		SwapDrawBuffers2(0);

		ObjectDrawnValue += 16;

		DrawPauseMenus();
		
		RenderGame2(1);
		SwapDrawBuffers2(1);
	}

#ifndef PSX
	if (!FadingScreen)
		PsyX_EndScene();

	// JERICHO: -shot <frame> -- capture ONE presented frame into SCREENSHOT.BMP.
	// Done here (right after the frame is presented) because that is the point the
	// F12 handler reads the window from. One-shot, so the rest of the run is free.
	if (gScreenshotFrame >= 0 && gRunFrames >= gScreenshotFrame)
	{
		gScreenshotFrame = -1;
		PsyX_TakeScreenshot();
		printInfo("JERICHO-SHOT: wrote SCREENSHOT.BMP on frame %d\n", gRunFrames);
	}

	// JERICHO: -restart <frame> -- fire the same GAMEMODE_RESTART the pause menu
	// uses, once, so the restart lifecycle can be exercised headlessly.
	if (gRestartFrame >= 0 && gRunFrames >= gRestartFrame)
	{
		gRestartFrame = -1;
		printInfo("JERICHO-RESTART: requesting GAMEMODE_RESTART on frame %d\n", gRunFrames);
		EndGame(GAMEMODE_RESTART);
	}

	// JERICHO: -quickreplay / -director <frame> -- the other two pause-menu endings.
	// Each re-enters the SAME level (NewLevel == 0), which is the lifecycle these
	// levers exist to prove.
	if (gQuickReplayFrame >= 0 && gRunFrames >= gQuickReplayFrame)
	{
		gQuickReplayFrame = -1;
		printInfo("JERICHO-QUICKREPLAY: requesting GAMEMODE_REPLAY on frame %d\n", gRunFrames);
		EndGame(GAMEMODE_REPLAY);
	}

	if (gDirectorFrame >= 0 && gRunFrames >= gDirectorFrame)
	{
		gDirectorFrame = -1;
		printInfo("JERICHO-DIRECTOR: requesting GAMEMODE_DIRECTOR on frame %d\n", gRunFrames);
		EndGame(GAMEMODE_DIRECTOR);
	}
#endif

	FrameCnt++;
}


// [D] [T]
void EndGame(GAMEMODE mode)
{
	WantedGameMode = mode;
	game_over = 1;
}


// [D] [T]
void EnablePause(PAUSEMODE mode)
{
	// JERICHO-HOOK: the same refusal CheckForPause's death fade consults, so a game over the
	// mission asked for is refused by the same answer - one rule, both routes (see
	// JER_PAUSE_GAMEOVER). PAUSEMODE_COMPLETE never comes here: finishing a ride is not
	// dying, and how a session ends belongs to the session.
	if (mode == PAUSEMODE_GAMEOVER)
	{
		/* The game over is being decided here - including the case where a module
		 * refuses it and respawns the player instead. Either way the pursuit is
		 * over: the pursuing cops go back to ordinary traffic rather than keep
		 * ramming the player, or stop dead where they are. */
		ReleasePursuingCopsToTraffic();

		if (JerGameOverRefused())
			return;
	}

	if (quick_replay == 0 && NoPlayerControl && mode == PAUSEMODE_GAMEOVER)
		return;

	if (!pauseflag)
	{
		WantPause = 1;
		PauseMode = mode;
	}
}

// [D] [T] This is really a Psy-Q function
void SsSetSerialVol(short s_num, short voll, short volr)
{
	SpuCommonAttr attr;

	if ((s_num & 0xffU) == 0)
	{
		attr.mask = 0xc0;
		if (0x7f < voll)
			voll = 0x7f;

		if (0x7f < volr)
			volr = 0x7f;

		attr.cd.volume.left = voll * 0x102;
		attr.cd.volume.right = volr * 0x102;
	}

	if (s_num == 1)
	{
		attr.mask = 0xc00;
		if (0x7f < voll)
			voll = 0x7f;

		if (0x7f < volr)
			volr = 0x7f;

		attr.ext.volume.left = voll * 0x102;
		attr.ext.volume.right = volr * 0x102;
	}

	SpuSetCommonAttr(&attr);
}

//-------------------------------------------

/* -onfoot: defined unconditionally (the d2pl module references it from
 * every PC build config, including plain Release and emscripten; the boot
 * arguments are accepted in every config too). */
int gBootOnFoot = 0;

/* -mp: defined unconditionally (glaunch.c reads it when it computes the
 * take-a-ride mission number); the boot arguments are accepted in every
 * config. gBootMpArena selects the multiplayer map, 0..3 (0 = the
 * take-a-ride default arena, 1 = the second; 2 and 3 are reserved for maps
 * the stock game does not ship; becomes gSubGameNumber). */
int gBootMpLevel = 0;
int gBootMpArena = 0;

/* A module may take the level launch over (mp's -host starts its own session
 * level). When a module sets this during JER_EVENT_CMDLINE, the -level
 * frontend-bypass below is skipped, so the engine does not load one level and
 * then have the session load another. That double load was the "the match
 * restarts with different weather when a client joins" report, and it also let
 * the frontend's city win over the session's. */
int gBootSuppressLevel = 0;

#if !defined(PSX) && !defined(__EMSCRIPTEN__)
#include <SDL_messagebox.h>

/* --- frontend-bypass boot arguments (testing convenience) ---
 * -level <name|0-3> is the anchor; -car/-gamemode/-weather/-time need it.
 * Game mode defaults to Take a Ride when not overridden. */
static int gBootLevel = -1;		/* 0=Chicago, 1=Havana, 2=Las Vegas, 3=Rio */
static int gBootGameMode = -1;		/* GAMETYPE (default GAME_TAKEADRIVE) */
static char gBootCarStr[32];		/* raw -car value (resolved once level is known) */
static int gBootCar = -1;		/* wanted car model index */
static char gBootPackStr[64];	/* raw -pack value (resolved once the registry is up) */
static int gBootPackCity = -1;	/* city row -pack selected, or -1 */
static int gBootWeather = -1;		/* WEATHER_* or -1 = mission default */
static int gBootTime = -1;		/* TIMEOFDAY_* or -1 = mission default */

/* case-insensitive compare helper for arg values */
static int BootEq(const char* a, const char* b)
{
	while (*a != 0 && *b != 0)
	{
		char ca = *a++;
		char cb = *b++;

		if (ca >= 'A' && ca <= 'Z') ca += 32;
		if (cb >= 'A' && cb <= 'Z') cb += 32;

		if (ca != cb)
			return 0;
	}

	return *a == *b;
}

/* City row selected by -pack, or -1 when the flag was not used. Valid after
 * the frontend-bypass block has resolved the name against the city registry. */
int JerBootPackCity(void)
{
	return gBootPackCity;
}

static int BootParsePack(const char* s)
{
	int c, n;

	if (s == NULL || s[0] == 0)
		return -1;

	/* A bank may have appeared since boot; cheap, and keeps the list honest. */
	JerCityRegistryRefresh();

	n = JerCityCount();
	for (c = 0; c < n; c++)
	{
		if (!JerCityRegistered(c))
			continue;

		/* JerCityName is the registry name and the display name on this tree. */
		if (BootEq(s, JerCityName(c)))
			return c;
	}

	return -1;
}

static void BootPrintKnownPacks(void)
{
	char list[1024];
	int c, n, len = 0, first = 1;

	n = JerCityCount();
	list[0] = 0;

	for (c = 0; c < n; c++)
	{
		const char* name;
		int add;

		if (!JerCityRegistered(c))
			continue;

		name = JerCityName(c);
		if (name == NULL || name[0] == 0)
			continue;

		add = (int)strlen(name) + (first ? 0 : 2);
		if (len + add + 1 >= (int)sizeof(list))
			break;

		if (!first)
		{
			list[len++] = ',';
			list[len++] = ' ';
		}

		memcpy(list + len, name, (size_t)strlen(name));
		len += (int)strlen(name);
		list[len] = 0;
		first = 0;
	}

	printError("Known packs: %s\n", list[0] ? list : "(none registered)");
}

/* Frontend slot N (1-based) -> model number for city. Pack rows are filled
 * lazily when the car screen opens, and a -level boot never opens it, so an
 * empty table is rebuilt from the bank's own model bits (same order the
 * frontend uses). */
static int BootSlotModel(int city, int n)
{
	extern char carNumLookup[CITY_COUNT][10];
	extern unsigned JerCityCarModels(int city);
	unsigned present;
	int slot, model, any = 0;

	if (city < 0 || city >= CITY_COUNT || n < 1 || n > 10)
		return -2;

	for (slot = 0; slot < 10; slot++)
	{
		if (carNumLookup[city][slot] != 0)
			any = 1;
	}

	if (any)
		return (int)(signed char)carNumLookup[city][n - 1];

	present = JerCityCarModels(city);
	slot = 0;

	for (model = 0; model <= CAR_MODEL_LUMP_ENTRIES && slot < 10; model++)
	{
		if ((present & (1u << model)) == 0)
			continue;

		if (slot == n - 1)
			return model;

		slot++;
	}

	return -2;
}

static int BootParseLevel(const char* s)
{
	if (BootEq(s, "chicago")) return 0;
	if (BootEq(s, "havana")) return 1;
	if (BootEq(s, "vegas") || BootEq(s, "lasvegas")) return 2;
	if (BootEq(s, "rio")) return 3;

	if (s[0] >= '0' && s[0] <= '9')
	{
		int v = atoi(s);

		if (v >= 0 && v <= 3)
			return v;
	}

	return -1;
}

static int BootParseGameMode(const char* s)
{
	if (BootEq(s, "takeadrive") || BootEq(s, "free") || BootEq(s, "freeroam")) return GAME_TAKEADRIVE;
	if (BootEq(s, "pursuit") || BootEq(s, "cop")) return GAME_PURSUIT;
	if (BootEq(s, "getaway")) return GAME_GETAWAY;
	if (BootEq(s, "gaterace") || BootEq(s, "gate")) return GAME_GATERACE;
	if (BootEq(s, "checkpoint")) return GAME_CHECKPOINT;
	if (BootEq(s, "trailblazer")) return GAME_TRAILBLAZER;
	if (BootEq(s, "survival")) return GAME_SURVIVAL;
	if (BootEq(s, "copsandrobbers")) return GAME_COPSANDROBBERS;
	if (BootEq(s, "capturetheflag") || BootEq(s, "ctf")) return GAME_CAPTURETHEFLAG;

	return -1;
}

static int BootParseWeather(const char* s)
{
	if (BootEq(s, "none") || BootEq(s, "clear") || BootEq(s, "dry")) return WEATHER_NONE;
	if (BootEq(s, "rain")) return WEATHER_RAIN;
	if (BootEq(s, "wet")) return WEATHER_WET;

	return -1;
}

static int BootParseTime(const char* s)
{
	if (BootEq(s, "dawn")) return TIME_DAWN;
	if (BootEq(s, "day")) return TIME_DAY;
	if (BootEq(s, "dusk")) return TIME_DUSK;
	if (BootEq(s, "night")) return TIME_NIGHT;

	return -1;
}

void PrintCommandLineArguments()
{
	const char* argumentsMessage =
		"Example: REDRIVER2 <command> [arguments]\n\n"
		"  -ini <filename.ini> : starts game with specific configuration ini\n"
		"  -cdimage <filename.iso> : starts game with specific ISO/BIN image file\n"
		"  -forceupdatecheck : (Release_dev/Debug) always show the update screen for the latest release\n"
#ifdef DEBUG_OPTIONS
		"  -exportxasubtitles: Exports strings from XA WAV files to SBN\n"
#endif

		"  -startpos <x> <z>: Set player start position\n"
		"  -players <count> : Set player count (1 or 2)\n"
		"  -playercar <number>, -player2car <number> : set player wanted car\n"
		"  -chase <number> : using specified chase number for mission\n"
		"  -mission <number> : starts specified mission\n"
		"  -level <chicago|havana|lasvegas|rio|0-3> : boot straight into a city,\n"
		"        bypassing the frontend (game mode defaults to Take A Ride)\n"
		"  -car <number|slot1..slot10> : player car (model index or frontend slot)\n"
		"  -pack <name> : with -level and -car, use that car pack's roster\n"
		"        (e.g. -level chicago -pack \"PC CARS 2\" -car slot1)\n"
		"  -vramview [interval] [scale] [x y w h] : open a second window showing the\n"
		"        live VRAM, refreshed every frame (also re-dumps vram_live.tga every\n"
		"        <interval>, default 15, for tools/vramdump.py). [scale] is an integer\n"
		"        zoom (0 or omitted = auto-fit; the window is kept small and is\n"
		"        resizable); [x y w h] is the region to show (omit for the whole\n"
		"        buffer, or use '0 512 1024 512' for just the JERICHO bottom half)\n"
		"  -console : attach a console window showing the engine log live\n"
		"  -gamemode <takeadrive|pursuit|getaway|gaterace|checkpoint|trailblazer|\n"
		"        survival|copsandrobbers|capturetheflag> : game mode override\n"
		"  -weather <none|rain|wet> : weather override (with -level)\n"
		"                             (none is also 'clear' or 'dry')\n"
		"  -time <dawn|day|dusk|night> : time-of-day override (with -level)\n"
		"  -mp [0|1] : load the small multiplayer map instead of the full city\n"
		"        (with -level; 0 = first arena, 1 = second arena per city)\n"
		"  -replay <filename.d2rp> : starts replay from file\n"
#ifdef CUTSCENE_RECORDER
		"  -recordcutscene <filename> : starts cutscene recording session. Specify INI filename with it\n"
		"  -chaseautotest <filename> : starts chase autotesting. Specify INI filename with it\n"
#endif
		"  -nointro : disable intro screens\n"
		"  -nofmv : disable all FMVs\n"
		"  -nomods : (JERICHO) hard-disable every module for this boot, ignoring\n"
		"        modlist.ini and mod.toml defaults (diagnostic; proves zero mods)\n"
		"  -help : print this list to the terminal and exit\n"
		"  -host [port] : (mp mod) start hosting a LAN game\n"
		"  -join <ip>[:port] : (mp mod) join a LAN game\n"
		"  -testmode / -testcar <slot|n> / -testped : (testmode module) quiet\n"
		"        world + orbit camera on a car or Tanner, for asset testing\n"
		"  -mod <id> : force one module on for this boot (e.g. -mod d2pl), even if\n"
		"        JERICHO/CONFIG/modlist.ini does not list it\n"
		"  -nomod <id> : force one module off for this boot (a core module stays on)\n"
		"  -joinmods : marks a relaunch for a server's mods (with -join, -mod and\n"
		"        -nomod): the player is told those changes last this session only\n"
		"  -onfoot : start the player outside his spawn car instead of in it (a\n"
		"        module has to act on it - Caine's Crossfire swaps him out)\n";

	/* printInfo writes to the terminal *and* the log -- -help is meant to be
	 * read from a console. Never a modal dialog: this used to run on unknown
	 * arguments too, and a blocking message box here stalled headless
	 * launches. */
	printInfo("%s", argumentsMessage);
}
#endif

/*
 * JERICHO-HOOK: route the mod runtime's logs into JERICHO.log through the
 * PsyX logger (console spew in _DEBUG builds + the log file) instead of plain
 * stdout. JERICHO messages carry their own context ([jericho], [module]...),
 * so the log level is picked from the message's own keywords — a failed
 * module (DISABLED) or explicit error is an error, "warning:" is a warning,
 * everything else is informational.
 */
static void JerichoLogBridge(const char* msg)
{
	if (msg == NULL)
		return;

	if (strstr(msg, "DISABLED") != NULL || strstr(msg, "error") != NULL)
		printError("%s", msg);
	else if (strstr(msg, "warning") != NULL)
		printWarning("%s", msg);
	else
		printInfo("%s", msg);
}

void PrintCommandLineArguments(void);	/* defined further down */

/* -help must not sit behind the intro FMV and the whole engine boot: scan the
 * arguments up front, print the list to the terminal and quit. */
#include <stdio.h>
#include <stdlib.h>
/* ---- JERICHO: game-setup wizard hooks --------------------------------------
 * The wizard (SETUP_JERICHO.bat/.sh at the package root, tools/jericho_setup)
 * extracts the player's Driver discs or folders into GAMES/ and links DRIVER/,
 * DRIVER2/, EURO43/ to them. The game offers it (a) when no game files are
 * found and (b) when game data still sits in the old, hand-copied layout. Both
 * are plain SDL message boxes with ordinary file checks: they run before the
 * engine has loaded anything, and they only ever START the wizard and exit. */
static int JerFileOk(const char* path)
{
	FILE* f = fopen(path, "rb");

	if (f == NULL)
		return 0;
	fclose(f);
	return 1;
}

#if defined(_WIN32)
#define JER_SETUP_SCRIPT "SETUP_JERICHO.bat"
#else
#define JER_SETUP_SCRIPT "SETUP_JERICHO.sh"
#endif

static void JerRunSetupWizard(void)
{
#if defined(_WIN32)
	system("start \"\" \"" JER_SETUP_SCRIPT "\"");
#else
	system("sh ./" JER_SETUP_SCRIPT " >/dev/null 2>&1 &");
#endif
}

/* 1 = first button (run the wizard), 2 = second (not now), 3 = third (never) */
static int JerSetupAsk(const char* title, const char* msg, const char* yes, const char* no, const char* never)
{
	SDL_MessageBoxButtonData b[3];
	SDL_MessageBoxData d;
	int n = 0, id = 2;

	memset(b, 0, sizeof(b));
	b[n].flags = SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT; b[n].buttonid = 1; b[n].text = yes; n++;
	b[n].flags = SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT; b[n].buttonid = 2; b[n].text = no; n++;
	if (never != NULL)
	{
		b[n].flags = 0; b[n].buttonid = 3; b[n].text = never; n++;
	}
	memset(&d, 0, sizeof(d));
	d.flags = SDL_MESSAGEBOX_INFORMATION;
	d.title = title;
	d.message = msg;
	d.numbuttons = n;
	d.buttons = b;
	if (SDL_ShowMessageBox(&d, &id) < 0)
		return 2;
	return id;
}

/* Not set up (no game files where the game looks): explain the 0.14.2 GAMES/
 * layout and offer the wizard. Shown with or without the wizard script; without
 * it the box only explains. 1 = the wizard was started (exit now). */
static int JerNotSetUpScreen(const char* folder)
{
	(void)folder;
	char str[240];
	int haveWizard = JerFileOk(JER_SETUP_SCRIPT);

	snprintf(str, sizeof(str),
		"JERICHO 0.14.2 stores game files in a GAMES/ folder.\n\n"
		"Run setup (%s), or move your existing game data into GAMES/ and run setup once.",
		JER_SETUP_SCRIPT);
	if (!haveWizard)
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "JERICHO is not set up", str, NULL);
		return 0;
	}
	if (JerSetupAsk("JERICHO is not set up", str, "Run setup", "Close", NULL) != 1)
		return 0;
	JerRunSetupWizard();
	return 1;
}

/* Game data in the old hand-copied layout (DRIVER2/LEVELS and no GAMES/DRIVER2):
 * recommend migrating. 1 = the wizard was started (exit now). Asked on a normal
 * launch only; "Don't remind me" leaves JERICHO/CONFIG/setup_migrate.declined. */
static int JerMigratePrompt(void)
{
	static const char* kDecl = "JERICHO/CONFIG/setup_migrate.declined";
	int legacy2 = JerFileOk("DRIVER2/LEVELS/HAVANA.LEV") && !JerFileOk("GAMES/DRIVER2/game.json");
	int legacy1 = JerFileOk("DRIVER/LEVELS/MIAMI.LEV") && !JerFileOk("GAMES/DRIVER/game.json");
	int ans;

	if (!(legacy1 || legacy2) || !JerFileOk(JER_SETUP_SCRIPT) || JerFileOk(kDecl))
		return 0;
	ans = JerSetupAsk("JERICHO",
		"Your game files are in the old layout.\n\n"
		"Version 0.14.2 changes how game files are stored: each game now lives in its own folder under GAMES/.\n\n"
		"Run the setup wizard to migrate them to the new GAMES folder structure. "
		"The new version needs it, and the wizard keeps your files safe (it checks every copy).\n\n"
		"If you installed JERICHO inside an existing REDRIVER2 install, it is recommended to download JERICHO "
		"fresh and put it in a new folder.",
		"Run setup wizard", "Later", "Don't remind me");
	if (ans == 3)
	{
		FILE* f = fopen(kDecl, "wb");

		if (f != NULL)
			fclose(f);
		return 0;
	}
	if (ans != 1)
		return 0;
	JerRunSetupWizard();
	return 1;
}

static int JerichoEarlyHelp(int argc, char** argv)
{
	int i;

	for (i = 1; i < argc; i++)
	{
		if (!strcmp(argv[i], "-help") || !strcmp(argv[i], "-h") ||
			!strcmp(argv[i], "--help") || !strcmp(argv[i], "-?"))
		{
			PrintCommandLineArguments();
			return 1;
		}
	}

	return 0;
}

// [D] [T]
#ifdef PSX

extern "C" u_long memTab_org;
extern "C" u_long mallocTab_org;

// TODO: mapping in Linker script
//volatile u_char _memoryTab_org[0x50400]  __attribute__((aligned(0x10)));						// 0xE7000
//volatile u_char _mallocTab_org[0xD47BC /*0xC37BC*/] __attribute__((aligned(0x10)));				// 0x137400

volatile u_char* _memoryTab_org = (u_char*)&memTab_org;
volatile u_char* _mallocTab_org = (u_char*)&mallocTab_org;

volatile char* _frontend_buffer = NULL;
volatile char* _other_buffer = NULL;
volatile char* _other_buffer2 = NULL;
volatile OTTYPE* _OT1 = NULL;
volatile OTTYPE* _OT2 = NULL;
volatile char* _primTab1 = NULL;
volatile char* _primTab2 = NULL;
volatile char* _overlay_buffer = NULL;
volatile char* _replay_buffer = NULL;
volatile char* _sbank_buffer = NULL;
volatile char* malloctab = NULL;
volatile char* mallocptr = NULL;

int main(void)
#else
int redriver2_main(int argc, char** argv)
#endif // PSX
{
	/* -help short-circuits everything below */
	if (JerichoEarlyHelp(argc, argv))
		return 0;

	char** ScreenNames;
	
	char* PALScreenNames[4] = {		// [A] don't show publisher logo
	//	"GFX\\SPLASH2.TIM",
	//	"GFX\\SPLASH3.TIM",
		"GFX\\SPLASH1P.TIM",
		NULL
	};

	char* NTSCScreenNames[4] = {		// [A] don't show publisher logo
	//	"GFX\\SPLASH2.TIM",
		//"GFX\\SPLASH3.TIM",
		"GFX\\SPLASH1N.TIM",
		NULL
	};

	char* OPMScreenNames[4] = {		// [A] don't show publisher logo
		//"GFX\\OPM1.TIM",
		"GFX\\OPM2.TIM",
		"GFX\\OPM3.TIM",
		NULL
	};

	//_stacksize = 0x4000;
	//_ramsize = 0x200000;

#ifdef PSX
	printf("------REDRIVER2 STARTUP------\n");

	volatile u_char* _path_org = &_memoryTab_org[0];				// 0xE7000
	volatile u_char* _otag1_org = &_memoryTab_org[0xC000];			// 0xF3000
	volatile u_char* _otag2_org = &_memoryTab_org[0x10200];			// 0xF7200
	volatile u_char* _primTab1_org = &_memoryTab_org[0x14400];		// 0xFB400
	volatile u_char* _primTab2_org = &_memoryTab_org[0x32400];		// 0x119400
	volatile u_char* _sbnk_org = &_mallocTab_org[0x48C00];			// 0x180000
	volatile u_char* _frnt_org = &_mallocTab_org[0x88C00];			// 0x1C0000
	volatile u_char* _repl_org = &_mallocTab_org[0xC47BC];			// 0x1FABBC

	_frontend_buffer = (char*)_otag1_org;
	_other_buffer = (char*)_otag1_org;
	_other_buffer2 = (char*)_path_org;
	_OT1 = (OTTYPE*)_otag1_org;
	_OT2 = (OTTYPE*)_otag2_org;
	_primTab1 = (char*)_primTab1_org;
	_primTab2 = (char*)_primTab2_org;
	_overlay_buffer = (char*)_frnt_org;
	_replay_buffer = (char*)_repl_org;
	_sbank_buffer = (char*)_sbnk_org;
	malloctab = (char*)_mallocTab_org;

	printf("path_org = %x\n", _path_org); // 0xE7000
	printf("otag1_org = %x\n", _otag1_org); // 0xF3000
	printf("otag2_org = %x\n", _otag2_org); // 0xF7200
	printf("primTab1_org = %x\n", _primTab1_org); // 0xFB400
	printf("primTab2_org = %x\n", _primTab2_org); // 0x119400
	printf("sbnk_org = %x\n", _sbnk_org); // 0x180000
	printf("frnt_org = %x\n", _frnt_org); // 0x1C0000
	printf("repl_org = %x\n", _repl_org); // 0x1FABBC

	printf("malloctab = %x\n", malloctab);
#endif

	SetDispMask(0);

	// JERICHO-HOOK: boot the mod runtime. Route JERICHO/module logs into
	// JERICHO.log via the PsyX logger first, then activate the modules.
	// The central JERICHO framework folder (MODS + CONFIG) sits next to the
	// exe — mirrored there from the repo by premake's postbuild. Paths are
	// resolved the same way the game resolves everything else (relative to
	// the working dir, like gDataFolder); inert without compiled-in modules.
	jer_set_logger(JerichoLogBridge);

	// JERICHO-HOOK: -nomods hard-disables every module for this boot, so no
	// modlist.ini entry and no mod.toml default-enabled flag can pull one in.
	// Scanned BEFORE jer_init (which runs activation) and before the main
	// argument loop, so it works even for an unattended -level launch.
	{
		int ai;

		for (ai = 1; ai < argc; ai++)
		{
			if (!strcmp(argv[ai], "-nomods"))
			{
				jer_disable_all_modules();
				break;
			}
		}

		/* the testmode module is a debug tool, so its flags enable it: the player
		 * should not have to edit modlist.ini first. -nomods still wins. */
		for (ai = 1; ai < argc; ai++)
		{
			if (!strcmp(argv[ai], "-testmode") || !strcmp(argv[ai], "-testped") ||
				!strcmp(argv[ai], "-testcar"))
			{
				jer_force_module("testmode", 1);
				break;
			}
		}

		/* -mod <id>: force any single module on for this boot, so a test can use a
		 * module the player has not enabled without rewriting their modlist (e.g.
		 * -mod d2pl for the on-foot path). Repeatable. */
		for (ai = 1; ai + 1 < argc; ai++)
		{
			if (!strcmp(argv[ai], "-mod"))
			{
				jer_force_module(argv[ai + 1], 1);
				ai++;
			}
			/* -nomod <id>: the other direction, force one module OFF for this
			 * boot. A server's addon offer (jer_joinmods) relaunches with it for
			 * a mod the server does not run, so the player's own modlist.ini is
			 * never rewritten for one session. A core module stays on. */
			else if (!strcmp(argv[ai], "-nomod"))
			{
				jer_force_module(argv[ai + 1], 0);
				ai++;
			}
		}

		/* the command line, kept for jer_joinmods' relaunch, and -joinmods (a
		 * boot that relaunch started) noticed so the player is told which mods
		 * are on for this session only */
		jer_joinmods_boot(argc, argv);
	}

	jer_init("JERICHO");

	/* JERICHO: the runtime city banks, from JERICHO/CONFIG/cities.ini. This runs as
	 * soon as the config store exists (jer_init sets it up) and BEFORE the frontend
	 * or a level asks any city-indexed question, so a bank is a city by the time
	 * anything looks. It only reads what is on disk - a bank whose files are absent
	 * is simply not registered - and JerCityRegistryRefresh re-scans later for
	 * banks that appear or go away while the game runs. */
	JerCityRegistryInit();

	StopCallback();
	ResetCallback();
	ResetGraph(0);
	SsSetSerialVol(0, 0, 0);
	SetDispMask(0);
	SetGraphDebug(0);

	SetVideoMode(video_mode);

	CdInit();
	SsSetSerialVol(0, 0, 0);

	SpuInit();
	InitGeom();
	SetGeomOffset(160, 128);
	scr_z = 256;
	SetGeomScreen(256);
	MemCardInit(1);
	InitControllers();
	Init_FileSystem();
	InitSound();
	
	// [A] REDRIVER 2 version auto-detection
	// this is the only difference between the files on CD
#ifdef DEMO_VERSION
	ScreenNames = OPMScreenNames;
#elif NTSC_VERSION
	ScreenNames = NTSCScreenNames;

	if (!FileExists(ScreenNames[0]))
		ScreenNames[0] = PALScreenNames[0];
#elif PAL_VERSION
	ScreenNames = PALScreenNames;

	if (!FileExists(ScreenNames[0]))
		ScreenNames[0] = NTSCScreenNames[0];
#endif

#if !defined(PSX) && !defined(__EMSCRIPTEN__)
	// verify installation
	if (!FileExists("DATA\\FEFONT.BNK") || !FileExists("GFX\\FONT2.FNT"))
	{
		char str[320];
		sprintf(str, "Cannot initialize REDRIVER2\n\nGame files not found by folder '%s'\n", gDataFolder);
		printError("%s", str);
		JerNotSetUpScreen(gDataFolder);	// JERICHO: explain the GAMES/ layout; may start the setup wizard
		return -1;
	}

	// JERICHO: game data in the old hand-copied layout -> recommend the wizard
	if (argc <= 1 && JerMigratePrompt())
		return -1;

	// init language
	if (!InitStringMng())
	{
		SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "ERROR!", "Unable to load language files!\n\nSee console for details", NULL);
		return -1;
	}

	// TODO: divide game by the states, place main loop here.
	
	if (argc <= 1 && gPlayBootFMV)
#elif !defined(PSX)
	
	InitStringMng();
	
	if (gPlayBootFMV)
#endif
	{
		//PlayFMV(99);	// [A] don't show publisher logo

		ShowHiresScreens(ScreenNames, 300, 0); // [A]
		PlayFMV(0);		// play intro movie
	}

	CheckForCorrectDisc(0);
	
	// Init frontend
	LOAD_OVERLAY("FRONTEND.BIN", _overlay_buffer);

	SpuSetMute(0);

	// initializes sound system
	LoadSoundBankDynamic(NULL, 0, 0);

	InitialiseScoreTables();

	// by default go to frontend
	SetState(STATE_INITFRONTEND, (void*)2);

	LoadCurrentProfile(1);
	
#ifndef PSX	

	for (int i = 1; i < argc; i++)
	{
		/* -help prints the argument list to the terminal and exits; it replaces
		 * the old help pop-up entirely. */
		if (!strcmp(argv[i], "-help") || !strcmp(argv[i], "-h") ||
			!strcmp(argv[i], "--help") || !strcmp(argv[i], "-?"))
		{
			PrintCommandLineArguments();
			return 0;
		}

		if (!strcmp(argv[i], "-ini") || 
			!strcmp(argv[i], "-cdimage"))
		{
			i++;
		}
		else if (!strcmp(argv[i], "-nofmv"))
		{
			gNoFMV = 1;
		}
		else if (!strcmp(argv[i], "-nointro"))
		{
			// do nothing. All command line features use it
		}
		else if (!strcmp(argv[i], "-nomods"))
		{
			// JERICHO: hard-disable every module for this boot. Already applied
			// right before jer_init; recognised here so it is not reported as
			// an unknown argument.
		}
#ifdef DEBUG_OPTIONS
		else if (!strcmp(argv[i], "-exportxasubtitles"))
		{
			extern void StoreXASubtitles();
			StoreXASubtitles();
		}
#endif
		/* JERICHO: every boot argument from here down is accepted by EVERY
		 * configuration, Release included. They used to sit inside the DEBUG_OPTIONS
		 * block above - which Release does not define - so a Release build treated
		 * -level, -car, -mp, -weather, -time, -frames and the rest as UNRECOGNISED, and
		 * an unrecognised argument makes the engine log and exit before the frontend.
		 * That left the binary we SHIP impossible to drive with the rigs: every
		 * scripted launch of it died at startup and simply looked like "it does not
		 * work on release". -exportxasubtitles stays dev-only (it does its work at
		 * parse time rather than only steering the run). */
		else if (!strcmp(argv[i], "-frames"))
		{
			// JERICHO: run N gameplay frames, then exit cleanly. See gExitAfterFrames.
			if (i + 1 < argc)
				gExitAfterFrames = atoi(argv[++i]);
		}
		else if (!strcmp(argv[i], "-shotfront"))
		{
			// JERICHO: write SCREENSHOT.BMP on frontend frame N (menus, no level).
			if (i + 1 < argc)
				gScreenshotFrameFront = atoi(argv[++i]);
		}
		else if (!strcmp(argv[i], "-shot"))
		{
			// JERICHO: write SCREENSHOT.BMP on gameplay frame N (headless visual
			// check). Pair with -frames M where M > N, since the -frames exit wins.
			if (i + 1 < argc)
				gScreenshotFrame = atoi(argv[++i]);
		}
		else if (!strcmp(argv[i], "-restart"))
		{
			// JERICHO: request GAMEMODE_RESTART on gameplay frame N, so the restart
			// lifecycle can be tested headlessly. Pair with -frames M > N.
			if (i + 1 < argc)
				gRestartFrame = atoi(argv[++i]);
		}
		else if (!strcmp(argv[i], "-quickreplay"))
		{
			// JERICHO: request GAMEMODE_REPLAY on gameplay frame N (the pause menu's
			// Quick Replay), a same-level re-entry. Pair with -frames M > N.
			if (i + 1 < argc)
				gQuickReplayFrame = atoi(argv[++i]);
		}
		else if (!strcmp(argv[i], "-director"))
		{
			// JERICHO: request GAMEMODE_DIRECTOR on gameplay frame N (the pause menu's
			// Film Director), a same-level re-entry. Pair with -frames M > N.
			if (i + 1 < argc)
				gDirectorFrame = atoi(argv[++i]);
		}
		else if (!strcmp(argv[i], "-seed"))
		{
			// JERICHO: pin every module's run randomness, so two runs are diffable.
			if (i + 1 < argc)
				gDebugSeed = atoi(argv[++i]);
		}
		else if (!strcmp(argv[i], "-startpos"))
		{
			if (argc - i < 3)
			{
				printError("-startpos missing two number argument!");
				return -1;
			}

			gStartPos.x = atoi(argv[i + 1]);
			gStartPos.z = atoi(argv[i + 2]);

			i += 2;
		}
		else if (!strcmp(argv[i], "-playercar"))
		{
			if (argc - i < 2)
			{
				printError("-playercar missing number argument!");
				return -1;
			}
			wantedCar[0] = atoi(argv[i + 1]);
			i++;
		}
		else if (!strcmp(argv[i], "-player2car"))
		{
			if (argc - i < 2)
			{
				printError("-player2car missing number argument!");
				return -1;
			}
			wantedCar[1] = atoi(argv[i + 1]);
			i++;
		}
		else if (!strcmp(argv[i], "-players"))
		{
			if (argc - i < 2)
			{
				printError("-players missing number argument!");
				return -1;
			}
			NumPlayers = atoi(argv[i + 1]);
			i++;
		}
		else if (!strcmp(argv[i], "-chase"))
		{
			if (argc - i < 2)
			{
				printError("-chase missing number argument!");
				return -1;
			}

			gChaseNumber = atoi(argv[i + 1]);
			i++;
		}
		else if (!strcmp(argv[i], "-mission"))
		{
			if (argc - i < 2)
			{
				printError("-mission missing number argument!");
				return -1;
			}

			SetFEDrawMode();

			gInFrontend = 0;
			AttractMode = 0;

			gCurrentMissionNumber = atoi(argv[i + 1]);
			i++;

			GameType = GAME_TAKEADRIVE;
			SetState(STATE_GAMELAUNCH);
		}
		else if (!strcmp(argv[i], "-level"))
		{
			if (argc - i < 2)
			{
				printError("-level missing argument! (chicago|havana|lasvegas|rio|0-3)");
				return -1;
			}

			gBootLevel = BootParseLevel(argv[i + 1]);

			if (gBootLevel < 0)
			{
				printError("Unknown -level '%s'! (chicago|havana|lasvegas|rio|0-3)\n", argv[i + 1]);
				return -1;
			}

			i++;
		}
		else if (!strcmp(argv[i], "-car"))
		{
			if (argc - i < 2)
			{
				printError("-car missing argument! (model number or slot1..slot10)");
				return -1;
			}

			strncpy(gBootCarStr, argv[i + 1], sizeof(gBootCarStr) - 1);
			gBootCarStr[sizeof(gBootCarStr) - 1] = 0;
			i++;
		}
		else if (!strcmp(argv[i], "-pack"))
		{
			if (argc - i < 2)
			{
				printError("-pack missing argument! (car pack name, e.g. \"PC CARS 2\")");
				return -1;
			}

			strncpy(gBootPackStr, argv[i + 1], sizeof(gBootPackStr) - 1);
			gBootPackStr[sizeof(gBootPackStr) - 1] = 0;
			i++;
		}
		else if (!strcmp(argv[i], "-vramview"))
		{
			// Optional numeric tail: interval (default 15), scale, then x y w h of the
			// region to show. All are decimal so a following -flag stops the run.
			// scale 0 = auto-fit (the window is kept small; see GR_ShowVRAMDebug).
			int iv = 15, sc = 0, rx = 0, ry = 0, rw = 0, rh = 0;
			int got = 0;

			while (got < 6 && i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9')
			{
				int v = atoi(argv[++i]);

				switch (got)
				{
					case 0: iv = v; break;
					case 1: sc = v; break;
					case 2: rx = v; break;
					case 3: ry = v; break;
					case 4: rw = v; break;
					case 5: rh = v; break;
				}

				got++;
			}

			if (iv < 1)
				iv = 1;

			gVramViewInterval = iv;
			gVramViewScale = sc;
			gVramViewRegion[0] = rx;
			gVramViewRegion[1] = ry;
			gVramViewRegion[2] = rw;
			gVramViewRegion[3] = rh;

			printInfo("[vramview] re-dumping vram_live.tga every %d frames; window region (%d,%d) %dx%d at %s\n",
				iv, rx, ry, rw, rh, sc > 0 ? "zoom" : "auto-fit");
		}
		else if (!strcmp(argv[i], "-console"))
		{
			// JERICHO: attach a Win32 console so the engine's log is visible live. The
			// engine's printInfo already printf's (PsyX_main.cpp, the non-emscripten
			// path) as well as writing JERICHO.log, so the console shows the same
			// lines - pins, victim choices, give-backs - as they happen.
#ifdef _WIN32
			if (AllocConsole())
			{
				freopen("CONOUT$", "w", stdout);
				freopen("CONOUT$", "w", stderr);
				SetConsoleTitleA("JERICHO console");

				// JERICHO: keep it out of the way - send the console to the bottom of
				// the Z-order (behind the game window) and do not let it take focus
				// from the game.
				{
					HWND con = GetConsoleWindow();

					if (con != NULL)
						SetWindowPos(con, HWND_BOTTOM, 0, 0, 0, 0,
							SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
				}
			}

			printInfo("[console] live log console attached\n");
#else
			// POSIX has no way to attach a console to a process that is already
			// running, so there is nothing to attach - but the flag is still ACCEPTED
			// here, because an unrecognised boot argument makes the engine log and
			// exit. The log is on stdout and in JERICHO.log either way.
			printInfo("[console] -console is Windows-only; the log is on stdout and in JERICHO.log\n");
#endif
		}
		else if (!strcmp(argv[i], "-gamemode"))
		{
			if (argc - i < 2)
			{
				printError("-gamemode missing argument!");
				return -1;
			}

			gBootGameMode = BootParseGameMode(argv[i + 1]);

			if (gBootGameMode < 0)
			{
				printError("Unknown -gamemode '%s'!\n", argv[i + 1]);
				return -1;
			}

			i++;
		}
		else if (!strcmp(argv[i], "-weather"))
		{
			if (argc - i < 2)
			{
				printError("-weather missing argument! (none|rain|wet)");
				return -1;
			}

			gBootWeather = BootParseWeather(argv[i + 1]);

			if (gBootWeather < 0)
			{
				printError("Unknown -weather '%s'! (none|rain|wet)\n", argv[i + 1]);
				return -1;
			}

			i++;
		}
		else if (!strcmp(argv[i], "-time"))
		{
			if (argc - i < 2)
			{
				printError("-time missing argument! (dawn|day|dusk|night)");
				return -1;
			}

			gBootTime = BootParseTime(argv[i + 1]);

			if (gBootTime < 0)
			{
				printError("Unknown -time '%s'! (dawn|day|dusk|night)\n", argv[i + 1]);
				return -1;
			}

			i++;
		}
		else if (!strcmp(argv[i], "-onfoot"))
		{
			gBootOnFoot = 1;
		}
		else if (!strcmp(argv[i], "-mp"))
		{
			gBootMpLevel = 1;
			gBootMpArena = 0;

			/* optional arena: -mp 0..3 (mp proto 24 widened the arena id; the
			 * stock game ships two multiplayer maps per city, 0 and 1) */
			if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9')
			{
				int arena = atoi(argv[i + 1]);

				if (arena >= 0 && arena <= 3)
				{
					gBootMpArena = arena;
					i++;
				}
			}
		}
		else if (!strcmp(argv[i], "-replay"))
		{
			if (argc - i < 2)
			{
				printError("-replay missing argument!");
				return -1;
			}

			SetFEDrawMode();

			gInFrontend = 0;
			AttractMode = 0;

			char nameStr[512];
			sprintf(nameStr, "%s", argv[i + 1]);

			FILE* fp = fopen(nameStr, "rb");
			if (fp)
			{
				int replay_size = 0;
				fseek(fp, 0, SEEK_END);
				replay_size = ftell(fp);
				fseek(fp, 0, SEEK_SET);

				fread((char*)_other_buffer, replay_size, 1, fp);
				fclose(fp);

				if (LoadReplayFromBuffer((char*)_other_buffer))
				{
					CurrentGameMode = GAMEMODE_REPLAY;
					gLoadedReplay = 1;
					
					SetState(STATE_GAMELAUNCH);
				}
				else
				{
					printError("Error loading replay file '%s'!\n", nameStr);
				}
			}
			else
			{
				printError("Cannot open replay '%s'!\n", nameStr);
				return -1;
			}
			i++;
		}
#ifdef CUTSCENE_RECORDER
		else if (!strcmp(argv[i], "-chaseautotest"))
		{
			SetFEDrawMode();

			gInFrontend = 0;
			AttractMode = 0;

			InitChaseAutoTest(argv[i+1]);
			i++;
		}
		else if (!strcmp(argv[i], "-recordcutscene"))
		{
			SetFEDrawMode();

			gInFrontend = 0;
			AttractMode = 0;

			InitCutsceneRecorder(argv[i+1]);
			i++;
		}
#endif
		else if (!strcmp(argv[i], "-host"))
		{
			/* (mp mod) recognised here so it is not an "unknown argument";
			 * the module picks the value up via JER_EVENT_CMDLINE. */
			if (i + 1 < argc && argv[i + 1][0] != '-')
				i++;
		}
		else if (!strcmp(argv[i], "-join"))
		{
			/* (mp mod) host[:port] */
			if (i + 1 < argc && argv[i + 1][0] != '-')
				i++;
		}
		else if (!strcmp(argv[i], "-mpcar"))
		{
			/* (mp mod) the vehicle this machine's player wants; the module picks
			 * the value up via JER_EVENT_CMDLINE. Recognised here only so it is
			 * not an "unknown argument" -- and, unlike the engine's -car, it
			 * needs no -level, which is what a joining client can use. */
			if (i + 1 < argc && argv[i + 1][0] != '-')
				i++;
		}
		else if (!strcmp(argv[i], "-testmode") || !strcmp(argv[i], "-testped"))
		{
			/* (testmode module) no value to skip; recognised here so it is not
			 * reported as an invalid argument - the module reads the flags itself
			 * from JER_EVENT_CMDLINE, below. */
		}
		else if (!strcmp(argv[i], "-testcar"))
		{
			/* (testmode module) car slot or model number */
			if (i + 1 < argc && argv[i + 1][0] != '-')
				i++;
		}
		else if (!strcmp(argv[i], "-mod") || !strcmp(argv[i], "-nomod"))
		{
			/* (any module) force this one module on / off for the boot, whatever
			 * the modlist says - the value is a module id. Applied before jer_init. */
			if (i + 1 < argc && argv[i + 1][0] != '-')
				i++;
		}
		else if (!strcmp(argv[i], "-joinmods"))
		{
			/* (jer_joinmods) a bare marker, read before jer_init */
		}
		else if (!strcmp(argv[i], "-ccmenu"))
		{
			/* (cainescrossfire module) force the CC select flow. A bare flag -
			 * the module reads it itself from JER_EVENT_CMDLINE, below; it is
			 * recognised here so it is not reported as an invalid argument. */
		}
		else if (!strcmp(argv[i], "-forceupdatecheck"))
		{
			/* (update check, jer_update.c) read in redriver2_psxpc.cpp's early
			 * scan; recognised here so it is not reported as invalid */
		}
		else if (!strcmp(argv[i], "-cceditor"))
		{
			/* (cainescrossfire module) start in the in-game arena editor. A bare
			 * flag - the module reads it itself from JER_EVENT_CMDLINE, below;
			 * recognised here so the launcher's `-ccmenu -cceditor` is not
			 * reported as an invalid argument. (CC_EDITOR=1 does the same.) */
		}
		else
		{
			/* tell the player plainly -- the toast shows up in the frontend.
			 * No modal (a message box used to pop here and stall unattended
			 * launches) and no full-list dump: that is what -help is for. */
			jer_error("invalid command line argument: %s", argv[i]);
		}
	}
#endif // PSX

	// JERICHO-HOOK: modules may pick up their own command-line shortcuts
	// (e.g. mp's -host / -join) now the engine has parsed its own.
	{
		JER_ARGS_CMDLINE jerCl;
		jerCl.argc = argc;
		jerCl.argv = argv;
		jer_fire(JER_EVENT_CMDLINE, &jerCl);
	}

#if !defined(PSX) && !defined(__EMSCRIPTEN__)
	/* Frontend-bypass boot: -level [options...].
	 * Game mode defaults to Take A Ride; -car/-gamemode/-weather/-time all
	 * need -level. A -car "slotN" is resolved against the frontend's car
	 * table for the selected city, or against -pack's row when that flag is set.
	 *
	 * The -level options ALWAYS set the session's level globals; only the actual
	 * entry into the level is skipped when a module has taken the launch over
	 * (gBootSuppressLevel) -- otherwise the engine would load one level here and
	 * the session would load another. */
	if (gBootLevel >= 0)
	{
		if (gBootPackStr[0] != 0)
		{
			gBootPackCity = BootParsePack(gBootPackStr);

			if (gBootPackCity < 0)
			{
				printError("Unknown -pack '%s'!\n", gBootPackStr);
				BootPrintKnownPacks();
				return -1;
			}
		}

		if (gBootCarStr[0] != 0)
		{
			int carCity = (gBootPackCity >= 0) ? gBootPackCity : gBootLevel;

			if (gBootCarStr[0] >= '0' && gBootCarStr[0] <= '9')
			{
				gBootCar = atoi(gBootCarStr);
			}
			else if (strncmp(gBootCarStr, "slot", 4) == 0)
			{
				int n = atoi(gBootCarStr + 4);

				if (n >= 1 && n <= 10)
					gBootCar = BootSlotModel(carCity, n);
				else
					gBootCar = -2;
			}
			else
			{
				gBootCar = -2;
			}

			/* JERICHO: a model the lump's table cannot answer for walks off it during
			 * the load (see CAR_MODEL_LUMP_ENTRIES / ProcessCarModelLump). 13 is let
			 * through rather than refused, because the lump's own table treats 13 as
			 * its SPECIAL sentinel and remaps it (models.c); it is not a resident slot
			 * index, so a plain `-car 13` does not by itself select the special car.
			 * Anything above 13 is refused HERE, so a bad -car is a legible error
			 * instead of a crash after LUMP_CAR_MODELS - the same shape of refusal as
			 * an unknown name just below. */
			if (gBootCar > CAR_MODEL_LUMP_ENTRIES)
			{
				printError("-car %d is not a car this game has (0..%d)\n",
					gBootCar, CAR_MODEL_LUMP_ENTRIES);

				return -1;
			}

			if (gBootCar == -2)
			{
				if (gBootPackCity >= 0 && strncmp(gBootCarStr, "slot", 4) == 0)
					printError("-car %s is empty in pack '%s'\n", gBootCarStr, JerCityName(gBootPackCity));
				else
					printError("Unknown -car '%s'! (model number or slot1..slot10)\n", gBootCarStr);
				return -1;
			}
		}

		GameLevel = gBootLevel;
		GameType = (gBootGameMode >= 0) ? (GAMETYPE)gBootGameMode : GAME_TAKEADRIVE;
		NumPlayers = 1;

		{
			static const char* bootLevelNames[4] = { "chicago", "havana", "lasvegas", "rio" };

			printInfo("[boot] frontend bypass: level=%d (%s) pack=%s (%d) gamemode=%d car=%d time=%d weather=%d onfoot=%d mp=%d arena=%d\n",
				gBootLevel, bootLevelNames[gBootLevel],
				(gBootPackCity >= 0) ? JerCityName(gBootPackCity) : "-", gBootPackCity,
				(int)GameType, gBootCar, gBootTime, gBootWeather, gBootOnFoot, gBootMpLevel, gBootMpArena);
		}

		if (gBootCar >= 0)
			wantedCar[0] = gBootCar;

		if (gBootTime >= 0)
		{
			wantedTimeOfDay = gBootTime;
			gWantNight = (gBootTime == TIME_DUSK || gBootTime == TIME_NIGHT);
		}

		if (gBootWeather >= 0)
			wantedWeather = gBootWeather;

		/* GameLaunch computes the mission number from GameType/GameLevel/
		 * gWantNight/gSubGameNumber (see glaunch.c). -mp picks the
		 * multiplayer-map variant; its arena (0/1) becomes gSubGameNumber,
		 * which State_GameStart offsets by 440 to reach M58..M65 (arena 0)
		 * or M498..M505 (arena 1). */
		gCurrentMissionNumber = 0;
		gSubGameNumber = gBootMpLevel ? gBootMpArena : 0;

		if (gBootSuppressLevel)
		{
			/* A module (mp's -host) will launch this level itself once its session
			 * is ready. The globals above are what it reads to know the city, time,
			 * weather and car, so set those and stay in the frontend. */
		}
		else
		{
			SetFEDrawMode();
			gInFrontend = 0;
			AttractMode = 0;

			SetState(STATE_GAMESTART);
		}
	}
	else if (gBootLevel < 0 && (gBootCarStr[0] != 0 || gBootPackStr[0] != 0 || gBootGameMode >= 0 || gBootWeather >= 0 || gBootTime >= 0))
	{
		/* Dependent options: at least a level is required. Report it as a notice,
		 * never as a message box. This runs before the frontend, so a modal here
		 * blocks an unattended launch outright: the process sits on the box and
		 * never reaches the game at all. It is not theoretical -- a joining
		 * client that was given -car without -level looked exactly like "the
		 * client cannot connect", and the box sitting over the window was the
		 * whole cause. */
		printError("-car / -pack / -gamemode / -weather / -time need -level (e.g. -level havana)\n");
		jer_error("-car / -pack / -gamemode / -weather / -time need -level");
	}
#endif // !PSX && !EMSCRIPTEN

	DoStateLoop();

	// JERICHO-HOOK: the state loop has ended and the game is exiting --
	// modules release resources (sockets, files) here, after the last
	// state ran and before the process tears down.
	jer_fire(JER_EVENT_SHUTDOWN, NULL);

	// jer_texture: release every loaded texture (GPU textures + any VRAM pages).
	jer_texture_free_all();

#ifndef PSX
	SaveCurrentProfile(1);
#endif

	return 1;
}

// [D] [T]
void FadeScreen(int end_value)
{
	int tmp2;

	tmp2 = pauseflag;

	pauseflag = 1;
	SetupScreenFade(-32, end_value, gFastLoadingScreens ? 128 : 8);
	FadingScreen = 1;

	do {
		RenderGame();
	} while (FadingScreen);

	DrawSync(0);
	SetDispMask(0);

	pauseflag = tmp2;
}


// [D] [T]
void UpdatePlayerInformation(void)
{
	short* playerFelony;
	WHEEL* wheel;
	int i, j;
	int wheelsInWater;
	int wheelsAboveWaterToDieWithFade;
	CAR_DATA* cp;

	cp = NULL;

	PlayerDamageBar.max = MaxPlayerDamage[0];
	Player2DamageBar.max = MaxPlayerDamage[1];

	playerFelony = GetPlayerFelony(&MainPlayer);

	if (gPlayerImmune != 0)
		*playerFelony = 0;

	FelonyBar.position = *playerFelony;

	for (i = 0; i < NumPlayers; i++)
	{
		if (player[i].playerType == PLAYER_TYPE_CAR)
		{
			cp = &car_data[player[i].playerCarId];

			if (gInvincibleCar != 0)
			{
				cp->totalDamage = 0;
				ClearMem((char*)cp->ap.damage, sizeof(cp->ap.damage));
			}

			wheelsInWater = 0;
			wheelsAboveWaterToDieWithFade = 0;

			wheel = cp->hd.wheel;

			// [A] count the wheels above the water and in the water
			for (j = 0; j < 4; j++)
			{
				if ((wheel->surface & 7) == 1)
				{
					if (wheel->susCompression == 0)
						wheelsAboveWaterToDieWithFade++;
					else
						wheelsInWater++;
				}

				wheel++;
			}

			// [A] if all wheels above the water surface and we are falling down
			// fade out and end the game
			if(wheelsAboveWaterToDieWithFade > 0 && cp->hd.where.t[1] < -1000 && gDieWithFade == 0)
			{
				// fix for Havana tunnels and Chicago freeway
				if (GameLevel <= 1)
				{
					if(wheelsAboveWaterToDieWithFade == 4)
						gDieWithFade = 1;
				}
				else // car drown as usual
				{
					gDieWithFade = 1;
				}
			}

			if (wheelsInWater == 4) // apply water damage
				cp->totalDamage += MaxPlayerDamage[i] / 80;

			if (cp->totalDamage > MaxPlayerDamage[i])
				cp->totalDamage = MaxPlayerDamage[i];

			if (i == 0)
				PlayerDamageBar.position = cp->totalDamage;
			else
				Player2DamageBar.position = cp->totalDamage;
		}
		else
		{
			if (i == 0)
				PlayerDamageBar.position = 0;
			else
				Player2DamageBar.position = 0;
		}

		// die with fade on mountain race track
		if ((gCurrentMissionNumber > 479 && gCurrentMissionNumber < 482 ||
			gCurrentMissionNumber > 483 && gCurrentMissionNumber < 486) &&
			cp->hd.where.t[1] < -750 && gDieWithFade == 0)
		{
			gDieWithFade = 1;
		}
	}

	/* Host rule: damage must not survive the frame on any car. The per-player
	 * clear above only covers the local driver, which is the whole of single
	 * player and not an online match. */
	if (gInvulnerableWorld)
	{
		for (i = 0; i < MAX_CARS; i++)
		{
			cp = &car_data[i];

			if (cp->controlType == CONTROL_TYPE_NONE)
				continue;

			cp->totalDamage = 0;
			ClearMem((char*)cp->ap.damage, sizeof(cp->ap.damage));
		}
	}
}

int CurrentPlayerView = 0;

// [D] [T]
void RenderGame2(int view)
{
	POLY_F4* poly;
	int fadeColour;
	int i;
	int notInDreaAndStevesEvilLair;

	CurrentPlayerView = view;
	InitCamera(&player[view]);

#ifndef PSX
	int screenW, screenH;
	PsyX_GetScreenSize(&screenW, &screenH);

	float aspectVar = float(screenH) / float(screenW);

	FrAng = ratan2(160, float(scr_z) * aspectVar * 1.35f);

	extern void DoFreeCamera();
	DoFreeCamera();
#else
	FrAng = ratan2(160, scr_z);
#endif

	Set_Inv_CameraMatrix();
	SetCameraVector();

	SetupDrawMapPSX();
	setupYet = 0;

	if (gLoadedMotionCapture != 0)
		DrawAllPedestrians();

	// do a lot of stuff
	DisplayMissionTitle();
	DrawInGameCutscene();

	// draw events from level itself
	DrawEvents(1);

	Set_Inv_CameraMatrix();
	SetCameraVector();

	SetupDrawMapPSX();
	
	DrawDrivingGames();
	DrawThrownBombs();
	AddGroundDebris();

	// draw events that use cell object
	DrawEvents(0);

	current->ot += 10;

	DrawSmashable_sprites();
	HandleDebris();

	current->ot -= 10;

	DrawAllExplosions();

	if (AttractMode != 0)
	{
		int colour;
		colour = CameraCnt & 0x1f;

		if (colour > 15)
			colour = 32 - colour;

		SetTextColour((colour & 0x1f) << 3, 0, 0);
		PrintString(G_LTXT(GTXT_DEMO), gOverlayXPos, 15);
	}

	for (i = 0; i < 2; i++)
	{
		if (player[i].playerCarId >= 0 && 
			player[i].horn.on != 0 &&
			CarHasSiren(car_data[player[i].playerCarId].ap.model) != 0)
		{
			AddCopCarLight(&car_data[player[i].playerCarId]);
		}
	}

	if (gLoadedOverlay)
		DisplayOverlays();

	DrawMission();

	if (!FastForward && NumPlayers == 1)
		DrawLensFlare();

	// Retro calls this BSOD...
	if (gDieWithFade)
	{
		fadeColour = (gDieWithFade << 4);

		if (gDieWithFade << 4 > 255)
			fadeColour = 255;

		poly = (POLY_F4*)current->primptr;

		setPolyF4(poly);
		setSemiTrans(poly, 1);

		poly->r0 = fadeColour;
		poly->g0 = fadeColour;
		poly->b0 = fadeColour;

#ifdef PSX
		setXYWH(poly, 0, 0, 320, 256);
#else
		setXYWH(poly, -500, 0, 1200, 256);
#endif

		addPrim(current->ot + 8, poly);

		current->primptr += sizeof(POLY_F4);
		POLY_FT3* null = (POLY_FT3*)current->primptr;

		setPolyFT3(null);
		null->x0 = -1;
		null->y0 = -1;
		null->x1 = -1;
		null->y1 = -1;
		null->x2 = -1;
		null->y2 = -1;
		null->tpage = 0x40;

		addPrim(current->ot + 8, null);
		current->primptr += sizeof(POLY_FT3);
	}

	// Steven Adams and Andreas Tawn of Havana team
	notInDreaAndStevesEvilLair = Havana3DOcclusion(DrawMapPSX, (int*)&ObjectDrawnValue);

	if (notInDreaAndStevesEvilLair)
	{		
		DrawSkyDome();

		if (current->primtab - (current->primptr - PRIMTAB_SIZE) > 40000)
		{
			DoWeather(gWeather);
		}
	}

	if (current->primtab - (current->primptr - PRIMTAB_SIZE) > 37000)
	{
		DrawTyreTracks();
	}

	DrawAllTheCars(view);

	// JERICHO-HOOK: the target arrows modules registered with jer_arrow_at /
	// jer_arrow_on_car, after the cars so an arrow follows this frame's car
	// position. No slot set = nothing drawn.
	jer_arrow_draw();

	// JERICHO-HOOK: module world-space extras (projectiles, pickups) draw
	// here, mid-render with the camera matrices live, into the real OT.
	// Fires every view; no handler = no-op.
	// The bracket tells jer_texture a render pass is live: it refuses to draw
	// outside one, so a module calling from the wrong hook cannot corrupt the primtab.
	gJerTextureRenderPass = 1;
	jer_fire(JER_EVENT_DRAW_WORLD, NULL);
	gJerTextureRenderPass = 0;

#ifndef PSX

#ifdef DYNAMIC_LIGHTING
	gNumDlights = 0;
#endif

	extern void DrawDebugOverlays();

	DrawDebugOverlays();
#endif
}


// [D] [T]
void RenderGame(void)
{
	DrawGame(); // [A] was inline
	FadeGameScreen(0);
}

int Havana3DLevelDraw = -1;
int Havana3DLevelMode = -1;			// 0 = uses 1.0 LEV file, 1 = uses v1.1 LEV file

// [D] [T]
void InitGameVariables(void)
{
	InitDebris();
	InitTyreTracks();
	TargetCar = 0;

	if (NewLevel)
	{
		gLoadedOverlay = 0;
		gLoadedMotionCapture = 0;
	}

	gRainCount = 0;

	if (!NoPlayerControl || AttractMode || quick_replay)
		pauseflag = 0;
	else
		pauseflag = 1;

	FastForward = 0;
	game_over = 0;
	saved_counter = 0;
	saved_leadcar_pos = 0;
	gStopPadReads = 0;
	DawnCount = 0;
	variable_weather = 0;
	current_camera_angle = 2048;
	gDieWithFade = 0;

	pedestrianFelony = 0;	// [A] reset pedestrian felony and also cop visibility state
	CopsCanSeePlayer = 0;

	Havana3DLevelDraw = -1;

	srand(0x1234);
	RandomInit(0xd431, 0x350b1);
	FrameCnt = 0;
	CameraCnt = 0;

	ClearMem((char*)&lightsOnDelay, sizeof(lightsOnDelay));

	PlayerStartInfo[0] = &ReplayStreams[0].SourceType;

	if (!_CutRec_InitPlayers())
	{
		ClearMem((char*)PlayerStartInfo[0], sizeof(STREAM_SOURCE));

		PlayerStartInfo[0]->type = 1;
		PlayerStartInfo[0]->model = defaultPlayerModel[0];
		PlayerStartInfo[0]->palette = defaultPlayerPalette;
		PlayerStartInfo[0]->controlType = CONTROL_TYPE_PLAYER;
		PlayerStartInfo[0]->flags = 0;

		PlayerStartInfo[0]->rotation = levelstartpos[GameLevel + (gWantNight * 4)][1];

		PlayerStartInfo[0]->position.vy = 0;
		PlayerStartInfo[0]->position.vx = levelstartpos[GameLevel + (gWantNight * 4)][0];
		PlayerStartInfo[0]->position.vz = levelstartpos[GameLevel + (gWantNight * 4)][2];

		numPlayersToCreate = 1;

		if (NumPlayers == 2)
		{
			PlayerStartInfo[1] = &ReplayStreams[1].SourceType;
			ClearMem((char*)PlayerStartInfo[1], sizeof(STREAM_SOURCE));

			PlayerStartInfo[1]->type = 1;
			PlayerStartInfo[1]->model = defaultPlayerModel[1];
			PlayerStartInfo[1]->palette = defaultPlayerPalette;
			PlayerStartInfo[1]->controlType = CONTROL_TYPE_PLAYER;
			PlayerStartInfo[1]->flags = 0;

			PlayerStartInfo[1]->rotation = levelstartpos[GameLevel][1];

			PlayerStartInfo[1]->position.vy = 0;
			PlayerStartInfo[1]->position.vx = levelstartpos[GameLevel][0] + 600;
			PlayerStartInfo[1]->position.vz = levelstartpos[GameLevel][2];

			numPlayersToCreate = NumPlayers;
		}

		// JERICHO-HOOK: a network module spawns the remote players here, so
		// they get cars in the spawn loop below (negative pad ids).
		{
			JER_ARGS_NET_SPAWN jerSpawn;

			jerSpawn.numPlayers = numPlayersToCreate;
			jerSpawn.maxPlayers = 8;
			jerSpawn.padIdBase = -numPlayersToCreate;
			jerSpawn.added = 0;
			jer_fire(JER_EVENT_NET_SPAWN, &jerSpawn);

			if (jerSpawn.added > 0)
				numPlayersToCreate += jerSpawn.added;
		}
	}

	InitCivCars();
}

// [D] [T]
void DealWithHorn(char* hr, int i)
{
	int channel;
	int sample;
	CAR_DATA* car;

	car = &car_data[player[i].playerCarId];

	/* A siren car's third channel is its siren loop, not a horn. Never let a
	 * stale request start or stop that channel through the horn path. */
	if (CarHasSiren(car->ap.model) != 0)
	{
		*hr = 0;
		return;
	}

	if (*hr == 0)
		return;

	if (*hr == 1)
	{
		channel = i != 0 ? 5 : 2;
		StopChannel(channel);
	}
	else if (*hr == 2)
	{
		sample = GetCarBankSample(car->ap.model);
		channel = i != 0 ? 5 : 2;

		Start3DSoundVolPitch(channel, SOUND_BANK_CARS, sample * 3 + 2,
			car->hd.where.t[0],
			car->hd.where.t[1],
			car->hd.where.t[2], -10000,
			4096);
		SoundLogCarSample("horn", car->ap.model, sample * 3 + 2);

		if (NumPlayers > 1 && NoPlayerControl == 0)
		{
			channel = i != 0 ? 5 : 2;

			SetPlayerOwnsChannel(channel, i);
		}

		channel = i != 0 ? 5 : 2;

		SetChannelPosition3(channel, 
			(VECTOR*)car->hd.where.t, 
			(LONGVECTOR3*)car->st.n.linearVelocity, 
			-2000, i * 8 + 4096, 0);
	}

	*hr = (*hr + 1) % 3;
}

// [D] [T]
int Havana3DOcclusion(occlFunc func, int* param)
{
	int loop;
	int draw;
	int otAltered;
	int outside;
	VECTOR tempPos;

#ifndef PSX
	if (gDemoLevel)
	{
		(*func)(param);
		return 1;
	}
#endif

	if (GameLevel == 1 && 
		camera_position.vx <= -430044 && camera_position.vx >= -480278 && 
		camera_position.vz <= -112814 && camera_position.vz >= -134323)
	{
		// TODO: Hardcode into different builds for PSX version
		if(Havana3DLevelMode == -1)
		{
			// try autodetecting
			tempPos.vy = -3823;
			tempPos.vx = -461964;
			tempPos.vz = -124831;

			if (GetSurfaceIndex(&tempPos) + 32 == 27)
				Havana3DLevelMode = 1;
			else
				Havana3DLevelMode = 0;
		}

		if(Havana3DLevelMode == 0)
		{
			// v1.0 method
			outside = 1;
			draw = 10;

			if (camera_position.vy < 447)
			{
				if (camera_position.vx > -469500)
					draw = 17;
				else
					draw = 16;
			}
			else
			{
				outside = 0;

				if (camera_position.vx < -453093 && camera_position.vx > -457217 &&
					camera_position.vz < -123393 && camera_position.vz > -127493 &&
					camera_position.vy < 3955)
				{
					if (camera_position.vy < 1245)
						draw = 15;
					else if (camera_position.vy < 2001)
						draw = 14;
					else if (camera_position.vy < 3071)
						draw = 13;
				}
				else
				{
					draw = 15;
					
					if (camera_position.vy >= 1730)
					{
						draw = 14;

						if (camera_position.vy >= 2500)
						{
							draw = 13;

							if(camera_position.vz < -120000)
							{
								draw = 12;

								// check final room
								if (camera_position.vy >= 3300 && camera_position.vx >= -458108)
									draw = 10;
							}
						}
					}
				}
			}

			events.camera = 1;

			loop = draw - 1;

			if (loop < 10)
				loop = 10;
		}
		else if(Havana3DLevelMode == 1)
		{
			// v1.1 method - simpler one
			outside = 0;

			if (camera_position.vy < 447)
			{
				if (camera_position.vx > -468500)
					draw = 17;
				else
					draw = 16;
			}
			else
			{
				tempPos.vy = -camera_position.vy;
				tempPos.vx = camera_position.vx;
				tempPos.vz = camera_position.vz;

				loop = GetSurfaceIndex(&tempPos);

				if (loop + 32 == 17)
				{
					Havana3DLevelDraw = -1;
					draw = 9;
				}
				else
				{
					if (loop + 7 < 7)
					{
						draw = loop + 32 & 15;

						if (Havana3DLevelDraw == -1)
							goto still_inside;

						loop = Havana3DLevelDraw - draw;

						if (loop < 0)
							loop = draw - Havana3DLevelDraw;

						if (loop < 2)
							goto still_inside;
					}

					outside = 1;
					draw = Havana3DLevelDraw;
				}
			}

			// FIXME: please handle this goto for me
		still_inside:
			if (Havana3DLevelDraw != draw)
				Havana3DLevelDraw = draw;

			events.camera = 1;

			loop = draw - 1;

			if (loop < 9)
				loop = 9;
		}
	
		otAltered = 0;

		while (true)
		{
			if (draw + 1 < loop)
			{
				events.camera = 0;
				return outside;
			}
			
			if (loop == 16) 
				break;
			
			if (draw != loop)
			{
				otAltered = 200;
			}
			
			events.draw = loop;
			current->ot += otAltered;
			
			(*func)(param);

			if (otAltered != 0)
			{
				current->ot -= otAltered;
				otAltered = 0;
			}
			
			loop++;
		}

		events.camera = 0;
	
		if (draw == 15 && camera_position.vx > -458001)
		{
			events.camera = 0;
			return outside;
		}
	
		(*func)(param);
		return 1;
	}

	(*func)(param);

	return 1;
}





