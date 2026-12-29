// sh2-vita: Silent Hill 2 (PC Director's Cut) on the PS Vita, from the user's own converted data.
//
// The buttons in play are the player's (controls.c). Room viewer (debug): left / right room, up / down
// area, SELECT camera mode (orbit / fly / player), the left stick moves, the right one looks, START title.
#include "vita/gfx.h"
#include "vita/snd.h"
#include <dirent.h>
#include <math.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include "audio.h"
#include "sfx.h"
#include "radio.h"
#include "bgm.h"
#include "chr.h"
#include "demo.h"
#include "collide.h"
#include "combat.h"
#include "enemy.h"
#include "maria.h"
#include "events.h"
#include "envlight.h"
#include "fog.h"
#include "font.h"
#include "clearsave.h"
#include "savescreen.h"
#include "scenetest.h"
#include "nodata.h"
#include "noise.h"
#include "blood.h"
#include "boat.h"
#include "mist.h"
#include "shells.h"
#include "gunsmoke.h"
#include "tvglass.h"
#include "drip.h"
#include "roomfx.h"
#include "lensflare.h"
#include "water.h"
#include "gameover.h"
#include "titlemenu.h"
#include "pausemenu.h"
#include "optmenu.h"
#include "setup.h"
#include "stagemdl.h"
#include "stagewalls.h"
#include "itemmenu.h"
#include "controls.h"
#include "move.h"
#include "chrlight.h"
#include "shadow.h"
#include "areaidx.h"
#include "stream.h"
#include "perf.h"
#include "gamecam.h"
#include "tpcam.h"
#include "camray.h"
extern u32 camray_stat[4];   // camray.c: the rays' work, for debug.txt "tpcam"
#include "game/view/sh2cam.h"
#include "map.h"
#include "movie.h"
#include "playtest.h"
#include "prog.h"
#include "room.h"
#include "movsubs.h"

#define PACK_DIR DATA_DIR
#define CLEAR_COLOR 0xFF282420         // ABGR, the viewer's
#define MAX_AREAS 32
#define MAX_ROOMS 128

// Player (James)
static Character s_james;
static Anim s_james_anim;
static bool s_have_james;
static float s_px, s_pz, s_py, s_yaw;
static float s_anim_dt;                // this frame's time for James' crossfades (0 while paused)
static float s_vel[2], s_turn_speed;   // last frame's velocity (units/s) and yaw rate (rad/s), for the camera
static bool s_gamecam_reset = true;

static char s_areas[MAX_AREAS][8];
static int s_nareas, s_area;
static char s_rooms[MAX_ROOMS][16];
static int s_nrooms, s_room;

static Room s_cur;
static bool s_loaded;
static Collision s_col;
static bool s_have_col;
static int s_autotest;                // debug.txt "autotest" (autotest_frame)
static int s_debug_itemget[8], s_debug_nitemget;   // debug.txt "itemget <id>": ItemGet before "results"
static int s_debug_results;           // debug.txt "results 1": the results screen right after start (2: Born From a Wish)
static Options s_opt;                 // options.txt, edited by the options screens (optmenu.c)
static char s_status[160];
static int s_render_mode;             // 0 textured, 1 flat colour per group, 2 vertex colour only
// The console test of the map's drawing (Options, Debug): each mode takes one part away, so a
// console shows which one draws what is wrong
#define MAP_TESTS 7
static int s_map_test;
static const char* const MAP_TEST_NAME[MAP_TESTS] = {
	"normal", "nearest filtering", "no texture", "no flashlight stage", "no fog", "flat colour, no fog",
	"this room only",
};
static int s_only_batch = -1;   // debug: draw just this batch
static bool s_opaque_only;      // debug (X in orbit mode)
static float s_orbit_speed = 0.01f;

enum { CAM_ORBIT, CAM_FLY, CAM_PLAYER, CAM_MODES };
enum { ST_TITLE, ST_GAME, ST_VIEWER };
static int s_state = ST_TITLE;
static int s_spawn_stage;        // debug.txt "stage": overrides the spawn map's stage
static float s_title_t;          // seconds on the title screen
static Texture s_title_tex;
static bool s_have_title;
typedef struct {
	int mode;
	float eye[3], yaw, pitch, orbit;
} Camera;
static Camera s_cam;

static void env_room_changed(void);   // lighting section below
static bool james_can_see(void);       // lighting section below

// Events: pending door warp (applied at the darkest point of the fade) and message pages
static bool s_keep_player;       // load_current keeps James where a warp put him
static EvAction s_warp;
static bool s_warp_pending;
static float s_fade;             // 0 clear .. 1 black
static float s_fade_target;      // where the fade goes when no warp is pending (stage programs)
#define FADE_RATE 3.0f            // a second: the port's own after doors and scenes
static float s_fade_rate = FADE_RATE;   // this fade's (FadeStart's length)
static const char* s_msg_page;   // current page of the shown message, NULL when none
static int s_last_event = -1;
static bool s_save_after_msg;    // a save point's message is up; prompt when it closes
static bool s_save_prompt;
static int s_slot;               // the save file Continue loads and saves go to (savescreen.c)
static int s_save_place = -1;    // the save point last used (its place name in the file list)
static bool s_debug_hud;
static bool s_dbg_txt_hud;       // debug.txt's debughud (the Debug tab's row is the other way on)
static int s_dbg_txt_shadow;      // debug.txt's shadowdebug
#define SAVE_PATH PACK_DIR "/save.dat"
static char s_panel[512];        // stage program panel (choices, puzzles), empty when none
static bool s_pt_shot, s_pt_quit;   // playtest driver: dump this frame, leave the main loop
static bool s_free_voice;        // demo_voice_free's track is playing (its subtitles show)
static int s_use_item;           // item chosen with "use" in the inventory, for the next event check
static int s_riddle = 1, s_action = 2;   // new game levels (debug.txt "riddle" / "action")
static char s_spawn_map[8];      // debug.txt "spawn"
static char s_debug_movie[24];   // debug.txt "movie <name>": played before the title
static char s_debug_demo[32];    // debug.txt "demo <key> [frame]": cutscene played after the spawn
static float s_debug_demo_at;
static float s_spawn[4];
static int s_spawn_mode;

static void list_areas(void)
{
	s_nareas = 0;
	DIR* d = opendir(PACK_DIR "/bg");
	if (!d)
		return;
	struct dirent* e;
	while ((e = readdir(d)) && s_nareas < MAX_AREAS)
		if (e->d_name[0] != '.' && strlen(e->d_name) < 8)
			strcpy(s_areas[s_nareas++], e->d_name);
	closedir(d);
	// simple sort for a stable order
	for (int i = 0; i < s_nareas; i++)
		for (int j = i + 1; j < s_nareas; j++)
			if (strcmp(s_areas[j], s_areas[i]) < 0) {
				char t[8];
				strcpy(t, s_areas[i]);
				strcpy(s_areas[i], s_areas[j]);
				strcpy(s_areas[j], t);
			}
}

static void room_bounds_load(void);

static void list_rooms(void)
{
	s_nrooms = 0;
	char path[128];
	snprintf(path, sizeof path, PACK_DIR "/bg/%s/rooms.txt", s_areas[s_area]);
	long n = 0;
	char* text = stream_take_file(path, &n);   // read ahead for a door into another area
	if (text) {
		char* t2 = realloc(text, n + 1);
		if (t2) {
			text = t2;
			text[n] = 0;
			for (char* line = strtok(text, "\r\n"); line && s_nrooms < MAX_ROOMS; line = strtok(NULL, "\r\n"))
				if (line[0] && strlen(line) < 16)
					strcpy(s_rooms[s_nrooms++], line);
		}
		free(text);
	} else {
		FILE* f = sys_open(path, "r");
		if (!f)
			return;
		char line[64];
		while (fgets(line, sizeof line, f) && s_nrooms < MAX_ROOMS) {
			line[strcspn(line, "\r\n")] = 0;
			if (line[0] && strlen(line) < 16)
				strcpy(s_rooms[s_nrooms++], line);
		}
		fclose(f);
	}
	room_bounds_load();
}

// ---------------------------------------------------------------- neighbouring rooms (open areas)
//
// The town, the forest and the lake are continuous grids of map tiles with no doors between them;
// the PC keeps the blocks around James resident (up to 8, 0x512d60). The port keeps the touching
// tiles within fog distance resident too: drawn, and merged into one collision set. The primary
// room (s_cur) is the one James stands in; it gives the light record and footstep materials.

#define MAX_NB 4
#define TILE_DISTANCE 7000.0f    // how near a touching tile has to be to load

// The blocks of the open areas' grids, and the indoor maps the PC loads. 0x494ef0 finds the block of a cell in one table per area
// (0x88e568 ca, 0x88e5c8 cb, 0x88e6a8 cc, 0x88e7d8 and 0x88e7f0 cd) and the PC loads only those
// (0x514070, 0x513700). The folders also hold maps that no cell names, and those are never
// streamed or stood in: ca02 (a grove whose roots are at height 0, 3000 above the cemetery lake's
// shore in ca13, so its trunks hung in the air over James), cb90 (a 500 unit quad) and cb99 (a dark
// sphere 5000 across) at the origin, where cb99 drew a black wedge over the street by cb03, and the
// empty cc58, cc59 and cd10.
static const struct { char area[3]; u8 n; u8 r[10][2]; } k_grid[] = {
	{ "ca", 2, { { 3, 4 }, { 8, 28 } } },
	{ "cb", 10, { { 2, 5 }, { 7, 7 }, { 10, 14 }, { 18, 22 }, { 25, 31 }, { 33, 39 }, { 41, 42 }, { 44, 47 },
	              { 49, 55 }, { 57, 69 } } },
	{ "cc", 3, { { 1, 57 }, { 60, 77 }, { 99, 99 } } },
	{ "cd", 3, { { 1, 2 }, { 4, 6 }, { 11, 11 } } },
	// indoors: the maps of every room (0x88e210, four bytes a room) of glb 9 and 13. ap62 and ru65 are in no
	// room's list and have no collision or camera: ap62's untextured planes, 270000 units across, stood as a
	// black wall in Wood Side's 3F hall (x 42831, reported from play), ru65 in the flooded elevator's room
	{ "ap", 2, { { 1, 61 }, { 64, 111 } } },
	{ "ru", 2, { { 1, 64 }, { 69, 76 } } },
};

static bool block_in_grid(const char* area, const char* room)
{
	for (size_t i = 0; i < sizeof k_grid / sizeof k_grid[0]; i++) {
		if (strcmp(area, k_grid[i].area))
			continue;
		int b = atoi(room + 2);
		for (int k = 0; k < k_grid[i].n; k++)
			if (b >= k_grid[i].r[k][0] && b <= k_grid[i].r[k][1])
				return true;
		return false;
	}
	return true;   // not an open area
}

static Room s_nb[MAX_NB];
static Collision s_nb_col[MAX_NB];
static int s_nb_idx[MAX_NB];         // index into s_rooms
static int s_nnb;
static Collision s_col_room;         // the primary room's own collision; s_col is the merged set
static float s_room_bb[MAX_ROOMS][6];

static void room_bounds_load(void)
{
	bool idx = areaidx_load(PACK_DIR, s_areas[s_area]);   // one file for the whole area
	for (int i = 0; i < s_nrooms; i++) {
		if (idx && areaidx_bounds(s_rooms[i], s_room_bb[i]))
			continue;
		char path[192];
		snprintf(path, sizeof path, PACK_DIR "/bg/%.7s/%.15s.s3m", s_areas[s_area], s_rooms[i]);
		memset(s_room_bb[i], 0, sizeof s_room_bb[i]);
		FILE* f = sys_open(path, "rb");
		if (!f)
			continue;
		if (fseek(f, 8, SEEK_SET) || fread(s_room_bb[i], sizeof s_room_bb[i], 1, f) != 1)
			memset(s_room_bb[i], 0, sizeof s_room_bb[i]);
		fclose(f);
	}
}

static bool room_has_bounds(int i) { return s_room_bb[i][3] > s_room_bb[i][0] && s_room_bb[i][5] > s_room_bb[i][2]; }

static bool room_is_block(int j) { return block_in_grid(s_areas[s_area], s_rooms[j]); }

static bool rooms_touch(int i, int j)
{
	const float* a = s_room_bb[i];
	const float* b = s_room_bb[j];
	if (!room_has_bounds(i) || !room_has_bounds(j))
		return false;
	float gx = fmaxf(a[0], b[0]) - fminf(a[3], b[3]), gz = fmaxf(a[2], b[2]) - fminf(a[5], b[5]);
	return gx < 100.0f && gz < 100.0f;
}

static float room_dist(int i, float x, float z)
{
	const float* b = s_room_bb[i];
	float dx = x < b[0] ? b[0] - x : x > b[3] ? x - b[3] : 0.0f;
	float dz = z < b[2] ? b[2] - z : z > b[5] ? z - b[5] : 0.0f;
	return sqrtf(dx * dx + dz * dz);
}

static void collision_rebuild(void)
{
	const Collision* parts[1 + MAX_NB];
	int n = 0;
	if (s_col_room.n_floors || s_col_room.n_walls)
		parts[n++] = &s_col_room;
	for (int i = 0; i < s_nnb; i++)
		parts[n++] = &s_nb_col[i];
	s_have_col = n > 0 && col_merge(&s_col, parts, n);
}

static void residents_keep(void)
{
	const Room* rooms[1 + MAX_NB];
	int n = 0;
	if (s_loaded)
		rooms[n++] = &s_cur;
	for (int i = 0; i < s_nnb; i++)
		rooms[n++] = &s_nb[i];
	texcache_keep(rooms, n);
}

static void neighbour_free(int k)
{
	room_free(&s_nb[k]);
	col_free(&s_nb_col[k]);
	s_nb[k] = s_nb[s_nnb - 1];
	s_nb_col[k] = s_nb_col[s_nnb - 1];
	s_nb_idx[k] = s_nb_idx[s_nnb - 1];
	s_nnb--;
}

// Tiles dropped while walking wait here until the next gfx_begin has waited for the GPU,
// which may still be drawing the last frame with them. Freeing them at once meant a wait
// in the middle of the update, 13 ms of it and a dropped frame (port/PERFORMANCE.md). The
// texture cache trim waits with them, since it would delete their textures too.
static Room s_dead[MAX_NB];
static Collision s_dead_col[MAX_NB];
static int s_ndead;
static bool s_keep_due;

static void neighbour_retire(int k)
{
	if (s_ndead == MAX_NB) {             // cannot happen with MAX_NB tiles, but stay safe
		gfx_finish();
		neighbour_free(k);
		return;
	}
	s_dead[s_ndead] = s_nb[k];
	s_dead_col[s_ndead++] = s_nb_col[k];
	s_nb[k] = s_nb[s_nnb - 1];
	s_nb_col[k] = s_nb_col[s_nnb - 1];
	s_nb_idx[k] = s_nb_idx[s_nnb - 1];
	s_nnb--;
}

// Right after the game's gfx_begin (the previous frame is done).
static void neighbours_reap(void)
{
	while (s_ndead) {
		s_ndead--;
		room_free(&s_dead[s_ndead]);
		col_free(&s_dead_col[s_ndead]);
	}
	if (s_keep_due) {
		s_keep_due = false;
		residents_keep();
	}
}

// A tile from the reader thread whose textures go into the cache a few a frame before it joins
static StreamJob* s_join;
static bool s_join_warm;             // its textures are all in the cache

static void neighbours_clear(void)
{
	if (s_join) {
		stream_release(s_join);
		s_join = NULL;
		s_join_warm = false;
	}
	if (s_nnb || s_ndead)
		gfx_finish();     // the GPU may still be reading them
	while (s_nnb)
		neighbour_free(s_nnb - 1);
	neighbours_reap();
}

// Whether a tile the reader thread has read is still wanted.
static bool neighbour_job_wanted(const StreamJob* j, const int* want, int nwant)
{
	bool wanted = !strcmp(j->area, s_areas[s_area]) && s_nnb < MAX_NB;
	for (int k = 0; k < s_nnb && wanted; k++)
		wanted = s_nb_idx[k] != j->key;
	bool listed = false;
	for (int i = 0; i < nwant; i++)
		listed |= want[i] == j->key;
	return wanted && listed;
}

// Adds a tile the reader thread has read (stream.c); false when it is not wanted any more.
static bool neighbour_add_job(StreamJob* j, const int* want, int nwant)
{
	bool wanted = neighbour_job_wanted(j, want, nwant), listed = wanted;
	char err[128];
	int k = s_nnb;
	u64 t0 = sys_time();
	if (!wanted || !listed || !j->s3m ||
	    !room_load_mem(&s_nb[k], PACK_DIR, j->area, j->name, j->s3m, j->s3m_size, j->tex, j->ntex, err, sizeof err)) {
		if (wanted && listed)
			j->s3m = NULL;               // room_load_mem freed it on failure
		stream_release(j);
		return false;
	}
	j->s3m = NULL;                       // room_load_mem took it
	col_load_mem(&s_nb_col[k], j->s3l, j->s3l_size);
	sfx_floor_put(j->name, j->sfm, j->sfm_size);   // NULL too: a tile without one is not looked for again
	j->sfm = NULL;
	s_nb_idx[k] = j->key;
	s_nnb++;
	perf_event(j->name, "tile joined: read %.1f ms on the reader thread, %d textures; %.1f ms on the main loop, %.0f away",
	           perf_ms(j->read_ticks), j->ntex, perf_ms(sys_time() - t0), room_dist(j->key, s_px, s_pz));
	stream_release(j);
	return true;
}

static bool s_stream_sync;           // debug.txt "streamsync 1": read tiles on the main loop (for comparison)
// A door warp's neighbouring tiles come in through the reader thread while the screen stays black
// (fade_update holds the fade until they are resident, at most ARRIVAL_MAX seconds), instead of
// being read in the one long frame of the room load (port/PERFORMANCE.md).
static bool s_async_arrival;         // set by apply_warp around its room load
static bool s_arrival;               // tiles of the last warp still on their way
static float s_arrival_t;
static int s_tiles_missing;          // wanted touching tiles that are not resident yet
#define ARRIVAL_MAX 6.0f             // 3 s was too short for a slow card (PERFORMANCE.md, Slow memory card)
#define READ_AHEAD_MAX 6.0f

// Loads the touching tiles near James and drops the far ones. Returns true when the set changed.
// sync: read the files now (room loads); otherwise the reader thread fetches them and they join a
// few frames later, so walking never waits for the memory card.
static bool stream_update_ex(bool sync)
{
	if (s_state != ST_GAME || !s_loaded)
		return false;
	int want[MAX_NB], nwant = 0;
	float wdist[MAX_NB];
	for (int j = 0; j < s_nrooms; j++) {
		if (j == s_room || !rooms_touch(s_room, j))
			continue;
		if (!room_is_block(j))
			continue;                    // not a block of the grid (ca02, cb90, cb99)
		float d = room_dist(j, s_px, s_pz);
		if (d > TILE_DISTANCE)
			continue;
		int k = nwant < MAX_NB ? nwant++ : -1;
		if (k < 0) {              // keep the nearest few
			int far = 0;
			for (int i = 1; i < nwant; i++)
				if (wdist[i] > wdist[far]) far = i;
			if (wdist[far] <= d)
				continue;
			k = far;
		}
		want[k] = j, wdist[k] = d;
	}
	bool changed = false;
	for (int k = s_nnb - 1; k >= 0; k--) {
		bool keep = false;
		for (int i = 0; i < nwant; i++)
			keep |= want[i] == s_nb_idx[k];
		if (!keep) {
			neighbour_retire(k);         // freed after the next gfx_begin
			changed = true;
		}
	}
	if (!sync) {
		// A tile's textures go into the cache first, about 2 ms of them a frame, and its geometry
		// joins in the frame after the last one, so no single frame takes all of a tile.
		u64 t0 = sys_time();
		while (s_join || (s_join = stream_take()) != NULL) {
			if (!neighbour_job_wanted(s_join, want, nwant) || !s_join->s3m) {
				neighbour_add_job(s_join, want, nwant);   // hands it back
				s_join = NULL;
				continue;
			}
			if (!s_join_warm) {
				s_join_warm = room_tex_warm(PACK_DIR, s_join->area, s_join->tex, s_join->ntex,
				                            t0 + SYS_SECOND / 500);
				break;                   // the geometry in a frame of its own
			}
			changed |= neighbour_add_job(s_join, want, nwant);
			s_join = NULL;
			s_join_warm = false;
			break;                       // one tile a frame
		}
		perf_part("join", t0);
	}
	s_tiles_missing = 0;
	for (int i = 0; i < nwant && s_nnb < MAX_NB; i++) {
		bool have = false;
		for (int k = 0; k < s_nnb; k++)
			have |= s_nb_idx[k] == want[i];
		if (have)
			continue;
		if (!sync && stream_request(want[i], s_areas[s_area], s_rooms[want[i]])) {
			s_tiles_missing++;
			continue;                    // the reader thread fetches it
		}
		char err[128], cpath[192];
		int k = s_nnb;
		u64 t0 = sys_time();
		if (!room_load(&s_nb[k], PACK_DIR, s_areas[s_area], s_rooms[want[i]], err, sizeof err))
			continue;
		snprintf(cpath, sizeof cpath, PACK_DIR "/bg/%.7s/%.15s.s3l", s_areas[s_area], s_rooms[want[i]]);
		col_load(&s_nb_col[k], cpath);
		perf_event(s_rooms[want[i]], "tile loaded on the main loop: %.1f ms", perf_ms(sys_time() - t0));
		s_nb_idx[k] = want[i];
		s_nnb++;
		changed = true;
	}
	if (changed) {
		u64 t0 = sys_time();
		collision_rebuild();
		perf_part("col", t0);
		t0 = sys_time();
		if (s_ndead)
			s_keep_due = true;           // with the dropped tiles, after the GPU is done
		else
			residents_keep();
		perf_part("keep", t0);
	}
	return changed;
}


// James walked out of the primary tile into a resident neighbour: swap their roles, no reload.
static void primary_update(void)
{
	if (s_state != ST_GAME || !s_loaded || !s_nnb)
		return;
	if (room_dist(s_room, s_px, s_pz) == 0.0f)
		return;
	for (int k = 0; k < s_nnb; k++) {
		if (room_dist(s_nb_idx[k], s_px, s_pz) > 0.0f)
			continue;
		Room r = s_cur;
		s_cur = s_nb[k], s_nb[k] = r;
		Collision c = s_col_room;
		s_col_room = s_nb_col[k], s_nb_col[k] = c;
		int idx = s_room;
		s_room = s_nb_idx[k], s_nb_idx[k] = idx;
		snprintf(s_status, sizeof s_status, "%s/%s", s_areas[s_area], s_rooms[s_room]);
		u64 t0 = sys_time();
		sfx_floor_load(s_rooms[s_room]);
		perf_part("floor", t0);
		t0 = sys_time();
		env_room_changed();
		perf_part("env", t0);
		stream_update_ex(s_stream_sync);   // the new far side comes in through the reader thread
		return;
	}
}

static void camera_reset(void)
{
	s_cam.orbit = s_orbit_speed == 0.0f ? 0.2f : 0.0f;
	s_cam.eye[0] = (s_cur.bbox_min[0] + s_cur.bbox_max[0]) * 0.5f;
	s_cam.eye[1] = s_cur.bbox_max[1] - 0.62f * (s_cur.bbox_max[1] - s_cur.bbox_min[1]);   // Y points down
	s_cam.eye[2] = (s_cur.bbox_min[2] + s_cur.bbox_max[2]) * 0.5f;
	s_cam.yaw = 0.0f;
	s_cam.pitch = 0.0f;
	if (s_keep_player)
		return;
	// spawn James on walkable floor near the middle of the room (Y down: floors have the largest y)
	s_px = (s_cur.bbox_min[0] + s_cur.bbox_max[0]) * 0.5f;
	s_pz = (s_cur.bbox_min[2] + s_cur.bbox_max[2]) * 0.5f;
	s_py = s_cur.bbox_max[1];
	if (s_have_col)
		col_spawn(&s_col, s_px, s_pz, &s_px, &s_py, &s_pz);
}

static const char* area_music(const char* area)
{
	// Placeholder until the stages' bgm_control code is ported: one track per building.
	if (!strcmp(area, "ap")) return PACK_DIR "/sound/adx/apart/bgm_101.aix";
	if (!strcmp(area, "hp")) return PACK_DIR "/sound/adx/hospital/bgm_100.aix";
	if (!strcmp(area, "ps")) return PACK_DIR "/sound/adx/prison/bgm_107.aix";
	if (!strcmp(area, "rr") || !strcmp(area, "ru")) return PACK_DIR "/sound/adx/hotel/bgm_108.aix";
	if (!strcmp(area, "ma")) return PACK_DIR "/sound/adx/mansion/bgm_104.aix";
	if (!strcmp(area, "cd") || !strcmp(area, "ob")) return PACK_DIR "/sound/adx/forest/bgm_022.adx";
	if (area[0] == 'c') return PACK_DIR "/sound/adx/town/bgm_005.adx";
	return NULL;
}

static void load_current(void)
{
	neighbours_clear();
	stream_flush(s_nareas ? s_areas[s_area] : "");
	if (s_loaded) {
		gfx_finish();     // the GPU may still be reading the old buffers
		room_free(&s_cur);
		s_loaded = false;
	}
	if (!s_nrooms) {
		snprintf(s_status, sizeof s_status, "no rooms in area %s", s_nareas ? s_areas[s_area] : "-");
		return;
	}
	char err[128];
	if (s_have_col) {
		col_free(&s_col);
		s_have_col = false;
	}
	char cpath[160];
	snprintf(cpath, sizeof cpath, PACK_DIR "/bg/%s/%s.s3l", s_areas[s_area], s_rooms[s_room]);
	u64 t0 = sys_time();
	// the files the reader thread fetched while the door faded out (warp_prefetch), if any
	StreamJob* pre = stream_take_named(s_areas[s_area], s_rooms[s_room]);
	stream_drop_prefetch();
	perf_part("ld_wait", t0);
	t0 = sys_time();
	col_free(&s_col_room);
	if (pre && pre->s3l)
		col_load_mem(&s_col_room, pre->s3l, pre->s3l_size);
	else
		col_load(&s_col_room, cpath);
	collision_rebuild();
	if (pre && pre->sfm) {
		sfx_floor_put(s_rooms[s_room], pre->sfm, pre->sfm_size);
		pre->sfm = NULL;
	}
	sfx_floor_load(s_rooms[s_room]);
	perf_part("ld_col", t0);
	t0 = sys_time();
	if (pre && pre->s3m) {
		s_loaded = room_load_mem(&s_cur, PACK_DIR, s_areas[s_area], s_rooms[s_room], pre->s3m, pre->s3m_size,
		                         pre->tex, pre->ntex, err, sizeof err);
		pre->s3m = NULL;                 // room_load_mem took it
	} else {
		s_loaded = room_load(&s_cur, PACK_DIR, s_areas[s_area], s_rooms[s_room], err, sizeof err);
	}
	if (pre)
		stream_release(pre);
	perf_part("ld_room", t0);
	if (s_loaded) {
		snprintf(s_status, sizeof s_status, "%s/%s", s_areas[s_area], s_rooms[s_room]);
		camera_reset();
		t0 = sys_time();
		// touching tiles of open areas, before enemies are placed on them; after a door warp they
		// come in behind the black screen instead (s_arrival)
		bool async = s_async_arrival && !s_stream_sync;
		if (!stream_update_ex(!async))
			residents_keep();
		if (async && s_tiles_missing) {
			s_arrival = true;
			s_arrival_t = 0.0f;
		}
		perf_part("ld_tiles", t0);
		t0 = sys_time();
		enemy_james_at(s_px, s_pz);
		enemy_room_enter(ev_stage(), s_have_col ? &s_col : NULL);
		blood_clear();
		mist_clear();
		shells_clear();
		gunsmoke_clear();
		tvglass_clear();
		roomfx_room_loaded();     // 0x401480 -> 0x4c71b0: the room's effects start again
		water_reset();            // and the room's water (water.c)
		water_in_reset();
		perf_part("ld_enemy", t0);
		t0 = sys_time();
		gamecam_load_area(PACK_DIR, s_areas[s_area], (const char (*)[16])s_rooms, s_nrooms);
		perf_part("ld_cam", t0);
		t0 = sys_time();
		env_room_changed();
		perf_part("ld_env", t0);
		mem_log(s_status);
		static char playing_area[8];
		if (!bgm_ready() && strcmp(playing_area, s_areas[s_area])) {
			snprintf(playing_area, sizeof playing_area, "%s", s_areas[s_area]);
			const char* m = area_music(s_areas[s_area]);
			if (m) audio_play_music(m, 0.8f);
			else audio_stop_music();
		}
	} else {
		snprintf(s_status, sizeof s_status, "%s", err);
		sys_log("room %s/%s not loaded: %s", s_areas[s_area], s_rooms[s_room], err);
	}
}

// Loads the room named by a bg map ("ap38" is area "ap"), keeping the player position when asked.
static bool goto_map(const char* map, bool keep_player)
{
	int area = -1;
	for (int i = 0; i < s_nareas; i++)
		if (!strncmp(s_areas[i], map, strlen(s_areas[i])))
			area = i;
	if (area < 0)
		return false;
	if (area != s_area) {
		s_area = area;
		u64 t0 = sys_time();
		list_rooms();
		perf_part("ld_list", t0);
	}
	int room = -1;
	for (int i = 0; i < s_nrooms; i++)
		if (!strcmp(s_rooms[i], map))
			room = i;
	if (room < 0)
		return false;
	s_room = room;
	s_keep_player = keep_player;
	load_current();
	s_keep_player = false;
	return s_loaded;
}

// Stage for the room being shown (the viewer can jump anywhere; doors set it directly).
static void stage_for_room(void)
{
	if (!s_nrooms)
		return;
	int st = ev_stage_for_map(s_rooms[s_room]);
	if (st && st != ev_stage())
		ev_load_stage(st);
}

static void show_message(const char* text)
{
	text = ev_msg_expand(text);      // ff e0..ff e3 inserted values, ff f6 dropped
	s_msg_page = text && *text ? text : NULL;
	playtest_message(s_msg_page);
}

// Page through the message with A; returns true while a message is up (player frozen).
static bool message_update(u32 down)
{
	if (!s_msg_page)
		return false;
	if (down & PAD_CROSS) {
		const char* next = strchr(s_msg_page, '\f');
		show_message(next ? next + 1 : NULL);
		if (!s_msg_page && s_save_after_msg) {
			s_save_after_msg = false;
			s_save_prompt = true;
			sfx_play(SFX_SAVE_POINT, 1.0f, 0.0f);
		}
	}
	return true;
}

static int room_at(float x, float z);

// A door warp's destination room: its files are read on the tile reader thread while the screen
// fades out, and load_current takes them from there (stream_take_named).
static int map_area(const char* map)
{
	int area = -1;
	for (int i = 0; i < s_nareas; i++)
		if (!strncmp(s_areas[i], map, strlen(s_areas[i])))
			area = i;
	return area;
}

static float s_warp_wait;            // time the black screen has waited for the prefetch

// ...and, when the stage changes, its event files and the enemy models it needs (they used to be
// read in the black frame of the load, 60..120 and up to 400 ms)
static void warp_prefetch(const char* map, int stage, const float* pos)
{
	s_warp_wait = 0.0f;
	if (s_stream_sync)
		return;
	int area = map[0] ? map_area(map) : -1;
	stream_set_draft(true);
	if (area >= 0)
		stream_request(STREAM_PREFETCH, s_areas[area], map);
	if (area >= 0 && area != s_area) {
		char path[96];
		snprintf(path, sizeof path, PACK_DIR "/bg/%s/rooms.txt", s_areas[area]);
		stream_want_file(path);
		snprintf(path, sizeof path, PACK_DIR "/bg/%s/area.idx", s_areas[area]);
		stream_want_file(path);
	}
	if (stage != ev_stage()) {
		char path[96];
		snprintf(path, sizeof path, PACK_DIR "/events/s%02d.s3e", stage);
		stream_want_file(path);
		char name[16];
		snprintf(name, sizeof name, "s%02d.msg", stage);
		ev_msg_path(path, sizeof path, name);     // in the chosen language, as ev_load_stage reads it
		stream_want_file(path);
	}
	enemy_prefetch_stage(stage, stream_want_file);
	stagemdl_prefetch(stage, pos[0], pos[2], stream_want_file);   // the models placed near the arrival
}

// The black screen waits (frames keep coming) until the prefetch is in, at most READ_AHEAD_MAX, so the
// room load itself only does the GPU side.
static bool warp_ready(float dt)
{
	int area = s_warp.map[0] ? map_area(s_warp.map) : -1;
	bool busy = (area >= 0 && stream_named_busy(s_areas[area], s_warp.map)) || stream_files_busy();
	if (s_warp_wait >= READ_AHEAD_MAX || !busy) {
		perf_event("warp", "%s: read ahead %s after %.2f s of black", s_warp.map[0] ? s_warp.map : "-",
		           busy ? "NOT in" : "in", s_warp_wait);
		return true;
	}
	s_warp_wait += dt;
	return false;
}

// An open-area door's tile: the PC loads the destination stage's own blocks (table 0x8885a0 by
// Stage_Data.glb_crd: 1 ca, 2 cb, 3 cc, 4 and 17 cd) and stands James on the one under the arrival
// point. The pack's door records name the tile its converter found there in any folder (Blue Creek's
// way out to town west says cb02, town east's flat copy of the square walled at x 20000, where the
// PC has cc11's street): the tile of the stage's own folder under the point.
// The same for the rooms the endings move their stage to (EvProgChangeMaryRoom, glb 0xe qp and 0xf
// qt): the converter read the door after it in the stage's own ru, where the PC finds qp01 / qt01.
static void warp_area_tile(void)
{
	int glb = ev_glb_crd();
	const char* f = glb == 1 ? "ca" : glb == 2 ? "cb" : glb == 3 ? "cc" : glb == 4 || glb == 17 ? "cd" :
	                glb == 14 ? "qp" : glb == 15 ? "qt" : NULL;
	const char* m = s_warp.map;
	bool tiles = glb <= 4 || glb == 17;
	if (!f || (tiles && (m[0] != 'c' || m[1] < 'a' || m[1] > 'd')) || !strncmp(m, f, 2) ||
	    (s_warp.pos[0] == 0.0f && s_warp.pos[2] == 0.0f))
		return;
	char path[96], line[32];
	bool found = false;
	snprintf(path, sizeof path, PACK_DIR "/bg/%s/rooms.txt", f);
	FILE* rf = sys_open(path, "r");
	if (!rf)
		return;
	while (fgets(line, sizeof line, rf)) {
		line[strcspn(line, "\r\n")] = 0;
		if (!block_in_grid(f, line))
			continue;
		snprintf(path, sizeof path, PACK_DIR "/bg/%s/%.15s.s3m", f, line);
		FILE* mf = sys_open(path, "rb");
		float bb[6];
		bool ok = mf && fseek(mf, 8, SEEK_SET) == 0 && fread(bb, sizeof bb, 1, mf) == 1;
		if (mf)
			fclose(mf);
		if (ok && s_warp.pos[0] >= bb[0] && s_warp.pos[0] <= bb[3] && s_warp.pos[2] >= bb[2] && s_warp.pos[2] <= bb[5]) {
			// The tiles' boxes overlap at their edges: Wood Side's gate (stage 5 event 14, to stage 13) arrives
			// 250 past the gate, inside the boxes of both the street's cb45 and the courtyard's cb46, and the
			// first one listed, the street, put James back outside and further down (console). The tile that
			// has floor under the point is the one; the first whose box holds it stays the answer when none has.
			Collision c;
			float fy;
			snprintf(path, sizeof path, PACK_DIR "/bg/%s/%.15s.s3l", f, line);
			bool floor = col_load(&c, path);
			if (floor) {
				floor = col_floor(&c, s_warp.pos[0], s_warp.pos[2], s_warp.pos[1], 3000.0f, &fy);
				col_free(&c);
			}
			if (floor || !found)
				snprintf(s_warp.map, sizeof s_warp.map, "%.7s", line);
			found = true;
			if (floor)
				break;
		}
	}
	fclose(rf);
}

