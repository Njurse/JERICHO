/* anim.c - pedhacks clip player. See anim.h and docs/ANIM_CLIPS.md.
 *
 * A clip is a per-frame list of the 23 bone rotations (engine units, 4096 = a turn, the
 * SAME numbers the stock motion lumps hold) plus an optional root position. While one is
 * playing, JER_EVENT_PED_POSE overwrites the player ped's bone rotations with the sampled
 * clip (blended in/out over the stock animation), and JER_EVENT_PED_SKELETON phase 0
 * applies the root height. The ragdoll always wins.
 *
 * Control: numpad keys, the "Anim clips" pause submenu, and a file mailbox the companion
 * tool (tools/anim_companion.py) uses: anims/_cmd.json in, anims/_status.json out.
 */

#include "jericho.h"
#include "jer_events.h"
#include "jer_anim.h"
#include "jer_texture.h"
#include "jer_pause_menu.h"
#include "jer_config.h"

#include "driver2.h"
#include "players.h"
#include "main.h"
#include "pedest.h"

#include "anim.h"
#include "../ragdoll/ragdoll.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef PSX
#include <SDL.h>
#include <io.h>
#include <direct.h>
#endif

#define AN_MOD		"pedhacks"
#define AN_NB		23		/* bones per frame */
#define AN_SENT		0x7fff		/* "do not override this bone / value" */
#define AN_MAX_CLIPS	96
#define AN_MAX_FRAMES	1024
#define AN_BLEND_IN	6		/* ticks */
#define AN_BLEND_OUT	8
#define AN_POLL_TICKS	10
#define AN_STATUS_TICKS	15

static const char* kBoneNames[AN_NB] =
{
	"ROOT", "LOWERBACK", "JOINT_1", "NECK", "HEAD", "LSHOULDER", "LELBOW", "LHAND", "LFINGERS",
	"RSHOULDER", "RELBOW", "RHAND", "RFINGERS", "HIPS", "LHIP", "LKNEE", "LFOOT", "LTOE",
	"RHIP", "RKNEE", "RFOOT", "RTOE", "JOINT"
};

static const char* kActionNames[16] =
{
	"WALK", "RUN", "BACK", "GETINCAR", "GETOUTCAR", "TIME", "PRESSBUTTON", "SIT",
	"CIVWALK", "CIVRUN", "JUMP", "CIVSIT", "COPSTAND", "COPCROUCH", "TALK", "STOPPING"
};

/* ------------------------------------------------------------------ */
/* Tiny JSON reader                                                    */
/* ------------------------------------------------------------------ */

enum { JT_NULL, JT_BOOL, JT_NUM, JT_STR, JT_ARR, JT_OBJ };

typedef struct JN
{
	int t;
	double n;
	char* s;
	int cnt;
	struct JN* kid;
	char** key;
} JN;

static void JFree(JN* j)
{
	int i;

	if (j == NULL)
		return;

	free(j->s);

	for (i = 0; i < j->cnt; i++)
	{
		JFree(&j->kid[i]);
		free(j->key != NULL ? j->key[i] : NULL);
	}

	free(j->kid);
	free(j->key);
}

static void JWs(const char** p)
{
	while (**p == ' ' || **p == '\t' || **p == '\r' || **p == '\n')
		(*p)++;
}

static int JParse(const char** p, JN* out, int depth);

static int JAdd(JN* parent, JN* kid, char* key)
{
	JN* nk = (JN*)realloc(parent->kid, sizeof(JN) * (size_t)(parent->cnt + 1));
	char** nkeys = (char**)realloc(parent->key, sizeof(char*) * (size_t)(parent->cnt + 1));

	if (nk == NULL || nkeys == NULL)
	{
		if (nk != NULL) parent->kid = nk;
		if (nkeys != NULL) parent->key = nkeys;
		return 0;
	}

	parent->kid = nk;
	parent->key = nkeys;
	parent->kid[parent->cnt] = *kid;
	parent->key[parent->cnt] = key;
	parent->cnt++;
	return 1;
}

static char* JString(const char** p)
{
	char* o;
	size_t n = 0, cap = 32;

	if (**p != '"')
		return NULL;

	(*p)++;
	o = (char*)malloc(cap);

	if (o == NULL)
		return NULL;

	while (**p != '"')
	{
		char c = **p;

		if (c == 0)
		{
			free(o);
			return NULL;
		}

		(*p)++;

		if (c == '\\')
		{
			c = **p;

			if (c == 0)
			{
				free(o);
				return NULL;
			}

			(*p)++;

			if (c == 'n') c = '\n';
			else if (c == 't') c = '\t';
			else if (c == 'u')
			{
				c = '?';
				if ((*p)[0] && (*p)[1] && (*p)[2] && (*p)[3])
					*p += 4;
			}
		}

		if (n + 2 > cap)
		{
			char* t = (char*)realloc(o, cap *= 2);

			if (t == NULL) { free(o); return NULL; }
			o = t;
		}

		o[n++] = c;
	}

	(*p)++;
	o[n] = 0;
	return o;
}

