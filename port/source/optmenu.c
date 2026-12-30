#include "optmenu.h"
#include "controls.h"
#include "events.h"
#include "font.h"
#include "opttext.h"
#include "scenetest.h"
#include "sfx.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The PC's pages (gOptionsPage 2 with 0x944201 0 and 1, and 7), the port's lists behind the Extra Options row,
// and the screens of another kind a row opens.
enum { PG_OPTIONS, PG_GAME, PG_ADV, PG_VITA, PG_DEBUG, PG_SPEED, PG_LISTS, PG_BRIGHT = PG_LISTS, PG_BUTTONS, PG_SCENES, PG_N };
static const u8 PARENT[PG_N] = { [PG_DEBUG] = PG_VITA, [PG_SPEED] = PG_DEBUG, [PG_BRIGHT] = PG_ADV, [PG_SCENES] = PG_DEBUG };
enum { ST_OFF, ST_MENU, ST_ASK };
enum { K_LIST, K_BAR, K_PAGE, K_TIMES };

// A setting: where it is, its field and values, and what the screen says about it. Text the
// port writes may name the bound buttons with {AIM}, {RUN}, {ACT} and {LOOK} (expand).
typedef struct {
	int page, kind;                  // the list it is on
	int label;                       // option.msg number of the name, -1: name
	const char* name;
	size_t off;                      // the field (rows with get and set stand for two)
	int lo, hi;
	const short* names;              // option.msg numbers of the values lo..hi, -1: texts[i]
	const char* const* texts;        // the port's names of the values
	int (*get)(const Options*);
	void (*set)(Options*, int);
	int opens;                       // K_PAGE: the PG_* it opens
	int help;                        // option.msg number of the line at the bottom, 0: what
	const char* what;                // what the setting does
	bool (*dim)(const Options*);     // another setting overrides it now
	bool (*shown)(void);
} Setting;

#define MAX_ROWS 16
#define PC_ROWS 11               // on the screen at once

static Options* s_live;
static Options s_old;            // as they were when the screen opened
static OptHost s_host;
static Options s_snap[PG_LISTS]; // as they were when each page was entered
static int s_state = ST_OFF, s_page, s_sel, s_first, s_yes = 1;
static const Setting* s_rows[MAX_ROWS];
static int s_n;

static const char* msg(int n, const char* fallback)
{
	const char* m = ev_option_message(n);
	return m && *m ? m : fallback;
}

// ---------------------------------------------------------------- settings file

// The console's language, or English when the pack lacks it
static u8 system_language(void)
{
	int lang = ev_system_language();
	return (u8)(ev_language_available(lang) ? lang : 1);
}

void opt_defaults(Options* o)
{
	memset(o, 0, sizeof *o);
	o->subtitles = 1;
	o->speaker = 1;
	o->bgm = o->se = 12;
	o->bright = 3;
	o->shadows = o->fog = 1;
	o->lens_flare = 1;           // 0x4f6ae0
	o->shot_light = 1;
	o->bullet = 1;
	o->ps2_flash = o->noise_ps2 = o->ps2_camera = o->cutscene_fov = 1;
	o->water = 1;
	o->fog_size = 1;             // a third each way (c3d_gl.c half_fog_begin)
	o->shadow_q = 2;             // the Enhanced Edition's soft shadows (c3d_gl.c gfx_soft_shadow)
	o->dbg_cone = 3;             // shadows inside 95 % of the beam's cone (shadow.c beam_clip)
	o->dbg_watch = 1;            // a freeze writes stall.txt (perf.c)
	o->dbg_guard = 1;            // the mixer leaves out a sound buffer added twice (snd.c)
	o->filters = 1;
	o->hold_stomp = o->swap_attack = 1;
	o->control_type = 1;         // Directional Style: the stick points where James goes
	o->view = 0;                 // View Control Normal, the PC's default (0x4f6ae0): held, not switched on
	o->inf_stamina = 1;
	o->lang = system_language();   // 0x4f6cc0 when there is no language.ini
}

typedef struct { const char* key; size_t off; u8 lo, hi; } Key;
#define K(name, field, lo, hi) { name, offsetof(Options, field), lo, hi }
static const Key s_keys[] = {
	K("controls", control_type, 0, 1), K("language", lang, 1, 5), K("subtitles", subtitles, 0, 1),
	K("speaker", speaker, 0, 2),
	K("bgmvol", bgm, 0, 15), K("sevol", se, 0, 15), K("brightness", bright, 0, 7), K("noise", noise, 0, 1),
	K("shadows", shadows, 0, 1), K("fog", fog, 0, 1), K("lensflare", lens_flare, 0, 1), K("shotlight", shot_light, 0, 1),
	K("weaponcontrol", weapon, 0, 1),
	K("mapzoom", map_zoom, 0, 1), K("walkrun", walk_run, 0, 2), K("viewcontrol", view, 0, 1),
	K("bloodcolor", blood, 0, 3), K("bulletadjust", bullet, 1, 3),
	K("ps2flashlight", ps2_flash, 0, 1), K("ps2noise", noise_ps2, 0, 1), K("ps2camera", ps2_camera, 0, 1),
	K("cutscenefov", cutscene_fov, 0, 1), K("togglerun", toggle_run, 0, 1), K("holdstomp", hold_stomp, 0, 1),
	K("swapattack", swap_attack, 0, 1),
	K("framerate", framerate, 0, 2), K("resolution", res, 0, 1), K("trilinear", trilinear, 0, 1), K("filters", filters, 0, 1), K("fogsize", fog_size, 0, 2), K("water", water, 0, 1), K("fogindoor", fog_indoor, 0, 1), K("shadowq", shadow_q, 0, 2), K("vitacam", vita_cam, 0, 2), K("infstamina", inf_stamina, 0, 1),
	K("infammo", inf_ammo, 0, 1), K("camera", camera, 0, 1), K("setup", setup, 0, 1), K("ctlseen", ctl_seen, 0, 1),
	K("debughud", dbg_hud, 0, 1), K("perflog", dbg_perflog, 0, 1), K("shadowdebug", dbg_shadows, 0, 6), K("shadowcone", dbg_cone, 0, 6), K("watchdog", dbg_watch, 0, 1), K("soundguard", dbg_guard, 0, 1),
	K("diaglog", dbg_log, 0, 1),
#if DEV_PAGES
	K("tuneshadow", tune_shadow, 0, 3), K("tuneshader", tune_shader, 0, 2), K("tunecutout", tune_cutout, 0, 2), K("tunefogsize", tune_fogsize, 0, 2), K("tunesprites", tune_sprites, 0, 2), K("tuneres", tune_res, 0, 1),
#endif
};

