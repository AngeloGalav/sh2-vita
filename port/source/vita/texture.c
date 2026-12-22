#include "texture.h"
#include <vitaGL.h>
#include <psp2/gxm.h>
#include <stdlib.h>
#include <string.h>

struct TexStats tex_stats;

static const u8 BPP[] = { 32, 24, 16, 16, 16, 16, 8, 8, 4, 4, 8 };
static const char* const NAME[] = { "RGBA8", "RGB8", "RGB5A1", "RGB565", "RGBA4", "LA8", "L8", "A8", "ETC1", "DXT1", "DXT5" };

static bool blocks(const Texture* t) { return t->format >= TEX_ETC1; }

static u32 level_bytes(const Texture* t, int level)
{
	return (u32)(t->width >> level) * (t->height >> level) * BPP[t->format] / 8;
}

static u32 chain_bytes(const Texture* t)
{
	u32 n = 0;
	for (int i = 0; i <= t->max_level; i++)
		n += level_bytes(t, i);
	return n;
}

// ---------------------------------------------------------------- to the GPU

// Bilinear within the nearest level, where the game asks for trilinear (tex_blend_levels): half the
// texel reads where two levels blend, for a GPU that is the frame's limit. Options, System, Texture
// Filter. Each texture takes a change when next drawn.
static bool s_trilinear;
static u8 s_filter_gen;

void tex_set_trilinear(bool on)
{
	if (on == s_trilinear)
		return;
	s_trilinear = on;
	s_filter_gen++;
}

static void set_params(Texture* t)
{
	GLint min = t->nearest ? GL_NEAREST : GL_LINEAR;
	if (t->max_level && !t->nearest)
		min = t->blend_levels && s_trilinear ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST;
	GLint wrap = t->repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, t->nearest ? GL_NEAREST : GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, min);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
	t->filter_gen = s_filter_gen;
	t->params_dirty = false;
}

// vitaGL's own (utils/gpu_utils.h, utils/texture_swizzler.h), outside its public header
void* gpu_alloc_mapped_aligned_for_gpu(size_t alignment, size_t size);
typedef void Swizzle(uint8_t* dst, uint8_t* src, uint32_t x, uint32_t y, uint32_t width, uint32_t height,
                     uint32_t stride, uint32_t tile);
Swizzle SwizzleTexData128Bpp, SwizzleTexData64Bpp, SwizzleTexDataETC1;

// The whole chain written here with the CPU, in one block of GPU memory. glCompressedTexImage2D sends
// DXT through the GPU's transfer queue without checking the result and reallocates the block for
// each new level: the textures came out as noise and black, and waiting on the queue stalled the
// game. The swizzle is the one vitaGL itself uses for these formats.
static void send_blocks(Texture* t)
{
	static const struct { Swizzle* swizzle; int format; u32 block; } KIND[] = {
		{ SwizzleTexDataETC1, SCE_GXM_TEXTURE_FORMAT_ETC1_1BGR, 8 },
		{ SwizzleTexData64Bpp, SCE_GXM_TEXTURE_FORMAT_UBC1_1BGR, 8 },
		{ SwizzleTexData128Bpp, SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR, 16 },
	};
	int k = t->format - TEX_ETC1;
	u32 total = chain_bytes(t);
	u8* mem = gpu_alloc_mapped_aligned_for_gpu(16, total);
	if (!mem) {
		sys_log("texture %ux%u %s: no GPU memory for %u bytes", t->width, t->height, NAME[t->format], (unsigned)total);
		return;
	}
	u8 *o = mem, *d = t->pixels;
	for (int i = 0; i <= t->max_level; i++) {
		u32 w = (t->width >> i) / 4, h = (t->height >> i) / 4;
		KIND[k].swizzle(o, d, 0, 0, w, h, w, w < h ? w : h);
		d += w * h * KIND[k].block, o += w * h * KIND[k].block;
	}
	vglSetupTexture(GL_TEXTURE_2D, mem, KIND[k].format, SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY, t->width, t->height,
	                t->max_level + 1);
}

