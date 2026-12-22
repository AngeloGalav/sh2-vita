#include "movie.h"
#include "vita/snd.h"
#include "perf.h"
#include "noise.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sfx.h"
#include "levels.h"

// pl_mpeg is plain C without SIMD; -O3 lets GCC unroll its IDCT and motion compensation loops.
#pragma GCC push_options
#pragma GCC optimize("O3")
#define PL_MPEG_IMPLEMENTATION
// File reads happen in chunks of this size: short ones keep the two decoder threads from waiting long
// on each other's file access.
#define PLM_BUFFER_DEFAULT_SIZE (16 * 1024)
#include "third_party/pl_mpeg.h"
#pragma GCC pop_options

#define MOVIE_DIR DATA_DIR "/movie"
#define LOG_PATH DATA_DIR "/movie_log.txt"
#define TEX_W 512                   // smallest power-of-two texture holding a 400x240 picture
#define TEX_H 256
#define NSLOT 8                     // decoded frames waiting for display (absorbs runs of slow frames)
#define MIN_SLOTS 3                 // fewer when memory is short, down to this
#define NABUF 6                     // sound buffers
#define ABUF_SAMPLES (2 * PLM_AUDIO_SAMPLES_PER_FRAME)      // per buffer, 72 ms at 32 kHz
#define LOG_FRAMES 16384
#define DISPLAY_LAG (1.0 / 60.0)    // a frame drawn now is on screen from the next vblank

// The PC asks for PS2 names; Movie_BinkPlay (0x43d770) plays these from another file's audio track.
static const struct { const char* name; const char* file; int track; } s_alias[] = {
	{ "open_bgm", "open", 0 }, { "open_voc", "open", 1 },
	{ "end_mria", "end", 0 }, { "end_rbrt", "end", 1 }, { "end_scde", "end", 2 }, { "ending", "end", 3 },
};

typedef struct {
	u8 *y, *cb, *cr;            // one block
	double time;
} Slot;

static bool s_ready, s_sound;
static bool s_log;
static char s_status[64] = "no movie";

// Current movie
static bool s_active;
static char s_name[24];
static plm_t* s_vplm;               // video, owned by the decoder thread while it runs
static plm_t* s_aplm;               // audio, owned by the audio thread while it runs
static int s_w, s_h, s_tracks;
static double s_fps, s_duration;
static Texture s_tex[2];
static int s_front;                 // texture shown; the next frame goes into the other one
static u32 s_front_idx;             // its frame number
static bool s_have_frame;
static Slot s_slot[NSLOT];
static u32 s_nslot;                 // slots allocated for this movie
static u32 s_wr, s_rd;              // frames produced / consumed (decoder writes s_wr, main s_rd)
static volatile bool s_quit, s_vdone, s_go;   // s_go: both threads exist, start working
static SysThread *s_vthread, *s_athread;

// Audio
static SndBuf s_wbuf[NABUF];
static s16* s_pcm;
// Written by the audio thread before snd_queue (whose lock orders the stores), read by clock_now on
// the main thread once the mixer has the buffer queued or playing.
static u64 s_buf_start[NABUF];      // first sample of each queued buffer within the stream
static bool s_buf_used[NABUF];
static u64 s_queued;                // samples handed to the mixer so far
static u32 s_rate;
static float s_again = 1.0f;      // the track's gain to the movies' loudness (levels.h)
static LevelLimiter s_alim;
static bool s_has_audio, s_audio_over, s_started;
static volatile bool s_audio_eof;   // set by the audio thread
static volatile u32 s_abufs;        // buffers queued so far
static double s_clock;              // seconds of movie shown so far (monotonic)
static u64 s_tick_base;             // tick clock (no audio, or after the audio ended)
static double s_tick_from;
static u64 s_start_tick;

