// The Vita under the game: time, threads and locks, files, memory, the controls, the console's
// language and the log. Everything the game needs from the system outside graphics (gfx.h) and
// sound (snd.h). There is no PC counterpart: the PC game sits on Win32.
#pragma once
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;

// The converted game data, the saves, the options and the logs
#define DATA_DIR "ux0:data/sh2-vita"

// ---- log
// vita_log.txt in the data folder, and the console's debug output
void sys_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
// Options, Debug, "Diagnostic Log": the once-a-second statistics (draws, memory, fog, audio). Off,
// nothing is written to the card during play: each line is flushed, which can take milliseconds, and
// the audio thread's report could hold the sound output that long.
extern bool sys_diag_log;

// ---- time
#define SYS_SECOND 1000000ull                 // sys_time's units: microseconds since the start
u64 sys_time(void);
void sys_sleep(u32 us);

// ---- threads
// The main thread has core 0 to itself; the game's workers (the music and effect readers, the tile
// streamer, the movie decoders) share cores 1 and 2, above its priority, so that a heavy frame
// can't starve the music.
typedef struct SysThread SysThread;
SysThread* sys_thread(void (*entry)(void* arg), void* arg, size_t stack);   // NULL: could not start
void sys_thread_join(SysThread* t);          // waits for it to end and frees it; NULL is fine

typedef pthread_mutex_t SysLock;
void sys_lock_init(SysLock* l);
static inline void sys_lock(SysLock* l) { pthread_mutex_lock(l); }
static inline void sys_unlock(SysLock* l) { pthread_mutex_unlock(l); }

// A wake-up: signalled once, it lets one wait through
typedef struct {
	pthread_mutex_t m;
	pthread_cond_t c;
	bool set;
} SysEvent;
void sys_event_init(SysEvent* e);
void sys_event_signal(SysEvent* e);
void sys_event_wait(SysEvent* e);
void sys_event_wait_for(SysEvent* e, u32 us);   // or until that long has passed

// ---- files and memory
// fopen, with reads through a 64 KB buffer: the game reads its files in small pieces (headers,
// records), and newlib's own buffer made each of them a trip to the card
FILE* sys_open(const char* path, const char* mode);
// What the heap has left, less what the uploads need: the game sizes its caches by it
u32 sys_mem_free(void);

// ---- controls
// Bits 0..11 are the numbers controls.txt keeps (controls.c)
enum {
	PAD_CROSS = 1 << 0, PAD_CIRCLE = 1 << 1, PAD_SELECT = 1 << 2, PAD_START = 1 << 3,
	PAD_RIGHT = 1 << 4, PAD_LEFT = 1 << 5, PAD_UP = 1 << 6, PAD_DOWN = 1 << 7,
	PAD_R = 1 << 8, PAD_L = 1 << 9, PAD_TRIANGLE = 1 << 10, PAD_SQUARE = 1 << 11,
	PAD_REAR_L = 1 << 14, PAD_REAR_R = 1 << 15,       // the rear touch pad's outer lower corners
	PAD_RS_RIGHT = 1 << 24, PAD_RS_LEFT = 1 << 25, PAD_RS_UP = 1 << 26, PAD_RS_DOWN = 1 << 27,   // the sticks as buttons
	PAD_LS_RIGHT = 1 << 28, PAD_LS_LEFT = 1 << 29, PAD_LS_UP = 1 << 30, PAD_LS_DOWN = 1u << 31,
};
typedef struct { s16 dx, dy; } Stick;        // up to about 156 each way, up positive; 0 in the dead zone
void pad_read(void);                         // once a frame, before the rest
u32 pad_held(void);
u32 pad_down(void);                          // went down with the last pad_read
Stick pad_left(void);
Stick pad_right(void);

// ---- the console
enum { LANG_JAPANESE, LANG_ENGLISH, LANG_FRENCH, LANG_GERMAN, LANG_ITALIAN, LANG_SPANISH };
int sys_language(void);                      // any other language: English
