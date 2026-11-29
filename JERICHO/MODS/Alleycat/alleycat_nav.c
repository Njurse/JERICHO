/*
 * alleycat_nav.c -- dev-only navigation instrumentation and the fixed-route test suite.
 * Compiled to nothing outside a Release_dev build (JER_DEV_BUILD). See alleycat_nav.h.
 *
 * THE LOG. With `nav_log = N` (frames; 1 = every driven frame) the module writes
 *
 *   [AcNav] cols t,rt,x,z,dir,spd,whl,slip,yaw,dd,ax,az,off,diff,pred,bias,pad,tgt,wp,cmp,clr,surf,fm,ahd,stk,rec,ph,sw,ww,cnt
 *   [AcNav] <values>                                  one row per sample
 *
 * t   frame            rt  route number (0 = none)   x,z,dir  car position / heading (4096 = 360 deg)
 * spd hd.speed         whl wheel_angle (applied)     slip,yaw  slide angle / heading change per frame
 * dd  distance to the destination (0 = none)         ax,az     the aim point
 * off cross-track: how far the car is off the planned line      diff,pred  heading error / damped error
 * bias feeler+traffic bias   pad  pad bits (hex)     tgt  target speed       wp,cmp  waypoints / plan complete
 * clr clearance of the car's grid sample (samples, -1 = no window)   surf  surface kind under the car (-1 off road)
 * fm  feelers blocked (bit0 +512, bit1 +256, bit2 -256, bit3 -512, bit4 nose)   ahd  traffic car ahead (-1 none)
 * stk,rec stuck / reverse-burst frames    ph  0 drive 1 reverse 2 handbrake turn 3 wall brake
 * sw  analog stick asked for  ww  wheel angle asked for  cnt  contact episodes so far
 *
 * EVENTS: "[AcNavEvt] t=.. rt=.. type=.. x=.. z=.. spd=.. a=.. b=.." - stuck, recover, noprogress,
 * contact (a = how hard, b = 1 when it was another car), route_start, route_end, suite_done.
 *
 * THE SUITE. `test_routes = N` makes the module, once the level is up and the road graph is
 * built, run N routes one after the other, each: pick two road nodes with a graph path between
 * them whose straight-line distance is in [test_min, test_max] (seeded by test_seed, so the same
 * routes come back every run on the same level), teleport the car to the first facing along the
 * road, Drive to the second, and stop at arrival or after test_timeout seconds.
 */

#include "alleycat_internal.h"
#include "alleycat_behavior.h"
#include "alleycat_engine.h"

#ifdef JER_DEV_BUILD

#include "handling.h"	/* InitCarPhysics (the teleport) */
#include "cell.h"
#include "models.h"	/* modelpointers, GET_MODEL_DATA, MODEL flags */
#include "event.h"	/* EventCop, event_models_active */
#include "camera.h"	/* InitCamera */
#include "jer_map.h"	/* jer_map_spool_to */
#include "jer_config.h"
#include "jer_events.h"

#include <stdio.h>
#include <string.h>

/* main.c's -frames budget (main.c:31): the suite ends the run cleanly (JerichoFrameTick) when it is done */
extern int gExitAfterFrames;
extern int gRunFrames;


/* ------------------------------------------------------------------ */
/* config                                                              */
/* ------------------------------------------------------------------ */

static int sNavLog, sNavViz, sNavHud;
static int sFlipTest;
static int sTestRoutes, sTestSeed, sTestMin, sTestMax, sTestTimeout, sTestDelay, sTestExit;

#define NAV_ARRIVE	1300	/* a route ends this close to its destination (Drive to's own is 1200) */
#define NAV_NOPROG_FRAMES	90	/* the no-progress window */
#define NAV_NOPROG_MIN	500	/* ...the destination must have come this much closer in it */
#define NAV_CONTACT_GAP	10	/* hits closer than this (frames) are one episode */

void AlleycatNavRefreshConfig(void)
{
	sNavLog = jer_config_get_int("Alleycat", ALLEYCAT_CFG_NAV_LOG, 0);
	sNavViz = jer_config_get_int("Alleycat", ALLEYCAT_CFG_NAV_VIZ, 0);
	sNavHud = jer_config_get_int("Alleycat", ALLEYCAT_CFG_NAV_HUD, 0);
	sTestRoutes = jer_config_get_int("Alleycat", ALLEYCAT_CFG_TEST_ROUTES, 0);
	sTestSeed = jer_config_get_int("Alleycat", ALLEYCAT_CFG_TEST_SEED, 1);
	sTestMin = jer_config_get_int("Alleycat", ALLEYCAT_CFG_TEST_MIN, 8000);
	sTestMax = jer_config_get_int("Alleycat", ALLEYCAT_CFG_TEST_MAX, 24000);
	sTestTimeout = jer_config_get_int("Alleycat", ALLEYCAT_CFG_TEST_TIMEOUT, 75);
	sTestDelay = jer_config_get_int("Alleycat", ALLEYCAT_CFG_TEST_DELAY, 120);
	sFlipTest = jer_config_get_int("Alleycat", ALLEYCAT_CFG_FLIP_TEST, 0);
	sTestExit = jer_config_get_int("Alleycat", ALLEYCAT_CFG_TEST_EXIT, 1);
}

