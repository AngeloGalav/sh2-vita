// The water inside (water.h): the PC's Effect2 classes 27 and 29 to 41, one grid of textured triangles for each
// of a room's areas, moved by waves (James' steps, and one now and then from an edge), lit by the flashlight.
// The labyrinth (29 to 34), the Strange Area (27), the hotel's flooded rooms (36 to 40), the last boss' room
// (35) and the stairwell of the first Pyramid Head (41). All share the wave code of water.c
// (Effect2/hh_class_water_common.c) and one drawing routine (0x4d1a40, and its copies 0x4d6b10, 0x4d82b0,
// 0x4e1c10). Class 28 (0x4e7480) is posted by no room and left out.
#include "water.h"
#include "events.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { float maxd, lost, amp, omega, vel; } Post;     // omega in degrees a second

typedef struct {                 // WaveArea_Infomeation (0x78 bytes)
	float x, y, z, cell;         // the grid's corner, a cell's side
	int nx, nz;
	u32 seen;                    // the areas shown while James stands in this one
} Area;

typedef struct { int a, b, along_x, n, ax, bx, az, bz; } Join;   // 0x4d12f0: points two areas share

typedef struct {
	int cls, room, tex, area0, areas, join0, joins, slots;
	Post step, stray;            // the wave of a step, and the one that comes by itself
	float period;                // between two of those, in seconds
	float turn, sway, shift;     // the texture's circle: degrees a second, radius and offset in texels of 512
	float glint[4];              // what the lamp's reflection adds
	float alpha, lamp, ambient;  // the lamp's colour and the room's ambient times these
	float unlit[4];              // outside the lamp's cone
	float edge;                  // the cosine the reflection starts at
	float uv;                    // cells to a quarter of the texture; 0: the texture once over the whole grid
} Class;

