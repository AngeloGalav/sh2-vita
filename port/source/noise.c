#include "noise.h"
#include <math.h>
#include <string.h>

#define SIZE 128

static Texture s_tex[2];
static int s_cur;
static bool s_ready, s_on;
static u32 s_color;              // 0xAABBGGRR
static u32 s_rand = 0x2545f491;

// The PC's brightness levels as the gamma ramp's slope (0x47cb30: level 3 = 128, unchanged).
static const u8 s_ramp[8] = { 0x4b, 0x5a, 0x6e, 0x80, 0x8c, 0x9b, 0xb4, 0xdc };

static bool grain(Texture* t)
{
	if (!tex_new(t, SIZE, SIZE, TEX_L8))
		return false;
	tex_nearest(t, true);
	tex_repeat(t, true);
	return true;
}

bool noise_init(void)
{
	if (s_ready)
		return true;
	if (!grain(&s_tex[0]) || !grain(&s_tex[1]))
		return false;
	s_ready = true;
	noise_set(false, 3, false);
	return true;
}

void noise_set(bool on, int level, bool ps2)
{
	s_on = on;
	int k = s_ramp[level < 0 ? 0 : level > 7 ? 7 : level];
	// 0x47cb30: the grey is 350 - k up to 255; past that the alpha byte drops instead
	int v = 0x15e - k, grey, a2;
	if (v < 0xff) {
		grey = ps2 ? (int)lrintf(v / 7.4f) : v;      // the EE divides the byte by 7.4
		a2 = 0x60;
	} else {
		int t = 0x5f - k;
		grey = ps2 ? 0x22 : 0xff;
		a2 = 0x60 - t / 4;
	}
	// 0x4781e0: texture factor alpha 255 - ((base - 2 * a2) >> 2), base 0xff (the EE: 0x1d7)
	int e = a2 < 0x80 ? a2 * 2 : 0xff;
	int alpha = (0xff - (((ps2 ? 0x1d7 : 0xff) - e) >> 2)) & 0xff;
	// MODULATE2X of the grey and the texel: the texel's tint (0xde99 = 222, 210, 206) goes into
	// the colour here
	u32 r = grey * 222 / 255, g = grey * 210 / 255, b = grey * 206 / 255;
	s_color = (u32)alpha << 24 | b << 16 | g << 8 | r;
}

bool noise_on(void) { return s_on && s_ready; }

static inline u32 next(void)
{
	u32 x = s_rand;
	x ^= x << 13, x ^= x >> 17, x ^= x << 5;
	return s_rand = x;
}

// 0x478520 every frame: new random blocks (here: new random texels, the same four levels)
static void refill(Texture* t)
{
	// DXT1 with colour0 > colour1: index 0 colour0, 1 colour1 (black), 2 two thirds, 3 one third
	static const u8 level[4] = { 255, 0, 170, 85 };
	u8* p = t->pixels;
	for (int i = 0; i < SIZE * SIZE; i += 16) {
		u32 r = next();
		for (int k = 0; k < 16; k++, r >>= 2)
			p[i + k] = level[r & 3];
	}
	tex_changed(t);
}

Texture* noise_screen(void)
{
	static Texture tex[2];
	static int cur, ok;
	if (!ok)
		ok = grain(&tex[0]) && grain(&tex[1]) ? 1 : -1;
	if (ok < 0)
		return NULL;
	cur ^= 1;
	refill(&tex[cur]);
	return &tex[cur];
}

// One texel per unit of the 400 x 240 layout (the PC tiles its 128 texels four times over 640 pixels)
static void noise_rect(float x0, float y0, float x1, float y1)
{
	s_cur ^= 1;
	refill(&s_tex[s_cur]);
	gfx_2d();
	gfx_blend(GFX_ALPHA_INVERSE);         // D3DBLEND_INVSRCALPHA / D3DBLEND_SRCALPHA
	gfx_material(GFX_RGB_TEX_COLOUR, GFX_A_COLOUR, s_color);
	gfx_rgb_double(true);
	gfx_texture(&s_tex[s_cur]);
	const float uv[4] = { 0.0f, 0.0f, (x1 - x0) / SIZE, (y1 - y0) / SIZE };
	gfx_rect(x0, y0, x1, y1, uv);
}

void noise_draw(void)
{
	if (noise_on())
		noise_draw_always();
}

void noise_draw_always(void)
{
	noise_rect(0.0f, 0.0f, 400.0f, 240.0f);
}

void noise_draw_movie(float x0, float y0, float x1, float y1)
{
	// the PC draws its grain over the movies too (0x4781e0 runs in every frame); the Enhanced
	// Edition limits it to the picture (IDirect3DDevice8.cpp, the FMV vertex)
	if (noise_on())
		noise_rect(x0, y0, x1, y1);
}
