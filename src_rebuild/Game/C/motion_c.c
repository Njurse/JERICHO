#include "driver2.h"
#include "motion_c.h"
#include "pedest.h"
#include "system.h"
#include "mission.h"
#include "texture.h"
#include "camera.h"
#include "shadow.h"
#include "debris.h"
#include "draw.h"
#include "dr2roads.h"
#include "sky.h"
#include "players.h"
#include "main.h"
#include "pause.h"	// JERICHO: pauseflag (skeleton civilian cadence)
#include "models.h"	// JERICHO: JerPedImportReady / JerPedEntryCount / JerPedEntryName (DrawSkelCiv)

#include "cars.h"
#include "convert.h"

#include "jericho.h"	// JERICHO-HOOK: mod runtime (inert without modules)
#include "jer_events.h"	// JERICHO-HOOK: event argument structs
#include "jer_anim.h"	// JERICHO-HOOK: the all-bone API (implemented below)
#include "jer_npc.h"	// JERICHO-HOOK: jer_npc_owned (ped ownership gating)
#include "jer_ped_palette.h"	// JERICHO-HOOK: per-instance ped palettes

#if USE_PGXP
#include <math.h>
#endif

enum LIMBS
{
	ROOT = 0,
	LOWERBACK = 1,
	JOINT_1 = 2,
	NECK = 3,
	HEAD = 4,
	LSHOULDER = 5,
	LELBOW = 6,
	LHAND = 7,
	LFINGERS = 8,
	RSHOULDER = 9,
	RELBOW = 10,
	RHAND = 11,
	RFINGERS = 12,
	HIPS = 13,
	LHIP = 14,
	LKNEE = 15,
	LFOOT = 16,
	LTOE = 17,
	RHIP = 18,
	RKNEE = 19,
	RFOOT = 20,
	RTOE = 21,
	JOINT = 22,
};

enum TEXTURE_PALS
{
	NO_PAL = 0,
	JEANS_PAL = 1,
	ARM_PAL = 2,
	CHEST_PAL = 3,
};

struct BONE
{
	LIMBS id;
	BONE* pParent;
	char numChildren;
	BONE(*pChildren[3]);
	SVECTOR_NOPAD* pvOrigPos;
	SVECTOR* pvRotation;
	VECTOR vOffset;
	VECTOR vCurrPos;
	MODEL** pModel;
};

struct PED_DATA
{
	char cWidth;
	u_char cAdj;
	TEXTURE_DETAILS* ptd;
	TEXTURE_PALS texPal;
};

#define NUM_BONES 23

LIMBS lRoutes[5][8] = {
	{
		ROOT,		LOWERBACK,
		HIPS,		LHIP,
		LKNEE,		LFOOT,
		LTOE,		ROOT
	},
	{
		HIPS,		RHIP,
		RKNEE,		RFOOT,
		RTOE,		ROOT,
		ROOT,		ROOT
	},
	{
		LOWERBACK,	JOINT_1,
		LSHOULDER,	LELBOW,
		LHAND,		LFINGERS,
		ROOT,		ROOT
	},
	{
		JOINT_1,	RSHOULDER,
		RELBOW,		RHAND,
		RFINGERS,	ROOT,
		ROOT,		ROOT
	},
	{
		JOINT_1,	NECK,
		HEAD,		ROOT,
		ROOT,		ROOT,
		ROOT,		ROOT
	},
};

PED_DATA MainPed[NUM_BONES] =
{
	{ 0, 68u, &chest1_texture, CHEST_PAL },   
	{ 1, 68u, &chest1_texture, CHEST_PAL },
	{ 17, 36u, &chest1_texture, CHEST_PAL },
	{ 6, 68u, &forearm1_texture, ARM_PAL },
	{ 8, 22u, &head1_texture, NO_PAL },
	{ 6, 68u, &arm1_texture, CHEST_PAL },
	{ 8, 36u, &arm1_texture, CHEST_PAL },
	{ 7, 68u, &forearm1_texture, ARM_PAL },
	{ 3, 244u, &forearm1_texture, ARM_PAL },
	{ 6, 68u, &arm1_texture, CHEST_PAL },
	{ 8, 36u, &arm1_texture, CHEST_PAL },
	{ 7, 68u, &forearm1_texture, ARM_PAL },
	{ 3, 244u, &forearm1_texture, ARM_PAL },
	{ 1, 68u, &jeans_texture, NO_PAL },
	{ 6, 68u, &jeans_texture, NO_PAL },
	{ 13, 100u, &jeans_texture, JEANS_PAL },
	{ 11, 244u, &jeans_texture, JEANS_PAL },
	{ 6, 63u, &chest1_texture, JEANS_PAL },
	{ 6, 68u, &arm1_texture, NO_PAL },
	{ 13, 100u, &jeans_texture, JEANS_PAL },
	{ 11, 244u, &jeans_texture, JEANS_PAL },
	{ 6, 63u, &chest1_texture, JEANS_PAL },
	{ 2, 68u, &jeans_texture, JEANS_PAL }
};



