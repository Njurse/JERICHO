#ifndef ALLEYCAT_ENGINE_H
#define ALLEYCAT_ENGINE_H

/* ------------------------------------------------------------------
 * alleycat_engine.h -- the engine headers the driving parts read.
 *
 * One list, so a part that needs "the car, the pad, the map and the road" says
 * so by including this once instead of copying eleven #includes (and drifting).
 * Only the engine-side parts include it: the PURE library (alleycat_map /
 * alleycat_mapgrid / alleycat_star / alleycat_local) must never see the engine.
 * ------------------------------------------------------------------ */

#include "pad.h"		/* CAR_PAD_* */
#include "players.h"
#include "cars.h"
#include "dr2math.h"	/* ratan2, RSIN, RCOS */
#include "objcoll.h"	/* CellEmpty: the engine's own scenery test, for the feelers */
#include "dr2roads.h"	/* MapHeight, JerRoadInfoAt */
#include "map.h"		/* units_across_halved: the level's bounds */
#include "cell.h"		/* Get*PackedCop, CELL_ITERATOR */
#include "models.h"		/* modelpointers */
#include "draw.h"		/* matrixtable */
#include "civ_ai.h"		/* speedLimits, junctionLightsPhase: the road limit and the lights */

#include <math.h>

#endif /* ALLEYCAT_ENGINE_H */