// options.txt files written before these defaults (no "optver" line) take the new defaults of the
// settings that changed: Directional Style and messages on the screen; before version 3, View
// Control's Switch (2026-10-31: Look moved to the D-Pad, so holding it left no thumb for the pad).
#define OPT_VERSION 5

void opt_load(Options* o, const char* path)
{
	FILE* f = sys_open(path, "r");
	if (!f)
		return;
	char key[32];
	int val, music = -1, sound = -1, version = 1;
	bool bgm = false, se = false;
	while (fscanf(f, "%31s %d", key, &val) == 2) {
		if (!strcmp(key, "optver"))
			version = val;
		for (size_t i = 0; i < sizeof s_keys / sizeof *s_keys; i++)
			if (!strcmp(key, s_keys[i].key))
				((u8*)o)[s_keys[i].off] = val < s_keys[i].lo ? s_keys[i].lo : val > s_keys[i].hi ? s_keys[i].hi : val;
		bgm |= !strcmp(key, "bgmvol"), se |= !strcmp(key, "sevol");
		if (!strcmp(key, "musicvol")) music = val;          // the earlier 0..10 volumes
		if (!strcmp(key, "soundvol")) sound = val;
	}
	fclose(f);
	if (version < 3) {
		Options d;
		opt_defaults(&d);
		o->control_type = d.control_type;
	}
	if (version < 3) {
		Options d;
		opt_defaults(&d);
		o->view = d.view;
	}
	o->ps2_flash = o->cutscene_fov = 1;   // no rows for these on the Vita: always the Enhanced Edition's
	// Version 4, the Vita: View Control back to Normal once. Switch, the default then, left the search view
	// on from the first press of Look, and the camera swinging ahead of James in every room that lets it.
	if (version < 4)
		o->view = 0;
	// Version 5: the language is in the file only when it was chosen (opt_save); before, always
	if (version < 5)
		o->lang = system_language();
	if (!bgm && music >= 0)
		o->bgm = music > 10 ? 15 : (music * 15 + 5) / 10;
	if (!se && sound >= 0)
		o->se = sound > 10 ? 15 : (sound * 15 + 5) / 10;
}

void opt_save(const Options* o, const char* path)
{
	FILE* f = sys_open(path, "w");
	if (!f)
		return;
	fprintf(f, "optver %d\n", OPT_VERSION);
	for (size_t i = 0; i < sizeof s_keys / sizeof *s_keys; i++) {
		// the console's language is not written, so the game follows it at every start until another is chosen
		if (s_keys[i].off == offsetof(Options, lang) && o->lang == system_language())
			continue;
		fprintf(f, "%s %d\n", s_keys[i].key, ((const u8*)o)[s_keys[i].off]);
	}
	fclose(f);
}

// ---------------------------------------------------------------- the settings

static const short OFF_ON[2] = { 176, 177 };
static const short CONTROL_TYPE[2] = { 85, 86 };      // Rotational Style, Directional Style
static const short SPEAKER[3] = { 194, 195, 197 };    // Mono, Stereo, Surround
static const short NORMAL_SWITCH[2] = { 70, 47 };
static const short ZOOM[2] = { 95, 96 };
static const short WALK_RUN[4] = { 102, 47, 104, 103 };   // Walk, Toggle (the Enhanced Edition's word), Analog, Run
static const short BLOOD[4] = { 70, 50, 51, 52 };     // Normal, Green, Violet, Black
static const short LANGUAGE[5] = { 79, 81, 80, 82, 83 }; // English, French, German, Italian, Spanish (0x461600)
static const short NOISE[3] = { 176, -1, -1 };        // Off, (PC, PS2)
static const char* const NOISE_T[3] = { NULL, "PC", "PS2" };
static const char* const PC_PS2[2] = { "PC", "PS2" };
static const char* const CAMERA[2] = { "Original", "Behind" };
static const char* const HEAVY[2] = { "PC", "Hold {ACT}" };
static const char* const OFF_ON_TEXT[2] = { "Off", "On" };

// the test views (main.c MAP_TEST_NAME, fog.c TEST_NAME), which the SELECT combinations used to step through
static const char* const DBG_MAP_T[7] = { "Normal", "Nearest filter", "No texture", "No flashlight stage",
                                         "No fog", "Flat colour", "This room only" };
static const char* const DBG_FOG_T[13] = { "Normal", "No texture", "No depth test", "No near sprites",
                                          "Nearest filter", "No screen layer", "No particles", "Simulation only",
                                          "No fog", "Drawn, not simulated", "Clip at edge", "Clip inside edge",
                                          "Constant colour" };
static const char* const DBG_SHD_T[7] = { "Off", "Volumes", "Drop", "None", "No Map", "No Props", "No Chars" };
static const char* const DBG_CONE_T[7] = { "80%", "85%", "90%", "95%", "100%", "105%", "110%" };

// Walk/Run Control and the Enhanced Edition's toggle in one row: Walk, Toggle, Analog, Run. The
// toggle wins over the other two in main.c, so they are never set together here.
static int walkrun_get(const Options* o) { return o->toggle_run ? 1 : o->walk_run == 0 ? 0 : o->walk_run == 1 ? 2 : 3; }
static void walkrun_set(Options* o, int v)
{
	o->toggle_run = v == 1;
	o->walk_run = v == 2 ? 1 : v == 3 ? 2 : 0;
}
// Noise Effect and the Enhanced Edition's PS2 style in one row: Off, PC, PS2 (Off keeps the style).
static int noise_get(const Options* o) { return !o->noise ? 0 : o->noise_ps2 ? 2 : 1; }
static void noise_set_v(Options* o, int v)
{
	o->noise = v != 0;
	if (v)
		o->noise_ps2 = v == 2;
}
// The Enhanced Edition's two button-pressure stand-ins (hold to stomp, light and heavy swings) in one
// row: PC or Hold A. A hand-edited options.txt with them apart shows the stomp's until changed.
static int heavy_get(const Options* o) { return o->hold_stomp; }
static void heavy_set(Options* o, int v) { o->hold_stomp = o->swap_attack = (u8)v; }

