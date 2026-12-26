// The GL programs: written in Cg from what a draw's state asks for (Key) and compiled by the console's
// own shader compiler, once: the results are kept on the card.
#include "gfx_int.h"
#include "../perf.h"
#include <vitashark.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define CACHE DATA_DIR "/shader_cache"

// ---------------------------------------------------------------- compiling

static u64 fnv64(const char* s)
{
	u64 h = 0xcbf29ce484222325ull;
	for (; *s; s++)
		h = (h ^ (u8)*s) * 0x100000001b3ull;
	return h;
}

static void cache_path(char* path, size_t n, u64 hash) { snprintf(path, n, CACHE "/%016llx.gxp", (unsigned long long)hash); }

static GLuint cached(GLenum type, u64 hash)
{
	char path[96];
	cache_path(path, sizeof path, hash);
	FILE* f = fopen(path, "rb");
	if (!f)
		return 0;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	void* d = n > 0 ? malloc(n) : NULL;
	GLuint sh = 0;
	if (d && fread(d, 1, n, f) == (size_t)n) {
		sh = glCreateShader(type);
		vglShaderGxpBinary(1, &sh, d, (GLsizei)n);
	}
	fclose(f);
	free(d);
	return sh;
}

// Through vitaShaRK, handing vitaGL the finished program: vitaGL's own glCompileShader fails on every
// source here, while the same compiler called directly builds them. Types are written out in the
// sources, so the compiler's own cut of float to half (fastprecision) stays off.
static GLuint compile(GLenum type, const char* s)
{
	bool frag = type != GL_VERTEX_SHADER;
	u64 hash = fnv64(s) ^ (frag ? 0x46 : 0x56) ^ 0x4000000000000ull;   // the last: bumped with the options below
	GLuint sh = cached(type, hash);
	if (sh)
		return sh;
	uint32_t size = (uint32_t)strlen(s);    // in: the source's length; out: the program's size
	SceGxmProgram* gxp = shark_compile_shader_extended(s, &size, frag ? SHARK_FRAGMENT_SHADER : SHARK_VERTEX_SHADER,
	                                                   SHARK_OPT_FAST, 1, 0, 1);
	if (!gxp) {
		const SceShaccCgCompileOutput* out = shark_get_internal_compile_output();
		sys_log("shader compile failed:");
		for (int i = 0; out && i < out->diagnosticCount; i++) {
			const SceShaccCgDiagnosticMessage* m = &out->diagnostics[i];
			sys_log("  line %u:%u: %s", m->location ? (unsigned)m->location->lineNumber : 0,
			        m->location ? (unsigned)m->location->columnNumber : 0, m->message ? m->message : "");
		}
		sys_log("%s", s);
		shark_clear_output();
		return 0;
	}
	sh = glCreateShader(type);
	vglShaderGxpBinary(1, &sh, gxp, (GLsizei)size);    // copies the program
	char path[96];
	cache_path(path, sizeof path, hash);
	FILE* f = fopen(path, "wb");
	if (f) {
		fwrite(gxp, 1, size, f);
		fclose(f);
	}
	shark_clear_output();
	return sh;
}

// vitaGL's glLinkProgram reads the compiled programs without checking them
static GLuint link(GLuint vs, GLuint fs, const char* const* inputs, int n)
{
	if (!vs || !fs)
		return 0;
	GLuint p = glCreateProgram();
	glAttachShader(p, vs);
	glAttachShader(p, fs);
	for (int i = 0; i < n; i++)
		glBindAttribLocation(p, i, inputs[i]);
	glLinkProgram(p);
	return p;
}

GLuint effect_program(const char* fragment, const char* what)
{
	static const char VS[] =
		"void main(float2 pos, float2 uv, out float4 gl_Position : POSITION, out float2 o_uv : TEXCOORD0)\n"
		"{ gl_Position = float4(pos, 0.0, 1.0); o_uv = uv; }\n";
	static const char* const IN[] = { "pos", "uv" };
	static GLuint vs;
	if (!vs)
		vs = compile(GL_VERTEX_SHADER, VS);
	GLuint p = link(vs, compile(GL_FRAGMENT_SHADER, fragment), IN, 2);
	if (!p) {
		sys_log("the %s program was not built", what);
		return 0;
	}
	glUseProgram(p);
	glUniform1i(glGetUniformLocation(p, "tex"), 0);
	return p;
}

// ---------------------------------------------------------------- the vertex programs

