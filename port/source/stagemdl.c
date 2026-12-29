#include "stagemdl.h"
#include "shadow.h"
#include "chr.h"
#include "noise.h"
#include "chrlight.h"
#include "demo.h"
#include "events.h"
#include "prog_int.h"
#include "playtest.h"
#include "perf.h"
#include "bgm.h"
#include "stream.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PACK_DIR DATA_DIR

// The placed models of the current stage (pack/events/stagemdl.txt, tools/sh2conv/stagemodels.py):
// the PC loads those in James' room (0x493430); the port draws the ones within SM_RANGE of him
// (fog hides the rest), keeping at most SM_LOADED models and dropping the one unused longest. The
// ones in range where James arrives load with the room, behind the fade (stagemdl_preload); one
// that comes into range later is read by the stream thread from SM_RANGE + SM_AHEAD on and set up
// once its files are in, one a frame, so no frame of play waits for the memory card. The whole list is
// read once, at the first stage, so a stage change does not read it again.
// The stage's pickups (drinks, kits, ampoules, rounds) are places too, as the room loader 0x490080
// puts their models down from the pickup list: the item's model from pack/events/itemmdl.txt, shown
// while the pickup lies there (ev_pickup_shown).
#define SM_MAX_PLACES 192
#define SM_MAX_MODELS 64
#define SM_LOADED 48
#define RETRY (2 * SYS_SECOND)       // after a model that did not load
#define SM_RANGE 14000.0f
#define SM_AHEAD 3000.0f
#define SM_ALL 512

typedef struct {
	s16 stage;
	u16 kind, flag_off, flag_on;
	char folder[8], name[24];
	float pos[3], rot[3];
} Line;

typedef struct {
	u16 kind, flag_off, flag_on;
	u8 model;
	s16 pickup;              // the stage's pickup index, -1 for a placed model
	bool gone;               // taken by the program running (stagemdl_item_taken)
	float pos[3], rot[3];
} Place;

typedef struct {
	char folder[8], name[24];
	Character* chr;          // NULL until loaded
	u64 retry;               // after a load that failed, when to try again
	u32 used;                // frame it was last drawn
} Model;

static Place s_places[SM_MAX_PLACES];
static int s_nplaces;
static Model s_models[SM_MAX_MODELS];
static int s_nmodels;
static int s_stage = -1;
static u32 s_frame;
static float s_play = -1.0f;      // seconds into the music box's tune, < 0 when it is not playing
static float s_crank, s_crank_v;  // the box's crank: its angle (0x1d85f60) and what is left of its turn (0x1d85fa8)

// Characters the stages' room functions put in play themselves, outside any scene: CharaCreate (0x48fcc0) at a
// fixed place and a motion setter with an id, whose record (frames, speed, loop) the setter's table holds. The
// motions are cut from the scenes' own .anm files by tools/sh2conv/motion.py. The PC creates them when the room
// loads; here each shows while its stage, room and flags hold and no scene moves its own copy.
//   0x58ef90 (stage 20, room 0x41): Maria (0x106) lying in the day room S3, 0x540cf0 motion 0xd49
//   0x59fd30 (stage 4, flag 512 off, 0x1f7d620 bit 0): Angela (0x107) at the grave, before the scene (36 off)
//     with 0x5407c0 motion 0xf3d, after it at her second place with 0xf3e
//   0x582bd0 (stage 34, room 0x89, 327 on and 368 off): Maria behind the bars, 0x540cf0 motion 0xd4b
//   0x593d70 (stage 14, 510 and 150 off): Laura (0x104) on the wall, 0x540ab0 motion 0xb55, and the letter
//     (0x408) with 0x53b8a0 motion 0x282b
//   0x592830 EvProgMariaMeetingStandby, run by 0x594e10 while 150 is on and 152 off: Maria at the park's
//     rail, 0x540cf0 motion 0xd4d (0x593fa0 makes her again for tiles 0x82 and 0xa2 while 152 is off, at 0x1d86630, which nothing
//     writes and the exe zeroes at load: at the world's origin, out of sight; left out)
//   0x59d120 (stage 6, room 0x1e, 85 on and 88 off): Eddie (0x108) by the toilet, 0x540650 motion 0x12c1
//   0x591dd0 (stage 15, room 0xb, 159 on and 251 off): Eddie with the pizza (0x42e, 0x53b8a0 motion 0x282d),
//     0x540650 motion 0x12c2
//   0x57f480 (stage 37, room 0x90, 378 on): Eddie dead, 0x540650 motion 0x12c3, and his revolver (0x42a)
//   0x580e30 EvProgAngelaAttackPapa, 0x581090 (stage 35, room 0x8a, 333 on and 335 off): Angela through the
//     Abstract Daddy's fight, 0x5407c0 motion 0xf3f
//   0x575630 EvProgAngelaInFire (stage 47, 482 on): Angela on the burning stairs, motion 0xf41, once
//   0x440350, 0x4410d0, 0x43f500, 0x574c80 (stages 48..51, 505 off): Mary (0x109) at the end of the last
//     corridor, 0x53a990 motion 0xffb, in Maria's ending 0xffc
//   0x590d10 (stage 18, room 0x31; 207 is its scene): Laura, 0x540ab0 motion 0xb56
//   0x58b750 EvProgLauraDeceive3rd (stage 22, 209 on): the door of the room under the hospital's floor (0x419)
// A negative rate: the record's loop is 0, the motion plays once and holds its last frame.
// The rate is the record's speed (2048 is 30 frames a second, as boat.c). A model with a motion keeps the
// turn the room function gives it; the revolver, which has none, is a stay object (stay_turned).
typedef struct {
	u8 stage;
	s16 room;                         // the PC room id, -1 for the whole stage
	u16 kind;
	s16 on, off, off2;                // flags that must be set / clear, 0 for none
	const char *folder, *model, *anim;   // anim NULL: the model as it is
	float fps;
	float pos[3], yaw;
} Npc;

