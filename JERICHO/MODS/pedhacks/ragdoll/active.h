/* active.h - "active ragdoll" layer: muscles toward a target pose, blend in, blend out.
 *
 * Included ONCE by ragdoll.c (same pattern as blood.h), right after BodyAxes(), so it
 * can see the sim's statics (sP, sQ, sInvMass, sLen, kPrev, sDcap, ...). Read
 * ACTIVE_RAGDOLL_PLAN.md first for the idea; this file is the code for stages 1 and 2.
 *
 * WHAT IT ADDS
 * ------------
 * 1. MUSCLES (ActiveMuscles). For each "driven" joint (head, elbows, hands, knees,
 *    feet, toes and their fingers) there can be a TARGET DIRECTION for the bone that
 *    ends at that joint, e.g. "the forearm points forward". Each solver iteration the
 *    joint is pulled a fraction of the way toward where that direction would put it.
 *    The fraction is the muscle STRENGTH (0 = limp = the ragdoll as it was before this
 *    file existed, 1 = holds the pose firmly).
 *
 * 2. ENTRY BLEND. When the ragdoll switches on, the target is the pose the character
 *    had at that moment (the captured animation) and the strength fades from full to
 *    zero over "Entry blend" ticks. So a runner goes down still in a running pose and
 *    then goes limp, instead of going slack in the same tick.
 *
 * 3. POSE TEST. A menu row picks one of the hand-written poses below and holds it at
 *    the chosen strength for as long as the ragdoll runs. Use it to see the muscles
 *    working before any "brain" exists, and to tune the numbers in kActPose*.
 *
 * 4. EXIT BLEND. When the ragdoll ends (get up, or F8/R1 toggle off) the last pose is
 *    NOT snapped to the standing animation: for "Exit blend" ticks every bone matrix
 *    (and the pelvis height) is mixed from the last ragdoll pose to the live animation.
 *
 * HOW A POSE IS WRITTEN
 * ---------------------
 * A pose row is { LEFT joint, {fwd, up, left} }: the direction of the bone that ends at
 * that joint, as a mix of three body axes (they need not be unit length, they are
 * normalised). The body axes are the same ones the joint limits use (BodyAxes):
 *     fwd  = the way the chest faces      up = along the spine, toward the head
 *     left = from the right shoulder to the left shoulder
 * The right side is the mirror image (left is negated), so only left joints are listed.
 * Example {J_LELBOW, {0.8, 0.1, 0.45}} = the upper arm points mostly forward, a little
 * up, a little outward. The joint limits in SolveJoints still apply on top, so a pose
 * that asks for an impossible angle is only partly reached.
 *
 * Everything is OFF by default (menu: Ragdoll -> Active). */

#ifndef RD_CFG_MOD
#define RD_CFG_MOD "pedhacks"
#endif

#define ACT_GAIN	0.22f	/* share of the error closed per solver iteration at strength 1 */
#define ACT_DEF_ENTRY	20	/* entry blend, ticks (30 per second) */
#define ACT_DEF_EXIT	12	/* exit blend, ticks */
#define ACT_DEF_BAIL	45	/* thrown from a car: hold the tuck, then let go over this many ticks */

typedef struct ActDir { float f, u, l; } ActDir;	/* along fwd, up, left */
typedef struct ActRow { int joint; ActDir d; } ActRow;
typedef struct ActPose { const char* name; const ActRow* rows; int n; } ActPose;

/* ---- hand-written poses (edit the numbers, rebuild, look at F10 to compare) ---- */

static const ActRow kActArmsOut[] =
{
	{ J_LELBOW, { 0.0f, 0.0f, 1.0f } }, { J_LHAND, { 0.0f, 0.0f, 1.0f } }, { J_LFINGERS, { 0.0f, 0.0f, 1.0f } },
};

static const ActRow kActArmsUp[] =
{
	{ J_LELBOW, { 0.0f, 0.75f, 0.66f } }, { J_LHAND, { 0.0f, 1.0f, 0.2f } }, { J_LFINGERS, { 0.0f, 1.0f, 0.1f } },
};