// Read from the exe (0x8a0e78, 0x8a0aa0, 0x8a05d0, 0x8a0010, 0x89faf0, 0x89f5d0, 0x89f358, 0x89f270, 0x89f198,
// 0x896bc0, 0x896ab8, 0x89f0b8, 0x89ee00, 0x89ecc8, each with its constants after it). The colours are the PC's:
// outside the lamp's cone the water is dark and closed (`unlit`, 0x89669c; the kitchen's 0x896c4c, the stairs'
// 0x896b44, the apartments' 0x89ed58 with an alpha of 192). The Enhanced Edition's (HotelWater.cpp: alpha 128 in
// the labyrinth, 100 100 100 in the bar, brighter in the kitchen and on the stairs) made it see-through.
static const Area AREAS[] = {
	// class 27
	{ -142800.0f, -200.0f, 43400.0f, 200.0f, 31, 7, 0x7 },
	{ -138000.0f, -200.0f, 44600.0f, 200.0f, 7, 25, 0xf },
	{ -140000.0f, -200.0f, 49400.0f, 200.0f, 17, 7, 0x1e },
	{ -141200.0f, -200.0f, 49400.0f, 200.0f, 7, 13, 0x1c },
	{ -142400.0f, -200.0f, 50600.0f, 200.0f, 7, 31, 0x1c },
	// class 29
	{ 56700.0f, -180.0f, 17100.0f, 200.0f, 13, 8, 0x7 },
	{ 59100.0f, -180.0f, 17100.0f, 200.0f, 8, 21, 0xf },
	{ 59100.0f, -180.0f, 21100.0f, 200.0f, 20, 8, 0xe },
	{ 59100.0f, -180.0f, 22500.0f, 200.0f, 8, 39, 0xe },
	// class 30
	{ 96300.0f, -180.0f, 19100.0f, 200.0f, 19, 8, 0x7 },
	{ 99900.0f, -180.0f, 19100.0f, 200.0f, 6, 14, 0x1f },
	{ 100900.0f, -180.0f, 19100.0f, 200.0f, 19, 8, 0xf },
	{ 104500.0f, -180.0f, 19100.0f, 200.0f, 20, 8, 0xe },
	{ 99900.0f, -180.0f, 21700.0f, 200.0f, 6, 19, 0x32 },
	{ 96100.0f, -180.0f, 24300.0f, 200.0f, 20, 6, 0x70 },
	{ 95100.0f, -180.0f, 23500.0f, 200.0f, 6, 10, 0x60 },
	// class 31
	{ 136300.0f, -165.0f, 53300.0f, 200.0f, 16, 16, 0xb },
	{ 137100.0f, -165.0f, 56300.0f, 200.0f, 16, 18, 0xf },
	{ 138700.0f, -165.0f, 59700.0f, 200.0f, 24, 8, 0x3f },
	{ 139300.0f, -165.0f, 54100.0f, 200.0f, 21, 8, 0x3f },
	{ 141900.0f, -165.0f, 55500.0f, 200.0f, 8, 22, 0x3c },
	{ 141900.0f, -165.0f, 61100.0f, 200.0f, 8, 27, 0xf4 },
	{ 137900.0f, -165.0f, 64900.0f, 200.0f, 21, 8, 0xe4 },
	{ 139500.0f, -165.0f, 66300.0f, 200.0f, 8, 19, 0xc0 },
	// class 32
	{ 139900.0f, -165.0f, 9500.0f, 200.0f, 20, 20, 0x3 },
	{ 141100.0f, -165.0f, 13300.0f, 200.0f, 8, 24, 0xf },
	{ 138900.0f, -165.0f, 16700.0f, 200.0f, 12, 7, 0xe },
	{ 137500.0f, -165.0f, 16700.0f, 200.0f, 8, 28, 0x7e },
	{ 138900.0f, -165.0f, 18100.0f, 200.0f, 12, 7, 0x38 },
	{ 141100.0f, -165.0f, 18100.0f, 200.0f, 19, 14, 0x38 },
	{ 138900.0f, -165.0f, 20700.0f, 200.0f, 15, 8, 0x48 },
	// class 33
	{ 57700.0f, -180.0f, -24300.0f, 200.0f, 8, 8, 0x23 },
	{ 57700.0f, -180.0f, -25300.0f, 200.0f, 24, 6, 0x27 },
	{ 62300.0f, -180.0f, -25300.0f, 200.0f, 6, 42, 0x1e },
	{ 60300.0f, -180.0f, -22900.0f, 200.0f, 11, 8, 0xc },
	{ 57700.0f, -180.0f, -18100.0f, 200.0f, 24, 6, 0x34 },
	{ 56700.0f, -180.0f, -24300.0f, 200.0f, 6, 37, 0x73 },
	{ 57700.0f, -180.0f, -19300.0f, 200.0f, 15, 7, 0x60 },
	// class 34
	{ 19500.0f, -180.0f, -58700.0f, 200.0f, 8, 25, 0x7 },
	{ 19500.0f, -180.0f, -60100.0f, 200.0f, 20, 8, 0x7 },
	{ 21900.0f, -180.0f, -62900.0f, 200.0f, 8, 15, 0x7 },
	// class 35
	{ 57200.0f, 660.0f, 55200.0f, 200.0f, 29, 49, 0x1 },
	// class 36
	{ -21200.0f, -280.0f, -22000.0f, 100.0f, 25, 37, 0x1 },
	// class 37
	{ -60800.0f, -310.0f, -21200.0f, 100.0f, 17, 29, 0x1 },
	// class 38
	{ -101200.0f, -320.0f, -20600.0f, 100.0f, 29, 13, 0x1 },
	// class 39
	{ -18800.0f, -360.0f, -57200.0f, 100.0f, 42, 15, 0x1 },
	// class 40
	{ -63200.0f, -350.0f, -64800.0f, 100.0f, 29, 9, 0xb },
	{ -60400.0f, -350.0f, -64800.0f, 100.0f, 9, 53, 0xf },
	{ -62400.0f, -350.0f, -62800.0f, 100.0f, 21, 13, 0xe },
	{ -59600.0f, -350.0f, -63600.0f, 100.0f, 17, 8, 0xf },
	// class 41
	{ 98750.0f, -1450.0f, -100850.0f, 150.0f, 20, 16, 0x1 },
};

