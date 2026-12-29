#include "tvglass.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

// What flies when Angela breaks the television (game/Effect/ef_common.cpp): 0x4efc90 posts the glass (effect 6,
// 0x4ef580, ef_broken_glass) and the dust (effect 8, 0x4ef5e0, ef_smoke) where it stands.
//  - The glass (0x4f2cc0, 0x4f2ae0) is 300 splinters that leave the screen, a 300 square turned 0x4f1d60 toward
//    the direction below, spin, go up 120 to 3000 a second and come down slower than they rose. All of it goes when
//    the last one is under the floor's height.
//  - The dust (0x4f1b30, 0x4f1be0) is 16 puffs that face the camera, grow from 300 to twice or three times that and
//    drift up for 4.5 to 7.5 seconds.
// Colour and alpha as gunsmoke.c: the picture's own colour, its alpha by the vertices'. The sheets are effect
// textures 0x11 (glas03.tbn2, only its top left has a picture: effect/glass.t3x) and 0 (effect/smoke.t3x).

#define SHARDS 300
#define PUFFS 16

typedef struct {
	float at[3], w0[4], h0[4];              // +0; +0x10: the corners
	float spin[3], v[2];                    // +0x70, +0x90
	float d[3], top, fall, top_t;           // +0x80, +0xa4, +0xa8, +0xac
	int u, w;
} Shard;
typedef struct { float at[3], v[3], w, h, life, t; int cell; bool on; } Puff;

static const float POS[3] = { 19799.402f, -290.5385f, 61208.949f };       // 0x469aaece, 0x476f18f3
static const float DIR[3] = { 0.491818f, -0.790657f, -0.364660f };        // 0x3efbcf92, 0xbf4a687f, 0xbebab4b7

static Shard s_shard[SHARDS];
static Puff s_puff[PUFFS];
static bool s_glass, s_dust;
static float s_t;                           // 0xa34cc0
static Texture s_tex[2];
static bool s_ok[2];
static GfxVert s_verts[SHARDS * 6 + (PUFFS * 4 - 2) * 3];
static u32 s_seed = 0x3c6ef35;

static int rnd_int(void)                    // 0x448810
{
	s_seed = (s_seed * 0xc1c64e6du + 0x3039u) & 0x7fffffff;
	return (int)s_seed;
}

static float rnd(void) { return (float)rnd_int() * 4.656613e-10f; }       // 0x448830

static float scatter(float a, float b)      // 0x448910
{
	if (rnd_int() & 0x1000)
		a = -a;
	return ((b + 1.0f) * b / (rnd() + b) - b) * a;
}

bool tvglass_init(const char* pack_dir)
{
	char path[256];
	snprintf(path, sizeof path, "%s/effect/glass.t3x", pack_dir);
	s_ok[0] = tex_load_path(&s_tex[0], path);
	snprintf(path, sizeof path, "%s/effect/smoke.t3x", pack_dir);
	s_ok[1] = tex_load_path(&s_tex[1], path);
	return s_ok[0] && s_ok[1];
}

void tvglass_clear(void) { s_glass = s_dust = false; }