static void apply_warp(void)
{
	s_gamecam_reset = true;
	s_async_arrival = true;
	u64 t0 = sys_time();
	if (s_warp.stage != ev_stage())
		ev_load_stage(s_warp.stage);
	perf_crumb("door: stage loaded");
	warp_area_tile();
	perf_part("ld_stage", t0);
	s_px = s_warp.pos[0];
	s_py = s_warp.pos[1];
	s_pz = s_warp.pos[2];
	if (!s_warp.keep_facing)
		s_yaw = s_warp.facing;
	char area_map[8];
	if (s_warp.map[0]) {
		if (!goto_map(s_warp.map, true))
			load_current();
	} else if (ev_map_of_stage(s_warp.stage, area_map) && goto_map(area_map, true)) {
		int r = room_at(s_warp.pos[0], s_warp.pos[2]);
		if (r >= 0 && r != s_room) {
			s_room = r;
			s_keep_player = true;
			load_current();
			s_keep_player = false;
		}
	} else {
		load_current();
	}
	if (s_have_col) {
		float ny;
		if (col_floor(&s_col, s_px, s_pz, s_py, 600.0f, &ny))
			s_py = ny;
		else
			col_spawn(&s_col, s_px, s_pz, &s_px, &s_py, &s_pz);
	}
	s_async_arrival = false;
	perf_crumb("door: room loaded");
	if (s_opt.camera == 1 || s_opt.lens_flare) {   // the rays of the behind camera and the flare find it ready (camray.h)
		camray_warm(&s_cur);
		for (int i = 0; i < s_nnb; i++)
			camray_warm(&s_nb[i]);
	}
	u64 ts = sys_time();
	stagemdl_preload(ev_stage(), s_px, s_pz);   // the placed models in range, behind the fade
	perf_part("ld_stagemdl", ts);
	stream_drop_files();                 // read ahead for enemies that did not come after all
	bgm_warped();                        // SeBgmChange runs while the PC loads (0x401fc0)
}

// debug.txt "memtest N": warps through ten rooms of different areas N times, one every 150 frames
// through the same fade and prefetch as a door, logging the free memory after each, so a leak
// across room changes shows as a falling column in mem.txt between rounds.
static int s_memtest, s_memtest_step;
static bool s_perflog, s_memlog;

static void memtest_step(u32 frame)
{
	static const struct { int stage; const char* map; float x, z, yaw; } dest[10] = {
		{ 6, "ap06", -49648, -66025, 90 }, { 5, "cb03", 17893, 18124, 166 }, { 2, "er05", 9950, 9100, 0 },
		{ 15, "bw05", -17537, 19000, -90 }, { 37, "ps189", 100000, -101140, 0 }, { 42, "rr91", 60000, 21975, 0 },
		{ 6, "ap38", -20024, 101015, 180 }, { 27, "hp230", 19600, -260505, 0 }, { 14, "ca14", -10000, -8000, 0 },
		{ 40, "rr49", -130000, 59250, 0 },
	};
	// one step 150 frames after the last door is through (fade, read ahead and arrival), so a slow
	// memory card (debug.txt "sdthrottle") does not stack the warps
	static u32 s_next = 120;
	if (s_memtest <= 0 || s_state != ST_GAME)
		return;
	if (s_warp_pending || s_arrival || s_fade > s_fade_target + 0.02f)
		s_next = frame + 150;
	if (frame < s_next)
		return;
	s_next = frame + 150;
	if (s_memtest_step >= s_memtest * 10) {
		if (s_memtest_step++ == s_memtest * 10)
			mem_log("memtest done");
		return;
	}
	int i = s_memtest_step++ % 10;
	memset(&s_warp, 0, sizeof s_warp);
	s_warp.kind = EV_WARP;
	s_warp.stage = dest[i].stage;
	snprintf(s_warp.map, sizeof s_warp.map, "%s", dest[i].map);
	s_warp.pos[0] = dest[i].x, s_warp.pos[2] = dest[i].z;
	s_warp.facing = dest[i].yaw * (float)M_PI / 180.0f;
	warp_prefetch(s_warp.map, s_warp.stage, s_warp.pos);   // the way a door goes: prefetch, fade out, load, fade in
	s_warp_pending = true;
}

// ---------------------------------------------------------------- the item screen (itemmenu.c)

static bool s_inv_open;

static int inv_list(int* items, int max)
{
	int n = 0;
	for (int i = 1; i < 256 && n < max; i++)
		if (i < 250 && (ev_item_count(i) > 0 || combat_owns_item(i)))
			items[n++] = i;
	return n;
}

// Healing items work anywhere (0x49e7e0): the health drink adds a quarter of the maximum, the
// first-aid kit half and the ampoule all of it, at once; what goes over the maximum counts for the
// ending. The ampoule also starts a 600 second timer (0x1f7d40c) during which the PC keeps James
// from tiring (his tired motions, which the port does not have). The item screen (0x471590 case 2)
// calls it the moment the item is chosen, not through the event check, and does nothing at full
// health.
static void heal_item(int item)
{
	const float heal[4] = { 0.0f, JAMES_HP_MAX * 0.25f, JAMES_HP_MAX * 0.5f, JAMES_HP_MAX };
	if (item < 1 || item > 3 || ev_item_count(item) <= 0 || combat_hp() >= JAMES_HP_MAX)
		return;
	ev_give_item(item, -1);
	if (combat_hp() + heal[item] > JAMES_HP_MAX)
		prog_score_overheal((combat_hp() + heal[item] - JAMES_HP_MAX) / JAMES_HP_MAX);
	float hp = combat_hp() + heal[item];
	combat_set_hp(hp > JAMES_HP_MAX ? JAMES_HP_MAX : hp);
	sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
}

// Y opens and closes the item list; D-pad picks, A examines (the game's own description).
// The item screen's Use: item alone, or with up to two marked items
// (0 = none) as the PC's "Combine" (0x46a790 / 0x49ea00): the combination's result id is used like
// an item by the next event check (trigger kinds 5, 6, 10), or "There's no use for just this." when
// the items do not combine. Closes the list.
static void inventory_use(int item, int mark0, int mark1)
{
	s_inv_open = false;
	if (mark0 || mark1) {
		int combo = ev_combine(item, mark0, mark1);
		if (combo)
			s_use_item = combo;
		else
			show_message(ev_item_message(17));
	} else if (item >= 1 && item <= 3) {
		heal_item(item);
	} else {
		s_use_item = item;
	}
}

// The PC's item screen (itemmenu.c): what it asks of the rest of the game
static void open_map(void);
static void open_memos(void);
static void options_open(bool scenes);
static bool s_paused, s_flash_on;
static int s_inv_last;

static void ui_fade_in(float sec);
static void ui_fade_out(float sec, void (*then)(void));
static bool ui_fading_out(void);
static void (*s_im_then)(void);
static void im_closed(void)
{
	s_inv_open = false;
	if (s_im_then)
		s_im_then();
	s_im_then = NULL;
}
static void im_leave(void (*then)(void))   // 0x475b80: out over half a second, 0x4ee620(1, 0.5)
{
	s_inv_last = itemmenu_current();
	s_im_then = then;
	ui_fade_out(0.5f, im_closed);
}
// Examine on a letter or a book (itemmenu.c read_page): the screen out, the picture and its text, then the
// item screen again once the text is closed (inventory_update)
static bool host_picture(const char* name);
static const char* s_read_pic;
static const char* s_read_text;
static bool s_reading;
static void read_show(void)
{
	host_picture(s_read_pic);
	show_message(s_read_text);
	s_reading = true;
}
static void im_read(const char* picture, const char* text)
{
	s_read_pic = picture, s_read_text = text;
	im_leave(read_show);
}
static void im_use(int it, int m0, int m1)
{
	s_inv_last = it;
	if (it >= 1 && it <= 3 && !m0 && !m1)
		heal_item(it);           // 0x471590 case 2: at once, and the screen stays
	else
		inventory_use(it, m0, m1);
}
static void im_power(int it)
{
	if (it == 18) {                  // 0x471590: the flashlight's switch
		s_flash_on = !s_flash_on;
		sfx_play(s_flash_on ? SFX_LIGHT_ON : SFX_LIGHT_OFF, 0.8f, 0.0f);
	} else if (it == 19)
		radio_toggle();
}
static bool im_power_on(int it) { return it == 18 ? s_flash_on : it == 19 ? radio_on() : true; }
static void im_reload(int it) { combat_reload_item(it); }
static void im_options(void)         // comes back to the pause menu, as its Options row does
{
	s_paused = true;
	options_open(false);
}
static void im_memos(void)
{
	if (!prog_running())
		open_memos();
}
static void (*s_shelf_put)(int item);    // the hotel's shelf waits on the item screen (prog_hotel.c)
static void im_shelf(int it)
{
	if (combat_weapon_item() == it)      // 0x47180b: put down with it
		combat_equip_item(it);
	if (s_shelf_put)
		s_shelf_put(it);
}
static const ItemMenuHost s_im_host = { im_use, im_power, im_power_on, im_reload, im_leave, im_options, im_memos, open_map, im_read, im_shelf };

static bool inventory_update(u32 down)
{
	if (s_inv_open) {
		if (!ui_fading_out())
			itemmenu_update(down, pad_held());
		return true;
	}
	if (s_reading) {                     // back to the item screen once the text is closed
		if (s_msg_page)
			return false;
		s_reading = false;
		host_picture(NULL);
		down |= PAD_SQUARE;
	}
	if (down & PAD_SQUARE) {
		sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
		s_inv_open = true;
		// a file saved before the two were given (0x49e980) gets them here
		if (prog_chapter() == 0) {
			if (ev_item_count(20) <= 0)
				ev_give_item(20, 1);
			if (ev_item_count(21) <= 0)
				ev_give_item(21, 1);
		}
		itemmenu_init(PACK_DIR, prog_chapter());
		itemmenu_open(&s_im_host, s_inv_last);
		ui_fade_in(0.5f);            // 0x475b80: black, then in over half a second, 0x4ee620(4, 0.5)
	}
	return false;
}

static bool host_shelf(void (*put)(int item))
{
	if (!s_shelf_put) {
		s_shelf_put = put;
		itemmenu_shelf(true);
		inventory_update(PAD_SQUARE);
		return false;
	}
	if (s_inv_open || s_reading)
		return false;
	s_shelf_put = NULL;
	itemmenu_shelf(false);
	return true;
}

static void ui_draw(Texture* tex, const MapVert* v, int n, u32 rgba);

static void inventory_draw_top(void)
{
	if (s_inv_open && font_ready())
		itemmenu_draw();
}


// The reach assist's line of sight (events.h): nothing of the room's collision between James and
// (x, z) at his chest's height, as his head's look test has it (combat.c clear_line_to).
static bool james_clear_to(float x, float z)
{
	if (!s_have_col)
		return true;
	float ex = x, ez = z, d = hypotf(x - s_px, z - s_pz);
	col_clamp_ray(&s_col, s_px, s_pz, &ex, &ez, s_py - 900.0f);
	return hypotf(ex - s_px, ez - s_pz) >= d - 1.0f;
}

static void events_update(u32 down, bool free_hands)
{
	if (s_warp_pending || s_autotest)
		return;
	EvPlayer p = { s_px, s_py, s_pz, s_yaw, (down & PAD_CROSS) != 0, free_hands ? s_use_item : 0, james_can_see(), chrlight_lit, james_clear_to };
	EvAction a;
	int used = p.use_item;
	if (free_hands)
		s_use_item = 0;                 // an item used with the weapon up waits for it to come down
	if (!ev_update(&p, &a)) {
		if (used && combat_equip_item(used)) {
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
		} else if (used >= 1 && used <= 3) {
			// a healing item never reaches the event check (inventory_use applies it at once), but
			// a playtest "use" can: it heals the same way and is never "can't use"
			heal_item(used);
		} else if (used) {
			show_message(ev_item_message(16));     // "It looks like I can't use that here."
		}
		return;
	}
	s_last_event = a.event;
	if (a.kind == EV_WARP || a.kind == EV_MESSAGE || a.kind == EV_SAVE)
		combat_put_down();              // 0x48e220, 0x48c040 and 0x48c1c0 hold him too
	float feet[3] = { s_px, s_py, s_pz };
	if (a.kind == EV_WARP) {
		s_warp = a;
		s_warp_pending = true;
		warp_prefetch(a.map, a.stage, a.pos);
		sfx_door_open(a.door_sound, feet);
	} else if (a.kind == EV_MESSAGE) {
		show_message(a.text);
		if (a.door_sound)
			sfx_door_result(a.door_sound, (SfxDoor)a.door_slot, feet);
		else if (a.event < 0)
			sfx_play(SFX_ITEM_PICKUP, 1.0f, 0.0f);
	} else if (a.kind == EV_SAVE) {
		s_save_place = a.save_point;
		show_message(a.text);
		if (s_msg_page) {
			s_save_after_msg = true;
		} else {
			s_save_prompt = true;
			sfx_play(SFX_SAVE_POINT, 1.0f, 0.0f);
		}
	}
}

// ---------------------------------------------------------------- save files

typedef struct {
	char magic[4];       // "SH3S"
	u32 version;         // 2 (item counts)
	u32 stage;
	char map[8];
	float pos[3], yaw;
	u8 events[EV_STATE_SIZE];
	u8 prog[PROG_STATE_SIZE];   // version 3: stage program state (puzzle answers, levels)
	u8 killed[ENEMY_KILLED_BYTES];   // version 4: dead enemies (Enemy_List ids)
	float hp;                        // version 4: James' health
	u8 clear_save;                   // version 5: 1 for clear data (the PC's 0x1dbeb87 = 0xff)
	u8 clear[3];                     // version 5: the clear data it carries (prog_clear_get)
	u8 place;                        // version 6: the save point (m_card_x_msg_e.mes place name)
	u8 weapon;                       // the weapon in hand (0x1f7d409): 0 not saved (older files),
	                                 // 0xff bare hands, else its item
	u8 radio;                        // 0x80, 0x10 switched on, its level 0..15 (0x1f7d407, 0x1f7d408); 0 not saved (older files)
	u8 pad;
	float boat[2];                   // version 7: the boat stage's time and top speed (prog_boat_get)
} SaveFile;

// Bytes of each save version (older ones are prefixes of the current layout).
#define SAVE_V2_SIZE (offsetof(SaveFile, prog))
#define SAVE_V3_SIZE (offsetof(SaveFile, killed))
#define SAVE_V4_SIZE (offsetof(SaveFile, clear_save))
#define SAVE_V5_SIZE (offsetof(SaveFile, place))
#define SAVE_V6_SIZE (offsetof(SaveFile, boat))

// The save files (savescreen.c): file 1 is save.dat, as when there was one, the others save2.dat
// .. save10.dat (s_slot, s_save_place are with the other event state above).
static void slot_path(int slot, char* out, size_t size)
{
	if (slot <= 0)
		snprintf(out, size, "%s", SAVE_PATH);
	else
		snprintf(out, size, PACK_DIR "/save%d.dat", slot + 1);
}

static FILE* slot_open(int slot, const char* mode)
{
	char path[64];
	slot_path(slot, path, sizeof path);
	return sys_open(path, mode);
}
// The game as it stands now
static void save_fill(SaveFile* sv)
{
	memset(sv, 0, sizeof *sv);
	memcpy(sv->magic, "SH3S", 4);
	sv->version = 7;
	sv->place = s_save_place >= 0 ? (u8)s_save_place : 0xff;
	sv->stage = ev_stage();
	snprintf(sv->map, sizeof sv->map, "%s", s_nrooms ? s_rooms[s_room] : "");
	sv->pos[0] = s_px, sv->pos[1] = s_py, sv->pos[2] = s_pz, sv->yaw = s_yaw;
	ev_state_get(sv->events);
	prog_state_get(sv->prog);
	prog_boat_get(sv->boat);
	enemy_killed_get(sv->killed);
	sv->hp = combat_hp();
	sv->radio = (u8)(0x80 | (radio_on() ? 0x10 : 0) | (radio_volume() & 15));
	sv->weapon = combat_weapon_item() ? (u8)combat_weapon_item() : 0xff;
}

static bool save_game(void)
{
	prog_stat_save();                // the results screen's save count
	static SaveFile sv;
	save_fill(&sv);
	FILE* f = slot_open(s_slot, "wb");
	if (!f)
		return false;
	bool ok = fwrite(&sv, sizeof sv, 1, f) == 1;
	ok = fclose(f) == 0 && ok;
	return ok;
}

static bool read_save(SaveFile* sv)
{
	FILE* f = slot_open(s_slot, "rb");
	if (!f)
		return false;
	memset(sv, 0, sizeof *sv);
	size_t n = fread(sv, 1, sizeof *sv, f);
	bool ok = !memcmp(sv->magic, "SH3S", 4) &&
	          ((sv->version == 2 && n >= SAVE_V2_SIZE) || (sv->version == 3 && n >= SAVE_V3_SIZE) ||
	           (sv->version == 4 && n >= SAVE_V4_SIZE) || (sv->version == 5 && n >= SAVE_V5_SIZE) ||
	           (sv->version == 6 && n >= SAVE_V6_SIZE) || (sv->version == 7 && n == sizeof *sv));
	if (ok && sv->version < 5)
		sv->clear_save = 0;
	if (ok && sv->version < 6)
		sv->place = 0xff;
	fclose(f);
	return ok;
}

// The clear data save (clearsave.c): the results counters with the program state, the clear data,
// no place to start from.
static bool save_clear_data(void)
{
	static SaveFile sv;
	memset(&sv, 0, sizeof sv);
	memcpy(sv.magic, "SH3S", 4);
	sv.version = 7;
	sv.clear_save = 1;
	ProgResults r;
	prog_results(&r);
	sv.stage = r.ending;             // continue_game
	sv.place = 0xff;
	prog_state_get(sv.prog);
	prog_boat_get(sv.boat);
	prog_clear_get(sv.clear);
	FILE* f = slot_open(s_slot, "wb");
	if (!f)
		return false;
	bool ok = fwrite(&sv, sizeof sv, 1, f) == 1;
	ok = fclose(f) == 0 && ok;
	return ok;
}

// The save screen's files (savescreen.c).
static bool files_info(int slot, SaveSlotInfo* out)
{
	static SaveFile sv;
	int keep = s_slot;
	s_slot = slot;
	bool ok = read_save(&sv);
	s_slot = keep;
	if (!ok)
		return false;
	out->clear = sv.clear_save != 0;
	out->place = sv.place == 0xff ? -1 : sv.place;
	out->stage = sv.clear_save ? 0 : (int)sv.stage;
	out->clears = sv.clear[2];
	memcpy(out->map, sv.map, sizeof out->map);
	out->map[7] = 0;
	if (sv.version >= 3)
		prog_state_summary(sv.prog, &out->time, &out->saves, &out->chapter, &out->action, &out->riddle);
	return true;
}

static bool files_write(int slot, int mode)
{
	int keep = s_slot;
	s_slot = slot;
	bool ok = mode == SS_CLEAR ? save_clear_data() : save_game();
	if (mode == SS_CLEAR)
		s_slot = keep;
	return ok;
}

static void title_start(int what);
static bool s_title_hide;            // a file was chosen in the list: black until the game, no title under it

static void files_load(int slot)
{
	s_slot = slot;
	title_start(2);
}

static void enter_title(void);
static bool s_paused;

static void files_chosen(int slot)
{
	if (s_state == ST_GAME) {        // from the pause menu: the game goes only now a file is chosen
		s_paused = false;
		enter_title();
	}
	s_title_hide = true;
	files_load(slot);
}

static const SaveScreenHost s_files = { files_info, files_write, files_chosen };

static bool any_save(void)
{
	for (int i = 0; i < SAVE_SLOTS; i++) {
		FILE* f = slot_open(i, "rb");
		if (f) {
			fclose(f);
			return true;
		}
	}
	return false;
}

// The title's menu, and whether a game has been finished: the clear data's count (0x1dbeb85), or a clear data
// save among the files, which on the PC never comes without it (files copied from a PC do: the port's own)
static void title_menu(void)
{
	u8 clear[3];
	prog_clear_get(clear);
	bool cleared = clear[2] != 0;
	for (int i = 0; i < SAVE_SLOTS && !cleared; i++) {
		SaveSlotInfo in = { 0 };
		cleared = files_info(i, &in) && in.clear;
	}
	titlemenu_reset(any_save());
	titlemenu_cleared(cleared);
}

// A save point opens the PC's save screen (0x4551d0): the files, then the overwrite question and
// "Save completed."; s_save_prompt stays set while it is up (the game waits).
static bool save_prompt_update(u32 down)
{
	if (!s_save_prompt)
		return false;
	if (!savescreen_active()) {
		savescreen_open(SS_SAVE, &s_files, prog_chapter());
		return true;
	}
	if (!savescreen_update(down)) {
		s_save_prompt = false;
	}
	return true;
}

// Enhanced Edition "DelayedFadeIn" (Patches/DelayedFadeIn.cpp, zlib licence, always on): the fade-in
// after a room change starts from -0.133 instead of 0 (0x4788f0, clamped at 0x47958a), so the screen
// stays black for 0.133 of the fade time and hides James' and the camera's first frames in the new
// room. The port's fade-in runs at 3 per second, which makes the hold 44 ms.
#define FADE_IN_HOLD (0.133334f / 3.0f)
// After a scene the black stays this long: its program ends, sets its flag, and the event that waits for it
// takes James on to the next room or scene, a frame each. The PC does that under its own black (0x4ee620(3, 0)).
#define SCENE_END_HOLD 0.17f
static float s_fade_hold;

// A new game stays black until the opening movie is up: the first room is ready a moment before its
// program (0x5a1670) reaches the movie, and the fade used to show it in between
static bool s_start_black;
static float s_start_black_t;
static u32 s_start_black_plays;      // movie_plays() when it began: the movie runs in its own loop

// The cutscene test (scene_test_play): its row, -1 none; the frames the room gets before the scene, black;
// and that it is over
#define SCENE_TEST_WAIT 20
static int s_scene_test = -1, s_scene_wait;
static bool s_scene_done;

static void fade_update(float dt)
{
	if (s_scene_test >= 0 && s_scene_wait > 0) {
		s_fade = 1.0f;
		if (s_arrival)
			s_arrival_t += dt;
		else
			s_scene_wait--;
		return;
	}
	if (s_start_black) {
		s_start_black_t += dt;
		// with no movie coming (a test's start, a stage with none) it lets go by itself
		if (movie_plays() != s_start_black_plays || s_start_black_t > 20.0f || (!prog_running() && !demo_active() && s_start_black_t > 2.0f)) {
			s_start_black = false;
		} else {
			s_fade = 1.0f;
			return;
		}
	}
	if (s_warp_pending) {
		s_fade = s_fade + dt * 4.0f > 1.0f ? 1.0f : s_fade + dt * 4.0f;
		if (s_fade >= 1.0f && warp_ready(dt)) {
			s_fade = 1.0f;
			perf_crumb("door: apply_warp");
			apply_warp();
			perf_crumb("door: room in");
			s_warp_pending = false;
			s_fade_hold = FADE_IN_HOLD > SCENE_END_HOLD ? FADE_IN_HOLD : SCENE_END_HOLD;   // its first event the same
			float feet[3] = { s_px, s_py, s_pz };
			sfx_door_close(s_warp.door_sound, feet);
		}
	} else if (s_arrival && s_arrival_t < ARRIVAL_MAX) {
		s_arrival_t += dt;                // stay black until the warp's tiles are in
	} else if (s_fade_hold > 0.0f) {
		s_fade_hold -= dt;
	} else if (s_fade > s_fade_target) {
		s_fade -= dt * s_fade_rate;
		if (s_fade < s_fade_target)
			s_fade = s_fade_target;
	} else if (s_fade < s_fade_target) {
		s_fade += dt * s_fade_rate;
		if (s_fade > s_fade_target)
			s_fade = s_fade_target;
	} else {
		s_fade_rate = FADE_RATE;
	}
}

static Vec4 up_vec(void) { return vec3(0.0f, -1.0f, 0.0f); }

static void view_matrix(Mat4* mv)
{
	float cx = (s_cur.bbox_min[0] + s_cur.bbox_max[0]) * 0.5f;
	float cy = (s_cur.bbox_min[1] + s_cur.bbox_max[1]) * 0.5f;
	float cz = (s_cur.bbox_min[2] + s_cur.bbox_max[2]) * 0.5f;
	float ex = s_cur.bbox_max[0] - s_cur.bbox_min[0];
	float ez = s_cur.bbox_max[2] - s_cur.bbox_min[2];
	float r = sqrtf(ex * ex + ez * ez) * 0.55f;
	Vec4 up = vec3(0.0f, -1.0f, 0.0f);   // SH2 world: Y down
	if (s_cam.mode == CAM_ORBIT) {
		float a = s_cam.orbit;
		Vec4 eye = vec3(cx + r * cosf(a), cy - r * 0.9f, cz + r * sinf(a));
		mat4_look_at(mv, eye, vec3(cx, cy, cz), up);
	} else if (s_cam.mode == CAM_PLAYER) {
		// behind and above James, looking at his chest (Y down: smaller y is higher)
		// 1 unit ~ 2 mm: ceilings ~1260 units, James ~910 units tall
		float back = 1500.0f;
		float ex = s_px - sinf(s_yaw) * back, ez = s_pz - cosf(s_yaw) * back;
		if (s_have_col)
			col_clamp_ray(&s_col, s_px, s_pz, &ex, &ez, s_py - 1080.0f);
		Vec4 eye = vec3(ex, s_py - 1080.0f, ez);
		mat4_look_at(mv, eye, vec3(s_px, s_py - 620.0f, s_pz), up_vec());
	} else {
		float dx = cosf(s_cam.pitch) * sinf(s_cam.yaw), dy = sinf(s_cam.pitch), dz = cosf(s_cam.pitch) * cosf(s_cam.yaw);
		Vec4 eye = vec3(s_cam.eye[0], s_cam.eye[1], s_cam.eye[2]);
		mat4_look_at(mv, eye, vec3(s_cam.eye[0] + dx, s_cam.eye[1] + dy, s_cam.eye[2] + dz), up);
	}
}

// ---------------------------------------------------------------- lighting and fog

static GfxLights s_beam;             // the flashlight on the map, none when it is off
static GfxFog s_fog;                 // the room's (lighting_frame)
static bool s_flash_on = true;
static float s_ambient = -1.0f;      // debug.txt "ambient" (percent): overrides the record Ambient
static int s_controls;              // move.h MOVE_*: 0 Rotational (3D, tank, PC default), 1 Directional (2D)
static int s_place;                 // 0x1fba8d8: 0 out of doors, 1 indoors, 2 a room 0x8bcce0 marks (james_place)
static bool s_tp_live;              // the port's behind camera is the one shown (tpcam.c, options "camera")
static bool behind_camera(void) { return s_tp_live; }
static float s_orbit[2];            // the behind camera's turn this frame, -1..1 (the right stick)
static float s_demo_eye[3];              // a scene's camera
static const float* view_eye(void) { return demo_scene_shown() ? s_demo_eye : s_tp_live ? tpcam_eye() : gamecam_eye(); }
static const float* view_watch(bool tp) { return tp ? tpcam_watch() : gamecam_watch(); }

// 0x556490: 2 in the rooms whose byte in 0x8bcce0 (by the PC room id, 0x524db0) is 0, else 0 on the
// open-air stages (glb_crd 1..3 and 5) and 1 indoors. Rooms 0..213, one bit each.
static int james_place(void)
{
	static const u32 ROOM0[7] = { 0xfffe0ca2, 0xc582f9ec, 0xd868200f, 0x002bbfd2, 0x71baa200, 0xf8c0ca74, 0x0020004a };
	int glb = ev_glb_crd(), room = bgm_room_id(glb, s_px, s_pz);
	if (room >= 0 && room < 214 && (ROOM0[room >> 5] >> (room & 31) & 1))
		return 2;
	return glb < 1 || (glb > 3 && glb != 5) ? 1 : 0;
}
static bool s_toggle_run;           // B toggles running (Enhanced Edition option)
static bool s_ps2_flash = true;     // Enhanced Edition PS2 flashlight brightness (pause menu)
static bool s_run_pressed;          // B went down this frame (for the toggle)
static u32 s_gdown;                 // this frame's game keys going down (controls.c)
// Enhanced Edition options kept in options.txt, all on by default as in the EE (combat.c, sh2cam.c, demo.c)
static bool s_hold_stomp = true, s_swap_attack = true, s_ps2_camera = true, s_cutscene_fov = true;
static int s_bright = 3;             // Brightness Level 0..7 (Advanced Options)
// The PC's brightness is a gamma ramp with the slope k / 128 (0x47cb30); here it scales the light,
// level 3 keeping the port's 1.2.
static float bright_scale(void)
{
	static const u8 k[8] = { 0x4b, 0x5a, 0x6e, 0x80, 0x8c, 0x9b, 0xb4, 0xdc };
	return 1.2f * k[s_bright & 7] / 128.0f;
}
static RoomEnv s_env;

// The room is lit, or the flashlight is on (events with the "needs light" bit want this).
// The flashlight shines once James has it (item 18, the PC's gFlashLightAcquired) and it is switched on.
// Not while its battery is dead (272, from the Spiral Key to the dry cell's use; 0x48c840 tests it).
// The port's own: only as long as the player can put that right, in stage 30 with the room's lock
// still shut (269) and the dry cell in hand. Saves from builds where the light went on working left
// the room with 272 on, and nothing past it can clear the flag.
static bool flash_dead(void) { return ev_flag(272) && ev_stage() == 30 && ev_flag(269) && ev_have_item(0x37); }
static bool flash_lit(void) { return s_flash_on && ev_have_item(18) && !flash_dead(); }
static bool s_flash_james;            // this frame: James' own flashlight lights the room

// A room record's own spot (its byte +8, spotLNum, 0: on), which the PC draws in place of James'
// beam. 0x476bf0 turns it off every frame (0x47cdc0) and a stage hook may turn it on again: the
// apartments' 0x59bca0 does in room 205 (0x495220 room 0x17, EE's R_APT_E_RM_205) until the
// flashlight is taken (gFlashLightAcquired 0x40000): the flashlight lying on the mannequin, at the
// record's +0xd0 aimed along +0xe0 (record 0x7f9e28, map 0x9001e). Rooms 0xd0005 and 0xd0009 keep
// theirs too (not ported: their beam replaces James' even when it is on).
static bool room_spot(float pos[3], float dir[3])
{
	if (s_env.map_id != 0x9001e || ev_have_item(0x12) || bgm_room_id(ev_glb_crd(), s_px, s_pz) != 0x17)
		return false;
	static const float p[3] = { -20000.0f, -720.0f, 20000.0f }, d[3] = { 0.0f, 0.1788f, 0.98389f };
	memcpy(pos, p, sizeof p);
	memcpy(dir, d, sizeof d);
	return true;
}
static bool james_can_see(void) { return !s_env.dark || flash_lit(); }
static RoomEnvConst s_envc;
static bool s_env_dirty = true;      // the fog and the beam need setting up again
static float s_flash_level = 1.0f;   // 0x8a2ba8: feeds c19 / c21; only dark rooms change it
static float s_slot_dir[3][3], s_slot_col[3][3];   // the three light slots of this frame (record + overrides)
static ChrFlash s_chrflash;          // the flashlight for chrlight.c (characters)
static bool s_chr_begun;             // draw_demo has set up chrlight for the scene
static int s_level_room = -1;        // PC room id the Enhanced Edition room levels were checked for
static bool s_chr_nofog;             // characters drawn without fog (final boss room, see below)

// Record variant for the current state (LIGHTING.md): the town at night (game flag 251), the
// toilet after that flag, Born From a Wish stages.
static const char* env_variant(const char* area)
{
	if (ev_stage() >= 53)
		return "bfaw";
	if (ev_flag(251))
		return area[0] == 'c' ? "night" : !strcmp(area, "er") ? "flag251" : "-";
	return "-";
}

static RoomEnv s_env_base;               // the record as loaded; s_env is the frame's (stageenv.c)
static StageLights s_stage_lights;

static void env_room_changed(void)
{
	if (!s_nrooms)
		return;
	// FUN_0047c780 takes the record from the stage's area list, by the map 0x494ef0 finds at James'
	// feet. In the open areas a tile of another area's grid has no cell in the stage's own table, so it
	// is that area's default ("@<glb>" in lighting.txt): the Leave ending's road (cb03) in the forest
	// stage is lit as the forest, not as the town at night.
	static const char* const open[4] = { "ca", "cb", "cc", "cd" };
	const char* map = s_rooms[s_room];
	const char* area = s_areas[s_area];
	int glb = ev_glb_crd(), own = 0;
	for (int i = 0; i < 4; i++)
		if (!strcmp(area, open[i]))
			own = i + 1;
	char def[8];
	if (own && glb >= 1 && glb <= 4 && glb != own) {
		snprintf(def, sizeof def, "@%d", glb);
		map = def;
		area = open[glb - 1];
	}
	env_load(PACK_DIR, map, env_variant(area), &s_env);
	chrlight_load(PACK_DIR, map, env_variant(area));
	if (s_ambient >= 0.0f)
		s_env.amb[0] = s_env.amb[1] = s_env.amb[2] = s_ambient;
	s_env_dirty = true;
	s_env_base = s_env;
	fog_set_color(s_env.fogp[0], s_env.fogp[1], s_env.fogp[2], s_env.fogp[3]);   // 0x47c6cd
}

// PC fog (0x458de0): factor = A + B / w, the near factor (/255) at fog start and the far factor
// at fog end; 1 means no fog. Nearer than 1 it is the near factor's (gfx.h holds it to 0..1).
static void fog_setup(const RoomEnv* e)
{
	float fs = e->fog_near_f / 255.0f, fe = e->fog_far_f / 255.0f;
	float den = 1.0f / e->fog_start - 1.0f / e->fog_end;
	s_fog.inverse = true;
	s_fog.b = den != 0.0f ? (fs - fe) / den : 0.0f;
	s_fog.a = fs - s_fog.b / e->fog_start;
}

// The PC's beam (port/VISUALS.md, "The flashlight"; the map shaders VS5 0x8f1f00, VS6 0x8f2160 and
// PS1 0x8f2b78): out = t0 * light + 2 * t0 * beam * cookie * ramp * N.L. The cookie 0x5b6360 fills
// is 255 * (1 - r^2 / h^2) with the flashlight's inner radius 0 (0x5b3d50), projected over the cone's
// tangent (0x5b2790): 1 - tan^2(angle) / tan^2(cone). The ramp is c18: full up to start, linear to zero
// at end.
static void beam_setup(const RoomEnv* e)
{
	GfxLight* l = &s_beam.light[0];
	float cone = e->fl_cone > 0.1f ? e->fl_cone : 0.785f;          // the record's: the half angle
	float st = e->fl_start > 0.0f ? e->fl_start : 1500.0f, en = e->fl_end > st ? e->fl_end : 6000.0f;
	l->point = true;
	// the beam's colour is the record's, as PS1 takes it; the brightness level's ramp is the same
	// at the default level (0x47cb30), so no 1.2 on it. The PC's pixel shader clamps it.
	l->col[0] = l->col[1] = l->col[2] = fminf(e->fl_col[0], 1.0f);
	gfx_fall_linear(l, st, en);
	l->spot = GFX_SPOT_COOKIE;
	l->sa = tanf(cone);
}