// The graphics presets (the port's, asked for 2026-12-30): what each sets. Custom is any other mix, which the
// row shows but does not offer (step). Brightness and Noise Effect are the player's taste and stay out.
enum { PRESETS = 3 };
static const struct { u8 framerate, res, shadows, shadow_q, fog, fog_size, fog_indoor, water, trilinear, filters, lens_flare, shot_light; } PRESET[PRESETS] = {
	{ 2, 1, 0, 0, 1, 1, 0, 0, 0, 1, 1, 1 },   // Performance: 60, 720 x 416, no shadows, no fog inside, the still water
	{ 2, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1 },   // Balanced: 60, 720 x 416, Soft Lite shadows, the fog inside too
	{ 1, 0, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1 },   // Quality: Balanced at 960 x 544 and an even 30
};
static const char* const PRESET_T[PRESETS + 1] = { "Performance", "Balanced", "Quality", "Custom" };
#define PRESET_FIELDS(X) X(framerate) X(res) X(shadows) X(shadow_q) X(fog) X(fog_size) X(fog_indoor) X(water) X(trilinear) X(filters) X(lens_flare) X(shot_light)
static int preset_get(const Options* o)
{
	for (int i = 0; i < PRESETS; i++) {
#define SAME(f) && o->f == PRESET[i].f
		if (true PRESET_FIELDS(SAME))
			return i;
#undef SAME
	}
	return PRESETS;
}
static void preset_set(Options* o, int v)
{
	if (v < 0 || v >= PRESETS)
		return;
#define PUT(f) o->f = PRESET[v].f;
	PRESET_FIELDS(PUT)
#undef PUT
}
static bool no_shadows(const Options* o) { return !o->shadows; }
static bool no_fog(const Options* o) { return !o->fog; }

static bool behind(const Options* o) { return o->camera == 1; }
#if DEV_PAGES
static bool from_title(void) { return s_host.title; }
#endif
static bool cleared(void) { return s_host.cleared; }