static void send_plain(Texture* t)
{
	static const struct { GLenum format, type; } GL[] = {
		{ GL_RGBA, GL_UNSIGNED_BYTE }, { GL_RGB, GL_UNSIGNED_BYTE }, { GL_RGBA, GL_UNSIGNED_SHORT_5_5_5_1 },
		{ GL_RGB, GL_UNSIGNED_SHORT_5_6_5 }, { GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4 },
		{ GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE }, { GL_LUMINANCE, GL_UNSIGNED_BYTE }, { GL_ALPHA, GL_UNSIGNED_BYTE },
	};
	glTexImage2D(GL_TEXTURE_2D, 0, GL[t->format].format, t->width, t->height, 0, GL[t->format].format, GL[t->format].type,
	             t->pixels);
	if (t->max_level)
		glGenerateMipmap(GL_TEXTURE_2D);
}

static void send(Texture* t)
{
	u64 t0 = sys_time();
	if (blocks(t))
		send_blocks(t);
	else
		send_plain(t);
	GLenum e = glGetError();
	static unsigned failures;
	if (e != GL_NO_ERROR && failures++ < 50)
		sys_log("texture %ux%u %s not sent: GL error 0x%x, vitaGL %u KB free", t->width, t->height, NAME[t->format], e,
		        (unsigned)(vglMemFree(VGL_MEM_ALL) >> 10));
	tex_stats.n++;
	tex_stats.kb += t->bytes >> 10;
	tex_stats.us += sys_time() - t0;
	t->dirty = false;
	if (!t->keep) {
		free(t->pixels);
		t->pixels = NULL;
	}
}

u32 tex_gl(Texture* t)
{
	if (t->dirty && t->pixels) {
		if (!t->gl)
			glGenTextures(1, &t->gl);
		glBindTexture(GL_TEXTURE_2D, t->gl);
		send(t);
		set_params(t);
	} else if (t->params_dirty || t->filter_gen != s_filter_gen) {
		glBindTexture(GL_TEXTURE_2D, t->gl);
		set_params(t);
	}
	return t->gl;
}

// ---------------------------------------------------------------- the game's side

static bool start(Texture* t, int width, int height, TexFormat f, int levels, u32 bytes)
{
	memset(t, 0, sizeof *t);
	t->width = (u16)width, t->height = (u16)height;
	t->format = (u8)f, t->max_level = (u8)levels;
	t->bytes = level_bytes(t, 0);
	t->dirty = true;
	t->pixels = malloc(bytes ? bytes : chain_bytes(t));
	if (!t->pixels)
		sys_log("texture %dx%d %s: no memory (%u KB free)", width, height, NAME[f], (unsigned)(sys_mem_free() >> 10));
	return t->pixels != NULL;
}

bool tex_new(Texture* t, int width, int height, TexFormat f)
{
	if (!start(t, width, height, f, 0, 0))
		return false;
	memset(t->pixels, 0, t->bytes);
	t->keep = true;
	return true;
}

void tex_free(Texture* t)
{
	if (t->gl)
		glDeleteTextures(1, &t->gl);
	free(t->pixels);
	t->gl = 0;
	t->pixels = NULL;
}

void tex_changed(Texture* t) { t->dirty = true; }
void tex_nearest(Texture* t, bool on) { t->params_dirty |= on != t->nearest, t->nearest = on; }
void tex_repeat(Texture* t, bool on) { t->params_dirty |= on != t->repeat, t->repeat = on; }
void tex_blend_levels(Texture* t, bool on) { t->params_dirty |= on != t->blend_levels, t->blend_levels = on; }

// ---------------------------------------------------------------- the pack's files
// A .t3x: a count of sub-pictures (u16) with 12 bytes each, the size as powers of two, the format, the
// smaller levels, then a four-byte head (type 0, a 24-bit size) and the levels. The packer's last
// step (tools/sh2conv/vitatex.py) puts the pixels in rows and marks the format with 0x80; what it
// leaves alone, a few one-colour pictures of 4 bits a channel, is in 8 x 8 tiles.