// The flashlight's lamp (0x536190): hung on James' bone 3 at (60.98, -78.37, 94.97) in its space and
// aimed at (-9, -34, 1117), then through his world placement. In a scene with a James of its own it
// hangs on that one (0x5361a5: the player's 0x2000 bit, then kind 0x103, 0x102), and with the flashlight in
// his hand on that (0x5367e0, demo_lamp_prop): bone 0, at (-15, 0, 13), aimed at (0, 0, 500). False without a model.
static bool flash_from_bone(float pos[3], float dir[3])
{
	float at[3] = { s_px, s_py, s_pz }, yaw = s_yaw;
	const Character* c = demo_lamp_prop(at, &yaw);
	bool prop = c != NULL;
	if (!c)
		c = demo_lamp_james(at, &yaw);
	if (!c) {
		c = &s_james;
		if (!s_have_james)
			return false;
	}
	int bone = prop ? 0 : 3;
	if ((int)c->n_bones <= bone)
		return false;
	// the bone's world matrix B = skin * bind, bind the inverse of inv_bind
	const Mtx34* sk = &c->skin[bone];
	const Mtx34* ib = &c->inv_bind[bone];
	float a[3][3], inv[3][3], bt[3];
	for (int i = 0; i < 3; i++)
		for (int j = 0; j < 3; j++)
			a[i][j] = ib->m[i][j];
	float det = a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0]) +
	            a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]);
	if (fabsf(det) < 1e-12f)
		return false;
	inv[0][0] = (a[1][1] * a[2][2] - a[1][2] * a[2][1]) / det;
	inv[0][1] = (a[0][2] * a[2][1] - a[0][1] * a[2][2]) / det;
	inv[0][2] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) / det;
	inv[1][0] = (a[1][2] * a[2][0] - a[1][0] * a[2][2]) / det;
	inv[1][1] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) / det;
	inv[1][2] = (a[0][2] * a[1][0] - a[0][0] * a[1][2]) / det;
	inv[2][0] = (a[1][0] * a[2][1] - a[1][1] * a[2][0]) / det;
	inv[2][1] = (a[0][1] * a[2][0] - a[0][0] * a[2][1]) / det;
	inv[2][2] = (a[0][0] * a[1][1] - a[0][1] * a[1][0]) / det;
	for (int i = 0; i < 3; i++)
		bt[i] = -(inv[i][0] * ib->m[0][3] + inv[i][1] * ib->m[1][3] + inv[i][2] * ib->m[2][3]);
	float B[3][4];
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++)
			B[i][j] = sk->m[i][0] * inv[0][j] + sk->m[i][1] * inv[1][j] + sk->m[i][2] * inv[2][j];
		B[i][3] = sk->m[i][0] * bt[0] + sk->m[i][1] * bt[1] + sk->m[i][2] * bt[2] + sk->m[i][3];
	}
	static const float CHEST[2][3] = { { 60.98f, -78.37f, 94.97f }, { -9.0f, -34.0f, 1117.0f } };
	static const float HAND[2][3] = { { -15.0f, 0.0f, 13.0f }, { 0.0f, 0.0f, 500.0f } };   // 0x536869, 0x8bd094
	const float *P0 = prop ? HAND[0] : CHEST[0], *P1 = prop ? HAND[1] : CHEST[1];
	float m0[3], m1[3];
	for (int i = 0; i < 3; i++) {
		m0[i] = B[i][0] * P0[0] + B[i][1] * P0[1] + B[i][2] * P0[2] + B[i][3];
		m1[i] = B[i][0] * P1[0] + B[i][1] * P1[1] + B[i][2] * P1[2] + B[i][3];
	}
	float cs = cosf(yaw), sn = sinf(yaw);
	pos[0] = at[0] + cs * m0[0] + sn * m0[2], pos[1] = at[1] + m0[1], pos[2] = at[2] - sn * m0[0] + cs * m0[2];
	float d[3] = { m1[0] - m0[0], m1[1] - m0[1], m1[2] - m0[2] };
	float l = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	if (l < 1.0f)
		return false;
	dir[0] = (cs * d[0] + sn * d[2]) / l, dir[1] = d[1] / l, dir[2] = (-sn * d[0] + cs * d[2]) / l;
	return true;
}

// Projection clip planes of the room record (fog is only used with them, in player mode).
static void env_clip(float* near, float* far)
{
	*near = s_env.clip_near >= 20.0f ? s_env.clip_near : 20.0f;
	*far = s_env.clip_far > *near + 100.0f ? s_env.clip_far : 100000.0f;
}

// Per frame: map light uniforms (world space), the flashlight from James' chest along his facing
// (view space, only in dark rooms as on the PC), fog. Unlit viewer modes draw full bright.
static const SceneLights* s_scene_lights;     // the running cutscene's own, or NULL
static void stage_env_frame(const Mat4* view)
{
	static bool fogp_was;
	RoomEnv was = s_env;
	s_env = s_env_base;
	StageEnvIn in = { ev_stage(), bgm_room_id(ev_glb_crd(), s_px, s_pz), demo_number(), demo_timer(), demo_cuts(),
	                  { 0 }, { -view->r[2].x, -view->r[2].y, -view->r[2].z }, { s_px, s_py, s_pz },
	                  s_paused ? 0.0f : s_anim_dt };
	for (int k = 0; k < 3; k++)               // the eye this view has, a scene's too
		in.eye[k] = -(view->r[0].c[k] * view->r[0].w + view->r[1].c[k] * view->r[1].w + view->r[2].c[k] * view->r[2].w);
	stageenv_frame(&s_env, &s_stage_lights, &in);
	if (s_env.fog_end != was.fog_end || s_env.fog_start != was.fog_start || s_env.fog_near_f != was.fog_near_f ||
	    s_env.fog_far_f != was.fog_far_f || s_env.clip_near != was.clip_near || s_env.clip_far != was.clip_far)
		s_env_dirty = true;
	if (s_stage_lights.fogp_set)
		fog_set_color(s_stage_lights.fogp[0], s_stage_lights.fogp[1], s_stage_lights.fogp[2], s_stage_lights.fogp[3]);
	else if (fogp_was)
		fog_set_color(s_env.fogp[0], s_env.fogp[1], s_env.fogp[2], s_env.fogp[3]);
	fogp_was = s_stage_lights.fogp_set;
	chrlight_stage(&s_stage_lights);
	s_scene_lights = demo_lights(&s_stage_lights);
	chrlight_scene(s_scene_lights, s_env.dark);
}

// The room's fog, for what is drawn in it; none in the viewer's other cameras
static const GfxFog* scene_fog(void) { return s_cam.mode == CAM_PLAYER ? &s_fog : NULL; }

static void lighting_frame(const Mat4* view, bool player)
{
	if (!player || s_state != ST_GAME) {         // else stage_env_frame has run, before the projection
		memset(&s_stage_lights, 0, sizeof s_stage_lights);
		chrlight_stage(NULL);
		chrlight_scene(s_scene_lights = NULL, false);
	}
	if (s_env_dirty) {
		beam_setup(&s_env);
		fog_setup(&s_env);
		s_env_dirty = false;
	}
	// Enhanced Edition "LightingTransitionFix" (Patches/LightingTransition.cpp, zlib licence): no
	// flashlight in the bowling alley scene with Eddie and Laura (demo 0x19) and at the start of
	// the Maria ending epilogue (0x5c); the port lights scenes from James' position, so it stays off
	// for the whole scene.
	int dn = demo_number();
	bool flash = player && s_env.dark && flash_lit() && dn != 0x19 && dn != 0x5c;
	s_flash_james = flash;
	float rp[3], rd[3];
	bool room = player && s_env.dark && !flash && room_spot(rp, rd);
	// 0x50a7d0: dark rooms set the level every frame, lit rooms keep the last one; a room's own
	// spot counts as the flashlight switched on (level 0, no grey fill light)
	if (player && s_env.dark)
		s_flash_level = flash || room ? 0.0f : env_flash_off_level(&s_env, ev_have_item(0x12), ev_flag(625));
	if (player) {
		int room = bgm_room_id(ev_glb_crd(), s_px, s_pz);
		if (room != s_level_room) {
			s_level_room = room;
			env_ee_room_level(room, ev_stage() >= 53, &s_env, &s_flash_level);
		}
	}
	float shot = player && s_opt.shot_light ? fmaxf(combat_shot_light(), demo_shot_light()) : 0.0f;   // a gunshot lights the room for a moment (0x509f40)
	env_constants(&s_env, s_flash_level, shot, &s_envc);
	{
		float fwd[3] = { sinf(s_yaw), 0.0f, cosf(s_yaw) };
		chrlight_shot(shot, fwd);
	}
	memcpy(s_slot_dir, s_env.ldir, sizeof s_slot_dir);
	memcpy(s_slot_col, s_env.lcol, sizeof s_slot_col);
	// 0x50a7d0 -> 0x47b6c0(&0x8a2c00, 0.3 * level, 1): with the flashlight off a dark room gets a grey
	// fill light along the camera's view in place of its light 1 (shader slot 0 in the dark set),
	// 0.3 x level before the usual x0.25 (FUN_0047a7b0)
	for (int i = 1; i < 3; i++)               // 0x47b3c0: lights 1 and 2, in the dark set's slots 0 and 1
		if (s_stage_lights.set[i] && !s_stage_lights.chars[i]) {
			int slot = s_env.dark ? i - 1 : i;
			for (int k = 0; k < 3; k++)
				s_slot_dir[slot][k] = s_stage_lights.dir[i][k], s_slot_col[slot][k] = s_stage_lights.col[i][k] * 0.25f;
		}
	if (player && s_env.dark && !flash && s_flash_level > 0.0f && !s_stage_lights.set[1]) {
		float k = 0.3f * s_flash_level * 0.25f;
		s_slot_dir[0][0] = -view->r[2].x, s_slot_dir[0][1] = -view->r[2].y, s_slot_dir[0][2] = -view->r[2].z;
		s_slot_col[0][0] = s_slot_col[0][1] = s_slot_col[0][2] = k;
	}
	float to[3][3];                      // towards the lights
	for (int i = 0; i < 3; i++)
		for (int k = 0; k < 3; k++)
			to[i][k] = -s_slot_dir[i][k];
	gfx_world_lights(to, s_slot_col);
	s_beam.n = flash || room;
	s_chrflash.on = flash || room;
	s_chrflash.room = room;
	if (room) {
		// the room's spot in place of James' beam (0x47b100), with the flashlight's colour and decay
		// (0x47b870 keeps 0x9456b0): only where the beam starts and points changes
		Vec4 wp = vec4(rp[0], rp[1], rp[2], 1.0f), wd = vec4(rd[0], rd[1], rd[2], 0.0f);
		memcpy(s_chrflash.pos, rp, sizeof rp);
		memcpy(s_chrflash.dir, rd, sizeof rd);
		s_chrflash.start = s_env.fl_start > 0.0f ? s_env.fl_start : 1500.0f;
		s_chrflash.end = s_env.fl_end > s_chrflash.start ? s_env.fl_end : 6000.0f;
		s_chrflash.cone = s_env.fl_cone > 0.1f ? s_env.fl_cone : 0.785f;
		Vec4 vp = mat4_apply(view, wp);
		Vec4 vd = mat4_apply(view, wd);
		memcpy(s_beam.light[0].pos, vp.c, sizeof s_beam.light[0].pos);
		memcpy(s_beam.light[0].dir, vd.c, sizeof s_beam.light[0].dir);
	}
	if (flash) {
		float fx = sinf(s_yaw), fz = cosf(s_yaw);
		Vec4 wp = vec4(s_px + fx * 80.0f, s_py - 780.0f, s_pz + fz * 80.0f, 1.0f);
		Vec4 wd = vec4(fx, 0.3f, fz, 0.0f);        // aimed at the floor ahead (Y down)
		float bp[3], bd[3];
		if (flash_from_bone(bp, bd))            // where his hand holds it (0x536190)
			wp = vec4(bp[0], bp[1], bp[2], 1.0f), wd = vec4(bd[0], bd[1], bd[2], 0.0f);
		s_chrflash.pos[0] = wp.x, s_chrflash.pos[1] = wp.y, s_chrflash.pos[2] = wp.z;
		s_chrflash.dir[0] = wd.x, s_chrflash.dir[1] = wd.y, s_chrflash.dir[2] = wd.z;
		s_chrflash.start = s_env.fl_start > 0.0f ? s_env.fl_start : 1500.0f;
		s_chrflash.end = s_env.fl_end > s_chrflash.start ? s_env.fl_end : 6000.0f;
		s_chrflash.cone = s_env.fl_cone > 0.1f ? s_env.fl_cone : 0.785f;
		Vec4 vp = mat4_apply(view, wp);
		Vec4 vd = mat4_apply(view, wd);
		memcpy(s_beam.light[0].pos, vp.c, sizeof s_beam.light[0].pos);
		memcpy(s_beam.light[0].dir, vd.c, sizeof s_beam.light[0].dir);
	}
	// 0x47b100, 0x47b870: on the maps a scene's spot shines in the lamp's place, with the lamp's colour and reach
	if (player && s_env.dark && s_scene_lights && s_scene_lights->spot) {
		const SceneLights* l = s_scene_lights;
		Vec4 vp = mat4_apply(view, vec4(l->spos[0], l->spos[1], l->spos[2], 1.0f));
		Vec4 vd = mat4_apply(view, vec4(l->sdir[0], l->sdir[1], l->sdir[2], 0.0f));
		memcpy(s_beam.light[0].pos, vp.c, sizeof s_beam.light[0].pos);
		memcpy(s_beam.light[0].dir, vd.c, sizeof s_beam.light[0].dir);
		s_beam.n = 1;
	}
	// the lens flare's lamp (lensflare.c): the room's spot, else James', a scene's James too (0x5383a0)
	lensflare_light(!s_opt.lens_flare ? LF_NONE : room ? LF_ROOM : flash ? LF_JAMES : LF_NONE,
	                s_chrflash.pos, s_chrflash.dir, 7.0f);
	float lamp[3];
	if (lensflare_lamp(lamp)) {
		Vec4 vp = mat4_apply(view, vec4(lamp[0], lamp[1], lamp[2], 1.0f));
		chr_ray_set(vp.c);
	} else {
		chr_ray_set(NULL);
	}
	if (player) {
		u32 fog = (u32)s_env.fog_rgb[2] << 16 | (u32)s_env.fog_rgb[1] << 8 | (u32)s_env.fog_rgb[0];
		// Enhanced Edition "LightingFix" (Patches/TreeLighting.cpp, RunTreeColor, zlib licence): the
		// horizon of the Maria ending's letter scene (demo 0x5d) fades into blue grey, not the record's fog
		if (dn == 0x5d)
			fog = 150u << 16 | 135u << 8 | 125u;
		s_fog.abgr = fog;
	}
	gfx_lights(&s_beam);
	gfx_fog(scene_fog());
}

// Enhanced Edition "FogParameterFix" (Patches/FogAdjustments.cpp, FinalAreaBoss1/2ASM, zlib
// licence): in the final boss room the character renderer (0x501e70) turns fog off while the
// camera is above y -15750 (Y points down), so the figures on the bed are not lost in the fog
// seen from the high camera.
static bool ee_final_boss_nofog(float eye_y)
{
	return eye_y < -15750.0f && bgm_room_id(ev_glb_crd(), s_px, s_pz) == 0xbb;   // R_FINAL_BOSS_RM
}

// The PC fog particle layer (fog.c), run and drawn after the characters like the PC's 0x489b90.
static FogFrame s_fogf;
static int s_fog_stage = -1;

// 0x476ff0: the layer runs (0x489d20, 0x489b90) in the open areas (0x494d80: glb 1..4 and 0x11) while the
// room is light (0x47b1f0, gFlashlightAvailable - 1: the record's dark flag), and on the maps 0x476870
// lists, light or dark. Dark open areas (the town at night, flag 251) have no fog layer.
// PS Vita: the sprites go without the depth test (gfx_fog_layer_begin), so on the listed maps, all
// inside but the observation deck (ob01), the fog lay over the walls and came through them. By default
// (Indoor Fog Off, the owner's choice, port/STATUS.md) there is no fog layer inside; the deck keeps it.
// Indoor Fog Complex runs it on all the listed maps with the PC's depth test (gfx_fog_layer_depth).
static bool fog_here(void)
{
	int glb = ev_glb_crd();
	bool open = !s_env.dark && ((glb >= 1 && glb <= 4) || glb == 0x11);
	gfx_fog_layer_depth(!open && s_env.map_id != 0x50001);
	if (open || s_env.map_id == 0x50001)
		return true;
	if (!s_opt.fog_indoor)
		return false;
	static const int MAPS[] = { 0x50001, 0x90048, 0xb00b9, 0xb00bd, 0xb00c1, 0xc0029, 0xc0047, 0xc005b, 0xd0035,
	                            0xd0049, 0xe0005, 0x10000d, 0x100015, 0x10001d, 0x100031, 0x100035, 0x10003d,
	                            0x100051, 0x100055 };
	for (u32 i = 0; i < sizeof MAPS / sizeof *MAPS; i++)
		if (s_env.map_id == MAPS[i])
			return true;
	return false;
}

static void fog_frame(const Mat4* proj, const Mat4* view, float dt)
{
	if (ev_stage() != s_fog_stage) {        // 0x489af0 runs on every stage connect
		s_fog_stage = ev_stage();
		fog_reset();
	}
	if (!fog_here())
		return;
	s_fogf.glb = ev_glb_crd();
	s_fogf.room = bgm_room_id(s_fogf.glb, s_px, s_pz);
	s_fogf.stage = ev_stage();
	s_fogf.james[0] = s_px, s_fogf.james[1] = s_py, s_fogf.james[2] = s_pz;
	s_fogf.dark = s_env.dark;
	s_fogf.demo_no = demo_number();
	s_fogf.demo_timer = demo_timer();
	s_fogf.flag508 = ev_flag(508);
	s_fogf.dt = dt;
	float near, far;
	env_clip(&near, &far);
	fog_set_clip(near, far);
	// the console test's modes 7..9 (fog.c): the simulation without the drawing, the fog's CPU time
	// with neither, the drawing without the simulation
	int test = fog_debug_mode();
	if (test == 8) {
		u64 until = sys_time() + SYS_SECOND / 300;    // about 3.3 ms
		while (sys_time() < until)
			;
		return;
	}
	if (test != 9)
		fog_update(&s_fogf);
	if (test != 7)
		fog_draw(proj, view);
}

// The light's terms for one map material (gfx_world_light).
static void material_light(const RoomMaterial* m, bool lit)
{
	float gain[3] = { 0, 0, 0 }, amb[3] = { 0, 0, 0 }, vgain[3] = { 0, 0, 0 }, base = 0.0f;
	// Mode 3 is the PC's VS2 (0x8f2490): it passes v5 through, but mode-3 vertices have no colour,
	// so the light fittings drawn with it come out black or random. Enhanced Edition
	// "HalogenLightFix" (Wrappers/d3d8/IDirect3DDevice8.cpp, zlib licence) patches the shader to
	// output c14.w (1.0), full bright like mode 0.
	if (!lit || s_render_mode == 2 || m->mode == 0 || m->mode == 3) {
		base = 1.0f;
	} else if (m->mode == 4) {
		for (int i = 0; i < 3; i++) {
			gain[i] = 2.0f * s_envc.c20[i];
			amb[i] = s_envc.c21[i];
			vgain[i] = 2.0f * s_envc.c22[i];
		}
	} else {
		float mc[3] = { (m->color >> 16 & 255) / 255.0f, (m->color >> 8 & 255) / 255.0f, (m->color & 255) / 255.0f };
		for (int i = 0; i < 3; i++) {
			gain[i] = 2.0f * mc[i];
			amb[i] = s_envc.c19[i];
		}
	}
	if (base == 0.0f) {
		float k = bright_scale();
		for (int i = 0; i < 3; i++)
			gain[i] *= k, vgain[i] *= k;
	}
	gfx_world_light(gain, amb, vgain, base);
}

static void setup_pipeline(void)
{
	shadow_init();
	fog_init(PACK_DIR);
	stream_init(PACK_DIR);
	perf_init(PACK_DIR);
}

// The Game Options' Weapon Control and Walk/Run Control (0x52e110) as the keys the movement and
// combat code read: Switch makes R a toggle for the ready stance, Run runs unless B is held,
// Analog runs on a full tilt of the left stick.
static u32 move_keys(u32 held, u32 down, const Stick* cp)
{
	static bool ready;
	if (s_opt.weapon == 1) {
		if (down & PAD_R)
			ready = !ready;
		held = ready ? held | PAD_R : held & ~PAD_R;
	} else {
		ready = false;
	}
	if (s_opt.walk_run == 2) {
		held ^= PAD_CIRCLE;
	} else if (s_opt.walk_run == 1 && (cp->dx || cp->dy)) {
		// Analog: a tilt past 110 of 127 runs
		float m = hypotf(cp->dx, cp->dy) / 156.0f * 127.0f;
		held = m > 110.0f ? held | PAD_CIRCLE : held & ~PAD_CIRCLE;
	}
	return held;
}

// View Control (0x5342b0): Normal shows the search view while the look button is held (0x1fbab13),
// Switch turns it on and off with each press (0x52e110 flips 0x1fba8fb); neither while a stage
// program holds James (the PC's player flags 0x6000).
static bool s_look_on;               // the search view is up (with Switch, between two presses)
static bool search_view(u32 held, u32 down)
{
	static bool on;
	// The right stick moves the search camera (0x52e110 reads it, 0x535720's head follows it, as the
	// Enhanced Edition's RestoreSearchCamMovement restores on the PC). Here pushing it is enough, with
	// no button to hold first (the port's), and letting go ends it.
	if ((fabsf(s_orbit[0]) >= 0.15f || fabsf(s_orbit[1]) >= 0.15f) && !(prog_running() && prog_player_locked()))
		return s_look_on = true;
	if (s_opt.view == 0) {
		on = false;
		return s_look_on = (held & GK_LOOK) != 0;
	}
	if (down & GK_LOOK)
		on = !on;
	return s_look_on = on && !(prog_running() && prog_player_locked());
}

// The spent cartridges (shells.c), and their copies where the room has a mirror (0x4f0e50: rooms 1 and 0x24).
static void draw_shells(const Mat4* proj, const Mat4* view)
{
	ShellLight l = { .lamp = s_chrflash.on && !s_chrflash.room, .cos = cosf(s_chrflash.cone), .range = s_chrflash.end };
	for (int i = 0; i < 3; i++)
		l.pos[i] = s_chrflash.pos[i], l.dir[i] = s_chrflash.dir[i], l.ambient[i] = s_env.amb[i];
	float at[3] = { s_px, s_py, s_pz };
	Mat4 reflect;
	shells_draw(proj, view, demo_mirror(at, &reflect) ? &reflect : NULL, scene_fog(), &l);
}

// The outdoor water (water.c): the PC's Effect2 water classes run while the frame is drawn
// (HH_Effect_Object_Manager), with the PC room id, James' place and the flags they test. The PC
// draws them with D3D fog off and fades them itself; water_draw binds its own fog table.
static void water_frame(const Mat4* proj, const Mat4* view, float dt)
{
	u64 t0 = sys_time();
	// the flashlight colour 0x9456b0 is the record's SpotCol0, 7 in every record (s_env.fl_col has
	// the shader's scale and the Enhanced Edition's on it)
	WaterInput in = { bgm_room_id(ev_glb_crd(), s_px, s_pz), { s_px, s_py, s_pz }, demo_number() >= 0,
	                  ev_flag(379), ev_flag(618), ev_flag(621), { 7.0f, 7.0f, 7.0f }, .wish = prog_chapter() == 1,
	                  .lamp = s_chrflash.on && !s_chrflash.room, .lamp_cos = cosf(s_chrflash.cone),
	                  .lamp_range = s_chrflash.end };
	for (int i = 0; i < 3; i++) {
		in.lamp_pos[i] = s_chrflash.pos[i], in.lamp_dir[i] = s_chrflash.dir[i];
		in.ambient[i] = s_env.amb[i];
	}
	in.view[0] = view->r[2].x, in.view[1] = view->r[2].y, in.view[2] = view->r[2].z;
	water_update(&in, dt);
	water_in_update(&in, dt);
	perf_part("water", t0);
	if (water_in_plain())
		water_indoor_draw(proj, view, in.room, scene_fog());
	else
		water_in_draw(proj, view, scene_fog());
	if (!water_active())
		return;
	t0 = sys_time();
	float near, far;
	env_clip(&near, &far);
	water_draw(proj, view, s_env.fog_start, s_env.fog_end);
	perf_part("r_water", t0);
}

// The blood a fight leaves (blood.c). The PC posts the splash from the hit (0x5431b1 calls
// 0x4c7d40 with the enemy and the attack); here a hit shows as the enemy's health going down once
// enemy.c has applied what combat.c handed it, with its last attack id and hit-back direction. A
// death starts the pool (enDyingExec 0x4a96c0 posts it at the start, not for Eddie).
static bool s_blood_test;       // debug.txt "bloodtest": a splash and a pool beside James every 2 s

static void blood_frame(float dt)
{
	if (s_blood_test && dt > 0.0f) {
		static float t, at[3];
		if ((t -= dt) <= 0.0f) {
			t = 2.0f;
			// 700 to one side of James as the camera sees him, the other side the next time
			const float* eye = view_eye();
			float dx = s_px - eye[0], dz = s_pz - eye[2], d = sqrtf(dx * dx + dz * dz);
			d = d > 1.0f ? 1.0f / d : 0.0f;
			dx *= d, dz *= d;
			static float side = 700.0f;
			side = -side;
			at[0] = s_px - dz * side, at[1] = s_py, at[2] = s_pz + dx * side;
			float pos[3] = { at[0], at[1] - 500.0f, at[2] }, dir[3] = { dx, 0.0f, dz };
			blood_hit(pos, dir, 0x13, at, at[1]);
			blood_pool(at, bgm_room_id(ev_glb_crd(), at[0], at[2]));
		}
	}
	static float last_hp[ENEMY_MAX];
	static bool seen[ENEMY_MAX], dead[ENEMY_MAX];
	static const float* owner[ENEMY_MAX];
	static u8 corpse_hits[ENEMY_MAX];
	for (int i = 0; i < ENEMY_MAX; i++) {
		Enemy* e = enemy_get(i);
		if (!e) {
			if (owner[i])
				blood_forget(owner[i]);
			owner[i] = NULL;
			seen[i] = false;
			continue;
		}
		bool d = e->hp <= 0.0f;
		if (seen[i] && e->hp < last_hp[i] - 0.001f) {
			float tall = e->tall > 0.0f ? e->tall : 800.0f;
			float pos[3] = { e->x, e->y - tall * 0.6f, e->z };
			float dir[3] = { e->hbx, 0.0f, e->hbz };
			if (fabsf(dir[0]) + fabsf(dir[2]) < 1e-4f)
				dir[0] = e->x - s_px, dir[2] = e->z - s_pz;
			blood_hit(pos, dir, e->last_atk, &e->x, e->y);
		}
		if (seen[i] && d && !dead[i] && e->kind != EN_KIND_EDI)
			blood_pool(&e->x, bgm_room_id(ev_glb_crd(), e->x, e->z));
		if (seen[i] && e->corpse_hits != corpse_hits[i]) {   // a stomp on a body (enemy_stomp_corpse)
			float pos[3] = { e->x, e->y - 100.0f, e->z };
			float dir[3] = { e->hbx, 0.0f, e->hbz };
			blood_hit(pos, dir, e->last_atk, &e->x, e->y);
		}
		corpse_hits[i] = e->corpse_hits;
		last_hp[i] = e->hp;
		dead[i] = d;
		seen[i] = true;
		owner[i] = &e->x;
	}
	blood_update(dt);
	mist_update(dt);
	shells_update(s_have_col ? &s_col : NULL, dt);
	gunsmoke_update(dt);
}

// James over a drop. 0x52eb40 looks for the floor from 250 above his feet to 1500 below; with it more
// than 100 down he falls, by 9.8 m/s/s (0x6cdf8c), until it is within 100 again. Past 250 the PC also
// puts him in his falling state (0x18): not ported, he falls in the pose he had, his legs held still.
// The pool in Wood Side's courtyard (600 deep, its walls face inwards) is entered this way.
static bool s_falling, s_fall_deep;
static float s_fall_v, s_fall_y, s_fall_t;

// Past 250 (state 0x18, measured in the running original, sh2-nx): he goes 15 units a frame ahead for 37
// frames and is free again after 52, fall and landing together.
static bool fall_update(float dt)
{
	float ny;
	if (!s_falling)
		return false;
	s_fall_t += dt;
	if (s_fall_deep && s_fall_t < 37.0f / 30.0f && s_have_col) {
		float nx = s_px + sinf(s_yaw) * 450.0f * dt, nz = s_pz + cosf(s_yaw) * 450.0f * dt;
		col_push(&s_col, &nx, &nz, s_py, 900.0f, 130.0f);
		if (col_floor_climb(&s_col, nx, nz, s_py, 160.0f, 1500.0f, &ny))
			s_px = nx, s_pz = nz;
	}
	if (!s_have_col || !col_floor_climb(&s_col, s_px, s_pz, s_py, 160.0f, 1500.0f, &s_fall_y)) {
		s_falling = false;
		return false;
	}
	if (s_fall_y - s_py > 100.0f || s_fall_v > 0.0f) {
		if (s_fall_y - s_py > 250.0f && !s_fall_deep) {
			s_fall_deep = true;
			combat_fall(cosf(atan2f(s_vel[0], s_vel[1]) - s_yaw) < 0.0f && (s_vel[0] != 0.0f || s_vel[1] != 0.0f));
		}
		s_fall_v += 9.8f * 500.0f * dt;
		s_py += s_fall_v * dt;
		if (s_py >= s_fall_y - 100.0f) {
			s_py = s_fall_y;
			s_fall_v = 0.0f;
			float feet[3] = { s_px, s_py, s_pz };
			sfx_footstep(1.0f, feet);
		}
	} else if (!s_fall_deep || s_fall_t >= 52.0f / 30.0f) {
		s_falling = false;            // landed (or a door took him elsewhere)
		return false;
	}
	return true;
}

// James' legs (move.c, the PC's lower-body states): the left stick walks and turns, the game keys
// (controls.c) run, strafe and turn round. held is the game keys still free (combat.c took its own).
// One step of James against the room: pushed out of the walls (0.13 m round him), then onto the
// highest floor within a step up or down of his feet. False, leaving him where he was, when there is
// no floor there or the step would cross a wall.
static bool s_drop;                    // walk_step went over a drop

static bool walk_step(float* x, float* y, float* z, float dx, float dz)
{
	float nx = *x + dx, nz = *z + dz, ny;
	col_push(&s_col, &nx, &nz, *y, 900.0f, 130.0f);
	// Never through a wall. In a gap narrower than James two walls push against each other and can
	// carry him across one: the step goes as asked then, unpushed, if that crosses nothing and takes
	// him no closer to a wall or column (unpushed, he could otherwise squeeze on through any opening
	// narrower than him, or through a pole, that lies ahead in the gap).
	if (col_crosses(&s_col, *x, *z, nx, nz, *y, 900.0f)) {
		nx = *x + dx, nz = *z + dz;
		if (col_crosses(&s_col, *x, *z, nx, nz, *y, 900.0f) ||
		    col_clearance(&s_col, nx, nz, *y, 900.0f, 130.0f) < col_clearance(&s_col, *x, *z, *y, 900.0f, 130.0f) - 0.5f)
			return false;
	}
	if (col_floor_climb(&s_col, nx, nz, *y, 160.0f, 160.0f, &ny)) {
		*x = nx, *z = nz, *y = ny;
		return true;
	}
	if (nx == *x && nz == *z)
		return false;
	// over a drop (fall_update)
	bool drop = col_floor_climb(&s_col, nx, nz, *y, 160.0f, 1500.0f, &ny);
	// The open areas' tiles leave gaps of up to about 60 units between their floors (cb05 and cb52
	// meet at x 19950 / 20000), which James walks over on the PC: with floor a little further on at
	// the same height he goes on at his height.
	float mx = nx - *x, mz = nz - *z, ml = sqrtf(mx * mx + mz * mz);
	if (!col_floor(&s_col, *x + mx / ml * 100.0f, *z + mz / ml * 100.0f, *y, 40.0f, &ny)) {
		if (!drop)
			return false;
		*x = nx, *z = nz;
		s_drop = true;
		return false;
	}
	*x = nx, *z = nz;
	return true;
}

// One frame's move: in steps of at most 60 units, under half his width. A run on a slow frame (up to
// 160 units at the 1/15 s the frame time is held to) took him through a thin wall in one step, and
// the push then held him on its far side, often with no floor to go on to. split false: the move in
// one step, as before (the autotest's stuck scan compares the two).
static void walk_move(float* x, float* y, float* z, float dx, float dz, bool split)
{
	float len = sqrtf(dx * dx + dz * dz);
	int n = split && len > 60.0f ? (int)ceilf(len / 60.0f) : 1;
	for (int i = 0; i < n; i++)
		if (!walk_step(x, y, z, dx / (float)n, dz / (float)n))
			break;
}

// Ways James can walk on from a place: of eight directions, those where two steps take him more
// than 40 units.
static int open_ways(float x, float y, float z)
{
	int n = 0;
	for (int k = 0; k < 8; k++) {
		float a = (float)k * (float)M_PI / 4.0f, dx = sinf(a) * 60.0f, dz = cosf(a) * 60.0f;
		float px = x, py = y, pz = z;
		if (walk_step(&px, &py, &pz, dx, dz) && walk_step(&px, &py, &pz, dx, dz) &&
		    hypotf(px - x, pz - z) > 40.0f)
			n++;
	}
	return n;
}

// Getting James out of a place he cannot leave (the port's own, no PC counterpart). Every half
// second he spends in an open place is remembered, up to eight of them; when the stick has been
// held for a second without taking him anywhere and no way out is open, he goes back to the
// latest remembered place that is open, as if he had never gone further.
#define CRUMBS 8
static struct {
	float p[CRUMBS][3];
	int n, stage;
	float t, held, moved;
} s_crumbs;

static void unstick_update(bool want, float moved, float dt)
{
	if (s_crumbs.stage != ev_stage()) {
		memset(&s_crumbs, 0, sizeof s_crumbs);
		s_crumbs.stage = ev_stage();
	}
	if ((s_crumbs.t += dt) >= 0.5f) {
		s_crumbs.t = 0.0f;
		const float* last = s_crumbs.n ? s_crumbs.p[s_crumbs.n - 1] : NULL;
		if ((!last || hypotf(s_px - last[0], s_pz - last[2]) > 150.0f) && open_ways(s_px, s_py, s_pz) >= 3) {
			if (s_crumbs.n == CRUMBS)
				memmove(s_crumbs.p[0], s_crumbs.p[1], sizeof s_crumbs.p[0] * (CRUMBS - 1)), s_crumbs.n--;
			s_crumbs.p[s_crumbs.n][0] = s_px, s_crumbs.p[s_crumbs.n][1] = s_py, s_crumbs.p[s_crumbs.n][2] = s_pz;
			s_crumbs.n++;
		}
	}
	if (!want) {
		s_crumbs.held = s_crumbs.moved = 0.0f;
		return;
	}
	s_crumbs.held += dt;
	s_crumbs.moved += moved;
	if (s_crumbs.held < 1.0f)
		return;
	bool trapped = s_crumbs.moved < 30.0f && open_ways(s_px, s_py, s_pz) == 0;
	s_crumbs.held = s_crumbs.moved = 0.0f;
	if (!trapped)
		return;
	for (int i = s_crumbs.n - 1; i >= 0; i--) {
		const float* c = s_crumbs.p[i];
		float ny;
		if (hypotf(c[0] - s_px, c[2] - s_pz) < 100.0f || !col_floor(&s_col, c[0], c[2], c[1], 200.0f, &ny) ||
		    open_ways(c[0], ny, c[2]) < 3)
			continue;
		perf_event("unstick", "trapped at %.0f %.0f %.0f, back to %.0f %.0f %.0f", s_px, s_py, s_pz, c[0], ny, c[2]);
		playtest_log("unstick: trapped at %.0f %.0f %.0f, back to %.0f %.0f %.0f", s_px, s_py, s_pz, c[0], ny, c[2]);
		s_px = c[0], s_py = ny, s_pz = c[2];
		s_crumbs.n = i + 1;          // the later places led here
		s_vel[0] = s_vel[1] = 0.0f;
		s_gamecam_reset = true;
		return;
	}
	// nothing remembered (a save made there): the nearest open place on rings round him that no wall
	// stands between
	for (float r = 150.0f; r <= 1500.0f; r += 150.0f)
		for (int k = 0; k < 16; k++) {
			float a = (float)k * (float)M_PI / 8.0f, x = s_px + sinf(a) * r, z = s_pz + cosf(a) * r, y;
			if (!col_floor(&s_col, x, z, s_py, 300.0f, &y) || col_crosses(&s_col, s_px, s_pz, x, z, s_py, 900.0f) ||
			    open_ways(x, y, z) < 3)
				continue;
			perf_event("unstick", "trapped at %.0f %.0f %.0f, to %.0f %.0f %.0f", s_px, s_py, s_pz, x, y, z);
			playtest_log("unstick: trapped at %.0f %.0f %.0f, to %.0f %.0f %.0f", s_px, s_py, s_pz, x, y, z);
			s_px = x, s_py = y, s_pz = z;
			s_vel[0] = s_vel[1] = 0.0f;
			s_gamecam_reset = true;
			return;
		}
}