static const char* const VITA_RES[2] = { "960 x 544", "720 x 416" };
static const char* const VITA_FILTER[2] = { "Bilinear", "Trilinear" };
static const char* const VITA_WATER[2] = { "Simple", "Original" };
static const char* const VITA_FOGSIZE[3] = { "High", "Medium", "Low" };
static const char* const VITA_SHQ[3] = { "Hard", "Soft Lite", "Soft" };
static const char* const VITA_FPS[2] = { "30", "60" };
static const char* const VITA_INFOG[2] = { "Off", "Complex" };
#if DEV_PAGES
static const char* const TUNE_SHADOW[4] = { "As set", "2 passes", "1 pass", "None" };
static const char* const TUNE_SHADER[3] = { "Normal", "Half", "Half, short" };
static const char* const TUNE_CUT[3] = { "Normal", "One read", "Off" };
static const char* const TUNE_FOG[3] = { "As set", "Fifth", "Sixth" };
static const char* const TUNE_SPRITES[3] = { "All", "3 of 4", "Half" };
static const char* const TUNE_RES[2] = { "As set", "720 x 416" };
#endif
#define AT(field) .off = offsetof(Options, field)
static const short SIMPLE_COMPLEX[2] = { 179, 180 };
static const Setting SETTINGS[] = {
	// OPTIONS (0x461600). Vibration (28) has nothing to set on the Vita and is left out; Extra Options is the port's.
	{ .page = PG_OPTIONS, .kind = K_PAGE, .label = 189, .name = "Game Options", .opens = PG_GAME, .help = 190 },
	{ .page = PG_OPTIONS, .kind = K_PAGE, .label = 166, .name = "Advanced Options", .opens = PG_ADV, .help = 191 },
	{ .page = PG_OPTIONS, .kind = K_PAGE, .label = 6, .name = "Control Options", .opens = PG_BUTTONS, .help = 7 },
	{ .page = PG_OPTIONS, .kind = K_PAGE, .label = -1, .name = "Extra Options", .opens = PG_VITA,
	  .what = "View camera, combat and extra options" },
	{ .page = PG_OPTIONS, .label = 84, .name = "Control Type", AT(control_type), .hi = 1, .names = CONTROL_TYPE,
	  .help = 87, .dim = behind },
	{ .page = PG_OPTIONS, .label = 76, .name = "Language", AT(lang), .lo = 1, .hi = 5, .names = LANGUAGE, .help = 77 },
	{ .page = PG_OPTIONS, .label = 74, .name = "Subtitles", AT(subtitles), .hi = 1, .names = OFF_ON, .help = 75 },
	{ .page = PG_OPTIONS, .label = 34, .name = "Speaker Config.", AT(speaker), .hi = 2, .names = SPEAKER, .help = 35 },
	{ .page = PG_OPTIONS, .kind = K_BAR, .label = 40, .name = "BGM Volume", AT(bgm), .hi = 15, .help = 41 },
	{ .page = PG_OPTIONS, .kind = K_BAR, .label = 42, .name = "SFX Volume", AT(se), .hi = 15, .help = 43 },
	// GAME OPTIONS (0x461600)
	{ .page = PG_GAME, .label = 44, .name = "Ready Weapon", AT(weapon), .hi = 1, .names = NORMAL_SWITCH, .help = 45 },
	{ .page = PG_GAME, .label = 94, .name = "Map", AT(map_zoom), .hi = 1, .names = ZOOM, .help = 99 },
	{ .page = PG_GAME, .label = 57, .name = "Movement", .hi = 3, .names = WALK_RUN,
	  .get = walkrun_get, .set = walkrun_set, .help = 58 },
	{ .page = PG_GAME, .label = 53, .name = "Search View", AT(view), .hi = 1, .names = NORMAL_SWITCH, .help = 54, .dim = behind },
	{ .page = PG_GAME, .label = 48, .name = "Blood Color", AT(blood), .hi = 3, .names = BLOOD, .help = 49 },
	{ .page = PG_GAME, .kind = K_TIMES, .label = 65, .name = "Ammo Adjust", AT(bullet), .lo = 1, .hi = 3, .help = 66, .shown = cleared },
	// ADVANCED OPTIONS (0x464eb0). Left out: Screen Position, 3D Sound and High Res. Textures, with nothing to set here.
	// The rows with a name of their own and the preset are the port's: everything about the picture is on this page.
	{ .page = PG_ADV, .kind = K_PAGE, .label = 2, .name = "Brightness Level", .opens = PG_BRIGHT, .help = 3 },
	{ .page = PG_ADV, .label = 97, .name = "Noise Effect", .hi = 2, .names = NOISE, .texts = NOISE_T,
	  .get = noise_get, .set = noise_set_v, .help = 98 },
	{ .page = PG_ADV, .label = -1, .name = "Graphics Preset", .hi = PRESETS, .texts = PRESET_T, .get = preset_get,
	  .set = preset_set, .what = "Set all graphics options at once" },
	{ .page = PG_ADV, .label = -1, .name = "FPS Cap", AT(framerate), .lo = 1, .hi = 2, .texts = VITA_FPS,
	  .what = "Set maximum frame rate" },
	{ .page = PG_ADV, .label = 168, .name = "Display Resolution", AT(res), .hi = 1, .texts = VITA_RES, .help = 202 },
	{ .page = PG_ADV, .label = 175, .name = "Shadows", AT(shadows), .hi = 1, .names = OFF_ON, .help = 203 },
	{ .page = PG_ADV, .label = -1, .name = "Shadow Quality", AT(shadow_q), .hi = 2, .texts = VITA_SHQ,
	  .what = "Set shadow edge softness", .dim = no_shadows },
	{ .page = PG_ADV, .label = 178, .name = "Fog", AT(fog), .hi = 1, .names = SIMPLE_COMPLEX, .help = 204 },
	{ .page = PG_ADV, .label = -1, .name = "Fog Detail", AT(fog_size), .hi = 2, .texts = VITA_FOGSIZE,
	  .what = "Adjust fog rendering resolution", .dim = no_fog },
	{ .page = PG_ADV, .label = -1, .name = "Indoor Fog", AT(fog_indoor), .hi = 1, .texts = VITA_INFOG,
	  .what = "Enable drifting fog in indoor areas", .dim = no_fog },
	{ .page = PG_ADV, .label = -1, .name = "Water Effects", AT(water), .hi = 1, .texts = VITA_WATER,
	  .what = "Set water visuals in flooded areas" },
	{ .page = PG_ADV, .label = -1, .name = "Texture Filter", AT(trilinear), .hi = 1, .texts = VITA_FILTER,
	  .what = "Set texture filtering" },
	{ .page = PG_ADV, .label = 181, .name = "Advanced Filters", AT(filters), .hi = 1, .names = OFF_ON, .help = 205 },
	{ .page = PG_ADV, .label = 192, .name = "Lens Flare", AT(lens_flare), .hi = 1, .names = OFF_ON, .help = 208 },
	{ .page = PG_ADV, .label = -1, .name = "Gunshot Light", AT(shot_light), .hi = 1, .names = OFF_ON,
	  .what = "Enable light from gunshots" },
	// EXTRA OPTIONS: the port's own that are not about the picture
	{ .page = PG_VITA, .label = -1, .name = "Camera", AT(camera), .hi = 1, .texts = CAMERA,
	  .what = "Set gameplay camera" },
	{ .page = PG_VITA, .label = -1, .name = "Camera Speed", AT(ps2_camera), .hi = 1, .texts = PC_PS2,
	  .what = "Set camera movement speed", .dim = behind },
	{ .page = PG_VITA, .label = -1, .name = "Heavy Attack", .hi = 1, .texts = HEAVY, .get = heavy_get,
	  .set = heavy_set, .what = "Set behavior of light and heavy attacks" },
	{ .page = PG_VITA, .label = -1, .name = "Infinite Stamina", AT(inf_stamina), .hi = 1, .texts = OFF_ON_TEXT,
	  .what = "Enable running without tiring" },
	{ .page = PG_VITA, .label = -1, .name = "Infinite Ammo", AT(inf_ammo), .hi = 1, .texts = OFF_ON_TEXT,
	  .what = "Enable shooting without using ammo" },
	{ .page = PG_VITA, .kind = K_PAGE, .label = -1, .name = "Debug", .opens = PG_DEBUG,
	  .what = "View test options and logs" },
	// Debug (the port's own): debug.txt's switches from the menu, for player reports
#if DEV_PAGES
	{ .page = PG_DEBUG, .kind = K_PAGE, .label = -1, .name = "Cutscenes", .opens = PG_SCENES, .shown = from_title,
	  .what = "Play any in-engine scene; saves are safe." },
	{ .page = PG_DEBUG, .kind = K_PAGE, .label = -1, .name = "Performance", .opens = PG_SPEED,
	  .what = "Ways to draw faster, to try alone or together." },
#endif
	{ .page = PG_DEBUG, .label = -1, .name = "Debug HUD", AT(dbg_hud), .hi = 1, .texts = OFF_ON_TEXT,
	  .what = "Frame time and test readouts on screen." },
	{ .page = PG_DEBUG, .label = -1, .name = "Performance Log", AT(dbg_perflog), .hi = 1, .texts = OFF_ON_TEXT,
	  .what = "Frame times and freezes, for a bug report." },
	{ .page = PG_DEBUG, .label = -1, .name = "Shadow Volumes", AT(dbg_shadows), .hi = 6, .texts = DBG_SHD_T,
	  .what = "Draws the shadows' shapes in red, or turns them off." },
	{ .page = PG_DEBUG, .label = -1, .name = "Shadow Cone", AT(dbg_cone), .hi = 6, .texts = DBG_CONE_T,
	  .what = "How far from the beam's middle shadows show." },
	{ .page = PG_DEBUG, .label = -1, .name = "Freeze Watchdog", AT(dbg_watch), .hi = 1, .texts = OFF_ON_TEXT,
	  .what = "Records where the game stops if it freezes." },
	{ .page = PG_DEBUG, .label = -1, .name = "Sound Buffer Guard", AT(dbg_guard), .hi = 1, .texts = OFF_ON_TEXT,
	  .what = "Keeps a sound slip from freezing the game." },
	{ .page = PG_DEBUG, .label = -1, .name = "Diagnostic Log", AT(dbg_log), .hi = 1, .texts = OFF_ON_TEXT,
	  .what = "Statistics in vita_log.txt each second." },
	{ .page = PG_DEBUG, .label = -1, .name = "Map Test", AT(dbg_maptest), .hi = 6, .texts = DBG_MAP_T,
	  .what = "Takes one part of the room's drawing away." },
	{ .page = PG_DEBUG, .label = -1, .name = "Fog Test", AT(dbg_fogtest), .hi = 12, .texts = DBG_FOG_T,
	  .what = "Takes one part of the fog's drawing away." },
	{ .page = PG_DEBUG, .label = -1, .name = "Frame Burst", AT(dbg_burst), .hi = 1, .texts = OFF_ON_TEXT,
	  .what = "Three seconds later, 16 frames in a row to frames.raw." },
	{ .page = PG_DEBUG, .label = -1, .name = "Save Camera Trace", AT(dbg_camtrace), .hi = 1, .texts = OFF_ON_TEXT,
	  .what = "The camera's last minute, to camtrace.txt." },
#if DEV_PAGES
	{ .page = PG_SPEED, .label = -1, .name = "Compare", AT(tune_compare), .hi = 1, .texts = OFF_ON_TEXT,
	  .what = "Every 5 seconds: the game as it is, then these switches." },
	{ .page = PG_SPEED, .label = -1, .name = "Shadow Blur", AT(tune_shadow), .hi = 3, .texts = TUNE_SHADOW,
	  .what = "Fewer passes to soften the shadows." },
	{ .page = PG_SPEED, .label = -1, .name = "Lamp Shader", AT(tune_shader), .hi = 2, .texts = TUNE_SHADER,
	  .what = "A cheaper flashlight beam on the walls." },
	{ .page = PG_SPEED, .label = -1, .name = "Cutout Test", AT(tune_cutout), .hi = 2, .texts = TUNE_CUT,
	  .what = "Leaves and fences: Off is only for measuring." },
	{ .page = PG_SPEED, .label = -1, .name = "Fog Size", AT(tune_fogsize), .hi = 2, .texts = TUNE_FOG,
	  .what = "A smaller, softer fog picture." },
	{ .page = PG_SPEED, .label = -1, .name = "Fog Sprites", AT(tune_sprites), .hi = 2, .texts = TUNE_SPRITES,
	  .what = "Draws fewer puffs; the fog gets thinner." },
	{ .page = PG_SPEED, .label = -1, .name = "World Size", AT(tune_res), .hi = 1, .texts = TUNE_RES,
	  .what = "Fewer pixels, over the Resolution setting." },
#endif
};
#define N_SETTINGS ((int)(sizeof SETTINGS / sizeof *SETTINGS))
// each list's title: option.msg's, in spaced full-width letters, else the port's
static const struct { int msg; const char* name; } TITLE[PG_LISTS] = {
	{ 72, "Options" }, { 73, "Game Options" }, { 167, "Advanced Options" }, { -1, "Extra Options" }, { -1, "Debug" }, { -1, "Performance" }
};