static const ActRow kActBrace[] =
{
	/* arms reaching forward, as if to break a fall */
	{ J_LELBOW, { 0.8f, 0.1f, 0.45f } }, { J_LHAND, { 1.0f, 0.2f, 0.15f } }, { J_LFINGERS, { 1.0f, 0.0f, 0.1f } },
};

static const ActRow kActCover[] =
{
	/* upper arms out and forward, forearms folded up toward the head */
	{ J_LELBOW, { 0.2f, 0.2f, 0.95f } }, { J_LHAND, { 0.5f, 0.8f, -0.3f } }, { J_LFINGERS, { 0.4f, 0.9f, -0.2f } },
	{ J_HEAD, { 0.35f, 0.9f, 0.0f } },
};

static const ActRow kActStand[] =
{
	/* legs straight down and a little apart, feet flat and pointing forward */
	{ J_LKNEE, { 0.0f, -1.0f, 0.12f } }, { J_LFOOT, { 0.0f, -1.0f, 0.0f } }, { J_LTOE, { 1.0f, -0.25f, 0.0f } },
	{ J_HEAD, { 0.0f, 1.0f, 0.0f } },
};

/* thrown out of a car: thighs forward, shins down, upper arms down-and-forward, forearms
 * up to the head. Same shape as the seat pose SeedBail() builds, so the muscles hold the
 * pose the body started in instead of letting it collapse at once. PLACEHOLDER: replace
 * with an authored pose (bail_launch in ANIM_WISHLIST.md) when one exists. */
static const ActRow kActBailTuck[] =
{
	{ J_LKNEE, { 0.9f, -0.28f, 0.12f } }, { J_LFOOT, { 0.18f, -1.0f, 0.05f } }, { J_LTOE, { 1.0f, -0.35f, 0.0f } },
	{ J_LELBOW, { 0.55f, -0.75f, 0.15f } }, { J_LHAND, { 0.45f, 0.85f, -0.2f } }, { J_LFINGERS, { 0.45f, 0.85f, -0.2f } },
};

static const ActRow kActLegsApart[] =
{
	{ J_LKNEE, { 0.1f, -0.85f, 0.55f } }, { J_LFOOT, { 0.0f, -1.0f, 0.2f } }, { J_LTOE, { 1.0f, -0.25f, 0.0f } },
	{ J_LELBOW, { 0.0f, -0.2f, 1.0f } }, { J_LHAND, { 0.0f, -0.5f, 1.0f } },
};

#define ACT_POSE(name, rows) { name, rows, (int)(sizeof(rows) / sizeof(rows[0])) }

static const ActPose kActPoses[] =
{
	{ "Off", NULL, 0 },
	ACT_POSE("Arms out", kActArmsOut),
	ACT_POSE("Arms up", kActArmsUp),
	ACT_POSE("Brace forward", kActBrace),
	ACT_POSE("Cover head", kActCover),
	ACT_POSE("Stand legs", kActStand),
	ACT_POSE("Legs apart", kActLegsApart),
	ACT_POSE("Bail tuck", kActBailTuck),
};
#define ACT_POSE_BAIL 7	/* index of "Bail tuck" above */
#define ACT_NPOSES ((int)(sizeof(kActPoses) / sizeof(kActPoses[0])))

/* the joints a pose can drive (the torso, shoulders and hips are the rigid cluster) */
static const int kActDriven[] =
{
	J_HEAD,
	J_LELBOW, J_LHAND, J_LFINGERS, J_RELBOW, J_RHAND, J_RFINGERS,
	J_LKNEE, J_LFOOT, J_LTOE, J_RKNEE, J_RFOOT, J_RTOE
};
#define ACT_NDRIVEN ((int)(sizeof(kActDriven) / sizeof(kActDriven[0])))

/* ---- settings (menu, saved under "pedhacks" in the JERICHO config) ---- */

static int sActOn = 0;			/* master switch: off = the ragdoll behaves exactly as before */
static int sActPct = 100;		/* muscle strength, percent */
static int sActPose = 0;		/* test pose index into kActPoses (0 = none) */
static int sActEntry = ACT_DEF_ENTRY;	/* entry blend ticks, 0 = off */
static int sActExit = ACT_DEF_EXIT;	/* exit blend ticks, 0 = off */
static int sActBailTicks = ACT_DEF_BAIL;	/* bail tuck hold + fade ticks, 0 = off */
static int sActBail;			/* this ragdoll started as a bail-out */
static int sActClip;			/* ... and its entry pose came from the bail_launch clip (held via the captured pose) */