int AlleycatNavVizOn(void) { return sNavViz; }
int AlleycatNavHudOn(void) { return sNavHud; }

/* ------------------------------------------------------------------ */
/* state                                                               */
/* ------------------------------------------------------------------ */

static int sSuiteDone;
static int sLevelTicks;			/* frames since the level started (GAME_START) */
static int sRoute;			/* route number, 0 = none running */
static int sContacts, sContactHits;	/* episodes / raw hits since the route began */
static int sLastHitTick = -1000;
static int sStuckEvents, sNoProgEvents, sRecoverEvents;
static int sRouteTick;			/* frames into the route */
static int sBestDist, sBestAt;		/* closest approach, and when (route frame) */
static int sWinDist, sWinAt;		/* the no-progress window: distance at its start */
static int sLastX, sLastZ, sHaveLast;
static long long sOdo;			/* distance driven this route (world units) */
static int sRouteSx, sRouteSz, sRouteDx, sRouteDz;
static int sPause;			/* frames to wait between routes */
static int sDestDist;			/* distance to the destination this frame, 0 = none */

void AlleycatNavReset(void)
{
	sLevelTicks = 0;
	sRoute = 0;
	sSuiteDone = 0;
	sPause = 0;
	sHaveLast = 0;
	sContacts = sContactHits = 0;
	sStuckEvents = sNoProgEvents = sRecoverEvents = 0;
}

static CAR_DATA* NavCar(void)
{
	return AlleycatOwnCar();
}

static int NavIsqrt64(long long v)
{
	return (int)sqrt((double)v);
}

void AlleycatNavEvent(const char* type, int a, int b)
{
	CAR_DATA* car = NavCar();

	if (type == NULL || gAlleycat.ctx == NULL)
		return;

	if (car != NULL)
		gAlleycat.ctx->jer_log(gAlleycat.ctx,
			"[AcNavEvt] t=%d rt=%d type=%s x=%d z=%d spd=%d a=%d b=%d\n",
			gAlleycat.tick, sRoute, type, car->hd.where.t[0], car->hd.where.t[2], car->hd.speed, a, b);
	else
		gAlleycat.ctx->jer_log(gAlleycat.ctx, "[AcNavEvt] t=%d rt=%d type=%s a=%d b=%d\n",
			gAlleycat.tick, sRoute, type, a, b);

	if (strcmp(type, "stuck") == 0)
		sStuckEvents++;
	else if (strcmp(type, "noprogress") == 0)
		sNoProgEvents++;
	else if (strcmp(type, "recover") == 0)
		sRecoverEvents++;
}

/* ------------------------------------------------------------------ */
/* contacts: the engine's own collision event                           */
/* ------------------------------------------------------------------ */

/* Which scenery object did the car hit? The cell objects of the 3x3 cells around the hit point and the engine's
 * moving "event" models (objcoll.c:659-667 tests both), ranked by distance to the hit minus the model's bounding
 * sphere. Logs the winner's model flags so the class of object the feelers miss shows up in the log. */
static int sBoxExcess, sBoxY, sBoxYSize;

/* how far (2D) the point is outside the oriented collision box `collide` of cell object `co`: <= 0 is inside.
 * Same geometry as objcoll.c:683-715 builds for CarBuildingCollision (centre = pos + box offset rotated by
 * matrixtable[-yang & 63], half sizes xsize = collide->zsize/2 along (sin,cos) and zsize = collide->xsize/2
 * across, theta = (yang + box yang) * 64). */
static int NavBoxExcess(const CELL_OBJECT* co, const COLLISION_PACKET* collide, int px, int pz)
{
	int yang = -co->yang & 63;
	int bx = co->pos.vx + FIXEDH(collide->xpos * matrixtable[yang].m[0][0] + collide->zpos * matrixtable[yang].m[2][0]);
	int bz = co->pos.vz + FIXEDH(collide->xpos * matrixtable[yang].m[0][2] + collide->zpos * matrixtable[yang].m[2][2]);
	int theta = ((co->yang + collide->yang) * 64) & 0xfff;
	int dx = px - bx, dz = pz - bz;
	int u = FIXEDH(dx * RSIN(theta) + dz * RCOS(theta));
	int v = FIXEDH(dx * RCOS(theta) - dz * RSIN(theta));
	int eu = (u < 0 ? -u : u) - (collide->zsize >> 1);
	int ev = (v < 0 ? -v : v) - (collide->xsize >> 1);

	return eu > ev ? eu : ev;
}

static CAR_DATA* sGateCar;

/* the engine's vertical gate (bcollide.c:681-695): |car box y + building y| <= height/2 + car box height/2 */
static int NavHeightGate(int boxY, int boxH)
{
	int d = sGateCar->hd.oBox.location.vy + boxY;

	if (d < 0)
		d = -d;

	return d <= (boxH >> 1) + (sGateCar->hd.oBox.length[1] >> 1);
}

