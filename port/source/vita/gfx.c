// The renderer's state, buffers and draws (gfx.h); the programs are gfx_program.c's, the full-screen
// passes gfx_effects.c's
#include "gfx_int.h"
#include "../perf.h"
#include <psp2/display.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

static struct {
	// what the game set
	GfxProgram program;
	const u8* verts;
	Vec4 proj[2], view[3], world[10], light[GFX_LIGHTS * 4], ambient, colour, fog, fog_colour;
	Mat4 projection;
	float depth_offset;
	const float (*bones)[4];
	int nbones;
	Key key;                                      // its rgb, alpha, twice, cut, fog and lights
	Texture* tex;
	GfxBlend blend;
	GfxDepth depth;
	GfxCull cull;
	struct { bool on; u8 test, ref, hidden, drawn; } st;
	bool cut;
	// one more than the last value of each, for the programs' copies (Program.at_*)
	u32 g_proj, g_view, g_world, g_bones, g_colour, g_fog, g_lights;
	// the frame
	float fps;
	u64 started;
	float cpu_ms;
	int want_low;                                 // the view's size to come, -1 none
	bool layer;                                   // the fog's small surface is bound
	// for the log
	u32 draws, buffers, buffer_kb;
} G = { .fps = 30.0f, .want_low = -1 };

Surface gfx_view;

// ---------------------------------------------------------------- surfaces

bool surface_make(Surface* s, int w, int h, bool depth)
{
	*s = (Surface){ .w = w, .h = h };
	glGenTextures(1, &s->tex);
	glBindTexture(GL_TEXTURE_2D, s->tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glGenFramebuffers(1, &s->fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, s->fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s->tex, 0);
	if (depth) {
		glGenRenderbuffers(1, &s->depth);
		glBindRenderbuffer(GL_RENDERBUFFER, s->depth);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, s->depth);
	}
	GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	if (st != GL_FRAMEBUFFER_COMPLETE)
		sys_log("surface %dx%d incomplete: 0x%x", w, h, st);
	return st == GL_FRAMEBUFFER_COMPLETE;
}

void surface_free(Surface* s)
{
	if (s->fbo)
		glDeleteFramebuffers(1, &s->fbo);
	if (s->depth)
		glDeleteRenderbuffers(1, &s->depth);
	if (s->tex)
		glDeleteTextures(1, &s->tex);
	*s = (Surface){ 0 };
}

static bool s_direct, s_world;                    // this frame goes straight to the display; the coming one may
static int s_view_read;
GfxTune gfx_tuned;

void view_bind(void)
{
	glBindFramebuffer(GL_FRAMEBUFFER, s_direct ? 0 : gfx_view.fbo);
	glViewport(0, 0, gfx_view.w, gfx_view.h);
}

// A pass that reads the view (soft shadows, blur, the item screen's still) goes without it for this one
// frame and has it from the next: a second without such a pass before the display is drawn to again
bool view_direct(void)
{
	s_view_read = 60;
	return s_direct;
}

// ---------------------------------------------------------------- start-up

void gfx_init(void)
{
	scePowerSetArmClockFrequency(444);
	scePowerSetBusClockFrequency(222);
	scePowerSetGpuClockFrequency(222);
	scePowerSetGpuXbarClockFrequency(166);
	programs_init();
	// Larger GXM rings than the defaults (VDM 128 KB, vertex 2 MB, fragment 512 KB, USSE 16 KB), and more
	// scenes per surface for frames split between them, as other vitaGL ports set them for a frame with
	// many draws and passes
	vglSetVDMBufferSize(1024 * 1024);
	vglSetVertexBufferSize(4 * 1024 * 1024);
	vglSetFragmentBufferSize(1024 * 1024);
	vglSetUSSEBufferSize(2048 * 1024);
	vglSetupRenderTargetScenesNum(1, 4);
	vglInitExtended(0, 960, 544, 16 * 1024 * 1024, SCE_GXM_MULTISAMPLE_NONE);
	// The programs are Cg with their semantics written out, so nothing needs the GLSL translator's
	// postponed binding
	vglSetSemanticBindingMode(VGL_MODE_SHADER_PAIR);
	vglWaitVblankStart(GL_TRUE);
	view_resize(960, 544);
	effects_init();
	gfx_material(GFX_RGB_COLOUR, GFX_A_COLOUR, 0xFFFFFFFF);
	gfx_2d();
	sys_log("vitaGL ready");
}

