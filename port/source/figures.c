#include "figures.h"
#include "font.h"
#include <math.h>
#include <string.h>

#define PI 3.14159265f
#define MAX_V 3000                    // shape vertices a frame (two drawings and the explainer's bars)

static FontVert s_v[MAX_V];
static int s_nv;
static float s_alpha = 1.0f;          // fig_begin's fade
static bool s_measure;
static FILE* s_log;
static const char* s_ctx;
static int s_cuts;

// a drawing's place: its box at (s_ox, s_oy), faded by s_fa when its value is not the chosen one
static float s_ox, s_oy, s_fa = 1.0f;

static u32 fade(u32 rgba, float a)
{
	float k = (rgba & 0xff) * a * s_alpha;
	return (rgba & 0xffffff00u) | (u32)(k < 0.0f ? 0.0f : k > 255.0f ? 255.0f : k);
}

static void flush(void)
{
	if (s_nv && !s_measure)
		font_tris_px(NULL, s_v, s_nv);
	s_nv = 0;
}

// a triangle in screen pixels, a colour per corner
static void tri3(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float x2, float y2, u32 c2)
{
	if (s_measure)
		return;
	if (s_nv + 3 > MAX_V)
		flush();
	s_v[s_nv++] = (FontVert){ x0, y0, 0, 0, c0 };
	s_v[s_nv++] = (FontVert){ x1, y1, 0, 0, c1 };
	s_v[s_nv++] = (FontVert){ x2, y2, 0, 0, c2 };
}

// a quad with a colour per corner (top left, top right, bottom left, bottom right)
static void quad4(float x0, float y0, float x1, float y1, u32 tl, u32 tr, u32 bl, u32 br)
{
	tri3(x0, y0, tl, x0, y1, bl, x1, y1, br);
	tri3(x0, y0, tl, x1, y1, br, x1, y0, tr);
}

void fig_begin(float alpha)
{
	s_alpha = alpha < 0.0f ? 0.0f : alpha > 1.0f ? 1.0f : alpha;
	s_nv = 0;
}

void fig_end(void) { flush(); }

void fig_rect(float x0, float y0, float x1, float y1, u32 rgba)
{
	u32 c = fade(rgba, 1.0f);
	quad4(x0, y0, x1, y1, c, c, c, c);
}

// ---------------------------------------------------------------- text

// font.c's text space from top-screen pixels (font.h: x 0..512 over the 4:3 middle, y 16..496)
static float pcx(float x) { return 256.0f + (x - 200.0f) / 0.625f; }
static float pcy(float y) { return 256.0f + (y - 120.0f) / 0.46875f; }

static void put_text(int font, float x, float y, const char* s, int align, u32 rgba)
{
	if (!s_measure)
		font_text(font, pcx(x), pcy(y), s, align, rgba, rgba);
}

float fig_text(const char* s, float x, float y, float w, int max, bool big, int align, u32 rgba)
{
	FontFit f;
	if (!s || !*s)
		return 0.0f;
	if (!font_fit_px(s, w, max, big, &f)) {
		s_cuts++;
		if (s_log)
			fprintf(s_log, "cut %s: %s\n", s_ctx ? s_ctx : "?", s);
	}
	float lh = font_line_px(f.font);
	u32 c = fade(rgba, 1.0f);
	for (int i = 0; i < f.n; i++)
		put_text(f.font, x, y + i * lh, f.line[i], align, c);
	return f.n * lh;
}

// one character of s into one (a full-width code is five bytes), the next one returned
static const char* one_char(const char* s, char one[6])
{
	int n = *s == FONT_FULL_WIDTH ? 5 : 1, k = 0;
	for (; k < n && s[k]; k++)
		one[k] = s[k];
	one[k] = 0;
	return s + k;
}

