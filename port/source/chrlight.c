#include "chrlight.h"
#include "chr.h"
#include "textcache.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// PC references (Director's Cut): light list 0xaac8f8 (12 x 0x98, PS2 LightWork.lights), setters
// 0x50cfa0 parallel, 0x50cff0 point, 0x50d0a0 fake point, 0x50d150 fake spot, 0x50d310 spot,
// scene setup 0x508a90, per-character fakes 0x5091c0, influence 0x50c3d0, extras 0x50ce10,
// constants 0x4fe4a0 (c47..c58 parallels, c63..c72 points, c73..c88 spots), material 0x501190
// (c43 diffuse, c44 ambient), ambient 0x50d950, shader 0x8a2ed8.
//
// What the port leaves out: per-primitive material colours (90% of the PC's character materials
// are diffuse 0.7 / ambient 0.3, which the port uses for all), the reflection light and the shadow
// lights, and event lights.

#define NSLOT 12
#define CL_PAR 3                     // at most three parallels
#define CL_EXTRA 4                   // then points and spots, the flashlight in the last

enum { K_NONE, K_PARALLEL, K_POINT, K_SPOT };
enum { F_NONE, F_POINT, F_SPOT };

typedef struct {
	int kind, fake;
	float pos[3], dir[3], col[3];
	float start, end;                // falloff
	float f_a, f_b, f_ra, f_rb;      // UpdateFParam: linear in d and in 1/d
	float s_a, s_b;                  // spread
	float cone;                      // fake spot: cos of the edge
} Slot;

static struct {
	GfxLights lights;                // the character's, as chrlight_at set them
	Slot s[NSLOT];
	u8 pt_first, pt_count, pt_on;    // the record's point lights' slots, and how many are on
	Slot fl;                         // the flashlight as a character spot (dark rooms)
	bool active, james_light;
	Mat4 view;
	float amb[3], bright;
	ChrFlash flash;
	char status[96];
} L;

static void falloff(Slot* s, float start, float end)
{
	// 0x50cff0: f_a / f_b fall linearly from 1 at start to 0 at end, f_ra / f_rb in 1/d
	s->start = start, s->end = end;
	float k = (start - end) != 0.0f ? 1.0f / (start - end) : 0.0f;
	s->f_a = k, s->f_b = -(k * end);
	s->f_rb = k * start, s->f_ra = -(k * start * end);
}

static const SceneLights* s_scene;
static bool s_scene_dark;
void chrlight_scene(const SceneLights* l, bool dark) { s_scene = l, s_scene_dark = dark; }

static float clamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }

static float intensity(const float* c) { return fabsf(0.3f * c[0] + 0.6f * c[1] + 0.1f * c[2]); }

