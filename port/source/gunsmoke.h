#pragma once
#include "vita/gfx.h"

// The fire and the smoke of a gunshot (gunsmoke.c, 0x4efd70): James', Maria's and Eddie's guns, and the closet scene's.

bool gunsmoke_init(const char* pack_dir);
void gunsmoke_clear(void);                  // a new room
// A shot from at toward dir (any length); grip is the PC's weapon grip (2 shotgun, 3 rifle, else a pistol).
void gunsmoke_shot(int grip, const float at[3], const float dir[3]);
void gunsmoke_update(float dt);
// reflect: the room's mirror, NULL for none (0x543560)
void gunsmoke_draw(const Mat4* proj, const Mat4* view, const Mat4* reflect, const GfxFog* fog);