static int JParse(const char** p, JN* out, int depth)
{
	memset(out, 0, sizeof(*out));
	JWs(p);

	if (depth > 12)
		return 0;

	if (**p == '{' || **p == '[')
	{
		char close = (**p == '{') ? '}' : ']';
		int isObj = (**p == '{');

		out->t = isObj ? JT_OBJ : JT_ARR;
		(*p)++;
		JWs(p);

		if (**p == close)
		{
			(*p)++;
			return 1;
		}

		for (;;)
		{
			JN kid;
			char* key = NULL;

			JWs(p);

			if (isObj)
			{
				key = JString(p);

				if (key == NULL) { JFree(out); return 0; }

				JWs(p);

				if (**p != ':') { free(key); JFree(out); return 0; }

				(*p)++;
			}

			if (!JParse(p, &kid, depth + 1)) { free(key); JFree(out); return 0; }

			if (!JAdd(out, &kid, key)) { JFree(&kid); free(key); JFree(out); return 0; }

			JWs(p);

			if (**p == ',') { (*p)++; continue; }
			if (**p == close) { (*p)++; return 1; }

			JFree(out);
			return 0;
		}
	}

	if (**p == '"')
	{
		out->t = JT_STR;
		out->s = JString(p);
		return out->s != NULL;
	}

	if (strncmp(*p, "true", 4) == 0) { out->t = JT_BOOL; out->n = 1; *p += 4; return 1; }
	if (strncmp(*p, "false", 5) == 0) { out->t = JT_BOOL; out->n = 0; *p += 5; return 1; }
	if (strncmp(*p, "null", 4) == 0) { out->t = JT_NULL; *p += 4; return 1; }

	{
		char* end;
		double v = strtod(*p, &end);

		if (end == *p)
			return 0;

		out->t = JT_NUM;
		out->n = v;
		*p = end;
		return 1;
	}
}

static const JN* JGet(const JN* o, const char* key)
{
	int i;

	if (o == NULL || o->t != JT_OBJ)
		return NULL;

	for (i = 0; i < o->cnt; i++)
		if (o->key[i] != NULL && strcmp(o->key[i], key) == 0)
			return &o->kid[i];

	return NULL;
}

static double JNum(const JN* j, double def)
{
	return (j != NULL && (j->t == JT_NUM || j->t == JT_BOOL)) ? j->n : def;
}

/* ------------------------------------------------------------------ */
/* Clips                                                               */
/* ------------------------------------------------------------------ */

typedef struct Clip
{
	char name[48];
	char file[96];
	float fps;
	int nframes;
	int loop;		/* the clip's own default */
	short* rot;		/* nframes * AN_NB * 3, AN_SENT = leave the stock value */
	short* root;		/* nframes * 3 (x,y,z), AN_SENT = no root override */
} Clip;

static Clip sClips[AN_MAX_CLIPS];
static int sNClips;
static int sLoaded;
static char sDir[260];		/* .../MODS/pedhacks/anims/  (trailing slash) */

static void ClipFree(Clip* c)
{
	free(c->rot);
	free(c->root);
	memset(c, 0, sizeof(*c));
}

static void ClipsFreeAll(void)
{
	int i;

	for (i = 0; i < sNClips; i++)
		ClipFree(&sClips[i]);

	sNClips = 0;
}

/* anims folder: found through the pedhacks texture path (which already resolves the repo
 * copy in a dev build and the shipped mirror otherwise) */
static int ResolveDir(void)
{
	char tp[260];
	int i, n, found = -1;

	if (sDir[0])
		return 1;

	if (!jer_texture_mod_path(AN_MOD, "blood_drop", tp, (int)sizeof(tp)))
		return 0;

	n = (int)strlen(tp);

	for (i = 0; i + 8 <= n; i++)
	{
		if (_strnicmp(tp + i, "textures", 8) == 0 && (i == 0 || tp[i - 1] == '/' || tp[i - 1] == '\\'))
			found = i;
	}

	if (found < 0)
		return 0;

	tp[found] = 0;
	snprintf(sDir, sizeof(sDir), "%sanims/", tp);
	jer_log("[pedhacks/anim] clip folder: %s\n", sDir);
	return 1;
}

static int ShortOf(const JN* j)
{
	return (j != NULL && j->t == JT_NUM) ? (int)floor(j->n + 0.5) : AN_SENT;
}

