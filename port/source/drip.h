#pragma once
#include "vita/gfx.h"
#include "collide.h"

// The water that falls from the ceilings and the sky (drip.c, 0x4ee510, 0x4ee060).

void drip_room(int room, bool courtyard);   // a new room; courtyard: it already rains in room 0x49 (flag 216)
void drip_fall(bool on);                    // 0x4ee470: the endings' water, until 0x4ed6f0 takes it away
void drip_add(void);                        // 0x58c040: the courtyard's rain grows
bool drip_sounds(void);                     // the room has the sound 0x427b
// Moves the drops by dt and draws them. eye: the camera; james, lamp: his place and his flashlight's way, lamp NULL
// while it is off.
void drip_draw(const Mat4* proj, const Mat4* view, const float eye[3], const float james[3], const float* lamp,
               const Collision* col, float dt);
