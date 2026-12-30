#include "chrlight.h"
#include "maria.h"
#include "demo.h"
#include "shadow.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "bgm.h"
#include "chr.h"
#include "events.h"
#include "prog.h"
#include "sfx.h"
#include "blood.h"
#include "combat.h"
#include "move.h"
#include "stagemdl.h"

// The PC keeps all of this in shMariaWork (sh2mar at 0x1fb3860). Main states (0x8bced0, picked by 0x52b8d0) say
// what she is after; the sub states (0x8bcef0) are what she does and pick the motion (0x52bb80). A main state
// changes the sub state only where the flags at 0x1fb3990 allow it (each sub state's own to begin with, 0x6cdf58).

#define PI 3.14159265f
#define TRAIL 12                  // DAT_01fb38b8: James' last positions, one every half second
#define RADIUS 150.0f             // her hit column (DAT_01fb3ae8)

enum { MAIN_STAND, MAIN_FOLLOW, MAIN_ALERT, MAIN_DISCOVER, MAIN_TIRED, MAIN_BORED, MAIN_HURT, MAIN_PUSHED };
enum { SUB_STAND, SUB_RELAX, SUB_RELAX_OFF, SUB_AFRAID, SUB_TIRED, SUB_STEP, SUB_WALK, SUB_RUN, SUB_HURT };
enum { F_DONE = 1, F_RELAX = 2, F_RELAX_OFF = 4, F_AFRAID = 8, F_TIRED = 16, F_STEP = 32, F_WALK = 64, F_RUN = 128, F_HURT = 256 };
static const u16 SUB_FLAGS[9] = { 0xda, 0, 4, 0, 0, 0, 0xc0, 0xc0, 0 };       // 0x6cdf58

// lll_mar.anm (pmaria_anim, 0x6cd4a4, ids from 11): {start, end, loop, speed (2048 = 30 fps)}
typedef struct { u16 start, end; u8 loop; s16 speed; } MarAnim;
static const MarAnim ANIM[] = {
	{ 0, 9, 1, 384 }, { 10, 33, 1, 1536 }, { 34, 57, 1, 1792 }, { 58, 77, 1, 1024 },     // 11..
	{ 78, 108, 0, 512 }, { 109, 138, 0, 1024 }, { 109, 138, 0, -3072 }, { 139, 148, 1, 128 },     // 15..
	{ 149, 203, 0, 640 }, { 204, 218, 0, 1024 }, { 219, 233, 0, 1024 }, { 234, 248, 0, 1024 },     // 19..
	{ 249, 263, 0, 1024 }, { 264, 293, 0, 512 }, { 294, 323, 0, 512 }, { 324, 338, 0, 1024 },     // 23..
	{ 339, 353, 0, 1024 }, { 354, 383, 0, 512 }, { 384, 413, 0, 512 }, { 414, 428, 0, 1024 },     // 27..
	{ 429, 443, 0, 1024 }, { 444, 473, 0, 512 }, { 474, 504, 0, 512 }, { 505, 519, 0, 1024 },     // 31..
	{ 520, 534, 0, 1024 }, { 535, 565, 0, 512 }, { 566, 595, 0, 512 }, { 596, 625, 0, 512 },     // 35..
	{ 626, 640, 0, 1024 }, { 641, 655, 0, 1024 }, { 656, 685, 0, 512 }, { 686, 715, 0, 512 },     // 39..
	{ 716, 730, 0, 1024 }, { 731, 745, 0, 1024 }, { 746, 775, 0, 512 }, { 776, 805, 0, 512 },     // 43..
	{ 806, 820, 0, 1024 }, { 821, 835, 0, 1024 }, { 836, 850, 0, 1024 },     // 47..
};
enum { MA_STAND = 11, MA_WALK, MA_RUN, MA_TIRED, MA_AFRAID, MA_RELAX_IN, MA_RELAX_OFF, MA_RELAX, MA_LOOK, MA_HURT,
       MA_STEP = 48, MA_STEP_BACK };
#define TAB(id) ANIM[(id) - 11]

// 0x52c940: the motion a blow gives her, by attack id, { from ahead, from behind } and the same when it kills
static const u8 HURT[0x35][4] = {
	[0] = { 20, 21 },
	[1] = { 28, 29, 28, 29 }, [2] = { 28, 29, 28, 29 }, [4] = { 28, 29, 28, 29 }, [6] = { 28, 29, 28, 29 },
	[8] = { 22, 23, 22, 23 }, [9] = { 22, 23, 22, 23 },
	[12] = { 39, 40, 45, 45 }, [13] = { 39, 40, 45, 45 }, [14] = { 34, 35, 36, 37 }, [15] = { 39, 40, 45, 45 },
	[16] = { 39, 40, 45, 45 }, [17] = { 34, 35, 36, 37 }, [18] = { 30, 31, 32, 33 }, [19] = { 38, 38, 38, 38 },
	[20] = { 38, 38, 38, 38 }, [21] = { 38, 38, 38, 38 }, [22] = { 38, 38, 38, 38 }, [23] = { 39, 40, 45, 45 },
	[24] = { 43, 44, 45, 46 },
	[42] = { 22, 23, 24, 25 }, [43] = { 47, 47, 24, 25 }, [44] = { 26, 27, 28, 29 }, [45] = { 26, 27, 28, 29 },
	[46] = { 34, 35, 36, 37 }, [47] = { 30, 31, 32, 33 }, [48] = { 34, 35, 36, 37 }, [49] = { 30, 31, 32, 33 },
	[50] = { 38, 38, 38, 38 }, [51] = { 38, 38, 38, 38 }, [52] = { 43, 44, 45, 46 },
};

static char s_pack[64];
static Character s_chr;
static Anim s_anim;
static bool s_loaded;
static bool s_posed;               // drawn since she was put down: a motion blends from the last pose
static float s_draw_dt;
static u64 s_retry;                // after a load that failed, when to try again
static const Collision* s_col;