static void NavIdentifyHit(VECTOR* hp, int* typeOut, int* flagsOut, int* shapeOut, int* distOut, int* nbOut, int* eventOut, int* cellOut)
{
	int cx = (hp->vx + units_across_halved) / MAP_CELL_SIZE;
	int cz = (hp->vz + units_down_halved) / MAP_CELL_SIZE;
	int dx, dz, i, k, best = 0x7fffffff;

	sGateCar = NavCar();
	*typeOut = -1; *flagsOut = 0; *shapeOut = 0; *distOut = 0; *nbOut = 0; *eventOut = 0; *cellOut = 0;
	sBoxExcess = 0; sBoxY = 0; sBoxYSize = 0;

	for (dz = -1; dz <= 1; dz++)
	{
		for (dx = -1; dx <= 1; dx++)
		{
			CELL_ITERATOR ci;
			PACKED_CELL_OBJECT* ppco;

			for (ppco = GetFirstPackedCop(cx + dx, cz + dz, &ci, 0); ppco != NULL; ppco = GetNextPackedCop(&ci))
			{
				int type = (ppco->value >> 6) | ((ppco->pos.vy & 1) << 10);
				MODEL* m = modelpointers[type];
				CELL_OBJECT co;
				COLLISION_PACKET* collide;
				int nb;

				if (m == NULL || m->collision_block <= 0)
					continue;

				nb = *GET_MODEL_DATA(int, m, collision_block);
				QuickUnpackCellObject(ppco, &ci.nearCell, &co);
				collide = GET_MODEL_DATA_OFS(COLLISION_PACKET, m, collision_block, sizeof(int));

				for (k = 0; k < nb; k++, collide++)
				{
					int ex = NavBoxExcess(&co, collide, hp->vx, hp->vz);

					if (!NavHeightGate(co.pos.vy + collide->ypos, collide->ysize))
						continue;

					if (ex < best)
					{
						best = ex;
						*typeOut = type; *flagsOut = m->flags2; *shapeOut = m->shape_flags;
						*distOut = ex; *nbOut = nb; *eventOut = 0; *cellOut = (dx + 1) + (dz + 1) * 3;
						sBoxY = co.pos.vy + collide->ypos; sBoxYSize = collide->ysize;
					}
				}
			}
		}
	}

	for (i = 0; i < event_models_active; i++)
	{
		MODEL* m = modelpointers[EventCop[i].type];
		COLLISION_PACKET* collide;
		int nb;

		if (m == NULL || m->collision_block <= 0)
			continue;

		nb = *GET_MODEL_DATA(int, m, collision_block);
		collide = GET_MODEL_DATA_OFS(COLLISION_PACKET, m, collision_block, sizeof(int));

		for (k = 0; k < nb; k++, collide++)
		{
			int ex = NavBoxExcess(&EventCop[i], collide, hp->vx, hp->vz);

			if (!NavHeightGate(EventCop[i].pos.vy + collide->ypos, collide->ysize))
				continue;

			if (ex < best)
			{
				best = ex;
				*typeOut = EventCop[i].type; *flagsOut = m->flags2; *shapeOut = m->shape_flags;
				*distOut = ex; *nbOut = nb; *eventOut = 1; *cellOut = 4;
				sBoxY = EventCop[i].pos.vy + collide->ypos; sBoxYSize = collide->ysize;
			}
		}
	}
}