static const Join JOINS[] = {
	// class 27
	{ 0, 1, 1, 7, 24, 0, 6, 0 }, { 1, 2, 1, 7, 0, 10, 24, 0 }, { 2, 3, 0, 7, 0, 6, 0, 0 }, { 3, 4, 0, 7, 0, 6, 6, 0 },
	// class 29
	{ 0, 1, 0, 8, 12, 0, 0, 0 }, { 1, 2, 1, 8, 0, 0, 20, 0 }, { 2, 3, 1, 8, 0, 0, 7, 0 },
	// class 30
	{ 0, 1, 0, 8, 18, 0, 0, 0 }, { 1, 2, 0, 8, 5, 0, 0, 0 }, { 2, 3, 0, 8, 18, 0, 0, 0 }, { 1, 4, 1, 6, 0, 0, 13, 0 }, { 4, 5, 0, 6, 0, 19, 13, 0 }, { 5, 6, 0, 6, 0, 5, 0, 4 },
	// class 31
	{ 0, 1, 1, 8, 4, 0, 15, 0 }, { 1, 2, 1, 8, 8, 0, 17, 0 }, { 0, 3, 0, 8, 15, 0, 4, 0 }, { 3, 4, 1, 8, 13, 0, 7, 0 }, { 2, 4, 1, 8, 16, 0, 0, 21 }, { 2, 5, 1, 8, 16, 0, 7, 0 }, { 5, 6, 0, 8, 0, 20, 19, 0 }, { 6, 7, 1, 8, 8, 0, 7, 0 },
	// class 32
	{ 0, 1, 1, 8, 6, 0, 19, 0 }, { 1, 2, 0, 7, 0, 11, 17, 0 }, { 2, 3, 0, 7, 0, 7, 0, 0 }, { 3, 4, 0, 7, 7, 0, 7, 0 }, { 4, 5, 0, 7, 11, 0, 0, 0 }, { 3, 6, 0, 8, 7, 0, 20, 0 },
	// class 33
	{ 0, 1, 1, 8, 0, 0, 0, 5 }, { 0, 5, 0, 8, 0, 5, 0, 0 }, { 1, 2, 0, 6, 23, 0, 0, 0 }, { 2, 3, 0, 8, 0, 10, 12, 0 }, { 2, 4, 0, 6, 0, 23, 36, 0 }, { 4, 5, 0, 6, 0, 5, 0, 31 }, { 5, 6, 0, 7, 5, 0, 25, 0 },
	// class 34
	{ 0, 1, 1, 8, 0, 0, 0, 7 }, { 1, 2, 1, 8, 12, 0, 0, 14 },
	// class 40
	{ 0, 1, 0, 9, 28, 0, 0, 0 }, { 1, 2, 0, 13, 0, 20, 20, 0 }, { 1, 3, 0, 8, 8, 0, 12, 0 },
};