void chrlight_load(const char* pack_dir, const char* map, const char* variant)
{
	memset(L.s, 0, sizeof L.s);
	L.pt_first = L.pt_count = 0, L.pt_on = NSLOT;
	char path[160];
	snprintf(path, sizeof path, "%s/chrlight.txt", pack_dir);
	const char* text = text_cached(path);   // read once: this runs on every tile change
	if (!text)
		return;
	static char line[4096], best[4096];
	best[0] = 0;
	size_t maplen = strlen(map);
	while (text_next_line(&text, line, sizeof line)) {
		char name[16], var[16];
		if (line[0] == '#' || strncmp(line, map, maplen) || line[maplen] != ' ' ||
		    sscanf(line, "%15s %15s", name, var) != 2 || strcmp(name, map))
			continue;
		if (!strcmp(var, variant)) {
			strcpy(best, line);
			break;
		}
		if (!strcmp(var, "-"))
			strcpy(best, line);
	}
	if (!best[0])
		return;
	char* p = best;
	for (int i = 0; i < 3; i++) {           // skip name, variant, glb
		while (*p && *p != ' ') p++;
		while (*p == ' ') p++;
	}
	float v[512];
	int n = 0;
	while (n < 512) {
		char* e;
		v[n] = strtof(p, &e);
		if (e == p)
			break;
		p = e;
		n++;
	}
	if (n < 22)
		return;
	const float* q = v;
	for (int i = 1; i <= 3; i++, q += 6) {  // 0x50cfa0
		Slot* s = &L.s[i];
		if (q[3] == 0.0f && q[4] == 0.0f && q[5] == 0.0f)
			continue;
		s->kind = K_PARALLEL;
		memcpy(s->dir, q, 3 * sizeof(float));
		memcpy(s->col, q + 3, 3 * sizeof(float));
	}
	int ns = (int)q[0], np = (int)q[1], nfp = (int)q[2], nfs = (int)q[3];
	q += 4;
	int at = 5, fake_at = 2;
	for (int i = 0; i < ns && q + 14 <= v + n; i++, q += 14) {   // 0x50d310, from index 5
		if (at >= NSLOT)
			break;
		Slot* s = &L.s[at++];
		s->kind = K_SPOT;
		memcpy(s->pos, q, 3 * sizeof(float));
		memcpy(s->dir, q + 3, 3 * sizeof(float));
		memcpy(s->col, q + 6, 3 * sizeof(float));
		const float* sv = q + 10;
		falloff(s, sv[2], sv[3]);
		s->s_a = 1.0f, s->s_b = sv[0] * -0.8f;
	}
	L.pt_first = (u8)at, L.pt_count = (u8)np;
	for (int i = 0; i < np + nfp && q + 9 <= v + n; i++, q += 9) {
		bool fake = i >= np;
		int idx = fake ? fake_at++ : at++;           // fake points overwrite from index 2 (0x508f8d)
		if (idx >= NSLOT)
			continue;
		Slot* s = &L.s[idx];
		memset(s, 0, sizeof *s);
		s->kind = fake ? K_PARALLEL : K_POINT;
		s->fake = fake ? F_POINT : F_NONE;
		memcpy(s->pos, q, 3 * sizeof(float));
		memcpy(s->col, q + 3, 3 * sizeof(float));
		falloff(s, q[7], q[8]);
	}
	for (int i = 0; i < nfs && q + 12 <= v + n; i++, q += 12) {   // 0x50d150, after the fake points
		int idx = fake_at++;
		if (idx >= NSLOT)
			continue;
		Slot* s = &L.s[idx];
		memset(s, 0, sizeof *s);
		s->kind = K_PARALLEL;
		s->fake = F_SPOT;
		memcpy(s->pos, q, 3 * sizeof(float));
		memcpy(s->dir, q + 3, 3 * sizeof(float));
		memcpy(s->col, q + 6, 3 * sizeof(float));
		falloff(s, q[10], q[11]);
		float c = q[9];
		float k = (1.0f - c) != 0.0f ? 1.0f / (1.0f - c) : 0.0f;
		s->s_a = k, s->s_b = -(k * c);
	}
}

void chrlight_points(int n) { L.pt_on = (u8)n; }

// 0x47adf0: the stage's parallel lights in place of the record's 1 and 2 (light slots 2 and 3)
static const StageLights* s_stage_lights;
void chrlight_stage(const StageLights* l) { s_stage_lights = l; }

static bool point_off(int slot)
{
	return slot >= L.pt_first + L.pt_on && slot < L.pt_first + L.pt_count;
}

void chrlight_begin(const Mat4* view, const float ambient[3], float level, float bright, const ChrFlash* fl)
{
	L.active = true;
	L.view = *view;
	L.bright = bright;
	float lv = level > 1.0f ? 1.0f : level;
	for (int i = 0; i < 3; i++)        // 0x50d950 x material ambient 0.3 (0x501190)
		L.amb[i] = (2.1f * ambient[i] + 0.3f * lv) * 0.3f * bright;
	L.flash = *fl;
	if (fl->on) {
		Slot* s = &L.fl;
		s->kind = K_SPOT;
		memcpy(s->pos, fl->pos, sizeof s->pos);
		memcpy(s->dir, fl->dir, sizeof s->dir);
		s->col[0] = s->col[1] = s->col[2] = 7.0f;    // SpotCol0, saturates after x0.7
		if (s->start != fl->start || s->end != fl->end) {
			falloff(s, fl->start, fl->end);
			s->s_a = 1.0f / (1.0f - cosf(fl->cone));
			s->s_b = -cosf(fl->cone) * s->s_a;
		}
	}
}