static int NavOnCollision(void* userdata, void* args)
{
	JER_ARGS_COLLISION* c = (JER_ARGS_COLLISION*)args;
	CAR_DATA* car = NavCar();

	(void)userdata;

	if (c == NULL || car == NULL || (c->car0 != (void*)car && c->car1 != (void*)car))
		return JER_RESULT_CONTINUE;

	if (gAlleycat.mode == ALLEYCAT_MODE_MANUAL)
		return JER_RESULT_CONTINUE;

	sContactHits++;

	if (gAlleycat.tick - sLastHitTick > NAV_CONTACT_GAP)
	{
		sContacts++;
		AlleycatNavEvent("contact", c->howHard, c->car1 != NULL ? 1 : 0);

		/* where on the car the scenery was met (bcollide.c:1099-1108 passes the hit point and the surface
		 * normal, world units / 4096-scaled): `rel` is the bearing of the hit from the nose (0 = dead ahead,
		 * + = right), `nrel` the bearing the surface faces, and `blind` says whether CellEmpty (the feelers'
		 * probe) would have called that spot empty - an object the feelers cannot see. */
		if (c->car1 == NULL && c->point != NULL && c->normal != NULL)
		{
			VECTOR* hp = (VECTOR*)c->point;
			VECTOR* nv = (VECTOR*)c->normal;
			VECTOR probe;
			int dx = hp->vx - car->hd.where.t[0], dz = hp->vz - car->hd.where.t[2];
			int rel = ((ratan2(dx, dz) - car->hd.direction + 2048) & 0xfff) - 2048;
			int nrel = ((ratan2(nv->vx, nv->vz) - car->hd.direction + 2048) & 0xfff) - 2048;
			int blind, mhc, mhh;

			probe.vx = hp->vx;
			probe.vy = hp->vy;
			probe.vz = hp->vz;
			blind = CellEmpty(&probe, 150) && !AlleycatMapCellHasSmashable(&probe, 150);
			probe.vy = MapHeight(&probe);
			blind |= (CellEmpty(&probe, 150) ? 2 : 0);
			probe.vy = car->hd.oBox.location.vy;
			blind |= (CellEmpty(&probe, 150) ? 4 : 0);
			{
				VECTOR cp0, hp0;
				cp0.vx = car->hd.where.t[0]; cp0.vz = car->hd.where.t[2]; cp0.vy = 0; cp0.vy = MapHeight(&cp0);
				hp0.vx = hp->vx; hp0.vz = hp->vz; hp0.vy = 0; hp0.vy = MapHeight(&hp0);
				mhc = cp0.vy; mhh = hp0.vy;
				probe.vy = car->hd.oBox.location.vy + (hp0.vy - cp0.vy);
				blind |= (CellEmpty(&probe, 150) ? 8 : 0);
				probe.vy = car->hd.oBox.location.vy - (hp0.vy - cp0.vy);
				blind |= (CellEmpty(&probe, 150) ? 16 : 0);
			}

			{
				int mt, mf, ms, md, mn, me, mc;

				NavIdentifyHit(hp, &mt, &mf, &ms, &md, &mn, &me, &mc);

				gAlleycat.ctx->jer_log(gAlleycat.ctx,
					"[AcNavEvt] t=%d rt=%d type=contact_geo rel=%d dist=%d nrel=%d blind=%d spd=%d hit=%d mtype=%d mflags=%x mshape=%x mexcess=%d mboxes=%d mevent=%d mcell=%d hy=%d cy=%d boxy=%d boxh=%d evn=%d cby=%d cbh=%d mhc=%d mhh=%d\n",
					gAlleycat.tick, sRoute, rel, NavIsqrt64(AlleycatDist2(hp->vx, hp->vz, car->hd.where.t[0], car->hd.where.t[2])),
					nrel, blind, car->hd.speed, c->howHard, mt, mf, ms, md, mn, me, mc, hp->vy, car->hd.where.t[1], sBoxY, sBoxYSize, event_models_active, car->hd.oBox.location.vy, car->hd.oBox.length[1], mhc, mhh);
			}
		}
	}

	sLastHitTick = gAlleycat.tick;

	return JER_RESULT_CONTINUE;
}

/* The suite refuses a game over (JER_PAUSE_GAMEOVER, jer_events.h:160-177): a car that dropped into an
 * unstreamed void (y < -1000) would otherwise open the game-over menu, which stops the gameplay
 * frames and with them the -frames budget - the run would hang until killed. The route is scored
 * "fell" in the frame hook instead. */
static int sGameOverSeen;

static int NavOnPauseMenu(void* userdata, void* args)
{
	JER_ARGS_PAUSE_MENU* a = (JER_ARGS_PAUSE_MENU*)args;

	(void)userdata;

	if (a != NULL && a->action == JER_PAUSE_GAMEOVER && sTestRoutes > 0 && !sSuiteDone)
	{
		sGameOverSeen = 1;
		AlleycatNavEvent("gameover_refused", 0, 0);
		return JER_RESULT_STOP;
	}

	return JER_RESULT_CONTINUE;
}

void AlleycatNavRegister(JERICHO_CONTEXT* ctx)
{
	ctx->jer_register_hook(ctx, JER_EVENT_PAUSE_MENU, NavOnPauseMenu, &gAlleycat, 100);
	ctx->jer_register_hook(ctx, JER_EVENT_COLLISION, NavOnCollision, &gAlleycat, 100);
	ctx->jer_log(ctx, "[AcNav] dev instrumentation compiled in (JER_DEV_BUILD)\n");
}

/* ------------------------------------------------------------------ */
/* the CSV row                                                          */
/* ------------------------------------------------------------------ */

static int sHeader;

