#pragma once
#include "vita/gfx.h"

// Skinned character (S3C v2) and its animations (S3A v1), see tools/sh2conv/chr.py.

#define CHR_PALETTE_MAX 28
#define CHR_VERTEX_SIZE 32
#define CHR_MAX_BONES 96
#define CHR_MAX_TEX 8

typedef struct { float m[3][4]; } Mtx34;   // row-major 3x4 affine

typedef struct {
	// flags: bit0 texture alpha, bit1 transparent part, bit2 cull back faces, bits 8..15 the pose
	u32 texture_slot, first_index, index_count, flags, palette_count;
	u8 palette[CHR_PALETTE_MAX];
	u16* indices;     // an allocation of their own
} ChrDraw;

typedef struct {
	s16 rot[3];
	u16 flags;        // bit0 rotation, bit1 translation
	float trans[3];
} AnmKey;

typedef struct {
	u32 bones, frames;
	AnmKey* keys;     // frames * bones
} Anim;

typedef struct {
	char name[16];
	u32 start, end;
	bool loop;
} AnimClip;

typedef struct {
	u32 n_bones, n_draws, n_vertices, n_textures;
	float bbox_min[3], bbox_max[3];
	u8 parents[CHR_MAX_BONES];
	Mtx34 inv_bind[CHR_MAX_BONES];
	Mtx34 bind_local[CHR_MAX_BONES];
	ChrDraw* draws;
	void* vertices;   // gfx_alloc
	Texture tex[CHR_MAX_TEX];
	bool tex_ok[CHR_MAX_TEX];
	Mtx34 skin[CHR_MAX_BONES];   // current pose: world * inv_bind
	void* kg1;                   // <name>.kg1 shadow model (shadow.c), NULL when there is none
	u32 kg1_size;
	float (*ball)[4];            // per bone: a ball round its vertices in the bind pose (chr_ray_set), r < 0 none
	u32 parts[4];                // poses drawn, one bit each (draw flags bits 8..15); all at load
} Character;

bool chr_load(Character* c, const char* dir, const char* name, char* err, size_t errlen);
void chr_free(Character* c);
// A shadow model from another file in place of <name>.kg1 (the PC pairs some models with another's:
// James' hll_jms and lll_jms with hhh_jms.kg1). False when it cannot be read.
bool chr_load_kg1(Character* c, const char* path);
bool chr_load_kg1_maria(Character* c, const char* path);   // hhh_mar.kg1 on the 36 bones of lll_mar and lxx_mar
// A model loaded during a door gets its textures from their 512 level (stream.h stream_set_draft),
// so the black screen lasts no longer than it did; once the room shows, chr_refine reads each whole
// file and swaps it in, one a frame, at the same place in the Character (main thread, between
// frames). chr_reap frees what was swapped out, after gfx_begin.
void chr_refine(void);
void chr_reap(void);
bool anim_load(Anim* a, const char* path);
void anim_free(Anim* a);

// Poses the character at a (fractional) frame; frames are blended linearly.
void chr_pose(Character* c, const Anim* a, float frame);
// A two-key Anim with each bone's own weight between them (w[bone], 0 key 0 .. 1 key 1): demo.c's
// scene motions, whose bones each keep keys of their own
void chr_pose_weighted(Character* c, const Anim* a, const float* w);
// The same for a frame of the looping clip start..end: past its last frame it blends back to start
// (0x551820). end <= start: no loop, as chr_pose.
void chr_pose_loop(Character* c, const Anim* a, float frame, int start, int end);

// Crossfades between clips, as the PC's anime interpolation does (0x551820 with the modes 0x538920
// sets): when a clip starts, chr_blend_start keeps the pose shown last and chr_pose_blend mixes it
// into the new clip's pose over `seconds`. Time based, so it is the same at any frame rate.
typedef struct {
	Mtx34 from[CHR_MAX_BONES], last[CHR_MAX_BONES];   // local transforms
	float t, dur;
	// The looping clip the frame given to chr_pose_blend is in (see chr_pose_loop); end <= start:
	// none. upper_loop_* the same for upper_frame. Set before each chr_pose_blend.
	int loop_start, loop_end, upper_loop_start, upper_loop_end;
	bool have_last;
	const Anim* sync;                                  // see chr_blend_start_sync
	float sync_from, sync_to, sync_len;
	// The head turned on top of the clip (James looking at what is near, 0x535720): yaw (left
	// positive) and pitch (up positive) in model space, the head bone taking all of it and the
	// neck bone `neck_share` more. Bones < 0: none.
	int look_head, look_neck;
	float look_yaw, look_pitch, neck_share;
	// The upper body on another clip (the PC plays a character's two body parts on their own
	// anime, 0x539140 part 1 the upper and 2 the lower): every bone under the root bone upper_root
	// takes upper_anim at upper_frame, the rest the clip given to chr_pose_blend. upper_root < 0 or
	// upper_anim NULL: one clip for all.
	int upper_root;
	const Anim* upper_anim;
	float upper_frame;
} ChrBlend;
void chr_blend_start(ChrBlend* b, float seconds);
// The PC's mode 10 (walk, run and strafe clips into each other): the old clip, starting at frame
// from_start of anim a, keeps playing in step with the new one (starting at to_start, both len
// frames long) while it fades out, so the feet do not stop.
void chr_blend_start_sync(ChrBlend* b, const Anim* a, float from_start, float to_start, float len, float seconds);
void chr_pose_blend(Character* c, const Anim* a, float frame, ChrBlend* b, float dt);

// Draws it where gfx_modelview puts it, lit by gfx_lights.
void chr_draw(Character* c);
// The same with one texture on all of it, unlit and tinted (0xRRGGBB): a television's picture.
void chr_draw_screen(Character* c, Texture* tex, u32 rgb);
// Drawn through a reflection the triangles turn the other way: culling follows (demo_mirror).
void chr_set_mirrored(bool on);

// Whether anything drawn by chr_draw stands before a point: `to`, in view space, set before the frame's
// models are drawn (NULL: no test); each chr_draw then tries the opaque triangles it draws against the
// line from the eye to it, unless chr_ray_skip is on. For the lens flare, whose lamp the PC tests against
// its depth buffer (0x511170).
void chr_ray_set(const float to[3]);
void chr_ray_skip(bool on);
bool chr_ray_blocked(void);

// The parts a model swaps (0x50dfc0): pose 0 is always drawn, and of the rest only the three given,
// such as James' right hand, left hand and the flashlight on his chest. A model nobody sets keeps
// all of its parts.
void chr_set_parts(Character* c, int a, int b, int d);
