#include "chrlight.h"
#include "sdio.h"
#include "demo.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio.h"
#include "bgm.h"
#include "chr.h"
#include "events.h"
#include "stagemdl.h"
#include "movie.h"
#include "prog.h"
#include "radio.h"
#include "sfx.h"
#include "shadow.h"

// In-engine cutscenes, ported from the PC's DramaDemo player (Event/demoview.c in the PS2 beta):
// DramaDemoMain 0x4a1c80, DramaDemoInit 0x4a0b30, DdsPlay 0x4a0f30 and the readers it calls
// (0x49fab0 keys, 0x4a0000 camera, 0x4a0270 lights, 0x49fb20 characters). The script (.dds) is
// read at run time exactly like the PC does; motions are the .anm frames of the PC's per-kind
// motion tables, decoded like FUN_0054fa10 (shExec). Formats: tools/sh2conv/demos.py.

#define DEMO_MAX_CHARS 8
#define DEMO_MAX_LIGHTS 16           // piano_lau has 15 point lights and a spot
#define DEMO_FPS 30.0f
#define FADE_SECONDS 0.35f
#define SCREEN_SY 448.0f             // PS2 frame height, the unit of scr_z (gamecam.c)
#define SCR_Z_SCALE 1.1470200f       // DdsPlay: gCameraFOV = plane * 0x6b0684

// What each ProgDemo (prog.h) plays, in the order the PC's stage program plays it. Steps are
// separated by spaces:
//   key            a scene, pack/demo/<key>.dem (the PlayInfo it came from is in demos.txt)
//   @name          a movie (movie.c), played between scenes like FUN_004a2b30 / 0x4a2bb0 do
//   !key:frames    a voice with subtitles and no script (SubtitlesExec 0x49fe30), pack/demo/<key>.voc;
//                  the next step starts after that many frames or when the voice ends, and the
//                  voice and its subtitles carry on under it
//   a|b|...        the first choice whose condition holds: "f15:key" game flag 15 set, "s48:key"
//                  current stage 48, a key without a condition always holds
// NULL: nothing in-engine; the request counts as watched and main.c plays the movies of its name.
static const char* const s_seq[DEMO_COUNT] = {
	[DEMO_FIRST_TOILET] = "@toilet first_toilet",              // 0x5a1670
	[DEMO_TENBOU] = "tenbou",                                  // 0x5a0a30
	[DEMO_END_MARIA] = "end_maria_i @end_mria @credits",       // 0x5a10e0
	[DEMO_HAKABA] = "@hakaba haka_agl",                        // 0x5a0740
	[DEMO_ANGELA_GRAVE_2] = "haka_agl_h",                      // 0x59f670
	[DEMO_ANGELA_GRAVE_3] = "haka_agl_i",                      // 0x59f790
	[DEMO_REBIRTH_FOREST] = "mry_yarinaoshi_i @ending @credits", // 0x59f8b0
	[DEMO_SHADOW] = "machi",                                   // 0x59d4f0 (stage buffer 0x1d86704)
	[DEMO_FIRST_MONSTER] = "saisho",                           // 0x59da20
	[DEMO_FIRST_MONSTER_CORPSE] = "saisho_c",                  // 0x59dbd0
	[DEMO_FIRST_MONSTER_END] = "saisho_d",                     // 0x59dd40
	[DEMO_GERO_EDDIE] = "@gero gero_edi",                      // 0x59cbf0
	[DEMO_GERO_EDDIE_AFTER] = "f87:gero_edi_h|gero_edi_i",     // 0x59cdd0: flag 87 (0x1f7d5e8 bit 23)
	[DEMO_CLOCK_OPEN] = "clock_open",                          // 0x59c4b0
	[DEMO_CLOCK_CLOSE] = "clock_close",                        // 0x59c4b0
	[DEMO_CLOCK_PUSH] = "clock_push",                          // 0x59a6b0
	[DEMO_CLOCK_FAIL] = "clock_fail",                          // 0x59a6b0
	[DEMO_HOLE] = "ana",                                       // 0x59aa30
	[DEMO_HOLE_EMPTY] = "ana_c",                               // 0x59ad80
	[DEMO_DUST] = "dust",                                      // 0x59b1e0
	[DEMO_NO_FACE_CORPSE] = "kao",                             // 0x59b300
	[DEMO_KEY_KICK] = "kagikeri",                              // 0x599ce0
	[DEMO_PYRAMID_FIRST] = "sankaku",                          // 0x5991f0
	[DEMO_KNIFE_ANGELA] = "@knife knife_agl",                  // 0x598180
	[DEMO_WALLET] = "kitanai",                                 // 0x597710
	[DEMO_APART_BOSS] = "ap_boss",                             // 0x596220
	[DEMO_TOBIRA_A] = "tobira_a",                              // 0x595d90
	[DEMO_TOBIRA_B] = "tobira_b",                              // 0x595d90
	[DEMO_TOBIRA_C] = "tobira_c",                              // 0x595f50
	[DEMO_LAURA_FENCE] = "hei_lau_a @hei hei_lau_b",           // 0x594850
	[DEMO_MARIA_MEETING] = "@deai mar_deai_c @flash mar_deai_e", // 0x5928e0 (stage buffers 0x1d865a0 / a8)
	[DEMO_MARIA_NOT_HOTEL] = "mar_deai_00",                    // 0x592c90 (stage buffer 0x1d865a8)
	[DEMO_MARIA_BOWLING_1] = "bowl_mae_1",                     // 0x592e40
	[DEMO_MARIA_BOWLING_2] = "bowl_mae_2",                     // 0x592fd0
	[DEMO_MARIA_ALLEY] = "bp_mar2_00",                         // 0x593100
	[DEMO_DIG] = "anahori",                                    // 0x593340
	[DEMO_LAURA_HOSPITAL] = "hp_lau",                          // 0x593800
	[DEMO_END_MARIA_TOWN] = "end_maria_e",                     // 0x593bb0
	[DEMO_EDDIE_LAURA] = "bp_edi_a",                           // 0x591860
	[DEMO_EDDIE_PIZZA] = "bp_edi_c",                           // 0x591a40
	[DEMO_EDDIE_PIZZA_AFTER] = "bp_edi_h",                     // 0x591c10
	[DEMO_LAURA_SIDE_ROAD] = "gekijou_a",                      // 0x590f10
	[DEMO_MARIA_UNLOCK_HEAVEN] = "gekijou_b",                  // 0x591070
	[DEMO_JAMES_CANT_GO] = "gekijou_c",                        // 0x5911c0
	[DEMO_HOSPITAL_EXIT] = "hp_exit",                          // 0x590ab0
	[DEMO_LAURA_DECEIVE_1] = "lau_damasu",                     // 0x590c20
	[DEMO_NEEDLE_ANIMAL] = "f15:teddy_b|teddy_a",              // 0x590090: Maria along (gGameFlag 0x8000)
	[DEMO_LOST_MARIA] = "hagureru",                            // 0x58d7e0
	[DEMO_LOST_MARIA_AFTER] = "f187:hagureru_c|hagureru_d",    // 0x58d990: flag 187 (0x1f7d5f4 bit 27)
	[DEMO_FISH_KEY] = "tsuri",                                 // 0x58e0b0
	[DEMO_FROM_ROOF] = "tenjou",                               // 0x58ee60
	[DEMO_ROOF_TRIHEAD] = "kanaami",                           // 0x58cca0
	[DEMO_LAURA_DECEIVE_2] = "lau_damasu_1",                   // 0x58b670
	[DEMO_LAURA_DECEIVE_3] = "lau_damasu_2",                   // 0x58b750
	[DEMO_HOSPITAL_BACK_1] = "go_to_ura_a",                    // 0x58b910 (stage buffer 0x1d8645c)
	[DEMO_HOSPITAL_BACK_2] = "go_to_ura_b",                    // 0x58ba80
	[DEMO_ELEVATOR_DOWN] = "hp_ele",                           // 0x58af50
	[DEMO_HOSPITAL_EXIT_LOBBY] = "exit",                       // 0x58b060
	[DEMO_REFRIGERATOR] = "reizouko",                          // 0x58a8a0
	[DEMO_REFRIGERATOR_ALONE] = "reizouko_jms",                // 0x58ac20
	[DEMO_MARIA_MEET_AGAIN] = "@saikai mar_saikai",            // 0x5881a0
	[DEMO_EMPTY_SHELF] = "kakushi",                            // 0x5883f0
	[DEMO_ELEVATOR_MARIA] = "!voice_588e60:5175 quiz",        // 0x588e60: the radio quiz (0x72ab54 frames), then the scene
	[DEMO_MARIA_KILLED] = "mar_dead_a mar_dead_b",             // 0x587f10
	[DEMO_JUMP1] = "jump1",                                    // 0x587a2a
	[DEMO_BOTTOM_OF_WELL] = "ido",                             // 0x586040
	[DEMO_JUMP2] = "jump2",                                    // 0x586d40
	[DEMO_EDDIE_KILL_HUMAN] = "edi_korosu_a @korosu_a edi_korosu_c @korosu_b edi_korosu_e", // 0x584fc0
	[DEMO_JUMP3] = "jump3",                                    // 0x585950
	[DEMO_5F_START] = "5f_start",                              // 0x583c60
	[DEMO_JUMP4] = "jump4",                                    // 0x583db0
	[DEMO_6F_START] = "6f_start",                              // 0x583fb0
	[DEMO_JUMP5] = "jump5",                                    // 0x5841b0
	[DEMO_7F_START] = "7f_start",                              // 0x581cc0
	[DEMO_MARIA_ALIVE] = "ikiteruka_1 @rouya ikiteruka_2",     // 0x582750
	[DEMO_WIRE_CUTTER] = "harigane",                           // 0x5829e0
	[DEMO_ANGELA_SCREAM] = "!voice_580c00:105 agl_himei",      // 0x580c00: the scream, then the scene
	[DEMO_PAPA_ATTACK] = "papa_agl_a",                         // 0x580e30
	[DEMO_ANGELA_ATTACK] = "papa_agl",                         // 0x581090
	[DEMO_HANG_ROPE] = "kubitsuri",                            // 0x57f950
	[DEMO_KAITEN] = "kaiten",                                  // 0x580054
	[DEMO_MARIA_REDEATH] = "mar_2dead",                        // 0x5801c0
	[DEMO_EDDIE_BOSS_1] = "killer_edi",                        // 0x57ef10
	[DEMO_EDDIE_BOSS_2] = "killer_edi_2",                      // 0x57f060
	[DEMO_EDDIE_BOSS_3] = "killer_edi_3",                      // 0x57f150
	[DEMO_EDDIE_BOSS_4] = "killer_edi_4",                      // 0x57f2c0
	[DEMO_LAKE_BOAT_IN] = "boat1",                             // 0x57dd20
	[DEMO_LAKE_BOAT_OUT] = "boat2",                            // 0x57de40
	[DEMO_END_REBIRTH] = "end_rebirth_d @end_rbrt @credits",   // 0x57df90
	[DEMO_CAN] = "kanzume",                                    // 0x57d570
	[DEMO_MUSIC_BOX] = "org_b",                                // 0x57c470
	[DEMO_LAURA_PIANO] = "!voice_57beb0:212 piano_lau_b",    // 0x57beb0: then her letter
	[DEMO_LAURA_PIANO_END] = "piano_lau_e",                  // 0x57beb0 step 0x18
	[DEMO_MUSIC_BOX_WRONG] = "org_a",                        // 0x57c470 with a wrong order
	[DEMO_VIDEO] = "vtr @murder tomatta",                      // 0x577fa0
	[DEMO_TRIHEAD_BATTLE] = "red_taiketsu",                    // 0x576050
	[DEMO_TRIHEAD_DEAD] = "red_ceo",                           // 0x576200
	[DEMO_NOTIFY_DEATH] = "kokuchi",                           // 0x575b80
	[DEMO_ANGELA_FIRE] = "fire_agl",                           // 0x575630
	// the four endings' stages: 48 Leave, 49 Maria, 50 In Water, 51 Rebirth
	[DEMO_MARY_BEFORE_BATTLE] = "s48:mry_yarinaoshi_a|s49:end_maria_a|s50:end_suicide_a|end_rebirth_a",
	[DEMO_MARY_FALL] = "s48:mry_drop_7b3eb8|s49:mry_drop_7b4b98|s51:mry_drop_8c9738|mry_drop",
	[DEMO_END_LEAVE_ROOM] = "mry_yarinaoshi_e",                // 0x440230
	[DEMO_END_WATER] = "end_suicide_e @water @end_scde @credits", // 0x43eee0
	[DEMO_END_DOG] = "end_inu @end_dog @credits",              // 0x574600
	// Born From a Wish (data/demo2)
	[DEMO_WISH_START] = "geki",                                // 0x5740c0
	[DEMO_WISH_ERNEST_1] = "henjee",                           // 0x571120
	[DEMO_WISH_ERNEST_2] = "no_answer",                        // 0x571220
	[DEMO_WISH_CARD] = "what_amy",                             // 0x572800
	[DEMO_WISH_ERNEST_3] = "what_amy_ato",                     // 0x572920
	[DEMO_WISH_LIQUID] = "inai",                               // 0x572a00
	[DEMO_END_WISH] = "nageru @end_wish @credits",             // 0x573a80
};


