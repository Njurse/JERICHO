/*
 * alleycat_rand.c -- the run RNG. See alleycat_drive.h.
 */

#include "drive/alleycat_drive.h"

static unsigned int sRng = 0x12345678u;

void AlleycatRandSeed(unsigned int s)
{
	sRng = s ? s : 0x12345678u;
}

unsigned int AlleycatRand(void)
{
	sRng = sRng * 1664525u + 1013904223u;
	return sRng >> 16;
}