static int ClipParse(const JN* root, Clip* c, const char* file)
{
	const JN* frames = JGet(root, "frames");
	const JN* nm = JGet(root, "name");
	const JN* units = JGet(root, "units");
	double scale = 1.0;
	int f, b, k;

	if (frames == NULL || frames->t != JT_ARR || frames->cnt < 1 || frames->cnt > AN_MAX_FRAMES)
		return 0;

	if (units != NULL && units->t == JT_STR && strcmp(units->s, "deg") == 0)
		scale = 4096.0 / 360.0;

	memset(c, 0, sizeof(*c));
	snprintf(c->file, sizeof(c->file), "%s", file);
	snprintf(c->name, sizeof(c->name), "%s", (nm != NULL && nm->t == JT_STR) ? nm->s : file);
	c->fps = (float)JNum(JGet(root, "fps"), 30.0);

	if (c->fps < 1.0f || c->fps > 120.0f)
		c->fps = 30.0f;

	c->loop = (int)JNum(JGet(root, "loop"), 0.0) != 0;
	c->nframes = frames->cnt;
	c->rot = (short*)malloc(sizeof(short) * (size_t)c->nframes * AN_NB * 3);
	c->root = (short*)malloc(sizeof(short) * (size_t)c->nframes * 3);

	if (c->rot == NULL || c->root == NULL)
	{
		ClipFree(c);
		return 0;
	}

	for (f = 0; f < c->nframes; f++)
	{
		const JN* fr = &frames->kid[f];
		const JN* rootp = JGet(fr, "root");
		const JN* rot = JGet(fr, "rot");

		for (k = 0; k < 3; k++)
			c->root[f * 3 + k] = (short)((rootp != NULL && rootp->t == JT_ARR && rootp->cnt >= 3) ? ShortOf(&rootp->kid[k]) : AN_SENT);

		for (b = 0; b < AN_NB; b++)
		{
			const JN* e = NULL;

			if (rot != NULL && rot->t == JT_ARR && b < rot->cnt)
				e = &rot->kid[b];
			else if (rot != NULL && rot->t == JT_OBJ)
				e = JGet(rot, kBoneNames[b]);

			for (k = 0; k < 3; k++)
			{
				int v = AN_SENT;

				if (e != NULL && e->t == JT_ARR && e->cnt >= 3 && e->kid[k].t == JT_NUM)
					v = (int)floor(e->kid[k].n * scale + 0.5);

				if (v != AN_SENT)
				{
					v &= 0xfff;

					if (v > 2047)
						v -= 4096;
				}

				c->rot[(f * AN_NB + b) * 3 + k] = (short)v;
			}
		}
	}

	return 1;
}

static int ClipLoadFile(const char* path, const char* shortName)
{
	FILE* fp = fopen(path, "rb");
	char* buf;
	long len;
	const char* p;
	JN root;
	int ok;

	if (fp == NULL)
		return 0;

	fseek(fp, 0, SEEK_END);
	len = ftell(fp);
	fseek(fp, 0, SEEK_SET);

	if (len <= 0 || len > 32 * 1024 * 1024 || (buf = (char*)malloc((size_t)len + 1)) == NULL)
	{
		fclose(fp);
		return 0;
	}

	len = (long)fread(buf, 1, (size_t)len, fp);
	fclose(fp);
	buf[len] = 0;
	p = buf;

	if (!JParse(&p, &root, 0))
	{
		jer_log("[pedhacks/anim] %s: JSON parse error near offset %d\n", shortName, (int)(p - buf));
		free(buf);
		return 0;
	}

	free(buf);
	ok = 0;

	if (sNClips < AN_MAX_CLIPS && ClipParse(&root, &sClips[sNClips], shortName))
	{
		jer_log("[pedhacks/anim] clip loaded: '%s' (%d frames @ %.0f fps) from %s\n",
			sClips[sNClips].name, sClips[sNClips].nframes, (double)sClips[sNClips].fps, shortName);
		sNClips++;
		ok = 1;
	}
	else
		jer_log("[pedhacks/anim] %s: not a usable clip (needs \"frames\": [...])\n", shortName);

	JFree(&root);
	return ok;
}

static void ClipsScan(const char* sub)
{
#ifndef PSX
	char pat[300];
	struct _finddata_t fd;
	intptr_t h;

	snprintf(pat, sizeof(pat), "%s%s*.json", sDir, sub);
	h = _findfirst(pat, &fd);

	if (h == -1)
		return;

	do
	{
		char path[320], shortName[100];

		if (fd.name[0] == '_' || (fd.attrib & _A_SUBDIR))
			continue;

		snprintf(path, sizeof(path), "%s%s%s", sDir, sub, fd.name);
		snprintf(shortName, sizeof(shortName), "%s%s", sub, fd.name);
		ClipLoadFile(path, shortName);
	}
	while (_findnext(h, &fd) == 0);

	_findclose(h);
#else
	(void)sub;
#endif
}

/* ------------------------------------------------------------------ */
/* Playback state                                                      */
/* ------------------------------------------------------------------ */

static int sSel;			/* selected clip (menu / keys) */
static int sPlaying = -1;		/* clip index being played, -1 = none */
static char sPlayName[48];
static float sFramePos;
static int sLoop;			/* UI setting, applied on play */
static int sSpeedPct = 100;
static int sPlayLoop;
static float sPlaySpeed = 1.0f;
static int sStartTick, sEndTick = -1, sLastTick;
static int sRootDyFrame = -1;
static int sRootDy;
static int sStatusDirty = 1;

static int FindClip(const char* name)
{
	int i, sub = -1;

	if (name == NULL || !name[0])
		return -1;

	for (i = 0; i < sNClips; i++)
		if (_stricmp(sClips[i].name, name) == 0)
			return i;

	for (i = 0; i < sNClips; i++)
		if (strstr(sClips[i].name, name) != NULL && sub < 0)
			sub = i;

	return sub;
}

int anim_clip_count(void)
{
	return sNClips;
}

int anim_is_playing(void)
{
	return sPlaying >= 0;
}