static struct {
	bool here;               // in James' room and following (active type 3)
	bool waiting;            // placed by the appear table but not following (types 0 / 1)
	bool place;              // a room was loaded: put her somewhere on the next update
	bool put;                // a program puts her at put_at, facing put_at[3] (maria_put)
	float put_at[4];
	bool with;               // flag 15 as of the last update
	int room, room_prev;     // PC room ids (FUN_00494db0) at James' feet
	int wait_room;           // active type 2: waits until James is in this room past x -86700
	float x, y, z, yaw;
	float speed;             // EnLOCAL-like spd (+0xa8): 1.4 walking, 3.5 running, 500 units each
	int main, sub, was;      // 0x1fb3980, 0x1fb3988, 0x1fb398c (the sub state before)
	u32 flags;               // 0x1fb3990
	int anim;
	float frame, prev_frame;
	bool anim_end, anim_new, replay;       // 0x1fb3998 bit 0; for the draw; 0x1fb3994 bit 0x40
	float blend;             // seconds left of a motion's start: no other state until then (0x1fb3994 bits 2, 4)
	float blend_len;
	int relax;               // 0x1fb3b4a: settling, relaxed, looking about
	float relax_time;        // 0x1fb3b2c
	float hp, hp_max;
	float tired;             // 0x1fb3b40: running tires her, in ticks of 1/60 s, up to 600
	float invuln;            // DAT_01fb3b28: two seconds after a hit
	float sub_time;          // DAT_01fb3b24: time in the walk / run sub state
	bool hurt, dead, dead_over;            // 0x1fb3b4b, 0x1fb3b4c, 0x1fbad17
	int hurt_anim;           // 0x1fb3b48
	float hurt_dir;          // +0xb4: the way it moves her, from her facing
	int step;                // 0x1fb397c: pushed from behind 1, from ahead -1
	bool lost;               // 0x1fb397e: no point of the trail is in sight
	bool hurry;              // 0x1fb3b52: James is 7000 ahead, until he is within 6000
	float ex, ez;            // where the last update left her
	float look[2];           // +0x25c, +0x260: her head's pitch and yaw
	float trail[TRAIL][3];
	float trail_time;        // DAT_01fb3b34
	float stand_time;        // DAT_01fb3b20: time standing about (relaxes after 6 s)
	float radius;            // her column: 150, 50 when resting (active type 1)
	float head;              // 0x1fb38a4: the way she walks
	float tx, tz;            // where she heads (DAT_01fb38a8)
	float last_px, last_pz;
	u32 drawn, updated;
} M;

// The ending counters' distance to James (0x1fb3b14): 3D, written only while she is about (0x52b7f0)
// and 0 when she is created (0x52c000); EventMain (0x48ecb0) reads it every frame all the same, so
// before she first comes along it is 0 ("near") and after she leaves it keeps her last distance.
static float s_ending_dist;
// 0x52cf70: James runs into her, within 365 of her, faster than 3 m/s and straight at her. She stumbles
// (0x52d280), and EventMain counts it into 0x1f7da7b.
static float s_bump_px, s_bump_pz;

static bool bumped(const EnPlayer* p, float dist3, float dt)
{
	float mx = p->x - s_bump_px, mz = p->z - s_bump_pz;
	s_bump_px = p->x, s_bump_pz = p->z;
	float step = hypotf(mx, mz), dx = p->x - M.x, dz = p->z - M.z, d = hypotf(dx, dz);
	return dt > 0.0f && step < 200.0f && step / dt > 1500.0f && dist3 < 365.0f && d > 1.0f &&
	       (sinf(p->yaw) * dx + cosf(p->yaw) * dz) / d < -0.85f;
}

