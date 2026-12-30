#pragma once
// A release build (build.sh with RELEASE=1; CI for a v* tag) leaves out the developer's pages: the cutscene
// list and Performance, with their lines of options.txt and debug.txt.
#ifdef SH2_RELEASE
#define DEV_PAGES 0
#else
#define DEV_PAGES 1
#endif
#include "vita/sys.h"
#include "map.h"
#include <stdio.h>

// The PC's options screens (0x469ad0 runs them, 0x461600 / 0x464eb0 draw them, the texts are
// data/etc/message/option_msg_?.mes, pack/events/option.msg): Options, with Game Options, Advanced Options,
// Control Options (controls.c) and Brightness Level behind its rows. The port's own settings are on Advanced
// Options (the picture's, with the presets) and on Extra Options (the rest) (port/UI.md, "Options").
//
// Values change at once; leaving with changes asks "Change the settings?" as the PC
// does, and No puts the old values back. See PROGRAMS.md "Options".

typedef struct {
	// OPTIONS (Playing_Info 0x1dbeb80 + offsets, defaults from 0x4f6ae0 / 0x4f6c70)
	u8 control_type;     // gControlType: 0 Rotational Style (3D tank), 1 Directional Style
	u8 lang;             // 0x1dbec06: 1 English, 2 French, 3 German, 4 Italian, 5 Spanish
	u8 subtitles;        // 0x1dbec07: 0 Off, 1 On
	u8 speaker;          // 0x1dbebfb on the PC; here 0 Mono, 1 Stereo, 2 Surround (as stereo: audio.c)
	u8 bgm, se;          // 0x1dbebfc / 0x1dbebfd: 0..15, 12 by default
	// ADVANCED OPTIONS
	u8 bright;           // 0x1dbebf6: 0..7, 3 by default
	u8 noise;            // 0x1dbec0b: Noise Effect, 0 Off (the PC's default), 1 On
	u8 shadows;          // 0xa35ffc: 0 Off, 1 On
	u8 fog;              // 0xa35ff8: 0 Simple (no fog particles), 1 Complex
	u8 lens_flare;       // 0xa36000: Lens Flare, 1 On (lensflare.c)
	// GAME OPTIONS
	u8 weapon;           // 0x1dbebfe: 0 Normal (hold R to aim), 1 Switch (R toggles)
	u8 map_zoom;         // 0x1dbec0a: the map opens 0 Zoom In, 1 Zoom Out
	u8 walk_run;         // gRunOption: 0 Walk, 1 Analog, 2 Run
	u8 view;             // 0x1dbec00: View Control 0 Normal, 1 Switch
	u8 blood;            // 0x1dbebff: 0 Normal, 1 Green, 2 Violet, 3 Black
	u8 bullet;           // 0x1dbec05: Bullet Adjust 1..3
	// the port's own: display and Enhanced Edition settings (all EE ones on by default as in the EE)
	u8 ps2_flash;        // EE "PS2FlashlightBrightness"
	u8 noise_ps2;        // EE "PS2StyleNoiseFilter"
	u8 ps2_camera;       // EE PS2 camera speed
	u8 cutscene_fov;     // EE "ReduceCutsceneFOV"
	u8 toggle_run;       // EE "EnableToggleSprint"
	u8 hold_stomp;       // EE hold A to stomp
	u8 swap_attack;      // EE light and heavy attacks swapped
	u8 framerate;        // 1: an even 30 fps, 2: 60
	u8 res;              // the Vita: 0 the display's 960 x 544, 1 720 x 416
	u8 trilinear;        // the Vita: 0 bilinear within a level, 1 trilinear between levels
	u8 water;            // 1 the PC's indoor water (water_in.c), 0 a still surface
	u8 fog_size;         // the Vita: the fog's target, a half, a third or a quarter of the view each way
	u8 fog_indoor;       // the Vita: Indoor Fog, 0 Off (no fog layer inside), 1 Complex (depth tested, main.c fog_here)
	u8 shadow_q;         // the Vita: 0 hard (the PC's), 1 soft at a quarter size, 2 soft as the Enhanced Edition
	u8 filters;          // the Vita: the PC's 2D filters in the scenes that use them (main.c filters_frame)
	u8 shot_light;       // the room lit by a gunshot (0x509f40), on as the PC has it; the row is the port's
	u8 vita_cam;         // the Vita: 2, the camera was put back on Original after a build moved it
	u8 camera;           // Control Options "Camera": 0 the PC's, 1 the port's behind camera (tpcam.c)
	// Cheats (the port's): Infinite Stamina on by default, the rest off
	u8 inf_stamina;      // James runs without tiring
	u8 inf_ammo;         // firing takes no rounds
	u8 setup;            // the first run's choices were made (setup.c)
	u8 ctl_seen;         // the first run's Controls page was shown (setup.c; once more for players
	                     // from before the 2026-10-31 layout)
	// Debug page (the port's): what debug.txt's debughud, perflog and shadowdebug turn on, from the menu,
	// and the Vita's periodic diagnostics in vita_log.txt (off: nothing written to the card in play)
	u8 dbg_hud, dbg_perflog, dbg_shadows, dbg_log;
	u8 dbg_watch;        // Debug page Freeze Watchdog: 1 on (perf.c)
	u8 dbg_guard;        // Debug page Sound Buffer Guard: 1 on (snd.c)
	u8 dbg_cone;         // Debug page Shadow Cone: 80 % .. 110 % of the cone in steps of 5 (3: 95 %)
	u8 dbg_maptest, dbg_fogtest;   // the map and fog test views; not saved
	u8 dbg_burst;                  // On keeps 16 frames three seconds later (gfx_burst), then goes Off
	// the Performance page (gfx.h GfxTune), all 0 as the game is; Compare is not saved
	u8 tune_shadow, tune_shader, tune_cutout, tune_fogsize, tune_sprites, tune_res, tune_compare;
	u8 dbg_camtrace;               // On writes the camera's last minute to camtrace.txt, then goes Off
} Options;

typedef struct {
	void (*apply)(const Options* o);   // after every change (and after No puts the old ones back)
	void (*save)(const Options* o);    // when the settings are kept
	bool cleared;                      // a game has been cleared: Bullet Adjust shows (0x1dbeb85)
	bool title;                        // opened from the title: the Debug page's Cutscenes shows (scenetest.h)
} OptHost;

void opt_defaults(Options* o);
void opt_load(Options* o, const char* path);    // options.txt; keys it lacks keep their value
void opt_save(const Options* o, const char* path);

void optmenu_open(Options* live, const OptHost* host);
void optmenu_open_scenes(Options* live, const OptHost* host);   // on the cutscene test's list
bool optmenu_active(void);
bool optmenu_update(u32 down);           // true while it is open
// The brightness screen is up: the caller draws the scene undimmed so the level can be judged.
bool optmenu_brightness(void);
// Inside a frame, after the scene: the panels through draw (main.c's 2D
// service), the text through font.c (the caller flushes it).
void optmenu_draw_top(MapDrawFn draw);
void optmenu_panel(MapDrawFn draw, const char* title);   // the options' panel and title (or NULL), for other lists
void optmenu_title(int msg_id, const char* fallback);    // option.msg's title in spaced letters
void optmenu_tip(float x, float y, int dir);             // the arrow that says a list goes on, -1 up, 1 down
void optmenu_help(const char* text);                     // the line at the bottom
// Noise Effect is the chosen row: the title draws the grain under the explainer, so it can be seen.
bool optmenu_noise_focus(void);