#define DIFFUSE 0.7f                 // the usual character material (c43)

static void add_parallel(const float* dir, const float* col)
{
	GfxLight* g = &L.lights.light[L.lights.n++];
	memset(g, 0, sizeof *g);
	// the light travels along dir; the renderer takes the direction towards it
	Vec4 d = mat4_apply(&L.view, vec4(-dir[0], -dir[1], -dir[2], 0.0f));
	for (int i = 0; i < 3; i++)
		g->pos[i] = d.c[i], g->col[i] = col[i] * L.bright * DIFFUSE;
}

static void add_extra(const Slot* s)
{
	GfxLight* g = &L.lights.light[L.lights.n++];
	memset(g, 0, sizeof *g);
	Vec4 p = mat4_apply(&L.view, vec4(s->pos[0], s->pos[1], s->pos[2], 1.0f));
	g->point = true;
	// 0x8a2ed8 sums the lights unclamped; the flashlight keeps the ceiling of 2 it has always been
	// drawn with here
	float cap = s == &L.fl ? 2.0f : 1e9f;
	for (int i = 0; i < 3; i++)
		g->pos[i] = p.c[i], g->col[i] = fminf(s->col[i] * L.bright * DIFFUSE, cap);
	g->fall = GFX_FALL_INVERSE, g->fa = s->f_ra, g->fb = s->f_rb;
	if (s->kind == K_SPOT) {
		Vec4 d = mat4_apply(&L.view, vec4(s->dir[0], s->dir[1], s->dir[2], 0.0f));
		g->spot = GFX_SPOT_LINEAR, g->sa = s->s_a, g->sb = s->s_b;
		for (int i = 0; i < 3; i++)
			g->dir[i] = d.c[i];
	}
}

static void norm(float* v)
{
	float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (l > 0.0f)
		v[0] /= l, v[1] /= l, v[2] /= l;
}

// 0x5091c0: a fake light becomes a parallel light from its position towards the character
static bool fake_light(const Slot* s, const float* c, float* dir, float* col)
{
	float d[3] = { c[0] - s->pos[0], c[1] - s->pos[1], c[2] - s->pos[2] };
	float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	float k = clamp01(dist * s->f_a + s->f_b);
	bool vertical_dropped = false;
	memcpy(dir, d, sizeof d);
	if (s->fake == F_SPOT) {
		// the PC flattens the direction onto the dominant horizontal plane
		if (d[1] * d[1] <= d[0] * d[0] || d[1] * d[1] <= d[2] * d[2]) {
			dir[1] = 0.0f;
		} else {
			dir[2] = 0.0f;
			vertical_dropped = true;
		}
		norm(dir);
		float sd[3] = { s->dir[0], vertical_dropped ? s->dir[1] : 0.0f, vertical_dropped ? 0.0f : s->dir[2] };
		norm(sd);
		k *= clamp01((sd[0] * dir[0] + sd[1] * dir[1] + sd[2] * dir[2]) * s->s_a + s->s_b);
	} else {
		norm(dir);
	}
	if (k < 1e-5f)
		return false;
	col[0] = s->col[0] * k, col[1] = s->col[1] * k, col[2] = s->col[2] * k;
	return true;
}

typedef struct { Slot* s; float influence; } Pick;

static int by_influence(const void* a, const void* b)
{
	float x = ((const Pick*)a)->influence, y = ((const Pick*)b)->influence;
	return x < y ? 1 : x > y ? -1 : 0;
}