void AlleycatNavTick(CAR_DATA* car, unsigned int inPad, unsigned int pad)
{
	int clr = -1, surf = -1;
	int ix, iz;
	VECTOR v;
	JER_ROAD_INFO ri;

	(void)inPad;

	if (sNavLog <= 0 || car == NULL || gAlleycat.mode == ALLEYCAT_MODE_MANUAL)
		return;

	if ((gAlleycat.tick % sNavLog) != 0)
		return;

	if (!sHeader)
	{
		sHeader = 1;
		gAlleycat.ctx->jer_log(gAlleycat.ctx,
			"[AcNav] cols t,rt,x,z,dir,spd,whl,slip,yaw,dd,ax,az,off,diff,pred,bias,pad,tgt,wp,cmp,clr,surf,fm,ahd,stk,rec,ph,sw,ww,cnt\n");
	}

	if (AlleycatMapValid(&gAlleycat.map) &&
	    AlleycatMapSampleIndex(&gAlleycat.map, car->hd.where.t[0], car->hd.where.t[2], &ix, &iz))
		clr = AlleycatMapClearance(&gAlleycat.map, ix, iz);

	v.vx = car->hd.where.t[0];
	v.vz = car->hd.where.t[2];
	v.vy = MapHeight(&v);

	if (JerRoadInfoAt(v.vx, v.vy, v.vz, &ri))
		surf = ri.kind;

	gAlleycat.ctx->jer_log(gAlleycat.ctx,
		"[AcNav] %d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%x,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
		gAlleycat.tick, sRoute, car->hd.where.t[0], car->hd.where.t[2], car->hd.direction, car->hd.speed,
		car->wheel_angle, gAlleycat.carState.slip, gAlleycat.carState.yaw, sDestDist,
		gAlleycat.aimX, gAlleycat.aimZ, gAlleycat.aimOff, gAlleycat.lastDiff, gAlleycat.lastPred,
		gAlleycat.lastBias, pad, gAlleycat.targetSpeed, gAlleycat.path.waypoints, gAlleycat.path.complete,
		clr, surf, gAlleycat.feelMask, gAlleycat.aheadDist, gAlleycat.stuckFrames, gAlleycat.recoverFrames,
		gAlleycat.phase, gAlleycat.steerUse ? gAlleycat.steerS : 0, gAlleycat.steerUse ? gAlleycat.steerW : 0,
		sContacts);
}

/* ------------------------------------------------------------------ */
/* the road-graph routes                                                */
/* ------------------------------------------------------------------ */

static unsigned int sRng;

static unsigned int NavRand(void)
{
	sRng = sRng * 1664525u + 1013904223u;
	return sRng >> 8;
}

/* adjacency of the road graph, built once per level */
static int sAdjBuilt;
static int sAdjStart[ALLEYCAT_ROAD_MAX_NODES + 1];
static int sAdj[ALLEYCAT_ROAD_MAX_EDGES * 2];
static int sBfsPar[ALLEYCAT_ROAD_MAX_NODES];
static int sBfsQ[ALLEYCAT_ROAD_MAX_NODES];

static void NavBuildAdj(void)
{
	const ALLEYCAT_ROAD_GRAPH* g = &gAlleycat.road;
	static int fill[ALLEYCAT_ROAD_MAX_NODES];
	int i;

	memset(sAdjStart, 0, sizeof(sAdjStart));

	for (i = 0; i < g->edgeCount; i++)
	{
		sAdjStart[g->edges[i].a + 1]++;
		sAdjStart[g->edges[i].b + 1]++;
	}

	for (i = 0; i < g->nodeCount; i++)
		sAdjStart[i + 1] += sAdjStart[i];

	memset(fill, 0, sizeof(fill));

	for (i = 0; i < g->edgeCount; i++)
	{
		int a = g->edges[i].a, b = g->edges[i].b;

		sAdj[sAdjStart[a] + fill[a]++] = b;
		sAdj[sAdjStart[b] + fill[b]++] = a;
	}

	sAdjBuilt = 1;
}

/* BFS from `a`; sBfsPar[n] = the node before n on the way back to a, -1 = unreached */
static void NavBfs(int a)
{
	const ALLEYCAT_ROAD_GRAPH* g = &gAlleycat.road;
	int head = 0, tail = 0, i;

	for (i = 0; i < g->nodeCount; i++)
		sBfsPar[i] = -1;

	sBfsPar[a] = a;
	sBfsQ[tail++] = a;

	while (head < tail)
	{
		int n = sBfsQ[head++];

		for (i = sAdjStart[n]; i < sAdjStart[n + 1]; i++)
		{
			int m = sAdj[i];

			if (sBfsPar[m] < 0)
			{
				sBfsPar[m] = n;
				sBfsQ[tail++] = m;
			}
		}
	}
}

/* a node whose region holds no spool data is a void forever (jer_map.h): streaming into it hangs the
 * engine, so a route never starts or ends there */
static int NavNodeStreamable(int n)
{
	const ALLEYCAT_ROAD_NODE* nd = &gAlleycat.road.nodes[n];
	int region = jer_map_region_of(nd->x, nd->z);

	return region >= 0 && jer_map_region_has_data(region);
}

static long long NavNodeDist2(int a, int b)
{
	const ALLEYCAT_ROAD_GRAPH* g = &gAlleycat.road;
	long long dx = (long long)g->nodes[a].x - g->nodes[b].x;
	long long dz = (long long)g->nodes[a].z - g->nodes[b].z;

	return dx * dx + dz * dz;
}