static const Npc k_npc[] = {
	{ 20, 0x41, 0x106, 0, 0, 0, "mar", "hhh_mar", "hhh_mar_s3", 30.0f, { 99742.5625f, 203.282562f, 58623.1211f }, 3.1415927f },   // 0x8db2cc
	{ 4, -1, 0x107, 0, 512, 36, "agl", "agl", "agl_grave_1", 30.0f, { 2430.61646f, 2636.63135f, -1708.84473f }, 3.1415927f },      // 0x8ea24c
	{ 4, -1, 0x107, 36, 512, 0, "agl", "agl", "agl_grave_2", 30.0f, { 781.121277f, 2505.67407f, -394.283203f }, 3.1415927f },      // 0x8ea26c
	{ 34, 0x89, 0x106, 327, 368, 0, "mar", "hhh_mar", "hhh_mar_cell", 11.25f, { 19558.5098f, 161.695007f, 21320.5f }, 3.1415927f }, // 0x8d43a8, speed 768
	{ 14, -1, 0x104, 0, 510, 150, "lau", "lau", "lau_wall", 30.0f, { 21431.5254f, 639.424255f, 49436.8984f }, 3.1415927f },        // 0x8e1048
	{ 14, -1, 0x408, 0, 510, 150, "item", "i_letter", "i_letter_wall", 30.0f, { 21570.7109f, 600.974976f, 49437.6016f }, 0.0f },   // 0x8e1068, 0x8e1078
	{ 14, -1, 0x106, 150, 152, 0, "mar", "hhh_mar", "hhh_mar_park", 30.0f, { 10726.6533f, 3024.75488f, 104300.0f }, 0.0f },        // 0x8e09d8
	{ 6, 0x1e, 0x108, 85, 88, 0, "edi", "hhh_edi", "hhh_edi_toilet", 7.5f, { 19376.4316f, 357.80011f, 101908.867f }, 3.1415927f },  // 0x8e6614, 0x8e6788, speed 512
	{ 15, 0xb, 0x108, 159, 251, 0, "edi", "hhh_edi", "hhh_edi_bowl", 7.5f, { 15148.0098f, 167.173523f, 17269.3691f }, 3.1415927f }, // 0x8dd8f4
	{ 15, 0xb, 0x42e, 159, 251, 0, "item", "b_piz", "b_piz_bowl", 7.5f, { 15094.127f, -441.493835f, 17609.9648f }, 3.1415927f },    // 0x8dd934
	{ 37, 0x90, 0x108, 378, 0, 0, "edi", "hhh_edi", "hhh_edi_dead", 30.0f, { 140814.766f, 424.165009f, -100284.82f }, 3.1415927f }, // 0x8cfd0c
	{ 37, 0x90, 0x42a, 378, 0, 0, "item", "i_colt", NULL, 30.0f, { 140490.766f, -7.18504620f, -100389.664f }, 0.0f },               // 0x8cfd2c
	{ 35, 0x8a, 0x107, 333, 335, 0, "agl", "agl", "agl_papa", 30.0f, { 20925.5352f, 425.188263f, 60553.9375f }, 3.1415927f },      // 0x8d3028
	{ 47, -1, 0x107, 482, 0, 0, "agl", "agl", "agl_fire", -1.875f, { -100233.477f, -2562.906f, -75598.5781f }, 3.1415927f },        // 0x8c9b80, speed 128
	{ 48, -1, 0x109, 0, 505, 0, "mry", "mry", "mry_wait", 30.0f, { 56532.3242f, -15972.3398f, 57998.4766f }, 3.1415927f },          // 0x7b4024
	{ 49, -1, 0x109, 0, 505, 0, "mry", "mry", "mry_wait_maria", 30.0f, { 59175.082f, -15822.8672f, 59013.1367f }, 3.1415927f },     // 0x7b4c34
	{ 50, -1, 0x109, 0, 505, 0, "mry", "mry", "mry_wait", 30.0f, { 56532.3242f, -15972.3398f, 57998.4766f }, 3.1415927f },          // 0x7b330c
	{ 51, -1, 0x109, 0, 505, 0, "mry", "mry", "mry_wait", 30.0f, { 56532.3242f, -15972.3398f, 57998.4766f }, 3.1415927f },          // 0x8c97d4
	{ 18, 0x31, 0x104, 0, 207, 0, "lau", "lau", "lau_hospital", 30.0f, { -140748.547f, -158.384f, -101210.492f }, 0.0f },           // 0x8dcf28
	// 0x58aef0 (stage 24, room 0x53): the refrigerator, shut until Maria and James open it (219)
	{ 24, 0x53, 0x40b, 0, 219, 0, "item", "b_rei", "b_rei_shut", 30.0f, { -20000.0f, -0.002f, -180000.0f }, 3.1415927f },
	{ 24, 0x53, 0x40b, 219, 0, 0, "item", "b_rei", "b_rei_open", 30.0f, { -20000.0f, -0.002f, -180000.0f }, 3.1415927f },
	{ 22, 0x30, 0x419, 209, 0, 0, "item", "b_d01", NULL, 30.0f, { -140000.0f, -487.5f, -21600.0f }, 0.0f },                         // 0x8da000
};
#define N_NPC ((int)(sizeof k_npc / sizeof k_npc[0]))