// Appear points (maria_apeear_point_list, 0x6cd6d0): coming into room `now` from room `prev`, she
// stands at x/y/z facing yaw. Type 3 follows; 0 waits there; 1 rests there (the hospital bed; the
// port leaves her out of sight); 2 waits until James walks on (room 8 only). prev -1 is a loaded
// save. Rooms not listed put her 500 units off James' right shoulder, following.
typedef struct { s16 prev, now; u8 type; float x, y, z, yaw; } Appear;
static const Appear APPEAR[] = {
	{ 33, 51, 3, 4609, 3000, 104185, -1.61f }, { 8, 51, 3, -20426, 0, -16729, 0.70f },
	{ 51, 44, 0, -19305, 0, -59868, -2.98f }, { 44, 51, 3, -21330, 0, -17805, 1.48f },
	{ 44, 45, 0, -59966, 0, -19476, -2.88f }, { 45, 44, 0, -20744, 0, -60175, 0.90f },
	{ 51, 41, 3, -60750, 113, -100597, 1.68f }, { 41, 51, 3, -24139, 0, -23109, 1.39f },
	{ 41, 59, 3, -104104, 0, 16973, 1.65f }, { 59, 41, 3, -60762, -1879, -100598, 1.63f },
	{ 59, 53, 0, -20933, 0, 59853, 1.44f }, { 53, 59, 3, -102973, 0, 21799, -3.09f },
	{ 59, 54, 0, -19371, 0, 20200, -1.45f }, { 54, 59, 3, -102304, 0, 21099, -3.03f },
	{ 59, 60, 3, -51551, 0, 100445, -2.06f }, { 60, 59, 3, -105302, 0, 16401, -2.06f },
	{ 60, 55, 3, -60206, 0, 58799, 1.25f }, { 55, 60, 3, -53414, 0, 100586, -1.45f },
	{ 60, 56, 0, -139990, 0, 57214, 0.00f }, { 56, 60, 3, -56359, 0, 99946, -1.76f },
	{ 60, 57, 3, -60601, 0, 19323, 1.76f }, { 57, 60, 3, -59260, 0, 99893, -1.76f },
	{ 60, 58, 0, -138851, 0, 18407, -1.70f }, { 58, 60, 3, -68617, 0, 99864, 1.00f },
	{ 41, 68, 3, 56990, 0, 16987, -1.50f }, { 68, 41, 3, -60676, -3934, -100591, 1.91f },
	{ 68, 69, 3, 68455, 0, 60570, -1.55f }, { 69, 68, 3, 54600, 0, 16404, 1.59f },
	{ 69, 64, 0, 140133, 0, 59236, -2.46f }, { 64, 69, 3, 60322, 0, 60580, 1.77f },
	{ 69, 67, 1, 139570, 0, 98827, 1.67f }, { 67, 69, 3, 50819, 0, 60100, 1.92f },
	{ 69, 66, 1, 100120, 0, 18450, 0.00f }, { 66, 69, 3, 54266, 0, 59839, 2.19f },
	{ 51, 47, 1, -20350, 0, -100252, -1.44f }, { 47, 51, 3, -22173, 0, -20754, -0.04f },
	{ 47, 46, 1, -58361, 0, -61300, -0.80f }, { 46, 47, 1, -20350, 0, -100252, -1.44f },
	{ 51, 46, 1, -58361, 0, -61300, -0.80f }, { 46, 51, 3, -17830, 0, -20201, 2.91f },
	{ 71, 89, 0, 19479, 0, -221432, 1.44f }, { 89, 71, 3, -59404, 2000, -220010, -0.93f },
	{ 89, 90, 0, 19483, 0, -302019, 0.70f }, { 90, 89, 0, 19479, 0, -221432, 1.44f },
	{ 87, 88, 3, 14600, 0, -180870, 1.63f }, { 88, 87, 3, 70126, 0, -179830, -1.65f },
	{ 87, 85, 1, 59775, 0, -140650, 1.63f }, { 85, 87, 3, 66461, 0, -180568, -1.69f },
	{ 87, 86, 1, 99669, 0, -180657, 1.71f }, { 86, 87, 3, 55759, 0, -180573, 1.40f },
	{ 87, 72, 3, -100591, -4000, -219234, -3.13f }, { 72, 87, 3, 59767, 0, -179031, 2.23f },
	{ 72, 91, 3, 19793, 0, -260207, -2.34f }, { 91, 72, 3, -100213, 3400, -213986, -0.62f },
	{ 88, 71, 3, -60816, -3879, -220593, 1.85f }, { 71, 88, 3, 15954, 0, -180231, 1.39f },
	{ 87, 70, 3, -19683, 0, -299856, -2.42f }, { 70, 87, 3, 59409, 0, -179005, 2.46f },
	{ 80, 70, 3, -19683, 0, -299856, -2.42f }, { 70, 80, 3, -60580, 0, -139010, 2.58f },
	{ 78, 70, 3, -19683, 0, -299856, -2.42f }, { 70, 78, 3, -104838, 0, -259120, -1.41f },
	{ 88, 84, 0, 20017, 0, -137803, 2.84f }, { 84, 88, 3, 18952, 0, -180201, 2.98f },
	{ 78, 79, 3, -99502, 0, -302003, 3.05f }, { 79, 78, 3, -104888, 0, -260621, -0.66f },
	{ 80, 82, 0, -19434, 0, -141449, 1.92f }, { 82, 80, 3, -67027, 0, -140544, 1.59f },
	{ 80, 81, 0, -59253, 0, -180733, -2.33f }, { 81, 80, 3, -60456, 0, -140561, -1.68f },
	{ 80, 83, 3, -22306, 0, -180981, 3.06f }, { 83, 80, 3, -49819, 0, -140594, -0.22f },
	{ 79, 73, 3, -68526, -23, -300024, 2.42f }, { 73, 79, 3, -99600, 0, -300256, -2.42f },
	{ 78, 76, 0, -139394, 0, -221693, -1.73f }, { 76, 78, 3, -99568, 0, -260646, 0.56f },
	{ 78, 75, 0, -140861, 0, -261616, 1.55f }, { 75, 78, 3, -96298, 0, -260603, -1.36f },
	{ 9, 8, 3, -91589, 0, 66786, -1.36f }, { 8, 12, 3, 19630, 0, 21438, -3.05f },
	{ 12, 8, 3, -98778, 0, 32804, -0.09f }, { 12, 13, 3, -22675, 0, 22281, 2.35f },
	{ 13, 12, 3, 22616, -2125, 22398, -2.98f }, { 13, 8, 2, -86972, 0, 32485, -1.25f },
	{ 8, 13, 3, -17213, 0, 19587, -1.57f },
	{ -1, 44, 0, -19305, 0, -59868, -2.98f }, { -1, 66, 1, 100120, 0, 18450, 0.00f },
	{ -1, 71, 3, -60233, -4000, -219437, -2.29f }, { -1, 79, 3, -100561, 0, -302945, 0.62f },
	{ -1, 8, 3, -10570, 0, 45941, 1.11f },
};

static float wrap(float a)
{
	while (a > PI) a -= 2.0f * PI;
	while (a < -PI) a += 2.0f * PI;
	return a;
}

static bool clear_line(float x0, float z0, float x1, float z1, float y)
{
	if (!s_col)
		return true;
	float cx = x1, cz = z1;
	col_clamp_ray(s_col, x0, z0, &cx, &cz, y - 300.0f);
	return (cx - x1) * (cx - x1) + (cz - z1) * (cz - z1) < 1.0f;
}

static void set_anim(int id, float blend)
{
	const MarAnim* t = &TAB(id);
	M.anim = id;
	M.frame = t->speed < 0 ? t->end : t->start;
	M.prev_frame = -1.0f;
	M.anim_end = false;
	M.anim_new = true;
	M.blend = M.blend_len = blend;
}

static void step_anim(float dt)
{
	const MarAnim* t = &TAB(M.anim);
	M.prev_frame = M.frame;
	M.frame += dt * 30.0f * (t->speed / 2048.0f);
	if (t->loop) {
		while (M.frame >= t->end + 1.0f) M.frame -= (float)(t->end - t->start + 1);
	} else if (M.frame >= t->end) {
		M.frame = t->end;
		M.anim_end = true;
	} else if (M.frame <= t->start && t->speed < 0) {
		M.frame = t->start;
		M.anim_end = true;
	}
}

static int anim_frame(void) { return (int)M.frame - TAB(M.anim).start; }        // 0x539510

// 0x52a080: another sub state, once the motion of the last one is in
static void enter(int sub)
{
	if (M.blend > 0.0f || M.sub == sub)
		return;
	M.was = M.sub;
	M.sub = sub;
	M.flags = SUB_FLAGS[sub];
}

static void done(void)                       // 0x52a0c0 and its copies
{
	enter(SUB_STAND);
	if (M.was == SUB_HURT) {
		M.invuln = 2.0f;
		M.hurt = false;
		M.was = -1;
	}
}