// ---------------------------------------------------------------- values and text

static int get_in(const Options* o, const Setting* s) { return s->get ? s->get(o) : ((const u8*)o)[s->off]; }
static int get(const Setting* s) { return get_in(s_live, s); }
static void set(const Setting* s, int v)
{
	if (s->set)
		s->set(s_live, v);
	else
		((u8*)s_live)[s->off] = (u8)v;
}
static bool is_lang(const Setting* s) { return !s->get && s->off == offsetof(Options, lang) && s->kind == K_LIST; }

// the first button bound to an action, by name ("ZL"), or the action's own name when none is
static const char* key_of(ControlsAction act, char* out, size_t n)
{
	u32 k = controls_keys(act);
	if (!k) {
		snprintf(out, n, "%s", controls_name(act));
		return out;
	}
	return controls_key_text(k & -k, out, n);
}

// src with its {TOKENS} in place
static const char* expand(const char* src, char* out, size_t n)
{
	size_t k = 0;
	out[0] = 0;
	for (const char* p = src ? src : ""; *p && k + 1 < n;) {
		const char* e = *p == '{' ? strchr(p, '}') : NULL;
		if (!e) {
			out[k++] = *p++;
			continue;
		}
		char tok[16], val[96] = "";
		snprintf(tok, sizeof tok, "%.*s", (int)(e - p - 1), p + 1);
		if (!strcmp(tok, "AIM")) key_of(ACT_AIM, val, sizeof val);
		else if (!strcmp(tok, "RUN")) key_of(ACT_RUN, val, sizeof val);
		else if (!strcmp(tok, "ACT")) key_of(ACT_ACTION, val, sizeof val);
		else if (!strcmp(tok, "LOOK")) key_of(ACT_LOOK, val, sizeof val);
		k += snprintf(out + k, n - k, "%s", val);
		k = k < n ? k : n - 1;
		p = e + 1;
	}
	out[k] = 0;
	return out;
}

static const char* label(const Setting* s) { return s->label >= 0 ? msg(s->label, s->name) : opt_text(s->name); }

static const char* value_name(const Setting* s, int v, char* buf, int size)
{
	if (s->kind == K_TIMES) {
		// "x \1" (67) with the number inserted
		const char* m = msg(67, "x \x01");
		int k = 0;
		for (; *m && k < size - 4; m++)
			k += *m == 1 ? snprintf(buf + k, size - k, "%d", v) : (buf[k] = *m, 1);
		buf[k] = 0;
		return buf;
	}
	if (s->kind == K_BAR) {
		snprintf(buf, size, "%d", v);
		return buf;
	}
	int i = v - s->lo;
	if (i < 0 || i > s->hi - s->lo)
		i = 0;
	if (s->names && s->names[i] >= 0)
		return msg(s->names[i], "");
	return expand(s->texts ? opt_text(s->texts[i]) : "", buf, (size_t)size);
}

static bool dimmed(const Setting* s) { return s->dim && s->dim(s_live); }

// ---------------------------------------------------------------- the rows

static void build(void)
{
	s_n = 0;
	for (int i = 0; i < N_SETTINGS && s_n < MAX_ROWS; i++)
		if (SETTINGS[i].page == s_page && (!SETTINGS[i].shown || SETTINGS[i].shown()))
			s_rows[s_n++] = &SETTINGS[i];
}

// A list, from its first row (0x4630c0 and 0x464eb0 put 0x944202 back to 0 on every page they leave)
static void show(int page)
{
	s_page = page;
	s_sel = s_first = 0;
	if (page < PG_LISTS)
		build();
}

static void go(int page)
{
	if (page < PG_LISTS)
		s_snap[page] = *s_live;
	show(page);
	if (page == PG_BUTTONS)
		controls_menu_open();
}

void optmenu_open(Options* live, const OptHost* host)
{
	s_live = live;
	s_old = *live;
	s_host = *host;
	s_state = ST_MENU;
	go(PG_OPTIONS);
}

bool optmenu_active(void) { return s_state != ST_OFF; }
bool optmenu_brightness(void) { return s_state == ST_MENU && s_page == PG_BRIGHT; }

bool optmenu_noise_focus(void)
{
	return s_state == ST_MENU && s_page < PG_LISTS && s_sel < s_n && s_rows[s_sel]->get == noise_get;
}

