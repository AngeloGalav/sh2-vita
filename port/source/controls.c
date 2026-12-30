// Button layouts and remapping (see controls.h and port/CONTROLS.md).
#include "controls.h"
#include "events.h"
#include "opttext.h"
#include <string.h>
#include "sfx.h"
#include "font.h"

#define BINDABLE (PAD_CROSS | PAD_CIRCLE | PAD_TRIANGLE | PAD_SQUARE | PAD_L | PAD_R | PAD_SELECT | PAD_UP | \
                  PAD_DOWN | PAD_LEFT | PAD_RIGHT | PAD_RS_UP | PAD_RS_DOWN | PAD_RS_LEFT | \
                  PAD_RS_RIGHT)

// The actions the menu lists, in its order (pause and cancel stay on START and B)
static const ControlsAction MENU_ACTS[] = {
	ACT_ACTION, ACT_RUN, ACT_AIM, ACT_TURN180, ACT_FLASHLIGHT, ACT_ITEMS, ACT_LOOK, ACT_WEAPON_NEXT,
	ACT_HEAL, ACT_MAP, ACT_STRAFE_LEFT, ACT_STRAFE_RIGHT, ACT_TARGET_LEFT, ACT_TARGET_RIGHT,
};
#define N_MENU_ACTS ((int)(sizeof MENU_ACTS / sizeof MENU_ACTS[0]))

static struct {
	char path[96];
	u32 user[ACT_COUNT];        // the player's bindings, where set
	bool set[ACT_COUNT];
	int sel;
	bool capture;               // waiting for the button to bind
} C;

// As sh3-vita's (github.com/AngeloGalav/sh3-vita): the left stick and the D-Pad move James, the right
// stick the camera (targets while aiming). Cross acts, Square runs (guards with R held), Triangle the
// map, Circle the flashlight (and back in menus), START the items, SELECT the pause menu, R aims, L
// puts the camera behind James. The touch pads are not read. Strafing (both sides together turn him
// round, 0x54b290), the next weapon, quick heal and quick turn have no button until the player binds one
// (a D-Pad direction bound to an action no longer moves James).
u32 controls_default(ControlsAction act)
{
	switch (act) {
	case ACT_RUN: return PAD_SQUARE;
	case ACT_ACTION: return PAD_CROSS;
	case ACT_AIM: return PAD_R;
	case ACT_LOOK: return PAD_L;
	case ACT_FLASHLIGHT: return PAD_CIRCLE;
	case ACT_ITEMS: return PAD_START;
	case ACT_MAP: return PAD_TRIANGLE;
	case ACT_PAUSE: return PAD_SELECT;
	case ACT_TARGET_LEFT: return PAD_RS_LEFT;   // 0x54f100, two keys on the PC
	case ACT_TARGET_RIGHT: return PAD_RS_RIGHT;
	case ACT_CANCEL: return PAD_CIRCLE;
	default: return 0;
	}
}

const char* controls_name(ControlsAction act)
{
	static const char* const names[ACT_COUNT] = { "Run", "Action", "Aim", "Next weapon", "Flashlight", "Items",
	                                               "Look", "Quick turn", "Strafe left", "Strafe right", "Map",
	                                               "Target left", "Target right", "Quick heal", "Pause",
	                                               "Cancel" };
	return act < ACT_COUNT ? names[act] : "";
}

// The action's name on the screen: the PC's own on its Control Options (0x467440 draws 134..151)
static const char* label(ControlsAction act)
{
	static const u8 MSG[ACT_COUNT] = { 139, 136, 145, 146, 142, 141, 140, 0, 112, 113, 143, 134, 135, 144, 138, 137 };
	const char* m = MSG[act] ? ev_option_message(MSG[act]) : NULL;
	return m && *m ? m : opt_text(act == ACT_TURN180 ? "Quick turn:" : controls_name(act));
}

u32 controls_keys(ControlsAction act)
{
	if (C.set[act])
		return C.user[act];
	// a button the player bound to another action is that action's alone (the defaults moved on
	// 2026-10-31, so an older binding can sit on a new default)
	u32 k = controls_default(act);
	for (int a = 0; a < ACT_COUNT && k; a++)
		if (a != (int)act && C.set[a])
			k &= ~C.user[a];
	return k;
}