static const Class CLASSES[] = {
	{ 27, 0x63, 5, 0, 5, 0, 4, 20,
	  { 1200.0f, 12.0f, 20.0f, 540.0f, 500.0f }, { 3200.0f, 10.0f, 40.0f, 612.0f, 1200.0f }, 4.0f, 40.0f, 24.0f, -1.0f,
	  { 96.0f, 96.0f, 96.0f, 96.0f }, 180.0f, 30.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 255.0f }, 0.965925f, 2.5f },
	{ 29, 0x80, 4, 5, 4, 4, 3, 40,
	  { 1200.0f, 12.0f, 20.0f, 540.0f, 500.0f }, { 5000.0f, 8.0f, 40.0f, 612.0f, 1200.0f }, 4.0f, 40.0f, 8.0f, 0.0f,
	  { 48.0f, 48.0f, 48.0f, 32.0f }, 120.0f, 20.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 255.0f }, 0.906307f, 2.5f },
	{ 30, 0x85, 4, 9, 7, 7, 6, 40,
	  { 1200.0f, 12.0f, 20.0f, 540.0f, 500.0f }, { 3200.0f, 10.0f, 40.0f, 612.0f, 1200.0f }, 4.0f, 40.0f, 8.0f, 0.0f,
	  { 48.0f, 48.0f, 48.0f, 32.0f }, 120.0f, 20.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 255.0f }, 0.906307f, 2.5f },
	{ 31, 0x7a, 4, 16, 8, 13, 8, 20,
	  { 1200.0f, 12.0f, 20.0f, 540.0f, 500.0f }, { 3200.0f, 10.0f, 40.0f, 612.0f, 1200.0f }, 4.0f, 40.0f, 8.0f, -1.0f,
	  { 64.0f, 64.0f, 64.0f, 0.0f }, 120.0f, 20.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 255.0f }, 0.939692f, 2.5f },
	{ 32, 0x7c, 4, 24, 7, 21, 6, 40,
	  { 1200.0f, 12.0f, 20.0f, 540.0f, 500.0f }, { 3200.0f, 10.0f, 40.0f, 612.0f, 1200.0f }, 4.0f, 40.0f, 8.0f, 0.0f,
	  { 64.0f, 64.0f, 64.0f, 0.0f }, 120.0f, 20.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 255.0f }, 0.939692f, 2.5f },
	{ 33, 0x7e, 4, 31, 7, 27, 7, 20,
	  { 1200.0f, 12.0f, 20.0f, 540.0f, 500.0f }, { 3200.0f, 10.0f, 40.0f, 612.0f, 1200.0f }, 4.0f, 40.0f, 8.0f, -1.0f,
	  { 48.0f, 48.0f, 48.0f, 64.0f }, 120.0f, 20.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 255.0f }, 0.991444f, 2.5f },
	{ 34, 0x82, 4, 38, 3, 34, 2, 20,
	  { 1200.0f, 12.0f, 20.0f, 540.0f, 500.0f }, { 3200.0f, 10.0f, 40.0f, 612.0f, 1200.0f }, 4.0f, 40.0f, 8.0f, 0.0f,
	  { 48.0f, 48.0f, 48.0f, 64.0f }, 120.0f, 20.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 255.0f }, 0.991444f, 2.5f },
	{ 35, 0xbb, 14, 41, 1, 36, 0, 20,
	  { 0 }, { 30000.0f, 60.0f, 20.0f, 612.0f, 1200.0f }, 40.0f, 40.0f, 8.0f, 0.0f,
	  { 128.0f, 128.0f, 128.0f, 32.0f }, 96.0f, 16.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 255.0f }, 0.0f, 3.5f },
	{ 36, 0xb6, 6, 42, 1, 36, 0, 20,
	  { 1200.0f, 12.0f, 20.0f, 540.0f, 500.0f }, { 3200.0f, 10.0f, 40.0f, 612.0f, 1200.0f }, 4.0f, 40.0f, 8.0f, 0.0f,
	  { 128.0f, 128.0f, 128.0f, 64.0f }, 160.0f, 16.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 255.0f }, 0.991444f, 2.5f },
	{ 37, 0xb7, 7, 43, 1, 36, 0, 20,
	  { 1200.0f, 12.0f, 20.0f, 540.0f, 500.0f }, { 3200.0f, 10.0f, 40.0f, 612.0f, 1200.0f }, 4.0f, 40.0f, 8.0f, 0.0f,
	  { 64.0f, 64.0f, 64.0f, 64.0f }, 192.0f, 64.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 255.0f }, 0.991444f, 2.5f },
	{ 38, 0xab, 10, 44, 1, 36, 0, 20,
	  { 1200.0f, 12.0f, 20.0f, 540.0f, 500.0f }, { 3200.0f, 10.0f, 40.0f, 612.0f, 1200.0f }, 4.0f, 40.0f, 8.0f, -1.0f,
	  { 64.0f, 64.0f, 64.0f, 64.0f }, 160.0f, 96.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 255.0f }, 0.991444f, 2.5f },
	{ 39, 0xb8, 8, 45, 1, 36, 0, 20,
	  { 1200.0f, 12.0f, 20.0f, 540.0f, 500.0f }, { 3200.0f, 10.0f, 40.0f, 612.0f, 1200.0f }, 4.0f, 40.0f, 8.0f, -1.0f,
	  { 32.0f, 32.0f, 32.0f, 32.0f }, 192.0f, 64.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 255.0f }, 0.991444f, 2.5f },
	{ 40, 0xb9, 9, 46, 4, 36, 3, 20,
	  { 1200.0f, 12.0f, 20.0f, 540.0f, 500.0f }, { 3200.0f, 10.0f, 40.0f, 612.0f, 1200.0f }, 4.0f, 40.0f, 8.0f, -1.0f,
	  { 32.0f, 32.0f, 32.0f, 32.0f }, 160.0f, 32.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 255.0f }, 0.991444f, 2.5f },
	{ 41, 0x21, 11, 50, 1, 39, 0, 20,
	  { 1200.0f, 12.0f, 20.0f, 540.0f, 500.0f }, { 3200.0f, 10.0f, 40.0f, 612.0f, 1200.0f }, 4.0f, 40.0f, 8.0f, 0.0f,
	  { 128.0f, 128.0f, 128.0f, 64.0f }, 160.0f, 48.0f, 64.0f, { 19.0f, 19.0f, 19.0f, 192.0f }, 0.819152f, 0.0f },
};