// A stage program walking James to a point (host_walk_to)
static struct { bool asked, walking; float x, z, t; } s_auto;

// 0x59c090, stage 7's code by room record: ap50's red light (the fifth) is on while Pyramid Head stands
// behind the bars (0x48c9d0 gives 4: flag 69 and not 70), ap42's only one from flag 69 on.
static void record_lights(void)
{
	if (s_env.map_id == 0x90032)
		chrlight_points(ev_flag(69) && !ev_flag(70) ? 5 : 4);
	else if (s_env.map_id == 0x9002a)
		chrlight_points(ev_flag(69) ? 1 : 0);
}

static void player_update(const Stick* cp, u32 held, float dt)
{
	if (boat_active()) {
		// the boat (0x53e760): the stick picks the oars, the run key pulls them full
		float bx = cp->dx / 156.0f, by = cp->dy / 156.0f, pos[3] = { s_px, s_py, s_pz };
		BoatInput bi = { fabsf(bx) < 0.12f ? 0.0f : bx, fabsf(by) < 0.12f ? 0.0f : by, false, false, false, false,
		                 (held & PAD_CIRCLE) != 0 };
		boat_update(&bi, s_have_col ? &s_col : NULL, dt, pos, &s_yaw, s_vel, &s_turn_speed);
		s_px = pos[0], s_py = pos[1], s_pz = pos[2];
		// the lake's tiles do not touch, so no neighbour streams in: twice a second the room within
		// 3000 of the boat that is nearer than the one loaded becomes the room (the hotel pier's
		// for the disembark scene)
		static float s_boat_room_t;
		if ((s_boat_room_t -= dt) <= 0.0f) {
			s_boat_room_t = 0.5f;
			int best = -1;
			float bd = room_dist(s_room, s_px, s_pz);
			for (int i = 0; i < s_nrooms; i++) {
				float d = room_has_bounds(i) ? room_dist(i, s_px, s_pz) : 1e9f;
				if (i != s_room && d < 3000.0f && d + 1.0f < bd)
					best = i, bd = d;
			}
			if (best >= 0) {
				s_room = best;
				s_keep_player = true;
				load_current();
				s_keep_player = false;
			}
		}
		return;
	}
	MoveInput in;
	memset(&in, 0, sizeof in);
	// The left stick reads about +-156 at the rim, which move.c takes as the PC's 127 (0x52e110 then
	// applies the PC's own dead zones). The PC's DirectInput dead zone sits in the encrypted 0x56e3b0;
	// in its place the pad's rest noise, under 12 % of the rim, reads as centred (port-only).
	float x = cp->dx / 156.0f, y = cp->dy / 156.0f;
	if (x * x + y * y < 0.12f * 0.12f)
		x = y = 0.0f;
	in.x = x > 1.0f ? 1.0f : x < -1.0f ? -1.0f : x;
	in.y = y > 1.0f ? 1.0f : y < -1.0f ? -1.0f : y;
	// Enhanced Edition "EnableToggleSprint": B toggles running, which stops when James stops. With
	// Rotational Style that is when the stick no longer pushes him ahead; with Directional Style and
	// the behind camera the stick's way is his way, so only when it is let go (the stick's own y,
	// which the earlier test read, ended a run sideways or towards the camera at once).
	static bool s_run_latched;
	if (s_toggle_run) {
		bool tank = playtest_steering() || (s_controls == MOVE_TANK && !behind_camera());
		if (s_run_pressed)
			s_run_latched = !s_run_latched;
		if (tank ? in.y <= 0.0f : in.x == 0.0f && in.y == 0.0f)
			s_run_latched = false;
	}
	s_run_pressed = false;
	static u32 s_prev_held;
	in.run = s_toggle_run ? s_run_latched : (held & PAD_CIRCLE) != 0;
	in.strafe_l = (held & GK_STRAFE_L) != 0;
	in.strafe_r = (held & GK_STRAFE_R) != 0;
	in.strafe_l_down = in.strafe_l && !(s_prev_held & GK_STRAFE_L);
	in.strafe_r_down = in.strafe_r && !(s_prev_held & GK_STRAFE_R);
	in.turn180 = (held & GK_TURN180) && !(s_prev_held & GK_TURN180);
	s_prev_held = held;
	in.control = playtest_steering() ? MOVE_TANK : s_controls;
	in.camera_yaw = gamecam_yaw();
	if (behind_camera() && !playtest_steering()) {
		// the port's behind camera (tpcam.c): the stick is camera-relative, read every frame
		in.control = MOVE_2D;
		in.camera_yaw = tpcam_yaw();
		in.cam_live = true;
	}
	in.place = s_place;
	// under the weapon (combat_legs): the hold stance and the weapon's walking and running flags
	CombatLegs lg;
	if (combat_legs(&lg) && lg.aim) {
		in.aim = true;
		in.locked = lg.locked;
		in.attack_seq = lg.attack_seq;
		in.aim_walk = lg.walk;
		in.aim_run = lg.run;
		in.keep_gait = lg.attacking;
		in.stick_strafe = behind_camera();
	}
	// a program's walk (host_walk_to), asked for again each frame it goes on
	s_auto.walking = s_auto.asked;
	s_auto.asked = false;
	if (s_auto.walking) {
		float dx = s_auto.x - s_px, dz = s_auto.z - s_pz, d = hypotf(dx, dz);
		in.autowalk = true;
		in.auto_gait = d > 3500.0f ? 2 : d > 87.5f ? 1 : 0;
		in.auto_yaw = atan2f(dx, dz);
		s_auto.t += dt;
	} else {
		s_auto.t = 0.0f;
	}
	in.hp_frac = combat_hp() / JAMES_HP_MAX;
	in.maria = combat_own_footsteps();
	in.drag = combat_grip() == 8;
	// 0x5422b0: an enemy is about (the PC's battle flag 0x400; here one that has seen or heard James)
	for (int i = 0; i < enemy_count() && !in.enemy_near; i++) {
		const Enemy* e = enemy_get(i);
		in.enemy_near = enemy_alive(e) && !enemy_is_down(e) && e->alert > 0.0f && e->p_dist < 8000.0f;
	}
	if (s_have_col) {
		// 0x536a20: a wall within 250 of a 900 probe ahead stops a run before it starts
		float ex = s_px + sinf(s_yaw) * 900.0f, ez = s_pz + cosf(s_yaw) * 900.0f;
		col_clamp_ray(&s_col, s_px, s_pz, &ex, &ez, s_py - 750.0f);
		in.wall_ahead = hypotf(ex - s_px, ez - s_pz) < 250.0f;
	}
	MoveOut mo;
	move_update(&in, &s_yaw, dt, &mo);
	s_turn_speed = mo.turn_speed;
	float ox = s_px, oz = s_pz;
	if (s_have_col) {
		// 0x54ef10 (0x548bf0 with a target locked): he slows on a slope, each axis by the squared cosine of the
		// floor's normal along it (0x1fbaa64, found by 0x534be0 from 250 above his left foot to 750 below, the
		// port: his feet, as walk_step). On the 30 degree stairs under the Historical Society 1535 a second
		// for 2000: without it he outran the camera, which goes down 1000 a second at most (0x6c8508).
		static float n[3] = { 0.0f, 1.0f, 0.0f };
		col_floor_normal(&s_col, s_px, s_pz, s_py, 160.0f, 750.0f, n);
		mo.dx *= cosf(n[0]) * cosf(n[0]);
		mo.dz *= cosf(n[2]) * cosf(n[2]);
		s_drop = false;
		walk_move(&s_px, &s_py, &s_pz, mo.dx, mo.dz, true);
		if (s_drop)
			s_falling = true, s_fall_deep = false, s_fall_v = s_fall_t = 0.0f;
		unstick_update(in.x != 0.0f || in.y != 0.0f, hypotf(s_px - ox, s_pz - oz), dt);
	} else {
		s_px += mo.dx;
		s_pz += mo.dz;
	}
	s_vel[0] = dt > 0.0f ? (s_px - ox) / dt : 0.0f;
	s_vel[1] = dt > 0.0f ? (s_pz - oz) / dt : 0.0f;

	// James' footsteps on the PC's frames of his clips (move.c); Maria's come from combat.c
	if (mo.step && !combat_own_footsteps()) {
		float feet[3] = { s_px, s_py, s_pz };
		sfx_footstep(mo.step_volume, feet);
		water_in_step(feet);
		blood_footstep(feet, s_yaw);    // a step in a pool leaves footprints after it (blood.c)
	}
	if (mo.scrape) {
		float feet[3] = { s_px, s_py, s_pz };
		sfx_play_at(11067, 0.3f, feet);     // 0x2b3b: the great knife dragged along the floor
	}
}

// James' head (0x535720): it turns to the locked target or to the nearest enemy, person or item he
// can see, and with the look key held it follows the left stick. The angles ease towards their aim
// at 20 x 0.3235 of the gap a second (0x5343e0) and stop at 0.8 to either side, 0.5 up, 0.4 down.
static float s_look_yaw, s_look_pitch;

static void head_update(const Stick* cp, u32 gheld, float dt, bool on)
{
	float ty = 0.0f, tp = 0.0f;
	int st = move_last()->state;
	bool stick = fabsf(s_orbit[0]) >= 0.15f || fabsf(s_orbit[1]) >= 0.15f;
	if (on && (stick || (st != MV_RELAX && st != MV_ALERT))) {
		// looking (the key held, or turned on with Switch; the behind camera's Look only recentres
		// it, so there the key held): the head follows the left stick
		if (s_tp_live ? (gheld & GK_LOOK) != 0 : s_look_on) {
			float x = cp->dx / 156.0f, y = cp->dy / 156.0f;
			// 0x535720 with the Enhanced Edition's search camera: the right stick, the left moving James
			x = fabsf(s_orbit[0]) >= 0.15f ? s_orbit[0] : 0.0f, y = fabsf(s_orbit[1]) >= 0.15f ? s_orbit[1] : 0.0f;
			ty = x * 0.8f;                     // the stick right turns the head right (yaw up)
			tp = y * (y >= 0.0f ? 0.5f : 0.4f);
		} else {
			static float pts[33][3];
			int n = stagemdl_look_points(pts, 32, s_py);
			CombatBody body = { &s_px, &s_py, &s_pz, &s_yaw };
			EnPlayer jp = combat_enplayer(&body, flash_lit()), mp;
			if (maria_target(&jp, &mp))
				pts[n][0] = mp.x, pts[n][1] = mp.y - 800.0f, pts[n][2] = mp.z, n++;
			float at[3];
			if (combat_look_target(&body, (const float (*)[3])pts, n, at)) {
				float dx = at[0] - s_px, dz = at[2] - s_pz;
				ty = remainderf(atan2f(dx, dz) - s_yaw, 2.0f * (float)M_PI);
				tp = atan2f((s_py - 800.0f) - at[1], hypotf(dx, dz));   // Y points down
			}
		}
	}
	ty = ty < -0.8f ? -0.8f : ty > 0.8f ? 0.8f : ty;
	tp = tp < -0.4f ? -0.4f : tp > 0.5f ? 0.5f : tp;
	float k = 20.0f * 0.32345787f * dt;
	k = k > 1.0f ? 1.0f : k;
	s_look_yaw += (ty - s_look_yaw) * k;
	s_look_pitch += (tp - s_look_pitch) * k;
}

// Character shadows this frame (shadow.c): in the dark rooms the PC casts stencil shadows from
// James' flashlight, where the record has ShadowDarkNess set (0x47bb00); elsewhere the drop
// shadows. In cutscenes the scene's James has the lamp (flash_from_bone) and demo.c the exceptions. The darkness is the Enhanced Edition's, faded in over about 33 frames when the
// flashlight comes on, as EE's SetShadowFading does (3 of 100 a frame).
static float s_clip_far;                 // (defined with the projection, below)

static void shadow_frame(bool paused)
{
	static float fade;
	float k = 0.0f;
	shadow_view(view_eye(), s_clip_far);
	if (!s_opt.shadows) {
		shadow_begin(s_chrflash.pos, s_chrflash.dir, s_chrflash.cone, 0.0f);
		return;
	}
	// 0x5a8370: the lit rooms (gFlashlightAvailable 1) and the dark ones whose record has no
	// ShadowDarkNess get the drop shadows instead
	if (s_cam.mode == CAM_PLAYER && s_state == ST_GAME && (!s_env.dark || s_env.shadow == 0)) {
		fade = 0.0f;
		const float* eye = view_eye();
		shadow_begin_drop(s_env.map_id, eye);
		return;
	}
	// 0x5aad70 lights two rooms' shadows its own way (by the map at James' feet, 0x5abf70): hotel room
	// 312 (rr91) from far above, light kind 4; apartment ap42 with the flashlight off from its lamp,
	// a spot at (-58350, -700, 19275). The PC casts there without the flashlight (0x5a8370 only asks
	// for a dark room with ShadowDarkNess). The Enhanced Edition never fades room 312's shadows and
	// fades the others back in at 1 % every other frame after the flashlight goes off
	// (IDirect3DDevice8.cpp SetShadowFading, zlib licence).
	bool play = s_cam.mode == CAM_PLAYER && s_state == ST_GAME && s_env.shadow != 0;
	// A room's own spot (room_spot) casts too: the PC's footage of room 205 before the flashlight is
	// taken shows James and the mannequin throwing their shadows on the wall it lights, and the
	// Enhanced Edition adds nothing there. (Read from 0x5a8370 alone, 0x5a5860 would clear them while
	// 0x48c840 is 0; which test lets them through is not traced.)
	bool room312 = s_env.map_id == 0xc005b, lamp = s_env.map_id == 0x9002a && !s_flash_james;
	bool spot = s_chrflash.room;
	static bool lamp_was;
	if (play && (s_flash_james || room312 || lamp || spot)) {
		int room = bgm_room_id(ev_glb_crd(), s_px, s_pz);
		if (lamp && !lamp_was)
			fade = 0.0f;
		if (room312)
			fade = 1.0f;
		else if (!paused)
			fade = fminf(1.0f, fade + (lamp ? 0.5f / 100.0f : 0.03f));
		k = shadow_ee_opacity(room, prog_chapter() == 1) / 255.0f * fade;
	} else {
		fade = 0.0f;
	}
	lamp_was = play && lamp;
	if (play && room312) {
		static const float down[3] = { 0.0731137f, 0.683614f, 0.726173f };   // 0x3d95bca0 0x3f2f0154 0x3f39e673
		shadow_begin_parallel(down, k);
	} else if (play && spot) {
		shadow_begin(s_chrflash.pos, s_chrflash.dir, s_chrflash.cone, k);
	} else if (play && lamp) {
		static const float at[3] = { -58350.0f, -700.0f, 19275.0f }, dir[3] = { -0.362000f, 0.769000f, 0.326000f };
		shadow_begin(at, dir, s_chrflash.cone, k);
	} else {
		shadow_begin(s_chrflash.pos, s_chrflash.dir, s_chrflash.cone, k);
	}
	// the maps' own shadow models under the same light (0x5aad70 -> 0x5a4ed0, shadow.c)
	if (s_cam.mode == CAM_PLAYER && s_state == ST_GAME && s_env.dark && s_env.shadow != 0) {
		const char* rooms[1 + MAX_NB];
		int n = 0;
		rooms[n++] = s_rooms[s_room];
		for (int i = 0; i < s_nnb; i++)
			rooms[n++] = s_rooms[s_nb_idx[i]];
		shadow_maps_set(s_areas[s_area], rooms, n);
		ShadowMapCtx c = { s_env.map_id, s_env.shadow, s_flash_james, { s_px, s_py, s_pz }, s_yaw, { 0 } };
		memcpy(c.cam, view_eye(), sizeof c.cam);
		shadow_cast_maps(&c);
	}
}

static void draw_james(const Mat4* proj, const Mat4* view)
{
	if (!s_have_james)
		return;
	Mat4 model, mv;
	mat4_identity(&model);
	mat4_translate(&model, s_px, s_py, s_pz);
	mat4_rotate_y(&model, s_yaw);
	boat_james_model(&model);
	mat4_mul(&mv, view, &model);
	gfx_projection(proj);
	gfx_modelview(&mv);
	gfx_depth(GFX_DEPTH_WRITE);
	gfx_fog(s_chr_nofog ? NULL : scene_fog());
	// The pose: combat.c's clip while it has James (readied, attacking, hurt), else his legs' (move.c),
	// crossfaded into at each change of clip the way the PC's anime code does (chr_pose_blend)
	const MoveOut* mo = move_last();
	const Anim* anim = &s_james_anim;
	float frame = mo->frame, blend = mo->blend;
	int cloop[2] = { 0, 0 };
	bool armed = combat_james_anim(&anim, &frame, cloop);   // armed: the weapon's animation set
	float upper_frame = frame;
	// Under the weapon the legs can walk, back off, strafe or run (combat_legs): they play move.c's
	// clip and the upper body combat's, as the PC plays the two parts on their own anime (0x539140).
	// Standing in the hold stance the whole body takes combat's clip (its lower part is the stance).
	CombatLegs lg;
	bool split = armed && !combat_james_free() && combat_legs(&lg) && mo->state != MV_HOLD && mo->state != MV_STAND;
	bool legs = !armed || combat_james_free() || split;
	int clip = mo->clip.start;
	if (legs)
		frame = mo->frame;
	else
		clip = combat_james_clip(&blend);
	static ChrBlend s_jblend;
	static int s_jclip = -1;
	static bool s_jlegs, s_jsplit;
	static const Anim* s_janim;
	if (clip != s_jclip || legs != s_jlegs || anim != s_janim || split != s_jsplit) {
		if (legs != s_jlegs || anim != s_janim || split != s_jsplit)
			chr_blend_start(&s_jblend, 8.0f / 30.0f);    // from combat's clip to the legs' or back
		else if (legs && mo->sync)
			chr_blend_start_sync(&s_jblend, anim, mo->from_start, mo->clip.start,
			                     mo->clip.end - mo->clip.start + 1, blend);
		else
			chr_blend_start(&s_jblend, blend);
		s_jclip = clip;
		s_jlegs = legs;
		s_jsplit = split;
		s_janim = anim;
	}
	// James' and Maria's skeletons have two roots, the upper body under bone 0 and the legs under 1
	s_jblend.upper_root = split ? 0 : -1;
	s_jblend.upper_anim = split ? anim : NULL;
	s_jblend.upper_frame = upper_frame;
	// a looping clip's last frame blends back to its first (chr_pose_loop), as on the PC
	bool lloop = legs && mo->clip.loop;
	s_jblend.loop_start = lloop ? mo->clip.start : legs ? 0 : cloop[0];
	s_jblend.loop_end = lloop ? mo->clip.end : legs ? 0 : cloop[1];
	s_jblend.upper_loop_start = cloop[0];
	s_jblend.upper_loop_end = cloop[1];
	// the head and neck bones: James' hll_jms 15 and 8, Maria's lxx_mar 9 and 6
	bool jms = s_james.n_bones == 41, mar = s_james.n_bones == 36;
	s_jblend.look_head = jms ? 15 : mar ? 9 : -1;
	s_jblend.look_neck = jms ? 8 : mar ? 6 : -1;
	s_jblend.neck_share = 0.2f;
	s_jblend.look_yaw = demo_active() ? 0.0f : s_look_yaw;
	s_jblend.look_pitch = demo_active() ? 0.0f : s_look_pitch;
	if (!boat_james_pose(&s_james, s_anim_dt))
		chr_pose_blend(&s_james, anim, frame, &s_jblend, s_anim_dt);
	// Characters are lit like the PC's (chrlight.c: the room's character lights, the strongest
	// point and spot lights near each character, ambient 2.1 x Ambient + 0.3 x level). Full bright
	// in the viewer.
	bool own = s_cam.mode == CAM_PLAYER && !s_chr_begun;
	if (s_cam.mode == CAM_PLAYER) {
		if (own) {
			record_lights();
			chrlight_begin(view, s_env.amb, s_flash_level, bright_scale(), &s_chrflash);
		}
		float at[3] = { s_px, s_py, s_pz };
		chrlight_at(at, true);
	} else {
		static const GfxLights full = { .ambient = { 1.0f, 1.0f, 1.0f } };
		gfx_lights(&full);
	}
	shadow_mark_begin();                  // characters take no shadow (shadow.c)
	float jat[3] = { s_px, s_py, s_pz };
	// James' shadow (Draw_Jms_Shadow 0x509870): his drop shadow in lit rooms; in a dark room the
	// light of sh2shd_get_jms_shadow_env (0x5acaf0), of which only kind 5 at a room's own spot is
	// ported (room 205 before the flashlight is taken: his wall shadow). The self shadows the PC
	// casts under his own flashlight (kinds 1 to 3, 0x5aa4b0) are not ported (port/STATUS.md).
	shadow_cast_james(&s_james, jat, s_yaw, s_chrflash.room ? s_chrflash.pos : NULL);
	combat_set_parts(move_last()->state);
	chr_ray_skip(!s_chrflash.room);        // his own lamp is on his chest
	chr_draw(&s_james);
	chr_ray_skip(false);
	Mat4 reflect, mmv;
	bool mirror = s_state == ST_GAME && s_cam.mode == CAM_PLAYER && demo_mirror(jat, &reflect);
	if (mirror) {
		Mat4 mirrored;
		mat4_mul(&mirrored, &reflect, &model);
		mat4_mul(&mmv, view, &mirrored);
		gfx_modelview(&mmv);
		chr_set_mirrored(true);
		chr_draw(&s_james);
		chr_set_mirrored(false);
		gfx_modelview(&mv);
	}
	combat_draw_weapon();
	if (mirror) {                          // the weapon's copy (0x48fed0, kind 0x820 + weapon)
		gfx_modelview(&mmv);
		combat_draw_weapon_mirrored();
		gfx_modelview(&mv);
	}
	combat_weapon_shadow(jat, s_yaw, s_chrflash.room ? s_chrflash.pos : NULL);
	if (s_state == ST_GAME) {
		enemy_draw(view, s_anim_dt);
		stagemdl_draw(view);   // the stage's own models (stagemdl.c)
		boat_draw(view);       // the boat on the lake (boat.c)
	}
	shadow_mark_end();
	if (own)
		chrlight_end();
}

// demo.c's per-character light factor (Enhanced Edition "EnemyRevealLighting")
static void demo_light_scale(float k)
{
	chrlight_ambient_scale(k);
}

static bool scene_floor(const float pos[3], float* y)
{
	return s_have_col && col_floor_climb(&s_col, pos[0], pos[2], pos[1], 200.0f, 1500.0f, y);
}

// Cutscene characters (demo.c), lit as in play; James himself only when the scene has none.
static void draw_demo(const Mat4* proj, const Mat4* view)
{
	gfx_projection(proj);
	gfx_depth(GFX_DEPTH_WRITE);
	gfx_fog(s_chr_nofog ? NULL : scene_fog());
	demo_light_hook(demo_light_scale);
	demo_floor_hook(scene_floor);
	record_lights();
	chrlight_begin(view, s_env.amb, s_flash_level, bright_scale(), &s_chrflash);
	s_chr_begun = true;
	shadow_mark_begin();
	demo_draw(view);
	shadow_mark_end();
	demo_light_hook(NULL);
	if (!demo_has_james())
		draw_james(proj, view);
	else if (s_state == ST_GAME)
		// the PC draws the stage's placed models through scenes too: the burnt painting (0x534,
		// xag.mdl) over the hole in the burning stairs' wall shows all through fire_agl
		stagemdl_draw(view);
	s_chr_begun = false;
	chrlight_end();
}

// The map pixel shader PS1: texture x vertex light, plus twice texture x beam
static void map_material(bool textured, int group)
{
	static const u32 group_color[3] = { 0xFFD0A060, 0xFF40C0FF, 0xFF4040FF };   // ABGR
	if (s_render_mode == 1 || s_map_test == 5)
		gfx_material(GFX_RGB_COLOUR, GFX_A_COLOUR, s_map_test == 5 ? 0xFF808080 : group_color[group]);
	else if (textured)
		gfx_material(s_map_test == 3 ? GFX_RGB_TEX_VERTEX : GFX_RGB_TEX_BEAM, GFX_A_TEX_VERTEX, 0xffffffff);
	else
		gfx_material(GFX_RGB_BEAM, GFX_A_VERTEX, 0xffffffff);
}

// A .map material with no texture (texture id 0): 0x5b0130 sets each draw record's texture on
// stage 0 whatever it is, and the map pixel shader (PS1, LIGHTING.md section 3) multiplies
// everything, the flashlight too, by that stage, which D3D samples as (0, 0, 0, 1) when no
// texture is set. So these surfaces come out opaque black on the PC, and only the fog colours
// them: the door openings of rooms 104, 209 and 301 in Wood Side (ap14, ap46, ap54), patches on
// town roofs (cb21, cb28, cc32, cc53) and a few more. Drawn with the vertex light they were white.
// (The loader's handling of id 0 is not traced; a null texture is assumed.)
static void map_material_black(void) { gfx_material(GFX_RGB_COLOUR, GFX_A_COLOUR, 0xFF000000); }

// Full-screen black overlay for door transitions.
static void draw_fade(float alpha)
{
	gfx_2d();
	gfx_material(GFX_RGB_COLOUR, GFX_A_COLOUR, (u32)(alpha * 255.0f) << 24);
	gfx_rect(0.0f, 0.0f, 400.0f, 240.0f, NULL);
}

// The PC's low health cross (0x4f6240): a square 0.1 of the screen width wide, right edge at 0.95
// of the width, bottom at 0.95 of the height, the red cross texture modulated by the alpha. The port
// draws the cross from three red quads instead of the texture.
static void draw_low_health(float alpha)
{
	// x 340..380, y 188..228 of 400 x 240; arms one third of the square thick
	gfx_2d();
	gfx_material(GFX_RGB_COLOUR, GFX_A_COLOUR, (u32)(alpha * 255.0f) << 24 | 0x1818D0);     // ABGR: red
	gfx_rect(353.3f, 188.0f, 366.7f, 228.0f, NULL);
	gfx_rect(340.0f, 201.3f, 353.3f, 214.7f, NULL);
	gfx_rect(366.7f, 201.3f, 380.0f, 214.7f, NULL);
}

// The map's batches and their chunks (room.h) are culled per eye: a box wholly outside one side of
// this eye's view volume, or wholly beyond its far plane, cannot show, so what lies in it is not
// sent. The GPU would clip all of it away, so the picture is the same; what is saved is vertex work.
// In the town and the forest the resident tiles surround James and only 2 to 8 % of their triangles
// reach the screen, so each eye sent 80,000 to 200,000 vertices of which most were thrown away
// port-only: the PC draws every map part.
static bool s_map_cull = true;          // debug.txt "mapcull 0" sends every map triangle, as before
static float s_clip_far = 100000.0f;    // the camera's far plane (clip w), set with the projection
static float s_frustum[5][4];           // this eye's half-spaces in world space: inside where >= 0

// From projection * view: w - x, w + x, w - y, w + y (together they hold w >= 0, in front of the
// eye) and far - w.
static void frustum_set(const Mat4* clip, float far)
{
	const Vec4* r = clip->r;
	for (int k = 0; k < 5; k++) {
		float* p = s_frustum[k];
		float sx = k == 0 ? -1.0f : k == 1 ? 1.0f : 0.0f, sy = k == 2 ? -1.0f : k == 3 ? 1.0f : 0.0f;
		float sw = k == 4 ? -1.0f : 1.0f;
		p[0] = sw * r[3].x + sx * r[0].x + sy * r[1].x;
		p[1] = sw * r[3].y + sx * r[0].y + sy * r[1].y;
		p[2] = sw * r[3].z + sx * r[0].z + sy * r[1].z;
		p[3] = sw * r[3].w + sx * r[0].w + sy * r[1].w + (k == 4 ? far * 1.01f : 0.0f);   // a margin for rounding
	}
}

// 0: the box cannot show; 1: it may; 2: it lies wholly inside, and so does all it holds.
static int box_test(const RoomBox* b)
{
	if (b->e[0] < 0.0f)
		return 1;                  // no vertices to bound (not expected): drawn as before
	int inside = 2;
	for (int k = 0; k < 5; k++) {
		const float* p = s_frustum[k];
		float d = p[0] * b->c[0] + p[1] * b->c[1] + p[2] * b->c[2] + p[3];
		float r = fabsf(p[0]) * b->e[0] + fabsf(p[1]) * b->e[1] + fabsf(p[2]) * b->e[2];
		if (d + r < 0.0f)
			return 0;
		if (d - r < 0.0f)
			inside = 1;
	}
	return inside;
}

#define RUN_GAP 1                       // hidden chunks a run of visible ones goes on over

// Which of a batch's chunks this eye can see, into vis (n_chunks of them): by the group boxes, and
// the chunks' own where a group is cut by the view's edge.
static void chunks_visible(const RoomBatch* b, u8* vis)
{
	for (u32 g = 0; g * ROOM_GROUP_CHUNKS < b->n_chunks; g++) {
		u32 c0 = g * ROOM_GROUP_CHUNKS, c1 = c0 + ROOM_GROUP_CHUNKS < b->n_chunks ? c0 + ROOM_GROUP_CHUNKS : b->n_chunks;
		int t = box_test(&b->groups[g]);
		for (u32 c = c0; c < c1; c++)
			vis[c] = t == 1 ? box_test(&b->chunks[c]) != 0 : t != 0;
	}
}

static u32 draw_room_group(const Room* r, int group)
{
	u32 calls = 0;
	gfx_vertices(r->vertices);
	const void* bound = r->vertices;
	// consecutive batches often share the material, its constants, the texture and the
	// alpha test: only what changes is set again
	int env_mode = -1, alpha = -1;
	const RoomMaterial* last_m = NULL;
	const Texture* last_tex = NULL;
	bool lit = s_cam.mode == CAM_PLAYER;
	for (u32 i = 0; i < r->n_batches; i++) {
		RoomBatch* b = &r->batches[i];
		if ((int)b->group != group || b->hidden || (s_only_batch >= 0 && (int)i != s_only_batch))
			continue;
		// the batch's chunks this eye can see (room.h), drawn as runs of consecutive ones
		int in = s_map_cull ? box_test(&b->box) : 2;
		if (!in)
			continue;
		static u8 vis[4096];
		u32 nc = b->chunks && in == 1 && b->n_chunks <= sizeof vis ? b->n_chunks : 1, c = 0;
		if (nc > 1)
			chunks_visible(b, vis);
		while (nc > 1 && c < nc && !vis[c])
			c++;
		if (c == nc)
			continue;
		RoomMaterial* m = &r->materials[b->material < r->n_materials ? b->material : 0];
		bool textured = m->tex != NULL && s_render_mode == 0 && s_map_test != 2 && s_map_test != 5;
		int mode = m->texture_id == 0 && s_render_mode == 0 ? 2 : (int)textured;
		if (mode != env_mode) {
			if (mode == 2)
				map_material_black();
			else
				map_material(textured, group);
			env_mode = mode;
		}
		if (!last_m || m->mode != last_m->mode || m->color != last_m->color)
			material_light(m, lit);
		last_m = m;
		if (textured && m->tex != last_tex) {
			tex_nearest(m->tex, s_map_test == 1);
			gfx_texture(m->tex);
			last_tex = m->tex;
		}
		// 0x5b4f10's D3DRS_ALPHATESTENABLE 1, ALPHAFUNC GREATER, ALPHAREF 0 for every part of both
		// passes, so only the texels it leaves out keep no depth (see draw_room). Only alpha 0 is cut:
		// the PC samples one level of its map textures, while the pack's mipmaps soften an atlas
		// region's alpha at its edge, and a higher reference cut those edges out on a console (light
		// lines along the ground's seams, where the fog showed through)
		int a = group == GROUP_TRANSPARENT || (textured && (m->flags & 1));
		if (a != alpha) {
			gfx_alpha_test(a != 0);
			alpha = a;
		}
		if (b->vertices != bound)
			gfx_vertices(bound = b->vertices);
		while (c < nc) {
			u32 end = c + 1;
			// a run goes on over a gap of a few hidden chunks: sending their triangles costs less
			// than another draw
			for (u32 k = end; nc > 1 && k < nc && k <= end + RUN_GAP; k++)
				if (vis[k])
					end = k + 1;
			u32 i0 = nc > 1 ? c * ROOM_CHUNK_TRIS * 3 : 0;
			u32 i1 = nc > 1 && end < nc ? end * ROOM_CHUNK_TRIS * 3 : b->index_count;
			gfx_draw_indexed(b->indices + i0, (int)(i1 - i0));
			calls++;
			c = end + 1;
			while (nc > 1 && c < nc && !vis[c])
				c++;
		}
	}
	return calls;
}

// A neighbour tile whose bounding box is entirely outside one clip plane cannot show: skip it (the
// primary tile is always drawn). clip = projection * view.
static bool room_visible(const Room* r, const Mat4* clip)
{
	int out[5] = { 0 };
	for (int c = 0; c < 8; c++) {
		Vec4 p = vec4(c & 1 ? r->bbox_max[0] : r->bbox_min[0], c & 2 ? r->bbox_max[1] : r->bbox_min[1],
		                       c & 4 ? r->bbox_max[2] : r->bbox_min[2], 1.0f);
		Vec4 q = mat4_apply(clip, p);
		out[0] += q.x < -q.w, out[1] += q.x > q.w;
		out[2] += q.y < -q.w, out[3] += q.y > q.w;
		out[4] += q.w <= 0.0f;     // behind the eye (depth is left alone)
	}
	if (out[4] == 8)
		return false;
	if (out[4])
		return true;               // corners behind the eye flip x and y: only a box wholly ahead is tested
	for (int i = 0; i < 4; i++)
		if (out[i] == 8)
			return false;
	return true;
}

static Mat4 s_clip_mtx;     // projection * view of the frame, for room_visible
static Mat4 s_room_mv;      // the frame's view, for a map piece stage code has moved (room_shift)

// One group of one room; a piece stage code has moved (room_shift, 0x47d710) with its own matrix and
// the view volume moved the other way, as its boxes are where it was loaded.
static u32 draw_room_at(const Room* r, int group)
{
	const float* sh = room_shift(r);
	if (!sh)
		return draw_room_group(r, group);
	float keep[5];
	for (int k = 0; k < 5; k++) {
		keep[k] = s_frustum[k][3];
		s_frustum[k][3] += s_frustum[k][0] * sh[0] + s_frustum[k][1] * sh[1] + s_frustum[k][2] * sh[2];
	}
	Mat4 mv = s_room_mv;
	mat4_translate(&mv, sh[0], sh[1], sh[2]);
	gfx_modelview(&mv);
	u32 calls = draw_room_group(r, group);
	gfx_modelview(&s_room_mv);
	for (int k = 0; k < 5; k++)
		s_frustum[k][3] = keep[k];
	return calls;
}