enum { FILE_ROWS = 0x80, FILE_DXT1 = 0xcc };

static int rows_format(u8 f)
{
	switch (f) {
	case FILE_ROWS | 0: return TEX_RGBA8;
	case FILE_ROWS | 1: return TEX_RGB8;
	case FILE_ROWS | 2: return TEX_RGB5A1;
	case FILE_ROWS | 3: return TEX_RGB565;
	case FILE_ROWS | 4: return TEX_RGBA4;
	case FILE_ROWS | 5: return TEX_LA8;
	case FILE_ROWS | 7: return TEX_L8;
	case FILE_ROWS | 8: return TEX_A8;
	case FILE_ROWS | 12: return TEX_ETC1;
	case FILE_ROWS | 13: return TEX_DXT5;
	case FILE_DXT1: return TEX_DXT1;
	default: return -1;
	}
}

// The tiled ones (format 9: grey and alpha in a byte's halves, 10 and 11: a grey or an alpha a half
// byte), their first level into rows of 8 bits a channel; the tiles are Morton-ordered inside
static void untile(int f, const u8* src, u8* dst, int w, int h)
{
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			u32 i = (u32)((y >> 3) * (w >> 3) + (x >> 3)) * 64 + ((x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 |
			                                                        (x & 4) << 2 | (y & 4) << 3);
			if (f == 9)
				*dst++ = (src[i] >> 4) * 17, *dst++ = (src[i] & 15) * 17;
			else
				*dst++ = (i & 1 ? src[i >> 1] >> 4 : src[i >> 1] & 15) * 17;
		}
}

bool tex_load(Texture* t, const void* file, size_t size)
{
	memset(t, 0, sizeof *t);
	const u8* p = file;
	size_t head = size >= 6 ? 5 + (size_t)(p[0] | p[1] << 8) * 12 : 0;
	if (!head || size < head + 4)
		return false;
	int w = 1 << ((p[2] & 7) + 3), h = 1 << ((p[2] >> 3 & 7) + 3);
	u8 f = p[3], levels = p[4];
	const u8* d = p + head + 4;
	size_t have = size - head - 4;
	if (p[head] != 0) {
		sys_log("a texture file with a compressed body (type %02x)", p[head]);
		return false;
	}
	if (f >= 9 && f <= 11) {
		if (have < (size_t)w * h / (f == 9 ? 1 : 2) || !start(t, w, h, f == 9 ? TEX_LA8 : f == 10 ? TEX_L8 : TEX_A8, levels, 0))
			return false;
		untile(f, d, t->pixels, w, h);
		return true;
	}
	int format = rows_format(f);
	if (format < 0) {
		static bool said;
		if (!said)
			sys_log("a texture in a form this version does not read (%02x): the pack was not finished, or is an old "
			        "one; convert the game again", f);
		said = true;
		return false;
	}
	if (!start(t, w, h, (TexFormat)format, levels, 0))
		return false;
	size_t want = chain_bytes(t);
	memcpy(t->pixels, d, want < have ? want : have);
	if (have < want)
		memset(t->pixels + have, 0, want - have);
	return true;
}

bool tex_load_file(Texture* t, FILE* f)
{
	memset(t, 0, sizeof *t);
	long at = ftell(f);
	fseek(f, 0, SEEK_END);
	long n = ftell(f) - at;
	fseek(f, at, SEEK_SET);
	u8* d = n > 0 ? malloc(n) : NULL;
	bool ok = d && fread(d, 1, n, f) == (size_t)n && tex_load(t, d, n);
	free(d);
	return ok;
}

bool tex_load_path(Texture* t, const char* path)
{
	memset(t, 0, sizeof *t);
	FILE* f = fopen(path, "rb");              // read whole in one go: no buffer of its own (sys_open)
	bool ok = f && tex_load_file(t, f);
	if (f)
		fclose(f);
	return ok;
}
