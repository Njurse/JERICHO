/*
 * blood.h -- ragdoll blood: short red particle bursts and temporary ground splats
 * (GTA III / Vice City style). Part of the pedhacks ragdoll module; it is a header
 * of static functions, included once by ragdoll.c, so it needs no project change.
 *
 * Reuses the engine's texture-card drawing (jer_texture.h): droplets are billboard
 * cards and splats are flat decals on the ground, both drawn from JER_EVENT_DRAW_WORLD
 * through the engine's own primitive path. Art: MODS/pedhacks/textures/blood_*.tga.
 * Off by default (the engine has no blood / censorship setting to follow).
 *
 * Coordinates: the ragdoll's sim frame has y DOWN; the texture API takes the engine's
 * raw world frame (y UP), so every draw negates y.
 */
#ifndef RAGDOLL_BLOOD_H
#define RAGDOLL_BLOOD_H

#define BL_PART_MAX		48
#define BL_SPLAT_MAX		32
#define BL_SPLAT_LIFE		780	/* ticks (~26 s at 30 Hz) */
#define BL_SPLAT_FADE		150	/* the last stretch shrinks away */
#define BL_PART_LIFE		40
#define BL_CAR_MIN		7.0f	/* car closing speed that draws blood */
#define BL_GROUND_MIN		9.0f	/* ground impact speed that draws blood */
#define BL_BURST_COOLDOWN	6
#define BL_SMEAR_SPEED		5.0f
#define BL_SMEAR_TICKS		240	/* how long after a hit the body keeps leaving smears */

typedef struct BlPart { V3 p, v; int life; } BlPart;
typedef struct BlSplat { float x, z, y; float size; int yaw, tex, born; } BlSplat;

static int sSetBlood = 0;		/* pause row, default Off */
static int sSetBloodPct = 100;		/* amount, percent */
static BlPart sBlPart[BL_PART_MAX];
static BlSplat sBlSplat[BL_SPLAT_MAX];
static int sBlSplatNext;
static int sBlPartNext;
static int sBlStep = -1;
static int sBlNextBurst;
static int sBlSmearUntil;
static int sBlSmearNext;
static JER_TEXTURE sBlTexSplat[3];
static JER_TEXTURE sBlTexDrop;
static int sBlTexTried;

static float BlRand(void)	/* 0..1 */
{
	return (float)(RdRand() & 0xffffu) / 65535.0f;
}

static float BlGroundSim(float x, float z)	/* ground height, sim frame (y down) */
{
	VECTOR v;

	v.vx = (int)x;
	v.vy = 0;
	v.vz = (int)z;
	v.pad = 0;
	return (float)(-MapHeight(&v));
}

static void BlLoadTextures(void)
{
	static const char* const names[3] = { "blood_splat_a", "blood_splat_b", "blood_splat_c" };
	int i;

	if (sBlTexTried)
		return;

	sBlTexTried = 1;

	for (i = 0; i < 3; i++)
		sBlTexSplat[i] = jer_texture_load("pedhacks", names[i]);

	sBlTexDrop = jer_texture_load("pedhacks", "blood_drop");

	if (sBlTexSplat[0] == JER_TEX_NONE || sBlTexDrop == JER_TEX_NONE)
		jer_log("[pedhacks/ragdoll] blood: textures not found (MODS/pedhacks/textures/blood_*.tga)\n");
}

static void BlSplatAdd(float x, float z, float size)
{
	BlSplat* s = &sBlSplat[sBlSplatNext];

	sBlSplatNext = (sBlSplatNext + 1) % BL_SPLAT_MAX;	/* oldest is recycled */
	s->x = x;
	s->z = z;
	s->y = -BlGroundSim(x, z);	/* engine frame, y up */
	s->size = size;
	s->yaw = (int)(RdRand() & 0xfffu);
	s->tex = (int)(RdRand() % 3u);
	s->born = FrameCnt;
}