void optmenu_open_scenes(Options* live, const OptHost* host)
{
	optmenu_open(live, host);
	go(PG_VITA);
	go(PG_DEBUG);
	go(PG_SCENES);
}

// Options and the pages from Advanced Options on ask about their changes as they are left; Game Options goes
// back at once and leaves them to Options (0x4630c0, 0x464eb0)
static bool asks(int page) { return page != PG_GAME; }
static const Options* before(void) { return asks(s_page) && s_page != PG_OPTIONS ? &s_snap[s_page] : &s_old; }

// Yes on a page under Options: its changes are settled, the others still wait for Options' own question
static void settle(void)
{
	const u8* now = (const u8*)s_live;
	const Options was = s_snap[s_page];
	for (size_t i = 0; i < sizeof(Options); i++)
		if (now[i] != ((const u8*)&was)[i]) {
			((u8*)&s_old)[i] = now[i];
			for (int p = PARENT[s_page]; p != PG_OPTIONS; p = PARENT[p])
				((u8*)&s_snap[p])[i] = now[i];
		}
	if (s_host.save)
		s_host.save(&s_old);
}

static void close_screen(void)
{
	s_state = ST_OFF;
}

static void changed(void)
{
	if (s_host.apply)
		s_host.apply(s_live);
	sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);       // 10000, as the PC on every change
}

static void step(const Setting* r, int dir)
{
	int v0 = get(r), v = v0;
	bool wrap = r->kind != K_BAR;
	for (int k = 0; k <= r->hi - r->lo; k++) {
		v += dir;
		if (v > r->hi)
			v = wrap ? r->lo : r->hi;
		if (v < r->lo)
			v = wrap ? r->hi : r->lo;
		// the Language row passes over the languages the pack lacks (the PC has them all)
		// and the preset's row over Custom
		if (r->set == preset_set ? v < PRESETS : !is_lang(r) || ev_language_available(v))
			break;
	}
	if (v != v0) {
		set(r, v);
		changed();
	}
}

bool optmenu_update(u32 down)
{
	if (s_state == ST_OFF)
		return false;
	if (s_state == ST_ASK) {
		// "Change the settings?": Yes keeps them, No puts the old ones back (0x4630c0); B goes back
		// to the menu
		if (down & (PAD_LEFT | PAD_RIGHT | PAD_UP | PAD_DOWN)) {
			s_yes ^= 1;
			sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
		}
		int pick = down & PAD_CROSS ? s_yes : -1;
		if (pick == 1) {
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
			s_state = ST_MENU;
			if (s_page != PG_OPTIONS) {
				settle();
				show(PARENT[s_page]);
				return true;
			}
			if (s_host.save)
				s_host.save(s_live);
			close_screen();
			return false;
		}
		if (pick == 0) {
			sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
			*s_live = *before();
			if (s_host.apply)
				s_host.apply(s_live);
			s_state = ST_MENU;
			if (s_page != PG_OPTIONS) {
				show(PARENT[s_page]);
				return true;
			}
			close_screen();
			return false;
		}
		if (down & PAD_CIRCLE) {
			sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
			s_state = ST_MENU;
		}
		return true;
	}
	if (s_page == PG_BUTTONS) {
		if (!controls_menu_update(down))
			show(PARENT[s_page]);
		return true;
	}
	if (DEV_PAGES && s_page == PG_SCENES) {
		int r = scenetest_update(down);
		if (r == SCT_BACK)
			show(PARENT[s_page]);
		if (r != SCT_PLAY)
			return true;
		if (memcmp(s_live, &s_old, sizeof s_old) && s_host.save)   // a scene to look at with them: kept
			s_host.save(s_live);
		close_screen();
		return false;
	}
	if (s_page == PG_BRIGHT) {
		// 0x466c30: left and right from 0 to 7, back to the page with either button
		int v = s_live->bright + (down & PAD_RIGHT ? 1 : 0) - (down & PAD_LEFT ? 1 : 0);
		if (v >= 0 && v <= 7 && v != s_live->bright) {
			s_live->bright = (u8)v;
			changed();
		}
		if (down & (PAD_CROSS | PAD_CIRCLE)) {
			sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
			show(PARENT[s_page]);
		}
		return true;
	}
	if (s_n && (down & (PAD_UP | PAD_DOWN))) {
		s_sel = (s_sel + (down & PAD_DOWN ? 1 : s_n - 1)) % s_n;
		sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
	}
	if (s_sel >= s_n)
		s_sel = 0;
	if (s_sel < s_first)
		s_first = s_sel;
	if (s_sel >= s_first + PC_ROWS)
		s_first = s_sel - PC_ROWS + 1;
	const Setting* r = s_n ? s_rows[s_sel] : NULL;
	if (r && r->kind == K_PAGE) {
		if (down & PAD_CROSS) {
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
			go(r->opens);
			return true;
		}
	} else if (r && (down & (PAD_LEFT | PAD_RIGHT | PAD_CROSS))) {
		step(r, down & PAD_LEFT ? -1 : 1);
	}
	if (down & PAD_CIRCLE) {
		if (asks(s_page) && memcmp(s_live, before(), sizeof s_old)) {
			s_state = ST_ASK;
			s_yes = 1;
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
			return true;
		}
		sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
		if (s_page != PG_OPTIONS) {
			show(PARENT[s_page]);
			return true;
		}
		close_screen();
		return false;
	}
	return true;
}

// ---------------------------------------------------------------- the screen

static MapDrawFn s_draw;

// The PC's text space (x 0..512, y 16..496, the 4:3 picture at 40..360 on the screen).
static float sx(float x) { return 200.0f + (x - 256.0f) * 0.625f; }
static float sy(float y) { return 120.0f + (y - 256.0f) * 0.46875f; }

static void arrow(float x, float y, int dir, u32 rgba)
{
	// the value's arrows (0x460c60 / 0x4610e0) as small triangles, tip outwards
	float t = x + 8.0f * dir;
	MapVert v[3] = { { sx(x), sy(y - 7), 0, 0 }, { sx(t), sy(y), 0, 0 }, { sx(x), sy(y + 7), 0, 0 } };
	s_draw(NULL, v, 3, rgba);
}

// A title from option.msg when the pack carries its full-width codes (packs from before the other
// languages have '?' there), NULL otherwise.
static const char* full_width_msg(int n)
{
	const char* m = ev_option_message(n);
	return m && strchr(m, FONT_FULL_WIDTH) ? m : NULL;
}

