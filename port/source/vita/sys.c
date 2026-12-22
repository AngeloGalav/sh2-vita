#include "sys.h"
#include <psp2/apputil.h>
#include <psp2/ctrl.h>
#include <psp2/io/stat.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/system_param.h>
#include <psp2/touch.h>
#include <malloc.h>
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

// ---------------------------------------------------------------- start-up

// The newlib heap holds the maps, models, sounds and textures on their way to the GPU; newlib's
// default 128 MB is not enough. vitaGL takes the RAM beyond it (gfx.c).
#define HEAP_SIZE (160 * 1024 * 1024)
__attribute__((used)) int _newlib_heap_size_user = HEAP_SIZE;

// vita-elf-create needs room for its SCE data at the end of the first segment and crashes when the
// code ends a few KB short of the next segment's boundary: this moves it past (remove if it fails the
// other way, when the code has grown)
static const volatile char s_segment_pad[16384] = { 1 };

// The process's own thread has 256 KB of stack, and the system's shader compiler (libshacccg)
// fails with "fatal internal error" on that. The game's main() runs on a thread of its own instead
// (the linker's --wrap=main sends the start-up code here).
#define GAME_STACK (2 * 1024 * 1024)
int __real_main(int argc, char** argv);
static int s_argc, s_ret;
static char** s_argv;

static int game_thread(SceSize args, void* argp)
{
	(void)args;
	(void)argp;
	s_ret = __real_main(s_argc, s_argv);
	return 0;
}

int __wrap_main(int argc, char** argv)
{
	(void)s_segment_pad[0];
	// The data folder's name before 0.2: an old install moves over, saves and all, before anything opens it
	SceIoStat st;
	if (sceIoGetstat(DATA_DIR, &st) < 0 && sceIoGetstat("ux0:data/sh23ds", &st) >= 0)
		sceIoRename("ux0:data/sh23ds", DATA_DIR);
	sys_log("sh2vita start: heap %u MB, %u KB free", HEAP_SIZE >> 20, (unsigned)(sys_mem_free() >> 10));
	s_argc = argc;
	s_argv = argv;
	SceUID t = sceKernelCreateThread("sh2vita", game_thread, 0xA0, GAME_STACK, 0, SCE_KERNEL_CPU_MASK_USER_0, NULL);
	if (t < 0)
		return __real_main(argc, argv);
	sceKernelStartThread(t, 0, NULL);
	sceKernelWaitThreadEnd(t, NULL, NULL);
	sceKernelDeleteThread(t);
	return s_ret;
}

// ---------------------------------------------------------------- log

bool sys_diag_log;

void sys_log(const char* fmt, ...)
{
	static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;   // the audio thread logs too
	static FILE* f;
	static char line[16384];
	pthread_mutex_lock(&lock);
	if (!f) {
		sceIoMkdir(DATA_DIR, 0777);
		f = fopen(DATA_DIR "/vita_log.txt", "w");
	}
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	sceClibPrintf("sh2vita: %s\n", line);
	if (f) {
		fprintf(f, "%s\n", line);
		fflush(f);
	}
	pthread_mutex_unlock(&lock);
}

// ---------------------------------------------------------------- time

u64 sys_time(void) { return sceKernelGetProcessTimeWide(); }
void sys_sleep(u32 us) { sceKernelDelayThread(us); }

// ---------------------------------------------------------------- threads

struct SysThread {
	pthread_t t;
	void (*entry)(void* arg);
	void* arg;
};

#define WORKER_PRIORITY 0x60
#define WORKER_CORES (SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2)

static void* thread_main(void* p)
{
	SysThread* t = p;
	sceKernelChangeThreadPriority(0, WORKER_PRIORITY);
	sceKernelChangeThreadCpuAffinityMask(0, WORKER_CORES);
	t->entry(t->arg);
	return NULL;
}

SysThread* sys_thread(void (*entry)(void* arg), void* arg, size_t stack)
{
	SysThread* t = calloc(1, sizeof *t);
	if (!t)
		return NULL;
	t->entry = entry;
	t->arg = arg;
	pthread_attr_t a;
	pthread_attr_init(&a);
	pthread_attr_setstacksize(&a, stack);
	int r = pthread_create(&t->t, &a, thread_main, t);
	pthread_attr_destroy(&a);
	if (r) {
		free(t);
		return NULL;
	}
	return t;
}

void sys_thread_join(SysThread* t)
{
	if (!t)
		return;
	pthread_join(t->t, NULL);
	free(t);
}

void sys_lock_init(SysLock* l) { pthread_mutex_init(l, NULL); }

void sys_event_init(SysEvent* e)
{
	pthread_mutex_init(&e->m, NULL);
	pthread_cond_init(&e->c, NULL);
	e->set = false;
}

void sys_event_signal(SysEvent* e)
{
	pthread_mutex_lock(&e->m);
	e->set = true;
	pthread_cond_signal(&e->c);
	pthread_mutex_unlock(&e->m);
}

void sys_event_wait(SysEvent* e)
{
	pthread_mutex_lock(&e->m);
	while (!e->set)
		pthread_cond_wait(&e->c, &e->m);
	e->set = false;
	pthread_mutex_unlock(&e->m);
}

