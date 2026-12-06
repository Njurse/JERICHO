#ifndef PEDHACKS_ANIM_H
#define PEDHACKS_ANIM_H

/* pedhacks/anim - a clip player for the player ped. Clips are plain JSON files
 * (JERICHO/MODS/pedhacks/anims/*.json, schema in docs/ANIM_CLIPS.md) that overwrite the
 * stock animation's bone rotations through the JER_EVENT_PED_POSE hook. No lump packer,
 * no engine animation table involved. Separate from the ragdoll: the ragdoll wins. */

#include "jericho.h"
#include "jer_pause_menu.h"

#ifdef __cplusplus
extern "C" {
#endif

/* the "Anim clips" pause submenu (added under Ragdoll) */
extern const JER_PAUSE_MENU kAnimClipsMenu;

void anim_register(JERICHO_CONTEXT* ctx);

/* control from other modules / the companion */
int anim_clip_count(void);
int anim_play(const char* name, int loop, int speedPct);	/* 1 = started */
void anim_stop(void);
int anim_is_playing(void);

#ifdef __cplusplus
}
#endif

#endif