#define DT (1.0f / 30.0f)        // 0x6bc164
#define RADIAN 0.0174532924f     // 0x6bc190
#define MAX_POINTS 2048          // the most in one class (31)
#define MAX_TRIS 4096
#define MAX_SLOTS 40
#define MAX_AREAS 8

typedef struct { bool on; int area, ix, iz; float t; Post p; } Wave;

static struct {
	const Class* c;
	int room;
	bool gone, set;
	float timer, acc, last[MAX_AREAS], drop;     // drop: added to the height (down)
	u32 shown;
	Wave w[MAX_SLOTS];
	float h[MAX_POINTS];
	int first[MAX_AREAS], points;                // each area's points in h
	int tri[MAX_AREAS], tris;                    // and its indices
	bool built;
	u32 seed;
	int step_n;
	float step[4][3];
} S = { .room = -1, .seed = 1 };

static GfxVert* s_verts[2];
static u16* s_idx;
static int s_buf;
static Texture s_tex;
static int s_tex_no = -1;
static bool s_tex_ok, s_full = true;
static char s_dir[64];

// the effect texture table 0x6bc0b8 (0x4c9b20): data/pic/effect. kitchen00, passba00, passbb00, hbstair00 and
// water02 (7 to 10 and 14) are bar00's picture again, so the pack holds that one alone.
static const char* tex_name(int no)
{
	switch (no) {
	case 4: return "psground02";
	case 5: return "gesui01";
	case 11: return "apstair00";
	default: return "bar00";
	}
}

static u32 rnd(void)             // 0x4483b0, a seed of this file's own
{
	S.seed = (S.seed * 0xc1c64e6du + 0x3039u) & 0x7fffffffu;
	return S.seed;
}

// 0x4d1500: the first free slot, else the oldest
static void wave_add(int area, int ix, int iz, const Post* p)
{
	int at = 0;
	for (int i = 0; i < S.c->slots; i++) {
		if (!S.w[i].on) {
			at = i;
			break;
		}
		if (S.w[i].t > S.w[at].t)
			at = i;
	}
	S.w[at] = (Wave){ true, area, ix, iz, 0.0f, *p };
}

// 0x4d1120 for one area
static void wave_heights(const Area* a, int area, float* h)
{
	float dx2[64];
	for (int i = 0; i < S.c->slots; i++) {
		const Wave* w = &S.w[i];
		if (!w->on || w->area != area)
			continue;
		float reach = fmaxf(1.0f - w->t / w->p.lost, 0.0f) * w->p.maxd, front = w->p.vel * w->t;
		float r = fminf(reach, front), inv = r != 0.0f ? 1.0f / r : 0.0f, om = w->p.omega * RADIAN;
		for (int x = 0; x < a->nx; x++)
			dx2[x] = (float)((w->ix - x) * (w->ix - x)) * a->cell * a->cell;
		for (int z = 0; z < a->nz; z++) {
			float dz2 = (float)((w->iz - z) * (w->iz - z)) * a->cell * a->cell;
			if (dz2 > r * r)
				continue;
			for (int x = 0; x < a->nx; x++) {
				float d2 = dx2[x] + dz2;
				if (d2 > r * r)
					continue;
				float d = sqrtf(d2);
				h[z * a->nx + x] += sinf((d / w->p.vel + w->t) * om) * w->p.amp * (inv == 0.0f ? 0.0f : 1.0f - d * inv);
			}
		}
	}
}

// 0x4d19a0
static int area_at(float x, float z)
{
	for (int i = 0; i < S.c->areas; i++) {
		const Area* a = &AREAS[S.c->area0 + i];
		float dx = x - a->x, dz = z - a->z;
		if (dx > 0.0f && dx < a->nx * a->cell && dz > 0.0f && dz < a->nz * a->cell)
			return i;
	}
	return -1;
}

bool water_in_init(const char* pack_dir)
{
	snprintf(s_dir, sizeof s_dir, "%s", pack_dir);
	for (int i = 0; i < 2; i++)
		if (!s_verts[i])
			s_verts[i] = gfx_alloc(MAX_POINTS * sizeof(GfxVert));
	if (!s_idx)
		s_idx = gfx_alloc(MAX_TRIS * 3 * sizeof(u16));
	return s_verts[0] && s_verts[1] && s_idx;
}