// The primary room and the resident neighbours, one group of every room at a time.
// 0x5b4f10 draws the map straight away (0x47d7f0, before the frame's ordering table with the
// characters is flushed) in two passes, the opaque parts with D3DRS_ALPHABLENDENABLE 0 and then the
// transparent ones with it on (SRCALPHA, INVSRCALPHA). D3DRS_ZWRITEENABLE stays 1 for both, with the
// alpha test GREATER 0: a grille writes its depth where its wires are, and the characters drawn
// after the map stay behind it. The decals come later (draw_room_decals).
static u32 draw_room_pass(int group)
{
	u32 calls = 0;
	bool vis[MAX_NB];
	for (int k = 0; k < s_nnb; k++)
	{
		Mat4 clip = s_clip_mtx;
		const float* sh = room_shift(&s_nb[k]);
		if (sh)
			mat4_translate(&clip, sh[0], sh[1], sh[2]);
		vis[k] = room_visible(&s_nb[k], &clip);
	}
	// The PC draws with D3DRS_CULLMODE D3DCULL_CW: 0x406ef0 turns culling off for its screen quad
	// and puts CW back after it, and nothing else in the exe changes it. Many camera roads stand
	// outside a room and look in through a wall that only faces inwards (the closet of hotel room
	// 0x9c, rr79; the last stairwell, ru73), so the map's back faces must not be drawn.
	gfx_cull(GFX_CULL_BACK);
	gfx_blend(group == GROUP_OPAQUE ? GFX_OPAQUE : GFX_ALPHA);
	gfx_depth(group == GROUP_OPAQUE ? GFX_DEPTH_WRITE : group == GROUP_TRANSPARENT ? GFX_DEPTH_WRITE_EQUAL
	                                                                               : GFX_DEPTH_TEST_EQUAL);
	gfx_depth_offset(group == GROUP_DECAL ? 0.0002f : 0.0f);
	if (s_map_test == 4 || s_map_test == 5)
		gfx_fog(NULL);
	calls += draw_room_at(&s_cur, group);
	for (int k = 0; k < s_nnb && s_map_test != 6; k++)
		if (vis[k])
			calls += draw_room_at(&s_nb[k], group);
	gfx_fog(scene_fog());
	gfx_depth_offset(0.0f);
	gfx_alpha_test(false);
	gfx_cull(GFX_CULL_NONE);
	return calls;
}

static u32 draw_room(void)
{
	if (!s_loaded)
		return 0;
	u32 calls = draw_room_pass(GROUP_OPAQUE);
	if (!s_opaque_only)
		calls += draw_room_pass(GROUP_TRANSPARENT);
	return calls;
}

// The map's decals do not go out with it: 0x47d8b0 -> 0x5b58d0 -> 0x5b5670 posts each into the
// frame's ordering table at its depth (0x5af7f0), with the characters. One nearer than a character
// covers it, such as the chain-link fence the first Lying Figure's scene (saisho) is shot through.
// Drawn after the characters against their depth, a decal shows wherever nothing is nearer.
static u32 draw_room_decals(const Mat4* proj, const Mat4* mv)
{
	if (!s_loaded || s_opaque_only)
		return 0;
	gfx_program(GFX_WORLD);
	gfx_projection(proj);
	gfx_modelview(mv);
	gfx_lights(&s_beam);
	gfx_fog(scene_fog());
	return draw_room_pass(GROUP_DECAL);
}

// ---------------------------------------------------------------- stage program services (prog.h)

static void host_message(const char* text) { show_message(text); }
static bool host_message_open(void) { return s_msg_page != NULL; }

static void host_panel(const char* text)
{
	if (!text) text = "";
	if (strcmp(text, s_panel)) {
		snprintf(s_panel, sizeof s_panel, "%s", text);
	}
}

// Stills from data/pic (tools/sh2conv/pics.py: pack/pic/<dir>/<name>.t3x, 512x256 RGB565). The
// programs name them like the PC's file ids ("apt_clock_memo" is pic/apt/clock_memo). The PC
// stretches its 512x512 stills to 4:3; a still alone fills the screen's width (1.25 x, a tenth of
// its height cut off at the top and the bottom, a port-only choice), while one under a puzzle keeps
// the 4:3 frame (320x240 over black) so none of the puzzle's sprites are cut off (draw_sprites).
static Texture s_pic_tex;
static bool s_pic_shown;

static bool host_picture(const char* name)
{
	if (s_pic_shown) {
		tex_free(&s_pic_tex);
		s_pic_shown = false;
	}
	if (!name)
		return false;
	ui_fade_in(0.5f);                // the picture comes up out of black
	char path[96];
	snprintf(path, sizeof path, PACK_DIR "/pic/%s", name);
	char* sep = strchr(path + strlen(PACK_DIR "/pic/"), '_');
	if (!sep)
		return false;
	*sep = '/';
	strncat(path, ".t3x", sizeof path - strlen(path) - 1);
	s_pic_shown = tex_load_path(&s_pic_tex, path);
	return s_pic_shown;
}

static bool s_memo_open;
static int s_memo_place;             // gMemoListHitbox (0x499c30): how far the chosen row is from the middle one
static int s_memo_sel, s_memo_view, s_memo_cur;    // view: 0 the list, 1 a picture, 2 its text

// Every still fills the screen's width (port-only, STATUS section 3): 400 x 300 round the middle,
// a tenth of its height cut at the top and at the bottom, where the PC keeps it 4:3 in the middle; a
// puzzle's sprites scale with it (draw_sprites).
static void draw_picture(void)
{
	draw_fade(1.0f);
	gfx_material(GFX_RGB_TEX_COLOUR, GFX_A_COLOUR, s_memo_open && s_memo_view == 0 ? 0xffbfbfbf : 0xffffffff);
	gfx_texture(&s_pic_tex);
	gfx_blend(GFX_OPAQUE);
	gfx_rect(0.0f, -30.0f, 400.0f, 270.0f, NULL);
}

// ---------------------------------------------------------------- map screen and memo list


// The screens' fades (0x4ee620), black over everything once the frame's text is out: in to nothing, or
// out to black, then what closes the screen, then in again.
static struct { float a, speed; void (*then)(void); u64 tick; } s_uif;

static void ui_fade_in(float sec)
{
	s_uif.a = 1.0f, s_uif.speed = -1.0f / sec, s_uif.then = NULL;
	s_uif.tick = sys_time();
}
static void ui_fade_out(float sec, void (*then)(void))
{
	s_uif.speed = 1.0f / sec, s_uif.then = then;
	s_uif.tick = sys_time();
}
static bool ui_fading_out(void) { return s_uif.speed > 0.0f; }

static void ui_fade_frame(void)
{
	u64 now = sys_time();
	float dt = (float)(now - s_uif.tick) / (float)SYS_SECOND;
	s_uif.tick = now;
	s_uif.a += s_uif.speed * dt;
	if (s_uif.speed > 0.0f && s_uif.a >= 1.0f) {
		void (*fn)(void) = s_uif.then;
		ui_fade_in(0.5f);
		if (fn)
			fn();
	} else if (s_uif.a <= 0.0f) {
		s_uif.a = 0.0f, s_uif.speed = 0.0f;
	}
	if (s_uif.a > 0.0f) {
		u32 c = (u32)(fminf(s_uif.a, 1.0f) * 255.0f);
		const u32 k[4] = { c, c, c, c };
		font_quad_px(NULL, 0, 0, 400, 240, 0, 0, 0, 0, k);
	}
}

// map.c's 2D service: triangles in the interface's 400 x 240 (y down), textured or flat, tinted by an
// 0xRRGGBBAA colour.
#define UI_MAX_VERTS 6144      // in one draw: up to 1024 glyphs of PC text (font.c)
static GfxVert s_ui_verts[UI_MAX_VERTS];

static void ui_draw(Texture* tex, const MapVert* v, int n, u32 rgba)
{
	if (n > UI_MAX_VERTS)
		return;
	for (int i = 0; i < n; i++)
		s_ui_verts[i] = (GfxVert){ v[i].x, v[i].y, 0.0f, v[i].u, v[i].v, { 255, 255, 255, 255 }, { 0, 0, 127, 0 } };
	gfx_2d();
	gfx_material(tex ? GFX_RGB_TEX_COLOUR : GFX_RGB_COLOUR, tex ? GFX_A_TEX_COLOUR : GFX_A_COLOUR,
	             (rgba & 0xff) << 24 | (rgba >> 8 & 0xff) << 16 | (rgba >> 16 & 0xff) << 8 | rgba >> 24);
	if (tex)
		gfx_texture(tex);
	gfx_vertices(s_ui_verts);
	gfx_draw(GFX_TRIANGLES, 0, n);
}

// The floor under a pool or a stain (blood.c), from the room's collision.
static bool blood_floor(float x, float z, float y_ref, float* y)
{
	return s_have_col && col_floor(&s_col, x, z, y_ref, 600.0f, y);
}

// The lens flare's seen test (lensflare.h). The PC reads its depth buffer (0x511170); the port
// casts a ray through the rooms' drawn triangles (camray.h), and chr_draw has tried those of everything
// else the frame drew: people, creatures, doors, props (chr_ray_set in lighting_frame).
static bool flare_clear(const float a[3], const float b[3])
{
	if (!s_tp_live) {                    // the behind camera has set them this frame
		const Room* rooms[1 + MAX_NB];
		int n = 0;
		rooms[n++] = &s_cur;
		for (int i = 0; i < s_nnb; i++)
			rooms[n++] = &s_nb[i];
		camray_set(rooms, n);
	}
	return !chr_ray_blocked() && camray_ready() && camray_cast(a, b) >= 1.0f;
}

// font.c's glyphs: textured triangles tinted per vertex, or without a texture the vertex colours alone
// (font_quad_px shades).
static void ui_draw_font(Texture* tex, const FontVert* v, int n)
{
	if (n > UI_MAX_VERTS)
		return;
	for (int i = 0; i < n; i++) {
		u32 c = v[i].rgba;
		s_ui_verts[i] = (GfxVert){ v[i].x, v[i].y, 0.0f, v[i].u, v[i].v,
		                           { c >> 24, c >> 16 & 0xff, c >> 8 & 0xff, c & 0xff }, { 0, 0, 127, 0 } };
	}
	gfx_2d();
	gfx_material(tex ? GFX_RGB_TEX_VERTEX : GFX_RGB_VERTEX, tex ? GFX_A_TEX_VERTEX : GFX_A_VERTEX, 0xffffffff);
	if (tex)
		gfx_texture(tex);
	gfx_vertices(s_ui_verts);
	gfx_draw(GFX_TRIANGLES, 0, n);
}


static bool screens_open(void) { return map_is_open() || s_memo_open; }

// The PC's map key (EventMain 0x48ecb0, at 0x48ef03): the map reads when the room isn't dark
// (0x47b1f0), the flashlight is on (0x48c840: item 18 switched on, flags 272 / 625 clear), in Born
// From a Wish (gChapterID 1), when 0x507e00 finds James lit (flag 625, map 0xb00bd) or in room 0xaa.
// Not ported: 0x507e00's third case, James in the list 0x507f00 fills while he is drawn with a light
// over 0.1. chrlight_lit (every room light at his feet) answered yes in nearly every dark room on a
// console (2026-11-13): the map always opened.
static bool map_readable(void)
{
	if (!s_env.dark || (flash_lit() && !ev_flag(625)) || prog_chapter() == 1)
		return true;
	if (ev_flag(625) || s_env.map_id == 0xb00bd)
		return true;
	return bgm_room_id(ev_glb_crd(), s_px, s_pz) == 0xaa;
}

static void open_map(void)
{
	if (!map_readable()) {
		show_message(ev_system_message(2));        // "It's too dark to read the map."
		return;
	}
	MapPlayer mp = { s_px, s_py, s_pz, s_yaw, ev_glb_crd(), prog_chapter() };
	// With no map of the area only the message shows. The PC's 0x49de50 (states 3, 4) would open the
	// town map once it is closed (flag 24); the port does not, asked for from play (2026-11-13).
	if (!map_area_known(&mp)) {
		show_message(ev_system_message(3));        // "I don't have a map of this area."
		return;
	}
	int r = map_open(&mp);
	if (r != MAP_NONE)
		sfx_play(0x2b17, 1.0f, 0.0f);
	if (map_is_open())
		ui_fade_in(0.5f);
}

static void open_memos(void)
{
	s_memo_open = true;
	s_memo_view = s_memo_sel = s_memo_place = 0;
	int list[64], n = memo_list(list, 64);     // 0x4989c0: at the memo read last
	for (int i = 0; i < n; i++)
		if (list[i] == s_memo_cur)
			s_memo_sel = i;
	host_picture("etc_p_memo");
	ui_fade_in(0.5f);
}

static void close_memos(void)
{
	s_memo_open = false;
	host_picture(NULL);
	host_panel(NULL);
}

// Event/memo.c: the memo paper or the memo's own still on top, the list and the texts below.
static bool memo_update(u32 down)
{
	int list[64], n = memo_list(list, 64);
	if (s_memo_view == 2) {          // the text was closed (message_update ran first)
		s_memo_view = 0;
		host_picture("etc_p_memo");
	}
	if (s_memo_view == 1) {
		if (!(down & (PAD_CROSS | PAD_CIRCLE)))
			return true;
		if (memo_kind(s_memo_cur) == 2) {
			show_message(memo_text(s_memo_cur));
			s_memo_view = 2;
			return true;
		}
		s_memo_view = 0;
		host_picture("etc_p_memo");
		return true;
	}
	if (down & (PAD_CIRCLE | PAD_START)) {
		sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
		close_memos();
		return true;
	}
	if (n && (down & (PAD_UP | PAD_DOWN))) {
		s_memo_sel = (s_memo_sel + (down & PAD_DOWN ? 1 : n - 1)) % n;
		s_memo_place += down & PAD_DOWN ? -1 : 1;
		s_memo_place = s_memo_place < -3 ? -3 : s_memo_place > 3 ? 3 : s_memo_place;
		sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
	}
	if (n && (down & PAD_CROSS)) {
		s_memo_cur = list[s_memo_sel % n];
		const char* pic = memo_picture(s_memo_cur, 0);
		host_picture(pic ? pic : "etc_p_memo");
		sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
		if (memo_kind(s_memo_cur) != 1 && pic) {
			s_memo_view = 1;
		} else {
			host_panel(NULL);
			show_message(memo_text(s_memo_cur));
			s_memo_view = 2;
		}
		return true;
	}
	return true;
}

// 0x499c30: the titles 32 apart about the screen's middle over the memo paper at three quarters of its light; from
// twelve on they go round, the first and last three fading, and the chosen one moves three rows either way before
// the list does. 0x498cf0: a green bar behind the chosen one, half through and 4 wider than its title each way.
static void memos_draw_top(void)
{
	if (!s_memo_open || s_memo_view != 0 || !font_ready())
		return;
	static const u8 FADE[13] = { 0x10, 0x20, 0x40, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x40, 0x20, 0x10 };
	int list[64], n = memo_list(list, 64), rows = n < 12 ? n : 13;
	for (int r = 0; r < rows; r++) {
		int i = n < 12 ? r : ((s_memo_place + s_memo_sel - 6 + r) % n + n) % n;
		float y = n < 12 ? (16 - n) * 16 + 32 * r : 48 + 32 * r;
		u32 a = n < 12 ? 255 : FADE[r] * 255 / 128;
		char t[72];
		snprintf(t, sizeof t, "%s", memo_title(list[i]) ? memo_title(list[i]) : "?");
		for (char* c = t; *c; c++)
			if (*c == '\n' || *c == '\f')
				*c = ' ';
		if (i == s_memo_sel) {
			float w = (font_width(FONT_BIG, t) * 0.5f + 4.0f) * 0.625f, y0 = 120.0f + (y - 256.0f) * 0.46875f, y1 = y0 + 15.0f;
			const MapVert v[6] = { { 200 - w, y0, 0, 0 }, { 200 + w, y0, 0, 0 }, { 200 + w, y1, 0, 0 },
			                       { 200 - w, y0, 0, 0 }, { 200 + w, y1, 0, 0 }, { 200 - w, y1, 0, 0 } };
			ui_draw(NULL, v, 6, 0x20602080);
		}
		font_text(FONT_BIG, 258, y + 2, t, FONT_CENTER, a * 3 / 4, a * 3 / 4);
		font_text(FONT_BIG, 256, y, t, FONT_CENTER, 0xfefefe00 | a, 0xfefefe00 | a);
	}
}

static void map_faded(void)
{
	map_close();
	host_panel(NULL);                // its legend, which map_update would take away
}

// One frame of the map or the memo list; true while one of them is open (the game waits).
static bool screens_update(u32 down, u32 held, const Stick* cp, float dt)
{
	prog_overlay_memo(s_memo_open && s_memo_view != 0 ? s_memo_cur : -1);   // 0x49a210 (prog_overlay.c)
	if (!screens_open()) {
		bool free = !prog_running() && !s_inv_open && !s_msg_page && !s_save_prompt && !s_warp_pending;
		if (free && (s_gdown & GK_MAP))
			open_map();
		if (!screens_open())
			return false;
	}
	if (message_update(down))        // "no map of this area" first, and the memo texts
		return true;
	static bool memo_was;
	if (memo_was && !s_memo_open)
		ui_fade_in(0.5f);
	memo_was = s_memo_open;
	if (ui_fading_out())
		return true;
	if (map_is_open() && !map_marking() && (down & (PAD_CIRCLE | PAD_START))) {
		ui_fade_out(0.5f, map_faded);    // out over half a second and in on the world
		return true;
	}
	if (map_is_open()) {
		map_update(down, held, cp, dt);
		host_panel(NULL);
		return true;
	}
	return memo_update(down);
}

// Clear data (prog.h): the PC keeps it in its system data, here in a file of its own.
#define CLEAR_PATH PACK_DIR "/clear.dat"
static void clear_load(void)
{
	u8 b[8] = { 0 };                 // the eighth, the spray's strength + 1, came later
	FILE* f = sys_open(CLEAR_PATH, "rb");
	size_t n = f ? fread(b, 1, 8, f) : 0;
	if (n >= 7 && !memcmp(b, "SHCL", 4)) {
		prog_clear_set(b + 4);
		prog_spray_set(n == 8 ? b[7] - 1 : 0);
	}
	if (f)
		fclose(f);
}

static void clear_save(void)
{
	u8 b[8] = { 'S', 'H', 'C', 'L' };
	prog_clear_get(b + 4);
	b[7] = (u8)(prog_spray_level() + 1);
	FILE* f = sys_open(CLEAR_PATH, "wb");
	if (f) {
		fwrite(b, 1, 8, f);
		fclose(f);
	}
}

// ---------------------------------------------------------------- puzzle overlays and map marking

// The sprite sheet of the still on screen (pack/sheet/<dir>/<name>.t3x, RGBA4) and this frame's
// sprites (prog_overlay.c fills the list while its program runs; it keeps it while paused).
static Texture s_sheet_tex;
static bool s_sheet_ok;
typedef struct { float xy[4][2], uv[4], alpha; } OvSprite;
static OvSprite s_sprites[48];
static int s_nsprites;

static bool host_sheet(const char* name)
{
	if (s_sheet_ok) {
		tex_free(&s_sheet_tex);
		s_sheet_ok = false;
	}
	s_nsprites = 0;
	if (!name)
		return false;
	char path[96];
	snprintf(path, sizeof path, PACK_DIR "/sheet/%s.t3x", name);
	s_sheet_ok = tex_load_path(&s_sheet_tex, path);
	return s_sheet_ok;
}

static void host_sprite(const float xy[4][2], const float uv[4], float alpha)
{
	if (!xy) {
		s_nsprites = 0;
		return;
	}
	if (s_nsprites >= (int)(sizeof s_sprites / sizeof *s_sprites))
		return;
	OvSprite* s = &s_sprites[s_nsprites++];
	memcpy(s->xy, xy, sizeof s->xy);
	memcpy(s->uv, uv, sizeof s->uv);
	s->alpha = alpha;
}

// Over the still: sprite units are -256..256 across the picture, y down; the PC's 320x240 picture
// area here is the still's full-width 400x300 (draw_picture).
static void draw_sprites(void)
{
	if (!s_sheet_ok || !s_pic_shown)
		return;
	for (int i = 0; i < s_nsprites; i++) {
		const OvSprite* s = &s_sprites[i];
		float u0 = s->uv[0] / s_sheet_tex.width, v0 = s->uv[1] / s_sheet_tex.height;
		float u1 = s->uv[2] / s_sheet_tex.width, v1 = s->uv[3] / s_sheet_tex.height;
		MapVert c[4];
		for (int k = 0; k < 4; k++)
			c[k] = (MapVert){ 200.0f + s->xy[k][0] * 0.78125f, 120.0f + s->xy[k][1] * 0.5859375f,
			                  k & 1 ? u1 : u0, k & 2 ? v1 : v0 };
		const MapVert v[6] = { c[0], c[1], c[3], c[0], c[3], c[2] };
		int a = (int)(s->alpha * 255.0f);
		ui_draw(&s_sheet_tex, v, 6, 0xffffff00 | (u32)(a < 0 ? 0 : a > 255 ? 255 : a));
	}
}

// 0x4a25c0: the cursor over a puzzle's still, 24 by 32 units from its point, texels 96..143, 64..127 of
// carsol's 256 x 128.
static void draw_puzzle_cursor(void)
{
	float x, y;
	if (!s_pic_shown || !prog_cursor(&x, &y))
		return;
	Texture* t = map_carsol();
	float x0 = 200.0f + x * 0.78125f, y0 = 120.0f + y * 0.5859375f, x1 = x0 + 24.0f * 0.78125f, y1 = y0 + 32.0f * 0.5859375f;
	float u0 = 96.0f / 256.0f, u1 = 143.0f / 256.0f, v0 = 64.0f / 128.0f, v1 = 127.0f / 128.0f;
	MapVert v[6] = { { x0, y0, u0, v0 }, { x1, y0, u1, v0 }, { x1, y1, u1, v1 },
	                 { x0, y0, u0, v0 }, { x1, y1, u1, v1 }, { x0, y1, u0, v1 } };
	if (t)
		ui_draw(t, v, 6, 0xffffffff);
}

// 0x49c0f0 / 0x49dbd0: a program marks the map; the map screen plays the marks by itself and the
// program goes on once it has closed.
static int s_mark_mode = -1;
static bool host_map_mark(int mode)
{
	if (s_mark_mode < 0) {
		MapPlayer mp = { s_px, s_py, s_pz, s_yaw, ev_glb_crd(), prog_chapter() };
		if (!map_mark_open(mode, &mp))
			return true;
		s_mark_mode = mode;
		sfx_play(0x2b17, 1.0f, 0.0f);
		return false;
	}
	if (map_is_open())
		return false;
	s_mark_mode = -1;
	return true;
}

// ---------------------------------------------------------------- results screen (0x447650)

static bool s_results;
static bool s_results_again;         // a clear data save's results, looked at again: nothing to save after them
static bool s_clear_saving;      // clearsave.c runs after the results
static void enter_title(void);

// The results in the PC's layout on the screen (0x447650): the title (message 0) in the big
// font, the labels right-aligned at 240 in the small font fading from white to grey, the values
// from 256 (both 32 further right in German, Italian and Spanish), a value yellow (colour 4) when
// it earns its category's full points (outside Born From a Wish), and the rank as stars, a big one
// per ten and a small one per point.
static void results_draw_top(void)
{
	if (s_clear_saving) {
		clearsave_draw_top();
		return;
	}
	if (!font_ready())
		return;
	ProgResults r;
	prog_results(&r);
	const char* (*m)(int) = ev_result_message;
	bool wish = r.chapter == 1;
	u32 white, label_top, label_bottom, yellow, dim, dummy;
	font_pc_color(0, &white, &dummy);
	font_pc_color(10, &label_top, &label_bottom);
	font_pc_color(4, &yellow, &dummy);
	dim = 0x606060ff;      // colour 0x11 is past the end of the PC's table: shown dim here
	const char* head = m(0);
	if (head && strchr(head, FONT_FULL_WIDTH)) {
		font_text(FONT_BIG, 256, 40, head, FONT_CENTER, white, white);
	} else {
		// packs from before the other languages: GAME RESULT in the English codes
		static const u16 title[] = { 0x182, 0x17c, 0x188, 0x180, 0, 0x18d, 0x180, 0x18e, 0x190, 0x187, 0x18f };
		font_codes(FONT_BIG, 256, 40, title, sizeof title / sizeof *title, FONT_CENTER, white, white);
	}
	float vx = ev_language() < 3 ? 256.0f : 288.0f;      // 0x120 less 0x20 when 0x1dbec06 < 3
	static const u8 labels[15] = { 1, 2, 6, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23 };   // 0x7b566c
	for (int i = 0; i < 15; i++) {
		bool off = wish && (i == 1 || i == 2 || i == 3 || i == 11 || i == 12 || i == 14);
		font_text(FONT_SMALL, vx - 16.0f, 80 + 24 * i + (i == 14 ? 4 : 0), m(labels[i]), FONT_RIGHT,
		          off ? dim : label_top, off ? dim : label_bottom);
	}
#define VALUE(row, full, ...) do { char b_[48]; snprintf(b_, sizeof b_, __VA_ARGS__); \
		u32 c_ = (full) && !wish ? yellow : white; font_text(FONT_SMALL, vx, 80 + 24 * (row), b_, FONT_LEFT, c_, c_); } while (0)
	static const int action_msg[4] = { 25, 3, 4, 5 }, riddle_msg[4] = { 3, 4, 5, 24 };   // 0x7b567c, 0x7b5680
	const char* s = m(action_msg[r.action & 3]);
	VALUE(0, r.pts_action >= 5, "%s", s ? s : "");
	if (!wish) {
		s = m(riddle_msg[r.riddle & 3]);
		VALUE(1, r.pts_riddle >= 5, "%s", s ? s : "");
	}
	int e = r.ending == 1 ? 7 : r.ending == 2 ? 8 : r.ending == 4 ? 9 : r.ending == 8 ? 10 : r.ending == 0x10 ? 11 :
	        r.ending == 0x20 ? 27 : -1;
	s = e >= 0 ? m(e) : NULL;
	VALUE(2, r.ending == 8 || r.ending == 0x10, "%s", s ? s : "");
	if (!wish) {
		int main_ends = 0, extra = 0;
		for (int b = 0; b < 4; b++)
			main_ends += r.endings >> b & 1;
		for (int b = 4; b < 7; b++)
			extra += r.endings >> b & 1;
		if (extra)
			VALUE(3, r.pts_ends >= 20, "%d/4(+%d)", main_ends, extra);
		else
			VALUE(3, r.pts_ends >= 20, "%d/4", main_ends);
	}
	VALUE(4, r.pts_saves >= 5, "%d", r.saves);
	int t = (int)r.time;
	VALUE(5, r.pts_time >= 10, "%dh %02dm %02ds", t / 3600, t / 60 % 60, t % 60);
	VALUE(6, false, "%.2fkm", r.walk_km);
	VALUE(7, false, "%.2fkm", r.run_km);
	if (r.secret) {
		// "%d%s(+%d)": the secret items found, in yellow once all eight are (the \4 escape)
		char n8[12], p8[12];
		snprintf(n8, sizeof n8, "%d", r.items);
		snprintf(p8, sizeof p8, "(+%d)", r.secret);
		u32 c8 = r.pts_items >= 15 && !wish ? yellow : white, c9 = r.secret >= 8 ? yellow : white;
		font_text(FONT_SMALL, vx, 80 + 24 * 8, n8, FONT_LEFT, c8, c8);
		font_text(FONT_SMALL, vx + font_width(FONT_SMALL, n8) + 2, 80 + 24 * 8, p8, FONT_LEFT, c9, c9);
	} else {
		VALUE(8, r.pts_items >= 15, "%d", r.items);
	}
	VALUE(9, r.pts_shot >= 15, "%d", r.shot);
	VALUE(10, r.pts_beaten >= 15, "%d", r.beaten);
	if (!wish) {
		int bt = (int)r.boat_time;
		int hund = (int)((r.boat_time - (float)bt) * 100.0f);
		if (bt < 3600)
			VALUE(11, r.pts_boat >= 5, "%dm %02ds %02d", bt / 60 % 60, bt % 60, hund);
		else
			VALUE(11, r.pts_boat >= 5, "%dh %02dm %02ds %02d", bt / 3600, bt / 60 % 60, bt % 60, hund);
		VALUE(12, false, "%.2fm/s", r.boat_speed);
	}
	VALUE(13, r.pts_damage >= 5, "%d pt%s", (int)r.damage, r.damage < 2.0f ? "" : "s");
#undef VALUE
	if (!wish) {
		u16 stars[20];
		u32 c = r.rank >= 100 ? yellow : white;
		int big = r.rank >= 10 ? r.rank / 10 : 0, small = r.rank >= 10 ? r.rank % 10 : r.rank;
		big = big > 20 ? 20 : big;
		for (int i = 0; i < 20; i++)
			stars[i] = 0x138;
		if (big)
			font_codes(FONT_BIG, vx, 416, stars, big, FONT_LEFT, c, c);
		if (small)
			font_codes(FONT_SMALL, vx, big ? 442 : 416, stars, small > 20 ? 20 : small, FONT_LEFT, c, c);
	}
	// "Press Return to continue." (message 0x1c at 35, 460), with the Vita's button in place of the
	// key's name in each language's text
	static const char* const key[6][2] = { { "Return" }, { "Return" }, { "Retour" }, { "\"Enter\"", "Enter" }, { "Invio" },
	                                      { "Intro", "retroceso" } };     // the Enhanced Edition's, the PC's
	static const char* const cross[6] = { "the Cross button", "the Cross button", "la touche croix", "die Kreuz-Taste",
	                                      "il tasto croce", "el bot\xf3" "n X" };
	int lang = ev_language() <= 5 ? ev_language() : 1;
	char foot[128];
	s = m(28);
	snprintf(foot, sizeof foot, "%s", s ? s : "");
	for (int i = 0; i < 2 && s && key[lang][i]; i++) {
		const char* at = strstr(s, key[lang][i]);
		if (at) {
			snprintf(foot, sizeof foot, "%.*s%s%s", (int)(at - s), s, cross[lang], at + strlen(key[lang][i]));
			break;
		}
	}
	font_text(FONT_SMALL, 35, 460, foot, FONT_LEFT, white, white);
}

// The PC shows the results after the ending's credits, then saves the clear data (here it was
// written when the ending ran) and goes back to the title.
static bool results_update(u32 down)
{
	if (s_clear_saving) {
		if (!clearsave_update(down)) {
			s_clear_saving = false;
			s_results = false;
			enter_title();
		}
		return true;
	}
	if (down & (PAD_CROSS | PAD_START)) {
		sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
		if (prog_chapter() != 1 && !s_results_again) {
			// James' endings offer the clear data save (0x447650 case 3); Born From a Wish does not
			static const ClearSaveHost host = { &s_files, ev_result_message };
			clearsave_begin(&host);
			s_clear_saving = true;
			clearsave_update(0);
		} else {
			s_results = false;
			enter_title();
		}
	}
	return true;
}

// FadeStart (0x4ee620). Types: 1, 2, 6, 7, 11 fade out; 3, 8 black at once; 4, 9, 12 fade in; 5, 10 clear.
// Length 0 is 1.2 s.
static void host_fade(int type, float seconds)
{
	s_fade_rate = 1.0f / (seconds > 0.0f ? seconds : 1.2f);
	switch (type) {
	case 3: case 8: s_fade = 1.0f; // fallthrough
	case 1: case 2: case 6: case 7: case 11: s_fade_target = 1.0f; break;
	case 5: case 10: s_fade = 0.0f; // fallthrough
	default: s_fade_target = 0.0f; break;
	}
}

static bool host_fade_done(void) { return s_fade == s_fade_target; }
static void host_se(int id) { sfx_play(id, 1.0f, 0.0f); }

static void host_player_get(float pos[3], float* yaw)
{
	pos[0] = s_px, pos[1] = s_py, pos[2] = s_pz;
	*yaw = s_yaw;
}

// Room of the current area whose bounds contain (x, z), from the .s3m headers only.
static int room_at(float x, float z)
{
	for (int i = 0; i < s_nrooms; i++) {
		if (!room_is_block(i))
			continue;
		char path[192];
		snprintf(path, sizeof path, PACK_DIR "/bg/%.7s/%.15s.s3m", s_areas[s_area], s_rooms[i]);
		FILE* f = sys_open(path, "rb");
		if (!f)
			continue;
		float bb[6];
		bool ok = fseek(f, 8, SEEK_SET) == 0 && fread(bb, sizeof bb, 1, f) == 1;
		fclose(f);
		if (ok && x >= bb[0] && x <= bb[3] && z >= bb[2] && z <= bb[5])
			return i;
	}
	return -1;
}

static void host_player_set(const float pos[3], float yaw)
{
	// CharaSetPos can move James into another room of the stage (the prologue puts him at the
	// mirror in er01): load that room first when he leaves the current one
	bool inside = s_loaded && pos[0] >= s_cur.bbox_min[0] && pos[0] <= s_cur.bbox_max[0] &&
	              pos[2] >= s_cur.bbox_min[2] && pos[2] <= s_cur.bbox_max[2];
	if (!inside) {
		int r = room_at(pos[0], pos[2]);
		if (r >= 0 && r != s_room) {
			s_room = r;
			s_keep_player = true;
			load_current();
			s_keep_player = false;
		}
	}
	s_px = pos[0], s_py = pos[1], s_pz = pos[2], s_yaw = yaw;
	float ny;
	if (s_have_col && col_floor(&s_col, s_px, s_pz, s_py, 600.0f, &ny))
		s_py = ny;
	s_gamecam_reset = true;
}

// Scripted walk (0x53b010, done by 0x53b320): each frame the program asks, James' own legs take him
// at the point (player_update, move.c autowalk), running past 3500 away, walking past 87.5 and done
// within it. port-only: a walk the port's collision holds up gives in after 20 s instead of keeping
// the program waiting (the PC has no limit).
static bool host_walk_to(float x, float z)
{
	float d = hypotf(x - s_px, z - s_pz);
	if (d <= 87.5f || s_auto.t > 20.0f) {
		s_auto.asked = s_auto.walking = false;
		s_auto.t = 0.0f;
		return true;
	}
	s_auto.asked = true;
	s_auto.x = x, s_auto.z = z;
	return false;
}

// prog_demo_request() lands here, every frame until it returns true. Movies the demo opens with
// ("toilet.sfd + first_toilet") play first (movie.c, blocking); the in-engine part then runs in the
// main loop (demo.c) and the program waits until it is over. A demo the pack has no data for
// counts as watched, so the program goes on with its flags and James' new position.
static int s_demo_req;           // ProgDemo id playing for the program, 0 when none
static bool s_demo_over;         // that scene has ended (or was skipped)
static float s_scene_fade;       // the room going black before a scene starts (demo_preroll)
static u64 s_scene_fade_tick;    // when demo_preroll last asked for it

// Before an in-engine scene the room fades to black over 0.4 s, and the scene then fades in from
// that black (demo.c), instead of the room cutting to black. True once it is black.
#define SCENE_FADE 0.4f
// It goes on from the black there is: after another scene or a door it is all there still, and the PC shows
// nothing of the room then (0x587920 goes black at once with 0x4ee620(3, 0), and 0x48ecb0 runs the new
// stage's first program before its first picture).
static bool demo_preroll(int id)
{
	static int pre_id;
	static u64 pre_tick;
	static float pre_black;
	if (pre_id != id) {
		pre_id = id;
		pre_tick = sys_time();
		pre_black = s_fade;
	}
	float f = pre_black + (float)(sys_time() - pre_tick) / SYS_SECOND / SCENE_FADE;
	s_scene_fade = f > 1.0f ? 1.0f : f;
	s_scene_fade_tick = sys_time();
	if (f < 1.0f)
		return false;
	pre_id = 0;
	return true;
}

