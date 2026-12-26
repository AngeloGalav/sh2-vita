#pragma once
#include "vita/gfx.h"
#include "stageenv.h"

// Character lighting as on the PC: the light list FUN_00508a90 builds from the room's DrawEnvData
// record (PS2 Chacter_Draw/light_n.c: parallels, spots, points, fake points and fake spots), the
// per-character choice of the strongest point and spot lights (0x50ce10, 0x5091c0) and the
// character vertex shader's formula (0x8a2ed8): lights x material diffuse (0.7) + ambient
// (2.1 x Ambient + 0.3 x flashlight level) x material ambient (0.3), at most 1.
// Data: pack/chrlight.txt from tools/sh2conv/lighting.py. See LIGHTING.md section 10.

typedef struct {
	bool on;                     // dark room with the flashlight switched on, or a room's own spot
	bool room;                   // the spot is the room's (main.c room_spot): it lights James too
	float pos[3], dir[3];        // world space (Y down)
	float start, end, cone;      // the record's flashlight decay and half angle
} ChrFlash;

// The record lights of a room ("ap38", variant as for lighting.txt).
void chrlight_load(const char* pack_dir, const char* map, const char* variant);
// 0x59c090 (stage 7's code): how many of the record's point lights are on, until the next chrlight_load
// (all of them after it).
void chrlight_points(int n);
// The stage's lights for the frame (stageenv.c), NULL for none.
void chrlight_stage(const StageLights* l);
// Before drawing characters: view matrix, the record Ambient (rgb), the flashlight level
// (0x8a2ba8), the brightness factor and the flashlight.
void chrlight_begin(const Mat4* view, const float ambient[3], float level, float bright, const ChrFlash* fl);
// A cutscene script's own lights (demo.c), added to the room's: up to three points (0x47af00), and a spot that
// takes the flashlight's place (0x47e100). Its parallel lights go in as the stage's (StageLights).
typedef struct {
	int n;
	struct { float pos[3], col[3], start, end; } pt[3];
	bool spot, on_james;                                    // on_james: it lights him too, his lamp does not
	float spos[3], sdir[3], scol[3], sstart, send, scos;    // scos: the cosine of the half angle
} SceneLights;
// This frame's, NULL for none. dark: the room is.
void chrlight_scene(const SceneLights* l, bool dark);
// The light of a gunshot (combat_shot_light, 0 for none) and the way James faces, for the characters drawn
// from the next chrlight_begin on.
void chrlight_shot(float light, const float facing[3]);
// Before each character's chr_draw: its root position. James' own flashlight reaches
// him as a weak light from the front only (0x508060).
void chrlight_at(const float pos[3], bool james);
// Port only (no PC counterpart): after chrlight_at, one more point light for that character, with
// the PC's falloff from start to end.
void chrlight_add_point(const float pos[3], const float col[3], float start, float end);
// After the characters.
void chrlight_end(void);
// Scales the ambient of the next characters (demo.c's EnemyRevealLighting factor), 1 = normal.
void chrlight_ambient_scale(float k);
const char* chrlight_status(void);
// 0x507e00 for a model at pos in the room loaded now: the strongest point or spot light it would be
// drawn with (0x50ccb0 picks by 0x50c3d0's influence at the radius 800 every model gets, 0x8a2ccc)
// is over 0.1 (0x8a2b60). EventCheckLookLine (0x48e520) asks it for items in a dark room while the
// flashlight is off.
bool chrlight_lit(const float pos[3]);
