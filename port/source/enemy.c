// Enemies: stage placement, the Lying Figure AI and drawing.
//
// The Lying Figure is kind 0x200 in the Enemy_List and uses chr/scu (the PC kind table at 0x88d408
// maps 0x200 to data/chr/scu/scu.mdl). Its control code is the PC port of the PS2 en_scu.c:
//   0x4c7070 enSCUCtrlMain        0x4c6f50 enSCUCtrlAutomatic   0x4c46c0 enSCUInitData
//   0x4c4b30 Wander  0x4c4f50 Precaution  0x4c5070 Chase  0x4c5230 Backward  0x4c5370 Ambush
//   0x4c5740 WaitCar 0x4c5800 Crawl       0x4c63f0 Attack 0x4c65d0 Damage    0x4c6840 Confuse
//   0x4c6900 Down    0x4a96c0 enDyingExec (en_common)
// Helpers come from en_common.c (0x4a5700..0x4aab00). Names follow the PS2 beta debug info; the
// PC addresses are given at each function. Things that need systems the port does not have yet
// (ambush tables, the waiting-for-car event, regeneration, path finding around furniture) are
// simplified and marked as such.
#include "chrlight.h"
#include "shadow.h"
#include "enemy.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "chr.h"
#include "combat.h"
#include "events.h"
#include "maria.h"
#include "prog.h"
#include "sfx.h"
#include "stream.h"
#include "bgm.h"
#include "perf.h"
#include "mist.h"
#include "gunsmoke.h"
#include "roomfx.h"
#include "shells.h"
#include "stagemdl.h"

#define PI 3.14159265f
#define MAX_LIST 512

typedef struct { s16 stage, kind, id; int x, y, z, rot, status, cond; } EnListEntry;

static EnListEntry s_list[MAX_LIST];
static int s_nlist;
static EnListEntry s_debug[4];            // debug.txt "enemy" lines
static FILE* s_log;
// How far James goes from a body he killed before it stops taking stomps (port-only, the stomp is
// offered within 600, so stepping round it to line one up keeps it)
#define CORPSE_LEAVE 1000.0f                        // debug.txt "enemylog 1": enemylog.txt on the memory card
static int s_ndebug;
static Enemy s_en[ENEMY_MAX];
static const Collision* s_col;
static u32 s_killed[MAX_LIST / 32];       // DAT_01f7d9e0: Enemy_List ids of dead enemies

_Static_assert(sizeof(u32) * (MAX_LIST / 32) == ENEMY_KILLED_BYTES, "killed bitfield size");
void enemy_killed_get(u8* out) { memcpy(out, s_killed, sizeof s_killed); }
void enemy_killed_set(const u8* in) { memcpy(s_killed, in, sizeof s_killed); }
static u8 s_regen[MAX_LIST];               // status + 1 a regenerated enemy comes back with (0: its own)
void enemy_killed_reset(void)
{
	memset(s_killed, 0, sizeof s_killed);
	memset(s_regen, 0, sizeof s_regen);
}
static int s_diff = 2;                    // gActionDifficulty (0 beginner .. 3 hard, 4 unused)
static char s_pack[64];
static float s_px, s_pz;                  // James this frame, for body separation
// The characters' push (enemy_push_apart): each enemy before this frame's move (enemy_update), and
// James after last frame's push
static float s_was[ENEMY_MAX][2], s_jwas[2];
static bool s_was_ok[ENEMY_MAX], s_jwas_ok;

// Models by chr folder, loaded the first time a room needs them and kept until enemy_exit.
enum { MDL_SCU, MDL_MKN, MDL_NSE, MDL_XOO, MDL_TYU, MDL_RED, MDL_PAP, MDL_ONI, MDL_BOS, MDL_ARM, MDL_EDI, MDL_IKE,
       MDL_TY2, MDL_TY3, MDL_COUNT };
static const char* const MODEL_NAME[MDL_COUNT] = { "scu", "mkn", "nse", "xoo", "tyu", "red", "pap", "oni", "bos", "arm", "edi", "ike",
                                                   "item", "item" };
// File names inside the folder when they differ from it (Eddie's gameplay model is lll_edi).
// The creeper nests are props in chr/item (ty2, ty3) without an animation.
static const char* const MODEL_FILE[MDL_COUNT] = { [MDL_EDI] = "lll_edi", [MDL_TY2] = "ty2", [MDL_TY3] = "ty3" };
static int s_stage = -1;                  // stage of the loaded room (scripted enemies)
static bool load_model(int m);
static void scu_init(Enemy* e, int status);
static void edi_init(Enemy* e, int status);
static void edi_update(Enemy* e, const EnPlayer* p, float dt);
static void ike_init(Enemy* e, int status);
static void ike_update(Enemy* e, const EnPlayer* p, float dt);
static struct {
	Character chr;
	Anim anim;
	bool loaded, tried;
} s_mdl[MDL_COUNT];

// Communication queue (EnCOMMUNICATION, 0x4a7e60 add / 0x4a7f20 find): a chasing enemy calls
// the others to the player's position.
typedef struct { float x, z, radius, time; int kind; } Comm;   // time in PC frames (0x4a88e0 takes 1 a frame)
static Comm s_comm[8];

// ---------------------------------------------------------------- game random numbers

static u32 s_seed = 0x2f1a;

// 0x448830: LCG, uniform 0..1
static float rnd(void)
{
	s_seed = (s_seed * 0xc1c64e6du + 0x3039) & 0x7fffffff;
	return (float)s_seed * (1.0f / 2147483648.0f);
}

// 0x448910: magnitude in (0, |a|], biased toward small values by b; random sign when a < 0.
static float rnd_signed(float a, float b)
{
	float s = a;
	if (a < 0.0f) {
		s_seed = (s_seed * 0xc1c64e6du + 0x3039) & 0x7fffffff;
		if (s_seed & 0x1000)
			s = -a;
	}
	float r = rnd();
	return ((b + 1.0f) * b / (r + b) - b) * s;
}

// ---------------------------------------------------------------- the PC's frame
//
// The PC runs the enemy code once a frame at its fixed 30 frames a second (the Enhanced Edition's
// 60 fps mode is an addition, with fixes of its own). Its timers count the frame's 60 Hz ticks
// (enReduceTimer 0x4a6be0 takes DAT_00935954, which 0x447960 sets from the refreshes the frame
// took, 2 at 30 fps) and its turns and moves go by gFrametime (0x935948, ticks / 60), so those follow
// real time. What the code does once a call, a chance rolled (enSCUCtrlWander's 0.002), a count
// (the idle noise's 300 in 0x4c4350, the communication queue's in 0x4a88e0) or a step (the size's
// 25 and the hit-back's halving in 0x4a9e60), happens 30 times a second there. pc_frames() is how
// many PC frames this frame stands for: at 60 fps such a chance is rolled with half the odds.
static float pc_frames(float dt) { return dt * 30.0f; }
static bool chance(float p, float dt) { return rnd() < p * pc_frames(dt); }
static int ticks60(float dt) { return (int)(dt * 60.0f + 0.5f); }   // DAT_00935954
static float s_dt;                        // this frame's step, for the helpers without one (steer)

// ---------------------------------------------------------------- angles

static float wrap(float a)
{
	while (a > PI) a -= 2.0f * PI;
	while (a < -PI) a += 2.0f * PI;
	return a;
}

// 0x407bc0: move angle *a toward target by at most step.
static void approach_angle(float* a, float target, float step)
{
	float d = wrap(target - *a);
	if (d > step) d = step;
	if (d < -step) d = -step;
	*a = wrap(*a + d);
}

static float dir_to(float fx, float fz, float tx, float tz)
{
	return atan2f(tx - fx, tz - fz);       // 0x448460: atan2(x, z), forward = (sin, cos)
}

// ---------------------------------------------------------------- animation (EnSCUAnime 0x893130)

typedef struct { u16 start, end; u8 loop; s16 speed; } ScuAnim;

// EnSCUAnime[i] gives an anime id 5001.. which indexes scu_anim (_AnimeInfo, live copy at
// 0x6e1554, used by shCharacterEnemySCUAnimeSetP 0x53de20). Frames are in scu.anm. Speed 2048 is
// the normal 30 frames per second.
static const ScuAnim SCU_ANIM[33] = {
	{ 15, 45, 0, 2048 },   //  0 5002 walk (no loop)
	{ 15, 45, 1, 2048 },   //  1 5002 walk
	{ 0, 14, 1, 2048 },    //  2 5001 stand
	{ 77, 100, 0, 2048 },  //  3 5005 attack: spits acid from the torso opening
	{ 77, 100, 0, 2048 },  //  4 5006 attack (same frames)
	{ 101, 120, 0, 2048 }, //  5 5007 flinch
	{ 121, 153, 0, 2048 }, //  6 5008 flinch front
	{ 154, 183, 0, 2048 }, //  7 5009 flinch back
	{ 184, 203, 0, 2048 }, //  8 5010 flinch, hit from the left
	{ 204, 224, 0, 2048 }, //  9 5011 flinch, hit from the right
	{ 225, 243, 0, 2048 }, // 10 5012 flinch, blow from above
	{ 244, 277, 0, 2048 }, // 11 5013 stagger
	{ 278, 314, 0, 2048 }, // 12 5014 stagger
	{ 101, 120, 0, 2048 }, // 13 5007 flinch
	{ 315, 337, 0, 2048 }, // 14 5015 knocked down
	{ 338, 352, 0, 2048 }, // 15 5016 knocked down onto the back (ends face up)
	{ 353, 368, 0, 2048 }, // 16 5017 knocked down forward
	{ 369, 397, 0, 2048 }, // 17 5018 knocked down, from the left
	{ 398, 426, 0, 2048 }, // 18 5019 knocked down, from the right
	{ 427, 441, 0, 1700 }, // 19 5020 knocked down, blow from above
	{ 442, 470, 0, 2048 }, // 20 5021 knocked down
	{ 471, 500, 0, 2048 }, // 21 5022 knocked down
	{ 537, 583, 0, 2048 }, // 22 5024 gets up (lying face down)
	{ 501, 536, 0, 2048 }, // 23 5023 gets up (lying face up)
	{ 675, 689, 1, 2048 }, // 24 5028 writhes on the floor, face down
	{ 660, 674, 1, 2048 }, // 25 5027 writhes on the floor, face up
	{ 367, 367, 0, 0 },    // 26 5033 lies still, face down
	{ 351, 351, 0, 0 },    // 27 5032 lies still, face up
	{ 46, 62, 1, 2048 },   // 28 5003 crawls
	{ 63, 76, 0, 2048 },   // 29 5004 drops from standing to crawling
	{ 714, 715, 0, 2048 }, // 30 5031 event pose
	{ 718, 778, 1, 2048 }, // 31 5035 event loop
	{ 716, 717, 0, 2048 }, // 32 5034 event pose
};
// EnMKNAnime (0x893070) and mkn_anim (0x6b1f9c, ids 5101..5134) for the Mannequin, frames in mkn.anm.
static const ScuAnim MKN_ANIM[32] = {
	{ 0, 23, 0, 2048 },    //  0 5101 stand (once)
	{ 24, 54, 1, 2048 },   //  1 5102 walk
	{ 0, 23, 1, 2048 },    //  2 5101 stand
	{ 55, 89, 0, 2048 },   //  3 5103 attack: swings an arm stump
	{ 90, 124, 0, 2048 },  //  4 5104 attack: kicks
	{ 125, 142, 0, 2048 }, //  5 5105 flinch
	{ 143, 167, 0, 2048 }, //  6 5106
	{ 168, 192, 0, 2048 }, //  7 5107
	{ 193, 212, 0, 2048 }, //  8 5108 flinch, from the left
	{ 213, 232, 0, 2048 }, //  9 5109 flinch, from the right
	{ 233, 259, 0, 2048 }, // 10 5110 flinch, from above
	{ 260, 291, 0, 2048 }, // 11 5111
	{ 292, 323, 0, 2048 }, // 12 5112
	{ 125, 142, 0, 2048 }, // 13 5105
	{ 324, 339, 0, 1500 }, // 14 5113 knocked down
	{ 340, 356, 0, 1500 }, // 15 5114 knocked down onto the back
	{ 357, 372, 0, 1500 }, // 16 5115
	{ 373, 402, 0, 1800 }, // 17 5116 knocked down, from the left
	{ 403, 432, 0, 1800 }, // 18 5117 knocked down, from the right
	{ 433, 442, 0, 1600 }, // 19 5118 knocked down, from above
	{ 443, 454, 0, 2048 }, // 20 5119
	{ 455, 470, 0, 2048 }, // 21 5120
	{ 515, 564, 0, 2048 }, // 22 5122 gets up (face down)
	{ 471, 514, 0, 2048 }, // 23 5121 gets up (face up)
	{ 662, 677, 1, 2048 }, // 24 5126 writhes, face down
	{ 646, 661, 1, 2048 }, // 25 5125 writhes, face up
	{ 371, 371, 0, 0 },    // 26 5134 lies still, face down
	{ 355, 355, 0, 0 },    // 27 5133 lies still, face up
	{ 694, 708, 0, 2048 }, // 28 5129 drops from above
	{ 709, 715, 0, 2048 }, // 29 5130 lands
	{ 716, 717, 0, 2048 }, // 30 5131 event pose
	{ 718, 719, 0, 2048 }, // 31 5132 event pose
};

// EnNSEAnime (0x892da8) and the nurse's _AnimeInfo (0x6ea24c, ids 5501..5526; anime set 0x541770),
// frames in nse.anm.
static const ScuAnim NSE_ANIM[28] = {
	{ 0, 16, 0, 2048 },    //  0 5501 stand (once)
	{ 17, 50, 1, 2048 },   //  1 5502 walk, dragging a leg
	{ 0, 16, 1, 2048 },    //  2 5501 stand
	{ 51, 82, 0, 2048 },   //  3 5503 attack: swings the pipe (attack 46)
	{ 83, 116, 0, 2048 },  //  4 5504 attack: lunging blow (attack 47)
	{ 117, 135, 0, 2048 }, //  5 5505 flinch
	{ 136, 168, 0, 2048 }, //  6 5506 flinch front
	{ 169, 204, 0, 2048 }, //  7 5507 flinch back
	{ 205, 228, 0, 2048 }, //  8 5508 flinch, from the left
	{ 229, 252, 0, 2048 }, //  9 5509 flinch, from the right
	{ 253, 277, 0, 2048 }, // 10 5510 flinch, from above
	{ 278, 310, 0, 2048 }, // 11 5511 stagger back
	{ 311, 346, 0, 2048 }, // 12 5512 stagger forward
	{ 117, 135, 0, 2048 }, // 13 5505
	{ 347, 367, 0, 2048 }, // 14 5513 knocked down
	{ 368, 396, 0, 2048 }, // 15 5514 knocked down onto the back
	{ 397, 419, 0, 2048 }, // 16 5515
	{ 420, 450, 0, 2048 }, // 17 5516 knocked down, from the left
	{ 451, 481, 0, 2048 }, // 18 5517 knocked down, from the right
	{ 482, 498, 0, 2048 }, // 19 5518 knocked down, from above
	{ 499, 528, 0, 2048 }, // 20 5519
	{ 529, 557, 0, 2048 }, // 21 5520
	{ 593, 631, 0, 2048 }, // 22 5522 gets up (face down)
	{ 558, 592, 0, 2048 }, // 23 5521 gets up (face up)
	{ 643, 657, 1, 2048 }, // 24 5524 writhes, face down
	{ 632, 642, 1, 2048 }, // 25 5523 writhes, face up
	{ 418, 418, 0, 0 },    // 26 5526 lies still, face down
	{ 395, 395, 0, 0 },    // 27 5525 lies still, face up
};

// Creeper (EnTYUAnime 0x6eaea4): 5201 lies still (one frame), 5202 scuttles.
static const ScuAnim TYU_ANIM[2] = {
	{ 0, 0, 0, 0 },
	{ 0, 7, 1, 2048 },
};

// Pyramid Head (EnREDAnime 0x892fa0, {id, loop} per anime; the ids index red_anim at 0x6dfc70).
static const ScuAnim RED_ANIM[11] = {
	{ 0, 0, 1, 2048 },       // 0 5301 stands
	{ 0, 29, 1, 1280 },      // 1 5302 walks
	{ 306, 323, 1, 2048 },   // 2 5310 idle loop
	{ 30, 96, 0, 2048 },     // 3 5303 swing (attack 50)
	{ 97, 216, 0, 2048 },    // 4 5304 the long great knife swing (attack 51)
	{ 217, 244, 0, 2048 },   // 5 5305 short swing to the side (attack 52)
	{ 245, 255, 0, 2048 },   // 6 5306 shove (attack 53)
	{ 256, 270, 0, 1024 },   // 7 5307 lifts James
	{ 271, 294, 1, 2048 },   // 8 5308 holds him (attack 54)
	{ 295, 305, 0, 2048 },   // 9 5309 lets go
	{ 324, 372, 1, 2048 },   // 10 5311 idle behind the bars
};

static const ScuAnim PAP_ANIM[33], ONI_ANIM[16], BOS_ANIM[10], ARM_ANIM[14], EDI_ANIM[22], IKE_ANIM[21];

static const ScuAnim* anim_tab(const Enemy* e)
{
	switch (e->kind) {
	case EN_KIND_PAP: return PAP_ANIM;
	case EN_KIND_EDI: return EDI_ANIM;
	case EN_KIND_IKE: return IKE_ANIM;
	case EN_KIND_ONI: return ONI_ANIM;
	case EN_KIND_BOS: return BOS_ANIM;
	case EN_KIND_ARM: return ARM_ANIM;
	case EN_KIND_RED: return RED_ANIM;
	case EN_KIND_MKN: return MKN_ANIM;
	case EN_KIND_NSE: return NSE_ANIM;
	case EN_KIND_TYU: return TYU_ANIM;
	default: return SCU_ANIM;
	}
}

enum {
	A_WALK = 1, A_STAND = 2, A_ATTACK = 3, A_DOWN0 = 14, A_GETUP = 22, A_WRITHE = 24, A_LIE = 26,
	A_CRAWL = 28, A_TO_CRAWL = 29
};

// Root motion of the walk (planted foot, skeleton pair 20/21 at 0x892770; measured from scu.anm):
// units per animation frame.
#define SCU_WALK_STRIDE 13.4f
#define MKN_WALK_STRIDE 19.2f      // skeleton pair 15/16 (0x892778), measured from mkn.anm

// enAnimeSet 0x4a9920 (or a resume when the anime is already playing, 0x4a7b80). It sets the anime
// through the kind's setter (0x892740, the Lying Figure's 0x53de20) into 0x538920 with mode 4, an
// 8-frame crossfade from the pose shown (as James' clips, move.c), or mode 2, a cut: while the
// enemy is younger than 10 anime steps (+0xb), or with the +0x10 bit 0x8000 set, which the Lying
// Figure's crawl (0x4c4620, enSCUCtrlCrawl) and the mannequin's drop (0x4c1cd0, 0x4c20f0) set round
// anime 0x1c, Pyramid Head's lift (0x4c00a0, anime 7), Mary's grab (0x4b5190) and the Flesh Lip's (0x4b9460) set.
static void anim_set(Enemy* e, int a)
{
	// 0x4a9920 always starts the anime over; the port keeps one that is playing (callers ask again
	// each frame), but one that has played out starts again, as a second spit or swing does
	const ScuAnim* ta = &anim_tab(e)[a];
	if (e->anim == a && e->anim_end && !ta->loop && ta->end > ta->start)
		e->anim = -1;
	if (e->anim != a) {
		e->anim = a;
		e->frame = anim_tab(e)[a].start;
		e->anim_new = true;
		e->anim_cut = e->anim_age < 10.0f / 30.0f ||
		              (a == 0x1c && (e->kind == EN_KIND_SCU || e->kind == EN_KIND_MKN)) ||
		              (a == 7 && e->kind == EN_KIND_RED);
		// 0x538920 mode 4: the crossfade's 8 refreshes (4 of the PC's frames) stand on the new clip's
		// first frame (0x551820 states 4 and 3); only then does it play
		// Not the Mandarin: its clips take their 17 frames each in the running original (sh2-nx), the
		// nurse's 32-frame swing 36
		e->hold = e->anim_cut || e->kind == EN_KIND_ARM ? 0.0f : 4.0f / 30.0f;
	}
	e->rate = 1.0f;
	e->loops = 0;
	e->loop_limit = 0;
	e->anim_end = false;
}

// 0x4c42c0 (Mannequin 0x4c1400): the stand loop plays n / 2 times, n = 6 - 0.2 x level +- up to 2,
// before it counts as ended (0x4a7c50 sets the length, +0x18); the nurse's 0x4ba000 takes
// 8 - 0.4 x level. It plays on from where it is; the port also started it at a random frame and
// gave the nurse the figure's n until 2026-10-31, which cut each wait by half a loop on average,
// so one that hesitated struck again sooner.
static void anim_random_loops(Enemy* e)
{
	float n = (e->kind == EN_KIND_NSE ? 8.0f - s_diff * 0.4f : 6.0f - s_diff * 0.2f) + rnd_signed(-2.0f, 0.5f);
	e->loop_limit = (int)(n * 0.5f + 0.5f);
	if (e->loop_limit < 1) e->loop_limit = 1;
}

// 0x4a77a0 (enAnimeExec) reduced to frame stepping; returns the animation frames advanced.
static float anim_step(Enemy* e, float dt)
{
	if (e->anim_age < 1.0f)
		e->anim_age += dt;               // the +0xb count, up to 10
	const ScuAnim* t = &anim_tab(e)[e->anim];
	float len = (float)(t->end - t->start + 1);
	float adv = dt * 30.0f * (t->speed / 2048.0f) * e->rate;
	if (e->anim_end || t->speed == 0) {
		if (t->speed == 0)
			e->anim_end = true;
		return 0.0f;
	}
	if (e->hold > 0.0f) {
		e->hold -= dt;
		return 0.0f;
	}
	e->frame += adv;
	if (t->loop) {
		while (e->frame >= t->end + 1.0f) { e->frame -= len; e->loops++; }
		while (e->frame < t->start) { e->frame += len; e->loops++; }
		if (e->loop_limit && e->loops >= e->loop_limit)
			e->anim_end = true;
	} else if (e->frame >= t->end) {
		e->frame = t->end;
		e->anim_end = true;
	} else if (e->frame < t->start) {
		e->frame = t->start;
		e->anim_end = true;
	}
	return adv;
}

// ---------------------------------------------------------------- en_common helpers

static float hp_rate(const Enemy* e) { return e->hp_max > 0.0f ? e->hp / e->hp_max * 100.0f : 0.0f; }

// enSetSize 0x4a5ec0 / enSetNewSize 0x4a5f10 (eased by enMoveExec)
static void set_size(Enemy* e, float size, float tall, bool now)
{
	e->new_size = size;
	e->new_tall = tall;
	if (now) {
		e->size = size;
		e->tall = tall;
	}
}
static void size_upright(Enemy* e, bool now) { set_size(e, 150.0f, 800.0f, now); }
// Lying: 225 wide outside the special areas (0x4c5740), 200 tall.
static void size_lying(Enemy* e, bool now) { set_size(e, 225.0f, 200.0f, now); }

static int glb_set(void);

// enSetHP 0x4a5b50. For the Lying Figure, the Mannequin and the nurses (EnLOCAL kinds 1, 2 and 6)
// the buildings past the apartments ask more (0x4a5860's set: 2 health x1.5; 3 health x1.5 and
// endurance x1.2; 4 and 5 health x2 and endurance x1.5); these and the Mandarin (kind 10) get a
// random spread on both values, health x(1 + r) with |r| <= 0.5 and endurance with |r| <= 0.3, a
// cut turned into twice the gain half the time above easy. The creepers and the other kinds take
// the values as given. Until 2026-10-31 the port spread every kind and scaled no building.
static void set_hp(Enemy* e, float hp, float endurance)
{
	bool common = e->kind == EN_KIND_SCU || e->kind == EN_KIND_MKN || e->kind == EN_KIND_NSE;
	if (common) {
		switch (glb_set()) {
		case 2: hp *= 1.5f; break;
		case 3: hp *= 1.5f; endurance *= 1.2f; break;
		case 4: case 5: hp *= 2.0f; endurance *= 1.5f; break;
		default: break;
		}
	}
	if (common || e->kind == EN_KIND_ARM) {
		float r = rnd_signed(-0.5f, 1.0f);
		if (r < 0.0f && s_diff > 1 && (rnd() < 0.5f))
			r *= -2.0f;
		hp *= r + 1.0f;
		r = rnd_signed(-0.3f, 1.0f);
		if (r < 0.0f && s_diff > 1 && (rnd() < 0.5f))
			r *= -2.0f;
		endurance *= r + 1.0f;
	}
	e->hp = e->hp_max = hp;
	e->endurance = e->endurance_max = endurance;
	e->damage = 0.0f;
}

// enReduceHP 0x4a5cd0: applies the pending damage, returns the endurance left.
static float reduce_hp(Enemy* e)
{
	e->hp -= e->damage;
	if (e->hp < 0.0f) e->hp = 0.0f;
	e->endurance -= e->damage;
	if (e->endurance < 0.0f) e->endurance = 0.0f;
	e->damage = 0.0f;
	return e->endurance;
}

// enAddHP 0x4a5d40
static void add_hp(Enemy* e, float n)
{
	e->hp += n;
	if (e->hp > e->hp_max) e->hp = e->hp_max;
	e->endurance = e->endurance_max < e->hp ? e->endurance_max : e->hp;
}

static bool is_dead(const Enemy* e) { return e->hp <= 0.0f; }     // 0x4a5e70

// The Hyper Spray (attacks 8 and 9) works by the rank of the last game cleared (0x539dd0): -1 up to 20
// points, 0 below 80, 1 below 100, 2 from 100. Most states ask 0x4a6320, which takes 1 for 0.
static int s_spray;                                                // 0x1dbeb89
void enemy_set_spray(int level) { s_spray = level < -1 ? -1 : level > 2 ? 2 : level; }
static int spray_level(void) { return s_spray == 1 ? 0 : s_spray; }                          // 0x4a6320
static bool sprayed(const Enemy* e) { return e->last_atk == 8 || e->last_atk == 9; }         // 0x4a5e20

// enCheckDamage 0x4a8d80: a hit is pending. Hits are ignored while getting up (0x148 bit 0x40).
static bool invuln_flag(const Enemy* e) { return (e->flags & 0x10000) != 0; }
static bool check_damage(Enemy* e)
{
	if (e->damage == 0.0f)
		return false;
	if (invuln_flag(e)) {
		e->damage = 0.0f;
		e->shock = 0.0f;
		return false;
	}
	return true;
}
static void reset_damage(Enemy* e) { e->damage = 0.0f; e->shock = 0.0f; }   // 0x4a5e40

// 0x4a8e70: the hit pushes the enemy back (decays by half every 1/60 s in enMoveExec).
static void set_hitback(Enemy* e)
{
	e->hb = e->shock * 2.0f;
	e->shock = 0.0f;
}

// enSetTimer 0x4a6ba0 / enReduceTimer 0x4a6be0 (60 Hz ticks; bit 0x2000 marks each new second)
static void set_timer(Enemy* e, int t)
{
	e->timer = t - 1 < 0 ? 0 : t - 1;
	e->flags &= ~0x2000u;
}
static int reduce_timer(Enemy* e, int ticks)
{
	int old = e->timer;
	e->timer -= ticks;
	if (e->timer < 0) e->timer = 0;
	if (e->timer / 60 < old / 60) e->flags |= 0x2000;
	else e->flags &= ~0x2000u;
	return e->timer;
}

// Endurance recovery 0x4c3e30 (en_scu): {0,10,30,60,100} per second by difficulty.
static void recover_endurance(Enemy* e, float dt)
{
	static const float rate[5] = { 0, 10, 30, 60, 100 };
	float v = e->endurance + dt * rate[s_diff];
	if (v > e->endurance_max) v = e->endurance_max;
	if (v > e->hp) v = e->hp;
	e->endurance = v;
}

// 0x4a8ff0: while James strikes at an enemy that is within 200 of him, it is kept in front of him, for a second at
// the most, so that his blows meet it. True while it is held there.
static bool kept_before(Enemy* e, const EnPlayer* p, float dt)
{
	CombatLegs l;
	combat_legs(&l);
	int ticks = (int)(dt * 60.0f + 0.5f);
	float d = hypotf(p->x - e->x, p->z - e->z);
	if (!l.attacking || combat_target() != e || d > 200.0f) {
		e->front_t = 0;
		return false;
	}
	bool on = e->front_t > 0;
	e->front_t += ticks;
	if (!on) {
		if (e->front_t >= 1)
			e->front_d = d;
		return false;
	}
	if (e->front_t > 60) {
		e->front_t = -10;
		return false;
	}
	e->front_d = fminf(e->front_d, d);
	float dx = p->x + sinf(p->yaw) * e->front_d - e->x, dz = p->z + cosf(p->yaw) * e->front_d - e->z;
	float len = hypotf(dx, dz), step = 500.0f * dt, k = len > step ? step / len : 1.0f;
	e->x += dx * k, e->z += dz * k;
	e->vx = e->vz = 0.0f;
	return true;
}

// ---------------------------------------------------------------- en_scu parameter tables

// 0x4c3ea0: walk anime speed. Light condition index DAT_01f7fa24: 0 lit place, 1/2 dark with the
// flashlight on, 3 dark with it off. The apartments are dark places.
// DAT_01f7fa24, the row of the sight tables, as 0x4a88e0 sets it each frame: 0 where the place is
// lit (0x47b1f0: gFlashlightAvailable 1), 3 in the dark with the flashlight off, and with it on 1 in
// the open areas (0x494d80: the stage's glb_crd, +0x24, 1..4 or 17), else 2. 0x4a5a60 makes it 2 in
// glb 13 and 16 (the hotel's otherworld, Born From a Wish), and in rooms 0x89, 0x8f, 0x90 and 0xa2
// outside glb 1..8, 14, 15 and 17. The port took the stage number for the glb until 2026-11-23, so the
// town's figures played by the buildings' rows.
static bool s_dark;
void enemy_set_dark(bool dark) { s_dark = dark; }

// 0x494d80(0): one of the open areas
static bool town_stage(void)
{
	int g = ev_glb_crd();
	return (g >= 1 && g <= 4) || g == 17;
}

static int light_index(const EnPlayer* p)
{
	int g = ev_glb_crd();
	switch (g) {
	case 13: case 16:
		return 2;
	case 1: case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 14: case 15: case 17:
		break;
	default: {
		int room = bgm_room_id(g, p->x, p->z);
		if (room == 0x89 || room == 0x8f || room == 0x90 || room == 0xa2)
			return 2;
	}
	}
	if (!s_dark)
		return 0;
	if (!p->light)
		return 3;
	return town_stage() ? 1 : 2;
}

static float walk_rate(const Enemy* e, const EnPlayer* p)
{
	static const float t[5] = { 0.7f, 0.8f, 1.0f, 1.2f, 1.5f };
	float r = t[s_diff] * (hp_rate(e) * 0.004f + 0.6f);
	int li = light_index(p);
	if (li <= 1 && s_diff >= 2) r *= 1.2f;
	else if (li == 3 && s_diff <= 2) r *= 0.8f;
	return r;
}

// 0x4c3f30: crawl anime speed; the crawl velocity is that rate * 1500 units/s.
static float crawl_rate(const Enemy* e)
{
	static const float t[5] = { 1.5f, 1.7f, 2.0f, 2.0f, 2.0f };
	float r = t[s_diff] * (hp_rate(e) * 0.0025f + 0.75f);
	if (e->type & 0x20) r *= 0.4f;
	return r;
}

// 0x4c3fb0: reach of the acid (EnSCU sight table attack range 0, rewritten before each check).
static float attack_range(const EnPlayer* p)
{
	static const float t[5] = { 750, 900, 1200, 1500, 1500 };
	float r = t[s_diff];
	int li = light_index(p);
	if (li < 2) r *= 1.5f;
	else if (li == 3) r *= 0.8f;
	return r;
}

// 0x4a6340: James has nothing to shoot with: no handgun rounds or bullets (items 4, 5), and no
// shotgun (6, 7) or rifle (8, 9) rounds for one he owns
static bool james_out_of_rounds(void)
{
	return ev_item_count(4) == 0 && ev_item_count(5) == 0 &&
	       (!combat_owns_item(6) || (ev_item_count(6) == 0 && ev_item_count(7) == 0)) &&
	       (!combat_owns_item(8) || (ev_item_count(8) == 0 && ev_item_count(9) == 0));
}

// 0x4c4010: chance to spit when in range. In the town (except the first monster, type 0x40) and for
// status 6 it always spits; below hard it spits a fifth as often at a James with no rounds, which is
// the whole time he has only the plank. The port rolled the table alone until 2026-10-31, so on
// normal a figure spat at a James with the plank in 70 % of its tries, not 14 %.
static float attack_probability(const Enemy* e)
{
	static const float t[5] = { 0.5f, 0.5f, 0.7f, 0.8f, 1.0f };
	if ((town_stage() && e->type != 0x40) || e->status == 6)
		return 1.0f;
	if (s_diff < 3 && james_out_of_rounds())
		return t[s_diff] * 0.2f;
	return t[s_diff];
}

static float repeat_probability(void)     // 0x4c40a0
{
	static const float t[5] = { 0.0f, 0.0f, 0.2f, 0.5f, 0.99f };
	return t[s_diff];
}

static float attack_anim_rate(const Enemy* e)   // 0x4c40e0
{
	static const float t[5] = { 0.5f, 0.5f, 0.6f, 0.8f, 1.0f };
	return t[s_diff] * (hp_rate(e) * 0.0025f + 0.75f);
}

static float turn_rate(void)               // 0x4c4140: radians per 1/60 s
{
	static const float t[5] = { 0.5f, 0.7f, 1.0f, 1.2f, 1.5f };
	return t[s_diff] * 0.05235988f;
}

static float aim_rate(void)                // 0x4c4190: turning while spitting, by 1/60 s
{
	static const float town[5] = { 0.0f, 0.1f, 0.3f, 0.7f, 1.0f }, t[5] = { 0.0f, 0.0f, 0.1f, 0.5f, 1.0f };
	return (town_stage() ? town : t)[s_diff] * 0.05235988f;
}

// 0x4c4220 (Lying Figure) / 0x4c13a0 (Mannequin): ticks lying before getting up.
static int down_time(const Enemy* e)
{
	static const s16 scu[5] = { 900, 400, 300, 240, 180 };
	static const s16 mkn[5] = { 900, 500, 400, 300, 240 };
	static const s16 nse[5] = { 600, 480, 360, 300, 240 };      // 0x4b9fa0
	return e->kind == EN_KIND_MKN ? mkn[s_diff] : e->kind == EN_KIND_NSE ? nse[s_diff] : scu[s_diff];
}

static float stay_down_probability(void) { return 0.8f; }   // 0x4c4280

// EnSCU sight table at 0x8931b8: sight distance by light index, view half angle, hearing range by
// difficulty, attack range / angle pairs (range 0 is replaced by attack_range()).
static const float SIGHT_DIST[4] = { 5000, 4000, 4000, 750 };
static const float VIEW_ANGLE = 1.2217305f;
static const float HEAR_DIST[5] = { 0, 750, 1000, 1500, 1500 };
static const float ATTACK_ANGLE = 0.0872665f;
// EnMKN sight table at 0x8930f0 (same layout).
static const float MKN_SIGHT_DIST[4] = { 5000, 3000, 3000, 900 };
static const float MKN_VIEW_ANGLE = 1.0471976f;
static const float MKN_ATTACK_RANGE = 1100.0f;
static const float MKN_ATTACK_ANGLE = 0.2617994f;

// 0x448230: a point is in the picture (the last one drawn).
static Mat4 s_scr_proj, s_scr_view;
static bool s_scr_ok;
static bool on_screen(float x, float y, float z)
{
	if (!s_scr_ok)
		return true;
	float v[4] = { x, y, z, 1.0f }, c[4];
	for (int m = 0; m < 2; m++) {
		const Vec4* r = m ? s_scr_proj.r : s_scr_view.r;
		for (int i = 0; i < 4; i++)
			c[i] = r[i].x * v[0] + r[i].y * v[1] + r[i].z * v[2] + r[i].w * v[3];
		memcpy(v, c, sizeof v);
	}
	return c[3] > 0.0f && fabsf(c[0]) <= c[3] && fabsf(c[1]) <= c[3];
}

// ---------------------------------------------------------------- senses

// 0x4a70c0: clear of the room's walls and (0x524cb0) of the other live enemies' columns.
static bool line_of_sight(const Enemy* e, const EnPlayer* p)
{
	float vx = p->x - e->x, vz = p->z - e->z, l2 = vx * vx + vz * vz;
	for (int i = 0; i < ENEMY_MAX && l2 > 1.0f; i++) {
		const Enemy* o = &s_en[i];
		if (o == e || !o->used || o->kind == EN_KIND_ARM || o->kind == EN_KIND_IKE || o->kind == EN_KIND_NEST ||
		    o->y - o->tall > e->y - 500.0f || o->y < e->y - 500.0f || !enemy_alive(o))
			continue;
		float t = ((o->x - e->x) * vx + (o->z - e->z) * vz) / l2;
		if (t <= 0.0f || t >= 1.0f)
			continue;
		float dx = e->x + vx * t - o->x, dz = e->z + vz * t - o->z, r = o->size * 0.8f;
		if (dx * dx + dz * dz < r * r)
			return false;
	}
	if (!s_col)
		return true;
	float cx = p->x, cz = p->z;
	col_clamp_ray(s_col, e->x, e->z, &cx, &cz, e->y - 500.0f);
	float dx = cx - p->x, dz = cz - p->z;
	return dx * dx + dz * dz < 40.0f * 40.0f;
}

// The flashlight on the enemy (0x542cd0): within a sphere ahead of the lamp, half the record's light start
// (1500) ahead and that times the sine of its half angle (0.785) wide.
static bool lit_by_player(const Enemy* e, const EnPlayer* p)
{
	if (!p->light)
		return false;
	float dx = e->x - p->x - sinf(p->yaw) * 750.0f, dz = e->z - p->z - cosf(p->yaw) * 750.0f;
	float dy = e->y - p->y;
	return dx * dx + dy * dy + dz * dz < 530.0f * 530.0f;
}

// 0x4a9aa0 with the EnSCU table: 0 nothing, 1 sees James, 2 feels him near, 3 James in spitting
// range and straight ahead. The alert value (+0x98) builds up while lit and fades otherwise.
static int sight_check(Enemy* e, const EnPlayer* p, float dt)
{
	if (!p->alive)
		return 0;
	bool los = line_of_sight(e, p);
	float d = e->p_dist;
	float ang = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw));
	int res = 1;
	bool lit = lit_by_player(e, p);
	bool mkn = e->kind == EN_KIND_MKN, nse = e->kind == EN_KIND_NSE;
	// EnNSE sight table at 0x892e18: sight 4000 / 4000 / 3000 / 1000, 80 degrees, hearing
	// {500, 750, 1200, 1500, 1500}, attack 1500 within 5 degrees or 900 within 30
	static const float NSE_SEE[4] = { 4000, 4000, 3000, 1000 }, NSE_HEAR[5] = { 500, 750, 1200, 1500, 1500 };
	float see = nse ? NSE_SEE[light_index(p)] : mkn ? MKN_SIGHT_DIST[light_index(p)] : SIGHT_DIST[light_index(p)];
	float view = nse ? 1.3962634f : mkn ? MKN_VIEW_ANGLE : VIEW_ANGLE;
	float hear = nse ? NSE_HEAR[s_diff] : HEAR_DIST[s_diff];
	if (!los || d >= see || ang >= view) {
		if (lit) {
			e->alert += dt;
			if (e->alert > 3.0f) e->alert = 3.0f;
		} else {
			e->alert -= dt;
			if (e->alert < 0.0f) e->alert = 0.0f;
			if (d > hear)
				return 0;
			res = 2;
		}
	} else if (!lit) {
		if (e->alert != 0.0f) {
			e->alert -= dt;
			if (e->alert < 0.0f) e->alert = 0.0f;
			return 0;
		}
	} else {
		e->alert += dt;
		if (e->alert > 3.0f) e->alert = 3.0f;
	}
	if (!p->maria && combat_busy())
		return res;                 // 0x542e00: no attack during his damage motion, nor for 2 s after
	if (nse) {
		if (los && d < 1500.0f && ang < 0.0872665f) return 3;
		if (los && d < 900.0f && ang < 0.5235988f) return 4;
		return res;
	}
	if (los && d < (mkn ? MKN_ATTACK_RANGE : attack_range(p)) && ang < (mkn ? MKN_ATTACK_ANGLE : ATTACK_ANGLE))
		return 3;
	return res;
}

static void comm_add(float x, float z, float radius, int frames, int kind)
{
	for (int i = 0; i < 8; i++)
		if (s_comm[i].time <= 0.0f) {
			s_comm[i] = (Comm){ x, z, radius, (float)frames, kind };
			return;
		}
}

static bool comm_heard_kind(const Enemy* e, int kind)
{
	for (int i = 0; i < 8; i++) {
		const Comm* c = &s_comm[i];
		if (c->time > 0.0f && c->kind == kind) {
			float dx = e->x - c->x, dz = e->z - c->z;
			if (dx * dx + dz * dz < c->radius * c->radius)
				return true;
		}
	}
	return false;
}

// 0x4a7f20: the nearest call of that kind it hears, for where it came from.
static const Comm* comm_call(const Enemy* e, int kind)
{
	const Comm* best = NULL;
	float bd = 1e18f;
	for (int i = 0; i < 8; i++) {
		const Comm* c = &s_comm[i];
		float dx = e->x - c->x, dz = e->z - c->z, d = dx * dx + dz * dz;
		if (c->time > 0.0f && c->kind == kind && d < c->radius * c->radius && d < bd)
			best = c, bd = d;
	}
	return best;
}

static bool comm_heard(const Enemy* e) { return comm_heard_kind(e, 1); }

// A new blow: it can land once on each body it meets (0x544870's latch at +0x124).
static void new_blow(Enemy* e)
{
	e->attack_hit = e->maria_hit = false;
	e->struck = 0;
}

static float blow_shock(int id)          // the shock of an enemy's blow, in the attack table at 0x6ec568
{
	switch (id) {
	case 42: case 43: return 5.0f;
	case 44: case 45: case 46: case 59: case 67: return 10.0f;
	case 47: case 48: case 52: return 12.5f;
	case 49: case 55: return 15.0f;
	case 50: return 0.5f;
	case 56: return 17.5f;
	case 62: return 7.5f;
	default: return 0.0f;
	}
}

// The PC tests a blow against every body but the one that strikes (0x527e60), so enemies hurt each other
// too. 0x4a8d80 lets a few pass: the grab at the legs (43) hurts no enemy, the acid (42) no Lying Figure,
// a bite (57) no creeper. The blows run at the height of the limbs: over what lies on the floor and over
// creepers, a creeper's own along the floor.
static void blow_enemies(Enemy* e, int id, float reach, float arc, float ap)
{
	if (id == 43)
		return;
	bool low = e->kind == EN_KIND_TYU;
	for (int i = 0; i < ENEMY_MAX; i++) {
		Enemy* o = &s_en[i];
		if (o == e || (e->struck >> i & 1) || !enemy_alive(o) || invuln_flag(o) || fabsf(o->y - e->y) > 500.0f)
			continue;
		if ((id == 42 && o->kind == EN_KIND_SCU) || (id == 57 && o->kind == EN_KIND_TYU))
			continue;
		if (!low && (o->kind == EN_KIND_TYU || enemy_is_down(o)))
			continue;
		float dx = o->x - e->x, dz = o->z - e->z, d = hypotf(dx, dz);
		if (d > reach + o->size || fabsf(wrap(atan2f(dx, dz) - e->yaw)) > arc)
			continue;
		if (s_col) {
			float cx = o->x, cz = o->z;
			col_clamp_ray(s_col, e->x, e->z, &cx, &cz, e->y - (low ? 100.0f : 650.0f));
			if (hypotf(cx - o->x, cz - o->z) > o->size)
				continue;
		}
		e->struck |= 1u << i;
		enemy_damage(o, id, ap, blow_shock(id), dx, dz);
	}
}

// The blow can catch Maria too when she stands in it (the PC tests the attack against every
// character in reach): once per attack.
static void blow_others(Enemy* e, int id, float reach, float arc, float ap)
{
	if (!e->maria_hit && maria_hit(id, e->x, e->z, e->yaw, reach, arc, ap))
		e->maria_hit = true;
	blow_enemies(e, id, reach, arc, ap);
}

// A blow that reached the target: James takes it (Maria's share goes through blow_others).
static void hit_james(const EnPlayer* p, int id, float ap, const Enemy* e)
{
	if (p->maria)
		return;
	if (e->kind == EN_KIND_PAP)          // 0x534700: from behind or not by his yaw, not by where he stands
		combat_damage_james(id, ap, p->x - sinf(e->yaw) * 100.0f, p->z - cosf(e->yaw) * 100.0f);
	else
		combat_damage_james(id, ap, e->x, e->z);
}

static Enemy* s_holder;                   // the one that holds James (his +0x138)
static void grab_james(Enemy* e, float meter)
{
	combat_grab_james(meter);
	if (combat_held())
		s_holder = e;
}

static void play_at(const Enemy* e, int id)
{
	float pos[3] = { e->x, e->y, e->z };
	sfx_play_at(id, 1.0f, pos);
}

// 0x4a8010: the rectangles no enemy enters, by area or by the room James is in. Inside one the creepers leave
// him alone (0x1f7f9ec bit 0, 0x4a88e0).
static const struct { s16 area, room; float x0, z0, x1, z1; } s_boxes[] = {
	{ 0, 0x07, 82000, -71300, 85000, -68000 }, { 0, 0x15, -103400, 8700, -102200, 10800 },
	{ 0, 0x1f, 55500, 8000, 57200, 12000 }, { 0, 0x83, 56400, -101000, 57400, -99000 },
	{ 0, 0x83, 62600, -101000, 63600, -99000 }, { 0, 0x84, 60000, 99000, 65000, 100400 },
	{ 0, 0x92, -20800, 18400, -19200, 22800 }, { 0, 0x99, -64000, 20800, -63200, 23500 },
	{ 0, 0x99, -60750, 20750, -59250, 25600 }, { 0, 0xa0, 60000, -19400, 60750, -16800 },
	{ 0, 0xa0, 61200, -19400, 62000, -16800 }, { 0, 0xb2, 60000, -19400, 60750, -16800 },
	{ 0, 0xb2, 61200, -19400, 62000, -16800 }, { 0, 0xa3, 16000, 20000, 16800, 22600 },
	{ 0, 0xb5, 16000, 20000, 16800, 22600 }, { 0, 0xa8, -20800, -60000, -19200, -55600 },
	{ 0, 0xa8, -16000, -59200, -14700, -58000 }, { 3, 0, -20500, 86000, -15000, 92500 },
	{ 3, 0, -20000, 40000, -4000, 57000 }, { 3, 0, -100000, 60000, -80000, 100000 },
	{ 16, 0xc8, -63500, 103300, -61500, 104700 }, { 16, 0xcc, 58000, -59800, 58800, -56000 },
};
typedef struct { float v[4]; } Box;
static Box s_box[4];                      // this frame's (0x1f7f920, count 0x1f7f9e4)
static int s_nbox;
static bool s_james_boxed;
static bool s_swarm_room;                 // 0x1f7f9ec bit 1: rooms 0x30, 0x65, 0xb8 and 0xbb

static void boxes_update(const EnPlayer* p)
{
	int area = ev_glb_crd(), room = bgm_room_id(area, p->x, p->z);
	s_nbox = 0, s_james_boxed = false;
	s_swarm_room = area != 3 && (room == 0x30 || room == 0x65 || room == 0xb8 || room == 0xbb);
	for (u32 i = 0; i < sizeof s_boxes / sizeof *s_boxes; i++) {
		if (s_boxes[i].area == 3 ? area != 3 : area == 3 || s_boxes[i].room != room || (s_boxes[i].area && s_boxes[i].area != area))
			continue;
		s_box[s_nbox++] = (Box){ { s_boxes[i].x0, s_boxes[i].z0, s_boxes[i].x1, s_boxes[i].z1 } };
		if (p->x >= s_boxes[i].x0 && p->x <= s_boxes[i].x1 && p->z >= s_boxes[i].z0 && p->z <= s_boxes[i].z1)
			s_james_boxed = true;
	}
}

// 0x4a9a50 / 0x4a84b0: cuts the way from (x, z) to (*tx, *tz) at the first side of a rectangle grown by size.
static bool box_clip(float x, float z, float* tx, float* tz, float size)
{
	bool cut = false;
	for (int i = 0; i < s_nbox; i++) {
		float lo[2] = { s_box[i].v[0] - size, s_box[i].v[1] - size }, hi[2] = { s_box[i].v[2] + size, s_box[i].v[3] + size };
		float p[2] = { x, z }, q[2] = { *tx, *tz };
		if ((p[0] <= lo[0] && q[0] <= lo[0]) || (p[0] >= hi[0] && q[0] >= hi[0]) ||
		    (p[1] <= lo[1] && q[1] <= lo[1]) || (p[1] >= hi[1] && q[1] >= hi[1]))
			continue;
		for (int k = 0; k < 4; k++) {                  // x low, x high, z low, z high
			int a = k >> 1, o = 1 - a;
			float side = k & 1 ? hi[a] : lo[a], d = q[a] - p[a];
			if ((k & 1 ? p[a] <= hi[a] - 2.0f * size : p[a] >= lo[a] + 2.0f * size) || d == 0.0f)
				continue;
			float at = (side - p[a]) / d * (q[o] - p[o]) + p[o];
			if (at < lo[o] || at > hi[o] || (side - p[a]) / d < 0.0f)
				continue;                      // (the port's: not a side behind it)
			q[a] = side, q[o] = at;
			cut = true;
		}
		*tx = q[0], *tz = q[1];
	}
	return cut;
}

static bool push_column(const Enemy* e, float* r, int* weight);

// 0x4aa800 / 0x4aa490: looks from the body to (tx, tz), 50 above its feet (50 below for one that hangs): the
// distance to what stands in the way, a rectangle, a wall, a pole or another enemy; the way's length, negative,
// when it is clear. James and Maria do not count (kinds under 0x12f).
static int s_hit_wall;                    // what the last probe met: the wall's index, or -1
static float s_hit_x, s_hit_z;

// The meat on its hooks in the freezer (0x89294c; the PC's EnLOCAL kind 12, 0x4b0e20: a column 200 wide, 2000
// long). Its place in the list, plus 6, is the number Eddie remembers it by.
#define EDI_MEAT 11
static const float EDI_COVER_PT[EDI_MEAT][2] = {
	{ 138900.0f, -97760.6f }, { 140200.0f, -97561.6f }, { 141500.0f, -96916.0f }, { 138900.0f, -98986.6f },
	{ 141500.0f, -98202.3f }, { 138900.0f, -100236.0f }, { 140200.0f, -99800.4f }, { 141500.0f, -101270.5f },
	{ 138900.0f, -102965.7f }, { 140200.0f, -102423.5f }, { 141500.0f, -102587.9f },
};

// Each hangs by its hook, 2000 up, and swings when it is hit (0x4b1ef0): how far its foot is from the hook, in x
// and z, and how far it moves a step.
static struct { float x, z, vx, vz; } s_meat[EDI_MEAT];
static float s_meat_t;

static bool meat_here(void) { return s_stage == 37; }
static void meat_at(int i, float* x, float* z)          // its column stands under 0.8 of the swing (0x4a91f0)
{
	*x = EDI_COVER_PT[i][0] + s_meat[i].x * 0.8f, *z = EDI_COVER_PT[i][1] + s_meat[i].z * 0.8f;
}

static void meat_update(float dt)
{
	if (!meat_here()) {
		memset(s_meat, 0, sizeof s_meat);
		return;
	}
	const float k = 1.0f / 30.0f;
	for (s_meat_t += dt; s_meat_t >= k; s_meat_t -= k)
		for (int i = 0; i < EDI_MEAT; i++) {
			s_meat[i].vx = (s_meat[i].vx - 2.0f * k * s_meat[i].x) * (1.0f - 3.0f * k);
			s_meat[i].vz = (s_meat[i].vz - 2.0f * k * s_meat[i].z) * (1.0f - 3.0f * k);
			s_meat[i].x += s_meat[i].vx, s_meat[i].z += s_meat[i].vz;
		}
	// what hangs within 300 of the camera is not drawn; the last frame's view gives the camera's place
	float eye[2] = { 1e9f, 1e9f };
	if (s_scr_ok) {
		const Vec4* r = s_scr_view.r;
		eye[0] = -(r[0].x * r[0].w + r[1].x * r[1].w + r[2].x * r[2].w);
		eye[1] = -(r[0].z * r[0].w + r[1].z * r[1].w + r[2].z * r[2].w);
	}
	for (int i = 0; i < EDI_MEAT; i++)
		stagemdl_sway(0x421, i, atan2f(s_meat[i].z, 2000.0f), -atan2f(s_meat[i].x, 2000.0f),
		              hypotf(EDI_COVER_PT[i][0] - eye[0], EDI_COVER_PT[i][1] - eye[1]) < 300.0f);
}

bool enemy_meat(int i, float* x, float* z, float* r, float* top, float* bottom)
{
	if (i < 0 || i >= EDI_MEAT || !meat_here())
		return false;
	meat_at(i, x, z);
	*r = 200.0f, *top = -2000.0f, *bottom = 0.0f;
	return true;
}

void enemy_meat_hit(int i, int atk, float shock, float dx, float dz)
{
	float x, z, r, top, bottom, l = hypotf(dx, dz);
	if (!enemy_meat(i, &x, &z, &r, &top, &bottom) || l < 1e-4f)
		return;
	s_meat[i].vx += dx / l * shock, s_meat[i].vz += dz / l * shock;
	if (atk != 8 && atk != 9) {                    // 0x543210
		float pos[3] = { x, -900.0f, z };
		sfx_play_at(18208, 1.0f, pos);
	}
}

// How far along a line the first piece of meat stands in it, or -1.
static float edi_meat_ray(float x, float z, float tx, float tz)
{
	float dx = tx - x, dz = tz - z, len = hypotf(dx, dz), best = -1.0f;
	if (len < 1.0f)
		return -1.0f;
	for (int i = 0; i < EDI_MEAT; i++) {
		float mx, mz;
		meat_at(i, &mx, &mz);
		float ox = mx - x, oz = mz - z, t = (ox * dx + oz * dz) / len;
		float off2 = ox * ox + oz * oz - t * t, r2 = 200.0f * 200.0f;
		if (off2 >= r2 || ox * ox + oz * oz < r2)
			continue;
		t -= sqrtf(r2 - off2);
		if (t >= 0.0f && t <= len && (best < 0.0f || t < best))
			best = t;
	}
	return best;
}

static float path_probe(const Enemy* e, float tx, float tz)
{
	s_hit_wall = -1;
	float y = e->kind == EN_KIND_ARM || e->kind == EN_KIND_IKE ? e->y + 50.0f : e->y - 50.0f;
	bool boxed = box_clip(e->x, e->z, &tx, &tz, e->size);
	float dx = tx - e->x, dz = tz - e->z, len = hypotf(dx, dz), best = 2.0f;
	if (len < 1.0f)
		return boxed ? len : -len;
	if (s_col) {
		int wall;
		float t = col_ray(s_col, e->x, e->z, tx, tz, y, -1, &wall);
		if (t >= 0.0f)
			best = t, s_hit_wall = wall, s_hit_x = e->x + dx * t, s_hit_z = e->z + dz * t;
	}
	for (int i = 0; i < ENEMY_MAX; i++) {
		const Enemy* o = &s_en[i];
		float r;
		float down = o->kind == EN_KIND_IKE ? o->tall : 0.0f;          // it hangs (+0x10 bit 0x40)
		if (o == e || !push_column(o, &r, NULL) || y > o->y + down || y < o->y + down - o->tall)
			continue;
		float ox = e->x - o->x, oz = e->z - o->z, b = (ox * dx + oz * dz) / (len * len), q = (ox * ox + oz * oz - r * r) / (len * len);
		float disc = b * b - q;
		if (q >= 0.0f && b < 0.0f && disc >= 0.0f && -b - sqrtf(disc) < best)
			best = -b - sqrtf(disc), s_hit_wall = -1;
	}
	if (e->kind == EN_KIND_EDI) {
		float m = edi_meat_ray(e->x, e->z, tx, tz);
		if (m >= 0.0f && m / len < best)
			best = m / len, s_hit_wall = -1;
	}
	return best <= 1.0f ? best * len : boxed ? len : -len;
}

static float path_try(const Enemy* e, float a, float len)
{
	return path_probe(e, e->x + sinf(a) * len, e->z + cosf(a) * len);
}

// enSetPath 0x4aa960: straight for the target when the whole way there is clear. When something is in the way it
// looks 50 units past that distance along other headings, one step of the search a frame: 15 degrees (0x6b34ec) to
// either side of the target, then from where the body heads, then 30 .. 75 to either side, keeping the side that
// reaches further, and about turn when none is clear. A clear one found from the body's own heading is kept for
// the kind's time (the table at 0x4aa980: ticks). Returns true while the target itself is out of reach.
static float path_time(const Enemy* e)
{
	switch (e->kind) {
	case EN_KIND_SCU: return 30.0f;
	case EN_KIND_MKN: return 20.0f;
	case EN_KIND_RED: return 20.0f;
	case EN_KIND_ONI: return 20.0f;
	case EN_KIND_NSE: return 15.0f;
	case EN_KIND_EDI: return 15.0f;
	case EN_KIND_BOS: return 12.0f;
	case EN_KIND_IKE: return 12.0f;
	case EN_KIND_PAP: return 30.0f;
	case EN_KIND_ARM: return 12.0f;
	default: return 0.0f;
	}
}

static bool steer(Enemy* e, float tx, float tz)
{
	const float step = 0.2617994f;
	float dir = dir_to(e->x, e->z, tx, tz), d = path_probe(e, tx, tz);
	if (d < 0.0f) {
		e->path_try = e->path_flip = 0;
		e->path_wait = 0.0f;
		e->path_dist = -d;
		e->mark_angle = dir;
		return false;
	}
	if (e->path_wait > 0.0f) {
		e->path_wait -= s_dt * 60.0f;
		return true;
	}
	float len = d + 50.0f, mark = e->mark_angle;
	e->path_dist = d;
	if (e->path_try == -1) {
		if (fabsf(wrap(mark - e->path_angle)) < step)
			e->path_flip = 0, e->path_try = 1;
	} else if (e->path_try == 0) {
		float a = path_try(e, dir + step, len), b = path_try(e, dir - step, len);
		e->path_try = 1;
		if (a < 0.0f && b >= 0.0f) {
			mark = dir + step;
		} else if (a >= 0.0f && b < 0.0f) {
			mark = dir - step;
		} else if (a >= 0.0f && ++e->path_flip >= 3) {
			e->path_try = -1;
			mark = dir + PI;
		} else {
			e->path_try = 2;
			mark = dir - 0.00175f;
		}
	} else if (e->path_try == 1) {
		float off = wrap(dir - e->path_angle), side = off < 0.0f ? -1.0f : 1.0f;
		float at = fabsf(off) >= step ? e->path_angle + side * step : dir;
		float a = path_try(e, at, len), b;
		if (a < 0.0f) {
			mark = at;
			e->path_wait = path_time(e) * (0.5f + rnd());
		} else if ((b = path_try(e, dir, len)) < 0.0f) {
			mark = dir;
			e->path_wait = path_time(e);
		} else {
			if (a < b)
				at = dir;
			if (path_try(e, e->path_angle - side * step, len) < 0.0f) {
				mark = e->path_angle - side * step;
				e->path_wait = path_time(e);
			} else {
				mark = at;
				e->path_try = 2;
			}
		}
	} else {
		int n = e->path_try;
		float a = path_try(e, dir + n * step, len), b = path_try(e, dir - n * step, len);
		if (a >= 0.0f && b < 0.0f) {
			mark = dir - n * step;
			e->path_try = 1;
		} else if (a >= 0.0f) {
			mark = b < a ? dir + n * step : dir - n * step;
			if (++n > 5) {
				n = -1;
				mark += PI;
			}
			e->path_try = (s8)n;
		} else if (b >= 0.0f || n + 1 > 5) {
			mark = dir + n * step;
			e->path_try = 1;
		} else {
			mark = dir;
			e->path_try = (s8)(n + 1);
		}
		// the port's: a clear one is kept as the others are. The PC takes it for one frame, and a body that has
		// walls on its own side turns one way and back on every other frame
		if (e->path_try == 1)
			e->path_wait = path_time(e);
	}
	e->mark_angle = wrap(mark);
	return true;
}

// ---------------------------------------------------------------- states

// States shared by both kinds are written with the SCU_ names; the Mannequin's table (0x4c3790)
// has them at other indices.
static void go(Enemy* e, int mlv)
{
	static const s8 to_mkn[12] = { MKN_WANDER, MKN_PRECAUTION, MKN_CHASE, MKN_CHASE, MKN_WANDER, MKN_STAY,
	                               MKN_DOWN, MKN_ATTACK, MKN_DAMAGE, MKN_CONFUSE, MKN_DOWN, MKN_DYING };
	static const s8 to_nse[12] = { NSE_WANDER, NSE_PRECAUTION, NSE_CHASE, NSE_CHASE, NSE_WANDER, NSE_WANDER,
	                               NSE_DOWN, NSE_ATTACK, NSE_DAMAGE, NSE_CONFUSE, NSE_DOWN, NSE_DYING };
	e->mlv = e->kind == EN_KIND_MKN ? to_mkn[mlv] : e->kind == EN_KIND_NSE ? to_nse[mlv] : mlv;
	e->slv = 0;
}
static void go_raw(Enemy* e, int mlv) { e->mlv = mlv; e->slv = 0; }

// 0x4c4620 / 0x4c4690: switch to anime a (the stand loop gets a random length).
static void pose(Enemy* e, int a)
{
	if (a < 0)
		return;
	anim_set(e, a);
	if (a == A_STAND)
		anim_random_loops(e);
}

// 0x4c4550: room to stand where it lies (not under a car). The PC casts five clearance checks
// (0x4aa490); here the walls within the upright body's radius.
static bool can_stand(const Enemy* e)
{
	return !s_col || col_clearance(s_col, e->x, e->z, e->y, 750.0f, 150.0f) > 100.0f;
}

static void stand_up(Enemy* e)
{
	pose(e, A_GETUP + e->lie);
	e->flags |= 0x10000;            // 0x4a6440: no damage while getting up
	size_upright(e, false);
}

// A kill (bodies placed dead come in through their init): the body takes stomps until James walks
// away from it (enemy_corpse_stompable).
static void open_corpse(Enemy* e)
{
	e->corpse_open = e->kind == EN_KIND_SCU || e->kind == EN_KIND_MKN || e->kind == EN_KIND_NSE;
}

static void start_dying(Enemy* e)
{
	open_corpse(e);
	go(e, SCU_DYING);
}


// Ambush (0x4c3a70 / 0x4c5370, hard only, type bit 4 which the buildings with glb_crd 9..13 give):
// when James stands in one of the rectangles of the glb's ambush_apart list (0x8935f4, counts at
// 0x89360c) and its spot is within 1250, the figure walks there (backwards if that is shorter),
// waits beside the doorway facing between James and the spot's angle, and spits once James is in
// reach. Rows: x0, z0, x1, z1, spot x, spot z, angle.
typedef struct { float x0, z0, x1, z1, x, z, angle; } Ambush;
static const Ambush AMB_9[] = {
	{ 56200, 10800, 64000, 12000, 60400, 12600, 3.142f }, { 56200, 10800, 60000, 12000, 56800, 10000, 0.0f },
	{ 99600, -20000, 100800, -15000, 98900, -17700, 1.571f }, { -106000, 10800, -100000, 12000, -103000, 10300, 0.0f },
	{ -102500, 10800, -96000, 12000, -99400, 12800, 3.142f }, { -84000, 10800, -80200, 12000, -80600, 13000, 3.142f },
	{ 99600, -20000, 100800, -15000, 99000, -17600, 1.571f }, { 99600, -61500, 100800, -56000, 99000, -58800, 1.571f },
	{ -50600, -65000, -49400, -57000, -48700, -60800, -1.571f },
};
static const Ambush AMB_10[] = {
	{ -18000, -24000, -16800, -16800, -18500, -22250, 1.571f }, { -25500, -24000, -16800, -22800, -18500, -22250, 3.142f },
	{ 54000, 59600, 63000, 60800, 58500, 61300, 3.142f }, { -66000, 99600, -56000, 100800, -61600, 101300, 3.142f },
	{ -64000, -140800, -56000, -139600, -60000, -139100, 3.142f }, { 18500, -181200, 23200, -178800, 22300, -181750, 0.0f },
	{ 56000, -180800, 65000, -179600, 60000, -179200, 3.142f }, { -24000, -224000, -16800, -222800, -18800, -222200, 3.142f },
	{ -18000, -224000, -16800, -216800, -18500, -222000, 1.571f },
};
static const Ambush AMB_11[] = {
	{ 58400, 107200, 108400, 65200, 62150, 106500, 0.0f }, { 61600, 99200, 62800, 108400, 63500, 103800, -1.571f },
	{ 139600, 97200, 140800, 103600, 141300, 98000, -1.571f }, { 56000, 60400, 63600, 61600, 62850, 59900, 0.0f },
	{ 142000, 54200, 143200, 66200, 141500, 60400, 1.571f }, { 138000, 65000, 143200, 66200, 140200, 66750, 3.142f },
	{ 59200, 17200, 60400, 28000, 61000, 21800, -1.571f }, { 137600, 16800, 142400, 19200, 139200, 18600, -1.571f },
	{ 137600, 18150, 144400, 20400, 138300, 19600, 3.142f },
};
static const Ambush AMB_12[] = {
	{ -18800, 98800, -16800, 107600, -16250, 102400, -1.571f }, { -18800, 98800, -16800, 107600, -16250, 99600, -1.571f },
	{ -60400, -64800, -59600, -59600, -60700, -64400, 1.571f }, { -60400, -64800, -59600, -59600, -59300, -63200, -1.571f },
};
static const Ambush AMB_13[] = {
	{ -22400, 60400, -12400, 61200, -12800, 60000, 0.0f }, { -17000, 58800, -22400, 61200, -22900, 59300, 1.571f },
	{ -102350, 20650, -98750, 23850, -101900, 22300, 3.142f }, { -102350, 17450, -98750, 23050, -101150, 21400, -1.571f },
	{ -63200, -64800, -59600, -59600, -59150, -63150, -1.571f },
};
static const struct { const Ambush* rows; int n; } AMBUSH[6] = {
	{ NULL, 0 }, { AMB_9, 9 }, { AMB_10, 9 }, { AMB_11, 9 }, { AMB_12, 4 }, { AMB_13, 5 },
};

static int glb_set(void)                   // 0x4a5860
{
	int g = ev_glb_crd();
	return g >= 9 && g <= 13 ? g - 8 : 0;
}

static bool ambush_find(Enemy* e, const EnPlayer* p)
{
	int set = glb_set();
	if (!(e->type & 4) || s_diff <= 2 || !set || p->maria)
		return false;
	for (int i = 0; i < AMBUSH[set].n; i++) {
		const Ambush* a = &AMBUSH[set].rows[i];
		if (a->x0 <= p->x && a->z0 <= p->z && p->x <= a->x1 && p->z <= a->z1 &&
		    hypotf(a->x - e->x, a->z - e->z) <= 1250.0f) {
			e->amb = (s8)i;
			return true;
		}
	}
	return false;
}

static void scu_ambush(Enemy* e, const EnPlayer* p, float dt)
{
	int set = glb_set();
	if (e->amb < 0 || !set) { go(e, SCU_WANDER); return; }
	const Ambush* a = &AMBUSH[set].rows[(int)e->amb];
	if (check_damage(e)) { go(e, SCU_DAMAGE); return; }
	switch (e->slv) {
	case 0:
		pose(e, A_WALK);
		e->path_angle = e->yaw;
		e->amb_n = 0;
		e->slv = 1;
		break;
	case 1: case 2: {
		steer(e, a->x, a->z);
		if (e->type & 2) {
			// backs into the spot when it lies behind (more than 90 degrees off its facing)
			float off = fabsf(wrap(e->mark_angle - e->yaw));
			if (e->slv == 1 && off > PI / 2.0f) { e->path_angle = wrap(e->yaw + PI); e->slv = 2; break; }
			if (e->slv == 2 && off < PI / 2.0f) { e->path_angle = e->yaw; e->slv = 1; break; }
		}
		approach_angle(&e->path_angle, e->mark_angle, turn_rate() * dt * 60.0f);
		e->yaw = e->slv == 1 ? e->path_angle : wrap(e->path_angle + PI);
		e->rate = walk_rate(e, p) * (e->slv == 2 ? -1.0f : 1.0f);
		float d = hypotf(a->x - e->x, a->z - e->z);
		if (d > 1250.0f) { go(e, SCU_WANDER); return; }
		if (d < 50.0f) {
			pose(e, A_STAND);
			e->x = a->x, e->z = a->z;
			e->path_angle = e->yaw;
			e->slv = 3;
		}
		break;
	}
	case 3: {
		float want = wrap(dir_to(e->x, e->z, p->x, p->z) - a->angle);
		approach_angle(&e->path_angle, wrap(want * 0.5f + a->angle), turn_rate() * dt * 60.0f);
		e->yaw = e->path_angle;
		if (p->x < a->x0 || p->z < a->z0 || p->x > a->x1 || p->z > a->z1) { go(e, SCU_WANDER); return; }
		if (e->anim_end) {
			pose(e, A_STAND);
			add_hp(e, 10.0f);
			if (e->amb_n < 255) e->amb_n++;
		}
		break;
	}
	}
	recover_endurance(e, dt);
	int seen = sight_check(e, p, dt);
	if (seen == 3) {
		if (e->amb_n) go(e, SCU_ATTACK);
	} else if (seen != 0 && e->slv < 3) {
		go(e, SCU_CHASE);
	}
}

// 0x4c4b30 enSCUCtrlWander
static void scu_wander(Enemy* e, const EnPlayer* p, float dt)
{
	if (check_damage(e)) { go(e, SCU_DAMAGE); return; }
	if (ambush_find(e, p)) { go(e, SCU_AMBUSH); return; }
	if (comm_heard(e)) { go(e, SCU_PRECAUTION); return; }
	int seen = sight_check(e, p, dt);
	switch (e->slv) {
	case 0:
		e->stx = e->x, e->stz = e->z;
		pose(e, A_WALK);
		e->rate = walk_rate(e, p);
		e->path_angle = e->yaw;
		e->tx = e->x + sinf(e->yaw) * 1000.0f;
		e->tz = e->z + cosf(e->yaw) * 1000.0f;
		e->slv = 1;
		// fall through
	case 1: {
		float ds = hypotf(e->stx - e->x, e->stz - e->z);
		if (!(e->type & 1) || ds <= 3500.0f) {
			float dt_ = hypotf(e->tx - e->x, e->tz - e->z);
			if (dt_ < 400.0f || chance(0.002f, dt)) {      // 0.002 and 0.0001 a PC frame
				float a = (rnd() - 0.5f) * (PI / 2.0f) + e->yaw;
				e->tx = e->x + sinf(a) * 1000.0f;
				e->tz = e->z + cosf(a) * 1000.0f;
				if ((e->type & 1) && hypotf(e->tx - e->stx, e->tz - e->stz) > 3500.0f) {
					a = e->yaw + ((rnd() < 0.5f) ? PI / 2.0f : -PI / 2.0f);
					e->tx = e->x + sinf(a) * 1000.0f;
					e->tz = e->z + cosf(a) * 1000.0f;
				}
			} else if (chance(1e-4f, dt)) {
				pose(e, A_STAND);
				e->slv = 3;
			}
		} else {
			e->tx = e->stx, e->tz = e->stz;
			e->slv = 2;
			set_timer(e, 300);
		}
		break;
	}
	case 2:
		if (hypotf(e->stx - e->x, e->stz - e->z) >= 3500.0f) {
			if (reduce_timer(e, ticks60(dt)) > 0)
				break;
			e->stx = e->x, e->stz = e->z;   // it gives up: the place it stands is its home now
		}
		e->slv = 1;
		break;
	case 3:
		if (!e->anim_end)
			break;
		pose(e, A_WALK);
		e->rate = walk_rate(e, p);
		e->slv = 1;
		break;
	}
	if (e->slv != 3) {
		if (steer(e, e->tx, e->tz)) {
			e->tx = e->x + sinf(e->mark_angle) * 1000.0f;
			e->tz = e->z + cosf(e->mark_angle) * 1000.0f;
		}
		approach_angle(&e->path_angle, e->mark_angle, turn_rate() * dt * 60.0f);
		e->yaw = e->path_angle;
	}
	recover_endurance(e, dt);
	if (seen == 1) go(e, SCU_CHASE);
	else if (seen == 2) go(e, SCU_PRECAUTION);
	else if (seen == 3 && e->loops > 0) go(e, SCU_ATTACK);
}

// 0x4c4f50 enSCUCtrlPrecaution: stands and turns toward James.
static void scu_precaution(Enemy* e, const EnPlayer* p, float dt)
{
	if (check_damage(e)) { go(e, SCU_DAMAGE); return; }
	if (e->slv == 0) {
		pose(e, A_STAND);
		e->path_angle = e->yaw;
		e->slv = 1;
	}
	if (ambush_find(e, p)) { go(e, SCU_AMBUSH); return; }
	int seen = sight_check(e, p, dt);
	if (e->anim_end) {
		if (seen == 0 && !comm_heard(e)) { go(e, SCU_WANDER); return; }
		if (seen == 1 && e->p_dist > 500.0f) { go(e, SCU_CHASE); return; }
		if (seen == 3) { go(e, SCU_ATTACK); return; }
		pose(e, A_STAND);
	}
	e->mark_angle = dir_to(e->x, e->z, p->x, p->z);
	approach_angle(&e->path_angle, e->mark_angle, turn_rate() * dt * 60.0f);
	e->yaw = e->path_angle;
	recover_endurance(e, dt);
}

// 0x4c5070 enSCUCtrlChase: walks at James, slowing down while it turns (0x4a66c0).
static void scu_chase(Enemy* e, const EnPlayer* p, float dt)
{
	if (check_damage(e)) { go(e, SCU_DAMAGE); return; }
	if (e->slv == 0) {
		// 0x4c5070: a walk already playing (from the wander) goes on, but its loop count (+10) starts
		// again at 0, so the figure walks one whole cycle before it may spit (the attack wants
		// +10 != 0); the port had kept the wander's count and spat at once (reported: too eager)
		bool walking = e->anim == A_WALK;
		pose(e, A_WALK);
		if (walking)
			e->loops = 0;
		e->path_angle = e->yaw;
		if (s_diff > 0)
			comm_add(p->x, p->z, 4000.0f, 120, 1);
		e->slv = 1;
	}
	steer(e, p->x, p->z);
	approach_angle(&e->path_angle, e->mark_angle, turn_rate() * dt * 60.0f);
	e->yaw = e->path_angle;
	float off = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw));
	e->rate = walk_rate(e, p) * (((PI - off) / PI) + 1.0f) * 0.5f;
	recover_endurance(e, dt);
	int seen = sight_check(e, p, dt);
	if (seen == 3) {
		if (e->loops > 0) go(e, SCU_ATTACK);
	} else if (seen == 0) {
		go(e, comm_heard(e) ? SCU_PRECAUTION : SCU_WANDER);
	} else if ((e->type & 2) && e->p_dist < 750.0f && e->loops > 0 && s_diff > 0) {
		go(e, SCU_BACKWARD);
	}
}

// 0x4c5230 enSCUCtrlBackward: backs off with the walk played in reverse.
static void scu_backward(Enemy* e, const EnPlayer* p, float dt)
{
	if (check_damage(e)) { go(e, SCU_DAMAGE); return; }
	if (e->slv == 0) {
		bool walking = e->anim == A_WALK;   // as the chase: the walk goes on, its count from 0
		pose(e, A_WALK);
		if (walking)
			e->loops = 0;
		e->path_angle = e->yaw;
		e->slv = 1;
	}
	e->mark_angle = dir_to(e->x, e->z, p->x, p->z);
	approach_angle(&e->path_angle, e->mark_angle, turn_rate() * dt * 60.0f);
	e->yaw = e->path_angle;
	e->rate = -walk_rate(e, p);
	recover_endurance(e, dt);
	int seen = sight_check(e, p, dt);
	if (seen == 3) {
		if (e->loops > 1 || s_diff > 2) go(e, SCU_ATTACK);
	} else if (seen == 0) {
		if (e->loops > 1) go(e, comm_heard(e) ? SCU_PRECAUTION : SCU_WANDER);
	} else if (e->loops > 1 && e->p_dist > 750.0f) {
		go(e, SCU_PRECAUTION);
	}
}

// 0x544440 (attack 42, kind 4, ap 7): on frames 9..22 five thin rays go out from 650 up the body, straight,
// 24 degrees (0x6e1770) to either side and tipped up and down (the port leaves the last two out, they tell
// on slopes only). Their length grows with the frame, 1.8 x 500 x (frame - 9) / 13, 3.6 in the open areas
// (0x6e2be0, 0x6ed2c8): 900 and 1800 at the end. The first thing they meet, James' column (150 round a
// point 25 ahead of him, 900 tall) or a wall, ends the spray.
static void acid_hit(Enemy* e, const EnPlayer* p)
{
	float f = floorf(e->frame - SCU_ANIM[A_ATTACK].start);
	if (!e->attacking || e->hold > 0.0f || f < 9.0f || f > 22.0f)
		return;
	float len = (town_stage() ? 1800.0f : 900.0f) * (f - 9.0f) / 13.0f;
	if (len <= 0.0f)
		return;
	blow_others(e, 42, len, 0.42f, 7.0f);
	float y = e->y - 650.0f, jx = p->x + sinf(p->yaw) * 25.0f, jz = p->z + cosf(p->yaw) * 25.0f;
	bool wall = false, hit = false;
	for (int k = -1; k <= 1; k++) {
		float a = e->yaw + (float)k * 0.4189f, dx = sinf(a), dz = cosf(a), l = len;
		if (s_col) {
			float cx = e->x + dx * len, cz = e->z + dz * len, tx = cx, tz = cz;
			col_clamp_ray(s_col, e->x, e->z, &cx, &cz, y);
			if (hypotf(cx - tx, cz - tz) > 1.0f) {
				wall = true;
				l = hypotf(cx - e->x, cz - e->z);
			}
		}
		float t = (jx - e->x) * dx + (jz - e->z) * dz;
		t = t < 0.0f ? 0.0f : t > l ? l : t;
		hit |= hypotf(e->x + dx * t - jx, e->z + dz * t - jz) < 150.0f;
	}
	if (hit && !e->attack_hit && p->alive && y <= p->y && y >= p->y - 900.0f) {
		e->attack_hit = true;
		hit_james(p, 42, 7.0f, e);
	}
	if (hit || wall)
		e->attacking = false;
}

// 0x4c63f0 enSCUCtrlAttack: the acid spray (attack 42, frames 9..22 of the anime).
static void scu_attack(Enemy* e, const EnPlayer* p, float dt)
{
	if (check_damage(e)) { e->attacking = false; go(e, SCU_DAMAGE); return; }
	if (e->slv == 0) {
		if (rnd() < attack_probability(e)) {
			anim_set(e, A_ATTACK);
			e->rate = attack_anim_rate(e);
			play_at(e, 12000);
			e->attacking = true;
			new_blow(e);
			e->slv = 1;
		} else {
			pose(e, A_STAND);
			e->slv = 2;
		}
		return;
	}
	if (e->slv == 1) {
		e->mark_angle = dir_to(e->x, e->z, p->x, p->z);
		approach_angle(&e->yaw, e->mark_angle, aim_rate() * dt * 60.0f);
		e->path_angle = e->yaw;
		acid_hit(e, p);
		if (!e->anim_end)
			return;
		e->attacking = false;
		if (rnd() < repeat_probability() && sight_check(e, p, dt) == 3) {
			e->slv = 0;
			return;
		}
		if ((e->type & 2) && e->p_dist < 750.0f && s_diff > 0) {
			go(e, SCU_BACKWARD);
			return;
		}
		go(e, SCU_CHASE);
		return;
	}
	// slv 2: did not spit, waits out the stand loop
	if (!e->anim_end)
		return;
	if (e->type & 2) {
		e->slv = 0;
		if (e->p_dist >= 750.0f)
			go(e, SCU_CHASE);
		return;
	}
	go(e, SCU_CHASE);
}

// 0x4a7490: flinch anime for the attack that hit (plank 12/13: side of the blow, 14: from above).
static int flinch_anim(const Enemy* e, float side)
{
	switch (e->last_atk) {
	case 4: case 6: return fabsf(side) <= PI / 2.0f ? 7 : 6;   // shotgun / rifle: from behind / front
	case 12: case 13: case 15: case 16: return side < 0.0f ? 8 : 9;
	case 14: case 17: case 30: return 10;
	case 42: case 43: return 5;
	default: return 5;
	}
}

// 0x4a7620: knock-down anime.
static int down_anim(const Enemy* e, float side)
{
	switch (e->last_atk) {
	case 4: case 6: return fabsf(side) <= PI / 2.0f ? 16 : 15;  // thrown forward / onto the back
	case 12: case 13: case 15: case 16: return side < 0.0f ? 17 : 18;
	case 14: case 17: return 19;
	default: return A_DOWN0;
	}
}

static float blow_side(const Enemy* e)
{
	float a = wrap(atan2f(e->hbx, e->hbz) - e->yaw);
	return a;
}

// 0x4c65d0 enSCUCtrlDamage
static void scu_damage(Enemy* e, const EnPlayer* p, float dt)
{
	(void)p, (void)dt;
	if (e->slv == 0) {
		float side = blow_side(e);
		float endurance = reduce_hp(e);
		int a;
		if (sprayed(e)) {
			// at its weakest it sends a Lying Figure crawling, at its strongest it kills; else they stand dazed
			if (spray_level() == -1 && e->kind == EN_KIND_SCU) {
				go(e, SCU_CRAWL);
				e->slv = 0xff;
				return;
			}
			if (spray_level() != 2) {
				go(e, SCU_CONFUSE);
				return;
			}
			e->hp = endurance = 0.0f;
			e->last_atk = 1;
		}
		if (endurance > 0.0f && (endurance >= 100.0f || rnd() <= endurance * 0.002f + 0.8f))
			a = flinch_anim(e, side);
		else
			a = down_anim(e, side);
		pose(e, a);
		set_hitback(e);
		if (a < 14 || a > 21) {
			e->slv = 1;
		} else {
			e->lie = (a == 15);          // 0x4a7760
			size_lying(e, false);
			e->slv = 2;
		}
		return;
	}
	if (e->slv == 1) {
		if (e->anim_end && e->hb == 0.0f) { go(e, SCU_PRECAUTION); return; }
		if (check_damage(e)) e->slv = 0;
		return;
	}
	// slv 2: falling
	if (check_damage(e))
		reduce_hp(e);
	if (!e->anim_end)
		return;
	if (e->kind == EN_KIND_SCU && e->type == 0x40) {
		// 0x4c6614: the first monster (status 16, EvProgFirstMonsterStart) dies when it is
		// knocked down and raises flag 41 (FLAGW_32 |= 0x200), which runs EvProgFirstMonsterCorpse
		ev_flag_set(41, true);
		pose(e, A_LIE + e->lie);
		e->hp = 0.0f;
		open_corpse(e);
		go(e, SCU_DYING);
		return;
	}
	go(e, SCU_DOWN);
}

// Dazed by the Hyper Spray, 0x4c6840 (the Lying Figure), 0x4badc0 (the nurse): stands, then 600 ticks less
// 90 a level of difficulty more.
static void dazed(Enemy* e, float dt)
{
	if (check_damage(e)) { go(e, SCU_DAMAGE); return; }
	if (e->slv == 0) {
		pose(e, A_STAND);
		e->slv = 1;
	}
	if (e->slv == 1 && e->anim_end) {
		set_timer(e, 600 - 90 * s_diff);
		e->slv = 2;
	} else if (e->slv == 2 && reduce_timer(e, (int)(dt * 60.0f + 0.5f)) <= 0) {
		go(e, SCU_PRECAUTION);
	}
}

// 0x4a6c50: the nearest other enemy, for one that is dazed; here with the reach and the 250 of height
// that each state asks for.
static Enemy* dazed_foe(const Enemy* e, float reach)
{
	Enemy* best = NULL;
	float bd = 1e30f;
	for (int i = 0; i < ENEMY_MAX; i++) {
		Enemy* o = &s_en[i];
		float d = sqrtf((o->x - e->x) * (o->x - e->x) + (o->y - e->y) * (o->y - e->y) + (o->z - e->z) * (o->z - e->z));
		if (o != e && enemy_alive(o) && d < bd)
			best = o, bd = d;
	}
	return best && fabsf(best->y - e->y) < 250.0f && hypotf(best->x - e->x, best->z - e->z) < reach ? best : NULL;
}

static void death_throes(Enemy* e)          // 0x4c4310
{
	set_timer(e, 200);
	e->cnt = 0;
	e->cnt_max = (u8)(4 + (int)(rnd() * (s_diff + 2)));
}

// 0x4c6a4c: a body at 0 health lies in its throes (sub-state 4) while James has it locked
// (0x542dc0: 0x1fbacc4 is this one and 0x1fbad07 set) and the blow was no kick or stomp (0x4a5ea0:
// attacks 31..40); otherwise it dies at once.
static bool throes_or_die(Enemy* e)
{
	if (combat_target() == e && !(e->last_atk >= 31 && e->last_atk <= 40)) {
		death_throes(e);
		e->slv = 4;
		return true;
	}
	start_dying(e);
	return false;
}

static void hurt_on_floor(Enemy* e)
{
	pose(e, A_LIE + e->lie);
	reduce_hp(e);
	if (sprayed(e))
		e->hp = 0.0f;                    // on the floor any spray kills
	set_hitback(e);
}

// 0x4c6900 enSCUCtrlDown: lies on the floor, writhes, gets up or crawls.
static void scu_down(Enemy* e, const EnPlayer* p, float dt)
{
	int ticks = (int)(dt * 60.0f + 0.5f);
	switch (e->slv) {
	case 0:
		size_lying(e, false);
		if (!is_dead(e)) {
			set_timer(e, down_time(e));
			if (e->status == 3 || e->status == 4)
				e->timer += 600;               // 0x4a6b80
			e->slv = 1;
			return;
		}
		throes_or_die(e);
		return;
	case 1:
		if (check_damage(e)) {
			hurt_on_floor(e);
			if (!is_dead(e)) { e->slv = 3; set_timer(e, 90); return; }
			throes_or_die(e);
			return;
		}
		if (reduce_timer(e, ticks) > 0 || p->stomping) {
			if (!(e->flags & 0x2000) || p->stomping)
				return;
			// 0x4c6b99: face down, on each of these marks it crawls off (0x4c4280, 0.8)
			if (e->kind == EN_KIND_SCU && e->lie == 0 && s_diff > 0 && rnd() < stay_down_probability()) {
				go(e, SCU_CRAWL);
				return;
			}
			if (e->anim != A_WRITHE + e->lie) {
				if (rnd() * 200.0f < hp_rate(e) + 100.0f)
					pose(e, A_WRITHE + e->lie);
			} else if (rnd() * 100.0f > hp_rate(e)) {
				pose(e, A_LIE + e->lie);
			}
			add_hp(e, 10.0f);
			return;
		}
		if (s_diff == 0) {
			pose(e, A_LIE + e->lie);
			e->hp = 0.0f;
			start_dying(e);
			return;
		}
		add_hp(e, 50.0f);
		if (e->kind == EN_KIND_SCU && (e->type == 0xff || (e->lie == 0 && rnd() < stay_down_probability()))) {
			go(e, SCU_CRAWL);
			return;
		}
		if (e->kind == EN_KIND_SCU && !can_stand(e)) {
			go(e, SCU_CRAWL);
			return;
		}
		stand_up(e);
		e->slv = 2;
		return;
	case 2:
		if (!e->anim_end)
			return;
		e->flags &= ~0x10000u;
		size_upright(e, false);
		go(e, sight_check(e, p, dt) > 0 ? SCU_CHASE : SCU_PRECAUTION);
		return;
	case 3:
		if (check_damage(e)) {
			hurt_on_floor(e);
			if (is_dead(e)) { throes_or_die(e); return; }
			set_timer(e, 90);
			return;
		}
		if (e->hb != 0.0f || reduce_timer(e, ticks) > 0)
			return;
		if (s_diff == 0) { e->hp = 0.0f; start_dying(e); return; }
		if (e->type == 0xff) { e->slv = 1; return; }
		if (p->stomping) { e->slv = 6; return; }
		add_hp(e, 50.0f);
		stand_up(e);
		e->slv = 2;
		return;
	case 4:
		// 0x4c6900 sub-state 4, the throes: the body lies as it fell. Each blow on it (the spray's,
		// attacks 8 and 9, ends it, 0x4a5e20) knocks it back the less the more it has taken
		// ((max - n) / (max + 1) of the hit-back, 0x4a8e70) and waits 200 ticks again; it dies after
		// max blows, a kick or stomp, or once the wait runs out
		if (!check_damage(e)) {
			if (reduce_timer(e, ticks) > 0)
				return;
			start_dying(e);
			return;
		}
		if (e->last_atk == 8 || e->last_atk == 9) {
			reset_damage(e);
			start_dying(e);
			return;
		}
		reduce_hp(e);
		set_hitback(e);
		e->hb *= (float)(e->cnt_max - e->cnt) / (float)(e->cnt_max + 1);
		e->cnt++;
		if (e->cnt < e->cnt_max && !(e->last_atk >= 31 && e->last_atk <= 40)) {
			set_timer(e, 200);
			return;
		}
		start_dying(e);
		return;
	case 6:
		if (check_damage(e)) { hurt_on_floor(e); e->slv = 3; set_timer(e, 90); return; }
		if (p->stomping)
			return;
		add_hp(e, 50.0f);
		stand_up(e);
		e->slv = 2;
		return;
	}
}

// 0x4c5800 enSCUCtrlCrawl: scuttles along the floor, grabbing at James' legs (attack 43).
static void scu_crawl(Enemy* e, const EnPlayer* p, float dt)
{
	int ticks = (int)(dt * 60.0f + 0.5f);
	if (check_damage(e)) {
		if (e->slv == 2 || e->slv <= 0 || e->slv >= 0xfe) {
			reset_damage(e);
		} else if (sprayed(e)) {
			reduce_hp(e);                // writhes for three seconds
			pose(e, A_WRITHE);
			set_timer(e, 180);
			e->vx = e->vz = 0.0f;
			e->slv = 6;
		} else {
			hurt_on_floor(e);
			e->vx = e->vz = 0.0f;
			if (is_dead(e)) { go(e, SCU_DOWN); e->slv = 4; death_throes(e); return; }
			e->slv = 5;
			set_timer(e, 10);
		}
	}
	int seen = sight_check(e, p, dt);
	switch (e->slv) {
	case 0:
		pose(e, A_CRAWL);
		size_lying(e, false);
		e->path_angle = e->yaw;
		{
			float a = rnd_signed(-PI / 2.0f, 0.5f) + e->yaw;
			e->tx = e->x + sinf(a) * 1000.0f;
			e->tz = e->z + cosf(a) * 1000.0f;
		}
		set_timer(e, (int)((1.0f + rnd_signed(-0.5f, 0.5f)) * 180.0f));
		// 0x4c5800: below normal it never homes on James; from normal on its first grab, landed or not
		// (0x544870 marks it done either way), sets the same bit, so it dashes to its own points too
		e->flags |= 0x200;
		e->attacking = s_diff >= 2;
		e->attack_hit = false;
		e->slv = 1;
		// fall through
	case 1: {
		if (s_diff == 0 && !(e->type & 0x18))
			e->life -= dt;
		e->crawl_snd -= dt * 60.0f;
		if (e->crawl_snd <= 0.0f) {
			e->crawl_snd = 20.0f;
			play_at(e, 12009 + (int)(rnd() * 5.99f));
		}
		// attack 43: kind 3, ap 5, reach 250 in front, armed all through the dash on normal and up.
		// Once it connects (0x4a6000 returns 1 and clears the armed bit) 0x4c5800 arms it again and
		// sets +0x10 bit 0x200, so the figure stops homing on James within 600 and dashes on to its
		// own point: one grab per pass. Until 2026-10-31 the port kept steering it at his feet, and
		// it grabbed him again each time his second of immunity ran out.
		if (e->attacking && !e->maria_hit) {
			blow_others(e, 43, 250.0f + e->size, 0.6f, 5.0f);
			e->maria_hit = false;       // rearmed every frame, like the grab on James
		}
		if (e->attacking && p->alive) {
			float fx = sinf(e->yaw), fz = cosf(e->yaw);
			float dx = p->x - e->x, dz = p->z - e->z;
			float along = dx * fx + dz * fz, side = fabsf(dx * fz - dz * fx);
			bool in = along > 0.0f && along < 250.0f + e->size && side < 200.0f;
			if (in && !e->attack_hit)
				hit_james(p, 43, 5.0f, e);
			e->attack_hit = in;             // one grab a pass, not one a frame
		}
		if (hypotf(e->tx - e->x, e->tz - e->z) < 400.0f || chance(0.002f, dt)) {
			float a = rnd_signed(-PI / 2.0f, 0.5f) + e->yaw;
			e->tx = e->x + sinf(a) * 1000.0f;
			e->tz = e->z + cosf(a) * 1000.0f;
		}
		if (p->stomping && e->p_dist < 1000.0f) {
			e->vx = e->vz = 0.0f;
			set_timer(e, (int)((1.0f + rnd_signed(-0.5f, 0.5f)) * 180.0f));
			e->slv = 3;
			return;
		}
		if (reduce_timer(e, ticks) <= 0) {
			e->vx = e->vz = 0.0f;
			if ((e->type & 0x10) && !(e->type & 0x20) && e->p_dist < 2000.0f && can_stand(e)) {
				e->type &= ~0x18;
				stand_up(e);
				e->slv = 2;
				return;
			}
			if ((seen != 3 && rnd() >= 0.02f) || (e->type & 0x30) || e->type == 0xff) {
				if (rnd() < 0.1f) {
					pose(e, A_WRITHE);
					set_timer(e, (int)((1.0f + rnd_signed(-0.5f, 0.5f)) * 180.0f));
					e->slv = 4;
					return;
				}
				if (e->life >= 0.0f) {
					set_timer(e, (int)((1.0f + rnd_signed(-0.5f, 0.5f)) * 180.0f));
					e->slv = 3;
					add_hp(e, 10.0f);
					return;
				}
			} else if (e->life >= 0.0f && !can_stand(e)) {
				set_timer(e, 60);
				return;
			} else if (e->life >= 0.0f) {
				add_hp(e, 10.0f);
				stand_up(e);
				e->slv = 2;
				return;
			}
			pose(e, A_LIE);
			e->hp = 0.0f;
			start_dying(e);
			return;
		}
		if (!(e->flags & 0x200) && e->p_dist < 600.0f) {
			e->mark_angle = dir_to(e->x, e->z, p->x, p->z);
		} else if (steer(e, e->tx, e->tz)) {
			e->tx = e->x + sinf(e->mark_angle) * 1000.0f;
			e->tz = e->z + cosf(e->mark_angle) * 1000.0f;
		}
		approach_angle(&e->path_angle, e->mark_angle, turn_rate() * dt * 60.0f);
		e->yaw = e->path_angle;
		float r = crawl_rate(e);
		e->rate = r;
		e->vx = sinf(e->yaw) * r * 1500.0f;
		e->vz = cosf(e->yaw) * r * 1500.0f;
		return;
	}
	case 2:
		if (!e->anim_end)
			return;
		e->flags &= ~0x10000u;
		size_upright(e, false);
		e->flags &= ~0x200u;
		go(e, seen > 0 ? SCU_CHASE : SCU_PRECAUTION);
		return;
	case 3:
		// resting flat on the floor between dashes
		if (s_diff == 0 && !(e->type & 8))
			e->life -= dt;
		e->rate = 0.0f;
		if (reduce_timer(e, ticks) > 0 || p->stomping)
			return;
		if ((seen > 1 || e->hp >= e->hp_max) && !(e->type & 0x30) && e->type != 0xff && s_diff > 0 && can_stand(e)) {
			add_hp(e, 50.0f);
			stand_up(e);
			e->slv = 2;
			return;
		}
		if (rnd() < 0.1f) {
			pose(e, A_WRITHE);
			set_timer(e, (int)((1.0f + rnd_signed(-0.5f, 0.5f)) * 180.0f));
			e->slv = 4;
			return;
		}
		e->slv = 0;
		return;
	case 4:
		if (reduce_timer(e, ticks) > 0)
			return;
		add_hp(e, 10.0f);
		if (e->life < 0.0f) { pose(e, A_LIE); e->hp = 0.0f; start_dying(e); return; }
		if (rnd() * 100.0f < hp_rate(e)) {
			e->slv = 0;
		} else {
			set_timer(e, (int)((1.0f + rnd_signed(-0.5f, 0.5f)) * 180.0f));
			e->slv = 3;
		}
		return;
	case 5:
		if (e->hb == 0.0f && reduce_timer(e, ticks) <= 0) {
			e->flags &= ~0x200u;        // 0x4c5800 sub-state 5: homes on James again after the fall
			go(e, SCU_DOWN);
		}
		return;
	case 6:
		if (reduce_timer(e, ticks) > 0)
			return;
		pose(e, A_LIE);
		set_timer(e, (int)((1.0f + rnd_signed(-0.5f, 0.5f)) * 180.0f));
		e->slv = 3;
		return;
	case 0xff:
		pose(e, A_TO_CRAWL);
		size_lying(e, false);
		e->slv = 0xfe;
		return;
	case 0xfe:
		if (e->anim_end)
			e->slv = 0;
		return;
	}
}

// Dead for good: the Enemy_List id goes into the killed bits, and the results screen and the ending
// score count the kill by the attack that ended it (0x53a220, 0x539760).
// enDyingExec also rolls for a regeneration: Lying Figures, Mannequins, creepers, nurses (and the
// Mandarin) spawned alive come back with chance {0.1, 0.1, 0.2, 0.4} (control 6, 0x4aa760, which
// revives them once James has been 30000 away and comes within 15000 again); half the Lying
// Figures come back crawling (status 7). The port brings them back the next time the room loads.
static void mark_killed(const Enemy* e)
{
	static const float regen[5] = { 0.1f, 0.1f, 0.2f, 0.4f, 0.8f };
	if (e->status != 5)
		prog_stat_kill(e->last_atk);   // not the bodies placed dead
	if (e->list_id < 0 || e->list_id >= MAX_LIST)
		return;
	if (e->kind != EN_KIND_RED && e->status < 5 && rnd() < regen[s_diff]) {
		s_regen[e->list_id] = (u8)((e->kind == EN_KIND_SCU && rnd() < 0.5f ? 7 : e->status) + 1);
		return;
	}
	s_killed[e->list_id >> 5] |= 1u << (e->list_id & 31);
}

// 0x4a96c0 enDyingExec: the body stays where it fell. The PC can bring some back later (ctrl 6,
// enWaitRegenerate); the port marks the Enemy_List id as killed instead.
static void scu_dying(Enemy* e)
{
	if (e->slv == 0) {
		e->attacking = false;
		e->vx = e->vz = 0.0f;
		pose(e, A_LIE + e->lie);
		if (e->kind == EN_KIND_SCU && e->type == 0x40)
			ev_flag_set(41, true);       // the first monster, however it went down (0x4c6614)
		mark_killed(e);
		e->dead_flag = true;
		e->slv = 1;
	}
}

// ---------------------------------------------------------------- per-frame

// The column enMoveExec registers for the characters' push (clSetCharaHitColumn 0x4a91f0, its
// first column): radius size (EnLOCAL +0x70), from the feet up by tall (+0x78), with the kind's
// weight (EnLOCAL +5, set by the init: Lying Figure 0x4c46c0, Mannequin 0x4c15c0 and nurse
// 0x4ba1e0 2, creeper 0x4ae1f0 1). The dead have none (enMoveExec returns before it once
// enDyingExec 0x4a96c0 sets +0x148 bit 2). The PC centres it on the root bone (0x4a7370, bone
// 0x8927f0[kind]) once an anime has played 10 frames; in these kinds' anims the root stays within
// 70 units of the feet point, lying or standing, so the port keeps it on the feet.
// Port: these and Pyramid Head so far; the other kinds keep move_exec's stop.
static bool push_column(const Enemy* e, float* r, int* weight)
{
	if (!e->used || !enemy_alive(e))
		return false;
	int w;
	switch (e->kind) {
	case EN_KIND_SCU: case EN_KIND_MKN: case EN_KIND_NSE: w = 2; break;
	case EN_KIND_EDI: w = 3; break;      // 0x4b0ed0
	case EN_KIND_IKE: w = 3; break;      // 0x4b8700
	case EN_KIND_RED:                  // 0x4bf2d0: 3; not while he holds James up (bit 8)
		if (e->ctrl != 1 || combat_held())
			return false;
		w = 3;
		break;
	case EN_KIND_PAP:                  // 0x4b6390: 3; not from the lunge that caught James till it is over (bit 8)
		if (e->mlv == PAP_ATTACK && e->attack_hit && (e->slv > 1 || combat_held()))
			return false;
		w = 3;
		break;
	default: return false;             // a creeper's has no radius (+0x10 bit 0x10): James walks over them
	}
	if (e->size <= 0.0f)
		return false;
	if (r) *r = e->size;
	if (weight) *weight = w;
	return true;
}

// enMoveExec 0x4a9e60: size easing, root motion, crawl velocity, hit-back and the room.
static void move_exec(Enemy* e, float adv, float dt)
{
	// the size eases 25 units a PC frame (0x63887c, not scaled by the frame time). It moved 25 a
	// second until 2026-10-31, so a body that fell took 3 s, not 0.1 s, to spread to its lying size
	float step = pc_frames(dt) * 25.0f;
	if (e->size != e->new_size) {
		float d = e->new_size - e->size;
		e->size += d > step ? step : d < -step ? -step : d;
	}
	float tstep = dt * 30.0f * 20.0f;            // tall eases 20 units per 1/30 s
	if (e->tall != e->new_tall) {
		float d = e->new_tall - e->tall;
		e->tall += d > tstep ? tstep : d < -tstep ? -tstep : d;
	}
	float mx = e->vx * dt, mz = e->vz * dt;
	// Foot root motion (0x4a7a20): the Lying Figure's walk and staggers (0x4c3c20 anime 1, 11, 12),
	// the Mannequin's walk, both attacks (a lunge of about 500) and staggers (0x4c1020 anime 1, 3, 4,
	// 11, 12). Average units per animation frame, measured from the .anm files.
	float stride = 0.0f;
	if (e->kind == EN_KIND_NSE)      // 0x4b9c80: anime 1, 3, 4, 11, 12 (pair 12/13 at 0x8927a0)
		stride = e->anim == A_WALK ? 10.8f : e->anim == 3 ? 6.9f : e->anim == 4 ? 13.0f :
		         e->anim == 11 ? -11.9f : e->anim == 12 ? 8.5f : 0.0f;
	else if (e->kind == EN_KIND_TYU)
		stride = 0.0f;                 // moves by its velocity (EnLOCAL +0x34)
	else if (e->kind == EN_KIND_RED)
		stride = e->anim == 1 ? 14.3f : 0.0f;   // feet 12/13 (0x892790), measured from red.anm
	else if (e->kind == EN_KIND_PAP)
		stride = e->anim == 1 ? 20.8f : 0.0f;   // feet 20 / 24 (0x8927b0)
	else if (e->kind == EN_KIND_ONI)
		stride = e->anim == 1 ? 9.6f : 0.0f;    // feet 12 / 13 (0x892798)
	else if (e->kind == EN_KIND_ARM)
		// a planted hand: about 590 a step. 0x4a6e40 holds the body to the planted hand, in the strikes (4, 5)
		// as in the steps (2, 3): their hand bones have the same keys (arm.anm, bones 11 and 12). A strike
		// that lands and the forced step after it carry the body past James and out of its 120 degrees.
		// (They stayed in place from 2026-11-13 to 2026-11-23: what had kept it on James was the stop.)
		stride = e->anim >= 2 && e->anim <= 5 ? 34.7f : 0.0f;
	else if (e->anim == 0 || e->anim == A_WALK)
		stride = e->kind == EN_KIND_MKN ? MKN_WALK_STRIDE : SCU_WALK_STRIDE;
	else if (e->kind == EN_KIND_MKN)
		stride = e->anim == 3 || e->anim == 4 ? 14.7f : e->anim == 11 ? -12.5f : e->anim == 12 ? 13.8f : 0.0f;
	else
		stride = e->anim == 11 ? -10.7f : e->anim == 12 ? 7.1f : 0.0f;
	if (stride != 0.0f) {
		mx += sinf(e->yaw) * adv * stride;
		mz += cosf(e->yaw) * adv * stride;
	}
	if (e->hb != 0.0f) {
		// the hit-back halves each PC frame and the body moves by what is left (0x4a9e60 +0x54,
		// dropped below 1): over this frame's share of PC frames it moves by what the halvings take
		float left = e->hb * powf(0.5f, pc_frames(dt));
		mx += e->hbx * (e->hb - left);
		mz += e->hbz * (e->hb - left);
		e->hb = left < 1.0f ? 0.0f : left;
	}
	if (mx == 0.0f && mz == 0.0f)
		return;
	float nx = e->x + mx, nz = e->z + mz;
	// Port stand-in for the kinds without a push column yet (push_column): an upright enemy stops at
	// James' collision radius (130) plus its own. The others meet James in enemy_push_apart, as on
	// the PC, whose enMoveExec never looks at him. Not the Mandarin: it hangs under the floor and
	// James walks over it. The stop put it back on a ring 370 from him at every step towards him, so
	// it slid along with him at his speed and stayed in its strike's reach (console, 2026-11-13).
	float mind = 130.0f + e->size * 0.8f;
	float dx = nx - s_px, dz = nz - s_pz, d = sqrtf(dx * dx + dz * dz);
	if (!push_column(e, NULL, NULL) && e->kind != EN_KIND_ARM && e->kind != EN_KIND_TYU && e->kind != EN_KIND_RED && e->kind != EN_KIND_PAP && d < mind && d < hypotf(e->x - s_px, e->z - s_pz) &&
	    !enemy_is_down(e)) {
		if (d < 1.0f) return;
		nx = s_px + dx / d * mind;
		nz = s_pz + dz / d * mind;
	}
	if (s_col && !(e->kind == EN_KIND_RED && e->mlv == RED_LEAVE && e->slv >= 6)) {
		float ny;
		if (e->kind == EN_KIND_PAP) {
			col_push(s_col, &nx, &nz, e->y, e->tall, e->size);    // 0x4a9e60 leaves his kind out: walls of his own
		} else {
			// 0x4a9e60: only a wall ahead stops it, its size short of it along its way; nothing holds its
			// sides, so a corner does not catch it. From behind its back to twice its size ahead:
			box_clip(e->x, e->z, &nx, &nz, e->size);
			float vx = nx - e->x, vz = nz - e->z, d = hypotf(vx, vz);
			if (d < 1e-3f)
				return;
			float far = 2.0f * e->size + d, ux = vx / d, uz = vz / d, y = e->kind == EN_KIND_ARM ? e->y + 50.0f : e->y - 50.0f;
			float bx = e->x - ux * far, bz = e->z - uz * far, ax = e->x + ux * far, az = e->z + uz * far;
			int wall, back;
			float t = col_ray(s_col, bx, bz, ax, az, y, -1, &wall);
			if (t >= 0.0f && t * 2.0f * far < 3.0f * e->size + d) {
				int skip = wall >= 0 && !col_wall(s_col, (u32)wall)->one_sided ? wall : -1;
				if (col_ray(s_col, ax, az, e->x, e->z, y, skip, &back) >= 0.0f)
					return;                       // the back of another wall right behind it: stays
				float off = far * e->size / (d + e->size) * 0.5f;
				nx = bx + ux * (t * 2.0f * far - off), nz = bz + uz * (t * 2.0f * far - off);
			}
		}
		if (col_floor(s_col, nx, nz, e->y, 200.0f, &ny)) {
			e->x = nx, e->z = nz, e->y = ny;
		}
	} else {
		e->x = nx, e->z = nz;
		float ny;
		if (s_col && e->slv < 9 && col_floor(s_col, nx, nz, e->y, 200.0f, &ny))
			e->y = ny;
	}
}

// Footsteps on the walk cycle (0x4c3c20 / 0x4c1020: frames 2 and 18 of the Lying Figure's walk,
// 2 and 17 of the Mannequin's) and the idle noises (enSCUSoundLife 0x4c4350, Mannequin 0x4c1490):
// +0xa0 counts the PC frames up to 300, 10 s, then a noise comes at once while standing and with a
// chance of 0.2 a second otherwise. The count went by 60 Hz ticks until 2026-10-31, every 5 s.
// Whether the walk's frame went past the footstep's frame s between a (last frame) and b (now), on a
// cycle of len frames. Played backward (stepping back after an attack) the frame goes down: that is not
// a wrap, which had every frame go round the whole cycle and play both footsteps, a burst of them.
static bool step_passed(float a, float b, float len, float s)
{
	if (b >= a)
		return a < s && b >= s;
	if (a - b > len * 0.5f)                  // wrapped forward past the end
		return (a < s && s < len) || b >= s;
	return b < s && a >= s;                  // backward
}

static void sounds(Enemy* e, float f0, float dt)
{
	if (e->kind == EN_KIND_NSE) {
		// footsteps on walk frames 1 and 18 (0x4b9c80, SE 0x2f44); the radio-like breathing every
		// second at 0.6 volume (0x4ba090, 0x2f47..0x2f4a)
		if (e->anim == A_WALK) {
			float a = f0 - NSE_ANIM[1].start, b = e->frame - NSE_ANIM[1].start;
			float len = NSE_ANIM[1].end - NSE_ANIM[1].start + 1;
			if (step_passed(a, b, len, 1.0f) || step_passed(a, b, len, 18.0f))
				play_at(e, 12100);
		}
		e->sound_wait += dt * 60.0f;
		if (e->sound_wait >= 60.0f && e->mlv != NSE_DYING) {
			e->sound_wait = 0.0f;
			float pos[3] = { e->x, e->y, e->z };
			sfx_play_at(12103 + (int)(rnd() * 3.99f), 0.6f, pos);
		}
		return;
	}
	bool mkn = e->kind == EN_KIND_MKN;
	if (e->anim == A_WALK || e->anim == 0) {
		const ScuAnim* t = &anim_tab(e)[e->anim];
		float a = f0 - t->start, b = e->frame - t->start;
		float s1 = 2.0f, s2 = mkn ? 17.0f : 18.0f, len = t->end - t->start + 1;
		if (step_passed(a, b, len, s1) || step_passed(a, b, len, s2))
			play_at(e, mkn ? 12500 : 12019);
	}
	// the Lying Figure's comes from these states only (0x4c4350's callers): none while it waits, crawls or lies
	if (!mkn && e->mlv != SCU_WANDER && e->mlv != SCU_PRECAUTION && e->mlv != SCU_CHASE && e->mlv != SCU_BACKWARD &&
	    e->mlv != SCU_ATTACK)
		return;
	e->sound_wait += pc_frames(dt);
	if (e->sound_wait < 300.0f || e->mlv == (mkn ? MKN_DYING : SCU_DYING) || (mkn && e->mlv == MKN_STAY))
		return;
	if (e->anim != A_STAND && rnd() >= dt * 0.2f)
		return;
	play_at(e, mkn ? 12505 + (int)(rnd() * 3.99f) : 12001 + (int)(rnd() * 7.99f));
	e->sound_wait = 0.0f;
}

// 0x4c3c20: while the spit (anime 3) is past its frame 10 and short of 20, a puff of acid each frame
// (0x4a4580, mist_poison) from 700 up the body along its facing, 2500 long in the open areas
// (0x494d80) and 1250 elsewhere, tipped by half of James' height above it. Grey 0x80, or 0x18 in the
// dark with the flashlight off (0x4a4580 makes it 0x30 there while 0x507e00 finds the light on the
// enemy it follows, not ported).
static void acid(Enemy* e, const EnPlayer* p, float dt)
{
	float f = e->frame - SCU_ANIM[A_ATTACK].start;
	if (e->kind != EN_KIND_SCU || e->anim != A_ATTACK || f <= 10.0f || f >= 20.0f) {
		e->acid_acc = 0.0f;
		return;
	}
	float len = town_stage() ? 2500.0f : 1250.0f;
	float pos[3] = { e->x, e->y - 700.0f, e->z };
	float vec[3] = { sinf(e->yaw) * len, (p->y - e->y) * 0.5f, cosf(e->yaw) * len };
	u8 grey = light_index(p) == 3 ? 0x18 : 0x80;
	for (e->acid_acc += dt * 30.0f; e->acid_acc >= 1.0f; e->acid_acc -= 1.0f)
		mist_poison(pos, vec, grey);
}

static void scu_update(Enemy* e, const EnPlayer* p, float dt)
{
	e->p_dist = hypotf(p->x - e->x, p->z - e->z);
	if (e->ctrl == 4 && e->type == 0x41) {
		// 0x4c4500 event control: the walk's own root motion (0x4a9e60) and its sounds (0x4c3c20)
		float f0 = e->frame;
		move_exec(e, anim_step(e, dt), dt);
		sounds(e, f0, dt);
		return;
	}
	if (e->ctrl != 1)
		return;
	switch (e->mlv) {
	case SCU_WANDER: scu_wander(e, p, dt); break;
	case SCU_PRECAUTION: scu_precaution(e, p, dt); break;
	case SCU_CHASE: scu_chase(e, p, dt); break;
	case SCU_BACKWARD: scu_backward(e, p, dt); break;
	case SCU_AMBUSH: scu_ambush(e, p, dt); break;
	case SCU_WAITCAR:
		// 0x4c5740: writhes, silent and not to be hit, until James is within 2000; then faces him and crawls
		if (e->slv == 0) { pose(e, A_WRITHE); e->slv = 1; }
		reset_damage(e);
		if (e->p_dist < 2000.0f) {
			e->yaw = e->path_angle = e->mark_angle = dir_to(e->x, e->z, p->x, p->z);
			go(e, SCU_CRAWL);
		}
		break;
	case SCU_CRAWL: scu_crawl(e, p, dt); break;
	case SCU_ATTACK: scu_attack(e, p, dt); break;
	case SCU_DAMAGE: scu_damage(e, p, dt); break;
	case SCU_CONFUSE: dazed(e, dt); break;
	case SCU_DOWN: scu_down(e, p, dt); break;
	case SCU_DYING: scu_dying(e); break;
	}
	float f0 = e->frame;
	float adv = anim_step(e, dt);
	move_exec(e, adv, dt);
	sounds(e, f0, dt);
	acid(e, p, dt);
}


// ---------------------------------------------------------------- Mannequin (kind 0x201, chr/mkn)
//
// PC en_mkn code: 0x4c3890 control main, 0x4c3790 automatic, 0x4c15c0 init, states 0x4c18f0 stay,
// 0x4c1bb0 event, 0x4c1cd0 / 0x4c20f0 drop from above, 0x4c2420 wander, 0x4c2860 precaution,
// 0x4c2950 chase, 0x4c2a90 circle, 0x4c2c70 attack, 0x4c2e20 damage, 0x4c3030 confuse,
// 0x4c3250 down. Damage, down and dying share the Lying Figure code above (same en_common logic).

static float mkn_walk_rate(const Enemy* e, const EnPlayer* p)   // 0x4c11d0
{
	static const float t[5] = { 0.7f, 0.8f, 1.0f, 1.4f, 1.5f };
	float r = t[s_diff] * (hp_rate(e) * 0.005f + 0.5f);       // not the Lying Figure's 0.004, 0.6
	int li = light_index(p);
	if (li <= 1 && s_diff >= 2) r *= 1.2f;
	else if (li == 3 && s_diff <= 2) r *= 0.8f;
	return r;
}

static float mkn_turn_rate(const EnPlayer* p)                  // 0x4c1350
{
	static const float t[5] = { 0.5f, 0.8f, 1.0f, 1.2f, 1.5f };
	return t[s_diff] * (light_index(p) == 3 ? 0.5f : 1.0f) * 0.05235988f;
}

static float mkn_attack_rate(const Enemy* e)                   // 0x4c12f0
{
	static const float t[5] = { 0.5f, 0.8f, 1.0f, 1.2f, 1.5f };
	return t[s_diff] * (hp_rate(e) * 0.0025f + 0.75f);
}

// 0x4c0eb0: does a standing-still mannequin react? 0 no, 1 wake up, 2 strike at once. It needs a
// clear line and James within 500 in height; in the dark it reacts to the flashlight pointed at it
// within 2250 (40 degrees), and to anything within 900.
static int mkn_wake(const Enemy* e, const EnPlayer* p)
{
	if (fabsf(p->y - e->y) > 500.0f || !p->alive || !line_of_sight(e, p))
		return 0;
	float d = e->p_dist;
	int li = light_index(p);
	bool near = false;
	if (li == 0) {
		if (d > 3500.0f)
			return 0;
		near = true;
	} else if (!p->light) {
		float a = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw));
		near = d <= 1250.0f && a <= PI / 2.0f;
	} else {
		float a = fabsf(wrap(p->yaw + PI - dir_to(e->x, e->z, p->x, p->z)));
		near = d <= 2250.0f && a <= 0.6981317f;
	}
	if (!near)
		return d < 900.0f ? 1 : 0;
	return d < 1000.0f && (p->maria || !combat_busy()) ? 2 : 1;
}

// attacks 44 (anime 3, arm swing) / 45 (anime 4, kick): kind 2, ap 18, sp 10, reach 400, frames 19..22
static void mkn_attack_hit(Enemy* e, const EnPlayer* p)
{
	float f = e->frame - MKN_ANIM[e->anim].start;
	if (!e->attacking || f < 19.0f || f > 22.99f)
		return;
	blow_others(e, e->anim == 3 ? 44 : 45, 700.0f, 1.0f, 18.0f);
	if (e->attack_hit || !p->alive)
		return;
	float dx = p->x - e->x, dz = p->z - e->z;
	float d = sqrtf(dx * dx + dz * dz);
	float a = fabsf(wrap(atan2f(dx, dz) - e->yaw));
	// reach 400 is measured from the striking limb (shGetEnemyMKNAttackPos, not ported): about 300
	// out from the body, plus James' radius
	if (d < 400.0f + 300.0f + 130.0f && a < 1.0f) {
		e->attack_hit = true;
		hit_james(p, e->anim == 3 ? 44 : 45, 18.0f, e);
	}
}

static void mkn_stay(Enemy* e, const EnPlayer* p, float dt)
{
	(void)dt;
	if (check_damage(e)) {
		size_upright(e, false);
		go(e, SCU_DAMAGE);
		return;
	}
	switch (e->slv) {
	case 0: {
		// frozen in one of the two attack poses (local table {3, 0..17}, {4, 0..17})
		int a = rnd() < 0.5f ? 3 : 4;
		anim_set(e, a);
		e->frame = MKN_ANIM[a].start + rnd() * 17.0f;
		e->rate = 0.0f;
		e->slv = 2;
		return;
	}
	case 1: case 2: {
		int w = mkn_wake(e, p);
		if (w == 2) {
			comm_add(e->x, e->z, 1000.0f, 2, 2);
			if (e->type == 0) e->type = 1;
			go(e, SCU_ATTACK);
			return;
		}
		if (w == 1) {
			set_timer(e, 0);
			e->slv = 3;
		} else if (comm_heard_kind(e, 2)) {
			set_timer(e, 90);
			e->slv = 3;
		}
		return;
	}
	case 3:
		if (reduce_timer(e, (int)(dt * 60.0f + 0.5f)) > 0)
			return;
		comm_add(e->x, e->z, 1000.0f, 2, 2);
		e->rate = 1.0f;
		e->path_angle = e->yaw;
		e->attacking = true;
		new_blow(e);
		e->slv = 4;
		return;
	case 4:
		mkn_attack_hit(e, p);
		e->mark_angle = dir_to(e->x, e->z, p->x, p->z);
		approach_angle(&e->yaw, e->mark_angle, 0.01745f * dt * 60.0f);
		e->path_angle = e->yaw;
		if (!e->anim_end)
			return;
		e->attacking = false;
		if (e->type == 0) e->type = 1;
		go(e, SCU_PRECAUTION);
		return;
	}
}

// 0x4c2420: walks to points 1500 away, keeping within 5000 of its start.
static void mkn_wander(Enemy* e, const EnPlayer* p, float dt)
{
	if (check_damage(e)) { go(e, SCU_DAMAGE); return; }
	switch (e->slv) {
	case 0:
		e->stx = e->x, e->stz = e->z;
		pose(e, A_WALK);
		e->rate = mkn_walk_rate(e, p);
		e->path_angle = e->yaw;
		e->tx = e->x + sinf(e->yaw) * 1500.0f;
		e->tz = e->z + cosf(e->yaw) * 1500.0f;
		e->slv = 1;
		// fall through
	case 1: {
		if (e->type > 1 || hypotf(e->stx - e->x, e->stz - e->z) <= 5000.0f) {
			// one roll a PC frame: below 0.02 a new point, below 0.021 a stop to stand
			float r = rnd(), k = pc_frames(dt);
			if (hypotf(e->tx - e->x, e->tz - e->z) < 600.0f || r < 0.02f * k) {
				float a = (rnd() - 0.5f) * (PI / 2.0f) + e->yaw;
				e->tx = e->x + sinf(a) * 1500.0f;
				e->tz = e->z + cosf(a) * 1500.0f;
				if (e->type < 2 && hypotf(e->tx - e->stx, e->tz - e->stz) > 5000.0f) {
					a = e->yaw + ((rnd() < 0.5f) ? PI / 2.0f : -PI / 2.0f);
					e->tx = e->x + sinf(a) * 1500.0f;
					e->tz = e->z + cosf(a) * 1500.0f;
				}
			} else if (r < 0.021f * k) {
				pose(e, A_STAND);
				e->slv = 3;
			}
		} else {
			e->tx = e->stx, e->tz = e->stz;
			set_timer(e, 300);
			e->slv = 2;
		}
		break;
	}
	case 2:
		// 0x4c2420 sub-state 2, back toward home: within 5000 again, or after its 300 ticks (the
		// place it gave up at becomes home), it wanders on; meanwhile 0.01 a PC frame to stop
		e->rate = mkn_walk_rate(e, p);
		if (hypotf(e->stx - e->x, e->stz - e->z) < 5000.0f) {
			e->slv = 1;
		} else if (reduce_timer(e, ticks60(dt)) <= 0) {
			e->stx = e->x, e->stz = e->z;
			e->slv = 1;
		} else if (chance(0.01f, dt)) {
			pose(e, A_STAND);
			e->slv = 3;
		}
		break;
	case 3:
		if (!e->anim_end)
			break;
		pose(e, A_WALK);
		e->rate = mkn_walk_rate(e, p);
		e->slv = 1;
		break;
	}
	if (e->slv != 3) {
		if (steer(e, e->tx, e->tz)) {
			e->tx = e->x + sinf(e->mark_angle) * 1500.0f;
			e->tz = e->z + cosf(e->mark_angle) * 1500.0f;
		}
		approach_angle(&e->path_angle, e->mark_angle, mkn_turn_rate(p) * dt * 60.0f);
		e->yaw = e->path_angle;
	}
	recover_endurance(e, dt);
	int seen = sight_check(e, p, dt);
	if (seen == 3) { if (e->loops > 0) go(e, SCU_ATTACK); }
	else if (seen == 2) go(e, SCU_CHASE);
	else if (seen == 1) go(e, SCU_PRECAUTION);
}

static void mkn_precaution(Enemy* e, const EnPlayer* p, float dt)   // 0x4c2860
{
	if (check_damage(e)) { go(e, SCU_DAMAGE); return; }
	if (e->slv == 0) {
		pose(e, A_STAND);
		e->path_angle = e->yaw;
		e->slv = 1;
	}
	int seen = sight_check(e, p, dt);
	if (e->anim_end) {
		if (seen == 3) { go(e, SCU_ATTACK); return; }
		if (seen == 1 && e->p_dist > 350.0f) { go(e, SCU_CHASE); return; }
		if (seen == 0) { go(e, SCU_WANDER); return; }
		pose(e, A_STAND);
	}
	e->mark_angle = dir_to(e->x, e->z, p->x, p->z);
	approach_angle(&e->path_angle, e->mark_angle, mkn_turn_rate(p) * dt * 60.0f);
	e->yaw = e->path_angle;
	recover_endurance(e, dt);
}

static void mkn_chase(Enemy* e, const EnPlayer* p, float dt)        // 0x4c2950
{
	if (check_damage(e)) { go(e, SCU_DAMAGE); return; }
	if (e->slv == 0) {
		pose(e, A_WALK);
		e->path_angle = e->yaw;
		e->slv = 1;
	}
	steer(e, p->x, p->z);
	approach_angle(&e->path_angle, e->mark_angle, mkn_turn_rate(p) * dt * 60.0f);
	e->yaw = e->path_angle;
	float off = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw));
	e->rate = mkn_walk_rate(e, p) * (((PI - off) / PI) + 1.0f) * 0.5f;
	recover_endurance(e, dt);
	int seen = sight_check(e, p, dt);
	if (seen == 3) {
		if (e->loops > 0) go(e, SCU_ATTACK);
	} else if (seen == 0) {
		if (e->type < 2 && s_diff > 1) go_raw(e, MKN_CIRCLE);
		else go(e, SCU_WANDER);
	} else if (seen == 2) {
		go(e, SCU_PRECAUTION);
	}
}

// 0x4c2a90: loses sight of James and walks round to come at him from 120 degrees off his facing.
static void mkn_circle(Enemy* e, const EnPlayer* p, float dt)
{
	if (check_damage(e)) { go(e, SCU_DAMAGE); return; }
	if (e->slv == 0) {
		pose(e, A_WALK);
		e->rate = mkn_walk_rate(e, p);
		e->path_angle = e->yaw;
		e->slv = 1;
	}
	float side = wrap(dir_to(p->x, p->z, e->x, e->z) - p->yaw);
	float a = p->yaw + (side >= 0.0f ? 2.0943952f : -2.0943952f);
	float tx = p->x + sinf(a) * 1000.0f, tz = p->z + cosf(a) * 1000.0f;
	steer(e, tx, tz);
	if (hypotf(tx - e->x, tz - e->z) < 500.0f)
		go(e, SCU_CHASE);
	approach_angle(&e->path_angle, e->mark_angle, mkn_turn_rate(p) * dt * 60.0f);
	e->yaw = e->path_angle;
	recover_endurance(e, dt);
	int seen = sight_check(e, p, dt);
	if (seen == 3) { if (e->loops > 0) go(e, SCU_ATTACK); }
	else if (seen == 2) go(e, SCU_CHASE);
	else if (seen == 0 && e->p_dist > 3500.0f) go(e, SCU_WANDER);
}

static void mkn_attack(Enemy* e, const EnPlayer* p, float dt)       // 0x4c2c70
{
	static const float prob[5] = { 0.4f, 0.5f, 0.8f, 0.9f, 1.0f };   // 0x4c1260
	static const float again[5] = { 0.0f, 0.0f, 0.2f, 0.6f, 1.0f };  // 0x4c12b0
	if (check_damage(e)) { e->attacking = false; go(e, SCU_DAMAGE); return; }
	if (e->slv == 0) {
		if (rnd() >= prob[s_diff]) {
			pose(e, A_STAND);
			e->slv = 2;
		} else {
			int a = e->anim == 3 ? 4 : e->anim == 4 ? 3 : (rnd() < 0.5f ? 3 : 4);
			anim_set(e, a);
			e->frame = MKN_ANIM[a].start;
			e->rate = mkn_attack_rate(e);
			e->attacking = true;
			new_blow(e);
			e->slv = 1;
		}
	} else if (e->slv == 1) {
		mkn_attack_hit(e, p);
		if (e->anim_end) {
			e->attacking = false;
			if (rnd() < again[s_diff] && sight_check(e, p, dt) == 3)
				e->slv = 0;
			else
				go(e, SCU_CHASE);
			return;
		}
	} else if (e->anim_end) {
		e->slv = 0;
		if (sight_check(e, p, dt) != 3)
			go(e, SCU_CHASE);
		return;
	}
	e->mark_angle = dir_to(e->x, e->z, p->x, p->z);
	approach_angle(&e->yaw, e->mark_angle, mkn_turn_rate(p) * dt * 60.0f);
	e->path_angle = e->yaw;
	recover_endurance(e, dt);
}

// 0x4c1bb0: the one listed with status 9 (room 205's) lies still, not to be hit or aimed at, until its
// type is 7: EvProgGetLight (0x59b4c0, by 0x4a8750) sets that as James takes the flashlight. Then it
// gets up and comes for him.
static void mkn_event(Enemy* e)
{
	if (e->slv == 0) {
		anim_set(e, 0x1b);
		e->slv = 1;
	} else if (e->slv == 1) {
		reset_damage(e);
		if (e->type != 7)
			return;
		anim_set(e, 0x17);
		set_size(e, 150.0f, 800.0f, false);
		float pos[3] = { e->x, e->y, e->z };
		sfx_play_at(12505 + (int)(rnd() * 3.99f), 1.0f, pos);
		e->type = glb_set() ? 4 : 1;
		e->slv = 2;
	} else if (e->anim_end) {
		reset_damage(e);
		go_raw(e, MKN_PRECAUTION);
	}
}

void enemy_mannequin_wake(void)
{
	for (int i = 0; i < ENEMY_MAX; i++)
		if (s_en[i].used && s_en[i].kind == EN_KIND_MKN && s_en[i].mlv == MKN_EVENT && s_en[i].slv < 2)
			s_en[i].type = 7;
}

// The fall's clip, as slow as the fall is deep (0x6bb34c, 0x6bb348): 1.0 is 0x1000
static float mkn_fall_rate(const Enemy* e, const EnPlayer* p)
{
	float n = sqrtf(fmaxf((p->y - e->y) * 0.18367347f + 0.25f, 0.0f)) - 1.0f;
	return n < 0.5f ? 15.0f : 7.5f / n;
}

// 0x4c1cd0 (status 10) drops off its ledge, 0x4c20f0 (status 11) leaps from where it hides, once James is
// within 4000. The first steers for the point 1000 ahead of him, or behind him where a wall is in the way;
// the second goes straight on at 2000 with 7500 upward. aux[1] is the speed down (EnLOCAL +0xcc).
static void mkn_fall(Enemy* e, const EnPlayer* p, float dt)
{
	bool leap = e->mlv == MKN_FALL2;
	int seg;
	if (check_damage(e)) {
		reduce_hp(e);
		set_hitback(e);
	}
	switch (e->slv) {
	case 0:
		if (e->p_dist >= 4000.0f)
			return;
		anim_set(e, 0x1c);
		set_size(e, 250.0f, 200.0f, false);
		e->aux[1] = leap ? -7500.0f : 0.0f;
		e->rate = leap ? 0.0f : mkn_fall_rate(e, p);
		e->slv = 1;
		return;
	case 1: {
		float vx = sinf(e->yaw) * 2000.0f, vz = cosf(e->yaw) * 2000.0f, was = e->aux[1];
		if (!leap) {
			float ax = sinf(p->yaw) * 1000.0f, az = cosf(p->yaw) * 1000.0f;
			if (s_col && col_ray(s_col, p->x, p->z, p->x + ax, p->z + az, p->y - 900.0f, -1, &seg) >= 0.0f)
				ax = -ax, az = -az;
			vx = p->x + ax - e->x, vz = p->z + az - e->z;
			float d = sqrtf(vx * vx + vz * vz + (p->y - e->y) * (p->y - e->y));
			if (d >= 2500.0f) {
				float h = hypotf(vx, vz);
				vx *= 2500.0f / h, vz *= 2500.0f / h;
			}
		}
		e->aux[1] += 9800.0f * dt;
		if (leap && was < 0.0f && e->aux[1] >= 0.0f)
			e->rate = mkn_fall_rate(e, p);
		float nx = e->x + vx * dt, nz = e->z + vz * dt, fy;
		if (!s_col || col_ray(s_col, e->x, e->z, nx, nz, e->y - 50.0f, -1, &seg) < 0.0f)
			e->x = nx, e->z = nz;
		e->y += e->aux[1] * dt;
		if (p->y - e->y >= 50.0f || e->aux[1] <= 0.0f)
			return;
		if (!s_col || !col_floor(s_col, e->x, e->z, e->y - 500.0f, 1500.0f, &fy))
			fy = p->y;
		if (e->y < fy)
			return;
		// 0x4a58b0: the town at night, 2 its first glb and 3 the other by day
		int g = ev_glb_crd(), snd = g == 2 && ev_flag(251) ? 0x9d3b : g == 3 && !ev_flag(251) ? 0x9d46 : 0;
		float pos[3] = { e->x, fy, e->z };
		if (snd)
			sfx_play_at(snd, 1.0f, pos);
		e->y = fy;
		anim_set(e, 0x1d);
		e->type = 1;
		set_timer(e, 30);
		e->slv = 2;
		return;
	}
	case 2: {
		int left = reduce_timer(e, ticks60(dt));
		if (!e->anim_end || left > 0)
			return;
		anim_set(e, 0x17);
		set_size(e, 150.0f, 800.0f, false);
		add_hp(e, 100.0f);
		e->flags |= 0x10000;                // not to be hit while it gets up (0x4a6440)
		e->slv = 3;
		return;
	}
	case 3:
		if (e->anim_end) {
			e->flags &= ~0x10000u;
			go_raw(e, MKN_CHASE);
		}
		return;
	}
}

// 0x4c3030: dazed by the Hyper Spray. From its third strength on (0x4a6330, below its second too) it strikes
// twice at the nearest other enemy within 1000.
static void mkn_confuse(Enemy* e, const EnPlayer* p, float dt)
{
	if (check_damage(e) && (!sprayed(e) || e->slv < 4 || spray_level() == 2)) {
		e->attacking = false;
		go(e, SCU_DAMAGE);
		return;
	}
	reset_damage(e);
	if (e->slv < 4) {
		if (e->slv == 1 && e->anim_end && s_spray != 0 && (e->foe = dazed_foe(e, 1000.0f)) != NULL) {
			e->slv = 4;
		} else {
			dazed(e, dt);
			return;
		}
	} else if (e->anim_end) {
		e->attacking = false;
		if (++e->slv > 5) { go(e, SCU_PRECAUTION); return; }
	}
	if (!e->attacking) {
		int a = rnd() < 0.5f ? 3 : 4;
		anim_set(e, a);
		e->frame = MKN_ANIM[a].start;
		e->anim_end = false;
		e->rate = mkn_attack_rate(e);
		e->attacking = true;
		new_blow(e);
	}
	mkn_attack_hit(e, p);
	approach_angle(&e->yaw, dir_to(e->x, e->z, e->foe->x, e->foe->z), mkn_turn_rate(p) * dt * 60.0f);
	e->path_angle = e->yaw;
}

static void mkn_update(Enemy* e, const EnPlayer* p, float dt)
{
	e->p_dist = hypotf(p->x - e->x, p->z - e->z);
	if (e->ctrl != 1)
		return;
	switch (e->mlv) {
	case MKN_STAY: mkn_stay(e, p, dt); break;
	case MKN_EVENT: mkn_event(e); break;
	case MKN_FALL: case MKN_FALL2: mkn_fall(e, p, dt); break;
	case MKN_WANDER: mkn_wander(e, p, dt); break;
	case MKN_PRECAUTION: mkn_precaution(e, p, dt); break;
	case MKN_CHASE: mkn_chase(e, p, dt); break;
	case MKN_CIRCLE: mkn_circle(e, p, dt); break;
	case MKN_ATTACK: mkn_attack(e, p, dt); break;
	case MKN_DAMAGE:
		if (e->slv == 0)
			comm_add(e->x, e->z, 1000.0f, 2, 2);
		scu_damage(e, p, dt);
		break;
	case MKN_CONFUSE: mkn_confuse(e, p, dt); break;
	case MKN_DOWN: scu_down(e, p, dt); break;
	case MKN_DYING:
		if (e->status == 9)
			ev_flag_set(2457, false);       // 0x59bca0
		scu_dying(e);
		break;
	}
	float f0 = e->frame;
	float adv = anim_step(e, dt);
	move_exec(e, adv, dt);
	sounds(e, f0, dt);
}

// 0x4c15c0 enMKNInitData
static void mkn_init(Enemy* e, int status)
{
	static const float vitality[5] = { 400, 400, 700, 1500, 9999 };
	static const float endurance[5] = { 10, 190, 285, 380, 450 };
	e->ctrl = 1;
	e->mlv = MKN_STAY;
	e->slv = 0;
	e->path_angle = e->mark_angle = e->yaw;
	e->type = glb_set() ? 4 : 0;       // 0x4c15c0: indoors no 5000 leash, and it wanders on losing James
	size_upright(e, true);
	anim_set(e, A_WALK);
	e->stx = e->x, e->stz = e->z;
	// 0x4c16ce: status 0 and those without a case take the tables as they are (x1.0); only the ones
	// waiting for their event (status 9) take x0.7. The port had the two the other way round until
	// 2026-10-31, so every placed mannequin had 0.7 of its health and endurance
	float scale = 1.0f;
	switch (status) {
	case 1: scale = 1.2f; break;
	case 2: scale = 0.5f; break;
	case 13: case 14:                  // 0x4c15c0: bodies placed dead, in their own poses
		e->mlv = MKN_DYING;
		e->slv = 1;
		e->hp = 0.0f;
		e->dead_flag = true;
		anim_set(e, status == 13 ? 0x1e : 0x1f);
		e->frame = MKN_ANIM[e->anim].end;
		size_lying(e, true);
		return;
	case 3: case 4:
		if (status == 4) e->type = 5;
		go_raw(e, MKN_DOWN);
		anim_set(e, A_LIE);
		set_size(e, 250.0f, 200.0f, true);
		scale = 0.3f;
		break;
	case 5:
		go_raw(e, MKN_DYING);
		e->hp = 0.0f;
		anim_set(e, A_LIE);
		set_size(e, 250.0f, 200.0f, true);
		return;
	case 9:
		e->type = 6;
		go_raw(e, MKN_EVENT);
		scale = 0.7f;
		if (ev_flag(2457)) {
			// 0x59bba0: awake and not dead yet when the room was left (0x59bca0 clears the flag at its death)
			e->type = 7;
			go_raw(e, MKN_ATTACK);
		} else {
			anim_set(e, 0x1b);
		}
		break;
	case 10: case 11:                  // up on a ledge, or behind a fence, until James comes near
		e->type = status == 10 ? 2 : 3;
		e->lie = 1;
		if (status == 10)
			e->y = e->aux[0];
		go_raw(e, status == 10 ? MKN_FALL : MKN_FALL2);
		anim_set(e, 0x1c);
		break;
	default: break;
	}
	set_hp(e, scale * vitality[s_diff], scale * endurance[s_diff]);
}

// ---------------------------------------------------------------- Bubble Head Nurse (kind 0x207, chr/nse)
//
// PC en_nse code (EnLOCAL kind 6, shared with kind 0x20b): 0x4bb470 control main, 0x4bb390
// automatic, 0x4ba1e0 init, states 0x4ba3f0 wander, 0x4ba6d0 precaution, 0x4ba7e0 chase,
// 0x4ba970 attack, 0x4bac00 damage, 0x4badc0 confuse, 0x4bae80 down and the common dying 0x4a96c0.
// Damage and down follow the same en_common template as the Lying Figure's and share its code.

static float nse_walk_rate(const Enemy* e, const EnPlayer* p)  // 0x4b9e20, times the speed factor
{
	static const float t[5] = { 0.7f, 0.8f, 1.0f, 1.2f, 1.5f };
	float r = t[s_diff] * (hp_rate(e) * 0.005f + 0.5f);
	int li = light_index(p);
	if (li <= 1 && s_diff >= 2) r *= 1.2f;
	else if (li == 3 && s_diff <= 2) r *= 0.8f;
	return r * e->speed_mul;
}

static float nse_turn_rate(const EnPlayer* p)                  // 0x4b9f50: radians per 1/60 s
{
	static const float t[5] = { 0.5f, 0.8f, 1.0f, 1.2f, 1.5f };
	return t[s_diff] * (light_index(p) == 3 ? 0.5f : 1.0f) * 0.05235988f;
}

// The walk speed factor (+0xa8) moves toward its target (+0xac) by at most 0.01 a PC frame.
static void nse_speed_drift(Enemy* e, const EnPlayer* p, float dt)
{
	float d = e->speed_goal - e->speed_mul, m = 0.01f * pc_frames(dt);
	e->speed_mul += d < -m ? -m : d > m ? m : d;
	e->rate = nse_walk_rate(e, p);
}

static void nse_wander(Enemy* e, const EnPlayer* p, float dt)          // 0x4ba3f0
{
	if (check_damage(e)) { go(e, SCU_DAMAGE); return; }
	int seen = sight_check(e, p, dt);
	if (seen > 2) { go(e, SCU_ATTACK); return; }
	if (seen == 1) { go(e, SCU_CHASE); return; }
	if (seen == 2) { go(e, SCU_PRECAUTION); return; }
	float dir = e->yaw;
	if (e->slv == 0) {
		pose(e, A_WALK);
		e->path_angle = e->yaw;
		e->speed_mul = e->speed_goal = rnd() * 0.5f + 1.0f;
		e->slv = 1;
	} else if (e->slv == 1) {
		float r = rnd(), k = pc_frames(dt);      // one roll a PC frame (0x4ba3f0)
		if (r < 0.002f * k) {
			// stops to twitch for a while, with a gurgle (0x4ba100, SE 0x2f4d / 0x2f4e)
			pose(e, A_STAND);
			play_at(e, 12109 + (int)(rnd() * 1.99f));
			e->slv = 2;
		} else if (e->path_try == 0 && r < 0.02f * k) {      // not while she looks for a way round
			e->speed_goal = rnd() * 0.5f + 1.0f;
			dir += (rnd() - 0.5f) * 0.2094395f;
		}
	} else if (e->slv == 2 && e->anim_end) {
		pose(e, A_WALK);
		e->speed_goal = rnd() * 0.5f + 1.0f;
		e->slv = 1;
	}
	if (e->anim == A_WALK)
		nse_speed_drift(e, p, dt);
	if (steer(e, e->x + sinf(dir) * 1000.0f, e->z + cosf(dir) * 1000.0f))
		e->path_wait = 0.0f;                     // looks again every frame
	approach_angle(&e->path_angle, e->mark_angle, nse_turn_rate(p) * dt * 60.0f);
	e->yaw = e->path_angle;
	recover_endurance(e, dt);
}

static void nse_precaution(Enemy* e, const EnPlayer* p, float dt)      // 0x4ba6d0
{
	if (check_damage(e)) { go(e, SCU_DAMAGE); return; }
	int seen = sight_check(e, p, dt);
	if (seen > 2) { go(e, SCU_ATTACK); return; }
	if (seen == 2) { go(e, SCU_CHASE); return; }
	if (e->p_dist > 1500.0f) { go(e, SCU_WANDER); return; }
	if (e->slv == 0 || e->anim_end) {
		pose(e, A_STAND);
		e->slv = 1;
	}
	// 0x4a6d90: turns the body to face James
	approach_angle(&e->yaw, dir_to(e->x, e->z, p->x, p->z), nse_turn_rate(p) * dt * 60.0f);
	e->path_angle = e->yaw;
	recover_endurance(e, dt);
}

static void nse_chase(Enemy* e, const EnPlayer* p, float dt)           // 0x4ba7e0
{
	if (check_damage(e)) { go(e, SCU_DAMAGE); return; }
	int seen = sight_check(e, p, dt);
	if (seen > 2) { go(e, SCU_ATTACK); return; }
	if (seen == 0) { go(e, SCU_WANDER); return; }
	if (e->slv == 0) {
		pose(e, A_WALK);
		e->path_angle = e->yaw;
		e->speed_mul = e->speed_goal = 1.0f;
		e->slv = 1;
	}
	steer(e, p->x, p->z);
	// 0x4a66c0: full speed when heading straight for James, half when he is behind
	float off = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw));
	e->speed_goal = ((PI - off) / PI + 1.0f) * 0.5f;
	nse_speed_drift(e, p, dt);
	approach_angle(&e->path_angle, e->mark_angle, nse_turn_rate(p) * dt * 60.0f);
	e->yaw = e->path_angle;
	recover_endurance(e, dt);
}

// Attacks 46 (anime 3, overhead swing) and 47 (anime 4, short jab) from sh2_attack_list: ap 20 /
// 15 in frames 15..18 / 13..16. The reach is measured from the pipe in the PC; the port uses the
// body plus 450 for arm and pipe and James' radius.
static void nse_attack_hit(Enemy* e, const EnPlayer* p)
{
	bool a3 = e->anim == 3;
	float f = e->frame - NSE_ANIM[e->anim].start;
	if (!e->attacking || f < (a3 ? 15.0f : 13.0f) || f > (a3 ? 18.99f : 16.99f))
		return;
	// 0x544170 sweeps the pipe's tip (bone 24, 250 out): in the overhead swing's frames it is at most 560
	// from her, 40 degrees to one side to 14 to the other, in the jab's 790 straight ahead
	float reach = a3 ? 560.0f : 790.0f, arc = a3 ? 0.6f : 0.35f;
	blow_others(e, a3 ? 46 : 47, reach, arc, a3 ? 20.0f : 15.0f);
	if (e->attack_hit || !p->alive)
		return;
	float dx = p->x - e->x, dz = p->z - e->z;
	float d = sqrtf(dx * dx + dz * dz);
	float a = fabsf(wrap(atan2f(dx, dz) - e->yaw));
	if (d < reach + 150.0f && a < arc) {
		e->attack_hit = true;
		hit_james(p, a3 ? 46 : 47, a3 ? 20.0f : 15.0f, e);
	}
}

static void nse_attack(Enemy* e, const EnPlayer* p, float dt)          // 0x4ba970
{
	static const float prob[5] = { 0.1f, 0.5f, 0.7f, 0.9f, 1.0f };     // 0x4b9eb0
	static const float rate[5] = { 0.5f, 0.8f, 1.0f, 1.1f, 1.2f };     // 0x4b9ef0
	if (check_damage(e)) { e->attacking = false; size_upright(e, false); go(e, SCU_DAMAGE); return; }
	if (e->slv == 0) {
		if (rnd() >= prob[s_diff]) {
			// hesitates; again straight after, the stand she is in has ended already (0x4a7b80 does not
			// start its wait over), so she rolls again the next frame
			if (e->anim != A_STAND || !e->anim_end)
				pose(e, A_STAND);
			e->slv = 2;
		} else {
			int a = sight_check(e, p, dt) == 4 && rnd() < (s_diff + 1.0f) * 0.2f ? 4 : 3;
			anim_set(e, a);
			e->frame = NSE_ANIM[a].start;
			e->rate = rate[s_diff] * (hp_rate(e) * 0.005f + 0.5f);   // 0x4b9ef0
			e->attacking = true;
			new_blow(e);
			e->path_angle = e->yaw;
			set_size(e, 300.0f, 800.0f, false);   // 0x4ba970: her column is wide while she swings
			play_at(e, 12107 + (int)(rnd() * 1.99f));     // 0x4ba130, SE 0x2f4b / 0x2f4c
			e->slv = 1;
		}
	} else if (e->slv == 1) {
		nse_attack_hit(e, p);
		if (s_diff > 2 || e->anim == 3) {
			approach_angle(&e->yaw, dir_to(e->x, e->z, p->x, p->z), nse_turn_rate(p) * dt * 60.0f);
			e->path_angle = e->yaw;
		}
		if (e->anim_end) {
			e->attacking = false;
			e->slv = 0;
			if (sight_check(e, p, dt) < 3)
				{ size_upright(e, false); go(e, SCU_CHASE); }
		}
	} else if (e->anim_end) {
		e->slv = 0;
		if (sight_check(e, p, dt) < 3)
			{ size_upright(e, false); go(e, SCU_CHASE); }
	}
	recover_endurance(e, dt);
}

static void nse_update(Enemy* e, const EnPlayer* p, float dt)
{
	e->p_dist = hypotf(p->x - e->x, p->z - e->z);
	if (e->ctrl != 1)
		return;
	switch (e->mlv) {
	case NSE_WANDER: nse_wander(e, p, dt); break;
	case NSE_PRECAUTION: nse_precaution(e, p, dt); break;
	case NSE_CHASE: nse_chase(e, p, dt); break;
	case NSE_ATTACK: nse_attack(e, p, dt); break;
	case NSE_DAMAGE: scu_damage(e, p, dt); break;
	case NSE_CONFUSE: dazed(e, dt); break;
	case NSE_DOWN: scu_down(e, p, dt); break;
	case NSE_DYING: scu_dying(e); break;
	}
	float f0 = e->frame;
	float adv = anim_step(e, dt);
	move_exec(e, adv, dt);
	sounds(e, f0, dt);
}

// 0x4ba1e0 enNSEInitData
static void nse_init(Enemy* e, int status, bool tough)
{
	static const float vitality[5] = { 400, 500, 800, 1500, 9999 };
	static const float endurance[5] = { 10, 190, 285, 380, 450 };
	e->ctrl = 1;
	e->mlv = NSE_WANDER;
	e->slv = 0;
	e->path_angle = e->mark_angle = e->yaw;
	e->type = 0;
	e->speed_mul = e->speed_goal = 1.0f;
	size_upright(e, true);
	anim_set(e, A_WALK);
	float scale = 1.0f;
	switch (status) {
	case 1: scale = 1.2f; break;
	case 2: scale = 0.5f; break;
	case 3: case 4:
		if (status == 4) e->type = 1;
		e->mlv = NSE_DOWN;
		anim_set(e, A_LIE);
		set_size(e, 200.0f, 200.0f, true);
		scale = 0.3f;
		break;
	case 5:
		e->mlv = NSE_DYING;
		e->hp = 0.0f;
		anim_set(e, A_LIE);
		set_size(e, 200.0f, 200.0f, true);
		return;
	default: break;
	}
	if (tough)
		scale *= 1.2f;                // kind 0x20b
	set_hp(e, scale * vitality[s_diff], scale * endurance[s_diff]);
}

// ---------------------------------------------------------------- Creeper (kind 0x202, chr/tyu)
//
// PC en_tyu code (EnLOCAL kind 3): 0x4b0420 control main, 0x4b0370 automatic, 0x4ae1f0 init,
// states 0x4af6f0 wander, 0x4afa00 chase, 0x4afb90 go to a target, 0x4afd00 run off, 0x4aff00 /
// 0x4b00f0 walls and ceilings, 0x4ae360 bite, 0x4ae3e0 damage, 0x4ae730 dying, 0x4af450 event.
// The nests' swarm spawning is under "creeper nests" below.
//
// Climbing (states 4 / 5). A creeper listed on a wall (status 1 or 3) holds on to the wall
// the PC's probe finds (wall_stand, 0x4ae7d0) and scuttles about on it (0x4aff00): its
// heading in the wall's plane turns away from what is ahead (0x4ad3a0 probes 500 ahead and turns
// by steps), it heads straight down when it is more than 2000 above James, and a status 3 one,
// within 100 of the floor, steps off onto it (100 out from the wall, facing away from it) and goes
// on as a floor creeper. A ceiling creeper (status 4, 0x4b00f0) runs about upside down at its
// height, turning now and then and away from the room's edges. A blow knocks either one off
// (state 7 sub 0xff): it falls at 1500 units a second, lands on its back and is stunned as usual, a
// floor creeper from then on. The port's walls are the collision's vertical segments: a creeper
// crosses from one to the next at inside and outside corners (see "climbing over the room's walls").

static float tyu_speed(void)                   // 0x4ad9e0: units per second
{
	static const float t[5] = { 0.8f, 0.9f, 1.0f, 1.1f, 1.2f };
	return t[s_diff] * 1250.0f;
}

// 0x4a5fb0: James is kicking or stomping this very one (0x542de0); within 300 of him it stands still for it.
static bool tyu_under_foot(const Enemy* e) { return combat_stomp_enemy() == e && e->p_dist < 300.0f; }

// 0x4ad8b0: 2 James is right in front (bite), 1 close enough to chase, 0 neither. Creepers ignore
// James on beginner and in the dark without the flashlight.
static int tyu_sense(const Enemy* e, const EnPlayer* p)
{
	static const float chase[5] = { 0, 500, 600, 750, 1000 };
	if (s_diff == 0 || light_index(p) == 3 || !p->alive)
		return 0;
	float a = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw));
	if (e->p_dist < 150.0f && a < 1.0471976f)
		return 2;
	return !s_james_boxed && e->p_dist <= chase[s_diff] ? 1 : 0;
}

static void tyu_move(Enemy* e, float speed, float dt)
{
	approach_angle(&e->path_angle, e->mark_angle, 0.0872665f * dt * 60.0f);   // 5 degrees a frame
	e->yaw = e->path_angle;
	e->vx = sinf(e->yaw) * speed;
	e->vz = cosf(e->yaw) * speed;
	// skitters (0x4adb40): a random cockroach noise every third of a second or so
	e->sound_wait -= dt * 60.0f;
	if (e->sound_wait <= 0.0f) {
		e->sound_wait = rnd() * 20.0f;
		float pos[3] = { e->x, e->y, e->z };
		sfx_play_at(12200 + (int)(rnd() * 7.99f), 0.1f, pos);
	}
}

#define WALL_OFF 35.0f                   // 0x6b5654: how far off its wall a creeper or a nest stands
static int wall_stand(float x, float z, float y, float yaw, float* cx, float* cz, float* nx, float* nz);
static bool climbable(int seg, float y)        // the port's: a wall with room for wall_move over the first 100
{
	return s_col->walls[seg].y_top + 250.0f < y - 100.0f;
}

// One that climbs (type 2: listed so, or down off a wall) runs up the wall its way ends at (0x4af6f0, 0x4afd00).
static bool tyu_to_wall(Enemy* e)
{
	if (e->type != 2 || s_hit_wall < 0 || (u32)s_hit_wall >= s_col->n_walls || !climbable(s_hit_wall, e->y))
		return false;
	e->tx = s_hit_x, e->tz = s_hit_z;
	e->mlv = TYU_WANDER, e->slv = 2;
	return true;
}

static void tyu_wander(Enemy* e, const EnPlayer* p, float dt)          // 0x4af6f0
{
	if (check_damage(e)) { go_raw(e, TYU_DAMAGE); return; }
	if (e->slv == 0) {
		anim_set(e, 1);
		e->path_angle = e->yaw;
		e->slv = 1;
	}
	if (e->slv == 2) {                   // to the foot of the wall it ran into, and up it
		e->yaw = e->path_angle = e->mark_angle = dir_to(e->x, e->z, e->tx, e->tz);
		e->vx = sinf(e->yaw) * tyu_speed(), e->vz = cosf(e->yaw) * tyu_speed();
		if (hypotf(e->tx - e->x, e->tz - e->z) < 100.0f + e->size) {     // (its size: move_exec stops it that far off)
			float cx, cz, nx, nz;
			int seg = wall_stand(e->x, e->z, e->y - 100.0f, e->yaw, &cx, &cz, &nx, &nz);
			go_raw(e, TYU_WANDER);
			if (seg < 0 || !climbable(seg, e->y))
				return;
			e->vx = e->vz = 0.0f;
			e->x = cx + nx * WALL_OFF, e->z = cz + nz * WALL_OFF, e->y -= 100.0f;
			e->type = 3, e->ival = seg;
			e->aux[0] = atan2f(nx, nz), e->aux[1] = PI;        // straight up (0x4ae7d0)
			go_raw(e, TYU_WALL);
		}
		return;
	}
	const Comm* call = comm_call(e, 3);
	if (call) { go_raw(e, TYU_TARGET); return; }
	if (chance(0.003f, dt))              // 0.003 a PC frame (0x4af6f0)
		e->path_angle = wrap(e->path_angle + rnd() * 1.0471976f);
	if (steer(e, e->x + sinf(e->yaw) * 500.0f, e->z + cosf(e->yaw) * 500.0f) && tyu_to_wall(e))
		return;
	tyu_move(e, tyu_speed(), dt);
	if (tyu_under_foot(e))
		e->vx = e->vz = 0.0f;
	int s = tyu_sense(e, p);
	if (s == 2) go_raw(e, TYU_ATTACK);
	else if (s == 1) go_raw(e, TYU_CHASE);
}

// 0x4afb90: runs to where another was hit (a call of kind 3) until it fades.
static void tyu_target(Enemy* e, const EnPlayer* p, float dt)
{
	if (check_damage(e)) { go_raw(e, TYU_DAMAGE); return; }
	const Comm* c = comm_call(e, 3);
	if (!c) { go_raw(e, TYU_WANDER); return; }
	if (e->slv == 0) {
		anim_set(e, 1);
		e->path_angle = e->yaw;
		e->slv = 1;
	}
	steer(e, c->x, c->z);
	float off = fabsf(wrap(dir_to(e->x, e->z, c->x, c->z) - e->yaw));
	tyu_move(e, tyu_speed() * ((PI - off) / PI + 1.0f) * 0.5f, dt);
	int s = tyu_sense(e, p);
	if (s == 2) go_raw(e, TYU_ATTACK);
	else if (s == 1) go_raw(e, TYU_CHASE);
	if (tyu_under_foot(e))
		e->vx = e->vz = 0.0f;
}

static void tyu_chase(Enemy* e, const EnPlayer* p, float dt)           // 0x4afa00
{
	if (check_damage(e)) { go_raw(e, TYU_DAMAGE); return; }
	if (e->slv == 0) {
		anim_set(e, 1);
		e->path_angle = e->yaw;
		e->slv = 1;
	}
	steer(e, p->x, p->z);
	float off = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw));
	tyu_move(e, tyu_speed() * ((PI - off) / PI + 1.0f) * 0.5f, dt);
	int s = tyu_sense(e, p);
	if (s == 2) go_raw(e, TYU_ATTACK);
	else if (s == 0) go_raw(e, TYU_WANDER);
	if (tyu_under_foot(e))
		e->vx = e->vz = 0.0f;
}

// 0x4afd00: after a bite it scuttles off sideways round James until it is out of chasing range.
static void tyu_flee(Enemy* e, const EnPlayer* p, float dt)
{
	if (check_damage(e)) { go_raw(e, TYU_DAMAGE); return; }
	if (e->slv == 0) {
		anim_set(e, 1);
		e->path_angle = e->yaw;
		e->slv = 1;
	}
	float a = dir_to(e->x, e->z, p->x, p->z) + PI / 2.0f;
	bool blocked = steer(e, e->x + sinf(a) * 500.0f, e->z + cosf(a) * 500.0f);
	if (blocked && tyu_to_wall(e))
		return;
	tyu_move(e, tyu_speed(), dt);
	if (blocked && s_hit_wall >= 0 && e->path_dist < 250.0f) {         // cornered. Until 2026-12-23 anything within 500 of it did, and it bit again
		go_raw(e, TYU_WANDER);
		return;
	}
	if (tyu_under_foot(e)) {
		e->vx = e->vz = 0.0f;
		go_raw(e, TYU_WANDER);
		return;
	}
	if (tyu_sense(e, p) == 0)
		go_raw(e, TYU_WANDER);
}

// 0x4ae360: bites (attack 57: kind 3, ap 5, reach 300) and stands for {60, 40, 30, 20, 10} ticks, then runs off.
// The blow is tested once, on its first frame (0x544870 sets +0x124 whether it met anyone or not); until
// 2026-12-23 it was tested all along, and bit James 450 away.
static void tyu_attack(Enemy* e, const EnPlayer* p, float dt)
{
	static const s16 time[5] = { 60, 40, 30, 20, 10 };
	if (check_damage(e)) { e->attacking = false; go_raw(e, TYU_DAMAGE); return; }
	if (e->slv == 0) {
		set_timer(e, time[s_diff]);
		e->attacking = true;
		new_blow(e);
		e->vx = e->vz = 0.0f;
		e->slv = 1;
	}
	// 0x544870: 0..300 along the bite's bone, against James' column (150)
	if (e->attacking)
		blow_others(e, 57, 300.0f, 1.0471976f, 5.0f);
	if (e->attacking && !e->attack_hit && p->alive && e->p_dist < 300.0f + 150.0f &&
	    (e->p_dist < 150.0f || fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw)) < 1.0471976f)) {
		e->attack_hit = true;
		hit_james(p, 57, 5.0f, e);
	}
	e->attacking = false;
	if (reduce_timer(e, (int)(dt * 60.0f + 0.5f)) <= 0) {
		e->attacking = false;
		go_raw(e, TYU_FLEE);
	}
}

// 0x4ae3e0: a hit stuns it ({60, 40, 30, 20, 10} ticks) or, once its endurance is gone, leaves it
// kicking on its back for {600, 500, 400, 300, 240}. It dies when the HP runs out.
static void tyu_stun(Enemy* e, float endurance)
{
	static const s16 stun[5] = { 60, 40, 30, 20, 10 };
	static const s16 over[5] = { 600, 500, 400, 300, 240 };
	set_timer(e, endurance > 0.0f ? stun[s_diff] : over[s_diff]);
	set_hitback(e);
}

// 0x4ae7d0: the wall a creeper or a nest holds on to. Four rays through (x, z) at height y, 500 to each
// side along its yaw and across it, both ways; the nearest hit counts. Its contact point, normal into
// the room and index, or -1 (the PC leaves the thing as it is then and tries again next frame).
static int wall_stand(float x, float z, float y, float yaw, float* cx, float* cz, float* nx, float* nz)
{
	int best = -1;
	float bd = 1e30f, dx = sinf(yaw) * 500.0f, dz = cosf(yaw) * 500.0f;
	const float d[4][2] = { { dx, dz }, { -dz, dx }, { dz, -dx }, { -dx, -dz } };
	for (int i = 0; s_col && i < 4; i++) {
		int seg;
		float x0 = x - d[i][0], z0 = z - d[i][1];
		float t = col_ray(s_col, x0, z0, x + d[i][0], z + d[i][1], y, -1, &seg);
		if (t < 0.0f || seg < 0 || seg >= (int)s_col->n_walls)
			continue;
		float hx = x0 + 2.0f * d[i][0] * t, hz = z0 + 2.0f * d[i][1] * t, r = hypotf(x - hx, z - hz);
		if (r > bd - 0.5f)               // strictly nearer, whatever the rounding
			continue;
		const WallSeg* w = &s_col->walls[seg];
		float vx = w->x1 - w->x0, vz = w->z1 - w->z0, l = hypotf(vx, vz), ux = -vz / l, uz = vx / l;
		if (ux * d[i][0] + uz * d[i][1] > 0.0f)
			ux = -ux, uz = -uz;          // the side the ray came from
		bd = r, best = seg, *cx = hx, *cz = hz, *nx = ux, *nz = uz;
	}
	return best;
}

static float floor_below(float x, float z, float y)
{
	float fy;
	if (s_col && col_floor(s_col, x, z, y + 2500.0f, 3000.0f, &fy)) return fy;
	return y;
}

// Knocked off a wall or the ceiling (0x4ae3e0 sub 0xff / 0xfe): it drops at 1500 a second.
static void tyu_fall(Enemy* e)
{
	go_raw(e, TYU_DAMAGE);
	e->slv = 10;
	e->ival = -1;
	e->hb = 0.0f;
}

// ---- climbing over the room's walls
//
// The port's room mesh for walls is the collision's vertical segments, so a creeper's place on a wall
// is a segment, a distance along it and a height; its heading h is in the wall's plane (0 straight
// down, pi straight up, positive towards the segment's tangent t = (nz, -nx)). At a segment's end it
// carries on onto a segment that meets it there and spans its height: round an inside corner onto
// the next wall, or round an outside corner (a pillar) onto its other face. The top of a wall, the
// floor and a segment end with nothing beyond are obstacles.

typedef struct { int seg; float s, y, nx, nz, h; } WallPos;

static void wall_axes(const WallSeg* w, float* ux, float* uz, float* len)
{
	*len = hypotf(w->x1 - w->x0, w->z1 - w->z0);
	*ux = (w->x1 - w->x0) / *len, *uz = (w->z1 - w->z0) / *len;
}

// A wall segment other than `seg` with an end within 60 of (px, pz) that spans height y. The
// creeper leaves `seg` going along (dx, dz); fills the new segment's distance at that end, its
// direction away from the corner and the inward normal: for an inside corner (the new wall turns
// towards the creeper's side) the one facing back the way it came, for an outside corner the one
// facing the way it was going.
static int wall_next(int seg, float px, float pz, float y, float dx, float dz, float onx, float onz,
                     float* s0, float* bx, float* bz, float* nx, float* nz)
{
	for (u32 i = 0; i < s_col->n_walls; i++) {
		if ((int)i == seg) continue;
		const WallSeg* w = &s_col->walls[i];
		if (y < w->y_top + 50.0f || y > w->y_bottom - 50.0f) continue;
		float len, ux, uz;
		wall_axes(w, &ux, &uz, &len);
		if (len < 50.0f) continue;
		int at = hypotf(w->x0 - px, w->z0 - pz) < 60.0f ? 0 : hypotf(w->x1 - px, w->z1 - pz) < 60.0f ? 1 : -1;
		if (at < 0) continue;
		float ex = at == 0 ? ux : -ux, ez = at == 0 ? uz : -uz;          // away from the corner
		if (fabsf(ex * dx + ez * dz) > 0.98f) continue;                  // straight on: the same wall
		float cx = -ez, cz = ex;                                         // a normal of the new segment
		bool inside = ex * onx + ez * onz > 0.0f;
		float want = inside ? -(cx * dx + cz * dz) : (cx * dx + cz * dz);
		if (want < 0.0f) cx = -cx, cz = -cz;
		*s0 = at == 0 ? 0.0f : len, *bx = ex, *bz = ez, *nx = cx, *nz = cz;
		return (int)i;
	}
	return -1;
}

// Moves a wall position by `dist` along heading h (the horizontal part along the segments, the
// vertical part in y). False if it meets an obstacle; *floor is set when that was the floor.
static bool wall_move(WallPos* w, float dist, bool* floor)
{
	*floor = false;
	const WallSeg* g = &s_col->walls[w->seg];
	float len, ux, uz;
	wall_axes(g, &ux, &uz, &len);
	float tx = w->nz, tz = -w->nx;
	float m = sinf(w->h) * dist, dir = tx * ux + tz * uz >= 0.0f ? 1.0f : -1.0f;
	float ny = w->y + cosf(w->h) * dist;
	if (ny < g->y_top + 100.0f) return false;
	if (ny > g->y_bottom - 60.0f) { *floor = true; return false; }
	float ns = w->s + m * dir;
	if (ns >= 0.0f && ns <= len) { w->s = ns, w->y = ny; return true; }
	// past the end: onto the wall that meets this one there
	float px = ns < 0.0f ? g->x0 : g->x1, pz = ns < 0.0f ? g->z0 : g->z1;
	float over = ns < 0.0f ? -ns : ns - len;
	float gx = (m >= 0.0f ? tx : -tx), gz = (m >= 0.0f ? tz : -tz);   // the way it was going
	float s0, bx, bz, nx, nz;
	int next = wall_next(w->seg, px, pz, ny, gx, gz, w->nx, w->nz, &s0, &bx, &bz, &nx, &nz);
	if (next < 0) return false;
	const WallSeg* b = &s_col->walls[next];
	float blen, bux, buz;
	wall_axes(b, &bux, &buz, &blen);
	w->seg = next;
	w->s = s0 == 0.0f ? fminf(over, blen) : fmaxf(blen - over, 0.0f);
	w->y = ny;
	w->nx = nx, w->nz = nz;
	// keep going away from the corner: the heading's side against the new tangent
	float ntx = nz, ntz = -nx;
	if ((ntx * bx + ntz * bz) * (m >= 0.0f ? 1.0f : -1.0f) < 0.0f) w->h = -w->h;
	return true;
}

// 0x4aa8b0 for a wall: walks the heading `len` ahead in 50-unit steps; the distance to the first
// obstacle, or -1 when the way is clear. *floor tells whether the obstacle was the floor.
static float wall_probe(const WallPos* from, float h, float len, bool* floor)
{
	WallPos w = *from;
	w.h = h;
	*floor = false;
	for (float d = 50.0f; d <= len; d += 50.0f)
		if (!wall_move(&w, 50.0f, floor)) return d - 50.0f;
	return -1.0f;
}

static void wall_place(Enemy* e, const WallPos* w)
{
	const WallSeg* g = &s_col->walls[w->seg];
	float len, ux, uz;
	wall_axes(g, &ux, &uz, &len);
	e->ival = w->seg;
	e->x = g->x0 + ux * w->s + w->nx * WALL_OFF, e->z = g->z0 + uz * w->s + w->nz * WALL_OFF, e->y = w->y;
	e->aux[0] = atan2f(w->nx, w->nz);
	e->aux[1] = wrap(w->h);
	e->yaw = e->aux[0];
}

static void tyu_on_wall(Enemy* e, const EnPlayer* p, float dt)          // 0x4aff00
{
	e->vx = e->vz = 0.0f, e->hb = 0.0f;
	if (check_damage(e)) { tyu_fall(e); return; }
	if (!s_col || e->ival < 0 || e->ival >= (int)s_col->n_walls) { tyu_fall(e); return; }
	const WallSeg* g = &s_col->walls[e->ival];
	float len, ux, uz;
	wall_axes(g, &ux, &uz, &len);
	WallPos w = { e->ival, 0.0f, e->y, sinf(e->aux[0]), cosf(e->aux[0]), e->aux[1] };
	w.s = (e->x - w.nx * WALL_OFF - g->x0) * ux + (e->z - w.nz * WALL_OFF - g->z0) * uz;
	if (e->slv == 0) { anim_set(e, 1); e->aux[3] = w.h; e->cnt = 0; e->cnt_max = 0; e->slv = 1; }
	// 0x4ad3a0: the probe 500 ahead. Clear: keep the heading. Blocked at d: try 15 degrees either
	// side (probing d + 50), widening by 15 each time up to 75, and turn round when none is clear;
	// the heading turns to the chosen one 5 degrees a tick while the obstacle is 250 or more away,
	// at once when it is nearer, and within 100 of it the creeper heads straight down (up, when the
	// obstacle is the floor).
	const float step = 0.2617994f;
	bool floor;
	float d = wall_probe(&w, w.h, 500.0f, &floor);
	float target = e->aux[3];
	if (d < 0.0f) {
		e->cnt = 0;
		target = w.h;
	} else if (e->cnt == 255) {
		if (fabsf(wrap(target - w.h)) < step) e->cnt = 1;
	} else {
		int n = e->cnt < 1 ? 1 : e->cnt;
		bool f2;
		float base = w.h;
		if (wall_probe(&w, base + n * step, d + 50.0f, &f2) < 0.0f) { target = base + n * step; e->cnt = 1; }
		else if (wall_probe(&w, base - n * step, d + 50.0f, &f2) < 0.0f) { target = base - n * step; e->cnt = 1; }
		else if (n + 1 > 5) { target = base + PI; e->cnt = 255; }
		else e->cnt = (u8)(n + 1);
	}
	// heading straight down when James is far below
	if (e->y < p->y - 2000.0f) {
		bool f3;
		if (wall_probe(&w, 0.0f, 300.0f, &f3) < 0.0f || f3) target = 0.0f;
	}
	if (d < 0.0f || d >= 250.0f) approach_angle(&w.h, target, 0.0873f * dt * 60.0f);
	else {
		w.h = target;
		if (d < 100.0f) w.h = target = floor ? PI : 0.0f;
	}
	e->aux[3] = wrap(target);
	// on the floor's edge a climber down steps off
	if (e->type == 3 && e->y > g->y_bottom - 160.0f) {
		float fy = floor_below(e->x + w.nx * 100.0f, e->z + w.nz * 100.0f, g->y_bottom);
		e->x += w.nx * 80.0f, e->z += w.nz * 80.0f, e->y = fy;
		e->yaw = e->path_angle = e->mark_angle = atan2f(w.nx, w.nz);
		e->type = 2;
		go_raw(e, TYU_WANDER);
		return;
	}
	bool f4;
	float v = tyu_speed() * dt;
	WallPos moved = w;
	if (!wall_move(&moved, v, &f4)) {
		// 0x4aefc0: no wall where it was going (its top, an end): it stays where it was and turns by 60 degrees,
		// and the sixth time it lets go and drops. It never goes over onto a ceiling.
		moved = w;
		if (!f4) {
			moved.h = wrap(w.h + 1.0471976f);
			e->aux[3] = moved.h;
			if (++e->cnt_max > 5) { e->cnt_max = 0; tyu_fall(e); return; }
		}
	}
	wall_place(e, &moved);
	e->rate = 1.0f;
}

// 0x4b00f0: on the ceiling it runs ahead, now and then (0.01 a tick) turning by up to 60 degrees.
// The point 500 ahead must still have a floor under it and no wall on the way (the PC's walk
// 0x4aa960); when it has not the creeper turns 15 degrees at a time until it has.
static bool ceiling_clear(const Enemy* e, float yaw)
{
	float tx = e->x + sinf(yaw) * 500.0f, tz = e->z + cosf(yaw) * 500.0f, fy;
	if (!col_floor(s_col, tx, tz, e->y + 2500.0f, 3000.0f, &fy)) return false;
	float cx = tx, cz = tz;
	col_clamp_ray(s_col, e->x, e->z, &cx, &cz, e->y + 50.0f);
	return hypotf(cx - tx, cz - tz) < 1.0f;
}

static void tyu_on_ceiling(Enemy* e, const EnPlayer* p, float dt)       // 0x4b00f0
{
	(void)p;
	e->vx = e->vz = 0.0f, e->hb = 0.0f;
	if (check_damage(e)) { tyu_fall(e); return; }
	if (e->slv == 0) { anim_set(e, 1); e->slv = 1; }
	if (chance(0.01f, dt)) e->yaw = wrap(e->yaw + rnd() * 1.0471976f);   // 0.01 a PC frame (0x4b00f0)
	if (s_col && !ceiling_clear(e, e->yaw)) {
		for (int n = 1; n <= 12; n++) {
			float a = wrap(e->yaw + ((n & 1) ? 1.0f : -1.0f) * ((n + 1) / 2) * 0.2617994f);
			if (ceiling_clear(e, a)) { e->yaw = a; break; }
			if (n == 12) e->yaw = wrap(e->yaw + PI);
		}
	}
	float v = tyu_speed();
	float nx = e->x + sinf(e->yaw) * v * dt, nz = e->z + cosf(e->yaw) * v * dt;
	if (s_col) col_push(s_col, &nx, &nz, e->y, 150.0f, e->size);
	e->x = nx, e->z = nz;
	e->rate = 1.0f;
}

// Out of health (0x4ae3e0): a kick or stomp (0x4a5ea0, 31..40) kills it at once.
static void tyu_out(Enemy* e)
{
	if (e->last_atk >= 31 && e->last_atk <= 40) {
		go_raw(e, TYU_DYING);
		return;
	}
	set_timer(e, 300);
	e->slv = 2;
}

static void tyu_damage(Enemy* e, const EnPlayer* p, float dt)
{
	(void)p;
	e->vx = e->vz = 0.0f;
	if (e->slv == 10) {
		// falling off a wall or the ceiling; on the floor it is stunned as after any blow
		float fy = floor_below(e->x, e->z, e->y);
		e->y += 1500.0f * dt;
		e->rate = 0.0f;
		if (e->y >= fy) {
			e->y = fy;
			e->type = e->type == 3 || s_swarm_room ? 2 : 0;
			e->slv = 0;
		}
		return;
	}
	if (e->slv == 0) {
		tyu_stun(e, reduce_hp(e));
		e->rate = 0.0f;                 // 0x4a7b60: the legs stop
		if (s_diff > 0 && (!s_swarm_room || is_dead(e)))   // calls those within 5000 (0x4a7e60)
			comm_add(e->x, e->z, 5000.0f, is_dead(e) ? 300 : 180, 3);
		if (is_dead(e)) { tyu_out(e); return; }
		e->slv = 1;
		return;
	}
	if (e->slv == 2) {
		// out of health: it lies there 300 ticks more, a blow starting them again; a kick or stomp ends it
		if (check_damage(e)) {
			reduce_hp(e);
			set_hitback(e);
			tyu_out(e);
			return;
		}
		if (reduce_timer(e, (int)(dt * 60.0f + 0.5f)) <= 0)
			go_raw(e, TYU_DYING);
		return;
	}
	if (check_damage(e)) {
		tyu_stun(e, reduce_hp(e));
		if (is_dead(e)) {
			if (s_diff > 0)
				comm_add(e->x, e->z, 5000.0f, 300, 3);
			tyu_out(e);
			return;
		}
	}
	if (reduce_timer(e, (int)(dt * 60.0f + 0.5f)) > 0 || e->hb != 0.0f)
		return;
	e->rate = 1.0f;
	if (e->endurance > 0.0f) {
		go_raw(e, TYU_CHASE);
	} else {
		add_hp(e, 100.0f);              // 0x4a5d40 on the endurance: rights itself
		go_raw(e, TYU_FLEE);
	}
}

static void tyu_dying(Enemy* e)                                        // 0x4ae730
{
	if (e->slv == 0) {
		anim_set(e, 0);
		e->vx = e->vz = 0.0f;
		e->attacking = false;
		mark_killed(e);
		e->dead_flag = true;
		e->slv = 1;
	}
}

// 0x4af450, the prison's two unseen ones (status 6, no motion and so no model): behind the bars of their
// cells one hears steps, one in ten times the muttering (0x4ae0f0). They can be hit, go down once the
// endurance is gone and come round 2 seconds later.
static bool unseen(const Enemy* e) { return e->kind == EN_KIND_TYU && e->status == 6; }

static void tyu_event(Enemy* e, float dt)
{
	static const float rate[5] = { 0, 10, 20, 50, 100 };         // 0x4ae080
	e->vx = e->vz = 0.0f;
	if (e->slv == 2) {
		if (check_damage(e)) {
			if (is_dead(e)) {
				reset_damage(e);
			} else {
				reduce_hp(e);
				set_timer(e, is_dead(e) ? 300 : 120);
			}
		}
		if (reduce_timer(e, ticks60(dt)) > 0)
			return;
		if (is_dead(e)) {
			go_raw(e, TYU_DYING);
			return;
		}
		add_hp(e, 100.0f);
		set_size(e, 150.0f, 1000.0f, false);
		e->sound_wait = 120.0f;
		e->slv = 1;
		return;
	}
	if (check_damage(e)) {
		if (reduce_hp(e) <= 0.0f) {
			set_size(e, 150.0f, 250.0f, false);
			set_timer(e, is_dead(e) ? 300 : 120);
			e->slv = 2;
		} else {
			e->sound_wait = 40.0f + rnd_signed(-15.0f, 0.1f);
		}
	}
	e->hb = e->shock = 0.0f;
	if ((e->sound_wait -= pc_frames(dt)) <= 0.0f) {
		bool other = rnd() < 0.1f;
		float n = other ? 120.0f : 24.0f, pos[3] = { e->x, e->y, e->z };
		sfx_play_at(other ? 0x4274 : 0x4273, 1.0f, pos);
		e->sound_wait = n + rnd_signed(-n * 0.2f, 0.1f);
	}
	e->endurance = fminf(fminf(e->endurance + rate[s_diff] * dt, e->endurance_max), e->hp);
}

static void tyu_update(Enemy* e, const EnPlayer* p, float dt)
{
	e->p_dist = hypotf(p->x - e->x, p->z - e->z);
	if (e->ctrl != 1)
		return;
	switch (e->mlv) {
	case TYU_TARGET: tyu_target(e, p, dt); break;
	case TYU_WANDER: tyu_wander(e, p, dt); break;
	case TYU_EVENT: tyu_event(e, dt); break;
	case TYU_WALL: tyu_on_wall(e, p, dt); break;
	case TYU_CEILING: tyu_on_ceiling(e, p, dt); break;
	case TYU_CHASE: tyu_chase(e, p, dt); break;
	case TYU_FLEE: tyu_flee(e, p, dt); break;
	case TYU_ATTACK: tyu_attack(e, p, dt); break;
	case TYU_DAMAGE: tyu_damage(e, p, dt); break;
	case TYU_DYING: tyu_dying(e); break;
	}
	if (e->mlv == TYU_WANDER || e->mlv == TYU_CHASE || e->mlv == TYU_TARGET || e->mlv == TYU_ATTACK || (e->mlv == TYU_DAMAGE && e->slv != 10))
		kept_before(e, p, dt);
	float adv = anim_step(e, dt);
	move_exec(e, adv, dt);
}

// 0x4ae1f0 enTYUInitData: HP {1, 250, 400, 600, 1000} and endurance {1, 100, 150, 240, 300}.
static void tyu_init(Enemy* e, int status)
{
	static const float vitality[5] = { 1, 250, 400, 600, 1000 };
	static const float endurance[5] = { 1, 100, 150, 240, 300 };
	e->ctrl = 1;
	e->mlv = TYU_WANDER;
	e->slv = 0;
	e->path_angle = e->mark_angle = e->yaw;
	set_size(e, 100.0f, 150.0f, true);
	anim_set(e, 1);
	e->type = status == 2 ? 2 : 0;       // +4, the list's status: 2 climbs the walls it meets
	switch (status) {
	case 5:
		e->mlv = TYU_DYING;
		e->hp = 0.0f;
		return;
	case 1: case 3: {
		// on a wall at its listed height (e->aux[0], set by spawn_list); a status 3 one that finds
		// no wall is a floor creeper (0x4aff00), a status 1 one too in the port
		float y = e->aux[0], cx, cz, nx, nz;
		int seg = wall_stand(e->x, e->z, y, e->yaw, &cx, &cz, &nx, &nz);
		if (seg >= 0 && y < e->y - 150.0f) {
			e->type = status;
			e->ival = seg;
			e->x = cx + nx * WALL_OFF, e->z = cz + nz * WALL_OFF, e->y = y;
			e->aux[0] = atan2f(nx, nz);
			e->aux[1] = PI * (rnd() - 0.5f);
			e->mlv = TYU_WALL;
		}
		break;
	}
	case 4:
		if (e->aux[0] < e->y - 150.0f) {
			e->type = 4;
			e->y = e->aux[0];
			e->mlv = TYU_CEILING;
		}
		break;
	case 6: {
		static const float hp6[5] = { 200, 600, 1200, 2200, 3000 }, en6[5] = { 1, 300, 520, 750, 1000 };
		e->mlv = TYU_EVENT;
		e->rate = 0.0f;
		set_size(e, 150.0f, 1000.0f, true);
		set_hp(e, hp6[s_diff], en6[s_diff]);
		return;
	}
	default: break;
	}
	set_hp(e, vitality[s_diff], endurance[s_diff]);
}

// ---------------------------------------------------------------- Pyramid Head (kind 0x208, chr/red)
//
// PC en_red code (EnLOCAL kind 4): 0x4c0c60 control main, 0x4c0b00 automatic, 0x4bf4f0 event
// control, 0x4bf2d0 init, states 0x4bf620 wander, 0x4bf790 chase, 0x4bf980 go for another enemy,
// 0x4bfb80 stair paths, 0x4bff10 attack, 0x4c00a0 shove and grab, 0x4c0370 confused, 0x4c05e0
// leave, 0x4c0ac0 stand. He cannot be killed. The port has the three places where the stage
// programs need him and nothing else: standing behind the bars (Enemy_List, status 12), the fight
// in the apartment stairwell (status 6, spawned by EvProgApartBoss 0x596220 once its demo is over)
// and the walk to the roof fence in the hospital (status 15, EvProgTriheadEntry 0x58cea0). The
// demos stay with the demo system. The hospital chase uses kind 0x209 (chr/oni) and is not here.

static float red_turn(void)                    // 0x4bec90: radians per 1/60 s
{
	static const float t[5] = { 0.5f, 0.7f, 1.0f, 1.5f, 2.0f };
	return t[s_diff] * 0.05235988f;
}

// 0x4beb60: walk speed falls with his endurance (the knife gets heavy).
static float red_walk_rate(const Enemy* e)
{
	static const float t[5] = { 0.5f, 0.6f, 0.8f, 1.0f, 1.2f };
	float k = e->endurance_max > 0.0f ? e->endurance / e->endurance_max : 1.0f;
	return t[s_diff] * (k * 0.75f + 0.25f);
}

// 0x4bebd0: his swings slow the same way.
static float red_attack_rate(const Enemy* e)
{
	static const float t[5] = { 0.5f, 0.8f, 1.0f, 1.2f, 1.5f };
	float k = e->endurance_max > 0.0f ? e->endurance / e->endurance_max : 1.0f;
	return t[s_diff] * (k * 0.75f + 0.25f);
}

// 0x4beeb0: 0 James out of reach, 1 follow him, 2 swing (anime 3), 3 the long swing (anime 4, after
// three attacks), 4 a short swing to the side (anime 5), 5 shove him away (stairwell only).
static int red_sense(Enemy* e, const EnPlayer* p)
{
	static const float range[5] = { 1000, 1500, 2000, 2500, 4000 };
	float r = range[s_diff] * (light_index(p) == 3 ? 0.75f : 1.0f);
	if (!p->alive || e->p_dist > r || !line_of_sight(e, p))
		return 0;
	if (e->anim == 1 && e->frame - RED_ANIM[1].start < 20.0f)
		return 1;                       // not in the first steps of a walk
	float a = wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw), d = e->p_dist;
	if (!p->maria && combat_busy())     // 0x4a5fc0: James is busy; a side swing now and then (0.05)
		return d < 500.0f && a < 0.5235988f && a > -0.6981317f && rnd() < 0.05f ? 4 : 1;
	if (e->type == 2 && d < 500.0f && fabsf(a) < 0.5235988f) return 5;
	if (e->cnt > 2 && d < 1500.0f && fabsf(a) < 0.1221730f) return 3;
	if (d < 900.0f && fabsf(a) < 0.1745329f) return 2;
	if (d < 500.0f && a < 0.5235988f && a > -0.6981317f) return 4;
	return 1;
}

// Attacks (sh2_attack_list; the window is the frame within the playing anime, 0x539510): 50 with
// anime 3, ap 40 in frames 21..27; 51 with anime 4 (the long swing), ap 1000 in 67..71; 52 with
// anime 5, ap 25 in 7..10; 53 with the shove, ap 10 in 8..10. Reach 600 / 600 / 250 / 250 from the
// blade; the port adds 400 for arm and blade and James' radius.
static void red_attack_hit(Enemy* e, const EnPlayer* p)
{
	static const struct { s16 id, f0, f1, reach; float ap; } ATK[4] = {
		{ 50, 21, 27, 600, 40.0f }, { 51, 67, 71, 600, 1000.0f }, { 52, 7, 10, 250, 25.0f }, { 53, 8, 10, 250, 10.0f },
	};
	if (!e->attacking || e->anim < 3 || e->anim > 6)
		return;
	int k = e->anim - 3;
	float f = e->frame - RED_ANIM[e->anim].start;
	if (f < ATK[k].f0 || f > ATK[k].f1 + 0.99f)
		return;
	blow_others(e, ATK[k].id, ATK[k].reach + 400.0f, 1.2f, ATK[k].ap);
	if (e->attack_hit || !p->alive)
		return;
	float dx = p->x - e->x, dz = p->z - e->z;
	float a = fabsf(wrap(atan2f(dx, dz) - e->yaw));
	if (sqrtf(dx * dx + dz * dz) < ATK[k].reach + 400.0f + 130.0f && a < 1.2f) {
		e->attack_hit = true;
		play_at(e, 16107);              // the blade meets something (0x4be9d0, SE 0x3eeb)
		hit_james(p, ATK[k].id, ATK[k].ap, e);
	}
}

static void red_start_attack(Enemy* e, int a)
{
	anim_set(e, a);
	e->attacking = true;
	new_blow(e);
	e->cnt++;
	e->mlv = RED_ATTACK;
	e->slv = 1;
}

// 0x4bfb80, the stairwell (type 2): James on the upper flight (z > -99300) makes him climb by the
// points (98850, -99400) and (99200, -99000) and then go straight at him; James back below -99400
// with him above brings him down by (98850, -99400) and (100000, -101000). He swings on the way
// (the long swing after three attacks or when he is up at z >= -99500).
static void red_stairs(Enemy* e, const EnPlayer* p, float dt)
{
	static const float P1[2] = { 98850, -99400 }, P2[2] = { 99200, -99000 }, P3[2] = { 100000, -101000 };
	if (e->slv != 4 && p->z < -99400.0f && e->z < -99400.0f) { go_raw(e, RED_CHASE); return; }
	const float* t = NULL;
	switch (e->slv) {
	case 0:
		anim_set(e, 1);
		e->path_angle = e->yaw;
		e->slv = 1;
		// fall through
	case 1: t = P1; break;
	case 2: t = P2; break;
	case 4:
		red_attack_hit(e, p);
		if (!e->anim_end)
			return;
		e->attacking = false;
		anim_set(e, 1);
		e->slv = !e->attack_hit ? 1 : e->z < -99300.0f ? 6 : 5;
		return;
	case 5: t = P1; break;
	case 6: t = P3; break;
	}
	float tx = t ? t[0] : p->x, tz = t ? t[1] : p->z;
	if (t && hypotf(tx - e->x, tz - e->z) < 50.0f) {
		if (e->slv == 6) { go_raw(e, RED_CHASE); return; }
		e->slv++;                       // 1 -> 2 -> 3 (straight at James), 5 -> 6
	}
	if (e->slv > 4 && e->p_dist < 500.0f) { go_raw(e, RED_CHASE); return; }
	e->mark_angle = dir_to(e->x, e->z, tx, tz);
	approach_angle(&e->path_angle, e->mark_angle, red_turn() * dt * 60.0f);
	e->yaw = e->path_angle;
	e->rate = red_walk_rate(e);
	float a = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw));
	if (e->slv <= 3 && e->p_dist < 1500.0f && a < 0.1221730f && e->frame - RED_ANIM[1].start >= 20.0f &&
	    p->alive) {
		int an = (e->cnt > 2 || e->z >= -99500.0f) ? 4 : 3;
		anim_set(e, an);
		e->attacking = true;
		new_blow(e);
		e->cnt++;
		e->slv = 4;
	}
}

static void red_chase(Enemy* e, const EnPlayer* p, float dt)       // 0x4bf790
{
	if (e->slv == 0) {
		anim_set(e, 1);
		e->path_angle = e->yaw;
		e->slv = 1;
	}
	if (e->type == 2 && s_stage == 12) {
		if (p->z > -99300.0f) { go_raw(e, RED_STAIRS); return; }
		if (e->z > -99400.0f && p->z < -99400.0f) { go_raw(e, RED_STAIRS); e->slv = 5; anim_set(e, 1); return; }
	}
	steer(e, p->x, p->z);
	approach_angle(&e->path_angle, e->mark_angle, red_turn() * dt * 60.0f);
	e->yaw = e->path_angle;
	// 0x4a66c0: full speed facing James, half turned away
	e->rate = red_walk_rate(e) *
	          ((PI - fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw))) / PI + 1.0f) * 0.5f;
	int s = red_sense(e, p);
	if (s == 5) {
		red_start_attack(e, 6);
		e->mlv = RED_GRAB;
	} else if (s > 1) {
		red_start_attack(e, s == 3 ? 4 : s == 4 ? 5 : 3);
	}
}

static void red_attack(Enemy* e, const EnPlayer* p, float dt)      // 0x4bff10
{
	red_attack_hit(e, p);
	// keeps turning to follow James (1 degree a frame in the long swing on hard)
	// none at all in it below hard
	float t = e->anim != 4 ? red_turn() : s_diff > 2 ? 0.0174533f : 0.0f;
	approach_angle(&e->yaw, dir_to(e->x, e->z, p->x, p->z), t * dt * 60.0f);
	e->rate = red_attack_rate(e);
	e->path_angle = e->yaw;
	if (!e->anim_end)
		return;
	e->attacking = false;
	int s = red_sense(e, p);
	if (s >= 2 && s != 5)
		red_start_attack(e, s == 3 ? 4 : s == 4 ? 5 : 3);
	else
		go_raw(e, RED_CHASE);
}

// 0x4c00a0: the shove (attack 53); if it lands he lifts James (anime 7) and holds him up (anime 8)
// with attack 54 (kind 6, ap 0.2 every 1/60 s) until James struggles free; the meter is
// {0.35, 0.35, 0.7, 1.4} s of frame time (James' table for 0x35 at 0x533d00).
// 0x4c0370: dazed by the spray. He strikes twice at the nearest other enemy within 900, or stands 600 ticks,
// 90 less a level of difficulty.
static void red_confuse(Enemy* e, const EnPlayer* p, float dt)
{
	e->vx = e->vz = 0.0f;
	if (e->slv == 0) {
		e->attacking = false;
		anim_set(e, 2);
		anim_random_loops(e);
		e->slv = 1;
	} else if (e->slv == 1 && e->anim_end) {
		e->foe = spray_level() != 0 ? dazed_foe(e, 900.0f) : NULL;
		e->slv = e->foe ? 4 : 2;
		set_timer(e, 600 - 90 * s_diff);
	} else if (e->slv == 2 && reduce_timer(e, ticks60(dt)) <= 0) {
		go_raw(e, RED_WANDER);
	} else if (e->slv >= 4) {
		if (e->attacking && e->anim_end) {
			e->attacking = false;
			if (++e->slv > 5 || hypotf(e->foe->x - e->x, e->foe->z - e->z) >= 900.0f) { go_raw(e, RED_WANDER); return; }
		}
		if (!e->attacking) {
			anim_set(e, 3);
			e->rate = red_attack_rate(e);
			e->attacking = true;
			new_blow(e);
		}
		red_attack_hit(e, p);
		approach_angle(&e->yaw, dir_to(e->x, e->z, e->foe->x, e->foe->z), red_turn() * dt * 60.0f);
		e->path_angle = e->yaw;
	}
}

static void red_grab(Enemy* e, const EnPlayer* p, float dt)
{
	static const float meter[5] = { 0.35f, 0.35f, 0.7f, 1.4f, 1.4f };
	switch (e->slv) {
	case 1:
		approach_angle(&e->yaw, dir_to(e->x, e->z, p->x, p->z), 0.1745329f * dt * 60.0f);
		e->path_angle = e->yaw;
		if (!e->attack_hit) {
			red_attack_hit(e, p);
			if (e->attack_hit && !p->maria)
				grab_james(e, meter[s_diff]);
		}
		if (!e->anim_end)
			return;
		e->attacking = false;
		if (e->attack_hit && combat_held()) {
			anim_set(e, 7);
			e->slv = 2;
		} else {
			anim_set(e, 9);
			e->slv = 4;
		}
		return;
	case 2:
		if (!combat_held()) { anim_set(e, 9); e->slv = 4; return; }
		if (e->anim_end) { anim_set(e, 8); e->slv = 3; }
		return;
	case 3:
		if (!combat_held()) { anim_set(e, 9); e->slv = 4; return; }
		combat_hold_damage(0.2f, dt);
		return;
	default:
		if (e->anim_end) go_raw(e, RED_CHASE);
		return;
	}
}

// 0x4c05e0: the fight is over (time or HP ran out). Flag 144 sounds the siren (event 8, program 6). For 300
// ticks he goes on walking and turning at James, and while James is on the flight (z over -99400) he still
// swings and does not leave; then he walks down the stairs and out by the points at 0x893000 (x, y, z), from
// the third on through the walls (+0x10 bit 0x10, which enMoveExec 0x4a9e60 takes as no collision), on the
// stairs' own floor, sinks at the last one (+0x38, 500 a second) and raises flag 146 there (event 9,
// program 7, which removes him; the door out unlocks with it). The port walked him against the walls and
// gave up on each point after 8 seconds until 2026-11-23, which took up to a minute.
static void red_leave(Enemy* e, const EnPlayer* p, float dt)
{
	static const float PATH[6][3] = {
		{ 98850, -1700, -99400 }, { 98800, -1700, -99000 }, { 101136, -850, -98992 }, { 101136, -850, -99820 },
		{ 98800, 0, -99800 }, { 98800, 0, -98620 },
	};
	int ticks = (int)(dt * 60.0f + 0.5f);
	if (e->slv == 0) {
		ev_flag_set(144, true);
		e->attacking = false;
		anim_set(e, 1);
		e->path_angle = e->yaw;
		set_timer(e, 150);              // 0x4a6ba0(300), taken down twice a frame (here and in 0x4c0b00): 2.5 s
		e->slv = 1;
		return;
	}
	if (e->slv == 1) {
		approach_angle(&e->yaw, dir_to(e->x, e->z, p->x, p->z), red_turn() * dt * 60.0f);
		e->path_angle = e->yaw;
		e->rate = red_walk_rate(e);
		int left = reduce_timer(e, ticks);
		if (p->z > -99400.0f && red_sense(e, p) > 1) {
			anim_set(e, e->p_dist <= 900.0f && p->x <= 99000.0f && e->x >= 99000.0f ? 3 : 4);
			e->attacking = true;
			new_blow(e);
			e->slv = 2;
			return;
		}
		if (left > 0 || p->z >= -99400.0f)
			return;
		e->life = 0.0f;
		e->slv = e->z < -99400.0f ? 4 : e->z >= -99150.0f ? 6 : 5;
		return;
	}
	if (e->slv == 2) {                  // a swing (0x32, 0x33)
		e->rate = red_attack_rate(e);
		red_attack_hit(e, p);
		reduce_timer(e, ticks);
		if (!e->anim_end)
			return;
		e->attacking = false;
		anim_set(e, 1);
		e->slv = 1;
		return;
	}
	if (e->slv < 7 && p->z > -100000.0f && p->x < 100000.0f && e->p_dist < 1500.0f && p->alive && !combat_busy()) {
		anim_set(e, e->p_dist <= 900.0f && p->x <= 99000.0f && e->x >= 99000.0f ? 3 : 4);
		e->attacking = true;
		new_blow(e);
		e->slv = 2;
		return;
	}
	const float* t = PATH[e->slv - 4];
	float d = hypotf(t[0] - e->x, t[2] - e->z);
	e->life += dt;
	e->rate = fmaxf(red_walk_rate(e), 1.0f);
	if (d < 50.0f || (e->slv < 6 && e->life > 14.0f)) {   // (the port still gives up on the first two; the original takes 10 s to the first)
		e->life = 0.0f;
		if (++e->slv > 9) {
			ev_flag_set(146, true);
			e->used = false;
			return;
		}
		t = PATH[e->slv - 4];
		d = hypotf(t[0] - e->x, t[2] - e->z);
	}
	e->mark_angle = dir_to(e->x, e->z, t[0], t[2]);
	approach_angle(&e->path_angle, e->mark_angle, red_turn() * dt * 60.0f);
	e->yaw = e->path_angle;
	if (e->slv == 9)
		e->y += 500.0f * dt;            // +0x38: sinks (+0x10 bit 2: no floor)
}

// 0x4bf4f0: event control. Type 0 stands behind the bars; type 1 walks to the roof fence and raises
// flag 202 there (event 2, program 3: the demo where he pushes James through it).
static void red_event(Enemy* e, float dt)
{
	if (e->type == 0) {
		if (e->anim != 10) anim_set(e, 10);
		return;
	}
	if (e->anim != 1) {
		anim_set(e, 1);
		e->path_angle = e->yaw;
	}
	approach_angle(&e->path_angle, dir_to(e->x, e->z, 17800.0f, -23200.0f), red_turn() * dt * 60.0f);
	e->yaw = e->path_angle;
	if (hypotf(17800.0f - e->x, -23200.0f - e->z) < 50.0f && !ev_flag(202)) {
		ev_flag_set(202, true);
		anim_set(e, 0);
	}
}

static void red_sounds(Enemy* e, float f0, float dt)
{
	if (e->anim == 1) {
		// footsteps and the knife dragging on the floor (0x4be9d0, SE 0x3ef1 / 0x3ee4..)
		float a = f0 - RED_ANIM[1].start, b = e->frame - RED_ANIM[1].start;
		if (b < a) b += 30.0f;
		if ((a < 2.0f && b >= 2.0f) || (a < 17.0f && b >= 17.0f)) {
			play_at(e, 16113);
			play_at(e, 16100 + (int)(rnd() * 5.99f));
		}
	}
	// a groan every five seconds at the most (0x4bed70)
	e->sound_wait += dt * 60.0f;
	if (e->sound_wait >= 300.0f && rnd() < dt * 0.2f) {
		play_at(e, 16118 + (int)(rnd() * 1.99f));
		e->sound_wait = 0.0f;
	}
}

static void red_update(Enemy* e, const EnPlayer* p, float dt)       // 0x4c0b00
{
	e->p_dist = hypotf(p->x - e->x, p->z - e->z);
	float f0 = e->frame;
	if (e->ctrl == 4) {
		reset_damage(e);
		red_event(e, dt);
	} else {
		// type 2 takes damage on its HP (0x4bede0); others only lose endurance
		if (check_damage(e)) {
			if (sprayed(e) && (e->mlv <= RED_STAIRS || (e->mlv == RED_CONFUSE && e->slv < 4)))
				go_raw(e, RED_CONFUSE);
			else if (!sprayed(e) && e->mlv == RED_CONFUSE)
				e->attacking = false, go_raw(e, RED_WANDER);
			if (e->type == 2) {
				reduce_hp(e);
				if (sprayed(e) && spray_level() == 2) e->hp = 0.0f;
				if (is_dead(e) && e->mlv != RED_LEAVE && !e->attacking) go_raw(e, RED_LEAVE);
			} else {
				e->endurance -= e->damage;
				if (e->endurance < 0.0f) e->endurance = 0.0f;
			}
			{
				static const float wait[5] = { 180, 90, 60, 30, 1 };
				e->regain_wait = wait[s_diff];
			}
			reset_damage(e);
			e->hb = 0.0f;
		}
		if (e->type == 2 && is_dead(e) && e->mlv != RED_LEAVE && !e->attacking && !combat_held())
			go_raw(e, RED_LEAVE);           // a swing under way goes on first
		switch (e->mlv) {
		case RED_ATTACK: red_attack(e, p, dt); break;
		case RED_GRAB: red_grab(e, p, dt); break;
		case RED_STAIRS: red_stairs(e, p, dt); break;
		case RED_CONFUSE: red_confuse(e, p, dt); break;
		case RED_LEAVE: red_leave(e, p, dt); break;
		default: red_chase(e, p, dt); break;
		}
		if (!e->used)
			return;
		// endurance comes back at 200 a second, {180, 90, 60, 30, 1} ticks after the last hit (0x4bede0)
		if (e->regain_wait > 0.0f)
			e->regain_wait -= dt * 60.0f;
		else
			e->endurance += dt * 200.0f;
		if (e->endurance > e->endurance_max) e->endurance = e->endurance_max;
		// the stairwell fight lasts {20, 90, 180, 300, 600} seconds (+0xac)
		if (e->type == 2 && e->mlv != RED_LEAVE) {
			e->clock -= dt;
			if (e->clock <= 0.0f && !e->attacking)
				go_raw(e, RED_LEAVE);
		}
	}
	float adv = anim_step(e, dt);
	move_exec(e, adv, dt);
	red_sounds(e, f0, dt);
}

// Behind the bars (event control type 0, status 12) the PC lights him with nothing of his own: the
// red is ap50's record point light 4 (0x7fa758 in the record at 0x7fa5e8: colour 5, 0.9, 0.9, falloff
// 500..900, at (-99400, -1000, 31275), 375 in front of him at the height of his helmet), a character light
// like any other (chrlight.c, which lets it go past the doubled range as 0x8a2ed8 does).
//
// Port only, no PC counterpart (port/STATUS.md section 3): to make him read as a figure standing in
// red light from the far end of the corridor, he also gets a red point light behind him (as seen
// from the camera), which catches his outline, and a soft red haze behind him that the bars and
// the corridor's walls cut, swelling and fading slowly. Both only while he stands there; one light
// more on him and one quad.
static void red_bars_glow(const Enemy* e, const Mat4* view)
{
	float cam[3];
	for (int k = 0; k < 3; k++)          // eye = -R^T t (the view's rows: right, up, back)
		cam[k] = -(view->r[0].c[k] * view->r[0].w + view->r[1].c[k] * view->r[1].w +
		           view->r[2].c[k] * view->r[2].w);
	float dx = e->x - cam[0], dz = e->z - cam[2], n = sqrtf(dx * dx + dz * dz);
	if (n < 1.0f)
		return;
	dx /= n, dz /= n;                    // away from the camera, level
	const float rim[3] = { e->x + dx * 400.0f, e->y - 800.0f, e->z + dz * 400.0f };
	static const float rim_col[3] = { 4.0f, 0.3f, 0.2f };
	chrlight_add_point(rim, rim_col, 200.0f, 900.0f);
	// narrower than the corridor (700 wide, its ceiling about 1260 up), so it has faded before the
	// walls and the ceiling cut it
	// it breathes: a slow, uneven swell (two beats about every 3.5 s), never quite out
	float t = (float)((double)sys_time() / SYS_SECOND);
	float beat = 0.5f + 0.5f * sinf(t * 1.8f) * (0.75f + 0.25f * sinf(t * 0.7f));
	const float haze[3] = { e->x + dx * 200.0f, e->y - 600.0f, e->z + dz * 200.0f };
	const float haze_col[4] = { 255.0f, 18.0f, 10.0f, 110.0f + 50.0f * beat };
	roomfx_glow(haze, 330.0f, 650.0f, haze_col);
}

// 0x4bf2d0 enREDInitData
static void red_init(Enemy* e, int status)
{
	static const float vitality[5] = { 600, 2400, 4000, 5000, 7000 };
	static const float endurance[5] = { 200, 700, 1000, 1200, 1500 };
	static const s16 fight[5] = { 20, 90, 180, 300, 600 };
	e->ctrl = 1;
	e->mlv = RED_CHASE;
	e->slv = 0;
	e->path_angle = e->mark_angle = e->yaw;
	set_size(e, 150.0f, 900.0f, true);
	anim_set(e, 1);
	e->hp = e->hp_max = 1000000.0f;      // no random spread for this kind (0x4a5b50)
	e->endurance = e->endurance_max = endurance[s_diff];
	switch (status) {
	case 6:                             // the stairwell
		e->type = 2;
		e->hp = e->hp_max = vitality[s_diff];
		e->endurance = e->endurance_max = endurance[s_diff] * 0.3f;
		e->clock = fight[s_diff];
		break;
	case 12: e->ctrl = 4; e->type = 0; anim_set(e, 10); break;   // behind the bars
	case 15: e->ctrl = 4; e->type = 1; break;                    // the roof
	default: e->type = 0; break;
	}
}


// ---------------------------------------------------------------- shared by the bosses

static void face(Enemy* e, float tx, float tz, float rate, float dt)
{
	approach_angle(&e->yaw, dir_to(e->x, e->z, tx, tz), rate * dt * 60.0f);
	e->path_angle = e->yaw;
}

static void walk_to(Enemy* e, float tx, float tz, float rate, float dt)
{
	steer(e, tx, tz);
	approach_angle(&e->path_angle, e->mark_angle, rate * dt * 60.0f);
	e->yaw = e->path_angle;
}

static float frame_in(const Enemy* e) { return e->frame - anim_tab(e)[e->anim].start; }

// A blow that reaches out `reach` from the body within `arc`: James (when he is the target) and
// Maria. Returns true when James was hit.
static bool swing_hit(Enemy* e, const EnPlayer* p, int id, float ap, float reach, float arc)
{
	blow_others(e, id, reach, arc, ap);
	if (e->attack_hit || !p->alive)
		return false;
	float dx = p->x - e->x, dz = p->z - e->z;
	if (sqrtf(dx * dx + dz * dz) < reach + 130.0f && fabsf(wrap(atan2f(dx, dz) - e->yaw)) < arc) {
		e->attack_hit = true;
		if (!p->maria) {
			hit_james(p, id, ap, e);
			return true;
		}
	}
	return false;
}

// A point of a bone's space (its bind frame) in the room, by the pose the enemy has now.
static void bone_point(const Enemy* e, int bone, const float p[3], float out[3])
{
	const Character* c = &s_mdl[e->model].chr;
	const Mtx34 *v = &c->inv_bind[bone], *k = &c->skin[bone];
	float q[3], m[3];
	for (int i = 0; i < 3; i++)           // back through the inverse bind (a rotation and a move)
		q[i] = v->m[0][i] * (p[0] - v->m[0][3]) + v->m[1][i] * (p[1] - v->m[1][3]) + v->m[2][i] * (p[2] - v->m[2][3]);
	for (int i = 0; i < 3; i++)
		m[i] = k->m[i][0] * q[0] + k->m[i][1] * q[1] + k->m[i][2] * q[2] + k->m[i][3];
	float s = sinf(e->yaw), co = cosf(e->yaw);
	out[0] = e->x + co * m[0] + s * m[2], out[1] = e->y + m[1], out[2] = e->z + co * m[2] - s * m[0];
}

// Where a bone is in the room, by the pose the enemy has now (0x4a7370).
static void bone_origin(const Enemy* e, int bone, float out[3])
{
	const Mtx34* v = &s_mdl[e->model].chr.inv_bind[bone];
	float p[3];
	for (int i = 0; i < 3; i++)
		p[i] = -(v->m[0][i] * v->m[0][3] + v->m[1][i] * v->m[1][3] + v->m[2][i] * v->m[2][3]);
	bone_point(e, bone, p, out);
}

// ---------------------------------------------------------------- Abstract Daddy (kind 0x204, chr/pap)
//
// PC en_pap code (EnLOCAL kind 8): control 0x4b7e90, automatic 0x4b7df0, init 0x4b6390; states
// 0 Wander 0x4b65e0, 1 Straight 0x4b6980, 2 Chase 0x4b6d10, 3 Rush 0x4b6f00, 4 Attack 0x4b7160,
// 5 Damage 0x4b7460, 6 Confuse 0x4b7680, 7 Down 0x4b7750, 8 LastMove 0x4b5690, 9 dying 0x4a96c0.
// The fight (status 6, type 1) starts in Chase and never gives up; ordinary spawns (type 0, the
// labyrinth rows) start in Straight. EnPAPAnime 0x892c58 ({id, loop}; pap_anim at 0x6e087c).
static const ScuAnim PAP_ANIM[33] = {
	{ 0, 21, 0, 2048 },      // 0 5701
	{ 22, 49, 1, 2048 },     // 1 5702 walk (20.8 units a frame, feet 20 / 24)
	{ 0, 21, 1, 2048 },      // 2 5701 idle
	{ 70, 93, 1, 2048 },     // 3 5704 holding James after a lunge from the front
	{ 642, 665, 1, 2048 },   // 4 5727 holding him after a lunge from behind
	{ 114, 126, 0, 2048 },   // 5 5706 flinch (handgun)
	{ 127, 155, 0, 2048 },   // 6 5707 flinch (shotgun / rifle)
	{ 156, 184, 0, 2048 },   // 7 5708
	{ 185, 202, 0, 2048 },   // 8 5709 flinch (swing from the left)
	{ 203, 220, 0, 2048 },   // 9 5710 (from the right)
	{ 221, 235, 0, 2048 },   // 10 5711 (from above)
	{ 236, 264, 0, 2048 },   // 11 5712
	{ 265, 293, 0, 2048 },   // 12 5713
	{ 185, 202, 0, 2048 },   // 13 5709
	{ 294, 325, 0, 2048 },   // 14 5714 knocked down
	{ 326, 343, 0, 2048 },   // 15 5715
	{ 344, 364, 0, 2048 },   // 16 5716
	{ 365, 396, 0, 2048 },   // 17 5717
	{ 397, 428, 0, 2048 },   // 18 5718
	{ 429, 465, 0, 2048 },   // 19 5719
	{ 466, 494, 0, 2048 },   // 20 5720
	{ 495, 521, 0, 2048 },   // 21 5721
	{ 0, 21, 0, 2048 },      // 22
	{ 522, 554, 0, 2048 },   // 23 5722 gets up
	{ 0, 21, 1, 2048 },      // 24
	{ 555, 572, 1, 2048 },   // 25 5723 writhes
	{ 621, 621, 0, 0 },      // 26 5725 the body (last frame)
	{ 604, 621, 0, 2048 },   // 27 5725 dies
	{ 50, 69, 0, 2048 },     // 28 5703 lunge when James faces it
	{ 94, 113, 0, 2048 },    // 29 5705 recovers after a front lunge
	{ 573, 603, 0, 2048 },   // 30 5724 turns round
	{ 622, 641, 0, 2048 },   // 31 5726 lunge from behind
	{ 666, 685, 0, 2048 },   // 32 5728 recovers after it
};

static float pap_walk_rate(const Enemy* e)                     // 0x4b58e0
{
	static const float t[5] = { 0.7f, 0.8f, 1.0f, 1.2f, 1.5f };
	return t[s_diff] * (0.5f + 0.005f * hp_rate(e)) * (e->type == 1 ? 0.5f : 1.0f);
}

static float pap_turn(const EnPlayer* p)                       // 0x4b5950: radians per 1/60 s
{
	static const float t[5] = { 0.5f, 0.8f, 1.0f, 2.0f, 2.0f };
	return t[s_diff] * 0.0261799f * (light_index(p) == 3 ? 0.5f : 1.0f);
}

static float s_pap_r = 175.0f;            // the radius of James' column (0x4a6270), or Maria's

// 0x4b56d0: 2 lunge, 1 sees James, 0 not. A narrow look: 10 degrees either side, 2500 away. The lunge is from 405
// past his column's radius, which is 5 more than where the two columns stop each other.
static int pap_sense(Enemy* e, const EnPlayer* p)
{
	if (!p->alive || e->p_dist > 2500.0f || !line_of_sight(e, p))
		return 0;
	float a = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw));
	bool busy = !p->maria && combat_busy();
	if (!busy && a < 0.174533f && e->p_dist < s_pap_r + 405.0f - (e->mlv == PAP_RUSH ? 100.0f : 0.0f))
		return 2;
	return a <= 0.174533f ? 1 : 0;
}

static void pap_recover(Enemy* e, float dt)                    // 0x4b5870
{
	static const float r[5] = { 0, 10, 30, 60, 100 };
	e->endurance = fminf(fminf(e->endurance + r[s_diff] * dt, e->endurance_max), e->hp);
}

// Sounds (0x4b5f50): a groan 18305..18312 at 0.4 every two seconds while it moves about;
// footsteps 18300 on walk frames 2 and 16.
static void pap_sounds(Enemy* e, float f0, float dt)
{
	if (e->anim == 1) {
		float a = f0 - PAP_ANIM[1].start, b = e->frame - PAP_ANIM[1].start;
		if (b < a) b += 28.0f;
		if ((a < 2.0f && b >= 2.0f) || (a < 16.0f && b >= 16.0f))
			play_at(e, 18300);
	}
	if (e->mlv <= PAP_ATTACK) {
		e->sound_wait += dt * 60.0f;
		if (e->sound_wait >= 120.0f) {
			e->sound_wait = 0.0f;
			float pos[3] = { e->x, e->y, e->z };
			sfx_play_at(18305 + (int)(rnd() * 7.99f), 0.4f, pos);
		}
	}
}

static void pap_damage_check(Enemy* e)
{
	if (!check_damage(e))
		return;
	if (sprayed(e)) {                    // 0x4b5800: the spray dazes him at its weakest, kills at its strongest
		reduce_hp(e);
		if (spray_level() == 0)
			return;
		if (spray_level() == -1) { go_raw(e, PAP_CONFUSE); return; }
		e->hp = e->endurance = 0.0f;     // the endurance too: here he falls at once, on the PC with the next blow
		e->last_atk = 1;
	}
	go_raw(e, PAP_DAMAGE);
}

// 0x4b7680: stands dazed for 600 ticks, 90 less a level of difficulty.
static void pap_confuse(Enemy* e, float dt)
{
	if (check_damage(e)) {
		if (!sprayed(e)) { go_raw(e, PAP_DAMAGE); return; }
		reduce_hp(e);
		e->slv = 0;
	}
	e->vx = e->vz = 0.0f;
	if (e->slv == 0) {
		anim_set(e, 2);
		e->loop_limit = 5 - (s_diff > 2);
		e->slv = 1;
	} else if (e->slv == 1 && e->anim_end) {
		set_timer(e, 600 - 90 * s_diff);
		e->slv = 2;
	} else if (e->slv == 2 && reduce_timer(e, ticks60(dt)) <= 0) {
		go_raw(e, PAP_WANDER);
	}
}

// 0x4b5fc0: turns to mark_angle, held off the walls: a wall 300 past its size on one side of the way there turns the
// way to the other. Turning about (anime 30) it goes by a sine over the clip, {1, 1, 1, 1.5, 2} x 6 degrees a tick.
static void pap_turn_to(Enemy* e, const EnPlayer* p, float dt)
{
	static const float k[5] = { 1.0f, 1.0f, 1.0f, 1.5f, 2.0f };                      // 0x4b59a0
	float t = pap_turn(p) * dt * 60.0f;
	if (e->anim == 30) {
		t = sinf(frame_in(e) * 2400.0f * 0.00004f) * 0.1047198f * k[s_diff] * dt * 60.0f;
		if (t < 0.0f) t = 0.0f;
	} else {
		float a = e->mark_angle, s = sinf(a), c = cosf(a), r = e->size, w = t;
		float x = e->x + s * (r + 300.0f), z = e->z + c * (r + 300.0f);
		if (path_probe(e, x + c * r, z - s * r) >= 0.0f) a -= w;
		if (path_probe(e, x - c * r, z + s * r) >= 0.0f) a += w;
		e->mark_angle = wrap(a);
	}
	approach_angle(&e->path_angle, e->mark_angle, t);
	e->yaw = e->path_angle;
}

static void pap_about(Enemy* e)                                // anime 30, at 0x4b59a0's speed
{
	static const float k[5] = { 1.0f, 1.0f, 1.0f, 1.5f, 2.0f };
	anim_set(e, 30);
	e->rate = k[s_diff];
}

static void pap_walk(Enemy* e)
{
	anim_set(e, 1);
	e->rate = pap_walk_rate(e);
}

static void pap_ahead(Enemy* e, float a)
{
	e->tx = e->x + sinf(a) * 1500.0f, e->tz = e->z + cosf(a) * 1500.0f;
}

static float pap_facing(const Enemy* e, const EnPlayer* p)     // 0x4a66c0
{
	float off = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw));
	return (((PI - off) / PI) + 1.0f) * 0.5f;
}

static void pap_chase(Enemy* e, const EnPlayer* p, float dt)   // 0x4b6d10
{
	pap_damage_check(e);
	if (e->mlv != PAP_CHASE) return;
	if (e->slv == 0) { pap_walk(e); e->slv = 1; }
	else if (e->slv == 2 && e->anim_end) { pap_walk(e); e->slv = 1; }
	if (combat_held() && e->p_dist < 1000.0f) { go_raw(e, PAP_STRAIGHT); return; }   // another has him
	e->mark_angle = dir_to(e->x, e->z, p->x, p->z);
	e->path_angle = e->yaw;
	pap_turn_to(e, p, dt);
	if (e->slv != 2) {
		e->rate = pap_walk_rate(e) * pap_facing(e, p);
		int s = pap_sense(e, p);
		if (s == 2) go_raw(e, PAP_ATTACK);
		else if (s == 0 && e->type == 0 && (e->p_dist > 2500.0f || s_james_boxed)) go_raw(e, PAP_WANDER);
		else if (fabsf(wrap(e->mark_angle - e->path_angle)) > PI / 2.0f) { pap_about(e); e->slv = 2; }
	}
	pap_recover(e, dt);
}

// 0x4b65e0 Wander and 0x4b6980 Straight (the listed ones start in it): about, with a stop now and then and a turn on
// the spot for more than a quarter. Straight never gives chase: only a lunge at who comes before it, or a blow.
static void pap_wander(Enemy* e, const EnPlayer* p, float dt)
{
	pap_damage_check(e);
	bool wander = e->mlv == PAP_WANDER;
	if (!wander && e->mlv != PAP_STRAIGHT) return;
	if (wander) {
		int s = pap_sense(e, p);
		if (s == 2) { go_raw(e, PAP_ATTACK); return; }
		if (s == 1 || e->p_dist < 1000.0f) { go_raw(e, PAP_CHASE); return; }
	}
	bool stop = false;
	switch (e->slv) {
	case 0:
		pap_walk(e);
		e->path_angle = e->mark_angle = e->yaw;
		pap_ahead(e, e->yaw);
		e->slv = 1;
		break;
	case 1:
		stop = chance(wander ? 0.01f : 0.001f, dt);
		if (stop)
			break;
		if (!wander && pap_sense(e, p) == 2) { go_raw(e, PAP_ATTACK); return; }
		if (wander && (hypotf(e->tx - e->x, e->tz - e->z) < 750.0f || chance(0.01f, dt)))
			pap_ahead(e, e->yaw + (rnd() - 0.5f) * (PI / 2.0f));
		if (steer(e, e->tx, e->tz)) {
			stop = !wander && chance(0.01f, dt);
			pap_ahead(e, e->mark_angle);
			e->path_wait = 0.0f;
		}
		break;
	default:                            // 2 stands, 3 turns about
		if (!e->anim_end) {
			if (e->slv == 2 && !wander) return;
			break;
		}
		pap_walk(e);
		e->slv = 1;
	}
	if (stop) {
		anim_set(e, 2);
		e->loop_limit = 5 - (s_diff > 2);   // 0x4b5a90: (10 - 0.4 x the level) x half its frames, about
		e->slv = 2;
		if (!wander) return;
	}
	pap_turn_to(e, p, dt);
	if (e->slv != 3) {
		bool about = fabsf(wrap(e->mark_angle - e->path_angle)) > PI / 2.0f;
		if (!about && combat_held() && e->p_dist < 1000.0f) {        // another has James: turns its back
			float a = dir_to(e->x, e->z, p->x, p->z);
			about = fabsf(wrap(a - e->yaw)) < PI / 3.0f;
			if (about) e->mark_angle = wrap(a + PI);
		}
		if (about) { pap_about(e); e->slv = 3; }
	}
	if (!wander)
		pap_ahead(e, e->mark_angle);
	pap_recover(e, dt);
}

// 0x4b6f00: after a handgun hit it charges for five seconds at 1.25 x speed, shrugging off up to
// eight handgun bullets at 0.4 x.
static void pap_rush(Enemy* e, const EnPlayer* p, float dt)
{
	if (e->slv == 0) {
		anim_set(e, 1);
		set_size(e, 200.0f, 650.0f, false);
		set_timer(e, 300);
		e->amb_n = 0;
		e->slv = 1;
	}
	if (check_damage(e)) {
		if (sprayed(e)) {
			pap_damage_check(e);
			if (e->mlv != PAP_RUSH)
				return;
		} else if ((e->last_atk == 1 || e->last_atk == 2) && e->amb_n < 8 && e->hp > e->damage) {
			e->damage *= 0.4f;
			reduce_hp(e);
			e->amb_n++;
		} else {
			go_raw(e, PAP_DAMAGE);
			return;
		}
	}
	e->mark_angle = dir_to(e->x, e->z, p->x, p->z);
	e->path_angle = e->yaw;
	pap_turn_to(e, p, dt);
	e->rate = pap_walk_rate(e) * pap_facing(e, p) * 1.25f;
	if (combat_held()) {                // another has James: turns its back
		go_raw(e, PAP_STRAIGHT);
		e->mark_angle = wrap(e->mark_angle + PI);
		pap_about(e);
		e->slv = 3;
		return;
	}
	if (pap_sense(e, p) == 2) { e->flags |= 0x40; go_raw(e, PAP_ATTACK); return; }
	if (reduce_timer(e, (int)(dt * 60.0f + 0.5f)) <= 0) {
		set_size(e, 400.0f, 650.0f, false);
		go_raw(e, PAP_CHASE);
	}
	pap_recover(e, dt);
}

// 0x4b7160: the lunge (attack 63: kind 2, ap 10, reach 400, frames 0..19). If it catches James it
// slides over him and holds him (attack 64, kind 6, ap 0.2 every 1/60 s) until he struggles free;
// his meter is {0.5, 0.5, 1.0, 2.0} s of frame time (0x533d00 for 0x3f). Then it backs off.
// 0x53db30 for attack 63, tested by 0x544170: from bone 14 (a head) 400 along (293, 226, 0) of its space, against
// James' column of 150. From his feet it reaches 420 to 850 ahead.
static bool pap_lunge_hit(Enemy* e, const EnPlayer* p)
{
	static const float ZERO[3] = { 0, 0, 0 }, AIM[3] = { 293.0f, 226.0f, 0.0f };
	if (e->attack_hit && e->maria_hit)
		return false;
	float o[3], a[3];
	chr_pose(&s_mdl[e->model].chr, &s_mdl[e->model].anim, e->frame);
	bone_point(e, 14, ZERO, o);
	bone_point(e, 14, AIM, a);
	float d[3] = { a[0] - o[0], a[1] - o[1], a[2] - o[2] }, n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	float dx = d[0] / n * 400.0f, dz = d[2] / n * 400.0f, l = dx * dx + dz * dz;
	float t = l > 1.0f ? ((p->x - o[0]) * dx + (p->z - o[2]) * dz) / l : 0.0f;
	t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
	blow_others(e, 63, 850.0f, 0.4f, 10.0f);
	if (e->attack_hit || !p->alive || hypotf(o[0] + dx * t - p->x, o[2] + dz * t - p->z) > 150.0f)
		return false;
	e->attack_hit = true;
	if (p->maria)
		return false;
	hit_james(p, 63, 10.0f, e);
	return true;
}

static void pap_attack(Enemy* e, const EnPlayer* p, float dt)
{
	static const float meter[5] = { 0.5f, 0.5f, 1.0f, 2.0f, 2.0f };
	if (e->slv < 2 || !combat_held()) {
		if (!(e->flags & 0x40) && check_damage(e)) {
			e->vx = e->vz = 0.0f;
			if (e->slv >= 2) combat_grab_james(0.0f);
			go_raw(e, PAP_DAMAGE);
			return;
		}
	} else {
		reset_damage(e);                // hits are lost while it holds James
	}
	switch (e->slv) {
	case 0: {
		// from behind when James has his back to it (0x4a6250)
		bool behind = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - p->yaw)) < PI / 2.0f;
		anim_set(e, behind ? 31 : 28);
		e->ival = behind;
		set_size(e, 150.0f, 650.0f, false);
		e->attacking = true;
		new_blow(e);
		e->slv = 1;
		break;
	}
	case 1:
		face(e, p->x, p->z, 0.0261799f, dt);
		if (!e->attack_hit && frame_in(e) <= 19.99f && pap_lunge_hit(e, p))
			grab_james(e, meter[s_diff]);
		if (e->attack_hit && combat_held()) {
			// slides up to James (velocity 4 x the gap to the point 150 short of him)
			float a = dir_to(e->x, e->z, p->x, p->z);
			e->vx = (p->x - sinf(a) * 150.0f - e->x) * 4.0f;
			e->vz = (p->z - cosf(a) * 150.0f - e->z) * 4.0f;
			set_size(e, 0.0f, 650.0f, false);
		}
		if (!e->anim_end)
			break;
		e->attacking = false;
		e->vx = e->vz = 0.0f;
		if (e->attack_hit && combat_held()) {
			anim_set(e, e->ival ? 4 : 3);
			e->slv = 2;
		} else {
			anim_set(e, e->ival ? 32 : 29);
			e->slv = 4;
		}
		break;
	case 2:
		combat_hold_damage(0.2f, dt);
		if (!combat_held()) {
			anim_set(e, e->ival ? 32 : 29);
			e->slv = 3;
		}
		break;
	case 3:
		e->vx = -sinf(e->yaw) * 500.0f, e->vz = -cosf(e->yaw) * 500.0f;   // backs off
		// fall through
	case 4:
		if (e->anim_end) {
			e->vx = e->vz = 0.0f;
			set_size(e, 400.0f, 650.0f, false);
			e->flags &= ~0x40u;
			go_raw(e, e->type == 1 ? PAP_CHASE : PAP_WANDER);
		}
		break;
	}
}

// 0x4b7460: no flinch while its endurance is full; otherwise a flinch, or a knock-down when the
// endurance is gone (or by a roll under 100). Health gone in the fight: the last move.
static void pap_damage(Enemy* e, const EnPlayer* p, float dt)
{
	(void)p, (void)dt;
	e->vx = e->vz = 0.0f;
	if (e->slv == 0) {
		if (e->endurance >= e->endurance_max && !e->attacking) {
			reduce_hp(e);
			if (is_dead(e) && e->type == 1) { go_raw(e, PAP_LAST); return; }
			set_timer(e, 10);
			e->slv = 3;
			return;
		}
		e->attacking = false;
		float side = blow_side(e);
		float en = reduce_hp(e);
		int a;
		if (en <= 0.0f || (en < 100.0f && rnd() > 0.8f + 0.002f * en)) {
			a = down_anim(e, side);
			if (e->type == 1 && is_dead(e)) {
				anim_set(e, a);
				go_raw(e, PAP_LAST);
				return;
			}
		} else {
			a = flinch_anim(e, side);
		}
		anim_set(e, a);
		if (a >= 14 && a <= 21) {
			e->flags |= 0x10000;
			set_size(e, 300.0f, 250.0f, false);
			e->slv = 2;
		} else {
			e->slv = 1;
		}
		return;
	}
	if (e->slv == 3) {
		if (check_damage(e)) { e->slv = 0; return; }
		if (reduce_timer(e, (int)(dt * 60.0f + 0.5f)) <= 0) go_raw(e, PAP_CHASE);
		return;
	}
	if (e->slv == 1) {
		if (check_damage(e)) { e->slv = 0; return; }
		if (!e->anim_end) return;
		go_raw(e, (e->type == 1 || s_diff >= 2) && (e->last_atk == 1 || e->last_atk == 2) ? PAP_RUSH : PAP_CHASE);
		return;
	}
	if (e->anim_end) {                  // slv 2: knocked down
		e->flags &= ~0x10000u;
		go_raw(e, PAP_DOWN);
	}
}

// 0x4b7750: the boss (type 1) gets straight back up (health + 100); the others lie a while,
// writhing, and can be stomped.
static void pap_down(Enemy* e, const EnPlayer* p, float dt)
{
	int ticks = (int)(dt * 60.0f + 0.5f);
	switch (e->slv) {
	case 0:
		reset_damage(e);
		anim_set(e, 25);
		if (is_dead(e)) {
			if (e->type == 1) { go_raw(e, PAP_LAST); return; }
			anim_set(e, 27);
			go_raw(e, PAP_DYING);
			return;
		}
		set_timer(e, e->type == 1 ? 0 : (int[5]){ 900, 480, 360, 300, 240 }[s_diff]);
		e->slv = 1;
		return;
	case 1:
		if (check_damage(e)) {
			if (e->last_atk >= 31 && e->last_atk <= 40 && e->type == 0) e->damage = e->hp;   // a stomp kills
			if (sprayed(e)) e->hp = 0.0f;
			reduce_hp(e);
			if (is_dead(e)) { anim_set(e, 27); go_raw(e, e->type == 1 ? PAP_LAST : PAP_DYING); return; }
			set_timer(e, 60);
			return;
		}
		if (reduce_timer(e, ticks) > 0 || (p->stomping && e->type == 0))
			return;
		anim_set(e, 23);
		e->flags |= 0x10000;
		set_size(e, 400.0f, 650.0f, false);
		add_hp(e, 100.0f);
		e->slv = 2;
		return;
	case 2:
		if (!e->anim_end) return;
		e->flags &= ~0x10000u;
		go_raw(e, PAP_CHASE);
		return;
	}
}

// 0x4b5690 LastMove: falls (at 1/8 speed), then flag 334 runs the after-fight program (event 4,
// program 4 0x581090) and the body is the Enemy_List row with condition 0x240.
static void pap_last(Enemy* e)
{
	reset_damage(e);
	e->vx = e->vz = 0.0f;
	if (e->slv == 0) {
		e->rate = 0.125f;
		e->slv = 1;
	}
	if (frame_in(e) > 9.0f || e->anim_end) {
		ev_flag_set(334, true);
		go_raw(e, PAP_DYING);
	}
}

static void pap_update(Enemy* e, const EnPlayer* feet, float dt)
{
	EnPlayer q = *feet;                  // 0x4a6130: James is his push column's centre (0x1fbaab0), not his feet
	const EnPlayer* p = &q;
	s_pap_r = 150.0f;
	if (!q.maria) {
		float ahead;
		combat_column_now(&s_pap_r, &ahead);
		q.x += sinf(q.yaw) * ahead, q.z += cosf(q.yaw) * ahead;
	}
	e->p_dist = hypotf(p->x - e->x, p->z - e->z);
	float f0 = e->frame;
	switch (e->mlv) {
	case PAP_WANDER: case PAP_STRAIGHT: pap_wander(e, p, dt); break;
	case PAP_CHASE: pap_chase(e, p, dt); break;
	case PAP_RUSH: pap_rush(e, p, dt); break;
	case PAP_ATTACK: pap_attack(e, p, dt); break;
	case PAP_DAMAGE: pap_damage(e, p, dt); break;
	case PAP_CONFUSE: pap_confuse(e, dt); break;
	case PAP_DOWN: pap_down(e, p, dt); break;
	case PAP_LAST: pap_last(e); break;
	case PAP_DYING:
		if (e->slv == 0) {
			e->vx = e->vz = 0.0f;
			if (e->type == 0) mark_killed(e);
			e->dead_flag = true;
			e->slv = 1;
		}
		break;
	}
	if (e->rate == 0.0f && e->mlv != PAP_DAMAGE) e->rate = 1.0f;
	float adv = anim_step(e, dt);
	move_exec(e, adv, dt);
	pap_sounds(e, f0, dt);
}

// 0x4b6390: the fight (status 6) has health {900, 2500, 5000, 7000} and endurance {300, 400, 600,
// 800}; the others {500, 750, 1000, 2000} / {150, 285, 380, 500}. No random spread for this kind.
static void pap_init(Enemy* e, int status)
{
	static const float hp6[5] = { 900, 2500, 5000, 7000, 10000 }, en6[5] = { 300, 400, 600, 800, 1000 };
	static const float hp0[5] = { 500, 750, 1000, 2000, 4000 }, en0[5] = { 150, 285, 380, 500, 600 };
	e->ctrl = 1;
	e->path_angle = e->mark_angle = e->yaw;
	set_size(e, 400.0f, 650.0f, true);
	anim_set(e, 2);
	if (status == 13 || status == 5) {
		anim_set(e, status == 13 ? 26 : 27);
		e->mlv = PAP_DYING;
		e->hp = 0.0f;
		set_size(e, 300.0f, 250.0f, true);
		e->dead_flag = true;
		e->slv = 1;
		return;
	}
	bool fight = status == 6;
	e->type = fight ? 1 : 0;
	e->mlv = fight ? PAP_CHASE : PAP_STRAIGHT;
	e->hp = e->hp_max = (fight ? hp6 : hp0)[s_diff];
	e->endurance = e->endurance_max = (fight ? en6 : en0)[s_diff];
}

// ---------------------------------------------------------------- the other Pyramid Head (kind 0x209, chr/oni)
//
// PC en_oni code (EnLOCAL kind 5): control 0x4be7f0 (1 automatic 0x4be550, 4 event 0x4be740),
// init 0x4bbe50. Four uses: the hospital chase (status 15, event control: a route of 14 points,
// James or Maria, whoever is nearer, as the target), the two in the hotel (status 6, type 2, the
// only ones that can be beaten), the labyrinth wanderers (status 0, invulnerable) and the hotel
// bodies (status 13). EnONIAnime 0x892e58 (oni_anim at 0x6b22bc). The spear is part of the model.
static const ScuAnim ONI_ANIM[16] = {
	{ 0, 17, 1, 2048 },      // 0 5401
	{ 18, 63, 1, 2048 },     // 1 5402 walk (9.6 units a frame, feet 12 / 13)
	{ 0, 17, 1, 2048 },      // 2 5401 idle
	{ 64, 102, 0, 2048 },    // 3 5403 thrust (attack 55)
	{ 236, 264, 1, 2048 },   // 4 5410 swings over and over (attack 56)
	{ 223, 235, 0, 2048 },   // 5 5409 into the swings
	{ 265, 277, 0, 2048 },   // 6 5411 out of them
	{ 103, 127, 0, 2048 },   // 7 5404 flinches (shot from behind)
	{ 128, 149, 0, 2048 },   // 8 5405 (from the front)
	{ 150, 171, 0, 2048 },   // 9 5406
	{ 172, 200, 0, 2048 },   // 10 5407
	{ 201, 222, 0, 2048 },   // 11 5408
	{ 278, 306, 0, 2048 },   // 12 5412
	{ 307, 335, 0, 2048 },   // 13 5413
	{ 336, 357, 0, 2048 },   // 14 5414
	{ 358, 359, 0, 0 },      // 15 5415 the body
};

static float oni_turn(void)
{
	static const float t[5] = { 0.5f, 0.7f, 1.0f, 1.2f, 1.5f };   // 0x4bbd50
	return t[s_diff] * 0.05236f;
}

static float oni_walk_rate(const Enemy* e)                     // 0x4bbc10
{
	static const float t[5] = { 0.6f, 0.8f, 1.0f, 1.0f, 1.0f };
	float k = e->endurance_max > 0.0f ? e->endurance / e->endurance_max : 1.0f;
	return (0.25f + 0.75f * k) * t[s_diff] * (e->type == 1 ? 1.5f : 1.0f);
}

static float oni_attack_rate(const Enemy* e)                   // 0x4bbc80
{
	static const float t[5] = { 0.75f, 0.8f, 1.0f, 1.0f, 1.0f };
	float k = e->endurance_max > 0.0f ? e->endurance / e->endurance_max : 1.0f;
	return (0.25f + 0.75f * k) * t[s_diff];
}

static Enemy* oni_partner(const Enemy* e);

// 0x4bc6b0: 2 James within 1250 and 10 degrees ahead, 1 aware of him, 0 not; for one of the hotel pair 4,
// the run of swings: James within 1100, the other one farther than that, and he himself in the middle of
// the room (x -22100..-17900, z 19500..24500). The hotel pair take
// turns: neither may start an attack while the other is in its thrust (state 6 up to sub 1), its
// run of swings (7) or the thrust from a corner (3 sub 4); that is when the one waiting stands off.
static int oni_sense(const Enemy* e, const EnPlayer* p)
{
	static const float feel[5] = { 1000, 1500, 2000, 2500, 3000 };
	if (!p->alive) return 0;
	if (!line_of_sight(e, p)) return p->light ? 1 : 0;
	if (e->p_dist > feel[s_diff] * (light_index(p) == 3 ? 0.75f : 1.0f)) return 0;
	if (!p->maria && combat_busy()) return 1;
	if (e->type == 2) {
		const Enemy* o = oni_partner(e);
		if (o && (o->mlv == ONI_THRUST || o->mlv == ONI_SWINGS || (o->mlv == ONI_CORNER && o->slv == 4))) return 1;
		if (e->p_dist < 1100.0f && (!o || hypotf(o->x - e->x, o->z - e->z) > 1100.0f) && e->x > -22100.0f &&
		    e->x < -17900.0f && e->z > 19500.0f && e->z < 24500.0f)
			return 4;
	}
	if (e->p_dist < 1250.0f && fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw)) < 0.1745f) return 2;
	return 1;
}

// Attack 55 (kind 3, ap 30, reach 700, frames 17..23) and 56 (kind 2, ap 50, reach 700, frames
// 0..28 of each swing loop). The oni do not hurt each other.
// The reach is 700 past the spear's skeleton node 20 (0x53c830); he thrusts from 1250, so the port
// counts 1150 from his body.
#define ONI_REACH 1150.0f

static void oni_attack_hit(Enemy* e, const EnPlayer* p)
{
	if (!e->attacking) return;
	float f = frame_in(e);
	if (e->anim == 3 && f >= 17.0f && f <= 23.99f) {
		if (swing_hit(e, p, 55, 30.0f, ONI_REACH, 0.8f))
			play_at(e, 16108);          // 0x3eec on contact
	} else if (e->anim == 4) {
		swing_hit(e, p, 56, 50.0f, ONI_REACH, 1.0f);
	}
}

static void oni_start_thrust(Enemy* e)
{
	anim_set(e, 3);
	e->rate = oni_attack_rate(e);
	e->attacking = true;
	new_blow(e);
}

static void oni_sounds(Enemy* e, float f0)
{
	if (e->anim == 1) {
		float a = f0 - ONI_ANIM[1].start, b = e->frame - ONI_ANIM[1].start;
		if (b < a) b += 46.0f;
		if ((a < 4.0f && b >= 4.0f) || (a < 26.0f && b >= 26.0f))
			play_at(e, 16113);          // 0x3ef1 on keys 22 and 44
	} else if (e->anim == 4) {
		float a = f0 - ONI_ANIM[4].start, b = e->frame - ONI_ANIM[4].start;
		if (b < a) b += 29.0f;
		if ((a < 5.0f && b >= 5.0f) || (a < 20.0f && b >= 20.0f))
			play_at(e, 16109);          // 0x3eed, the swing
	}
}

// The hotel pair's damage (0x4bc420, type 2): x1.5 while it attacks or for the rifle, x5 for the
// great knife's heavy swings (17 / 18); what goes past 0 health is taken from the other one at
// x0.75. A spent endurance makes it flinch except for the handgun and the plank.
static Enemy* oni_partner(const Enemy* e)
{
	if (e->ival2 < 0 || e->ival2 >= ENEMY_MAX) return NULL;
	Enemy* o = &s_en[e->ival2];
	return o->used && o->kind == EN_KIND_ONI ? o : NULL;
}

// The states 0x4bce90 .. 0x4be060 turn to the dazed one (0x4be300) when the spray gets through; any other
// blow brings him out of it.
static void oni_daze(Enemy* e, bool spray)
{
	if (spray ? e->mlv == ONI_CONFUSE && e->slv >= 4 : e->mlv != ONI_CONFUSE)
		return;
	if (e->mlv == ONI_FLINCH || e->mlv == ONI_SUICIDE || e->mlv == ONI_BODY)
		return;
	e->attacking = false;
	go_raw(e, spray ? ONI_CONFUSE : ONI_WANDER);
}

static void oni_take_damage(Enemy* e)
{
	static const s16 stun[5] = { 180, 90, 60, 40, 30 };
	int id = e->last_atk;
	bool spray = sprayed(e);
	if (!(e->type == 2 && (id == 1 || id == 2 || id == 12 || id == 13)))
		e->timer2 = stun[s_diff];
	if (e->type != 2) {
		e->endurance = fmaxf(e->endurance - e->damage, 0.0f);
		reset_damage(e);
		oni_daze(e, spray);
		return;
	}
	if (spray && spray_level() == 2)
		e->hp = 0.0f;
	float d = e->damage * (e->attacking ? 1.5f : 1.0f) * (id == 6 ? 1.5f : 1.0f) * (id == 17 || id == 18 ? 5.0f : 1.0f);
	if (id == 14 || id == 17) e->endurance = 0.0f;
	e->hp -= d;
	if (e->hp < 0.0f) {
		Enemy* o = oni_partner(e);
		if (o) o->hp = fmaxf(o->hp + e->hp * (id >= 19 && id <= 22 ? 0.5f : 1.0f) * 0.75f, 0.0f);
		e->hp = 0.0f;
	}
	e->endurance -= d;
	reset_damage(e);
	if (e->endurance <= 0.0f && !(id == 1 || id == 2 || id == 12 || id == 13) && (e->mlv < ONI_FLINCH || e->mlv >= ONI_FLANK)) {
		e->attacking = false;
		go_raw(e, ONI_FLINCH);
		return;
	}
	oni_daze(e, spray);
}

// 0x4be300: dazed by the spray. He strikes twice at the nearest other enemy within 1250, his twin in the
// hotel, or stands 600 ticks, 90 less a level of difficulty.
static void oni_confuse(Enemy* e, const EnPlayer* p, float dt)
{
	if (e->slv == 0) {
		anim_set(e, 2);
		e->loop_limit = 7 - s_diff;
		e->slv = 1;
	} else if (e->slv == 1 && e->anim_end) {
		e->foe = spray_level() != 0 ? dazed_foe(e, 1250.0f) : NULL;
		e->slv = e->foe ? 4 : 2;
		set_timer(e, 600 - 90 * s_diff);
	} else if (e->slv == 2 && reduce_timer(e, ticks60(dt)) <= 0) {
		go_raw(e, ONI_WANDER);
	} else if (e->slv >= 4) {
		if (e->attacking && e->anim_end) {
			e->attacking = false;
			if (++e->slv > 5 || hypotf(e->foe->x - e->x, e->foe->z - e->z) >= 1250.0f) { go_raw(e, ONI_WANDER); return; }
		}
		if (!e->attacking)
			oni_start_thrust(e);
		oni_attack_hit(e, p);
		face(e, e->foe->x, e->foe->z, oni_turn(), dt);
	}
}

static int oni_flinch_anim(const Enemy* e)                     // 0x4bb910
{
	float side = blow_side(e);
	switch (e->last_atk) {
	case 4: case 6: return fabsf(side) <= PI / 2.0f ? 8 : 7;
	case 14: case 17: return 9;
	case 18: return fabsf(side) <= PI / 2.0f ? 11 : 10;
	case 19: case 20: return side < 0.0f ? 12 : 13;
	case 21: case 22: return 14;
	default: return 2;
	}
}

// The suicide spots in the hotel (0x892f7c / 0x892f8c): when both are beaten (or the clock ran
// out on beginner..normal) they walk there, turn, and flag 483 runs the demo (event 8, program 2).
static const float ONI_SPOT[2][3] = { { -19344.45f, 21723.15f, -0.5236f }, { -19622.80f, 22746.35f, 0.7854f } };

// The hotel pair's teamwork (type 2, room ru25). Once a second (0x4bcff0) the one farther from
// James, while the other chases or attacks, either flanks (state 2, 0x4bd230) or, with James in a
// corner of the room, guards the way out of it (state 3, 0x4bd780). The corner test (0x4bba10) is
// James outside x -21800..-18200 and outside z 19800..24200.
static bool oni_cornered(const EnPlayer* p)
{
	return (p->z < 19800.0f || p->z > 24200.0f) && (p->x < -21800.0f || p->x > -18200.0f);
}

static void oni_attack_or(Enemy* e, const Enemy* o, int s)
{
	// 0x4bd230: in range, the thrust, or the run of swings when the partner is more than 750 away
	if (s == 4) { go_raw(e, ONI_SWINGS); return; }
	if (s != 2) return;
	if (o && hypotf(o->x - e->x, o->z - e->z) > 750.0f) { go_raw(e, ONI_SWINGS); return; }
	oni_start_thrust(e);
	go_raw(e, ONI_THRUST);
	e->slv = 1;
}

static void oni_pose(Enemy* e, int a)                          // 0x4bba70: one that plays already goes on
{
	if (e->anim != a) anim_set(e, a);
}

// Flanking (0x4bd230), a fifth faster than the chase. 1: to the point 40 degrees round James from the
// partner's line to him (the side is the sign of its own bearing less the partner's, chosen again every
// second), as far from him as it is now (at most 2500) or 250 short of a wall in the way. 2, more than 100
// degrees round from the partner: to the point 500 behind him. 3, its way blocked or James within 1000:
// straight at him. 4: stands facing him while he is within 500. Back to the chase beyond 4000, or when it is
// 150 nearer to James than the partner.
static void oni_flank(Enemy* e, const EnPlayer* p, float dt)
{
	Enemy* o = oni_partner(e);
	if (!o) { go_raw(e, ONI_CHASE); return; }
	if (oni_cornered(p)) { go_raw(e, ONI_CORNER); return; }
	oni_attack_or(e, o, oni_sense(e, p));
	if (e->mlv != ONI_FLANK) return;
	if (e->p_dist > 4000.0f || e->p_dist < o->p_dist - 150.0f) { go_raw(e, ONI_CHASE); return; }
	float own = dir_to(e->x, e->z, p->x, p->z), part = dir_to(o->x, o->z, p->x, p->z), apart = wrap(own - part);
	bool near = e->p_dist < 500.0f;
	if (e->slv == 0) {
		oni_pose(e, near ? 2 : 1);
		e->aux[0] = 0.0f;
		e->slv = near ? 4 : 1;
		if (near) return;
	}
	e->rate = e->anim == 1 ? oni_walk_rate(e) * 1.2f : 1.0f;
	if (e->slv == 1) {
		e->aux[0] -= dt;
		if (e->aux[0] <= 0.0f) { e->aux[1] = apart < 0.0f ? -1.0f : 1.0f; e->aux[0] = 1.0f; }
		float r = fminf(e->p_dist, 2500.0f), a = part - e->aux[1] * 0.69813f;
		float tx = p->x + sinf(a) * r, tz = p->z + cosf(a) * r, d = path_probe(e, tx, tz);
		if (d >= 250.0f) {
			float to = dir_to(e->x, e->z, tx, tz);
			tx = e->x + sinf(to) * (d - 250.0f), tz = e->z + cosf(to) * (d - 250.0f);
		} else if (d >= 0.0f) {
			e->aux[0] = 1.0f;
			e->slv = 3;
		}
		steer(e, tx, tz);
		float off = wrap(own - e->mark_angle);
		if (fabsf(off) > PI / 2.0f)
			e->mark_angle = wrap(own + (off > 0.0f ? PI / 2.0f : -PI / 2.0f));
		approach_angle(&e->path_angle, e->mark_angle, oni_turn() * dt * 60.0f);
		e->yaw = e->path_angle;
		if (fabsf(apart) > 1.74533f) e->slv = 2;
		if (e->p_dist < 1000.0f) e->slv = 3;
	} else if (e->slv == 2) {
		if (steer(e, p->x + sinf(part) * 500.0f, p->z + cosf(part) * 500.0f)) {
			e->aux[0] = 1.0f;
			e->slv = 3;
		}
		approach_angle(&e->path_angle, e->mark_angle, oni_turn() * dt * 60.0f);
		e->yaw = e->path_angle;
		if (near) { oni_pose(e, 2); e->slv = 4; }
	} else if (e->slv == 3) {
		face(e, p->x, p->z, oni_turn(), dt);
		if (near) { oni_pose(e, 2); e->slv = 4; }
		else if (e->p_dist > 2500.0f && (e->aux[0] -= dt) <= 0.0f) e->slv = 2;
	} else {
		face(e, p->x, p->z, oni_turn(), dt);
		if (e->p_dist > 500.0f && e->loops > 1) { oni_pose(e, 1); e->slv = 1; }
	}
}

// Guarding a corner (0x4bd780), two fifths faster than the chase. The corner James is in (x -17200 or -22800,
// z 25200 or 18800), and of its two walls the one on the other side from the partner (looked at again every
// half second): 1, to the spot out along that wall by 500 and half its own way to the corner; 2, within 750 of
// the corner, straight at James; 3, stands facing him while he is within 500; 4, the thrust, whenever he is
// within 1250 (normal and up). Back to the chase when he is out of the corners and more than 1250 away.
static void oni_corner(Enemy* e, const EnPlayer* p, float dt)
{
	Enemy* o = oni_partner(e);
	if (e->slv == 4) {
		oni_attack_hit(e, p);
		e->rate = oni_attack_rate(e);
		face(e, p->x, p->z, oni_turn(), dt);
		if (!e->anim_end) return;
		e->attacking = false;
		e->slv = 0;
	}
	if (e->p_dist < 1250.0f && s_diff > 1 && p->alive && (p->maria || !combat_busy())) {
		oni_start_thrust(e);
		e->path_angle = e->yaw;
		e->slv = 4;
		return;
	}
	if (!oni_cornered(p) && e->p_dist > 1250.0f) { go_raw(e, ONI_CHASE); return; }
	if (e->slv == 0) { oni_pose(e, 1); e->path_angle = e->yaw; e->aux[0] = 0.0f; e->slv = 1; }
	e->rate = e->anim == 1 ? oni_walk_rate(e) * 1.4f : 1.0f;
	if (e->slv == 1) {
		bool hz = p->z >= 22000.0f, hx = p->x >= -20000.0f;
		float cx = hx ? -17200.0f : -22800.0f, cz = hz ? 25200.0f : 18800.0f;
		float base = (hx ? 3 - hz : hz) * (PI / 2.0f);
		if ((e->aux[0] -= dt) <= 0.0f) {
			e->aux[1] = o && wrap(dir_to(o->x, o->z, p->x, p->z) - base - PI / 4.0f) > 0.0f ? 1.0f : -1.0f;
			e->aux[0] = 0.5f;
		}
		if (e->aux[1] > 0.0f) base += PI / 2.0f;
		float d = hypotf(cx - e->x, cz - e->z), out = d * 0.5f + 500.0f;
		e->mark_angle = dir_to(e->x, e->z, cx + sinf(base) * out, cz + cosf(base) * out);
		approach_angle(&e->path_angle, e->mark_angle, oni_turn() * dt * 60.0f);
		e->yaw = e->path_angle;
		if (d < 750.0f) e->slv = 2;
	} else {
		face(e, p->x, p->z, oni_turn(), dt);
		if (e->slv == 2 && e->p_dist < 500.0f) { oni_pose(e, 2); e->slv = 3; }
		else if (e->slv == 3 && e->p_dist > 500.0f && e->loops > 1) { oni_pose(e, 1); e->slv = 2; }
	}
}

// Standing off (state 4, 0x4bdb50), after a thrust that left James in reach: it attacks again
// while he stays in reach, holds its ground facing him while it is more than 100 degrees round
// from its partner (so James stays between them), and otherwise goes back to flanking, or to the
// corner when he is in one. Beyond 2500 it gives chase.
static void oni_standoff(Enemy* e, const EnPlayer* p, float dt)
{
	Enemy* o = oni_partner(e);
	if (!o) { go_raw(e, ONI_CHASE); return; }
	oni_attack_or(e, o, oni_sense(e, p));
	if (e->mlv != ONI_STANDOFF) return;
	if (e->p_dist > 2500.0f) { go_raw(e, ONI_CHASE); return; }
	float apart = wrap(dir_to(e->x, e->z, p->x, p->z) - dir_to(o->x, o->z, p->x, p->z));
	if (fabsf(apart) >= 1.7453f) {
		if (e->slv == 0) { anim_set(e, 2); e->slv = 1; }
		face(e, p->x, p->z, oni_turn(), dt);
		return;
	}
	go_raw(e, oni_cornered(p) ? ONI_CORNER : ONI_FLANK);
}

static void oni_automatic(Enemy* e, const EnPlayer* p, float dt)
{
	if (e->mlv != ONI_SUICIDE && check_damage(e)) oni_take_damage(e);
	switch (e->mlv) {
	case ONI_WANDER:
	case ONI_CHASE: {
		if (e->slv == 0) { oni_pose(e, 1); e->path_angle = e->yaw; e->aux[2] = 1.0f; e->slv = 1; }
		int s = oni_sense(e, p);
		if (e->mlv == ONI_WANDER) {
			// 0x4bce90: always for the point 1500 ahead of him
			walk_to(e, e->x + sinf(e->yaw) * 1500.0f, e->z + cosf(e->yaw) * 1500.0f, oni_turn(), dt);
			e->rate = oni_walk_rate(e);
			if (s == 1) go_raw(e, ONI_CHASE);
		} else {
			walk_to(e, p->x, p->z, oni_turn(), dt);
			float off = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw));
			e->rate = oni_walk_rate(e) * ((PI - off) / PI + 1.0f) * 0.5f;
			if (e->type == 2 && s_diff > 1 && off < 0.0873f) e->rate *= 1.5f;
			if (s == 0 && e->type != 2) go_raw(e, ONI_WANDER);
			if (e->type == 2 && s < 2) {
				e->aux[2] = fmaxf(e->aux[2] - dt, 0.0f);   // from a second after he took up the chase
				Enemy* o = oni_partner(e);
				if (e->aux[2] <= 0.0f && o && o->p_dist < e->p_dist &&
				    (o->mlv == ONI_CHASE || o->mlv == ONI_THRUST || o->mlv == ONI_SWINGS)) {
					go_raw(e, oni_cornered(p) ? ONI_CORNER : ONI_FLANK);
					return;
				}
			}
		}
		if (s == 4) { go_raw(e, ONI_SWINGS); return; }
		if (s == 2) {
			oni_start_thrust(e);
			go_raw(e, ONI_THRUST);
			e->slv = 1;
		}
		break;
	}
	case ONI_THRUST:
		oni_attack_hit(e, p);
		if (s_diff > 2 || e->p_dist < 500.0f) face(e, p->x, p->z, oni_turn(), dt);
		if (e->anim_end) {
			e->attacking = false;
			// 0x4bdea0: the hotel pair stand off after a thrust while James is still in reach
			if (e->type == 2 && oni_partner(e) && oni_sense(e, p) >= 2) go_raw(e, ONI_STANDOFF);
			else go_raw(e, e->type == 0 ? ONI_WANDER : ONI_CHASE);
		}
		break;
	case ONI_STANDOFF:
		oni_standoff(e, p, dt);
		break;
	case ONI_SWINGS:
		if (e->slv == 0) {
			anim_set(e, 5);
			e->amb_n = (u8)(2 + (int)(rnd() * 3.99f));
			e->slv = 1;
		} else if (e->slv == 1 && e->anim_end) {
			anim_set(e, 4);
			e->loops = 0;
			e->attacking = true;
			new_blow(e);
			e->slv = 2;
		} else if (e->slv == 2) {
			// 0x4be060: a swing that landed ends the run while James reels from it; no turning in it
			if (e->attack_hit && !combat_busy()) new_blow(e);
			bool landed = e->attack_hit;
			oni_attack_hit(e, p);
			if (e->loops >= e->amb_n || landed || (e->loops >= 1 && e->p_dist > 2500.0f && frame_in(e) < 11.7f)) {
				e->attacking = false;
				anim_set(e, 6);
				e->slv = 3;
			}
		} else if (e->slv == 3 && e->anim_end) {
			go_raw(e, ONI_CHASE);
		}
		break;
	case ONI_FLANK:
		oni_flank(e, p, dt);
		break;
	case ONI_CORNER:
		oni_corner(e, p, dt);
		break;
	case ONI_CONFUSE:
		oni_confuse(e, p, dt);
		break;
	case ONI_FLINCH:
		if (e->slv == 0) { anim_set(e, oni_flinch_anim(e)); e->slv = 1; }
		if (e->anim_end) {
			e->endurance = e->endurance_max;
			go_raw(e, ONI_CHASE);
		}
		break;
	case ONI_SUICIDE: {
		reset_damage(e);
		const float* s = ONI_SPOT[e->amb_n & 1];
		if (e->slv == 0) { anim_set(e, 1); e->slv = 1; }
		if (e->slv == 1) {
			walk_to(e, s[0], s[1], oni_turn(), dt);
			e->rate = 1.0f;
			if (hypotf(s[0] - e->x, s[1] - e->z) < 100.0f) { anim_set(e, 2); e->slv = 2; }
		} else if (e->slv == 2) {
			e->x += (s[0] - e->x) * fminf(dt, 1.0f), e->z += (s[1] - e->z) * fminf(dt, 1.0f);
			approach_angle(&e->yaw, s[2], oni_turn() * dt * 60.0f);
			if (fabsf(wrap(e->yaw - s[2])) < 0.01f) e->slv = 3;
		} else {
			Enemy* o = oni_partner(e);
			if (!o || (o->mlv == ONI_SUICIDE && o->slv == 3))
				ev_flag_set(483, true);
		}
		break;
	}
	}
	if (e->type == 2 && e->mlv != ONI_SUICIDE) {
		// the hotel clock (DAT_00951120): {60, 180, 300} s, none on hard
		if (s_diff < 3) {
			e->clock -= dt;
			if (e->clock <= 0.0f) e->hp = 0.0f;
		}
		Enemy* o = oni_partner(e);
		if (e->hp <= 0.0f && (!o || o->hp <= 0.0f) && e->mlv != ONI_FLINCH) {
			e->attacking = false;
			go_raw(e, ONI_SUICIDE);
			if (o && o->mlv != ONI_SUICIDE) { o->attacking = false; go_raw(o, ONI_SUICIDE); }
		}
	}
}

// 0x4be740 / 0x4bc930: the hospital chase. He walks the corridor route (0x892e98) at 1.5 x, going
// for whichever of James and Maria is nearer when one is within 750, then waits out a cool-down
// ({1800, 960, 540, 120} ticks) after a blow that lands. Behind James' back, or when a stage
// program has called him on (FUN_004a8750 (4, n) from programs 2..5, flags 244..247), he catches
// up at 1500 units a second. He cannot be hurt, only held up a moment.
static const float ONI_ROUTE[14][2] = {
	{ 16100, -260300 }, { 16000, -258800 }, { 16100, -258100 }, { 19200, -258000 }, { 19900, -257900 },
	{ 19900, -255700 }, { 19200, -255600 }, { 16100, -255500 }, { 16100, -254500 }, { 18300, -254300 },
	{ 18400, -252400 }, { 18500, -251600 }, { 19000, -251500 }, { 34000, -251600 },
};

static void oni_chase_event(Enemy* e, const EnPlayer* p, const EnPlayer* james, float dt)
{
	static const s16 cool[5] = { 1800, 960, 540, 120, 120 };
	static const u8 catchup_to[4] = { 1, 3, 6, 10 };
	int ticks = (int)(dt * 60.0f + 0.5f);
	if (check_damage(e)) {
		reset_damage(e);
		e->timer = (int)fminf(fmaxf((e->last_atk == 14 || e->last_atk == 17 ? 600 : e->timer) + 90, 180), 600);
	}
	if (e->timer > 0) e->timer = e->timer > ticks ? e->timer - ticks : 0;
	// the programs' calls, once each
	for (int n = 0; n < 4; n++)
		if (ev_flag(244 + n) && !(e->amb_n & (1 << n))) {
			e->amb_n |= (u8)(1 << n);
			if (e->ival <= catchup_to[n]) e->ival3 = n;
			e->attacking = false;
			e->slv = 0;
		}
	e->vx = e->vz = 0.0f;
	if (e->slv == 4) {                  // thrusting
		oni_attack_hit(e, p);
		face(e, p->x, p->z, oni_turn(), dt);
		if (e->anim_end) {
			e->attacking = false;
			if (e->attack_hit) e->timer = cool[s_diff];
			e->slv = 0;
		}
		return;
	}
	if (e->slv == 0) { anim_set(e, 1); e->path_angle = e->yaw; e->slv = 1; }
	if (e->ival < 14) {
		const float* w = ONI_ROUTE[e->ival];
		approach_angle(&e->path_angle, dir_to(e->x, e->z, w[0], w[1]), oni_turn() * dt * 60.0f);
		e->yaw = e->path_angle;
		if (hypotf(w[0] - e->x, w[1] - e->z) < 250.0f) {
			e->ival++;
			if (e->ival3 >= 0 && e->ival > catchup_to[e->ival3]) e->ival3 = -1;
		}
	}
	e->rate = oni_walk_rate(e);
	// James cannot see him: he is behind James (0x4a6950, guessed as that)
	bool unseen = fabsf(wrap(dir_to(james->x, james->z, e->x, e->z) - james->yaw)) > PI / 2.0f;
	if (e->ival3 >= 0 || (e->p_dist > 2500.0f && unseen) || (e->ival > 2 && unseen)) {
		e->vx = sinf(e->yaw) * 1500.0f;
		e->vz = cosf(e->yaw) * 1500.0f;
	}
	if (e->timer == 0 && e->p_dist < 750.0f && line_of_sight(e, p) && p->alive) {
		oni_start_thrust(e);
		if (s_diff == 2 && unseen) e->rate *= 2.0f;
		if (s_diff >= 3) e->rate *= unseen ? 3.0f : 1.5f;
		e->slv = 4;
	}
}

static void oni_update(Enemy* e, const EnPlayer* p, const EnPlayer* james, float dt)
{
	e->p_dist = hypotf(p->x - e->x, p->z - e->z);
	float f0 = e->frame;
	if (e->mlv == ONI_BODY) {
		reset_damage(e);
		return;
	}
	// Enhanced Edition HospitalChaseFix (Patches/HospitalChase.cpp, zlib licence): once James is past
	// x 33185 in the otherworld hallway (room 0x5b), the chase's Pyramid Head goes to control 5,
	// which does nothing (0x4bb600); EE's note calls it the fix of the elevator stabbing animation
	if (e->ctrl == 4 && james->x > 33185.0f && bgm_room_id(ev_glb_crd(), james->x, james->z) == 0x5b)
		e->ctrl = 5;
	if (e->ctrl == 5) {
		// control 5: no steering
	} else if (e->ctrl == 4) {
		oni_chase_event(e, p, james, dt);
	} else {
		if (e->timer2 > 0) e->timer2 -= (int)(dt * 60.0f + 0.5f);
		else e->endurance = fminf(e->endurance + dt * (s_diff < 2 ? 100.0f : 200.0f), e->endurance_max);
		oni_automatic(e, p, dt);
	}
	float adv = anim_step(e, dt);
	move_exec(e, adv, dt);
	oni_sounds(e, f0);
}

// 0x4bbe50: size 250 (350 for the chase), health 1e6 and invulnerable except the hotel pair
// ({1200, 5000, 9000, 20000}, endurance {300, 500, 1300, 1500}).
static void oni_init(Enemy* e, int status)
{
	static const float hp6[5] = { 1200, 5000, 9000, 20000, 30000 }, en[5] = { 300, 500, 1300, 1500, 2000 };
	static const float clock[5] = { 60, 180, 300, 3600, 3600 };
	e->ctrl = 1;
	e->path_angle = e->mark_angle = e->yaw;
	e->ival2 = e->ival3 = -1;
	set_size(e, 250.0f, 900.0f, true);
	anim_set(e, 2);
	e->hp = e->hp_max = 1e6f;
	e->endurance = e->endurance_max = en[s_diff];
	switch (status) {
	case 5: case 13:
		e->mlv = ONI_BODY;
		e->type = 4;
		anim_set(e, 15);
		e->hp = 1.0f;
		e->dead_flag = true;
		return;
	case 6:
		e->type = 2;
		e->mlv = ONI_CHASE;
		e->hp = e->hp_max = hp6[s_diff];
		e->clock = clock[s_diff];
		return;
	case 15:
		e->ctrl = 4;
		e->type = 1;
		e->mlv = ONI_WANDER;
		set_size(e, 350.0f, 900.0f, true);
		e->endurance = e->endurance_max = en[s_diff] * 0.5f;
		e->timer = 180;
		play_at(e, 16119);              // 0x3ef7
		return;
	default:
		e->mlv = ONI_WANDER;
		return;
	}
}

// ---------------------------------------------------------------- Mary, the last boss (kind 0x206, chr/bos)
//
// PC en_bos code (EnLOCAL kind 11): control 0x4b5540, automatic 0x4b5460, init 0x4b46f0; states
// 0 Approach 0x4b4c10, 1 Distance 0x4b4db0, 2 Generate 0x4b4ec0 (the moths), 3 Attack (grab)
// 0x4b5190, 4 Attack2 (swipe) 0x4b53b0, 5 Dead 0x4b4810. She hovers about 1500 above the floor
// (y -17500 in a room whose floor is -16005) and dips when James swings at her. EnBOSAnime
// 0x892c10 (bos_anim at 0x6dbd9c).
static const ScuAnim BOS_ANIM[10] = {
	{ 0, 58, 0, 2048 },      // 0 5801
	{ 0, 58, 1, 2048 },      // 1 5801 hovers
	{ 59, 73, 0, 2048 },     // 2 5802 lunges (attack 0x41)
	{ 74, 88, 0, 1536 },     // 3 5803 catches James
	{ 89, 112, 1, 2048 },    // 4 5804 chokes him (attack 0x42)
	{ 113, 136, 0, 2048 },   // 5 5805 lets go
	{ 137, 145, 0, 2048 },   // 6 5806 missed
	{ 173, 196, 0, 2048 },   // 7 5808 swipe (attack 0x43)
	{ 146, 172, 0, 2048 },   // 8 5807 flinches, and dies
	{ 197, 227, 1, 2048 },   // 9 5809 lying on the floor
};

static float bos_speed(void)                                   // 0x4b4590
{
	static const float t[5] = { 0.6f, 0.8f, 1.0f, 3.0f, 4.0f };
	return t[s_diff] * 500.0f;
}

// 0x4b4300: 2 grab (400..700 away, 5 degrees, James' back half turned), 1 swipe (within 600).
static int bos_can_attack(const Enemy* e, const EnPlayer* p)
{
	if (p->maria || combat_busy() || !p->alive) return 0;
	float fa = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw));
	float fb = fabsf(wrap(p->yaw - e->yaw));
	if (e->p_dist > 400.0f && e->p_dist < 700.0f && fa < 0.0873f && fb > 1.396f) return 2;
	if (e->p_dist < 600.0f && fa < 0.0873f)
		return s_diff < 2 && combat_heavy_swing() ? 0 : 1;     // 0x4a62a0
	return 0;
}

static bool bos_special_spot(const Enemy* e)                   // 0x4b4420
{
	return hypotf(e->x - 58800.0f, e->z - 58700.0f) < 1000.0f || hypotf(e->x - 60900.0f, e->z - 55600.0f) < 1000.0f;
}

// Hits (0x4b4900): the third plank / pipe hits count x5; the handgun never makes her flinch, other
// weapons only while she hovers.
static void moths_leave(void);
static int bos_check_damage(Enemy* e)
{
	if (!check_damage(e)) return 0;
	int id = e->last_atk;
	if (id == 0xe || id == 0x11) e->damage *= 5.0f;
	if (id == 0x15 || id == 0x16) e->damage *= 2.0f;
	if (sprayed(e) && spray_level() == 2) e->hp = 0.0f;
	reduce_hp(e);
	set_hitback(e);
	if (is_dead(e)) {
		e->attacking = false;
		moths_leave();
		go_raw(e, BOS_DEAD);
		return 2;
	}
	if ((e->anim == 1 && id != 1 && id != 2) || id == 0xe || id == 0x11 || id == 0x15 || id == 0x16) {
		anim_set(e, 8);
		return 1;
	}
	return 0;
}

// The moths (EnLOCAL kind 15, 0x4ac070). Mary lets out as many as the PC's 32 places for enemies leave (31,
// 0x4b4ec0 case 0): one leads, the rest follow it (state 3, 0x4abe30) or, once it is on James, James. The leader
// flies at him at chest height (state 0, 0x4aba30), holds him (1, 0x4abc00) and goes off by the exit furthest from
// it when it is over (2, 0x4abcb0), where all of them are taken away. They outlive Mary's own state.
// Each steers for itself with a noise in heading, speed and height a step (0x4ab780, at 30 a second here).
//
// Drawing (0x4a46f0): each is two camera-facing quads 100 units across (half size 50 from 0x4a5ec0) with a 2 x 2
// sheet of wing beats, fly1.tbn2, the second 25 from the first on an arm that turns about all three axes
// (EnINS_DATA view_rot, rot_add, twin_dist); the frame runs through the sheet at 0x400 / 0x2580 a tick.
typedef struct { float x, y, z, yaw, tv, spd, sv, ydv, rot[3], rv[3], twin, twv; int cyc; } Moth;
enum { MOTH_HUNT, MOTH_HOLD, MOTH_LEAVE };
#define MOTH_COUNT 31
static struct {
	bool on;
	int st, slv;             // the leader's state
	int timer, stay;         // ticks it hunts for; ticks near James before it has him
	float fast;              // +0xcc
	int exit;
	float t;                 // until the next 1/30 s step
	Moth m[MOTH_COUNT];
} s_moths;
static Character s_moth_chr;
static bool s_moth_ok, s_moth_tried;

static void moths_load(void)
{
	if (s_moth_tried)
		return;
	s_moth_tried = true;
	char dir[96], err[96];
	snprintf(dir, sizeof dir, "%s/chr/moth", s_pack);
	s_moth_ok = chr_load(&s_moth_chr, dir, "moth", err, sizeof err) && s_moth_chr.n_bones == 4;
}

static void moth_init(Moth* m, float x, float y, float z, float yaw)
{
	memset(m, 0, sizeof *m);
	m->x = x, m->y = y, m->z = z, m->yaw = yaw;
	m->spd = 500.0f, m->twin = 25.0f;
	for (int k = 0; k < 3; k++) {
		m->rot[k] = (rnd() * 2.0f - 1.0f) * 3.1415927f;
		m->rv[k] = (rnd() * 2.0f - 1.0f) * 12.566371f;
	}
	m->cyc = (int)(rnd() * 0x2580);
}

// 0x4ab780: one step towards (tx, ty, tz); `climb` is what its state multiplies the height's speed by.
static void moth_fly(Moth* m, float tx, float ty, float tz, float damp, float turn, float speed, float climb, bool walls)
{
	const float dt = 1.0f / 30.0f;
	m->ydv = (rnd_signed(-250.0f, 0.1f) + m->ydv - (m->y - ty) * 0.05f) * 0.95f;
	m->tv = damp * m->tv + wrap(dir_to(m->x, m->z, tx, tz) - m->yaw) * 0.1f;
	float step = m->tv, lim = turn * 2.0f;         // 0x4a6d60: turn x 60 a second
	m->yaw = wrap(m->yaw + (step > lim ? lim : step < -lim ? -lim : step));
	m->sv = (rnd_signed(-250.0f, 0.1f) + m->sv - (m->spd - speed) * 0.1f) * 0.98f;
	m->spd += m->sv;
	if (m->spd < speed * 0.5f || m->spd > speed * 2.0f)
		m->spd = m->spd < speed * 0.5f ? speed * 0.5f : speed * 2.0f, m->sv = 0.0f;
	float nx = m->x + sinf(m->yaw) * m->spd * dt, nz = m->z + cosf(m->yaw) * m->spd * dt;
	m->y += m->ydv * climb * dt;
	if (walls && s_col) {
		float cx = nx, cz = nz;
		col_clamp_ray(s_col, m->x, m->z, &cx, &cz, m->y);
		if (fabsf(cx - nx) + fabsf(cz - nz) > 1.0f)
			nx = m->x, nz = m->z;
	}
	m->x = nx, m->z = nz;
	for (int k = 0; k < 3; k++)
		m->rot[k] = wrap(m->rot[k] + m->rv[k] * dt);
	m->twv = (rnd_signed(-5.0f, 0.1f) + m->twv - (m->twin - 25.0f) * 0.05f) * 0.95f;
	m->twin += m->twv;
	m->cyc = (m->cyc + 0x800) % 0x2580;            // 0x400 a tick of 1/60 s
}

static void moths_leave(void)
{
	if (s_moths.on && s_moths.st != MOTH_LEAVE)
		s_moths.st = MOTH_LEAVE, s_moths.slv = 0;
}

static void moths_release(const Enemy* e, const EnPlayer* p)
{
	static const short time[5] = { 300, 300, 300, 400, 600 };
	float yaw = dir_to(e->x, e->z, p->x, p->z);
	moths_load();
	memset(&s_moths, 0, sizeof s_moths);
	for (int i = 0; i < MOTH_COUNT; i++)
		moth_init(&s_moths.m[i], e->x, e->y, e->z, yaw);
	s_moths.fast = 500.0f;
	s_moths.timer = time[s_diff];
	s_moths.stay = 15;
	s_moths.on = true;
	play_at(e, 18866);                             // 0x49b2
}

static void moths_step(const EnPlayer* p)
{
	static const float k[5] = { 0.4f, 0.6f, 1.0f, 1.0f, 1.5f };
	static const float EXIT[3][3] = {              // 0x892840
		{ 58600.0f, -16500.0f, 63600.0f }, { 61400.0f, -16500.0f, 63600.0f }, { 58600.0f, -16500.0f, 56400.0f },
	};
	Moth* m = &s_moths.m[0];
	if (s_moths.st == MOTH_HUNT) {
		float d = hypotf(p->x - m->x, p->z - m->z);
		s_moths.fast += 250.0f / 30.0f;
		moth_fly(m, p->x, -16800.0f, p->z, 0.8f, 0.0872665f, k[s_diff] * sqrtf(d * 0.002f) * s_moths.fast, 1.0f, false);
		s_moths.timer -= 2;
		if (s_moths.timer <= 0 || (d < 250.0f && combat_spraying()))
			moths_leave();
		else if (d < 250.0f && (s_moths.stay -= 2) < 1)
			s_moths.st = MOTH_HOLD;
	} else if (s_moths.st == MOTH_HOLD) {
		moth_fly(m, p->x, -16800.0f, p->z, 0.9f, 0.0872665f, k[s_diff] * 1500.0f, 1.0f, false);
	} else {
		if (s_moths.slv == 0) {
			float far = 0.0f;
			for (int i = 0; i < 3; i++) {
				float d = hypotf(hypotf(EXIT[i][0] - m->x, EXIT[i][2] - m->z), EXIT[i][1] - m->y);
				if (d > far)
					far = d, s_moths.exit = i;
			}
			s_moths.slv = 1;
		}
		const float* o = EXIT[s_moths.exit];
		moth_fly(m, o[0], s_moths.slv == 2 ? -15000.0f : o[1], o[2], 0.8f, 0.0872665f, 2500.0f, 1.0f, false);
		if (s_moths.slv == 1) {
			if (hypotf(hypotf(o[0] - m->x, o[2] - m->z), o[1] - m->y) < 1500.0f)
				s_moths.slv = 2;
		} else if (m->y > -15500.0f) {
			s_moths.on = false;
			return;
		}
	}
	for (int i = 1; i < MOTH_COUNT; i++) {
		Moth* f = &s_moths.m[i];
		f->yaw = wrap(f->yaw + rnd_signed(-0.523599f, 0.1f));
		f->spd = 1500.0f;                      // (its slv never leaves 0, so each step starts over)
		if (s_moths.st == MOTH_HOLD) {
			moth_fly(f, p->x, -16800.0f, p->z, 0.8f, 0.0872665f, 1500.0f, 1.0f, false);
		} else {
			float d = hypotf(hypotf(m->x - f->x, m->z - f->z), m->y - f->y) * 0.002f;
			moth_fly(f, m->x, m->y, m->z, 0.8f, 0.174533f, (d < 1.0f ? 1.0f : d) * 1500.0f, 1.0f, false);
		}
	}
}

static void moths_update(const EnPlayer* p, float dt)
{
	if (!s_moths.on)
		return;
	for (s_moths.t += dt; s_moths.t >= 1.0f / 30.0f && s_moths.on; s_moths.t -= 1.0f / 30.0f)
		moths_step(p);
}

// 0x4a46f0: a moth is a camera-facing quad 100 across with its quarter of the sheet, white vertices and no
// light: the sheet's black shapes, cut out by its alpha. All of them are one draw of the world program's
// vertices: one at a time through the skinned models' path cost a draw each, and that path draws the sheet's
// empty part too (black).
typedef GfxVert MothVert;
#define MOTH_VERTS ((MOTH_COUNT + 5) * 2 * 6)
static MothVert s_moth_verts[MOTH_VERTS];
static int s_moth_n;

static void moth_quad(const Mat4* view, const float at[3], int frame)
{
	MothVert* out = s_moth_verts;
	if (s_moth_n + 6 > MOTH_VERTS)
		return;
	MothVert c[4];
	for (int k = 0; k < 4; k++) {
		float sx = k == 1 || k == 2 ? 50.0f : -50.0f, sy = k < 2 ? 50.0f : -50.0f;   // the sheet's top is up
		c[k].x = at[0] + view->r[0].x * sx + view->r[1].x * sy;
		c[k].y = at[1] + view->r[0].y * sx + view->r[1].y * sy;
		c[k].z = at[2] + view->r[0].z * sx + view->r[1].z * sy;
		c[k].u = (float)(frame & 1) * 0.5f + (sx > 0.0f ? 0.5f : 0.0f);
		c[k].v = (float)(frame >> 1) * 0.5f + (sy > 0.0f ? 0.0f : 0.5f);
		memset(c[k].c, 0xff, 4);
		c[k].n[0] = c[k].n[2] = c[k].n[3] = 0, c[k].n[1] = -127;
	}
	static const u8 tri[6] = { 0, 1, 2, 0, 2, 3 };
	for (int k = 0; k < 6; k++)
		out[s_moth_n++] = c[tri[k]];
}

static void moth_draw(const Mat4* view, const Moth* m)
{
	float at[3] = { m->x, m->y, m->z };
	int frame = m->cyc / 2400 & 3;
	moth_quad(view, at, frame);
	Mat4 r;
	mat4_identity(&r);
	mat4_rotate_z(&r, m->rot[2]);
	mat4_rotate_y(&r, m->rot[1]);
	mat4_rotate_x(&r, m->rot[0]);
	Vec4 o = mat4_apply(&r, vec4(m->twin, m->twin, m->twin, 0.0f));
	at[0] += o.x, at[1] += o.y, at[2] += o.z;
	moth_quad(view, at, frame);
}

// The moths of Wood Side's room 202 (PC room 0x16): the stage's room function (0x59bba0) calls enSetInsect
// (0x4ab430) with five of them round (-22800, -700, 59200), in the state 4 (0x4abf40) of EnLOCAL kind 15
// (0x4ac070); leaving the room takes them away (0x4ab1c0). They fly round that point at 500, and while
// James' lamp is on (0x1f7fa28) with no wall between, round a point 600 ahead of him at 1500: a step of
// noise in the heading, the speed and the height each (0x4ab780, at 30 a second here). Each is drawn twice,
// the second quad 25 from the first on an arm that turns about all three axes (0x4a46f0, EnINS_DATA
// view_rot, rot_add, twin_dist). Stand-in: at a wall (0x4ab5d0) a moth only stops short of it.
#define ROOM_MOTHS 5
static struct {
	bool on;
	float t;                 // until the next 1/30 s step
	Moth m[ROOM_MOTHS];
} s_rm;
static const float k_moth_home[3] = { -22800.0f, -700.0f, 59200.0f };    // 0x8e5f24

static void room_moth_step(int i, const EnPlayer* p)
{
	float tx = k_moth_home[0], ty = k_moth_home[1], tz = k_moth_home[2], turn = 0.0872665f, speed = 500.0f;
	if (p->light && p->alive) {
		float cx = p->x, cz = p->z;
		if (s_col)
			col_clamp_ray(s_col, s_rm.m[i].x, s_rm.m[i].z, &cx, &cz, p->y - 500.0f);
		if (fabsf(cx - p->x) + fabsf(cz - p->z) < 40.0f) {
			tx = p->x + sinf(p->yaw) * 600.0f, tz = p->z + cosf(p->yaw) * 600.0f;
			turn = 0.174533f, speed = 1500.0f;
		}
	}
	Moth* m = &s_rm.m[i];
	m->yaw = wrap(m->yaw + rnd_signed(-0.523599f, 0.1f));
	m->spd = 500.0f;                               // (its slv never leaves 0, so each step starts over)
	moth_fly(m, tx, ty, tz, 0.9f, turn, speed, 3.0f, true);
}

static void room_moths_update(const EnPlayer* p, float dt)
{
	bool here = s_stage == 7 && bgm_room_id(ev_glb_crd(), p->x, p->z) == 0x16;
	if (!here) {
		s_rm.on = false;
		return;
	}
	if (!s_rm.on) {
		moths_load();
		memset(&s_rm, 0, sizeof s_rm);
		for (int i = 0; i < ROOM_MOTHS; i++) {
			float x = k_moth_home[0] + (rnd() * 2.0f - 1.0f) * 500.0f, y = k_moth_home[1] + (rnd() * 2.0f - 1.0f) * 500.0f;
			moth_init(&s_rm.m[i], x, y, k_moth_home[2] + (rnd() * 2.0f - 1.0f) * 500.0f, rnd() * 6.2831853f);
		}
		s_rm.on = true;
	}
	for (s_rm.t += dt; s_rm.t >= 1.0f / 30.0f; s_rm.t -= 1.0f / 30.0f)
		for (int i = 0; i < ROOM_MOTHS; i++)
			room_moth_step(i, p);
}

void enemy_moths_draw(const Mat4* proj, const Mat4* view)
{
	s_scr_proj = *proj, s_scr_view = *view, s_scr_ok = true;
	if ((!s_moths.on && !s_rm.on) || !s_moth_ok || !s_moth_chr.tex_ok[0])
		return;
	s_moth_n = 0;
	for (int i = 0; s_moths.on && i < MOTH_COUNT; i++)
		moth_draw(view, &s_moths.m[i]);
	for (int i = 0; s_rm.on && i < ROOM_MOTHS; i++)
		moth_draw(view, &s_rm.m[i]);
	gfx_program(GFX_FLAT);
	gfx_projection(proj);
	gfx_modelview(view);
	gfx_depth(GFX_DEPTH_TEST);
	gfx_alpha_test(true);
	gfx_cull(GFX_CULL_NONE);
	gfx_blend(GFX_ALPHA);
	gfx_material(GFX_RGB_TEX, GFX_A_TEX, 0xffffffff);
	gfx_texture(&s_moth_chr.tex[0]);
	gfx_vertices(s_moth_verts);
	gfx_draw(GFX_TRIANGLES, 0, s_moth_n);
	gfx_alpha_test(false);
}

static bool bos_in_picture(const Enemy* e)                     // 0x4a6820
{
	return on_screen(e->x, e->y, e->z) || on_screen(e->x, e->y - e->tall, e->z);
}

// Out of ammunition (0x4b42b0): after 30 s of that (300 on hard) the fight is over all the same.
static bool bos_no_ammo(Enemy* e, float dt)
{
	if (combat_has_ammo())
		return false;
	e->clock -= dt;
	if (e->clock > 0.0f)
		return false;
	moths_leave();
	ev_flag_set(506, true);
	return true;
}

// 0x4b44b0: she drops out of the way of James' heavy swings within 750, and of any attack on her within 200.
static void bos_dodge(Enemy* e, const EnPlayer* p, float dt)
{
	if ((kept_before(e, p, dt) || (combat_heavy_swing() && e->p_dist < 750.0f)) && e->y < -16950.0f)
		e->aux3 = 500.0f;
}

// Where she makes for: 550 before James, or behind him when a wall is there (0x4a71a0). `k` is how much of the turn
// to it she takes a step.
static void bos_course(Enemy* e, const EnPlayer* p, float k)
{
	float ox = sinf(p->yaw) * 550.0f, oz = cosf(p->yaw) * 550.0f, cx = p->x + ox, cz = p->z + oz;
	if (s_col) {
		col_clamp_ray(s_col, p->x, p->z, &cx, &cz, p->y - 900.0f);
		if (hypotf(cx - p->x - ox, cz - p->z - oz) > 1.0f)
			ox = -ox, oz = -oz;
	}
	e->aux[1] = wrap(dir_to(e->x, e->z, p->x + ox, p->z + oz) - e->path_angle) * k;
}

static void anim_cut_to(Enemy* e, int a)                       // under +0x10 bit 0x8000: no blend
{
	anim_set(e, a);
	e->anim_cut = true;
	e->hold = 0.0f;
}

static void bos_move(Enemy* e, const EnPlayer* p, float dt)    // 0x4b4a10
{
	int mode = e->ival;                                    // +0xd4: 0 free, 1 with her moths out, 2 at his throat
	if (mode < 2) {
		if (e->anim == 8) {
			mode = 1;
			e->aux2 = fmaxf(e->aux2 - 250.0f * dt, 0.0f);
			if (e->anim_end)
				anim_set(e, 1);
		} else {
			e->aux2 = fminf(e->aux2 + 250.0f * dt, bos_speed() * (e->slv == 2 ? 1.5f : 1.0f));
		}
	}
	for (e->aux[2] += pc_frames(dt); e->aux[2] >= 1.0f; e->aux[2] -= 1.0f) {
		if (e->ival < 2) {
			e->aux[0] = e->aux[0] * 0.95f + e->aux[1];
			e->mark_angle = e->path_angle + e->aux[0];
			approach_angle(&e->path_angle, e->mark_angle, 0.0349066f * 2.0f);
		}
		float push = mode == 0 ? rnd_signed(-250.0f, 0.1f) : (-17500.0f - e->y) * 0.2f;
		e->aux3 = (push + e->aux3 - (e->y + 17500.0f) * 0.01f) * 0.98f;
		if ((e->y < -17700.0f && e->aux3 < 0.0f) || (e->y >= -17300.0f && e->aux3 > 0.0f))
			e->aux3 *= 0.5f;
	}
	if (e->ival < 2) {
		e->vx = sinf(e->path_angle) * e->aux2;
		e->vz = cosf(e->path_angle) * e->aux2;
	}
	if (e->anim != 4)                  // the body turns to James at 1 degree a tick
		approach_angle(&e->yaw, dir_to(e->x, e->z, p->x, p->z), 0.0174533f * dt * 60.0f);
	if (e->y <= -17300.0f || e->aux3 < 0.0f)
		e->y += e->aux3 * dt;
}

static void bos_moths(Enemy* e, const EnPlayer* p, float dt)   // 2 0x4b4ec0
{
	static const float meter[5] = { 0.5f, 0.5f, 1.0f, 2.0f, 2.0f };
	if (bos_check_damage(e) == 2 || bos_no_ammo(e, dt))
		return;
	if (e->slv == 0) {
		if (e->anim != 8 && e->anim != 1)
			anim_set(e, 1);
		moths_release(e, p);
		e->ival = 1;
		e->slv = 1;
	} else if (e->slv == 1) {
		if (s_moths.st == MOTH_LEAVE) {
			go_raw(e, BOS_DISTANCE);
		} else if (s_moths.st == MOTH_HOLD && !p->maria && p->alive) {
			combat_damage_james(0x44, 1.0f, s_moths.m[0].x, s_moths.m[0].z);
			grab_james(e, meter[s_diff]);
			e->slv = 2;
		}
	} else if (e->slv == 2) {
		combat_hold_damage(0.05f, dt);         // attack 0x45
		if (!combat_held()) {
			moths_leave();
			e->slv = 3;
		}
	} else if (bos_can_attack(e, p) == 2) {
		go_raw(e, bos_special_spot(e) ? BOS_SWIPE : BOS_GRAB);
		return;
	}
	bos_course(e, p, 0.006f);
	if (!s_moths.on) {
		go_raw(e, BOS_APPROACH);
		e->ival = 0;
	}
	bos_dodge(e, p, dt);
}

static void bos_dead(Enemy* e, float dt)                       // 5 0x4b4810
{
	int ticks = (int)(dt * 60.0f + 0.5f);
	if (e->status == 13) {
		// lying after the fall: one hit ends it (James is healed, flag 508 after two seconds)
		e->sound_wait -= dt * 60.0f;           // 0x4b4670: a groan every 240 ticks, 90 more or less
		if (e->slv == 0) {
			if (check_damage(e)) {
				reset_damage(e);
				combat_set_hp(JAMES_HP_MAX);
				prog_stat_kill(e->last_atk);
				set_timer(e, 120);
				e->slv = 1;
			}
			if (e->sound_wait < 1.0f) {
				float pos[3] = { e->x, e->y, e->z };
				e->sound_wait = 240.0f + rnd_signed(-90.0f, 1.0f);
				sfx_play_at(17015, 0.9f, pos);
			}
		} else if (e->slv == 1 && reduce_timer(e, ticks) <= 0) {
			ev_flag_set(508, true);
			e->slv = 2;
		}
		return;
	}
	reset_damage(e);
	e->dead_flag = true;
	if (e->slv == 0) {
		anim_set(e, 8);
		set_timer(e, 60);
		e->slv = 1;
	} else if (e->slv == 1 && reduce_timer(e, ticks) <= 0) {
		ev_flag_set(506, true);                // event 7 runs EvProgMaryFall
		e->slv = 2;
	}
}

static void bos_grab(Enemy* e, const EnPlayer* p, float dt)    // 3 0x4b5190
{
	static const float meter[5] = { 0.65f, 0.65f, 1.3f, 2.6f, 2.6f };
	if (e->damage != 0.0f) {
		if (combat_held()) {
			reset_damage(e);
		} else {
			int d = bos_check_damage(e);
			if (d == 1) { e->attacking = false; go_raw(e, BOS_DISTANCE); }
			if (d) return;
		}
	}
	switch (e->slv) {
	case 0:
		anim_set(e, 2);
		e->attacking = true;
		new_blow(e);
		play_at(e, 18852 + (int)(rnd() * 3.99f));
		e->ival = 2;
		e->slv = 1;
		return;
	case 1: {
		e->vx = p->x + sinf(p->yaw) * 550.0f - e->x, e->vz = p->z + cosf(p->yaw) * 550.0f - e->z;
		float f = frame_in(e);
		if (f >= 11.0f && f <= 14.99f && swing_hit(e, p, 0x41, 10.0f, 300.0f + 250.0f, 0.8f))
			grab_james(e, meter[s_diff]);
		// 0x4b4540: the catch itself, frames 12 and 13, at a quarter of the speed until it lands
		e->rate = f >= 12.0f && f < 14.0f && !e->attack_hit ? 0.25f : 1.0f;
		if (!e->anim_end)
			return;
		anim_cut_to(e, e->attack_hit ? 3 : 6);
		e->slv = e->attack_hit ? 2 : 4;
		return;
	}
	case 2:
		if (e->anim_end) {
			anim_cut_to(e, 4);
			e->slv = 3;
		}
		return;
	case 3:
		combat_hold_damage(0.2f, dt);          // attack 0x42
		if (!combat_held()) {
			anim_set(e, 5);
			e->slv = 4;
		}
		return;
	}
	if (e->anim_end) {
		go_raw(e, BOS_DISTANCE);
		e->attacking = false;
		e->aux2 = e->aux3 = e->aux[0] = e->aux[1] = 0.0f;
		e->ival = 0;
	}
}

static void bos_state(Enemy* e, const EnPlayer* p, float dt)
{
	int d;
	switch (e->mlv) {
	case BOS_APPROACH:                                     // 0 0x4b4c10
		if (bos_no_ammo(e, dt) || bos_check_damage(e) == 2)
			return;
		if (e->slv == 0) {
			if (e->anim != 8 && e->anim != 1)
				anim_set(e, 1);
			e->slv = 1;
		}
		bos_course(e, p, 0.05f);
		d = bos_can_attack(e, p);
		if (d == 1 || (d == 2 && bos_special_spot(e)))
			go_raw(e, BOS_SWIPE);
		else if (d == 2)
			go_raw(e, BOS_GRAB);
		else if (e->p_dist >= 1500.0f && bos_in_picture(e) && !s_moths.on)
			go_raw(e, BOS_MOTHS);
		bos_dodge(e, p, dt);
		return;
	case BOS_DISTANCE: {                                   // 1 0x4b4db0
		if (bos_no_ammo(e, dt))
			return;
		d = bos_check_damage(e);
		if (d == 1)
			go_raw(e, BOS_APPROACH);
		if (d)
			return;
		if (e->slv == 0) {
			if (e->anim != 8 && e->anim != 1)
				anim_set(e, 1);
			set_timer(e, 120);
			e->slv = 1;
		}
		float a = dir_to(e->x, e->z, p->x, p->z);
		e->aux[1] = wrap(dir_to(e->x, e->z, p->x - sinf(a) * 1500.0f, p->z - cosf(a) * 1500.0f) - e->path_angle) * 0.05f;
		if (reduce_timer(e, (int)(dt * 60.0f + 0.5f)) < 1 || bos_can_attack(e, p))
			go_raw(e, BOS_APPROACH);
		bos_dodge(e, p, dt);
		return;
	}
	case BOS_MOTHS: bos_moths(e, p, dt); return;
	case BOS_GRAB: bos_grab(e, p, dt); return;
	case BOS_SWIPE:                                        // 4 0x4b53b0
		d = bos_check_damage(e);
		if (d == 1) { e->attacking = false; go_raw(e, BOS_DISTANCE); }
		if (d)
			return;
		if (e->slv == 0) {
			anim_set(e, 7);
			e->attacking = true;
			new_blow(e);
			play_at(e, 18850 + (int)(rnd() * 1.99f));
			e->slv = 1;
		}
		{
			float f = frame_in(e);
			if (f >= 7.0f && f <= 9.99f) swing_hit(e, p, 0x43, 20.0f, 300.0f + 250.0f, 0.8f);
		}
		if (e->anim_end) {
			e->attacking = false;
			go_raw(e, BOS_APPROACH);
		}
		bos_dodge(e, p, dt);
		return;
	}
}

static void bos_update(Enemy* e, const EnPlayer* p, float dt)  // 0x4b5460
{
	e->p_dist = hypotf(p->x - e->x, p->z - e->z);
	e->vx = e->vz = 0.0f;
	if (e->mlv == BOS_DEAD)
		bos_dead(e, dt);
	else
		bos_state(e, p, dt);
	anim_step(e, dt);
	if (e->mlv != BOS_DEAD) {
		bos_move(e, p, dt);
		// 0x4b45e0: a murmur every 60 ticks, 18862..18865 at 0.4, never the same twice running
		e->sound_wait += dt * 60.0f;
		if (e->sound_wait >= 60.0f) {
			float pos[3] = { e->x, e->y, e->z };
			int n;
			do n = (int)(rnd() * 3.99f); while (n == e->ival2);
			e->sound_wait = 0.0f;
			e->ival2 = n;
			sfx_play_at(18862 + n, 0.4f, pos);
		}
	}
	// she flies over the floor: walls only
	float nx = e->x + e->vx * dt, nz = e->z + e->vz * dt;
	if (e->hb != 0.0f) {                                   // the push of a blow, as in move_exec
		float left = e->hb * powf(0.5f, pc_frames(dt));
		nx += e->hbx * (e->hb - left), nz += e->hbz * (e->hb - left);
		e->hb = left < 1.0f ? 0.0f : left;
	}
	if (s_col) col_push(s_col, &nx, &nz, -16005.0f, 2500.0f, e->size);
	e->x = nx, e->z = nz;
}

// 0x4b46f0: health {1200, 4000, 8000, 20000}, no spread.
static void bos_init(Enemy* e, int status)
{
	static const float hp[5] = { 1200, 4000, 8000, 20000, 30000 };
	e->ctrl = 1;
	e->hp = e->hp_max = e->endurance = e->endurance_max = hp[s_diff];
	e->clock = s_diff <= 2 ? 30.0f : 300.0f;
	e->path_angle = e->mark_angle = e->yaw;
	set_size(e, 250.0f, 800.0f, true);
	if (status == 13) {
		anim_set(e, 9);
		set_size(e, 350.0f, 150.0f, true);
		e->mlv = BOS_DEAD;
		return;
	}
	anim_set(e, 1);
	e->mlv = BOS_APPROACH;
	e->y = -17500.0f;
}

// ---------------------------------------------------------------- the Mandarin (kind 0x20a, chr/arm)
//
// PC en_arm code (EnLOCAL kind 10): control 0x4ad0e0, automatic 0x4acff0, init 0x4ac770; states
// 0 Wander 0x4acc00, 1 Turn 0x4ace40, 2 Damage 0x4ac890, 3 dying. It hangs under the floor and
// crawls on its two arms, planting one hand per step (0x4a6e40). The PC only lets it strike when
// both hands and the point ahead are over a grate (floor material 9 / 0xb, 0x4a72c0); the port
// reads the materials from the room's footstep floor (sound/floor/<map>.sfm, the same .cld
// materials). It still wanders within 2500 of where it was placed.
// EnARMAnime 0x892870 (arm_anim at 0x6e967c).
static const ScuAnim ARM_ANIM[14] = {
	{ 0, 48, 0, 2048 },      // 0 5251 recoils
	{ 0, 48, 1, 2048 },      // 1 5251 idle
	{ 49, 65, 0, 2048 },     // 2 5252 step, hand 0 planted (about 590 units a step)
	{ 66, 82, 0, 2048 },     // 3 5253 step, hand 1 planted
	{ 83, 99, 0, 2048 },     // 4 5254 strike (attack 0x46)
	{ 100, 116, 0, 2048 },   // 5 5255 strike (attack 0x47)
	{ 117, 132, 0, 2048 },   // 6 5256 hit
	{ 133, 148, 0, 2048 },   // 7 5257
	{ 149, 179, 0, 2048 },   // 8 5258
	{ 180, 210, 0, 2048 },   // 9 5259
	{ 211, 241, 0, 2048 },   // 10 5260
	{ 242, 272, 0, 2048 },   // 11 5261
	{ 273, 338, 0, 2048 },   // 12 5262 dies
	{ 339, 404, 0, 2048 },   // 13 5263 dies
};

static float arm_rate(const Enemy* e)                          // 0x4ac680
{
	static const float t[5] = { 0.7f, 0.8f, 1.0f, 1.2f, 1.5f };
	return t[s_diff] * (hp_rate(e) * 0.004f + 0.6f) * (e->p_dist > 5000.0f ? 4.0f : 1.0f);
}

// 0x4a72c0: is the floor at (x, z) a grate? The vertical probe there reports 2 for material 9 or
// 0xb, 1 for any other floor and 0 for none; the footstep floor answers 0 when it has nothing, so
// a missing floor counts as solid here (no strike), which errs on the safe side.
static bool arm_grate(float x, float z, float floor_y)
{
	int m = sfx_floor_material(x, floor_y, z);
	return m == 9 || m == 0xb;
}

// 0x4ac9d0: 0 unaware, 1 track James, 2 strike (within 1000, with both hands, 550 out from the
// shoulders, and the point 500 ahead all over a grate).
static int arm_decide(const Enemy* e, const EnPlayer* p)
{
	float a = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw));
	if (!p->alive || !((e->p_dist <= 2500.0f && a <= 2.0944f) || e->anim >= 6))
		return 0;
	if (e->p_dist >= 1000.0f) return 1;
	float fx = sinf(e->yaw), fz = cosf(e->yaw), rx = fz, rz = -fx;
	for (int h = -1; h <= 1; h += 2)
		if (!arm_grate(e->x + fx * 550.0f + rx * 150.0f * h, e->z + fz * 550.0f + rz * 150.0f * h, p->y))
			return 1;
	return arm_grate(e->x + fx * 500.0f, e->z + fz * 500.0f, p->y) ? 2 : 1;
}

// 0x4ac460: another Mandarin within 1000, less than 90 degrees off its heading: to the Turn state, away
// from it (+0xd5).
static bool arm_crowded(Enemy* e)
{
	for (int i = 0; i < ENEMY_MAX; i++) {
		const Enemy* o = &s_en[i];
		if (o == e || !o->used || o->kind != EN_KIND_ARM || o->dead_flag)
			continue;
		float dx = o->x - e->x, dy = o->y - e->y, dz = o->z - e->z;
		float off = wrap(e->yaw - atan2f(dx, dz));
		if (dx * dx + dy * dy + dz * dz > 1000.0f * 1000.0f || fabsf(off) >= PI / 2.0f)
			continue;
		set_timer(e, 0);
		e->amb_n = 0;
		e->ival2 = off >= 0.0f ? 1 : -1;
		e->ival3 = 0;
		go_raw(e, ARM_TURN);
		return true;
	}
	return false;
}

// 0x4ace40: three clips long it turns 3 degrees a tick away from the other one, striking where it may.
static void arm_turn(Enemy* e, const EnPlayer* p, float dt)
{
	if (check_damage(e)) { e->attacking = false; go_raw(e, ARM_DAMAGE); return; }
	if (e->slv == 0) { e->anim_end = true; e->slv = 1; }
	if (e->anim_end) {
		if (e->ival3++ >= 3) { e->attacking = false; go_raw(e, ARM_WANDER); return; }
		bool strike = arm_decide(e, p) == 2;
		e->ival = e->ival == 0 ? 1 : 0;
		e->attacking = strike;
		new_blow(e);
		anim_set(e, (strike ? 5 : 3) - e->ival);
		e->frame = ARM_ANIM[e->anim].start;
		e->anim_end = false;
		if (strike) play_at(e, 12252 + (int)(rnd() * 1.99f));
	}
	float yaw = wrap(e->yaw + (float)e->ival2 * 0.05236f * dt * 60.0f);
	if (s_col && path_try(e, yaw, 500.0f) >= 0.0f)
		yaw = e->yaw;
	e->yaw = e->path_angle = e->mark_angle = yaw;
	e->rate = arm_rate(e);
}

// 0x544730: a segment of 450 from the hand's tip, tested each frame of a strike. It comes over the floor on
// few of them, always to the body's right: one frame of the strike 5254, three times three of 5255, here as
// the part over the floor ahead of and right of the body (logged in sh2-nx, 157 strikes; the two segments
// the PC sends are the same one). James' column is 130 wide here.
static void arm_strike(Enemy* e, const EnPlayer* p, float f)
{
	static const struct { u8 anim, frame; s16 f0, r0, f1, r1; } T[] = {
		{ 4, 14, 371, 193, 528, 197 },
		{ 5, 0, 302, 238, 364, 252 }, { 5, 1, 209, 246, 238, 253 }, { 5, 2, 199, 264, 254, 285 },
		{ 5, 7, -71, 291, -54, 338 }, { 5, 8, -120, 241, -110, 165 }, { 5, 9, -145, 296, -142, 347 },
		{ 5, 11, -234, 297, -239, 350 }, { 5, 12, -293, 261, -396, 307 }, { 5, 13, -310, 292, -320, 347 },
	};
	if (e->hold > 0.0f)
		return;
	float s = sinf(e->yaw), c = cosf(e->yaw);
	for (u32 i = 0; i < sizeof T / sizeof *T; i++) {
		if (T[i].anim != e->anim || (int)f != T[i].frame)
			continue;
		for (int who = 0; who < 2; who++) {
			float tx = p->x, tz = p->z, ty, tr = 130.0f;
			if (who ? e->maria_hit || !maria_column(&tx, &ty, &tz, &tr) : e->attack_hit || !p->alive || p->maria)
				continue;
			float dx = tx - e->x, dz = tz - e->z, jf = dx * s + dz * c, jr = dx * c - dz * s;
			float vf = T[i].f1 - T[i].f0, vr = T[i].r1 - T[i].r0;
			float k = ((jf - T[i].f0) * vf + (jr - T[i].r0) * vr) / (vf * vf + vr * vr);
			k = k < 0.0f ? 0.0f : k > 1.0f ? 1.0f : k;
			if (hypotf(jf - T[i].f0 - vf * k, jr - T[i].r0 - vr * k) > 130.0f)
				continue;
			if (who) {
				e->maria_hit = maria_hit(e->anim == 4 ? 0x46 : 0x47, e->x, e->z, e->yaw, 600.0f, PI, 10.0f);
			} else {
				e->attack_hit = true;
				hit_james(p, e->anim == 4 ? 0x46 : 0x47, 10.0f, e);
			}
		}
	}
}

static void arm_update(Enemy* e, const EnPlayer* p, float dt)
{
	e->p_dist = hypotf(p->x - e->x, p->z - e->z);
	int ticks = (int)(dt * 60.0f + 0.5f);
	if (e->timer > 0) e->timer = e->timer > ticks ? e->timer - ticks : 0;
	switch (e->mlv) {
	case ARM_WANDER:
		if (check_damage(e)) { go_raw(e, ARM_DAMAGE); break; }
		if (e->slv == 0) { e->anim_end = true; e->slv = 1; e->ival = -1; }
		if (e->attacking) {
			float f = frame_in(e);
			arm_strike(e, p, f);
			if (e->attack_hit || e->maria_hit)
				e->flags &= ~EF_STRIKE;          // 0x4a6000: the strike landed
		}
		if (e->anim_end) {
			if (arm_crowded(e))
				break;                       // 0x4ac460: turns away from another one first
			// 0x4acc00: a strike decision counts up +0xd1, any other clears it. Out of tracking or
			// striking, a change of mind, a strike that landed (bit 4 clear: none pending) or a fifth
			// strike in a row turns it away for 180 ticks (3 s) of plain crawling.
			int d = arm_decide(e, p);
			int s = d == 0 ? 1 : d == 1 ? (e->timer == 0 ? 2 : 1) : 3;
			e->amb_n = s == 3 ? e->amb_n + 1 : 0;
			if ((e->slv > 1 && ((s != e->slv && s < 3) || !(e->flags & EF_STRIKE))) || e->amb_n > 4) {
				set_timer(e, 180);
				e->amb_n = 0;
				s = 1;
			}
			if (s == 3)
				e->flags |= EF_STRIKE;           // 0x4a5fe0
			e->slv = s;
			e->ival = e->ival == 0 ? 1 : 0;   // the hands take turns
			e->attacking = s == 3;
			new_blow(e);
			anim_set(e, (s < 3 ? 3 : 5) - e->ival);
			e->frame = ARM_ANIM[e->anim].start;
			e->anim_end = false;
			if (s == 3) play_at(e, 12252 + (int)(rnd() * 1.99f));
			// the hand comes down (0x4acab0): 0x2fda on a grate, 0x2fdb elsewhere
			if (e->p_dist < 5000.0f)
				play_at(e, arm_grate(e->x + sinf(e->yaw) * 550.0f, e->z + cosf(e->yaw) * 550.0f, p->y) ? 12250 : 12251);
		}
		{
			float tx = e->slv == 1 ? e->x + sinf(e->yaw) * 1000.0f : p->x;
			float tz = e->slv == 1 ? e->z + cosf(e->yaw) * 1000.0f : p->z;
			// the original roams its corridor, 7000 and more from James (sh2-nx); turning back is the port's
			// own, a guard against it leaving the room's walls
			if (e->slv == 1 && e->timer == 0 && hypotf(e->x - e->stx, e->z - e->stz) > 9000.0f) tx = e->stx, tz = e->stz;
			walk_to(e, tx, tz, 0.05236f, dt);
		}
		e->rate = arm_rate(e);
		break;
	case ARM_TURN: arm_turn(e, p, dt); break;
	case ARM_DAMAGE:
		if (e->slv == 0) {
			reduce_hp(e);
			e->attacking = false;
			int id = e->last_atk;
			bool b = !(e->anim == 1 || e->anim == 6 || e->anim == 8 || e->anim == 9) &&
			         ((e->anim < 2 || e->anim > 5) || ((frame_in(e) > 8.0f) != (e->ival != 0)));
			bool front = fabsf(blow_side(e)) > PI / 2.0f;
			int a = (id == 1 || id == 2) ? 6 + b : (id == 4 || id == 6) ? 6 + 2 * b + front : 0;
			e->ival4 = a;
			anim_set(e, a);
			e->slv = 1;
			break;
		}
		if (e->slv == 1) {
			if (check_damage(e)) reduce_hp(e);
			if (!e->anim_end) break;
			if (!is_dead(e)) { set_timer(e, 0); e->amb_n = 0; go_raw(e, ARM_WANDER); break; }
			anim_set(e, (e->ival4 == 6 || e->ival4 == 8 || e->ival4 == 9) ? 12 : 13);
			mark_killed(e);
			e->dead_flag = true;
			e->slv = 2;
		} else if (e->anim_end) {
			go_raw(e, ARM_DYING);
		}
		break;
	case ARM_DYING:
		reset_damage(e);
		break;
	}
	if (e->mlv != ARM_DYING)
		kept_before(e, p, dt);
	float adv = anim_step(e, dt);
	move_exec(e, adv, dt);
	// a growl every second while it moves about (0x4ac700, 12258..12261)
	if (e->mlv == ARM_WANDER) {
		e->sound_wait += dt * 60.0f;
		if (e->sound_wait >= 60.0f) { e->sound_wait = 0.0f; play_at(e, 12258 + (int)(rnd() * 3.99f)); }
	}
}

// 0x4ac770: health {300, 800, 1200, 2500} with the usual spread.
static void arm_init(Enemy* e, int status)
{
	static const float hp[5] = { 300, 800, 1200, 2500, 4000 };
	e->ctrl = 1;
	e->path_angle = e->mark_angle = e->yaw;
	e->stx = e->x, e->stz = e->z;
	set_size(e, 300.0f, 500.0f, true);
	anim_set(e, 1);
	if (status == 5) {
		e->hp = 0.0f;
		e->mlv = ARM_DYING;
		anim_set(e, 13);
		e->frame = ARM_ANIM[13].end;
		e->dead_flag = true;
		return;
	}
	e->mlv = ARM_WANDER;
	set_hp(e, hp[s_diff], hp[s_diff]);
}

static EnKind model_kind(int m)
{
	switch (m) {
	case MDL_MKN: return EN_KIND_MKN;
	case MDL_TYU: return EN_KIND_TYU;
	case MDL_SCU: return EN_KIND_SCU;
	case MDL_RED: return EN_KIND_RED;
	case MDL_PAP: return EN_KIND_PAP;
	case MDL_ONI: return EN_KIND_ONI;
	case MDL_BOS: return EN_KIND_BOS;
	case MDL_ARM: return EN_KIND_ARM;
	case MDL_EDI: return EN_KIND_EDI;
	case MDL_IKE: return EN_KIND_IKE;
	case MDL_TY2: case MDL_TY3: return EN_KIND_NEST;
	default: return EN_KIND_NSE;
	}
}

// ---------------------------------------------------------------- creeper nests (kinds 0x20c, 0x20d)
//
// chr/item ty2 and ty3: creepers massed on the floor, a wall or the ceiling (EnLOCAL kinds 13 and
// 14: controls 0x4b0250 / 0x4b02e0, inits 0x4adc10 / 0x4ade20; rest states 0x4af230.. by status, 1 / 3
// a wall, 4 the ceiling). A nest cannot be killed: every blow that lands releases one creeper at its
// spot (0x4add40 / 0x4ae020), stunned at first (state 7), as long as there are fewer than twelve
// (DAT_01f7fa20 counts them). The port's creepers do not climb, so a released one drops to the
// floor under the nest. Nests that sit on a wall (statuses 1 and 3) are stood on the wall
// their listed place and turn find (0x4af260 -> 0x4ae7d0, wall_stand), facing into the room (e->type 1, the wall's inward bearing in mark_angle); a ceiling nest
// (status 4, 0x4af2c0) is turned over (rotation pi about x) at its own height (type 2).
// Hit columns: radius 100 (ty2) and 250 (ty3), 150 tall.
static void nest_init(Enemy* e, int status)
{
	e->ctrl = 1;
	set_size(e, e->model == MDL_TY3 ? 250.0f : 100.0f, 150.0f, false);
	e->hp = e->hp_max = 1.0f;
	if (status == 4) {
		e->type = 2;
		e->y = e->aux[0];
	} else if (status == 1 || status == 3) {
		float cx, cz, nx, nz;
		e->y = e->aux[0];
		if (wall_stand(e->x, e->z, e->y, e->yaw, &cx, &cz, &nx, &nz) >= 0) {
			e->type = 1;
			e->x = cx + nx * WALL_OFF, e->z = cz + nz * WALL_OFF;
			e->mark_angle = atan2f(nx, nz);
		}
	}
	e->path_angle = e->aux[0] = e->aux[1] = e->aux[2] = 0.0f;
}

// 0x4adec0: the swarm shivers. It slides along its own x, sprung back to its place (+0xb8, +0xc0; the
// other axis, +0xbc, only doubles its 0), and turns by small random steps (+0xd0).
static void nest_shiver(Enemy* e, float dt)
{
	float n = pc_frames(dt);
	e->aux[1] = (e->aux[1] + rnd_signed(-5.0f, 1.0f) * sqrtf(n) - e->aux[0] * 0.05f * n) * powf(0.95f, n);
	e->aux[0] += e->aux[1] * n;
	e->aux[2] = (e->aux[2] + rnd_signed(-0.01745329f, 0.1f) * sqrtf(n)) * powf(0.9f, n);
	e->path_angle = wrap(e->path_angle + e->aux[2] * n);
}

static int creeper_count(void)
{
	int n = 0;
	for (int i = 0; i < ENEMY_MAX; i++)
		if (s_en[i].used && s_en[i].kind == EN_KIND_TYU && s_en[i].mlv != TYU_DYING)
			n++;
	return n;
}

static void nest_update(Enemy* e, const EnPlayer* p, float dt)
{
	nest_shiver(e, dt);
	e->p_dist = hypotf(p->x - e->x, p->z - e->z);
	if (!check_damage(e))
		return;
	reset_damage(e);
	if (creeper_count() >= 12 || !load_model(MDL_TYU))
		return;
	for (int k = 0; k < ENEMY_MAX; k++) {
		if (s_en[k].used)
			continue;
		Enemy* c = &s_en[k];
		memset(c, 0, sizeof *c);
		c->used = true;
		c->kind = EN_KIND_TYU;
		c->model = MDL_TYU;
		c->list_id = -1;                  // not on the list: gone with the room
		c->amb = -1;
		c->x = e->x, c->z = e->z, c->y = e->y;
		c->yaw = e->type == 1 ? e->mark_angle : e->yaw;
		tyu_init(c, 0);
		c->type = e->type == 1 ? e->status : 0;
		if (e->type != 0) {
			// from a wall or ceiling nest it drops (state 7 sub 0xff), a little out from the wall
			if (e->type == 1) c->x += sinf(e->mark_angle) * 100.0f, c->z += cosf(e->mark_angle) * 100.0f;
			tyu_fall(c);
		} else {
			go_raw(c, TYU_DAMAGE);
		}
		return;
	}
}

static void kind_init(Enemy* e, int status)
{
	switch (e->kind) {
	case EN_KIND_RED: red_init(e, status); break;
	case EN_KIND_PAP: pap_init(e, status); break;
	case EN_KIND_ONI: oni_init(e, status); break;
	case EN_KIND_BOS: bos_init(e, status); break;
	case EN_KIND_ARM: arm_init(e, status); break;
	case EN_KIND_EDI: edi_init(e, status); break;
	case EN_KIND_IKE: ike_init(e, status); break;
	case EN_KIND_NEST: nest_init(e, status); break;
	default: scu_init(e, status); break;
	}
}


// ---------------------------------------------------------------- Eddie (kind 0x205, chr/edi lll_edi)
//
// PC en_edi code (EnLOCAL kind 9): control 0x4b41b0, automatic 0x4b4100, init 0x4b0ed0, damage 0x4b07d0. Its ten
// states, one function each: 0 approach 0x4b2170, 1 back off 0x4b1060, 2 behind the meat 0x4b2270, 3 round the
// pillars 0x4b2700, 4 patrol 0x4b2d90, 5 shoot 0x4b3010, 6 run in and punch 0x4b3660, 7 flinch 0x4b1480, 8 flee
// 0x4b3d90, 9 death 0x4b0590. The first round (status 0, stage 37 program 1) ends when his health is gone and he
// runs for the door at (100000, -99100), raising flag 373 (program 2 takes him away); the second (status 6, program
// 3) with his death and flag 374 (program 4). EnLOCAL here: +0xc0 speed_mul, +0xc4 rounds ival, +0xc5..7 ival3,
// +0xc8 cnt, +0xc9 ival4, +0xca stamina ival2, +0xcc punches amb_n, +0xa8 aux[0..1], +0xb8 / +0xbc aux[2..3].
// EnEDIAnime 0x892bb8 (edi_anim at 0x6dca20).
static const ScuAnim EDI_ANIM[22] = {
	{ 0, 9, 1, 384 },        // 0 5901 stands
	{ 0, 9, 1, 384 },        // 1
	{ 10, 33, 1, 2048 },     // 2 5902 walks
	{ 34, 57, 1, 2048 },     // 3 5903 runs
	{ 58, 77, 0, 2048 },     // 4 5904 quick turn left
	{ 78, 97, 0, 2048 },     // 5 5905 quick turn right
	{ 98, 121, 0, 2048 },    // 6 5906 raises the gun
	{ 122, 163, 0, 2048 },   // 7 5907 fires
	{ 164, 196, 0, 1536 },   // 8 5908 punches
	{ 197, 256, 0, 2048 },   // 9 5909 reloads
	{ 257, 271, 0, 2048 },   // 10.. flinches by weapon and side (0x4b06c0)
	{ 272, 286, 0, 2048 }, { 287, 301, 0, 2048 }, { 302, 316, 0, 2048 }, { 317, 331, 0, 2048 },
	{ 332, 346, 0, 2048 }, { 347, 361, 0, 2048 }, { 362, 376, 0, 2048 }, { 377, 391, 0, 2048 },
	{ 392, 406, 0, 2048 }, { 407, 421, 0, 2048 }, { 422, 436, 0, 2048 },
};

static const float EDI_PILLAR_PT[6][2] = {                     // 0x8928c0
	{ 142500.0f, -103750.0f }, { 142500.0f, -96250.0f }, { 138250.0f, -103750.0f },
	{ 138250.0f, -97500.0f }, { 139500.0f, -96250.0f }, { 142500.0f, -97000.0f },
};
static const float EDI_DOOR[2] = { 100000.0f, -99100.0f };     // 0x8928b0

static float edi_probe_dir(const Enemy* e, float a, float len)
{
	return path_try(e, a, len);
}

static bool edi_clear(const Enemy* e, const EnPlayer* p)       // 0x4a9890
{
	return line_of_sight(e, p) && edi_meat_ray(e->x, e->z, p->x, p->z) < 0.0f;
}

// 0x4b0a40 / 0x4a6820: in round two he only shoots from within the picture: his feet or a point 850 above them.
static bool edi_in_picture(const Enemy* e)
{
	return e->type == 0 || on_screen(e->x, e->y, e->z) || on_screen(e->x, e->y - 850.0f, e->z);
}

// 0x4b1810: 3 James within 550 and 30 degrees of `yaw` (punch), 2 within 4000 and 30 degrees (shoot), 1 within
// 80 degrees, 0 not, or out of his sight or further than 5000.
static int edi_sense(const Enemy* e, const EnPlayer* p, float yaw)
{
	if (!p->alive || !edi_clear(e, p) || e->p_dist > 5000.0f)
		return 0;
	float a = fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - yaw));
	if (e->p_dist < 550.0f && a < 0.5235988f) return 3;
	if (e->p_dist < 4000.0f && a < 0.5235988f && edi_in_picture(e)) return 2;
	return a <= 1.3962634f ? 1 : 0;
}

// 0x4a8f50: 1 James is attacking (0x1fbad07), 2 he holds a gun, 4 he faces away from Eddie's front.
static bool edi_gun(void) { int g = combat_grip(); return g >= 1 && g <= 3; }          // 0x4a6230
static int edi_james(const Enemy* e, const EnPlayer* p)
{
	CombatLegs l;
	combat_legs(&l);
	return (l.attacking ? 1 : 0) | (edi_gun() ? 2 : 0) | (fabsf(wrap(p->yaw + PI - e->yaw)) >= PI * 0.5f ? 4 : 0);
}

static float edi_speed(Enemy* e, bool run)                     // 0x4b0bc0 / 0x4b0c20: units a second, and the clip's rate
{
	static const float walk[5] = { 0.7f, 0.8f, 1.0f, 1.2f, 1.5f }, rn[5] = { 0.7f, 0.8f, 1.0f, 1.4f, 1.5f };
	e->rate = (run ? rn : walk)[s_diff] * e->speed_mul;
	return e->rate * (run ? 1400.0f : 1000.0f);
}
static void edi_aim_rate(Enemy* e)                             // 0x4b0c80
{
	static const float t[5] = { 0.5f, 0.6f, 0.72f, 1.2f, 1.5f };
	float r = t[s_diff];
	if (combat_grip() == 2 && r < 1.0f)                    // the shotgun
		r = 1.0f;
	e->rate = e->type == 0 ? 1.0f : r * e->speed_mul;
}
#define EDI_TURN 0.05235988f
static float edi_aim_turn(void)                                // 0x4b0d10
{
	static const float t[5] = { 0.5f, 0.6f, 0.85f, 1.2f, 1.5f };
	return t[s_diff] * EDI_TURN;
}
static int edi_stamina(void) { static const s8 t[5] = { 7, 10, 15, 20, 30 }; return t[s_diff]; }   // 0x4b0d50
static int edi_punches(void) { static const s8 t[5] = { 2, 3, 3, 5, 10 }; return t[s_diff]; }      // 0x4b0da0
static void edi_rest(Enemy* e)                                 // 0x4b0df0
{
	e->ival2 += 3;
	if (e->ival2 > edi_stamina())
		e->ival2 = edi_stamina();
}

static int edi_flinch_anim(Enemy* e)                           // 0x4b06c0
{
	int side = fabsf(blow_side(e)) <= 2.0943952f;          // 1: struck from behind
	int k = side + (e->damage <= 120.0f && !is_dead(e) ? 2 : 0);
	switch (e->last_atk) {
	case 1: case 2: case 4: case 6: return 10 + k;
	case 0xc: case 0xd: case 0xe: case 0xf: case 0x10: case 0x11: case 0x17: return 14 + k;
	case 0x12: case 0x18: e->shock = e->hb = 0.0f; return 18 + k;
	case 0x13: case 0x14: case 0x15: case 0x16: return 14 + side;
	default: return 10;
	}
}

// 0x4b07d0: takes the hit. True when it makes him flinch.
static bool edi_damage(Enemy* e, const EnPlayer* p)
{
	int a = e->last_atk;
	if (sprayed(e)) {
		int lv = spray_level();
		reduce_hp(e);
		if (lv == 2 || (e->type == 0 && lv != 0)) {
			e->hp = 0.0f;
			return true;
		}
		if (lv != 0)
			e->speed_mul = 0.1f;
		return false;
	}
	e->ival2--;
	if (e->status == 6)                                    // 0x4a8e70: his second round is not knocked back
		e->shock = e->hb = 0.0f;
	else
		set_hitback(e);
	if (a == 0x17)
		e->damage *= 5.0f;
	else if ((a >= 0x13 && a <= 0x16) || (e->attacking && !(a >= 1 && a <= 6)))
		e->damage *= 2.0f;
	if (s_diff == 0) {
		reduce_hp(e);
		return true;
	}
	bool light = a == 1 || a == 2 || a == 0xc || a == 0xd;
	if ((e->anim == 6 || (e->anim == 1 && e->mlv == EDI_SHOOT)) && light && s_diff > 1) {
		// with his gun up: less than half of it, and his endurance stays
		float en = e->endurance;
		e->damage *= 0.4f;
		reduce_hp(e);
		e->endurance = en;
		return is_dead(e);
	}
	if (e->mlv == EDI_PUNCH && e->slv <= 3 && (light || a == 0xf || a == 0x12)) {
		if (e->type == 1 && s_diff < 3)
			e->speed_mul = 0.5f;
		e->damage *= 0.5f;
		reduce_hp(e);
		return is_dead(e);
	}
	if (reduce_hp(e) > 0.0f && e->type != 0) {
		if (e->anim == 9 || a == 0x11 || (a >= 0x13 && a <= 0x18))
			return true;
		e->speed_mul = 0.5f;
		return false;
	}
	if (is_dead(e) || (a != 1 && a != 2))
		return true;
	// a bullet from behind him does not make him flinch on normal and up
	if (fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw)) <= PI * 0.5f)
		return true;
	return s_diff < 2;
}

// +0xc5..+0xc7: the last three places he used; +0xc8 the next of them to go.
static bool edi_recent(const Enemy* e, int id)
{
	for (int j = 0; j < 3; j++)
		if (((e->ival3 >> (j * 8)) & 0xff) == id)
			return true;
	return false;
}
static void edi_remember(Enemy* e, int id)                     // 0x4b0670
{
	e->cnt = e->cnt >= 2 ? 0 : e->cnt + 1;
	e->ival3 = (e->ival3 & ~(0xff << (e->cnt * 8))) | id << (e->cnt * 8);
}
static void edi_forget(Enemy* e) { e->ival3 = 0xffffff, e->cnt = 0; }

// 0x4b1640: the nearest spot 500 behind a piece of meat, as James sees it, that he can go straight to, 2000 or
// more from James and not behind one of the last three.
static bool edi_pick_cover(Enemy* e, const EnPlayer* p)
{
	int best = -1;
	float bd = 1e30f, bx = 0.0f, bz = 0.0f;
	for (int k = 0; k < EDI_MEAT; k++) {
		if (edi_recent(e, k + 6))
			continue;
		float a = dir_to(p->x, p->z, EDI_COVER_PT[k][0], EDI_COVER_PT[k][1]);
		float x = EDI_COVER_PT[k][0] + sinf(a) * 500.0f, z = EDI_COVER_PT[k][1] + cosf(a) * 500.0f;
		float d = path_probe(e, x, z);
		if (d < 0.0f && hypotf(x - p->x, z - p->z) >= 2000.0f && -d < bd)
			bd = -d, best = k + 6, bx = x, bz = z;
	}
	if (best < 0)
		return false;
	e->aux[0] = bx, e->aux[1] = bz;
	edi_remember(e, best);
	return true;
}

static void edi_go(Enemy* e, int mlv) { e->mlv = mlv, e->slv = 0; }
static void edi_size(Enemy* e, bool wide) { set_size(e, wide ? 250.0f : 200.0f, 850.0f, false); }  // 0x4a5f10
static void edi_path_start(Enemy* e)                           // 0x4a6f80
{
	e->path_angle = e->mark_angle = e->yaw;
	e->path_try = e->path_flip = 0;
	e->path_wait = 0.0f;
}
static void edi_move(Enemy* e, float speed)
{
	e->vx = sinf(e->yaw) * speed;
	e->vz = cosf(e->yaw) * speed;
}
static void edi_turn_path(Enemy* e, float dt)                  // 0x4a6d60 with 0x3d567750
{
	approach_angle(&e->path_angle, e->mark_angle, EDI_TURN * dt * 60.0f);
	e->yaw = e->path_angle;
}
static void edi_quick_turn(Enemy* e, bool left)                // anime 4 and 5: 0x4b1930 turns him 240 degrees a second
{
	anim_set(e, left ? 4 : 5);
}
static void edi_fire(Enemy* e, const EnPlayer* p)              // 0x4a5fe0, anime 7
{
	anim_set(e, 7);
	new_blow(e);
	play_at(e, 11048);
	// 0x4b1dd0: the flash and the smoke, 225 ahead of the middle of his gun hand's bones 30 and 31 and 75 up; they
	// leave level, away from his middle
	float a[3], b[3], m[3], co = cosf(e->yaw), si = sinf(e->yaw);
	bone_origin(e, 30, a), bone_origin(e, 31, b);
	for (int i = 0; i < 3; i++)
		m[i] = (a[i] + b[i]) * 0.5f;
	m[0] += si * 225.0f, m[1] -= 75.0f, m[2] += co * 225.0f;
	gunsmoke_shot(1, m, (float[3]){ m[0] - e->x, 0.0f, m[2] - e->z });
	// the ray (0x544870, attack 58): James or Maria if it reaches them; walls and meat stop it
	if (p->alive && e->p_dist < 5000.0f && edi_clear(e, p) &&
	    fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw)) < 0.12f) {
		if (p->maria) maria_hit(58, e->x, e->z, e->yaw, 5000.0f, 0.12f, 24.0f);
		else hit_james(p, 58, 24.0f, e);
	}
	e->ival--;
}
static void edi_swing(Enemy* e, const EnPlayer* p)             // attack 59, frames 9..11
{
	float f = frame_in(e);
	if (e->anim == 8 && f >= 9.0f && f <= 11.99f)
		swing_hit(e, p, 59, 15.0f, 550.0f, 0.8f);
}

static void edi_approach(Enemy* e, const EnPlayer* p, float dt)          // 0 0x4b2170
{
	if (check_damage(e) && edi_damage(e, p)) { edi_go(e, EDI_FLINCH); return; }
	int s = edi_sense(e, p, e->path_angle), j = edi_james(e, p);
	if (s == 2 && (!(j & 1) || (j & 3) == 3) && edi_gun()) { edi_go(e, EDI_SHOOT); return; }
	if (e->p_dist < 1000.0f) { edi_go(e, EDI_PUNCH); return; }
	if (e->slv == 0) {
		edi_path_start(e);
		anim_set(e, 2);
		e->slv = 1;
	}
	face(e, p->x, p->z, EDI_TURN, dt);
	edi_move(e, edi_speed(e, false));
}

static void edi_back_off(Enemy* e, const EnPlayer* p, float dt, int ticks)      // 1 0x4b1060
{
	float to = dir_to(e->x, e->z, p->x, p->z);
	if (check_damage(e)) {
		if (edi_damage(e, p)) { edi_go(e, EDI_FLINCH); return; }
		if ((e->p_dist > 750.0f && s_diff > 2) || fabsf(wrap(to - e->yaw)) > PI * 0.5f) { edi_go(e, EDI_SHOOT); return; }
	}
	if (e->slv == 0) {
		anim_set(e, 2);
		edi_path_start(e);
		set_timer(e, 120);
		e->slv = 1;
	} else if (e->slv == 2) {
		if (!e->anim_end)
			return;
		if (edi_probe_dir(e, e->yaw, 500.0f) >= 0.0f) { edi_go(e, EDI_APPROACH); return; }
		anim_set(e, 2);
		edi_path_start(e);
		e->slv = 1;
		return;
	}
	reduce_timer(e, ticks);
	bool half = e->endurance <= e->endurance_max * 0.5f;
	if (steer(e, e->x - sinf(to) * 1000.0f, e->z - cosf(to) * 1000.0f) && e->timer < 1) {
		if (e->p_dist <= 600.0f) {
			if (combat_grip() != 8) { edi_go(e, EDI_PUNCH); return; }
		} else {
			if (!edi_gun() && e->p_dist <= 1500.0f) { edi_go(e, EDI_APPROACH); return; }
			if (fabsf(wrap(to - e->yaw)) < 1.3962634f) { edi_go(e, EDI_SHOOT); return; }
			if (half) { edi_go(e, EDI_PUNCH); return; }
			e->path_dist = 0.0f;
		}
	}
	if (e->path_dist >= 500.0f || half) {
		edi_turn_path(e, dt);
		edi_move(e, edi_speed(e, false));
		return;
	}
	float r = edi_probe_dir(e, e->yaw - PI * 0.5f, 400.0f), l = edi_probe_dir(e, e->yaw + PI * 0.5f, 400.0f);
	edi_quick_turn(e, !(r >= 0.0f ? l >= 0.0f && l <= r : r <= l));
	e->slv = 2;
}

static void edi_cover(Enemy* e, const EnPlayer* p, float dt, int ticks)         // 2 0x4b2270
{
	if (check_damage(e) && edi_damage(e, p)) { edi_go(e, EDI_FLINCH); return; }
	switch (e->slv) {
	case 0:
		anim_set(e, 3);
		if (!edi_pick_cover(e, p)) { edi_go(e, EDI_PILLAR); return; }
		set_timer(e, 60);
		e->slv = 1;
		// fall through
	case 1: {
		if (e->p_dist < 1000.0f) { edi_go(e, EDI_PUNCH); return; }
		if (hypotf(e->aux[0] - e->x, e->aux[1] - e->z) < 150.0f) { e->slv = 3; return; }
		steer(e, e->aux[0], e->aux[1]);
		float d = wrap(e->mark_angle - e->yaw);
		if (reduce_timer(e, ticks) < 1 && fabsf(d) > 0.87266463f) {
			edi_quick_turn(e, d > 0.0f);
			e->attacking = true;
			e->slv = 2;
			return;
		}
		edi_turn_path(e, dt);
		edi_move(e, edi_speed(e, true));
		return;
	}
	case 2:
		e->rate = e->speed_mul;
		if (e->anim_end) {
			e->attacking = false;
			anim_set(e, 3);
			edi_path_start(e);
			set_timer(e, 60);
			e->slv = 1;
		}
		return;
	case 4:
		e->rate = e->speed_mul;
		if (!e->anim_end)
			return;
		// fall through
	case 3:
		if (e->slv == 3)
			edi_rest(e);
		if (e->ival > 0) {
			anim_set(e, 1);
			set_timer(e, 600);
			e->slv = 5;
		} else {
			anim_set(e, 9);
			e->slv = 4;
		}
		return;
	}
	// behind it, up to ten seconds
	e->rate = e->speed_mul;
	float to = dir_to(e->x, e->z, p->x, p->z);
	if (s_diff > 2 && combat_grip() == 3 && fabsf(wrap(to - p->yaw)) > 2.6179938f) { edi_go(e, EDI_PUNCH); return; }
	bool move = reduce_timer(e, ticks) < 1;
	int none = EDI_PATROL;
	if (!move) {
		switch (edi_sense(e, p, e->yaw)) {
		case 0:
			if (e->p_dist < 1500.0f) {
				move = true, none = EDI_PILLAR;
				break;
			}
			if ((edi_james(e, p) & 3) == 3 && path_probe(e, p->x, p->z) < 0.0f) { e->slv = 0; return; }
			{
				int k = ((e->ival3 >> (e->cnt * 8)) & 0xff) - 6;
				if (k >= 0 && k < EDI_MEAT) {
					float cx = EDI_COVER_PT[k][0], cz = EDI_COVER_PT[k][1];
					if (fabsf(wrap(dir_to(cx, cz, e->x, e->z) - dir_to(cx, cz, p->x, p->z))) < 2.0943952f)
						e->slv = 0;     // James has come round it
				}
			}
			return;
		case 1: face(e, p->x, p->z, EDI_TURN, dt); return;
		case 2: edi_go(e, EDI_SHOOT); return;
		case 3: edi_go(e, EDI_PUNCH); return;
		}
	}
	if (move) {
		if (!edi_pick_cover(e, p)) { edi_go(e, none); return; }
		anim_set(e, 3);
		set_timer(e, 60);
		e->slv = 1;
	}
}

static void edi_pillars(Enemy* e, const EnPlayer* p, float dt, int ticks)       // 3 0x4b2700
{
	if (check_damage(e) && edi_damage(e, p)) { edi_size(e, false); edi_go(e, EDI_FLINCH); return; }
	float d = wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw);
	switch (e->slv) {
	case 1:
		e->rate = e->speed_mul;
		if (!e->anim_end)
			return;
		e->attacking = false;
		// fall through
	case 0:
		if (e->slv == 0 && fabsf(d) < PI * 0.5f) {             // round, away from James
			edi_quick_turn(e, d < 0.0f);
			e->attacking = true;
			e->slv = 1;
			return;
		}
		anim_set(e, 3);
		edi_path_start(e);
		set_timer(e, 60);
		e->slv = 2;
		return;
	case 2: {
		for (int k = 0; k < 6; k++)
			if (hypotf(EDI_PILLAR_PT[k][0] - e->x, EDI_PILLAR_PT[k][1] - e->z) < 150.0f) {
				if (edi_recent(e, k))
					break;
				edi_remember(e, k);
				edi_rest(e);
				if (e->ival <= 0)
					anim_set(e, 9);
				e->slv = e->ival <= 0 ? 3 : 4;
				return;
			}
		if (steer(e, e->x + sinf(e->yaw) * 1000.0f, e->z + cosf(e->yaw) * 1000.0f)) {
			e->timer += ticks;
			if (e->timer > 10 && e->path_dist < 500.0f) {
				edi_quick_turn(e, fabsf(wrap(e->yaw)) >= PI * 0.5f);
				e->slv = 1;
				return;
			}
			e->path_wait = 0.0f;
		}
		if (e->p_dist >= 1000.0f)
			set_timer(e, 60);
		else if (reduce_timer(e, ticks) < 1) { edi_go(e, EDI_PUNCH); return; }
		edi_turn_path(e, dt);
		edi_move(e, edi_speed(e, true));
		if (edi_sense(e, p, e->yaw) > 1)
			edi_go(e, EDI_PUNCH);
		return;
	}
	case 3:
		e->rate = e->speed_mul;
		if (e->anim_end)
			e->slv = 4;
		return;
	case 4:
		if (s_diff < 2) { edi_go(e, EDI_COVER); return; }
		edi_quick_turn(e, d > 0.0f);
		e->rate = e->speed_mul;
		e->ival4 = 0;
		e->slv = 5;
		return;
	case 5:
		e->rate = e->speed_mul;
		if (!e->anim_end)
			return;
		if ((edi_james(e, p) & 7) == 3) { e->slv = 0; return; }        // James aims at him
		if (++e->ival4 < 3 && fabsf(d) > 0.87266463f) {
			edi_quick_turn(e, d > 0.0f);
			return;
		}
		anim_set(e, 6);
		edi_size(e, true);
		edi_path_start(e);
		set_timer(e, (s_diff + 3) * 60);
		e->slv = 6;
		return;
	}
	edi_aim_rate(e);
	int s = edi_sense(e, p, e->yaw);
	if (s == 3) { edi_size(e, false); edi_go(e, EDI_PUNCH); return; }
	if (reduce_timer(e, ticks) > 0 && e->p_dist >= 1500.0f) {
		if (e->anim_end && (s > 1 || (edi_james(e, p) & 3) == 3)) { edi_go(e, EDI_SHOOT); return; }
		face(e, p->x, p->z, edi_aim_turn(), dt);
		return;
	}
	e->ival2 = edi_stamina();
	edi_size(e, false);
	edi_go(e, s > 0 ? EDI_PUNCH : EDI_PATROL);
}

static void edi_patrol(Enemy* e, const EnPlayer* p, float dt, int ticks)        // 4 0x4b2d90
{
	if (check_damage(e)) {
		if (edi_damage(e, p)) { edi_go(e, EDI_FLINCH); return; }
		if (e->p_dist > 750.0f && s_diff > 1 &&
		    fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw)) > PI * 0.5f) { edi_go(e, EDI_SHOOT); return; }
	}
	if (e->slv == 0) {
		anim_set(e, 2);
		edi_path_start(e);
		set_timer(e, 600);
		edi_forget(e);
		e->aux[2] = e->aux[3] = e->aux3 = 0.0f;
		e->amb_n = 0;
		e->slv = 1;
	}
	int s = edi_sense(e, p, e->yaw);
	if (s == 3 || (s == 1 && e->amb_n < edi_punches())) { edi_go(e, EDI_PUNCH); return; }
	if (s == 2 || chance(0.001f, dt)) { edi_go(e, EDI_SHOOT); return; }
	if (e->p_dist < 1500.0f && e->timer < 450) { edi_go(e, EDI_PUNCH); return; }
	// straight on with a weave (+0xb8, its speed +0xbc), round what stands in the way
	float a = e->yaw + e->aux[2];
	if (steer(e, e->x + sinf(a) * 1000.0f, e->z + cosf(a) * 1000.0f)) {
		e->path_wait = 0.0f;
		e->aux[2] = e->aux[3] = 0.0f;
	} else {
		for (e->aux3 += pc_frames(dt); e->aux3 >= 1.0f; e->aux3 -= 1.0f) {
			e->aux[3] = (rnd_signed(-0.017453292f, 0.02f) + e->aux[3] - e->aux[2] * 0.001f) * 0.9f;
			e->aux[2] += e->aux[3];
		}
	}
	edi_turn_path(e, dt);
	edi_move(e, 1000.0f);
	if (reduce_timer(e, ticks) < 1)
		edi_go(e, EDI_PUNCH);
}

static void edi_shoot(Enemy* e, const EnPlayer* p, float dt, int ticks)         // 5 0x4b3010
{
	if (check_damage(e) && edi_damage(e, p)) { edi_size(e, false); edi_go(e, EDI_FLINCH); return; }
	float d = wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw);
	int s;
	switch (e->slv) {
	case 0:
		if (e->ival <= 0) { anim_set(e, 9); e->slv = 5; return; }      // reloads
		if (!edi_in_picture(e)) { anim_set(e, 1); set_timer(e, 150); e->slv = 6; return; }
		if (fabsf(d) > PI * 0.5f && e->type == 1 && e->amb_n < edi_punches()) { edi_go(e, EDI_PATROL); return; }
		e->slv = 1;
		// fall through
	case 1:
		if (fabsf(d) > PI * 0.5f) { edi_quick_turn(e, d > 0.0f); e->slv = 7; return; }
		edi_rest(e);
		anim_set(e, 6);
		edi_size(e, true);
		edi_path_start(e);
		e->attacking = true;
		e->slv = 2;
		return;
	case 2:
		edi_aim_rate(e);
		if (e->hp == e->hp_max && s_diff < 3)
			e->rate /= 3.0f;                       // slow to it while he is unhurt
		face(e, p->x, p->z, edi_aim_turn(), dt);
		s = edi_sense(e, p, e->yaw);
		if (s != 2 && e->type != 0 && !edi_clear(e, p)) {
			e->attacking = false;
			edi_size(e, false);
			edi_go(e, e->amb_n > 2 ? EDI_PATROL : EDI_PUNCH);
			return;
		}
		if (e->anim_end) {
			edi_size(e, false);
			edi_fire(e, p);
			e->amb_n = 0;
			e->slv = 3;
		}
		return;
	case 3:
		e->rate = e->speed_mul;
		if (!e->anim_end)
			return;
		edi_rest(e);
		e->attacking = false;
		if (e->type == 0) { edi_go(e, EDI_APPROACH); return; }
		if (e->ival2 > 0 && e->ival > 0 && edi_in_picture(e) && edi_sense(e, p, e->yaw) > 1 && !(edi_james(e, p) & 1)) {
			anim_set(e, 6);
			edi_size(e, true);
			e->attacking = true;
			set_timer(e, 300);
			e->slv = 4;
			return;
		}
		edi_go(e, hp_rate(e) >= 30.0f ? EDI_PATROL : EDI_COVER);
		return;
	case 4:                                                // the gun stays up
		edi_aim_rate(e);
		face(e, p->x, p->z, edi_aim_turn(), dt);
		reduce_timer(e, ticks);
		s = edi_sense(e, p, e->yaw);
		if (e->anim_end) {
			if (e->timer < 1 || edi_gun() || s == 3) {
				edi_size(e, false);
				if (!edi_in_picture(e)) { edi_go(e, EDI_PUNCH); return; }
				edi_fire(e, p);
				e->amb_n = 0;
				e->slv = 3;
			}
		} else if (s == 0 || s == 3) {
			edi_size(e, false);
			e->attacking = false;
			edi_go(e, s == 3 ? EDI_PUNCH : hp_rate(e) >= 30.0f ? EDI_PATROL : EDI_COVER);
		}
		return;
	case 5: case 7:
		e->rate = e->speed_mul;
		if (e->anim_end)
			e->slv = 1;
		return;
	}
	// out of the picture: he waits for the camera to find him
	face(e, p->x, p->z, EDI_TURN, dt);
	s = edi_sense(e, p, e->yaw);
	if (s == 3) { edi_go(e, EDI_PUNCH); return; }
	if (s != 2) {
		if (!edi_in_picture(e)) {
			if (reduce_timer(e, ticks) < 1)
				e->slv = 1;
			return;
		}
		if (e->type != 0) { edi_go(e, EDI_PATROL); return; }
	}
	e->slv = 1;
}

static void edi_punch(Enemy* e, const EnPlayer* p, float dt, int ticks)         // 6 0x4b3660
{
	if (check_damage(e)) {
		if (edi_damage(e, p)) { edi_size(e, false); edi_go(e, EDI_FLINCH); return; }
		if (e->slv != 3 && e->slv != 4 && e->p_dist > 750.0f && edi_gun()) { edi_size(e, false); edi_go(e, EDI_SHOOT); return; }
	}
	float d = wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw);
	switch (e->slv) {
	case 0:
		if (e->amb_n >= edi_punches()) { edi_go(e, EDI_SHOOT); return; }
		if (edi_sense(e, p, e->yaw) == 3) {
			anim_set(e, 8);
			new_blow(e);
			e->slv = 3;
			return;
		}
		edi_path_start(e);
		set_timer(e, 300);
		// he runs in, but walks up to the great knife
		e->slv = combat_grip() == 8 ? 2 : 1;
		anim_set(e, e->slv == 1 ? 3 : 2);
		return;
	case 1: case 2:
		if (edi_sense(e, p, e->yaw) == 3) {
			if (combat_grip() == 8 && s_diff * 0.2f < rnd()) { edi_go(e, EDI_BACK); return; }
			anim_set(e, 8);
			edi_size(e, true);
			new_blow(e);
			e->attacking = true;
			e->slv = 3;
		} else {
			steer(e, p->x, p->z);
			edi_turn_path(e, dt);
			edi_move(e, edi_speed(e, e->slv == 1));
		}
		if (reduce_timer(e, ticks) < 1) { edi_go(e, e->type == 0 ? EDI_BACK : EDI_SHOOT); return; }
		if (fabsf(d) > PI * 0.5f && e->timer < 180)
			edi_go(e, EDI_SHOOT);
		return;
	case 3:
		e->rate = e->speed_mul;
		face(e, p->x, p->z, EDI_TURN, dt);
		edi_swing(e, p);
		if (!e->anim_end)
			return;
		edi_size(e, false);
		e->amb_n++;
		edi_rest(e);
		e->attacking = false;
		if (e->ival <= 0) {
			anim_set(e, 9);
			e->attacking = true;
			e->slv = 4;
		} else if (e->type == 0) {
			edi_go(e, EDI_BACK);
		} else if (e->ival2 > 0) {
			e->slv = 5;
		} else {
			edi_go(e, EDI_PILLAR);
		}
		return;
	case 4:
		e->rate = e->speed_mul;
		if (!e->anim_end)
			return;
		e->attacking = false;
		if (e->type == 0) { edi_go(e, EDI_BACK); return; }
		if (e->ival2 < 1) { edi_go(e, EDI_PILLAR); return; }
		e->slv = 5;
		if (edi_sense(e, p, e->yaw) > 1)
			edi_go(e, EDI_SHOOT);
		return;
	case 5: {                                              // away to the freer side
		float l = edi_probe_dir(e, e->yaw + 0.87266463f, 1000.0f), r = edi_probe_dir(e, e->yaw - 0.87266463f, 1000.0f);
		edi_quick_turn(e, l < 0.0f && r < 0.0f ? d < 0.0f : l < 0.0f ? true : r < 0.0f ? false : l >= r);
		e->rate = e->speed_mul;
		e->attacking = true;
		e->slv = 6;
		return;
	}
	case 6:
		e->rate = e->speed_mul;
		if (e->anim_end) {
			e->attacking = false;
			edi_path_start(e);
			anim_set(e, 3);
			set_timer(e, 300);
			e->slv = 7;
		}
		return;
	}
	steer(e, e->x + sinf(e->yaw) * 1000.0f, e->z + cosf(e->yaw) * 1000.0f);
	edi_turn_path(e, dt);
	edi_move(e, edi_speed(e, true));
	if (hp_rate(e) >= 30.0f)
		edi_go(e, EDI_SHOOT);
	else if (e->p_dist > 1500.0f)
		edi_go(e, EDI_COVER);
	else if (reduce_timer(e, ticks) < 1)
		edi_go(e, EDI_PILLAR);
}

static void edi_flinch(Enemy* e)                                               // 7 0x4b1480
{
	if (e->slv == 0) {
		if (e->type == 0 && sprayed(e) && spray_level() != 0) { edi_go(e, EDI_FLEE); return; }
		anim_set(e, edi_flinch_anim(e));
		if (e->endurance <= 0.0f)
			e->endurance = e->endurance_max;
		e->attacking = false;
		e->speed_mul = 1.0f;
		e->slv = 1;
		return;
	}
	if (check_damage(e))
		reduce_hp(e);
	if (e->type == 1 && is_dead(e)) {
		play_at(e, 18207);                             // 0x471f
		edi_go(e, EDI_DEATH);
		return;
	}
	if (!e->anim_end)
		return;
	int g = combat_grip();
	if (e->type == 0) {
		if (is_dead(e)) edi_go(e, EDI_FLEE);
		else if ((g == 5 || g == 2) && s_diff > 1) edi_go(e, EDI_SHOOT);
		else if ((g == 6 || g == 1) && s_diff > 1) edi_go(e, EDI_PUNCH);
		else edi_go(e, EDI_BACK);
	} else if (e->ival2 < 1) {
		edi_go(e, EDI_COVER);
	} else {
		edi_go(e, e->p_dist < 1500.0f && !(g == 6 && s_diff > 1) ? EDI_PUNCH : EDI_SHOOT);
	}
}

static void edi_flee(Enemy* e, const EnPlayer* p, float dt, int ticks)          // 8 0x4b3d90
{
	reset_damage(e);
	switch (e->slv) {
	case 0:
		anim_set(e, 3);
		edi_path_start(e);
		set_timer(e, 60);
		e->slv = 1;
		return;
	case 1: {
		bool strike = reduce_timer(e, ticks) < 1 && edi_sense(e, p, e->yaw) == 3;
		e->mark_angle = dir_to(e->x, e->z, EDI_DOOR[0], EDI_DOOR[1]);
		if (!strike && hypotf(EDI_DOOR[0] - p->x, EDI_DOOR[1] - p->z) < 350.0f)      // James stands in the door
			strike = e->p_dist < 550.0f && s_diff > 1;
		else if (!strike && hypotf(EDI_DOOR[0] - e->x, EDI_DOOR[1] - e->z) < 500.0f &&
		         fabsf(wrap(e->mark_angle - e->yaw)) < PI * 0.5f)
			ev_flag_set(373, true);
		if (strike) {
			anim_set(e, 8);
			new_blow(e);
			e->slv = 2;
			return;
		}
		edi_turn_path(e, dt);
		edi_move(e, 1400.0f);
		return;
	}
	case 2:
		e->rate = e->speed_mul;
		face(e, p->x, p->z, EDI_TURN, dt);
		edi_swing(e, p);
		if (!e->anim_end)
			return;
		switch (edi_sense(e, p, e->yaw)) {
		case 3: e->slv = 0; return;
		case 2:
			anim_set(e, e->ival <= 0 ? 9 : 6);
			e->slv = e->ival <= 0 ? 3 : 4;
			return;
		}
		break;
	case 4:
		edi_aim_rate(e);
		face(e, p->x, p->z, edi_aim_turn(), dt);
		if (e->anim_end) {
			set_timer(e, 60);
			e->slv = 5;
		}
		return;
	case 5:
		if (path_probe(e, EDI_DOOR[0], EDI_DOOR[1]) < 0.0f)
			break;
		if (reduce_timer(e, ticks) < 1) {
			edi_fire(e, p);
			e->slv = 6;
		}
		return;
	case 3: case 6:
		if (e->slv == 6)
			e->rate = e->speed_mul;
		if (!e->anim_end)
			return;
		break;
	}
	anim_set(e, 3);
	e->slv = 1;
}

static void edi_death(Enemy* e, int ticks)                                     // 9 0x4b0590
{
	reset_damage(e);
	if (e->slv == 0) {
		e->rate = 0.125f;                              // the flinch goes on at an eighth
		set_timer(e, 90);
		e->dead_flag = true;
		e->slv = 1;
	}
	if (reduce_timer(e, ticks) <= 0)
		ev_flag_set(374, true);
}

// 0x4b1930: what goes with the frames of his motions: steps, the quick turns, the rounds he puts in, and how far
// a blow throws him (local z, units a second: from .. to of the strong part, before it and up to `last` the other).
static void edi_frames(Enemy* e, int was_anim, float was, float dt)
{
	static const struct { s8 from, to, last; float in, out; } SHOVE[12] = {
		{ 3, 6, 3, -2250, -1000 }, { 3, 6, 9, 1750, 1250 }, { 0, -1, 7, 0, -750 }, { 0, -1, 7, 0, 750 },
		{ 3, 6, 3, -4000, -1250 }, { 2, 5, 9, 2250, 1000 }, { 0, -1, 7, 0, -1250 }, { 0, -1, 7, 0, 1250 },
		{ 2, 6, 9, -2250, -1000 }, { 3, 6, 11, 2250, 1250 }, { 0, -1, 7, 0, -1250 }, { 0, -1, 7, 0, 750 },
	};
	if (e->anim != was_anim || e->anim_end)
		return;
	float f = frame_in(e);
	was -= EDI_ANIM[e->anim].start;
#define PASSED(n) (was < (n) ? f >= (n) || f < was : f < was && f >= (n))
	if (e->anim == 2 || e->anim == 3) {
		float a = e->anim == 2 ? 7.0f : 8.0f, b = e->anim == 2 ? 19.0f : 20.0f;
		if (PASSED(a) || PASSED(b))
			play_at(e, 18200);                     // 0x4718
	} else if (e->anim == 4 || e->anim == 5) {
		if (f >= 7.0f)
			e->yaw = wrap(e->yaw + (e->anim == 4 ? 4.1887902f : -4.1887902f) * dt);
		if (f >= 16.0f) {                          // by his feet (0x4a7970), measured from lll_edi.anm
			float side = (e->anim == 4 ? -7.5f : 5.5f) * (20.0f - f) * 30.0f * e->rate;
			e->vx = cosf(e->yaw) * side, e->vz = -sinf(e->yaw) * side;
		}
	} else if (e->anim == 9) {
		if (PASSED(8)) {                           // 0x4b0ab0: the empties fall from his hand (bone 31)
			float at[3], c = cosf(e->yaw), s = sinf(e->yaw);
			bone_origin(e, 31, at);
			at[0] += s * 60.0f, at[1] -= 40.0f, at[2] += c * 60.0f;
			shells_eddie(at);
		}
		for (int n = 21; n <= 51; n += 6)
			if (PASSED(n) && e->ival < 6) {
				float pos[3] = { e->x, e->y, e->z };
				e->ival++;
				sfx_play_at(18202, 0.5f, pos);     // 0x471a
			}
	} else if (e->anim >= 10 && e->anim < 22) {
		int k = e->anim - 10;
		float v = f >= SHOVE[k].from && f <= SHOVE[k].to ? SHOVE[k].in : f <= SHOVE[k].last ? SHOVE[k].out : 0.0f;
		edi_move(e, v * e->rate);
	}
#undef PASSED
}

static void edi_update(Enemy* e, const EnPlayer* p, float dt)                  // 0x4b4100
{
	static const float back[5] = { 10, 50, 70, 100, 150 };    // 0x4b0b30: endurance a second
	int ticks = ticks60(dt), was = e->mlv, was_anim = e->anim;
	float f0 = e->frame;
	e->p_dist = hypotf(p->x - e->x, p->z - e->z);
	e->vx = e->vz = 0.0f;
	switch (e->mlv) {
	case EDI_APPROACH: edi_approach(e, p, dt); break;
	case EDI_BACK: edi_back_off(e, p, dt, ticks); break;
	case EDI_COVER: edi_cover(e, p, dt, ticks); break;
	case EDI_PILLAR: edi_pillars(e, p, dt, ticks); break;
	case EDI_PATROL: edi_patrol(e, p, dt, ticks); break;
	case EDI_SHOOT: edi_shoot(e, p, dt, ticks); break;
	case EDI_PUNCH: edi_punch(e, p, dt, ticks); break;
	case EDI_FLINCH: edi_flinch(e); break;
	case EDI_FLEE: edi_flee(e, p, dt, ticks); break;
	case EDI_DEATH: edi_death(e, ticks); break;
	}
	if (was != EDI_FLINCH && was != EDI_DEATH && e->mlv != EDI_FLINCH) {
		float en = e->endurance + back[s_diff] * dt;
		en = en > e->endurance_max ? e->endurance_max : en;
		e->endurance = en > e->hp ? e->hp : en;
	}
	e->speed_mul += dt * 0.5f;                             // +0xc0, from what a hit left of it
	if (e->speed_mul > 1.0f)
		e->speed_mul = 1.0f;
	float adv = anim_step(e, dt);
	edi_frames(e, was_anim, f0, dt);
	move_exec(e, adv, dt);
}

// 0x4b0ed0: health and endurance by round and difficulty, no spread.
static void edi_init(Enemy* e, int status)
{
	static const float hp0[5] = { 100, 1800, 2500, 4000, 5000 }, hp6[5] = { 1000, 4000, 5000, 10000, 12000 };
	static const float en[5] = { 200, 300, 350, 500, 600 };
	e->ctrl = 1;
	set_size(e, 200.0f, 850.0f, true);
	e->type = status == 6 ? 1 : 0;
	e->hp = e->hp_max = (e->type ? hp6 : hp0)[s_diff];
	e->endurance = e->endurance_max = en[s_diff];
	e->ival = e->type ? 6 : 5;                             // rounds in the gun (+0xc4)
	e->ival2 = edi_stamina();
	edi_forget(e);
	e->speed_mul = 1.0f;
	edi_path_start(e);
	edi_go(e, e->type ? EDI_PATROL : EDI_APPROACH);
	anim_set(e, 1);
}


// ---------------------------------------------------------------- Flesh Lip (kind 0x203, chr/ike)
//
// PC en_ike code (EnLOCAL kind 7): control 0x4b9b70, automatic 0x4b9ae0, init 0x4b8700; states
// 0 wait above 0x4b87e0, 1 drop 0x4b89b0, 2 wander 0x4b8ab0, 3 chase 0x4b8e00, 4 face him
// 0x4b9190, 5 swing 0x4b92c0, 6 grab 0x4b9460, 7 kick 0x4b96a0, 8 lift 0x4b7ff0, 9 damage 0x4b97a0, 10 death
// 0x4b9960. EvProgLauraDeceive3rd (0x58b750, stage 22) hangs three of them in the room: two drop
// to their working height (y -1640) at once, the third waits up at -3200 until the others are
// dead (or three minutes) and comes down at the drop point farthest from James. They glide on
// the ceiling rails at {0.5, 0.8, 1.0, 1.2} x 500 x (0.8 + 0.002 x health %); when the last one
// dies flag 210 runs EvProgHospitalBack1st (event 3). EnIKEAnime 0x892ce0 (ike_anim at 0x6de2a8).
static const ScuAnim IKE_ANIM[21] = {
	{ 0, 22, 1, 2048 },      // 0 5601
	{ 0, 22, 1, 2048 },      // 1 5601 hangs, legs swaying
	{ 23, 54, 0, 2048 },     // 2 5602 grabs (attack 60, frames 28..31)
	{ 55, 69, 0, 1024 },     // 3 5603
	{ 87, 110, 1, 2048 },    // 4 5605 holds James (attack 61)
	{ 111, 125, 0, 2048 },   // 5 5606 lets go
	{ 71, 86, 0, 2048 },     // 6 5604
	{ 466, 493, 0, 2048 },   // 7 5619 kicks (attack 62, frames 11..14)
	{ 126, 144, 0, 2048 },   // 8.. flinches (0x4b8360)
	{ 145, 163, 0, 2048 }, { 164, 182, 0, 2048 }, { 183, 201, 0, 2048 }, { 202, 234, 0, 2048 },
	{ 235, 267, 0, 2048 }, { 268, 300, 0, 2048 }, { 301, 333, 0, 2048 }, { 334, 366, 0, 2048 },
	{ 367, 399, 0, 2048 }, { 400, 432, 0, 2048 }, { 433, 465, 0, 2048 },
	{ 494, 516, 0, 2048 },   // 20 5620 collapses
};

static const float IKE_DROP[7][3] = {
	{ -141100, -20400, 1.571f }, { -141100, -19800, 1.571f }, { -140200, -18500, 3.142f },
	{ -139600, -18500, 3.142f }, { -138900, -19600, -1.571f }, { -138900, -20400, -1.571f },
	{ -140000, -21500, 0.0f },
};

static float ike_speed(const Enemy* e)                         // 0x4b8600
{
	static const float t[5] = { 0.5f, 0.8f, 1.0f, 1.2f, 1.5f };
	return (hp_rate(e) * 0.002f + 0.8f) * t[s_diff] * 500.0f;
}

static int ike_others_alive(const Enemy* self)                 // 0x4b8100
{
	int n = 0;
	for (int i = 0; i < ENEMY_MAX; i++) {
		const Enemy* o = &s_en[i];
		if (o != self && o->used && o->kind == EN_KIND_IKE && o->mlv != IKE_DEATH && o->mlv != IKE_WAIT)
			n++;
	}
	return n;
}

static bool ike_other_attacking(const Enemy* self)             // 0x4b8260
{
	for (int i = 0; i < ENEMY_MAX; i++) {
		const Enemy* o = &s_en[i];
		if (o != self && o->used && o->kind == EN_KIND_IKE && (o->mlv == IKE_GRAB || o->mlv == IKE_KICK))
			return true;
	}
	return false;
}

static int ike_flinch_anim(const Enemy* e)                     // 0x4b8360
{
	int b = fabsf(blow_side(e)) <= PI / 2.0f;
	switch (e->last_atk) {
	case 1: case 2: return 8 + b;
	case 4: case 6: return 12 + b;
	case 0xc: case 0xd: case 0xe: case 0xf: case 0x10: case 0x11: case 0x15: case 0x16: return 16 + b;
	default: return 16;
	}
}

// It glides one way and faces another: its heading (path_angle) is its facing plus `ival` quarter turns, so along
// the rails or straight at James (+0xc4).
static int quarter(float a) { return (int)floorf(a / (PI / 2.0f) + 0.5f) & 3; }

static void path_set(Enemy* e, float a)                        // 0x4a6f80
{
	e->path_angle = e->mark_angle = wrap(a);
	e->path_try = e->path_flip = 0;
	e->path_wait = 0.0f;
}

static void ike_turn(Enemy* e, int q, int ticks)
{
	e->ival = q;
	path_set(e, e->yaw + q * PI / 2.0f);
	set_timer(e, ticks);
}

static void ike_glide(Enemy* e, float rate, float dt)
{
	float v = ike_speed(e);
	approach_angle(&e->path_angle, e->mark_angle, rate * dt * 60.0f);
	e->yaw = wrap(e->path_angle - e->ival * PI / 2.0f);
	e->vx = sinf(e->path_angle) * v, e->vz = cosf(e->path_angle) * v;
}

static bool ike_near(const Enemy* self, const EnPlayer* p)     // 0x4b8200: another one within 500 of James
{
	for (int i = 0; i < ENEMY_MAX; i++) {
		const Enemy* o = &s_en[i];
		if (o != self && o->used && o->kind == EN_KIND_IKE && o->mlv != IKE_DEATH && o->mlv != IKE_DAMAGE &&
		    hypotf(o->x - p->x, o->z - p->z) < 500.0f)
			return true;
	}
	return false;
}

static const Enemy* ike_beside(const Enemy* self)              // 0x4b82a0: the nearest other one within 500
{
	const Enemy* best = NULL;
	float bd = 500.0f;
	for (int i = 0; i < ENEMY_MAX; i++) {
		const Enemy* o = &s_en[i];
		float d;
		if (o != self && o->used && o->kind == EN_KIND_IKE && o->mlv != IKE_DEATH &&
		    (d = hypotf(o->x - self->x, o->z - self->z)) < bd)
			bd = d, best = o;
	}
	return best;
}

static bool ike_alone(const Enemy* self)                       // 0x4a6c50: no other enemy, or none within 1000
{
	bool any = false;
	for (int i = 0; i < ENEMY_MAX; i++) {
		const Enemy* o = &s_en[i];
		if (o == self || !o->used || o->dead_flag)
			continue;
		any = true;
		if (hypotf(hypotf(o->x - self->x, o->z - self->z), o->y - self->y) <= 1000.0f)
			return false;
	}
	return any;
}

// One that died in its way, near (0x4b8e00: the chase stops short of it).
static bool ike_body_ahead(const Enemy* e, const EnPlayer* p)
{
	float vx = p->x - e->x, vz = p->z - e->z, l2 = vx * vx + vz * vz;
	for (int i = 0; i < ENEMY_MAX && l2 > 1.0f; i++) {
		const Enemy* o = &s_en[i];
		if (o == e || !o->used || o->kind != EN_KIND_IKE || o->hp > 0.0f)
			continue;
		float t = ((o->x - e->x) * vx + (o->z - e->z) * vz) / l2;
		if (t > 0.0f && t < 1.0f && hypotf(e->x + vx * t - o->x, e->z + vz * t - o->z) < o->size)
			return true;
	}
	return false;
}

// 0x4b84e0: 2 it has James (within 50: it hangs over him), 3 it kicks at him past what stands in its way (normal and
// up, within 1000 and 10 degrees), 1 he is within 2500, 0 not. One of them grabs or kicks at a time.
static int ike_can_attack(const Enemy* e, const EnPlayer* p)
{
	bool may = !p->maria && !combat_busy() && p->alive && !ike_other_attacking(e);
	if (e->p_dist < 50.0f && may)
		return 2;
	if (e->p_dist > 2500.0f)
		return 0;
	if (s_diff > 1 && may && e->p_dist < 1000.0f && path_probe(e, p->x, p->z) > 0.0f &&
	    fabsf(wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw)) < 0.174533f)
		return 3;
	return 1;
}

// 0x4b8690: a creak every 60 ticks, 0x4850..0x4855, never the same twice running.
static void ike_creak(Enemy* e, float dt)
{
	e->sound_wait -= dt * 60.0f;
	if (e->sound_wait >= 1.0f)
		return;
	int n;
	do n = (int)(rnd() * 5.99f); while (n == e->ival3);
	e->sound_wait = 60.0f;
	e->ival3 = n;
	play_at(e, 18512 + n);
}

static void ike_wander(Enemy* e, const EnPlayer* p, float dt)  // 2 0x4b8ab0
{
	int ticks = (int)(dt * 60.0f + 0.5f);
	if (e->slv == 0) {
		anim_set(e, 1);
		set_timer(e, 0);
		e->slv = 1;
	}
	// alone in the middle of the room, now and then, it swings
	if (rnd() < 0.003f * pc_frames(dt) && e->x > -140200.0f && e->x < -139800.0f && e->z > -20600.0f && e->z < -19400.0f &&
	    ike_alone(e)) {
		go_raw(e, IKE_SWING);
		return;
	}
	const Enemy* o = ike_beside(e);
	if (o)                                         // off, away from the other
		ike_turn(e, quarter(wrap(dir_to(o->x, o->z, e->x, e->z) - e->yaw)), 15);
	bool blocked = steer(e, e->x + sinf(e->path_angle) * 1000.0f, e->z + cosf(e->path_angle) * 1000.0f);
	if (e->timer == 0) {
		float a = wrap(e->mark_angle - e->path_angle);
		if (blocked && fabsf(a) > PI / 4.0f)
			ike_turn(e, (quarter(a) + e->ival) & 3, 15);
	} else {
		reduce_timer(e, ticks);
	}
	ike_glide(e, 0.0087266f, dt);
	bool may = !p->maria && !combat_busy() && p->alive && !ike_other_attacking(e);    // 0x4b8480
	if (e->p_dist < 50.0f && may)
		go_raw(e, IKE_GRAB);
	else if ((e->p_dist <= 1000.0f && !ike_near(e, p)) || (s_diff > 1 && ike_others_alive(e) == 0))
		go_raw(e, IKE_CHASE);
	kept_before(e, p, dt);
	ike_creak(e, dt);
}

static void ike_chase(Enemy* e, const EnPlayer* p, float dt)   // 3 0x4b8e00
{
	float a = wrap(dir_to(e->x, e->z, p->x, p->z) - e->yaw);
	if (e->slv == 0) {
		anim_set(e, 1);
		ike_turn(e, quarter(a), 0);
		e->clock = 0.0f;
		e->slv = 1;
	}
	if (e->timer == 0) {
		if (fabsf(a) < 0.872665f) {
			if (e->ival != 0)
				ike_turn(e, 0, 30);
		} else if (fabsf(wrap(a - e->ival * PI / 2.0f)) > PI / 4.0f) {
			ike_turn(e, quarter(a), 30);
		}
	} else {
		reduce_timer(e, (int)(dt * 60.0f + 0.5f));
	}
	steer(e, p->x, p->z);
	if (e->p_dist < 2000.0f && ike_body_ahead(e, p)) {
		go_raw(e, IKE_FACE);
		return;
	}
	if (hypotf(e->p_dist, e->y - p->y) < 2500.0f && (e->clock += dt) > 5.0f - s_diff) {
		go_raw(e, IKE_FACE);
		return;
	}
	ike_glide(e, 0.0174533f, dt);
	int c = ike_can_attack(e, p);
	if (c == 3)
		go_raw(e, IKE_KICK);
	else if (c == 2)
		go_raw(e, IKE_GRAB);
	else if (!(c && !ike_near(e, p)) && !(s_diff > 1 && ike_others_alive(e) == 0))
		go_raw(e, IKE_WANDER);
	kept_before(e, p, dt);
	ike_creak(e, dt);
}

static void ike_face(Enemy* e, const EnPlayer* p, float dt)    // 4 0x4b9190: stays 500 from James, then kicks
{
	if (e->slv == 0) {
		anim_set(e, 1);
		path_set(e, e->yaw);
		set_timer(e, 180);
		e->ival = 0;
		e->slv = 1;
	}
	e->mark_angle = dir_to(e->x, e->z, p->x, p->z);
	approach_angle(&e->path_angle, e->mark_angle, 0.0174533f * dt * 60.0f);
	e->yaw = e->path_angle;
	edi_move(e, e->p_dist - 500.0f);
	int c = ike_can_attack(e, p);
	if (c == 3)
		go_raw(e, IKE_KICK);
	else if (c == 2)
		go_raw(e, IKE_GRAB);
	else if (e->p_dist > 1000.0f)
		go_raw(e, IKE_WANDER);
	else if (reduce_timer(e, (int)(dt * 60.0f + 0.5f)) <= 0)
		go_raw(e, IKE_KICK);
	kept_before(e, p, dt);
	ike_creak(e, dt);
}

static void ike_swing(Enemy* e, const EnPlayer* p, float dt)   // 5 0x4b92c0: 10 degrees, 40 back, 40 and 10 again
{
	if (e->slv == 0) {
		anim_set(e, 1);
		path_set(e, e->yaw);
		e->ival = rnd() < 0.5f;
		e->aux3 = 0.0f;
		e->slv = 1;
	}
	int step = e->slv;
	float t = e->aux3 += PI * dt, a;
	if (step == 1 || step == 4) {
		a = sinf(fminf(t, PI / 2.0f) * 2.0f) * 0.174533f;
		if (t > PI / 2.0f) {
			e->aux3 -= PI / 2.0f;
			if (step == 4) {
				go_raw(e, IKE_WANDER);
				a = 0.0f;
			} else {
				e->slv = 2;
				play_at(e, 18508 + (int)(rnd() * 3.99f));   // 0x484c
			}
		}
	} else {
		a = sinf(fminf(t, PI)) * 0.698132f;
		if (t > PI) {
			e->aux3 -= PI;
			if (++e->slv == 3)
				play_at(e, 18508 + (int)(rnd() * 3.99f));
		}
	}
	e->aux2 = e->ival ^ !(step & 1) ? -a : a;
	kept_before(e, p, dt);
}

static void ike_grab(Enemy* e, const EnPlayer* p, float dt)    // 6 0x4b9460
{
	static const float meter[5] = { 0.4f, 0.4f, 0.8f, 1.6f, 1.6f };
	switch (e->slv) {
	case 0:
		kept_before(e, p, dt);
		anim_set(e, 2);
		set_size(e, 150.0f, 625.0f, true);
		e->attacking = true;
		new_blow(e);
		e->slv = 1;
		break;
	case 1: {
		kept_before(e, p, dt);
		float f = frame_in(e);
		// the legs close round him from above (the PC tests the limbs themselves): any side, 330 off at the most
		if (f >= 28.0f && f <= 31.99f && swing_hit(e, p, 60, 7.0f, 200.0f, PI + 0.1f))
			grab_james(e, meter[s_diff]);
		if (e->anim_end) {
			e->ival2 = 0;
			anim_cut_to(e, e->attack_hit ? 3 : 6);
			e->slv = e->attack_hit ? 2 : 4;
		}
		break;
	}
	case 2:
		if (e->anim_end) {
			anim_cut_to(e, 4);
			set_timer(e, 120);
			e->slv = 3;
		}
		break;
	case 3:
		// the hold killed him (DAT_01fbad17 3): it carries him off (state 8)
		if (combat_dying()) {
			e->aux[0] = p->x - e->x, e->aux[1] = p->y - e->y, e->aux[2] = p->z - e->z;
			go_raw(e, IKE_LIFT);
			break;
		}
		combat_hold_damage(0.2f, dt);          // attack 61
		if (reduce_timer(e, (int)(dt * 60.0f + 0.5f)) <= 0) {
			play_at(e, 18504 + (int)(rnd() * 1.99f));   // 0x4848: the gasp
			set_timer(e, 120);
		}
		if (!combat_held()) {
			anim_set(e, 5);
			e->slv = 4;
		}
		break;
	case 4:
		if (e->anim_end) {
			e->attacking = false;
			set_size(e, 150.0f, 710.0f, true);
			go_raw(e, IKE_WANDER);
		}
		break;
	}
	ike_creak(e, dt);
}

static void ike_damage(Enemy* e, const EnPlayer* p, float dt)  // 9 0x4b97a0
{
	if (e->slv == 0) {
		e->aux2 = 0.0f;
		if (e->last_atk == 0x11) {             // heavy swings wear off, and from the fifth on it stands them:
			e->damage /= ++e->ival2;           // it backs off and kicks
			if (e->ival2 > 4) {
				if (e->ival2 > 7)
					e->ival2 = 0;
				reduce_hp(e);
				if (!is_dead(e)) {
					reset_damage(e);
					go_raw(e, IKE_FACE);
					return;
				}
			}
		} else {
			e->ival2 = 0;
			if (e->last_atk == 0xe)
				e->damage *= 2.0f;
		}
		reduce_hp(e);
		if (sprayed(e)) {                      // the spray kills
			e->hp = 0.0f;
			go_raw(e, IKE_DEATH);
			return;
		}
		anim_set(e, ike_flinch_anim(e));
		set_hitback(e);
		e->hb *= 0.5f;
		set_size(e, 150.0f, 500.0f, true);
		e->slv = 1;
	}
	if (check_damage(e)) {
		reduce_hp(e);
		set_hitback(e);
		e->hb *= 0.5f;
	}
	if (e->anim_end) {
		e->y = -1640.0f;
		set_size(e, 150.0f, 710.0f, true);
		go_raw(e, is_dead(e) ? IKE_DEATH : IKE_CHASE);
	}
	kept_before(e, p, dt);
}

static void ike_death(Enemy* e, float dt)                      // 10 0x4b9960
{
	reset_damage(e);
	if (e->slv == 0) {
		anim_set(e, 1);
		e->dead_flag = true;
		mark_killed(e);
		path_set(e, e->yaw + e->ival * PI / 2.0f);
		set_size(e, 150.0f, 100.0f, true);
		e->slv = ike_others_alive(e) == 0 ? 2 : 1;
		for (int i = 0; i < ENEMY_MAX; i++)
			if (&s_en[i] != e && s_en[i].used && s_en[i].kind == EN_KIND_IKE && s_en[i].mlv == IKE_WAIT)
				e->slv = 1;
	}
	if (e->slv < 3) {
		// it glides on out of the middle of the room and hangs limp there
		if (e->x < -140500.0f || e->x > -139300.0f || e->z < -20500.0f || e->z > -19300.0f) {
			anim_set(e, 20);
			e->slv += 2;
			return;
		}
		float v = ike_speed(e);
		e->vx = sinf(e->path_angle) * v, e->vz = cosf(e->path_angle) * v;
	}
	if (e->slv == 4 && e->anim_end) {
		set_timer(e, 10);
		e->slv = 6;
	} else if (e->slv == 6 && reduce_timer(e, (int)(dt * 60.0f + 0.5f)) <= 0) {
		ev_flag_set(210, true);
		e->slv = 7;
	}
}

static void ike_update(Enemy* e, const EnPlayer* p, float dt)
{
	int ticks = (int)(dt * 60.0f + 0.5f);
	e->p_dist = hypotf(p->x - e->x, p->z - e->z);
	e->vx = e->vz = 0.0f;
	if (e->mlv >= IKE_WANDER && e->mlv <= IKE_KICK && check_damage(e)) {
		if (e->mlv == IKE_GRAB && combat_held()) reset_damage(e);   // no hits while it holds James
		else {
			e->attacking = false;
			go_raw(e, IKE_DAMAGE);
		}
	}
	switch (e->mlv) {
	case IKE_WAIT:                                         // 0 0x4b87e0
		reset_damage(e);
		if (e->slv == 0) { set_timer(e, 0x2a30); e->slv = 1; }
		else if (ike_others_alive(e) == 0 || reduce_timer(e, ticks) <= 0) {
			// comes down at the drop point farthest from James, of those before the first that has another
			// one within 1000
			int best = ike_others_alive(e);
			float bd = 0.0f;
			for (int k = 0; k < 7; k++) {
				bool taken = false;
				for (int i = 0; i < ENEMY_MAX; i++)
					if (&s_en[i] != e && s_en[i].used && s_en[i].kind == EN_KIND_IKE &&
					    hypotf(IKE_DROP[k][0] - s_en[i].x, IKE_DROP[k][1] - s_en[i].z) < 1000.0f)
						taken = true;
				if (taken)
					break;
				float d = hypotf(IKE_DROP[k][0] - p->x, IKE_DROP[k][1] - p->z);
				if (d > bd) bd = d, best = k;
			}
			e->x = IKE_DROP[best][0], e->z = IKE_DROP[best][1], e->yaw = IKE_DROP[best][2];
			e->y = -3000.0f;
			go_raw(e, IKE_DROP_DOWN);
		}
		break;
	case IKE_DROP_DOWN:                                    // 1 0x4b89b0
		reset_damage(e);
		if (e->slv == 0) {
			if (e->y >= -1640.0f) { go_raw(e, IKE_WANDER); path_set(e, e->yaw); break; }
			anim_set(e, 1);
			e->slv = 1;
		}
		if (e->slv == 2) {
			edi_move(e, ike_speed(e));
			if (reduce_timer(e, ticks) <= 0) go_raw(e, IKE_WANDER);
		} else if (e->y >= -1640.0f) {
			e->y = -1640.0f;
			set_timer(e, 60);
			path_set(e, e->yaw);
			e->slv = 2;
		} else {
			e->y += 250.0f * dt;
		}
		ike_creak(e, dt);
		break;
	case IKE_WANDER: ike_wander(e, p, dt); break;
	case IKE_CHASE: ike_chase(e, p, dt); break;
	case IKE_FACE: ike_face(e, p, dt); break;
	case IKE_SWING: ike_swing(e, p, dt); break;
	case IKE_GRAB: ike_grab(e, p, dt); break;
	case IKE_LIFT:
		// 0x4b7ff0: it turns square to the room (yaw 0 or pi, whichever is nearer, 0.5 degrees a
		// tick), slides along the rail to z -21450 at 500 a second (through the wall, flag 8 from
		// z -21300) and then rises at 500 until it
		// is above y -4000, where the game is over; James' body hangs from it all the way. The PC
		// also takes the weight of the other Flesh Lips (byte 5 of every kind 7 cleared).
		reset_damage(e);
		if (e->slv == 0) { e->mark_angle = fabsf(e->yaw) >= PI / 2.0f ? PI : 0.0f; e->slv = 1; }
		approach_angle(&e->yaw, e->mark_angle, 0.0087266f * dt * 60.0f);
		if (e->slv == 1) {
			e->z -= 500.0f * dt;
			if (e->z < -21450.0f) { e->z = -21500.0f; e->slv = 2; }
		} else if (e->slv == 2) {
			e->y -= 500.0f * dt;
			if (e->y < -4000.0f) e->slv = 3;
		}
		combat_carry_james(e->slv < 3, e->x + e->aux[0], e->y + e->aux[1], e->z + e->aux[2]);
		break;
	case IKE_KICK:                                         // 7 0x4b96a0
		if (e->slv == 0) {
			anim_set(e, 7);
			set_size(e, 150.0f, 625.0f, true);
			e->attacking = true;
			new_blow(e);
			e->slv = 1;
		}
		{
			float f = frame_in(e);
			if (f >= 11.0f && f <= 14.99f) swing_hit(e, p, 62, 17.0f, 250.0f + 300.0f, 0.9f);
		}
		if (e->anim_end) {
			e->attacking = false;
			set_size(e, 150.0f, 710.0f, true);
			e->ival2 = 0;
			go_raw(e, IKE_WANDER);
		}
		kept_before(e, p, dt);
		ike_creak(e, dt);
		break;
	case IKE_DAMAGE: ike_damage(e, p, dt); break;
	case IKE_DEATH: ike_death(e, dt); break;
	}
	if (e->mlv == IKE_WAIT)
		return;
	anim_step(e, dt);
	if (e->mlv == IKE_LIFT)                // the lift ignores the walls (the PC sets flag 8 past z -21300)
		return;
	// it glides along the ceiling rails: walls only, no floor to follow
	float nx = e->x + e->vx * dt, nz = e->z + e->vz * dt;
	if (e->hb != 0.0f) {                   // the push of a blow, as in move_exec
		float left = e->hb * powf(0.5f, pc_frames(dt));
		nx += e->hbx * (e->hb - left), nz += e->hbz * (e->hb - left);
		e->hb = left < 1.0f ? 0.0f : left;
	}
	if (s_col && e->mlv != IKE_DROP_DOWN) col_push(s_col, &nx, &nz, 0.0f, 2000.0f, e->size);
	e->x = nx, e->z = nz;
}

// 0x4b8700: health {500, 2000, 3000, 5000}, no spread (0x4a5b50); the one hung above -2140 waits.
static void ike_init(Enemy* e, int status)
{
	static const float hp[5] = { 500, 2000, 3000, 5000, 8000 };
	(void)status;
	e->ctrl = 1;
	e->path_angle = e->mark_angle = e->yaw;
	set_size(e, 150.0f, 710.0f, true);
	set_hp(e, hp[s_diff], hp[s_diff]);
	anim_set(e, 1);
	e->mlv = e->y < -2140.0f ? IKE_WAIT : IKE_DROP_DOWN;
}

// Enemies the stage programs create (FUN_0048fd40 / CharaCreate after their demos) while the story
// flags say they are there; removed again when the flags move on (CharaRemove / CharaDelete).
typedef struct { s8 stage; s16 on, off; u8 model, status; float x, y, z, yaw; s16 list_id; } Script;
static const Script SCRIPTS[] = {
	// EvProgFirstMonsterStart 0x59da20: after the scene the tunnel's Enemy_List figure (id 4) is made
	// again with status 16 (0x48fd40); its death marks id 4 killed and sets flag 41
	{ 5, 518, 43, MDL_SCU, 16, 47239.109f, 0.0f, 51215.223f, -2.7488914f, 4 },
	{ 12, 143, 146, MDL_RED, 6, 99846.148f, -2202.74f, -100531.953f, -1.374f },     // EvProgApartBoss 0x596220
	{ 21, 201, 203, MDL_RED, 15, 18800.0f, 0.0f, -23600.0f, -1.5707964f },         // EvProgTriheadEntry 0x58cea0
	{ 22, 521, 210, MDL_IKE, 0, -140000.0f, -1650.0f, -19450.0f, 3.142f },          // EvProgLauraDeceive3rd 0x58b750
	{ 22, 521, 210, MDL_IKE, 0, -140500.0f, -1600.0f, -21400.0f, 0.0f },
	{ 22, 521, 210, MDL_IKE, 0, -139600.0f, -3200.0f, -20400.0f, 0.0f },
	{ 27, 243, 248, MDL_ONI, 15, 19600.0f, 0.0f, -260400.0f, -1.5707964f },        // EvProgChaseInHospital1st 0x587db0
	{ 35, 333, 334, MDL_PAP, 6, 20191.404f, 0.0f, 61010.0f, -0.785398f },          // EvProgAngelaAttackPapa 0x580e30
	{ 44, 2241, 483, MDL_ONI, 6, -21322.65f, -25.0f, 22699.85f, 2.7489f },          // EvProgTriheadBattle 0x576050
	{ 44, 2241, 483, MDL_ONI, 6, -18625.65f, -25.0f, 22746.05f, -2.7489f },
	{ 37, 375, 373, MDL_EDI, 0, 99969.0f, 0.0f, -99538.1f, 1.676f },               // EvProgEddieMurderer1st 0x57ef10
	{ 37, 377, 378, MDL_EDI, 6, 140025.45f, 0.0f, -101195.55f, 2.742f },           // EvProgEddieMurderer3rd 0x57f150
	{ 48, 505, 506, MDL_BOS, 0, 57098.6f, -16920.7f, 57825.5f, 0.0f },             // EvProgMaryBeforeBattle
	{ 49, 505, 506, MDL_BOS, 0, 57098.6f, -16920.7f, 57825.5f, 0.0f },
	{ 50, 505, 506, MDL_BOS, 0, 57098.6f, -16920.7f, 57825.5f, 0.0f },
	{ 51, 505, 506, MDL_BOS, 0, 57098.6f, -16920.7f, 57825.5f, 0.0f },
	{ 48, 507, 508, MDL_BOS, 13, 57098.6f, -16005.0f, 57825.5f, 0.0f },            // EvProgMaryFall
	{ 49, 507, 508, MDL_BOS, 13, 57098.6f, -16005.0f, 57825.5f, 0.0f },
	{ 50, 507, 508, MDL_BOS, 13, 57098.6f, -16005.0f, 57825.5f, 0.0f },
	{ 51, 507, 508, MDL_BOS, 13, 57098.6f, -16005.0f, 57825.5f, 0.0f },
};
#define SCRIPT_ID(i) (-2 - (i))

// A scripted enemy that stands for an Enemy_List row and is still lying there dead.
static bool e_dying_present(int id)
{
	for (int k = 0; k < ENEMY_MAX; k++)
		if (s_en[k].used && s_en[k].list_id == id)
			return true;
	return false;
}

// The row is replaced by a scripted enemy once that one's flag is set (the PC deletes the row's
// character and creates it again, e.g. 0x53a350 + 0x48fd40 in EvProgFirstMonsterStart).
static bool script_replaces(int stage, int id)
{
	for (u32 i = 0; i < sizeof SCRIPTS / sizeof SCRIPTS[0]; i++)
		if (SCRIPTS[i].list_id == id && SCRIPTS[i].stage == stage && ev_flag(SCRIPTS[i].on))
			return true;
	return false;
}

static void script_spawn(void)
{
	int first_oni = -1;
	for (u32 i = 0; i < sizeof SCRIPTS / sizeof SCRIPTS[0]; i++) {
		const Script* c = &SCRIPTS[i];
		int sid = c->list_id ? c->list_id : SCRIPT_ID((int)i);
		bool want = s_stage == c->stage && ev_flag(c->on) && !ev_flag(c->off) &&
		            !(c->list_id && (s_killed[sid >> 5] >> (sid & 31) & 1) && !e_dying_present(sid));
		int have = -1, free_slot = -1;
		for (int k = 0; k < ENEMY_MAX; k++) {
			if (s_en[k].used && s_en[k].list_id == sid && (c->list_id == 0 || s_en[k].status == c->status)) have = k;
			if (!s_en[k].used && free_slot < 0) free_slot = k;
		}
		if (want && c->list_id)
			for (int k = 0; k < ENEMY_MAX; k++)
				if (s_en[k].used && s_en[k].list_id == sid && k != have)
					s_en[k].used = false;      // the row's own character goes (0x53a350)
		if (have >= 0) {
			if (!want) s_en[have].used = false;
			else if (s_en[have].kind == EN_KIND_ONI && s_en[have].type == 2) {
				// the hotel pair know each other (+0xb0); the second takes the other suicide spot
				if (first_oni < 0) first_oni = have;
				else {
					s_en[have].ival2 = first_oni, s_en[first_oni].ival2 = have;
					s_en[have].amb_n = 1;
				}
			}
			continue;
		}
		float fy;
		// (a Flesh Lip hangs up to 3200 above its floor: the third of EvProgLauraDeceive3rd 0x58b750)
		if (!want || free_slot < 0 || !s_col || !col_floor(s_col, c->x, c->z, c->y, c->model == MDL_IKE ? 6000.0f : 3000.0f, &fy) || !load_model(c->model))
			continue;
		Enemy* e = &s_en[free_slot];
		memset(e, 0, sizeof *e);
		e->used = true;
		e->kind = model_kind(c->model);
		e->model = c->model;
		e->list_id = sid;                 // scripted: never in the killed bits, unless it stands for a list row
		e->status = c->status;
		e->x = c->x, e->y = c->model == MDL_IKE ? c->y : fy, e->z = c->z;   // Flesh Lips hang
		e->yaw = c->yaw;
		e->amb = -1;
		kind_init(e, c->status);
	}
}

// ---------------------------------------------------------------- spawning

// Enemy_List condition (0x48f5b0): bits 0..2 skip the enemy on easy / normal / hard; bits 6..15
// pick a story test on game flags (0x1f7d5e0 + n/8) or other state.
static bool condition_ok(int cond)
{
	if ((s_diff <= 1 && (cond & 1)) || (s_diff == 2 && (cond & 2)) || (s_diff == 3 && (cond & 4)))
		return false;
	switch (cond & 0xffc0) {
	case 0x000: return true;
	case 0x080: return ev_flag(67);
	case 0x100: return ev_flag(91);
	case 0x140: return ev_flag(146);
	case 0x180: return ev_flag(68) && !ev_flag(70);
	case 0x1c0: return !ev_flag(68) || ev_flag(70);
	case 0x200: return !(ev_flag(68) && !ev_flag(70)) && ev_have_item(18);
	case 0x380: return ev_flag(251) && !ev_flag(619);    // the town after the hospital (xoo nurses)
	case 0x3c0: return !ev_flag(482);
	case 0x040: return ev_flag(43) && !ev_flag(251);
	case 0x0c0: return ev_flag(483);                     // the hotel Pyramid Heads' bodies
	case 0x240: return ev_flag(335);                     // the Abstract Daddy's body
	case 0x280: return ev_flag(365) && s_px >= 58600.0f;    // 0x6a9d74
	case 0x580: return s_px >= -24600.0f;                   // 0x6a9d70
	case 0x2c0: return !ev_flag(329) || ev_flag(330);
	case 0x300: return ev_flag(154) && !ev_flag(251);
	case 0x340: return !ev_have_item(55);                // not while the dry cell is held (0x1f7d3e4 bit 23)
	case 0x400: return ev_flag(154) && (!ev_flag(156) || ev_flag(157)) && !ev_flag(162);
	case 0x440: return ev_flag(154) && !ev_flag(162);
	case 0x480: return !ev_flag(99) && !ev_flag(101);
	case 0x4c0: return ev_flag(395);
	case 0x500: return ev_flag(413);
	case 0x540: return ev_flag(446);
	case 0x5c0: return ev_flag(711);
	case 0x600: return ev_flag(720);
	default: return true;
	}
}

static bool s_load_now;            // room entry, behind the fade: a model loads at once
static bool s_spawn_again;         // a spawn waited for its model's files: spawn_list again

static void want_model(int m, void (*want)(const char* path))
{
	const char* file = MODEL_FILE[m] ? MODEL_FILE[m] : MODEL_NAME[m];
	char path[128];
	snprintf(path, sizeof path, "%s/chr/%s/%s.s3c", s_pack, MODEL_NAME[m], file);
	want(path);                     // the reader thread adds its textures
	snprintf(path, sizeof path, "%s/chr/%s/%s.kg1", s_pack, MODEL_NAME[m], file);
	want(path);
	if (m != MDL_TY2 && m != MDL_TY3) {
		snprintf(path, sizeof path, "%s/chr/%s/%s.s3a", s_pack, MODEL_NAME[m], file);
		want(path);
	}
}

// During play (a kind that comes in with a streamed tile) the reader thread brings a model's files
// first and the spawn waits for them, so no frame waits for the memory card. True when load_model may
// read now: at a room entry, without the reader thread, or when it has no free slot.
static bool model_files_ready(int m)
{
	if (s_load_now)
		return true;
	const char* file = MODEL_FILE[m] ? MODEL_FILE[m] : MODEL_NAME[m];
	char path[128];
	snprintf(path, sizeof path, "%s/chr/%s/%s.s3c", s_pack, MODEL_NAME[m], file);
	int st = stream_file_state(path);
	if (st == -2)
		return true;
	if (st == -1) {
		want_model(m, stream_want_file);
		if (stream_file_state(path) == -1)
			return true;                // the reader's list is full: read it here
	} else if (st == 1 && !stream_files_busy()) {
		return true;                    // in, with its textures
	}
	s_spawn_again = true;
	return false;
}

// Loads a kind's model and animation the first time it is needed (kept until enemy_exit).
static bool load_model(int m)
{
	if (s_mdl[m].tried)
		return s_mdl[m].loaded;
	if (!model_files_ready(m))
		return false;
	s_mdl[m].tried = true;
	const char* name = MODEL_NAME[m];
	const char* file = MODEL_FILE[m] ? MODEL_FILE[m] : name;
	Character* c = &s_mdl[m].chr;
	Anim* a = &s_mdl[m].anim;
	char dir[96], err[128], path[128];
	snprintf(dir, sizeof dir, "%s/chr/%s", s_pack, name);
	if (!chr_load(c, dir, file, err, sizeof err))
		return false;
	snprintf(path, sizeof path, "%s/%s.s3a", dir, file);
	if (m == MDL_TY2 || m == MDL_TY3) {
		memset(a, 0, sizeof *a);        // a still prop: drawn in its bind pose
	} else if (!anim_load(a, path) || a->bones != c->n_bones) {
		chr_free(c);
		return false;
	}
	s_mdl[m].loaded = true;
	if (!s_load_now)
		perf_event("enemy", "%s set up during play", MODEL_NAME[m]);
	return true;
}

// 0x4c46c0 enSCUInitData
static void scu_init(Enemy* e, int status)
{
	static const float vitality[5] = { 400, 400, 700, 1500, 9999 };
	static const float endurance[5] = { 10, 190, 285, 380, 450 };
	e->ctrl = 1;
	e->mlv = SCU_WANDER;
	e->slv = 0;
	e->path_angle = e->mark_angle = e->yaw;
	e->type = glb_set() ? 6 : 3;      // 0x4a5860: the buildings can ambush, elsewhere it stays near home
	e->amb = -1;
	size_upright(e, true);
	anim_set(e, A_WALK);
	e->stx = e->x, e->stz = e->z;
	float scale = 1.0f;
	switch (status) {
	case 1: scale = 1.2f; break;
	case 2: scale = 0.5f; break;
	case 3: case 4:
		if (status == 4) e->type = 0xff;
		e->mlv = SCU_DOWN;
		anim_set(e, A_LIE);
		size_lying(e, true);
		scale = 0.3f;
		break;
	case 5:
		e->mlv = SCU_DYING;
		e->hp = 0.0f;
		anim_set(e, A_LIE + e->lie);
		size_lying(e, true);
		return;
	case 13: case 14:                  // 0x4c46c0: bodies placed dead, in their own poses
		e->mlv = SCU_DYING;
		e->slv = 1;
		e->hp = 0.0f;
		e->dead_flag = true;
		anim_set(e, status == 13 ? 0x1e : 0x20);
		e->frame = SCU_ANIM[e->anim].end;
		size_lying(e, true);
		return;
	case 6: e->type &= ~2; break;
	case 7: e->type |= 0x10; e->mlv = SCU_CRAWL; break;
	case 8: e->type |= 0x18; e->mlv = SCU_WAITCAR; anim_set(e, A_LIE); size_lying(e, true); break;
	case 0x12: e->type |= 0x20; e->type |= 0x10; e->mlv = SCU_CRAWL; break;
	case 15:
		// 0x4c48f4: under event control (the first monster in the tunnel before its scene), the
		// event loop motion, health 1
		e->ctrl = 4;
		anim_set(e, 31);
		set_hp(e, 1.0f, 1.0f);
		return;
	case 16: e->type = 0x40; scale = 0.8f; break;       // 0x4c4944: dies the first time it is knocked down
	case 17: e->type = 0x41; e->ctrl = 4; return;        // 0x4c4950
	default: break;
	}
	set_hp(e, scale * vitality[s_diff], scale * endurance[s_diff]);
	e->life = rnd() * 10.0f + 3.0f;
}

void enemy_set_difficulty(int level) { s_diff = level < 0 ? 0 : level > 4 ? 4 : level; }
int enemy_difficulty(void) { return s_diff; }

float enemy_nearest(float x, float z)
{
	float best = 1e9f;
	for (int i = 0; i < ENEMY_MAX; i++) {
		const Enemy* e = &s_en[i];
		if (enemy_alive(e) && e->kind != EN_KIND_RED) {
			float d = hypotf(e->x - x, e->z - z);
			if (d < best) best = d;
		}
	}
	return best;
}

// 0x5803c0: the Enemy_List rows id..id + n - 1 are not dead any more, and those present go, to come again
void enemy_revive(int id, int n)
{
	for (int k = id; k < id + n && k < MAX_LIST; k++) {
		s_killed[k >> 5] &= ~(1u << (k & 31));
		s_regen[k] = 0;
		for (int i = 0; i < ENEMY_MAX; i++)
			if (s_en[i].used && s_en[i].list_id == k)
				s_en[i].used = false;
	}
}

// 0x515690's test: an active enemy (0x2xx, +0x148 & 0x400, not dead) within range of James across the floor.
// Stand-in: every live one counts as active, but the creepers' nests and Pyramid Head behind the bars (stage 7).
bool enemy_near(float range)
{
	for (int i = 0; i < ENEMY_MAX; i++) {
		const Enemy* e = &s_en[i];
		if (enemy_alive(e) && e->model != MDL_TY2 && e->model != MDL_TY3 && !(e->kind == EN_KIND_RED && s_stage == 7) &&
		    (e->x - s_px) * (e->x - s_px) + (e->z - s_pz) * (e->z - s_pz) < range * range)
			return true;
	}
	return false;
}

void enemy_james_at(float x, float z) { s_px = x, s_pz = z; }

void enemy_init(const char* pack)
{
	snprintf(s_pack, sizeof s_pack, "%s", pack);
	maria_init(pack);
	char path[128];
	// debug.txt "action <0..3>": the action level (beginner, easy, normal, hard) until the options
	// menu exists
	snprintf(path, sizeof path, "%s/debug.txt", pack);
	FILE* d = sys_open(path, "r");
	if (d) {
		char line[128];
		int v;
		int kind, x, z, deg, st;
		while (fgets(line, sizeof line, d)) {
			if (sscanf(line, "action %d", &v) == 1)
				enemy_set_difficulty(v);
			if (sscanf(line, "enemylog %d", &v) == 1 && v && !s_log) {
				char lp[96];
				snprintf(lp, sizeof lp, "%s/enemylog.txt", pack);
				s_log = sys_open(lp, "w");
			}
			// "enemy <kind hex> <x> <z> <yaw degrees> [status [y]]": an extra enemy in whatever room
			// has a floor there (testing; y places a wall or ceiling creeper)
			st = 0;
			int dy = 0;
			if (sscanf(line, "enemy %x %d %d %d %d %d", &kind, &x, &z, &deg, &st, &dy) >= 4 && s_ndebug < 4) {
				EnListEntry* l = &s_debug[s_ndebug++];
				l->stage = -1, l->kind = kind, l->id = -1, l->x = x, l->y = dy, l->z = z;
				l->rot = (int)(deg * 3.14159265f / 180.0f * 4096.0f), l->status = st, l->cond = 0;
			}
		}
		fclose(d);
	}
	snprintf(path, sizeof path, "%s/events/enemies.txt", pack);
	FILE* f = sys_open(path, "r");
	s_nlist = 0;
	if (!f)
		return;
	int st, kind, id, x, y, z, rot, status, cond;
	while (s_nlist < MAX_LIST &&
	       fscanf(f, "%d %x %d %d %d %d %d %d %x", &st, &kind, &id, &x, &y, &z, &rot, &status, &cond) == 9) {
		EnListEntry* l = &s_list[s_nlist++];
		l->stage = st, l->kind = kind, l->id = id, l->x = x, l->y = y, l->z = z;
		l->rot = rot, l->status = status, l->cond = cond;
	}
	fclose(f);
}

void enemy_exit(void)
{
	enemy_clear();
	maria_exit();
	if (s_moth_ok)
		chr_free(&s_moth_chr);
	s_moths.on = s_rm.on = false;
	s_moth_ok = s_moth_tried = false;
	s_moths.on = false;
	for (int m = 0; m < MDL_COUNT; m++) {
		if (s_mdl[m].loaded) {
			chr_free(&s_mdl[m].chr);
			anim_free(&s_mdl[m].anim);
		}
		s_mdl[m].loaded = s_mdl[m].tried = false;
	}
}

// A stage program's own figure (0x48fcc0), outside Enemy_List and the scripted rows: the Lying
// Figure that walks off up the road in the fog (EvProgShadowOfSomenthing 0x59d4f0, status 0x11).
// 0x53a350 takes it away when the program ends. The model's files may still be streaming in when
// the program asks; the figure then waits (enemy_event_tick) and comes as soon as they are in.
static int s_ev_slot = -1;
static struct { bool on; int status; float x, y, z, yaw, delay; } s_ev_want;

void enemy_event_prefetch(void) { load_model(MDL_SCU); }

static void event_spawn(void)
{
	if (!load_model(MDL_SCU))
		return;
	s_ev_want.on = false;
	for (int k = 0; k < ENEMY_MAX; k++) {
		if (s_en[k].used)
			continue;
		Enemy* e = &s_en[k];
		float fy;
		memset(e, 0, sizeof *e);
		e->used = true;
		e->kind = model_kind(MDL_SCU);
		e->model = MDL_SCU;
		e->list_id = SCRIPT_ID((int)(sizeof SCRIPTS / sizeof SCRIPTS[0]));   // no row, never in the killed bits
		e->status = s_ev_want.status;
		e->x = s_ev_want.x, e->z = s_ev_want.z;
		e->y = s_col && col_floor(s_col, e->x, e->z, s_ev_want.y, 3000.0f, &fy) ? fy : s_ev_want.y;
		e->yaw = s_ev_want.yaw;
		e->amb = -1;
		kind_init(e, e->status);
		s_ev_slot = k;
		return;
	}
}

void enemy_event_create(int status, float x, float y, float z, float yaw, float delay)
{
	if (s_ev_slot >= 0)
		return;
	s_ev_want.on = true;
	s_ev_want.status = status, s_ev_want.x = x, s_ev_want.y = y, s_ev_want.z = z, s_ev_want.yaw = yaw;
	s_ev_want.delay = delay;
	if (delay <= 0.0f)
		event_spawn();
}

void enemy_event_remove(void)
{
	if (s_ev_slot >= 0)
		s_en[s_ev_slot].used = false;
	s_ev_slot = -1;
	s_ev_want.on = false;
}

// The program's figure keeps walking while a scene or the program holds the game (enemy_update
// does not run then).
void enemy_event_tick(float dt)
{
	maria_event_tick(dt);
	s_jwas_ok = false;                   // James is placed by the scene, not walked
	if (s_ev_want.on && (s_ev_want.delay -= dt) <= 0.0f)
		event_spawn();
	if (s_ev_slot < 0 || !s_en[s_ev_slot].used)
		return;
	EnPlayer none;
	memset(&none, 0, sizeof none);
	scu_update(&s_en[s_ev_slot], &none, dt);
}

void enemy_clear(void)
{
	s_ev_slot = -1;
	s_ev_want.on = false;
	memset(s_en, 0, sizeof s_en);
	memset(s_comm, 0, sizeof s_comm);
	s_col = NULL;
	s_moths.on = false;
	s_rm.on = false;
}

// The model of an Enemy_List kind, -1 for kinds the port does not spawn from the list
static int model_for_kind(int kind)
{
	return kind == 0x200 ? MDL_SCU : kind == 0x201 ? MDL_MKN : kind == 0x202 ? MDL_TYU
	     : kind == 0x207 ? MDL_NSE : kind == 0x20b ? MDL_XOO : kind == 0x208 ? MDL_RED
	     : kind == 0x204 ? MDL_PAP : kind == 0x209 ? MDL_ONI : kind == 0x206 ? MDL_BOS : kind == 0x20a ? MDL_ARM
	     : kind == 0x20c ? MDL_TY2 : kind == 0x20d ? MDL_TY3 : -1;
}

void enemy_prefetch_stage(int stage, void (*want)(const char* path))
{
	bool need[MDL_COUNT] = { false };
	for (int i = 0; i < s_nlist + s_ndebug; i++) {
		const EnListEntry* l = i < s_nlist ? &s_list[i] : &s_debug[i - s_nlist];
		int m = model_for_kind(l->kind & 0xffff);
		if (m >= 0 && (l->stage == stage || l->stage == -1))
			need[m] = true;
	}
	for (u32 i = 0; i < sizeof SCRIPTS / sizeof SCRIPTS[0]; i++)
		if (SCRIPTS[i].stage == stage)
			need[SCRIPTS[i].model] = true;
	for (int m = 0; m < MDL_COUNT; m++)
		if (need[m] && !s_mdl[m].tried)
			want_model(m, want);
}

// The Mannequins that leap out (status 11) wait behind a hedge or a fence, off every floor: one belongs to
// the loaded rooms when a floor of theirs comes within the 4000 it leaps at.
static bool off_floor_near(const Collision* c, float x, float z)
{
	for (u32 i = 0; i < c->n_floors; i++)
		for (int k = 0; k < 3; k++) {
			const float* a = &c->floors[i].v[3 * k];
			const float* b = &c->floors[i].v[(3 * k + 3) % 9];
			float ex = b[0] - a[0], ez = b[2] - a[2], l = ex * ex + ez * ez;
			float t = l > 0.0f ? ((x - a[0]) * ex + (z - a[2]) * ez) / l : 0.0f;
			t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
			if (hypotf(a[0] + ex * t - x, a[2] + ez * t - z) < 4000.0f)
				return true;
		}
	return false;
}

// Spawns the stage's Enemy_List rows that stand on the loaded collision and are not there yet
// (debug rows are tracked by ids below -99).
static void spawn_list(int stage, const Collision* col)
{
	for (int i = 0; i < s_nlist + s_ndebug; i++) {
		const EnListEntry* l = i < s_nlist ? &s_list[i] : &s_debug[i - s_nlist];
		int id = i < s_nlist ? l->id : -100 - (i - s_nlist);
		int kind = l->kind & 0xffff;
		int m = model_for_kind(kind);
		if ((l->stage != stage && l->stage != -1) || m < 0)
			continue;
		if (id >= 0 && id < MAX_LIST && (s_killed[id >> 5] >> (id & 31) & 1))
			continue;
		if (!condition_ok(l->cond) || (id >= 0 && script_replaces(stage, id)))
			continue;
		if (stage == 43 && id == 229 && !ev_flag(479))
			continue;                  // 0x577600 hides it until the elevator's water is gone (0x5777f0 state 6)
		int slot = -1;
		bool present = false;
		for (int k = 0; k < ENEMY_MAX; k++) {
			if (s_en[k].used && s_en[k].list_id == id) present = true;
			if (!s_en[k].used && slot < 0) slot = k;
		}
		if (present || slot < 0)
			continue;
		float fy;
		if (!col_floor(col, (float)l->x, (float)l->z, (float)l->y, 3000.0f, &fy)) {
			if (m != MDL_MKN || l->status != 11 || !off_floor_near(col, (float)l->x, (float)l->z))
				continue;              // not in the loaded rooms
			fy = (float)l->y;
		}
		if (!load_model(m))
			continue;
		Enemy* e = &s_en[slot];
		memset(e, 0, sizeof *e);
		e->used = true;
		e->kind = model_kind(m);
		e->model = (u8)m;
		e->list_id = id;
		e->amb = -1;
		int status = id >= 0 && id < MAX_LIST && s_regen[id] ? s_regen[id] - 1 : l->status;
		e->status = status;
		e->x = (float)l->x, e->y = fy, e->z = (float)l->z;
		e->yaw = wrap(l->rot / 4096.0f);   // Enemy_List rot_y: 4.12 fixed-point radians
		if (m == MDL_TY2 || m == MDL_TY3 || m == MDL_TYU || m == MDL_MKN) e->aux[0] = (float)l->y;   // walls and ceilings keep their height
		switch (e->kind) {
		case EN_KIND_MKN: mkn_init(e, status); break;
		case EN_KIND_NSE: nse_init(e, status, kind == 0x20b); break;   // 0x20b: chr/xoo, same code
		case EN_KIND_TYU: tyu_init(e, status); break;
		default: kind_init(e, status); break;
		}
	}
}

void enemy_room_enter(int stage, const Collision* col)
{
	enemy_clear();
	s_col = col;
	s_stage = stage;
	s_jwas_ok = false;
	maria_room_enter(col);
	s_spawn_again = false;
	s_load_now = true;
	if (col)
		spawn_list(stage, col);
	s_load_now = false;
}

// EvProgUseDryCell (0x586f40) creates the stage's creeper and nest rows that are not dead (0x48fcc0
// for kinds 0x202, 0x20c and 0x20d); the list's condition 0x340 lets them in once the dry cell is
// used, so the rows not yet present are spawned here.
void enemy_spawn_list(void)
{
	if (s_col)
		spawn_list(s_stage, s_col);
}

// Streamed open areas: the merged collision changed under the same pointer. Enemies whose floor
// left it are dropped (they come back from the list when their tile returns, alive unless they
// were killed); rows whose tile came in are spawned; the ones that stay keep going.
void enemy_stream_update(int stage, const Collision* col)
{
	s_col = col;
	s_stage = stage;
	if (!col)
		return;
	for (int k = 0; k < ENEMY_MAX; k++) {
		Enemy* e = &s_en[k];
		float fy;
		if (e->used && e->kind != EN_KIND_BOS && e->kind != EN_KIND_IKE && k != s_ev_slot &&
		    !col_floor(col, e->x, e->z, e->y, 3000.0f, &fy) &&
		    !(e->kind == EN_KIND_MKN && e->mlv == MKN_FALL2 && off_floor_near(col, e->x, e->z)))
			e->used = false;
	}
	spawn_list(stage, col);
}

// 0x525ed0 (the PS2 beta's clCollectCharaALL), which 0x50b1e0 runs every frame after James and the
// enemies chose their moves and before the blows are checked (0x527e60). clSetCharaHitColumn
// (0x5278c0) puts each character's push column back where it stood last frame; then, in the order
// the columns came (James first: his character runs in 0x538890, the enemies after in 0x4a88e0),
// each column takes this frame's move (at most its radius), the walls (0x5258e0), and moves out of
// every other column it overlaps, standing or already moved (clCheckSubColumnToColumn 0x5298a0:
// the heights meet and the centres are nearer than the radii added up; it moves by the overlap
// plus 1, at most its radius). So whoever walks into the other gives way. The other column is
// pushed back on its next turn by a share of that move, 1 - {1, 0.98, 0.94, 0.9, 0.86}[mover's
// weight - other's + 1]: nothing when the mover is the lighter, 2 % at equal weights, 6 % when it
// is one heavier; shares from two columns keep the larger per axis when they agree and add up
// when they don't (0x522940). The walls again after each turn. Up to three passes while any
// column met another. Port: the walls are James' 130 and each enemy's own col_push; the moves come
// from the port's own move code (James' last place is kept here, the enemies' by enemy_update), a
// move longer than the radius counts as a placing, and a column that met nobody keeps the place
// that code gave it.
typedef struct { float cx, cz, mx, mz, feet, top, r, px, pz; int w; bool moved; Enemy* e; bool maria; } PushCol;
static float s_mwas[2];          // Maria's place before this frame's update
static bool s_mwas_ok;

static void push_share(float* a, float b)       // 0x522940
{
	float s = *a + b, lo = *a < b ? *a : b, hi = *a < b ? b : *a;
	*a = s < lo ? lo : s > hi ? hi : s;
}

static void push_walls(PushCol* c, float fx, float fz, float jy)
{
	if (!s_col)
		return;
	if (c->maria) {     // MariaSetHitColumn (0x52b330), as maria.c tests it
		col_push(s_col, &c->cx, &c->cz, c->feet + 10.0f, 760.0f, c->r);
	} else if (!c->e) {        // James: his feet, off the column's centre by its distance ahead
		float x = c->cx - fx, z = c->cz - fz;
		col_push(s_col, &x, &z, jy, 900.0f, 130.0f);
		c->cx = x + fx, c->cz = z + fz;
	} else {
		col_push(s_col, &c->cx, &c->cz, c->e->y, c->e->tall, c->e->size);
	}
}

void enemy_push_apart(float jx, float jz, float jy, float jyaw, float jr, float jahead, float* jdx, float* jdz)
{
	static const float SHARE[5] = { 1.0f, 0.98f, 0.94f, 0.9f, 0.86f };
	PushCol c[ENEMY_MAX + 2 + EDI_MEAT];
	int n = 0;
	*jdx = *jdz = 0.0f;
	float fx = sinf(jyaw) * jahead, fz = cosf(jyaw) * jahead;
	// James' move this frame (none after a scene or a door, or one longer than his radius: a placing)
	float wx = jx, wz = jz;
	if (s_jwas_ok && hypotf(jx - s_jwas[0], jz - s_jwas[1]) <= jr)
		wx = s_jwas[0], wz = s_jwas[1];
	if (jr > 0.0f)       // 0x534d70: from 50 above his feet to 850 above, weight 2 (0x536f10)
		c[n++] = (PushCol){ wx + fx, wz + fz, jx - wx, jz - wz, jy - 50.0f, jy - 850.0f, jr, 0.0f, 0.0f, 2, false, NULL };
	{
		// Maria (MariaSetHitColumn 0x52b330: 50 to 800 above her feet, her radius); her weight is taken as James' 2.
		// Her column starts where she stood and takes this frame's move, as the enemies' do: put in
		// where she ended, a run that carried her past James' centre was pushed out on his far side
		float mx, my, mz, mr;
		if (maria_column(&mx, &my, &mz, &mr)) {
			float ox = s_mwas_ok ? s_mwas[0] : mx, oz = s_mwas_ok ? s_mwas[1] : mz;
			if (hypotf(mx - ox, mz - oz) > mr)
				ox = mx, oz = mz;            // longer than her radius: a placing
			c[n++] = (PushCol){ ox, oz, mx - ox, mz - oz, my - 50.0f, my - 800.0f, mr, 0.0f, 0.0f, 2, false, NULL, true };
		}
	}
	for (int i = 0; i < ENEMY_MAX; i++) {
		Enemy* e = &s_en[i];
		float r;
		int w;
		if (!push_column(e, &r, &w))
			continue;
		// its move this frame; one longer than its radius (the PC's limit for a move) was a placing
		float ox = s_was_ok[i] ? s_was[i][0] : e->x, oz = s_was_ok[i] ? s_was[i][1] : e->z;
		if (hypotf(e->x - ox, e->z - oz) > r)
			ox = e->x, oz = e->z;
		float feet = e->y + (e->kind == EN_KIND_IKE ? e->tall : 0.0f);     // one that hangs reaches down
		c[n++] = (PushCol){ ox, oz, e->x - ox, e->z - oz, feet, feet - e->tall, r, 0.0f, 0.0f, w, false, e };
	}
	const int movers = n;                                      // the meat stands where it hangs: weight 4 (0x4b0e20)
	for (int i = 0; i < EDI_MEAT; i++) {
		float x, z, r, top, bottom;
		if (enemy_meat(i, &x, &z, &r, &top, &bottom))
			c[n++] = (PushCol){ x, z, 0.0f, 0.0f, bottom, top, r, 0.0f, 0.0f, 4, false, NULL };
	}
	for (int pass = 0; pass < 3 && n > 1; pass++) {
		int met = 0;
		for (int i = 0; i < movers; i++) {
			PushCol* a = &c[i];
			float mx = a->mx, mz = a->mz;      // its own move (first pass) and the shares it got
			if (a->px != 0.0f)
				mx = mx * a->px >= 0.0f ? (fabsf(a->px) > fabsf(mx) ? a->px : mx) : a->px;
			if (a->pz != 0.0f)
				mz = mz * a->pz >= 0.0f ? (fabsf(a->pz) > fabsf(mz) ? a->pz : mz) : a->pz;
			if (mx != 0.0f || mz != 0.0f) {
				a->cx += mx, a->cz += mz;
				if (a->px != 0.0f || a->pz != 0.0f)
					a->moved = true, push_walls(a, fx, fz, jy);
			}
			a->mx = a->mz = a->px = a->pz = 0.0f;
			for (int j = 0; j < n; j++) {
				PushCol* b = &c[j];
				if (j == i || a->feet < b->top || b->feet < a->top)
					continue;
				float dx = a->cx - b->cx, dz = a->cz - b->cz, d = sqrtf(dx * dx + dz * dz);
				float over = a->r + b->r - d;
				if (over < 0.0f)
					continue;
				if (d < 1.0f)    // port guard: one on top of the other (the PC divides by 0)
					dx = a->e ? sinf(a->e->yaw) : -sinf(jyaw), dz = a->e ? cosf(a->e->yaw) : -cosf(jyaw), d = 1.0f;
				float k = (over + 1.0f) / d, qx = dx * k, qz = dz * k, l = hypotf(qx, qz);
				if (l > a->r)
					qx *= a->r / l, qz *= a->r / l;
				a->cx += qx, a->cz += qz;
				int s = a->w - b->w;
				s = s < 0 ? 0 : s >= 4 ? 4 : s + 1;
				float bx = -qx * (1.0f - SHARE[s]), bz = -qz * (1.0f - SHARE[s]), bl = hypotf(bx, bz);
				if (bl > b->r)
					bx *= b->r / bl, bz *= b->r / bl;
				push_share(&b->px, bx);
				push_share(&b->pz, bz);
				a->moved = true;
				met++;
			}
			if (a->moved)
				push_walls(a, fx, fz, jy);
		}
		if (!met)
			break;
	}
	for (int i = 0; i < movers; i++) {
		PushCol* a = &c[i];
		if (!a->moved)        // the port's own move code placed it already
			continue;
		if (a->maria) {
			maria_pushed(a->cx, a->cz);
			continue;
		}
		if (!a->e) {
			*jdx = a->cx - fx - jx, *jdz = a->cz - fz - jz;
			if (s_log)        // debug.txt "enemylog 1"
				fprintf(s_log, "push J r%.0f ahead%.0f moved %.0f %.0f\n", jr, jahead, *jdx, *jdz);
			continue;
		}
		Enemy* e = a->e;
		float ny;
		if (!s_col || col_floor(s_col, a->cx, a->cz, e->y, 200.0f, &ny))
			e->x = a->cx, e->z = a->cz, e->y = s_col ? ny : e->y;
	}
	s_jwas[0] = jx + *jdx, s_jwas[1] = jz + *jdz;
	s_jwas_ok = true;
}

void enemy_update(const EnPlayer* p, float dt)
{
	s_dt = dt;
	s_px = p->x, s_pz = p->z;
	boxes_update(p);
	{   // where Maria's push column starts (enemy_push_apart), as the enemies' below
		float x, y, z, r;
		s_mwas_ok = maria_column(&x, &y, &z, &r);
		s_mwas[0] = x, s_mwas[1] = z;
	}
	for (int i = 0; i < ENEMY_MAX; i++) {    // where the push columns start (enemy_push_apart)
		s_was_ok[i] = s_en[i].used;
		s_was[i][0] = s_en[i].x, s_was[i][1] = s_en[i].z;
	}
	if (s_spawn_again && s_col) {
		s_spawn_again = false;          // set again while a model's files are still on their way
		spawn_list(s_stage, s_col);
	}
	moths_update(p, dt);
	room_moths_update(p, dt);
	meat_update(dt);
	for (int i = 0; i < 8; i++)
		if (s_comm[i].time > 0.0f)
			s_comm[i].time -= pc_frames(dt);
	EnPlayer mp;
	bool with_maria = maria_target(p, &mp);
	for (int i = 0; i < ENEMY_MAX; i++) {
		Enemy* e = &s_en[i];
		const EnPlayer* t = p;
		if (with_maria && e->used && e->kind != EN_KIND_RED &&
		    hypotf(mp.x - e->x, mp.z - e->z) < hypotf(p->x - e->x, p->z - e->z))
			t = &mp;                    // 0x4a5b20 / 0x542ad0: the closer of the two
		if (!e->used)
			continue;
		switch (e->kind) {
		case EN_KIND_MKN: mkn_update(e, t, dt); break;
		case EN_KIND_NSE: nse_update(e, t, dt); break;
		case EN_KIND_TYU: tyu_update(e, t, dt); break;
		case EN_KIND_RED: red_update(e, t, dt); break;
		case EN_KIND_PAP: pap_update(e, t, dt); break;
		case EN_KIND_ONI: oni_update(e, t, p, dt); break;
		case EN_KIND_BOS: bos_update(e, p, dt); break;
		case EN_KIND_ARM: arm_update(e, t, dt); break;
		case EN_KIND_EDI: edi_update(e, p, dt); break;
		case EN_KIND_IKE: ike_update(e, t, dt); break;
		case EN_KIND_NEST: nest_update(e, p, dt); break;
		default: scu_update(e, t, dt); break;
		}
	}
	if (s_holder && (!s_holder->used || !combat_held()))
		s_holder = NULL;
	if (s_holder) {
		const ScuAnim* t = &anim_tab(s_holder)[s_holder->anim];
		combat_hold_from(s_holder->x, s_holder->y, s_holder->z, s_holder->yaw, t->loop, frame_in(s_holder), dt);
	}
	script_spawn();
	maria_update(p, dt);
	for (int i = 0; i < ENEMY_MAX; i++)          // walked away from a body: no more stomps on it
		if (s_en[i].used && s_en[i].corpse_open && hypotf(s_en[i].x - p->x, s_en[i].z - p->z) > CORPSE_LEAVE)
			s_en[i].corpse_open = false;
	if (s_log) {                         // debug.txt "enemylog 1": every enemy, every frame
		static u32 n;
		n++;
		fprintf(s_log, "%lu J %s keys %lx at %.0f %.0f yaw%.2f\n", n, combat_status(), (unsigned long)(pad_held() | pad_down() << 16), p->x, p->z, p->yaw);
		for (int i = 0; i < ENEMY_MAX; i++) {
			const Enemy* e = &s_en[i];
			if (e->used)
				fprintf(s_log, "%lu e%d k%d s%d.%d c%d a%d f%.1f%s hp%.0f en%.0f dmg%.0f d%.0f yaw%.2f at %.0f %.0f\n", n, i,
				        e->kind, e->mlv, e->slv, e->corpse_open, e->anim, e->frame, e->anim_end ? "e" : "", e->hp, e->endurance,
				        e->damage, e->p_dist, e->yaw, e->x, e->z);
		}
		for (int i = 0; i < EDI_MEAT && meat_here(); i++)
			if (s_meat[i].x != 0.0f || s_meat[i].z != 0.0f)
				fprintf(s_log, "%lu meat %d %.0f %.0f\n", n, i, s_meat[i].x, s_meat[i].z);
		if (!(n & 63))
			fflush(s_log);
	}
}

// Each slot's crossfade (anim_set): the pose shown last and the blend under way.
static ChrBlend s_blend[ENEMY_MAX];

void enemy_draw(const Mat4* view, float dt)
{
	for (int i = 0; i < ENEMY_MAX; i++) {
		Enemy* e = &s_en[i];
		if (!e->used || !s_mdl[e->model].loaded || unseen(e))
			continue;
		Character* c = &s_mdl[e->model].chr;
		Mat4 model, mv;
		mat4_identity(&model);
		mat4_translate(&model, e->x, e->y, e->z);
		if (e->kind == EN_KIND_TYU && e->mlv == TYU_WALL) {
			// belly on the wall; its heading in the wall's plane (0 straight down)
			mat4_rotate_y(&model, e->aux[0]);
			mat4_rotate_x(&model, -(float)M_PI / 2.0f);
			mat4_rotate_y(&model, e->aux[1]);
		} else if (e->kind == EN_KIND_TYU && e->mlv == TYU_CEILING) {
			mat4_rotate_y(&model, e->yaw + (float)M_PI);
			mat4_rotate_x(&model, (float)M_PI);      // upside down, facing where it runs
		} else if (e->kind == EN_KIND_NEST && e->type == 1) {
			// on a wall: its top (-y) turned to face into the room
			mat4_rotate_y(&model, e->mark_angle);
			mat4_rotate_x(&model, -(float)M_PI / 2.0f);
		} else if (e->kind == EN_KIND_NEST && e->type == 2) {
			mat4_rotate_y(&model, e->yaw);
			mat4_rotate_x(&model, (float)M_PI);      // on the ceiling, upside down
		} else {
			mat4_rotate_y(&model, e->yaw);
			if (e->kind == EN_KIND_IKE)
				mat4_rotate_x(&model, e->aux2);          // its swing
		}
		if (e->kind == EN_KIND_NEST) {
			mat4_rotate_y(&model, e->path_angle);
			mat4_translate(&model, e->aux[0], 0.0f, 0.0f);
		}
		mat4_mul(&mv, view, &model);
		gfx_modelview(&mv);
		const ScuAnim* t = &anim_tab(e)[e->anim];
		if (e->kind == EN_KIND_NEST) {
			for (int b = 0; b < c->n_bones && b < CHR_MAX_BONES; b++) {
				memset(&c->skin[b], 0, sizeof c->skin[b]);
				c->skin[b].m[0][0] = c->skin[b].m[1][1] = c->skin[b].m[2][2] = 1.0f;
			}
		} else {
			ChrBlend* bl = &s_blend[i];
			if (!e->drawn) {
				memset(bl, 0, sizeof *bl);
				bl->upper_root = bl->look_head = bl->look_neck = -1;
				e->drawn = true;
				e->anim_new = false;
			}
			if (e->anim_new) {
				chr_blend_start(bl, e->anim_cut ? 0.0f : 4.0f / 30.0f);
				e->anim_new = false;
			}
			bl->loop_start = t->loop ? t->start : 0;
			bl->loop_end = t->loop ? t->end : 0;
			chr_pose_blend(c, &s_mdl[e->model].anim, e->frame, bl, dt);
		}
		float at[3] = { e->x, e->y, e->z };
		chrlight_at(at, false);         // the PC's per-character light list (chrlight.c)
		if (e->kind == EN_KIND_RED && e->ctrl == 4 && e->type == 0)
			red_bars_glow(e, view);     // port only: behind the bars
		shadow_cast(c, at, e->yaw);     // its flashlight shadow, if it has a .kg1 (shadow.c)
		chr_draw(c);
	}
	maria_draw(view);
}

int enemy_count(void) { return ENEMY_MAX; }
Enemy* enemy_get(int i) { return (i >= 0 && i < ENEMY_MAX && s_en[i].used) ? &s_en[i] : NULL; }

bool enemy_alive(const Enemy* e)
{
	if (e && e->kind == EN_KIND_MKN && e->mlv == MKN_EVENT && e->slv < 2)
		return false;                    // 0x4a6460: nothing to aim at or hit until it gets up
	if (e && e->kind == EN_KIND_EDI)
		return e->used && !e->dead_flag && e->mlv != EDI_FLEE;
	if (e && e->kind == EN_KIND_IKE)
		return e->used && !e->dead_flag && e->mlv != IKE_WAIT && e->mlv != IKE_DROP_DOWN;
	if (e && (e->kind == EN_KIND_PAP || e->kind == EN_KIND_BOS || e->kind == EN_KIND_ARM))
		return e->used && !e->dead_flag && (e->hp > 0.0f || e->kind == EN_KIND_BOS);
	if (e && e->kind == EN_KIND_ONI)
		return e->used && e->mlv != ONI_BODY && e->mlv != ONI_SUICIDE;
	if (e && e->kind == EN_KIND_RED)
		return e->used && e->ctrl == 1 && e->mlv != RED_LEAVE;   // can be hit, never dies
	int dying = !e ? 0 : e->kind == EN_KIND_MKN ? MKN_DYING : e->kind == EN_KIND_NSE ? NSE_DYING
	          : e->kind == EN_KIND_TYU ? TYU_DYING : SCU_DYING;
	// a body in its throes (Down sub-state 4) is still one: enDyingExec 0x4a96c0 sets the dead bit
	// (+0x148 bit 2) only once it dies, and until then 0x542a10 lets James stomp it and blows reach it
	int down = !e ? 0 : e->kind == EN_KIND_MKN ? MKN_DOWN : e->kind == EN_KIND_NSE ? NSE_DOWN : SCU_DOWN;
	bool throes = e && e->kind != EN_KIND_TYU && e->mlv == down && e->slv == 4;
	bool out = e && e->kind == EN_KIND_TYU && e->mlv == TYU_DAMAGE && e->slv == 2;   // a creeper lying at 0 health
	return e && e->used && e->mlv != dying && (e->hp > 0.0f || throes || out);
}

bool enemy_is_down(const Enemy* e)
{
	if (e && e->kind == EN_KIND_MKN)
		return e->mlv == MKN_DOWN || (e->mlv == MKN_DAMAGE && e->slv == 2);
	if (e && e->kind == EN_KIND_NSE)
		return e->mlv == NSE_DOWN || (e->mlv == NSE_DAMAGE && e->slv == 2);
	// a creeper on the floor counts as down, so stomps reach it; not on a wall, the ceiling or falling
	if (e && e->kind == EN_KIND_TYU)
		return !unseen(e) && e->mlv != TYU_WALL && e->mlv != TYU_CEILING && !(e->mlv == TYU_DAMAGE && e->slv == 10);
	if (e && e->kind == EN_KIND_RED)
		return false;
	if (e && e->kind == EN_KIND_PAP)
		return e->mlv == PAP_DOWN || (e->mlv == PAP_DAMAGE && e->slv == 2);
	if (e && e->kind == EN_KIND_BOS)
		return e->mlv == BOS_DEAD && e->status == 13;   // lying after the fall
	if (e && (e->kind == EN_KIND_ONI || e->kind == EN_KIND_ARM || e->kind == EN_KIND_EDI || e->kind == EN_KIND_IKE))
		return false;
	// 0x4c5800 clears the down bit (+0x148 bit 4) for a born crawler and at full endurance: not stomped then
	return e && (e->mlv == SCU_DOWN || (e->mlv == SCU_CRAWL && !(e->type & 0x10) && e->endurance < e->endurance_max) ||
	             (e->mlv == SCU_DAMAGE && e->slv == 2));
}

// Hit column (0x4a91f0 clSetCharaHitColumn): radius = size * 0.8 for kind 1 (0x892800).
void enemy_hit_cylinder(const Enemy* e, float* x, float* z, float* r, float* top, float* bottom)
{
	*x = e->x, *z = e->z;
	*r = e->size * 0.8f;
	*top = e->y - e->tall;
	*bottom = e->y + 20.0f;
	if (e->kind == EN_KIND_BOS && e->status != 13) {
		*top = e->y - 785.0f;          // she hangs in the air (bos.mdl spans -785..401)
		*bottom = e->y + 401.0f;
		return;
	}
	if (e->kind == EN_KIND_IKE) {
		*top = e->y - 31.0f;           // hangs from the rails: ike.mdl spans 31 above to 832 below
		*bottom = e->y + 832.0f;
		return;
	}
	if (e->kind == EN_KIND_ARM) {
		*top = e->y - 100.0f;          // under the floor grate
		*bottom = e->y + 900.0f;
		return;
	}
	// x 1.5 (0x69f31c) with the down bit; the creeper's own factor is 2 and its bit is always set
	if (e->kind == EN_KIND_TYU)
		*r = e->size * 2.0f * 1.5f;
	else if (enemy_is_down(e))
		*r = e->size * 0.8f * 1.5f;
	if (e->kind == EN_KIND_SCU && e->mlv == SCU_WAITCAR)
		*r = 0.0f;                     // no hit column (+0x10 bit 8)
}

// 0x543210, a blow landing: the sound by the attack first, then by the enemy's kind, a random one of its set
// (0x448810 >> 10, % 4 or as given) at its volume. The hyper spray (8, 9, 0x2a, 0x2b) makes none; the
// chainsaw (0x17, 0x18) its own; kicks and stomps (31..40) a thud, but on a creeper.
static void hit_sound(Enemy* e, int atk)
{
	int id = 0, n = 4;
	float vol = 1.0f;
	if (atk == 8 || atk == 9 || atk == 0x2a || atk == 0x2b)
		return;
	if (atk == 0x17 || atk == 0x18) {
		id = 11046, n = 1, vol = 0.8f;
	} else if (atk >= 31 && atk <= 40 && e->kind != EN_KIND_TYU) {
		id = 11033, n = 1, vol = 0.8f;
	} else {
		switch (e->kind) {
		case EN_KIND_SCU: id = 12015; break;                     // 0x200
		case EN_KIND_MKN: id = 12501; break;                     // 0x201
		case EN_KIND_TYU: id = 12208, n = 6, vol = 0.8f; break;  // 0x202
		case EN_KIND_IKE: id = 18501, n = 3; break;              // 0x203
		case EN_KIND_PAP: id = 18301, vol = 0.8f; break;         // 0x204
		case EN_KIND_EDI: id = 18203; break;                     // 0x205
		case EN_KIND_BOS: id = 18858, vol = 0.8f; break;         // 0x206
		case EN_KIND_NSE: id = 12113; break;                     // 0x207, 0x20b
		case EN_KIND_ARM: id = 12254; break;                     // 0x20a
		case EN_KIND_RED: case EN_KIND_ONI:                      // 0x208, 0x209: by the weapon
			if (atk == 1 || atk == 2 || atk == 4 || atk == 6)
				id = 16110, n = 1;
			else if (atk >= 0xc && atk <= 0xe)
				id = 16112, n = 1;
			else if (atk >= 0xf && atk <= 0x12)
				id = 16111, n = 1;
			else
				id = 16114, vol = 0.8f;
			break;
		default: return;                                         // the nests and the rest: none
		}
	}
	float pos[3] = { e->x, e->y, e->z };
	sfx_play_at(id + (n > 1 ? (int)(rnd() * (n - 0.01f)) : 0), vol, pos);
}

void enemy_damage(Enemy* e, int attack_id, float ap, float sp, float dir_x, float dir_z)
{
	if (!enemy_alive(e))
		return;
	if (attack_id >= 31 && attack_id <= 40 && !enemy_is_down(e))
		return;          // stomps only count on a body on the floor (0x4a8d80)
	if (attack_id == 8 || attack_id == 9) {
		// 0x4a8d80: Pyramid Head, the Mandarin, the Flesh Lips, Mary and Eddie's second round only
		// feel the spray at its weakest and its strongest
		bool strong = e->kind == EN_KIND_RED || e->kind == EN_KIND_ONI || e->kind == EN_KIND_ARM || e->kind == EN_KIND_IKE ||
		              e->kind == EN_KIND_BOS || (e->kind == EN_KIND_EDI && e->type != 0);
		if (strong && spray_level() == 0)
			return;
		if (e->kind == EN_KIND_TYU && !unseen(e))
			ap = e->hp;              // 0x4ae3e0: the spray kills a creeper at once
	}
	hit_sound(e, attack_id);
	e->damage += ap;
	e->shock = sp;
	e->last_atk = attack_id;
	float n = sqrtf(dir_x * dir_x + dir_z * dir_z);
	if (n > 1e-3f) {
		e->hbx = dir_x / n;
		e->hbz = dir_z / n;
	}
}

bool enemy_corpse_stompable(const Enemy* e)
{
	return e && e->used && e->dead_flag && e->corpse_open;
}

void enemy_stomp_corpse(Enemy* e, float dir_x, float dir_z)
{
	if (!enemy_corpse_stompable(e))
		return;
	e->last_atk = 36;                    // a stomp, for the blood's strength (0x4c7d40)
	float n = sqrtf(dir_x * dir_x + dir_z * dir_z);
	if (n > 1e-3f)
		e->hbx = dir_x / n, e->hbz = dir_z / n;
	e->corpse_hits++;
}

const char* enemy_status(void)
{
	static char line[48];
	int n = 0, first = -1;
	for (int i = 0; i < ENEMY_MAX; i++)
		if (s_en[i].used) {
			if (first < 0 || s_en[i].p_dist < s_en[first].p_dist) first = i;
			n++;
		}
	if (first < 0) {
		snprintf(line, sizeof line, "%snone (%d listed)", maria_status(), s_nlist);
		return line;
	}
	const Enemy* e = &s_en[first];
	if (e->kind == EN_KIND_ONI && e->type == 2) {
		// the hotel pair: both states, nearest first (their teamwork is the point of watching)
		const Enemy* o = oni_partner(e);
		if (o) {
			snprintf(line, sizeof line, "%s%d s%d.%d|s%d.%d d%.0f|%.0f", maria_status(), n, e->mlv, e->slv,
			         o->mlv, o->slv, e->p_dist, o->p_dist);
			return line;
		}
	}
	snprintf(line, sizeof line, "%s%d s%d.%d a%d hp%.0f d%.0f", maria_status(), n, e->mlv, e->slv, e->anim,
	         e->hp, e->p_dist);
	return line;
}