/* ---- per-ragdoll state ---- */

static ActDir sActCap[RD_NB];		/* the pose captured at entry, in body-axis coordinates */
static ActDir sActTgt[RD_NB];		/* this tick's targets */
static int sActHas[RD_NB];		/* joint has a target this tick */
static float sActStr;			/* this tick's strength 0..1 */
static int sActAge;			/* ticks since the ragdoll started */

/* exit blend */
static short sActLast[RD_NB][9];	/* last published bone matrices */
static int sActLastFrame = -1000;
static int sBoOn;			/* exit blend running */
static int sBoStart;
static void* sBoPed;
static V3 sBoPelvis;			/* sim pelvis at the end, world */
static V3 sBoPelvisRel;			/* ... relative to the ped's root, set on the first skeleton call */
static int sBoRelSet;

/* a pose's left row applies to the right joint 4 indices up (5..8 -> 9..12, 14..17 -> 18..21) */
static void ActLoadPose(const ActPose* p)
{
	int i;

	memset(sActTgt, 0, sizeof(sActTgt));
	memset(sActHas, 0, sizeof(sActHas));

	for (i = 0; i < p->n; i++)
	{
		const ActRow* r = &p->rows[i];

		sActTgt[r->joint] = r->d;
		sActHas[r->joint] = 1;

		if (r->joint != J_HEAD)
		{
			int m = r->joint + 4;

			sActTgt[m].f = r->d.f;
			sActTgt[m].u = r->d.u;
			sActTgt[m].l = -r->d.l;
			sActHas[m] = 1;
		}
	}
}

/* called once when the ragdoll becomes ACTIVE (the captured pose is in sP / sDcap) */
static void ActiveBegin(void)
{
	V3 fwd, down, latL;
	int i;

	sBoOn = 0;		/* a new ragdoll cancels a running exit blend */
	sActAge = 0;
	sActBail = (FrameCnt - sBailFrame) < 12;	/* SeedBail ran in this capture */
	sActLastFrame = -1000;
	BodyAxes(&fwd, &down, &latL);

	for (i = 0; i < ACT_NDRIVEN; i++)
	{
		int j = kActDriven[i];
		V3 d = vnorm(sDcap[j], v3(0, 1, 0));

		sActCap[j].f = vdot(d, fwd);
		sActCap[j].u = -vdot(d, down);
		sActCap[j].l = vdot(d, latL);
	}

	if (sActOn)
		jer_log("ragdoll/active: begin, strength=%d%% entry blend=%d ticks test pose=%s\n", sActPct, sActEntry, kActPoses[sActPose].name);
}

static int StumbleActiveTargets(ActDir tgt[RD_NB], int has[RD_NB], float* strength);
static int StumbleWasActive(void);

/* once per sim tick (start of Step): decide which pose to hold and how hard */
static void ActiveTick(void)
{
	float scale = (float)sActPct / 100.0f;
	float stmStr;
	int i;

	sActStr = 0.0f;

	if (StumbleActiveTargets(sActTgt, sActHas, &stmStr))
	{
		sActStr = stmStr;
		sActAge++;
		return;
	}

	if (!sActOn || scale <= 0.0f)
	{
		sActAge++;
		return;
	}

	if (sActPose > 0)
	{
		ActLoadPose(&kActPoses[sActPose]);
		sActStr = scale;
	}
	else if (sActBail && sActBailTicks > 0 && sActAge < sActBailTicks)
	{
		/* firm for the first third, then smoothly let go */
		int hold = sActBailTicks / 3;
		float t = (sActAge <= hold) ? 1.0f : 1.0f - (float)(sActAge - hold) / (float)(sActBailTicks - hold);

		if (sActClip)
		{
			memset(sActHas, 0, sizeof(sActHas));

			for (i = 0; i < ACT_NDRIVEN; i++)
			{
				sActTgt[kActDriven[i]] = sActCap[kActDriven[i]];
				sActHas[kActDriven[i]] = 1;
			}
		}
		else
			ActLoadPose(&kActPoses[ACT_POSE_BAIL]);

		sActStr = scale * t * t * (3.0f - 2.0f * t);
	}
	else if (sActEntry > 0 && sActAge < sActEntry)
	{
		float t = 1.0f - (float)sActAge / (float)sActEntry;	/* 1 -> 0 */

		memset(sActHas, 0, sizeof(sActHas));

		for (i = 0; i < ACT_NDRIVEN; i++)
		{
			sActTgt[kActDriven[i]] = sActCap[kActDriven[i]];
			sActHas[kActDriven[i]] = 1;
		}

		sActStr = scale * t * t * (3.0f - 2.0f * t);	/* smoothstep: firm at first, then lets go */
	}

	sActAge++;
}