// ---------------------------------------------------------------- pack file (DEM1)

typedef struct {
	char magic[4];
	u32 version;
	s32 demo_no;
	u32 total_frames, n_chars, n_anim, n_msgs;
	s32 msg_start, voice;
	float voice_start, add_x, add_z, fov_init, fov_play;
	u32 ofs_dds, size_dds, ofs_anim, ofs_msgs, ofs_chars;
} DemHeader;

typedef struct {
	char name[16], dir[16], model[16];
	u16 kind, id;
	s16 lo, hi;
	u32 n_motions, ofs_motions;
} DemChar;

typedef struct {
	s16 id;
	u16 frames;
	s16 speed;
	u8 loop, pad;
	u32 ofs;          // u32 frame_ofs[frames + 1], then the .anm bytes
	u32 ofs_cls;      // the face clusters' track for this motion (.cls block), 0 for none
} DemMotion;

// pack/chr/<folder>/<model>.s3k: the face clusters of a model (demos.py cluster_file)
typedef struct {
	char magic[4];
	u32 n_clusters, n_verts, n_entries;
} S3KHeader;

typedef struct {
	u16 slot, pad;    // index into the morphed vertices
	float d[3];       // model-space offset at weight 1
} S3KEntry;

// A model's morph data and the bind positions of the vertices it moves.
typedef struct {
	u8* file;
	u32 n_clusters, n_verts;
	const u16* verts;
	const u32* ranges;        // first entry, count per cluster
	const S3KEntry* entries;
	float (*base)[3];
	float (*acc)[3];
} Morph;

// ---------------------------------------------------------------- run-time state

// A scene light as DdsPlayLight (0x4a0270) keeps it (0x48 bytes on the PC).
typedef struct {
	float pos[3], at[3], col[3];
	float decay[2];           // full up to [0], none from [1] (0x50cff0's ramp)
	float cone[2];            // spot half angle and its second value
	bool on;
} SceneLight;

// What DdsPlay keeps per key frame (the PC copies 0x9a words from "next" to "last" each frame).
typedef struct {
	float pos[3], at[3], roll, plane;
	float chr_pos[DEMO_MAX_CHARS][3];
	bool visible[DEMO_MAX_CHARS];
	SceneLight light[DEMO_MAX_LIGHTS];
} KeyState;

// Per-bone state of the frame decoder. The PC keeps the translation slots in the skeleton from
// frame to frame (types 3 and 4 reuse the second one), and bones without data keep their values.
typedef struct {
	s16 rot[3];
	u8 has_rot, has_trans;
	float trans[3], trans2[3];
} BoneState;

typedef struct {
	const DemChar* rec;
	Character* model;          // shared by characters with the same model (mkn_1 / mkn_2)
	Morph* morph;              // face clusters of that model, NULL for none
	bool own_model;
	const DemMotion* mot;      // motion playing, NULL: bind pose
	float mot_start;           // scene frame it started at
	int dec_frame;             // -1: the key tables below are for another motion (motion_keys)
	// The motion's keys bone by bone: bone b's are kframe / kstate [kfirst[b] .. + kcount[b]), the
	// frames where it has data and its state there (motion_keys)
	const DemMotion* kmot;
	u16 kcount[CHR_MAX_BONES];
	u32 kfirst[CHR_MAX_BONES];
	u16* kframe;
	BoneState* kstate;
} DemoChar;

static struct {
	bool active, closing;
	bool hold, held;           // stays on its last picture (demo_hold_next), and does now
	u8* file;
	const DemHeader* h;
	const u8* p;               // script read pointer (DAT_00950740)
	int n_lights, n_chars;
	int n_point, n_spot;       // the first n_point lights are character point lights, then spots,
	                           // then parallel lights (0x47ae60, 0x47b040, 0x47b6c0 in DdsPlay)
	float light_base[DEMO_MAX_LIGHTS][2][3];
	float face_peak;           // largest cluster weight drawn last frame (debug HUD)
	int lights_used;           // scene lights drawn with last frame (debug HUD)
	u32 flags;                 // DAT_01f7d3a4: 2 raw values follow (a cut), 4 motions start
	int loaded;                // integer frame "next" holds (-1 before the first record)
	int rec_frame;             // frame of the next unread record, 0xffff at the end
	bool cut;                  // "next" is a cut: show "last" until it is reached
	KeyState last, next;
	float cam_base[2][3];      // last raw camera position and interest (gCutscenePos ...)
	float chr_base[DEMO_MAX_CHARS][3];
	u32 anim_index;            // DAT_00950744: next entry of adr_anim
	float cur;                 // DAT_01f7d3c0: scene frame
	float elapsed;             // 0x9509e8: frames since the start, not clamped (subtitles)
	float fade_in, fade_out;   // seconds
	bool voice_started;
	u32 msg_index;
	bool msg_shown;
	int msg_serial;
	const char* msg_text;      // msg_buf while a subtitle shows, else NULL
	char msg_buf[320];
	DemoChar chars[DEMO_MAX_CHARS];
	char key[32];
	u32 cues;                  // the s_cues already done in this scene
	bool glass;                // the television has broken (demo_glass)
	int shots;                 // James' shots in the closet so far (demo_shot)
	int cuts;                  // cuts after the scene's first record (0x1f7d3a4 & 1)
	u32 can_ticks;             // kanzume's can opener: the second its sound last played
	char status[64];
} S;

static float rd_f32(const u8* p)
{
	float f;
	memcpy(&f, p, 4);
	return f;
}

// DdsReadFloat2 (0x49f750): a half float without the zero case.
static float dds_half(const u8* p)
{
	u32 h = p[0] | p[1] << 8;
	u32 v = (((h & 0xffff8000u) << 3) | (h & 0x3ffu) | ((h & 0x7c00u) + 0x1c000u)) << 13;
	float f;
	memcpy(&f, &v, 4);
	return f;
}

// GetSF (0x54f850): the motion data's half float, zero kept.
static float anm_half(const u8* p)
{
	u32 h = p[0] | p[1] << 8;
	if (!(h & 0x7fff))
		return 0.0f;
	u32 v = ((h & 0x8000u) << 16) | ((h & 0x3ffu) << 13) | (((h & 0x7c00u) + 0x1c000u) << 13);
	float f;
	memcpy(&f, &v, 4);
	return f;
}

static const DemMotion* motion_list(const DemChar* c) { return (const DemMotion*)(S.file + c->ofs_motions); }

// ---------------------------------------------------------------- motions

// DramaDemoAnimationStart (0x49f7e0): every character takes the next id of adr_anim; the id's
// range says which character it is for.
static void motions_start(int key_frame)
{
	const s16* ids = (const s16*)(S.file + S.h->ofs_anim);
	for (int i = 0; i < S.n_chars; i++) {
		if (S.anim_index >= S.h->n_anim)
			return;
		s16 a = ids[S.anim_index++];
		for (int c = 0; c < S.n_chars; c++) {
			DemoChar* dc = &S.chars[c];
			if (a < dc->rec->lo || a > dc->rec->hi)
				continue;
			const DemMotion* m = motion_list(dc->rec);
			for (u32 k = 0; k < dc->rec->n_motions; k++)
				if (m[k].id == a) {
					dc->mot = &m[k];
					// the record is read one frame ahead of the clock (DdsPlay reads up to cur + 1)
					dc->mot_start = key_frame > 0 ? (float)(key_frame - 1) : 0.0f;
					dc->dec_frame = -1;
				}
			break;
		}
	}
}

static void bone_rot(BoneState* b, const u8* p)
{
	memcpy(b->rot, p, 6);
	b->has_rot = 1;
}

// Translation slot: root bones store raw floats, the others half floats (0x54faf6).
static int bone_trans(float out[3], const u8* p, bool root)
{
	if (root) {
		for (int i = 0; i < 3; i++)
			out[i] = rd_f32(p + 4 * i);
		return 12;
	}
	for (int i = 0; i < 3; i++)
		out[i] = anm_half(p + 2 * i);
	return 6;
}

// The second slot of types 4 and 6: root bones keep half floats 4 bytes apart (0x54fd44).
static int bone_trans2(float out[3], const u8* p, bool root)
{
	for (int i = 0; i < 3; i++)
		out[i] = anm_half(p + (root ? 4 : 2) * i);
	return root ? 12 : 6;
}

// One frame of a motion into the bone states, like FUN_0054fa10 (shExec) with param_2 = 0. A u32
// header holds a 4-bit code per bone for 8 bones; bit 3 is a flag, bits 0..2 the layout.
// had (may be NULL): which bones the frame carried data for.
static const u8* decode_frame(BoneState* st, const u8* p, const Character* c, u8* had)
{
	u32 hdr = 0;
	for (u32 b = 0; b < c->n_bones; b++) {
		if ((b & 7) == 0) {
			memcpy(&hdr, p, 4);
			p += 4;
		}
		int t = (hdr >> (4 * (b & 7))) & 7;
		if (had)
			had[b] = t != 0 && t != 7;
		BoneState* s = &st[b];
		bool root = c->parents[b] == 255;
		switch (t) {
		case 1:                      // rotation
			bone_rot(s, p);
			p += 6;
			break;
		case 2:                      // translation, rotation
			p += bone_trans(s->trans, p, root);
			s->has_trans = 1;
			bone_rot(s, p);
			p += 6;
			break;
		case 3:                      // second slot as translation; rotation and 10 more bytes
			memcpy(s->trans, s->trans2, sizeof s->trans);
			s->has_trans = 1;
			bone_rot(s, p);
			p += 16;
			break;
		case 4:                      // the same, then a new second slot
			memcpy(s->trans, s->trans2, sizeof s->trans);
			s->has_trans = 1;
			p += bone_trans2(s->trans2, p, root);
			bone_rot(s, p);
			p += 16;
			break;
		case 5:                      // translation into both slots
			p += bone_trans(s->trans, p, root);
			memcpy(s->trans2, s->trans, sizeof s->trans);
			s->has_trans = 1;
			bone_rot(s, p);
			p += 16;
			break;
		case 6:                      // both slots
			p += bone_trans(s->trans, p, root);
			p += bone_trans2(s->trans2, p, root);
			s->has_trans = 1;
			bone_rot(s, p);
			p += 16;
			break;
		default:                     // 0 and 7: no data, the bone keeps its last values
			break;
		}
	}
	return p;
}

