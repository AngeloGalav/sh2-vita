#pragma once
#include "vita/gfx.h"

// The outdoor water surfaces: the PC's Effect2 water classes that HH_Effect_Object_AutoPost
// (0x4ca6d0, table 0x8942c8) posts for the room the stage connects into (0x401480 -> 0x4c71b0):
//   class 42 (main 0x4d5210, draw 0x4d45e0)  room 0xe, the lake (glb 4, cd): a 35 x 35 grid of
//              400-unit cells kept round James, opaque
//   class 43 (main 0x4d3c20, draw 0x4d2fe0)  room 3, the forest (glb 1, ca): a fixed 52 x 34 grid
//              of 300-unit cells over the cemetery lake (ca13), blended
// Each frame (30 a second) the class adds up its waves (the Effect2 water common code, 0x4d1120)
// into the grid's heights, shades every vertex from the facet's normal and a fixed light direction,
// fades it to grey 70 between the fog's start and end itself (D3D fog off) and draws one triangle
// strip per row with no texture. Here the vertices are built on those updates and the fade is the
// renderer's linear fog. See PROGRAMS.md "Water".


bool water_init(void);

// What the classes read each frame: the PC room id (bgm_room_id), James' place (0x4ca0f0 reads
// the player's x y z), whether a scripted scene runs (0x934d94 & 0x40) and the game flags they test.
typedef struct {
	int room;
	float player[3];
	bool scene;
	bool flag379, flag618, flag621;
	float light[3];              // the flashlight colour (0x9456b0, the record's SpotCol0)
	bool wish;                   // Born From a Wish
	bool lamp;                   // the flashlight lights the room: where, which way, the cone's cosine, its end
	float lamp_pos[3], lamp_dir[3], lamp_cos, lamp_range;
	float ambient[3];            // 0x945650, the record's Ambient
	float view[3];               // the way the camera looks (0x9464f0; its sign does not matter)
} WaterInput;

// A change of room drops the instance and posts the new room's class, as the connect does.
void water_update(const WaterInput* in, float dt);
void water_reset(void);              // a new game, a load: nothing carries over

// After the opaque scene and the characters. fog_start / fog_end are the room's D3D fog distances
// (0x1f61a70 / 0x1f61a74). The PC draws the water with D3D fog off and fades it itself; this sets a
// fog of its own.
void water_draw(const Mat4* proj, const Mat4* view, float fog_start, float fog_end);
bool water_active(void);
// The labyrinth's lower rooms, with the option Water Effects on Simple or a pack without the textures: a still
// surface over the PC's areas of its water (the port's own, water.c)
void water_indoor_draw(const Mat4* proj, const Mat4* view, int room, const GfxFog* fog);

// ---- the water inside (water_in.c): classes 27 and 29 to 41
bool water_in_init(const char* pack_dir);
void water_in_full(bool on);                 // Options, Water Effects: Original
void water_in_update(const WaterInput* in, float dt);   // its flags too (the flooded elevator waits for 502)
void water_in_reset(void);
void water_in_step(const float pos[3]);      // James' foot comes down (0x4c7780): a wave
void water_in_draw(const Mat4* proj, const Mat4* view, const GfxFog* fog);
const char* water_in_status(void);           // debug HUD line, NULL outside its rooms
bool water_in_plain(void);                   // the still surface is drawn in its place
const char* water_status(void);      // debug HUD line