/* inside the solver iteration loop, after the joint limits: pull each driven joint
 * toward parent + boneLength * targetDirection, sharing the correction by mass so the
 * body feels the muscle's reaction (like SolveCone does) */
static void ActiveMuscles(V3 fwd, V3 down, V3 latL)
{
	V3 up;
	int i;

	if (sActStr <= 0.0f)
		return;

	up = vmul(down, -1.0f);

	for (i = 0; i < ACT_NDRIVEN; i++)
	{
		int j = kActDriven[i];
		int p = kPrev[j];
		ActDir c;
		V3 d, target, delta;
		float wc, wp;

		if (!sActHas[j])
			continue;

		c = sActTgt[j];
		d = vnorm(vadd(vadd(vmul(fwd, c.f), vmul(up, c.u)), vmul(latL, c.l)), v3(0, 0, 0));

		if (vlen(d) < 0.5f)
			continue;

		target = vadd(sP[p], vmul(d, sLen[j]));
		delta = vmul(vsub(target, sP[j]), ACT_GAIN * sActStr);
		wc = sInvMass[j];
		wp = sInvMass[p];

		sP[j] = vadd(sP[j], vmul(delta, wc / (wc + wp)));
		sP[p] = vsub(sP[p], vmul(delta, wp / (wc + wp)));
	}
}

/* ---- exit blend ---- */

/* PublishPose calls this for every bone it sets, so the last pose is known at the end */
static void ActiveNotePublished(int bone, const short* m)
{
	if (bone >= 0 && bone < RD_NB)
	{
		memcpy(sActLast[bone], m, 9 * sizeof(short));
		sActLastFrame = FrameCnt;
	}
}

static float ActBoT(void)
{
	float t = (sActExit > 0) ? (float)(FrameCnt - sBoStart) / (float)sActExit : 1.0f;

	if (t < 0.0f) t = 0.0f;
	if (t > 1.0f) t = 1.0f;

	return t * t * (3.0f - 2.0f * t);
}

/* Stop() calls this before it clears the sim */
static void ActiveBeginBlendOut(void* ped, const char* why)
{
	if ((!sActOn && !StumbleWasActive()) || sActExit <= 0 || ped == NULL || FrameCnt - sActLastFrame > 3)
		return;

	if (strcmp(why, "toggle") != 0 && strcmp(why, "get up") != 0)
		return;

	sBoOn = 1;
	sBoStart = FrameCnt;
	sBoPed = ped;
	sBoPelvis = sP[J_ROOT];
	sBoRelSet = 0;
	jer_log("ragdoll/active: exit blend %d ticks (%s)\n", sActExit, why);
}

/* mix two accumulated bone matrices (row-major shorts, 4096 = 1.0) and re-orthonormalise */
static void ActMixMatrix(const short* a, const short* b, float t, short out[9])
{
	V3 c0, c1, c2, x;
	int k;
	float m[9];

	for (k = 0; k < 9; k++)
		m[k] = ((float)a[k] * (1.0f - t) + (float)b[k] * t) / 4096.0f;

	c0 = v3(m[0], m[3], m[6]);
	c1 = v3(m[1], m[4], m[7]);
	c2 = v3(m[2], m[5], m[8]);

	c0 = vnorm(c0, v3(1, 0, 0));
	c1 = vnorm(vsub(c1, vmul(c0, vdot(c0, c1))), perp_to(c0));
	x = vcross(c0, c1);

	if (vdot(x, c2) < 0.0f)
		x = vmul(x, -1.0f);	/* keep the handedness the inputs had */

	c2 = x;

	{
		float o[9] = { c0.x, c1.x, c2.x, c0.y, c1.y, c2.y, c0.z, c1.z, c2.z };

		for (k = 0; k < 9; k++)
		{
			float f = o[k] * 4096.0f;

			out[k] = (short)(f >= 0.0f ? f + 0.5f : f - 0.5f);
		}
	}
}