static struct {
	bool loaded;
	u64 retry;
	Character chr;
	Anim anim;
	float t;
} s_npc[N_NPC];
static u64 s_npc_ms;
// One clock for all of them: the motions the PC starts together (Eddie's and his pizza's, Laura's and the
// letter's, 0x591dd0, 0x593d70) have the same length and rate and must stay in step, whichever of them a
// scene takes over for a while.
static float s_npc_clock;

static void npc_free(int i)
{
	if (s_npc[i].loaded) {
		chr_free(&s_npc[i].chr);
		if (k_npc[i].anim)
			anim_free(&s_npc[i].anim);
	}
	s_npc[i].loaded = false;
}

// Bones the stage code moves (the labyrinth lift's gates, 0x5831aa; the endings' falling stairs,
// 0x440470): added to the bone's place. The PC's 0x538b80 / 0x538c30 read and set it after the stay
// object's half turn (0x554710 keeps the turned bind matrix and its place at +0x58 / +0x98), while
// the port turns the whole model when it is drawn, so for those x and z go in the other way round.
static struct { int kind, bone; float d[3]; } s_bone[12];

void stagemdl_bone_move(int kind, int bone, float dx, float dy, float dz)
{
	int k = 0;
	while (k < 11 && s_bone[k].kind && !(s_bone[k].kind == kind && s_bone[k].bone == bone))
		k++;
	s_bone[k].kind = kind, s_bone[k].bone = bone;
	s_bone[k].d[0] = dx, s_bone[k].d[1] = dy, s_bone[k].d[2] = dz;
}

static void free_models(void)
{
	for (int i = 0; i < s_nmodels; i++)
		if (s_models[i].chr) {
			chr_free(s_models[i].chr);
			free(s_models[i].chr);
		}
	memset(s_models, 0, sizeof s_models);
	s_nmodels = 0;
	for (int i = 0; i < N_NPC; i++) {
		npc_free(i);
		s_npc[i].retry = 0;
	}
}

static Line* s_all;
static int s_nall = -1;           // -1 until stagemdl.txt is read

static void read_list(void)
{
	if (s_nall >= 0)
		return;
	s_nall = 0;
	FILE* f = sys_open(PACK_DIR "/events/stagemdl.txt", "r");
	if (!f)
		return;
	s_all = malloc(SM_ALL * sizeof *s_all);
	char line[160];
	while (s_all && fgets(line, sizeof line, f) && s_nall < SM_ALL) {
		int st, off, on;
		unsigned kind;
		Line* l = &s_all[s_nall];
		if (sscanf(line, "%d %x %7s %23s %d %d %f %f %f %f %f %f", &st, &kind, l->folder, l->name, &off, &on,
		           &l->pos[0], &l->pos[1], &l->pos[2], &l->rot[0], &l->rot[1], &l->rot[2]) != 12)
			continue;
		l->stage = (s16)st, l->kind = (u16)kind, l->flag_off = (u16)off, l->flag_on = (u16)on;
		// Enhanced Edition OldManCoinFix (Patches/OldManCoinFix.cpp, zlib licence): the Old Man Coin
		// in the garbage chute outside Wood Side (stage 13) shows only once James has thrown the
		// canned juice down it (flag 0x5f), as its pickup already requires
		if (st == 13 && kind == 0x71f && off == 0x76 && on == 0)
			l->flag_on = 0x5f;
		s_nall++;
	}
	fclose(f);
}

// Item -> its model (itemmdl.txt "item kind folder model"), read once.
static struct { u16 item, kind; char folder[8], name[24]; } s_itemmdl[96];
static int s_nitemmdl = -1;

static int item_model(int item)
{
	if (s_nitemmdl < 0) {
		s_nitemmdl = 0;
		FILE* f = sys_open(PACK_DIR "/events/itemmdl.txt", "r");
		char line[96];
		while (f && fgets(line, sizeof line, f) && s_nitemmdl < 96) {
			int it;
			unsigned kind;
			if (sscanf(line, "%d %x %7s %23s", &it, &kind, s_itemmdl[s_nitemmdl].folder,
			           s_itemmdl[s_nitemmdl].name) == 4)
				s_itemmdl[s_nitemmdl].item = (u16)it, s_itemmdl[s_nitemmdl++].kind = (u16)kind;
		}
		if (f)
			fclose(f);
	}
	for (int i = 0; i < s_nitemmdl; i++)
		if (s_itemmdl[i].item == item)
			return i;
	return -1;
}

static int model_slot(const char* folder, const char* name)
{
	int m = 0;
	while (m < s_nmodels && (strcmp(s_models[m].folder, folder) || strcmp(s_models[m].name, name)))
		m++;
	if (m == s_nmodels) {
		if (s_nmodels == SM_MAX_MODELS)
			return -1;
		snprintf(s_models[m].folder, sizeof s_models[m].folder, "%s", folder);
		snprintf(s_models[m].name, sizeof s_models[m].name, "%s", name);
		s_nmodels++;
	}
	return m;
}

static void model_path(const char* folder, const char* name, char* path, size_t len)
{
	snprintf(path, len, PACK_DIR "/chr/%s/%s.s3c", folder, name);
}