// A gunshot on the characters. With James' lamp lit the PC adds 7 x the shot's light (0x509f60 less its 0.075)
// to the lamp's colour on them (0x5083f0, 0x508690), which is at its ceiling here already; James himself gets a
// parallel light of that colour against the lamp's direction (0x508060, light 1), with the lamp or without.
// Port's own: the others get the same parallel light, along his facing, when no lamp lights them.
static float s_shot, s_shot_dir[3];

void chrlight_shot(float light, const float facing[3])
{
	s_shot = light;
	memcpy(s_shot_dir, facing, sizeof s_shot_dir);
}

void chrlight_at(const float pos[3], bool james)
{
	if (!L.active)
		return;
	// parallels (UpdateParallels, at most three here): record lights 1..3 and the fakes
	float pdir[CL_PAR][3], pcol[CL_PAR][3];
	int g = 0;
	for (int i = 1; i < NSLOT && g < CL_PAR; i++) {
		Slot* s = &L.s[i];
		if (s_stage_lights && (i == 2 || i == 3) && s_stage_lights->set[i - 1]) {
			memcpy(pdir[g], s_stage_lights->dir[i - 1], sizeof pdir[g]);
			memcpy(pcol[g], s_stage_lights->col[i - 1], sizeof pcol[g]);
			g++;
			continue;
		}
		if (s->kind != K_PARALLEL)
			continue;
		if (s->fake) {
			if (fake_light(s, pos, pdir[g], pcol[g]))
				g++;
		} else {
			memcpy(pdir[g], s->dir, sizeof pdir[g]);
			memcpy(pcol[g], s->col, sizeof pcol[g]);
			g++;
		}
	}
	const SceneLights* sc = s_scene;
	bool lamp = L.flash.on && (!james || L.flash.room);
	bool own = james && L.flash.on && !L.flash.room && !(sc && sc->spot && sc->on_james);
	if (own && g < CL_PAR) {
		// 0x508060: James and what he holds get his lamp as a parallel light against its aim, 0.075 of its
		// colour (0x6c0754) and 7 x a shot's; a scene's spot stands in for the lamp (0x47e100)
		for (int k = 0; k < 3; k++) {
			pdir[g][k] = sc && sc->spot ? -sc->sdir[k] : -L.flash.dir[k];
			pcol[g][k] = (sc && sc->spot ? sc->scol[k] : 7.0f) * 0.075f + 7.0f * s_shot;
		}
		g++;
	} else if (s_shot > 0.001f && g < CL_PAR && (james || !lamp)) {   // 0x63cfd0
		float sg = james ? -1.0f : 1.0f;
		pdir[g][0] = sg * s_shot_dir[0], pdir[g][1] = sg * s_shot_dir[1], pdir[g][2] = sg * s_shot_dir[2];
		pcol[g][0] = pcol[g][1] = pcol[g][2] = 7.0f * s_shot;
		g++;
	}
	// points and spots by influence (0x50c3d0 with the character radius 800, 0x50ce10)
	Pick pick[NSLOT + 3];
	Slot spt[3];
	int n = 0;
	if (s_stage_lights && s_stage_lights->pt0_set && L.pt_count)
		memcpy(L.s[L.pt_first].col, s_stage_lights->pt0, sizeof L.s[L.pt_first].col);
	for (int i = 0; i < NSLOT; i++) {
		Slot* s = &L.s[i];
		if ((s->kind != K_POINT && s->kind != K_SPOT) || point_off(i) ||
		    (s_stage_lights && s_stage_lights->points == 0 && s->kind == K_POINT))
			continue;
		float d[3] = { pos[0] - s->pos[0], pos[1] - s->pos[1], pos[2] - s->pos[2] };
		float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		float f = clamp01((dist - 800.0f) * s->f_a + s->f_b);
		pick[n].s = s;
		pick[n].influence = f * intensity(s->col);
		n++;
	}
	for (int i = 0; sc && i < sc->n; i++) {       // 0x508a90's last loop: the scene's points after the room's
		Slot* s = &spt[i];
		memset(s, 0, sizeof *s);
		s->kind = K_POINT;
		memcpy(s->pos, sc->pt[i].pos, sizeof s->pos);
		memcpy(s->col, sc->pt[i].col, sizeof s->col);
		falloff(s, sc->pt[i].start, sc->pt[i].end);
		float d[3] = { pos[0] - s->pos[0], pos[1] - s->pos[1], pos[2] - s->pos[2] };
		float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		pick[n].s = s;
		pick[n++].influence = clamp01((dist - 800.0f) * s->f_a + s->f_b) * intensity(s->col);
	}
	qsort(pick, n, sizeof pick[0], by_influence);
	bool fl = lamp;                               // a room's spot lights James (0x508060)
	Slot* fs = &L.fl;
	Slot ss;
	if (sc && sc->spot) {                         // 0x5083f0, 0x508690; James in the dark without his lamp
		fl = !james || (s_scene_dark && !own);
		memset(&ss, 0, sizeof ss);
		ss.kind = K_SPOT;
		memcpy(ss.pos, sc->spos, sizeof ss.pos);
		memcpy(ss.dir, sc->sdir, sizeof ss.dir);
		memcpy(ss.col, sc->scol, sizeof ss.col);
		falloff(&ss, sc->sstart, sc->send);
		ss.s_a = 1.0f, ss.s_b = sc->scos * -0.8f;    // 0x50d310
		fs = &ss;
	}
	int room = CL_EXTRA - (fl ? 1 : 0);
	Slot* ex[CL_EXTRA];
	int e = 0;
	for (int i = 0; i < n && e < room; i++)
		if (pick[i].influence > 0.0f)
			ex[e++] = pick[i].s;
	L.lights.n = 0;
	memcpy(L.lights.ambient, L.amb, sizeof L.amb);
	for (int i = 0; i < g; i++)
		add_parallel(pdir[i], pcol[i]);
	for (int i = 0; i < e; i++)
		add_extra(ex[i]);
	if (fl)
		add_extra(fs);
	gfx_lights(&L.lights);
	snprintf(L.status, sizeof L.status, "chr lights %d par %d extra amb %.2f %.2f %.2f", g, L.lights.n - g,
	         L.amb[0], L.amb[1], L.amb[2]);
}