void maria_init(const char* pack)
{
	snprintf(s_pack, sizeof s_pack, "%s", pack);
	maria_reset();
}

void maria_exit(void)
{
	if (s_loaded) {
		chr_free(&s_chr);
		anim_free(&s_anim);
	}
	s_loaded = false;
	s_retry = 0;
}

static bool load(void)
{
	if (s_loaded || sys_time() < s_retry)
		return s_loaded;
	s_retry = sys_time() + 2 * SYS_SECOND;
	char dir[96], err[128], path[128];
	snprintf(dir, sizeof dir, "%s/chr/mar", s_pack);
	if (!chr_load(&s_chr, dir, "lll_mar", err, sizeof err))
		return false;
	snprintf(path, sizeof path, "%s/lll_mar.s3a", dir);
	if (!anim_load(&s_anim, path) || s_anim.bones != s_chr.n_bones) {
		chr_free(&s_chr);
		return false;
	}
	// Her shadow: the game's lll_mar.kg1 is empty and the PC casts none for her; the port gives her the
	// cutscene model's hull, as CharaDataLoadExec (0x493260) does for the playable Maria (hhh_mar.kg1)
	snprintf(path, sizeof path, "%s/hhh_mar.kg1", dir);
	chr_load_kg1_maria(&s_chr, path);
	s_loaded = true;
	return true;
}

// 0x53a170: 160 HP on beginner and easy, 80 on normal and hard.
void maria_reset(void)
{
	memset(&M, 0, sizeof M);
	M.room = M.room_prev = -1;
	M.hp = M.hp_max = enemy_difficulty() <= 1 ? 160.0f : 80.0f;
	M.radius = RADIUS;
	M.place = true;
}

void maria_room_enter(const Collision* col)
{
	s_col = col;
	M.place = true;
	M.here = M.waiting = M.put = false;
}

void maria_put(float x, float y, float z, float yaw)
{
	M.put = true;
	M.put_at[0] = x, M.put_at[1] = y, M.put_at[2] = z, M.put_at[3] = yaw;
}

static void fill_trail(float x, float z)
{
	for (int i = 0; i < TRAIL; i++)
		M.trail[i][0] = x, M.trail[i][2] = z;
}

static void stand_at(const EnPlayer* p, float x, float y, float z, float yaw)
{
	M.x = x, M.y = y, M.z = z, M.yaw = yaw;
	M.ex = x, M.ez = z;                      // 0x52c000
	M.speed = M.tired = M.stand_time = M.relax_time = M.sub_time = M.invuln = M.trail_time = 0.0f;
	M.main = MAIN_STAND, M.sub = SUB_STAND, M.was = 0, M.flags = SUB_FLAGS[SUB_STAND];
	M.hurt = M.lost = M.hurry = M.replay = false;
	M.relax = M.step = 0;
	set_anim(MA_STAND, 0.0f);
	s_posed = false;
	fill_trail(p->x, p->z);
	M.tx = p->x, M.tz = p->z;
}

// MariaInitOnConnect (0x52d550): where she is after James came through a door.
// False when she could not be put anywhere yet: the next update tries again.
static bool place(const EnPlayer* p)
{
	M.here = M.waiting = false;
	M.wait_room = -1;
	if (!s_col || !load())
		return false;
	const Appear* a = NULL;
	for (u32 i = 0; i < sizeof APPEAR / sizeof APPEAR[0]; i++)
		if (APPEAR[i].now == M.room && APPEAR[i].prev == M.room_prev) {
			a = &APPEAR[i];
			break;
		}
	float x, z, y = p->y, yaw;
	int type = 3;
	if (a) {
		x = a->x, z = a->z, y = a->y, yaw = a->yaw, type = a->type;
	} else {
		x = p->x + sinf(p->yaw + PI / 4.0f) * 500.0f;
		z = p->z + cosf(p->yaw + PI / 4.0f) * 500.0f;
		yaw = wrap(p->yaw - PI);
	}
	// Type 1 (the hospital rooms and two others) stands there with a 50-unit column (0x52d550, 0x52b330), and
	// nothing else reads it: the Maria who lies in the day room S3 is the stage's own (0x58ef90, stagemdl.c).
	M.radius = type == 1 ? 50.0f : RADIUS;
	float fy;
	if (!col_floor(s_col, x, z, y, 3000.0f, &fy) && a && type != 3) {
		fy = y;                     // waiting on a tile not loaded yet: the table's own height
	} else if (!col_floor(s_col, x, z, y, 3000.0f, &fy)) {
		// The spot is outside the loaded map (the port loads the town in pieces) or in a wall:
		// the shoulder spot, else James' feet.
		x = p->x + sinf(p->yaw + PI / 4.0f) * 500.0f;
		z = p->z + cosf(p->yaw + PI / 4.0f) * 500.0f;
		yaw = wrap(p->yaw - PI);
		if (!col_floor(s_col, x, z, p->y, 3000.0f, &fy)) {
			if (!col_floor(s_col, p->x, p->z, p->y, 3000.0f, &fy))
				return false;
			x = p->x, z = p->z;
		}
	}
	stand_at(p, x, fy, z, yaw);
	s_ending_dist = 0.0f;
	if (type == 3) M.here = true;
	else if (type == 2) M.waiting = true, M.wait_room = 8;
	else M.waiting = true;
	return true;
}

// MariaSetStraightRoot (0x52adc0): heads for James when nothing stands between them, else for the
// newest point of his trail she can see; the trail gets a point every half second he moves.
static bool s_see;                 // 0x1fb3b4f