/* pick a route: start node, destination node, heading along the road. 1 on success. */
static int NavPickRoute(int* sx, int* sz, int* dir, int* dx, int* dz)
{
	const ALLEYCAT_ROAD_GRAPH* g = &gAlleycat.road;
	int tries;

	if (!sAdjBuilt)
		NavBuildAdj();

	for (tries = 0; tries < 400; tries++)
	{
		int a = (int)(NavRand() % (unsigned int)g->nodeCount);
		int i, count = 0, b = -1, step, n;
		long long lo = (long long)sTestMin * sTestMin, hi = (long long)sTestMax * sTestMax;

		if (g->nodes[a].kind == ALLEYCAT_ROAD_JUNCTION || g->nodes[a].numLanes <= 0 || !NavNodeStreamable(a))
			continue;

		NavBfs(a);

		for (i = 0; i < g->nodeCount; i++)
		{
			long long d2;

			if (i == a || sBfsPar[i] < 0 || g->nodes[i].kind == ALLEYCAT_ROAD_JUNCTION || !NavNodeStreamable(i))
				continue;

			d2 = NavNodeDist2(a, i);

			if (d2 < lo || d2 > hi)
				continue;

			count++;

			if (NavRand() % (unsigned int)count == 0)
				b = i;
		}

		if (b < 0)
			continue;

		/* the first node after `a` on the way to b: walk b's parents back until the one whose parent is a */
		step = b;

		for (n = 0; n < g->nodeCount && sBfsPar[step] != a; n++)
			step = sBfsPar[step];

		*sx = g->nodes[a].x;
		*sz = g->nodes[a].z;
		*dx = g->nodes[b].x;
		*dz = g->nodes[b].z;
		*dir = ratan2(g->nodes[step].x - g->nodes[a].x, g->nodes[step].z - g->nodes[a].z) & 0xfff;

		return 1;
	}

	return 0;
}

/* returns 1 when the car now stands on streamed ground, 0 when it could not be placed (the car is put
 * back where it was). A destination whose region has data can still refuse to stream (jer_map_spool_to
 * returns 0) or answer MapHeight with the void's -2048; teleporting a car into that hangs the engine. */
static int NavTeleport(CAR_DATA* pc, int x, int z, int dir)
{
	VECTOR ground;
	LONGVECTOR4 pos;
	int ox = pc->hd.where.t[0], oy = pc->hd.where.t[1], oz = pc->hd.where.t[2];
	int ok, h;

	/* The sandbox's teleport recipe (sandbox.c SandboxTeleportToCursor) with one change that
	 * matters: MainPlayer.spoolXZ POINTS AT the player car's position (main.c:648), and
	 * jer_map_spool_to streams "the region under spoolXZ" (jer_map.c:136). The sandbox moves
	 * the cursor's car AFTER spooling, so for a car that was not already there the streamer
	 * follows the OLD spot. Move the car first, then spool - otherwise MapHeight and
	 * RoadInCell answer "nothing here" and the car drives over a void. */
	pc->hd.where.t[0] = x;
	pc->hd.where.t[2] = z;

	ok = jer_map_spool_to(x, z);

	ground.vx = x;
	ground.vz = z;
	ground.vy = 100;
	h = MapHeight(&ground);

	if (!ok || h <= -2000)
	{
		gAlleycat.ctx->jer_log(gAlleycat.ctx, "[AcNavEvt] t=%d type=teleport_fail to=(%d,%d) spool=%d ground=%d\n",
			gAlleycat.tick, x, z, ok, h);

		/* back to where the car was, and stream that again */
		pc->hd.where.t[0] = ox;
		pc->hd.where.t[2] = oz;
		jer_map_spool_to(ox, oz);
		pc->hd.where.t[1] = oy;
		return 0;
	}

	pos[0] = x;
	pos[1] = h - pc->ap.carCos->wheelDisp[0].vy;
	pos[2] = z;
	pos[3] = 0;

	pc->hd.where.t[1] = pos[1];

	InitCarPhysics(pc, &pos, dir);

	/* and the camera, so the renderer does not cull the new spot */
	InitCamera(&MainPlayer);

	return 1;
}

static void NavRouteEnd(const char* result)
{
	CAR_DATA* car = NavCar();
	int dd = 0;

	if (car != NULL)
		dd = NavIsqrt64(AlleycatDist2(car->hd.where.t[0], car->hd.where.t[2], sRouteDx, sRouteDz));

	gAlleycat.ctx->jer_log(gAlleycat.ctx,
		"[AcNavEvt] t=%d rt=%d type=route_end result=%s frames=%d dist_left=%d best=%d odo=%d contacts=%d hits=%d stuck=%d noprog=%d recover=%d\n",
		gAlleycat.tick, sRoute, result, sRouteTick, dd, sBestDist, (int)sOdo, sContacts, sContactHits,
		sStuckEvents, sNoProgEvents, sRecoverEvents);

	AlleycatDestCancel();
	sRoute = sRoute;	/* the number stays until the next route starts (the tail rows are still this route's) */
	sPause = 45;
}