void stagemdl_update(int stage)
{
	if (stage == s_stage)
		return;
	s_stage = stage;
	free_models();
	s_nplaces = 0;
	read_list();
	for (int i = 0; i < s_nall && s_nplaces < SM_MAX_PLACES; i++) {
		const Line* l = &s_all[i];
		if (l->stage != stage)
			continue;
		int m = model_slot(l->folder, l->name);
		if (m < 0)
			continue;
		Place p = { 0 };                 // gone is read whenever a program runs
		memcpy(p.pos, l->pos, sizeof p.pos);
		memcpy(p.rot, l->rot, sizeof p.rot);
		p.kind = l->kind, p.flag_off = l->flag_off, p.flag_on = l->flag_on, p.model = (u8)m, p.pickup = -1;
		s_places[s_nplaces++] = p;
	}
	if (stage != ev_stage())
		return;
	for (int i = 0; i < ev_pickup_count() && s_nplaces < SM_MAX_PLACES; i++) {
		Place p = { .pickup = (s16)i };
		int item, k, m;
		if (!ev_pickup_place(i, &item, p.pos, &p.rot[1]) || (k = item_model(item)) < 0 ||
		    (m = model_slot(s_itemmdl[k].folder, s_itemmdl[k].name)) < 0)
			continue;
		p.kind = s_itemmdl[k].kind, p.model = (u8)m;
		s_places[s_nplaces++] = p;
	}
}

void stagemdl_prefetch(int stage, float x, float z, void (*want)(const char* path))
{
	read_list();
	char path[96];
	for (int i = 0; i < s_nall; i++) {
		const Line* l = &s_all[i];
		float dx = l->pos[0] - x, dz = l->pos[2] - z;
		if (l->stage != stage || dx * dx + dz * dz > SM_RANGE * SM_RANGE)
			continue;
		if (stage == s_stage) {          // loaded already?
			bool have = false;
			for (int m = 0; m < s_nmodels && !have; m++)
				have = s_models[m].chr && !strcmp(s_models[m].folder, l->folder) && !strcmp(s_models[m].name, l->name);
			if (have)
				continue;
		}
		model_path(l->folder, l->name, path, sizeof path);
		want(path);                      // the reader skips one it has queued already
		memcpy(path + strlen(path) - 4, ".kg1", 4);   // the shadow model chr_load also reads
		want(path);
	}
}

void stagemdl_music_box(float seconds) { s_play = seconds; }

// The end of 0x57c470 EvProgOrgel: the crank turns at 0x6315e0 * 0x1d85fa8 * 0x6a7908 rad/s. 0x1d85fa8 is set to
// 3 on every frame of states 0x17, 0x18 and 10 (wound) and runs out by the second in the others.
void stagemdl_music_box_tick(float dt, bool wound)
{
	if (s_play >= 0.0f)
		s_play += dt;
	s_crank_v = fmaxf((wound ? 3.0f : s_crank_v) - dt, 0.0f);
	s_crank = fmodf(s_crank + dt * 0.0666667f * s_crank_v * 1.0471976f, 6.2831855f);
}

static struct { int kind, idx; float dy; } s_lift[8];

// The idx-th of the stage's models of that kind stands dy lower (Y down) than its place says.
void stagemdl_lift(int kind, int idx, float dy)
{
	int k = 0;
	while (k < 7 && s_lift[k].kind && (s_lift[k].kind != kind || s_lift[k].idx != idx))
		k++;
	s_lift[k].kind = kind, s_lift[k].idx = idx, s_lift[k].dy = dy;
}

#define SWAY_MAX 11
static struct { float rx, rz; bool hide; } s_sway[SWAY_MAX];
static int s_sway_kind;
void stagemdl_sway(int kind, int idx, float rx, float rz, bool hide)
{
	if (idx < 0 || idx >= SWAY_MAX)
		return;
	s_sway_kind = kind;
	s_sway[idx].rx = rx, s_sway[idx].rz = rz, s_sway[idx].hide = hide;
}
static int place_sway(int i)                 // which of the swinging ones the place is, or -1
{
	int n = 0;
	if (s_places[i].kind != s_sway_kind)
		return -1;
	for (int j = 0; j < i; j++)
		n += s_places[j].kind == s_sway_kind;
	return n < SWAY_MAX ? n : -1;
}

static float place_lift(int i)
{
	for (int k = 0; k < 8; k++)
		if (s_lift[k].kind == s_places[i].kind) {
			int n = 0;
			for (int j = 0; j < i; j++)
				n += s_places[j].kind == s_places[i].kind;
			for (k = 0; k < 8; k++)
				if (s_lift[k].kind == s_places[i].kind && s_lift[k].idx == n)
					return s_lift[k].dy;
			return 0.0f;
		}
	return 0.0f;
}

static struct { int kind; float r[3]; } s_turn[8];

void stagemdl_turn(int kind, float rx, float ry, float rz)
{
	int k = 0;
	while (k < 7 && s_turn[k].kind && s_turn[k].kind != kind)
		k++;
	s_turn[k].kind = kind;
	s_turn[k].r[0] = rx, s_turn[k].r[1] = ry, s_turn[k].r[2] = rz;
}

static float s_dist;               // how far the place being loaded is from James (for the log)

static bool load_model(Model* m)
{
	int loaded = 0, oldest = -1;
	for (int i = 0; i < s_nmodels; i++)
		if (s_models[i].chr) {
			loaded++;
			if (s_models[i].used != s_frame && (oldest < 0 || s_models[i].used < s_models[oldest].used))
				oldest = i;
		}
	if (loaded >= SM_LOADED) {
		if (oldest < 0)
			return false;
		chr_free(s_models[oldest].chr);
		free(s_models[oldest].chr);
		s_models[oldest].chr = NULL;
		loaded--;
	}
	Character* c = malloc(sizeof *c);
	char dir[64], err[64];
	snprintf(dir, sizeof dir, PACK_DIR "/chr/%s", m->folder);   // chr_load takes what the reader read
	u64 t0 = sys_time();
	if (!c || !chr_load(c, dir, m->name, err, sizeof err)) {
		free(c);
		m->retry = sys_time() + RETRY;
		return false;
	}
	m->chr = c;
	perf_event("stagemdl", "%s/%s set up in %.1f ms, %d of %d loaded, %.0f away", m->folder, m->name,
	           perf_ms(sys_time() - t0), loaded + 1, s_nmodels, s_dist);
	return true;
}