void water_in_full(bool on) { s_full = on; }

void water_in_reset(void)
{
	S.room = -1;
	S.c = NULL;
	S.built = false;
	S.step_n = 0;
}

static void post_room(int room)
{
	S.room = room;
	S.c = NULL;
	for (unsigned i = 0; i < sizeof CLASSES / sizeof CLASSES[0]; i++)
		if (CLASSES[i].room == room)
			S.c = &CLASSES[i];
	S.built = S.gone = S.set = false;
	S.step_n = 0;
	int want = S.c ? S.c->tex : -1;
	if (want != s_tex_no) {
		if (s_tex_ok) {
			gfx_finish();
			tex_free(&s_tex);
		}
		s_tex_ok = false;
		s_tex_no = want;
		if (S.c) {
			char path[128];
			snprintf(path, sizeof path, "%s/effect/%s.t3x", s_dir, tex_name(want));
			s_tex_ok = tex_load_path(&s_tex, path);
			if (s_tex_ok)
				tex_repeat(&s_tex, true);
		}
	}
	if (!S.c || !s_idx)
		return;
	memset(S.w, 0, sizeof S.w);
	memset(S.last, 0, sizeof S.last);
	S.shown = 0;
	S.drop = 0.0f;
	S.acc = DT;
	S.timer = S.c->cls == 35 ? 40.0f : 0.0f;      // 0x4e41d0
	gfx_finish();                                 // the indices may still be read
	S.points = S.tris = 0;
	for (int i = 0; i < S.c->areas; i++) {
		const Area* a = &AREAS[S.c->area0 + i];
		S.first[i] = S.points;
		S.tri[i] = S.tris;
		for (int z = 0; z + 1 < a->nz; z++)
			for (int x = 0; x + 1 < a->nx; x++) {
				int p = S.points + z * a->nx + x;
				u16* t = &s_idx[S.tris * 3];
				t[0] = p, t[1] = p + a->nx, t[2] = p + 1;
				t[3] = p + 1, t[4] = p + a->nx, t[5] = p + a->nx + 1;
				S.tris += 2;
			}
		S.points += a->nx * a->nz;
	}
	gfx_changed(s_idx, S.tris * 3 * sizeof(u16));
}

void water_in_step(const float pos[3])
{
	if (S.c && S.step_n < 4)
		memcpy(S.step[S.step_n++], pos, sizeof S.step[0]);
}