void view_resize(int w, int h)
{
	if (gfx_view.w == w)
		return;
	glFinish();
	surface_free(&gfx_view);
	surface_make(&gfx_view, w, h, true);
	view_bind();
	gfx_clear(0xFF000000);
	effects_resize();
}

static bool s_low;                               // the Resolution row
// 736 x 416: a depth surface's rows are whole multiples of 32 samples
void gfx_low_res(bool on) { s_low = on, G.want_low = on || gfx_tuned.low_res; }

void gfx_tune(const GfxTune* t)
{
	if (t->low_res != gfx_tuned.low_res)
		G.want_low = s_low || t->low_res;
	gfx_tuned = *t;
}
void gfx_world_frame(void) { s_world = true; }

// ---------------------------------------------------------------- memory

typedef struct {
	u8* p;
	u32 size, dirty_to;                           // the bytes from its start that have changed; 0: none
	GLuint vbo;
	u32 vbo_size, used;                           // the frame it was last drawn from
} Block;
static Block* s_blocks;                           // by address
static int s_nblocks, s_room;
static u32 s_frame;

static int block_after(const void* p)             // the first block past p
{
	int lo = 0, hi = s_nblocks;
	while (lo < hi) {
		int m = (lo + hi) / 2;
		if (s_blocks[m].p > (const u8*)p)
			hi = m;
		else
			lo = m + 1;
	}
	return lo;
}

static Block* block_of(const void* p)
{
	static int last;
	if (last < s_nblocks && (u32)((const u8*)p - s_blocks[last].p) < s_blocks[last].size && (const u8*)p >= s_blocks[last].p)
		return &s_blocks[last];
	int i = block_after(p) - 1;
	if (i < 0 || (const u8*)p >= s_blocks[i].p + s_blocks[i].size)
		return NULL;
	return &s_blocks[last = i];
}

void* gfx_alloc(size_t bytes)
{
	if (s_nblocks == s_room) {
		int room = s_room ? s_room * 2 : 256;
		Block* b = realloc(s_blocks, room * sizeof *b);
		if (!b)
			return NULL;
		s_blocks = b, s_room = room;
	}
	u8* p = memalign(16, bytes ? bytes : 1);
	if (!p)
		return NULL;
	int i = block_after(p);
	memmove(s_blocks + i + 1, s_blocks + i, (s_nblocks - i) * sizeof *s_blocks);
	s_nblocks++;
	s_blocks[i] = (Block){ .p = p, .size = (u32)bytes, .dirty_to = (u32)bytes };
	return p;
}

void gfx_free(void* p)
{
	Block* b = p ? block_of(p) : NULL;
	if (!b)
		return;
	if (b->vbo)
		glDeleteBuffers(1, &b->vbo);
	free(b->p);
	s_nblocks--;
	memmove(b, b + 1, (s_blocks + s_nblocks - b) * sizeof *b);
	state_forget();                               // the draw's vertices may have been these
}

void gfx_changed(const void* p, size_t bytes)
{
	Block* b = block_of(p);
	if (!b)
		return;
	u32 to = (u32)((const u8*)p - b->p) + (u32)bytes;
	to = to > b->size ? b->size : to;
	b->dirty_to = to > b->dirty_to ? to : b->dirty_to;
}

// The block's buffer object, up to date for its first `need` bytes, bound to target
static void block_bind(Block* b, GLenum target, u32 need)
{
	if (!b->vbo)
		glGenBuffers(1, &b->vbo);
	glBindBuffer(target, b->vbo);
	b->used = s_frame;
	if (!b->dirty_to && need <= b->vbo_size)
		return;
	u32 n = b->dirty_to > need ? b->dirty_to : need;
	if (b->vbo_size > n)
		n = b->vbo_size;
	glBufferData(target, n, b->p, GL_DYNAMIC_DRAW);
	b->vbo_size = n;
	b->dirty_to = 0;
	G.buffers++;
	G.buffer_kb += n >> 10;
}