/* a burst at p, thrown along dir (a velocity, units / tick) with the given strength */
static void BloodBurst(V3 p, V3 dir, float strength)
{
	int n, i;
	float amt = (float)sSetBloodPct / 100.0f;

	if (!sSetBlood || FrameCnt < sBlNextBurst)
		return;

	sBlNextBurst = FrameCnt + BL_BURST_COOLDOWN;
	sBlSmearUntil = FrameCnt + BL_SMEAR_TICKS;

	n = (int)((4.0f + strength * 0.5f) * amt);

	if (n > 16) n = 16;
	if (n < 1) n = 1;

	for (i = 0; i < n; i++)
	{
		BlPart* q = &sBlPart[sBlPartNext];

		sBlPartNext = (sBlPartNext + 1) % BL_PART_MAX;
		q->p = p;
		q->v = v3(dir.x * 0.45f + (BlRand() - 0.5f) * 5.0f,
			  dir.y * 0.3f - 1.0f - BlRand() * (2.0f + strength * 0.15f),
			  dir.z * 0.45f + (BlRand() - 0.5f) * 5.0f);
		q->life = BL_PART_LIFE;
	}

	/* the first splats land under the body at once */
	BlSplatAdd(p.x, p.z, (14.0f + strength * 1.2f) * (0.6f + 0.4f * amt));

	if (strength > 14.0f)
		BlSplatAdd(p.x + dir.x * 2.0f, p.z + dir.z * 2.0f, 10.0f + strength * 0.7f);
}

/* while the body slides fast after a hit, leave a smear of splats behind it */
static void BloodSmear(V3 p, float speed)
{
	if (!sSetBlood || FrameCnt > sBlSmearUntil || FrameCnt < sBlSmearNext || speed < BL_SMEAR_SPEED)
		return;

	sBlSmearNext = FrameCnt + 5;
	BlSplatAdd(p.x, p.z, 7.0f + speed * 0.5f);
}

static void BlStepOnce(void)
{
	int i;

	for (i = 0; i < BL_PART_MAX; i++)
	{
		BlPart* q = &sBlPart[i];
		float g;

		if (q->life <= 0)
			continue;

		q->v.y += RD_GRAVITY;
		q->p = vadd(q->p, q->v);
		q->life--;
		g = BlGroundSim(q->p.x, q->p.z);

		if (q->p.y >= g)
		{
			if ((RdRand() & 3u) != 0u)
				BlSplatAdd(q->p.x, q->p.z, 4.0f + BlRand() * 5.0f);

			q->life = 0;
		}
	}
}

/* from JER_EVENT_DRAW_WORLD, every render frame */
static void BloodDraw(void)
{
	int i;

	if (FrameCnt < sBlStep)	/* a new level restarted the clock */
	{
		memset(sBlPart, 0, sizeof(sBlPart));
		memset(sBlSplat, 0, sizeof(sBlSplat));
	}

	if (!sSetBlood)
		return;

	BlLoadTextures();

	/* the particle sim runs per logic tick, however many frames were drawn */
	if (sBlStep < 0 || FrameCnt - sBlStep > 6)
		sBlStep = FrameCnt;

	while (sBlStep < FrameCnt)
	{
		BlStepOnce();
		sBlStep++;
	}

	for (i = 0; i < BL_SPLAT_MAX; i++)
	{
		BlSplat* s = &sBlSplat[i];
		int age = FrameCnt - s->born;
		float sz;

		if (s->size <= 0.0f || age < 0 || age >= BL_SPLAT_LIFE || sBlTexSplat[s->tex] == JER_TEX_NONE)
			continue;

		sz = s->size;

		if (age > BL_SPLAT_LIFE - BL_SPLAT_FADE)
			sz *= (float)(BL_SPLAT_LIFE - age) / (float)BL_SPLAT_FADE;

		/* a hair above the road so it does not z-fight; grows in over its first ticks */
		if (age < 6)
			sz *= 0.4f + 0.1f * (float)age;

		jer_texture_draw_flat(sBlTexSplat[s->tex], (int)s->x, (int)s->y + 3, (int)s->z,
			(int)sz, (int)sz, s->yaw, 0);
	}

	if (sBlTexDrop != JER_TEX_NONE)
	{
		for (i = 0; i < BL_PART_MAX; i++)
		{
			const BlPart* q = &sBlPart[i];

			if (q->life > 0)
				jer_texture_draw_card(sBlTexDrop, (int)q->p.x, (int)(-q->p.y), (int)q->p.z, 4, 4, 0,
					JER_TEX_DRAW_BILLBOARD);
		}
	}
}

#endif