static void HardStop(const char* why)
{
	if (sPlaying >= 0)
		jer_log("[pedhacks/anim] stopped '%s' (%s)\n", sPlayName, why);

	sPlaying = -1;
	sEndTick = -1;
	sRootDyFrame = -1;
	sStatusDirty = 1;
}

void anim_stop(void)
{
	/* ease back to the stock animation instead of cutting */
	if (sPlaying >= 0 && sEndTick < 0)
	{
		sEndTick = FrameCnt;
		sStatusDirty = 1;
		jer_log("[pedhacks/anim] stop requested for '%s' (blending out)\n", sPlayName);
	}
}

int anim_play(const char* name, int loop, int speedPct)
{
	int i = (name != NULL && name[0]) ? FindClip(name) : sSel;

	if (i < 0 || i >= sNClips)
	{
		jer_log("[pedhacks/anim] play: no such clip '%s'\n", name != NULL ? name : "(selected)");
		return 0;
	}

	if (ragdoll_get_state() != RAGDOLL_NONE)
	{
		jer_log("[pedhacks/anim] play '%s' refused: ragdoll is active\n", sClips[i].name);
		return 0;
	}

	sPlaying = i;
	sSel = i;
	snprintf(sPlayName, sizeof(sPlayName), "%s", sClips[i].name);
	sPlayLoop = loop;
	sPlaySpeed = (float)((speedPct < 10) ? 10 : (speedPct > 400 ? 400 : speedPct)) / 100.0f;
	sFramePos = 0.0f;
	sStartTick = FrameCnt;
	sLastTick = FrameCnt;
	sEndTick = -1;
	sStatusDirty = 1;
	jer_log("[pedhacks/anim] playing '%s' (%d frames, loop %d, speed %.2f)\n",
		sPlayName, sClips[i].nframes, loop, (double)sPlaySpeed);
	return 1;
}

static void ReloadClips(void)
{
	char keep[48];

	snprintf(keep, sizeof(keep), "%s", (sSel >= 0 && sSel < sNClips) ? sClips[sSel].name : "");
	HardStop("reload");
	ClipsFreeAll();

	if (ResolveDir())
	{
		ClipsScan("");
		ClipsScan("_stock/");
	}

	sSel = FindClip(keep);

	if (sSel < 0)
		sSel = 0;

	sLoaded = 1;
	sStatusDirty = 1;
	jer_log("[pedhacks/anim] %d clip(s) loaded\n", sNClips);
}

/* ------------------------------------------------------------------ */
/* Stock clip dump                                                     */
/* ------------------------------------------------------------------ */

static short RdS(const unsigned char* p)
{
	return (short)(p[0] | (p[1] << 8));
}

static void DumpStock(void)
{
#ifndef PSX
	char dir[300], path[340];
	int n = jer_anim_motion_count();
	int i, f, b, wrote = 0;

	if (!ResolveDir())
		return;

	snprintf(dir, sizeof(dir), "%s", sDir);
	dir[strlen(dir) - 1] = 0;
	_mkdir(dir);
	snprintf(dir, sizeof(dir), "%s_stock", sDir);
	_mkdir(dir);

	for (i = 0; i < n; i++)
	{
		int size = 0;
		const unsigned char* d = jer_anim_motion_lump(i, &size);
		FILE* fp;
		int nf;

		if (d == NULL)
			continue;

		snprintf(path, sizeof(path), "%s/clip_%02d.json", dir, i);
		fp = fopen(path, "wb");

		if (fp == NULL)
			continue;

		nf = (size >= 146 + 144 && ((size - 146) % 144) == 0) ? (size - 146) / 144 : 0;
		fprintf(fp, "{\n \"name\": \"stock_%02d_%s\",\n \"fps\": 30,\n \"units\": \"engine\",\n", i, i < 16 ? kActionNames[i] : "X");
		fprintf(fp, " \"source\": \"MotionCaptureData[%d], %d bytes\",\n", i, size);

		if (nf == 0)
		{
			fprintf(fp, " \"note\": \"not a 23-bone Tanner clip (size %d is not 146+144*n); frames not dumped\",\n \"frames\": []\n}\n", size);
			fclose(fp);
			jer_log("[pedhacks/anim] dump: lump %d (%d bytes) skipped: not the Tanner layout\n", i, size);
			continue;
		}

		fprintf(fp, " \"bones\": [");

		for (b = 0; b < AN_NB; b++)
			fprintf(fp, "%s\"%s\"", b ? ", " : "", kBoneNames[b]);

		fprintf(fp, "],\n \"bind\": [");

		for (b = 0; b < 22; b++)
			fprintf(fp, "%s[%d,%d,%d]", b ? "," : "", RdS(d + 14 + b * 6), RdS(d + 16 + b * 6), RdS(d + 18 + b * 6));

		fprintf(fp, "],\n \"frames\": [\n");

		for (f = 0; f < nf; f++)
		{
			const unsigned char* fr = d + 146 + f * 144;

			fprintf(fp, "  {\"root\": [%d,%d,%d], \"rot\": [", RdS(fr), RdS(fr + 2), RdS(fr + 4));

			for (b = 0; b < AN_NB; b++)
				fprintf(fp, "%s[%d,%d,%d]", b ? "," : "", RdS(fr + 6 + b * 6), RdS(fr + 8 + b * 6), RdS(fr + 10 + b * 6));

			fprintf(fp, "]}%s\n", f + 1 < nf ? "," : "");
		}

		fprintf(fp, " ]\n}\n");
		fclose(fp);
		wrote++;
	}

	jer_log("[pedhacks/anim] dumped %d/%d stock lumps to %s/clip_NN.json\n", wrote, n, dir);
	ReloadClips();
#endif
}

