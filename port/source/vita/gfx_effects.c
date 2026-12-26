// The full-screen passes over the view: the PC's 2D filters (0x479840), cut down to what the Vita can pay
// for, the soft shadows, the item screen's still; and the test tools that read the picture back
#include "gfx_int.h"
#include <stdlib.h>
#include <string.h>

GLuint effect_copy;

static const char COPY[] = "float4 main(float2 o_uv : TEXCOORD0, uniform sampler2D tex) : COLOR { return tex2D(tex, o_uv); }\n";
static const char OVER[] =
	"float4 main(float2 o_uv : TEXCOORD0, uniform sampler2D tex, uniform float alpha) : COLOR\n"
	"{ return float4(tex2D(tex, o_uv).rgb, alpha); }\n";
static const char TINT[] =
	"float4 main(float2 o_uv : TEXCOORD0, uniform sampler2D tex, uniform float4 tint) : COLOR\n"
	"{ return float4(tex2D(tex, o_uv).rgb * tint.xyz, 1.0); }\n";
static const char TAPS[] =
	"float4 main(float2 o_uv : TEXCOORD0, uniform sampler2D tex, uniform float4 off, uniform float alpha) : COLOR\n"
	"{ float3 c = tex2D(tex, o_uv - off.xy).rgb + tex2D(tex, o_uv - off.zw).rgb + tex2D(tex, o_uv + off.zw).rgb +\n"
	"tex2D(tex, o_uv + off.xy).rgb; return float4(c * 0.25, alpha); }\n";
// The soft shadows' mask, its shrinking and its laying over the view
static const char MASK[] =
	"float4 main(float2 o_uv : TEXCOORD0, uniform float alpha) : COLOR { return float4(alpha, alpha, alpha, alpha); }\n";
static const char SHRINK[] =
	"float4 main(float2 o_uv : TEXCOORD0, uniform sampler2D tex) : COLOR { float a = tex2D(tex, o_uv).a; return float4(a, a, a, 1.0); }\n";
static const char SHADE[] =
	"float4 main(float2 o_uv : TEXCOORD0, uniform sampler2D tex, uniform float alpha) : COLOR\n"
	"{ return float4(0.0, 0.0, 0.0, tex2D(tex, o_uv).r * alpha); }\n";

typedef struct { GLuint prog; GLint alpha, off, tint; } Effect;
static Effect s_over, s_tint, s_taps, s_mask, s_shrink, s_shade;

static Effect effect(const char* source, const char* what)
{
	Effect e = { .prog = effect_program(source, what) };
	if (e.prog) {
		e.alpha = glGetUniformLocation(e.prog, "alpha");
		e.off = glGetUniformLocation(e.prog, "off");
		e.tint = glGetUniformLocation(e.prog, "tint");
	}
	return e;
}

void effects_init(void)
{
	effect_copy = effect_program(COPY, "copy");
	s_over = effect(OVER, "overlay");
	s_tint = effect(TINT, "still's tint");
	s_taps = effect(TAPS, "blur");
	s_mask = effect(MASK, "shadow mask");
	s_shrink = effect(SHRINK, "shadow shrink");
	s_shade = effect(SHADE, "shadow shade");
	state_forget();
}

void effect_state(void)
{
	state_forget();
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_STENCIL_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_BLEND);
	glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
	glActiveTexture(GL_TEXTURE0);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	for (int i = 2; i < 5; i++)
		glDisableVertexAttribArray(i);
}

void effect_quad(const float pos[8], const float uv[8])
{
	static const float POS[8] = { -1, -1, 1, -1, -1, 1, 1, 1 }, UV[8] = { 0, 0, 1, 0, 0, 1, 1, 1 };
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos ? pos : POS);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, uv ? uv : UV);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

// tex into a surface, whole, opaque or blended by its alpha
static void onto(const Surface* s, const Effect* e, GLuint tex, bool blended, float alpha)
{
	glBindFramebuffer(GL_FRAMEBUFFER, s->fbo);
	glViewport(0, 0, s->w, s->h);
	effect_state();
	if (blended) {
		glEnable(GL_BLEND);
		glBlendEquation(GL_FUNC_ADD);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	}
	glUseProgram(e ? e->prog : effect_copy);
	if (e && e->alpha != -1)
		glUniform1f(e->alpha, alpha);
	glBindTexture(GL_TEXTURE_2D, tex);
	effect_quad(NULL, NULL);
}

