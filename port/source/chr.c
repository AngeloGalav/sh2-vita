#include "chr.h"
#include "camray.h"
#include "sdio.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stream.h"
#include "t3xcap.h"

typedef struct {
	char magic[4];
	u32 version, bones, draws, vertices, indices, textures;
	float bbox_min[3], bbox_max[3];
	u32 ofs_parents, ofs_inv_bind, ofs_bind_local, ofs_draws, ofs_vertices, ofs_indices, ofs_textures;
} S3CHeader;

static void* read_file(const char* path, long* size)
{
	bool asked = stream_file_state(path) >= 0;
	void* pre = stream_take_file(path, size);   // read ahead for a door (main.c warp_prefetch)
	if (pre || asked)
		return pre;                  // asked for and still NULL: the reader found no such file
	FILE* f = sys_open(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	*size = ftell(f);
	fseek(f, 0, SEEK_SET);
	void* d = malloc(*size);
	if (d && sd_fread(d, *size, f) != (size_t)*size) {
		free(d);
		d = NULL;
	}
	fclose(f);
	return d;
}

// Packs converted before the draw flags kept the pose index have none. The models whose parts the PC
// swaps are the same files in every copy of the game, and their draws follow the .mdl's primitives
// one for one, so the parts can be told apart without a repack. Per model: the draws that are parts,
// the pose each one is and the first bone of its palette, which checks the layout. James (lll, hll):
// 11 right hands (poses 3..13, bones 34 and 35), 7 left hands (14..20, bones 33 and 40) and the
// flashlight's two draws (21, on bone 3); hhl James has the right hands and the flashlight, hhh James
// only the flashlight; Born From a Wish Maria (lxx_mar) her hands and what they hold (3..7).
typedef struct { u8 draw, pose, bone; } LayoutPart;
typedef struct {
	const char* name;
	u16 draws, bones;
	LayoutPart part[24];
} PartsLayout;

#define HANDS(d) \
	{ d, 3, 34 }, { d + 1, 4, 34 }, { d + 2, 5, 34 }, { d + 3, 6, 34 }, { d + 4, 7, 34 }, { d + 5, 8, 34 }, \
	{ d + 6, 9, 34 }, { d + 7, 10, 34 }, { d + 8, 11, 34 }, { d + 9, 12, 34 }, { d + 10, 13, 34 }
#define LEFT_HANDS(d) \
	{ d, 14, 33 }, { d + 1, 15, 33 }, { d + 2, 16, 33 }, { d + 3, 17, 33 }, { d + 4, 18, 33 }, \
	{ d + 5, 19, 33 }, { d + 6, 20, 33 }
static const PartsLayout LAYOUTS[] = {
	{ "hll_jms", 31, 41, { HANDS(6), LEFT_HANDS(17), { 25, 21, 3 }, { 26, 21, 3 } } },
	{ "lll_jms", 31, 41, { HANDS(5), LEFT_HANDS(16), { 25, 21, 3 }, { 26, 21, 3 } } },
	{ "hhl_jms", 25, 56, { HANDS(7), { 19, 21, 3 }, { 20, 21, 3 } } },
	{ "hhh_jms", 15, 71, { { 9, 21, 3 }, { 10, 21, 3 } } },
	{ "lxx_mar", 31, 36, { { 9, 3, 32 }, { 10, 4, 32 }, { 11, 5, 32 }, { 12, 6, 30 }, { 16, 4, 32 }, { 17, 5, 32 },
	                       { 18, 7, 30 } } },
};
#undef HANDS
#undef LEFT_HANDS

static void parts_from_layout(Character* c, const char* name)
{
	const PartsLayout* l = NULL;
	for (u32 i = 0; i < sizeof LAYOUTS / sizeof LAYOUTS[0]; i++)
		if (!strcmp(name, LAYOUTS[i].name))
			l = &LAYOUTS[i];
	if (!l || c->n_draws != l->draws || c->n_bones != l->bones)
		return;
	for (u32 i = 0; i < c->n_draws; i++)
		if (c->draws[i].flags >> 8)
			return;                      // the pack has them
	const LayoutPart* p;
	for (p = l->part; p < l->part + 24 && p->pose; p++)
		if (!c->draws[p->draw].palette_count || c->draws[p->draw].palette[0] != p->bone)
			return;
	for (p = l->part; p < l->part + 24 && p->pose; p++)
		c->draws[p->draw].flags |= (u32)p->pose << 8;
}

static void tex_setup(Texture* t)
{
	tex_repeat(t, true);
	tex_blend_levels(t, true);
}

// ---------------------------------------------------------------- drafts (chr.h chr_refine)

#define DRAFT_MAX 48
static struct { Character* c; int i; bool asked; char path[112]; } s_draft[DRAFT_MAX];
static int s_ndraft;
static Texture s_retired[4];
static int s_nretired;

static void draft_add(Character* c, int i, const char* path)
{
	if (s_ndraft == DRAFT_MAX)
		return;                          // stays at its 512 level
	s_draft[s_ndraft].c = c;
	s_draft[s_ndraft].i = i;
	s_draft[s_ndraft].asked = false;
	snprintf(s_draft[s_ndraft].path, sizeof s_draft[0].path, "%.111s", path);
	s_ndraft++;
}

static void draft_forget(const Character* c)
{
	for (int k = 0; k < s_ndraft;)
		if (s_draft[k].c == c)
			s_draft[k] = s_draft[--s_ndraft];
		else
			k++;
}

void chr_reap(void)
{
	for (int i = 0; i < s_nretired; i++)
		tex_free(&s_retired[i]);
	s_nretired = 0;
}

void chr_refine(void)
{
	for (int k = 0; k < s_ndraft; k++) {
		if (!s_draft[k].asked) {
			if (stream_file_state(s_draft[k].path) == -2) {
				s_draft[k] = s_draft[--s_ndraft];   // no reader thread: it stays at its 512 level
				return;
			}
			stream_want_file(s_draft[k].path);
			s_draft[k].asked = true;
			continue;
		}
		int st = stream_file_state(s_draft[k].path);
		if (st == 0)
			continue;
		if (st < 0) {                    // dropped (a full queue, a warp): asked again
			s_draft[k].asked = false;
			continue;
		}
		long n = 0;
		u8* d = stream_take_file(s_draft[k].path, &n);
		Character* c = s_draft[k].c;
		int i = s_draft[k].i;
		s_draft[k] = s_draft[--s_ndraft];
		Texture t;
		bool ok = d && s_nretired < 4 && tex_load(&t, d, n);
		free(d);
		if (ok) {
			tex_setup(&t);
			s_retired[s_nretired++] = c->tex[i];   // the frame in flight may still sample it
			c->tex[i] = t;
		}
		return;                          // one swap a frame
	}
}

// Each bone's ball for chr_ray_set: round the middle of the box of the vertices that follow it, a little
// larger for the faces the scenes move
static void balls_make(Character* c, const u8* vertices)
{
	float (*lo)[3] = malloc(2 * CHR_MAX_BONES * sizeof *lo), (*hi)[3] = lo + CHR_MAX_BONES;
	c->ball = malloc((c->n_bones ? c->n_bones : 1) * sizeof *c->ball);
	if (!lo || !c->ball) {
		free(lo), free(c->ball);
		c->ball = NULL;                  // it hides no lamp
		return;
	}
	for (int b = 0; b < CHR_MAX_BONES; b++)
		for (int k = 0; k < 3; k++)
			lo[b][k] = 1e30f, hi[b][k] = -1e30f;
	for (u32 i = 0; i < c->n_draws; i++) {
		const ChrDraw* w = &c->draws[i];
		for (u32 n = 0; n < w->index_count; n++) {
			const u8* v = vertices + w->indices[n] * CHR_VERTEX_SIZE;
			float x[3];
			memcpy(x, v, sizeof x);
			for (int j = 0; j < 4; j++) {
				u32 slot = v[20 + j] / 3;
				if (!v[24 + j] || slot >= w->palette_count || w->palette[slot] >= c->n_bones)
					continue;
				int b = w->palette[slot];
				for (int k = 0; k < 3; k++)
					lo[b][k] = fminf(lo[b][k], x[k]), hi[b][k] = fmaxf(hi[b][k], x[k]);
			}
		}
	}
	for (u32 b = 0; b < c->n_bones; b++) {
		float r2 = 0.0f;
		for (int k = 0; k < 3; k++) {
			c->ball[b][k] = (lo[b][k] + hi[b][k]) * 0.5f;
			r2 += (hi[b][k] - lo[b][k]) * (hi[b][k] - lo[b][k]) * 0.25f;
		}
		c->ball[b][3] = lo[b][0] > hi[b][0] ? -1.0f : sqrtf(r2) * 1.1f + 5.0f;
	}
	free(lo);
}

static bool load(Character* c, const char* dir, const char* name, char* err, size_t errlen)
{
	memset(c, 0, sizeof *c);
	char path[256];
	snprintf(path, sizeof path, "%s/%s.s3c", dir, name);
	long size;
	u8* d = read_file(path, &size);
	if (!d) {
		snprintf(err, errlen, "cannot read %s", path);
		return false;
	}
	S3CHeader* h = (S3CHeader*)d;
	if (memcmp(h->magic, "S3C1", 4) || h->version != 2 || h->bones > CHR_MAX_BONES || h->textures > CHR_MAX_TEX) {
		free(d);
		snprintf(err, errlen, "%s: unsupported S3C", path);
		return false;
	}
	c->n_bones = h->bones;
	c->n_draws = h->draws;
	c->n_vertices = h->vertices;
	c->n_textures = h->textures;
	memcpy(c->bbox_min, h->bbox_min, sizeof c->bbox_min);
	memcpy(c->bbox_max, h->bbox_max, sizeof c->bbox_max);
	memcpy(c->parents, d + h->ofs_parents, h->bones);
	memcpy(c->inv_bind, d + h->ofs_inv_bind, h->bones * sizeof(Mtx34));
	memcpy(c->bind_local, d + h->ofs_bind_local, h->bones * sizeof(Mtx34));

	c->vertices = gfx_alloc(h->vertices * CHR_VERTEX_SIZE);
	c->draws = calloc(h->draws ? h->draws : 1, sizeof(ChrDraw));
	if (!c->vertices || !c->draws) {
		free(d);
		chr_free(c);
		snprintf(err, errlen, "out of memory");
		return false;
	}
	memcpy(c->vertices, d + h->ofs_vertices, h->vertices * CHR_VERTEX_SIZE);
	const u16* idx = (const u16*)(d + h->ofs_indices);
	const u8* dr = d + h->ofs_draws;
	for (u32 i = 0; i < h->draws; i++, dr += 48) {
		ChrDraw* cd = &c->draws[i];
		memcpy(cd, dr, 20 + CHR_PALETTE_MAX);
		cd->indices = gfx_alloc(cd->index_count * sizeof(u16));
		if (!cd->indices) {
			free(d);
			chr_free(c);
			snprintf(err, errlen, "out of memory (indices)");
			return false;
		}
		memcpy(cd->indices, idx + cd->first_index, cd->index_count * sizeof(u16));
	}
	const u32* tex_ids = (const u32*)(d + h->ofs_textures);
	for (u32 i = 0; i < h->textures; i++) {
		snprintf(path, sizeof path, "%s/tex/%08lx.t3x", dir, (unsigned long)tex_ids[i]);
		long tsize = 0;
		bool draft = false;
		void* blob = stream_take_file_ex(path, &tsize, &draft);
		if (!blob) {
			FILE* f = sys_open(path, "rb");
			if (!f) {
				sys_log("%s not found, for %s", path, name);
				continue;
			}
			blob = t3x_read_capped(f, TEX_MAX_CHR, &tsize, NULL);
			fclose(f);
		}
		bool ok = blob && tex_load(&c->tex[i], blob, tsize);
		free(blob);
		if (!ok) {
			sys_log("%s not loaded, for %s", path, name);
			continue;
		}
		tex_setup(&c->tex[i]);
		c->tex_ok[i] = true;
		if (draft)
			draft_add(c, i, path);
	}
	const u8* d_vertices = d + h->ofs_vertices;
	snprintf(path, sizeof path, "%s/%s.kg1", dir, name);   // shadow model, optional (shadow.c)
	long kg1_size = 0;
	c->kg1 = read_file(path, &kg1_size);
	c->kg1_size = c->kg1 ? (u32)kg1_size : 0;
	for (u32 b = 0; b < c->n_bones; b++)   // bind pose until the first chr_pose
		for (int r = 0; r < 3; r++)
			for (int k = 0; k < 4; k++)
				c->skin[b].m[r][k] = (r == k) ? 1.0f : 0.0f;
	memset(c->parts, 0xff, sizeof c->parts);
	parts_from_layout(c, name);
	balls_make(c, d_vertices);
	free(d);
	return true;
}

bool chr_load(Character* c, const char* dir, const char* name, char* err, size_t errlen)
{
	bool ok = load(c, dir, name, err, errlen);
	if (!ok)                             // always in the log: a character or a thing not seen
		sys_log("model %s not loaded: %s (%u KB free)", name, err, (unsigned)(sys_mem_free() >> 10));
	return ok;
}

void chr_set_parts(Character* c, int a, int b, int d)
{
	memset(c->parts, 0, sizeof c->parts);
	c->parts[0] = 1;
	c->parts[a >> 5] |= 1u << (a & 31);
	c->parts[b >> 5] |= 1u << (b & 31);
	c->parts[d >> 5] |= 1u << (d & 31);
}

bool chr_load_kg1(Character* c, const char* path)
{
	long size = 0;
	void* d = read_file(path, &size);
	if (!d)
		return false;
	free(c->kg1);
	c->kg1 = d;
	c->kg1_size = (u32)size;
	return true;
}

// hhh_mar.kg1 hangs its parts on the 73 bones of the scenes' Maria. The game's two (lll_mar, lxx_mar) have 36: the
// first 20 are the same, the arms, hands and feet come later in the scenes' (paired here by their bind matrices,
// which are equal). James' hhh_jms.kg1 needs none: hll_jms numbers its bones alike.
bool chr_load_kg1_maria(Character* c, const char* path)
{
	static const u8 BONES[][2] = { { 27, 20 }, { 29, 21 }, { 30, 22 }, { 32, 23 }, { 38, 29 }, { 39, 30 }, { 40, 31 }, { 41, 32 } };
	if (!chr_load_kg1(c, path))
		return false;
	u8* d = c->kg1;
	u32 o = 16;
	for (int k = c->kg1_size >= 16 ? *(const s16*)(d + 4) : 0; k > 0 && o + 0x60 <= c->kg1_size; k--) {
		s16* bone = (s16*)(d + o + 4);
		for (u32 i = 0; i < sizeof BONES / sizeof *BONES; i++)
			if (*bone == BONES[i][0]) {
				*bone = BONES[i][1];
				break;
			}
		int geos = *(const s16*)(d + o + 6);
		for (o += 0x60; geos > 0 && o + 16 <= c->kg1_size; geos--)
			o += 16u * (u32)*(const s16*)(d + o + 6);
	}
	return true;
}

void chr_free(Character* c)
{
	draft_forget(c);
	if (c->draws)
		for (u32 i = 0; i < c->n_draws; i++)
			if (c->draws[i].indices)
				gfx_free(c->draws[i].indices);
	free(c->draws);
	if (c->vertices)
		gfx_free(c->vertices);
	for (u32 i = 0; i < CHR_MAX_TEX; i++)
		if (c->tex_ok[i])
			tex_free(&c->tex[i]);
	free(c->kg1);
	free(c->ball);
	memset(c, 0, sizeof *c);
}

bool anim_load(Anim* a, const char* path)
{
	memset(a, 0, sizeof *a);
	long size;
	u8* d = read_file(path, &size);
	if (!d)
		return false;
	if (memcmp(d, "S3A1", 4) || size < 16) {
		free(d);
		return false;
	}
	u32 bones = ((u32*)d)[2], frames = ((u32*)d)[3];
	if ((long)(16 + (u64)bones * frames * sizeof(AnmKey)) > size) {
		free(d);
		return false;
	}
	a->bones = bones;
	a->frames = frames;
	a->keys = malloc((size_t)bones * frames * sizeof(AnmKey));
	if (a->keys)
		memcpy(a->keys, d + 16, (size_t)bones * frames * sizeof(AnmKey));
	free(d);
	return a->keys != NULL;
}

void anim_free(Anim* a)
{
	free(a->keys);
	memset(a, 0, sizeof *a);
}

// R = Rz * Ry * Rx (Euler order ZYX), angles in 4.12 fixed-point radians
static void euler_zyx(float out[3][3], const s16 r[3])
{
	float x = r[0] / 4096.0f, y = r[1] / 4096.0f, z = r[2] / 4096.0f;
	float cx = cosf(x), sx = sinf(x), cy = cosf(y), sy = sinf(y), cz = cosf(z), sz = sinf(z);
	out[0][0] = cz * cy; out[0][1] = cz * sy * sx - sz * cx; out[0][2] = cz * sy * cx + sz * sx;
	out[1][0] = sz * cy; out[1][1] = sz * sy * sx + cz * cx; out[1][2] = sz * sy * cx - cz * sx;
	out[2][0] = -sy;     out[2][1] = cy * sx;                out[2][2] = cy * cx;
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

static void local_of(Mtx34* L, const Character* c, const AnmKey* k, u32 b)
{
	*L = c->bind_local[b];
	if (k && (k->flags & 1)) {
		float R[3][3];
		euler_zyx(R, k->rot);
		for (int i = 0; i < 3; i++)
			for (int j = 0; j < 3; j++)
				L->m[i][j] = R[i][j];
	}
	if (k && (k->flags & 2))
		for (int i = 0; i < 3; i++)
			L->m[i][3] = k->trans[i];
}

// The local (parent-relative) transforms of every bone at a fractional frame; frames are blended
// linearly. A looping clip (lo..hi, hi > lo) blends its last frame back to its first, as the PC's
// anime step does (0x551820 mode 1: the next key after the end is the clip's start), never on into
// the clip stored after it. False when the animation does not fit the model (the bind pose is used then).
static const float* s_bone_w;     // chr_pose_weighted: each bone's weight between keys 0 and 1

static bool pose_locals(const Character* c, const Anim* a, float frame, int lo, int hi, Mtx34* out)
{
	if (!a || !a->keys || a->bones != c->n_bones) {
		for (u32 b = 0; b < c->n_bones; b++)
			out[b] = c->bind_local[b];
		return false;
	}
	if (frame < 0) frame = 0;
	u32 f0 = (u32)frame;
	if (f0 >= a->frames) f0 = a->frames - 1;
	u32 f1 = f0 + 1 < a->frames ? f0 + 1 : f0;
	if (hi > lo && lo >= 0 && f0 == (u32)hi && (u32)hi < a->frames)
		f1 = (u32)lo;
	float t = frame - (float)f0;
	for (u32 b = 0; b < c->n_bones; b++) {
		Mtx34 L0, L1, L;
		local_of(&L0, c, &a->keys[f0 * a->bones + b], b);
		if (s_bone_w)
			t = s_bone_w[b];
		if (t > 0.001f && f1 != f0) {
			// blend matrices then re-orthonormalise the rotation (cheap and adequate for 30 fps keys)
			local_of(&L1, c, &a->keys[f1 * a->bones + b], b);
			for (int i = 0; i < 3; i++)
				for (int j = 0; j < 4; j++)
					L.m[i][j] = L0.m[i][j] + (L1.m[i][j] - L0.m[i][j]) * t;
			for (int j = 0; j < 3; j++) {
				float n = sqrtf(L.m[0][j] * L.m[0][j] + L.m[1][j] * L.m[1][j] + L.m[2][j] * L.m[2][j]);
				if (n > 1e-6f)
					for (int i = 0; i < 3; i++)
						L.m[i][j] /= n;
			}
		} else {
			L = L0;
		}
		out[b] = L;
	}
	return true;
}

// world = R(about the bone's joint) * world, so the bone and everything below it turn
static void turn_about_joint(Mtx34* w, float yaw, float pitch)
{
	float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
	// R = Ry(yaw) * Rx(pitch); Rx(p) tips +z towards -y (up, Y points down), Ry turns +z towards +x
	float R[3][3] = {
		{ cy, sy * sp, sy * cp },
		{ 0.0f, cp, -sp },
		{ -sy, cy * sp, cy * cp },
	};
	Mtx34 o = *w;
	for (int i = 0; i < 3; i++)
		for (int j = 0; j < 3; j++)
			o.m[i][j] = R[i][0] * w->m[0][j] + R[i][1] * w->m[1][j] + R[i][2] * w->m[2][j];
	*w = o;      // the joint (column 3) stays where it is
}

static void pose_finish_look(Character* c, const Mtx34* local, const ChrBlend* look)
{
	static Mtx34 world[CHR_MAX_BONES];
	for (u32 b = 0; b < c->n_bones; b++) {
		if (c->parents[b] == 255) world[b] = local[b];
		else mul34(&world[b], &world[c->parents[b]], &local[b]);
		if (look && (look->look_yaw != 0.0f || look->look_pitch != 0.0f)) {
			if ((int)b == look->look_neck)
				turn_about_joint(&world[b], look->look_yaw * look->neck_share, look->look_pitch * look->neck_share);
			else if ((int)b == look->look_head)
				turn_about_joint(&world[b], look->look_yaw * (1.0f - look->neck_share),
				                 look->look_pitch * (1.0f - look->neck_share));
		}
		mul34(&c->skin[b], &world[b], &c->inv_bind[b]);
	}
}

static void pose_finish(Character* c, const Mtx34* local) { pose_finish_look(c, local, NULL); }

void chr_pose_loop(Character* c, const Anim* a, float frame, int start, int end)
{
	static Mtx34 local[CHR_MAX_BONES];
	pose_locals(c, a, frame, start, end, local);
	pose_finish(c, local);
}

void chr_pose(Character* c, const Anim* a, float frame) { chr_pose_loop(c, a, frame, 0, 0); }

void chr_pose_weighted(Character* c, const Anim* a, const float* w)
{
	s_bone_w = w;
	chr_pose_loop(c, a, 0.0f, 0, 0);
	s_bone_w = NULL;
}

// a + (b - a) * w for a rotation and translation, then Gram-Schmidt so the result stays a rotation
// even when the two are far apart (lerping matrices alone would shear and shrink the bone).
static void mix34(Mtx34* o, const Mtx34* a, const Mtx34* b, float w)
{
	for (int i = 0; i < 3; i++)
		for (int j = 0; j < 4; j++)
			o->m[i][j] = a->m[i][j] + (b->m[i][j] - a->m[i][j]) * w;
	float x[3] = { o->m[0][0], o->m[1][0], o->m[2][0] }, y[3] = { o->m[0][1], o->m[1][1], o->m[2][1] };
	float n = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
	if (n < 1e-6f) {
		*o = w < 0.5f ? *a : *b;
		return;
	}
	for (int i = 0; i < 3; i++)
		x[i] /= n;
	float d = x[0] * y[0] + x[1] * y[1] + x[2] * y[2];
	for (int i = 0; i < 3; i++)
		y[i] -= d * x[i];
	n = sqrtf(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
	if (n < 1e-6f) {
		*o = w < 0.5f ? *a : *b;
		return;
	}
	for (int i = 0; i < 3; i++)
		y[i] /= n;
	float z[3] = { x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0] };
	for (int i = 0; i < 3; i++)
		o->m[i][0] = x[i], o->m[i][1] = y[i], o->m[i][2] = z[i];
}

void chr_blend_start(ChrBlend* b, float seconds)
{
	b->sync = NULL;
	if (!b->have_last || seconds <= 0.0f) {
		b->t = b->dur = 0.0f;
		return;
	}
	// a blend that starts while another runs leaves from the mixed pose shown last
	memcpy(b->from, b->last, sizeof b->from);
	b->t = 0.0f;
	b->dur = seconds;
}

void chr_blend_start_sync(ChrBlend* b, const Anim* a, float from_start, float to_start, float len, float seconds)
{
	chr_blend_start(b, seconds);
	if (b->dur > 0.0f && len > 0.0f) {
		b->sync = a;
		b->sync_from = from_start;
		b->sync_to = to_start;
		b->sync_len = len;
	}
}

void chr_pose_blend(Character* c, const Anim* a, float frame, ChrBlend* b, float dt)
{
	static Mtx34 local[CHR_MAX_BONES], upper[CHR_MAX_BONES];
	pose_locals(c, a, frame, b->loop_start, b->loop_end, local);
	if (b->upper_root >= 0 && b->upper_root < (int)c->n_bones && b->upper_anim &&
	    pose_locals(c, b->upper_anim, b->upper_frame, b->upper_loop_start, b->upper_loop_end, upper)) {
		for (u32 i = 0; i < c->n_bones; i++) {
			u32 r = i;
			for (int k = 0; k < CHR_MAX_BONES && c->parents[r] != 255; k++)
				r = c->parents[r];
			if ((int)r == b->upper_root)
				local[i] = upper[i];
		}
	}
	if (b->t < b->dur) {
		b->t += dt;
		float w = b->t >= b->dur ? 1.0f : b->t / b->dur;
		if (b->sync) {
			float rel = fmodf(frame - b->sync_to, b->sync_len);
			if (rel < 0.0f)
				rel += b->sync_len;
			pose_locals(c, b->sync, b->sync_from + rel, (int)b->sync_from,
			            (int)(b->sync_from + b->sync_len) - 1, b->from);
		}
		for (u32 i = 0; i < c->n_bones; i++)
			mix34(&local[i], &b->from[i], &local[i], w);
	}
	memcpy(b->last, local, sizeof(Mtx34) * c->n_bones);
	b->have_last = true;
	pose_finish_look(c, local, b);
}

static bool s_mirrored;
void chr_set_mirrored(bool on) { s_mirrored = on; }

static Texture* s_screen;
static u32 s_screen_rgb;

void chr_draw_screen(Character* c, Texture* tex, u32 rgb)
{
	s_screen = tex, s_screen_rgb = rgb;
	chr_draw(c);
	s_screen = NULL;
}

// ---------------------------------------------------------------- the line to the lamp (chr.h chr_ray_set)

static struct { bool on, skip, hit; float to[3]; } s_ray;

void chr_ray_set(const float to[3])
{
	s_ray.on = to != NULL, s_ray.hit = false;
	if (to)
		memcpy(s_ray.to, to, sizeof s_ray.to);
}

void chr_ray_skip(bool on) { s_ray.skip = on; }
bool chr_ray_blocked(void) { return s_ray.hit; }

static void ray_test(const Character* c)
{
	// eye and lamp in the model's space: the modelview is a turn, a place and one scale
	Mat4 m;
	gfx_modelview_get(&m);
	float s2 = m.r[0].x * m.r[0].x + m.r[1].x * m.r[1].x + m.r[2].x * m.r[2].x, o[3], d[3];
	if (s2 < 1e-9f || !c->ball)
		return;
	for (int k = 0; k < 3; k++) {
		o[k] = d[k] = 0.0f;
		for (int i = 0; i < 3; i++)
			o[k] -= m.r[i].c[k] * m.r[i].w / s2, d[k] += m.r[i].c[k] * s_ray.to[i] / s2;
	}
	float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
	if (dd < 1e-9f)
		return;
	bool near[CHR_MAX_BONES], any = false;
	for (u32 b = 0; b < c->n_bones; b++) {
		const float* q = c->ball[b];
		near[b] = false;
		if (q[3] < 0.0f)
			continue;
		float v[3], t = 0.0f, e = 0.0f;
		for (int k = 0; k < 3; k++) {
			const float* r = c->skin[b].m[k];
			v[k] = r[0] * q[0] + r[1] * q[1] + r[2] * q[2] + r[3] - o[k];
			t += v[k] * d[k] / dd;
		}
		t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
		for (int k = 0; k < 3; k++)
			e += (v[k] - t * d[k]) * (v[k] - t * d[k]);
		near[b] = e < q[3] * q[3];
		any = any || near[b];
	}
	if (!any)
		return;
	for (u32 i = 0; i < c->n_draws; i++) {
		const ChrDraw* w = &c->draws[i];
		u32 pose = w->flags >> 8 & 0xff;
		if ((w->flags & 2) || !(c->parts[pose >> 5] >> (pose & 31) & 1))
			continue;
		bool here = false;
		for (u32 s = 0; s < w->palette_count; s++)
			here = here || near[w->palette[s]];
		for (u32 n = 0; here && n + 2 < w->index_count; n += 3) {
			const u8* v[3];
			bool close = false;
			for (int j = 0; j < 3; j++) {
				v[j] = (const u8*)c->vertices + w->indices[n + j] * CHR_VERTEX_SIZE;
				for (int k = 0; k < 4; k++)
					close = close || (v[j][24 + k] && near[w->palette[v[j][20 + k] / 3]]);
			}
			if (!close)
				continue;
			float p[3][3] = { { 0 } };
			for (int j = 0; j < 3; j++) {
				float x[3];
				memcpy(x, v[j], sizeof x);
				for (int k = 0; k < 4; k++) {
					float g = v[j][24 + k] / 255.0f;
					const Mtx34* b = &c->skin[w->palette[v[j][20 + k] / 3]];
					for (int r = 0; g > 0.0f && r < 3; r++)
						p[j][r] += g * (b->m[r][0] * x[0] + b->m[r][1] * x[1] + b->m[r][2] * x[2] + b->m[r][3]);
				}
			}
			if (camray_tri(p[0], p[1], p[2], o, d, 1.0f) < 1.0f) {
				s_ray.hit = true;
				return;
			}
		}
	}
}

void chr_draw(Character* c)
{
	if (s_ray.on && !s_ray.skip && !s_ray.hit)
		ray_test(c);
	gfx_program(GFX_SKIN);
	gfx_vertices(c->vertices);
	gfx_blend(GFX_OPAQUE);
	// No alpha test: the PC draws its character and item models opaque. Their DXT5 alpha holds
	// gloss and specular masks (the Lying Figure's sheath is 65 % under 0x60, James' hands 5 %),
	// so the test the port used to make from "the texture has alpha" (flags bit 0) cut holes in
	// them and all but erased some stage models.
	gfx_alpha_test(false);
	// The transparent parts (flags bit 1: hair, eyelashes, Angela's bangs) come after the opaque ones,
	// as 0x504be0 queues them after 0x501be0: blended by their texture's alpha, alpha test above 0,
	// depth tested and written (0x503450). The PC sorts their triangles far to near across the model
	// (0x503e10 into 0x1000 depth buckets, drawn by 0x503f60); the port draws them in file order.
	bool blended = false;
	const ChrDraw* prev = NULL;          // consecutive draws often have the same palette
	for (u32 n = 0; n < 2 * c->n_draws; n++) {
		u32 i = n < c->n_draws ? n : n - c->n_draws;
		const ChrDraw* d = &c->draws[i];
		if (!(d->flags & 2) != (n < c->n_draws))
			continue;
		u32 pose = d->flags >> 8 & 0xff;
		if (!(c->parts[pose >> 5] >> (pose & 31) & 1))
			continue;
		if ((d->flags & 2) && !blended) {
			gfx_blend(GFX_ALPHA);
			gfx_alpha_test(true);
			blended = true;
		}
		if (!prev || prev->palette_count < d->palette_count || memcmp(prev->palette, d->palette, d->palette_count)) {
			float rows[CHR_PALETTE_MAX * 3][4];
			for (u32 s = 0; s < d->palette_count; s++)
				memcpy(rows[s * 3], c->skin[d->palette[s]].m, sizeof(Mtx34));
			gfx_bones(rows, (int)d->palette_count);
			prev = d;
		}
		bool textured = d->texture_slot < c->n_textures && c->tex_ok[d->texture_slot];
		if (s_screen) {
			gfx_texture(s_screen);
			gfx_material(GFX_RGB_TEX_COLOUR, GFX_A_COLOUR,
			             0xff000000u | (s_screen_rgb & 0xff) << 16 | (s_screen_rgb & 0xff00) | s_screen_rgb >> 16);
		} else if (textured) {
			gfx_texture(&c->tex[d->texture_slot]);
			gfx_material(GFX_RGB_TEX_LIT, GFX_A_TEX, 0xffffffff);
		} else {
			gfx_material(GFX_RGB_LIT, GFX_A_COLOUR, 0xffffffff);
		}
		// the primitive's back face culling flag (flags bit 2), under the PC's CW cull mode (main.c)
		gfx_cull(d->flags & 4 ? (s_mirrored ? GFX_CULL_FRONT : GFX_CULL_BACK) : GFX_CULL_NONE);
		gfx_draw_indexed(d->indices, (int)d->index_count);
	}
	gfx_cull(GFX_CULL_NONE);
	if (blended) {
		gfx_blend(GFX_OPAQUE);
		gfx_alpha_test(false);
	}
}