// The motion's keys bone by bone. A frame of a scene motion carries data for some bones only (the
// 4-bit code 0, mostly with flag 8, for the rest), and the PC moves a bone between its keys: its
// motion player (0x550d00) decodes the key it is at and the next one (shExec 0x54fa10 into slots
// 0 and 1), takes the turn between them as an axis and an angle (0x550b60) and goes round that
// axis by the share of the way through (sin and cos of the angle times it, 0x550d00), the
// translation lerped from one slot to the other. Held at the last key instead, as this did before,
// the bones moved in steps (characters like stop motion while the camera ran smooth). Here each
// bone is lerped from its key to its next one by the frame's share of the way between them and
// re-orthonormalised (chr.c pose_locals), not turned about the axis: between keys a few frames
// apart the two agree to well under a degree.
static void motion_keys(DemoChar* dc)
{
	const DemMotion* m = dc->mot;
	if (dc->kmot == m && dc->dec_frame >= 0)
		return;
	free(dc->kframe);
	free(dc->kstate);
	dc->kframe = NULL;
	dc->kstate = NULL;
	dc->kmot = m;
	dc->dec_frame = 0;
	u32 nb = dc->model->n_bones;
	const u32* ofs = (const u32*)(S.file + m->ofs);
	const u8* data = (const u8*)(ofs + m->frames + 1);
	static BoneState st[CHR_MAX_BONES];
	static u8 had[CHR_MAX_BONES];
	// one pass to count each bone's keys, one to keep them
	u32 total = 0;
	memset(dc->kcount, 0, sizeof dc->kcount);
	memset(st, 0, sizeof st);
	for (u32 f = 0; f < m->frames; f++) {
		decode_frame(st, data + ofs[f], dc->model, had);
		for (u32 b = 0; b < nb; b++)
			if (had[b] || f == 0)
				dc->kcount[b]++, total++;
	}
	dc->kframe = malloc(total * sizeof *dc->kframe);
	dc->kstate = malloc(total * sizeof *dc->kstate);
	if (!dc->kframe || !dc->kstate) {
		free(dc->kframe);
		free(dc->kstate);
		dc->kframe = NULL;
		dc->kstate = NULL;
		return;
	}
	u32 at = 0;
	for (u32 b = 0; b < nb; b++)
		dc->kfirst[b] = at, at += dc->kcount[b];
	u16 fill[CHR_MAX_BONES] = { 0 };
	memset(st, 0, sizeof st);
	for (u32 f = 0; f < m->frames; f++) {
		decode_frame(st, data + ofs[f], dc->model, had);
		for (u32 b = 0; b < nb; b++)
			if (had[b] || f == 0) {
				u32 k = dc->kfirst[b] + fill[b]++;
				dc->kframe[k] = (u16)f;
				dc->kstate[k] = st[b];
			}
	}
}

static void motion_keys_free(DemoChar* dc)
{
	free(dc->kframe);
	free(dc->kstate);
	dc->kframe = NULL;
	dc->kstate = NULL;
	dc->kmot = NULL;
}

// Poses the character; returns the motion frame (for its face track).
static float pose_char(DemoChar* dc)
{
	static AnmKey keys[2 * CHR_MAX_BONES];
	static float w[CHR_MAX_BONES];
	Character* c = dc->model;
	if (!dc->mot || !dc->mot->frames) {
		chr_pose(c, NULL, 0.0f);
		return 0.0f;
	}
	const DemMotion* m = dc->mot;
	float t = (S.cur - dc->mot_start) * (float)m->speed / 2048.0f;
	// the records' loop flag does nothing here: 0x550d00 stops at the record's last frame and stays there
	// (state 0xff), the flag read after. Only sankaku has it, on motions of 1331 frames that stand for 1336:
	// wrapped, Pyramid Head and the Mannequins took their first pose again for the last five.
	if (t < 0.0f) {                              // negative speed plays from the end
		t += (float)(m->frames - 1);
		if (t < 0.0f)
			t = 0.0f;
	}
	if (t > (float)(m->frames - 1))
		t = (float)(m->frames - 1);
	motion_keys(dc);
	if (!dc->kstate) {
		chr_pose(c, NULL, 0.0f);
		return t;
	}
	for (u32 b = 0; b < c->n_bones; b++) {
		// the bone's last key at or before t, and the next one
		const u16* kf = dc->kframe + dc->kfirst[b];
		int n = dc->kcount[b], lo = 0, hi = n - 1;
		while (lo < hi) {
			int mid = (lo + hi + 1) / 2;
			if ((float)kf[mid] <= t)
				lo = mid;
			else
				hi = mid - 1;
		}
		int j = lo + 1 < n ? lo + 1 : lo;
		w[b] = j != lo ? (t - (float)kf[lo]) / (float)(kf[j] - kf[lo]) : 0.0f;
		const BoneState* s[2] = { &dc->kstate[dc->kfirst[b] + lo], &dc->kstate[dc->kfirst[b] + j] };
		for (int k = 0; k < 2; k++) {
			AnmKey* o = &keys[k * c->n_bones + b];
			memcpy(o->rot, s[k]->rot, sizeof o->rot);
			memcpy(o->trans, s[k]->trans, sizeof o->trans);
			o->flags = (s[k]->has_rot ? 1 : 0) | (s[k]->has_trans ? 2 : 0);
		}
	}
	Anim a = { c->n_bones, 2, keys };
	chr_pose_weighted(c, &a, w);
	return t;
}

// ---------------------------------------------------------------- script (DdsPlay)

static void read3(float out[3], float base[3], bool raw)
{
	if (raw) {
		for (int i = 0; i < 3; i++)
			base[i] = out[i] = rd_f32(S.p + 4 * i);
		S.p += 12;
	} else {
		for (int i = 0; i < 3; i++)
			out[i] = dds_half(S.p + 2 * i) + base[i];
		S.p += 6;
	}
}

// 0x49fab0: key codes until 0x0b. 0x10 a cut (raw values follow), 0x11 the next motions.
static void dds_keys(void)
{
	for (;;) {
		u8 c = *S.p++;
		if (c == 0x0b)
			return;
		if (c == 0x10)
			S.flags |= 3;
		else if (c == 0x11)
			S.flags |= 4;
	}
}

// RotationToInterest (0x49fd30): a camera aimed by angles instead of a point. No script uses it.
static void rotation_to_interest(const float pos[3], const float rot[3], float at[3])
{
	float cx = cosf(rot[0]), sx = sinf(rot[0]), cy = cosf(rot[1]), sy = sinf(rot[1]);
	at[0] = pos[0] + sy * cx * 1000.0f;
	at[1] = pos[1] - sx * 1000.0f;
	at[2] = pos[2] + cy * cx * 1000.0f;
}

// 0x4a0000: 3 position, 4 interest, 5 angles, 6 roll, 7 plane (projection distance).
static void dds_camera(void)
{
	bool raw = S.flags & 2;
	for (;;) {
		u8 c = *S.p++;
		switch (c) {
		case 3: read3(S.next.pos, S.cam_base[0], raw); break;
		case 4: read3(S.next.at, S.cam_base[1], raw); break;
		case 5: {
			float r[3];
			for (int i = 0; i < 3; i++)
				r[i] = dds_half(S.p + 2 * i);
			S.p += 6;
			rotation_to_interest(S.next.pos, r, S.next.at);
			S.next.roll = r[2];
			break;
		}
		case 6: S.next.roll = dds_half(S.p); S.p += 2; break;
		case 7: S.next.plane = rd_f32(S.p); S.p += 4; break;
		default: return;
		}
	}
}

// 0x4a0270: lights. 1 on, 2 off, 3 position, 4 interest, 5 angles, 8 colour, 9 decay, 10 cone.
static void dds_light(int i)
{
	bool raw = S.flags & 2;
	static SceneLight spare;           // lights past DEMO_MAX_LIGHTS are read and dropped
	static float spare_base[2][3];
	SceneLight* l = i < DEMO_MAX_LIGHTS ? &S.next.light[i] : &spare;
	float (*base)[3] = i < DEMO_MAX_LIGHTS ? S.light_base[i] : spare_base;
	for (;;) {
		u8 c = *S.p++;
		switch (c) {
		case 1: l->on = true; break;
		case 2: l->on = false; break;
		case 3: read3(l->pos, base[0], raw); break;
		case 4: read3(l->at, base[1], raw); break;
		case 5: {
			float r[3];
			for (int k = 0; k < 3; k++)
				r[k] = dds_half(S.p + 2 * k);
			S.p += 6;
			rotation_to_interest(l->pos, r, l->at);
			break;
		}
		case 8:
			for (int k = 0; k < 3; k++)
				l->col[k] = dds_half(S.p + 2 * k);
			S.p += 6;
			break;
		case 9: l->decay[0] = dds_half(S.p), l->decay[1] = dds_half(S.p + 2); S.p += 4; break;
		case 10: l->cone[0] = dds_half(S.p), l->cone[1] = dds_half(S.p + 2); S.p += 4; break;
		default: return;
		}
	}
}

// 0x49fb20: 1 show, 2 hide, 3 position.
static void dds_chara(int i)
{
	for (;;) {
		u8 c = *S.p++;
		if (c == 1)
			S.next.visible[i] = true;
		else if (c == 2)
			S.next.visible[i] = false;
		else if (c == 3)
			read3(S.next.chr_pos[i], S.chr_base[i], S.flags & 2);
		else
			return;
	}
}

// One record: u16 frame, then object sections until 0xff.
static void dds_record(void)
{
	int frame = S.p[0] | S.p[1] << 8;
	u8 obj = S.p[2];
	S.p += 3;
	S.flags &= ~2u;
	while (obj != 0xff) {
		if (obj == 0)
			dds_keys();
		else if (obj == 1)
			dds_camera();
		else if (obj - 2 < S.n_lights)
			dds_light(obj - 2);
		else if (obj - 2 - S.n_lights < S.n_chars)
			dds_chara(obj - 2 - S.n_lights);
		else
			break;                       // not in any script; stop rather than read garbage
		obj = *S.p++;
	}
	if (S.flags & 2) {
		S.cut = true;
		S.cuts += S.loaded > 0;
	}
	if (S.flags & 4) {
		motions_start(frame);
		S.flags &= ~4u;
	}
	S.rec_frame = S.p[0] | S.p[1] << 8;
}

// Brings "next" to integer frame f and "last" to f - 1, applying every record up to f.
static void dds_advance(int f)
{
	while (S.loaded < f) {
		S.last = S.next;
		S.cut = false;
		S.loaded++;
		while (S.rec_frame != 0xffff && S.rec_frame <= S.loaded)
			dds_record();
	}
}

// ---------------------------------------------------------------- loading