static bool sized(Surface* s, int w, int h)
{
	if (s->w == w && s->h == h)
		return true;
	surface_free(s);
	return surface_make(s, w, h, false);
}

// ---------------------------------------------------------------- the PC's filters

static Surface s_motion, s_small, s_blur[3], s_across[3];
static bool s_motion_kept;

void gfx_motion_blur_reset(void) { s_motion_kept = false; }

// 0x478de0 (mode 2): the last result over this frame, at the game's alpha * 2 of 255 (alpha << 25), and
// the result kept for the next. The PC keeps it full size; here it is half each way.
void gfx_motion_blur(int alpha)
{
	gfx_fog_layer_end();
	if (view_direct() || !s_over.prog || !sized(&s_motion, 480, 272))
		return;
	if (s_motion_kept)
		onto(&gfx_view, &s_over, s_motion.tex, true, alpha * 2 / 255.0f);
	onto(&s_motion, NULL, gfx_view.tex, false, 1.0f);
	view_bind();
	s_motion_kept = true;
}

// Stand-in for 0x4791e0 + 0x477a60 (modes 5, 6, 8): the PC shrinks the view and lays it back in several
// offset passes; here it is one copy at a quarter each way, its bilinear filter giving the softness
void gfx_soften(float alpha)
{
	gfx_fog_layer_end();
	if (view_direct() || !s_over.prog || !sized(&s_small, 240, 136))
		return;
	onto(&s_small, NULL, gfx_view.tex, false, 1.0f);
	onto(&gfx_view, &s_over, s_small.tex, true, alpha);
}

static void taps(const Surface* to, GLuint tex, float ou, float ov, float pu, float pv, float alpha)
{
	glUseProgram(s_taps.prog);
	glUniform4f(s_taps.off, ou, ov, pu, pv);
	onto(to, &s_taps, tex, alpha < 1.0f, alpha);
}

// 0x479840 mode 8 (0x4791e0, 0x477a60): the view shrunk by 2^level (up to 3) for each of two strengths and
// laid back through four taps a side, across and then down, at -1, -1/3, 1/3 and 1 of the strength in the
// PC's 640 x 480 pixels. The small level 0 of the PC isn't kept: at least half size here. The second is
// blended by the frame's alpha on the PC; half and half here (stand-in, port/STATUS.md).
void gfx_blur2(float a, float b)
{
	gfx_fog_layer_end();
	if (view_direct() || !s_taps.prog)
		return;
	float str[2] = { a, b };
	int level[2], top = 0;
	for (int i = 0; i < 2; i++) {
		level[i] = (int)str[i] < 1 ? 1 : (int)str[i] > 3 ? 3 : (int)str[i];
		top = level[i] > top ? level[i] : top;
	}
	GLuint from = gfx_view.tex;
	for (int l = 0; l < top; l++) {
		if (!sized(&s_blur[l], gfx_view.w >> (l + 1), gfx_view.h >> (l + 1)) || !sized(&s_across[l], s_blur[l].w, s_blur[l].h))
			return view_bind();
		onto(&s_blur[l], NULL, from, false, 1.0f);
		from = s_blur[l].tex;
	}
	for (int i = 0; i < 2; i++) {
		int l = level[i] - 1;
		float u = str[i] / 640.0f, v = str[i] / 480.0f;
		taps(&s_across[l], s_blur[l].tex, u, 0.0f, u / 3.0f, 0.0f, 1.0f);
		taps(&gfx_view, s_across[l].tex, 0.0f, v, 0.0f, v / 3.0f, i ? 0.5f : 1.0f);
	}
}

void gfx_view_zoom(float zoom)
{
	int w = (int)(gfx_view.w * zoom + 0.5f), h = (int)(gfx_view.h * zoom + 0.5f);
	glViewport((gfx_view.w - w) / 2, (gfx_view.h - h) / 2, w, h);
}