static void NavRouteStart(CAR_DATA* car)
{
	int sx, sz, dir, dx, dz;
	VECTOR v;

	int attempt, placed = 0;

	for (attempt = 0; attempt < 8 && !placed; attempt++)
	{
		if (!NavPickRoute(&sx, &sz, &dir, &dx, &dz))
			break;

		placed = NavTeleport(car, sx, sz, dir);
	}

	if (!placed)
	{
		gAlleycat.ctx->jer_log(gAlleycat.ctx, "[AcNavEvt] type=no_route (no usable, streamable pair; widen test_min/test_max)\n");
		sSuiteDone = 1;
		return;
	}

	sRoute++;

	{
		JER_ROAD_INFO ri;
		VECTOR g;
		int hit;

		g.vx = sx;
		g.vz = sz;
		g.vy = 0;
		g.vy = MapHeight(&g);
		hit = JerRoadInfoAt(sx, g.vy, sz, &ri);
		gAlleycat.ctx->jer_log(gAlleycat.ctx, "[AcNavEvt] t=%d rt=%d type=teleport y=%d ground=%d roadhit=%d surf=%d kind=%d\n",
			gAlleycat.tick, sRoute, car->hd.where.t[1], g.vy, hit, ri.surfId, ri.kind);
	}
	AlleycatDriveResetRun();

	v.vx = dx;
	v.vz = dz;
	v.vy = 0;
	AlleycatDestSet(dx, dz, MapHeight(&v));

	sRouteSx = sx;
	sRouteSz = sz;
	sRouteDx = gAlleycat.destX;
	sRouteDz = gAlleycat.destZ;
	sRouteTick = 0;
	sBestDist = 0x7fffffff;
	sBestAt = 0;
	sWinDist = 0x7fffffff;
	sWinAt = 0;
	sOdo = 0;
	sHaveLast = 0;
	sContacts = sContactHits = 0;
	sStuckEvents = sNoProgEvents = sRecoverEvents = 0;

	gAlleycat.ctx->jer_log(gAlleycat.ctx,
		"[AcNavEvt] t=%d rt=%d type=route_start from=(%d,%d) dir=%d to=(%d,%d) straight=%d timeout_s=%d\n",
		gAlleycat.tick, sRoute, sx, sz, dir, gAlleycat.destX, gAlleycat.destZ,
		NavIsqrt64(AlleycatDist2(sx, sz, gAlleycat.destX, gAlleycat.destZ)), sTestTimeout);
}

/* ------------------------------------------------------------------ */
/* the frame                                                            */
/* ------------------------------------------------------------------ */