static void brightness_screen(void)
{
	// 0x466c30: twenty vertical lines whose alpha grows with the level, "Adjust until vertical
	// lines appear faint." and "Level n" in full-width letters
	for (int k = -190; k < 0xd2; k += 20) {
		MapVert a = { sx(256.0f + k), sy(176), 0, 0 }, b = { sx(256.0f + k) + 1.0f, sy(176), 0, 0 };
		MapVert c = { sx(256.0f + k) + 1.0f, sy(406), 0, 0 }, d = { sx(256.0f + k), sy(406), 0, 0 };
		MapVert v[6] = { a, b, c, a, c, d };
		s_draw(NULL, v, 6, 0x80808000u | (u32)(s_live->bright * 12));
	}
	bool ch = s_live->bright != s_old.bright;
	font_text(FONT_BIG, 25, 100, msg(4, "Adjust until vertical lines appear faint."), FONT_LEFT, 0x7e7e7eff, 0x7e7e7eff);
	u32 c = ch ? 0x7e7e3eff : 0x7e7e7eff;
	const char* m = full_width_msg(5);   // "Level \1" in full-width letters, the level 0x172 + n
	if (m) {
		char line[160];
		int k = 0;
		for (; *m && k < (int)sizeof line - 6; m++)
			k += *m == 1 ? snprintf(line + k, sizeof line - k, "%c%04x", FONT_FULL_WIDTH, 0x172 + s_live->bright)
			             : (line[k] = *m, 1);
		line[k] = 0;
		font_text(FONT_BIG, 316, 420, line, FONT_RIGHT, c, c);
	} else {
		u16 level[] = { 0x187, 0xfc02, 0x19a, 0xfc04, 0x1ab, 0xfc04, 0x19a, 0xfc06, 0x1a1, 0xfc04, 0xfffe,
		                (u16)(0x172 + s_live->bright) };
		font_codes(FONT_BIG, 316, 420, level, sizeof level / sizeof *level, FONT_RIGHT, c, c);
	}
	arrow(290, 436, -1, 0x7e7e7eff);         // either side of the number (0x460c60 / 0x4610e0)
	arrow(322, 436, 1, 0x7e7e7eff);
}

// One screen, in the look of the game's own option screens (0x461600, 0x4630c0, 0x467e70, and the
// console's as shown in its screenshots, which the positions here follow, in pixels of 640 x 480): the
// title in spaced capitals, an eight-sided grey panel with a blue edge, a line above the help, labels to
// the right of x 303 and values from x 340, a row every 29, the chosen one white with violet arrows. The
// rows that open a page are centred, and a changed value turns yellow until it is kept (0x4615d0).
static float px(float x) { return 200.0f + (x - 320.0f) * 0.5f; }   // 320 wide on the 400 layout's 4:3
static float py(float y) { return y * 0.5f; }

static void poly(const float (*p)[2], int n, u32 c)
{
	for (int i = 1; i + 1 < n; i++) {
		MapVert v[3] = { { px(p[0][0]), py(p[0][1]), 0, 0 }, { px(p[i][0]), py(p[i][1]), 0, 0 }, { px(p[i + 1][0]), py(p[i + 1][1]), 0, 0 } };
		s_draw(NULL, v, 3, c);
	}
}

static void seg(float x0, float y0, float x1, float y1, float w, u32 c)
{
	float dx = x1 - x0, dy = y1 - y0, l = hypotf(dx, dy), nx = -dy / l * w * 0.5f, ny = dx / l * w * 0.5f;
	const float q[4][2] = { { x0 + nx, y0 + ny }, { x1 + nx, y1 + ny }, { x1 - nx, y1 - ny }, { x0 - nx, y0 - ny } };
	poly(q, 4, c);
}

static void panel(void)
{
	static const float P[8][2] = { { 56, 60 }, { 584, 60 }, { 610, 82 }, { 610, 442 }, { 585, 463 }, { 55, 463 }, { 32, 442 }, { 32, 82 } };
	MapVert bg[6] = { { 0, 0, 0, 0 }, { 400, 0, 0, 0 }, { 400, 240, 0, 0 }, { 0, 0, 0, 0 }, { 400, 240, 0, 0 }, { 0, 240, 0, 0 } };
	s_draw(NULL, bg, 6, 0x000000ffu);
	poly(P, 8, 0x3c3c3cffu);
	for (int i = 0; i < 8; i++) {
		const float* a = P[i], *b = P[(i + 1) % 8];
		seg(a[0], a[1], b[0], b[1], 4.0f, 0x303078ffu);
		seg(a[0], a[1], b[0], b[1], 1.5f, 0x8080c8ffu);
	}
	seg(32, 409, 610, 409, 4.0f, 0x000000ffu);
	seg(32, 412, 610, 412, 2.0f, 0x5a5a5affu);
}

// A title of the port's in the PC's full-width capitals (A is 0x17c, as in option.msg 167), an I closer to its
// neighbours (0xfc03) as the PC's titles have it
static void title(const char* s)
{
	u16 code[96];
	int n = 0;
	for (; *s && n < 92; s++) {
		// without accents, as the PC's own (OPTIONS AVANCEES); the hyphen of SPIEL-OPTIONEN
		static const char PLAIN[] = "AAAAAAACEEEEIIIIDNOOOOO OUUUUYT";     // Latin-1 0xc0..0xde, 0xe0..0xfe
		u8 b = (u8)*s;
		char c = b >= 0xc0 && b != 0xdf && b != 0xff ? PLAIN[(b - 0xc0) & 31] : b >= 'a' && b <= 'z' ? (char)(b - 32) : (char)b;
		if (c == '-') {
			code[n++] = 0x11b;
			continue;
		}
		if (c < 'A' || c > 'Z') {
			code[n++] = 0xfffe;
			continue;
		}
		if (c == 'I' && n)
			code[n++] = 0xfc03;
		code[n++] = (u16)(0x17c + c - 'A');
		if (c == 'I' && s[1])
			code[n++] = 0xfc03;
	}
	font_codes(FONT_BIG, 256, 28, code, n, FONT_CENTER, 0xfefefeffu, 0xfefefeffu);
}

static void violet(float x, float y, int dir)
{
	float t = x + 13.0f * dir;
	MapVert v[3] = { { sx(x), sy(y - 11), 0, 0 }, { sx(t), sy(y), 0, 0 }, { sx(x), sy(y + 11), 0, 0 } };
	s_draw(NULL, v, 3, 0x7a64e8ffu);
}

