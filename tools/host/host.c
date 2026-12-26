// The Vita under the game, on a PC: the Sce* libraries, vitaGL and its shader compiler, enough to run
// the Vita build's own sources headlessly and look at its frames (run.sh). Test tooling only.
//
// Time is the frame's: every swap moves the clock 1/30 s (HOST_FPS), whatever the PC took, so that a
// run gives the same frames each time. The environment:
//   HOST_FRAMES=n        stop after n swaps
//   HOST_SHOTS=a,b,..    write those frames as PPM into HOST_OUT (default .); a-b/s: every s-th
//   HOST_PAD=a-b:keys,.. hold keys on those frames: cross circle square triangle l r start select
//                        up down left right, ls=x/y and rs=x/y for the sticks (-1..1)
//   HOST_LANG=n          the console's language (SCE_SYSTEM_PARAM_LANG_*)
//   HOST_WAV=file        the sound output as raw s16 stereo 48 kHz
//   HOST_SLEEP=us        real time left to the loading threads each frame (default 4000)
#include <vitaGL.h>
#include <vitashark.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#undef glCompressedTexImage2D

static _Atomic uint64_t s_us = 1000000;
static int s_frame, s_frames = 600, s_sleep = 4000;
static FILE* s_wav;

static void die(const char* m) { fprintf(stderr, "host: %s\n", m); _exit(3); }

// ---- time and threads
uint64_t sceKernelGetProcessTimeWide(void) { return s_us + 0; }
int sceKernelDelayThread(SceUInt us) { usleep(us > 2000 ? 2000 : us); return 0; }
static struct { pthread_t t; SceKernelThreadEntry e; } s_th[16];
static int s_nth;
static void* th_main(void* p) { ((SceKernelThreadEntry)p)(0, NULL); return NULL; }
SceUID sceKernelCreateThread(const char* n, SceKernelThreadEntry e, int prio, SceSize stack, SceUInt attr, int cpu, const void* opt)
{
	(void)n; (void)prio; (void)stack; (void)attr; (void)cpu; (void)opt;
	s_th[s_nth].e = e;
	return s_nth++;
}
int sceKernelStartThread(SceUID t, SceSize a, void* p)
{
	(void)a; (void)p;
	pthread_attr_t at;
	pthread_attr_init(&at);
	pthread_attr_setstacksize(&at, 16 << 20);
	return pthread_create(&s_th[t].t, &at, th_main, (void*)s_th[t].e);
}
int sceKernelWaitThreadEnd(SceUID t, int* s, SceUInt* to) { (void)s; (void)to; return pthread_join(s_th[t].t, NULL); }
int sceKernelDeleteThread(SceUID t) { (void)t; return 0; }
int sceKernelGetThreadId(void) { return 0; }
int sceKernelGetThreadInfo(SceUID t, SceKernelThreadInfo* i) { (void)t; i->stackSize = 16 << 20; strcpy(i->name, "host"); return 0; }
int sceKernelChangeThreadPriority(SceUID t, int p) { (void)t; (void)p; return 0; }
int sceKernelChangeThreadCpuAffinityMask(SceUID t, int m) { (void)t; (void)m; return 0; }
int sceClibPrintf(const char* f, ...) { va_list a; va_start(a, f); int r = vfprintf(stderr, f, a); va_end(a); return r; }

// ---- files: "ux0:data/..." is a folder of that name in the working directory
int sceIoMkdir(const char* p, int m) { return mkdir(p, m) ? -1 : 0; }
int sceIoRemove(const char* p) { return remove(p) ? -1 : 0; }
int sceIoRename(const char* a, const char* b) { return rename(a, b) ? -1 : 0; }
int sceIoGetstat(const char* p, SceIoStat* st)
{
	struct stat s;
	if (stat(p, &s))
		return -1;
	st->st_size = s.st_size;
	return 0;
}