static void* read_file(const char* path, long* size)
{
	FILE* f = sys_open(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	*size = ftell(f);
	fseek(f, 0, SEEK_SET);
	void* d = *size > 0 ? malloc(*size) : NULL;
	if (d && sd_fread(d, *size, f) != (size_t)*size) {
		free(d);
		d = NULL;
	}
	fclose(f);
	return d;
}

static void morph_free(Morph* m)
{
	if (!m)
		return;
	free(m->file);
	free(m->base);
	free(m->acc);
	free(m);
}

// The model's .s3k, if it has one, and the bind positions of the vertices the clusters move.
static Morph* morph_load(const char* dir, const char* model, const Character* c)
{
	char path[128];
	snprintf(path, sizeof path, "%s/%s.s3k", dir, model);
	long size;
	u8* d = read_file(path, &size);
	if (!d)
		return NULL;
	const S3KHeader* h = (const S3KHeader*)d;
	u32 vb = (h->n_verts * 2 + 3) & ~3u;
	if (size < (long)sizeof *h || memcmp(h->magic, "S3K1", 4) ||
	    (long)(sizeof *h + vb + 8 * h->n_clusters + sizeof(S3KEntry) * h->n_entries) > size) {
		free(d);
		return NULL;
	}
	Morph* m = calloc(1, sizeof *m);
	if (!m) {
		free(d);
		return NULL;
	}
	m->file = d;
	m->n_clusters = h->n_clusters;
	m->n_verts = h->n_verts;
	m->verts = (const u16*)(d + sizeof *h);
	m->ranges = (const u32*)(d + sizeof *h + vb);
	m->entries = (const S3KEntry*)(d + sizeof *h + vb + 8 * h->n_clusters);
	m->base = malloc(sizeof *m->base * m->n_verts);
	m->acc = malloc(sizeof *m->acc * m->n_verts);
	if (!m->base || !m->acc) {
		morph_free(m);
		return NULL;
	}
	for (u32 i = 0; i < m->n_verts; i++) {
		if (m->verts[i] >= c->n_vertices) {
			morph_free(m);
			return NULL;
		}
		memcpy(m->base[i], (const u8*)c->vertices + CHR_VERTEX_SIZE * m->verts[i], sizeof m->base[i]);
	}
	return m;
}

static Character* load_model(const char* pack_dir, int upto, const DemChar* rec, bool* own, Morph** morph)
{
	*own = false;
	*morph = NULL;
	if (!rec->dir[0] || !rec->model[0])
		return NULL;
	for (int i = 0; i < upto; i++)
		if (S.chars[i].model && !strncmp(S.chars[i].rec->dir, rec->dir, 16) &&
		    !strncmp(S.chars[i].rec->model, rec->model, 16)) {
			*morph = S.chars[i].morph;
			return S.chars[i].model;
		}
	Character* c = malloc(sizeof *c);
	if (!c)
		return NULL;
	char dir[96], err[128], model[17];
	snprintf(dir, sizeof dir, "%s/chr/%.16s", pack_dir, rec->dir);
	snprintf(model, sizeof model, "%.16s", rec->model);
	if (!chr_load(c, dir, model, err, sizeof err)) {
		free(c);
		return NULL;
	}
	*own = true;
	*morph = morph_load(dir, model, c);
	return c;
}

// What the PC programs do while their scene plays (they run every frame beside DramaDemoMain; the
// port's wait for the whole request): set a flag the stage's code reads once gCutsceneTimer passes a
// frame, a sound at a place, or the BGM page between two scenes of one program (frame -1: at the start).
typedef struct { const char* key; float frame; short flag, page; u16 se; float at[3]; } Cue;
static const Cue s_cues[] = {
	{ "tenbou", 1400.0f, 517, -1 },      // 0x5a0a30 EvProgLetterFromMary (_DAT_006b61a8)
	{ "piano_lau_b", 243.0f, 528, -1 },  // 0x57beb0 EvProgLauraPlayPiano state 0x17 (_DAT_00715f0c)
	{ "mar_dead_b", -1.0f, 0, 0x17 },    // 0x587f10 EvProgMariaKilled state 6
	{ "mar_dead_b", 380.0f, 522, -1 },   // its state 0x18 (_DAT_00729388)
	{ "tomatta", -1.0f, 527, 0x25 },     // 0x577fa0 EvProgVideoReplay state 6
	{ "tomatta", -1.0f, 475, -1 },       // the same: the armchair towards the television (0x578950), the light,
	{ "tomatta", -1.0f, 625, -1 },
	{ "tomatta", -1.0f, 476, -1 },       // and the television's picture (0x558)
	{ "vtr", 295.0f, 0, -1, 0x44c9, { 59596.75f, -26.75f, 18650.0f } },                  // its state 0x17
	{ "clock_open", 45.0f, 0, -1, 0x3e82, { -58808.852f, -606.0f, 22913.494f } },         // 0x59c4b0 EvProgUseClockKey
	{ "clock_close", 50.0f, 0, -1, 0x3e8b, { -58808.852f, -606.0f, 22913.494f } },
	{ "clock_push", 30.0f, 0, -1, 0x3e84, { -58722.551f, 0.0f, 23009.684f } },            // 0x59a6b0 EvProgTryMoveClock
	{ "dust", 60.0f, 0, -1, 0x3e85, { -103202.05f, -97.754f, 8977.81f } },                // 0x59b1e0 EvProgUseCannedJuice
	{ "go_to_ura_a", 132.0f, 213, -1 },  // 0x58b910 EvProgHospitalBack1st: the room's parts and sound turn
	{ "go_to_ura_b", 430.0f, 214, -1 },  // 0x58ba80 EvProgHospitalBack2nd
	{ "inai", 6000.0f, 722, -1 },        // 0x572a00 EvProgErnestLiquid
	{ "end_maria_a", 600.0f, 531, -1 },  // 0x440c80: the three other endings' set it at the start (prog_hotel.c)
};

// 0x5991f0 EvProgFirstMeetTrihead: James' shots in the closet (0x545810 at the times 0x8e3c30), their light
// as a shot's in play (combat_shot_light).
static const float s_closet_shot[] = { 1945.84f, 1957.99f, 1968.97f, 1979.95f, 1991.38f, 2004.31f, 2016.76f, 2027.65f };

float demo_shot_light(void)
{
	if (!S.active || strcmp(S.key, "sankaku"))
		return 0.0f;
	float t = S.cur - 1.0f, v = 0.0f;
	for (u32 i = 0; i < sizeof s_closet_shot / sizeof *s_closet_shot; i++)
		if (t > s_closet_shot[i]) {
			int n = (int)(t - s_closet_shot[i]);
			v = n < 1 ? 0.0f : 0.75f - 0.15f * (float)(n - 1);
		}
	return v > 0.0f ? v : 0.0f;
}

static void scene_cues(void)
{
	for (u32 i = 0; i < sizeof s_cues / sizeof *s_cues; i++) {
		const Cue* c = &s_cues[i];
		if ((S.cues >> i & 1) || strcmp(S.key, c->key) || (c->frame >= 0.0f && !(S.cur - 1.0f > c->frame)))
			continue;
		S.cues |= 1u << i;
		if (c->flag)
			ev_flag_set(c->flag, true);
		if (c->page >= 0)
			bgm_set_page(c->page);
		if (c->se)
			sfx_play_at(c->se, 1.0f, c->at);
	}
	// 0x577fa0 state 0x16: the radio late in the revelation scene (0x1f7d584 = 3, _DAT_00712f48)
	if (!strcmp(S.key, "tomatta") && S.cur - 1.0f > 5950.0f && !(S.cues >> 31)) {
		S.cues |= 1u << 31;
		radio_set_mode(3);
	}
	// 0x57d570 EvProgGetLightbulb state 0x16: the can opener, once a second at 0.8 (stand-in: the program
	// goes on with it, 0.3 softer each time, while the can's picture shows)
	if (!strcmp(S.key, "kanzume") && (int)((S.cur - 1.0f) / 30.0f) != (int)S.can_ticks) {
		static const float at[3] = { -60360.0f, -595.5f, -18637.0f };   // 0x8cf388
		S.can_ticks = (u32)((S.cur - 1.0f) / 30.0f);
		sfx_play_at(0x44c5, 0.8f, at);
	}
}

// Frees the scene (models, motions, its voice); a sequence going on is kept.
static void scene_end(void)
{
	for (int i = 0; i < DEMO_MAX_CHARS; i++)
		motion_keys_free(&S.chars[i]);
	for (int i = 0; i < DEMO_MAX_CHARS; i++)
		if (S.chars[i].own_model && S.chars[i].model) {
			morph_free(S.chars[i].morph);
			chr_free(S.chars[i].model);
			free(S.chars[i].model);
		}
	if (S.voice_started)
		audio_stop_voice();
	free(S.file);
	memset(&S, 0, sizeof S);
}

static bool s_hold_next;
void demo_hold_next(bool on) { s_hold_next = on; }
bool demo_held(void) { return S.active && S.held; }

static char s_scene_name[24];     // the scene playing (its .dem), for the rules below that go by scene

static bool scene_start(const char* pack_dir, const char* key)
{
	snprintf(s_scene_name, sizeof s_scene_name, "%s", key);
	scene_end();
	char path[128];
	snprintf(path, sizeof path, "%s/demo/%s.dem", pack_dir, key);
	long size;
	S.file = read_file(path, &size);
	S.h = (const DemHeader*)S.file;
	if (!S.file || size < (long)sizeof(DemHeader) || memcmp(S.h->magic, "DEM1", 4) || S.h->version != 2 ||
	    S.h->n_chars > DEMO_MAX_CHARS || S.h->ofs_dds + S.h->size_dds > (u32)size) {
		scene_end();
		return false;
	}
	snprintf(S.key, sizeof S.key, "%s", key);
	const u8* dds = S.file + S.h->ofs_dds;
	S.n_point = dds[0x14];
	S.n_spot = dds[0x15];
	S.n_lights = dds[0x14] + dds[0x15] + dds[0x16];
	S.n_chars = S.h->n_chars;
	const DemChar* recs = (const DemChar*)(S.file + S.h->ofs_chars);
	for (int i = 0; i < S.n_chars; i++) {
		S.chars[i].rec = &recs[i];
		S.chars[i].model = load_model(pack_dir, i, &recs[i], &S.chars[i].own_model, &S.chars[i].morph);
		S.chars[i].dec_frame = -1;
		// bp_edi_a (0x591860) shows Eddie and Laura only about 3 s in; they are drawn from the start
		// all the same, as every scene character is (the draw loop, 0x950be4 is never read)
	}
	// DramaDemoInit: names were matched by the converter; the first record is read now
	S.p = dds + 0x19 + 16 * S.n_chars;
	S.rec_frame = S.p[0] | S.p[1] << 8;
	S.loaded = -1;
	dds_advance(0);
	S.last = S.next;
	S.cut = false;
	S.hold = s_hold_next;
	S.active = true;
	return true;
}

// ---------------------------------------------------------------- sequences and voice tracks

// The running ProgDemo's steps and the voice of a "!" step (SubtitlesExec / SubtitlesManager,
// 0x49fe30 / 0x49fe70): it runs on its own clock under whatever plays next.
static struct {
	const char* steps;         // what is left of s_seq[id], NULL when no sequence runs
	bool skipped;
	bool pictured;             // a scene of the sequence has been up
	bool waiting;              // a "!" step holds the next step until hold frames have passed
	float hold;
	char pack[48];
	// voice track
	u8* voc;
	bool voice_on, voice_started;
	bool free;                 // started by stage code while the game goes on (demo_voice_free)
	s32 voice, msg_no;
	u32 n_times, index;
	const u16* times;
	float elapsed;
	bool shown;
	const char* text;          // textbuf while a subtitle shows, else NULL
	char textbuf[320];
	int stage;                 // the stage whose messages the track reads
	int serial;
} Q;

// A subtitle is kept as a copy: the stage's message file is freed when another stage loads (a door
// taken while a voice track plays), which left the old pointer showing garbage.
static const char* subtitle_copy(char* buf, size_t size, const char* text)
{
	if (!text)
		return NULL;
	snprintf(buf, size, "%s", text);
	return buf;
}

static void track_stop(void)
{
	if (Q.voice_started && !S.voice_started)
		audio_stop_voice();
	free(Q.voc);
	Q.voc = NULL;
	Q.voice_on = Q.voice_started = false;
	Q.free = false;
	Q.text = NULL;
	Q.serial++;
}

static bool track_start(const char* key)
{
	track_stop();
	char path[160];
	snprintf(path, sizeof path, "%s/demo/%s.voc", Q.pack, key);
	long size;
	Q.voc = read_file(path, &size);
	if (!Q.voc || size < 16 || memcmp(Q.voc, "VOC1", 4)) {
		free(Q.voc);
		Q.voc = NULL;
		return false;
	}
	memcpy(&Q.voice, Q.voc + 4, 4);
	memcpy(&Q.msg_no, Q.voc + 8, 4);
	memcpy(&Q.n_times, Q.voc + 12, 4);
	if (16 + 4 * (long)Q.n_times > size)
		Q.n_times = 0;
	Q.times = (const u16*)(Q.voc + 16);
	Q.index = 0;
	Q.elapsed = 0.0f;
	Q.shown = false;
	Q.voice_on = true;
	Q.stage = ev_stage();
	if (Q.voice >= 0) {
		snprintf(path, sizeof path, "%s/sound/voice/%ld.adx", Q.pack, (long)Q.voice);
		Q.voice_started = audio_play_voice(path, 1.0f);
	}
	return true;
}

// SubtitlesManager: the clock waits for the stream, then message msg_no + i shows between the
// start and end of entry i. Over when the voice and the list are both done.
static void track_update(float dt)
{
	if (!Q.voice_on)
		return;
	bool sounding = Q.voice_started && audio_voice_playing();
	if (!Q.voice_started || audio_voice_position() >= 0.0f || !sounding)
		Q.elapsed += dt * DEMO_FPS;
	int now = (int)Q.elapsed;
	if (Q.index < Q.n_times && Q.times[2 * Q.index + 1] < now) {
		Q.index++;
		Q.shown = false;
		Q.text = NULL;
		Q.serial++;
	}
	if (Q.index < Q.n_times && Q.times[2 * Q.index] < now && !Q.shown && Q.msg_no >= 0) {
		Q.shown = true;
		Q.text = subtitle_copy(Q.textbuf, sizeof Q.textbuf, ev_stage_message(Q.msg_no + (int)Q.index));
		Q.serial++;
	}
	if (!sounding && Q.index >= Q.n_times)
		track_stop();
}

// Reads the next step into buf (NULL at the end of the sequence).
static const char* next_token(char* buf, size_t n)
{
	const char* p = Q.steps;
	while (p && *p == ' ')
		p++;
	if (!p || !*p) {
		Q.steps = NULL;
		return NULL;
	}
	size_t k = 0;
	while (p[k] && p[k] != ' ')
		k++;
	snprintf(buf, n, "%.*s", (int)k, p);
	Q.steps = p + k;
	return buf;
}

// The sequence's next step is a movie: the scene before it then hands its last picture straight to
// the movie, which fades into its own first frame (movie.c), instead of going to black first.
static bool next_is_movie(void)
{
	const char* p = Q.steps;
	while (p && *p == ' ')
		p++;
	return p && *p == '@' && !Q.skipped;
}

// "f87:gero_edi_h|gero_edi_i": the first choice whose condition holds.
static void pick(const char* tok, char* out, size_t n)
{
	const char* p = tok;
	for (;;) {
		const char* bar = strchr(p, '|');
		size_t len = bar ? (size_t)(bar - p) : strlen(p);
		const char* colon = memchr(p, ':', len);
		bool ok = true;
		if (colon && (p[0] == 'f' || p[0] == 's')) {
			int v = atoi(p + 1);
			ok = p[0] == 'f' ? ev_flag(v) : ev_stage() == v;
			len -= (size_t)(colon + 1 - p);
			p = colon + 1;
		}
		if (ok || !bar) {
			snprintf(out, n, "%.*s", (int)len, p);
			return;
		}
		p = bar + 1;
	}
}

// Runs steps until a scene or a voice hold is going; false when the sequence has ended.
static bool seq_advance(void)
{
	char tok[96], key[48];
	while (!Q.skipped && next_token(tok, sizeof tok)) {
		if (tok[0] == '@') {                      // FUN_004a2b30: a movie between the scenes
			movie_play(tok + 1);
			continue;
		}
		if (tok[0] == '!') {
			char* colon = strchr(tok, ':');
			Q.hold = colon ? (float)atof(colon + 1) : 0.0f;
			if (colon)
				*colon = '\0';
			// a track with no time of its own to run first: the scene starts with it. (Waiting showed the
			// game for the one frame in between.)
			if (track_start(tok + 1) && Q.hold > 0.0f) {
				Q.waiting = true;
				return true;
			}
			continue;
		}
		pick(tok, key, sizeof key);
		if (scene_start(Q.pack, key)) {
			Q.pictured = true;
			return true;
		}
	}
	Q.steps = NULL;
	return false;
}

void demo_end(void)
{
	scene_end();
	track_stop();
	Q.steps = NULL;
	Q.waiting = Q.skipped = Q.pictured = false;
}

bool demo_start_key(const char* pack_dir, const char* key)
{
	if (key[0] == '#')                     // debug: "#<ProgDemo id>" plays that request's sequence
		return demo_start(pack_dir, atoi(key + 1));
	demo_end();
	snprintf(Q.pack, sizeof Q.pack, "%s", pack_dir);
	return scene_start(pack_dir, key);
}

void demo_seek(float frame)
{
	if (!S.active || frame <= 0.0f)
		return;
	S.cur = S.elapsed = frame < (float)S.h->total_frames ? frame : (float)S.h->total_frames;
	S.fade_in = FADE_SECONDS;
	dds_advance((int)S.cur + 1);
	S.voice_started = S.h->voice >= 0 && S.cur - 1.0f >= S.h->voice_start;   // no seeking in the stream
}

bool demo_has_sequence(int id)
{
	return id > 0 && id < DEMO_COUNT && s_seq[id] && strchr(s_seq[id], '@');
}

bool demo_start(const char* pack_dir, int id)
{
	if (id <= 0 || id >= DEMO_COUNT || !s_seq[id])
		return false;
	demo_end();
	snprintf(Q.pack, sizeof Q.pack, "%s", pack_dir);
	Q.steps = s_seq[id];
	return seq_advance();
}

bool demo_active(void) { return S.active || Q.waiting || (Q.voice_on && !Q.free); }

// A voice with subtitles the stage code starts while James goes on walking (the PC's per-frame
// functions call SubtitlesExec 0x49fe30 themselves: the hotel corridor's 60120). A scene that starts
// meanwhile takes over the track.
bool demo_voice_free(const char* pack_dir, const char* key)
{
	if (S.active || Q.waiting || (Q.voice_on && !Q.free))
		return false;
	snprintf(Q.pack, sizeof Q.pack, "%s", pack_dir);
	if (!track_start(key))
		return false;
	Q.free = true;
	return true;
}

bool demo_voice_free_tick(float dt)
{
	if (!Q.free || !Q.voice_on)
		return false;
	// the stage function that drives it (0x5769b0 calls SubtitlesManager 0x49fe70 every frame) is
	// gone once James leaves its stage, so the track ends there
	if (ev_stage() != Q.stage) {
		track_stop();
		return false;
	}
	track_update(dt);
	return Q.voice_on;
}
bool demo_scene_shown(void) { return S.active; }

// ---------------------------------------------------------------- per frame

static void subtitles(void)
{
	const u16* t = (const u16*)(S.file + S.h->ofs_msgs);
	int now = (int)S.elapsed;
	// SubtitlesManager in DdsPlay: close at the end time, open at the start time (elapsed frames)
	if (S.msg_index < S.h->n_msgs && t[S.msg_index * 2 + 1] < now) {
		S.msg_index++;
		S.msg_shown = false;
		S.msg_text = NULL;
		S.msg_serial++;
	}
	if (S.msg_index < S.h->n_msgs && t[S.msg_index * 2] < now && !S.msg_shown) {
		S.msg_shown = true;
		S.msg_text = subtitle_copy(S.msg_buf, sizeof S.msg_buf, ev_stage_message(S.h->msg_start + (int)S.msg_index));
		S.msg_serial++;
	}
}

// 0x4a0560: the scene's last frame, kept while a message is up
static void scene_hold(void)
{
	S.held = true;
	S.cur = S.elapsed = (float)S.h->total_frames;
	S.fade_in = FADE_SECONDS;
	dds_advance((int)S.cur + 1);
	S.msg_index = S.h->n_msgs;
	S.msg_shown = false;
	S.msg_text = NULL;
	S.msg_serial++;
}

void demo_no_fade_in(void) { S.fade_in = FADE_SECONDS; }

void demo_release(void)
{
	if (demo_held())
		S.held = S.hold = false, S.closing = true;
}

static bool s_hold;
void demo_debug_hold(bool on) { s_hold = on; }

// One frame of the scene; true once it has closed.
static bool scene_update(float dt)
{
	S.fade_in += dt;
	if (s_hold) {                          // debug: the scene stays on its frame
		dds_advance((int)S.cur + 1);
		snprintf(S.status, sizeof S.status, "demo %.10s %4d hold f%.2f l%d", S.key, (int)S.cur,
		         S.face_peak, S.lights_used);
		S.face_peak = 0.0f;
		return false;
	}
	if (S.held) {
		dds_advance((int)S.cur + 1);
		return false;
	}
	if (!S.closing) {
		// DramaDemoMain holds the scene clock while the voice stream is starting (FUN_004479f0
		// until the stream state says it plays), so the lips and subtitles keep to the voice; after
		// that the clock follows the stream (the port resynchronises when they drift apart)
		float step = dt * DEMO_FPS;
		if (S.voice_started && audio_voice_playing()) {
			float pos = audio_voice_position();
			if (pos < 0.0f) {
				step = 0.0f;
			} else {
				float want = S.h->voice_start + 1.0f + pos * DEMO_FPS;
				// never backwards: a stream behind the scene (a slow card) holds it, as the PC's
				// clock does when its stream stalls
				if (fabsf(S.cur + step - want) > 2.0f && want < (float)S.h->total_frames)
					step = want > S.cur ? want - S.cur : 0.0f;
			}
		}
		{   // the scene clock, once a second in vita_log.txt: frames gone by, frames held for the
			// voice, jumps onto the voice's clock, the largest step
			static float adv, big;
			static int calls, held, jumps;
			static u64 last;
			calls++, adv += step, big = step > big ? step : big;
			held += step == 0.0f;
			jumps += step > 1.5f * dt * DEMO_FPS || (step > 0.0f && step < 0.5f * dt * DEMO_FPS);
			u64 now = sys_time();
			if (now - last >= SYS_SECOND) {
				sys_log("scene %.10s: %d updates, %.1f frames, %d held, %d jumps, step max %.2f", S.key, calls, adv,
				         held, jumps, big);
				calls = held = jumps = 0, adv = big = 0.0f, last = now;
			}
		}
		S.elapsed += step;
		if (S.cur < (float)S.h->total_frames)
			S.cur += step;
		if (S.cur > (float)S.h->total_frames)
			S.cur = (float)S.h->total_frames;
		dds_advance((int)S.cur + 1);
		scene_cues();
		subtitles();
		// DramaDemoMain: the voice stream starts once gCutsceneTimer (cur - 1) passes stream_start
		if (S.h->voice >= 0 && !S.voice_started && S.cur - 1.0f >= S.h->voice_start) {
			char path[96];
			snprintf(path, sizeof path, "%s/sound/voice/%ld.adx", Q.pack, (long)S.h->voice);
			S.voice_started = audio_play_voice(path, 1.0f);   // false: no file, the scene plays silent
			if (S.voice_started)
				Q.voice_started = false;                         // the scene's voice replaced the track's
		}
		// over when the script has run out and the voice has finished (the stage programs wait
		// for the stream, e.g. EvProgLetterFromMary)
		bool voice_left = S.voice_started && audio_voice_playing();
		if (S.cur >= (float)S.h->total_frames && !voice_left)
			S.closing = true;
		if (S.elapsed > (float)S.h->total_frames + 120.0f * DEMO_FPS)
			S.closing = true;                // safety: never hang on a stream that does not end
		if (S.closing && S.hold) {
			S.closing = false;
			scene_hold();
		}
	}
	if (S.closing)
		S.fade_out += dt;
	snprintf(S.status, sizeof S.status, "demo %.10s %4d/%4lu %s f%.2f l%d", S.key, (int)S.cur,
	         (unsigned long)S.h->total_frames, S.voice_started ? "vo" : "", S.face_peak, S.lights_used);
	S.face_peak = 0.0f;
	return S.closing && (S.fade_out >= FADE_SECONDS || next_is_movie());
}

bool demo_update(u32 down, float dt)
{
	if (!demo_active())
		return true;
	if ((down & PAD_START) && !Q.skipped && !demo_held()) {      // skip: the PC programs end the whole sequence
		Q.skipped = true;
		Q.waiting = false;
		track_stop();
		if (S.active) {
			if (S.voice_started)
				audio_stop_voice();
			if (S.hold)
				scene_hold();            // the PC's skip goes to the last frame as well
			else
				S.closing = true;
		}
	}
	track_update(dt);
	if (Q.waiting && (!Q.voice_on || Q.elapsed >= Q.hold)) {
		Q.waiting = false;
		if (!seq_advance() && !S.active && !Q.voice_on)
			return true;
	}
	if (S.active && scene_update(dt)) {
		scene_end();
		if (!seq_advance() && !Q.waiting && !Q.voice_on)
			return true;
	}
	if (Q.skipped && !S.active)
		return true;
	return !demo_active();
}

#define VOICE_FADE 0.4f      // as main.c's SCENE_FADE

// A sequence that begins with a voice for a while: the PC keeps the room up meanwhile, James standing still
// (0x57beb0's states 0x10 and 0x1b, 0x580c00's 0x1c, 0x588e60's), and only then goes to the scene.
bool demo_opens_on_room(int id)
{
	const char* s = id > 0 && id < DEMO_COUNT ? s_seq[id] : NULL;
	const char* hold = s && s[0] == '!' ? strchr(s, ':') : NULL;
	return hold && atof(hold + 1) > 0.0;
}

float demo_fade(void)
{
	if (!S.active && Q.waiting && !Q.pictured) {     // a voice over the room (demo_opens_on_room): out before the picture
		float f = 1.0f - (Q.hold - Q.elapsed) / (VOICE_FADE * 30.0f);
		return f > 0.0f ? f : 0.0f;
	}
	if (!S.active)               // the sound of a sequence can outlast its last picture: black until it ends
		return Q.pictured && demo_active() ? 1.0f : 0.0f;
	float a = 1.0f - S.fade_in / FADE_SECONDS;
	float b = next_is_movie() ? 0.0f : S.fade_out / FADE_SECONDS;
	a = a > b ? a : b;
	return a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
}

static float lerp(float a, float b, float t) { return a + (b - a) * t; }

// Blend factor between "last" and "next" (no blending into a cut).
static float blend(void)
{
	if (S.cut)
		return 0.0f;
	float t = S.cur - (float)(S.loaded - 1);
	return t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
}

static bool s_reduce_fov = true;
void demo_set_reduce_fov(bool on) { s_reduce_fov = on; }

bool demo_eye(float eye[3])
{
	if (!S.active)
		return false;
	float t = blend();
	for (int i = 0; i < 3; i++)
		eye[i] = lerp(S.last.pos[i], S.next.pos[i], t);
	eye[0] += S.h->add_x, eye[2] += S.h->add_z;
	return true;
}

bool demo_camera(Mat4* view, float* fovy, float eye_out[3], float* focus)
{
	if (!S.active)
		return false;
	float t = blend();
	float eye[3], at[3];
	for (int i = 0; i < 3; i++) {
		eye[i] = lerp(S.last.pos[i], S.next.pos[i], t);
		at[i] = lerp(S.last.at[i], S.next.at[i], t);
	}
	eye[0] += S.h->add_x, eye[2] += S.h->add_z;
	at[0] += S.h->add_x, at[2] += S.h->add_z;
	float roll = lerp(S.last.roll, S.next.roll, t);
	float plane = lerp(S.last.plane, S.next.plane, t);
	// up is -Y in the SH2 world; the roll (vcSetEventCamParamRefView rot_z) turns it about the view axis
	float f[3] = { at[0] - eye[0], at[1] - eye[1], at[2] - eye[2] };
	float fl = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
	if (fl < 1e-3f)
		f[2] = fl = 1.0f;
	for (int i = 0; i < 3; i++)
		f[i] /= fl;
	float up[3] = { 0.0f, -1.0f, 0.0f };
	float r[3] = { up[1] * f[2] - up[2] * f[1], up[2] * f[0] - up[0] * f[2], up[0] * f[1] - up[1] * f[0] };
	float rl = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
	if (rl > 1e-4f) {
		for (int i = 0; i < 3; i++)
			r[i] /= rl;
		float u[3] = { f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0] };
		float c = cosf(roll), s = sinf(roll);
		for (int i = 0; i < 3; i++)
			up[i] = u[i] * c + r[i] * s;
	}
	mat4_look_at(view, vec3(eye[0], eye[1], eye[2]), vec3(at[0], at[1], at[2]),
	           vec3(up[0], up[1], up[2]));
	float scale = S.h->fov_play > 0.0f ? S.h->fov_play : 1.0f;
	float scr_z = plane * SCR_Z_SCALE * scale;
	// Enhanced Edition "ReduceCutsceneFOV" (WidescreenFixesPack, bundled with the EE, on by default):
	// the scene keeps the horizontal extent of its 4:3 framing (the PC constant 0x6b0684 times
	// aspect / (4/3), at most the 16:9 factor), so characters parked just outside the 4:3 frame
	// waiting for their entrance stay hidden. The 5:3 screen gives 1.25 and crops a little height
	// (the Vita's 960 x 544, 1.32).
	if (s_reduce_fov)
		scr_z *= GFX_ASPECT / (4.0f / 3.0f);
	if (scr_z < 50.0f)
		scr_z = SCREEN_SY;
	*fovy = 2.0f * atanf(SCREEN_SY * 0.5f / scr_z);
	if (eye_out)
		memcpy(eye_out, eye, sizeof eye);
	if (focus)
		*focus = fl;
	return true;
}

