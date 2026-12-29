#pragma once
#include "vita/sys.h"

// Frame timing and memory logging for tuning on real hardware (port/PERFORMANCE.md).
// debug.txt "perflog 1" appends a line per second to <pack>/perf.txt, "memlog 1" a line per room
// load to <pack>/mem.txt; the debug HUD shows the last second either way.

void perf_init(const char* pack_dir);
void perf_set_log(bool frames, bool memory);
void perf_frame_begin(void);          // top of the main loop
void perf_mark_render(void);          // just before gfx_begin
// Adds the time since t0 (sys_time) to a named part of this frame; slow frames list them.
// name must be a string literal (compared by address).
// The GPU's time by pass, with the performance log on: on one frame in 120 each mark waits for the GPU, so
// what lies between two marks is one pass alone. perf.txt gets "name total/wait": the pass's time from its first
// draw until the GPU is done, and how much of that the CPU waited. The GPU's own time lies between the two.
void perf_gpu_begin(void);
void perf_gpu_mark(const char* name);
void perf_part(const char* name, u64 t0);
// The Performance page's Compare (the port's own): five seconds as the game is, five with the page's switches,
// over and over in one run. Each frame ends by waiting for the GPU, so its time is the whole work, CPU and GPU
// one after the other, without the display's beat; the frames after a change and those that built a program
// are left out. A line for each pair goes to perf.txt, whether or not the log is on.
void perf_compare(bool on, const char* switches);   // switches: what is on, for the line; a change starts over
bool perf_compare_side(void);                  // each frame, before it: true, the switches' turn
void perf_compare_mark(void);                  // gfx_end: the frame's drawing is all sent
void perf_compare_skip(void);                  // not this frame
const char* perf_compare_status(void);         // for the screen, NULL when off
bool perf_compare_now(void);                   // the side being drawn: true, the switches'
void perf_frame_end(const char* where); // after gfx_end
const char* perf_status(void);
// A measuring window (the autotest's perf mode): frames since perf_window_reset, the slowest frame
// (update + render, so a frame that missed the vertical blank shows 33 or more), how many went over
// 17 and 33 ms, and the averages of the update and of the drawing's CPU time.
typedef struct { int frames, over17, over33; float max_ms, upd_avg, cpu_avg, max_work; } PerfWindow;
void perf_window_reset(void);
void perf_window_get(PerfWindow* w);
// Frame pacing, after perf_frame_end: cap 30 or 60 fixes the rate; 0 runs at 60 while the frames'
// work (update and drawing, without the wait for the vertical blank) fits in one, and switches to an
// even 30 when it keeps missing, instead of alternating 16 and 33 ms frames. Returns the rate.
int perf_pace(int cap);
// A line of its own in perf.txt when frame logging is on (tile loads and the like).
void perf_event(const char* where, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
float perf_ms(u64 ticks);
// Free graphics and heap memory now, as a HUD line; logged to mem.txt with "what" when enabled.
const char* mem_log(const char* what);
// Where the main loop is, for a console freeze: the last steps go to <pack>/stall.txt from a
// watchdog thread when the loop has stopped for 3 seconds (with perflog 1). A freeze that leaves no
// stall.txt stopped the whole process (a fault), not just the main thread. step must be a
// string literal; it costs a store.
void perf_crumb(const char* step);
void perf_watchdog_start(void);
// The Debug page's Freeze Watchdog (on by default): off, a stall writes nothing.
void perf_watchdog_enable(bool on);