int scePowerSetArmClockFrequency(int m) { (void)m; return 0; }
int scePowerSetBusClockFrequency(int m) { (void)m; return 0; }
int scePowerSetGpuClockFrequency(int m) { (void)m; return 0; }
int scePowerSetGpuXbarClockFrequency(int m) { (void)m; return 0; }
int sceDisplayGetVcount(void) { return (int)(s_us * 60 / 1000000); }
int sceDisplayWaitVblankStart(void) { return 0; }
void* sceGxmTextureGetData(const SceGxmTexture* t) { (void)t; return NULL; }

// ---- input
static bool in_frames(const char** p, int* a, int* b)
{
	char* e;
	*a = (int)strtol(*p, &e, 10);
	*b = *a;
	if (*e == '-')
		*b = (int)strtol(e + 1, &e, 10);
	*p = e;
	return true;
}
int sceCtrlSetSamplingMode(int m) { (void)m; return 0; }
int sceCtrlPeekBufferPositive(int port, SceCtrlData* d, int n)
{
	(void)port; (void)n;
	memset(d, 0, sizeof *d);
	d->lx = d->ly = d->rx = d->ry = 128;
	static const struct { const char* n; uint32_t b; } K[] = { { "cross", SCE_CTRL_CROSS }, { "circle", SCE_CTRL_CIRCLE },
		{ "square", SCE_CTRL_SQUARE }, { "triangle", SCE_CTRL_TRIANGLE }, { "l", SCE_CTRL_LTRIGGER }, { "r", SCE_CTRL_RTRIGGER },
		{ "start", SCE_CTRL_START }, { "select", SCE_CTRL_SELECT }, { "up", SCE_CTRL_UP }, { "down", SCE_CTRL_DOWN },
		{ "left", SCE_CTRL_LEFT }, { "right", SCE_CTRL_RIGHT } };
	const char* p = getenv("HOST_PAD");
	while (p && *p) {
		int a, b;
		in_frames(&p, &a, &b);
		if (*p != ':')
			die("HOST_PAD: a-b:keys");
		p++;
		char w[64];
		size_t l = strcspn(p, ",");
		snprintf(w, sizeof w, "%.*s", (int)l, p);
		p += l + (p[l] == ',');
		if (s_frame < a || s_frame > b)
			continue;
		for (char* k = strtok(w, "+"); k; k = strtok(NULL, "+")) {
			float x, y;
			if (sscanf(k, "ls=%f/%f", &x, &y) == 2)
				d->lx = (uint8_t)(128 + x * 127), d->ly = (uint8_t)(128 - y * 127);
			else if (sscanf(k, "rs=%f/%f", &x, &y) == 2)
				d->rx = (uint8_t)(128 + x * 127), d->ry = (uint8_t)(128 - y * 127);
			else {
				size_t i;
				for (i = 0; i < sizeof K / sizeof *K; i++)
					if (!strcmp(k, K[i].n))
						break;
				if (i == sizeof K / sizeof *K)
					die("HOST_PAD: unknown key");
				d->buttons |= K[i].b;
			}
		}
	}
	return 1;
}
int sceTouchSetSamplingState(int p, int s) { (void)p; (void)s; return 0; }
int sceTouchPeek(int p, SceTouchData* d, int n) { (void)p; (void)n; d->reportNum = 0; return 1; }
int sceAppUtilInit(SceAppUtilInitParam* i, SceAppUtilBootParam* b) { (void)i; (void)b; return 0; }
int sceAppUtilSystemParamGetInt(int id, int* v)
{
	if (id == SCE_SYSTEM_PARAM_ID_LANG)
		*v = getenv("HOST_LANG") ? atoi(getenv("HOST_LANG")) : SCE_SYSTEM_PARAM_LANG_ENGLISH_US;
	else
		*v = 1;
	return 0;
}