int demo_cuts(void) { return S.active ? S.cuts : 0; }
int demo_number(void) { return S.active ? S.h->demo_no : -1; }
float demo_timer(void) { return S.active ? S.cur - 1.0f : 0.0f; }

static void (*s_light_hook)(float);
void demo_light_hook(void (*set_scale)(float)) { s_light_hook = set_scale; }

// Enhanced Edition "EnemyRevealLighting" (Wrappers/d3d8/IDirect3DDevice8.cpp, zlib licence): in the
// tunnel radio scene (demo 6) the Lying Figure is lit with an ambient of 0.065 instead of the
// game's 0.7 until the timer passes 705.5, so it stays a dark shape until the radio reacts.
static float char_light(const DemoChar* dc)
{
	if (S.h->demo_no == 6 && demo_timer() < 705.5f && dc->rec->kind == 0x200)
		return 0.065f / 0.7f;
	return 1.0f;
}

// ---------------------------------------------------------------- faces (.cls clusters)

static int rd_u16(const u8* p) { return p[0] | p[1] << 8; }
static int rd_s16(const u8* p) { return (s16)(p[0] | p[1] << 8); }

// Calc1 (0x506af0, clani.c): a cluster's keys {u16 frame, s16 weight 4.12} blended at frame plus a
// 12-bit fraction; the last frame blends into the first key (the track loops).
static float cluster_weight(const u8* cl, int frame, int n_frames, int counter)
{
	int n = rd_u16(cl);
	const u8* k = cl + 2;
	if (n < 1)
		return 0.0f;
	if (n < 2)
		return rd_s16(k + 2) / 4096.0f;
	int i0, i1;
	float t;
	if (frame == n_frames - 1) {
		i0 = n - 1, i1 = 0;
		t = counter / 4096.0f;
	} else {
		if (frame >= rd_u16(k + 4 * (n - 1)))
			return rd_s16(k + 4 * (n - 1) + 2) / 4096.0f;
		int lo = 0, hi = n - 1;
		while (hi - lo > 1) {
			int mid = (lo + hi) / 2;
			if (rd_u16(k + 4 * mid) <= frame)
				lo = mid;
			else
				hi = mid;
		}
		i0 = lo, i1 = lo + 1;
		int f0 = rd_u16(k + 4 * i0), f1 = rd_u16(k + 4 * i1);
		if (frame - f0 == f1 - f0 && i1 + 1 < n) {
			i0 = i1, i1 = i0 + 1;
			f0 = rd_u16(k + 4 * i0), f1 = rd_u16(k + 4 * i1);
		}
		int span = f1 > f0 ? f1 - f0 : f0 - f1;
		t = span ? ((float)(frame - f0) + counter / 4096.0f) / (float)span : 0.0f;
	}
	return (rd_s16(k + 4 * i0 + 2) * (1.0f - t) + rd_s16(k + 4 * i1 + 2) * t) / 4096.0f;
}