static void route(const EnPlayer* p, float dt)
{
	float ox = M.last_px, oz = M.last_pz;
	if (p->x != ox || p->z != oz)
		M.trail_time += dt;
	M.last_px = p->x, M.last_pz = p->z;
	// a new point when half a second of walking has passed, or, when James went round a corner from the last one,
	// where he was the frame before
	bool clear = clear_line(M.trail[0][0], M.trail[0][2], p->x, p->z, M.y);
	if (M.trail_time >= 0.5f || !clear) {
		memmove(&M.trail[1], &M.trail[0], sizeof M.trail[0] * (TRAIL - 1));
		M.trail[0][0] = clear ? p->x : ox, M.trail[0][2] = clear ? p->z : oz;
		M.trail_time = M.trail_time < 0.5f ? 0.0f : M.trail_time - 0.5f;
	}
	s_see = clear_line(M.x, M.z, p->x, p->z, M.y);
	if (s_see) {
		if (M.lost) {
			M.lost = false;
			fill_trail(p->x, p->z);
		}
		M.tx = p->x, M.tz = p->z;
		return;
	}
	int i = 0;
	while (i < TRAIL && !clear_line(M.x, M.z, M.trail[i][0], M.trail[i][2], M.y))
		i++;
	if (i == TRAIL)
		M.lost = true, i = TRAIL - 1;
	M.tx = M.trail[i][0], M.tz = M.trail[i][2];
	if (hypotf(M.tx - M.x, M.tz - M.z) < 150.0f)
		M.x = M.tx, M.z = M.tz;     // reached a trail point
}

// 0x529d60: turns toward a heading, 15 * 0.323 of the difference a second.
static void turn_to(float target, float dt)
{
	float d = wrap(target - M.yaw);
	float step = dt * 15.0f * 0.32345787f * d;
	if (fabsf(step) >= fabsf(d)) M.yaw = target;
	else M.yaw = wrap(M.yaw + step);
}

static void move(float dir, float dt)
{
	if (M.speed <= 0.0f || !s_col)
		return;
	float v = M.speed * 500.0f * dt;
	float nx = M.x + sinf(dir) * v, nz = M.z + cosf(dir) * v;
	float ny;
	// MariaSetHitColumn (0x52b330): the column that meets the walls runs from 50 to 800 above her
	// feet (col_push tests from 10 above the y it is given), so a stair's step or the flight
	// overhead does not stop her
	col_push(s_col, &nx, &nz, M.y - 40.0f, 760.0f, M.radius);
	// MariaSetHeight (0x52b4c0): her height is the first floor a ray meets from 250 above her feet
	// to 1500 below them (2100 either way in stage 14), 0x526560; nearest-to-her kept her on the
	// floor under a flight of stairs
	float up = ev_stage() == 14 ? 2100.0f : 250.0f, down = ev_stage() == 14 ? 2100.0f : 1500.0f;
	if (col_floor_climb(s_col, nx, nz, M.y, up, down, &ny))
		M.x = nx, M.z = nz, M.y = ny;
}

int maria_step_id(int material)               // 0x52c2b0
{
	switch (material) {
	case 1: case 3: case 4: return 19035;
	case 2: return 19032;
	case 5: case 9: case 11: return 19038;
	case 6: return 19037;
	case 7: return 19036;
	case 8: return 19033;
	case 10: return 19034;
	default: return 19031;
	}
}

static bool passed(int f)                     // the motion came to its frame f
{
	float at = (float)(TAB(M.anim).start + f);
	return M.frame >= at ? M.prev_frame < at || M.prev_frame > M.frame : false;
}

// 0x52c2b0 her steps and 0x529f50 her voice, at frames of the motion
static void sounds(void)
{
	static const u8 T[][5] = {                // motion, frames
		{ MA_RELAX_IN, 18 }, { MA_AFRAID, 10, 16, 22, 26 }, { MA_STEP, 6, 12 }, { MA_WALK, 5, 17 }, { MA_RUN, 5, 17 },
		{ 20, 6, 10 }, { 21, 4, 12 }, { 22, 2, 4, 9 }, { 23, 4, 9, 13 }, { 24, 3, 6 }, { 25, 3, 5, 9 }, { 26, 5, 8 },
		{ 27, 4, 8 }, { 28, 5, 8 }, { 29, 5, 9 }, { 30, 6, 12 }, { 31, 4, 5, 13 }, { 34, 2, 6 }, { 35, 7, 13 },
		{ 39, 3, 11 }, { 40, 2, 11 }, { 47, 10 },
	};
	float pos[3] = { M.x, M.y, M.z };
	for (u32 i = 0; i < sizeof T / sizeof *T; i++)
		for (int k = 1; k < 5 && T[i][0] == M.anim && T[i][k]; k++)
			if (passed(T[i][k])) {
				sfx_play_at(maria_step_id(sfx_floor_material(M.x, M.y, M.z)),
				            M.sub == SUB_WALK || M.sub == SUB_RUN ? 0.7f : M.sub == SUB_HURT ? 0.6f : 0.4f, pos);
				blood_footstep(pos, M.yaw);
			}
	if ((M.sub == SUB_TIRED || M.sub == SUB_HURT) && passed(1))
		sfx_play_at(M.sub == SUB_TIRED ? 19039 : M.dead ? 19041 : 19040, M.sub == SUB_TIRED ? 0.5f : M.dead ? 1.0f : 0.7f, pos);
}

// 0x52b8d0: what she is after
static void pick_main(float dist)
{
	if (M.hurt)
		return;
	if (M.waiting) {                          // active types 0 to 2
		if (M.lost) { M.main = MAIN_STAND; return; }
	} else {
		if ((dist > 1000.0f || !s_see) && !M.lost) { M.main = MAIN_FOLLOW; return; }
		if (M.step) { M.main = MAIN_PUSHED; return; }
		if (M.tired >= 400.0f || M.hp < M.hp_max * 0.5f) { M.main = MAIN_TIRED; return; }
		if (M.lost) { M.main = MAIN_STAND; return; }
		if (enemy_near(1e9f) && M.stand_time >= 6.0f) { M.main = MAIN_ALERT; return; }     // 0x5422b0
	}
	M.main = M.stand_time < 6.0f && move_last()->state != MV_RELAX ? MAIN_STAND : MAIN_BORED;  // James relaxing too
}