// ---- sound: taken at the clock's rate
static int s_grain, s_rate;
static uint64_t s_audio_us;
int sceAudioOutOpenPort(int t, int g, int r, int m) { (void)t; (void)m; s_grain = g; s_rate = r; s_audio_us = s_us; return 1; }
int sceAudioOutOutput(int port, const void* buf)
{
	(void)port;
	s_audio_us += (uint64_t)s_grain * 1000000 / s_rate;
	for (int i = 0; s_us < s_audio_us && i < 700; i++)   // not for ever: the clock stops when the game quits
		usleep(300);
	if (s_wav)
		fwrite(buf, 4, s_grain, s_wav), fflush(s_wav);
	return 0;
}
int sceAudioOutReleasePort(int p) { (void)p; return 0; }

// ---- vitaGL
void vglSetVDMBufferSize(uint32_t s) { (void)s; }
void vglSetVertexBufferSize(uint32_t s) { (void)s; }
void vglSetFragmentBufferSize(uint32_t s) { (void)s; }
void vglSetUSSEBufferSize(uint32_t s) { (void)s; }
void vglSetupRenderTargetScenesNum(int a, int b) { (void)a; (void)b; }
void vglSetSemanticBindingMode(GLenum m) { (void)m; }
void vglWaitVblankStart(GLboolean on) { (void)on; }
size_t vglMemFree(int t) { (void)t; return 100u << 20; }
SceGxmTexture* vglGetGxmTexture(GLenum t) { static SceGxmTexture x; (void)t; return &x; }
void vglTexImageDepthBuffer(GLenum t) { (void)t; }

static void APIENTRY gl_debug(GLenum src, GLenum type, GLuint id, GLenum sev, GLsizei len, const GLchar* msg, const void* u)
{
	(void)src; (void)id; (void)sev; (void)len; (void)u;
	static int n;
	if (type == GL_DEBUG_TYPE_ERROR && n++ < 20)
		fprintf(stderr, "host: GL error at frame %d: %s\n", s_frame, msg);
}

GLboolean vglInitExtended(int legacy, int w, int h, int ram, int msaa)
{
	(void)legacy; (void)ram; (void)msaa;
	if (getenv("HOST_FRAMES")) s_frames = atoi(getenv("HOST_FRAMES"));
	if (getenv("HOST_SLEEP")) s_sleep = atoi(getenv("HOST_SLEEP"));
	if (getenv("HOST_WAV")) s_wav = fopen(getenv("HOST_WAV"), "wb");
	PFNEGLGETPLATFORMDISPLAYEXTPROC gpd = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
	EGLDisplay d = gpd ? gpd(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL) : EGL_NO_DISPLAY;
	if (!eglInitialize(d, NULL, NULL)) die("no EGL");
	eglBindAPI(EGL_OPENGL_API);
	EGLint ca[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
	                EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
	                EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8, EGL_NONE };   // as vitaGL's: the world can go straight to it
	EGLConfig c;
	EGLint n = 0;
	if (!eglChooseConfig(d, ca, &c, 1, &n) || !n) die("no EGL config");
	EGLint pa[] = { EGL_WIDTH, w, EGL_HEIGHT, h, EGL_NONE };
	EGLSurface s = eglCreatePbufferSurface(d, c, pa);
	EGLint xa[] = { EGL_CONTEXT_OPENGL_DEBUG, EGL_TRUE, EGL_NONE };
	EGLContext x = eglCreateContext(d, c, EGL_NO_CONTEXT, xa);
	if (!x || !eglMakeCurrent(d, s, s, x)) die("no GL context");
	glEnable(GL_DEBUG_OUTPUT);
	glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
	glDebugMessageCallback(gl_debug, NULL);
	fprintf(stderr, "host: %s, %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
	return GL_TRUE;
}

static bool wanted(int f)
{
	const char* p = getenv("HOST_SHOTS");
	while (p && *p) {
		int a, b, st = 1;
		in_frames(&p, &a, &b);
		if (*p == '/')
			st = (int)strtol(p + 1, (char**)&p, 10);
		if (f >= a && f <= b && (f - a) % st == 0)
			return true;
		if (*p == ',')
			p++;
		else if (*p)
			die("HOST_SHOTS: a,b-c/s");
	}
	return false;
}

void vglSwapBuffers(GLboolean dlg)
{
	(void)dlg;
	if (wanted(s_frame)) {
		static uint8_t px[960 * 544 * 3];
		GLint fb;
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fb);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		glReadPixels(0, 0, 960, 544, GL_RGB, GL_UNSIGNED_BYTE, px);
		glBindFramebuffer(GL_FRAMEBUFFER, fb);
		char path[512];
		snprintf(path, sizeof path, "%s/f%05d.ppm", getenv("HOST_OUT") ? getenv("HOST_OUT") : ".", s_frame);
		FILE* f = fopen(path, "wb");
		if (f) {
			fprintf(f, "P6\n960 544\n255\n");
			for (int y = 543; y >= 0; y--)
				fwrite(px + y * 960 * 3, 3, 960, f);
			fclose(f);
		}
	}
	if (++s_frame >= s_frames) {
		fprintf(stderr, "host: %d frames done\n", s_frame);
		fflush(NULL);
		_exit(0);
	}
	static int fps;
	if (!fps)
		fps = getenv("HOST_FPS") ? atoi(getenv("HOST_FPS")) : 30;
	s_us += 1000000 / fps;
	usleep(s_sleep);
}