void fig_title(const char* s, float y)
{
	if (!s || !*s)
		return;
	const float gap = 1.0f;
	char one[6];
	float w = 0.0f;
	for (const char* c = s; *c;) {
		c = one_char(c, one);
		w += font_width_px(FONT_BIG, one) + (*c ? gap : 0.0f);
	}
	if (w > 360.0f) {                    // a long name in another language: plain, then the small font
		fig_text(s, 200.0f, y, 380.0f, 1, true, FONT_CENTER, FIGC_WHITE);
		return;
	}
	float x = 200.0f - w * 0.5f;
	u32 shadow = fade(0x000000c0u, 1.0f), c = fade(FIGC_WHITE, 1.0f);
	for (const char* p = s; *p;) {
		p = one_char(p, one);
		put_text(FONT_BIG, x + 1, y + 1, one, FONT_LEFT, shadow);
		put_text(FONT_BIG, x, y, one, FONT_LEFT, c);
		x += font_width_px(FONT_BIG, one) + gap;
	}
	float mid = y + font_line_px(FONT_BIG) * 0.5f, l = 200.0f - w * 0.5f - 12.0f, r = 200.0f + w * 0.5f + 12.0f;
	u32 rule = fade(FIGC_RULE, 1.0f), none = rule & 0xffffff00u;
	if (l > 30.0f) {
		quad4(14, mid, l, mid + 1, none, rule, none, rule);
		quad4(r, mid, 386, mid + 1, rule, none, rule, none);
	}
}

// ---------------------------------------------------------------- shapes in a drawing's box

static float X(float x) { return s_ox + x; }
static float Y(float y) { return s_oy + y; }

static void tri(float x0, float y0, float x1, float y1, float x2, float y2, u32 rgba)
{
	u32 c = fade(rgba, s_fa);
	tri3(X(x0), Y(y0), c, X(x1), Y(y1), c, X(x2), Y(y2), c);
}

static void box(float x0, float y0, float x1, float y1, u32 rgba)
{
	tri(x0, y0, x0, y1, x1, y1, rgba);
	tri(x0, y0, x1, y1, x1, y0, rgba);
}

static void seg(float x0, float y0, float x1, float y1, float w, u32 rgba)
{
	float dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
	if (l < 0.01f)
		return;
	float nx = -dy / l * w * 0.5f, ny = dx / l * w * 0.5f;
	tri(x0 + nx, y0 + ny, x0 - nx, y0 - ny, x1 - nx, y1 - ny, rgba);
	tri(x0 + nx, y0 + ny, x1 - nx, y1 - ny, x1 + nx, y1 + ny, rgba);
}

static void frame(float x0, float y0, float x1, float y1, u32 rgba)
{
	box(x0, y0, x1, y0 + 1, rgba), box(x0, y1 - 1, x1, y1, rgba);
	box(x0, y0 + 1, x0 + 1, y1 - 1, rgba), box(x1 - 1, y0 + 1, x1, y1 - 1, rgba);
}

static void disc(float cx, float cy, float r, u32 rgba)
{
	const int n = 14;
	for (int i = 0; i < n; i++) {
		float a0 = i * 2.0f * PI / n, a1 = (i + 1) * 2.0f * PI / n;
		tri(cx, cy, cx + cosf(a0) * r, cy + sinf(a0) * r, cx + cosf(a1) * r, cy + sinf(a1) * r, rgba);
	}
}

static void circ(float cx, float cy, float r, u32 rgba)
{
	const int n = 18;
	for (int i = 0; i < n; i++) {
		float a0 = i * 2.0f * PI / n, a1 = (i + 1) * 2.0f * PI / n;
		seg(cx + cosf(a0) * r, cy + sinf(a0) * r, cx + cosf(a1) * r, cy + sinf(a1) * r, 1.0f, rgba);
	}
}

// facing a: 0 up the box, turning clockwise
static float dirx(float a) { return sinf(a); }
static float diry(float a) { return -cosf(a); }

// James as the map draws him: a red arrowhead with a pale edge
static void james(float x, float y, float a, float s)
{
	float px[4], py[4];
	const float k[4] = { 0.0f, 2.45f, PI, -2.45f }, r[4] = { 1.0f, 0.85f, 0.25f, 0.85f };
	for (int i = 0; i < 4; i++)
		px[i] = x + dirx(a + k[i]) * s * r[i], py[i] = y + diry(a + k[i]) * s * r[i];
	tri(px[0], py[0], px[1], py[1], px[2], py[2], FIGC_RED);
	tri(px[0], py[0], px[2], py[2], px[3], py[3], FIGC_RED);
	for (int i = 0; i < 4; i++)
		seg(px[i], py[i], px[(i + 1) & 3], py[(i + 1) & 3], 0.8f, FIGC_WHITE);
}

