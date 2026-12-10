#ifndef PEDHACKS_DUALSTICK_H
#define PEDHACKS_DUALSTICK_H

/* pedhacks/dualstick - dual analog on-foot controls for the player ped.
 *
 *   left stick   moves the ped relative to the camera (always run-forward,
 *                analog speed), D-pad / keyboard arrows get the same remap
 *   right stick  orbits the on-foot camera (yaw) and tilts it (pitch)
 *   mouse        optional: the same orbit / tilt, 1:1 per count
 *
 * On foot only: nothing here runs while the player is in a car, and the
 * driving code is never touched. Off by default; toggled on the pause menu
 * (JERICHO Addons -> Dual analog) and saved as pedhacks:dualstick_enabled.
 *
 * Input claimed: the two sticks, the D-pad and (optionally) the mouse. The
 * shoulder buttons are left alone (the ragdoll toggle / push controls use
 * R1, R2, L1, L2); a weapon module that wants them strips them itself.
 *
 * A weapon module (d2pl) drives it through the small API below: it can force
 * the controls on, and while the player is aiming the movement turns into a
 * shooter's: the look slows down and holds, the body turns in place to face
 * the aim, and pulling back backpedals instead of turning round. */

#include "jericho.h"

#ifdef __cplusplus
extern "C" {
#endif

void dualstick_register(JERICHO_CONTEXT* ctx);

/* 1 when the controls are active (the pause-menu setting OR a module asked) */
int dualstick_enabled(void);

/* 1 while the left stick / D-pad is driving the ped this frame */
int dualstick_moving(void);

/* the camera's facing, 0..4095 (the frame the movement is relative to) */
int dualstick_view_heading(void);

/* camera tilt added to camera_angle.vx (negative = up), 0 when level */
int dualstick_look_pitch(void);

/* Not persisted. Bits of DUALSTICK_REQ_*: ask for the controls to be on
 * regardless of the pause-menu setting (a module that needs them), and for
 * the mouse look. 0 withdraws the request. */
#define DUALSTICK_REQ_ENABLE	1
#define DUALSTICK_REQ_MOUSE		2
void dualstick_require(int flags);

/* While held, the right stick no longer moves the camera so the shot does not
 * drift. Cleared on level start. (Aiming holds the orbit by itself; this is
 * for a module that wants the hold without the aim behaviours.) */
void dualstick_set_look_hold(int hold);

/* Aim mode (see above). The caller sets it every frame it wants it. */
void dualstick_set_aiming(int aiming);
int dualstick_aiming(void);

/* Whether pulling the stick back while aiming backpedals (the run clip played
 * in reverse, facing the view). The cone is the half-angle in 4096-per-turn
 * units, measured from straight back. */
void dualstick_set_backpedal(int allowed, int coneHalfAngle);
int dualstick_backing_up(void);

/* The module owns the camera transform (a custom aim camera): dualstick then
 * still gathers the look input and the view heading but does not write the
 * camera itself; call dualstick_apply_orbit(args) for the free-look spherical
 * orbit, or read dualstick_look_pitch() and apply it yourself. */
void dualstick_set_camera_external(int external);

/* Apply dualstick's spherical third-person orbit placement and pitch to a
 * JER_ARGS_CAMERA struct (safe to call from an external camera owner such as
 * d2pl before blending into its over-the-shoulder aim framing). Returns 1 if
 * applied. */
int dualstick_apply_orbit(void* cameraArgs);

/* Vertical look limit each way (default 600, ~53 degrees). */
void dualstick_set_pitch_limit(int units);

#ifdef __cplusplus
}
#endif

#endif