// ClusterAnimeExec + Model3UpdateClusters: weights of the motion's .cls track at its current frame,
// applied to the face vertices of the model (bind pose; the skinning then moves them with the head).
static void morph_char(DemoChar* dc, float motion_frame)
{
	Morph* m = dc->morph;
	if (!m)
		return;
	memset(m->acc, 0, sizeof *m->acc * m->n_verts);
	const u8* cls = dc->mot && dc->mot->ofs_cls ? S.file + dc->mot->ofs_cls : NULL;
	if (cls && rd_u16(cls + 8) == (int)m->n_clusters) {
		int n_frames = rd_u16(cls + 12);
		int f = (int)motion_frame, counter = (int)((motion_frame - (float)f) * 4096.0f);
		if (f >= n_frames) {
			if (dc->mot->loop && n_frames)
				f %= n_frames;
			else
				f = n_frames - 1, counter = 0;
		}
		for (u32 c = 0; c < m->n_clusters; c++) {
			u32 ofs;
			memcpy(&ofs, cls + 16 + 4 * c, 4);
			float w = cluster_weight(cls + ofs, f, n_frames, counter);
			if (fabsf(w) > S.face_peak)
				S.face_peak = fabsf(w);
			if (w == 0.0f)
				continue;
			const S3KEntry* e = m->entries + m->ranges[2 * c];
			for (u32 i = 0; i < m->ranges[2 * c + 1]; i++, e++)
				for (int k = 0; k < 3; k++)
					m->acc[e->slot][k] += w * e->d[k];
		}
	}
	// the GPU reads the vertices at the end of the frame
	u8* vb = dc->model->vertices;
	u32 lo = ~0u, hi = 0;
	for (u32 i = 0; i < m->n_verts; i++) {
		float* p = (float*)(vb + CHR_VERTEX_SIZE * m->verts[i]);
		for (int k = 0; k < 3; k++)
			p[k] = m->base[i][k] + m->acc[i][k];
		lo = m->verts[i] < lo ? m->verts[i] : lo;
		hi = m->verts[i] > hi ? m->verts[i] : hi;
	}
	if (hi >= lo)
		gfx_changed(vb + CHR_VERTEX_SIZE * lo, CHR_VERTEX_SIZE * (hi - lo + 1));
}