// a camera: a small body with its lens towards a
static void cam(float x, float y, float a, u32 rgba)
{
	float fx = dirx(a), fy = diry(a), sx = -fy, sy = fx;
	float c[4][2] = { { -4, -2 }, { 4, -2 }, { 4, 4 }, { -4, 4 } };   // across, back (lens at -y)
	float p[4][2];
	for (int i = 0; i < 4; i++)
		p[i][0] = x + sx * c[i][0] - fx * c[i][1], p[i][1] = y + sy * c[i][0] - fy * c[i][1];
	tri(p[0][0], p[0][1], p[1][0], p[1][1], p[2][0], p[2][1], 0x0b0a0aff);
	tri(p[0][0], p[0][1], p[2][0], p[2][1], p[3][0], p[3][1], 0x0b0a0aff);
	for (int i = 0; i < 4; i++)
		seg(p[i][0], p[i][1], p[(i + 1) & 3][0], p[(i + 1) & 3][1], 1.0f, rgba);
	float l0x = x + sx * -2.5f + fx * 2, l0y = y + sy * -2.5f + fy * 2, l1x = x + sx * 2.5f + fx * 2, l1y = y + sy * 2.5f + fy * 2;
	float l2x = x + sx * 3.5f + fx * 5, l2y = y + sy * 3.5f + fy * 5, l3x = x + sx * -3.5f + fx * 5, l3y = y + sy * -3.5f + fy * 5;
	tri(l0x, l0y, l1x, l1y, l2x, l2y, rgba);
	tri(l0x, l0y, l2x, l2y, l3x, l3y, rgba);
}

static float aim(float x, float y, float tx, float ty) { return atan2f(tx - x, -(ty - y)); }

// what a camera at (x, y) sees of (tx, ty): a pale wedge a little past it
static void cone(float x, float y, float tx, float ty, float half, float extra, float alpha)
{
	float a = aim(x, y, tx, ty), d = sqrtf((tx - x) * (tx - x) + (ty - y) * (ty - y)) + extra;
	u32 c = (FIGC_WHITE & 0xffffff00u) | (u32)(alpha * 255.0f);
	tri(x, y, x + dirx(a - half) * d, y + diry(a - half) * d, x + dirx(a + half) * d, y + diry(a + half) * d, c);
}

static void head(float x, float y, int dx, int dy, float s, u32 rgba)   // an arrowhead pointing dx, dy
{
	if (dx)
		tri(x + dx * s, y, x - dx * s * 0.6f, y - s, x - dx * s * 0.6f, y + s, rgba);
	else
		tri(x, y + dy * s, x - s, y - dy * s * 0.6f, x + s, y - dy * s * 0.6f, rgba);
}

static void ring_at(float cx, float cy, const char* label)
{
	fig_ring(X(cx), Y(cy), label, (FIGC_GREY & 0xffffff00u) | (u32)(255.0f * s_fa));
}

void fig_ring(float cx, float cy, const char* label, u32 rgba)
{
	if (!label || !*label)
		return;
	float ox = s_ox, oy = s_oy, fa = s_fa;
	s_ox = s_oy = 0.0f, s_fa = (rgba & 0xff) / 255.0f;
	u32 c = rgba | 0xff;
	float w = font_width_px(FONT_SMALL, label);
	if (strlen(label) > 1) {
		// a pill round the name: half circles at the ends, clear of the letters
		const float r = 6.5f;
		float hw = w * 0.5f + 3.0f;
		const int n = 9;
		for (int i = 0; i < n; i++) {
			float a0 = PI * 0.5f + i * PI / n, a1 = PI * 0.5f + (i + 1) * PI / n;
			seg(cx - hw + cosf(a0) * r, cy + sinf(a0) * r, cx - hw + cosf(a1) * r, cy + sinf(a1) * r, 1.0f, c);
			seg(cx + hw - cosf(a0) * r, cy + sinf(a0) * r, cx + hw - cosf(a1) * r, cy + sinf(a1) * r, 1.0f, c);
		}
		seg(cx - hw, cy - r, cx + hw, cy - r, 1.0f, c);
		seg(cx - hw, cy + r, cx + hw, cy + r, 1.0f, c);
	} else {
		circ(cx, cy, 6.5f, c);
	}
	put_text(FONT_SMALL, cx, cy - font_line_px(FONT_SMALL) * 0.5f - 0.5f, label, FONT_CENTER, fade(c, s_fa));
	s_ox = ox, s_oy = oy, s_fa = fa;
}

// ---------------------------------------------------------------- the drawings