// ---------------------------------------------------------------- soft shadows
// Enhanced Edition EnableSoftShadows (Wrappers/d3d8/IDirect3DDevice8.cpp DrawSoftShadows, zlib licence):
// the PC darkens every pixel inside a volume through the stencil at once, which gives hard-edged shadows
// that end black where the flashlight's beam fades out. The EE draws the stencil's shadowed pixels into a
// mask, shrinks it, blurs it four times with four taps half a texel off on each diagonal and lays it over
// the view as black at the shadow's opacity. The same here, the mask in the view's own alpha (nothing
// reads the view's alpha after): a second surface sharing the view's depth and stencil found them cleared
// on a console, as the GPU starts a surface switched to mid-frame without loading them, and no shadow
// showed. Blurred at half size each way (the EE's divisor is 1 at 720 lines and 2 at 1440; half keeps the
// four passes cheaper on the Vita), or a quarter with one pass (Soft Lite: the shrinking's bilinear filter
// does most of the softening).

static int s_quality = 2;
static Surface s_shadow[2];

void gfx_shadow_quality(int q) { s_quality = q < 0 ? 0 : q > 2 ? 2 : q; }

bool gfx_soft_shadow(float alpha)
{
	if (s_quality == 0 || gfx_tuned.shadow == 3 || view_direct() || !s_mask.prog || !s_shrink.prog || !s_shade.prog || !s_taps.prog)
		return false;
	gfx_fog_layer_end();
	int div = s_quality == 1 ? 4 : 2, passes = s_quality == 1 || gfx_tuned.shadow == 2 ? 1 : gfx_tuned.shadow == 1 ? 2 : 4;
	int w = gfx_view.w / div, h = gfx_view.h / div;
	if (s_shadow[0].w != w && (!sized(&s_shadow[0], w, h) || !sized(&s_shadow[1], w, h))) {
		view_bind();
		return false;
	}
	// the mask, on the view itself while its stencil holds the counts: 0, then 1 where the count is past the
	// frame's start
	view_bind();
	effect_state();
	glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
	glUseProgram(s_mask.prog);
	glUniform1f(s_mask.alpha, 0.0f);
	effect_quad(NULL, NULL);
	glEnable(GL_STENCIL_TEST);
	glStencilFunc(GL_LESS, GFX_STENCIL_START, 0xff);
	glStencilMask(0x00);
	glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
	glUniform1f(s_mask.alpha, 1.0f);
	effect_quad(NULL, NULL);
	onto(&s_shadow[0], &s_shrink, gfx_view.tex, false, 1.0f);
	float ou = 0.5f / w, ov = 0.5f / h;
	for (int i = 0; i < passes; i++)
		taps(&s_shadow[~i & 1], s_shadow[i & 1].tex, ou, ov, ou, -ov, 1.0f);
	onto(&gfx_view, &s_shade, s_shadow[passes & 1].tex, true, alpha);
	return true;
}

// ---------------------------------------------------------------- the item screen's still
// 0x46f180 samples a texture of the frame, 0x46a150: the view copied once into a small surface as the menu
// opens, then laid into the status panel

static Surface s_still;
static bool s_still_ready;

bool gfx_still_ready(void) { return s_still_ready; }
void gfx_still_reset(void) { s_still_ready = false; }

void gfx_still_take(void)
{
	gfx_fog_layer_end();
	if (s_still_ready || view_direct() || !sized(&s_still, 480, 272))
		return;
	onto(&s_still, NULL, gfx_view.tex, false, 1.0f);
	view_bind();
	s_still_ready = true;
}

// Opaque, times the colour; v runs down the still
void gfx_still_draw(float x0, float y0, float x1, float y1, const float uv[4], float r, float g, float b)
{
	if (!s_still_ready || !s_tint.prog)
		return;
	float pos[8], t[8];
	for (int i = 0; i < 4; i++) {
		pos[i * 2] = (i & 1 ? x1 : x0) / 200.0f - 1.0f, pos[i * 2 + 1] = 1.0f - (i & 2 ? y1 : y0) / 120.0f;
		t[i * 2] = uv[i & 1 ? 2 : 0], t[i * 2 + 1] = 1.0f - uv[i & 2 ? 3 : 1];
	}
	effect_state();
	glUseProgram(s_tint.prog);
	glUniform4f(s_tint.tint, r, g, b, 1.0f);
	glBindTexture(GL_TEXTURE_2D, s_still.tex);
	effect_quad(pos, t);
}