enum { IN_POS, IN_UV, IN_COLOUR, IN_NORMAL, SKIN_BONE = 2, SKIN_WEIGHT, SKIN_NORMAL, SPRITE_MASK = 2, SPRITE_COLOUR };
static const Input WORLD_IN[] = {
	{ 0, 3, GL_FLOAT, false }, { 12, 2, GL_FLOAT, false }, { 20, 4, GL_UNSIGNED_BYTE, true }, { 24, 4, GL_BYTE, false } };
static const Input SKIN_IN[] = {
	{ 0, 3, GL_FLOAT, false }, { 12, 2, GL_FLOAT, false }, { 20, 4, GL_UNSIGNED_BYTE, false },
	{ 24, 4, GL_UNSIGNED_BYTE, true }, { 28, 4, GL_BYTE, false } };
static const Input SPRITE_IN[] = {
	{ 0, 3, GL_FLOAT, false }, { 12, 2, GL_FLOAT, false }, { 20, 2, GL_FLOAT, false }, { 28, 4, GL_UNSIGNED_BYTE, true } };
static const Input COLOUR_IN[] = { { 0, 3, GL_FLOAT, false }, { 0, 0, 0, false }, { 12, 4, GL_UNSIGNED_BYTE, true } };
const Layout gfx_layouts[] = {
	[GFX_WORLD] = { WORLD_IN, 4, sizeof(GfxVert) }, [GFX_FLAT] = { WORLD_IN, 4, sizeof(GfxVert) },
	[GFX_SKIN] = { SKIN_IN, 5, sizeof(GfxSkinVert) }, [GFX_SPRITE] = { SPRITE_IN, 4, sizeof(GfxSpriteVert) },
	[GFX_COLOUR] = { COLOUR_IN, 3, sizeof(GfxColourVert) }, [GFX_SHAPE] = { COLOUR_IN, 1, 3 * sizeof(float) },
};

typedef struct { char s[8192]; int n; } Src;
#define ADD(src, ...) ((src)->n += snprintf((src)->s + (src)->n, sizeof (src)->s - (src)->n, __VA_ARGS__))

// What the fragment program reads, from its key
typedef struct { bool tex, vertex, light, fog, sprite; } Needs;

static Needs needs(Key k)
{
	Needs n = { 0 };
	n.tex = k.rgb == GFX_RGB_TEX || k.rgb == GFX_RGB_TEX_COLOUR || k.rgb == GFX_RGB_TEX_VERTEX || k.rgb == GFX_RGB_TEX_LIT ||
	        k.rgb == GFX_RGB_TEX_BEAM || k.alpha == GFX_A_TEX || k.alpha == GFX_A_TEX_COLOUR || k.alpha == GFX_A_TEX_VERTEX;
	n.vertex = k.rgb == GFX_RGB_VERTEX || k.rgb == GFX_RGB_TEX_VERTEX || k.rgb == GFX_RGB_BEAM || k.rgb == GFX_RGB_TEX_BEAM ||
	           k.alpha == GFX_A_VERTEX || k.alpha == GFX_A_TEX_VERTEX;
	n.light = k.nlights != 0;
	n.fog = k.fog != 0;
	n.sprite = k.program == GFX_SPRITE;
	return n;
}

// The matrices come as what they hold: the projection's six numbers (P: x, y, z and w's factors, then
// what is added to them, gfx_projection) and the modelview's three rows. The distances the fragment
// program works with are in thousands of units: a half float ends at 65504.
#define KILO "0.0009765625"