// The vertices, 0x4d1a40: a point's light is the lamp's at the point (0x4ca200) and the reflection of its
// direction on the facet one row nearer (the first row: its own), towards the next column and row (0x4d1810).
static void build(const WaterInput* in)
{
	const Class* c = S.c;
	GfxVert* out = s_verts[s_buf ^ 1];
	float ang = fmodf(c->turn * RADIAN * S.timer, 6.2831853f);
	float ou = cosf(ang) * c->sway / 512.0f + c->shift, ov = sinf(ang) * c->sway / 512.0f + c->shift;
	const float* L = in->lamp_dir;
	for (int i = 0; i < c->areas; i++) {
		if (!(S.shown >> i & 1))
			continue;
		const Area* a = &AREAS[c->area0 + i];
		const float* h = &S.h[S.first[i]];
		int nx = a->nx, nz = a->nz;
		float cell = a->cell, y = a->y + S.drop;
		for (int z = 0; z < nz; z++)
			for (int x = 0; x < nx; x++) {
				float hh = h[z * nx + x];
				GfxVert* v = &out[S.first[i] + z * nx + x];
				v->x = a->x + x * cell, v->y = y + hh, v->z = a->z + z * cell;
				if (c->uv > 0.0f) {
					// the Enhanced Edition narrows it in the hallway by the kitchen (0x4e3061)
					v->u = x / (c->cls == 40 ? 1.75f : c->uv) * 0.25f + ou, v->v = z / c->uv * 0.25f + ov;
				} else {
					v->u = (float)x / (nx - 1), v->v = (float)z / (nz - 1);
				}
				float k = 0.0f;
				if (in->lamp) {
					float dx = v->x - in->lamp_pos[0], dy = v->y - in->lamp_pos[1], dz = v->z - in->lamp_pos[2];
					float d = sqrtf(dx * dx + dy * dy + dz * dz);
					float co = d > 0.0f ? (dx * L[0] + dy * L[1] + dz * L[2]) / d : 0.0f;
					if (d <= in->lamp_range && co > in->lamp_cos)
						k = (1.0f - d / in->lamp_range) * (co - in->lamp_cos) / (1.0f - in->lamp_cos);
				}
				float rgba[4] = { c->unlit[0], c->unlit[1], c->unlit[2], c->unlit[3] };
				if (k > 5e-6f && hh != 0.0f) {
					int fz = z ? z - 1 : 0, x1 = x + 1 < nx ? x + 1 : 0;
					float h0 = h[fz * nx + x], a0 = (x1 - x) * cell, a1 = h[fz * nx + x1] - h0;
					float b1 = h[(fz + 1) * nx + x] - h0, b2 = cell;
					float la = 1.0f / sqrtf(a0 * a0 + a1 * a1), lb = 1.0f / sqrtf(b1 * b1 + b2 * b2);
					a0 *= la, a1 *= la, b1 *= lb, b2 *= lb;
					float n[3] = { a1 * b2, -a0 * b2, a0 * b1 };
					float m = 2.0f * fabsf(n[0] * L[0] + n[1] * L[1] + n[2] * L[2]);
					float r[3] = { m * n[0] - L[0], m * n[1] - L[1], m * n[2] - L[2] };
					float len = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
					float g = len > 0.0f ? fabsf(r[0] * in->view[0] + r[1] * in->view[1] + r[2] * in->view[2]) / len : 0.0f;
					g = g < c->edge ? 0.0f : 1.0f - (1.0f - g) / (1.0f - c->edge);
					for (int j = 0; j < 3; j++) {
						float base = in->light[j] * c->lamp * k + 2.0f * in->ambient[j] * c->ambient;
						rgba[j] = fminf(base, 255.0f) + c->glint[j] * g;
					}
					rgba[3] = fminf(c->alpha, 255.0f) + c->glint[3] * g;
				}
				for (int j = 0; j < 4; j++)
					v->c[j] = (u8)(rgba[j] < 0.0f ? 0.0f : rgba[j] > 255.0f ? 255.0f : rgba[j]);
			}
	}
	gfx_changed(out, S.points * sizeof(GfxVert));
	s_buf ^= 1;
	S.built = true;
}

static void tick(const WaterInput* in)
{
	const Class* c = S.c;
	if (!S.set) {
		S.set = true;
		if (c->cls == 41 && (in->wish || ev_flag(148)))     // 0x4e29d0
			S.gone = true;
		if (c->cls == 39)
			S.drop = 320.0f;                      // 0x89f194: it comes up out of the elevator (0x4e37a0)
		if (c->cls == 29)
			water_in_step(in->player);            // 0x4e6be0
		return;
	}
	if (S.gone)
		return;
	if (c->cls == 39) {
		if (!ev_flag(501) && !ev_flag(502))
			return;
		if (ev_flag(502))
			S.drop = 0.0f;
	}
	int at = area_at(in->player[0], in->player[2]);
	if (c->areas == 1)
		S.shown = 1;
	else if (at >= 0)
		S.shown = AREAS[c->area0 + at].seen;
	else
		S.shown = c->cls == 27 ? 0xe : 0;         // 0x4e7a90
	if (c->cls == 35 && in->player[1] < -6000.0f)     // 0x6bc1c8
		S.shown = 0;
	for (int i = 0; i < S.step_n; i++) {
		int k = c->step.lost > 0.0f ? area_at(S.step[i][0], S.step[i][2]) : -1;
		if (k >= 0) {
			const Area* a = &AREAS[c->area0 + k];
			wave_add(k, (int)((S.step[i][0] - a->x) / a->cell), (int)((S.step[i][2] - a->z) / a->cell), &c->step);
		}
	}
	S.step_n = 0;
	for (int i = 0; i < c->areas; i++) {
		if ((!(S.shown >> i & 1) && c->cls != 27) || !(c->period < S.timer - S.last[i]))
			continue;
		const Area* a = &AREAS[c->area0 + i];
		int ix = (int)(rnd() % (u32)a->nx), iz = (int)(rnd() % (u32)a->nz);
		if (c->cls != 27) {                       // from a point of an edge
			if (rnd() % 3 == 0)
				ix = rnd() % 3 == 0 ? a->nx - 1 : 0;
			else
				iz = rnd() % 3 == 0 ? a->nz - 1 : 0;
		}
		wave_add(i, ix, iz, &c->stray);
		S.last[i] = S.timer;
	}
	memset(S.h, 0, S.points * sizeof(float));
	for (int i = 0; i < c->areas; i++)
		if (S.shown >> i & 1)
			wave_heights(&AREAS[c->area0 + i], i, &S.h[S.first[i]]);
	for (int i = 0; i < c->joins; i++) {          // 0x4d12f0
		const Join* j = &JOINS[c->join0 + i];
		int na = AREAS[c->area0 + j->a].nx, nb = AREAS[c->area0 + j->b].nx;
		float* p = &S.h[S.first[j->a] + j->az * na + j->ax];
		float* q = &S.h[S.first[j->b] + j->bz * nb + j->bx];
		for (int k = 0; k < j->n; k++, p += j->along_x ? 1 : na, q += j->along_x ? 1 : nb)
			*p = *q += *p;
	}
	for (int i = 0; i < c->slots; i++)            // 0x4d1620
		if (S.w[i].on && (S.w[i].t += DT) > S.w[i].p.lost)
			S.w[i].on = false;
	if (c->cls == 39 && ev_flag(501) && !ev_flag(502)) {
		S.drop -= 10.6666667f / 4.0f;             // 0x6bc1c4 / 0x89f158: four seconds
		if (S.drop <= 0.0f)
			ev_flag_set(502, true);
	}
	if (c->cls == 35 && ev_flag(503))
		S.gone = true;
	if (c->cls == 41) {
		if (ev_flag(147))
			S.drop += 50.0f / 10.0f;              // 0x6a6dac / gWaterLevelLoweringSteps (0x89ed8c)
		if (S.drop > 1700.0f || ev_flag(148))     // 0x6aef14
			S.gone = true;
	}
	S.timer += DT;
}