// Timing (sys_time)
static u64 s_dec_sum, s_dec_max, s_copy_sum;
static u32 s_dec_n, s_dec_over;     // frames decoded, of those slower than one frame period
static u64 s_conv_sum, s_conv_max, s_aud_sum;
static u32 s_conv_n, s_aud_n;
static u32 s_shown, s_dropped;
static u32* s_frame_ticks;          // per-frame decode ticks for the log
static u32 s_drop_at[64];           // the first dropped frames, for the log
static u32 s_updates, s_depth_sum, s_starved;   // queue depth seen by movie_update

static inline u32 load_acq(u32* p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static inline void store_rel(u32* p, u32 v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }
static double ms(u64 us) { return us / 1000.0; }

bool movie_init(void)
{
	s_pcm = malloc(NABUF * ABUF_SAMPLES * 2 * sizeof(s16));
	s_sound = snd_init();                // without it movies run on the tick clock
	s_ready = s_pcm != NULL;
	snprintf(s_status, sizeof s_status, "ready (sound %s)", s_sound ? "ok" : "off");
	return s_ready;
}

void movie_exit(void)
{
	movie_stop();
	free(s_pcm);
	s_pcm = NULL;
	s_ready = s_sound = false;
}

void movie_debug(bool log) { s_log = log; }

bool movie_active(void) { return s_active; }
static u32 s_plays;
u32 movie_plays(void) { return s_plays; }

// Decoder thread: keeps up to s_nslot frames decoded ahead of the display. It decodes every frame
// (P and B frames need their references); the main thread drops frames that come too late.
static void decode_thread(void* arg)
{
	(void)arg;
	while (!s_go && !s_quit)
		sys_sleep(1000);
	while (!s_quit) {
		if (s_wr - load_acq(&s_rd) >= s_nslot) {
			sys_sleep(2000);
			continue;
		}
		u64 t0 = sys_time();
		plm_frame_t* f = plm_decode_video(s_vplm);
		if (!f)
			break;
		u64 t1 = sys_time();
		Slot* s = &s_slot[s_wr % s_nslot];
		// planes are padded to whole macroblocks; movies.py encodes multiples of 16, but be safe
		for (int r = 0; r < s_h; r++)
			memcpy(s->y + r * s_w, f->y.data + r * f->y.width, s_w);
		for (int r = 0; r < s_h / 2; r++) {
			memcpy(s->cb + r * s_w / 2, f->cb.data + r * f->cb.width, s_w / 2);
			memcpy(s->cr + r * s_w / 2, f->cr.data + r * f->cr.width, s_w / 2);
		}
		s->time = f->time;
		u64 t2 = sys_time();
		u64 d = t1 - t0;
		if (s_frame_ticks && s_dec_n < LOG_FRAMES)
			s_frame_ticks[s_dec_n] = (u32)d;
		s_dec_sum += d;
		s_copy_sum += t2 - t1;
		if (d > s_dec_max)
			s_dec_max = d;
		if (d > SYS_SECOND / s_fps)
			s_dec_over++;
		s_dec_n++;
		store_rel(&s_wr, s_wr + 1);
	}
	s_vdone = true;
}

// Refills every free sound buffer with decoded MP2.
static void audio_feed(void)
{
	for (int i = 0; i < NABUF && !s_audio_eof; i++) {
		SndBuf* w = &s_wbuf[i];
		if (w->status != SND_FREE && w->status != SND_DONE)
			continue;
		u64 t0 = sys_time();
		s16* out = s_pcm + i * ABUF_SAMPLES * 2;
		u32 n = 0;
		while (n + PLM_AUDIO_SAMPLES_PER_FRAME <= ABUF_SAMPLES) {
			plm_samples_t* smp = plm_decode_audio(s_aplm);
			if (!smp) {
				s_audio_eof = true;
				break;
			}
			const float* in = smp->interleaved;
			s16* o = out + n * 2;
			static s32 lr[PLM_AUDIO_SAMPLES_PER_FRAME * 2];
			for (u32 k = 0; k < smp->count * 2; k++)
				lr[k] = (s32)(in[k] * 32767.0f * s_again);
			levels_limiter(&s_alim, lr, (int)smp->count, s_rate);
			for (u32 k = 0; k < smp->count * 2; k++)
				o[k] = levels_limit(lr[k]);
			n += smp->count;
		}
		if (!n)
			break;
		w->pcm = out, w->frames = n;
		s_buf_start[i] = s_queued;
		s_buf_used[i] = true;
		s_queued += n;
		snd_queue(MOVIE_CH, w);
		s_abufs++;
		s_aud_sum += sys_time() - t0;
		s_aud_n++;
	}
}

// Audio thread: keeps the sound buffers full. The audio instance reads through the whole file to
// find its packets; those card reads and the MP2 decoding stay off the main thread, where a slow read
// would make the display miss refreshes.
static void audio_thread(void* arg)
{
	(void)arg;
	while (!s_go && !s_quit)
		sys_sleep(1000);
	while (!s_quit && !s_audio_eof) {
		audio_feed();
		sys_sleep(8000);
	}
}

static void free_movie(void)
{
	if (s_vplm)
		plm_destroy(s_vplm);
	if (s_aplm)
		plm_destroy(s_aplm);
	s_vplm = s_aplm = NULL;
	for (int i = 0; i < NSLOT; i++) {
		if (s_slot[i].y)
			free(s_slot[i].y);   // one block per slot: y, then cb, then cr
		s_slot[i].y = NULL;
	}
	for (int i = 0; i < 2; i++)
		tex_free(&s_tex[i]);
	memset(s_tex, 0, sizeof s_tex);
	free(s_frame_ticks);
	s_frame_ticks = NULL;
}

static void resolve(const char* name, char* file, size_t size, int* track)
{
	// accept "d:\data\movie\toilet.sfd" style paths as the PC passes them
	const char* b = name;
	for (const char* p = name; *p; p++)
		if (*p == '/' || *p == '\\')
			b = p + 1;
	char base[24];
	snprintf(base, sizeof base, "%s", b);
	char* dot = strrchr(base, '.');
	if (dot)
		*dot = 0;
	*track = 0;
	snprintf(file, size, "%s", base);
	for (size_t i = 0; i < sizeof s_alias / sizeof s_alias[0]; i++)
		if (!strcmp(base, s_alias[i].name)) {
			snprintf(file, size, "%s", s_alias[i].file);
			*track = s_alias[i].track;
		}
	snprintf(s_name, sizeof s_name, "%s", base);
}

bool movie_exists(const char* name)
{
	char file[24], path[96];
	int track;
	resolve(name, file, sizeof file, &track);
	snprintf(path, sizeof path, MOVIE_DIR "/%s.mpg", file);
	FILE* f = sys_open(path, "rb");
	if (f)
		fclose(f);
	return f != NULL;
}

bool movie_start(const char* name)
{
	movie_stop();
	if (!s_ready)
		return false;
	char file[24], path[96];
	int track;
	resolve(name, file, sizeof file, &track);
	snprintf(path, sizeof path, MOVIE_DIR "/%s.mpg", file);

	s_vplm = plm_create_with_filename(path);
	s_aplm = s_vplm ? plm_create_with_filename(path) : NULL;
	if (!s_vplm || !s_aplm || !plm_get_num_video_streams(s_vplm)) {
		snprintf(s_status, sizeof s_status, "missing movie/%s.mpg", file);
		free_movie();
		return false;
	}
	plm_set_audio_enabled(s_vplm, false);
	plm_set_video_enabled(s_aplm, false);
	s_w = plm_get_width(s_vplm) & ~7;
	s_h = plm_get_height(s_vplm) & ~7;
	s_fps = plm_get_framerate(s_vplm);
	s_tracks = plm_get_num_audio_streams(s_aplm);
	if (s_w < 8 || s_h < 8 || s_w > TEX_W || s_h > TEX_H || s_fps <= 0.0) {
		snprintf(s_status, sizeof s_status, "bad movie %dx%d", s_w, s_h);
		free_movie();
		return false;
	}
	s_duration = plm_get_duration(s_aplm);
	s_has_audio = s_sound && s_tracks > 0;
	if (s_has_audio) {
		// The audio decoder read its first frames from stream 0 when it was created; starting over
		// keeps them out of another track (open_voc began with 108 ms of open_bgm).
		plm_set_audio_stream(s_aplm, track < s_tracks ? track : 0);
		plm_rewind(s_aplm);
		// the track brought to the movies' loudness (levels.h); a pack with no measurement as it was
		char mpg[32];
		snprintf(mpg, sizeof mpg, "%s.mpg", file);
		s_again = levels_gain(MOVIE_DIR, mpg, track < s_tracks ? track : 0, LEVEL_MOVIE, LEVEL_PEAK_MOVIE, 1.0f);
		memset(&s_alim, 0, sizeof s_alim);
		s_rate = plm_get_samplerate(s_aplm);
		s_has_audio = s_rate > 0;
	}

	bool ok = true;
	for (int i = 0; i < 2 && ok; i++)
		ok = tex_new(&s_tex[i], TEX_W, TEX_H, TEX_RGB565);       // black outside the picture
	u32 frame_bytes = s_w * s_h * 3 / 2;
	for (s_nslot = 0; ok && s_nslot < NSLOT; s_nslot++) {
		u8* m = malloc(frame_bytes);
		if (!m)
			break;
		s_slot[s_nslot].y = m;
		s_slot[s_nslot].cb = m + s_w * s_h;
		s_slot[s_nslot].cr = m + s_w * s_h * 5 / 4;
	}
	ok = ok && s_nslot >= MIN_SLOTS;
	if (!ok) {
		snprintf(s_status, sizeof s_status, "out of memory");
		free_movie();
		return false;
	}
	if (s_log)
		s_frame_ticks = malloc(LOG_FRAMES * sizeof(u32));

	s_wr = s_rd = 0;
	s_quit = s_vdone = false;
	s_have_frame = false;
	s_front = 0;
	s_front_idx = 0;
	s_dec_sum = s_dec_max = s_copy_sum = s_conv_sum = s_conv_max = s_aud_sum = 0;
	s_dec_n = s_dec_over = s_conv_n = s_aud_n = s_shown = s_dropped = 0;
	s_updates = s_depth_sum = s_starved = 0;
	s_queued = 0;
	s_audio_eof = s_audio_over = s_started = false;
	s_clock = 0.0;
	memset(s_buf_used, 0, sizeof s_buf_used);

	if (s_has_audio) {
		snd_reset(MOVIE_CH);
		snd_format(MOVIE_CH, (float)s_rate, true);
		snd_pause(MOVIE_CH, true);               // starts once the first frames are decoded
		memset(s_wbuf, 0, sizeof s_wbuf);
	}

	s_abufs = 0;
	s_audio_eof = !s_has_audio;
	s_go = false;
	s_vthread = sys_thread(decode_thread, NULL, 128 * 1024);
	if (s_vthread && s_has_audio && !(s_athread = sys_thread(audio_thread, NULL, 64 * 1024))) {
		s_quit = true;                   // both or neither
		sys_thread_join(s_vthread);
		s_vthread = NULL;
	}
	s_go = true;
	if (!s_vthread) {
		snprintf(s_status, sizeof s_status, "no decoder thread");
		if (s_has_audio)
			snd_reset(MOVIE_CH);
		free_movie();
		return false;
	}
	s_active = true;
	s_start_tick = sys_time();
	snprintf(s_status, sizeof s_status, "%s %dx%d %s", s_name, s_w, s_h, s_has_audio ? "" : "(no audio)");
	return true;
}

static void write_log(void)
{
	FILE* f = sys_open(LOG_PATH, "a");
	if (!f)
		return;
	fprintf(f, "movie %s %dx%d %.3f fps\n", s_name, s_w, s_h, s_fps);
	fprintf(f, "decoded %lu avg %.2f ms max %.2f ms over %lu copy %.2f ms convert avg %.2f ms max %.2f ms "
	        "audio %.2f ms/buffer shown %lu dropped %lu\n",
	        (unsigned long)s_dec_n, s_dec_n ? ms(s_dec_sum) / s_dec_n : 0.0, ms(s_dec_max), (unsigned long)s_dec_over,
	        s_dec_n ? ms(s_copy_sum) / s_dec_n : 0.0, s_conv_n ? ms(s_conv_sum) / s_conv_n : 0.0, ms(s_conv_max),
	        s_aud_n ? ms(s_aud_sum) / s_aud_n : 0.0, (unsigned long)s_shown, (unsigned long)s_dropped);
	fprintf(f, "updates %lu, average queue %.2f of %lu frames, empty %lu times, memory free %lu KB\n",
	        (unsigned long)s_updates, s_updates ? (double)s_depth_sum / s_updates : 0.0, (unsigned long)s_nslot,
	        (unsigned long)s_starved, (unsigned long)(sys_mem_free() / 1024));
	if (s_dropped) {
		fprintf(f, "dropped:");
		for (u32 i = 0; i < s_dropped && i < 64; i++)
			fprintf(f, " %lu", (unsigned long)s_drop_at[i]);
		fprintf(f, "\n");
	}
	if (s_frame_ticks) {
		u32 n = s_dec_n < LOG_FRAMES ? s_dec_n : LOG_FRAMES;
		for (u32 i = 0; i < n; i++)
			fprintf(f, "%.2f%c", ms(s_frame_ticks[i]), (i % 16) == 15 || i + 1 == n ? '\n' : ' ');
	}
	fclose(f);
}

void movie_stop(void)
{
	if (!s_active)
		return;
	s_quit = true;
	sys_thread_join(s_vthread);
	sys_thread_join(s_athread);
	s_vthread = s_athread = NULL;
	if (s_has_audio)
		snd_reset(MOVIE_CH);
	if (s_log)
		write_log();
	gfx_finish();           // the GPU may still be reading the last frame's texture
	free_movie();
	s_active = false;
	snprintf(s_status, sizeof s_status, "%s: %lu shown, %lu dropped", s_name, (unsigned long)s_shown,
	         (unsigned long)s_dropped);
}

// Seconds of movie that should be on screen now: the sample the mixer is playing, or the tick clock when
// there is no audio (or it ended before the picture).
static double clock_now(void)
{
	double t = s_clock;
	if (s_has_audio && !s_audio_over) {
		u16 seq = snd_seq(MOVIE_CH);
		u32 pos = snd_pos(MOVIE_CH);
		for (int i = 0; i < NABUF; i++)
			if (s_buf_used[i] && s_wbuf[i].seq == seq &&
			    (s_wbuf[i].status == SND_PLAYING || s_wbuf[i].status == SND_QUEUED)) {
				t = (double)(s_buf_start[i] + pos) / s_rate;
				break;
			}
		bool idle = s_audio_eof;
		for (int i = 0; i < NABUF; i++)
			if (s_wbuf[i].status == SND_PLAYING || s_wbuf[i].status == SND_QUEUED)
				idle = false;
		if (idle) {
			s_audio_over = true;
			t = (double)s_queued / s_rate;
			s_tick_from = t > s_clock ? t : s_clock;
			s_tick_base = sys_time();
		}
	} else {
		t = s_tick_from + (double)(sys_time() - s_tick_base) / SYS_SECOND;
	}
	if (t > s_clock)
		s_clock = t;
	return s_clock;
}

// The frame into a texture: BT.601 with the video (16..235) range
static void convert(const Slot* s, Texture* t)
{
	u16* dst = (u16*)t->pixels;
	for (int y = 0; y < s_h; y += 2)
		for (int x = 0; x < s_w; x += 2) {
			int cb = s->cb[(y / 2) * (s_w / 2) + x / 2] - 128;
			int cr = s->cr[(y / 2) * (s_w / 2) + x / 2] - 128;
			int rv = 409 * cr + 128, gu = -100 * cb - 208 * cr + 128, bu = 516 * cb + 128;
			for (int dy = 0; dy < 2; dy++)
				for (int dx = 0; dx < 2; dx++) {
					int px = x + dx, py = y + dy;
					int l = (s->y[py * s_w + px] - 16) * 298;
					int r = (l + rv) >> 8, g = (l + gu) >> 8, b = (l + bu) >> 8;
					r = r < 0 ? 0 : r > 255 ? 255 : r;
					g = g < 0 ? 0 : g > 255 ? 255 : g;
					b = b < 0 ? 0 : b > 255 ? 255 : b;
					dst[py * TEX_W + px] = (u16)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
				}
		}
	tex_changed(t);
}

// The next decoded frame into the texture not on screen, which then is.
static void show_next(void)
{
	const Slot* s = &s_slot[s_rd % s_nslot];
	int back = s_front ^ 1;
	u64 t0 = sys_time();
	convert(s, &s_tex[back]);
	u64 d = sys_time() - t0;
	s_conv_sum += d;
	s_conv_n++;
	if (d > s_conv_max)
		s_conv_max = d;
	s_front = back;
	s_front_idx = s_rd;
	s_have_frame = true;
	s_shown++;
	store_rel(&s_rd, s_rd + 1);
}

bool movie_update(u32 down)
{
	if (!s_active)
		return false;
	if (down & (PAD_CROSS | PAD_START)) {
		movie_stop();
		return false;
	}
	if (!s_started) {
		// a short head start for the decoders, so the first frames are not dropped
		bool ready = (load_acq(&s_wr) >= 2 || s_vdone) && (s_abufs >= 2 || s_audio_eof);
		ready = ready || sys_time() - s_start_tick > SYS_SECOND / 2;
		if (!ready)
			return true;
		s_started = true;
		if (s_has_audio)
			snd_pause(MOVIE_CH, false);
		else
			s_tick_base = sys_time(), s_tick_from = 0.0;
	}
	// the frame nearest to what the speaker plays when this one reaches the screen
	double t = clock_now() + DISPLAY_LAG + 0.5 / s_fps;
	u32 wr = load_acq(&s_wr);
	s_updates++;
	s_depth_sum += wr - s_rd;
	if (wr == s_rd && !s_vdone)
		s_starved++;
	while (s_rd < wr && s_slot[s_rd % s_nslot].time <= t) {
		// a later frame is due as well: this one is late, skip it
		if (s_rd + 1 < wr && s_slot[(s_rd + 1) % s_nslot].time <= t) {
			if (s_dropped < 64)
				s_drop_at[s_dropped] = s_rd;
			store_rel(&s_rd, s_rd + 1);
			s_dropped++;
			continue;
		}
		show_next();
		break;
	}
	bool video_over = s_vdone && s_rd == load_acq(&s_wr);
	bool audio_over = !s_has_audio || s_audio_over;
	if (video_over && audio_over) {
		movie_stop();
		return false;
	}
	return true;
}

// Black at alpha a over what the screen shows (the fade out after a movie).
static void draw_black(float a)
{
	gfx_2d();
	gfx_material(GFX_RGB_COLOUR, GFX_A_COLOUR, (u32)(a * 255.0f) << 24);
	gfx_rect(0.0f, 0.0f, 400.0f, 240.0f, NULL);
}

static void draw_frame(float alpha);

void movie_draw(void) { draw_frame(1.0f); }

// The current frame; alpha below 1 lays it over what the screen shows (the fade in from the game's
// last picture), without the noise.
static void draw_frame(float alpha)
{
	if (!s_active || !s_have_frame)
		return;
	// The Enhanced Edition's FullscreenVideos (Auto, which plays as Fill): the picture at its own shape
	// zoomed to fill the 16:9 display, what is past it cut off. movies.py's frames have square pixels;
	// the 400 x 240 layout is 2.4 x 2.27 display pixels a unit.
	float W, H;
	if ((float)s_w / s_h < 960.0f / 544.0f)
		W = 400.0f, H = 960.0f * s_h / s_w * (240.0f / 544.0f);
	else
		H = 240.0f, W = 544.0f * s_w / s_h * (400.0f / 960.0f);
	float x0 = (400.0f - W) * 0.5f, y0 = (240.0f - H) * 0.5f;
	float u0 = (0.0f - x0) / W * s_w / TEX_W, u1 = (400.0f - x0) / W * s_w / TEX_W;
	float v0 = (0.0f - y0) / H * s_h / TEX_H, v1 = (240.0f - y0) / H * s_h / TEX_H;
	x0 = x0 > 0.0f ? x0 : 0.0f, y0 = y0 > 0.0f ? y0 : 0.0f;
	gfx_2d();
	gfx_blend(alpha < 1.0f ? GFX_ALPHA : GFX_OPAQUE);
	gfx_material(GFX_RGB_TEX, GFX_A_COLOUR, (u32)(alpha * 255.0f) << 24);
	gfx_texture(&s_tex[s_front]);
	const float uv[4] = { u0, v0, u1, v1 };
	gfx_rect(0.0f, 0.0f, 400.0f, 240.0f, uv);
	// the Noise Effect over the picture (noise.c)
	if (alpha >= 1.0f)
		noise_draw_movie(x0, y0, 400.0f - x0, 240.0f - y0);
}

static bool s_skip_all;
void movie_skip_all(bool on) { s_skip_all = on; }

// The game's hooks (main.c): the music that plays under a movie and the subtitles over it.
static MovieHooks s_hooks;
static bool s_music;                 // begin() said the game's music goes on under this movie
static u64 s_music_tick;             // when music_step last ran
void movie_set_hooks(const MovieHooks* h)
{
	if (h)
		s_hooks = *h;
	else
		memset(&s_hooks, 0, sizeof s_hooks);
}

// The PC's movie loop (0x43ded0) runs SeBgmManager (0x516080) every frame except for gero.sfd, so the
// stage's music goes on under the movie; the fades and the frame loop here call this once a frame.
static void music_step(void)
{
	if (!s_music || !s_hooks.tick)
		return;
	u64 now = sys_time();
	float dt = s_music_tick ? (float)(now - s_music_tick) / SYS_SECOND : 0.0f;
	s_music_tick = now;
	s_hooks.tick(dt > 0.1f ? 0.1f : dt);
}

// Transitions (port/MOVIES.md, "Fades"): a movie no longer cuts in over the game. The game's last
// picture stays on the view (nothing clears it), and the movie's first frame is laid over it
// at a growing alpha, so the room fades into the movie's first picture (white for the Laura scenes,
// black for most) before the movie's clock and sound start. After the movie, or when it is skipped,
// its last picture fades to black the same way. Each frame blends over the last one, so the alpha
// of a step is what is left to cover: (f - f_prev) / (1 - f_prev).
#define FADE_IN 0.75f
#define FADE_OUT 0.4f

typedef void (*FadeDraw)(float a);

// Runs one fade of `secs` drawing `draw` at each step's alpha. A skip key during it ends it at once
// (skip true: the caller's movie stops too).
static void fade(float secs, FadeDraw draw, bool* skip)
{
	u64 t0 = sys_time();
	float prev = 0.0f;
	while (prev < 1.0f) {
		pad_read();
		u32 kd = pad_down();
		if (skip && (kd & (PAD_CROSS | PAD_START))) {
			*skip = true;
			return;
		}
		music_step();
		float f = (float)(sys_time() - t0) / SYS_SECOND / secs;
		f = f > 1.0f ? 1.0f : f;
		f = f * f * (3.0f - 2.0f * f);          // eased at both ends
		float a = prev >= 1.0f ? 1.0f : (f - prev) / (1.0f - prev);
		perf_crumb("movie frame");
		gfx_begin();                     // no clear: blend over the last picture, where it is
		draw(a > 1.0f ? 1.0f : a);
		gfx_end();
		prev = f;
	}
}

static void fade_in_step(float a) { draw_frame(a); }

// Waits (up to a second) for the first frame, shows it into the game's picture, then lets the movie
// run from it: the clock starts on the first movie_update after this.
static void fade_in(void)
{
	u64 t0 = sys_time();
	while (load_acq(&s_wr) < 1 && !s_vdone && sys_time() - t0 < SYS_SECOND) {
		music_step();
		sys_sleep(2000);
	}
	if (load_acq(&s_wr) < 1)
		return;
	show_next();                             // frame 0, on screen from the start
	bool skip = false;
	fade(FADE_IN, fade_in_step, &skip);
	if (skip)
		movie_stop();                        // the loop then ends at once, into the fade out
	s_start_tick = sys_time();       // the decoders' head start counts from here
}

bool movie_play(const char* name)
{
	if (s_skip_all)
		return true;                 // playtest.c: movies count as watched
	if (!movie_start(name))
		return false;
	s_plays++;
	// The game start sound plays out over the movie's start: 0x4a2b30 and what it calls touch no other
	// sound (see below), so it stays out of the channels held here.
	int keep_ch = sfx_channel(SFX_GAME_START);
	// The game decides whether its music goes on (the PC: every movie but gero.sfd, in the game).
	s_music = s_hooks.begin && s_hooks.begin(name);
	s_music_tick = 0;
	// Music and effects stop for the movie: their channels are paused (nothing refills them while
	// this loop runs) and continue afterwards from where they were.
	bool paused[SND_CHANNELS] = { false };
	// The PC doesn't stop the music for a movie: its caller (0x4a2b30, from the stage programs
	// such as EvProgPrologueInToilet) and what it calls (0x43ddb0, 0x43dd30 Movie_BinkPlay,
	// 0x43dde0) touch no other sound. Music and voices keep playing (their reader threads refill
	// them on their own). The effects channels (sfx.c, 8..23) are still held, which is
	// the port's own, not checked against the PC's per-frame movie code.
	if (s_sound)
		for (int ch = 8; ch < SND_CHANNELS; ch++)
			if (ch != MOVIE_CH && ch != keep_ch && !(s_music && ch == 0) && !snd_paused(ch)) {
				snd_pause(ch, true);
				paused[ch] = true;
			}
	// The picture is chosen by the audio clock, which steps every 21 ms (snd.c's grain). At the game's
	// 30 fps beat a 29.97 fps movie then finds no new frame on one beat and two on the next, and drops
	// one: about 19 new frames a second in vita_log.txt. Checking at every refresh keeps them all.
	float fps_was = gfx_fps(60.0f);
	fade_in();
	for (;;) {
		pad_read();
		u32 kd = pad_down();
		music_step();
		if (!movie_update(kd))
			break;
		perf_crumb("movie frame");
		gfx_begin();
		gfx_clear(0xff000000);
		movie_draw();
		if (s_hooks.overlay)
			s_hooks.overlay(name, s_front_idx);      // the subtitles
		gfx_end();
	}
	movie_stop();
	fade(FADE_OUT, draw_black, NULL);
	gfx_fps(fps_was);
	for (int ch = 0; ch < SND_CHANNELS; ch++)
		if (paused[ch])
			snd_pause(ch, false);
	s_music = false;
	if (s_hooks.end)
		s_hooks.end(name);
	// black while the caller loads what comes next, instead of the last movie frame
	perf_crumb("movie frame");
	gfx_begin();
	gfx_clear(0xff000000);
	gfx_end();
	return true;
}