// Buffers not drawn from for ten seconds are let go
static void blocks_frame(void)
{
	if (++s_frame % 60)
		return;
	for (int i = 0; i < s_nblocks; i++)
		if (s_blocks[i].vbo && s_frame - s_blocks[i].used > 600) {
			glDeleteBuffers(1, &s_blocks[i].vbo);
			s_blocks[i].vbo = 0;
			s_blocks[i].vbo_size = 0;
			state_forget();
		}
}

// ---------------------------------------------------------------- the frame

void gfx_begin(void)
{
	G.started = sys_time();
	if (G.want_low >= 0) {
		view_resize(G.want_low ? 736 : 960, G.want_low ? 416 : 544);
		G.want_low = -1;
	}
	if (s_view_read)
		s_view_read--;
	// the world straight into the display's picture, no copy at the end, where nothing reads the view
	s_direct = s_world && !s_view_read && gfx_view.w == 960;
	s_world = false;
	view_bind();
}

float gfx_fps(float fps)
{
	float old = G.fps;
	G.fps = fps;
	return old;
}

float gfx_cpu_ms(void) { return G.cpu_ms; }
void gfx_finish(void) { glFinish(); }

static void log_second(void)
{
	static u32 frames;
	static u64 last;
	frames++;
	if (G.started - last < SYS_SECOND)
		return;
	if (sys_diag_log)
		sys_log("frames %u: %u draws; vitaGL %u KB free; %u textures sent (%u KB, %u ms), %u buffers (%u KB)", frames,
		        G.draws, (unsigned)(vglMemFree(VGL_MEM_ALL) >> 10), tex_stats.n, tex_stats.kb,
		        (unsigned)(tex_stats.us / 1000), G.buffers, G.buffer_kb);
	memset(&tex_stats, 0, sizeof tex_stats);
	frames = G.draws = G.buffers = G.buffer_kb = 0;
	last = G.started;
}

void effects_frame(void);                         // the test tools' readings of the picture shown
void gfx_end(void)
{
	u64 t = sys_time();
	gfx_fog_layer_end();
	G.cpu_ms = (float)(t - G.started) / 1000.0f;
	blocks_frame();
	log_second();
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glViewport(0, 0, 960, 544);
	if (!s_direct) {
		effect_state();
		glUseProgram(effect_copy);
		glBindTexture(GL_TEXTURE_2D, gfx_view.tex);
		effect_quad(NULL, NULL);
	}
	s_direct = false;
	perf_gpu_mark("present");
	perf_compare_mark();
	effects_frame();
	// r_end in parts for perf.txt's slow frame lines: r_pres the frame's last pass and the once a second
	// log line, r_pace the wait for the 30 fps beat, r_swap vitaGL's swap (a full display queue, its
	// garbage collector), r_swap1 the swap before this one, which sets this frame's beat through last_vc
	static u64 swap_time;
	perf_part("r_pres", t);
	perf_part("r_swap1", sys_time() - swap_time);
	t = sys_time();
	// 30 fps: swaps at least two refreshes apart, each flipped at the next refresh (vsync). A frame that
	// takes longer goes out at the next refresh, a 20 fps frame; vitaGL's own swap interval 2 waits two
	// refreshes after the frame is ready, so a frame a little over 33 ms was held to the fourth, 15 fps.
	// The wait is at most the two refreshes, counted unsigned: an unbounded `while (vc - last_vc < 2)`
	// froze the game on a console after about 16 minutes, the count reading below last_vc (a wrap or a reset)
	static unsigned last_vc;
	if (G.fps <= 30.5f) {
		unsigned since = (unsigned)sceDisplayGetVcount() - last_vc;
		for (unsigned n = since < 2 ? 2 - since : 0; n; n--)
			sceDisplayWaitVblankStart();
	}
	perf_part("r_pace", t);
	t = sys_time();
	vglSwapBuffers(GL_FALSE);
	swap_time = sys_time() - t;
	perf_part("r_swap", t);
	last_vc = (unsigned)sceDisplayGetVcount();
	state_forget();
}

void gfx_clear(u32 c)
{
	gfx_fog_layer_end();
	glClearColor((c & 255) / 255.0f, (c >> 8 & 255) / 255.0f, (c >> 16 & 255) / 255.0f, (c >> 24) / 255.0f);
	glClearDepthf(0.0f);
	glClearStencil(GFX_STENCIL_START);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glDepthMask(GL_TRUE);
	glStencilMask(0xFF);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
	state_forget();
}