// ---------------------------------------------------------------- scene lights

// The lights DdsPlay (0x4a0f30) sets every frame from the script: point lights for the characters (0x47ae60),
// one spot (0x47b040) and the parallel lights 1 and 2 (0x47b6c0). chrlight.c adds them to the room's.
static void light_lerp(SceneLight* o, const SceneLight* a, const SceneLight* b, float t)
{
	for (int k = 0; k < 3; k++) {
		o->pos[k] = lerp(a->pos[k], b->pos[k], t);
		o->at[k] = lerp(a->at[k], b->at[k], t);
		o->col[k] = lerp(a->col[k], b->col[k], t);
	}
	for (int k = 0; k < 2; k++) {
		o->decay[k] = lerp(a->decay[k], b->decay[k], t);
		o->cone[k] = lerp(a->cone[k], b->cone[k], t);
	}
	o->on = b->on;
}

const SceneLights* demo_lights(StageLights* stage)
{
	static SceneLights o;
	memset(&o, 0, sizeof o);
	S.lights_used = 0;
	if (!S.active)
		return NULL;
	float t = blend();
	for (int i = 0; i < S.n_lights && i < DEMO_MAX_LIGHTS; i++) {
		SceneLight l;
		light_lerp(&l, &S.last.light[i], &S.next.light[i], t);
		if (!l.on)
			continue;
		float st = l.decay[0], en = l.decay[1] > st + 1.0f ? l.decay[1] : st + 1.0f;
		if (i < S.n_point) {
			if (o.n == (int)(sizeof o.pt / sizeof *o.pt))      // 0x508a90 takes three
				continue;
			memcpy(o.pt[o.n].pos, l.pos, sizeof l.pos);
			memcpy(o.pt[o.n].col, l.col, sizeof l.col);
			o.pt[o.n].start = st, o.pt[o.n].end = en;
			o.n++;
		} else if (i < S.n_point + S.n_spot) {
			float d[3] = { l.at[0] - l.pos[0], l.at[1] - l.pos[1], l.at[2] - l.pos[2] };
			float n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
			n = n < 1e-4f ? 1.0f : n;
			o.spot = true, o.on_james = ev_flag(625);    // 0x508060: past 625 his lamp is dead
			for (int k = 0; k < 3; k++)
				o.spos[k] = l.pos[k], o.sdir[k] = d[k] / n, o.scol[k] = l.col[k];
			o.sstart = st, o.send = en, o.scos = cosf(l.cone[0]);
		} else {
			int slot = i - S.n_point - S.n_spot + 1;     // the direction is -position
			if (slot > 2)
				continue;
			float n = sqrtf(l.pos[0] * l.pos[0] + l.pos[1] * l.pos[1] + l.pos[2] * l.pos[2]);
			n = n < 1e-4f ? 1.0f : n;
			stage->set[slot] = true, stage->chars[slot] = false;
			for (int k = 0; k < 3; k++)
				stage->dir[slot][k] = -l.pos[k] / n, stage->col[slot][k] = l.col[k];
		}
		S.lights_used++;
	}
	return S.lights_used ? &o : NULL;
}

// The scene's copy of the player: James (0x100..0x103), or Maria (0x106, hhh_mar) in Born From a
// Wish, where she is the one playing (geki, no_answer).
static bool player_kind(int kind)
{
	return (kind >= 0x100 && kind <= 0x103) || (kind == 0x106 && prog_chapter() == 1);
}

// The scene characters that have a copy behind the mirror: the stage program makes one of kind + 0x20
// for each (0x48fcc0), and 0x541060 (James, hhh Maria), 0x540890 (Angela) and 0x53b990 (props) place it
// across the room's plane. EvProgAngelaWithKnife (0x598180, knife_agl): James, Angela, the knife and the
// photo; EvProgWishStart (0x5740c0, geki): Maria and the gun; EvProgPrologueInToilet (0x5a1670): James.
// The player's own copy (0x546110) covers James in the other scenes.
static bool mirror_kind(int kind)
{
	switch (S.h->demo_no) {
	case 0x12: return kind == 0x103 || kind == 0x107 || kind == 0x423 || kind == 0x424;
	case 0x63: return kind == 0x106 || kind == 0x440;
	}
	return player_kind(kind);
}

// 0x546550 sets the plane by room (0x495220); 0x546110 keeps a second James at the mirrored position.
// Stand-ins: that copy only mirrors his position and negates his yaw, where this reflects the whole
// model, so his sides come out as a mirror's would. The floors 0x546550 gives a plane (axis 1: rooms 0x25,
// 0x26, 0x62, 0x63, 0x7a..0x85) get no copy: 0x493430 loads the copy's model (0x120, 0x121, 0x12e) for
// rooms 1, 0x24 and 0xd5 only. The lamp's copy (0x546280, a light) is not ported.
bool demo_mirror(const float pos[3], Mat4* reflect)
{
	int room = bgm_room_id(ev_glb_crd(), pos[0], pos[2]), axis;
	float plane;
	switch (room) {
	case 1: axis = 0, plane = -20000.0f; break;
	case 0x24: axis = 2, plane = -99995.0f; break;
	case 0xd5: axis = 2, plane = 20750.0f; break;
	default: return false;
	}
	mat4_identity(reflect);
	if (axis == 0)
		reflect->r[0].x = -1.0f, reflect->r[0].w = 2.0f * plane;
	else
		reflect->r[2].z = -1.0f, reflect->r[2].w = 2.0f * plane;
	return true;
}

// Where a scene's character stands this frame. DdsPlay sets every one's rotation to (0, pi, 0); the
// motion turns the root.
static void char_place(int i, float t, float p[3])
{
	for (int k = 0; k < 3; k++)
		p[k] = lerp(S.last.chr_pos[i][k], S.next.chr_pos[i][k], t);
	p[0] += S.h->add_x, p[2] += S.h->add_z;
}

// EvProgMaryBeforeBattle (0x43eac0, 0x43fe30, 0x440c80, 0x574860), after DramaDemoMain has placed the
// characters: from its scene's frame on Mary (0x109) and the boss (0x206), who comes in on her place, are
// on screen in turn. On the frames of the first list (0x7b312c and its copies, frames from there) the boss
// is 50000 below, on the others Mary is, with the boss 10 up and 2.5 nearer; on the second list's, 161
// later, the boss hangs upside down from the ceiling (+0x2c = pi, 0x7b317c). True: upside down.
static const struct { const char* key; float from; } s_mary[] = {
	{ "end_suicide_a", 1976.0f }, { "mry_yarinaoshi_a", 1910.0f }, { "end_maria_a", 2765.0f }, { "end_rebirth_a", 1797.0f },
};

float demo_mary_from(void)
{
	for (int i = 0; S.active && i < 4; i++)
		if (!strcmp(S.key, s_mary[i].key))
			return s_mary[i].from;
	return -1.0f;
}

static bool mary_swap(int kind, float p[3])
{
	static const s8 hidden[] = {
		1, 3, 4, 6, 8, 9, 10, 12, 13, 14, 15, 17, 18, 20, 21, 22, 23, 24, 25, 27, 28, 30, 31, 32, 33, 34, 36, 37, 38, 40,
		41, 43, 44, 46, 47, 50, 51, 54, 57, 58, 59, 61, 62, 63, 65, 67, 68, 70, 72, 75, 77, 79, 80, 82, 87, 90, 101, 103,
		110, 116,
	};
	static const s8 above[] = { 0, 4, 7, 9, 12, 14, 16, 19, 21, 23, 24, 27 };
	if (kind != 0x206 && kind != 0x109)
		return false;
	float from = demo_mary_from(), f = S.cur - 1.0f - from;
	if (from < 0.0f || f < 0.0f)
		return false;
	bool mary = false, up = false;
	for (u32 i = 0; i < sizeof hidden; i++)
		mary = mary || (hidden[i] <= f && f < hidden[i] + 1);
	for (u32 i = 0; i < sizeof above; i++)
		up = up || (above[i] + 161 <= f && f < above[i] + 162);
	if (kind == 0x109) {
		if (!mary)
			p[1] += 50000.0f;
		return false;
	}
	if (mary)
		p[1] += 50000.0f;
	else
		p[1] -= 10.0f, p[2] -= 2.5f;
	if (up)
		p[0] += 6.0f, p[1] -= 2134.0f, p[2] += 294.0f;
	return up;
}

// 0x536190 looks for kind 0x103, then 0x102; the in-game James kinds (0x100, 0x101) are the player's own
// character on the PC, so a scene that has one of those moves the player and the lamp with him.
const Character* demo_lamp_james(float pos[3], float* yaw)
{
	if (!S.active)
		return NULL;
	for (int kind = 0x103; kind >= 0x100; kind--)
		for (int i = 0; i < S.n_chars; i++)
			if (S.chars[i].model && S.chars[i].rec->kind == kind) {
				char_place(i, blend(), pos);
				*yaw = (float)M_PI;
				pose_char(&S.chars[i]);
				return S.chars[i].model;
			}
	return NULL;
}

// The player's 0x8000 bit: the scenes in which James has the flashlight in his hand. The parts code leaves
// the one on his chest out while it is set (0x540d80, 0x52f6a0), and the lamp hangs on the scene's own
// flashlight, kind 0x418 (0x5369c0 -> 0x5367e0). Set by the five programs that play them: 0x58b750
// EvProgLauraDeceive3rd, 0x59aa30 EvProgAnyoneInHole and 0x59ad80 EvProgNooneInHole all through, 0x584fc0
// EvProgEddieKillHuman in its first scene only, 0x58d7e0 EvProgLostMaria until 902 (0x733960).
static bool hand_lamp(void)
{
	static const char* const all[] = { "lau_damasu_2", "ana", "ana_c", "edi_korosu_a" };
	for (u32 i = 0; S.active && i < sizeof all / sizeof *all; i++)
		if (!strcmp(S.key, all[i]))
			return true;
	return S.active && !strcmp(S.key, "hagureru") && S.cur - 1.0f < 902.0f;
}

const Character* demo_lamp_prop(float pos[3], float* yaw)
{
	for (int i = 0; hand_lamp() && i < S.n_chars; i++)
		if (S.chars[i].model && S.chars[i].rec->kind == 0x418) {
			char_place(i, blend(), pos);
			*yaw = (float)M_PI;
			pose_char(&S.chars[i]);
			return S.chars[i].model;
		}
	return NULL;
}

bool demo_glass(void)
{
	bool now = S.active && !strcmp(S.key, "papa_agl") && S.cur - 1.0f > 715.0f, first = now && !S.glass;
	S.glass = now;
	return first;
}