void sys_event_wait_for(SysEvent* e, u32 us)
{
	for (u64 until = sys_time() + us;;) {
		pthread_mutex_lock(&e->m);
		bool set = e->set;
		e->set = false;
		pthread_mutex_unlock(&e->m);
		if (set || sys_time() >= until)
			return;
		sys_sleep(500);
	}
}

// ---------------------------------------------------------------- files and memory

FILE* sys_open(const char* path, const char* mode)
{
	FILE* f = fopen(path, mode);
	if (f && mode[0] == 'r' && !strchr(mode, '+'))
		setvbuf(f, NULL, _IOFBF, 64 * 1024);
	return f;
}

u32 sys_mem_free(void)
{
	struct mallinfo mi = mallinfo();
	size_t used = mi.uordblks, keep = 8u << 20;
	return used + keep < HEAP_SIZE ? (u32)(HEAP_SIZE - used - keep) : 0;
}

// ---------------------------------------------------------------- controls

static u32 s_held, s_down;
static Stick s_left, s_right;

static void console_init(void)
{
	static bool done;
	if (done)
		return;
	done = true;
	sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
	sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
	SceAppUtilInitParam init = { 0 };
	SceAppUtilBootParam boot = { 0 };
	sceAppUtilInit(&init, &boot);
}

// The dead zone is radial and wide enough for a worn stick's drift, and the range past it is
// stretched back to the whole
#define STICK_DEAD 28
static Stick stick(int vx, int vy)
{
	float x = (float)(vx - 128), y = (float)(128 - vy);
	float m = sqrtf(x * x + y * y);
	if (m < STICK_DEAD)
		return (Stick){ 0, 0 };
	float s = m > 127.0f ? 127.0f : m;
	s = (s - STICK_DEAD) / (127.0f - STICK_DEAD) * 156.0f / m;
	return (Stick){ (s16)(x * s), (s16)(y * s) };
}

static u32 stick_keys(Stick p, u32 right, u32 left, u32 up, u32 down)
{
	return (p.dx > 40 ? right : 0) | (p.dx < -40 ? left : 0) | (p.dy > 40 ? up : 0) | (p.dy < -40 ? down : 0);
}

void pad_read(void)
{
	static const struct { u32 sce, pad; } MAP[] = {
		{ SCE_CTRL_CROSS, PAD_CROSS }, { SCE_CTRL_CIRCLE, PAD_CIRCLE }, { SCE_CTRL_TRIANGLE, PAD_TRIANGLE },
		{ SCE_CTRL_SQUARE, PAD_SQUARE }, { SCE_CTRL_LTRIGGER | SCE_CTRL_L1, PAD_L }, { SCE_CTRL_RTRIGGER | SCE_CTRL_R1, PAD_R },
		{ SCE_CTRL_START, PAD_START }, { SCE_CTRL_SELECT, PAD_SELECT }, { SCE_CTRL_UP, PAD_UP }, { SCE_CTRL_DOWN, PAD_DOWN },
		{ SCE_CTRL_LEFT, PAD_LEFT }, { SCE_CTRL_RIGHT, PAD_RIGHT },
	};
	console_init();
	SceCtrlData pad;
	memset(&pad, 0, sizeof pad);
	// the plain read: the "2" reads report the shoulder buttons as L1 / R1 alone
	sceCtrlPeekBufferPositive(0, &pad, 1);
	u32 k = 0;
	for (size_t i = 0; i < sizeof MAP / sizeof *MAP; i++)
		if (pad.buttons & MAP[i].sce)
			k |= MAP[i].pad;
	s_left = stick(pad.lx, pad.ly);
	s_right = stick(pad.rx, pad.ry);
	k |= stick_keys(s_left, PAD_LS_RIGHT, PAD_LS_LEFT, PAD_LS_UP, PAD_LS_DOWN);
	k |= stick_keys(s_right, PAD_RS_RIGHT, PAD_RS_LEFT, PAD_RS_UP, PAD_RS_DOWN);
	// the rear pad reports 1920 x 890 or so; the fingers that hold the console rest nearer the middle
	SceTouchData rear;
	if (sceTouchPeek(SCE_TOUCH_PORT_BACK, &rear, 1) > 0)
		for (unsigned i = 0; i < rear.reportNum; i++)
			if (rear.report[i].y > 600 && (rear.report[i].x < 480 || rear.report[i].x >= 1440))
				k |= rear.report[i].x < 960 ? PAD_REAR_L : PAD_REAR_R;
	s_down = k & ~s_held;
	s_held = k;
}

u32 pad_held(void) { return s_held; }
u32 pad_down(void) { return s_down; }
Stick pad_left(void) { return s_left; }
Stick pad_right(void) { return s_right; }

// ---------------------------------------------------------------- the console

int sys_language(void)
{
	int lang = SCE_SYSTEM_PARAM_LANG_ENGLISH_US;
	console_init();
	sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &lang);
	switch (lang) {
	case SCE_SYSTEM_PARAM_LANG_JAPANESE: return LANG_JAPANESE;
	case SCE_SYSTEM_PARAM_LANG_FRENCH: return LANG_FRENCH;
	case SCE_SYSTEM_PARAM_LANG_GERMAN: return LANG_GERMAN;
	case SCE_SYSTEM_PARAM_LANG_ITALIAN: return LANG_ITALIAN;
	case SCE_SYSTEM_PARAM_LANG_SPANISH: return LANG_SPANISH;
	default: return LANG_ENGLISH;
	}
}