static void mul34(Mtx34* o, const Mtx34* a, const Mtx34* b)
{
	Mtx34 r;
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 4; j++)
			r.m[i][j] = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] + a->m[i][2] * b->m[2][j];
		r.m[i][3] += a->m[i][3];
	}
	*o = r;
}

// 0x54f9a0 (0x538c30): a turn of a bone goes round its rest place, outside its bind rotation and the half turn
// of the stay objects (stay_turned; a turn about x or z is the other way round seen from inside it).
static void turn(Mtx34* L, int axis, float a)
{
	int i = (axis + 1) % 3, j = (axis + 2) % 3;
	float c = cosf(a), s = sinf(a);
	for (int k = 0; k < 3; k++) {
		float u = L->m[i][k], v = L->m[j][k];
		L->m[i][k] = c * u - s * v;
		L->m[j][k] = s * u + c * v;
	}
}

// 0x57b5c0 (called with T = 15 seconds while the right order plays) as a function of the time t.
// The music box (0x524): bones 0, 6 and 7 turn by -pi/2 about y over the first tenth and back over
// the last (bone 8 the other way); bone 2 turns at 11.78 / T rad/s in between and ends at pi. The
// figure boxes on the seats (0x718..0x71a): from 1.5 to 13.5 s bone 0 turns about y by
// theta = (t - 1.5) * 11.78 / 15 and goes round a circle of 135, x = 135 sin(theta), z =
// 135 (cos(theta) - 1), stopping at theta = 3 pi. The stairway key in the box (0x747): bone 0 turns
// about z by theta and goes round x = -135 sin(theta - pi/4) - 103, y = 135 cos(theta - pi/4) -
// 103, stopping at theta = 11 pi / 4.
static bool stay_turned(int kind);
static float stay_scale(int kind);

static void pose(Character* c, int kind, float t)
{
	static Mtx34 world[CHR_MAX_BONES];
	const float T = 15.0f, k = 15.707964f / T, k2 = 11.780972f / T;
	bool playing = t >= 0.0f && t < T;
	float lid = playing ? -k * fminf(t, 0.1f * T) + k * fmaxf(0.0f, t - 0.9f * T) : 0.0f;
	float turned = stay_turned(kind) ? -1.0f : 1.0f;
	float spin = !playing || t <= 1.5f ? 0.0f : t >= 13.5f ? 3.0f * (float)M_PI : (t - 1.5f) * k2;
	for (u32 b = 0; b < c->n_bones; b++) {
		Mtx34 L = c->bind_local[b];
		if (kind == 0x524 && playing) {
			float a = b == 0 || b == 6 || b == 7 ? lid : b == 8 ? -lid :
			          b == 2 ? (t <= 0.1f * T ? 0.0f : t >= 0.9f * T ? (float)M_PI : k2 * (t - 0.1f * T)) : 0.0f;
			if (a != 0.0f)
				turn(&L, 1, a);
			if (b == 3)
				turn(&L, 2, turned * s_crank);
		} else if (kind == 0x524 && b == 2 && ev_flag(472)) {
			turn(&L, 1, (float)M_PI);     // 0x57c2c0 (room 0x92): it stays where the tune left it
		} else if (kind == 0x524 && b == 3 && s_crank != 0.0f) {
			turn(&L, 2, turned * s_crank);
		} else if (kind >= 0x718 && kind <= 0x71a && b == 0 && spin != 0.0f) {
			turn(&L, 1, spin);
			L.m[0][3] = turned * 135.0f * sinf(spin);
			L.m[2][3] = turned * 135.0f * (cosf(spin) - 1.0f);
		} else if (kind == 0x747 && b == 0 && playing && t > 1.5f) {
			float th = t >= 13.5f ? 11.0f * (float)M_PI / 4.0f : spin;
			turn(&L, 2, turned * th);
			L.m[0][3] = turned * (-135.0f * sinf(th - (float)M_PI / 4.0f) - 103.0f) / stay_scale(kind);   // 0x54f790: the scale is the shape's alone
			L.m[1][3] = (135.0f * cosf(th - (float)M_PI / 4.0f) - 103.0f) / stay_scale(kind);
		}
		for (int k = 0; k < 12; k++)
			if (s_bone[k].kind == kind && s_bone[k].bone == (int)b)
				L.m[0][3] += turned * s_bone[k].d[0], L.m[1][3] += s_bone[k].d[1], L.m[2][3] += turned * s_bone[k].d[2];
		if (c->parents[b] == 255)
			world[b] = L;
		else
			mul34(&world[b], &world[c->parents[b]], &L);
		mul34(&c->skin[b], &world[b], &c->inv_bind[b]);
	}
}