// ---------------------------------------------------------------- what the game sets

void gfx_program(GfxProgram p) { G.program = p; }
void gfx_vertices(const void* v) { G.verts = v; }
void gfx_texture(Texture* t) { G.tex = t; }
void gfx_blend(GfxBlend b) { G.blend = b; }
void gfx_depth(GfxDepth d) { G.depth = d; }
void gfx_cull(GfxCull c) { G.cull = c; }
void gfx_alpha_test(bool on) { G.cut = on; }
void gfx_rgb_double(bool on) { G.key.twice = on; }
void gfx_stencil_off(void) { G.st.on = false; }

void gfx_stencil(GfxStencilIf test, int ref, GfxStencilOp hidden, GfxStencilOp drawn)
{
	G.st.on = true, G.st.test = test, G.st.ref = (u8)ref, G.st.hidden = hidden, G.st.drawn = drawn;
}

// The clip depth turned over: the game's is -w at the near plane and 0 at the far one; the depth
// surface has 1 near and 0 far, where its floats are finest
static void projection_set(void)
{
	const Mat4* m = &G.projection;
	float k = 2.0f * G.depth_offset - 1.0f;
	G.proj[0] = vec4(m->r[0].x, m->r[1].y, -2.0f * m->r[2].z + k * m->r[3].z, m->r[3].z);
	G.proj[1] = vec4(m->r[0].w, m->r[1].w, -2.0f * m->r[2].w + k * m->r[3].w, m->r[3].w);
	G.g_proj++;
}

void gfx_projection(const Mat4* m)
{
	G.projection = *m;
	projection_set();
}

void gfx_depth_offset(float d)
{
	if (d == G.depth_offset)
		return;
	G.depth_offset = d;
	projection_set();
}

void gfx_modelview(const Mat4* m)
{
	memcpy(G.view, m->r, sizeof G.view);
	G.g_view++;
}

void gfx_modelview_get(Mat4* m) { memcpy(m->r, G.view, sizeof G.view); }

static float s_bones[GFX_BONES * 3][4];
void gfx_bones(const float (*rows)[4], int n)
{
	G.nbones = n > GFX_BONES ? GFX_BONES : n;
	memcpy(s_bones, rows, G.nbones * 3 * sizeof *rows);
	G.g_bones++;
}

void gfx_world_lights(const float dir[3][3], const float col[3][3])
{
	for (int i = 0; i < 3; i++) {
		G.world[i] = vec4(dir[i][0], dir[i][1], dir[i][2], 0.0f);
		G.world[3 + i] = vec4(col[i][0], col[i][1], col[i][2], 0.0f);
	}
	G.g_world++;
}

void gfx_world_light(const float gain[3], const float amb[3], const float vgain[3], float base)
{
	Vec4 v[4] = { vec4(amb[0], amb[1], amb[2], 0.0f), vec4(gain[0], gain[1], gain[2], 0.0f),
	              vec4(vgain[0], vgain[1], vgain[2], 0.0f), vec4(base, base, base, 0.0f) };
	if (!memcmp(v, G.world + 6, sizeof v))
		return;
	memcpy(G.world + 6, v, sizeof v);
	G.g_world++;
}

static Vec4 colour4(u32 c)
{
	return vec4((c & 255) / 255.0f, (c >> 8 & 255) / 255.0f, (c >> 16 & 255) / 255.0f, (c >> 24) / 255.0f);
}

void gfx_material(GfxRgb rgb, GfxAlpha alpha, u32 abgr)
{
	static u32 was;
	G.key.rgb = rgb, G.key.alpha = alpha, G.key.twice = 0;
	if (abgr != was || !G.g_colour)
		was = abgr, G.colour = colour4(abgr), G.g_colour++;
}