u32 controls_bound(void)
{
	u32 k = 0;
	for (int a = 0; a < ACT_COUNT; a++)
		k |= controls_keys((ControlsAction)a);
	return k;
}

void controls_init(const char* dir)
{
	snprintf(C.path, sizeof C.path, "%s/controls.txt", dir);
	FILE* f = sys_open(C.path, "r");
	if (!f)
		return;
	char lay[8], act[24];
	unsigned keys;
	char line[96];
	while (fgets(line, sizeof line, f)) {
		if (line[0] == '#' || sscanf(line, "%7s %23s %x", lay, act, &keys) != 3)
			continue;                // save()'s first line is a comment
		if (strcmp(lay, "new"))
			continue;                // files hold "new" and "old" sets from before; the Vita's is "new"
		for (int a = 0; a < ACT_COUNT; a++) {
			char name[24];
			snprintf(name, sizeof name, "%s", controls_name((ControlsAction)a));
			for (char* p = name; *p; p++)
				if (*p == ' ') *p = '_';
			// a file from before 2026-12-29 can hold the rear touch pad: that action is back at its default
			if (!strcmp(name, act) && (!keys || (keys & BINDABLE))) {
				C.user[a] = keys & BINDABLE;
				C.set[a] = true;
			}
		}
	}
	fclose(f);
}

static void save(void)
{
	FILE* f = sys_open(C.path, "w");
	if (!f)
		return;
	fprintf(f, "# action keys (sys.h KEY_* bits); written by the Buttons page\n");
	for (int a = 0; a < ACT_COUNT; a++) {
		if (!C.set[a])
			continue;
		char name[24];
		snprintf(name, sizeof name, "%s", controls_name((ControlsAction)a));
		for (char* p = name; *p; p++)
			if (*p == ' ') *p = '_';
		fprintf(f, "new %s %lx\n", name, (unsigned long)C.user[a]);
	}
	fclose(f);
}

void controls_game(u32 down, u32 held, u32* gdown, u32* gheld)
{
	static const struct { ControlsAction act; u32 bit; } MAP[] = {
		{ ACT_ACTION, PAD_CROSS }, { ACT_RUN, PAD_CIRCLE }, { ACT_AIM, PAD_R }, { ACT_WEAPON_NEXT, PAD_L },
		{ ACT_FLASHLIGHT, PAD_TRIANGLE }, { ACT_ITEMS, PAD_SQUARE }, { ACT_LOOK, GK_LOOK }, { ACT_TURN180, GK_TURN180 },
		{ ACT_STRAFE_LEFT, GK_STRAFE_L }, { ACT_STRAFE_RIGHT, GK_STRAFE_R }, { ACT_MAP, GK_MAP },
		{ ACT_TARGET_LEFT, GK_TARGET_L }, { ACT_TARGET_RIGHT, GK_TARGET_R }, { ACT_HEAL, GK_HEAL },
	};
	u32 d = 0, h = 0;
	for (unsigned i = 0; i < sizeof MAP / sizeof MAP[0]; i++) {
		u32 k = controls_keys(MAP[i].act);
		if (down & k) d |= MAP[i].bit;
		if (held & k) h |= MAP[i].bit;
	}
	d |= down & (PAD_START | PAD_SELECT);
	h |= held & (PAD_START | PAD_SELECT);
	*gdown = d;
	*gheld = h;
}