/* ------------------------------------------------------------------ */
/* Sampling and the pose hooks                                         */
/* ------------------------------------------------------------------ */

static int AngLerp(int a, int b, float w)
{
	int d = (b - a) & 0xfff;

	if (d > 2047)
		d -= 4096;

	return a + (int)((float)d * w);
}

static int IsPlayerPed(LPPEDESTRIAN p)
{
	if (p == NULL || p->padId != 0 || p->pedType > OTHER_MODEL)
		return 0;

	if ((void*)p == (void*)player[0].pPed)
		return 1;

	return p->position.vx == player[0].pos[0] && p->position.vz == player[0].pos[2];
}

static float BlendWeight(void)
{
	float wi = (float)(FrameCnt - sStartTick + 1) / (float)AN_BLEND_IN;
	float wo = 1.0f;

	if (sEndTick >= 0)
		wo = 1.0f - (float)(FrameCnt - sEndTick) / (float)AN_BLEND_OUT;

	if (wi > wo) wi = wo;
	return wi < 0.0f ? 0.0f : (wi > 1.0f ? 1.0f : wi);
}

int anim_clip_exists(const char* name)
{
	int i;

	if (name == NULL || !name[0])
		return 0;

	for (i = 0; i < sNClips; i++)
		if (_stricmp(sClips[i].name, name) == 0)
			return 1;

	return 0;
}

/* a pose clip applied as a layer: first frame, keyed bones only (see anim.h) */
static int HoldPose(void* skel, const char* name, int mirror, float weight, int maxBone)
{
	static const int kMirror[AN_NB] = { 0, 1, 2, 3, 4, 9, 10, 11, 12, 5, 6, 7, 8, 13, 18, 19, 20, 21, 14, 15, 16, 17, 22 };
	const Clip* c = NULL;
	int i, b, k;

	if (skel == NULL || name == NULL)
		return 0;

	for (i = 0; i < sNClips; i++)
		if (_stricmp(sClips[i].name, name) == 0)
		{
			c = &sClips[i];
			break;
		}

	if (c == NULL || c->nframes < 1)
		return 0;

	if (weight < 0.0f) weight = 0.0f;
	if (weight > 1.0f) weight = 1.0f;

	for (b = 0; b < AN_NB; b++)
	{
		int dst = mirror ? kMirror[b] : b;
		short* ra = &c->rot[b * 3];
		JER_BONE_ROT* r = jer_anim_bone_rotation(skel, dst);
		int v[3];

		/* upper body only (never the legs or the root); a mirror pass carries the arms only; an all-zero
		 * row is an export of an unposed bone, not a key */
		if (r == NULL || b < 1 || b > maxBone || (mirror && b < 5))
			continue;

		if (ra[0] == 0 && ra[1] == 0 && ra[2] == 0)
			continue;

		v[0] = r->vx; v[1] = r->vy; v[2] = r->vz;

		for (k = 0; k < 3; k++)
		{
			int cv;

			if (ra[k] == AN_SENT)
				continue;

			cv = (mirror && k > 0) ? -ra[k] : ra[k];	/* mirror across the body: the roll about the arm axis (x) keeps its sign, y and z flip */
			v[k] = AngLerp(v[k], cv, weight);
		}

		r->vx = (short)v[0]; r->vy = (short)v[1]; r->vz = (short)v[2];
	}

	return 1;
}

int anim_hold_pose(void* skel, const char* name, int mirror, float weight)
{
	if (ragdoll_stumble_active())
		return 0;	/* the stumble owns the upper body while it runs */

	return HoldPose(skel, name, mirror, weight, 12);
}

/* whole body (bones 1-22), for poses the ragdoll captures: bail_launch, fall_*, land_sprawl */
int anim_hold_pose_full(void* skel, const char* name)
{
	return HoldPose(skel, name, 0, 1.0f, AN_NB - 1);
}