// Per light: its place (in thousands) or direction and fa, its colour and fb, where it points, the spot's
void gfx_lights(const GfxLights* l)
{
	G.key.nlights = 0, G.key.lights = 0;
	if (!l)
		return;
	const float KILO = 1.0f / 1024.0f;
	int n = l->n > GFX_LIGHTS ? GFX_LIGHTS : l->n;
	// a sum with no lamp in it is still the ambient's: one light from nowhere
	static const GfxLight NONE = { .pos = { 0, 0, 1 } };
	u64 kinds = 0;
	for (int i = 0; i < (n ? n : 1); i++) {
		const GfxLight* s = n ? &l->light[i] : &NONE;
		Vec4* o = &G.light[i * 4];
		float k = s->point ? KILO : 1.0f;
		o[0] = vec4(s->pos[0] * k, s->pos[1] * k, s->pos[2] * k,
		            s->fall == GFX_FALL_LINEAR ? s->fa / KILO : s->fa * KILO);
		if (!s->point) {
			Vec3 d = vec3_norm(vec3(o[0].x, o[0].y, o[0].z));
			o[0] = vec4(d.x, d.y, d.z, 0.0f);
		}
		o[1] = vec4(s->col[0], s->col[1], s->col[2], s->fb);
		Vec3 d = vec3_norm(vec3(s->dir[0], s->dir[1], s->dir[2]));
		o[2] = vec4(d.x, d.y, d.z, 0.0f);
		if (s->spot == GFX_SPOT_SMOOTH)
			o[3] = vec4(1.0f / (s->sb - s->sa), -s->sa / (s->sb - s->sa), 0.0f, 0.0f);
		else if (s->spot == GFX_SPOT_COOKIE)
			o[3] = vec4(1.0f / (s->sa * s->sa), 0.0f, 0.0f, 0.0f);
		else
			o[3] = vec4(s->sa, s->sb, 0.0f, 0.0f);
		kinds |= (u64)((s->point ? 1 : 0) | (s->point ? s->fall : 0) << 1 | s->spot << 3) << (5 * i);
	}
	G.key.nlights = n ? n : 1;
	G.key.lights = kinds;
	G.ambient = vec4(l->ambient[0], l->ambient[1], l->ambient[2], 0.0f);
	G.g_lights++;
}

GfxFog gfx_fog_linear(float start, float end, u32 abgr)
{
	float d = end - start;
	d = d > 0.001f ? d : 0.001f;
	return (GfxFog){ .inverse = false, .a = end / d, .b = -1.0f / d, .abgr = abgr };
}

void gfx_fog(const GfxFog* f)
{
	G.key.fog = !f ? 0 : f->inverse ? 2 : 1;
	if (!f)
		return;
	Vec4 v = vec4(f->a, f->inverse ? f->b / 1024.0f : f->b * 1024.0f, 0.0f, 0.0f), c = colour4(f->abgr);
	if (G.g_fog && !memcmp(&v, &G.fog, sizeof v) && !memcmp(&c, &G.fog_colour, sizeof c))
		return;
	G.fog = v, G.fog_colour = c;
	G.g_fog++;
}

// ---------------------------------------------------------------- the GL state

static struct {
	bool known;
	GfxBlend blend;
	GfxDepth depth;
	GfxCull cull;
	bool layer;
	typeof(G.st) st;
	GLuint prog, tex;
	const Program* attribs;
	const Layout* layout;
	const u8* verts;
	GLuint vbo;
	int nattribs;
} A;

void state_forget(void)
{
	A.known = false;
	program_forget();
}

void program_forget(void) { A.prog = 0, A.tex = 0, A.attribs = NULL; }