static u32 vertex_source(Src* o, Key k)
{
	Needs n = needs(k);
	bool skin = k.program == GFX_SKIN, lit_colour = k.program == GFX_WORLD && n.vertex;
	bool normal = n.light || lit_colour;
	u32 in = 1u << IN_POS;
	o->n = 0;
	ADD(o, "void main(float3 v0, ");
	if (n.tex)
		in |= 1u << IN_UV, ADD(o, "float2 v1, ");
	if (skin)
		in |= 1u << SKIN_BONE | 1u << SKIN_WEIGHT, ADD(o, "float4 v2, float4 v3, ");
	if (skin && normal)
		in |= 1u << SKIN_NORMAL, ADD(o, "float4 v4, ");
	if (n.sprite)
		in |= 1u << SPRITE_MASK, ADD(o, "float2 v2, ");
	if (n.sprite && n.vertex)
		in |= 1u << SPRITE_COLOUR, ADD(o, "float4 v3, ");
	if (!skin && !n.sprite && n.vertex)
		in |= 1u << IN_COLOUR, ADD(o, "float4 v2, ");
	if (!skin && normal)
		in |= 1u << IN_NORMAL, ADD(o, "float4 v3, ");
	ADD(o, "uniform float4 P[2], uniform float4 M[3], ");
	if (lit_colour)
		ADD(o, "uniform float4 W[10], ");
	if (skin)
		ADD(o, "uniform float4 B[%d], ", GFX_BONES * 3);
	ADD(o, "\nout float4 gl_Position : POSITION");
	if (n.vertex)
		ADD(o, ", out float4 o_col : COLOR");
	if (n.tex)
		ADD(o, ", out float2 o_uv : TEXCOORD0");
	if (n.sprite)
		ADD(o, ", out float2 o_mask : TEXCOORD1");
	if (n.light)
		ADD(o, ", out float3 o_pos : TEXCOORD2, out float3 o_nrm : TEXCOORD3");
	if (n.fog)
		ADD(o, ", out float o_dist : TEXCOORD4");
	ADD(o, ")\n{\n");
	if (skin) {
		ADD(o, "float4 m = float4(v0, 1.0);\nfloat3 pos = float3(0.0);\n%s"
		       "for (int k = 0; k < 4; k++) {\n"
		       "  int i = (int)v2[k];\n"
		       "  pos += v3[k] * float3(dot(B[i], m), dot(B[i + 1], m), dot(B[i + 2], m));\n%s}\n",
		    normal ? "float3 n = float3(0.0);\n" : "",
		    normal ? "  n += v3[k] * float3(dot(B[i].xyz, v4.xyz), dot(B[i + 1].xyz, v4.xyz), dot(B[i + 2].xyz, v4.xyz));\n" : "");
		ADD(o, "float4 p = float4(pos, 1.0);\n");
	} else {
		ADD(o, "float4 p = float4(v0, 1.0);\n");
		if (normal)
			ADD(o, "float3 n = v3.xyz * rsqrt(dot(v3.xyz, v3.xyz));\n");
	}
	ADD(o, "float3 e = float3(dot(M[0], p), dot(M[1], p), dot(M[2], p));\n"
	       "gl_Position = float4(e * P[0].xyz + P[1].xyz, e.z * P[0].w + P[1].w);\n");
	if (n.tex)
		ADD(o, "o_uv = v1;\n");
	if (n.sprite)
		ADD(o, "o_mask = v2;\n");
	if (n.fog)
		ADD(o, "o_dist = (e.z * P[0].w + P[1].w) * " KILO ";\n");
	if (n.light)
		ADD(o, "o_pos = e * " KILO ";\nfloat3 vn = float3(dot(M[0].xyz, n), dot(M[1].xyz, n), dot(M[2].xyz, n));\n"
		       "o_nrm = vn * rsqrt(dot(vn, vn));\n");
	if (lit_colour)
		ADD(o, "float3 l = W[6].xyz + max(dot(W[0].xyz, n), 0.0) * W[3].xyz + max(dot(W[1].xyz, n), 0.0) * W[4].xyz\n"
		       " + max(dot(W[2].xyz, n), 0.0) * W[5].xyz;\n"
		       "o_col = float4(min(W[7].xyz * l + v2.xyz * W[8].xyz + W[9].xyz, float3(1.0)), v2.w);\n");
	else if (n.vertex)
		ADD(o, "o_col = %s;\n", n.sprite ? "v3" : "v2");
	ADD(o, "}\n");
	return in;
}

static GLuint vertex_shader(Key k, u32* in)
{
	static struct { u64 hash; GLuint sh; } made[64];
	static int nmade;
	static Src src;
	*in = vertex_source(&src, k);
	u64 h = fnv64(src.s);
	for (int i = 0; i < nmade; i++)
		if (made[i].hash == h)
			return made[i].sh;
	GLuint sh = compile(GL_VERTEX_SHADER, src.s);
	if (nmade < 64)
		made[nmade].hash = h, made[nmade++].sh = sh;
	return sh;
}

// ---------------------------------------------------------------- the fragment programs