void tvglass_break(void)
{
	s_t = 0.0f;
	s_glass = s_dust = true;
	for (int i = 0; i < SHARDS; i++) {      // 0x4f2790
		Shard* s = &s_shard[i];
		memset(s, 0, sizeof *s);
		static const float sx[4] = { -1, -1, 1, 1 }, sy[4] = { -1, 1, 1, -1 };
		float w = (rnd() * 2.5f + 0.5f) * 5.0f, h = (rnd() * 2.5f + 0.5f) * 5.0f;
		for (int k = 0; k < 4; k++) {       // 0x4f2630
			s->w0[k] = sx[k] * (rnd() * 2.0f + 0.5f) * w;
			s->h0[k] = sy[k] * (rnd() * 2.0f + 0.5f) * h;
		}
		for (int k = 0; k < 3; k++)         // 0x4f1e50
			s->spin[k] = scatter(-180.0f, 180.0f) * 0.0174533f;
		s->at[0] = scatter(-150.0f, 150.0f), s->at[1] = scatter(-150.0f, 150.0f), s->at[2] = scatter(-5.0f, 5.0f);
		s->v[0] = scatter(-440.0f, 440.0f), s->v[1] = -(rnd() * 2880.0f + 120.0f);
		int c = rnd_int() % 9;              // 0x4f1f60
		s->u = c % 3, s->w = c / 3;
	}
	for (int i = 0; i < PUFFS; i++) {       // 0x4f1820, 0x4f1970, 0x4f1490
		Puff* p = &s_puff[i];
		memset(p, 0, sizeof *p);
		p->on = true;
		p->life = scatter(1.5f, 1.5f) + 5.95f;
		p->w = (rnd() * 1.05f + 1.0f) * 300.0f, p->h = (rnd() + 1.05f) * 300.0f;
		p->at[0] = scatter(-300.0f, 300.0f), p->at[1] = rnd() * -80.0f, p->at[2] = scatter(-300.0f, 300.0f);
		p->v[0] = scatter(-110.0f, 110.0f), p->v[1] = -(rnd() * 100.0f + 40.0f), p->v[2] = scatter(-110.0f, 110.0f);
		p->cell = rnd_int() % 3;
	}
}

void tvglass_update(float dt)
{
	if (s_glass) {
		s_t += dt;
		for (int i = 0; i < SHARDS; i++) {
			Shard* s = &s_shard[i];
			s->d[0] = s_t * s->v[0];        // 0x4f23f0
			if (s->top == 0.0f) {
				s->d[1] = (s_t * 1225.0f + s->v[1]) * s_t;
				if (s_t * 2450.0f + s->v[1] >= 0.0f)
					s->top = s->d[1], s->fall = rnd() * 0.45f + 0.05f, s->top_t = s_t;
			} else {
				float t = s_t - s->top_t;
				s->d[1] = t * s->fall * t * 2450.0f + s->top;
			}
			s->spin[0] = fmodf(s->spin[0] + dt * 12.566371f, 6.2831853f);     // 0x4f2370
			s->spin[1] = fmodf(s->spin[1] + dt * 8.3775806f, 6.2831853f);
		}
	}
	for (int i = 0; i < PUFFS; i++) {       // 0x4f15c0
		Puff* p = &s_puff[i];
		if (p->on && (p->t += dt) > p->life)
			p->on = false;
	}
}

static GfxVert vert(const float p[3], float u, float v, float a)
{
	return (GfxVert){ p[0], p[1], p[2], u, v, { 255, 255, 255, (u8)a }, { 0, -127, 0, 0 } };
}

static bool near(float a, float b) { return fabsf(remainderf(a - b, 6.2831853f)) < 0.2f; }

// 0x4f20c0: a corner spins (about Z, Y, X), moves off on the screen's plane, and that turns to the direction (X, Y);
// the way up is the world's.
static GfxVert* glass(GfxVert* v, bool* over)
{
	float pitch = atan2f(-DIR[1], hypotf(DIR[0], DIR[2])), yaw = atan2f(DIR[0], DIR[2]);       // 0x520e60
	float cp = cosf(pitch), sp = sinf(pitch), cy = cosf(yaw), sy = sinf(yaw);
	*over = true;
	for (int i = 0; i < SHARDS; i++) {
		const Shard* s = &s_shard[i];
		float cx = cosf(s->spin[0]), sx = sinf(s->spin[0]), c2 = cosf(s->spin[1]), s2 = sinf(s->spin[1]);
		float cz = cosf(s->spin[2]), sz = sinf(s->spin[2]);
		// 0x4f2500: a little more solid as it faces the way the screen does
		int a = 0x70;
		if (near(s->spin[0], pitch))
			a = 0x78;
		if (near(s->spin[1], yaw))
			a += 8;
		GfxVert q[4];
		for (int k = 0; k < 4; k++) {
			float x = s->w0[k] * cz - s->h0[k] * sz, y = s->w0[k] * sz + s->h0[k] * cz, z = -x * s2;
			x *= c2;
			float y1 = y * cx - z * sx, z1 = y * sx + z * cx;
			x += s->at[0] + s->d[0], y1 += s->at[1], z1 += s->at[2] + s->d[2];
			float y2 = y1 * cp - z1 * sp, z2 = y1 * sp + z1 * cp;
			float p[3] = { POS[0] + cy * x + sy * z2, POS[1] + y2 + s->d[1], POS[2] - sy * x + cy * z2 };
			if (p[1] < 0.0f)
				*over = false;
			q[k] = vert(p, (s->u + (k >= 2)) * 0.25f, (s->w + (k == 1 || k == 2)) * 0.25f, (float)a);
		}
		*v++ = q[0], *v++ = q[1], *v++ = q[2];
		// The PC's second triangle is broken: 0x4f20c0 takes six corners where a splinter has four, so two of them
		// come from the numbers after (0x4f2790 keeps the middle there). The port draws the half that is meant.
		*v++ = q[0], *v++ = q[2], *v++ = q[3];
	}
	return v;
}