static void apply_blend(void)
{
	static const struct { GLenum src, dst, eq; } B[] = {
		[GFX_ALPHA] = { GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_FUNC_ADD }, [GFX_ADD] = { GL_ONE, GL_ONE, GL_FUNC_ADD },
		[GFX_ADD_ALPHA] = { GL_SRC_ALPHA, GL_ONE, GL_FUNC_ADD }, [GFX_SUB_ALPHA] = { GL_SRC_ALPHA, GL_ONE, GL_FUNC_REVERSE_SUBTRACT },
		[GFX_ALPHA_INVERSE] = { GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_FUNC_ADD },
		[GFX_DARKEN] = { GL_ZERO, GL_ONE_MINUS_SRC_ALPHA, GL_FUNC_ADD } };
	bool draws = G.blend != GFX_NOTHING;
	glColorMask(draws, draws, draws, draws);
	if (G.blend == GFX_OPAQUE || !draws) {
		glDisable(GL_BLEND);
		return;
	}
	glEnable(GL_BLEND);
	glBlendEquationSeparate(B[G.blend].eq, GL_FUNC_ADD);
	// on the fog's own surface the alpha keeps what the sprites cover together (gfx_fog_layer_end)
	glBlendFuncSeparate(B[G.blend].src, B[G.blend].dst, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

static void apply_stencil(void)
{
	static const GLenum FUNC[] = { GL_ALWAYS, GL_EQUAL, GL_NOTEQUAL, GL_LESS };   // GL_LESS: ref < the count
	static const GLenum OP[] = { GL_KEEP, GL_ZERO, GL_REPLACE, GL_INCR, GL_DECR };
	if (!G.st.on || G.layer) {
		glDisable(GL_STENCIL_TEST);
		return;
	}
	glEnable(GL_STENCIL_TEST);
	glStencilFunc(FUNC[G.st.test], G.st.ref, 0xFF);
	glStencilMask(0xFF);
	glStencilOp(GL_KEEP, OP[G.st.hidden], OP[G.st.drawn]);
}

static void apply_state(void)
{
	bool all = !A.known || A.layer != G.layer;
	if (all) {
		glDisable(GL_SCISSOR_TEST);
		glActiveTexture(GL_TEXTURE0);
	}
	if (all || A.blend != G.blend)
		apply_blend();
	if (all || A.cull != G.cull) {
		if (G.cull == GFX_CULL_NONE)
			glDisable(GL_CULL_FACE);
		else {
			glEnable(GL_CULL_FACE);
			glFrontFace(GL_CCW);
			glCullFace(G.cull == GFX_CULL_BACK ? GL_BACK : GL_FRONT);
		}
	}
	if (all || A.depth != G.depth) {
		if (G.depth == GFX_DEPTH_OFF || G.layer)
			glDisable(GL_DEPTH_TEST);
		else {
			glEnable(GL_DEPTH_TEST);
			glDepthFunc(G.depth >= GFX_DEPTH_TEST_EQUAL ? GL_GEQUAL : GL_GREATER);
			glDepthMask(G.depth == GFX_DEPTH_WRITE || G.depth == GFX_DEPTH_WRITE_EQUAL);
		}
	}
	if (all || memcmp(&A.st, &G.st, sizeof G.st))
		apply_stencil();
	A.known = true;
	A.layer = G.layer;
	A.blend = G.blend, A.cull = G.cull, A.depth = G.depth, A.st = G.st;
}

static void apply_uniforms(Program* p)
{
#define SEND(at, gen, loc, n, v) \
	if (p->at != G.gen) { \
		p->at = G.gen; \
		if (p->loc != -1) \
			glUniform4fv(p->loc, n, (const GLfloat*)(v)); \
	}
	SEND(at_proj, g_proj, P, 2, G.proj)
	SEND(at_view, g_view, M, 3, G.view)
	SEND(at_world, g_world, W, 10, G.world)
	SEND(at_colour, g_colour, colour, 1, &G.colour)
	if (p->key.program == GFX_SKIN)
		SEND(at_bones, g_bones, B, G.nbones * 3, s_bones)
	if (p->key.fog && p->at_fog != G.g_fog) {
		glUniform4fv(p->fog_colour, 1, G.fog_colour.c);
		SEND(at_fog, g_fog, fog, 1, &G.fog)
	}
	if (p->key.nlights && p->at_lights != G.g_lights) {
		if (p->ambient != -1)
			glUniform4fv(p->ambient, 1, G.ambient.c);
		SEND(at_lights, g_lights, L, p->key.nlights * 4, G.light)
	}
#undef SEND
}

// The vertices from the buffer object vbo at offset `at`, or straight from memory
static void apply_vertices(const Program* p, GLuint vbo, const u8* at)
{
	const Layout* l = &gfx_layouts[p->key.program];
	if (A.attribs && A.attribs->attribs == p->attribs && A.layout == l && A.vbo == vbo && A.verts == at)
		return;
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	int n = 0;
	for (int i = 0; i < l->n; i++) {
		if (!(p->attribs >> i & 1))
			continue;
		const Input* in = &l->in[i];
		glEnableVertexAttribArray(n);
		glVertexAttribPointer(n++, in->size, in->type, in->norm, l->stride, at + in->offset);
	}
	for (int i = n; i < 5; i++)
		glDisableVertexAttribArray(i);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	A.attribs = p, A.layout = l, A.vbo = vbo, A.verts = at;
}

static bool needs_texture(Key k)
{
	return !((k.rgb == GFX_RGB_COLOUR || k.rgb == GFX_RGB_VERTEX || k.rgb == GFX_RGB_LIT || k.rgb == GFX_RGB_BEAM) &&
	         (k.alpha == GFX_A_COLOUR || k.alpha == GFX_A_VERTEX));
}

static Program* draw_program(void)
{
	Key k = G.key;
	k.program = G.program;
	bool tex = needs_texture(k);
	if (tex && !G.tex)
		return NULL;
	if (k.rgb < GFX_RGB_LIT)
		k.nlights = 0, k.lights = 0;
	// nothing seen comes of a clear pixel's blend, so it is only left out where it would write the depth
	// or count in the stencil: a discard costs the SGX its early depth test
	bool blended = G.blend == GFX_ALPHA || G.blend == GFX_ADD_ALPHA || G.blend == GFX_SUB_ALPHA || G.blend == GFX_DARKEN;
	bool writes = G.depth == GFX_DEPTH_WRITE || G.depth == GFX_DEPTH_WRITE_EQUAL || G.st.on;
	k.cut = G.cut && k.alpha != GFX_A_COLOUR && (writes || !blended);
	k.cut = k.cut && gfx_tuned.cutout < 2;
	k.cut_level0 = k.cut && !gfx_tuned.cutout && tex && G.tex->max_level && G.program == GFX_WORLD;
	// what a colour written nowhere is does not matter
	if (G.blend == GFX_NOTHING && !k.cut)
		k.rgb = GFX_RGB_COLOUR, k.alpha = GFX_A_COLOUR, k.fog = 0, k.nlights = 0, k.lights = 0, k.twice = 0;
	k.cheap = k.nlights && (k.rgb == GFX_RGB_BEAM || k.rgb == GFX_RGB_TEX_BEAM) ? gfx_tuned.shader : 0;
	return program_for(k);
}

static bool draw_ready(Program* p)
{
	if (!p || !p->prog)
		return false;
	if (needs_texture(p->key)) {
		GLuint t = tex_gl(G.tex);
		if (!t)
			return false;
		// tex_gl binds what it sends
		static GLuint last;
		if (A.tex != t || last != t)
			glActiveTexture(GL_TEXTURE0), glBindTexture(GL_TEXTURE_2D, t);
		A.tex = last = t;
	}
	if (A.prog != p->prog) {
		glUseProgram(p->prog);
		A.prog = p->prog;
	}
	apply_state();
	apply_uniforms(p);
	G.draws++;
	return true;
}

// GXM has 16 bits for where an input starts (SceGxmVertexAttribute.offset), and vitaGL puts the place in
// the buffer object there without a check: past this it reads other vertices. gfx_draw starts later
// instead, and gfx_draw_indexed has vitaGL copy them (nothing in the game does that every frame).
#define OFFSET_MAX (0xffff - 64)

// Vertices enough to be worth it are drawn from a buffer object that stays; vitaGL copies the others at
// every draw
#define BUFFER_MIN (32 * 1024)

void gfx_draw(GfxShape shape, int first, int count)
{
	if (count <= 0 || !G.verts)
		return;
	Program* p = draw_program();
	if (!draw_ready(p))
		return;
	u32 bytes = (u32)(first + count) * gfx_layouts[p->key.program].stride;
	Block* b = bytes >= BUFFER_MIN ? block_of(G.verts) : NULL;
	u32 at = b ? (u32)(G.verts - b->p) : 0, stride = gfx_layouts[p->key.program].stride;
	if (at > OFFSET_MAX && at % stride)
		b = NULL;
	if (b) {
		block_bind(b, GL_ARRAY_BUFFER, at + bytes);
		if (at > OFFSET_MAX)
			first += at / stride, at = 0;
		apply_vertices(p, b->vbo, (const u8*)(uintptr_t)at);
	} else
		apply_vertices(p, 0, G.verts);
	glDrawArrays(shape == GFX_STRIP ? GL_TRIANGLE_STRIP : GL_TRIANGLES, first, count);
}

void gfx_draw_indexed(const u16* idx, int count)
{
	Block* b = G.verts ? block_of(G.verts) : NULL;
	if (count <= 0 || !b)
		return;
	Program* p = draw_program();
	if (!draw_ready(p))
		return;
	if (G.verts - b->p <= OFFSET_MAX) {
		block_bind(b, GL_ARRAY_BUFFER, b->size);
		apply_vertices(p, b->vbo, (const u8*)(uintptr_t)(G.verts - b->p));
	} else
		apply_vertices(p, 0, G.verts);
	b = block_of(idx);
	const void* at = idx;
	if (b && b->size >= 4096) {
		block_bind(b, GL_ELEMENT_ARRAY_BUFFER, b->size);
		at = (const void*)(uintptr_t)((const u8*)idx - b->p);
	}
	glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, at);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
}

// ---------------------------------------------------------------- 2D

void gfx_2d(void)
{
	static Mat4 id;
	static bool made;
	if (!made) {
		mat4_identity(&id);
		made = true;
	}
	Mat4 o;
	mat4_ortho(&o, 0.0f, 400.0f, 240.0f, 0.0f);
	gfx_program(GFX_FLAT);
	gfx_projection(&o);
	gfx_modelview(&id);
	gfx_cull(GFX_CULL_NONE);
	gfx_depth(GFX_DEPTH_OFF);
	gfx_stencil_off();
	gfx_lights(NULL);
	gfx_fog(NULL);
	gfx_alpha_test(false);
	gfx_blend(GFX_ALPHA);
}

void gfx_rect(float x0, float y0, float x1, float y1, const float uv[4])
{
	static const float WHOLE[4] = { 0, 0, 1, 1 };
	GfxVert v[4];
	if (!uv)
		uv = WHOLE;
	for (int i = 0; i < 4; i++)
		v[i] = (GfxVert){ i & 1 ? x1 : x0, i & 2 ? y1 : y0, 0.0f, uv[i & 1 ? 2 : 0], uv[i & 2 ? 3 : 1], { 255, 255, 255, 255 }, { 0 } };
	gfx_vertices(v);
	gfx_draw(GFX_STRIP, 0, 4);
	gfx_vertices(NULL);
}

// ---------------------------------------------------------------- the fog layer
// The outdoor fog is some hundreds of screen-wide sprites over one another: at full size they were most of
// the frame's GPU time. On the small surface each lands with the game's own blend and the alpha keeps what
// they cover together, so laying it over the view with ONE, ONE_MINUS_SRC_ALPHA gives the sprites' own
// result at a lower resolution.

static Surface s_fog;
static int s_fog_div = 3;
static bool s_fog_depth;

void gfx_fog_layer_div(int div) { s_fog_div = div < 2 ? 2 : div > 4 ? 4 : div; }
void gfx_fog_layer_depth(bool on) { s_fog_depth = on; }

void gfx_fog_layer_begin(void)
{
	if (s_fog_depth || G.layer)
		return;
	int div = gfx_tuned.fog_size ? 4 + gfx_tuned.fog_size : s_fog_div;
	int w = gfx_view.w / div & ~7, h = gfx_view.h / div & ~7;
	if (s_fog.w != w || s_fog.h != h) {
		surface_free(&s_fog);
		surface_make(&s_fog, w, h, false);
	}
	glBindFramebuffer(GL_FRAMEBUFFER, s_fog.fbo);
	glViewport(0, 0, w, h);
	glDisable(GL_SCISSOR_TEST);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	glClear(GL_COLOR_BUFFER_BIT);
	state_forget();
	G.layer = true;
}

void gfx_fog_layer_end(void)
{
	if (!G.layer)
		return;
	G.layer = false;
	view_bind();
	effect_state();
	glEnable(GL_BLEND);
	glBlendEquation(GL_FUNC_ADD);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glUseProgram(effect_copy);
	glBindTexture(GL_TEXTURE_2D, s_fog.tex);
	effect_quad(NULL, NULL);
}
