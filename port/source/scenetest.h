#pragma once
#include "vita/sys.h"
#include "map.h"
#include "prog.h"

// The cutscene test (the port's own; Extra Options, Debug, Cutscenes, from the title): a list of the in-engine
// scenes. Choosing one puts the game where its stage program asks for the scene, with the flags, the items
// and the place a playthrough had there (scenetest_data.h, tools/scene_table.py), and the program goes on
// from that step (main.c scene_test_play). Saves are not touched.

typedef struct {
	const char* name;
	int chapter, demo;       // demo: ProgDemo
	ProgPlace at;            // the program, at the step that asks for the scene
	char map[8];             // "": the stage's room at pos
	float pos[3], yaw;
	int glb, weapon;         // ev_glb_crd; the weapon in hand as in a save (0xff none)
	int n_toggles, n_items;
} SceneTest;

int scenetest_count(void);
const SceneTest* scenetest_row(int i);
void scenetest_state(int i, void* ev_state);   // flags and items as ev_state_set takes them

enum { SCT_NONE, SCT_BACK, SCT_PLAY };
int scenetest_update(u32 down);                // the list's input
void scenetest_draw(MapDrawFn draw);           // inside a frame; the caller flushes the text
// The scene chosen last, once: -1 none. movies: with the movies of its sequence.
int scenetest_take(bool* movies);