static GfxVert* dust(GfxVert* v, const Mat4* view)
{
	static const float CELL[3][2] = { { 0.25f, 0.875f }, { 0.375f, 0.75f }, { 0.375f, 0.875f } };
	float rt[3] = { view->r[0].x, view->r[0].y, view->r[0].z }, dn[3] = { -view->r[1].x, -view->r[1].y, -view->r[1].z };
	GfxVert q[PUFFS * 4];
	for (int i = 0; i < PUFFS; i++) {
		const Puff* p = &s_puff[i];
		float t = p->on ? p->t : 0.0f, g = sinf(t / p->life * 1.5707964f);
		float w = g * p->w + 300.0f, h = g * p->h + 300.0f, a = sinf(t / p->life * 3.1415927f) * 20.0f;    // 0x4f1600
		float o[3];
		for (int n = 0; n < 3; n++)         // 0x4eeee0: all of it lies in the camera's plane
			o[n] = p->at[n] + p->v[n] * t;
		for (int k = 0; k < 4; k++) {       // 0x4f16b0
			float x = o[0] + (k & 1 ? 0.5f : -0.5f) * w, y = o[1] + (k & 2 ? 0.25f : -0.75f) * h, c[3];
			for (int n = 0; n < 3; n++)
				c[n] = POS[n] + (n == 1 ? 50.0f : 0.0f) + rt[n] * x + dn[n] * y + view->r[2].c[n] * -o[2];
			q[i * 4 + k] = vert(c, CELL[p->cell][0] + (k & 1 ? 0.125f : 0.0f), CELL[p->cell][1] + (k & 2 ? 0.125f : 0.0f), a);
		}
	}
	for (int i = 0; i < PUFFS * 4 - 2; i++) // one strip (0x4ef870), as the flash of a gun
		*v++ = q[i], *v++ = q[i + 1], *v++ = q[i + 2];
	return v;
}

static void draw(int tex, const GfxVert* from, const GfxVert* to)
{
	gfx_texture(&s_tex[tex]);
	gfx_draw(GFX_TRIANGLES, (int)(from - s_verts), (int)(to - from));
}

void tvglass_draw(const Mat4* proj, const Mat4* view, const GfxFog* fog)
{
	if (!s_glass && !s_dust)
		return;
	GfxVert *v = s_verts, *mid;
	bool over = true;
	if (s_glass)
		v = glass(v, &over);
	mid = v;
	if (s_dust)
		v = dust(v, view);
	gfx_program(GFX_FLAT);
	gfx_projection(proj);
	gfx_modelview(view);
	gfx_depth(GFX_DEPTH_TEST);
	gfx_alpha_test(false);
	gfx_cull(GFX_CULL_NONE);
	gfx_fog(fog);
	gfx_blend(GFX_ALPHA);
	gfx_material(GFX_RGB_TEX, GFX_A_TEX_VERTEX, 0xffffffff);
	gfx_vertices(s_verts);
	if (s_glass && s_ok[0])
		draw(0, s_verts, mid);
	if (s_dust && s_ok[1])
		draw(1, mid, v);
	if (over)
		s_glass = false;
	s_dust = false;
	for (int i = 0; i < PUFFS; i++)
		s_dust |= s_puff[i].on;
}
