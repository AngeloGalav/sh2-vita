#include "gameover.h"
#include "audio.h"
#include "font.h"
#include "sfx.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define PACK_VOICE DATA_DIR "/sound/voice/143.adx"

static Texture s_tex;
static bool s_ok, s_on;
static int s_step;               // 0x9503bc
static float s_t, s_level;       // the step's timer; the text's brightness 0..0x60 (0x9503b8)
static int s_jitter[6];
static float s_jit_t;

bool gameover_init(const char* pack_dir)
{
	char path[128];
	snprintf(path, sizeof path, "%s/ui/gameover.t3x", pack_dir);
	s_ok = tex_load_path(&s_tex, path);
	return s_ok;
}

void gameover_start(void)
{
	// 0x498780: the sound stops (0x3f4) and SE 60143 plays (voice.afs 143)
	audio_stop_music();
	audio_stop_voice();
	sfx_stop_all();
	audio_play_voice(PACK_VOICE, 1.0f);
	s_on = true;
	s_step = 0;
	s_t = 0.0f;
	s_level = 0.0f;
}

bool gameover_active(void) { return s_on; }

bool gameover_update(float dt)
{
	if (!s_on)
		return false;
	float ticks = dt * 60.0f;
	s_t += dt;
	switch (s_step) {
	case 0:                      // a second of black
		if (s_t >= 1.0f)
			s_step++, s_t = 0.0f;
		break;
	case 1:                      // up by 2 a tick to 0x60
		if ((s_level += 2.0f * ticks) >= 96.0f)
			s_level = 96.0f, s_step++, s_t = 0.0f;
		break;
	case 2:                      // two seconds
		if (s_t >= 2.0f)
			s_step++, s_t = 0.0f;
		break;
	case 3:                      // down by 4 a tick
		if ((s_level -= 4.0f * ticks) <= 0.0f)
			s_level = 0.0f, s_step++, s_t = 0.0f;
		break;
	default:                     // the fade (already black) and back to the title
		if (s_t >= 0.5f) {
			s_on = false;
			audio_stop_voice();
			return false;
		}
	}
	// 0x496ee0: each copy moves by rand() % 30 - 15 lines a frame
	s_jit_t += dt;
	if (s_jit_t >= 1.0f / 30.0f) {
		s_jit_t = 0.0f;
		for (int i = 0; i < 6; i++)
			s_jitter[i] = rand() % 30 - 15;
	}
	return true;
}

void gameover_draw_top(MapDrawFn draw)
{
	if (!s_on || !s_ok || !draw || s_level <= 0.0f)
		return;
	// 0x496ee0 with the table 0x496c90 makes: the second and third rows of the sheet (v 48, 96), each three
	// times with its own jump, then the first row steady, all 160 x 48 round the middle in the menus' units
	// (x -80..80, y -24..23), at the same grey (0x60 of the PS2's 0x80 at most), blended by the texture
	{
		u32 g = (u32)(s_level * 2.0f);
		g = g > 255 ? 255 : g;
		u32 c = g << 24 | g << 16 | g << 8 | 0xff;
		const float kx = 0.625f, ky = 0.46875f, x0 = 200.0f - 80.0f * kx, x1 = 200.0f + 80.0f * kx;
		const float u1 = 160.0f / 256.0f;
		for (int i = 0; i < 7; i++) {
			float v0 = i < 6 ? (i % 2 ? 96.0f : 48.0f) : 0.0f, dy = i < 6 ? (float)s_jitter[i] : 0.0f;
			float y0 = 120.0f + (-24.0f + dy) * ky, y1 = 120.0f + (23.0f + dy) * ky;
			float t0 = v0 / 256.0f, t1 = (v0 + 47.0f) / 256.0f;
			MapVert v[6] = { { x0, y0, 0, t0 }, { x1, y0, u1, t0 }, { x1, y1, u1, t1 },
			                 { x0, y0, 0, t0 }, { x1, y1, u1, t1 }, { x0, y1, 0, t1 } };
			draw(&s_tex, v, 6, c);
		}
	}
}