// The PC sets placed models up as "stay objects" (0x537cf0 picks the handler by kind): the 0x3xx and
// 0x5xx kinds (0x555120), the 0x4xx ones but for 0x421 and the mirrored copies 0x443, 0x444 and 0x460
// (0x53b780), and the items, 0x7xx (0x554840), go through 0x554710, which multiplies every bone's bind
// matrix by a turn of (0, pi, 0) (0x5546b0, 0x40490fdb) before the model's own place and turn, and
// scales the items by kind (0x554840: the keys and the like 2, the coins and some keys 1.5, ... into
// +0x29c, 0x538ac0). The 0x6xx kinds (0x554630) do neither.
static bool stay_turned(int kind)
{
	int k = kind >> 8;
	return k == 3 || k == 5 || k == 7 || (k == 4 && kind != 0x421 && kind != 0x443 && kind != 0x444 && kind != 0x460);
}

static float stay_scale(int kind)
{
	switch (kind) {
	case 0x706: case 0x707: case 0x709: case 0x70a: case 0x728: case 0x73f: case 0x74b: return 2.0f;
	case 0x712: case 0x717: return 1.3f;
	case 0x714: case 0x71c: case 0x72c: case 0x730: case 0x732: case 0x736: case 0x73d: case 0x747: return 1.5f;
	case 0x72f: return 2.25f;
	case 0x735: return 2.5f;
	case 0x73e: return 3.0f;
	}
	return 1.0f;
}

// 0x494d80: the open areas (the towns, the forest, the lake), whose props come and go by distance
static bool open_area(int glb) { return (glb >= 1 && glb <= 4) || glb == 0x11; }

// 0x490080: in the open areas a prop is there within 8000 and its own size (0x8c0f38) of James. SM_RANGE
// covers all but these.
static float reach(int kind)
{
	switch (kind) {
	case 0x301: return 14977.0f;
	case 0x303: return 17717.0f;
	case 0x30c: return 14952.0f;
	case 0x30f: return 19667.0f;
	case 0x310: return 16288.0f;
	case 0x311: return 17430.0f;
	case 0x312: return 16375.0f;
	case 0x313: return 17571.0f;
	case 0x517: return 20959.0f;
	}
	return SM_RANGE;
}

// The squared distance a prop counts as, against SM_RANGE. 0x490820: indoors the PC puts down every prop of
// James' room (0x494db0) as he enters, however far, and a scene far from him has them all (Eddie's pizza box,
// 28000 from James at the bowling alley's door). In the open areas a scene's props count from its camera too
// (the port's own: the PC's stand where James is near).
static float prop_dist2(int kind, const float pos[3], float x, float z)
{
	int glb = ev_glb_crd(), room;
	bool open = open_area(glb);
	if (!open && (room = bgm_room_id(glb, x, z)) != 0 && bgm_room_id(glb, pos[0], pos[2]) == room)
		return 0.0f;
	float dx = pos[0] - x, dz = pos[2] - z, d2 = dx * dx + dz * dz, eye[3];
	if (demo_eye(eye)) {
		dx = pos[0] - eye[0], dz = pos[2] - eye[2];
		d2 = fminf(d2, dx * dx + dz * dz);
	}
	float k = open ? SM_RANGE / reach(kind) : 1.0f;
	return d2 * k * k;
}

// Whether the stage code has the character there now, with James at x, z.
static bool npc_shown(int i, int stage, float x, float z)
{
	const Npc* n = &k_npc[i];
	if (n->stage != stage)
		return false;
	if ((n->on && !ev_flag(n->on)) || (n->off && ev_flag(n->off)) || (n->off2 && ev_flag(n->off2)))
		return false;
	if (n->room >= 0 && bgm_room_id(ev_glb_crd(), x, z) != n->room)
		return false;
	return n->room >= 0 || prop_dist2(n->kind, n->pos, x, z) <= SM_RANGE * SM_RANGE;
}

static bool npc_load(int i)
{
	const Npc* n = &k_npc[i];
	if (s_npc[i].loaded)
		return true;
	if (sys_time() < s_npc[i].retry)
		return false;
	char dir[64], path[96], err[64];
	snprintf(dir, sizeof dir, PACK_DIR "/chr/%s", n->folder);
	if (!chr_load(&s_npc[i].chr, dir, n->model, err, sizeof err)) {
		s_npc[i].retry = sys_time() + RETRY;
		return false;
	}
	if (n->anim) {
		snprintf(path, sizeof path, "%s/%s.s3a", dir, n->anim);
		if (!anim_load(&s_npc[i].anim, path)) {       // a pack from before motion.py cut this one
			sys_log("%s not loaded", path);
			chr_free(&s_npc[i].chr);
			s_npc[i].retry = sys_time() + 30 * SYS_SECOND;
			return false;
		}
	}
	s_npc[i].loaded = true;
	s_npc[i].t = 0.0f;
	if (playtest_active())
		playtest_log("stage %d: %s placed (%s)", n->stage, n->model, n->anim ? n->anim : "still");
	return true;
}

