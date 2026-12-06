#ifndef HANDLING_H
#define HANDLING_H
#include "overlay.h"
/* Set by a module that does not want the player leaving his car by choice - a match
 * mode, where bailing mid-race leaves the grid a car down. It blocks the LEAVE-CAR pad
 * only: a forced exit, a cutscene or a level spawn still goes through, which is why it
 * gates the caller rather than ActivatePlayerPedestrian itself. */
extern int gBlockPlayerExit;
/* JERICHO: bail out of a moving car (see handling.c) */
extern int gJerBailOutAtSpeed;
extern int gJerBailRequest;
extern int gJerBailVel[3];
extern int gJerBailPos[3];
extern int gJerCarVel[3];
extern int gJerCarYawRate;
extern int gJerBailDir;
extern int gJerBailYawRate;
extern int gJerBailHalfW;
extern int gJerBailHalfL;
extern int gJerBailCarId;
extern int gJerBailCoast;
extern int gJerCoastCarId;
extern int gJerCoastUntil;

extern int ghost_mode;
extern int playerghost;
extern int playerhitcopsanyway;

extern void InitCarPhysics(CAR_DATA *cp, LONGVECTOR4* startpos, int direction); // 0x0005381C
extern void TempBuildHandlingMatrix(CAR_DATA *cp, int init); // 0x000539E8

extern void FixCarCos(CAR_COSMETICS *carCos, int externalModelNumber); // 0x00056C24

extern void GlobalTimeStep(); // 0x00053C00

extern void SetShadowPoints(CAR_DATA *c0, VECTOR* outpoints); // 0x000551EC

extern void LongQuaternion2Matrix(LONGQUATERNION* qua, MATRIX *m); // 0x000553CC
extern void RebuildCarMatrix(RigidBodyState *st, CAR_DATA *cp); // 0x00056AE4

extern void StepCarPhysics(CAR_DATA *cp); // 0x00056A0C

extern void InitialiseCarHandling(); // 0x00056A6C

extern void CheckCarToCarCollisions(); // 0x000556E0

extern void ProcessCarPad(CAR_DATA *cp, u_int pad, char PadSteer, char use_analogue); // 0x00055A9C

extern void InitSkidding(); // 0x00056CB8
extern void TerminateSkidding(int player_id); // 0x000562AC

extern void CheckCarEffects(CAR_DATA *cp, int player_id); // 0x00056350

extern int GetPlayerId(CAR_DATA *cp); // 0x00056CEC

extern VECTOR gCrumpleLastCollisionPoint;

#endif