static int AnimOnPedPose(void* userdata, void* args)
{
	JER_ARGS_PED_POSE* a = (JER_ARGS_PED_POSE*)args;
	LPPEDESTRIAN ped = (LPPEDESTRIAN)a->ped;
	const Clip* c;
	int i0, i1, b, k, ticks;
	float t, w;

	(void)userdata;

	/* every skeleton drawn through SetupTannerSkeleton (Tanner, Jericho, JMPPED characters) has the same
	 * 23 bones and rotation layout, so clips play on all of them; a bone without rotation data is skipped below */
	if (sPlaying < 0 || ped == NULL || !IsPlayerPed(ped))
		return JER_RESULT_CONTINUE;

	if (ragdoll_get_state() != RAGDOLL_NONE || ragdoll_stumble_active())
	{
		HardStop("ragdoll took over");
		return JER_RESULT_CONTINUE;
	}

	if (sPlaying >= sNClips || _stricmp(sClips[sPlaying].name, sPlayName) != 0)
	{
		HardStop("clip list changed");
		return JER_RESULT_CONTINUE;
	}

	c = &sClips[sPlaying];

	/* advance once per logic tick (the draw may run more often) */
	ticks = FrameCnt - sLastTick;

	if (ticks < 0 || ticks > 6)
		ticks = (ticks < 0) ? 0 : 6;

	if (ticks > 0)
	{
		sLastTick = FrameCnt;

		if (sEndTick < 0)
		{
			sFramePos += (float)ticks * sPlaySpeed * c->fps / 30.0f;

			if (sPlayLoop)
			{
				while (sFramePos >= (float)c->nframes)
					sFramePos -= (float)c->nframes;
			}
			else if (sFramePos >= (float)(c->nframes - 1))
			{
				sFramePos = (float)(c->nframes - 1);
				sEndTick = FrameCnt;
			}
		}

		sStatusDirty = 1;
	}

	w = BlendWeight();

	if (sEndTick >= 0 && FrameCnt - sEndTick >= AN_BLEND_OUT)
	{
		HardStop("finished");
		return JER_RESULT_CONTINUE;
	}

	i0 = (int)sFramePos;
	t = sFramePos - (float)i0;

	if (i0 >= c->nframes)
		i0 = c->nframes - 1;

	i1 = i0 + 1;

	if (i1 >= c->nframes)
		i1 = sPlayLoop ? 0 : c->nframes - 1;

	for (b = 0; b < AN_NB; b++)
	{
		JER_BONE_ROT* r = jer_anim_bone_rotation(a->skel, b);
		short* ra = &c->rot[(i0 * AN_NB + b) * 3];
		short* rb = &c->rot[(i1 * AN_NB + b) * 3];
		int v[3];

		if (r == NULL)
			continue;

		v[0] = r->vx; v[1] = r->vy; v[2] = r->vz;

		for (k = 0; k < 3; k++)
		{
			int cv;

			if (ra[k] == AN_SENT)
				continue;

			cv = (rb[k] == AN_SENT) ? ra[k] : AngLerp(ra[k], rb[k], t);
			v[k] = AngLerp(v[k], cv, w);
		}

		r->vx = (short)v[0]; r->vy = (short)v[1]; r->vz = (short)v[2];
	}

	/* root height: clip minus the stock frame, applied in PED_SKELETON phase 0 */
	sRootDyFrame = -1;

	if (c->root[i0 * 3 + 1] != AN_SENT && ped->motion != NULL)
	{
		const unsigned char* sm = (const unsigned char*)ped->motion + ped->frame1 * 144 + 146;
		int stockY = RdS(sm + 2);
		int cy = c->root[i0 * 3 + 1];

		if (c->root[i1 * 3 + 1] != AN_SENT)
			cy = cy + (int)((float)(c->root[i1 * 3 + 1] - cy) * t);

		sRootDy = (int)((float)(cy - stockY) * w);
		sRootDyFrame = FrameCnt;
	}

	return JER_RESULT_CONTINUE;
}