// 0x545810: the scene's gun (kind 0x40d) has the flash at (81, 77, 0) of its first bone and points along that one's Y.
bool demo_shot(float at[3], float dir[3])
{
	int n = 0;
	for (u32 i = 0; S.active && !strcmp(S.key, "sankaku") && i < sizeof s_closet_shot / sizeof *s_closet_shot; i++)
		n += S.cur - 1.0f > s_closet_shot[i];
	bool shot = n == S.shots + 1;          // a jump passes several: none of them shows
	S.shots = n;
	for (int i = 0; shot && i < S.n_chars; i++) {
		const DemoChar* c = &S.chars[i];
		if (!c->model || c->rec->kind != 0x40d)
			continue;
		float p[3], w[2][3];
		char_place(i, blend(), p);
		pose_char(&S.chars[i]);
		const Mtx34 *v = &c->model->inv_bind[0], *k = &c->model->skin[0];
		static const float in[2][3] = { { 81.0f, 77.0f, 0.0f }, { 81.0f, 500.0f, 0.0f } };
		for (int e = 0; e < 2; e++) {
			float q[3], m[3];
			for (int j = 0; j < 3; j++)        // out of the bone's own space, then as the skin is
				q[j] = v->m[0][j] * (in[e][0] - v->m[0][3]) + v->m[1][j] * (in[e][1] - v->m[1][3]) +
				       v->m[2][j] * (in[e][2] - v->m[2][3]);
			for (int j = 0; j < 3; j++)
				m[j] = k->m[j][0] * q[0] + k->m[j][1] * q[1] + k->m[j][2] * q[2] + k->m[j][3];
			w[e][0] = p[0] - m[0], w[e][1] = p[1] + m[1], w[e][2] = p[2] - m[2];     // the half turn of demo_draw
		}
		for (int j = 0; j < 3; j++)
			at[j] = w[0][j], dir[j] = w[1][j] - w[0][j];
		return true;
	}
	return false;
}

// 0x5aeb90: the characters that cast no shadow in a scene, by its number
static bool no_shadow(int kind, int dn, float t)
{
	bool james = kind >= 0x100 && kind <= 0x103;
	switch (dn) {
	case 0x0f: return true;
	case 0x21: case 0x27: return james;
	case 0x22: return james && t < 902.0f;
	case 0x30: return t > 71.0f ? kind == 0x420 || (kind == 0x106 && t >= 567.0f) : james || (kind == 0x106 && t >= 567.0f);
	case 0x32: return kind == 0x420;
	case 0x44: return kind == 0x204 && t >= 670.0f && t <= 798.0f;
	case 0x48: case 0x49: case 0x4a: case 0x4b:
		return kind == 0x438 || kind == 0x421 || kind == 0x100 || kind == 0x101 || kind == 0x205;
	case 0x4c: return t >= 60.0f;
	case 0x4d: return t < 1160.0f;
	case 0x51: case 0x52: return kind == 0x412;
	case 0x5b: return t > 2500.0f;
	}
	return false;
}

// 0x5add90: where the drop shadows of a scene lie, and the way they fall (false: 0x5a7730's own)
static bool drop_shadow(int kind, int dn, float t, float* y, const float** light)
{
	static const float l3[3] = { 2000.0f, -10000.0f, 2000.0f }, down[3] = { 0.0f, -10000.0f, 0.0f };
	static const float l5c[3] = { 0.0f, -10000.0f, 1000.0f };
	bool agl = kind == 0x107, jms = kind == 0x103;
	switch (dn) {
	case 3:
		*y = agl ? 2500.0f : jms ? 2480.0f : *y;
		if (t > 2500.0f)
			*y += agl ? 20.0f : 10.0f;
		*light = l3;
		return agl || jms;
	case 4:
		*y = agl ? 2480.0f : jms ? 2450.0f : *y;
		*light = l3;
		return agl || jms;
	case 0x15: case 0x16:
		if (kind == 0x106)
			*y = 2990.0f;
		return kind == 0x106;
	case 0x48: case 0x49: case 0x4a: case 0x4b:
		*light = down;
		return false;
	case 0x58: case 0x5e: case 0x60:
		*light = down, *y = -15995.0f;
		return true;
	case 0x5b:
		if (kind == 0x109)
			*light = down, *y = -16295.0f;
		return kind == 0x109;
	case 0x5c:
		*light = l5c, *y = 3009.0f;
		return true;
	case 0x69:
		*light = down, *y = 2005.0f;
		return true;
	}
	return false;
}

static bool (*s_floor_hook)(const float pos[3], float* y);
void demo_floor_hook(bool (*floor)(const float pos[3], float* y)) { s_floor_hook = floor; }

// Stand-ins: James casts none under a lamp (0x5acf30 keeps his arms out bone by bone, 0x5ae060, as it does
// some parts of the others), and the darkness and reach by scene (0x5ac5d0, 0x5ac740), the maps' objects
// and the few scenes with another light (0x5ad1e0) are the game's own.
static void char_shadow(const DemoChar* dc, const Mat4* model, const float p[3])
{
	int kind = dc->rec->kind, dn = S.h->demo_no;
	float t = S.cur - 1.0f, y = p[1];
	const float* light = NULL;
	bool james = kind >= 0x100 && kind <= 0x103;
	if (no_shadow(kind, dn, t) || kind == 0x10b || (kind >= 0x400 && kind < 0x410 && kind != 0x409))
		return;
	if (shadow_is_drop()) {
		if (!drop_shadow(kind, dn, t, &y, &light) && (!s_floor_hook || !s_floor_hook(p, &y)))
			return;
	} else if (james) {
		return;
	}
	shadow_cast_scene(dc->model, model, y, light);
}

void demo_draw(const Mat4* view)
{
	if (!S.active)
		return;
	float t = blend();
	for (int i = 0; i < S.n_chars; i++) {
		DemoChar* dc = &S.chars[i];
		// The PC draws every character of the scene for the whole scene: 0x49fb20 writes the show and
		// hide commands' flag (0x950be4, 0x49fcf6 / 0x49fd05) and nothing in the exe reads it (only the
		// positions next to it, 0x4a0f30 / 0x4a183b). The port hid a character until its show command,
		// so one shown late or never went missing (Maria in bowl_mae_1, reported from play; Eddie and
		// Laura in bp_edi_a). A character the stage's code placed is not drawn in its stead either:
		// 0x4a0b30 takes that chara over (0x537950) and 0x4a0f30 writes its place and turn every frame,
		// so it is this one (Maria at the park's rail stood in for the scene's through the first 730
		// frames of mar_deai_c and 966 of mar_deai_e, reported from play; demo_takes_chara).
		if (!dc->model)
			continue;
		if (S.h->demo_no == 0x68 && dc->rec->kind == 0x43b && ev_flag(722))
			continue;                // 0x572a00: the shut door goes as the open one (0x572) comes
		// 0x599ab0 (stage 9): the closet scene's first Mannequin is out of the picture while James hides
		// (from 359, the Enhanced Edition's FogAdjustments.cpp; the exe has 360)
		if (S.h->demo_no == 0xe && dc->rec->kind == 0x201 && dc->rec->id == 0 && S.cur - 1.0f >= 359.0f && S.cur - 1.0f < 1696.0f)
			continue;
		float p[3];
		char_place(i, t, p);
		bool upside = mary_swap(dc->rec->kind, p);
		if (S.h->demo_no == 0x1a && dc->rec->kind == 0x42f && S.cur - 1.0f < 700.0f)
			p[1] += 500.0f;                // 0x591a40: the ball is under the floor until it is wanted
		Mat4 model, mv;
		mat4_identity(&model);
		mat4_translate(&model, p[0], p[1], p[2]);
		mat4_rotate_y(&model, (float)M_PI);
		if (upside)
			mat4_rotate_x(&model, (float)M_PI);
		mat4_mul(&mv, view, &model);
		gfx_modelview(&mv);
		float mf = pose_char(dc);
		morph_char(dc, mf);
		float k = char_light(dc);
		chrlight_at(p, player_kind(dc->rec->kind));
		if (s_light_hook && k != 1.0f)
			s_light_hook(k);
		// James' parts: hhl and hhh James (0x102, 0x103) by 0x540d80, lll and hll James by the
		// player's 0x52f6a0 in its event state. The port's scenes never show his weapon, and an
		// unshown weapon leaves both hands open (right 3, left 14; hhh has no hands to swap, hhl no
		// left ones). The flashlight (21) once he has it, unless it is in his hand (hand_lamp).
		int kind = dc->rec->kind;
		if (kind >= 0x100 && kind <= 0x103)
			chr_set_parts(dc->model, kind <= 0x101 ? 14 : 0, kind == 0x103 ? 0 : 3, ev_have_item(18) && !hand_lamp() ? 21 : 0);
		// Pyramid Head (0x208) has no knife in the apartment closet scene: red.mdl's blade is its part 3, on
		// bone 36. The port's own rule, from the console test; the PC's way of hiding it isn't traced
		// (0x53d3f0 clears his +0x19c through 0x4a56d0)
		if (kind == 0x208) {
			memset(dc->model->parts, 0xff, sizeof dc->model->parts);
			if (!strcmp(s_scene_name, "sankaku"))
				dc->model->parts[0] &= ~(1u << 3);
		}
		if (p[1] < 40000.0f && !upside)
			char_shadow(dc, &model, p);
		chr_ray_skip((kind >= 0x100 && kind <= 0x103) || (kind == 0x418 && hand_lamp()));   // the lamp's own
		chr_draw(dc->model);
		chr_ray_skip(false);
		Mat4 reflect;
		if (mirror_kind(kind) && demo_mirror(p, &reflect)) {
			Mat4 mirrored, mmv;
			mat4_mul(&mirrored, &reflect, &model);
			mat4_mul(&mmv, view, &mirrored);
			gfx_modelview(&mmv);
			chr_set_mirrored(true);
			chr_draw(dc->model);
			chr_set_mirrored(false);
		}
		if (s_light_hook && k != 1.0f)
			s_light_hook(1.0f);
	}
}

bool demo_has_kind(int kind)
{
	if (!S.active)
		return false;
	for (int i = 0; i < S.n_chars; i++)
		if (S.chars[i].model && S.chars[i].rec->kind == kind)
			return true;
	return false;
}

// 0x4a0b30: for each character of the script, 0x537950(kind, id) looks for a chara the game already has and
// 0x48fcc0 creates one only when it finds none; the scene then owns it, its place and turn written every frame
// (0x4a0f30, +0x1c..+0x30) and its motion at every 0x11 key (0x49f7e0), whatever its show flag (0x950be4,
// read by nothing). A chara the stage's code placed is therefore the scene's while the scene runs.
bool demo_takes_chara(int kind, int id)
{
	if (!S.active)
		return false;
	for (int i = 0; i < S.n_chars; i++)
		if (S.chars[i].model && S.chars[i].rec->kind == kind && S.chars[i].rec->id == id)
			return true;
	return false;
}

bool demo_has_james(void)
{
	if (!S.active)
		return false;
	for (int i = 0; i < S.n_chars; i++)
		if (S.chars[i].model && player_kind(S.chars[i].rec->kind))
			return true;
	return false;
}

const char* demo_subtitle(int* serial)
{
	if (serial)
		*serial = S.msg_serial * 4096 + Q.serial;
	if (S.active && S.msg_text)
		return S.msg_text;
	return Q.text;
}

const char* demo_status(void)
{
	if (S.active)
		return S.status;
	return Q.voice_on ? "demo voice track" : "demo -";
}