// Port only, no PC counterpart (port/STATUS.md section 3): one more point light for the character
// chrlight_at set up last, in the next free light. Pyramid Head behind the bars gets a red one
// behind him (enemy.c red_bars_glow).
void chrlight_add_point(const float pos[3], const float col[3], float start, float end)
{
	if (!L.active || L.lights.n >= GFX_LIGHTS)
		return;
	Slot rim = { .kind = K_POINT };
	falloff(&rim, start, end);
	memcpy(rim.pos, pos, sizeof rim.pos);
	memcpy(rim.col, col, sizeof rim.col);
	add_extra(&rim);
	gfx_lights(&L.lights);
}

void chrlight_ambient_scale(float k)
{
	if (!L.active)
		return;
	for (int i = 0; i < 3; i++)
		L.lights.ambient[i] = L.amb[i] * k;
	gfx_lights(&L.lights);
}

void chrlight_end(void) { L.active = false; }

bool chrlight_lit(const float pos[3])
{
	// 0x50c3d0: the falloff past the model's radius times the light's intensity (field 2 of the pick,
	// which 0x50bda0 sorts by and 0x507f00 keeps); 0x507e00 wants it over 0x8a2b60 (0.1)
	float best = 0.0f;
	for (int i = 0; i < NSLOT; i++) {
		const Slot* s = &L.s[i];
		if ((s->kind != K_POINT && s->kind != K_SPOT) || point_off(i))
			continue;
		float d[3] = { pos[0] - s->pos[0], pos[1] - s->pos[1], pos[2] - s->pos[2] };
		float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		float f = clamp01((dist - 800.0f) * s->f_a + s->f_b) * intensity(s->col);
		best = f > best ? f : best;
	}
	return best - 0.1f > 0.0f;
}

const char* chrlight_status(void) { return L.status[0] ? L.status : "chr lights -"; }