void* gpu_alloc_mapped_aligned_for_gpu(size_t al, size_t n) { (void)al; return malloc(n); }
static void copy(uint8_t* d, uint8_t* s, uint32_t w, uint32_t h, int b) { memcpy(d, s, (size_t)w * h * b); }
#define SWZ(name, b) void name(uint8_t* d, uint8_t* s, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t st, uint32_t ts) \
	{ (void)x; (void)y; (void)st; (void)ts; copy(d, s, w, h, b); }
SWZ(SwizzleTexData128Bpp, 16)
SWZ(SwizzleTexData64Bpp, 8)
SWZ(SwizzleTexDataETC1, 8)
void vglSetupTexture(GLenum t, void* mem, int fmt, int type, int w, int h, int mips)
{
	(void)type;
	GLenum f = fmt == SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR ? GL_COMPRESSED_RGBA_S3TC_DXT5_EXT :
	           fmt == SCE_GXM_TEXTURE_FORMAT_UBC1_1BGR ? GL_COMPRESSED_RGB_S3TC_DXT1_EXT : GL_COMPRESSED_RGB8_ETC2;
	int b = fmt == SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR ? 16 : 8;
	uint8_t* p = mem;
	for (int k = 0; k < mips; k++) {
		int lw = w >> k, lh = h >> k, n = (lw / 4) * (lh / 4) * b;
		if (lw < 4 || lh < 4) { mips = k; break; }
		glCompressedTexImage2D(t, k, f, lw, lh, 0, n, p);
		p += n;
	}
	glTexParameteri(t, GL_TEXTURE_MAX_LEVEL, mips - 1);
	free(mem);
}
void host_glCompressedTexImage2D(GLenum t, GLint l, GLenum f, GLsizei w, GLsizei h, GLint b, GLsizei n, const void* d)
{
	glCompressedTexImage2D(t, l, f == GL_ETC1_RGB8_OES ? GL_COMPRESSED_RGB8_ETC2 : f, w, h, b, n, d);
}

// ---- the shader compiler: Cg as the game writes it, to GLSL
typedef struct { char* s; size_t n, cap; } Str;
static void add(Str* o, const char* s, size_t n)
{
	if (o->n + n + 1 > o->cap)
		o->s = realloc(o->s, o->cap = (o->n + n + 1) * 2);
	memcpy(o->s + o->n, s, n);
	o->s[o->n += n] = 0;
}
static void adds(Str* o, const char* s) { add(o, s, strlen(s)); }
static void addf(Str* o, const char* f, ...) { char b[512]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); adds(o, b); }
static void put(Str* o, const char* s, const char* from, const char* to)
{
	for (const char* p; from && (p = strstr(s, from)); s = p + strlen(from))
		add(o, s, p - s), adds(o, to);
	adds(o, s);
}

