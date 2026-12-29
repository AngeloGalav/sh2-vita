#pragma once
#include "vita/sys.h"
#include <stdbool.h>

// Buttons and remapping (port/CONTROLS.md). The player's actions (run, aim, quick turn ...) are bound
// to buttons, which the Options' Buttons page changes.
//
// Menus keep reading the buttons themselves (PAD_CROSS, Cross, confirms, PAD_CIRCLE, Circle, goes back, the
// D-Pad moves); only the game while James is free goes through here. controls_game() turns the
// buttons into "game keys", the KEY_* bits the game code tests:
//   PAD_CROSS action, PAD_CIRCLE run, PAD_R aim, PAD_L next weapon, PAD_TRIANGLE flashlight, PAD_SQUARE items,
//   GK_LOOK, GK_TURN180, GK_STRAFE_L, GK_STRAFE_R, GK_MAP, GK_TARGET_L, GK_TARGET_R, GK_HEAL. The
//   game keys are actions, not buttons: PAD_R is aim whichever button the player holds for it.

typedef enum {
	ACT_RUN,            // hold
	ACT_ACTION,         // check, open, pick up, attack (with One button, or while aiming), next message
	ACT_AIM,            // hold: ready the weapon
	ACT_WEAPON_NEXT,
	ACT_FLASHLIGHT,
	ACT_ITEMS,
	ACT_LOOK,           // hold: look ahead / search view (the PC's view key)
	ACT_TURN180,        // quick turn
	ACT_STRAFE_LEFT,
	ACT_STRAFE_RIGHT,
	ACT_MAP,
	ACT_TARGET_LEFT,    // while aiming: the next enemy to the left / right (0x54f100)
	ACT_TARGET_RIGHT,
	ACT_HEAL,           // the smallest healing item James has (port-only, main.c quick_heal)
	ACT_PAUSE,
	ACT_CANCEL,
	ACT_COUNT
} ControlsAction;

#define GK_LOOK     (1u << 14)     // no button of the console has these two bits
#define GK_TURN180  (1u << 15)
#define GK_STRAFE_L PAD_RS_LEFT
#define GK_STRAFE_R PAD_RS_RIGHT
#define GK_MAP      PAD_RS_UP
#define GK_TARGET_L PAD_LEFT
#define GK_TARGET_R PAD_RIGHT
#define GK_HEAL     PAD_UP

// Reads <dir>/controls.txt (the player's own bindings, if any).
void controls_init(const char* dir);
// The default buttons of an action (several bits: any of them works).
u32 controls_default(ControlsAction act);
// The buttons bound now (the player's or the default).
u32 controls_keys(ControlsAction act);
// Every button bound to an action.
u32 controls_bound(void);
const char* controls_name(ControlsAction act);
void controls_menu_draw_pc(void);        // the Vita's Buttons page on the game screen

// Once per frame with the raw buttons: game keys.
void controls_game(u32 down, u32 held, u32* gdown, u32* gheld);

// The Options' Buttons page. controls_menu_update returns false once it is closed.
void controls_menu_open(void);
bool controls_menu_update(u32 down);
// The Buttons page waits for the key to bind (main.c leaves the keys as they are meanwhile).
bool controls_capturing(void);
// The buttons in k as text ("Cross", "L / Up"), "-" when there are none.
const char* controls_key_text(u32 k, char* out, size_t n);