// The game's fifteen blocks, each lighter at the top (0x45bf10)
static void blocks(float x, float y, int v, int hi, bool on)
{
	for (int b = 0; b < hi; b++) {
		float x0 = sx(x + b * 11.0f), x1 = sx(x + b * 11.0f + 9.0f), y0 = sy(y), ym = sy(y + 11), y1 = sy(y + 22);
		u32 top = b < v ? (on ? 0xe0e0e0ffu : 0xb0b0b0ffu) : 0x505050ffu, low = b < v ? (on ? 0x909090ffu : 0x707070ffu) : 0x343434ffu;
		MapVert a[6] = { { x0, y0, 0, 0 }, { x1, y0, 0, 0 }, { x1, ym, 0, 0 }, { x0, y0, 0, 0 }, { x1, ym, 0, 0 }, { x0, ym, 0, 0 } };
		MapVert c[6] = { { x0, ym, 0, 0 }, { x1, ym, 0, 0 }, { x1, y1, 0, 0 }, { x0, ym, 0, 0 }, { x1, y1, 0, 0 }, { x0, y1, 0, 0 } };
		s_draw(NULL, a, 6, top);
		s_draw(NULL, c, 6, low);
	}
}

void optmenu_title(int msg_id, const char* fallback)
{
	const char* m = full_width_msg(msg_id);      // the PC's own spaced letters (0x480a00 at 0x100, 0x34)
	if (m)
		font_text(FONT_BIG, 256, 28, m, FONT_CENTER, 0xfefefeffu, 0xfefefeffu);
	else
		title(opt_text(fallback));
}

void optmenu_tip(float x, float y, int dir)      // an arrow up or down (0x460360, 0x4607e0)
{
	MapVert v[3] = { { sx(x - 12), sy(y), 0, 0 }, { sx(x + 12), sy(y), 0, 0 }, { sx(x), sy(y + 15 * dir), 0, 0 } };
	s_draw(NULL, v, 3, 0x7a64e8ffu);
}

void optmenu_help(const char* t)
{
	int f = font_width(FONT_BIG, t) * 0.625f > 280.0f ? FONT_SMALL : FONT_BIG;
	font_text(f, 70 + 2, 452 + 2, t, FONT_LEFT, 0x000000c0u, 0x000000c0u);
	font_text(f, 70, 452, t, FONT_LEFT, 0xfefefeffu, 0xfefefeffu);
}

void optmenu_panel(MapDrawFn draw, const char* t)
{
	s_draw = draw;
	panel();
	if (t)
		title(opt_text(t));
}

#define LABEL_X 242.0f           // 303 of 640
#define VALUE_X 272.0f           // 340 of 640
static void draw_pc(void)
{
	const u32 full = 0xfefefeffu, soft = 0xa8a8a8ffu, dark = 0x686868ffu, shade = 0x000000c0u;
	panel();
	if (s_state == ST_ASK) {
		optmenu_title(TITLE[s_page].msg, TITLE[s_page].name);
		font_text(FONT_BIG, 256, 200, msg(89, "Change the settings?"), FONT_CENTER, full, full);
		font_text(FONT_BIG, 226 - (s_yes ? 2 : 0), 240 - (s_yes ? 2 : 0), msg(90, "Yes"), FONT_RIGHT, s_yes ? full : soft, s_yes ? full : soft);
		font_text(FONT_BIG, 286 - (s_yes ? 0 : 2), 240 - (s_yes ? 0 : 2), msg(91, "No"), FONT_LEFT, s_yes ? soft : full, s_yes ? soft : full);
		return;
	}
	if (s_page == PG_BUTTONS) {
		title(label(&SETTINGS[2]));      // Control Options
		controls_menu_draw_pc();
		return;
	}
	if (DEV_PAGES && s_page == PG_SCENES) {
		scenetest_draw(s_draw);
		return;
	}
	optmenu_title(TITLE[s_page].msg, TITLE[s_page].name);
	const u32 full_new = 0xfefe7effu, soft_new = 0xa8a854ffu;
	for (int i = s_first; i < s_n && i < s_first + PC_ROWS; i++) {
		const Setting* st = s_rows[i];
		bool on = i == s_sel;
		int y = 79 + 31 * (i - s_first);
		u32 c = dimmed(st) ? dark : on ? full : soft;
		if (st->kind == K_PAGE) {
			if (on)
				font_text(FONT_BIG, 258, y + 2, label(st), FONT_CENTER, shade, shade);
			font_text(FONT_BIG, 256, y, label(st), FONT_CENTER, c, c);
			continue;
		}
		if (on)
			font_text(FONT_BIG, LABEL_X + 2, y + 2, label(st), FONT_RIGHT, shade, shade);
		font_text(FONT_BIG, LABEL_X, y, label(st), FONT_RIGHT, c, c);
		if (st->kind == K_BAR) {
			blocks(VALUE_X, y + 4, get(st), st->hi, on);
			continue;
		}
		if (!dimmed(st) && get(st) != get_in(before(), st))
			c = on ? full_new : soft_new;
		char val[48];
		const char* vs = value_name(st, get(st), val, sizeof val);
		if (on)
			font_text(FONT_BIG, VALUE_X + 2, y + 2, vs, FONT_LEFT, shade, shade);
		font_text(FONT_BIG, VALUE_X, y, vs, FONT_LEFT, c, c);
		if (on) {
			violet(VALUE_X - 6, y + 15, -1);
			violet(VALUE_X + font_width(FONT_BIG, vs) + 6, y + 15, 1);
		}
	}
	if (s_first > 0)
		optmenu_tip(51, 186, -1);
	if (s_first + PC_ROWS < s_n)
		optmenu_tip(51, 301, 1);
	if (s_sel < s_n) {
		const Setting* st = s_rows[s_sel];
		char buf[200];
		optmenu_help(st->help ? msg(st->help, "") : expand(opt_text(st->what), buf, sizeof buf));
	}
}

static void scrim(void)
{
	MapVert v[6] = { { 0, 0, 0, 0 }, { 400, 0, 0, 0 }, { 400, 240, 0, 0 }, { 0, 0, 0, 0 }, { 400, 240, 0, 0 }, { 0, 240, 0, 0 } };
	s_draw(NULL, v, 6, 0x0b0a0aa0);
}

void optmenu_draw_top(MapDrawFn draw)
{
	if (s_state == ST_OFF || !font_ready() || !draw)
		return;
	s_draw = draw;
	if (optmenu_brightness()) {
		brightness_screen();
		return;
	}
	if (!optmenu_noise_focus())
		scrim();
	draw_pc();
}