static int AnimOnPedSkeleton(void* userdata, void* args)
{
	JER_ARGS_PED_SKELETON* a = (JER_ARGS_PED_SKELETON*)args;
	SVECTOR* jp = (SVECTOR*)a->jointPos;

	(void)userdata;

	if (sPlaying >= 0 && a->phase == 0 && jp != NULL && sRootDyFrame == FrameCnt && IsPlayerPed((LPPEDESTRIAN)a->ped))
		jp[0].vy = (short)(jp[0].vy - sRootDy);	/* engine root y is stored negated */

	return JER_RESULT_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* Companion mailbox + status                                          */
/* ------------------------------------------------------------------ */

static int sLastAck;

static void WriteStatus(void)
{
	char path[340];
	FILE* fp;
	int i;

	if (!sDir[0])
		return;

	snprintf(path, sizeof(path), "%s_status.json", sDir);
	fp = fopen(path, "wb");

	if (fp == NULL)
		return;

	fprintf(fp, "{\"tick\": %d, \"ack\": %d, \"ragdoll\": %d, \"playing\": ", FrameCnt, sLastAck, ragdoll_get_state() != RAGDOLL_NONE);

	if (sPlaying >= 0)
		fprintf(fp, "\"%s\", \"frame\": %d, \"frames\": %d, \"loop\": %d, \"speed\": %.2f, \"ending\": %d",
			sPlayName, (int)sFramePos, sClips[sPlaying].nframes, sPlayLoop, (double)sPlaySpeed, sEndTick >= 0);
	else
		fprintf(fp, "null, \"frame\": 0, \"frames\": 0, \"loop\": %d, \"speed\": %.2f, \"ending\": 0", sLoop, (double)sSpeedPct / 100.0);

	fprintf(fp, ", \"selected\": %d, \"clips\": [", sSel);

	for (i = 0; i < sNClips; i++)
		fprintf(fp, "%s{\"name\": \"%s\", \"frames\": %d, \"fps\": %.0f}", i ? ", " : "", sClips[i].name, sClips[i].nframes, (double)sClips[i].fps);

	fprintf(fp, "]}\n");
	fclose(fp);
}

static void RunCommand(const JN* cmd)
{
	const JN* c = JGet(cmd, "cmd");
	const JN* nm = JGet(cmd, "name");
	const JN* arg = JGet(cmd, "arg");
	const char* s = (c != NULL && c->t == JT_STR) ? c->s : "";
	char tmp[48];

	sLastAck = (int)JNum(JGet(cmd, "id"), (double)sLastAck);
	sStatusDirty = 1;
	jer_log("[pedhacks/anim] companion command: %s\n", s);

	if (strcmp(s, "play") == 0)
	{
		int loop = (int)JNum(JGet(cmd, "loop"), (double)sLoop) != 0;
		int spd = (int)floor(JNum(JGet(cmd, "speed"), (double)sSpeedPct / 100.0) * 100.0 + 0.5);

		anim_play((nm != NULL && nm->t == JT_STR) ? nm->s : NULL, loop, spd);
	}
	else if (strcmp(s, "stop") == 0)
		anim_stop();
	else if (strcmp(s, "reload") == 0)
		ReloadClips();
	else if (strcmp(s, "dump") == 0)
		DumpStock();
	else if (strcmp(s, "ragdoll") == 0)
		ragdoll_command((arg != NULL && arg->t == JT_STR) ? arg->s : "toggle");
	else if (strcmp(s, "bail") == 0)
		ragdoll_command("bail");
	else if (strcmp(s, "push") == 0)
	{
		snprintf(tmp, sizeof(tmp), "push %s", (arg != NULL && arg->t == JT_STR) ? arg->s : "fwd");
		ragdoll_command(tmp);
	}
	/* "list": nothing to do, the status file is rewritten below */
}

static void PollMailbox(void)
{
	char path[340];
	FILE* fp;
	char* buf;
	long len;
	const char* p;
	JN cmd;

	if (!sDir[0])
		return;

	snprintf(path, sizeof(path), "%s_cmd.json", sDir);
	fp = fopen(path, "rb");

	if (fp == NULL)
		return;

	fseek(fp, 0, SEEK_END);
	len = ftell(fp);
	fseek(fp, 0, SEEK_SET);

	if (len <= 0 || len > 65536 || (buf = (char*)malloc((size_t)len + 1)) == NULL)
	{
		fclose(fp);
		remove(path);
		return;
	}

	len = (long)fread(buf, 1, (size_t)len, fp);
	fclose(fp);
	buf[len] = 0;
	remove(path);	/* one-shot mailbox: consumed whether or not it parses */
	p = buf;

	if (JParse(&p, &cmd, 0))
	{
		RunCommand(&cmd);
		JFree(&cmd);
	}
	else
		jer_log("[pedhacks/anim] _cmd.json: parse error\n");

	free(buf);
}

/* ------------------------------------------------------------------ */
/* Keys + per-frame tick (DRAW_WORLD)                                  */
/* ------------------------------------------------------------------ */

static int KeyEdge(int sc, int* prev)
{
#ifndef PSX
	const Uint8* keys = SDL_GetKeyboardState(NULL);
	int now = (keys != NULL && keys[sc] != 0);
	int edge = now && !*prev;

	*prev = now;
	return edge;
#else
	(void)sc; (void)prev;
	return 0;
#endif
}

static void SaveCfg(void)
{
	jer_config_set_bool(AN_MOD, "anim_loop", sLoop);
	jer_config_set_int(AN_MOD, "anim_speed_pct", sSpeedPct);
}

static int AnimOnDrawWorld(void* userdata, void* args)
{
	static int kNext, kPrev, kPlay, kReload, kDump, lastPoll, lastStatus;

	(void)userdata;
	(void)args;

	if (!sLoaded)
		ReloadClips();

	if (KeyEdge(SDL_SCANCODE_KP_PLUS, &kNext) && sNClips > 0)
	{
		sSel = (sSel + 1) % sNClips;
		jer_log("[pedhacks/anim] selected '%s'\n", sClips[sSel].name);
		sStatusDirty = 1;
	}

	if (KeyEdge(SDL_SCANCODE_KP_MINUS, &kPrev) && sNClips > 0)
	{
		sSel = (sSel + sNClips - 1) % sNClips;
		jer_log("[pedhacks/anim] selected '%s'\n", sClips[sSel].name);
		sStatusDirty = 1;
	}

	if (KeyEdge(SDL_SCANCODE_KP_ENTER, &kPlay))
	{
		if (sPlaying >= 0)
			anim_stop();
		else
			anim_play(NULL, sLoop, sSpeedPct);
	}

	if (KeyEdge(SDL_SCANCODE_KP_MULTIPLY, &kReload))
		ReloadClips();

	if (KeyEdge(SDL_SCANCODE_KP_DIVIDE, &kDump))
		DumpStock();

	if (FrameCnt - lastPoll >= AN_POLL_TICKS || FrameCnt < lastPoll)
	{
		lastPoll = FrameCnt;
		PollMailbox();
	}

	if (sStatusDirty && (FrameCnt - lastStatus >= 5 || FrameCnt < lastStatus))
	{
		lastStatus = FrameCnt;
		sStatusDirty = 0;
		WriteStatus();
	}
	else if (FrameCnt - lastStatus >= AN_STATUS_TICKS * 4 || FrameCnt < lastStatus)
	{
		lastStatus = FrameCnt;
		WriteStatus();
	}

	return JER_RESULT_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* Pause submenu                                                       */
/* ------------------------------------------------------------------ */

enum { AM_CLIP, AM_PLAY, AM_LOOP, AM_SPEED, AM_RELOAD, AM_DUMP, AM_RAGDOLL, AM_COUNT };
static int kAmIds[AM_COUNT] = { AM_CLIP, AM_PLAY, AM_LOOP, AM_SPEED, AM_RELOAD, AM_DUMP, AM_RAGDOLL };

static void AmLabel(void* ud, char* out, int max)
{
	switch (*(int*)ud)
	{
	case AM_CLIP:
		if (sNClips > 0)
			snprintf(out, (size_t)max, "Clip: %s (%d/%d)", sClips[sSel].name, sSel + 1, sNClips);
		else
			snprintf(out, (size_t)max, "Clip: none (put .json in anims/)");
		break;
	case AM_PLAY:	snprintf(out, (size_t)max, "%s", sPlaying >= 0 ? "Stop clip" : "Play clip"); break;
	case AM_LOOP:	snprintf(out, (size_t)max, "Loop: %s", sLoop ? "On" : "Off"); break;
	case AM_SPEED:	snprintf(out, (size_t)max, "Speed: %d%%", sSpeedPct); break;
	case AM_RELOAD:	snprintf(out, (size_t)max, "Reload clips (%d loaded)", sNClips); break;
	case AM_DUMP:	snprintf(out, (size_t)max, "Dump stock clips to anims/_stock"); break;
	case AM_RAGDOLL:	snprintf(out, (size_t)max, "Keys: numpad + - select, Enter play, * reload, / dump"); break;
	default:	out[0] = 0; break;
	}
}

static int AmActivate(void* ud, int dir)
{
	switch (*(int*)ud)
	{
	case AM_CLIP:
		if (sNClips > 0)
			sSel = (sSel + (dir < 0 ? sNClips - 1 : 1)) % sNClips;
		break;
	case AM_PLAY:
		if (sPlaying >= 0)
			anim_stop();
		else
			anim_play(NULL, sLoop, sSpeedPct);
		break;
	case AM_LOOP:	sLoop = !sLoop; break;
	case AM_SPEED:
		sSpeedPct += (dir < 0 ? -25 : 25);
		sSpeedPct = sSpeedPct < 25 ? 25 : (sSpeedPct > 300 ? 300 : sSpeedPct);
		break;
	case AM_RELOAD:	ReloadClips(); break;
	case AM_DUMP:	DumpStock(); break;
	default:	return JER_PAUSE_QUIT_NONE;
	}

	SaveCfg();
	sStatusDirty = 1;
	return JER_PAUSE_QUIT_NONE;
}

static const JER_PAUSE_MENU_ITEM kAmItems[] =
{
	{ NULL, AmLabel, AmActivate, &kAmIds[AM_CLIP], NULL, 1 },
	{ NULL, AmLabel, AmActivate, &kAmIds[AM_PLAY], NULL, 0 },
	{ NULL, AmLabel, AmActivate, &kAmIds[AM_LOOP], NULL, 0 },
	{ NULL, AmLabel, AmActivate, &kAmIds[AM_SPEED], NULL, 1 },
	{ NULL, AmLabel, AmActivate, &kAmIds[AM_RELOAD], NULL, 0 },
	{ NULL, AmLabel, AmActivate, &kAmIds[AM_DUMP], NULL, 0 },
	{ NULL, AmLabel, AmActivate, &kAmIds[AM_RAGDOLL], NULL, 0 },
};

const JER_PAUSE_MENU kAnimClipsMenu = { "Anim clips", kAmItems, (int)(sizeof(kAmItems) / sizeof(kAmItems[0])), "pedhacks.anim" };

static int AnimOnGameStart(void* userdata, void* args)
{
	(void)userdata; (void)args;
	anim_stop();	/* the clip was playing on a ped that no longer exists */
	sRootDyFrame = -1;
	return JER_RESULT_CONTINUE;
}

void anim_register(JERICHO_CONTEXT* ctx)
{
	sLoop = jer_config_get_bool(AN_MOD, "anim_loop", 0);
	sSpeedPct = jer_config_get_int(AN_MOD, "anim_speed_pct", 100);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_POSE, AnimOnPedPose, NULL, 10);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_SKELETON, AnimOnPedSkeleton, NULL, 10);
	ctx->jer_register_hook(ctx, JER_EVENT_DRAW_WORLD, AnimOnDrawWorld, NULL, 0);
	ctx->jer_register_hook(ctx, JER_EVENT_GAME_START, AnimOnGameStart, NULL, 0);
	ctx->jer_log(ctx, "[pedhacks/anim] registered (numpad + - select, Enter play/stop, * reload, / dump stock clips)\n");
}