// debug.txt "scenelog 1": the game's state at every request, to scenelog.txt, from which
// tools/scene_table.py makes the cutscene test's table (scenetest.c)
static bool s_scenelog;
static void scenelog(int id)
{
	static int last;
	static SaveFile sv;
	if (!s_scenelog || id == last)
		return;
	last = id;
	FILE* f = sys_open(PACK_DIR "/scenelog.txt", "a");
	if (!f)
		return;
	ProgPlace at;
	prog_place_get(&at);
	save_fill(&sv);
	fprintf(f, "%d %d %d %d %d %d %d %d %d %d %d %d %s %.1f %.1f %.1f %.4f ", id, (int)sv.stage, at.no, at.flag, at.step,
	        at.work[0], at.work[1], at.work[2], at.work[3], ev_glb_crd(), s_flash_on, sv.weapon, sv.map, sv.pos[0],
	        sv.pos[1], sv.pos[2], sv.yaw);
	for (size_t i = 0; i < sizeof sv.prog; i++)
		fprintf(f, "%02x", sv.prog[i]);
	fputc(' ', f);
	for (size_t i = 0; i < sizeof sv.events; i++)
		fprintf(f, "%02x", sv.events[i]);
	fputc('\n', f);
	fclose(f);
}

static bool host_demo(int id)
{
	scenelog(id);
	if (s_scene_test >= 0 && s_scene_wait > 0)
		return false;
	if (s_demo_req == id) {
		if (demo_held()) {               // its last picture stays, the program goes on (p_demo_hold)
			s_demo_req = 0;
			return true;
		}
		if (!s_demo_over)
			return false;
		s_demo_req = 0;
		s_demo_over = false;
		return true;
	}
	// demo.c plays the movies of its sequences itself, between the scenes as the PC does
	const char* name = demo_has_sequence(id) ? "" : prog_demo_name(id);
	// a scene opens out of black, a movie out of the room's last picture (movie.c's own fade)
	// (one that follows another's last picture cuts straight to its own, as the PC does)
	bool cut = demo_held();
	// the cutscene test's is black already
	bool black = s_scene_test >= 0 && s_fade >= 1.0f;
	if (black)
		s_fade = 0.0f;
	if (!cut && !black && !strstr(name, ".sfd") && !demo_opens_on_room(id) && !demo_preroll(id))
		return false;
	for (const char* sfd; (sfd = strstr(name, ".sfd")) != NULL; name = sfd + 4) {
		const char* start = sfd;
		while (start > name && start[-1] != ' ')
			start--;
		if (sfd - start < 24) {
			char movie[24];
			snprintf(movie, sizeof movie, "%.*s", (int)(sfd - start), start);
			movie_play(movie);
		}
	}
	u64 t0 = sys_time();
	bool started = demo_start(PACK_DIR, id);
	perf_part("ld_scene", t0);
	if (started && cut)
		demo_no_fade_in();
	s_scene_fade = 0.0f;                 // demo_fade is 1 from here, then fades the scene in
	if (!started)
		return true;
	s_demo_req = id;
	s_demo_over = false;
	return false;
}

// The scene ended: free it, hand the end back to the program and fade the game back in.
static void demo_finish(void)
{
	demo_end();
	s_demo_over = s_demo_req != 0;
	s_gamecam_reset = true;
	s_fade = 1.0f;               // the scene closed on black
	s_fade_hold = SCENE_END_HOLD;
	s_scene_done = true;
}

static void host_save_menu(void)
{
	s_save_prompt = true;
}

static void host_flashlight(bool on) { s_flash_on = on; }

// An ending's last program ran (PC 0x48d7e0 records the clear bit and shows the results); the main
// loop goes back to the title once the program has returned.
static int s_game_end = -1;
static void host_game_end(int ending)
{
	s_game_end = ending;
	if (ending > 0)
		prog_spray_rank();
	clear_save();                    // p_game_end recorded the ending in the clear data
}

// EvProgFireDamage (stage 47): a part of James' maximum health.
static void host_damage(float fraction) { combat_damage_james(0x3e, JAMES_HP_MAX * fraction, s_px, s_pz); }

static void host_figure(int status, float x, float y, float z, float yaw, float delay)
{
	if (status == -2)
		enemy_event_prefetch();
	else if (status < 0)
		enemy_event_remove();
	else
		enemy_event_create(status, x, y, z, yaw, delay);
}

static const ProgHost s_prog_host = {
	host_message, host_message_open, host_panel, host_picture, host_fade, host_fade_done, host_se,
	host_player_get, host_player_set, host_walk_to, host_demo, host_save_menu, host_flashlight,
	host_game_end, host_damage, host_map_mark, host_sheet, host_sprite, host_figure, host_shelf,
};

// New game: the PC version opens in the observation deck restroom (stage 2, er01). James stands
// inside the door the observation deck uses (its destination record), facing into the room.
static void new_game(void)
{
	prog_abort();
	radio_reset(10);                 // 0x49e980
	boat_reset();
	ev_reset();
	enemy_set_difficulty(s_action);        // before combat_reset: James' health goes by it
	combat_reset();
	enemy_killed_reset();
	prog_new_game(s_riddle, s_action);     // FlagInit: difficulty flags, puzzle answers
	ev_give_item(20, 1);                   // 0x49e980: James starts with Mary's photo and her letter
	ev_give_item(21, 1);
	memset(&s_warp, 0, sizeof s_warp);
	s_warp.kind = EV_WARP;
	s_warp.stage = 2;
	strcpy(s_warp.map, "er01");
	s_warp.pos[0] = -19250.0f;
	s_warp.pos[1] = 0.0f;
	s_warp.pos[2] = 21250.0f;
	s_warp.facing = (float)M_PI / 2.0f;
	apply_warp();
	s_cam.mode = CAM_PLAYER;
	s_state = ST_GAME;
	s_fade = 1.0f;               // fade in from black
	s_start_black = true, s_start_black_t = 0.0f, s_start_black_plays = movie_plays();
}

// Born From a Wish (DC, gChapterID 1): Maria wakes up in the back room of Heaven's Night (stage 53,
// th09). Its stages are 53..58; the door records carry the stage number, so it stays in them.
static void new_game_wish(void)
{
	radio_reset(4);                  // 0x5a21f0
	prog_abort();
	ev_reset();
	enemy_set_difficulty(s_action);
	combat_reset();
	enemy_killed_reset();
	prog_new_game_wish(s_riddle, s_action);
	memset(&s_warp, 0, sizeof s_warp);
	s_warp.kind = EV_WARP;
	s_warp.stage = 53;
	strcpy(s_warp.map, "th09");
	s_warp.pos[0] = 59622.3f;
	s_warp.pos[1] = 0.0f;
	s_warp.pos[2] = 20308.75f;
	s_warp.facing = -(float)M_PI / 2.0f;
	apply_warp();
	s_cam.mode = CAM_PLAYER;
	s_state = ST_GAME;
	s_fade = 1.0f;
}

static void enter_title(void)
{
	title_menu();
	s_title_hide = false;
	map_close();
	s_memo_open = false;
	s_state = ST_TITLE;
	s_title_t = 0.0f;
	prog_abort();
	s_fade_target = 0.0f;            // a stage program's fade ends with it
	host_panel(NULL);
	show_message(NULL);
	bgm_stop();
	sfx_stop_all();
}

static void load_title(void) { s_have_title = tex_load_path(&s_title_tex, PACK_DIR "/ui/title.t3x"); }

// The logo strip (512x128) scaled to 400x100 in the middle of the screen, faded by brightness.
static void draw_title(float brightness)
{
	if (!s_have_title)
		return;
	u32 b = (u32)(brightness * 255.0f);
	gfx_2d();
	gfx_material(GFX_RGB_TEX_COLOUR, GFX_A_COLOUR, 0xFF000000 | b << 16 | b << 8 | b);
	gfx_texture(&s_title_tex);
	gfx_blend(GFX_OPAQUE);
	gfx_rect(0.0f, 70.0f, 400.0f, 170.0f, NULL);
}


// Returns false to exit the app.
static bool continue_game(void)
{
	radio_reset(10);
	static SaveFile sv;
	if (!read_save(&sv))
		return false;
	if (sv.clear_save) {
		// a clear data save (0x402d00 case 0x11, 0x401fc0 events 10 and 11): its clear data joins the
		// system's, so FlagInit gives the New Game+ items and endings, and the results of that game come
		// back up (0x447650 with 0x1dbeb87 at 0xff); after them the title, with nothing to save again
		prog_clear_merge(sv.clear);
		prog_state_set(sv.prog);
		if (sv.version >= 7)
			prog_boat_set(sv.boat);
		// the ending seen, kept in the stage (which has no use here); a file from before has 0: known
		// only when a single ending has ever been seen
		int seen = sv.clear[1];
		prog_last_ending_set(sv.stage ? (int)sv.stage : seen && !(seen & (seen - 1)) ? seen : 0);
		prog_spray_rank();
		clear_save();
		s_title_hide = false;
		s_results = s_results_again = true;
		return true;
	}
	prog_abort();
	ev_reset();
	if (sv.version >= 3)
		prog_state_set(sv.prog);
	enemy_set_difficulty(prog_action_level());   // gActionDifficulty (0x1dbebf4): one level for all
	combat_reset();
	ev_state_set(sv.events);
	if (sv.version >= 7)
		prog_boat_set(sv.boat);
	boat_reset();
	if (sv.radio & 0x80) {
		radio_set_volume(sv.radio & 15);
		if (!(sv.radio & 0x10) && radio_on())
			radio_toggle();
	}
	enemy_killed_reset();
	if (sv.version >= 4) {
		enemy_killed_set(sv.killed);       // before the warp: entering the room spawns enemies
		combat_set_hp(sv.hp);
	// the weapon in hand; an older file (0) leaves it to combat.c, which equips the plank if owned
	if (sv.weapon)
		combat_restore_weapon(sv.weapon == 0xff ? 0 : sv.weapon);
	}
	memset(&s_warp, 0, sizeof s_warp);
	s_warp.kind = EV_WARP;
	s_warp.stage = sv.stage;
	memcpy(s_warp.map, sv.map, sizeof s_warp.map);
	s_warp.map[7] = 0;
	memcpy(s_warp.pos, sv.pos, sizeof s_warp.pos);
	s_warp.facing = sv.yaw;
	apply_warp();
	s_cam.mode = CAM_PLAYER;
	s_state = ST_GAME;
	s_fade = 1.0f;
	return true;
}

#define OPTIONS_PATH PACK_DIR "/options.txt"

static void options_load(void)
{
	opt_defaults(&s_opt);
	opt_load(&s_opt, OPTIONS_PATH);
}

// s_opt into the game's settings
static void debug_apply(void);

static void options_apply(void)
{
	debug_apply();
	s_bright = s_opt.bright;
	s_controls = s_opt.control_type;
	s_toggle_run = s_opt.toggle_run;
	s_ps2_flash = s_opt.ps2_flash;
	s_hold_stomp = s_opt.hold_stomp, s_swap_attack = s_opt.swap_attack;
	s_ps2_camera = s_opt.ps2_camera, s_cutscene_fov = s_opt.cutscene_fov;
	s_opt.lang = (u8)ev_set_language(s_opt.lang);   // English when the pack lacks the language
	ev_set_bullet_adjust(s_opt.bullet);
	combat_set_options(s_hold_stomp, s_swap_attack);
	combat_set_infinite_ammo(s_opt.inf_ammo);
	move_set_infinite_stamina(s_opt.inf_stamina);
	sh2cam_set_ps2_speed(s_ps2_camera);
	demo_set_reduce_fov(s_cutscene_fov);
	env_set_ps2_flashlight(s_ps2_flash);
	// BGM and SE Volume 0..15 (the PC sends them as volume << 3, 0x515760)
	audio_set_gains(s_opt.bgm / 15.0f, s_opt.se / 15.0f);
	sfx_set_gain(s_opt.se / 15.0f);
	audio_set_output(s_opt.speaker);
	map_set_open_zoomed(s_opt.map_zoom == 0);
	noise_set(s_opt.noise, s_opt.bright, s_opt.noise_ps2);
	gfx_fog_layer_div(2 + s_opt.fog_size);
	if (s_opt.framerate != 2)
		s_opt.framerate = 1;         // 30 unless 60 was chosen
	gfx_low_res(s_opt.res);
	tex_set_trilinear(s_opt.trilinear != 0);
	water_in_full(s_opt.water != 0);
	gfx_shadow_quality(s_opt.shadow_q);
	blood_set_color(s_opt.blood);
	s_env_dirty = true;
}

// The options screens' host: every change goes into the game at once (the flashlight's look and
// the light scale want the room's lights rebuilt), the file is written when the changes are kept.
// The Debug tab (optmenu.c): debug.txt's switches from the menu; either one turns a switch on
static void debug_apply(void)
{
	s_debug_hud = s_opt.dbg_hud || s_dbg_txt_hud;
	perf_set_log(s_opt.dbg_perflog || s_perflog, s_memlog || s_memtest);
	{   // the Debug tab's Shadow Volumes: Off, Volumes (1), Drop (7), None (6), and one source off at
		// a time: No Map (8), No Props (9), No Chars (10), in shadow.c's modes
		static const u8 mode[7] = { 0, 1, 7, 6, 8, 9, 10 };
		shadow_debug(s_opt.dbg_shadows ? mode[s_opt.dbg_shadows < 7 ? s_opt.dbg_shadows : 0] : s_dbg_txt_shadow);
		shadow_beam(0.80f + 0.05f * (s_opt.dbg_cone < 7 ? s_opt.dbg_cone : 3));
		perf_watchdog_enable(s_opt.dbg_watch != 0);
		snd_guard(s_opt.dbg_guard != 0);
	}
	int map_test = s_opt.dbg_maptest < MAP_TESTS ? s_opt.dbg_maptest : 0;
	if (map_test != s_map_test)
		perf_event("maptest", "mode %d: %s", map_test, MAP_TEST_NAME[map_test]);
	s_map_test = map_test;
	fog_debug_set(s_opt.dbg_fogtest);
	if (s_opt.dbg_burst) {
		gfx_burst();
		s_opt.dbg_burst = 0;
	}
	if (s_opt.dbg_camtrace) {        // the camera's last minute (gamecam.c) to camtrace.txt, once
		gamecam_trace_dump();
		perf_event("camtrace", "written");
		s_opt.dbg_camtrace = 0;
	}
	sys_diag_log = s_opt.dbg_log != 0;
	char on[120];
	snprintf(on, sizeof on, "direct %d shadow %d shader %d cutout %d fogsize %d sprites %d res %d", s_opt.tune_direct, s_opt.tune_shadow,
	         s_opt.tune_shader, s_opt.tune_cutout, s_opt.tune_fogsize, s_opt.tune_sprites, s_opt.tune_res);
	perf_compare(s_opt.tune_compare != 0, on);
}

// The Performance page's switches for the coming frame; Compare takes them away every other five seconds
static void tune_frame(void)
{
	static const GfxTune NONE;
	const GfxTune t = { s_opt.tune_direct, s_opt.tune_shadow, s_opt.tune_shader, s_opt.tune_cutout, s_opt.tune_fogsize,
	                    s_opt.tune_sprites, s_opt.tune_res };
	gfx_tune(perf_compare_side() ? &t : &NONE);
	gfx_world_frame();
}

static void opt_changed(const Options* o)
{
	(void)o;
	options_apply();
	env_room_changed();
}

static void opt_keep(const Options* o)
{
	(void)o;
	opt_save(&s_opt, OPTIONS_PATH);
}

static void options_open(bool scenes)
{
	u8 clear[3];
	prog_clear_get(clear);
	OptHost host = { opt_changed, opt_keep, clear[2] != 0, s_state == ST_TITLE };   // 0x1dbeb85: games cleared
	if (scenes)
		optmenu_open_scenes(&s_opt, &host);
	else
		optmenu_open(&s_opt, &host);
}

// The cutscene test (scenetest.h): the game as a playthrough had it where the scene's program asks for it,
// that program taken up at that step. Its end, or SELECT, goes back to the list.
static void scene_test_play(int i, bool movies)
{
	const SceneTest* t = scenetest_row(i);
	if (!t)
		return;
	perf_event("scene", "test %d: %s, stage %d %s", i, t->name, t->at.stage, t->map);
	prog_abort();
	radio_reset(10);
	boat_reset();
	ev_reset();
	if (t->at.stage >= 53)
		prog_new_game_wish(s_riddle, s_action);
	else
		prog_new_game(s_riddle, s_action);
	enemy_set_difficulty(prog_action_level());
	combat_reset();
	static u8 state[EV_STATE_SIZE];
	scenetest_state(i, state);
	ev_state_set(state);
	enemy_killed_reset();
	combat_restore_weapon(t->weapon == 0xff ? 0 : t->weapon);
	memset(&s_warp, 0, sizeof s_warp);
	s_warp.kind = EV_WARP;
	s_warp.stage = t->at.stage;
	memcpy(s_warp.map, t->map, sizeof s_warp.map);
	memcpy(s_warp.pos, t->pos, sizeof s_warp.pos);
	s_warp.facing = t->yaw;
	apply_warp();
	ev_set_glb_crd(t->glb);
	s_cam.mode = CAM_PLAYER;
	s_state = ST_GAME;
	s_fade = 1.0f, s_fade_target = 0.0f;
	s_flash_on = true;
	s_demo_req = 0, s_demo_over = false;
	s_scene_test = i, s_scene_wait = SCENE_TEST_WAIT, s_scene_done = false;
	movie_skip_all(!movies);
	if (!prog_start_at(&t->at))
		s_scene_done = true;
}

static float s_over_t;               // below: into the game over's fade
static void scene_test_over(void)
{
	perf_event("scene", "test %d over", s_scene_test);
	s_scene_test = -1;
	movie_skip_all(playtest_active());
	demo_end();
	s_demo_req = 0, s_demo_over = false;
	s_scene_fade = s_over_t = 0.0f;
	s_game_end = -1;
	s_warp_pending = s_arrival = s_save_prompt = s_save_after_msg = false;
	enter_title();
	options_open(true);
}

// The title entry being started (0 new game, 1 Born From a Wish, 2 continue) while the title fades
// out, -1 when none.
static int s_title_go = -1;
static float s_title_go_t;
#define TITLE_GO_SECONDS 1.0f

static void title_go(void)
{
	int what = s_title_go;
	s_title_go = -1;
	if (what == 0)
		new_game();
	else if (what == 1)
		new_game_wish();
	else
		continue_game();
	// the frame of the start is still the title's: hidden too, on to the game. Left on the title: shown
	if (s_state == ST_TITLE)
		s_title_hide = false;
}

// Starting a game plays the PC's game start sound (15002: new game 0x498201, continue 0x4978c4)
// while the title fades out, and the game starts once it is black. Enhanced Edition
// "PreserveSoundsOnLoad" (Patches/PlayWavSound.cpp, zlib licence) exists because the PC cuts this
// sound off while it loads; the port never stops effects for a load, so a continue plays it out (a
// new game's opening movie lets it play out on the Vita, see movie_play).
static void title_start(int what)
{
	sfx_play(SFX_GAME_START, 1.0f, 0.0f);
	s_title_go = what;
	s_title_go_t = 0.0f;
	// Continue: the saved room is read ahead during that second, as a door's would be
	static SaveFile sv;
	if (what == 2 && read_save(&sv) && !sv.clear_save) {
		char map[8];
		memcpy(map, sv.map, sizeof map);
		map[7] = 0;
		warp_prefetch(map, sv.stage, sv.pos);
	}
}

// The first run is due: options.txt has no "setup 1", or debug.txt "setup 1" asks for it. Not while
// debug.txt starts a test or skips the logos (DEBUGGING.md), unless "setup 1" is there.
static bool s_setup_due, s_controls_due;   // the first run, or its Controls page alone
static int s_setup_debug = -1;   // debug.txt "setup": 0 never, 1 always
static bool s_logos_off;

// The file CONTINUE loads: the one played longest (the saves carry no date; the load screen
// starts on the same one).
static int newest_slot(void)
{
	int best = 0;
	float t = -1.0f;
	for (int i = 0; i < SAVE_SLOTS; i++) {
		SaveSlotInfo in;
		memset(&in, 0, sizeof in);
		if (files_info(i, &in) && !in.clear && in.time > t)
			t = in.time, best = i;
	}
	return best;
}

static bool title_update(u32 down, float dt)
{
	if (s_title_go >= 0)
		return true;               // fading out to the game: no input
	if (savescreen_active()) {
		if (!savescreen_update(down))
			title_menu();
		return true;
	}
	if (optmenu_active()) {
		optmenu_update(down);
		bool movies;
		int scene = scenetest_take(&movies);
		if (scene >= 0)
			scene_test_play(scene, movies);
		return true;
	}
	// the first run (setup.c): once the start-up screens are over, before the title menu
	if (setup_active()) {
		setup_update(down);
		if (!setup_active())
			s_title_t = 0.0f;            // done: the title fades in as after the logos
		return true;
	}
	if ((s_setup_due || s_controls_due) && !titlemenu_booting()) {
		setup_open(&s_opt, opt_changed, opt_keep, !s_setup_due);
		s_setup_due = s_controls_due = false;
		return true;
	}
	// the PC's title screens (titlemenu.c): the menu, the scenarios, the levels, the movies
	int action = s_action, riddle = s_riddle;
	const char* movie = NULL;
	switch (titlemenu_update(down, dt, &action, &riddle, &movie)) {
	case TM_LOAD:
		sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
		savescreen_open(SS_LOAD, &s_files, 0);     // files_load starts the chosen one
		break;
	case TM_CONTINUE:
		files_load(newest_slot());                 // the game start sound and the fade
		break;
	case TM_NEW_GAME:
		s_action = action, s_riddle = riddle;
		title_start(0);
		break;
	case TM_WISH:
		s_action = action, s_riddle = riddle;
		title_start(1);
		break;
	case TM_OPTIONS:
		sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
		options_open(false);
		break;
	case TM_MOVIE:
		sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
		movie_play(movie);
		break;
	case TM_ATTRACT: {
		u8 clear[3];
		prog_clear_get(clear);
		movie_play(clear[1] ? "open_voc" : "open_bgm");     // 0x43e750
		title_menu();
		break;
	}
	case TM_EXIT:
		return false;
	case TM_VIEWER:
		sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
		s_state = ST_VIEWER;
		s_cam.mode = CAM_ORBIT;
		load_current();
		stage_for_room();
		break;
	}
	return true;
}

// ---------------------------------------------------------------- pause menu (START in game)

static bool s_paused;

// Menus take the left stick as the D-pad, and a direction held on either repeats (port-only). Only
// on frames where James is not steered: in play the stick walks him and the D-pad can hold actions
// (controls.c), and the Buttons page binds whatever goes down. The stick gives its stronger axis
// only, past a dead zone with some slack, so pushing down a list never also turns a setting.
#define REPEAT_FIRST 0.4f
#define REPEAT_EVERY 0.1f

static bool menu_frame(void)
{
	if (controls_capturing())
		return false;
	if (s_state == ST_TITLE || s_results)
		return true;
	return s_state == ST_GAME && (s_paused || s_inv_open || screens_open() || savescreen_active() ||
	                              optmenu_active() || s_save_prompt || s_msg_page || prog_choice_waiting() ||
	                              prog_player_locked());
}

// menu: a menu frame. Directions already held when a menu opens (James was walking) wait for their
// release, so pausing on the move does not also move the menu.
static u32 menu_keys(u32 down, u32 held, float dt, bool menu)
{
	static const u32 DIR[4] = { PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT };
	static u32 s_stick;                  // the direction the stick gives now (one of DIR, or 0)
	static u32 s_wait;                   // held since before the menu: no press until let go
	static float s_next[4];              // until the next repeat of a held direction
	Stick cp;
	cp = pad_left();
	playtest_pad(&cp);
	int ax = cp.dx < 0 ? -cp.dx : cp.dx, ay = cp.dy < 0 ? -cp.dy : cp.dy, m = ax > ay ? ax : ay;
	u32 stick = 0;
	if (m >= (s_stick ? 40 : 70))
		stick = ax > ay ? (cp.dx > 0 ? PAD_RIGHT : PAD_LEFT) : (cp.dy > 0 ? PAD_UP : PAD_DOWN);
	u32 now = (held & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT)) | stick;
	bool pressed = stick && stick != s_stick;
	s_stick = stick;
	// the map takes its keys as they are: the D-pad's presses change maps, the stick moves the view
	if (!menu || map_is_open()) {
		s_wait = now;
		return down;
	}
	s_wait &= now;
	if (pressed && !(s_wait & stick))
		down |= stick;                   // the stick's press
	down &= ~s_wait;
	for (int i = 0; i < 4; i++) {
		if (!(now & DIR[i]) || (s_wait & DIR[i])) {
			s_next[i] = 0.0f;
			continue;
		}
		if (down & DIR[i]) {
			s_next[i] = REPEAT_FIRST;
		} else if ((s_next[i] -= dt) <= 0.0f) {
			down |= DIR[i];
			s_next[i] += REPEAT_EVERY;
		}
	}
	return down;
}

// 0x44c7d0: Save Game works anywhere but in stages 27, 37 and 48..52, and not while a stage
// program holds James (0x79b830); the file's place is the stage's name (0x4551d0: 0x9d + stage,
// m_card_x_msg_e.mes 157..)
static bool pause_can_save(void)
{
	int st = ev_stage();
	if (st == 27 || st == 37 || (st >= 48 && st <= 52))
		return false;
	return !prog_running();
}

static void pause_close(void)
{
	s_paused = false;
	pausemenu_close();
}

// Returns true while the game is paused (the caller skips the game update).
static bool pause_update(u32 down)
{
	if (!s_paused) {
		if ((down & PAD_SELECT) && !s_msg_page && !s_save_prompt && !s_inv_open && !s_warp_pending &&
		    !screens_open()) {
			s_paused = true;
			pausemenu_open(pause_can_save());
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
			return true;
		}
		return false;
	}
	if (optmenu_active()) {
		if (!optmenu_update(down)) {
			pausemenu_open(pause_can_save());
		}
		return true;
	}
	if (savescreen_active()) {
		if (!savescreen_update(down) && s_state == ST_GAME)
			pausemenu_open(pause_can_save());
		return true;
	}
	switch (pausemenu_update(down)) {
	case PM_RESUME:
		pause_close();
		break;
	case PM_SAVE:
		pausemenu_close();
		s_save_place = 157 + ev_stage();
		savescreen_open(SS_SAVE, &s_files, prog_chapter());
		break;
	case PM_LOAD:
		// the PC's load screen (menu event 0x11): cancelling comes back here, a file starts it (files_chosen)
		pausemenu_close();
		savescreen_open(SS_LOAD, &s_files, 0);
		break;
	case PM_OPTIONS:
		pausemenu_close();
		options_open(false);
		break;
	case PM_QUIT:
		pause_close();
		enter_title();
		break;
	}
	return true;
}

// ---------------------------------------------------------------- messages on the screen

// The PC's message window (0x47ff50) in the big font. Without a position the block of lines is centred on
// its widest line and left-aligned from there, the first line at 476 - (lines + 4) * 15 (another half line
// higher for each line past three). The marks of sh2mes.py: 'v' the block centred on the middle of the
// screen (or on 'y', its height), as notes and memos are, 'h' each line centred, 'c' the colour (0x47eca0),
// 'b' the ends of a blotted-out part, a bar in the text's colour (0x47e7b0, 0x481f30). Packs made before the
// marks have none. A one-pixel dark shadow (not on the PC) keeps the text readable over bright rooms.
static void message_line(const char* line, float x, float y, bool shadow, int* colour, bool* blot)
{
	char seg[256];
	int n = 0, h = font_line_height(FONT_BIG);
	for (const char* c = line;; c++) {
		if (*c != FONT_MARK && *c && n < (int)sizeof seg - 1) {
			seg[n++] = *c;
			continue;
		}
		seg[n] = 0;
		if (n) {
			u32 top, bottom;
			font_pc_color(*colour, &top, &bottom);
			float w = font_width(FONT_BIG, seg) + 2.0f;       // font_width leaves the last 2 out
			if (*blot && !shadow) {
				u32 q[4] = { top, top, bottom, bottom };
				font_quad_px(NULL, 200.0f + (x + 1.0f - 256.0f) * 0.625f, 120.0f + (y + 3.0f - 256.0f) * 0.46875f,
				             200.0f + (x + w - 3.0f - 256.0f) * 0.625f, 120.0f + (y + h - 1.0f - 256.0f) * 0.46875f,
				             0, 0, 0, 0, q);
			} else if (!*blot && shadow) {
				font_text(FONT_BIG, x + 1.6f, y + 2.1f, seg, FONT_LEFT, 0x000000c0, 0x000000c0);
			} else if (!*blot) {
				font_text(FONT_BIG, x, y, seg, FONT_LEFT, top, bottom);
			}
			x += w;
			n = 0;
		}
		if (!*c || !c[1])
			return;
		c++;
		if (*c == 'b')
			*blot = !*blot;
		else if (*c == 'c' && c[1])
			c++, *colour = *c <= '9' ? *c - '0' : *c - 'a' + 10;
		else if (*c == 'y')
			for (int k = 0; k < 3 && c[1]; k++)
				c++;
	}
}

// more: the lines an answer takes under it (ff f6 counts as one); returns the height of the line after the last.
static float draw_message_lines(const char* page, int more)
{
	if (!page || !*page || !font_ready())
		return 0.0f;
	char buf[1024];
	int n = 0, lines = 1, at = -1;
	bool middle = false, each = false;
	while (page[0] == FONT_MARK && (page[1] == 'v' || page[1] == 'h' || page[1] == 'y')) {
		middle = middle || page[1] == 'v', each = each || page[1] == 'h';
		int len = 2;
		if (page[1] == 'y') {
			at = 0;
			for (; len < 5 && page[len]; len++)
				at = at << 4 | (page[len] <= '9' ? page[len] - '0' : page[len] - 'a' + 10);
		}
		page += len;
	}
	for (; page[n] && page[n] != '\f' && n < (int)sizeof buf - 1; n++) {
		buf[n] = page[n];
		lines += page[n] == '\n';
	}
	buf[n] = 0;
	int h = font_line_height(FONT_BIG), all = lines + more;
	float y = 476.0f - (float)((all + 4) * h / 2);
	if (all > 3)
		y -= (float)((all - 3) * h / 2);
	if (middle)
		y = (at >= 0 ? (float)at : 256.0f) - (float)(all * h / 2);
	else if (at >= 0)
		y = (float)at;
	float x = 256.0f - (font_width(FONT_BIG, buf) + 2.0f) * 0.5f;
	for (int pass = 0; pass < 2; pass++) {
		int colour = 0;
		bool blot = false;
		float ly = y;
		for (char* line = buf; line;) {
			char* end = strchr(line, '\n');
			if (end)
				*end = 0;
			float lx = each ? 256.0f - font_width(FONT_BIG, line) * 0.5f : x;
			message_line(line, lx, ly, pass == 0, &colour, &blot);
			if (end)
				*end = '\n';
			line = end ? end + 1 : NULL;
			ly += (float)h;
		}
	}
	return y + (float)(lines * h);
}

static void draw_message_top(const char* page) { draw_message_lines(page, 0); }

// A question's answers: Yes and No centred at 200 and 312 (0x47fed0), or a list, a line each (ff f9), centred
// on the widest. All are the text's white; what is chosen has a bar behind it, 0x1020c0 at 16 to 80 of 255, up
// and down once a second (0x4813b0, 0x481420).
static void choice_bar(float x0, float y, float x1)
{
	float t = (float)((sys_time() / 1000 % 1000) / 1000.0);
	u32 c = 0x1020c000u | (u32)(16.0f + 128.0f * (t > 0.5f ? 1.0f - t : t));
	const u32 k[4] = { c, c, c, c };
	float h = (float)font_line_height(FONT_BIG);
	font_quad_px(NULL, 200.0f + (x0 - 256.0f) * 0.625f, 120.0f + (y + 1.0f - 256.0f) * 0.46875f,
	             200.0f + (x1 - 256.0f) * 0.625f, 120.0f + (y + h + 1.0f - 256.0f) * 0.46875f, 0, 0, 0, 0, k);
}

static void draw_choice(const char* question, const char* const* labels, int n, int chosen)
{
	int h = font_line_height(FONT_BIG);
	float w = 0.0f, y = 318.0f;              // message 0x5b of stage 55: 288, and a line
	for (int i = 0; i < n; i++)
		w = fmaxf(w, font_width(FONT_BIG, labels[i]));
	bool row = n == 2 && w <= 104.0f;
	if (question)
		y = draw_message_lines(question, row ? 1 : n);
	u32 white, dummy;
	font_pc_color(0, &white, &dummy);
	for (int i = 0; i < n; i++) {
		float x = row ? (i ? 312.0f : 200.0f) : 256.0f - (w + 2.0f) * 0.5f, ly = row ? y : y + (float)(i * h);
		int al = row ? FONT_CENTER : FONT_LEFT;
		if (chosen == i)                     // 0x4817a0, 0x481720
			choice_bar(row ? x - w * 0.5f - 4.0f : x, ly, row ? x + w * 0.5f + 4.0f : x + w + 2.0f);
		font_text(FONT_BIG, x + 1.6f, ly + 2.1f, labels[i], al, 0x000000c0, 0x000000c0);
		font_text(FONT_BIG, x, ly, labels[i], al, white, white);
	}
}

// ---------------------------------------------------------------- movies: music under them, subtitles over them
// Taken from sh23ds upstream (8b0de2f). The PC's movie loop (0x43ded0) runs SeBgmManager (0x516080) every
// frame except for gero.sfd, so inside the game the stage's music goes on under the picture; and it shows
// the subtitles of the stage's message file between the frames of a table (movsubs.h) when the Subtitles
// option is on (0x43de10). The title's Movie Menu has neither: 0x43e900 clears the table before its movie.
static const MovieSubs* s_mv_subs;
static int s_mv_sub;                 // the table entry shown now, -1 none
static char s_mv_text[256];

static bool movie_hook_begin(const char* name)
{
	bool game = s_state == ST_GAME;
	s_mv_subs = game ? movsubs_find(name) : NULL;
	s_mv_sub = -1;
	s_mv_text[0] = 0;
	return game && strcmp(name, "gero") != 0;
}

static void movie_hook_tick(float dt)
{
	audio_update();
	if (bgm_ready()) {
		float feet[3] = { s_px, s_py, s_pz };
		bgm_update(ev_stage(), ev_glb_crd(), feet, dt);
	}
}

static void movie_hook_overlay(const char* name, u32 frame)
{
	(void)name;
	if (!s_mv_subs || !s_opt.subtitles || !font_ready())
		return;
	int i = movsubs_at(s_mv_subs, frame);
	if (i != s_mv_sub) {
		s_mv_sub = i;
		s_mv_text[0] = 0;
		if (i >= 0) {
			const char* m = ev_stage_message(s_mv_subs->base + i);     // the loaded stage's file, as the PC
			size_t k = 0;
			for (; m && m[k] && m[k] != '\f' && k < sizeof s_mv_text - 1; k++)
				s_mv_text[k] = m[k];
			s_mv_text[k] = 0;
		}
	}
	if (s_mv_text[0]) {
		draw_message_top(s_mv_text);
		font_flush();
	}
}

static void movie_hook_end(const char* name)
{
	(void)name;
	s_mv_subs = NULL;
}

static float s_test_shown;      // seconds left of the console test's name (SELECT + R)

static void draw_test_name(float dt)
{
	if (s_map_test && font_ready()) {       // stays up, so a screenshot says which mode it shows
		char t[64];
		snprintf(t, sizeof t, "Map test %d: %s", s_map_test, MAP_TEST_NAME[s_map_test]);
		font_text(FONT_SMALL, 41, 21, t, FONT_LEFT, 0x000000ff, 0x000000ff);
		font_text(FONT_SMALL, 40, 20, t, FONT_LEFT, 0xffff60ff, 0xffff60ff);
	}
	if (s_test_shown <= 0.0f || !font_ready())
		return;
	s_test_shown -= dt;
	char t[64];
	snprintf(t, sizeof t, "Fog test %d: %s", fog_debug_mode(), fog_debug_name());
	font_text(FONT_SMALL, 41, 41, t, FONT_LEFT, 0x000000ff, 0x000000ff);
	font_text(FONT_SMALL, 40, 40, t, FONT_LEFT, 0xffff60ff, 0xffff60ff);
}