static void run_main(float dist)              // 0x52a1f0 .. 0x52a570
{
	switch (M.main) {
	case MAIN_STAND:
		if (M.flags & F_RELAX_OFF) enter(SUB_RELAX_OFF);
		else if (M.flags & F_DONE) done();
		break;
	case MAIN_FOLLOW:
		if (M.flags & F_RELAX_OFF) enter(SUB_RELAX_OFF);
		else if ((M.flags & F_RUN) && dist >= 2000.0f) enter(SUB_RUN);
		else if ((M.flags & F_WALK) && (dist >= 1000.0f || !s_see)) enter(SUB_WALK);
		else if (M.flags & F_DONE) done();
		break;
	case MAIN_ALERT:
		if (M.flags & F_AFRAID) enter(SUB_AFRAID);
		else if (M.flags & F_DONE) done();
		break;
	case MAIN_TIRED:
		if (M.flags & F_TIRED) enter(SUB_TIRED);
		else if (M.flags & F_DONE) done();
		break;
	case MAIN_BORED:
		if (M.flags & F_RELAX) enter(SUB_RELAX);
		else if (M.flags & F_DONE) done();
		break;
	case MAIN_HURT:
		if (M.flags & F_HURT) enter(SUB_HURT);
		if (M.flags & F_DONE) done();
		break;
	case MAIN_PUSHED:
		if (M.flags & F_STEP) enter(SUB_STEP);
		break;
	}
}

static void slow_down(float dt)               // 0x529e10
{
	M.speed = fmaxf(M.speed - dt * (M.was == SUB_RUN ? 10.0f : 8.0f), 0.0f);
}

// 0x52a5b0 .. 0x52ab10, 0x52c750
static void run_sub(float dist, float dt)
{
	float ticks = dt * 60.0f;
	int f = anim_frame();
	if (M.sub <= SUB_AFRAID) {
		M.stand_time = M.room == 0x46 ? 0.0f : M.stand_time + dt;
		M.sub_time = 0.0f;
	} else {
		M.stand_time = 0.0f;
	}
	if (M.sub != SUB_RELAX)
		M.relax_time = 0.0f;
	if (M.sub == SUB_STAND || M.sub == SUB_RELAX || (M.sub >= SUB_AFRAID && M.sub <= SUB_STEP))
		M.tired -= ticks;
	switch (M.sub) {
	case SUB_STAND:
		slow_down(dt);
		break;
	case SUB_RELAX:
		// 0x52a610: she settles, stands relaxed for ten seconds, looks about, and so on
		M.relax_time += dt;
		slow_down(dt);
		if (M.relax == 1 ? M.relax_time >= 10.0f : M.anim_end) {
			if (M.relax == 2)
				M.relax_time = 0.0f;
			M.relax = M.relax == 1 ? 2 : 1;
			M.replay = true;
		}
		if (M.main != MAIN_BORED) {
			M.flags |= F_RELAX_OFF;
			M.relax = 0;
		}
		break;
	case SUB_RELAX_OFF:
		slow_down(dt);
		if (M.anim_end)
			M.flags = (M.flags & ~F_RELAX_OFF) | F_DONE;
		break;
	case SUB_AFRAID:
		slow_down(dt);
		if (M.anim_end) {
			M.flags = (M.flags & ~F_AFRAID) | F_DONE;
			M.stand_time = 0.0f;
		}
		break;
	case SUB_TIRED:
		M.sub_time = 0.0f;
		M.hp = fminf(M.hp + dt * 0.5f, M.hp_max);
		slow_down(dt);
		if ((M.tired < 300.0f && M.hp >= M.hp_max * 0.5f) || dist >= 1000.0f)
			M.flags = (M.flags & ~F_TIRED) | F_DONE;
		break;
	case SUB_STEP:
		M.speed = f >= 2 && f <= 6 ? 1.0f : 0.0f;
		M.hurt_dir = M.step == 1 ? 0.0f : -PI;
		if (M.anim_end) {
			M.flags = (M.flags & ~F_STEP) | F_DONE;
			M.step = M.relax = 0;
		}
		break;
	case SUB_WALK:
	case SUB_RUN: {
		M.sub_time += dt;
		if (M.sub == SUB_RUN) {
			M.tired += ticks * 2.0f;          // 0x52ab10 and 0x52b7f0
			M.hurry = dist >= 7000.0f || (M.hurry && dist >= 6000.0f);
		}
		float top = M.sub == SUB_WALK ? 1.4f : M.hurry ? 5.0f : 3.5f, up = M.sub == SUB_WALK ? 2.0f : 3.0f;
		M.speed = M.speed <= top ? fminf(M.speed + dt * up, top)
		                         : fmaxf(M.speed - dt * (M.sub == SUB_WALK ? 4.0f : 3.0f), top);
		M.head = atan2f(M.tx - M.x, M.tz - M.z);
		turn_to(M.head, dt);
		if (M.sub_time >= (M.sub == SUB_WALK ? 1.06f : 0.91f) || M.lost)
			M.flags |= F_DONE;
		break;
	}
	case SUB_HURT:
		M.sub_time = 0.0f;
		slow_down(dt);
		if (M.anim == M.hurt_anim && M.blend <= 0.0f)
			switch (M.anim) {
			case 20: case 22: case 26: case 34:
				M.speed = f < 2 || f > 6 ? 0.2f : 1.0f;
				break;
			case 21: case 23: case 27: case 35:
				if (f >= 3)
					M.speed = f < 6 ? 1.2f : 0.3f;
				break;
			case 24: case 25: case 28: case 29: case 32: case 33: case 36: case 37: case 38: case 41: case 42: case 45: case 46:
				if (f > 1 && f < 15)
					M.speed = f * 0.05f;
			}
		if (M.anim_end && M.anim == M.hurt_anim) {
			if (M.dead)
				M.dead_over = true;
			else
				M.flags = (M.flags & ~F_HURT) | F_DONE;
		}
		break;
	}
	M.tired = fmaxf(fminf(M.tired, 600.0f), 0.0f);
	move(M.sub == SUB_STEP || M.sub == SUB_HURT ? wrap(M.yaw + M.hurt_dir) : M.head, dt);
}

static void run_anim(int sub_was)             // 0x52bb80
{
	if (M.sub == sub_was && !M.replay)
		return;
	M.replay = false;
	static const float B2 = 2.0f / 30.0f, B4 = 4.0f / 30.0f, B10 = 10.0f / 30.0f;
	switch (M.sub) {
	case SUB_STAND:     set_anim(MA_STAND, B4); break;
	case SUB_RELAX:     set_anim(M.relax == 0 ? MA_RELAX_IN : M.relax == 1 ? MA_RELAX : MA_LOOK, B4); break;
	case SUB_RELAX_OFF: set_anim(MA_RELAX_OFF, B4); break;
	case SUB_AFRAID:    set_anim(MA_AFRAID, B4); break;
	case SUB_TIRED:     set_anim(MA_TIRED, B4); break;
	case SUB_STEP:      set_anim(M.step == 1 ? MA_STEP : MA_STEP_BACK, B4); break;
	case SUB_WALK:      set_anim(MA_WALK, M.was == SUB_RELAX_OFF ? B2 : M.was == SUB_RUN ? B10 : B4); break;
	case SUB_RUN:       set_anim(MA_RUN, M.was == SUB_WALK ? B10 : B4); break;
	case SUB_HURT:      set_anim(M.hurt_anim, B4); break;
	}
}