BONE Skel[NUM_BONES] =
{
	{
		ROOT,
		NULL,
		2,
		{ &Skel[LOWERBACK], &Skel[HIPS], NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		NULL
	},
	{
		LOWERBACK,
		&Skel[ROOT],
		3,
		{ &Skel[JOINT_1], &Skel[LHIP], &Skel[RHIP] },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		NULL
	},
	{
		JOINT_1,
		&Skel[LOWERBACK],
		3,
		{ &Skel[NECK], &Skel[LSHOULDER], &Skel[RSHOULDER] },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[0]
	},
	{
		NECK,
		&Skel[JOINT_1],
		1,
		{ &Skel[HEAD], NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[14]
	},
	{
		HEAD,
		&Skel[NECK],
		0,
		{ NULL, NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[1]
	},
	{
		LSHOULDER,
		&Skel[JOINT_1],
		1,
		{ &Skel[LELBOW], NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		NULL
	},
	{
		LELBOW,
		&Skel[LSHOULDER],
		1,
		{ &Skel[LHAND], NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[8]
	},
	{
		LHAND,
		&Skel[LELBOW],
		1,
		{ &Skel[LFINGERS], NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[9]
	},
	{
		LFINGERS,
		&Skel[LHAND],
		0,
		{ NULL, NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[10]
	},
	{
		RSHOULDER,
		&Skel[JOINT_1],
		1,
		{ &Skel[RELBOW], NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		NULL
	},
	{
		RELBOW,
		&Skel[RSHOULDER],
		1,
		{ &Skel[RHAND], NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[2]
	},
	{
		RHAND,
		&Skel[RELBOW],
		1,
		{ &Skel[RFINGERS], NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[3]
	},
	{
		RFINGERS,
		&Skel[RHAND],
		0,
		{ NULL, NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[4]
	},
	{
		HIPS,
		&Skel[ROOT],
		2,
		{ &Skel[RHIP], &Skel[LHIP], NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		NULL
	},
	{
		LHIP,
		&Skel[HIPS],
		1,
		{ &Skel[LKNEE], NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[15]
	},
	{
		LKNEE,
		&Skel[LHIP],
		1,
		{ &Skel[LFOOT], NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[11]
	},
	{
		LFOOT,
		&Skel[LKNEE],
		1,
		{ &Skel[LTOE], NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[12]
	},
	{
		LTOE,
		&Skel[LFOOT],
		0,
		{ NULL, NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[13]
	},
	{
		RHIP,
		&Skel[HIPS],
		1,
		{ &Skel[RKNEE], NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		NULL
	},
	{
		RKNEE,
		&Skel[RHIP],
		1,
		{ &Skel[RFOOT], NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[5]
	},
	{
		RFOOT,
		&Skel[RKNEE],
		1,
		{ &Skel[RTOE], NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[6]
	},
	{
		RTOE,
		&Skel[RFOOT],
		0,
		{ NULL, NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		&pmTannerModels[7]
	},
	{
		JOINT,
		&Skel[LOWERBACK],
		0,
		{ NULL, NULL, NULL },
		NULL,
		NULL,
		{ 0, 0, 0, 0 },
		{ 0, 0, 0, 0 },
		NULL
	}
};

// ---------------------------------------------------------------------------
// jer_anim — read/write ANY of a ped's 23 bones (declared in jer_anim.h).
// Defined here because only this file sees the real BONE layout; every helper
// is bounds-checked and safe to call from the ped hooks. Pass the hook's
// `skel`, or NULL to use the engine's live skeleton table.
// ---------------------------------------------------------------------------
static BONE* jer_anim_bones(void* skel)
{
	return skel != NULL ? (BONE*)skel : Skel;
}

JER_BONE_ROT* jer_anim_bone_rotation(void* skel, int limb)
{
	BONE* bones = jer_anim_bones(skel);

	if (limb < 0 || limb >= NUM_BONES)
		return NULL;

	return (JER_BONE_ROT*)bones[limb].pvRotation;
}

JER_BONE_POS* jer_anim_bone_pos(void* skel, int limb)
{
	BONE* bones = jer_anim_bones(skel);

	if (limb < 0 || limb >= NUM_BONES)
		return NULL;

	return (JER_BONE_POS*)&bones[limb].vCurrPos;
}

const JER_BONE_POS* jer_anim_bone_rest(void* skel, int limb)
{
	BONE* bones = jer_anim_bones(skel);

	if (limb < 0 || limb >= NUM_BONES)
		return NULL;

	return (const JER_BONE_POS*)&bones[limb].vOffset;
}

int jer_anim_bone_parent(void* skel, int limb)
{
	BONE* bones = jer_anim_bones(skel);

	if (limb < 0 || limb >= NUM_BONES || bones[limb].pParent == NULL)
		return -1;

	return (int)bones[limb].pParent->id;
}

void* jer_anim_bone_model(void* skel, int limb)
{
	BONE* bones = jer_anim_bones(skel);

	if (limb < 0 || limb >= NUM_BONES)
		return NULL;

	return bones[limb].pModel;
}

/* NOTE: a bone's rotation points INTO the shared per-type motion buffer, so
 * these copy the live values in and back out rather than owning state. */
void jer_anim_save_rotations(void* skel, JER_BONE_ROT* out)
{
	BONE* bones = jer_anim_bones(skel);
	int i;

	if (out == NULL)
		return;

	for (i = 0; i < NUM_BONES; i++)
	{
		JER_BONE_ROT* live = (JER_BONE_ROT*)bones[i].pvRotation;

		if (live != NULL)
			out[i] = *live;
		else
		{
			out[i].vx = 0;
			out[i].vy = 0;
			out[i].vz = 0;
		}
	}
}

void jer_anim_restore_rotations(void* skel, const JER_BONE_ROT* in)
{
	BONE* bones = jer_anim_bones(skel);
	int i;

	if (in == NULL)
		return;

	for (i = 0; i < NUM_BONES; i++)
	{
		JER_BONE_ROT* live = (JER_BONE_ROT*)bones[i].pvRotation;

		if (live != NULL)
			*live = in[i];
	}
}

/* --- bone orientation override (ragdoll and other physics poses) ------------
 * A module that solves bone ORIENTATIONS itself (not Euler rotations) hands
 * newRotateBones a full 3x3 per bone for one ped. The matrix replaces the
 * accumulated bone matrix that carries the bone's joint offset and mesh, so
 * the stock rotation chain is bypassed for that bone. m is row-major, 4096 =
 * 1.0, mapping the bone's local offset into the same world-oriented frame the
 * stock path uses. Keyed by ped so the shadow pass and the main pass agree. */
#define JER_BONEMAT_SLOTS	8	/* peds with an override at once (the player + the NPC ragdolls) */

typedef struct JerBoneSlot
{
	void* ped;
	MATRIX mat[NUM_BONES];
	unsigned char on[NUM_BONES];
} JerBoneSlot;

static JerBoneSlot gJerBoneSlots[JER_BONEMAT_SLOTS];

/* the slot holding this ped's overrides, or -1; with create, a free slot is claimed */
static int JerBoneSlotFor(void* ped, int create)
{
	int i, freeSlot = -1;

	for (i = 0; i < JER_BONEMAT_SLOTS; i++)
	{
		if (gJerBoneSlots[i].ped == ped)
			return i;

		if (gJerBoneSlots[i].ped == NULL && freeSlot < 0)
			freeSlot = i;
	}

	if (create && freeSlot >= 0)
	{
		memset(&gJerBoneSlots[freeSlot], 0, sizeof(JerBoneSlot));
		gJerBoneSlots[freeSlot].ped = ped;
		return freeSlot;
	}

	return -1;
}

void jer_anim_set_bone_matrix(void* ped, int limb, const short m[9])
{
	int k, s;

	if (ped == NULL || m == NULL || limb < 0 || limb >= NUM_BONES)
		return;

	s = JerBoneSlotFor(ped, 1);

	if (s < 0)
		return;

	for (k = 0; k < 9; k++)
		gJerBoneSlots[s].mat[limb].m[k / 3][k % 3] = m[k];

	gJerBoneSlots[s].on[limb] = 1;
}

/* the STOCK (animated) accumulated bone matrix newRotateBones last computed for
 * a ped, before any override: lets a physics pose express its orientations
 * relative to the animation instead of assuming the engine's frame conventions */
static MATRIX gJerAnimMat[NUM_BONES];
static void* gJerAnimMatPed = NULL;

int jer_anim_get_bone_matrix(void* ped, int limb, short m[9])
{
	int k;

	if (ped == NULL || m == NULL || limb < 0 || limb >= NUM_BONES || gJerAnimMatPed != ped)
		return 0;

	for (k = 0; k < 9; k++)
		m[k] = gJerAnimMat[limb].m[k / 3][k % 3];

	return 1;
}

void jer_anim_clear_bone_matrices(void)
{
	memset(gJerBoneSlots, 0, sizeof(gJerBoneSlots));
}

void jer_anim_clear_bone_matrices_ped(void* ped)
{
	int s = JerBoneSlotFor(ped, 0);

	if (s >= 0)
		memset(&gJerBoneSlots[s], 0, sizeof(JerBoneSlot));
}

/* fixed-point rotate (RSIN/RCOS are 4096-scaled): the offset's +Z maps to the
 * direction (RSIN(heading), RCOS(heading)). */
void jer_anim_rotate_offset(int* px, int* pz, int heading)
{
	int x = *px;
	int z = *pz;
	int c = RCOS(heading);
	int s = RSIN(heading);

	*px = (x * c + z * s) >> 12;
	*pz = (-x * s + z * c) >> 12;
}

int boneIdvals[] = {
	// 1
	JOINT_1,
	NECK,
	HEAD,

	// 2
	LELBOW,
	LHAND,
	LFINGERS,

	// 3
	RELBOW,
	RHAND,
	RFINGERS,

	// 4
	LKNEE,
	LFOOT,
	LTOE,

	// 5
	RKNEE,
	RFOOT,
	RTOE
};

TEXTURE_DETAILS jeans_texture;
TEXTURE_DETAILS arm1_texture;
TEXTURE_DETAILS forearm1_texture;
TEXTURE_DETAILS chest1_texture;
TEXTURE_DETAILS head1_texture;

MODEL* gPed1HeadModelPtr;
MODEL* gPed2HeadModelPtr;
MODEL* gPed3HeadModelPtr;
MODEL* gPed4HeadModelPtr;

char* MotionCaptureData[MAX_MOTION_CAPTURE];	// [A] actually, pointers
int ThisMotion;

short cTannerVNumbers[24];
SVECTOR vTannerList[210];

short cJerichoVNumbers[JER_PED_MAX_ENTRIES][7];
SVECTOR vJerichoList[JER_PED_MAX_ENTRIES][512];

/* Baked (or fallback Tanner) leg/foot source vertices. The legs live on
 * different bones than the six JERI upper-body models, so they need their own
 * snapshot: using vTannerList here feeds the wrong limbs into the baked models. */
short cJerichoLegVNumbers[JER_PED_MAX_ENTRIES][6];
SVECTOR vJerichoLegList[JER_PED_MAX_ENTRIES][512];

/* Baked per-entry HIPS (optional v5 slot 14). */
short cJerichoHipsVNumber[JER_PED_MAX_ENTRIES];
SVECTOR vJerichoHipsList[JER_PED_MAX_ENTRIES][128];

/* Baked Tanner hand copies (HAND_LEFT/RIGHT). */
short cJerichoHandVNumbers[JER_PED_MAX_ENTRIES][2];
SVECTOR vJerichoHandList[JER_PED_MAX_ENTRIES][256];

int vStored = 0;

/* JERICHO: the ped draw shares one MODEL blob per limb between every ped that
 * wears it. newRotateBones OVERWRITES the blob with the bone-space pose taken
 * from the rest snapshot, then newShowTanner ADDS the world offset in place.
 * The add is only safe right after an overwrite: a limb whose overwrite was
 * skipped (no snapshot slot, a snapshot that does not match the bound model)
 * kept last draw's world-space vertices, got the offset added again, and drifted
 * further away every frame - the detached JMPPED limbs that never came back.
 * So each bone records what this draw did to its blob, and the add and the
 * render are gated on it: a limb is placed at most once per pose and is only
 * drawn when it was posed AND placed this draw. A skipped limb is hidden for
 * that frame and is rebuilt from the rest snapshot on the next good draw. */
#define JER_POSE_SLOTS		32	/* bone ids (& 127), as mStore in newRotateBones */
#define JER_POSE_STALE		0	/* blob not rebuilt this draw: do not touch or draw */
#define JER_POSE_POSED		1	/* blob holds the bone-space pose (newRotateBones) */
#define JER_POSE_PLACED		2	/* world offset added once (newShowTanner) */
static MODEL* gJerPoseModel[JER_POSE_SLOTS];
static unsigned char gJerPoseState[JER_POSE_SLOTS];

static int JerPoseIs(int boneId, MODEL* model, int state)
{
	boneId &= 127;

	return boneId < JER_POSE_SLOTS && model != NULL
		&& gJerPoseModel[boneId] == model && gJerPoseState[boneId] == state;
}

/* JERICHO: byte size of each motion lump, so a pose is never read past its clip */
static int gMotionLumpSize[MAX_MOTION_CAPTURE];

// [D] [T]
void ProcessMotionLump(char* lump_ptr, int lump_size)
{
	if (ThisMotion < MAX_MOTION_CAPTURE)
	{
		int size = (lump_size + 3) & ~3;

		D_MALLOC_BEGIN();
		MotionCaptureData[ThisMotion] = D_MALLOC(size);
		D_MALLOC_END();

		memcpy((u_char*)MotionCaptureData[ThisMotion], (u_char*)lump_ptr, size);
		gMotionLumpSize[ThisMotion] = lump_size;

		ThisMotion++;
	}
}

/* JERICHO: read-only view of the loaded stock motion lumps, for the pedhacks clip dumper */
int jer_anim_motion_count(void)
{
	return ThisMotion;
}

const unsigned char* jer_anim_motion_lump(int idx, int* size)
{
	if (idx < 0 || idx >= ThisMotion || MotionCaptureData[idx] == NULL)
		return NULL;

	if (size != NULL)
		*size = gMotionLumpSize[idx];

	return (const unsigned char*)MotionCaptureData[idx];
}

// [D] [T]
void SetupPedMotionData(LPPEDESTRIAN pPed)
{
	pPed->motion = MotionCaptureData[pPed->type];
}


// [D] [T]
void SetupPedestrian(LPPEDESTRIAN pedptr)
{
	pedptr->velocity.vy = 10;
	pedptr->speed = 10;

	pedptr->dir.vx = 0;
	pedptr->dir.vz = 0;

	pedptr->frame1 = 0;
	pedptr->motion = MotionCaptureData[pedptr->type];
}

int bDoingShadow = 0;
int gCurrentZ;

// [D] [T] [A]
/* JERICHO: the ped flat-colour probe. Declared up here because DrawBodySprite (the bone
 * quads, i.e. most of a pedestrian) is defined before the ped draw that uses it. */
static int gPedFlatSpriteLogged;	/* throttles the sprite probe's output */
static int pedFlatProbeOn(void);

void DrawBodySprite(LPPEDESTRIAN pDrawingPed, int boneId, VERTTYPE v1[2], VERTTYPE v2[2], int sz, int sy)
{
#if 0
	// debug code
	{
		LINE_F2* line = (LINE_F2*)current->primptr;
		setLineF2(line);
		setSemiTrans(line, 1);

		line->x0 = v1[0];
		line->y0 = v1[1];
		line->x1 = v2[0];
		line->y1 = v2[1];

		line->r0 = 255;
		line->g0 = 0;
		line->b0 = 0;

		addPrim(current->ot + 2, line);
		current->primptr += sizeof(LINE_F2);
	}
#endif

	int clut;
	int angle;
	char tmp;
	int tmp2;
	int dx1, dy1,dx2,dy2;
	int width;
	POLY_FT4* prims;
	LIMBS bone;
	TEXTURE_DETAILS* body_texture;
	int x, y, z, z2;
	int tpage;
	int pal;
	int cs, sn;

	bone = (LIMBS)(boneId & 127);
	body_texture = MainPed[bone].ptd;
	
	if (bDoingShadow)
		z = sz + (scr_z / 2);
	else
		z = gCurrentZ + (scr_z / 2);

	z2 = ((scr_z * 4096) / z) * 25 >> 5;

	if (bone == JOINT_1)
	{
		// make ped thinner from side view
		u_int ang;
		ang = RCOS((pDrawingPed->dir.vy + camera_angle.vy) * 2) >> 6;

		z2 += ang;
	}

	if (pDrawingPed->type == PED_ACTION_JUMP)
	{
		width = MainPed[bone].cWidth + 4;
	}
	else
	{
		if (pDrawingPed->flags & 0x8000)
			width = MainPed[bone].cWidth - 3;
		else if (pDrawingPed->flags & 0x4000)
			width = MainPed[bone].cWidth + 8;
		else
			width = MainPed[bone].cWidth + 3;
	}

	if (bDoingShadow &&
		(bone == RKNEE || bone == LKNEE || 
		bone == LFOOT || bone == RFOOT))
	{
		width -= 5;
	}

	x = v1[0] - v2[0];
	y = v1[1] - v2[1];

	angle = -ratan2(y, x);
	
	cs = FIXEDH(z2 * RSIN(angle) * (width & 0x3f) * 2);
	sn = FIXEDH(z2 * RCOS(angle) * (width & 0x3f) * 2);

	tmp = MainPed[bone].cAdj & 0xf;

	dx2 = x >> tmp;
	dy2 = y >> tmp;

	if ((bone == RKNEE || bone == LKNEE) && pDrawingPed->type != PED_ACTION_JUMP && bDoingShadow == 0)
	{
		dx1 = -x >> 3;
		dy1 = -y >> 3;
	}
	else
	{
		tmp2 = MainPed[bone].cAdj >> 4;
		
		dx1 = x >> tmp2;
		dy1 = y >> tmp2;
	}

	prims = (POLY_FT4*)current->primptr;
	setPolyFT4(prims);

	current->primptr += sizeof(POLY_FT4);

	prims->x0 = v1[0] + FIXEDH(cs) + dx2;
	prims->y0 = v1[1] + FIXEDH(sn) + dy2;

	prims->x1 = v1[0] - FIXEDH(cs) + dx2;
	prims->y1 = v1[1] - FIXEDH(sn) + dy2;

	prims->x2 = v2[0] + FIXEDH(cs) - dx1;
	prims->y2 = v2[1] + FIXEDH(sn) - dy1;

	prims->x3 = v2[0] - FIXEDH(cs) - dx1;
	prims->y3 = v2[1] - FIXEDH(sn) - dy1;

#if USE_PGXP
	if (!bDoingShadow) // [A] Psy-X is currently incorrectly offsets the offscreen PGXP geometry. We don't need it anyway.
	{
		ushort pgxpIdx = PGXP_GetIndex(0) - 64;
		PGXPVData vdata1, vdata2;
		PGXP_GetCacheData(&vdata1, PGXP_LOOKUP_VALUE(v1[0], v1[1]), pgxpIdx);
		PGXP_GetCacheData(&vdata2, PGXP_LOOKUP_VALUE(v2[0], v2[1]), pgxpIdx);

		{
			float len;

			x = (v1[0] - v2[0]) * 4.0f;
			y = (v1[1] - v2[1]) * 4.0f;

			// compute normalization lengths
			len = 1.0 / sqrtf(float(x*x) + float(y*y) + 1.0);

			angle = -ratan2(y, x);

			sn = RSIN(angle) * width;
			cs = RCOS(angle) * width;

			tmp = MainPed[bone].cAdj & 0xf;

			dx2 = sn >> tmp;
			dy2 = cs >> tmp;

			if ((bone == RKNEE || bone == LKNEE) && pDrawingPed->type != PED_ACTION_JUMP && bDoingShadow == 0)
			{
				dx1 = -sn >> 3;
				dy1 = -cs >> 3;
			}
			else
			{
				tmp2 = MainPed[bone].cAdj >> 4;

				dx1 = sn >> tmp2;
				dy1 = cs >> tmp2;
			}

			dx1 = FIXED(dx1);
			dx2 = FIXED(dx2);
			dy1 = FIXED(dy1) + 2;
			dy2 = FIXED(dy2) - 2;

			if (bone == HEAD)
			{
				dx1 >>= 1;
				dx2 >>= 1;
			}

			if (bone == JOINT_1)
			{
				dx1 -= 5;
				dy2 -= 10;
			}
		}

		const float W_SCALE = 0.01f;

		PGXPVData v0data = { PGXP_LOOKUP_VALUE(prims->x0, prims->y0),
			vdata1.px + (FIXEDH(sn) - dx1) * W_SCALE,
			vdata1.py + (FIXEDH(cs) + dy1) * W_SCALE,
			vdata1.pz, vdata1.scr_h, vdata1.ofx, vdata1.ofy };


		PGXPVData v1data = { PGXP_LOOKUP_VALUE(prims->x1, prims->y1),
			vdata1.px - (FIXEDH(sn) - dx1) * W_SCALE,
			vdata1.py - (FIXEDH(cs) - dy1) * W_SCALE,
			vdata1.pz, vdata1.scr_h, vdata1.ofx, vdata1.ofy };


		PGXPVData v2data = { PGXP_LOOKUP_VALUE(prims->x2, prims->y2),
			vdata2.px + (FIXEDH(sn) + dx2) * W_SCALE,
			vdata2.py + (FIXEDH(cs) - dy2) * W_SCALE,
			vdata2.pz, vdata2.scr_h, vdata2.ofx, vdata2.ofy };


		PGXPVData v3data = { PGXP_LOOKUP_VALUE(prims->x3, prims->y3),
			vdata2.px - (FIXEDH(sn) + dx2) * W_SCALE,
			vdata2.py - (FIXEDH(cs) + dy2) * W_SCALE,
			vdata2.pz, vdata2.scr_h, vdata2.ofx, vdata2.ofy };

		PGXP_EmitCacheData(&v0data);
		PGXP_EmitCacheData(&v1data);
		PGXP_EmitCacheData(&v2data);
		PGXP_EmitCacheData(&v3data);
	}
#endif

	if (bDoingShadow)
	{
		tpage = texture_pages[gShadowTexturePage];
		clut = texture_cluts[gShadowTexturePage][gShadowTextureNum];
	}
	else
	{
		tpage = body_texture->tpageid;
		clut = body_texture->clutid;

		if (MainPed[bone].texPal != NO_PAL)
		{
			pal = MainPed[bone].texPal == JEANS_PAL ? (pDrawingPed->pallet >> 4) : (pDrawingPed->pallet & 0xf);

			if (pal != 0)
				clut = civ_clut[0][body_texture->texture_number][pal];
		}
		else if(bone == HEAD)
		{
			pal = (pDrawingPed->pallet & 0xf);

			if (pal != 0)
				clut = civ_clut[0][body_texture->texture_number][pal];
		}
	}

	prims->tpage = tpage;
	prims->clut = clut;

	if (bDoingShadow)
	{
		setSemiTrans(prims, 1);
		prims->tpage |= 0x20;

		*(ushort*)&prims->u0 = *(ushort*)&shadowuv.u0;
		*(ushort*)&prims->u1 = *(ushort*)&shadowuv.u1;
		*(ushort*)&prims->u2 = *(ushort*)&shadowuv.u2;
		*(ushort*)&prims->u3 = *(ushort*)&shadowuv.u3;
	}
	else
	{
		if (bone == HEAD)
		{
			x = (-camera_angle.vy - pDrawingPed->dir.vy & 0xfffU) >> 7;

			prims->u0 = body_texture->coords.u0 + x;
			prims->v0 = body_texture->coords.v0;

			prims->u1 = body_texture->coords.u1 + x;
			prims->v1 = body_texture->coords.v1;

			prims->u2 = body_texture->coords.u2 + x;
			prims->v2 = body_texture->coords.v2;

			prims->u3 = body_texture->coords.u3 + x;
			prims->v3 = body_texture->coords.v3;
		}
		else if (bone == 2)
		{
			*(ushort*)&prims->u0 = *(ushort*)&body_texture->coords.u0;
			*(ushort*)&prims->u1 = *(ushort*)&body_texture->coords.u1;
			*(ushort*)&prims->u2 = *(ushort*)&body_texture->coords.u2;
			*(ushort*)&prims->u3 = *(ushort*)&body_texture->coords.u3;
		}
		else
		{
			*(ushort*)&prims->u0 = *(ushort*)&body_texture->coords.u2;
			*(ushort*)&prims->u1 = *(ushort*)&body_texture->coords.u3;
			*(ushort*)&prims->u2 = *(ushort*)&body_texture->coords.u0;
			*(ushort*)&prims->u3 = *(ushort*)&body_texture->coords.u1;
		}
	}

	if (bDoingShadow)
	{
		prims->r0 = 254;
		prims->g0 = 254;
		prims->b0 = 254;
	}
	else if (plotContext.flags & PLOT_FLAT_COLOUR)
	{
		/* A ped being forced to a flat colour - a bailed-out crew ped, burnt black and
		 * running from the wreck. These quads ARE most of a pedestrian (the limbs and the
		 * skin) and they never go through the poly plotter, so before this branch existed
		 * the flat colour covered the model bones and left the rest of the body LIT - the
		 * blackout stopped at the clothes. The colour word is B<<16|G<<8|R. */
		prims->r0 = plotContext.flatColour & 0xFF;
		prims->g0 = (plotContext.flatColour >> 8) & 0xFF;
		prims->b0 = (plotContext.flatColour >> 16) & 0xFF;

		if (pedFlatProbeOn() && (gPedFlatSpriteLogged++ % 128) == 0)
			jer_log("ped flat sprite: bone=%d rgb=%d,%d,%d\n",
				boneId, prims->r0, prims->g0, prims->b0);
	}
	else if (gNight)
	{
		prims->r0 = 64;
		prims->g0 = 64;
		prims->b0 = 64;
	}
	else
	{
		prims->r0 = (combointensity >> 0x10) & 0xFF;
		prims->g0 = (combointensity >> 8) & 0xFF;
		prims->b0 = combointensity & 0xFF;
	}

	if (bDoingShadow != 0)
	{
		addPrim(current->ot + OTSIZE - 1, prims);
	}
	else
	{
		x = sz + sy >> 4;
		addPrim(current->ot + x + (width >> 6), prims);
	}
}

// [D] [T]
void StoreVertexLists(int entry)
{
	if (entry < 0 || entry >= JER_PED_MAX_ENTRIES)
		entry = 0;

	BONE* pBone;
	SVECTOR* destVerts;
	SVECTOR* srcVerts;
	MODEL* pModel;
	int i,j,counter;

	/* JERICHO: newRotateBones writes the posed vertices back into the model blobs,
	 * and Skel[] stays bound to whatever ped drew last. So the Tanner list is only
	 * valid when InitTanner takes it (fresh models, Tanner binding, vStored = 0);
	 * a later JMPPED install must not re-take it from a posed/custom binding. */
	if (vStored)
		goto store_jericho;

	// store Tanner vertices
	counter = 0;
	for (i = 0; i < 23; i++)
	{
		pBone = &Skel[i];

		if (pBone->pModel == NULL)
		{
			cTannerVNumbers[i] = -1;
			continue;
		}

		pModel = *pBone->pModel;

		if (pModel == NULL)
		{
			cTannerVNumbers[i] = -1;
			continue;
		}
		
		if (counter + pModel->num_vertices > (int)(sizeof(vTannerList) / sizeof(vTannerList[0])))
		{
			cTannerVNumbers[i] = -1;
			continue;
		}

		// store start index
		cTannerVNumbers[i] = counter;

		destVerts = &vTannerList[counter];
		srcVerts = GET_MODEL_DATA(SVECTOR, pModel, vertices);

		for (j = 0; j < pModel->num_vertices; j++)
		{
			destVerts->vx = srcVerts->vx;
			destVerts->vy = srcVerts->vy;
			destVerts->vz = srcVerts->vz;

			srcVerts++;
			destVerts++;
			counter++;
		}
	}

store_jericho:
	/* JERICHO: re-installing the same entry models after they have been drawn would
	 * snapshot posed vertices (the exploded ped). Keep the first (rest) snapshot. */
	{
		static MODEL* snapped[JER_PED_MAX_ENTRIES][15];
		MODEL* key[15];

		if (!vStored)	/* new level (InitTanner): forget the last level's pointers */
			memset(snapped, 0, sizeof(snapped));

		for (i = 0; i < 6; i++)
		{
			key[i] = pmJerichoModels[entry][i];
			key[6 + i] = pmJerichoLegModels[entry][i];
		}
		key[12] = pmJerichoHandModels[entry][0];
		key[13] = pmJerichoHandModels[entry][1];
		key[14] = pmJerichoHipsModels[entry];

		if (vStored && key[0] != NULL && memcmp(snapped[entry], key, sizeof(key)) == 0)
			return;

		memcpy(snapped[entry], key, sizeof(key));
	}

	// Store Jericho vertices
	counter = 0;
	for (i = 0; i < 6; i++)
	{
		pModel = pmJerichoModels[entry][i];

		if (pModel == NULL)
		{
			cJerichoVNumbers[entry][i] = -1;
			continue;
		}

		if (counter + pModel->num_vertices > (int)(sizeof(vJerichoList[0]) / sizeof(vJerichoList[0][0])))
		{
			cJerichoVNumbers[entry][i] = -1;
			continue;
		}

		srcVerts = GET_MODEL_DATA(SVECTOR, pModel, vertices);

		// store start index
		cJerichoVNumbers[entry][i] = counter;

		destVerts = &vJerichoList[entry][counter];

		for (j = 0; j < pModel->num_vertices; j++)
		{
			destVerts->vx = srcVerts->vx;
			destVerts->vy = srcVerts->vy;
			destVerts->vz = srcVerts->vz;

			srcVerts++;
			destVerts++;
			counter++;
		}
	}

	/* Legs/feet: baked copies if present, otherwise the resident Tanner parts.
	 * This is a separate snapshot from vTannerList because the bone slots used by
	 * the Jericho skeleton are not the static Tanner leg slots. */
	{
		static const int fallback[6] = { 11, 12, 7, 5, 6, 13 };
		/* the Tanner bone each fallback model is bound to (SetSkelModelPointersForEntry) */
		static const int fallbackBone[6] = { LKNEE, LFOOT, RTOE, RKNEE, RFOOT, LTOE };

		counter = 0;

		for (i = 0; i < 6; i++)
		{
			/* per slot, the same choice SetSkelModelPointersForEntry binds; a Tanner
			 * part comes from the rest list, not its (possibly posed) live blob */
			pModel = pmJerichoLegModels[entry][i];
			srcVerts = pModel ? GET_MODEL_DATA(SVECTOR, pModel, vertices) : NULL;

			if (pModel == NULL && cTannerVNumbers[fallbackBone[i]] != -1)
			{
				pModel = pmTannerModels[fallback[i]];
				srcVerts = vTannerList + cTannerVNumbers[fallbackBone[i]];
			}

			if (pModel == NULL || srcVerts == NULL ||
				counter + pModel->num_vertices > (int)(sizeof(vJerichoLegList[0]) / sizeof(vJerichoLegList[0][0])))
			{
				cJerichoLegVNumbers[entry][i] = -1;
				continue;
			}

			cJerichoLegVNumbers[entry][i] = counter;
			destVerts = &vJerichoLegList[entry][counter];

			for (j = 0; j < pModel->num_vertices; j++)
			{
				destVerts->vx = srcVerts->vx;
				destVerts->vy = srcVerts->vy;
				destVerts->vz = srcVerts->vz;

				srcVerts++;
				destVerts++;
				counter++;
			}
		}
	}

	/* Hips: the entry's own baked HIPS when the archive carries slot 14. */
	cJerichoHipsVNumber[entry] = -1;
	if (pmJerichoHipsModels[entry] != NULL && pmJerichoHipsModels[entry]->num_vertices <= 128)
	{
		pModel = pmJerichoHipsModels[entry];
		srcVerts = GET_MODEL_DATA(SVECTOR, pModel, vertices);
		destVerts = vJerichoHipsList[entry];

		for (j = 0; j < pModel->num_vertices; j++)
		{
			destVerts->vx = srcVerts->vx;
			destVerts->vy = srcVerts->vy;
			destVerts->vz = srcVerts->vz;
			srcVerts++;
			destVerts++;
		}
		cJerichoHipsVNumber[entry] = 0;
	}

	/* Hands: baked Tanner copies when present, resident Tanner otherwise. */
	{
		counter = 0;

		for (i = 0; i < 2; i++)
		{
			int bone = (i == 0) ? LFINGERS : RFINGERS;

			pModel = pmJerichoHandModels[entry][i];
			srcVerts = pModel ? GET_MODEL_DATA(SVECTOR, pModel, vertices) : NULL;

			if (pModel == NULL && cTannerVNumbers[bone] != -1)
			{
				pModel = pmTannerModels[i == 0 ? 10 : 4];
				srcVerts = vTannerList + cTannerVNumbers[bone];
			}

			if (pModel == NULL || srcVerts == NULL ||
				counter + pModel->num_vertices > (int)(sizeof(vJerichoHandList[0]) / sizeof(vJerichoHandList[0][0])))
			{
				cJerichoHandVNumbers[entry][i] = -1;
				continue;
			}

			cJerichoHandVNumbers[entry][i] = counter;
			destVerts = &vJerichoHandList[entry][counter];

			for (j = 0; j < pModel->num_vertices; j++)
			{
				destVerts->vx = srcVerts->vx;
				destVerts->vy = srcVerts->vy;
				destVerts->vz = srcVerts->vz;

				srcVerts++;
				destVerts++;
				counter++;
			}
		}
	}

	vStored = 1;
}

#define BODY_OFFSET 8
#define TORSO_OFFSET -2

#define JERICHO_BODY_OFFSET 8
#define JERICHO_TORSO_OFFSET -5

int bodyShiftEnabled = 1;

int bodyShiftValue = BODY_OFFSET;
int torsoShiftValue = TORSO_OFFSET;

/* JERICHO: baked entries whose torso lacks a neck (Civilian, Civilian 2, Police) borrow Tanner's NECK */
static int JerEntryNeckless(int entry)
{
	const char* nm = JerPedEntryName(entry);

	return nm != NULL && (strncmp(nm, "Civilian", 8) == 0 || strcmp(nm, "Police") == 0);
}

// [D] [T]
void SetupTannerSkeleton(LPPEDESTRIAN pDrawingPed)
{
	int i;
	BONE* pBone;
	char* pC;
	SVECTOR* store;
	SVECTOR_NOPAD* pSVNP;
#ifdef PSX
	store = (SVECTOR*)((u_char*)getScratchAddr(0) + 0x200);
	static_assert(sizeof(SVECTOR) + NUM_BONES < 1024 - sizeof(_pct), "scratchpad overflow");
#else
	SVECTOR scratchVectors[64];
	store = scratchVectors;
#endif

	/* JERICHO: a frame past the end of its clip reads the root position and the
	 * bone rotations out of whatever follows the lump (a ped switched from a
	 * 31-frame clip - CIVWALK/CIVRUN/JUMP - to a 16-frame one mid-clip, or a
	 * module-set frame). A parked ped never advances, so it stayed broken. Snap
	 * it back to the clip's first frame instead; that is persistent, so the ped
	 * self-corrects rather than flickering. */
	{
		int m;

		for (m = 0; m < ThisMotion; m++)
		{
			if (MotionCaptureData[m] == pDrawingPed->motion)
			{
				int lastFrame = (gMotionLumpSize[m] - 158 - (NUM_BONES - 1) * (int)sizeof(SVECTOR_NOPAD)) / 144;

				if (pDrawingPed->frame1 < 0 || pDrawingPed->frame1 > lastFrame)
				{
					static int logged;

					if (logged < 8)
					{
						logged++;
						jer_log("ped pose: frame %d outside clip %d (last %d), type %d pedType %d - reset to 0\n",
							pDrawingPed->frame1, m, lastFrame, pDrawingPed->type, pDrawingPed->pedType);
					}

					pDrawingPed->frame1 = 0;
				}
				break;
			}
		}
	}

	Skel[ROOT].pvOrigPos = (SVECTOR_NOPAD*)(pDrawingPed->motion + pDrawingPed->frame1 * 144 + 146);
	Skel[ROOT].pvRotation = (SVECTOR*)(pDrawingPed->motion + pDrawingPed->frame1 * 144 + 152);

	Skel[ROOT].vCurrPos.vx = Skel[ROOT].pvOrigPos->vx;
	Skel[ROOT].vCurrPos.vy = -Skel[ROOT].pvOrigPos->vy;
	Skel[ROOT].vCurrPos.vz = -Skel[ROOT].pvOrigPos->vz;

	Skel[ROOT].vOffset.vx = 0;
	Skel[ROOT].vOffset.vy = 0;
	Skel[ROOT].vOffset.vz = 0;

	pC = (pDrawingPed->motion + pDrawingPed->frame1 * 144 + 158);
	pSVNP = (SVECTOR_NOPAD*)(pDrawingPed->motion + 14);

	for (i = 1; i < NUM_BONES; i++)
	{
		pBone = &Skel[i];

		pBone->pvRotation = (SVECTOR*)pC;
		pBone->pvOrigPos = &pSVNP[i - 1];

		pC += sizeof(SVECTOR_NOPAD);
	}

	store[LOWERBACK].vx = Skel[LOWERBACK].pvOrigPos->vx;
	store[LOWERBACK].vy = -Skel[LOWERBACK].pvOrigPos->vy;
	store[LOWERBACK].vz = -Skel[LOWERBACK].pvOrigPos->vz;

	// start at the torso and traverse down
	for (i = 2; i < NUM_BONES; i++)
	{
		pBone = &Skel[i];

		store[i].vx = pBone->pvOrigPos->vx - pBone->pParent->pvOrigPos->vx;
		store[i].vy = pBone->pParent->pvOrigPos->vy - pBone->pvOrigPos->vy;
		store[i].vz = pBone->pParent->pvOrigPos->vz - pBone->pvOrigPos->vz;

		if (pBone->id == JOINT_1 && bodyShiftEnabled)
		{
			store[i].vy -= bodyShiftValue;
			store[i].vz -= torsoShiftValue;
		}
	}

	// start at the lower back and traverse down
	for (i = 1; i < NUM_BONES; i++)
	{
		pBone = &Skel[i];

		pBone->vCurrPos.vx = store[i].vx;
		pBone->vOffset.vx = store[i].vx;

		pBone->vCurrPos.vy = store[i].vy;
		pBone->vOffset.vy = store[i].vy;

		pBone->vCurrPos.vz = store[i].vz;
		pBone->vOffset.vz = store[i].vz;
	}

#if 0
	// Draw T POSE
	{
		extern void Debug_AddLine(VECTOR & pointA, VECTOR & pointB, CVECTOR & color);
		extern void Debug_AddLineOfs(VECTOR & pointA, VECTOR & pointB, VECTOR & ofs, CVECTOR & color);

		CVECTOR bbcv = { 0, 0, 250 };
		CVECTOR rrcv = { 250, 0, 0 };
		CVECTOR yycv = { 250, 250, 0 };

		for (int i = 0; i < NUM_BONES; i++)
		{
			pBone = &Skel[i];

			for (int j = 0; j < pBone->numChildren; j++)
			{
				VECTOR v0 = {
					pBone->pvOrigPos->vx,
					pBone->pvOrigPos->vy,
					pBone->pvOrigPos->vz };

				VECTOR v1 = {
					pBone->pChildren[j]->pvOrigPos->vx,
					pBone->pChildren[j]->pvOrigPos->vy,
					pBone->pChildren[j]->pvOrigPos->vz };

				VECTOR ofs = *(VECTOR*)&pDrawingPed->position;
				ofs.vy = -ofs.vy;
				//ofs.vy += 270;

				Debug_AddLineOfs(v0, v1, ofs, bbcv);
			}

		}
	}
#endif
}

// [A] - was inlined in newShowTanner
/* 1 while the ped being drawn is being forced to a flat colour (the PED_DRAW hook above).
 * DoCivHead is a separate call and cannot see that block's locals, so the state lives here
 * for the duration of the ped's draw. Only the module can set it, through the hook. */
static int gPedFlatNow;

/* CC_PED_FLAT_LOG=1 for a run: log every ped drawn with a forced flat colour, and what the
 * head draw saw at that moment. Run-only and never saved, the same shape as CC_MOTION_LOG -
 * the colour a ped ends up is otherwise invisible in a log. */
static int gPedFlatBlackProbe = -1;

static int pedFlatProbeOn(void)
{
	if (gPedFlatBlackProbe < 0)
	{
		const char* env = getenv("CC_PED_FLAT_LOG");

		gPedFlatBlackProbe = (env != NULL && env[0] != 0 && env[0] != '0');
	}

	return gPedFlatBlackProbe;
}

void DrawSprite(LPPEDESTRIAN pDrawingPed, BONE* pBone, SVECTOR* vJPos)
{
	VERTTYPE t0[2], t1[2]; // [A] was two longs
	int z, z1, z2;

#ifdef PSX
	SVECTOR* data = (SVECTOR*)((u_char*)getScratchAddr(0) + 0x200);
	static_assert(sizeof(SVECTOR) + NUM_BONES < 1024 - sizeof(_pct), "scratchpad overflow");
#else
	SVECTOR scratchVectors[64];
	SVECTOR* data = scratchVectors;
#endif

	data[0].vx = vJPos[pBone->id & 127].vx + pDrawingPed->position.vx - camera_position.vx;
	data[0].vy = vJPos[pBone->id & 127].vy + pDrawingPed->position.vy - camera_position.vy;
	data[0].vz = vJPos[pBone->id & 127].vz + pDrawingPed->position.vz - camera_position.vz;

	data[1].vx = vJPos[pBone->pParent->id & 127].vx + pDrawingPed->position.vx - camera_position.vx;
	data[1].vy = vJPos[pBone->pParent->id & 127].vy + pDrawingPed->position.vy - camera_position.vy;
	data[1].vz = vJPos[pBone->pParent->id & 127].vz + pDrawingPed->position.vz - camera_position.vz;

	gte_ldv0(&data[0]);
	gte_ldv1(&data[1]);

	gte_rtpt();
	gte_stsxy0(t0);
	gte_stsxy1(t1);

	gte_stsz3(&z, &z1, &z2);

	gCurrentZ = z;

	DrawBodySprite(pDrawingPed, pBone->id, t0, t1, z, z1);
}

int bAllreadyRotated = 0;

// [D] [T]
void newShowTanner(LPPEDESTRIAN pDrawingPed)
{
	int i, j;
	int draw;

#ifdef PSX
	VECTOR* playerPos = (VECTOR*)((u_char*)getScratchAddr(0) + 0x100);
	VECTOR* cameraPos = (VECTOR*)((u_char*)getScratchAddr(0) + 0x100 + sizeof(VECTOR));
	SVECTOR* vJPos = (SVECTOR*)((u_char*)getScratchAddr(0) + 0x100 + sizeof(VECTOR) * 2);
	static_assert(sizeof(VECTOR) * 2 + sizeof(SVECTOR) * NUM_BONES < 0x100, "Scratchpad local overflow");
	static_assert(sizeof(VECTOR) * 2 + sizeof(SVECTOR) * NUM_BONES < 1024 - sizeof(_pct), "Scratchpad overflow");
#else
	VECTOR spad[64];

	VECTOR* playerPos = &spad[0];
	VECTOR* cameraPos = &spad[1];
	SVECTOR* vJPos = (SVECTOR*)&spad[2];
#endif

	playerPos->vx = pDrawingPed->position.vx;
	playerPos->vy = pDrawingPed->position.vy - 15;	// [A] elevate Tanner model a little bit so his legs are not in the ground (when Z-buffer enabled)
	playerPos->vz = pDrawingPed->position.vz;

	cameraPos->vx = camera_position.vx;
	cameraPos->vy = camera_position.vy;
	cameraPos->vz = camera_position.vz;

	vJPos[ROOT].vx = Skel[ROOT].pvOrigPos->vx;
	vJPos[ROOT].vy = -Skel[ROOT].pvOrigPos->vy;
	vJPos[ROOT].vz = Skel[ROOT].pvOrigPos->vz;

	// JERICHO-HOOK: ped skeleton — phase 0 lets modules force a pose (write
	// Skel[i].vCurrPos for e.g. the arm holding a weapon) before the joint
	// offsets below are accumulated. Fires for the player ped AND for any ped
	// a module owns (jer_npc_owned) - e.g. a mounted crew member, which has
	// padId -1 - but never for ambient pedestrians.
	if (pDrawingPed->padId >= 0 || jer_npc_owned(pDrawingPed))
	{
		JER_ARGS_PED_SKELETON jerSkel;

		jerSkel.ped = pDrawingPed;
		jerSkel.skel = Skel;
		jerSkel.jointPos = vJPos;
		jerSkel.playerPos = playerPos;
		jerSkel.cameraPos = cameraPos;
		jerSkel.phase = 0;
		jerSkel.shadow = bDoingShadow;

		jer_fire(JER_EVENT_PED_SKELETON, &jerSkel);
	}

	VECTOR v = { 0, 0, 0 };

	gte_SetTransVector(&v);

	// do not draw the root
	Skel[ROOT].id = (LIMBS)(Skel[ROOT].id | 0x80);

	draw = (pDrawingPed->padId > -1 && pDrawingPed->padId == CurrentPlayerView)
		? player[pDrawingPed->padId].cameraView != 2
		: 1;

	for (i = 0; i < 5; i++)
	{
		for (j = 1; j < 8; j++)
		{
			int id;

			id = lRoutes[i][j];

			if (id == ROOT)
				break;

			BONE* pBone = &Skel[id];

			if (pBone->id < 127)
			{
				int lval;

				lval = lRoutes[i][j - 1];

				vJPos[pBone->id].vx = vJPos[lval].vx + pBone->vCurrPos.vx;
				vJPos[pBone->id].vy = vJPos[lval].vy + pBone->vCurrPos.vy;
				vJPos[pBone->id].vz = vJPos[lval].vz + pBone->vCurrPos.vz;

				if (pDrawingPed->pedType == TANNER_MODEL && pBone->id == HEAD)
					pDrawingPed->head_pos = vJPos[lval].vy;

				if (pBone->pModel != NULL
					&& !bDoingShadow
					&& pDrawingPed->pedType < OTHER_SPRITE
					&& draw)
				{
					MODEL* model = *pBone->pModel;

					/* JERICHO: only a blob newRotateBones rebuilt this draw, and only
					 * once - a second add is the runaway limb (see gJerPoseState) */
					if (JerPoseIs(pBone->id, model, JER_POSE_POSED))
					{
						for (int c = 0; c < model->num_vertices; c++)
						{
							SVECTOR* mVerts = GET_MODEL_DATA(SVECTOR, model, vertices) + c;

							mVerts->vx += (vJPos[lval].vx + playerPos->vx - cameraPos->vx);
							mVerts->vy += (vJPos[lval].vy + playerPos->vy - cameraPos->vy);
							mVerts->vz += (vJPos[lval].vz + playerPos->vz - cameraPos->vz);
						}

						gJerPoseState[pBone->id & 127] = JER_POSE_PLACED;
					}
					else
					{
						static int logged;

						if (logged < 8 && model != NULL)
						{
							logged++;
							jer_log("ped pose: bone %d of ped %p (pedType %d entry %d) has no rest pose this draw - hidden\n",
								pBone->id & 127, (void*)pDrawingPed, pDrawingPed->pedType, pDrawingPed->pedEntry);
						}
					}
				}

				pBone->id = (LIMBS)(pBone->id | 0x80);
			}
		}
	}

	// JERICHO-HOOK: ped skeleton — phase 1 lets modules read the accumulated
	// joint offsets (vJPos[RHAND] = hand position) and draw extra meshes
	// attached to them (e.g. a weapon in Tanner's hand). Same ownership rule
	// as phase 0: player ped + module-owned peds.
	if (pDrawingPed->padId >= 0 || jer_npc_owned(pDrawingPed))
	{
		JER_ARGS_PED_SKELETON jerSkel;

		jerSkel.ped = pDrawingPed;
		jerSkel.skel = Skel;
		jerSkel.jointPos = vJPos;
		jerSkel.playerPos = playerPos;
		jerSkel.cameraPos = cameraPos;
		jerSkel.phase = 1;
		jerSkel.shadow = bDoingShadow;

		jer_fire(JER_EVENT_PED_SKELETON, &jerSkel);
	}

	// JERICHO-HOOK: ped body colour. A module may force this ped flat black
	// (a burning / bailed-out body) or a flat tint, like the car
	// JER_EVENT_CAR_DRAW_COLOR hook. The ped models are drawn through
	// RenderModel, which builds its gouraud table from plotContext.planeColours,
	// so a flat colour means holding those at one value for this ped's draw.
	{
		int pedFlat = 0;
		unsigned int pedColour = 0;
		unsigned int pedSaved[8];
		JER_ARGS_PED_DRAW jerPed;

		jerPed.ped = pDrawingPed;
		jerPed.flatBlack = 0;
		jerPed.tintR = jerPed.tintG = jerPed.tintB = -1;
		jer_fire(JER_EVENT_PED_DRAW, &jerPed);

		if (jerPed.flatBlack)
		{
			pedFlat = 1;
			pedColour = 0;	// black
		}
		else if (jerPed.tintR >= 0 || jerPed.tintG >= 0 || jerPed.tintB >= 0)
		{
			int r = (jerPed.tintR < 0) ? 255 : (jerPed.tintR & 0xff);
			int g = (jerPed.tintG < 0) ? 255 : (jerPed.tintG & 0xff);
			int b = (jerPed.tintB < 0) ? 255 : (jerPed.tintB & 0xff);

			pedFlat = 1;
			// POLY/GTE colour words are B<<16 | G<<8 | R (red in the low byte)
			pedColour = (unsigned int)((b << 16) | (g << 8) | r);
		}

		if (pedFlat)
		{
			for (i = 0; i < 8; i++)
			{
				pedSaved[i] = plotContext.planeColours[i];
				plotContext.planeColours[i] = pedColour;
			}

			/* A ped is drawn with PLOT_NO_SHADE, and that path takes its colour from
			 * `combo` rather than from planeColours - so the flat colour has to go through
			 * the flag as well, or a "flat black" ped comes out in its normal clothes. */
			plotContext.flatColour = pedColour;
			plotContext.flags |= PLOT_FLAT_COLOUR;
		}

		gPedFlatNow = pedFlat;

		// JERICHO-HOOK: per-instance ped palette. A module selects one from the
		// PED_DRAW handler above; plotting only captures the CLUT address into each
		// primitive, so the swapped rows reach this instance and nobody else.
		jer_ped_palette_enter();

		if(bDoingShadow || draw)
		{
			if (pDrawingPed->pedType < OTHER_SPRITE)
		{
			// draw LOWERBACK - RTOE
			for (i = 1; i < NUM_BONES - 1; i++)
			{
				int id;
				BONE* pBone;

				pBone = &Skel[i];
				id = pBone->id & 127;

				if (bDoingShadow)
				{
					if (id != LSHOULDER
						&& id != RSHOULDER
						&& id != HIPS
						&& id != LOWERBACK
						&& id != ROOT
						&& id != JOINT
						&& id != LHIP
						&& id != RHIP)
					{
						DrawSprite(pDrawingPed, pBone, vJPos);
					}
				}
				else if (pBone->pModel != NULL && JerPoseIs(id, *pBone->pModel, JER_POSE_PLACED))
				{
					MODEL* model = *pBone->pModel;

					int bias = 2;

					if (id == JOINT_1)
						bias = 1;
					else if (id == HEAD)
						bias = 0;
					
					RenderModel(model, NULL, &v, bias, PLOT_NO_SHADE, 0, 0);
				}

#if 0
				// DEBUG DRAW SKELETON
				{
					extern void Debug_AddLine(VECTOR & pointA, VECTOR & pointB, CVECTOR & color);
					extern void Debug_AddLineOfs(VECTOR & pointA, VECTOR & pointB, VECTOR & ofs, CVECTOR & color);

					CVECTOR bbcv = { 0, 0, 250 };
					CVECTOR rrcv = { 250, 0, 0 };
					CVECTOR yycv = { 250, 250, 0 };

					VECTOR v0 = {
						vJPos[pBone->id & 127].vx,
						-vJPos[pBone->id & 127].vy,
						vJPos[pBone->id & 127].vz
					};

					VECTOR v1 = {
						vJPos[pBone->pParent->id & 127].vx,
						-vJPos[pBone->pParent->id & 127].vy,
						vJPos[pBone->pParent->id & 127].vz
					};

					VECTOR ofs = *(VECTOR*)&pDrawingPed->position;
					ofs.vy = -ofs.vy;
					//ofs.vy += 270;

					Debug_AddLineOfs(v0, v1, ofs, bbcv);
				}
#endif
			}
		}
		else
		{
			// draw LOWERBACK - RTOE
			for (i = 1; i < NUM_BONES - 1; i++)
			{
				BONE* pBone = &Skel[i];

				int id = pBone->id & 127;

				if (id != LSHOULDER
					&& id != RSHOULDER
					&& id != HEAD
					&& id != HIPS
					&& id != LOWERBACK
					&& id != ROOT
					&& id != JOINT
					&& id != LHIP
					&& id != RHIP)
				{
					DrawSprite(pDrawingPed, pBone, vJPos);
				}
			}

			// draw HEAD
			BONE* pBone = &Skel[HEAD];

			if (switch_detail_distance >> 2 < gCurrentZ)
			{
				DrawSprite(pDrawingPed, pBone, vJPos);
			}
			else
			{
				SVECTOR v1, v2;

				v1.vx = vJPos[pBone->id & 127].vx;
				v1.vy = vJPos[pBone->id & 127].vy;
				v1.vz = vJPos[pBone->id & 127].vz;

				v2.vx = vJPos[pBone->pParent->id & 127].vx;
				v2.vy = vJPos[pBone->pParent->id & 127].vy;
				v2.vz = vJPos[pBone->pParent->id & 127].vz;

				bAllreadyRotated = 1;
				DoCivHead(pDrawingPed, &v2, &v1);
				bAllreadyRotated = 0;
			}
		}
	}

		jer_ped_palette_leave();

		// restore the lighting the ped-colour block overrode
		if (pedFlat)
		{
			for (i = 0; i < 8; i++)
				plotContext.planeColours[i] = pedSaved[i];

			plotContext.flags &= ~PLOT_FLAT_COLOUR;

			if (pedFlatProbeOn())
				jer_log("ped flat draw: ped=%p colour=%08x type=%d padId=%d\n",
					(void*)pDrawingPed, pedColour, pDrawingPed->pedType, pDrawingPed->padId);
		}

		gPedFlatNow = 0;
	}

	// clear all id flags
	for (i = 0; i < NUM_BONES; i++)
		Skel[i].id = (LIMBS)(Skel[i].id & 127);
}

// [D] [T]
SVECTOR* GetModelVertPtr(LPPEDESTRIAN pDrawingPed, int boneId, int modelType)
{
	SVECTOR* base;
	int entry = pDrawingPed->pedEntry;

	if (entry < 0 || entry >= JER_PED_MAX_ENTRIES)
		entry = 0;

	if (pDrawingPed->pedType != OTHER_MODEL)
	{
		if (cTannerVNumbers[boneId & 127] != -1)
			return vTannerList + cTannerVNumbers[boneId & 127];

		return NULL;
	}

	base = vJerichoList[entry];

	/* JERICHO: -1 marks a slot StoreVertexLists did not fill; never index with it */
#define JER_VERTS(list, idx) ((idx) != -1 ? (list) + (idx) : NULL)

	switch (boneId)
	{
		case JOINT_1:
			return JER_VERTS(base, cJerichoVNumbers[entry][0]);
		case HEAD:
			return JER_VERTS(base, cJerichoVNumbers[entry][1]);
		case NECK:
			if (JerEntryNeckless(entry) && cTannerVNumbers[NECK] != -1)
				return vTannerList + cTannerVNumbers[NECK];
			return NULL;
		case LELBOW:
			return JER_VERTS(base, cJerichoVNumbers[entry][2]);
		case LHAND:
			return JER_VERTS(base, cJerichoVNumbers[entry][3]);
		case RELBOW:
			return JER_VERTS(base, cJerichoVNumbers[entry][4]);
		case RHAND:
			return JER_VERTS(base, cJerichoVNumbers[entry][5]);

		case LHIP:
			if (cJerichoHipsVNumber[entry] != -1)
				return vJerichoHipsList[entry];
			/* the entry's own hips is bound (SetSkelModelPointersForEntry) but was not
			 * snapshotted (too many vertices): Tanner's list does not fit it */
			if (pmJerichoHipsModels[entry] != NULL)
				return NULL;
			if (cTannerVNumbers[LHIP] != -1)
				return vTannerList + cTannerVNumbers[LHIP];
			return NULL;
		case LKNEE:
			return JER_VERTS(vJerichoLegList[entry], cJerichoLegVNumbers[entry][0]);
		case LFOOT:
			return JER_VERTS(vJerichoLegList[entry], cJerichoLegVNumbers[entry][1]);
		case LTOE:	/* crossed like stock Tanner: LTOE draws FOOT_RIGHT */
			return JER_VERTS(vJerichoLegList[entry], cJerichoLegVNumbers[entry][5]);
		case RHIP:
			return NULL;
		case RKNEE:
			return JER_VERTS(vJerichoLegList[entry], cJerichoLegVNumbers[entry][3]);
		case RFOOT:
			return JER_VERTS(vJerichoLegList[entry], cJerichoLegVNumbers[entry][4]);
		case RTOE:	/* crossed like stock Tanner: RTOE draws FOOT_LEFT */
			return JER_VERTS(vJerichoLegList[entry], cJerichoLegVNumbers[entry][2]);

		case LFINGERS:
			return JER_VERTS(vJerichoHandList[entry], cJerichoHandVNumbers[entry][0]);
		case RFINGERS:
			return JER_VERTS(vJerichoHandList[entry], cJerichoHandVNumbers[entry][1]);

		default:
			return NULL;
	}
#undef JER_VERTS
}

// [D] [T]
void newRotateBones(LPPEDESTRIAN pDrawingPed, BONE* poBone)
{
	SVECTOR* pVerts;
	MODEL* pModel;
	MATRIX mStore[32];
	int i, j;

	MATRIX _sMatrix;
	MATRIX _pMatrix;
	MATRIX _oMatrix;

	SVECTOR _svBone[2];
	SVECTOR _pD;
	VECTOR _vBoneRotated;

	int jerBoneSlot = JerBoneSlotFor(pDrawingPed, 0);	/* JERICHO: this ped's module-solved bones, if any */

	/* JERICHO: nothing is posed yet this draw */
	memset(gJerPoseModel, 0, sizeof(gJerPoseModel));
	memset(gJerPoseState, JER_POSE_STALE, sizeof(gJerPoseState));

	_pMatrix.t[0] = Skel[0].pvOrigPos->vx;
	_pMatrix.t[1] = Skel[0].pvOrigPos->vy;
	_pMatrix.t[2] = Skel[0].pvOrigPos->vz;

	// [A] it just happened to be bugged and weird implementation of YXZ rotation
	// replaced with regular RotMatrixYXZ
	SVECTOR r;
	r.vx = pDrawingPed->dir.vx & 0xfff;
	r.vy = pDrawingPed->dir.vy & 0xfff;
	r.vz = pDrawingPed->dir.vz & 0xfff;

	RotMatrixYXZ(&r, &_pMatrix);

	_svBone[0].vx = Skel[0].vOffset.vx;
	_svBone[0].vy = Skel[0].vOffset.vy;
	_svBone[0].vz = Skel[0].vOffset.vz;

	mStore[0] = _pMatrix;

	for (i = 0; i < 5; i++)
	{
		for (j = 1; j < 8; j++)
		{
			int id = lRoutes[i][j];

			if (id == ROOT)
				break;

			BONE* pBone = &Skel[id];

			_svBone[0].vx = pBone->vOffset.vx;
			_svBone[0].vy = pBone->vOffset.vy;
			_svBone[0].vz = pBone->vOffset.vz;

			if (bReverseYRotation == 0 || pBone->pParent->id != ROOT)
			{
				_svBone[1].vx = -pBone->pParent->pvRotation->vx;
				_svBone[1].vy = pBone->pParent->pvRotation->vy;
				_svBone[1].vz = pBone->pParent->pvRotation->vz;
			}
			else
			{
				_svBone[1].vx = pBone->pParent->pvRotation->vx;
				_svBone[1].vy = -pBone->pParent->pvRotation->vy;
				_svBone[1].vz = pBone->pParent->pvRotation->vz;
			}

			if (id == HEAD)
				_svBone[1].vy -= pDrawingPed->head_rot;

			RotMatrixZYX_gte(&_svBone[1], &_sMatrix);

			_sMatrix.t[0] = _svBone[0].vx;
			_sMatrix.t[1] = _svBone[0].vy;
			_sMatrix.t[2] = _svBone[0].vz;

			_pMatrix = mStore[pBone->pParent->id & 127];

			gte_MulMatrix0(&_pMatrix, &_sMatrix, &_oMatrix);

			/* JERICHO: remember the animated matrix (jer_anim_get_bone_matrix) */
			gJerAnimMat[id & 127] = _oMatrix;
			gJerAnimMatPed = pDrawingPed;

			/* JERICHO: a module-solved bone orientation (jer_anim_set_bone_matrix) */
			if (jerBoneSlot >= 0 && gJerBoneSlots[jerBoneSlot].on[id & 127])
			{
				int mr, mc;

				for (mr = 0; mr < 3; mr++)
					for (mc = 0; mc < 3; mc++)
						_oMatrix.m[mr][mc] = gJerBoneSlots[jerBoneSlot].mat[id & 127].m[mr][mc];
			}
			gte_SetRotMatrix(&_oMatrix);

			gte_ldv0(&_svBone[0]);
			gte_rtv0();

			gte_stlvnl(&_vBoneRotated);

			pBone->vCurrPos.vx = _vBoneRotated.vx;
			pBone->vCurrPos.vy = _vBoneRotated.vy;
			pBone->vCurrPos.vz = _vBoneRotated.vz;

			if (pBone->id < 127)
			{
				pVerts = GetModelVertPtr(pDrawingPed, pBone->id, 0);

				if ((pDrawingPed->pedType < OTHER_SPRITE || pBone->id == HEAD)
					&& pBone->pModel != NULL
					&& pVerts != NULL)
				{
					pModel = *pBone->pModel;

					SVECTOR* pmVerts = GET_MODEL_DATA(SVECTOR, pModel, vertices);
					int numVerts = pModel->num_vertices;

					/* JERICHO: one vertex at a time (the rotation matrix is fixed for the
					 * bone), so a baked part is not limited to an 80-entry stack array -
					 * a bigger one overran it into mStore and threw the next limbs off */
					for (int c = 0; c < numVerts; c++)
					{
						_pD.vx = pVerts[c].vx + _svBone[0].vx;
						_pD.vy = pVerts[c].vy + _svBone[0].vy;
						_pD.vz = pVerts[c].vz + _svBone[0].vz;

						gte_ldv0(&_pD);

						gte_rtv0();

						gte_stlvnl(&_vBoneRotated);

						pmVerts[c].vx = _vBoneRotated.vx;
						pmVerts[c].vy = _vBoneRotated.vy;
						pmVerts[c].vz = _vBoneRotated.vz;
					}

					if ((pBone->id & 127) < JER_POSE_SLOTS)
					{
						gJerPoseModel[pBone->id & 127] = pModel;
						gJerPoseState[pBone->id & 127] = JER_POSE_POSED;
					}
				}
			}

			mStore[id] = _oMatrix;
		}
	};
}


// [D] [T]
void DrawCiv(LPPEDESTRIAN pPed)
{
	SVECTOR* vert2;
	SVECTOR* vert1;
	short size;
	int shift;
	int boneId;
	int frame;
	int i, j;
	int phase;
	SVECTOR pos;
	VECTOR pos1;
	SVECTOR rot;
	MATRIX workmatrix;
	CVECTOR cv;
	VECTOR ppos;
	int bHeadModel;

	DVECTOR sxyList[40];
	int szList[40];
	SVECTOR srLerpData[40];

	bHeadModel = 0;

	frame = pPed->frame1 / 2;

	vert1 = (SVECTOR*)pPed->motion;

	// [A] alpha 1.6 bug fix
	if (!vert1)
		return;

	vert2 = vert1 + frame * 30;

	shift = (pPed->flags >> 15) & 0xFF; // HMMM?

	if (pPed->frame1 & 1)
	{
		if (pPed->frame1 < 30)
			vert1 += (frame + 1) * 30;

		// interpolate between frames
		for (i = 0; i < 31; i++)
		{
			srLerpData[i].vx = vert1->vx + vert2->vx >> 1;
			srLerpData[i].vy = vert1->vy + vert2->vy >> shift + 1;
			srLerpData[i].vz = vert1->vz + vert2->vz >> 1;

			vert1++;
			vert2++;
		}
	}
	else
	{
		for (i = 0; i < 31; i++)
		{
			srLerpData[i].vx = vert2->vx;
			srLerpData[i].vy = vert2->vy >> shift;
			srLerpData[i].vz = vert2->vz;

			vert2++;
		}
	}

	pos.vx = pPed->position.vx - camera_position.vx;
	pos.vy = pPed->position.vy - camera_position.vy;
	pos.vz = pPed->position.vz - camera_position.vz;

	gte_SetRotMatrix(&inv_camera_matrix);
	gte_ldv0(&pos);
	gte_rtv0();

	gte_stlvnl(&pos1);
	gte_SetTransVector(&pos1);

	// [A] it just happened to be bugged and weird implementation of YXZ rotation
	// replaced with regular RotMatrixYXZ
	rot.vx = pPed->dir.vx & 0xfff;
	rot.vy = pPed->dir.vy & 0xfff;
	rot.vz = pPed->dir.vz & 0xfff;

	RotMatrixYXZ(&rot, &workmatrix);
	
	gte_MulMatrix0(&inv_camera_matrix, &workmatrix, &workmatrix);
	gte_SetRotMatrix(&workmatrix);

	gte_ldv3(&srLerpData[0], &srLerpData[1], &srLerpData[2]);
	gte_rtpt();
	gte_stsz(&gCurrentZ);

	szList[0] = gCurrentZ;

	if (gCurrentZ > switch_detail_distance)
		return;

	// translate bones to screen and draw sprites
	j = 0;
	for (i = 0; i < 15; i++)
	{
		if (j < 30)
		{
			gte_stsxy3(&sxyList[j], &sxyList[j+1], &sxyList[j+2]);
			gte_stsz3(&szList[j], &szList[j+1], &szList[j+2]);
		}

		if (j < 27)
		{
			j += 3;

			gte_ldv3(&srLerpData[j], &srLerpData[j+1], &srLerpData[j+2]);
			gte_rtpt();
		}

		boneId = boneIdvals[i];
		
		if (boneId == HEAD && szList[0] <= switch_detail_distance / 2)
			bHeadModel = 1;
		else
			DrawBodySprite(pPed, boneId, (VERTTYPE*)&sxyList[i*2], (VERTTYPE*)&sxyList[i*2 + 1], szList[i*2], szList[i*2+1]);
	}

	// show head
	if (bHeadModel)
	{
		bAllreadyRotated = 0;
		DoCivHead(pPed, &srLerpData[5], &srLerpData[4]);

		ppos.vx = 0;
		ppos.vy = 0;
		ppos.vz = 0;

		gte_SetTransVector(&ppos);
	}

	// make shadow
	ppos.vx = pPed->position.vx;
	ppos.vy = pPed->position.vy;
	ppos.vz = pPed->position.vz;

	phase = (pPed->frame1 & 15) * 2;

	cv.b = 40;
	cv.g = 40;
	cv.r = 40;

	ppos.vy = (10 - MapHeight(&ppos)) - camera_position.vy;
	ppos.vx = ppos.vx - camera_position.vx;
	ppos.vz = ppos.vz - camera_position.vz;

	if (phase < 8)
		size = phase + 80;
	else
		size = -phase + 112;

	RoundShadow(&ppos, &cv, size);
}

// [D] [T]
void SetSkelModelPointersForEntry(int type, int entry)
{
	if (entry < 0 || entry >= JER_PED_MAX_ENTRIES)
		entry = 0;

	if (type == OTHER_MODEL)
	{
		Skel[JOINT_1].pModel = &pmJerichoModels[entry][0];
		Skel[HEAD].pModel = &pmJerichoModels[entry][1];
		Skel[LELBOW].pModel = &pmJerichoModels[entry][2];
		Skel[LHAND].pModel = &pmJerichoModels[entry][3];
		Skel[RELBOW].pModel = &pmJerichoModels[entry][4];
		Skel[RHAND].pModel = &pmJerichoModels[entry][5];

		/* Match the engine's static Tanner leg bindings: the hip joints draw the
		 * resident HIPS mesh, and the thigh/calf/foot models hang off
		 * LKNEE/LFOOT/LTOE (and the right-side equivalents). */
		/* No Tanner HIPS under a JMPPED character: it is Tanner's mesh on Tanner's
		 * page/CLUT, so it showed as a stray segment, clipped through the seat on
		 * car entry, and tinted apart from the rest of the body. */
		Skel[LHIP].pModel = pmJerichoHipsModels[entry] ? &pmJerichoHipsModels[entry] : NULL;
		Skel[RHIP].pModel = NULL;
		Skel[LKNEE].pModel = pmJerichoLegModels[entry][0] ? &pmJerichoLegModels[entry][0] : &pmTannerModels[11];
		Skel[LFOOT].pModel = pmJerichoLegModels[entry][1] ? &pmJerichoLegModels[entry][1] : &pmTannerModels[12];
		/* Toes cross over exactly like the static Tanner bindings (LTOE=pm[13]
		 * FOOT_RIGHT, RTOE=pm[7] FOOT_LEFT); archive leg slot 2 is FOOT_LEFT and 5
		 * is FOOT_RIGHT. */
		Skel[LTOE].pModel = pmJerichoLegModels[entry][5] ? &pmJerichoLegModels[entry][5] : &pmTannerModels[13];
		Skel[RKNEE].pModel = pmJerichoLegModels[entry][3] ? &pmJerichoLegModels[entry][3] : &pmTannerModels[5];
		Skel[RFOOT].pModel = pmJerichoLegModels[entry][4] ? &pmJerichoLegModels[entry][4] : &pmTannerModels[6];
		Skel[RTOE].pModel = pmJerichoLegModels[entry][2] ? &pmJerichoLegModels[entry][2] : &pmTannerModels[7];
		Skel[LFINGERS].pModel = pmJerichoHandModels[entry][0] ? &pmJerichoHandModels[entry][0] : &pmTannerModels[10];
		Skel[RFINGERS].pModel = pmJerichoHandModels[entry][1] ? &pmJerichoHandModels[entry][1] : &pmTannerModels[4];

		bodyShiftValue = BODY_OFFSET + JERICHO_BODY_OFFSET;
		torsoShiftValue = TORSO_OFFSET + JERICHO_TORSO_OFFSET;

		{
			static int reportedType = -2;
			static MODEL* reportedLeg = NULL;
			static int reportedEntry = -1;

			if (reportedType != type || reportedLeg != pmJerichoLegModels[entry][0] || reportedEntry != entry)
			{
				reportedType = type;
				reportedEntry = entry;
				reportedLeg = pmJerichoLegModels[entry][0];

				printInfo("skeleton: entry %d torso=%p head=%p arms=%p/%p/%p/%p legs=%s bodyShift=%d torsoShift=%d\n",
					entry,
					(void*)pmJerichoModels[entry][0], (void*)pmJerichoModels[entry][1],
					(void*)pmJerichoModels[entry][2], (void*)pmJerichoModels[entry][3],
					(void*)pmJerichoModels[entry][4], (void*)pmJerichoModels[entry][5],
					pmJerichoLegModels[entry][0] ? "baked" : "Tanner",
					bodyShiftValue, torsoShiftValue);
			}
		}
	}
	else
	{
		Skel[JOINT_1].pModel = &pmTannerModels[0];
		Skel[HEAD].pModel = &pmTannerModels[1];
		Skel[LELBOW].pModel = &pmTannerModels[8];
		Skel[LHAND].pModel = &pmTannerModels[9];
		Skel[RELBOW].pModel = &pmTannerModels[2];
		Skel[RHAND].pModel = &pmTannerModels[3];
		Skel[LHIP].pModel = &pmTannerModels[15]; // [A] Tanner looks better with no model here but let's keep it

		/* Restore the static Tanner legs/hands: a JMPPED character drawn earlier in
		 * the frame leaves its baked parts bound here, and Tanner's vertex list
		 * cannot drive them (the hit-or-miss Tanner / garbled car entry). */
		Skel[RHIP].pModel = NULL;
		Skel[LKNEE].pModel = &pmTannerModels[11];
		Skel[LFOOT].pModel = &pmTannerModels[12];
		Skel[LTOE].pModel = &pmTannerModels[13];
		Skel[RKNEE].pModel = &pmTannerModels[5];
		Skel[RFOOT].pModel = &pmTannerModels[6];
		Skel[RTOE].pModel = &pmTannerModels[7];
		Skel[LFINGERS].pModel = &pmTannerModels[10];
		Skel[RFINGERS].pModel = &pmTannerModels[4];

		bodyShiftValue = BODY_OFFSET;
		torsoShiftValue = TORSO_OFFSET;
	}
}


void SetSkelModelPointers(int type)
{
	SetSkelModelPointersForEntry(type, 0);
}


int iCurrBone = 0;

/* JERICHO-HOOK: the pose pass is gated on the shared ped ownership rule
 * (the player's ped or a module-owned ped), not on a model id. The player
 * may be TANNER_MODEL, the other player model (mp's character), or an
 * owned NPC; all of them have the same skeleton channel. */
static void JerPedPoseHook(LPPEDESTRIAN pPed)
{
	if (pPed->padId >= 0 || jer_npc_owned(pPed))
	{
		/* JERICHO: pvRotation points straight into the shared animation
		 * data (pPed->motion). Give the pose pass a private per-draw copy so
		 * a mod's rotation writes can never corrupt the clip (the cause of
		 * the accumulating pancake pose); SetupTannerSkeleton re-points the
		 * bones at the clip every draw. */
		static SVECTOR jerPoseRot[NUM_BONES];
		int jb;
		JER_ARGS_PED_POSE jerPose;

		for (jb = 0; jb < NUM_BONES; jb++)
		{
			if (Skel[jb].pvRotation == NULL)
				continue;
			jerPoseRot[jb].vx = Skel[jb].pvRotation->vx;
			jerPoseRot[jb].vy = Skel[jb].pvRotation->vy;
			jerPoseRot[jb].vz = Skel[jb].pvRotation->vz;
			jerPoseRot[jb].pad = 0;
			Skel[jb].pvRotation = &jerPoseRot[jb];
		}

		jerPose.ped = pPed;
		jerPose.skel = Skel;
		jerPose.dir = pPed->dir.vy;
		jerPose.isTanner = (pPed->pedType == TANNER_MODEL);
		jer_fire(JER_EVENT_PED_POSE, &jerPose);
	}
}

// [D] [T]
void DrawTanner(LPPEDESTRIAN pPed)
{
	int iVar1;
	VECTOR v;
	CVECTOR cV;

	bDoingShadow = 0;

	SetSkelModelPointersForEntry(pPed->pedType, pPed->pedEntry);
	SetupTannerSkeleton(pPed);

	// JERICHO-HOOK: the pose hook — the ONLY window where a per-bone
	// ROTATION write (mutating *Skel[i].pvRotation, read by
	// newRotateBones right below) takes effect.
	JerPedPoseHook(pPed);

	newRotateBones(pPed, &Skel[LOWERBACK]);

	// [A] I don't know but it works
	gte_SetRotMatrix(&inv_camera_matrix);

	iCurrBone = 0;
	newShowTanner(pPed);

	v.vx = pPed->position.vx;
	v.vy = -pPed->position.vy;
	v.vz = pPed->position.vz;
	
	v.vy = -camera_position.vy - MapHeight(&v);// - camera_position.vy;

	v.vx = (pPed->position.vx - camera_position.vx) + Skel[ROOT].pvOrigPos->vx;
	v.vz = (pPed->position.vz - camera_position.vz) + Skel[ROOT].pvOrigPos->vz;
	//v.vy = -camera_position.vy - MapHeight((VECTOR*)&pPed->position);

	bDoingShadow = 1;

	if (pPed->padId == 0)
	{
		if (gTimeOfDay == TIME_NIGHT)
		{
			cV.b = 12;
			cV.g = 12;
			cV.r = 12;
			TannerShadow(pPed, &v, moon_position + GameLevel, &cV, pPed->dir.vy);
		}
		else
		{
			cV.b = 32;
			cV.g = 32;
			cV.r = 32;
			TannerShadow(pPed, &v, sun_position + GameLevel, &cV, pPed->dir.vy);
		}
	}
	bDoingShadow = 0;
}

// [D] [T]
int DrawCharacter(LPPEDESTRIAN pPed)
{
	int fr;
	short size;
	int phase;

	CVECTOR cV;
	VECTOR v;
	CVECTOR cv;
	VECTOR pos;

	/* JERICHO: this is the main (non-shadow) pass, same as DrawTanner; a
	 * shadow flag left set by an earlier draw must not reach the PED_SKELETON
	 * phases newShowTanner fires below (jerSkel.shadow) */
	char* jerSavedMotion = pPed->motion;
	char jerSavedFrame = pPed->frame1;

	bDoingShadow = 0;

	/* JERICHO: a baked / Jericho ped that is standing (speed 0 on a walk or run clip) held the walk
	 * cycle's frames and read as shuffling in place: show the stock idle pose (BACK, frame 0) */
	if (pPed->pedType == OTHER_MODEL && pPed->speed == 0 && pPed->type < PED_ACTION_BACK &&
		!(pPed->flags & 4) && PED_ACTION_BACK < ThisMotion && MotionCaptureData[PED_ACTION_BACK] != NULL)
	{
		pPed->motion = MotionCaptureData[PED_ACTION_BACK];
		pPed->frame1 = 0;
	}

	SetSkelModelPointersForEntry(pPed->pedType, pPed->pedEntry);
	SetupTannerSkeleton(pPed);

	/* the other player model / custom character draws through here */
	JerPedPoseHook(pPed);

	newRotateBones(pPed, &Skel[LOWERBACK]);

	gte_SetRotMatrix(&inv_camera_matrix);

	iCurrBone = 0;
	newShowTanner(pPed);

	pPed->motion = jerSavedMotion;
	pPed->frame1 = jerSavedFrame;

	/* JERICHO: the player as Jericho (cheat12) is OTHER_MODEL and was never given a
	 * shadow; DrawTanner shadows any padId 0 ped, so do the same here */
	if ((pUsedPeds->pNext == NULL && pPed->pedType == TANNER_MODEL)
		|| (pPed->pedType == OTHER_MODEL && pPed->padId == 0))
	{
		v.vx = (pPed->position.vx - camera_position.vx) + Skel[ROOT].pvOrigPos->vx;
		v.vz = (pPed->position.vz - camera_position.vz) + Skel[ROOT].pvOrigPos->vz;

		bDoingShadow = 1;
		v.vy = -camera_position.vy - MapHeight((VECTOR*)&pPed->position);

		if (gTimeOfDay == TIME_NIGHT)
		{
			cV.b = cV.g = cV.r = 12;
			TannerShadow(pPed, &v, moon_position + GameLevel, &cV, pPed->dir.vy);
		}
		else
		{
			cV.b = cV.g = cV.r = 32;
			TannerShadow(pPed, &v, sun_position + GameLevel, &cV, pPed->dir.vy);
		}

		bDoingShadow = 0;
	}
	else if (pPed->pedType == CIVILIAN)
	{
		pos.vx = pPed->position.vx;
		pos.vy = pPed->position.vy;
		pos.vz = pPed->position.vz;

		fr = pPed->frame1 & 7;
		phase = fr * 2;

		pos.vy = (30 - MapHeight(&pos)) - camera_position.vy;

		pos.vx -= camera_position.vx;
		pos.vz -= camera_position.vz;

		if (phase < 8)
			size = phase + 80;
		else
			size = -phase + 96;

		cv.b = cv.g = cv.r = 40;
		
		RoundShadow(&pos, &cv, size);
	}

	return 1;
}


/* JERICHO: a civilian or roadblock police officer drawn with the 23-bone skeleton (jer_civ_promote).
 * The ped stays a CIVILIAN for the whole game (the stock AI drives and removes it); only its draw changes.
 * When JMPPED.LEV carries baked Civilian / Police entries, DrawSkelCiv binds OTHER_MODEL to the matching
 * entry instead of falling back to Tanner placeholders. Roadblock police (COPSTAND / COPCROUCH) hold a
 * two-handed pistol stance over the standing / tactical-crouch skeleton clip. */
static int gJerCivPhase[MAX_PEDESTRIANS];	/* 1/16 frame units */
static int gJerCivPhaseTick[MAX_PEDESTRIANS];
static int gJerCivLastX[MAX_PEDESTRIANS], gJerCivLastZ[MAX_PEDESTRIANS];
static int gJerCivMoving[MAX_PEDESTRIANS];	/* moved on the last tick */

static int JerSkelCivEntryReady(int entry)
{
	return entry >= 0 && entry < JER_PED_MAX_ENTRIES &&
		JerPedImportReady() &&
		pmJerichoModels[entry][0] != NULL &&
		cJerichoVNumbers[entry][0] != -1;
}

static void JerResolveCivEntries(int* outCiv0, int* outCiv1, int* outPolice)
{
	static int cachedGen = -1;
	static int cachedCount = -1;
	static int sCiv0 = -1, sCiv1 = -1, sPolice = -1;
	int gen = JerPedSkeletonGeneration();
	int count = JerPedEntryCount();

	if (gen != cachedGen || count != cachedCount)
	{
		int e;

		sCiv0 = -1;
		sCiv1 = -1;
		sPolice = -1;

		for (e = 0; e < count && e < JER_PED_MAX_ENTRIES; e++)
		{
			const char* nm = JerPedEntryName(e);

			if (nm == NULL)
				continue;

			if (strcmp(nm, "Civilian") == 0)
				sCiv0 = e;
			else if (strcmp(nm, "Civilian 2") == 0)
				sCiv1 = e;
			else if (strcmp(nm, "Police") == 0)
				sPolice = e;
		}

		cachedGen = gen;
		cachedCount = count;
	}

	*outCiv0 = JerSkelCivEntryReady(sCiv0) ? sCiv0 : -1;
	*outCiv1 = JerSkelCivEntryReady(sCiv1) ? sCiv1 : -1;
	*outPolice = JerSkelCivEntryReady(sPolice) ? sPolice : -1;
}

void DrawSkelCiv(LPPEDESTRIAN pPed)
{
	SVECTOR copRot[NUM_BONES];
	char* savedMotion;
	char savedFrame;
	char savedType;
	unsigned char savedEntry;
	int slot = (int)(pPed - pedestrians);
	int lump, cycle, rate, sp, fixedFrame = -1;
	int isPolice, copAimPose = 0;
	int drawModelType = TANNER_MODEL;
	int drawEntry = 0;
	int eCiv0, eCiv1, ePolice;
	CVECTOR cv;
	VECTOR pos;

	if (slot < 0 || slot >= MAX_PEDESTRIANS)
	{
		DrawCiv(pPed);
		return;
	}

	isPolice = ((pPed->flags & 8) != 0 || pPed->pallet == 85 ||
		pPed->type == PED_ACTION_COPSTAND || pPed->type == PED_ACTION_COPCROUCH);

	if (pPed->type == PED_ACTION_CIVWALK)
	{
		lump = PED_ACTION_WALK;
		cycle = 16;
	}
	else if (pPed->type == PED_ACTION_CIVRUN || pPed->type == PED_ACTION_JUMP)
	{
		lump = PED_ACTION_RUN;
		cycle = 17;
	}
	else if (pPed->type == PED_ACTION_COPSTAND)
	{
		lump = PED_ACTION_BACK;
		cycle = 16;
		fixedFrame = 0;
		copAimPose = 1;
	}
	else if (pPed->type == PED_ACTION_COPCROUCH)
	{
		lump = PED_ACTION_SIT;
		cycle = 16;
		fixedFrame = 7;	/* mid-kneel tactical crouch */
		copAimPose = 1;
	}
	else
	{
		DrawCiv(pPed);	/* sit, talk: keep stock sprite path */
		return;
	}

	if (lump >= ThisMotion || MotionCaptureData[lump] == NULL)
	{
		DrawCiv(pPed);
		return;
	}

	/* fading out: a dither (draws on `fade` of every 8 ticks) */
	{
		int fade = jer_civ_fade(pPed);

		if (fade < 8 && (FrameCnt & 7) >= fade)
			return;
	}

	if (fixedFrame < 0)
	{
		if (gJerCivPhaseTick[slot] != FrameCnt)
		{
			if (!pauseflag && FrameCnt - gJerCivPhaseTick[slot] < 8)
			{
				/* advance by the ground actually covered, so the feet match the pace (the Tanner clips
				 * cover about 14 units per frame walking, 40 running) and a ped that is not moving does
				 * not run the cycle on the spot */
				int dx = pPed->position.vx - gJerCivLastX[slot];
				int dz = pPed->position.vz - gJerCivLastZ[slot];
				int dist = (dx < 0 ? -dx : dx) + (dz < 0 ? -dz : dz);

				gJerCivMoving[slot] = dist > 1;
				rate = (lump == PED_ACTION_WALK) ? dist * 16 / 14 : dist * 16 / 40;
				gJerCivPhase[slot] = (gJerCivPhase[slot] + cycle * 16 - rate % (cycle * 16)) % (cycle * 16);	/* the clip plays backwards for a civilian's heading */
			}
			else
				gJerCivMoving[slot] = 1;

			gJerCivLastX[slot] = pPed->position.vx;
			gJerCivLastZ[slot] = pPed->position.vz;
			gJerCivPhaseTick[slot] = FrameCnt;
		}

		/* standing: the stock idle pose, not a frozen mid-stride */
		if (!gJerCivMoving[slot] && PED_ACTION_BACK < ThisMotion && MotionCaptureData[PED_ACTION_BACK] != NULL)
		{
			lump = PED_ACTION_BACK;
			cycle = 16;
			fixedFrame = 0;
		}
	}

	JerResolveCivEntries(&eCiv0, &eCiv1, &ePolice);

	if (isPolice && ePolice >= 0)
	{
		drawModelType = OTHER_MODEL;
		drawEntry = ePolice;
	}
	else if (!isPolice && (eCiv0 >= 0 || eCiv1 >= 0))
	{
		drawModelType = OTHER_MODEL;
		if (eCiv0 >= 0 && eCiv1 >= 0)
			drawEntry = (((slot + (pPed->pallet & 0xf)) & 3) == 0) ? eCiv1 : eCiv0;
		else
			drawEntry = (eCiv0 >= 0) ? eCiv0 : eCiv1;
	}

	savedMotion = pPed->motion;
	savedFrame = pPed->frame1;
	savedType = pPed->pedType;
	savedEntry = pPed->pedEntry;

	pPed->motion = MotionCaptureData[lump];
	pPed->frame1 = (char)((fixedFrame >= 0) ? fixedFrame : ((gJerCivPhase[slot] / 16) % cycle));
	pPed->pedType = (char)drawModelType;
	pPed->pedEntry = (unsigned char)drawEntry;

	bDoingShadow = 0;

	SetSkelModelPointersForEntry(drawModelType, drawEntry);
	SetupTannerSkeleton(pPed);

	/* Layer two-handed pistol aiming stance onto standing/crouching roadblock officers
	 * using a private rotation buffer so shared MotionCaptureData is never mutated. */
	if (copAimPose)
	{
		int jb;

		for (jb = 0; jb < NUM_BONES; jb++)
		{
			if (Skel[jb].pvRotation == NULL)
				continue;

			copRot[jb] = *Skel[jb].pvRotation;
			Skel[jb].pvRotation = &copRot[jb];
		}

		/* Right arm extended aiming pistol; left arm brought across in two-handed grip */
		copRot[RSHOULDER].vx = 21;   copRot[RSHOULDER].vy = 726;  copRot[RSHOULDER].vz = -56;
		copRot[RELBOW].vx = -14;     copRot[RELBOW].vy = 404;     copRot[RELBOW].vz = -56;
		copRot[RHAND].vx = 0;        copRot[RHAND].vy = 0;        copRot[RHAND].vz = 0;
		copRot[LSHOULDER].vx = -21;  copRot[LSHOULDER].vy = -680; copRot[LSHOULDER].vz = 56;
		copRot[LELBOW].vx = -14;     copRot[LELBOW].vy = -440;    copRot[LELBOW].vz = 56;
		copRot[LHAND].vx = 0;        copRot[LHAND].vy = 0;        copRot[LHAND].vz = 0;
	}

	JerPedPoseHook(pPed);
	newRotateBones(pPed, &Skel[LOWERBACK]);
	gte_SetRotMatrix(&inv_camera_matrix);
	iCurrBone = 0;
	newShowTanner(pPed);

	pPed->motion = savedMotion;
	pPed->frame1 = savedFrame;
	pPed->pedType = savedType;
	pPed->pedEntry = savedEntry;

	/* the round blob civilians have always had */
	pos.vx = pPed->position.vx;
	pos.vy = pPed->position.vy;
	pos.vz = pPed->position.vz;
	pos.vy = (30 - MapHeight(&pos)) - camera_position.vy;
	pos.vx -= camera_position.vx;
	pos.vz -= camera_position.vz;
	cv.b = cv.g = cv.r = 40;
	RoundShadow(&pos, &cv, 88);
}

POLY_FT4 ft4TannerShadow[2];
TILE tileTannerClear[2];
extern TEXTURE_DETAILS tannerShadow_texture;
RECT16 rectTannerWindow;

// [D] [T]
void InitTannerShadow(void)
{
	u_char brightness;
	TILE* tile;
	POLY_FT4* poly;
	int i;

	if (gTimeOfDay == TIME_NIGHT)
		brightness = 12;
	else
		brightness = 32;

	poly = ft4TannerShadow;
	tile = tileTannerClear;
	
	rectTannerWindow.w = 64;
	rectTannerWindow.h = 128;
	rectTannerWindow.x = tpagepos[nperms + 1].x;
	rectTannerWindow.y = tpagepos[nperms + 1].y + 128;

	for (i = 0; i < 2; i++)
	{
		int offs = 0;
		if(GameLevel == 2) // [A] bug fix for vegas
			offs = 18;
		
		poly->u0 = tannerShadow_texture.coords.u1 / 4 - 1;
		poly->v0 = tannerShadow_texture.coords.v1 + offs;
		
		poly->u1 = tannerShadow_texture.coords.u0 / 4 + 1;
		poly->v1 = tannerShadow_texture.coords.v0 + offs;
		
		poly->u2 = tannerShadow_texture.coords.u3 / 4 - 1;
		poly->v2 = tannerShadow_texture.coords.v3 + offs - 18;

		poly->u3 = tannerShadow_texture.coords.u2 / 4 + 1;
		poly->v3 = tannerShadow_texture.coords.v2 + offs - 18;

		poly->tpage = getTPage(2, 0, rectTannerWindow.x, rectTannerWindow.y);

		setPolyFT4(poly);
		setSemiTrans(poly, 1);

		poly->r0 = poly->g0 = poly->b0 = brightness;
		poly++;

		setTile(tile);

		tile->x0 = 0;
		tile->y0 = 0;
		tile->w = 64;
		tile->h = 128;
		tile->r0 = 0;
		tile->g0 = 0;
		tile->b0 = 0;
		tile++;
	}
}

// [D] [T]
void TannerShadow(LPPEDESTRIAN pDrawingPed, VECTOR* pPedPos, SVECTOR* pLightPos, CVECTOR* col, short angle)
{
	POLY_FT4* curPoly;
	DR_ENV* dr_env;
	SVECTOR vert[4];
	DRAWENV drEnv;

	VECTOR cp;
	SVECTOR ca;

	VECTOR myVector;
	int z0, z1, z2, z3;
	int i;
	int cn, sn;
	int vx, vz;

	int Tangle;

#ifndef PSX
	if (gDemoLevel)
		return;
#endif

#ifdef __EMSCRIPTEN__
	// since any WebGL isn't able to make it drawn...
	return;
#endif

	if (NumPlayers > 1)
		return;

	SetDefDrawEnv(&drEnv, 0, current->draw.clip.y, 320, 256);

	dr_env = (DR_ENV*)current->primptr;
	SetDrawEnv(dr_env, &drEnv);

	addPrim(current->ot + OTSIZE - 1, dr_env);
	current->primptr += sizeof(DR_ENV);

	curPoly = &ft4TannerShadow[current->id];

	Tangle = ratan2(-pLightPos->vx, pLightPos->vz);

	SetVec(&vert[0], -128, 0, -320);
	SetVec(&vert[1], 128, 0, -320);
	SetVec(&vert[2], -128, 0, 40);
	SetVec(&vert[3], 128, 0, 40);

	for (i = 0; i < 4; i++)
	{
		cn = RCOS(Tangle); sn = RSIN(Tangle);

		vx = vert[i].vx; vz = vert[i].vz;

		vert[i].vx = FIXED(vx * cn) - FIXED(vz * sn);
		vert[i].vz = FIXED(vx * sn) + FIXED(vz * cn);

		VecAdd(&vert[i], &vert[i], pPedPos);
	}

	gte_SetRotMatrix(&inv_camera_matrix);
	gte_SetTransVector(&dummy);

	gte_ldv3(&vert[0], &vert[1], &vert[2]);
	gte_rtpt();

	gte_stsxy3(&curPoly->x0, &curPoly->x1, &curPoly->x2);
	gte_stsz3(&z0, &z1, &z2);

	gte_ldv0(&vert[3]);

	gte_rtps();

	gte_stsxy(&curPoly->x3);
	gte_stsz(&z3);

	if (z0 < z1)
		z0 = (z0 + z1) / 2;
	else
		z1 = (z0 + z1) / 2;

	if (z2 < z3)
		z2 = (z2 + z3) / 2;
	else
		z3 = (z2 + z3) / 2;

	if (z0 > 28)
		z0 = z0 - 20;
	else
		z0 = 8;

	if (z1 > 28)
		z1 = z1 - 20;
	else
		z1 = 8;

	if (z2 > 28)
		z2 = z2 - 20;
	else
		z2 = 8;

	if (z3 > 28)
		z3 = z3 - 20;
	else
		z3 = 8;

	addPrim(current->ot + (z0 * 2 + z3 * 6 >> 6), curPoly);
	//SubdivShadow(z0, z1, z2, z3, ft4TannerShadow + current->id);

	{
		// store vectors
		cp = camera_position;
		ca = camera_angle;
		z1 = scr_z;

		// setup new camera
		SetVec(&camera_position,
			pDrawingPed->position.vx + (pLightPos->vx * 90 >> 0xc),
			pDrawingPed->position.vy + (pLightPos->vy * 90 >> 0xc),
			pDrawingPed->position.vz + (pLightPos->vz * 90 >> 0xc));

		SetVec(&myVector, pDrawingPed->position.vx, pDrawingPed->position.vy, pDrawingPed->position.vz);
		PointAtTarget(&camera_position, &myVector, &camera_angle);

		// build matrix
		gte_SetGeomOffset(32, 60);
		SetGeomScreen(scr_z = 200);
		BuildWorldMatrix();

		// clear to black and draw Tanner sprites
		newShowTanner(pDrawingPed);
		addPrim(current->ot + OTSIZE - 1, &tileTannerClear[current->id]);

		// restore vectors
		camera_position = cp;
		camera_angle = ca;
		scr_z = z1;

		// build matix
		gte_SetGeomOffset(160, 128);
		SetGeomScreen(scr_z);
		BuildWorldMatrix();
	}
	
	SetDefDrawEnv(&drEnv, rectTannerWindow.x, rectTannerWindow.y, rectTannerWindow.w, rectTannerWindow.h);
	drEnv.dfe = 0; // we're drawing into VRAM - don't draw on screen
	drEnv.dtd = 0; // [A] no need in dithering

	dr_env = (DR_ENV*)current->primptr;
	SetDrawEnv(dr_env, &drEnv);

	addPrim(current->ot + OTSIZE - 1, dr_env);
	current->primptr += sizeof(DR_ENV);
}

// [A] - totally custom function but it works pretty much same as original
void DoCivHead(LPPEDESTRIAN pPed, SVECTOR* vert1, SVECTOR* vert2)
{
	SVECTOR spos;
	VECTOR pos;
	SVECTOR headpos;
	MATRIX* pHeadRot;
	int oldcombointensity;

	if (gPed1HeadModelPtr == NULL)
		return;

	pHeadRot = (MATRIX*)&matrixtable[((pPed->dir.vy - pPed->head_rot) / 64) & 0x3F];

	if (bAllreadyRotated) // not needed to rotate vert1
	{
		headpos.vx = vert1->vx;
		headpos.vy = vert1->vy;
		headpos.vz = vert1->vz;
	}
	else
	{
		gte_SetRotMatrix(&matrixtable[((pPed->dir.vy) / 64) & 0x3F]);

		gte_ldv0(vert1);
		gte_rtv0();

		gte_stsv(&headpos);
	}

	spos.vx = headpos.vx + pPed->position.vx - camera_position.vx;
	spos.vy = headpos.vy + pPed->position.vy - camera_position.vy;
	spos.vz = headpos.vz + pPed->position.vz - camera_position.vz;

	gte_SetRotMatrix(&inv_camera_matrix);
	gte_ldv0(&spos);
	gte_rtv0();

	gte_stlvnl(&pos);

	gte_SetTransVector(&pos);

	int flags = PLOT_NO_SHADE;

	if (pPed->pallet & 0xf)
	{
		flags |= PLOT_CUSTOM_PALETTE; // set custom palette flag
		plotContext.clut = civ_clut[0][texturePedHead.texture_number][pPed->pallet & 15];
	}

	oldcombointensity = combointensity;

	if (gNight)
		combointensity = 0x404040;

	/* A ped forced to a flat colour (the PED_DRAW hook) must be flat ALL OVER, head
	 * included - the whole point is a body burnt to a crisp, not a black body with a
	 * normal face on top. The head is drawn by this separate call with its own palette,
	 * which is deliberate for a team TINT (a coloured outfit keeps the stock face - see
	 * pedest.c) but wrong for flat black, so the flat colour wins here. */
	if (gPedFlatNow)
	{
		flags &= ~PLOT_CUSTOM_PALETTE;

		if (pedFlatProbeOn())
			jer_log("ped head draw: FLAT colour0=%08x pallet=%d -> palette dropped\n",
				plotContext.planeColours[0], pPed->pallet & 15);
	}

	RenderModel(gPed1HeadModelPtr, pHeadRot, &pos, 1, flags, 0, 0);

	combointensity = oldcombointensity;
}