// Camera: an L-shaped corridor seen from above with James walking it. Original: two fixed cameras
// frame him as he comes towards them and the shot cuts at the corner. Behind: one camera trails him.
static void camera(int v, float t)
{
	const float L1 = 66.0f, L2 = 118.0f;
	float k = fmodf(t, 7.2f), s = (k / 5.6f < 1.0f ? k / 5.6f : 1.0f) * (L1 + L2);
	float jx, jy, ja;
	if (s <= L1)
		jx = 34, jy = 94 - s, ja = 0.0f;
	else
		jx = 34 + (s - L1), jy = 28, ja = PI * 0.5f;
	seg(18, 104, 18, 12, 1, FIGC_RULE), seg(18, 12.5f, 170, 12.5f, 1, FIGC_RULE);
	seg(50, 104, 50, 44, 1, FIGC_RULE), seg(50, 44.5f, 170, 44.5f, 1, FIGC_RULE);
	if (v == 0) {
		const float cx[2] = { 44, 164 }, cy[2] = { 18, 36 };
		int on = s < 56.0f ? 0 : 1;
		for (int i = 0; i < 2; i++) {
			if (i == on)
				cone(cx[i], cy[i], jx, jy, 0.36f, 16, 0.12f);
			cam(cx[i], cy[i], aim(cx[i], cy[i], jx, jy), i == on ? FIGC_WHITE : FIGC_DIM);
		}
	} else {
		float b = s - 30.0f, cx, cy;
		if (b >= L1)
			cx = 34 + (b - L1), cy = 28;
		else
			cx = 34, cy = 94 - b > 100 ? 100 : 94 - b;
		cone(cx, cy, jx, jy, 0.36f, 18, 0.12f);
		cam(cx, cy, aim(cx, cy, jx, jy), FIGC_WHITE);
	}
	james(jx, jy, ja, 6);
}

// Movement: the same pushes of the left stick (right, then up) with the camera at the bottom.
// Rotational turns James on the spot, then walks him the way he faces; Directional sends him
// right, then up the screen.
static void movement(int v, float t)
{
	const float dt = 1.0f / 60.0f;
	float end = fmodf(t, 6.4f), x = 74, y = 60, a = 0.0f;
	float trail[2][64];
	int nt = 0, step = 0;
	for (float q = 0.0f; q <= end; q += dt, step++) {
		int ix = q >= 0.6f && q < 1.6f, iy = q >= 1.9f && q < 3.5f;
		if (v == 1 && (ix || iy)) {
			float want = atan2f((float)ix, (float)iy), d = fmodf(want - a + PI * 3.0f, PI * 2.0f) - PI;
			float turn = 8.0f * dt;
			a += d > turn ? turn : d < -turn ? -turn : d;
			if (fabsf(d) < 0.6f)
				x += dirx(a) * 26 * dt, y += diry(a) * 26 * dt;
		} else if (v == 0) {
			a += ix * 1.6f * dt;
			if (iy)
				x += dirx(a) * 26 * dt, y += diry(a) * 26 * dt;
		}
		if (step % 6 == 0 && nt < 64)
			trail[0][nt] = x, trail[1][nt++] = y;
	}
	int ix = end >= 0.6f && end < 1.6f, iy = end >= 1.9f && end < 3.5f;
	tri(74, 98, 40, 8, 108, 8, 0xf0ece60a);
	cam(74, 98, 0.0f, FIGC_GREY);
	for (int i = 0; i < nt; i++)
		box(trail[0][i] - 0.8f, trail[1][i] - 0.8f, trail[0][i] + 0.8f, trail[1][i] + 0.8f, FIGC_LABEL);
	circ(150, 80, 12, FIGC_GREY);
	disc(150 + ix * 6.0f, 80 - iy * 6.0f, 5, FIGC_GREY);
	if (ix || iy)
		head(150 + ix * 18.0f, 80 - iy * 18.0f, ix, -iy, 3.0f, FIGC_RED);
	james(x, y, a, 6);
}

void fig_draw(int fig, int value, float x, float y, float t, bool lit)
{
	if (s_measure || fig == FIG_NONE)
		return;
	s_ox = x, s_oy = y, s_fa = lit ? 1.0f : 0.34f;
	switch (fig) {
	case FIG_CAMERA: camera(value, t); break;
	case FIG_MOVEMENT: movement(value, t); break;
	}
	s_ox = s_oy = 0.0f, s_fa = 1.0f;
}