/* PED_POSE hook, runs after the ragdoll's own (priority 100): drive the blend */
static int ActiveOnPedPose(void* userdata, void* args)
{
	JER_ARGS_PED_POSE* a = (JER_ARGS_PED_POSE*)args;
	float t;
	int i;

	(void)userdata;

	if (!sBoOn || a->ped != sBoPed)
		return JER_RESULT_CONTINUE;

	if (sState != RD_IDLE)
	{
		sBoOn = 0;	/* a new ragdoll took over: it owns the overrides */
		return JER_RESULT_CONTINUE;
	}

	if (FrameCnt - sBoStart >= sActExit)
	{
		sBoOn = 0;
		jer_anim_clear_bone_matrices_ped(a->ped);
		jer_log("ragdoll/active: exit blend done\n");
		return JER_RESULT_CONTINUE;
	}

	t = ActBoT();

	for (i = 1; i < RD_NJ; i++)
	{
		short live[9], mix[9];

		if (!jer_anim_get_bone_matrix(a->ped, i, live))
			memcpy(live, sActLast[i], sizeof(live));

		ActMixMatrix(sActLast[i], live, t, mix);
		jer_anim_set_bone_matrix(a->ped, i, mix);
	}

	return JER_RESULT_CONTINUE;
}

/* PED_SKELETON hook: phase 0 is before the joint chain is accumulated; slide the pelvis
 * from where the sim left it up to the animated standing height */
static int ActiveOnPedSkeleton(void* userdata, void* args)
{
	JER_ARGS_PED_SKELETON* a = (JER_ARGS_PED_SKELETON*)args;
	SVECTOR* jp = (SVECTOR*)a->jointPos;
	VECTOR* pp = (VECTOR*)a->playerPos;
	V3 stand, w;
	float t;

	(void)userdata;

	if (!sBoOn || sState != RD_IDLE || a->phase != 0 || a->ped != sBoPed || pp == NULL || jp == NULL)
		return JER_RESULT_CONTINUE;

	if (!sBoRelSet)
	{
		/* remember where the pelvis lay relative to the ped's root, so the slide follows
		 * the player if they start walking during the blend */
		sBoPelvisRel = v3(sBoPelvis.x - (float)pp->vx, sBoPelvis.y - (float)pp->vy, sBoPelvis.z - (float)pp->vz);
		sBoRelSet = 1;
	}

	t = ActBoT();
	stand = v3((float)jp[J_ROOT].vx, (float)jp[J_ROOT].vy, (float)jp[J_ROOT].vz);
	w = vadd(vmul(sBoPelvisRel, 1.0f - t), vmul(stand, t));
	jp[J_ROOT].vx = (short)w.x;
	jp[J_ROOT].vy = (short)w.y;
	jp[J_ROOT].vz = (short)w.z;

	return JER_RESULT_CONTINUE;
}

/* ---- pause menu: Ragdoll -> Active ---- */

enum { AM_ON, AM_PCT, AM_POSE, AM_ENTRY, AM_EXIT, AM_BAIL, AM_HELP, AM_COUNT };
static int kAmIds[AM_COUNT] = { AM_ON, AM_PCT, AM_POSE, AM_ENTRY, AM_EXIT, AM_BAIL, AM_HELP };

static int ActStep(int value, int dir, int step, int lo, int hi)
{
	value += dir * step;
	return value < lo ? lo : value > hi ? hi : value;
}

static void ActSave(void)
{
	jer_config_set_bool(RD_CFG_MOD, "ragdoll_active", sActOn);
	jer_config_set_int(RD_CFG_MOD, "ragdoll_active_pct", sActPct);
	jer_config_set_int(RD_CFG_MOD, "ragdoll_active_entry", sActEntry);
	jer_config_set_int(RD_CFG_MOD, "ragdoll_active_exit", sActExit);
	jer_config_set_int(RD_CFG_MOD, "ragdoll_active_bail", sActBailTicks);
}

