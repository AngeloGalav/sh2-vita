#include "shells.h"
#include "sfx.h"
#include <math.h>
#include <string.h>

// The PC's spent cartridges (game/Effect/ef_common.cpp): 0x4f0e50 throws one from the player's gun, 0x4f1200 the
// six Eddie shakes out, 0x4f09e0 moves them and 0x4f0480 draws them. A cartridge is a brass tube of eight sides
// that lives two seconds: 10 a frame over the frame's time of gravity (300 units a second a PC frame), a turn about
// two axes, and at the floor -0.3 of its fall, 0.3 of its way and the clink 0x2b23 until it falls slower than 750,
// when it lies still. A wall sends it off along the wall's normal, with another clink.

#define MAX_SHELL 24
#define SIDES 8
#define STEP (1.0f / 30.0f)
#define SE_CLINK 0x2b23

typedef struct {
	int kind;                    // 0: free
	float pos[3], vel[3];
	float rx, ry, rz, wx, wz;    // the turn about X, Y and Z, and what X and Z gain a second
	bool moving;
	float life;
} Shell;

static Shell s_shell[MAX_SHELL];
static int s_next;
static float s_acc;
static GfxVert s_verts[MAX_SHELL * 2 * SIDES * 6];
static u32 s_seed = 0x1357bdf;

// 0x448830: the PC's generator, 0..1
static float rnd(void)
{
	s_seed = (s_seed * 0xc1c64e6du + 0x3039u) & 0x7fffffff;
	return (float)s_seed * 4.656613e-10f;
}

static float spread(float k) { return (rnd() - 0.5f) * 500.0f * k; }

void shells_clear(void)
{
	memset(s_shell, 0, sizeof s_shell);
	s_acc = 0.0f;
}

static Shell* spawn(int kind, const float at[3])
{
	Shell* s = &s_shell[s_next];
	s_next = (s_next + 1) % MAX_SHELL;
	memset(s, 0, sizeof *s);
	s->kind = kind;
	memcpy(s->pos, at, sizeof s->pos);
	s->wx = rnd() - 9.0757122f, s->wz = rnd() + 7.3303833f;
	s->moving = true;
	s->life = 2.0f;
	return s;
}

// The velocity, turned by the gun's pitch and heading (0x520e60, 0x520f70: about X, then Y).
static void throw_it(Shell* s, float x, float y, float z)
{
	float cp = cosf(s->rx), sp = sinf(s->rx), cy = cosf(s->ry), sy = sinf(s->ry);
	float y1 = cp * y - sp * z, z1 = sp * y + cp * z;
	s->vel[0] = cy * x + sy * z1, s->vel[1] = y1, s->vel[2] = -sy * x + cy * z1;
}

void shells_eject(int kind, const float grip[3], const float muzzle[3], const float aim[3])
{
	float k = kind == SHELL_HANDGUN ? 0.4f : kind == SHELL_SHOTGUN ? 0.33f : 0.1f;
	float at[3];
	for (int i = 0; i < 3; i++)
		at[i] = grip[i] + (muzzle[i] - grip[i]) * k;
	bool drops = kind == SHELL_RIFLE || kind == SHELL_REVOLVER;     // emptied by hand: they fall about
	if (drops)
		at[1] += spread(0.2f);
	Shell* s = spawn(kind, at);
	s->rx = atan2f(-aim[1], hypotf(aim[0], aim[2])), s->ry = atan2f(aim[0], aim[2]);
	if (drops) {
		float x = spread(1.0f / 3.0f);
		throw_it(s, x, 0.0f, spread(1.0f / 3.0f));
	} else {
		float x = spread(0.5f) + 750.0f, y = spread(0.5f) - 1000.0f;
		throw_it(s, x, y, spread(0.5f) - 400.0f);
	}
}

void shells_eddie(const float at[3])
{
	for (int i = 0; i < 6; i++) {
		float p[3] = { at[0], at[1] + spread(0.2f), at[2] };
		Shell* s = spawn(SHELL_HANDGUN, p);
		s->vel[0] = spread(1.0f / 3.0f), s->vel[2] = spread(1.0f / 3.0f);
	}
}

static void rest(Shell* s)
{
	memset(s->vel, 0, sizeof s->vel);
	s->wx = s->wz = s->rx = s->rz = 0.0f;
	s->moving = false;
}

