/*
 * alleycat_car.c -- the player's own car, and what it is actually DOING (speed,
 * heading change, slip). See alleycat_drive.h.
 */

#include "alleycat_internal.h"
#include "alleycat_engine.h"

CAR_DATA* AlleycatOwnCar(void)
{
	int id = player[0].playerCarId;

	if (id < 0 || id >= MAX_CARS)
		return NULL;

	return &car_data[id];
}

ALLEYCAT_CARSTATE AlleycatReadCar(CAR_DATA* car)
{
	ALLEYCAT_CARSTATE s;
	int vx, vz, vdir;

	s.speed = car->hd.wheel_speed;
	s.dir = car->hd.direction;
	s.yawRate = car->st.n.angularVelocity[1];
	s.yaw = 0;
	s.slip = 0;

	/* the ACTUAL heading change since last frame, in the same game units as the
	 * heading error - the raw angular velocity is in engine fixed-point and the
	 * two are not directly comparable, so derive the yaw this way instead. This
	 * is what the predictive steering leads by. */
	if (gAlleycat.prevDir >= 0)
	{
		s.yaw = ((s.dir - gAlleycat.prevDir + 2048) & 0xfff) - 2048;

		if (s.yaw > 256) s.yaw = 256;
		if (s.yaw < -256) s.yaw = -256;
	}

	gAlleycat.prevDir = s.dir;

	/* st.n.fposition is where<<4, so linearVelocity lives in that same <<4
	 * frame; the ANGLE between it and the heading is scale-independent, which
	 * is all we read it for. A slip near 0 means the car is hooked up; a large
	 * slip means the body is not pointing where it is going - a slide. */
	vx = car->st.n.linearVelocity[0];
	vz = car->st.n.linearVelocity[2];

	if (vx != 0 || vz != 0)
	{
		vdir = ratan2(vx, vz) & 0xfff;
		s.slip = ((vdir - s.dir + 2048) & 0xfff) - 2048;
	}

	return s;
}