void effects_resize(void)
{
	for (int i = 0; i < 2; i++)
		surface_free(&s_shadow[i]);
	view_bind();
}

// ---------------------------------------------------------------- test tools

// The Debug tab's frame burst: three seconds after it is asked for, the next frames as they are shown
// go, at half size, to frames.raw in the data folder ("FRM1", width, height, count, then RGB rows from the
// bottom), and the camera's trace with them (gamecam.c). What changes from one frame to the next can then be
// looked at on a PC.
enum { BURST_N = 16, BURST_W = 480, BURST_H = 272 };
static u64 s_burst_at;
static int s_burst_n = -1;
static u8* s_burst;
static char s_shot[128];

void gfx_burst(void)
{
	if (s_burst_n >= 0)
		return;
	if (!s_burst && !(s_burst = malloc(BURST_N * BURST_W * BURST_H * 3))) {
		sys_log("frame burst: no memory");
		return;
	}
	s_burst_at = sys_time() + 3 * SYS_SECOND;
	s_burst_n = 0;
	sys_log("frame burst armed");
}

static u8* read_back(void)
{
	u8* px = malloc(960 * 544 * 4);
	if (px)
		glReadPixels(0, 0, 960, 544, GL_RGBA, GL_UNSIGNED_BYTE, px);
	return px;
}

static void burst_frame(void)
{
	u8* px = read_back();
	u8* d = s_burst + s_burst_n * BURST_W * BURST_H * 3;
	for (int y = 0; px && y < BURST_H; y++)
		for (int x = 0; x < BURST_W; x++) {
			const u8* a = px + (y * 2 * 960 + x * 2) * 4;
			for (int k = 0; k < 3; k++)
				*d++ = (u8)((a[k] + a[4 + k] + a[960 * 4 + k] + a[960 * 4 + 4 + k] + 2) >> 2);
		}
	free(px);
	if (++s_burst_n < BURST_N)
		return;
	FILE* f = fopen(DATA_DIR "/frames.raw", "wb");
	if (f) {
		const u32 h[3] = { BURST_W, BURST_H, BURST_N };
		fwrite("FRM1", 1, 4, f);
		fwrite(h, 4, 3, f);
		fwrite(s_burst, 1, BURST_N * BURST_W * BURST_H * 3, f);
		fclose(f);
	}
	void gamecam_trace_dump(void);
	gamecam_trace_dump();
	s_burst_n = -1;
	sys_log("frame burst written");
}

void gfx_screenshot(const char* path) { snprintf(s_shot, sizeof s_shot, "%s", path); }

static void shot_frame(void)
{
	const u32 w = 960, h = 544, size = 54 + w * h * 3, off = 54, head = 40;
	u8* px = read_back();
	u8* out = px ? calloc(1, size) : NULL;
	FILE* f = out ? fopen(s_shot, "wb") : NULL;
	if (f) {
		out[0] = 'B', out[1] = 'M', out[26] = 1, out[28] = 24;
		memcpy(out + 2, &size, 4), memcpy(out + 10, &off, 4), memcpy(out + 14, &head, 4);
		memcpy(out + 18, &w, 4), memcpy(out + 22, &h, 4);
		for (u32 i = 0; i < w * h; i++)
			out[54 + i * 3] = px[i * 4 + 2], out[55 + i * 3] = px[i * 4 + 1], out[56 + i * 3] = px[i * 4];
		fwrite(out, size, 1, f);
		fclose(f);
	} else
		sys_log("shot %s not written", s_shot);
	free(out);
	free(px);
	s_shot[0] = 0;
}

void effects_frame(void)
{
	if (s_burst_n >= 0 && sys_time() >= s_burst_at)
		burst_frame();
	if (s_shot[0])
		shot_frame();
}