static void npc_draw(const Mat4* view)
{
	float me[3], yaw;
	p_player(me, &yaw);
	int stage = ev_stage();
	float dt = 0.0f;
	u64 now = sys_time() / 1000;
	dt = (float)(now - s_npc_ms) / 1000.0f;
	if (dt > 0.1f)
		dt = 1.0f / 30.0f;       // the first frame, or one after a menu
	s_npc_ms = now;
	s_npc_clock = fmodf(s_npc_clock + dt, 3600.0f);
	// A placed character a scene takes over is the scene's until it ends (demo_takes_chara, 0x4a0b30); the
	// others go on with their own motion, as the PC leaves them alone. (The port used to let a placed copy
	// stand in while the script had the scene's off, and froze the rest meanwhile: Maria stayed at the park's
	// rail through her meeting and Eddie's pizza left his hands.)
	for (int i = 0; i < N_NPC; i++) {
		const Npc* n = &k_npc[i];
		if (!npc_shown(i, stage, me[0], me[2])) {
			if (s_npc[i].loaded)
				npc_free(i);
			continue;
		}
		if (demo_takes_chara(n->kind, 0) || !npc_load(i))
			continue;                // CharaCreate(kind, 0, ...): the scene has this very chara
		Mat4 model, mv;
		mat4_identity(&model);
		mat4_translate(&model, n->pos[0], n->pos[1], n->pos[2]);
		mat4_rotate_y(&model, n->yaw);
		if (!n->anim && stay_turned(n->kind))
			mat4_rotate_y(&model, 3.1415927f);
		mat4_mul(&mv, view, &model);
		gfx_modelview(&mv);
		if (n->anim) {
			const Anim* a = &s_npc[i].anim;
			float len = (float)(a->frames ? a->frames : 1);
			if (n->fps < 0.0f) {             // once: from when it came up
				s_npc[i].t = fminf(s_npc[i].t - dt * n->fps, len - 1.0f);
				chr_pose(&s_npc[i].chr, a, s_npc[i].t);
			} else {
				s_npc[i].t = fmodf(s_npc_clock * n->fps, len);
				chr_pose_loop(&s_npc[i].chr, a, s_npc[i].t, 0, (int)a->frames - 1);
			}
		} else {
			pose(&s_npc[i].chr, n->kind, -1.0f);
		}
		chrlight_at(n->pos, false);
		chr_draw(&s_npc[i].chr);
	}
}

// The stage's own mdl_list has the model too, and its room function gives it a motion (the refrigerator):
// k_npc draws it then. A pack without the motion leaves the still one.
static bool npc_stands_for(int kind)
{
	for (int i = 0; i < N_NPC; i++)
		if (s_npc[i].loaded && k_npc[i].stage == s_stage && k_npc[i].kind == kind && k_npc[i].anim)
			return true;
	return false;
}

// Whether a place shows a model now (its flags, the cutscene), and its squared distance from x, z.
static bool shown(const Place* p, float x, float z, float* d2)
{
	// 0x572b20, 0x572a00 (stage 55): the door stands open (0x572) in place of shut (0x43b) from 722
	// (stand-in: the PC takes the open one away again when the room is entered anew)
	if ((p->kind == 0x572 && !ev_flag(722)) || (p->kind == 0x43b && s_stage == 55 && ev_flag(722)))
		return false;
	if (p->pickup >= 0) {
		if (!ev_pickup_shown(p->pickup))
			return false;
		float dx = p->pos[0] - x, dz = p->pos[2] - z;
		*d2 = dx * dx + dz * dz;
		return true;
	}
	// The PC checks flag_off when it loads a room's models, so the figure boxes that flag 472
	// (the right order) takes away stay for the tune they are part of.
	// The key too: the one behind the box is the one the table brings round, and its place in front of it (on
	// from 472) is there from the next load.
	bool tune = s_play >= 0.0f && ((p->kind >= 0x718 && p->kind <= 0x71a) || p->kind == 0x747);
	if (tune && p->kind == 0x747 && p->flag_on)
		return false;
	if ((p->flag_off && ev_flag(p->flag_off) && !tune) || (p->flag_on && !ev_flag(p->flag_on)))
		return false;
	if (p->gone && prog_running())
		return false;                // its flag comes as the program ends
	if (demo_has_kind(p->kind))
		return false;                // the cutscene moves its own copy
	if (npc_stands_for(p->kind))
		return false;                // the same model, in the motion its room gives it
	if (p->kind == 0x727 && demo_has_kind(0x405))
		return false;                // 0x590090 EvProgNeedleInAnimal hides the room's stuffed animal, its scene has one
	float dx = p->pos[0] - x, dz = p->pos[2] - z;
	*d2 = dx * dx + dz * dz;
	return true;
}

// The placed model of an item (0x892640's kind) nearest to James, as 0x4a1fb0 looks it up (0x537950).
static Place* item_place(int item)
{
	int k = item_model(item);
	float me[3], yaw, d2, best = 4000.0f * 4000.0f;
	Place* r = NULL;
	if (k < 0)
		return NULL;
	p_player(me, &yaw);
	for (int i = 0; i < s_nplaces; i++)
		if (s_places[i].pickup < 0 && s_places[i].kind == s_itemmdl[k].kind && shown(&s_places[i], me[0], me[2], &d2) && d2 < best)
			best = d2, r = &s_places[i];
	return r;
}

// Where the stage's model of a kind is while it shows (0x537950 and its +0x1c).
bool stagemdl_place(int kind, float pos[3])
{
	float d2;
	for (int i = 0; i < s_nplaces; i++)
		if (s_places[i].kind == kind && !s_places[i].gone && shown(&s_places[i], 0.0f, 0.0f, &d2)) {
			memcpy(pos, s_places[i].pos, 3 * sizeof(float));
			return true;
		}
	return false;
}

bool stagemdl_item_y(int item, float* y)
{
	for (int i = 0; i < s_nplaces; i++)
		s_places[i].gone = false;
	const Place* p = item_place(item);
	if (p)
		*y = p->pos[1];
	return p != NULL;
}

void stagemdl_item_taken(int item)
{
	Place* p = item_place(item);
	if (p)
		p->gone = true;
}

