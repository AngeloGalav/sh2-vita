#include "gunsmoke.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

// What a gunshot leaves in the air on the PC (game/Effect/ef_common.cpp): 0x4efd70 posts one flash (effect 4,
// 0x4efb60) and three puffs of smoke (effect 5, 0x4efc00) at the muzzle; 0x4efdb0 does it for Eddie.
//  - The flash (0x4f3790, 0x4f36b0) is six sheets about the barrel, 60 degrees apart and up to 15 off, each lying
//    along the shot and opening out from it. Its alpha starts at 0x40 at the muzzle and 0 at the far end, and is
//    halved every frame from its second key on; it has three keys of 0.025 s.
//  - A puff (0x4f33e0, 0x4f3720) faces the camera, turned at random and up to a tenth of its size to a side. It
//    grows by 162.5 a second for 0.8 s while its alpha falls from 0x40, slower and slower.
// Both take their colour from the texture alone (0x5b0130: COLOROP SELECTARG2 with the texture, ALPHAOP MODULATE)
// and are laid over the picture by their alpha. The sheet is effect texture 0 (0x4ef1a0), playable0.tbn2, which
// the pack has as effect/smoke.t3x.

#define MAX_SHOT 8
#define PUFFS 3
#define STEP (1.0f / 60.0f)                 // the Enhanced Edition's frame, for what the PC does once a frame

typedef struct { float x, y, turn, size; int cell; } Puff;
typedef struct {
	float pos[3], pitch, yaw;
	float w, len, roll[6];                  // the flash
	int key; float key_t, fire;             // its key (3: over), the time in it, its alpha
	Puff puff[PUFFS];
	float t; int smoke;                     // the puffs' age and alpha (0..0x40)
	bool on;
} Shot;

static Shot s_shot[MAX_SHOT];
static int s_next;
static float s_acc;
static Texture s_tex;
static bool s_ok;
static GfxVert s_verts[MAX_SHOT * 2 * (22 * 3 + PUFFS * 6)];
static u32 s_seed = 0x3c6ef35;

static int rnd_int(void)                    // 0x448810
{
	s_seed = (s_seed * 0xc1c64e6du + 0x3039u) & 0x7fffffff;
	return (int)s_seed;
}

// 0x448910: up to a either way, the small ones far likelier the smaller b is
static float scatter(float a, float b)
{
	if (rnd_int() & 0x1000)
		a = -a;
	return ((b + 1.0f) * b / ((float)rnd_int() * 4.656613e-10f + b) - b) * a;
}

bool gunsmoke_init(const char* pack_dir)
{
	char path[256];
	snprintf(path, sizeof path, "%s/effect/smoke.t3x", pack_dir);
	return s_ok = tex_load_path(&s_tex, path);
}

void gunsmoke_clear(void)
{
	memset(s_shot, 0, sizeof s_shot);
	s_acc = 0.0f;
}

void gunsmoke_shot(int grip, const float at[3], const float dir[3])
{
	Shot* s = &s_shot[s_next];
	s_next = (s_next + 1) % MAX_SHOT;
	memset(s, 0, sizeof *s);
	s->on = true;
	memcpy(s->pos, at, sizeof s->pos);
	s->pitch = atan2f(-dir[1], hypotf(dir[0], dir[2])), s->yaw = atan2f(dir[0], dir[2]);     // 0x520e60
	s->w = grip == 2 ? 288.0f : grip == 3 ? 72.0f : 96.0f;                                   // 0x4f3790
	s->len = grip == 2 ? 96.0f : grip == 3 ? 180.0f : 144.0f;
	for (int i = 0; i < 6; i++)                                                              // 0x4ef310
		s->roll[i] = i * (6.2831853f / 6.0f) + (float)(rnd_int() % 31 - 15) * 0.0174533f;
	s->fire = 64.0f;
	float size = grip == 2 ? 180.0f : grip == 3 ? 160.0f : 130.0f;                           // 0x4f33e0
	for (int i = 0; i < PUFFS; i++) {
		Puff* p = &s->puff[i];
		p->size = size;
		p->x = scatter(size * 0.1f, size * 0.05f), p->y = scatter(size * 0.1f, size * 0.05f);
		p->turn = (float)(rnd_int() % 361 - 180) * 0.0174533f;
		p->cell = rnd_int() % 3;                                                             // 0x4f31d0
	}
	s->smoke = 64;
}

static void step(Shot* s)
{
	if (s->key < 3) {                       // 0x4ef790, 0x4f3390
		s->key_t += STEP;
		if (s->key_t >= 0.025f)
			s->key++, s->key_t = 0.0f;
		if (s->key)
			s->fire *= 0.5f;
	}
	s->t += STEP;
	for (int i = 0; i < PUFFS; i++)         // 0x4f30f0
		s->puff[i].size += 1.25f * 130.0f * STEP;
	int a = s->smoke;                       // 0x4f3300, in whole steps
	s->smoke -= (int)((a < 10 ? 30.0f : a < 32 ? 60.0f : a < 48 ? 120.0f : 150.0f) * STEP + 0.001f);
	if (s->t >= 0.8f || s->smoke <= 0)
		s->on = false;
}