// 0x52b640: her head turns to the nearest one she sees, James or an enemy (0x542300 with her areas, 0x542e80:
// a ball 2000 ahead of her in the lit rooms, 600 in the dark ones; 0x542eb0: 1000 about her for enemies), at 10 x
// 0.3235 of the gap a second. Items and the stage's people (stagemdl_look_points) by the same two areas: 0x538730 sets
// the flag 0x5420f0 asks for before it lets anyone look at an item.
static void look_about(const EnPlayer* p, float dt)
{
	float yaw = 0.0f, pitch = 0.0f, best = 1e9f, s = sinf(M.yaw), c = cosf(M.yaw), r = combat_dark() ? 600.0f : 2000.0f;
	if (M.sub != SUB_AFRAID && M.sub != SUB_TIRED && M.sub != SUB_HURT)
		for (int i = -1; i < enemy_count(); i++) {
			const Enemy* e = i < 0 ? NULL : enemy_get(i);
			if (i >= 0 && !enemy_alive(e))
				continue;
			float x = e ? e->x : p->x, z = e ? e->z : p->z, y = p->y - 800.0f, d = hypotf(x - M.x, z - M.z);
			if (d >= best || (hypotf(x - M.x - s * r, z - M.z - c * r) > r &&
			                  (!e || hypotf(x - M.x - s * 100.0f, z - M.z - c * 100.0f) > 1000.0f)) ||
			    !clear_line(M.x, M.z, x, z, M.y))
				continue;
			if (e) {
				float cx, cz, cr, top, bottom;
				enemy_hit_cylinder(e, &cx, &cz, &cr, &top, &bottom);
				y = top + 0.15f * (bottom - top);
			}
			best = d;
			yaw = wrap(atan2f(x - M.x, z - M.z) - M.yaw);
			pitch = atan2f(M.y - 800.0f - y, d);
		}
	static float pts[32][3];
	int n = M.sub != SUB_AFRAID && M.sub != SUB_TIRED && M.sub != SUB_HURT ? stagemdl_look_points(pts, 32, M.y) : 0;
	for (int i = 0; i < n; i++) {
		float x = pts[i][0], z = pts[i][2], d = hypotf(x - M.x, z - M.z);
		if (d >= best || d < 1.0f || (hypotf(x - M.x - s * r, z - M.z - c * r) > r &&
		                              hypotf(x - M.x - s * 100.0f, z - M.z - c * 100.0f) > 1000.0f) ||
		    !clear_line(M.x, M.z, x, z, M.y))
			continue;
		best = d;
		yaw = wrap(atan2f(x - M.x, z - M.z) - M.yaw);
		pitch = atan2f(M.y - 800.0f - pts[i][1], d);
	}
	yaw = yaw < -0.8f ? -0.8f : yaw > 0.8f ? 0.8f : yaw;
	pitch = pitch < -0.4f ? -0.4f : pitch > 0.5f ? 0.5f : pitch;
	float k = fminf(10.0f * 0.32345787f * dt, 1.0f);
	M.look[0] += (pitch - M.look[0]) * k;
	M.look[1] += (yaw - M.look[1]) * k;
}

static void hurt(int id, float ap, float dx, float dz);

void maria_update(const EnPlayer* p, float dt)
{
	M.updated++;
	if (!ev_flag(15) || !bgm_ready()) {
		M.here = M.waiting = M.with = false;
		return;
	}
	int room = bgm_room_id(ev_glb_crd(), p->x, p->z);
	if (!M.with) {
		// a stage program just made her come along (the PC creates her in the program): she
		// starts next to James
		M.with = true;
		M.place = true;
		M.room = M.room_prev = room;
	}
	if (M.place) {
		if (room != M.room)
			M.room_prev = M.room;
		M.room = room;
		M.place = !place(p);
	} else if (room != M.room) {
		M.room_prev = M.room, M.room = room;
	}
	if (M.put && load()) {
		float fy = M.put_at[1];
		if (s_col)
			col_floor(s_col, M.put_at[0], M.put_at[2], M.put_at[1], 3000.0f, &fy);
		stand_at(p, M.put_at[0], fy, M.put_at[2], M.put_at[3]);
		M.radius = RADIUS;
		M.wait_room = -1;
		M.here = true, M.waiting = M.put = M.place = false;
	}
	if (M.waiting && M.wait_room >= 0 && M.room == M.wait_room && p->x > -86700.0f) {
		M.waiting = false, M.here = true;   // 0x52ba80: active type 2 becomes 3
		fill_trail(p->x, p->z);
	}
	if (!M.here && !M.waiting)
		return;
	float dist = sqrtf((p->x - M.x) * (p->x - M.x) + (p->y - M.y) * (p->y - M.y) + (p->z - M.z) * (p->z - M.z));
	if (M.here)
		s_ending_dist = dist;
	// 0x529e70: someone's column pushed her while she stood: she steps with it
	if (M.main != MAIN_PUSHED) {
		float dx = M.x - M.ex, dz = M.z - M.ez;
		M.step = 0;
		if (M.speed == 0.0f && hypotf(dx, dz) > 0.1f) {
			M.step = fabsf(wrap(M.yaw - atan2f(dx, dz))) >= PI / 2.0f ? -1 : 1;
			M.flags |= F_STEP;
		}
	}
	if (bumped(p, dist, dt) && !M.hurt && !M.dead) {
		prog_score_bump();
		hurt(0, 0.0f, sinf(p->yaw), cosf(p->yaw));
	}
	if (!M.dead)
		M.hp = fminf(M.hp + dt, M.hp_max);    // 0x52d280: a point a second
	if (M.here)
		route(p, dt);
	else
		s_see = true, M.lost = false;
	M.invuln = fmaxf(M.invuln - dt, 0.0f);
	M.blend = fmaxf(M.blend - dt, 0.0f);
	int sub = M.sub;
	pick_main(dist);
	run_main(dist);
	run_sub(dist, dt);
	run_anim(sub);
	look_about(p, dt);
	step_anim(dt);
	sounds();
	M.ex = M.x, M.ez = M.z;
	s_draw_dt += dt;
}

