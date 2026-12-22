// Textures: the pack's files and the ones the game draws itself. The pixels go to the GPU the first
// time something is drawn with them, and the CPU's copy of a file's is then let go.
#pragma once
#include "sys.h"

typedef enum {
	TEX_RGBA8, TEX_RGB8, TEX_RGB5A1, TEX_RGB565, TEX_RGBA4,
	TEX_LA8,                      // two bytes: the grey, the alpha
	TEX_L8, TEX_A8,
	TEX_ETC1, TEX_DXT1, TEX_DXT5,
} TexFormat;

typedef struct {
	u8* pixels;                   // rows from the top, then the smaller levels; NULL once sent (tex_load)
	u32 bytes;                    // of the first level
	u32 gl;
	u16 width, height;
	u8 format, max_level;         // max_level: lowered before the first draw, the rest is left out
	u8 filter_gen;                // the Texture Filter setting it was last set up for
	bool keep;                    // the game writes it: the pixels stay (tex_new)
	bool nearest, repeat, blend_levels;
	bool dirty, params_dirty;
} Texture;

bool tex_new(Texture* t, int width, int height, TexFormat f);   // blank, for tex_changed after each write
bool tex_load(Texture* t, const void* file, size_t size);       // a .t3x of the pack
bool tex_load_file(Texture* t, FILE* f);                        // from where f stands to its end
bool tex_load_path(Texture* t, const char* path);
void tex_free(Texture* t);
void tex_changed(Texture* t);
void tex_nearest(Texture* t, bool on);        // at the start: linear
void tex_repeat(Texture* t, bool on);         // at the start: the edge goes on
// Both nearest levels blended, when the Options' Texture Filter is Trilinear (at the start: one level)
void tex_blend_levels(Texture* t, bool on);

// Options, System, Texture Filter
void tex_set_trilinear(bool on);
u32 tex_gl(Texture* t);                       // gfx.c, before a draw: sent or set up again if need be
extern struct TexStats { u32 n, kb; u64 us; } tex_stats;   // sent since the log's last line