void gunsmoke_update(float dt)
{
	s_acc += dt;
	int n = (int)(s_acc / STEP);
	s_acc -= n * STEP;
	for (int i = 0; i < MAX_SHOT; i++)
		for (int k = 0; k < n && s_shot[i].on; k++)
			step(&s_shot[i]);
}

static GfxVert vert(const float p[3], float u, float v, float a, const Mat4* reflect)
{
	Vec4 q = vec4(p[0], p[1], p[2], 1.0f);
	if (reflect)
		q = mat4_apply(reflect, q);
	return (GfxVert){ q.x, q.y, q.z, u, v, { 255, 255, 255, (u8)a }, { 0, -127, 0, 0 } };
}

// The six sheets go to the card as one strip (0x4ef870), so thin pieces join the end of each to the start of the next.
static GfxVert* flash(GfxVert* v, const Shot* s, const Mat4* reflect)
{
	float cp = cosf(s->pitch), sp = sinf(s->pitch), cy = cosf(s->yaw), sy = sinf(s->yaw);
	GfxVert q[24];
	for (int i = 0; i < 24; i++) {
		int c = i & 3;
		float x = (c & 1 ? 0.5f : -0.5f) * s->w, y = c & 2 ? 0.5f * s->w : 0.0f, z = c & 2 ? s->len : 0.0f;   // 0x4f2f30
		float cr = cosf(s->roll[i >> 2]), sr = sinf(s->roll[i >> 2]);
		float x1 = x * cr - y * sr, y1 = x * sr + y * cr;                    // 0x4f2e80: about Z, X, Y
		float y2 = y1 * cp - z * sp, z2 = y1 * sp + z * cp;
		float p[3] = { s->pos[0] + cy * x1 + sy * z2, s->pos[1] + y2, s->pos[2] - sy * x1 + cy * z2 };
		q[i] = vert(p, c & 1 ? 0.375f : 0.25f, c & 2 ? 0.75f : 0.875f, c & 2 ? 0.0f : s->fire, reflect);      // 0x4f3150
	}
	for (int i = 0; i < 22; i++)
		*v++ = q[i], *v++ = q[i + 1], *v++ = q[i + 2];
	return v;
}

static GfxVert* smoke(GfxVert* v, const Shot* s, const Mat4* view, const Mat4* reflect)
{
	static const float CELL[3][2] = { { 0.25f, 0.875f }, { 0.375f, 0.75f }, { 0.375f, 0.875f } };
	static const int Q[6] = { 0, 1, 2, 2, 1, 3 };
	float rt[3] = { view->r[0].x, view->r[0].y, view->r[0].z }, dn[3] = { -view->r[1].x, -view->r[1].y, -view->r[1].z };
	for (int i = 0; i < PUFFS; i++) {
		const Puff* p = &s->puff[i];
		float at[3] = { s->pos[0] + p->x, s->pos[1] + p->y, s->pos[2] };
		if (reflect) {                      // the copy faces the camera too
			Vec4 m = mat4_apply(reflect, vec4(at[0], at[1], at[2], 1.0f));
			at[0] = m.x, at[1] = m.y, at[2] = m.z;
		}
		float c = cosf(p->turn) * p->size, d = sinf(p->turn) * p->size;
		GfxVert q[4];
		for (int k = 0; k < 4; k++) {
			float x = k & 1 ? 0.5f : -0.5f, y = k & 2 ? 0.5f : -0.5f, w[3];
			float a = x * c - y * d, b = x * d + y * c;
			for (int n = 0; n < 3; n++)
				w[n] = at[n] + rt[n] * a + dn[n] * b;
			q[k] = vert(w, CELL[p->cell][0] + (k & 1 ? 0.125f : 0.0f), CELL[p->cell][1] + (k & 2 ? 0.125f : 0.0f),
			            (float)s->smoke, NULL);
		}
		for (int k = 0; k < 6; k++)
			*v++ = q[Q[k]];
	}
	return v;
}

void gunsmoke_draw(const Mat4* proj, const Mat4* view, const Mat4* reflect, const GfxFog* fog)
{
	GfxVert* v = s_verts;
	for (int i = 0; i < MAX_SHOT && s_ok; i++) {
		const Shot* s = &s_shot[i];
		for (int m = 0; s->on && m < (reflect ? 2 : 1); m++) {
			if (s->key < 3)
				v = flash(v, s, m ? reflect : NULL);
			v = smoke(v, s, view, m ? reflect : NULL);
		}
	}
	if (v == s_verts)
		return;
	gfx_program(GFX_FLAT);
	gfx_projection(proj);
	gfx_modelview(view);
	gfx_depth(GFX_DEPTH_TEST);
	gfx_alpha_test(false);
	gfx_cull(GFX_CULL_NONE);
	gfx_fog(fog);
	gfx_blend(GFX_ALPHA);
	gfx_material(GFX_RGB_TEX, GFX_A_TEX_VERTEX, 0xffffffff);
	gfx_texture(&s_tex);
	gfx_vertices(s_verts);
	gfx_draw(GFX_TRIANGLES, 0, (int)(v - s_verts));
}