SceGxmProgram* shark_compile_shader_extended(const char* src, uint32_t* size, int type, int opt, int fm, int fp, int fi)
{
	(void)opt; (void)fm; (void)fp; (void)fi;
	bool frag = type == SHARK_FRAGMENT_SHADER;
	Str o = { 0 };
	adds(&o, "#version 130\n#extension GL_ARB_shader_texture_lod : enable\n"
		"#define float2 vec2\n#define float3 vec3\n#define float4 vec4\n#define half2 vec2\n#define half3 vec3\n#define half4 vec4\n"
		"#define half float\n#define frac fract\n#define fmod mod\n#define lerp mix\n#define rsqrt inversesqrt\n#define tex2D texture2D\n"
		"#define saturate(x) clamp(x, 0.0, 1.0)\n#define mul(a, b) ((b) * (a))\n"
		"#define tex2Dlod(s, c) texture2DLod(s, (c).xy, (c).w)\n");
	const char* m = strstr(src, "main(");
	if (!m) die("shader without main");
	const char* line = m;
	while (line > src && line[-1] != '\n')
		line--;
	add(&o, src, line - src);
	const char* a = m + 5;
	const char* end = a;
	for (int depth = 1; depth; end++)
		depth += *end == '(' ? 1 : *end == ')' ? -1 : 0;
	end--;
	while (a < end) {
		const char* e = a;
		while (e < end && *e != ',')
			e++;
		char arg[256], sem[32] = "", ty[32], nm[64];
		snprintf(arg, sizeof arg, "%.*s", (int)(e - a), a);
		a = e + 1;
		char* c = strchr(arg, ':');
		if (c) {
			sscanf(c + 1, " %31s", sem);
			*c = 0;
		}
		char *q = arg;
		bool uni = false, out = false;
		while (*q == ' ' || *q == '\n') q++;
		if (!strncmp(q, "uniform ", 8)) uni = true, q += 8;
		if (!strncmp(q, "out ", 4)) out = true, q += 4;
		if (!strncmp(q, "in ", 3)) q += 3;
		if (sscanf(q, " %31s %63s", ty, nm) != 2) die("shader argument");
		if (uni)
			addf(&o, "uniform %s %s;\n", ty, nm);
		else if (out && !strcmp(sem, "POSITION"))
			{ if (strcmp(nm, "gl_Position")) addf(&o, "#define %s gl_Position\n", nm); }
		else if (out || frag)
			addf(&o, "varying %s vs_%s;\n#define %s vs_%s\n", ty, sem, nm, sem);
		else
			addf(&o, "attribute %s %s;\n", ty, nm);
	}
	const char* body = strchr(end, '{');
	Str b1 = { 0 }, b2 = { 0 };
	put(&b1, body, frag ? "return " : NULL, "gl_FragColor = ");
	put(&b2, b1.s, "(int)v2[k]", "int(v2[k])");
	adds(&o, "void main()\n");
	adds(&o, b2.s);
	free(b1.s);
	free(b2.s);
	*size = (uint32_t)o.n;
	return (SceGxmProgram*)o.s;
}
const SceShaccCgCompileOutput* shark_get_internal_compile_output(void) { return NULL; }
void shark_clear_output(void) { }
void vglShaderGxpBinary(GLsizei n, const GLuint* sh, const void* data, GLsizei size)
{
	(void)n;
	const char* s = data;
	GLint l = size, ok;
	glShaderSource(*sh, 1, &s, &l);
	glCompileShader(*sh);
	glGetShaderiv(*sh, GL_COMPILE_STATUS, &ok);
	if (!ok) {
		char log[2048];
		glGetShaderInfoLog(*sh, sizeof log, NULL, log);
		fprintf(stderr, "host: shader failed:\n%.*s\n%s\n", size, s, log);
		_exit(4);
	}
}
