#ifndef ALLEYCAT_DRIVE_PRIV_H
#define ALLEYCAT_DRIVE_PRIV_H

/* ------------------------------------------------------------------
 * alleycat_drive_priv.h -- the seams BETWEEN the driving parts.
 *
 * The public face of the driver is alleycat_drive.h (what a behavior calls). This
 * header is for the parts themselves:
 *
 *   alleycat_rand.c      the run RNG
 *   alleycat_car.c       the player's car and what it is doing (speed, slip)
 *   alleycat_plan.c      the occupancy window, the route, the corners, the aim
 *   alleycat_speed.c     how fast the car may go: corner model + learned grip
 *   alleycat_feel.c      the feelers and the traffic probe (short-range senses)
 *   alleycat_pad.c       the pad: steering, throttle, brake, stuck recovery
 *   alleycat_traction.c  what to do about a slide: counter-steer, lift, release
 *   alleycat_roadinfo.c  the road under the car: its limit and its lights
 *   alleycat_drive.c     the per-level reset that wakes all of them
 *
 * Nothing outside the driver should include this.
 * ------------------------------------------------------------------ */

#include "alleycat_internal.h"
#include "alleycat_engine.h"

#define ALLEYCAT_ABS(v)	((v) < 0 ? -(v) : (v))


/* ---- alleycat_steer.c: proportional steering through the engine's analog path ---- */

void AlleycatSteerReset(void);
void AlleycatSteerAnalog(CAR_DATA* car, int pred, int spd, unsigned int* pad);

/* ---- alleycat_speed.c ---- */

/* How far over the corner speed the car must be before the driver brakes rather
 * than merely lifting off (engine speed units). A small margin keeps it from
 * dithering between throttle and brake. */
#define ALLEYCAT_BRAKE_BAND	25

/* The speed the driver may carry through a turn of `turn` game units over `span`
 * world units of plan, `dist` world units away: the grip limit for that radius,
 * backed off by the braking distance to it. topSpeed for a turn too gentle to matter. */
int  AlleycatCornerSpeed(int turn, int span, int dist);

/* The corner/brake model's speed (under the behavior's own cap), for this frame. */
int  AlleycatSpeedTarget(void);

/* 100 when hooked up, falling to 0 as the car slides. */
int  AlleycatGripPct(void);

/* Adapt the grip budget to what this car actually does (see alleycat_speed.c). */
void AlleycatGripLearn(CAR_DATA* car);
void AlleycatSpeedReset(void);

/* ---- alleycat_feel.c ---- */

#define ALLEYCAT_AHEAD_NONE	0x7fffffff

/* The SAFE ZONE the feelers ask the scenery probe for, in world units. */
#define ALLEYCAT_FEEL_RADIUS_SIDE	300	/* the four side feelers */
#define ALLEYCAT_FEEL_RADIUS_NOSE	360	/* the nose probe */

int  AlleycatCarAhead(CAR_DATA* car, long long* dist2Out, int* relOut);
int  AlleycatFeelClear(CAR_DATA* car, int off, int dist, int radius);
int  AlleycatFeelers(CAR_DATA* car, int* frontBlocked);
int  AlleycatRearClear(CAR_DATA* car);
void AlleycatProbeLiftUpdate(CAR_DATA* car);	/* sets gAlleycatProbeLift: probes at the car body's height */
int  AlleycatFeelClearAbeam(CAR_DATA* car, int fwd, int lat, int radius);	/* straight ahead (fwd, - = behind), lat to the right */
int  AlleycatBiasSlew(int want);
void AlleycatFeelReset(void);

/* ---- alleycat_traction.c ---- */

/* The slide correction to add to the steer error (game units, signed like it). */
int  AlleycatSlipSteer(CAR_DATA* car);

/* Take the throttle / brake bits out of `pad` when the car cannot use them. */
void AlleycatTraction(CAR_DATA* car, int spd, unsigned int* pad);

/* ---- alleycat_pad.c ---- */

void AlleycatPadReset(void);

#endif /* ALLEYCAT_DRIVE_PRIV_H */
