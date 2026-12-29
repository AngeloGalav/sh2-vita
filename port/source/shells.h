#pragma once
#include "vita/gfx.h"
#include "collide.h"

// Spent cartridges (shells.c): James' and Maria's guns throw them, and Eddie drops six as he reloads.

enum { SHELL_HANDGUN = 1, SHELL_SHOTGUN = 2, SHELL_RIFLE = 3, SHELL_REVOLVER = 9 };   // 0x4f0e50's kinds (the grips)

typedef struct {
	bool lamp;                              // James' flashlight is on
	float pos[3], dir[3], cos, range;
	float ambient[3];
} ShellLight;

void shells_clear(void);                    // a new room
// One from the player's gun (0x4f0e50): its grip, its muzzle and the way it points (unit length).
void shells_eject(int kind, const float grip[3], const float muzzle[3], const float aim[3]);
void shells_eddie(const float at[3]);       // 0x4f1200: his revolver's six
void shells_update(const Collision* col, float dt);
void shells_draw(const Mat4* proj, const Mat4* view, const Mat4* reflect, const GfxFog* fog, const ShellLight* l);