// 0x52d280: a blow travelling (dx, dz) by the PC's attack id (James' up to 41, the enemies' from 42), 0 James
// running into her.
static void hurt(int id, float ap, float dx, float dz)
{
	M.hp -= ap;
	if (id)
		prog_score_maria_hurt(ap, id < 0x2a);    // 0x539820 from 0x52d3b2
	bool dead = id && (M.hp <= 0.0f || id == 1 || id == 2 || id == 4 || id == 6 || (id >= 0x13 && id <= 0x16) || id == 0x32 || id == 0x33);
	// 0x52c940: the motion; past the table's end the PC reads on into its first rows
	float way = wrap(atan2f(dx, dz) - M.yaw);
	int row = id >= 0x3a ? id - 0x39 : id == 0x39 ? 0x2b : id >= 0x35 ? 0x18 : id;
	int a = HURT[row < 0x35 ? row : 0][(dead ? 2 : 0) + (way >= -PI / 2.0f && way < PI / 2.0f)];
	M.hurt_anim = a ? a : HURT[0][way >= -PI / 2.0f && way < PI / 2.0f];
	M.hurt_dir = id ? way : M.hurt_anim == 20 ? PI : 0.0f;       // 0x52c750
	M.hurt = true;
	M.dead = dead;
	M.relax = 0;
	M.flags |= F_HURT;
	M.main = MAIN_HURT;
}

bool maria_hit(int id, float x, float z, float yaw, float reach, float arc, float ap)
{
	if (!M.here || M.hurt || M.dead || M.invuln > 0.0f)
		return false;
	float dx = M.x - x, dz = M.z - z;
	if (sqrtf(dx * dx + dz * dz) > reach + M.radius || fabsf(wrap(atan2f(dx, dz) - yaw)) > arc)
		return false;
	hurt(id, ap, dx, dz);
	return true;
}

// A blow of James' (0x52d280): his kicks and stomps (31..41) do nothing to her, his other blows but the bullets
// count for a tenth, and a bullet or a swing of the chainsaw or the great knife brings her down for good.
void maria_struck(int id, float ap, float dx, float dz)
{
	if (!M.here || M.dead || (id >= 0x1f && id <= 0x29))
		return;
	if (id > 7 && id < 0x1f)
		ap *= 0.1f;
	if (M.hurt)
		M.hp = fmaxf(M.hp - ap, 0.0f);       // while she reels it only costs her health
	else
		hurt(id, ap, dx, dz);
}

bool maria_present(void) { return M.here || M.waiting; }

bool maria_column(float* x, float* y, float* z, float* r)
{
	if (!M.here || maria_dead())
		return false;
	*x = M.x, *y = M.y, *z = M.z, *r = M.radius;
	return true;
}

void maria_pushed(float x, float z) { M.x = x, M.z = z; }

bool maria_target(const EnPlayer* james, EnPlayer* out)
{
	if (!M.here || M.dead)
		return false;
	*out = (EnPlayer){ M.x, M.y, M.z, M.yaw, false, true, james->stomping, true };
	return true;
}
float maria_distance(void) { return s_ending_dist; }
bool maria_dead(void) { return M.dead_over; }

void maria_event_tick(float dt)
{
	if (!M.here || M.hurt || !s_loaded)
		return;
	M.speed = 0.0f;
	if (M.sub != SUB_STAND) {
		M.was = M.sub, M.sub = SUB_STAND, M.main = MAIN_STAND, M.flags = SUB_FLAGS[SUB_STAND];
		M.relax = M.step = 0;
		set_anim(MA_STAND, 4.0f / 30.0f);
	}
	M.blend = fmaxf(M.blend - dt, 0.0f);
	step_anim(dt);
	s_draw_dt += dt;
}

void maria_draw(const Mat4* view)
{
	// Stage programs stop the world (enemy_update is not called) while they hold James, and the scenes
	// show their own Maria: from a scene until she is updated again she is left out. Before one (the
	// hospital's lift under way, its radio) she is there.
	static bool fresh, scene;
	fresh = M.updated != M.drawn;
	M.drawn = M.updated;
	scene = demo_scene_shown() || (scene && !fresh);
	if (scene || !maria_present() || !s_loaded)
		return;
	Mat4 model, mv;
	mat4_identity(&model);
	mat4_translate(&model, M.x, M.y, M.z);
	mat4_rotate_y(&model, M.yaw);
	mat4_mul(&mv, view, &model);
	gfx_modelview(&mv);
	const MarAnim* t = &TAB(M.anim);
	static ChrBlend blend;
	if (!s_posed) {
		memset(&blend, 0, sizeof blend);
		s_posed = true, M.anim_new = false;
	}
	if (M.anim_new)
		chr_blend_start(&blend, M.blend_len);
	M.anim_new = false;
	blend.loop_start = t->loop ? t->start : 0, blend.loop_end = t->loop ? t->end : 0;
	blend.upper_root = -1;
	blend.look_head = 9, blend.look_neck = 6, blend.neck_share = 0.2f;      // as the playable one's (main.c)
	blend.look_pitch = M.look[0], blend.look_yaw = M.look[1];
	chr_pose_blend(&s_chr, &s_anim, M.frame, &blend, s_draw_dt);
	s_draw_dt = 0.0f;
	float at[3] = { M.x, M.y, M.z };
	chrlight_at(at, false);
	shadow_cast(&s_chr, at, M.yaw);   // the port's own (see maria_load)
	chr_draw(&s_chr);
}

const char* maria_status(void)
{
	static char line[24];
	if (!maria_present())
		line[0] = 0;
	else
		snprintf(line, sizeof line, "M%d.%d/%.0f ", M.room, M.sub, M.hp);
	return line;
}
