// The Sce* calls the game makes, for the PC test build (host.c implements them). Test tooling only.
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <sys/stat.h>

typedef int SceUID;
typedef unsigned int SceUInt;
typedef unsigned int SceSize;
typedef int64_t SceOff;
typedef uint64_t SceUInt64;
typedef uint32_t SceUInt32;

// kernel
typedef int (*SceKernelThreadEntry)(SceSize args, void* argp);
typedef struct { SceSize size; char name[32]; int stackSize; } SceKernelThreadInfo;
#define SCE_KERNEL_CPU_MASK_USER_0 0x10000
#define SCE_KERNEL_CPU_MASK_USER_1 0x20000
#define SCE_KERNEL_CPU_MASK_USER_2 0x40000
uint64_t sceKernelGetProcessTimeWide(void);
int sceKernelDelayThread(SceUInt us);
SceUID sceKernelCreateThread(const char* n, SceKernelThreadEntry e, int prio, SceSize stack, SceUInt attr, int cpu, const void* opt);
int sceKernelStartThread(SceUID t, SceSize args, void* argp);
int sceKernelWaitThreadEnd(SceUID t, int* status, SceUInt* timeout);
int sceKernelDeleteThread(SceUID t);
int sceKernelGetThreadId(void);
int sceKernelGetThreadInfo(SceUID t, SceKernelThreadInfo* i);
int sceKernelChangeThreadPriority(SceUID t, int prio);
int sceKernelChangeThreadCpuAffinityMask(SceUID t, int mask);
int sceClibPrintf(const char* fmt, ...);

// io
typedef struct { SceOff st_size; } SceIoStat;
int sceIoMkdir(const char* path, int mode);
int sceIoRemove(const char* path);
int sceIoRename(const char* a, const char* b);
int sceIoGetstat(const char* path, SceIoStat* st);

// power, display, gxm
int scePowerSetArmClockFrequency(int mhz);
int scePowerSetBusClockFrequency(int mhz);
int scePowerSetGpuClockFrequency(int mhz);
int scePowerSetGpuXbarClockFrequency(int mhz);
int sceDisplayGetVcount(void);
int sceDisplayWaitVblankStart(void);
typedef struct { uint32_t w[4]; } SceGxmTexture;
typedef struct SceGxmProgram SceGxmProgram;
void* sceGxmTextureGetData(const SceGxmTexture* t);
enum { SCE_GXM_MULTISAMPLE_NONE = 0 };
enum { SCE_GXM_TEXTURE_FORMAT_UBC1_1BGR = 1, SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR = 2, SCE_GXM_TEXTURE_FORMAT_ETC1_1BGR = 3 };
enum { SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY = 0, SCE_GXM_TEXTURE_LINEAR = 1 };

// input
enum { SCE_CTRL_SELECT = 1, SCE_CTRL_START = 8, SCE_CTRL_UP = 0x10, SCE_CTRL_RIGHT = 0x20, SCE_CTRL_DOWN = 0x40,
	SCE_CTRL_LEFT = 0x80, SCE_CTRL_LTRIGGER = 0x100, SCE_CTRL_RTRIGGER = 0x200, SCE_CTRL_L1 = 0x400,
	SCE_CTRL_R1 = 0x800, SCE_CTRL_TRIANGLE = 0x1000, SCE_CTRL_CIRCLE = 0x2000, SCE_CTRL_CROSS = 0x4000,
	SCE_CTRL_SQUARE = 0x8000 };
enum { SCE_CTRL_MODE_ANALOG_WIDE = 2 };
typedef struct { uint64_t timeStamp; uint32_t buttons; uint8_t lx, ly, rx, ry; } SceCtrlData;
int sceCtrlSetSamplingMode(int mode);
int sceCtrlPeekBufferPositive(int port, SceCtrlData* d, int n);
enum { SCE_TOUCH_PORT_FRONT = 0, SCE_TOUCH_PORT_BACK = 1, SCE_TOUCH_SAMPLING_STATE_START = 1 };
typedef struct { int16_t x, y; } SceTouchReport;
typedef struct { uint32_t reportNum; SceTouchReport report[8]; } SceTouchData;
int sceTouchSetSamplingState(int port, int state);
int sceTouchPeek(int port, SceTouchData* d, int n);

// system
typedef struct { int x; } SceAppUtilInitParam;
typedef struct { int x; } SceAppUtilBootParam;
int sceAppUtilInit(SceAppUtilInitParam* i, SceAppUtilBootParam* b);
int sceAppUtilSystemParamGetInt(int id, int* v);
enum { SCE_SYSTEM_PARAM_ID_LANG = 1, SCE_SYSTEM_PARAM_ID_ENTER_BUTTON = 2 };
enum { SCE_SYSTEM_PARAM_ENTER_BUTTON_CIRCLE = 0, SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS = 1 };
enum { SCE_SYSTEM_PARAM_LANG_JAPANESE = 0, SCE_SYSTEM_PARAM_LANG_ENGLISH_US = 1, SCE_SYSTEM_PARAM_LANG_FRENCH = 2,
	SCE_SYSTEM_PARAM_LANG_SPANISH = 3, SCE_SYSTEM_PARAM_LANG_GERMAN = 4, SCE_SYSTEM_PARAM_LANG_ITALIAN = 5 };

// audio
enum { SCE_AUDIO_OUT_PORT_TYPE_BGM = 1, SCE_AUDIO_OUT_MODE_STEREO = 1 };
int sceAudioOutOpenPort(int type, int grain, int rate, int mode);
int sceAudioOutOutput(int port, const void* buf);
int sceAudioOutReleasePort(int port);
