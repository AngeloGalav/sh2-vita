#include "perf.h"
#include "audio.h"
#include "vita/gfx.h"
#include <malloc.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static struct {
	char pack[96];
	bool log_frames, log_mem;
	u64 t_begin, t_render;
	// sums over the current second
	u32 frames, total;
	float upd_sum, upd_max, ren_sum, ren_max, cpu_sum, tot_max;
	char status[64], mem[64];
	// named parts of the current frame, for the slow frame lines
	struct { const char* name; float ms; } part[32];
	int nparts;
	// perf.txt lines wait here and go out with the once-a-second line: a file write costs tens of
	// ms, and a write in the middle of a frame would show up as the very hitch being measured
	struct { const char* name; float sum, max; } psum[40];   // the parts over the second
	int npsum;
	char log[4096];
	int loglen;
	PerfWindow win;
	float last_work;
	int pace_fps, pace_over, pace_fit, pace_cap;
	double win_upd, win_cpu;
	// low-water marks between two mem.txt lines (memlog): the area change lines alone miss the
	// peaks of streaming, cutscenes and movies
	u32 lin_min, heap_used_max;
} P;

static void log_add(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
static void log_add(const char* fmt, ...)
{
	int room = (int)sizeof P.log - P.loglen;
	if (room <= 1)
		return;
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(P.log + P.loglen, room, fmt, ap);
	va_end(ap);
	P.loglen += n < room ? n : room - 1;
}

static void log_flush(void)
{
	if (!P.loglen)
		return;
	char path[128];
	snprintf(path, sizeof path, "%s/perf.txt", P.pack);
	FILE* f = sys_open(path, "a");
	if (f) {
		fwrite(P.log, 1, P.loglen, f);
		fclose(f);
	}
	P.loglen = 0;
}

void perf_init(const char* pack_dir)
{
	memset(&P, 0, sizeof P);
	snprintf(P.pack, sizeof P.pack, "%s", pack_dir);
}

void perf_set_log(bool frames, bool memory)
{
	P.log_frames = frames;
	P.log_mem = memory;
}

static float ms(u64 ticks) { return ticks * 1000.0f / SYS_SECOND; }

void perf_frame_begin(void)
{
	P.t_begin = sys_time();
	P.nparts = 0;
}

void perf_part(const char* name, u64 t0)
{
	perf_crumb(name);                    // done: the watchdog shows the step after it
	float t = ms(sys_time() - t0);
	for (int i = 0; i < P.nparts; i++)
		if (P.part[i].name == name) {
			P.part[i].ms += t;
			return;
		}
	if (P.nparts < 32)
		P.part[P.nparts].name = name, P.part[P.nparts++].ms = t;
}

static struct { bool on; u64 last; float sum; } s_gpu;

void perf_gpu_begin(void)
{
	s_gpu.on = P.log_frames && P.total % 120 == 119;
	if (!s_gpu.on)
		return;
	gfx_finish();                        // the frames before
	s_gpu.sum = 0.0f;
	s_gpu.last = sys_time();
	log_add("gpu frame %lu:", (unsigned long)P.total);
}

void perf_gpu_mark(const char* name)
{
	if (!s_gpu.on)
		return;
	u64 t = sys_time();
	gfx_finish();
	u64 now = sys_time();
	log_add("  %s %.2f/%.2f", name, ms(now - s_gpu.last), ms(now - t));
	s_gpu.sum += ms(now - s_gpu.last);
	s_gpu.last = now;
}

static void gpu_end(void)
{
	if (s_gpu.on)
		log_add("  all %.2f\n", s_gpu.sum);
	s_gpu.on = false;
}

void perf_mark_render(void) { P.t_render = sys_time(); }

void perf_frame_end(const char* where)
{
	u64 now = sys_time();
	if (!P.t_begin || !P.t_render)
		return;
	float upd = ms(P.t_render - P.t_begin), ren = ms(now - P.t_render);
	float cpu = gfx_cpu_ms();            // of the last frame's drawing
	P.frames++;
	P.total++;
	for (int i = 0; i < P.nparts; i++) {
		int k = 0;
		while (k < P.npsum && P.psum[k].name != P.part[i].name)
			k++;
		if (k == P.npsum) {
			if (P.npsum == 40)
				continue;
			P.psum[P.npsum].name = P.part[i].name, P.psum[P.npsum].sum = P.psum[P.npsum].max = 0.0f;
			P.npsum++;
		}
		P.psum[k].sum += P.part[i].ms;
		P.psum[k].max = fmaxf(P.psum[k].max, P.part[i].ms);
	}
	// single slow frames are what the player feels as a hitch, so they get a line of their own
	// slow: half a refresh over the frame's time (25 ms at 60 fps, 41.7 ms with the 30 fps cap)
	float slow = 1000.0f / (float)(P.pace_fps ? P.pace_fps : 60) + 8.3f;
	bool gpu_frame = s_gpu.on;           // slow by its own waits
	gpu_end();
	if (P.log_frames && !gpu_frame && upd + ren > slow) {
		log_add("%-10s slow frame %lu: upd %5.2f render %5.2f", where, (unsigned long)P.total, upd, ren);
		for (int i = 0; i < P.nparts; i++)
			log_add("  %s %.2f", P.part[i].name, P.part[i].ms);
		log_add("\n");
	}
	if (P.log_mem) {
		u32 lf = sys_mem_free();
		if (!P.lin_min || lf < P.lin_min)
			P.lin_min = lf;
		if ((P.total & 15) == 0) {
			struct mallinfo mi = mallinfo();
			if ((u32)mi.uordblks > P.heap_used_max)
				P.heap_used_max = (u32)mi.uordblks;
		}
	}
	float wait = 0.0f;
	for (int i = 0; i < P.nparts; i++)
		if (!strcmp(P.part[i].name, "r_wait"))
			wait += P.part[i].ms;
	// the frame's work: update and drawing, without the wait for the display. The GPU's own time can't be
	// read; when it is the slower of the two it shows in the wait.
	P.last_work = upd + ren - wait;
	P.win.frames++;
	P.win.over17 += upd + ren > 17.5f;
	P.win.over33 += upd + ren > 34.0f;
	P.win.max_ms = fmaxf(P.win.max_ms, upd + ren);
	P.win.max_work = fmaxf(P.win.max_work, upd + cpu);
	P.win_upd += upd, P.win_cpu += cpu;
	P.upd_sum += upd, P.ren_sum += ren, P.cpu_sum += cpu;
	if (upd > P.upd_max) P.upd_max = upd;
	if (ren > P.ren_max) P.ren_max = ren;
	if (upd + ren > P.tot_max) P.tot_max = upd + ren;
	if (P.frames < 60)
		return;
	float n = (float)P.frames;
	snprintf(P.status, sizeof P.status, "upd %4.1f/%4.1f ren %4.1f draw %4.1f ms", P.upd_sum / n, P.upd_max,
	         P.ren_sum / n, P.cpu_sum / n);
	if (P.log_frames) {
		log_add("%-10s upd %5.2f max %5.2f  render %5.2f max %5.2f  draw %5.2f  frame max %5.2f"
		        "  lin %lu  music %d%%  gaps %lu\n",
		        where, P.upd_sum / n, P.upd_max, P.ren_sum / n, P.ren_max, P.cpu_sum / n, P.tot_max, (unsigned long)(sys_mem_free() >> 10), audio_decode_load(),
		        (unsigned long)audio_underruns());
		// the named parts: average over the second and the worst frame's share
		if (P.npsum) {
			log_add("%-10s parts", where);
			for (int i = 0; i < P.npsum; i++)
				if (P.psum[i].max >= 0.05f)
					log_add("  %s %.2f/%.2f", P.psum[i].name, P.psum[i].sum / n, P.psum[i].max);
			log_add("\n");
		}
		log_flush();
	}
	P.npsum = 0;
	P.frames = 0;
	P.upd_sum = P.upd_max = P.ren_sum = P.ren_max = P.cpu_sum = P.tot_max = 0.0f;
}

const char* perf_status(void) { return P.status[0] ? P.status : "perf -"; }

int perf_pace(int cap)
{
	int want = cap == 30 || cap == 60 ? cap : 0;
	bool cap_changed = cap != P.pace_cap;   // the Options page may have set a rate meanwhile
	P.pace_cap = cap;
	if (!P.pace_fps)
		P.pace_fps = 60;
	if (!want) {
		// over budget in 4 of the last frames or so: 30; back to 60 after 2 s that would all fit
		if (P.last_work > 15.5f)
			P.pace_over += 2;
		else if (P.pace_over > 0)
			P.pace_over--;
		P.pace_fit = P.last_work < 11.0f ? P.pace_fit + 1 : 0;
		want = P.pace_fps;
		if (P.pace_fps == 60 && P.pace_over >= 8)
			want = 30;
		else if (P.pace_fps == 30 && P.pace_fit >= 120)
			want = 60;
	}
	if (want != P.pace_fps || cap_changed) {
		P.pace_fps = want;
		P.pace_over = P.pace_fit = 0;
		gfx_fps((float)want);
	}
	return P.pace_fps;
}

void perf_window_reset(void)
{
	memset(&P.win, 0, sizeof P.win);
	P.win_upd = P.win_cpu = 0.0;
}

void perf_window_get(PerfWindow* w)
{
	*w = P.win;
	if (w->frames) {
		w->upd_avg = (float)(P.win_upd / w->frames);
		w->cpu_avg = (float)(P.win_cpu / w->frames);
	}
}

float perf_ms(u64 ticks) { return ms(ticks); }

void perf_event(const char* where, const char* fmt, ...)
{
	if (!P.log_frames)
		return;
	log_add("%-10s frame %lu: ", where, (unsigned long)P.total);
	int room = (int)sizeof P.log - P.loglen;
	if (room > 1) {
		va_list ap;
		va_start(ap, fmt);
		int n = vsnprintf(P.log + P.loglen, room, fmt, ap);
		va_end(ap);
		P.loglen += n < room ? n : room - 1;
	}
	log_add("\n");
}

const char* mem_log(const char* what)
{
	struct mallinfo mi = mallinfo();
	u32 lf = sys_mem_free(), used = (u32)mi.uordblks;
	snprintf(P.mem, sizeof P.mem, "mem gpu %lu KB free, malloc %lu KB", (unsigned long)(lf >> 10), (unsigned long)(used >> 10));
	if (P.log_mem && what) {
		char path[128];
		snprintf(path, sizeof path, "%s/mem.txt", P.pack);
		FILE* f = sys_open(path, "a");
		if (f) {
			if (!P.lin_min || lf < P.lin_min)
				P.lin_min = lf;
			if (used > P.heap_used_max)
				P.heap_used_max = used;
			fprintf(f, "%-16s gpu memory %6lu KB free  malloc %6lu KB in use of %lu taken  since last: gpu min %lu, malloc max %lu\n",
			        what, (unsigned long)(lf >> 10), (unsigned long)(used >> 10), (unsigned long)(mi.arena >> 10),
			        (unsigned long)(P.lin_min >> 10), (unsigned long)(P.heap_used_max >> 10));
			P.lin_min = P.heap_used_max = 0;
			fclose(f);
		}
	}
	return P.mem;
}

// Breadcrumbs and the watchdog (perf.h).
#define CRUMBS 32
static struct {
	const char* volatile step[CRUMBS];
	volatile u32 frame[CRUMBS], ms[CRUMBS];
	volatile u32 n;                  // steps so far: the newest is n - 1
	SysThread* thread;
} C;

static u32 now_ms(void) { return (u32)(sys_time() / (SYS_SECOND / 1000)); }

void perf_crumb(const char* step)
{
	u32 i = C.n % CRUMBS;
	C.step[i] = step;
	C.frame[i] = P.total;
	C.ms[i] = now_ms();
	C.n++;
}

static bool s_watch_on = true;   // Debug tab, Freeze Watchdog

static void watchdog(void* arg)
{
	(void)arg;
	u32 seen = 0, since = now_ms(), written = 0;
	for (;;) {
		sys_sleep(500 * 1000);
		u32 n = C.n;
		if (n != seen) {
			seen = n, since = now_ms();
			continue;
		}
		if (n == written || now_ms() - since < 3000 || !s_watch_on)
			continue;
		written = n;                     // once per stop
		char path[128];
		snprintf(path, sizeof path, "%s/stall.txt", P.pack);
		FILE* f = sys_open(path, "a");
		if (!f)
			continue;
		fprintf(f, "main loop stopped %lu ms at frame %lu (%s; %s); its last steps, ms before the last:\n",
		        (unsigned long)(now_ms() - since), (unsigned long)P.total, P.status, P.mem);
		u32 first = n > CRUMBS ? n - CRUMBS : 0;
		for (u32 k = first; k < n; k++) {
			u32 i = k % CRUMBS;
			fprintf(f, "  %6ld  frame %lu  %s\n", -(long)(C.ms[(n - 1) % CRUMBS] - C.ms[i]), (unsigned long)C.frame[i],
			        C.step[i]);
		}
		fclose(f);
	}
}

void perf_watchdog_enable(bool on)
{
	s_watch_on = on;
	if (on)
		perf_watchdog_start();       // the thread stays once started; off, it writes nothing
}

void perf_watchdog_start(void)
{
	// On by default (it was only with the performance log; the Debug tab's Freeze Watchdog turns it off):
	// breadcrumbs are a few stores a step, and the thread sleeps until the main loop has stood still
	// 3 s, then writes stall.txt once. A player's freeze then names the step it stopped in (a report
	// of random freezes that could not be reproduced, 2026-11-13).
	if (C.thread || !s_watch_on)
		return;
	C.thread = sys_thread(watchdog, NULL, 32 * 1024);
	perf_event("watchdog", "%s", C.thread ? "on" : "could not start");
}