void water_in_update(const WaterInput* in, float dt)
{
	if (in->room != S.room)
		post_room(in->room);
	if (!S.c || !s_idx || !s_verts[0] || !s_verts[1])
		return;
	S.acc += dt;
	int n = 0;
	for (; S.acc >= DT && n < 4; n++) {
		S.acc -= DT;
		tick(in);
	}
	if (S.acc > DT)
		S.acc = DT;
	if (n && !S.gone && S.shown && s_full && s_tex_ok)
		build(in);
}

const char* water_in_status(void)
{
	static char s[64];
	if (!S.c)
		return NULL;
	int n = 0;
	for (int i = 0; i < S.c->slots; i++)
		n += S.w[i].on;
	snprintf(s, sizeof s, "water %d %s areas %x w%d down %.0f", S.c->cls, S.gone ? "gone" : s_tex_ok ? "on" : "no texture",
	         (unsigned)S.shown, n, S.drop);
	return s;
}

bool water_in_plain(void) { return !s_full || (S.c && !s_tex_ok); }

// 0x4d0d70: the texture times the colour, doubled; blended, no depth written, D3D fog off (on in 0x4ecc80's
// three: classes 37, 38 and 41)
void water_in_draw(const Mat4* proj, const Mat4* view, const GfxFog* fog)
{
	if (!S.c || S.gone || !S.built || !S.shown || !s_full || !s_tex_ok)
		return;
	int cls = S.c->cls;
	gfx_program(GFX_FLAT);
	gfx_projection(proj);
	gfx_modelview(view);
	gfx_fog(cls == 37 || cls == 38 || cls == 41 ? fog : NULL);
	gfx_depth(GFX_DEPTH_TEST_EQUAL);
	gfx_cull(GFX_CULL_NONE);
	gfx_blend(GFX_ALPHA);
	gfx_material(GFX_RGB_TEX_VERTEX, GFX_A_TEX_VERTEX, 0xffffffff);
	gfx_rgb_double(true);
	gfx_texture(&s_tex);
	gfx_vertices(s_verts[s_buf]);
	for (int i = 0; i < S.c->areas; i++)
		if (S.shown >> i & 1)
			gfx_draw_indexed(&s_idx[S.tri[i] * 3], ((i + 1 < S.c->areas ? S.tri[i + 1] : S.tris) - S.tri[i]) * 3);
	gfx_rgb_double(false);
}