// Colours and what they are multiplied by in half floats, which the SGX works through at twice the rate.
// The light of one lamp over the map keeps full precision for its place: the beam's edge shows it.
static void fragment_lights(Src* o, Key k)
{
	bool beam = k.rgb == GFX_RGB_BEAM || k.rgb == GFX_RGB_TEX_BEAM;
	const char* t = beam && !k.cheap ? "float" : "half";
	ADD(o, k.cheap == 2 ? "%s3 N = o_nrm;\nhalf3 sum = %s;\n" : "%s3 N = normalize(o_nrm);\nhalf3 sum = %s;\n", t, beam ? "half3(0.0)" : "ambient.xyz");
	for (int i = 0; i < k.nlights; i++) {
		int f = (int)(k.lights >> (5 * i) & 31), fall = f >> 1 & 3, spot = f >> 3 & 3, b = i * 4;
		ADD(o, "{\n%s4 l0 = L[%d], l1 = L[%d];\n", t, b, b + 1);
		if (f & 1)
			ADD(o, "%s3 V = L[%d].xyz - o_pos;\n%s d = length(V);\n%s3 T = V / d;\n", t, b, t, t);
		else
			ADD(o, "%s3 T = l0.xyz;\n", t);
		ADD(o, "%s a = max(dot(T, N), 0.0);\n", t);
		if (fall)
			ADD(o, "a *= saturate(l0.w %s d + l1.w);\n", fall == GFX_FALL_LINEAR ? "*" : "/");
		if (spot)
			ADD(o, "%s4 l2 = L[%d], l3 = L[%d];\n%s x = -dot(T, l2.xyz);\n", t, b + 2, b + 3, t);
		if (spot == GFX_SPOT_LINEAR)
			ADD(o, "a *= saturate(x * l3.x + l3.y);\n");
		else if (spot == GFX_SPOT_SMOOTH)
			ADD(o, "x = saturate(x * l3.x + l3.y);\na *= x * x * (3.0 - 2.0 * x);\n");
		else if (spot == GFX_SPOT_COOKIE && k.cheap == 2)
			ADD(o, "x = max(x, 0.01);\na *= saturate(1.0 + l3.x - l3.x / (x * x));\n");
		else if (spot == GFX_SPOT_COOKIE)
			// The PC's cookie runs straight into zero (0x5b6360), which leaves a line around the beam in the
			// black rooms (reported from play, and again with a tenth of it eased). The port's own: it eases out from the middle on.
			ADD(o, "x = max(x, 0.01);\nx = saturate(1.0 + l3.x - l3.x / (x * x));\na *= x * x * 1.3 / (x + 0.3);\n");
		ADD(o, "sum += l1.xyz * a;\n}\n");
	}
	ADD(o, "sum = min(sum, half3(1.0));\n");
}

static const char* fragment_source(Key k)
{
	static Src src;
	Src* o = &src;
	Needs n = needs(k);
	o->n = 0;
	ADD(o, "half4 main(");
	if (n.vertex)
		ADD(o, "half4 o_col : COLOR, ");
	if (n.tex)
		ADD(o, "float2 o_uv : TEXCOORD0, ");
	if (n.sprite)
		ADD(o, "float2 o_mask : TEXCOORD1, ");
	if (n.light)
		ADD(o, "float3 o_pos : TEXCOORD2, float3 o_nrm : TEXCOORD3, ");
	if (n.fog)
		ADD(o, "float o_dist : TEXCOORD4, ");
	if (n.tex)
		ADD(o, "uniform sampler2D tex, ");
	if (n.light)
		ADD(o, "uniform float4 ambient, uniform float4 L[%d], ", GFX_LIGHTS * 4);
	if (n.fog)
		ADD(o, "uniform float4 fog, uniform float4 fog_colour, ");
	ADD(o, "uniform float4 colour) : COLOR\n{\n");
	if (n.tex)
		ADD(o, "half4 t = tex2D(tex, o_uv);\n");
	// The PC samples one level of its map textures (0x457460): what its alpha test leaves out is the full
	// size's. The smaller levels blend an atlas cell with the next one, so the leaves' quads, clear along
	// their edges at the full size, were seen along nearly all of them a level down: a green line round them.
	if (k.cut_level0 && n.tex)
		ADD(o, "t.a = tex2Dlod(tex, float4(o_uv, 0.0, 0.0)).a;\n");
	if (n.light)
		fragment_lights(o, k);
	else if (k.rgb >= GFX_RGB_LIT)
		ADD(o, "half3 sum = half3(1.0);\n");
	ADD(o, "half4 k = colour;\n");
	static const char* const RGB[] = {
		"k.xyz", "t.xyz", "o_col.xyz", "t.xyz * k.xyz", "t.xyz * o_col.xyz", "sum", "t.xyz * sum",
		"o_col.xyz + sum", "t.xyz * o_col.xyz + saturate(t.xyz * sum * 2.0)" };
	static const char* const ALPHA[] = { "k.a", "t.a", "o_col.a", "t.a * k.a", "t.a * o_col.a" };
	ADD(o, "half4 c;\nc.xyz = saturate((%s)%s);\nc.a = %s;\n", RGB[k.rgb], k.twice ? " * 2.0" : "", ALPHA[k.alpha]);
	if (n.sprite)
		ADD(o, "half2 m = abs(o_mask);\nc.a = c.a * saturate(1.0 - max(m.x, m.y));\n");
	if (k.cut)
		ADD(o, "if (c.a < 0.00196) discard;\n");      // half of an 8-bit step
	if (n.fog)
		ADD(o, "half f = saturate(fog.x %s o_dist);\nhalf3 fc = fog_colour.xyz;\nc.xyz = lerp(fc, c.xyz, f);\n",
		    k.fog == 2 ? "+ fog.y /" : "+ fog.y *");
	ADD(o, "return c;\n}\n");
	return src.s;
}