void AlleycatNavFrame(void)
{
	CAR_DATA* car = NavCar();

	if (sNavLog > 0 && (gAlleycat.tick % 60) == 0 && car != NULL)
	{
		JER_ROAD_INFO ri;
		VECTOR g;
		int hit;

		g.vx = car->hd.where.t[0];
		g.vz = car->hd.where.t[2];
		g.vy = car->hd.where.t[1];
		hit = JerRoadInfoAt(g.vx, g.vy, g.vz, &ri);

		gAlleycat.ctx->jer_log(gAlleycat.ctx,
			"[AcNavEvt] t=%d rt=%d type=hb loaded=%d mode=%d dest=%d x=%d y=%d z=%d roadhit_carY=%d surf=%d kind=%d\n",
			gAlleycat.tick, sRoute, AlleycatMapWorldLoaded(), gAlleycat.mode, gAlleycat.destSet,
			g.vx, g.vy, g.vz, hit, ri.surfId, ri.kind);
	}

	if (!AlleycatMapWorldLoaded() || car == NULL)
	{
		sDestDist = 0;
		return;
	}

	sLevelTicks++;

	/* a mode that changes under the suite (the ini re-read, the menu, an arrival) is the first thing to
	 * look for when the rows stop */
	{
		static int sLastMode = -1;

		if (gAlleycat.mode != sLastMode)
		{
			gAlleycat.ctx->jer_log(gAlleycat.ctx, "[AcNavEvt] t=%d rt=%d type=mode a=%d b=%d\n",
				gAlleycat.tick, sRoute, sLastMode, gAlleycat.mode);
			sLastMode = gAlleycat.mode;
		}
	}

	/* one-shot: Drive to a point from the ini (the fixed-route lever) */
	if (jer_config_get_int("Alleycat", ALLEYCAT_CFG_DEST_SET, 0) != 0)
	{
		int x = jer_config_get_int("Alleycat", ALLEYCAT_CFG_DEST_X, 0);
		int z = jer_config_get_int("Alleycat", ALLEYCAT_CFG_DEST_Z, 0);
		VECTOR v;

		v.vx = x;
		v.vz = z;
		v.vy = 0;
		jer_config_set_int("Alleycat", ALLEYCAT_CFG_DEST_SET, 0);
		AlleycatDestSet(x, z, MapHeight(&v));
		gAlleycat.ctx->jer_log(gAlleycat.ctx, "[AcNavEvt] type=dest_set to=(%d,%d)\n", gAlleycat.destX, gAlleycat.destZ);
	}

	/* distance to the destination, for the rows, the HUD and the progress test */
	sDestDist = 0;

	if (gAlleycat.mode == ALLEYCAT_MODE_DRIVETO && gAlleycat.destSet)
		sDestDist = NavIsqrt64(AlleycatDist2(car->hd.where.t[0], car->hd.where.t[2], gAlleycat.destX, gAlleycat.destZ));
	else if (sRoute > 0 && sTestRoutes > 0 && !sSuiteDone && sPause == 0)
		sDestDist = NavIsqrt64(AlleycatDist2(car->hd.where.t[0], car->hd.where.t[2], sRouteDx, sRouteDz));

	/* progress: odometer, closest approach, and the no-progress test */
	if (gAlleycat.mode == ALLEYCAT_MODE_DRIVETO && gAlleycat.destSet && sDestDist > 0)
	{
		if (sHaveLast)
			sOdo += NavIsqrt64(AlleycatDist2(car->hd.where.t[0], car->hd.where.t[2], sLastX, sLastZ));

		sLastX = car->hd.where.t[0];
		sLastZ = car->hd.where.t[2];
		sHaveLast = 1;

		if (sDestDist < sBestDist)
		{
			sBestDist = sDestDist;
			sBestAt = sRouteTick;
		}

		if (sRouteTick - sWinAt >= NAV_NOPROG_FRAMES)
		{
			if (sWinDist != 0x7fffffff && sWinDist - sDestDist < NAV_NOPROG_MIN)
				AlleycatNavEvent("noprogress", sWinDist - sDestDist, sDestDist);

			sWinDist = sDestDist;
			sWinAt = sRouteTick;
		}

		/* dev: flip the car onto its roof once, to prove the flip recovery. A half turn about the car's own
		 * long axis, composed with its yaw: the quaternion TempBuildHandlingMatrix builds
		 * (handling.c:128-134) is (-cs*dz, sn, sn*dz, cs); a roll of 180 deg about z gives (sn, 0, cs, 0). */
		if (sFlipTest > 0 && sRoute == 1 && sRouteTick == sFlipTest)
		{
			int dir2 = car->hd.direction / 2;

			car->st.n.orientation[0] = RSIN(dir2);
			car->st.n.orientation[1] = 0;
			car->st.n.orientation[2] = RCOS(dir2);
			car->st.n.orientation[3] = 0;
			RebuildCarMatrix(&car->st, car);
			AlleycatNavEvent("flip_test", car->hd.where.m[1][1], 0);
		}

		sRouteTick++;
	}

	/* the suite */
	if (sTestRoutes <= 0 || sSuiteDone)
		return;

	if (sPause > 0)
	{
		sPause--;
		return;
	}

	if (sRoute > 0 && sRoute <= sTestRoutes && gAlleycat.destSet && gAlleycat.mode == ALLEYCAT_MODE_DRIVETO)
	{
		if (sGameOverSeen || car->hd.where.t[1] < -600)
		{
			sGameOverSeen = 0;
			NavRouteEnd("fell");
			return;
		}

		if (sDestDist > 0 && sDestDist < NAV_ARRIVE)
		{
			NavRouteEnd("arrived");
			return;
		}

		if (sRouteTick > sTestTimeout * 30)
		{
			NavRouteEnd("timeout");
			return;
		}

		return;
	}

	/* nothing running: start the next route once the level is up and the graph is built */
	if (sLevelTicks < sTestDelay || !AlleycatEnsureRoadGraph())
		return;

	if (sRoute >= sTestRoutes)
	{
		sSuiteDone = 1;
		gAlleycat.ctx->jer_log(gAlleycat.ctx, "[AcNavEvt] t=%d type=suite_done routes=%d\n", gAlleycat.tick, sRoute);

		if (sTestExit)
		{
			/* end the run cleanly on the next frame: JerichoFrameTick flushes the log on this path */
			gRunFrames = 0;
			gExitAfterFrames = 1;
		}

		return;
	}

	if (sRoute == 0)
		sRng = (unsigned int)sTestSeed * 2654435761u + 12345u;

	NavRouteStart(car);
}

/* ------------------------------------------------------------------ */
/* HUD                                                                  */
/* ------------------------------------------------------------------ */

int AlleycatNavHudLines(char lines[4][48])
{
	CAR_DATA* car = NavCar();

	if (car == NULL)
		return 0;

	snprintf(lines[0], 48, "NAV rt%d  %ds  v%d/%d", sRoute, sRouteTick / 30, car->hd.speed, gAlleycat.targetSpeed);
	snprintf(lines[1], 48, "diff %d  off %d  wh %d", gAlleycat.lastDiff, gAlleycat.aimOff, car->wheel_angle);
	snprintf(lines[2], 48, "dest %d  wp %d  fm %x", sDestDist, gAlleycat.path.waypoints,
		gAlleycat.feelMask);
	snprintf(lines[3], 48, "contact %d  stuck %d  nop %d", sContacts, sStuckEvents, sNoProgEvents);

	return 1;
}

#endif /* JER_DEV_BUILD */