// A stage program's question shows where messages do, with its answers; a list of them needs no question.
static bool choice_on_top(void)
{
	return font_ready() && prog_choice_waiting();
}

static void draw_top_text(void)
{
	if (!font_ready() || s_paused)
		return;
	if ((demo_active() && !demo_held()) || (s_free_voice && !s_msg_page && !s_save_prompt)) {
		int serial;
		const char* sub = demo_subtitle(&serial);
		draw_message_top(s_opt.subtitles ? sub : NULL);
	} else if (s_msg_page && !s_inv_open && !s_save_prompt) {
		draw_message_top(s_msg_page);
	} else if (choice_on_top() && !s_inv_open && !s_save_prompt) {
		const char* const* labels;
		int* answer;
		const char* title;
		int n = prog_choice(&labels, &answer, &title);
		const char* q = prog_choice_question();
		draw_choice(q ? ev_msg_expand(q) : NULL, labels, n, answer ? *answer : 0);
	} else if (s_panel[0] && !s_inv_open && !s_save_prompt && !map_is_open()) {
		draw_message_top(s_panel);       // a program's timed subtitles (prog_town.c)
	}
}

// ---------------------------------------------------------------- frame dump (debug.txt "dumpframe N")
//
// The frame as the game drew it, read back from the GPU into frame_<N>.bmp in the data folder, with a line
// of state in frame_<N>.txt.
static bool s_debug_newgame;
static u32 s_debug_die;              // debug.txt "die N" / "hurt N P": a blow at frame N (tests)
static u32 s_stalltest;              // debug.txt "stalltest N": the main loop held 5 s at frame N (perf_watchdog_start)
static int s_debug_die_pct = 300;    // of his health
static int s_debug_scene = -1;       // debug.txt "scenetest N"
static int s_debug_weapon;           // debug.txt "weapon <item>": equipped on the first free frame
static u32 s_dump_frames[8];
static int s_ndump;

static void dump_info(u32 n);

// Before the frame's end, which writes the picture as it is shown.
static void dump_frame(u32 n)
{
	char path[96];
	snprintf(path, sizeof path, PACK_DIR "/frame_%lu.bmp", (unsigned long)n);
	gfx_screenshot(path);
	dump_info(n);
}

static void dump_info(u32 n)
{
	char path[96];
	snprintf(path, sizeof path, PACK_DIR "/frame_%lu.txt", (unsigned long)n);
	FILE* f = sys_open(path, "w");
	if (f) {
		fprintf(f, "state %d room %s loaded %d nb %d stage %d pos %.0f %.0f %.0f fade %.2f demo %d prog %d\n",
		        s_state, s_status, s_loaded, s_nnb, ev_stage(), s_px, s_py, s_pz, s_fade, demo_active(),
		        prog_running());
		fprintf(f, "env dark %d clear %.0f %.0f %.0f fog %.0f..%.0f clip %.0f..%.0f bright %d flash %d\n",
		        s_env.dark, s_env.clear_rgb[0], s_env.clear_rgb[1], s_env.clear_rgb[2], s_env.fog_start,
		        s_env.fog_end, s_env.clip_near, s_env.clip_far, s_bright, s_flash_on);
		fprintf(f, "memory free %lu KB, verts %lu\n", (unsigned long)(sys_mem_free() / 1024),
		        (unsigned long)s_cur.n_vertices);
		fprintf(f, "fog test %d (%s), %s, demo %s\n", fog_debug_mode(), fog_debug_name(), chrlight_status(), demo_status());
		fprintf(f, "%s, room spot %d, james flash %d\n", shadow_status(), s_chrflash.room, s_flash_james);
		fprintf(f, "%s\n", lensflare_status());
		fprintf(f, "camera %s%s, %s\n", s_tp_live ? "behind" : "pc", gamecam_scripted() ? " (a scripted shot)" : "",
		        tpcam_status());
		fclose(f);
	}
}


// ---------------------------------------------------------------- autotest (debug.txt)

// "autotest warps [first] [count]": every door destination of every stage, in stage order. Each line
// of autotest.txt is written in two halves, the destination before the load and the result after
// eight frames, so a crash leaves the destination it died on as the last, unfinished line.
static int s_at_first, s_at_count = 100000, s_at_i, s_at_n, s_at_frame = -1;
static bool s_at_perf;               // "autotest warps first count perf": 1.5 s of frame times per room
static bool s_at_stuck;              // "... stuck": the stuck scan per room (stuck_scan)
static char s_at_seen[512][8];       // rooms measured already (perf mode)
static int s_at_nseen;
static u16 s_at_list[1024];          // stage << 10 | door index in the stage
static FILE* s_at_log;
static float s_at_ms;

// Places James cannot walk out of, and how he gets there: from up to 160 floor points of the room
// (spread over its triangles) he runs 12 frames in each of 8 directions at the run's top speed on the
// slowest frame (160 units a frame), once moving in one step a frame and once in walk_move's steps;
// an end with no open way (open_ways) is a trap. Traps closer than 300 units count once.
static void stuck_scan(const char* room)
{
	if (!s_have_col || !s_col.n_floors)
		return;
	enum { MAXT = 64 };
	float traps[2][MAXT][3];
	int nt[2] = { 0, 0 }, starts = 0;
	u32 every = s_col.n_floors / 160 + 1;
	for (u32 t = 0; t < s_col.n_floors; t += every) {
		const float* v = s_col.floors[t].v;
		float sx = (v[0] + v[3] + v[6]) / 3.0f, sz = (v[2] + v[5] + v[8]) / 3.0f, sy;
		if (!col_floor_climb(&s_col, sx, sz, (v[1] + v[4] + v[7]) / 3.0f, 10.0f, 10.0f, &sy) || open_ways(sx, sy, sz) < 3)
			continue;
		starts++;
		for (int k = 0; k < 8; k++) {
			float a = (float)k * (float)M_PI / 4.0f + 0.2f, dx = sinf(a) * 160.0f, dz = cosf(a) * 160.0f;
			for (int split = 0; split < 2; split++) {
				float x = sx, y = sy, z = sz;
				for (int f = 0; f < 12; f++)
					walk_move(&x, &y, &z, dx, dz, split);
				if (open_ways(x, y, z))
					continue;
				bool dup = false;
				for (int i = 0; i < nt[split] && !dup; i++)
					dup = hypotf(traps[split][i][0] - x, traps[split][i][2] - z) < 300.0f;
				if (!dup && nt[split] < MAXT)
					traps[split][nt[split]][0] = x, traps[split][nt[split]][1] = y, traps[split][nt[split]][2] = z, nt[split]++;
			}
		}
	}
	fprintf(s_at_log, "  stuck %s starts %d one-step %d split %d", room, starts, nt[0], nt[1]);
	for (int i = 0; i < nt[1] && i < 8; i++)
		fprintf(s_at_log, " (%.0f %.0f %.0f)", traps[1][i][0], traps[1][i][1], traps[1][i][2]);
	fprintf(s_at_log, "\n");
	for (int i = 0; i < nt[1] && i < 8; i++) {      // why each way out fails
		const float* t = traps[1][i];
		fprintf(s_at_log, "    at %.0f %.0f %.0f:", t[0], t[1], t[2]);
		for (int k = 0; k < 8; k++) {
			float a = (float)k * (float)M_PI / 4.0f, nx = t[0] + sinf(a) * 60.0f, nz = t[2] + cosf(a) * 60.0f, ny;
			col_push(&s_col, &nx, &nz, t[1], 900.0f, 130.0f);
			bool cross = col_crosses(&s_col, t[0], t[2], nx, nz, t[1], 900.0f);
			bool fl = col_floor_climb(&s_col, nx, nz, t[1], 160.0f, 160.0f, &ny);
			float any = 0.0f;
			bool near = col_floor(&s_col, nx, nz, t[1], 3000.0f, &any);
			fprintf(s_at_log, " [%d to %.0f %.0f%s %s%s]", k, nx - t[0], nz - t[2], cross ? " cross" : "",
			        fl ? "floor" : "nofloor", !fl && near ? "" : "");
			if (!fl && near)
				fprintf(s_at_log, "(%.0f)", any - t[1]);
		}
		fprintf(s_at_log, "\n");
	}
}

static void autotest_begin(void)
{
	s_at_n = 0;
	for (int st = 1; st < 64 && s_at_n < 1024; st++) {
		if (!ev_load_stage(st))
			continue;
		int n = ev_warp_count();
		for (int k = 0; k < n && k < 1024 && s_at_n < 1024; k++)
			s_at_list[s_at_n++] = (u16)(st << 10 | k);
	}
	s_at_log = sys_open(PACK_DIR "/autotest.txt", s_at_first ? "a" : "w");
	if (s_at_log) {
		fprintf(s_at_log, "# autotest warps: %d destinations, this run %d..%d\n", s_at_n, s_at_first,
		        s_at_first + s_at_count - 1);
		fflush(s_at_log);
	}
	s_at_i = s_at_first;
	s_at_frame = -1;
	if (s_at_perf) {
		FILE* f = sys_open(PACK_DIR "/autoperf_seen.txt", "r");
		char line[32];
		while (f && fgets(line, sizeof line, f) && s_at_nseen < 512)
			if (sscanf(line, "%7s", s_at_seen[s_at_nseen]) == 1)
				s_at_nseen++;
		if (f)
			fclose(f);
	}
	new_game();
}

static void autotest_frame(u32* down, u32* held)
{
	*down = *held = 0;
	if (!s_at_log) {
		s_autotest = 0;
		return;
	}
	combat_set_hp(JAMES_HP_MAX);     // enemies in the rooms must not end the run
	if (s_at_frame < 0) {
		if (s_at_i >= s_at_n || s_at_i >= s_at_first + s_at_count) {
			fprintf(s_at_log, "# done, next %d\n", s_at_i);
			fclose(s_at_log);
			s_at_log = NULL;
			s_autotest = 0;
			return;
		}
		int st = s_at_list[s_at_i] >> 10, k = s_at_list[s_at_i] & 1023;
		if (st != ev_stage())
			ev_load_stage(st);
		EvAction a;
		if (!ev_warp_get(k, &a)) {
			fprintf(s_at_log, "%d stage %d door %d: no record\n", s_at_i, st, k);
			fflush(s_at_log);
			s_at_i++;
			return;
		}
		if (s_at_perf || s_at_stuck) {
			// perf mode measures each room once: the doors into a room it has seen are skipped,
			// across runs too (autoperf_seen.txt on the SD)
			bool dup = false;
			for (int i = 0; i < s_at_nseen && !dup; i++)
				dup = !strcmp(s_at_seen[i], a.map);
			if (dup) {
				s_at_i++;
				return;
			}
			if (s_at_nseen < 512)
				snprintf(s_at_seen[s_at_nseen++], sizeof s_at_seen[0], "%s", a.map);
		}
		fprintf(s_at_log, "%d st%d ev%d -> st%d %s (%.0f %.0f %.0f)", s_at_i, st, a.event, a.stage, a.map,
		        a.pos[0], a.pos[1], a.pos[2]);
		fflush(s_at_log);
		u64 t0 = sys_time();
		s_warp = a;
		s_warp_pending = false;
		apply_warp();
		s_gamecam_reset = true;
		s_at_ms = (float)(sys_time() - t0) * 1000.0f / (float)SYS_SECOND;
		s_at_frame = 0;
		return;
	}
	++s_at_frame;
	if (s_at_perf && s_at_frame == 10)
		perf_window_reset();             // the load and its first frames are not counted
	if (s_at_frame < (s_at_perf ? 100 : 8))
		return;
	float ny;
	bool floor = s_have_col && col_floor(&s_col, s_px, s_pz, s_py, 600.0f, &ny);
	const char* room = s_nrooms && s_loaded ? s_rooms[s_room] : "-";
	struct mallinfo mi = mallinfo();
	fprintf(s_at_log, " | room %s%s loaded %d col %d floor %d moved %.0f roads %d type %d miss %lu memory %luK"
	        " heap %luK load %.0fms\n", room, s_warp.map[0] && strcmp(room, s_warp.map) ? " WRONG" : "", s_loaded, s_have_col, floor,
	        hypotf(s_px - s_warp.pos[0], s_pz - s_warp.pos[2]), gamecam_road_count(), gamecam_mv_type(),
	        (unsigned long)s_cur.missing_textures, (unsigned long)(sys_mem_free() / 1024),
	        (unsigned long)(mi.uordblks / 1024), s_at_ms);
	if (s_at_stuck)
		stuck_scan(room);
	if (s_at_perf) {
		PerfWindow w;
		perf_window_get(&w);
		fprintf(s_at_log, "  perf %s frames %d max %.1f over17 %d over33 %d upd %.2f cpu %.2f work %.1f\n", room,
		        w.frames, w.max_ms, w.over17, w.over33, w.upd_avg, w.cpu_avg, w.max_work);
		FILE* f = sys_open(PACK_DIR "/autoperf_seen.txt", "a");   // measured: later runs skip it
		if (f) {
			fprintf(f, "%s\n", s_warp.map);
			fclose(f);
		}
	}
	fflush(s_at_log);
	s_at_i++;
	s_at_frame = -1;
}

// ---------------------------------------------------------------- playtest driver (debug.txt "pt" lines)

static bool pt_floor(float x, float z, float y_ref, float max_step, float* y)
{
	return s_have_col && col_floor(&s_col, x, z, y_ref, max_step, y);
}

static void pt_warp(int stage, const char* map, const float pos[3], float yaw)
{
	memset(&s_warp, 0, sizeof s_warp);
	s_warp.kind = EV_WARP;
	s_warp.stage = stage;
	snprintf(s_warp.map, sizeof s_warp.map, "%s", map);
	memcpy(s_warp.pos, pos, sizeof s_warp.pos);
	s_warp.facing = yaw;
	s_warp_pending = true;
	warp_prefetch(s_warp.map, s_warp.stage, s_warp.pos);
}

static void pt_use_item(int item) { s_use_item = item; }
static void pt_new_game(int wish) { if (wish) new_game_wish(); else new_game(); }
static void pt_shot(void) { s_pt_shot = true; }
static void pt_quit(void) { s_pt_quit = true; }
static const Collision* pt_collision(void) { return s_have_col ? &s_col : NULL; }
// What the item screen's Combine does with up to three items (im_use); false if one is not his
static bool pt_combine(const int it[3], int n)
{
	for (int i = 0; i < n; i++)
		if (ev_item_count(it[i]) <= 0 && !combat_owns_item(it[i]))
			return false;
	inventory_use(it[n - 1], n > 1 ? it[0] : 0, n > 2 ? it[1] : 0);
	return true;
}

static const PtHost s_pt_host = {
	host_player_set, pt_floor, pt_warp, pt_use_item, save_game, continue_game, pt_new_game, pt_shot, pt_quit,
	pt_combine, pt_collision, james_can_see,
};

// James is dead (0x1fbad17 2, when his damage motion is over): EventMain (0x48ecb0) goes to the game over with
// 0x4ee620(1, 2.0), which keeps the last frame (0x478860, 0x4774d0) and takes it to black over two seconds,
// with the sound stopped; 0x498780 goes on from there. Here the world stands still and is drawn under the fade.
#define OVER_FADE 2.0f
static float s_over_t;               // into the fade, 0 in play

// How black the picture is: the game's fade, the scene's own and the one before a scene
static float screen_black(void)
{
	float black = s_fade > demo_fade() ? s_fade : demo_fade();
	if (sys_time() - s_scene_fade_tick > SYS_SECOND / 4)
		s_scene_fade = 0.0f;         // nothing waits on a scene any more: no black left behind
	return black > s_scene_fade ? black : s_scene_fade;
}

static void pt_frame(u32* down, u32* held, float dt)
{
	PtState st = {
		.state = s_results ? PT_RESULTS : s_state == ST_TITLE ? PT_TITLE : s_state == ST_GAME ? PT_GAME : PT_OTHER,
		.stage = ev_stage(), .map = s_nrooms ? s_rooms[s_room] : "", .pos = { s_px, s_py, s_pz }, .yaw = s_yaw,
		.loading = s_warp_pending || s_arrival || s_fade > 0.02f, .message = s_msg_page != NULL,
		.save_prompt = s_save_prompt, .panel = s_panel[0] != 0 || prog_puzzle_open() || s_shelf_put, .picture = s_pic_shown, .inv = s_inv_open,
		.paused = s_paused, .screens = screens_open(), .prog = prog_running(), .prog_locked = prog_player_locked(),
		.black = screen_black(), .scene = demo_scene_shown(), .demo = demo_active() && !demo_held(), .hp = combat_hp(), .dead = combat_dead(),
	};
	playtest_frame(&st, down, held, dt);
}

// A blow that takes James' health: red, gone in a third of a second (port-only; not for the one that kills).
static void draw_hit(float t)
{
	float k = 1.0f - t / 0.35f;
	u32 c = 0x6e0a0800u | (u32)(110.0f * k * k);
	const u32 all[4] = { c, c, c, c };
	font_quad_px(NULL, 0.0f, 0.0f, 400.0f, 240.0f, 0, 0, 0, 0, all);
}

// The scenes' 2D filters, what the PC's stage code and programs ask 0x479840 for. 0xa36004 (motion blur)
// and 0xa36008 (the soft ones) are both the one Filters option here.
static void filters_frame(void)
{
	if (!s_opt.filters || s_state != ST_GAME || s_paused || s_inv_open) {
		gfx_motion_blur_reset();
		return;
	}
	int stage = ev_stage(), dn = demo_number(), motion = 0;
	float t = demo_timer(), soft = 0.0f, blur_a = -1.0f, blur_b = 0.0f;
	if (stage == 2 && dn == 1) {
		// 0x5a2100, the mirror scene in the first toilet: mode 8 with two strengths that trade places,
		// x = 1 + (timer - 1) * 0.15472 up to 96 and (97 - x) / 2, in bytes that 0x479840 takes / 24
		float x = 1.0f + (t - 1.0f) * 0.15472312f;
		x = x > 96.0f ? 96.0f : x < 0.0f ? 0.0f : x;
		blur_a = (float)(int)x / 24.0f, blur_b = (float)(int)((97.0f - x) * 0.5f) / 24.0f;
	} else if (stage == 5 && (dn == 6 || dn == 7)) {
		// 0x59f390: mode 6 while the view is at z below 50000 and y above -2000. Stand-in: its strength
		// (0x945248 = 3, 0x19, 0xd8, 0xfc) isn't worked out, and the test uses the camera's eye.
		const float* e = view_eye();
		if (e[2] < 50000.0f && e[1] > -2000.0f)
			soft = 0.4f;
	} else if (s_env.map_id == 0xc005b) {
		soft = 0.4f;                         // 0x579150, room 312: mode 6 with the same strength (a stand-in as there)
	} else if (stage == 7 && dn == 10 && t > 1.0f && t < 164.0f) {
		motion = (int)(90.0f + (t - 1.0f) * (60.0f - 90.0f) / (164.0f - 1.0f));   // 0x59c130, 0x8e5f50..5c
	}
	switch (prog_filter()) {
	case PROG_FILTER_HOSPITAL_1:         // 0x58b910: rises 2 a second, from its scene's start
		motion = (int)(t / 30.0f * 2.0f);
		break;
	case PROG_FILTER_HOSPITAL_2:         // 0x58ba80
		motion = 0x40;
		break;
	case PROG_FILTER_MARY:               // 0x574860 from frame 1797, as the three others of that scene
		if (demo_mary_from() >= 0.0f && t >= demo_mary_from())
			motion = 0x40;
		break;
	}
	// the stages' own (0xa36004 on): 0x5817d0 (stage 35), 0x583650 (34), 0x580840 (36), and 0x43f950,
	// 0x4407a0, 0x441790 and 0x575120 (the endings' fall)
	if (stage == 35 && dn == 0x43)
		motion = 80;
	else if (stage == 35 && dn == 0x44)
		motion = t < 191.0f ? (int)(120.0f + (t - 1.0f) * -60.0f / 190.0f)
		       : t > 522.0f && t < 610.0f ? (int)(90.0f + (t - 522.0f) * -10.0f / 88.0f)
		       : t > 705.0f && t < 931.0f ? (int)(80.0f + (t - 705.0f) * -30.0f / 226.0f) : 0;
	else if (stage == 34 && dn == 0x3f)
		motion = t < 211.0f ? 100 : t < 271.0f ? (int)(100.0f + (t - 211.0f) * -70.0f / 60.0f) : 0;
	else if ((stage == 34 || stage == 36) && dn == 0x47 && t >= 831.0f && t < 1481.0f)
		motion = (int)((stage == 34 ? 80.0f : 96.0f) - (t - 831.0f) / 650.0f);
	else if (stage == 21 && dn == 0x23)          // 0x58d3f0
		motion = t >= 81.0f && t < 244.0f ? (int)(90.0f + 30.0f * (t - 81.0f) / 163.0f) : 0;
	else if (stage == 29 && dn == 0x35)          // 0x587b50
		motion = t > 374.0f ? 100 : t > 359.0f ? (int)(100.0f * (t - 359.0f) / 15.0f) : 0;
	else if (stage == 30 && dn == 0x37)          // 0x5873c0
		motion = t > 210.0f ? 100 : t > 195.0f ? (int)(100.0f * (t - 195.0f) / 15.0f) : 0;
	else if (stage == 33 && dn == 0x3d)          // 0x584440
		motion = t > 207.0f ? 100 : t > 192.0f ? (int)(100.0f * (t - 192.0f) / 15.0f) : 0;
	else if (stage == 47 && dn == 0x53)          // 0x575790: mode 3 with 64 and 64 (stand-in: mode 2's blur)
		motion = 64;
	else if (stage >= 48 && stage <= 51 && dn == 0x57)
		motion = t < 340.0f ? 90 : (int)(90.0f - 90.0f * (t - 340.0f) / 59.0f);
	if (blur_a >= 0.0f)
		gfx_blur2(blur_a, blur_b);
	if (soft > 0.0f)
		gfx_soften(soft);
	if (motion > 0)
		gfx_motion_blur(motion);
	else
		gfx_motion_blur_reset();
}

// ---------------------------------------------------------------- the debug HUD
// The Debug tab's Debug HUD (and the room viewer): lines of state over the picture, made anew twice a second.
static char s_hud[28][80];
static int s_hud_n;

static void hud_line(const char* fmt, ...)
{
	if (s_hud_n >= 28)
		return;
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(s_hud[s_hud_n++], sizeof s_hud[0], fmt, ap);
	va_end(ap);
}

static void hud_lines(u32 calls)
{
	s_hud_n = 0;
	hud_line("sh2-vita %s", s_state == ST_VIEWER ? "room viewer" : "debug");
	hud_line("room   %-20s +%d tiles", s_status, s_nnb);
	hud_line("area   %d/%d  room %d/%d", s_area + 1, s_nareas, s_room + 1, s_nrooms);
	hud_line("verts  %-6lu tris %-6lu", (unsigned long)s_cur.n_vertices, (unsigned long)(s_cur.n_indices / 3));
	hud_line("draws  %-4lu textures %-4lu miss %lu draft %d", (unsigned long)calls,
	       (unsigned long)texcache_count(), (unsigned long)s_cur.missing_textures, room_tex_drafts());
	// walls: the room's, then the stage code's this frame ("?": the pack has no stagewalls.bin)
	char swn[12] = "?";
	if (!stagewalls_missing())
		snprintf(swn, sizeof swn, "%lu", (unsigned long)(col_wall_count(&s_col) - s_col.n_walls));
	hud_line("col    %s floors %lu walls %lu+%s", s_have_col ? "yes" : "no ",
	       (unsigned long)s_col.n_floors, (unsigned long)s_col.n_walls, swn);
	hud_line("%s", mem_log(NULL));
	if (s_have_james)
		hud_line("%-26.26s%5.2f %5.2f", boat_active() ? boat_status() : move_status(), s_yaw,
		       s_look_yaw);   // facing, head
	else
		hud_line("james  not loaded");
	hud_line("audio  %-24s gaps %lu", audio_status(), (unsigned long)audio_underruns());
	hud_line("%-16.16s%s", combat_status(), enemy_status());
	hud_line("%s", bgm_status());
	hud_line("stage  %2d %-16.16s ev%3d #%-3d", ev_stage(), ev_stage_name(), ev_count(), s_last_event);
	hud_line("pos    %7.0f %6.0f %7.0f", s_px, s_py, s_pz);
	hud_line("prog   %s", prog_debug_status());
	hud_line("%s", demo_status());
	hud_line("cam %2d t%-2d %6.0f %6.0f %6.0f f%2.0f", gamecam_road_count(), gamecam_mv_type(),
	       gamecam_eye()[0], gamecam_eye()[1], gamecam_eye()[2], gamecam_fov() * 57.3f);
	hud_line("%s", fog_status());
	hud_line("%s", perf_status());
	hud_line("%s", shadow_status());
	{
		char line[64];
		snprintf(line, sizeof line, "%s mist %d", blood_status(), mist_count());
		hud_line("%s", line);
	}
	hud_line("%s", sfx_status());
	hud_line("%s", roomfx_status());
	hud_line("%s", water_status());
}

static void hud_draw(u32 calls, float dt)
{
	static float next;
	if (!font_ready())
		return;
	if (perf_compare_status()) {
		font_text(FONT_SMALL, 257, 21, perf_compare_status(), FONT_CENTER, 0x000000ff, 0x000000ff);
		font_text(FONT_SMALL, 256, 20, perf_compare_status(), FONT_CENTER, 0xe0e0a0ff, 0xe0e0a0ff);
		static const GfxTune NONE;
		const bool now = perf_compare_now(), any = now && memcmp(&gfx_tuned, &NONE, sizeof NONE);
		const char* tag = !now ? "NON-OPTIMIZED" : any ? "OPTIMIZED" : "NO SWITCHES ON";
		const u32 c = !now ? 0xf0a060ff : any ? 0x80e080ff : 0xb0b0b0ff;
		font_text(FONT_BIG, 258, 42, tag, FONT_CENTER, 0x000000ff, 0x000000ff);
		font_text(FONT_BIG, 256, 40, tag, FONT_CENTER, c, c);
	}
	if (s_state != ST_VIEWER && !s_debug_hud)
		return;
	if ((next -= dt) <= 0.0f)
		next = 0.5f, hud_lines(calls);
	for (int i = 0; i < s_hud_n; i++) {
		font_text(FONT_SMALL, -61, 21 + 17 * i, s_hud[i], FONT_LEFT, 0x000000ff, 0x000000ff);
		font_text(FONT_SMALL, -62, 20 + 17 * i, s_hud[i], FONT_LEFT, 0xe0e0a0ff, 0xe0e0a0ff);
	}
}

// A frame of play, with the camera's projection. Returns the room's draws.
static u32 draw_top(const Mat4* proj, const Mat4* mv, u32 clear, float dt)
{
	u32 calls = 0;
	gfx_clear(clear);
	if (!s_inv_open)
		gfx_still_reset();
	if (playtest_fast() && !s_pt_shot) {
		calls = 0;               // playtest "fast 1": nothing drawn
		if (ui_fading_out())     // (the fades run as they are drawn: this one is over at once)
			s_uif.a = 1.0f, s_uif.speed = 0.0f, s_uif.then ? s_uif.then() : (void)0;
	} else {
		u64 tr;
		if (s_inv_open && gfx_still_ready())
			goto after_world;        // the item screen shows its still (0x46f180): the world waits
		gfx_program(GFX_WORLD);
		gfx_projection(proj);
		gfx_modelview(mv);
		lighting_frame(mv, s_cam.mode == CAM_PLAYER);
		s_room_mv = *mv;
		mat4_mul(&s_clip_mtx, proj, mv);
		frustum_set(&s_clip_mtx, s_clip_far);
		shadow_frame(s_paused);
		tr = sys_time();
		calls = draw_room();
		perf_gpu_mark("map");
		perf_part("r_map", tr);
		tr = sys_time();
		if (demo_active())
			draw_demo(proj, mv);
		else
			draw_james(proj, mv);
		perf_part("r_chr", tr);
		perf_gpu_mark("chr");
		tr = sys_time();
		u32 dc = draw_room_decals(proj, mv);
		calls += dc;
		perf_part("r_map", tr);
		tr = sys_time();
		gfx_lights(NULL);
		if (s_cam.mode == CAM_PLAYER)
			draw_shells(proj, mv);
		perf_gpu_mark("decals");
		shadow_draw(proj, mv);
		perf_gpu_mark("shadow");
		if (s_cam.mode == CAM_PLAYER && s_state == ST_GAME)
			water_frame(proj, mv, s_paused ? 0.0f : dt);   // the lake surfaces (water.c)
		{
			GfxFog bf = gfx_fog_linear(s_env.fog_start, s_env.fog_end, 0);   // to black
			blood_draw(proj, mv, s_cam.mode == CAM_PLAYER ? &bf : NULL);   // pools, stains, spray (blood.c)
		}
		if (s_cam.mode == CAM_PLAYER)
			gfx_fog(scene_fog()), enemy_moths_draw(proj, mv);
		mist_draw(proj, mv);       // the hyper spray's puffs (mist.c)
		if (s_state == ST_GAME) {  // falling water (drip.c)
			float at[3] = { s_px, s_py, s_pz };
			drip_draw(proj, mv, view_eye(), at, flash_lit() ? s_chrflash.dir : NULL, s_have_col ? &s_col : NULL, s_paused ? 0.0f : dt);
		}
		{                          // a shot's fire and smoke (gunsmoke.c)
			float at[3] = { s_px, s_py, s_pz };
			Mat4 reflect;
			bool mirror = s_cam.mode == CAM_PLAYER && demo_mirror(at, &reflect);
			tvglass_draw(proj, mv, s_cam.mode == CAM_PLAYER ? scene_fog() : NULL);
			gunsmoke_draw(proj, mv, mirror ? &reflect : NULL, s_cam.mode == CAM_PLAYER ? scene_fog() : NULL);
		}
		if (s_cam.mode == CAM_PLAYER)
			roomfx_draw(proj, mv, scene_fog());     // the burning stairs' flames and smoke (roomfx.c)
		perf_part("r_shadow", tr);
		perf_gpu_mark("effects");
		tr = sys_time();
		if (s_cam.mode == CAM_PLAYER && s_state == ST_GAME && s_opt.fog)
			fog_frame(proj, mv, s_paused ? 0.0f : dt);
		if (s_cam.mode == CAM_PLAYER)
			roomfx_draw_flare(proj, mv);   // the lake's light, in front of the fog (roomfx.c)
		perf_part("r_fog", tr);
		perf_gpu_mark("fog");
		tr = sys_time();
		if (s_cam.mode == CAM_PLAYER)    // a lamp facing the camera
			lensflare_draw(proj, mv, s_fogf.scr_z, s_paused ? 0.0f : dt);
		perf_part("r_flare", tr);
		filters_frame();
		perf_gpu_mark("filters");
after_world:
		tr = sys_time();
		float black = screen_black();
		// Enhanced Edition "DisableRedCrossInCutScenes" (Patches/DisableRedCrossDuringCutscenes.cpp,
		// zlib licence): no cross in scenes, still pictures, the item screen or while a stage
		// program holds James for a scripted shot; the pause menu hides it too
		float cross = combat_low_health_alpha(s_paused ? 0.0f : dt);
		if (cross > 0.0f && s_state == ST_GAME && s_cam.mode == CAM_PLAYER && !demo_active() && !s_pic_shown &&
		    !s_inv_open && !s_paused && !(prog_running() && prog_player_locked()) && !combat_dying())
			draw_low_health(cross * (1.0f - black));
		if (combat_hit_time() < 0.35f && !combat_dying() && s_state == ST_GAME && s_cam.mode == CAM_PLAYER && !demo_active())
			draw_hit(combat_hit_time());
		float dim = (s_paused && !optmenu_brightness()) || s_inv_open ? (s_inv_open ? 0.6f : 0.5f) : 0.0f;
		if (s_inv_open) {            // the frame as the menu opened: its still for the status panel
			gfx_still_take();
			dim = 0.0f;
		}
		dim = dim > black ? dim : black;
		dim = dim > s_over_t / OVER_FADE ? dim : fminf(s_over_t / OVER_FADE, 1.0f);
		if (dim > 0.0f)
			draw_fade(dim);
		if (noise_on() && !s_pic_shown)
			noise_draw();
		if (s_pic_shown)
			draw_picture();
		draw_sprites();
		draw_puzzle_cursor();
		map_draw();
		inventory_draw_top();
		memos_draw_top();
		optmenu_draw_top(ui_draw);
		if (s_paused && !optmenu_active() && !savescreen_active())
			pausemenu_draw_top();
		draw_top_text();
		draw_test_name(dt);
		hud_draw(calls, dt > 0.0f ? dt : 1.0f / 30.0f);
		savescreen_draw_top();       // a save point's files over the room
		font_flush();
		ui_fade_frame();
		perf_part("r_ui", tr);
		perf_gpu_mark("ui");
	}
	return calls;
}