// ---------------------------------------------------------------- the programs made so far

#define MAX_PROGRAMS 256
static Program s_programs[MAX_PROGRAMS];
static int s_nprograms;
static Program* s_last;

static Program* build(Key k)
{
	if (s_nprograms == MAX_PROGRAMS) {
		static bool said;
		if (!said)
			sys_log("too many programs");
		said = true;
		return NULL;
	}
	Program* p = &s_programs[s_nprograms++];
	memset(p, 0, sizeof *p);
	p->key = k;
	u64 t0 = sys_time();
	GLuint vs = vertex_shader(k, &p->attribs);
	const char* names[8];
	int n = 0;
	static const char* const V[] = { "v0", "v1", "v2", "v3", "v4" };
	for (int i = 0; i < 5; i++)
		if (p->attribs >> i & 1)
			names[n++] = V[i];
	p->prog = link(vs, compile(GL_FRAGMENT_SHADER, fragment_source(k)), names, n);
	if (!p->prog) {
		sys_log("program %llx not built", (unsigned long long)k.bits);
		return p;
	}
	static const struct { const char* name; size_t at; } U[] = {
		{ "P", offsetof(Program, P) }, { "M", offsetof(Program, M) }, { "W", offsetof(Program, W) },
		{ "B", offsetof(Program, B) }, { "colour", offsetof(Program, colour) }, { "fog", offsetof(Program, fog) },
		{ "fog_colour", offsetof(Program, fog_colour) }, { "ambient", offsetof(Program, ambient) }, { "L", offsetof(Program, L) } };
	for (size_t i = 0; i < sizeof U / sizeof *U; i++)
		*(GLint*)((char*)p + U[i].at) = glGetUniformLocation(p->prog, U[i].name);
	glUseProgram(p->prog);
	GLint tex = glGetUniformLocation(p->prog, "tex");
	if (tex != -1)
		glUniform1i(tex, 0);
	u32 took = (u32)(sys_time() - t0);
	perf_compare_skip();                 // this frame's time is the compiler's
	if (took > 4000)
		perf_event("shader", "%llx made in %u ms", (unsigned long long)k.bits, (unsigned)(took / 1000));
	if (sys_diag_log)
		sys_log("program %llx built in %u ms", (unsigned long long)k.bits, (unsigned)(took / 1000));
	return p;
}

Program* program_for(Key k)
{
	if (s_last && s_last->key.bits == k.bits)
		return s_last;
	for (int i = 0; i < s_nprograms; i++)
		if (s_programs[i].key.bits == k.bits)
			return s_last = &s_programs[i];
	return s_last = build(k);
}

// The programs the playthrough's scenes use, made ahead while the title is up so that none is built in the
// middle of play the first time something shows (gfx_program_list.h, from tools/host/suite.py --programs)
static const u64 WARM[] = {
#include "gfx_program_list.h"
	0
};

void gfx_warm(void)
{
	static size_t at;
	while (at < sizeof WARM / sizeof *WARM - 1) {
		Key k = { .bits = WARM[at++] };
		bool have = false;
		for (int i = 0; i < s_nprograms && !have; i++)
			have = s_programs[i].key.bits == k.bits;
		if (have)
			continue;
		build(k);
		state_forget();
		return;
	}
}

void programs_init(void)
{
	sceIoMkdir(CACHE, 0777);
	SceIoStat st;
	if (sceIoGetstat("ur0:data/libshacccg.suprx", &st) < 0)
		sys_log("ur0:data/libshacccg.suprx is missing: no shader can be compiled");
}
