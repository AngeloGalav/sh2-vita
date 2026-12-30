#include "drip.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

// 0x4ee510 posts up to 64 units of falling water and 0x4ee060 runs them. A unit is three drops that start about a
// point 1000 ahead of the camera, 1000 above it (a unit that starts in the same frame as another starts 1000 further
// on), and fall 4000 a second. When the last of them meets the floor, four spikes stand there for a frame or
// two (0x4ed790, 0x4edbf0) and the unit starts again; so it does 2500 under the camera.
// 0x4ee470 posts the same with 15 drops to a unit (0x4edcc0): the endings' last corridor, and no sound with it.
// Drawn as the Enhanced Edition has it (Patches/RainParticles.cpp): the PC's lines are 100 tall streaks 2 wide that
// face the camera, untextured, no fog, more solid within 45 degrees of the way the flashlight points.

#define MAX_UNIT 0x40
#define FALL_DROPS 15

typedef struct {
	int state;                   // +0x13c: 0 to start, 1 falling, 2 on the floor
	int more;                    // +0: frames the spikes stay after this one
	float drop[FALL_DROPS][3];
	float at[4][3];              // +0xfc: the spikes
} Unit;

static Unit s_unit[MAX_UNIT];
static int s_n;
static bool s_sound;
static bool s_fall;                // 0x4ee470's, which stays from room to room until drip_fall(false)
static GfxVert* s_verts;           // the drops at once: more of them with the endings'
static int s_room;                 // units s_verts has room for, by the drops of one

static float half(void) { return (float)rand() / (float)RAND_MAX - 0.5f; }     // 0x448830 - 0.5

void drip_room(int room, bool courtyard)                 // 0x401480, 0x58bf90
{
	if (s_fall)
		return;
	memset(s_unit, 0, sizeof s_unit);
	s_n = 0;
	switch (room) {
	case 0x68: case 0x69: case 0x6b: case 0x71: case 0x7a: case 0x7c: case 0x7e: case 0x80: case 0x82: case 0x85:
	case 0xae: case 0xb1: case 0xb2: case 0xb3: case 0xb4: case 0xb5: case 0xb8: case 0xb9:
		s_n = 4;
		break;
	case 0x49:
		s_n = courtyard ? 0x20 : 0;
		break;
	}
	s_sound = s_n && room != 0x49;
}

void drip_fall(bool on)
{
	if (on == s_fall)
		return;
	memset(s_unit, 0, sizeof s_unit);
	s_fall = on, s_sound = false;
	s_n = on ? MAX_UNIT : 0;
}

void drip_add(void)
{
	if (s_n < MAX_UNIT)
		s_n++;
}

bool drip_sounds(void) { return s_sound; }

// One of the PC's lines, from y0 to y1: the streak stands about its middle whatever its length, as the EE's do.
static GfxVert* streak(GfxVert* v, const float p[3], float y1, int grey, const float rt[2], const float james[3], const float* lamp)
{
	static const float shape[6][2] = { { 0, 1 }, { 1, -0.975f }, { -1, -0.975f }, { 0.83f, -0.989f }, { -0.83f, -0.989f }, { 0, -1 } };
	static const u8 tri[12] = { 0, 2, 1, 2, 3, 1, 2, 4, 3, 4, 5, 3 };
	float mid = (p[1] + y1) * 0.5f;
	for (int i = 0; i < 12; i++) {
		const float* s = shape[tri[i]];
		float a = 80.0f;
		if (lamp) {
			float dx = p[0] - james[0], dz = p[2] - james[2], n = hypotf(dx, dz);
			if (n > 0.0f && (dx * lamp[0] + dz * lamp[1]) >= 0.70710677f * n)
				a = 255.0f;
		}
		u8 c = (u8)(tri[i] ? grey : grey - 0x40);        // 0x4ed8c0: the upper end is darker
		*v++ = (GfxVert){ p[0] + rt[0] * s[0], mid - 50.0f * s[1], p[2] + rt[1] * s[0], 0.0f, 0.0f, { c, c, c, (u8)a }, { 0, -127, 0, 0 } };
	}
	return v;
}

void drip_draw(const Mat4* proj, const Mat4* view, const float eye[3], const float james[3], const float* lamp,
               const Collision* col, float dt)
{
	if (!s_n)
		return;
	float fx = -view->r[2].x, fz = -view->r[2].z, fn = hypotf(fx, fz);
	float rt[2] = { view->r[0].x, view->r[0].z }, rn = hypotf(rt[0], rt[1]), l[2];
	if (fn < 1e-4f || rn < 1e-4f)
		return;
	rt[0] /= rn, rt[1] /= rn;
	if (lamp) {
		float n = hypotf(lamp[0], lamp[2]);
		l[0] = n > 0.0f ? lamp[0] / n : 0.0f, l[1] = n > 0.0f ? lamp[2] / n : 0.0f;
	}
	int drops = s_fall ? FALL_DROPS : 3;
	if (s_room < drops) {                    // at most this many streaks a unit, 4 on the floor
		GfxVert* p = realloc(s_verts, (size_t)(MAX_UNIT * (drops > 4 ? drops : 4) * 12) * sizeof *p);
		if (!p)
			return;
		s_verts = p, s_room = drops;
	}
	float cx = eye[0], cz = eye[2];
	GfxVert* v = s_verts;
	for (int i = 0; i < s_n; i++) {
		Unit* u = &s_unit[i];
		if (u->state == 0) {
			if (dt <= 0.0f)
				continue;
			cx += fx / fn * 1000.0f, cz += fz / fn * 1000.0f;
			for (int k = 0; k < drops; k++) {
				u->drop[k][0] = half() * 2500.0f + cx;
				u->drop[k][1] = eye[1] - half() * 4000.0f - 1000.0f;
				u->drop[k][2] = half() * 2500.0f + cz;
			}
			u->state = 1;
		} else if (u->state == 1) {
			for (int k = 0; k < drops; k++) {
				float* p = u->drop[k];
				p[1] += 4000.0f * dt;
				v = streak(v, p, p[1] + 100.0f, 0x80, rt, james, lamp ? l : NULL);
			}
			const float* p = u->drop[drops - 1];
			float y;
			// 0x526820: from 250 above the drop's upper end to its lower one
			if (dt > 0.0f && col && col_floor_climb(col, p[0], p[2], p[1], 250.0f, 100.0f, &y)) {
				for (int k = 0; k < 4; k++) {
					u->at[k][0] = p[0] + (k & 1 ? half() * 50.0f : 0.0f);
					u->at[k][1] = y - 25.0f;
					u->at[k][2] = p[2] + (k & 2 ? half() * 50.0f : 0.0f);
				}
				u->more = rand() & 1;
				u->state = 2;
			} else if (p[1] + 100.0f >= eye[1] + 2500.0f) {
				u->state = 0;
			}
		} else {
			for (int k = 0; k < 4; k++)
				v = streak(v, u->at[k], u->at[k][1] - 10.0f, 0xff, rt, james, lamp ? l : NULL);
			if (dt > 0.0f && u->more-- == 0)
				u->state = 0;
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
	gfx_fog(NULL);
	gfx_blend(GFX_ALPHA);
	gfx_material(GFX_RGB_VERTEX, GFX_A_VERTEX, 0xffffffff);
	gfx_vertices(s_verts);
	gfx_draw(GFX_TRIANGLES, 0, (int)(v - s_verts));
}
