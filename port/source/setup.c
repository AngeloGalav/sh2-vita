#include "setup.h"
#include "controls.h"
#include "events.h"
#include "font.h"
#include "optmenu.h"
#include "opttext.h"
#include "sfx.h"
#include <stdio.h>
#include <string.h>

enum { STEP_CAMERA, STEP_MOVEMENT, STEP_CONTROLS, STEP_N };

static Options* s_live;
static void (*s_apply)(const Options*);
static void (*s_save)(const Options*);
static bool s_on, s_only_controls;
static int s_step, s_sel, s_shown;
static u64 s_open_ms;

static const char* msg(int n, const char* fallback)
{
	const char* m = ev_option_message(n);
	return m && *m ? m : fallback;
}

static u8* field(int step) { return step == STEP_CAMERA ? &s_live->camera : &s_live->control_type; }

// The names and lines of a step's two choices (the Options' explainer says more, optmenu.c).
static void texts(int step, const char* names[2], const char* lines[2])
{
	if (step == STEP_CAMERA) {
		names[0] = opt_text("Original"), names[1] = opt_text("Behind");
		lines[0] = "The PC's own shots, framed for each room.";
		lines[1] = "Follows James. The right stick turns it.";
	} else {
		names[0] = msg(85, "Rotational Style"), names[1] = msg(86, "Directional Style");
		lines[0] = "Left and right turn James. Up walks, down backs away.";
		lines[1] = "Push the way you want James to go.";
	}
}

static void go(int step)
{
	s_step = step;
	if (step != STEP_CONTROLS)
		s_sel = s_shown = *field(step) ? 1 : 0;
}

void setup_open(Options* live, void (*apply)(const Options*), void (*save)(const Options*), bool only_controls)
{
	s_live = live, s_apply = apply, s_save = save;
	s_on = true;
	s_only_controls = only_controls;
	s_open_ms = sys_time() / 1000;
	go(only_controls ? STEP_CONTROLS : STEP_CAMERA);
}

bool setup_active(void) { return s_on; }

static void choose(int v)
{
	if (v == s_shown)
		return;
	s_sel = s_shown = v;
	*field(s_step) = (u8)v;
	if (s_apply)
		s_apply(s_live);
	sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
}

void setup_update(u32 down)
{
	if (!s_on)
		return;
	if (down & PAD_START)
		down |= PAD_CROSS;                   // START chooses, as on the title's menus
	bool controls = s_step == STEP_CONTROLS;
	if (!controls) {
		if (down & (PAD_LEFT | PAD_RIGHT))
			choose(down & PAD_LEFT ? 0 : 1);
		else if (down & (PAD_UP | PAD_DOWN))
			choose(s_sel ^ 1);
	}
	// the Control Type is only the PC camera's, so Behind goes from the camera to the buttons
	bool behind = s_live->camera == 1;
	if (down & PAD_CROSS) {
		sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
		if (!controls) {
			go(s_step == STEP_CAMERA && behind ? STEP_CONTROLS : s_step + 1);
			return;
		}
		s_live->setup = s_live->ctl_seen = 1;
		if (s_apply)
			s_apply(s_live);
		if (s_save)
			s_save(s_live);
		s_on = false;
		return;
	}
	if ((down & PAD_CIRCLE) && s_step > 0 && !s_only_controls) {
		sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
		go(controls && behind ? STEP_CAMERA : s_step - 1);
	}
}

// The buttons as they are bound now (controls.c), as the Options' rows. An action with no button is left out.
typedef struct { int act; const char* name; } Row;
static const Row ROWS[] = {
	{ -1, "Move" }, { ACT_ACTION, "Check, pick up" }, { ACT_AIM, "Aim" }, { ACT_ACTION, "Attack while aiming" },
	{ ACT_RUN, "Run" }, { ACT_TURN180, "Quick turn" }, { ACT_FLASHLIGHT, "Flashlight" }, { ACT_ITEMS, "Items" },
	{ ACT_MAP, "Map" }, { ACT_WEAPON_NEXT, "Next weapon" }, { ACT_PAUSE, "Pause" },
};

static void draw_controls(void)
{
	const u32 full = 0xfefefeffu, soft = 0xa8a8a8ffu;
	int y = 74;
	for (u32 i = 0; i < sizeof ROWS / sizeof *ROWS; i++) {
		u32 k = ROWS[i].act < 0 ? 1 : controls_keys((ControlsAction)ROWS[i].act);
		if (!k)
			continue;
		char name[24];
		const char* key = ROWS[i].act < 0 ? opt_text("Left stick") : controls_key_text(k & -k, name, sizeof name);
		font_text(FONT_BIG, 262, y, opt_text(ROWS[i].name), FONT_RIGHT, soft, soft);
		font_text(FONT_BIG, 292, y, key, FONT_LEFT, full, full);
		y += 28;
	}
	font_text(FONT_SMALL, 256, y + 10, opt_text("Every button can be changed in Control Options."), FONT_CENTER, soft, soft);
}

// On the Options' panel (optmenu.c), with the game's text: the two choices, and what the chosen one does under them
void setup_draw_top(MapDrawFn draw)
{
	if (!s_on || !font_ready())
		return;
	if (s_step == STEP_CONTROLS) {
		optmenu_panel(draw, "Controls");
		draw_controls();
		return;
	}
	optmenu_panel(draw, s_step == STEP_CAMERA ? "Camera" : msg(84, "Control Type"));
	const char *names[2], *lines[2];
	texts(s_step, names, lines);
	for (int i = 0; i < 2; i++) {
		bool on = i == s_sel;
		u32 c = on ? 0xfefefeffu : 0xa8a8a8ffu;
		int y = 170 + 40 * i;
		if (on)
			font_text(FONT_BIG, 258, y + 2, names[i], FONT_CENTER, 0x000000c0u, 0x000000c0u);
		font_text(FONT_BIG, 256, y, names[i], FONT_CENTER, c, c);
	}
	FontFit f;
	font_fit_px(opt_text(lines[s_sel]), 280.0f, 3, false, &f);
	for (int k = 0; k < f.n; k++)
		font_text(FONT_SMALL, 256, 290 + 26 * k, f.line[k], FONT_CENTER, 0xc8c8c8ffu, 0xc8c8c8ffu);
}
