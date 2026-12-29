#pragma once
#include "vita/gfx.h"

// Models a stage places in its rooms (the PC's mdl_list) that the port draws: so far the hotel
// lobby's music box (stage 40, model kind 0x524, data/chr/item/org.mdl converted by chr.py to
// pack/chr/item/org.s3c) with its cylinder and figures turning while it plays (0x57b5c0).

void stagemdl_update(int stage);                     // sets up or frees the stage's models (stagemdl_draw does)
// A door's read ahead (main.c warp_prefetch): asks the reader thread for the models placed within
// range of where James arrives.
void stagemdl_prefetch(int stage, float x, float z, void (*want)(const char* path));
// The room load, behind the fade: loads the models in range of James there, from what the read
// ahead brought, so none has to load in a frame of play.
void stagemdl_preload(int stage, float x, float z);
// An item's placed model near James: its height; and it goes, while the program taking it still runs.
bool stagemdl_item_y(int item, float* y);
void stagemdl_item_taken(int item);
bool stagemdl_place(int kind, float pos[3]);    // where the stage's model of a kind stands, false while it does not show
// What James' head turns to besides enemies (0x542300): the 0x7xx models lying about (pickups, keys, coins)
// from 600 over his chest to 1000 under it, and the people the stage's code placed. y is his feet.
int stagemdl_look_points(float (*out)[3], int max, float y);
void stagemdl_draw(const Mat4* view);
// 0x57b5c0 FUN(1, 15.0): one frame of the tune that opens the box (the right order); seconds is
// the time since it started, or < 0 to put the parts back.
void stagemdl_music_box(float seconds);
// A frame of its program (0x57c470), scene or not: the time goes on and the crank turns, wound up while the
// program plays the box.
void stagemdl_music_box_tick(float dt, bool wound);
// Stage code turning a placed model (the cube in the labyrinth, 0x582bd0): the angles are added to
// the place's turn of every model of that kind, until set again (0, 0, 0 puts it back).
void stagemdl_lift(int kind, int idx, float dy);   // the idx-th place of the kind, dy lower
void stagemdl_sway(int kind, int idx, float rx, float rz, bool hide);   // the idx-th place swings by its top, or is not drawn
void stagemdl_turn(int kind, float rx, float ry, float rz);
// Stage code moving one bone of a placed model (the labyrinth lift's gates, 0x5831aa): the offset is
// added to the bone's own place, until set again.
void stagemdl_bone_move(int kind, int bone, float dx, float dy, float dz);