static const char* key_names(u32 k, char* out, size_t n)
{
	static const struct { u32 bit; const char* name; } K[] = {
		{ PAD_CROSS, "Cross" }, { PAD_CIRCLE, "Circle" }, { PAD_TRIANGLE, "Triangle" }, { PAD_SQUARE, "Square" }, { PAD_L, "L" },
		{ PAD_R, "R" }, { PAD_START, "START" },
		{ PAD_SELECT, "SELECT" },
		{ PAD_UP, "Up" }, { PAD_DOWN, "Down" }, { PAD_LEFT, "Left" }, { PAD_RIGHT, "Right" },
		{ PAD_RS_UP, "R-Stick up" }, { PAD_RS_DOWN, "R-Stick down" }, { PAD_RS_LEFT, "R-Stick left" },
		{ PAD_RS_RIGHT, "R-Stick right" },
	};
	size_t len = 0;
	out[0] = 0;
	for (unsigned i = 0; i < sizeof K / sizeof K[0]; i++)
		if (k & K[i].bit)
			len += snprintf(out + len, len < n ? n - len : 0, "%s%s", len ? " / " : "", opt_text(K[i].name));
	if (!len)
		snprintf(out, n, "-");
	return out;
}

const char* controls_key_text(u32 k, char* out, size_t n) { return key_names(k, out, n); }

// ---------------------------------------------------------------- the Buttons page

void controls_menu_open(void)
{
	C.sel = 0;
	C.capture = false;
}

static void bind_key(ControlsAction act, u32 key)
{
	// a button does one thing: take it off the action that had it
	for (int a = 0; a < ACT_COUNT; a++) {
		if (a == (int)act || !(controls_keys((ControlsAction)a) & key))
			continue;
		C.user[a] = controls_keys((ControlsAction)a) & ~key;
		C.set[a] = true;
	}
	C.user[act] = key;
	C.set[act] = true;
	save();
}

bool controls_capturing(void) { return C.capture; }

bool controls_menu_update(u32 down)
{
	int n = N_MENU_ACTS + 2;          // the actions, "Defaults", "Back"
	if (C.capture) {
		if (down & PAD_START) {
			C.capture = false;
			sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
		} else if (down & BINDABLE) {
			u32 k = down & BINDABLE;
			k &= -k;                    // the lowest bit if several went down at once
			bind_key(MENU_ACTS[C.sel], k);
			C.capture = false;
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
		}
		return true;
	}
	if ((down & (PAD_CIRCLE | PAD_START)) || ((down & PAD_CROSS) && C.sel == n - 1)) {
		sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
		return false;
	}
	if (down & (PAD_UP | PAD_DOWN)) {
		C.sel = (C.sel + (down & PAD_DOWN ? 1 : n - 1)) % n;
		sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
	}
	if (down & PAD_CROSS) {
		if (C.sel < N_MENU_ACTS) {
			C.capture = true;
		} else {
			memset(C.set, 0, sizeof C.set);     // Defaults
			save();
		}
		sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
	}
	if ((down & PAD_SQUARE) && C.sel < N_MENU_ACTS) {
		C.set[MENU_ACTS[C.sel]] = false;      // this action back to its default
		save();
		sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
	}
	return true;
}

// One screen: the page as the options' rows (optmenu.c draw_pc), the action left of the middle and
// its buttons right of it, in the small font for its sixteen rows
void controls_menu_draw_pc(void)
{
	const u32 full = 0xfefefeffu, soft = 0xa8a8a8ffu;
	for (int i = 0; i < N_MENU_ACTS + 2; i++) {
		char k[32] = "";
		const char* m = i < N_MENU_ACTS ? NULL : ev_option_message(i == N_MENU_ACTS ? 152 : 164);     // Reset, Back
		const char* name = i < N_MENU_ACTS ? label(MENU_ACTS[i]) : m && *m ? m : i == N_MENU_ACTS ? "Reset" : "Back";
		if (i < N_MENU_ACTS) {
			if (C.capture && i == C.sel)
				snprintf(k, sizeof k, "%s", opt_text("Press a button"));
			else
				key_names(controls_keys(MENU_ACTS[i]), k, sizeof k);
		}
		u32 c = i == C.sel ? full : soft;
		int y = 84 + 20 * i, d = i == C.sel ? 2 : 0;     // inside the options' panel
		font_text(FONT_SMALL, 0xf0 - d, y - d, name, FONT_RIGHT, c, c);
		font_text(FONT_SMALL, 0x10e - d, y - d, k, FONT_LEFT, c, c);
	}
}