static void step(Shell* s, const Collision* col)         // 0x4f09e0
{
	float was[3] = { s->pos[0], s->pos[1], s->pos[2] };
	for (int i = 0; i < 3; i++)
		s->pos[i] += s->vel[i] * STEP;
	s->vel[1] += 10.0f / STEP;
	s->rx += s->wx * STEP, s->rz += s->wz * STEP;
	if (!col)
		return;
	float y;
	if (s->pos[1] > was[1] && col_floor_climb(col, s->pos[0], s->pos[2], was[1], 1.0f, s->pos[1] - was[1], &y)) {
		s->pos[1] = y;
		if (fabsf(s->vel[1]) <= 750.0f) {
			rest(s);
		} else {
			s->vel[1] *= -0.3f;
			s->vel[0] *= 0.3f, s->vel[2] *= 0.3f;
			int m = sfx_floor_material(s->pos[0], y, s->pos[2]);
			if (m == 0 || m == 1 || m == 5 || m == 7 || m == 10)
				sfx_play_at(SE_CLINK, 1.0f, s->pos);
		}
		return;
	}
	int wall;
	float t = col_ray(col, was[0], was[2], s->pos[0], s->pos[2], s->pos[1], -1, &wall);
	if (t < 0.0f || wall < 0)
		return;
	const WallSeg* w = col_wall(col, (u32)wall);
	float nx = w->z1 - w->z0, nz = -(w->x1 - w->x0), len = hypotf(nx, nz);
	if (len < 1e-3f)
		return;
	if (col_wall_side(w, was[0], was[2]) < 0.0f)
		len = -len;
	float v = hypotf(s->vel[0], s->vel[2]);
	s->pos[0] = was[0] + (s->pos[0] - was[0]) * t + nx / len, s->pos[2] = was[2] + (s->pos[2] - was[2]) * t + nz / len;
	s->vel[0] = nx / len * v, s->vel[2] = nz / len * v;
	sfx_play_at(SE_CLINK, 1.0f, s->pos);
}

void shells_update(const Collision* col, float dt)
{
	s_acc += dt;
	int n = (int)(s_acc / STEP);
	s_acc -= n * STEP;
	for (int i = 0; i < MAX_SHELL; i++) {
		Shell* s = &s_shell[i];
		for (int k = 0; k < n && s->kind && s->moving; k++)
			step(s, col);
		if (s->kind && (s->life -= dt) <= 0.0f)
			s->kind = 0;
	}
}

// 0x4effb0: the brass by the room's ambient, or by the lamp at the point (0x4ca200) and never under 256 of it.
static u8 lit(int c, float amb, const ShellLight* l, float k)
{
	float v = l->lamp ? fmaxf(c * k, 256.0f * amb) : c * amb;
	return (u8)(v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v);
}

static GfxVert* tube(GfxVert* v, const Shell* s, const Mat4* reflect, const ShellLight* l)
{
	float r = s->kind == SHELL_SHOTGUN ? 4.0f : s->kind == SHELL_RIFLE ? 2.5f : s->kind == SHELL_REVOLVER ? 1.5f : 2.0f;
	float h = s->kind == SHELL_RIFLE ? 7.5f : s->kind == SHELL_REVOLVER ? 3.5f : 5.0f;
	float k = 0.0f;
	if (l->lamp) {
		float d[3] = { s->pos[0] - l->pos[0], s->pos[1] - l->pos[1], s->pos[2] - l->pos[2] };
		float n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		float c = n > 0.0f ? (d[0] * l->dir[0] + d[1] * l->dir[1] + d[2] * l->dir[2]) / n : 0.0f;
		if (n <= l->range && c > l->cos)
			k = (1.0f - n / l->range) * (c - l->cos) / (1.0f - l->cos);
	}
	Mat4 m;
	mat4_identity(&m);
	mat4_rotate_z(&m, s->rz);            // 0x4efe70: X, then Y, then Z
	mat4_rotate_y(&m, s->ry);
	mat4_rotate_x(&m, s->rx);
	Vec4 at[SIDES + 1][2];
	for (int i = 0; i <= SIDES; i++)
		for (int e = 0; e < 2; e++) {
			float a = i * (6.2831853f / SIDES);
			Vec4 p = mat4_apply(&m, vec4(r * cosf(a), r * sinf(a), e ? h : -h, 0.0f));
			p.x += s->pos[0], p.y += s->pos[1], p.z += s->pos[2], p.w = 1.0f;
			at[i][e] = reflect ? mat4_apply(reflect, p) : p;
		}
	for (int i = 0; i < SIDES; i++) {
		u8 c[3] = { lit(0xb6 + 10 * i, l->ambient[0], l, k), lit(0x95 + 8 * i, l->ambient[1], l, k),
		            lit(0x10 + i, l->ambient[2], l, k) };
		static const u8 Q[6][2] = { { 0, 0 }, { 0, 1 }, { 1, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } };
		for (int q = 0; q < 6; q++) {
			const Vec4* p = &at[i + Q[q][0]][Q[q][1]];
			*v++ = (GfxVert){ p->x, p->y, p->z, 0.0f, 0.0f, { c[0], c[1], c[2], 255 }, { 0, -127, 0, 0 } };
		}
	}
	return v;
}

void shells_draw(const Mat4* proj, const Mat4* view, const Mat4* reflect, const GfxFog* fog, const ShellLight* l)
{
	GfxVert* v = s_verts;
	for (int i = 0; i < MAX_SHELL; i++)
		if (s_shell[i].kind) {
			v = tube(v, &s_shell[i], NULL, l);
			if (reflect)
				v = tube(v, &s_shell[i], reflect, l);
		}
	if (v == s_verts)
		return;
	gfx_program(GFX_FLAT);
	gfx_projection(proj);
	gfx_modelview(view);
	gfx_depth(GFX_DEPTH_WRITE);
	gfx_alpha_test(false);
	gfx_cull(GFX_CULL_NONE);
	gfx_fog(fog);
	gfx_blend(GFX_OPAQUE);
	gfx_material(GFX_RGB_VERTEX, GFX_A_VERTEX, 0xffffffff);
	gfx_vertices(s_verts);
	gfx_draw(GFX_TRIANGLES, 0, (int)(v - s_verts));
}