int main(void)
{
	gfx_init();
	if (!nodata_check(PACK_DIR))         // no game data: what is wrong and how to make it (nodata.c)
		return 0;
	audio_init();
	sfx_init();
	bgm_init();
	setup_pipeline();
	movie_init();

	map_init(ui_draw);
	font_init(PACK_DIR, ui_draw_font);
	noise_init();
	blood_init(PACK_DIR, blood_floor);
	gunsmoke_init(PACK_DIR);
	tvglass_init(PACK_DIR);
	mist_init(PACK_DIR);
	roomfx_init(PACK_DIR);
	lensflare_init(PACK_DIR, flare_clear);
	water_init();
	water_in_init(PACK_DIR);
	gameover_init(PACK_DIR);
	titlemenu_init(PACK_DIR);
	clear_load();
	title_menu();
	titlemenu_boot();

	options_load();     // debug.txt below may override
	controls_init(PACK_DIR);            // the player's button bindings (controls.txt)
	options_apply();
	FILE* dbg = sys_open(PACK_DIR "/debug.txt", "r");
	if (dbg) {
		char line[128], key[32];
		int val;
		while (fgets(line, sizeof line, dbg)) {
			if (sscanf(line, "%31s", key) != 1 || playtest_line(line))
				continue;
			if (!strcmp(key, "spawn")) {
				// spawn <map> <x> <y> <z> <yaw degrees> <camera mode>: start in player mode at a pose
				float x, y, z, deg;
				int mode;
				if (sscanf(line, "%*s %7s %f %f %f %f %d", s_spawn_map, &x, &y, &z, &deg, &mode) == 6) {
					s_spawn[0] = x, s_spawn[1] = y, s_spawn[2] = z, s_spawn[3] = deg * (float)M_PI / 180.0f;
					s_spawn_mode = mode;
				}
				continue;
			}
			if (!strcmp(key, "demo")) {
				sscanf(line, "%*s %31s %f", s_debug_demo, &s_debug_demo_at);
				demo_debug_hold(strstr(line, " hold") != NULL);
				continue;
			}
			if (!strcmp(key, "autotest")) {
				char what[16] = "";
				char mode[16] = "";
				sscanf(line, "%*s %15s %d %d %15s", what, &s_at_first, &s_at_count, mode);
				s_autotest = !strcmp(what, "warps");
				s_at_perf = !strcmp(mode, "perf");
				s_at_stuck = !strcmp(mode, "stuck");
				continue;
			}
			if (!strcmp(key, "movie")) {
				sscanf(line, "%*s %23s", s_debug_movie);
				continue;
			}
			if (sscanf(line, "%31s %d", key, &val) != 2)
				continue;
			if (!strcmp(key, "rendermode")) s_render_mode = val;
			if (!strcmp(key, "perflog")) s_perflog = val != 0;
			if (!strcmp(key, "mapcull")) s_map_cull = val != 0;
			if (!strcmp(key, "mapmips")) room_set_map_mipmaps(val != 0);   // the map's mipmaps (room.c)     // the map culled per eye (box_test)
			if (!strcmp(key, "memlog")) s_memlog = val != 0;
			if (!strcmp(key, "memtest")) s_memtest = val;
			if (!strcmp(key, "streamsync")) s_stream_sync = val != 0;
			if (!strcmp(key, "shadowdebug")) s_dbg_txt_shadow = val, shadow_debug(val);
			if (!strcmp(key, "fogdebug")) fog_debug(val);
			if (!strcmp(key, "sfxsync")) sfx_sync_loads(val != 0);
			if (!strcmp(key, "die")) s_debug_die = (u32)val;      // a killing blow at that frame (tests)
			if (!strcmp(key, "stalltest")) s_stalltest = (u32)val;
			if (!strcmp(key, "tpcam")) tpcam_debug(val);   // tpcam.h: frames with the eye behind the room
			if (!strcmp(key, "hurt") && sscanf(line, "%*s %u %d", &s_debug_die, &s_debug_die_pct) != 2)
				s_debug_die = 0;
			if (!strcmp(key, "batch")) s_only_batch = val;
			if (!strcmp(key, "freeze") && val) s_orbit_speed = 0.0f;
			if (!strcmp(key, "debughud")) s_dbg_txt_hud = s_debug_hud = val != 0;
			if (!strcmp(key, "perfcompare")) s_opt.tune_compare = val != 0, debug_apply();
			if (!strcmp(key, "god")) combat_set_god(val != 0);   // enemy blows do not reach James
			if (!strcmp(key, "logos") && !val) titlemenu_no_boot(), s_logos_off = true;   // no start-up screens
			if (!strcmp(key, "setup")) s_setup_debug = val != 0;      // the first run: 0 never, 1 always
			if (!strcmp(key, "viewer")) titlemenu_viewer(val != 0);   // the title's room viewer row
			if (!strcmp(key, "bloodtest")) s_blood_test = val != 0;
			if (!strcmp(key, "results")) s_debug_results = val;
			if (!strcmp(key, "itemget") && s_debug_nitemget < 8) s_debug_itemget[s_debug_nitemget++] = val;
			if (!strcmp(key, "ambient")) s_ambient = val / 100.0f;     // percent
			if (!strcmp(key, "brightness")) s_bright = val < 1 ? 1 : val > 7 ? 7 : val;
			if (!strcmp(key, "dumpframe") && s_ndump < 8) s_dump_frames[s_ndump++] = (u32)val;
			if (!strcmp(key, "newgame")) s_debug_newgame = val != 0;
			if (!strcmp(key, "controls")) s_controls = val == 1;
			if (!strcmp(key, "riddle")) s_riddle = val;
			if (!strcmp(key, "action")) s_action = val;
			if (!strcmp(key, "stage")) s_spawn_stage = val;
			if (!strcmp(key, "scenetest")) s_debug_scene = val;    // that row of the cutscene test at once
			if (!strcmp(key, "scenelog")) s_scenelog = val != 0;
			if (!strcmp(key, "movielog")) movie_debug(val != 0);   // log times
		}
		fclose(dbg);
	}
	bool test = s_logos_off || playtest_active() || s_autotest || s_spawn_map[0] || s_debug_demo[0] ||
	            s_debug_movie[0] || s_debug_newgame || s_debug_scene >= 0;
	if (s_opt.vita_cam != 2) {           // once: a build moved everyone to Behind
		s_opt.vita_cam = 2;
		s_opt.camera = 0;
	}
	s_setup_due = s_setup_debug == 1 || (s_setup_debug < 0 && !s_opt.setup && !test);
	s_controls_due = !s_setup_due && s_setup_debug < 0 && !s_opt.ctl_seen && !test;
	{
		char err[128];
		s_have_james = chr_load(&s_james, PACK_DIR "/chr/jms", "hll_jms", err, sizeof err);
		// CharaDataLoadExec (0x493260) pairs hll_jms.mdl with the shadow file record 0x7d8688,
		// hhh_jms.kg1: 16 rigid parts on bones 0..40, which hll_jms shares with hhh_jms
		if (s_have_james)
			chr_load_kg1(&s_james, PACK_DIR "/chr/jms/hhh_jms.kg1");
		if (s_have_james) {
			anim_load(&s_james_anim, PACK_DIR "/chr/jms/jms_basic1.s3a");   // clips: move.c's PC table
			move_reset();
			combat_init(PACK_DIR, &s_james);
		}
		enemy_init(PACK_DIR);
		enemy_set_difficulty(s_action);
	}
	prog_init(&s_prog_host);
	playtest_init(&s_pt_host);
	movie_skip_all(playtest_active());
	{
		static const MovieHooks hooks = { movie_hook_begin, movie_hook_tick, movie_hook_overlay, movie_hook_end };
		movie_set_hooks(&hooks);
	}
	list_areas();
	for (int i = 0; i < s_nareas; i++)
		if (!strcmp(s_areas[i], "ap"))
			s_area = i;
	list_rooms();
	if (s_spawn_map[0]) {
		s_warp.kind = EV_WARP;
		snprintf(s_warp.map, sizeof s_warp.map, "%s", s_spawn_map);
		memcpy(s_warp.pos, s_spawn, sizeof s_warp.pos);
		s_warp.facing = s_spawn[3];
		s_warp.stage = s_spawn_stage ? s_spawn_stage : ev_stage_for_map(s_spawn_map);
		prog_new_game(s_riddle, s_action);
		dbg = sys_open(PACK_DIR "/debug.txt", "r");
		if (dbg) {
			// debug.txt "flag <n> <0|1>" and "item <id> <count>": test setups for the stage programs
			char line[128];
			int a, b;
			while (fgets(line, sizeof line, dbg)) {
				if (sscanf(line, "flag %d %d", &a, &b) == 2) ev_flag_set(a, b != 0);
				if (sscanf(line, "item %d %d", &a, &b) == 2) ev_give_item(a, b);
				if (sscanf(line, "weapon %d", &a) == 1) s_debug_weapon = a;   // equip this item once in play
				if (sscanf(line, "hp %d", &a) == 1) combat_set_hp((float)a);   // e.g. the low health cross
				prog_debug_line(line);
			}
			fclose(dbg);
		}
		apply_warp();
		s_cam.mode = s_spawn_mode;
		if (s_debug_demo[0] && s_spawn_mode == CAM_PLAYER && demo_start_key(PACK_DIR, s_debug_demo))
			demo_seek(s_debug_demo_at);
		s_state = s_spawn_mode == CAM_PLAYER ? ST_GAME : ST_VIEWER;
	} else {
		enter_title();
	}
	perf_set_log(s_perflog || s_opt.dbg_perflog, s_memlog || s_memtest);
	perf_watchdog_start();
	mem_log("boot");
	perf_event("boot", "%s", mem_log(NULL));
	load_title();
	if (s_autotest)
		autotest_begin();
	if (s_debug_results) {
		if (s_debug_results == 2)
			prog_new_game_wish(s_riddle, s_action);
		for (int i = 0; i < s_debug_nitemget; i++)
			prog_debug_item_get(s_debug_itemget[i]);
		s_results = true;
	}
	if (s_debug_movie[0])
		movie_play(s_debug_movie);
	if (s_debug_scene >= 0)
		scene_test_play(s_debug_scene, false);
	if (s_debug_newgame && !s_spawn_map[0])
		new_game();          // debug.txt "newgame 1": the full New Game path (movie, scene, prologue) without input

	u32 frame = 0;
	u64 last_tick = sys_time();
	for (;;) {
		// Real frame time, so a slow frame on hardware does not slow the game down. Clamped so a
		// long room load does not teleport James; 1/60 when the frame made vsync.
		u64 now_tick = sys_time();
		float dt = (float)(now_tick - last_tick) / (float)SYS_SECOND;
		last_tick = now_tick;
		dt = dt < 1.0f / 60.0f ? 1.0f / 60.0f : dt > 1.0f / 15.0f ? 1.0f / 15.0f : dt;
		// Frames are shown on the screen's refresh (59.94 Hz), so a frame lasts a whole number of
		// refreshes; snapping dt to that removes the tick jitter that made motion uneven when the
		// frame rate sits between 60 and 30 or below (movement, the camera and the clips all use dt)
		{
			const float refresh = 1.001f / 60.0f;
			float n = roundf(dt / refresh);
			dt = (n < 1.0f ? 1.0f : n) * refresh;
		}
		// the music runs on real time, behind every menu: the PC's frame loop (0x402d00) runs
		// SeBgmManager (0x516080) every frame whatever screen is up (sh23ds upstream 8b0de2f)
		const float real_dt = dt;
		perf_frame_begin();
		perf_crumb("loop top");
		if (s_stalltest && frame == s_stalltest) {
			perf_crumb("stalltest: held 5 s");
			sys_sleep(5000000);
		}
		pad_read();
		memtest_step(frame);
		u64 t_part = sys_time();
		audio_update();
		perf_part("audio", t_part);
		t_part = sys_time();
		sfx_update();
		perf_part("sfx", t_part);
		u32 down = pad_down(), held = pad_held();
		if (s_autotest)
			autotest_frame(&down, &held);
		pt_frame(&down, &held, dt);
		if (s_pt_quit)
			break;
		down = menu_keys(down, held, dt, menu_frame());
		if (s_debug_die && frame == s_debug_die && s_state == ST_GAME)
			combat_damage_james(0x3e, JAMES_HP_MAX * (float)s_debug_die_pct / 100.0f, s_px, s_pz);
		// the fog and map tests and the camera trace are Options rows now (Debug tab, debug_apply), not
		// SELECT combinations
		u32 gdown, gheld;                    // the game keys (controls.c): actions, not buttons
		if (playtest_active())
			gdown = down, gheld = held;      // the scripts press game keys (R aims), whatever is bound
		else
			controls_game(down, held, &gdown, &gheld);
		s_gdown = gdown;
		s_anim_dt = dt;
		{
			// 0x401fc0 runs 0x48cbc0 every frame: the radio's level by what gEventIndex shows
			static int last_stage = -1;
			RadioScene rs = RADIO_SILENT;
			if (s_state == ST_GAME && s_loaded && s_over_t <= 0.0f) {
				if (ev_stage() != last_stage)
					radio_stage_loaded(last_stage = ev_stage());
				// 5 the map (0x49de50), 6 the items and memos (0x475b80), 7 options (0x469ad0), 9 save (0x453fc0)
				rs = movie_active() || savescreen_active() || optmenu_active() ? RADIO_SILENT
				   : s_paused ? RADIO_PAUSE
				   : map_is_open() || s_inv_open || s_memo_open ? RADIO_ITEMS : RADIO_PLAY;
			} else
				last_stage = -1;
			bgm_set_menu(s_state == ST_GAME && !movie_active() && (savescreen_active() || optmenu_active() || s_paused ||
			             map_is_open() || s_inv_open || s_memo_open));
			radio_update(rs, dt);
		}
		if (s_results && results_update(down)) {
			perf_crumb("menu frame begin");
			gfx_begin();
			gfx_clear(0xff000000);
			results_draw_top();
			font_flush();
			ui_fade_frame();
			gfx_end();
			continue;
		}
		if (s_state == ST_TITLE) {
			s_title_t += dt;
			if (!title_update(down, dt))
				break;
			float bright = s_title_t < 1.5f ? s_title_t / 1.5f : 1.0f;
			if (s_title_go >= 0) {
				s_title_go_t += dt;
				if (s_title_go_t >= TITLE_GO_SECONDS) {
					u64 t0 = sys_time();
					title_go();                // the title frames are not timed, so log this one
					perf_event("title", "game start frame %.1f ms", perf_ms(sys_time() - t0));
				}
				else if (bright > 1.0f - s_title_go_t / TITLE_GO_SECONDS)
					bright = 1.0f - s_title_go_t / TITLE_GO_SECONDS;
			}
			if (s_title_t > 1.5f)
				gfx_warm();          // the game's shader programs, one a frame once the title has faded in
			perf_crumb("menu frame begin");
			gfx_begin();
			gfx_clear(0xff000000);
			if (s_state == ST_TITLE && !s_title_hide && !optmenu_active() && !savescreen_active() && !setup_active() &&
			    !titlemenu_draw_top(ui_draw, bright))      // start00 and the PC's menus
				draw_title(bright);
			savescreen_draw_top();       // Continue's file list over the title
			if (optmenu_noise_focus() && noise_on())
				noise_draw();            // Noise Effect chosen: its grain under the explainer
			optmenu_draw_top(ui_draw);   // the options from the title, on black
			setup_draw_top(ui_draw);            // the first run, on black
			if (!s_title_hide)
			font_flush();
			ui_fade_frame();
			gfx_end();
			continue;            // the button that left the title is not seen by the game
		}
		if (gameover_active()) {
			if (!gameover_update(dt)) {
				enter_title();
				continue;
			}
			perf_crumb("menu frame begin");
			gfx_begin();
			gfx_clear(0xff000000);
			noise_draw_always();
			gameover_draw_top(ui_draw);
			gfx_end();
			continue;
		}
		// the cutscene test: over with its scene (or with a program that never came to one), or on SELECT
		if (s_scene_test >= 0 && s_state == ST_GAME &&
		    (s_scene_done || (down & PAD_SELECT) || s_over_t > 0.0f || (!prog_running() && !demo_active()))) {
			scene_test_over();
			continue;
		}
		bool viewer = s_state == ST_VIEWER;
		if (viewer && (down & PAD_START)) {
			enter_title();
			continue;
		}
		if (!viewer && !demo_active() && s_over_t <= 0.0f && pause_update(down)) {
			if (s_state == ST_TITLE)
				continue;
			down = held = gdown = gheld = s_gdown = 0;   // the menu took the buttons; the game is frozen below
			dt = s_anim_dt = 0.0f;
		}
		if (s_over_t > 0.0f) {
			s_over_t += dt;
			if (s_over_t >= OVER_FADE) {
				s_over_t = 0.0f;
				gameover_start();
				continue;
			}
			down = held = gdown = gheld = s_gdown = 0;
			dt = s_anim_dt = 0.0f;
		}
		if (gdown & PAD_CIRCLE)
			s_run_pressed = true;
		if (viewer && (down & (PAD_RIGHT | PAD_LEFT)) && s_nrooms) {
			s_room = (s_room + (down & PAD_RIGHT ? 1 : s_nrooms - 1)) % s_nrooms;
			load_current();
			stage_for_room();
		}
		if (viewer && (down & (PAD_UP | PAD_DOWN)) && s_nareas) {
			s_area = (s_area + (down & PAD_UP ? 1 : s_nareas - 1)) % s_nareas;
			s_room = 0;
			list_rooms();
			load_current();
			stage_for_room();
		}
		if (viewer && (down & PAD_SELECT)) {
			s_cam.mode = (s_cam.mode + 1) % CAM_MODES;
			s_gamecam_reset = true;
		}
		if (s_cam.mode == CAM_ORBIT && (down & PAD_TRIANGLE))
			s_opaque_only = !s_opaque_only;
		// Enhanced Edition Room312FlashlightFix (Patches/Room312FlashlightFix.cpp, zlib licence): the
		// flashlight switch (0x48f078) does nothing in hotel room 312 while James has the videotape
		// the switch does nothing until James has the flashlight (the PC's 0x48f078 tests item 18)
		// and only while James is free to act: not under a message, a question or a stage program holding him
		if (s_cam.mode == CAM_PLAYER && (gdown & PAD_TRIANGLE)) {
			// a press the switch leaves alone says why in the log (console reports: Circle did nothing)
			const char* why = !ev_have_item(18) ? "James has no flashlight (item 18)"
			                : screens_open() ? "a screen is open"
			                : s_inv_open ? "the item screen is open"
			                : s_msg_page ? "a message is up"
			                : s_save_prompt ? "the save prompt is up"
			                : prog_choice_waiting() ? "a question waits"
			                : prog_player_locked() ? "a stage program holds James"
			                : demo_active() ? (demo_scene_shown() ? "a scene plays" : "a scene's voice track runs")
			                : s_warp_pending ? "a door is pending"
			                : savescreen_active() ? "the save screen is up"
			                : (bgm_room_id(ev_glb_crd(), s_px, s_pz) == 0xa2 && ev_have_item(0x17)) ? "room 312 with the videotape"
			                : NULL;
			if (why) {
				perf_event("flashlight", "press ignored: %s", why);
			} else {
				s_flash_on = !s_flash_on;
				sfx_play(s_flash_on ? SFX_LIGHT_ON : SFX_LIGHT_OFF, 0.8f, 0.0f);
				if (s_flash_on && flash_dead())      // EventMain 0x48ecb0, its state 0xb
					show_message(ev_system_message(15));  // "I pressed the switch, but nothing happens."
			}
		} else if (s_cam.mode == CAM_PLAYER && (down & PAD_CIRCLE) && !(controls_keys(ACT_FLASHLIGHT) & PAD_CIRCLE)) {
			// the Vita's default is Circle (PAD_CIRCLE with Cross confirming); a saved binding can take it
			perf_event("flashlight", "the Back button is not bound to the flashlight (its keys %#lx)",
			           (unsigned long)controls_keys(ACT_FLASHLIGHT));
		}
		if (viewer && (down & PAD_L))
			s_render_mode = (s_render_mode + 1) % 3;

		Stick cp = pad_left(), cs = pad_right();
		playtest_pad(&cp);
		s_orbit[0] = s_orbit[1] = 0.0f;
		if (s_autotest)
			cp.dx = cp.dy = cs.dx = cs.dy = 0;
		fade_update(dt);
		t_part = sys_time();
		if (s_paused || s_over_t > 0.0f) {
			cp.dx = cp.dy = 0;
		} else if (s_inv_open && s_state == ST_GAME) {
			// 0x475b80: the item screen is an event of its own, and the world waits under it
			cp.dx = cp.dy = 0;
			inventory_update(down);
		} else if (s_cam.mode == CAM_PLAYER && demo_active()) {
			enemy_event_tick(dt);
			combat_event_tick(dt);
			prog_scene_tick(ev_stage(), dt);
			// a scene kept on its last picture: its program and the message over it go on
			if (demo_held() && !message_update(down)) {
				if (prog_running())
					prog_update(down, held, dt);
				if (!prog_running())
					demo_release();
			}
			if (demo_update(down, dt))
				demo_finish();
			float at[3], dir[3];
			if (demo_shot(at, dir))
				gunsmoke_shot(SHELL_HANDGUN, at, dir);
			gunsmoke_update(dt);
			if (demo_glass())
				tvglass_break();
			tvglass_update(dt);
			if (!demo_active())
				tvglass_clear();
		} else if (s_cam.mode == CAM_PLAYER && screens_update(down, held, &cp, dt)) {
			// the map screen or the memo list has the buttons; the game waits
		} else if (s_cam.mode == CAM_PLAYER) {
			{   // the D-Pad's directions that no action has move James too, as the stick pushed all the way
				u32 dp = held & ~controls_bound();
				int x = ((dp & PAD_RIGHT) ? 1 : 0) - ((dp & PAD_LEFT) ? 1 : 0);
				int y = ((dp & PAD_UP) ? 1 : 0) - ((dp & PAD_DOWN) ? 1 : 0);
				if (x || y) {
					int full = x && y ? 110 : 156;
					cp.dx = (s16)(x * full), cp.dy = (s16)(y * full);
				}
			}
			// the behind camera turns with the right stick; Look sets it behind James again
			s_orbit[0] = s_orbit[1] = 0.0f;
			{
				s_orbit[0] = cs.dx / 150.0f, s_orbit[1] = cs.dy / 150.0f;
				s_orbit[0] = s_orbit[0] > 1.0f ? 1.0f : s_orbit[0] < -1.0f ? -1.0f : s_orbit[0];
				s_orbit[1] = s_orbit[1] > 1.0f ? 1.0f : s_orbit[1] < -1.0f ? -1.0f : s_orbit[1];
			}
			if (!save_prompt_update(down) && !message_update(down) && !s_warp_pending) {
				prog_stage_tick(ev_stage(), dt);
				boat_tick(ev_stage(), dt);
				s_free_voice = demo_voice_free_tick(dt);   // a voice the stage code started (the hotel corridor)
				prog_score_frame(dt, combat_hp() / JAMES_HP_MAX, maria_distance());
				{
					// 0x5396e0: walking and running distance (running is the faster stride)
					static float lx, lz;
					float d = hypotf(s_px - lx, s_pz - lz);
					lx = s_px, lz = s_pz;
					if (dt > 0.0f)
						prog_stat_move(d, d / dt > 1260.0f);
				}
				{
					// 0x535f50 each frame: where James is (0x556490) and what he sees (0x533c10), for
					// the lock, the legs and the camera's character slots
					s_place = james_place();
					combat_set_place(s_place);
					combat_set_sight(s_env.dark, flash_lit());
					CombatBody sb = { &s_px, &s_py, &s_pz, &s_yaw };
					combat_scan(&sb);
				}
				if (s_shelf_put && (s_inv_open || s_reading)) {
					inventory_update(down);          // the hotel's shelf: its program waits (host_shelf)
				} else if (prog_running()) {
					// a stage program runs instead of the event check; James stands still while
					// it has him in event mode
					static const Stick still;
					bool locked = prog_player_locked();
					player_update(locked ? &still : &cp, locked ? 0 : move_keys(gheld, gdown, &cp), dt);
					combat_event_tick(dt);
					prog_set_stick(cp.dx / 154.0f, cp.dy / 154.0f);
					prog_update(down, held, dt);
					if (prog_running())
						combat_put_down();       // one that starts and ends in a frame leaves it up
					if (s_game_end >= 0 && !prog_running()) {
						bool results = s_game_end > 0;      // backing out of Born From a Wish has none
						s_game_end = -1;
						enter_title();
						s_results = results;
						continue;
					}
				} else if (!inventory_update(s_inv_open ? down : gdown)) {   // Y opens, its own keys inside
					// Quick heal (port-only, the PC has no such key): the smallest healing item James has,
					// as the item screen's Use would, so the bigger ones keep; at full health or with none
					// the menu's cancel sound says so (heal_item itself does nothing then)
					if ((gdown & GK_HEAL) && !s_msg_page && !s_save_prompt && !combat_held() && !combat_dying()) {
						int item = 1;
						while (item <= 3 && ev_item_count(item) <= 0)
							item++;
						if (item <= 3 && combat_hp() < JAMES_HP_MAX)
							inventory_use(item, 0, 0);
						else
							sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
					}
					CombatBody body = { &s_px, &s_py, &s_pz, &s_yaw };
					u32 free_held = move_keys(gheld, gdown, &cp);
					combat_guard_key((gheld & PAD_CIRCLE) != 0);
					{
						// 0x52e110 on beginner and easy: Action held readies the weapon at an enemy
						// ahead, unless the press meets an event (EventCheckLookLine 0x48e520)
						bool ahead = false;
						if ((gdown & PAD_CROSS) && enemy_difficulty() < 2) {
							EvPlayer ep = { s_px, s_py, s_pz, s_yaw, true, 0, james_can_see(), chrlight_lit };
							ahead = ev_look_line(&ep) >= 0;
						}
						if (combat_auto_ready(&body, free_held, gdown, ahead))
							free_held |= PAD_R;
					}
					if (s_debug_weapon && combat_equip_item(s_debug_weapon))
						s_debug_weapon = 0;
					bool falling = fall_update(dt);
					bool busy = !boat_active() && combat_update(&body, &cp, gdown, free_held, dt,
					                                            s_have_col ? &s_col : NULL, &free_held);
					// the legs go on under the weapon as far as it lets them (combat_legs)
					CombatLegs lg;
					if (falling)
						s_vel[0] = s_vel[1] = 0.0f;
					else if (!busy || combat_legs(&lg))
						player_update(&cp, free_held, dt);
					// EventMain (0x48ecb0) looks at the events in every frame he is alive (0x1fbad17), with the
					// weapon up and in a swing too; only what Action starts wants his hands free (0x53ac40)
					if (!falling && !combat_dying())
						events_update(busy ? 0 : gdown, !busy);
				}
				if (!prog_running() || !prog_player_locked()) {
					CombatBody body = { &s_px, &s_py, &s_pz, &s_yaw };
					EnPlayer ep = combat_enplayer(&body, flash_lit());
					enemy_set_dark(s_env.dark);
					enemy_update(&ep, dt);
					// 0x50b1e0: then the characters' columns push each other apart (0x525ed0); the
					// boat's own column is not ported
					float jr, ja, jdx, jdz;
					combat_column(dt, &jr, &ja);
					enemy_push_apart(s_px, s_pz, s_py, s_yaw, boat_active() ? 0.0f : jr, ja, &jdx, &jdz);
					if (jdx != 0.0f || jdz != 0.0f)
						walk_move(&s_px, &s_py, &s_pz, jdx, jdz, true);
					head_update(&cp, gheld, dt, !prog_running() || !prog_player_locked());
				} else {
					enemy_event_tick(dt);
				}
				blood_frame(dt);
				if (combat_dead()) {     // game over: the fade, then the PC's screen and the title (0x401fc0)
					s_over_t = 0.001f;
					bgm_stop();
					audio_stop_voice();
					sfx_stop_all();
				}
			}
		} else if (s_cam.mode == CAM_FLY) {
			float look_x = cs.dx / 156.0f + ((held & PAD_CROSS) ? 1 : 0) - ((held & PAD_SQUARE) ? 1 : 0);
			float look_y = cs.dy / 156.0f + ((held & PAD_TRIANGLE) ? 1 : 0) - ((held & PAD_CIRCLE) ? 1 : 0);
			s_cam.yaw += look_x * 0.04f;
			s_cam.pitch -= look_y * 0.03f;
			if (s_cam.pitch > 1.4f) s_cam.pitch = 1.4f;
			if (s_cam.pitch < -1.4f) s_cam.pitch = -1.4f;
			float fwd = cp.dy / 156.0f * 40.0f, side = cp.dx / 156.0f * 40.0f;
			s_cam.eye[0] += sinf(s_cam.yaw) * fwd + cosf(s_cam.yaw) * side;
			s_cam.eye[2] += cosf(s_cam.yaw) * fwd - sinf(s_cam.yaw) * side;
			if (held & PAD_L) s_cam.eye[1] += 30.0f;
			if (held & PAD_R) s_cam.eye[1] -= 30.0f;
		} else {
			s_cam.orbit += s_orbit_speed;
		}

		perf_part("game", t_part);
		t_part = sys_time();
		// the room's effects (roomfx.c) run in scenes too: the burning stairs' flames come with fire_agl
		if (s_cam.mode == CAM_PLAYER && s_state == ST_GAME)
			roomfx_update(s_paused || s_inv_open ? 0.0f : dt, bgm_room_id(ev_glb_crd(), s_px, s_pz));
		if (s_arrival && (s_tiles_missing == 0 || s_arrival_t >= ARRIVAL_MAX)) {
			s_arrival = false;
			perf_event("arrival", "%s: %s after %.2f s more of black", s_rooms[s_room],
			           s_tiles_missing ? "tiles still missing" : "tiles in", s_arrival_t);
		}
		// a door's room and the tiles round it read their map textures from the 256 level, so the
		// black screen lasts as long as before; the whole files follow once it shows (room.h)
		bool door = s_warp_pending || s_arrival;
		stream_set_draft(door);
		if (s_state == ST_GAME && !door) {
			room_tex_refine(PACK_DIR);
			chr_refine();
		}
		if (s_state == ST_GAME && !s_paused && ((frame % 8) == 0 || s_arrival)) {
			primary_update();    // walked onto a neighbouring tile
			if (stream_update_ex(s_stream_sync)) {   // load / drop touching tiles around James
				u64 t0 = sys_time();
				enemy_stream_update(ev_stage(), s_have_col ? &s_col : NULL);
				perf_part("enemy", t0);
			}
		}
		perf_part("stream", t_part);

		Mat4 mv, proj;
		float cam_far = 100000.0f, cam_focus;   // cam_focus: demo_camera's distance to what it looks at
		if (s_cam.mode == CAM_PLAYER && demo_scene_shown()) {
			float fovy, eye[3], feet[3] = { s_px, s_py, s_pz };
			demo_camera(&mv, &fovy, eye, &cam_focus);
			s_chr_nofog = ee_final_boss_nofog(eye[1]);
			memcpy(s_fogf.eye, eye, sizeof s_fogf.eye);
			memcpy(s_demo_eye, eye, sizeof s_demo_eye);
			memcpy(s_fogf.watch, feet, sizeof s_fogf.watch);
			s_fogf.scr_z = 224.0f / tanf(fovy * 0.5f);
			sfx_listener(feet, eye);
			u64 tb = sys_time();
			if (s_over_t <= 0.0f)
				bgm_update(ev_stage(), ev_glb_crd(), feet, real_dt);
			perf_part("bgm", tb);
			float near, far;
			// before the clip planes and the clear colour are taken from it: a tile's record just loaded
			// (primary_update) was used as it is for one frame, and flashed
			if (s_state == ST_GAME && !(s_inv_open && gfx_still_ready()))
				stage_env_frame(&mv);
			env_clip(&near, &far);
			mat4_persp(&proj, fovy, GFX_ASPECT, near, far);
			cam_far = far;
		} else if (s_cam.mode == CAM_PLAYER) {
			// the camera's character slots (0x1f991a0): James' candidates, nearest first (combat_scan)
			static SH2CamChara slots[SH2CAM_CHARA_SLOTS];
			memset(slots, 0, sizeof slots);
			{
				Enemy* cand[SH2CAM_CHARA_SLOTS];
				int n = combat_candidates(cand, SH2CAM_CHARA_SLOTS);
				const Enemy* tgt = combat_target();
				for (int i = 0; i < n; i++) {
					float cx, cz, r, top, bottom;
					enemy_hit_cylinder(cand[i], &cx, &cz, &r, &top, &bottom);
					slots[i].kind = 0x200;
					slots[i].pos[0] = cand[i]->x, slots[i].pos[1] = cand[i]->y, slots[i].pos[2] = cand[i]->z;
					slots[i].eye_y = top;
					slots[i].battle_status = 0x400u | (enemy_is_down(cand[i]) ? 4u : 0u);
					slots[i].is_lock_target = cand[i] == tgt && combat_attack_seq();
				}
			}
			GameCamPlayer gp = { { s_px, s_py, s_pz }, s_yaw, { s_vel[0], s_vel[1] }, s_turn_speed,
			                     ev_stage(), ev_glb_crd(), s_controls, move_pc_status(move_last()->state), slots };
			if (s_gamecam_reset) {
				gamecam_reset(&gp);
				s_gamecam_reset = false;
				s_tp_live = false;
			}
			float fovy;
			u64 tb = sys_time();
			bool tp = s_opt.camera && s_state == ST_GAME && !boat_active();
			gp.head_yaw = s_look_yaw, gp.head_pitch = s_look_pitch;
			gamecam_update(&gp, dt, !tp && search_view(gheld, gdown), &mv, &fovy);
			tp = tp && !gamecam_scripted();
			if (tp) {
				// the port's behind camera (tpcam.c, port-only); the PC camera above still runs
				// every frame so its roads are current when a scripted shot takes over
				if (!s_tp_live)
					tpcam_reset(gp.pos, s_yaw);
				TpCamInput ti;
				memset(&ti, 0, sizeof ti);
				memcpy(ti.pos, gp.pos, sizeof ti.pos);
				ti.yaw = s_yaw;
				ti.speed = hypotf(s_vel[0], s_vel[1]);
				ti.orbit_x = s_orbit[0], ti.orbit_y = s_orbit[1];
				ti.recentre = (gdown & GK_LOOK) != 0;
				CombatLegs lg;
				ti.aim = combat_legs(&lg) && lg.aim;
				const Enemy* tgt = combat_target();
				if (ti.aim && tgt) {
					float cx, cz, r, top, bottom;
					enemy_hit_cylinder(tgt, &cx, &cz, &r, &top, &bottom);
					ti.target_on = true;
					ti.target[0] = cx, ti.target[1] = top + 0.3f * (bottom - top), ti.target[2] = cz;
				}
				ti.stick_on = abs(cp.dx) > 31 || abs(cp.dy) > 31;
				ti.stick_dir = atan2f(cp.dx, cp.dy);
				ti.col = s_have_col ? &s_col : NULL;
				{
					const Room* rooms[1 + MAX_NB];
					int n = 0;
					rooms[n++] = &s_cur;
					for (int i = 0; i < s_nnb; i++)
						rooms[n++] = &s_nb[i];
					camray_set(rooms, n);   // the camera's rays meet what is drawn (camray.h)
				}
				tpcam_update(&ti, s_paused ? 0.0f : dt, &mv, &fovy);
			}
			s_tp_live = tp;
			perf_part("cam", tb);
			s_chr_nofog = ee_final_boss_nofog(view_eye()[1]);
			memcpy(s_fogf.eye, view_eye(), sizeof s_fogf.eye);
			memcpy(s_fogf.watch, view_watch(tp), sizeof s_fogf.watch);
			s_fogf.scr_z = tp ? 224.0f / tanf(fovy * 0.5f) : gamecam_scr_z();
			sfx_listener(gp.pos, view_eye());
			tb = sys_time();
			if (s_over_t <= 0.0f)
				bgm_update(gp.stage, gp.glb_crd, gp.pos, real_dt);
			perf_part("bgm", tb);
			float near, far;
			// before the clip planes and the clear colour are taken from it: a tile's record just loaded
			// (primary_update) was used as it is for one frame, and flashed
			if (s_state == ST_GAME && !(s_inv_open && gfx_still_ready()))
				stage_env_frame(&mv);
			env_clip(&near, &far);
			mat4_persp(&proj, fovy, GFX_ASPECT, near, far);
			cam_far = far;
		} else {
			view_matrix(&mv);
			s_chr_nofog = false;
			mat4_persp(&proj, DEG(60.0f), GFX_ASPECT, 20.0f, 100000.0f);
		}

		s_clip_far = cam_far;
		perf_mark_render();
		u64 tw = sys_time();
		perf_crumb("frame begin: waits for the GPU");
		tune_frame();
		gfx_begin();
		perf_gpu_begin();
		perf_part("r_wait", tw);          // the previous frame's GPU work and the vertical blank
		neighbours_reap();
		room_tex_reap();                 // textures room_tex_refine and chr_refine swapped out last frame
		chr_reap();
		u32 clear = s_cam.mode == CAM_PLAYER ? (0xff000000u | (u32)s_env.clear_rgb[2] << 16 | (u32)s_env.clear_rgb[1] << 8 |
		                                       (u32)s_env.clear_rgb[0]) : CLEAR_COLOR;
		draw_top(&proj, &mv, clear, dt);
		u64 tt = sys_time();
		for (int i = 0; i < s_ndump; i++)
			if (s_dump_frames[i] == frame)
				dump_frame(frame);
		if (s_pt_shot) {
			s_pt_shot = false;
			dump_frame(frame);
			playtest_log("shot frame_%lu.bmp", (unsigned long)frame);
		}
		perf_crumb("frame end");
		gfx_end();
		perf_part("r_end", tt);
		perf_frame_end(s_nrooms ? s_rooms[s_room] : "-");
		int cap = s_opt.framerate == 2 ? 60 : 30;   // an even 30 holds every frame two refreshes (Options, System)
		if ((frame % 60) == 59) {
			u32 behind, all;
			if (tpcam_behind_count(&behind, &all)) {
				perf_event("tpcam", "%s: eye behind the room in %lu of %lu frames; a frame: %lu rays, %lu cells, %lu triangles; %lu grids made",
				           s_nrooms ? s_rooms[s_room] : "-", (unsigned long)behind, (unsigned long)all,
				           (unsigned long)(camray_stat[0] / all), (unsigned long)(camray_stat[1] / all),
				           (unsigned long)(camray_stat[2] / all), (unsigned long)camray_stat[3]);
				memset(camray_stat, 0, sizeof camray_stat);
			}
		}
		perf_crumb("ladder");
		perf_pace(cap);
		perf_crumb("ladder done");
		frame++;

	}

	stream_exit();
	neighbours_clear();
	if (s_loaded)
		room_free(&s_cur);
	if (s_have_col)
		col_free(&s_col);
	col_free(&s_col_room);
	texcache_clear();
	movie_exit();
	enemy_exit();
	combat_exit();
	if (s_have_james) {
		chr_free(&s_james);
		anim_free(&s_james_anim);
	}
	bgm_exit();
	sfx_exit();
	audio_exit();
	fog_exit();
	return 0;
}