int stagemdl_look_points(float (*out)[3], int max, float y)
{
	float me[3], yaw, d2;
	p_player(me, &yaw);
	int n = 0;
	for (int i = 0; i < s_nplaces && n < max; i++) {
		const Place* p = &s_places[i];
		if (p->kind >> 8 != 7 || p->pos[1] < y - 750.0f - 600.0f || p->pos[1] > y - 750.0f + 1000.0f ||
		    !shown(p, me[0], me[2], &d2) || d2 > 4000.0f * 4000.0f)
			continue;
		memcpy(out[n++], p->pos, sizeof p->pos);
	}
	for (int i = 0; i < N_NPC && n < max; i++)
		if (k_npc[i].kind >> 8 == 1 && npc_shown(i, ev_stage(), me[0], me[2]) &&
		    hypotf(k_npc[i].pos[0] - me[0], k_npc[i].pos[2] - me[2]) <= SM_RANGE) {
			out[n][0] = k_npc[i].pos[0], out[n][1] = k_npc[i].pos[1] - 800.0f, out[n][2] = k_npc[i].pos[2];
			n++;
		}
	return n;
}

void stagemdl_preload(int stage, float x, float z)
{
	stagemdl_update(stage);
	for (int i = 0; i < N_NPC; i++)      // the stage's own characters there, behind the fade too
		if (npc_shown(i, stage, x, z))
			npc_load(i);
	for (int i = 0; i < s_nplaces; i++) {
		const Place* p = &s_places[i];
		Model* m = &s_models[p->model];
		float d2;
		if (m->chr || sys_time() < m->retry || !shown(p, x, z, &d2) ||
		    (d2 = prop_dist2(p->kind, p->pos, x, z)) > SM_RANGE * SM_RANGE)
			continue;
		s_dist = sqrtf(d2);
		if (load_model(m))
			m->used = s_frame;
	}
}

void stagemdl_draw(const Mat4* view)
{
	stagemdl_update(ev_stage());
	npc_draw(view);
	if (!s_nplaces)
		return;
	s_frame++;
	float me[3], yaw;
	p_player(me, &yaw);
	bool loaded_one = false;
	const float ahead = (SM_RANGE + SM_AHEAD) * (SM_RANGE + SM_AHEAD);
	// first the loaded models in range or about to be: none of them is the one a load drops
	for (int i = 0; i < s_nplaces; i++) {
		float d2;
		if (s_models[s_places[i].model].chr && shown(&s_places[i], me[0], me[2], &d2) &&
		    prop_dist2(s_places[i].kind, s_places[i].pos, me[0], me[2]) <= ahead)
			s_models[s_places[i].model].used = s_frame;
	}
	for (int i = 0; i < s_nplaces; i++) {
		const Place* p = &s_places[i];
		float d2;
		if (!shown(p, me[0], me[2], &d2) || (d2 = prop_dist2(p->kind, p->pos, me[0], me[2])) > ahead)
			continue;
		Model* m = &s_models[p->model];
		if (!m->chr) {
			if (sys_time() < m->retry || loaded_one)
				continue;
			// read by the stream thread first; set up (one a frame) once it and its textures are in
			char path[96];
			model_path(m->folder, m->name, path, sizeof path);
			int st = stream_file_state(path);
			if (st == -1) {
				stream_want_file(path);
				memcpy(path + strlen(path) - 4, ".kg1", 4);
				stream_want_file(path);
			}
			if (st == -1 || (st >= 0 && stream_files_busy()))
				continue;
			loaded_one = true;
			s_dist = sqrtf(d2);
			if (!load_model(m))
				continue;
		}
		m->used = s_frame;
		int sway = place_sway(i);
		if (d2 > SM_RANGE * SM_RANGE || (sway >= 0 && s_sway[sway].hide))
			continue;
		Mat4 model, mv;
		mat4_identity(&model);
		mat4_translate(&model, p->pos[0], p->pos[1] + place_lift(i), p->pos[2]);
		if (sway >= 0)
			mat4_rotate_x(&model, s_sway[sway].rx), mat4_rotate_z(&model, s_sway[sway].rz);
		float r[3] = { p->rot[0], p->rot[1], p->rot[2] };
		for (int k = 0; k < 8; k++)
			if (s_turn[k].kind == p->kind)
				r[0] += s_turn[k].r[0], r[1] += s_turn[k].r[1], r[2] += s_turn[k].r[2];
		// 0x5545b0 multiplies Z * Y * X (row vectors): the turn about z comes first and the one about x last, so
		// that a key turned by (pi / 2, 0, a) lies flat with its heading a. (The port had the order the other way
		// round, and nearly every key, plate and tool stood on its edge.)
		mat4_rotate_x(&model, r[0]);
		mat4_rotate_y(&model, r[1]);
		mat4_rotate_z(&model, r[2]);
		float k = stay_scale(p->kind);
		if (k != 1.0f)
			mat4_scale(&model, k, k, k);
		if (stay_turned(p->kind))
			mat4_rotate_y(&model, 3.1415927f);
		mat4_mul(&mv, view, &model);
		gfx_modelview(&mv);
		pose(m->chr, p->kind, s_play);
		shadow_cast_placed(m->chr, &model, p->kind);   // its .kg1's shadow, as the PC's characters (shadow.c)
		chrlight_at(p->pos, false);
		// 0x50d680: the televisions' pictures (0x557 in Woodside's 208, 0x558 in the hotel's 312) take the
		// film grain's texture, whose colour is 0xde99, once 0x50b340 has set their bit: 69 and 476, which
		// also show them
		Texture* grain = p->kind == 0x557 || p->kind == 0x558 ? noise_screen() : NULL;
		if (grain)
			chr_draw_screen(m->chr, grain, 0xded2ce);
		else
			chr_draw(m->chr);
	}
}
