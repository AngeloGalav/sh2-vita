#pragma once
#include "vita/gfx.h"

// The PC's lens flare (Advanced Options "Lens Flare", 0xa36000, on by default as 0x4f6ae0 sets it):
// a glow, a ring, streaks and ghosts round a lamp that faces the camera in a dark room. The lamp is
// James' flashlight, or the room record's own spot where one is on (room 205 until the flashlight
// lying on the mannequin is taken). lensflare.c has the PC's code; the sprites are
// pack/effect/lensflare.t3x (tools/sh2conv/ui.py write_lens_flare).

// Nothing drawn lies between a and b, the PC's depth-buffer test (0x511170).
typedef bool (*LensFlareClearFn)(const float a[3], const float b[3]);

enum { LF_NONE, LF_ROOM, LF_JAMES };

bool lensflare_init(const char* pack_dir, LensFlareClearFn clear);   // false: no texture
// This frame's lamp, before lensflare_draw: LF_ROOM the record's spot (place +0xd0, aim +0xe0),
// LF_JAMES his flashlight's lamp (0x533960), LF_NONE none (the option off, a lit room, a scene, the
// flashlight off: 0x511b80 clears the flare). bright: the flashlight colour (gFlashlightBrightness,
// 0x9456b0).
void lensflare_light(int kind, const float pos[3], const float dir[3], float bright);
// The point the seen test looks at, false without a lamp.
bool lensflare_lamp(float p[3]);
// Last of the scene (dt 0 while paused). view: the camera's;
// scr_z: its projection distance in 448-line units (gCameraFOV).
void lensflare_draw(const Mat4* proj, const Mat4* view, float scr_z, float dt);
const char* lensflare_status(void);      // a line for the frame dumps