static void ActLabel(void* ud, char* out, int max)
{
	switch (*(int*)ud)
	{
	case AM_ON:	snprintf(out, (size_t)max, "Active muscles: %s", sActOn ? "On" : "Off"); break;
	case AM_PCT:	snprintf(out, (size_t)max, "Muscle strength: %d%%", sActPct); break;
	case AM_POSE:	snprintf(out, (size_t)max, "Pose test: %s", kActPoses[sActPose].name); break;
	case AM_ENTRY:	snprintf(out, (size_t)max, "Entry blend: %d ticks", sActEntry); break;
	case AM_EXIT:	snprintf(out, (size_t)max, "Exit blend: %d ticks", sActExit); break;
	case AM_BAIL:	snprintf(out, (size_t)max, "Bail tuck: %d ticks", sActBailTicks); break;
	case AM_HELP:	snprintf(out, (size_t)max, "Test: pick a pose, press F8 / R1"); break;
	default:	out[0] = 0; break;
	}
}

static int ActActivate(void* ud, int dir)
{
	switch (*(int*)ud)
	{
	case AM_ON:	sActOn = !sActOn; break;
	case AM_PCT:	sActPct = ActStep(sActPct, dir ? dir : 1, 10, 0, 100); break;
	case AM_POSE:	sActPose = (sActPose + (dir < 0 ? ACT_NPOSES - 1 : 1)) % ACT_NPOSES; break;
	case AM_ENTRY:	sActEntry = ActStep(sActEntry, dir ? dir : 1, 5, 0, 90); break;
	case AM_EXIT:	sActExit = ActStep(sActExit, dir ? dir : 1, 3, 0, 60); break;
	case AM_BAIL:	sActBailTicks = ActStep(sActBailTicks, dir ? dir : 1, 5, 0, 120); break;
	default:	return JER_PAUSE_QUIT_NONE;
	}

	ActSave();
	return JER_PAUSE_QUIT_NONE;
}

static const JER_PAUSE_MENU_ITEM kActMenuItems[] =
{
	{ NULL, ActLabel, ActActivate, &kAmIds[AM_ON], NULL, 0 },
	{ NULL, ActLabel, ActActivate, &kAmIds[AM_PCT], NULL, 1 },
	{ NULL, ActLabel, ActActivate, &kAmIds[AM_POSE], NULL, 1 },
	{ NULL, ActLabel, ActActivate, &kAmIds[AM_ENTRY], NULL, 1 },
	{ NULL, ActLabel, ActActivate, &kAmIds[AM_EXIT], NULL, 1 },
	{ NULL, ActLabel, ActActivate, &kAmIds[AM_BAIL], NULL, 1 },
	{ NULL, ActLabel, ActActivate, &kAmIds[AM_HELP], NULL, 0 },
};
static const JER_PAUSE_MENU kActMenu = { "Active", kActMenuItems, (int)(sizeof(kActMenuItems) / sizeof(kActMenuItems[0])), "pedhacks.ragdoll.active" };

/* called from ragdoll_register */
static void ActiveRegister(JERICHO_CONTEXT* ctx)
{
	sActOn = jer_config_get_bool(RD_CFG_MOD, "ragdoll_active", 0);
	sActPct = jer_config_get_int(RD_CFG_MOD, "ragdoll_active_pct", 100);
	sActEntry = jer_config_get_int(RD_CFG_MOD, "ragdoll_active_entry", ACT_DEF_ENTRY);
	sActExit = jer_config_get_int(RD_CFG_MOD, "ragdoll_active_exit", ACT_DEF_EXIT);
	sActBailTicks = jer_config_get_int(RD_CFG_MOD, "ragdoll_active_bail", ACT_DEF_BAIL);
	sActPose = 0;	/* the test pose is never remembered between runs */

	ctx->jer_register_hook(ctx, JER_EVENT_PED_POSE, ActiveOnPedPose, NULL, 100);
	ctx->jer_register_hook(ctx, JER_EVENT_PED_SKELETON, ActiveOnPedSkeleton, NULL, 100);
	ctx->jer_log(ctx, "[pedhacks/ragdoll] active layer registered (menu Ragdoll -> Active)\n");
}
