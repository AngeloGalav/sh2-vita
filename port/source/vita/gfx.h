// The renderer, on vitaGL. The game sets what a draw needs (a program, vertices, matrices, a material,
// lights, fog, blending, depth) and draws; the state stays until it is set again. The scene is drawn
// into the view, a surface of its own that the full-screen effects read, and gfx_end shows it.
#pragma once
#include "sys.h"
#include "texture.h"
#include "vmath.h"

void gfx_init(void);

// ---- the frame
void gfx_begin(void);                         // draws go to the view, which keeps the last frame's picture
void gfx_end(void);                           // shows it, at gfx_fps's pace
float gfx_fps(float fps);                     // 30 or 60; the last one back
void gfx_clear(u32 abgr);                     // the picture; the depth to far, the stencil to GFX_STENCIL_START
void gfx_finish(void);                        // returns once the GPU has done all it was given
float gfx_cpu_ms(void);                       // the last frame's, from gfx_begin to gfx_end
#define GFX_STENCIL_START 0x80
#define GFX_ASPECT (960.0f / 544.0f)

// ---- memory the GPU draws from: vertices and indices. Main thread only.
void* gfx_alloc(size_t bytes);
void gfx_free(void* p);
void gfx_changed(const void* p, size_t bytes);   // after each write to it

// ---- programs, each with its own vertices
typedef struct { float x, y, z, u, v; u8 c[4]; s8 n[4]; } GfxVert;                // colour RGBA
typedef struct { float x, y, z, u, v; u8 bone[4], weight[4]; s8 n[4]; } GfxSkinVert;   // bone: gfx_bones' index x 3
typedef struct { float x, y, z, u, v, mx, my; u8 c[4]; } GfxSpriteVert;
typedef struct { float x, y, z; u8 c[4]; } GfxColourVert;

typedef enum {
	GFX_WORLD,                    // GfxVert, its colour lit by gfx_world_light
	GFX_FLAT,                     // GfxVert, its colour as it is
	GFX_SKIN,                     // GfxSkinVert, moved by gfx_bones
	GFX_SPRITE,                   // GfxSpriteVert, its alpha fading to 0 where |mx| or |my| is 1
	GFX_COLOUR,                   // GfxColourVert
	GFX_SHAPE,                    // three floats
} GfxProgram;
void gfx_program(GfxProgram p);
void gfx_vertices(const void* v);
typedef enum { GFX_TRIANGLES, GFX_STRIP } GfxShape;
void gfx_draw(GfxShape shape, int first, int count);
void gfx_draw_indexed(const u16* indices, int count);   // triangles; the vertices from gfx_alloc

// ---- matrices
void gfx_projection(const Mat4* m);
void gfx_modelview(const Mat4* m);
void gfx_modelview_get(Mat4* m);              // the one set last
void gfx_depth_offset(float d);                // towards the eye, in the depth's 0..1 (decals)
#define GFX_BONES 28
void gfx_bones(const float (*rows)[4], int n);    // n bones of three rows each

// GFX_WORLD: colour = min(gain (amb + the three lights' max(dir . n, 0) col) + vgain x the vertex's + base, 1)
void gfx_world_lights(const float dir[3][3], const float col[3][3]);
void gfx_world_light(const float gain[3], const float amb[3], const float vgain[3], float base);

// ---- the material
typedef enum {
	GFX_RGB_COLOUR, GFX_RGB_TEX, GFX_RGB_VERTEX, GFX_RGB_TEX_COLOUR, GFX_RGB_TEX_VERTEX,
	GFX_RGB_LIT, GFX_RGB_TEX_LIT,        // the lights' sum with their ambient, up to 1
	GFX_RGB_BEAM, GFX_RGB_TEX_BEAM,      // the vertex colour plus the lights' sum, and tex x (vertex + 2 sum)
} GfxRgb;
typedef enum { GFX_A_COLOUR, GFX_A_TEX, GFX_A_VERTEX, GFX_A_TEX_COLOUR, GFX_A_TEX_VERTEX } GfxAlpha;
void gfx_material(GfxRgb rgb, GfxAlpha alpha, u32 abgr);
void gfx_rgb_double(bool on);                  // D3DTOP_MODULATE2X; gfx_material turns it off
void gfx_texture(Texture* t);

typedef struct {
	bool point;                   // at pos; else from afar, pos the direction towards it (view space)
	float pos[3], col[3];
	enum { GFX_FALL_NONE, GFX_FALL_LINEAR, GFX_FALL_INVERSE } fall;   // fa d + fb, fa / d + fb, in 0..1
	float fa, fb;
	enum { GFX_SPOT_NONE, GFX_SPOT_LINEAR, GFX_SPOT_SMOOTH, GFX_SPOT_COOKIE } spot;
	float dir[3];                 // where it points; x = cos of the angle off it
	float sa, sb;                 // linear: sa x + sb. smooth: 0 at x = sa to 1 at sb. cookie: 1 - tan^2 / sa^2
} GfxLight;
#define GFX_LIGHTS 7
typedef struct { float ambient[3]; int n; GfxLight light[GFX_LIGHTS]; } GfxLights;
void gfx_lights(const GfxLights* l);           // copied; NULL: none
static inline void gfx_fall_linear(GfxLight* l, float start, float end)   // 1 up to start, 0 from end on
{
	l->fall = GFX_FALL_LINEAR, l->fa = -1.0f / (end - start), l->fb = end / (end - start);
}

// The share of the picture's own colour left in the fog: a + b / w or a + b w, held to 0..1
typedef struct { bool inverse; float a, b; u32 abgr; } GfxFog;
void gfx_fog(const GfxFog* f);                 // copied; NULL: none
GfxFog gfx_fog_linear(float start, float end, u32 abgr);

// ---- how it lands on the view
typedef enum {
	GFX_OPAQUE, GFX_ALPHA, GFX_ADD, GFX_ADD_ALPHA,
	GFX_SUB_ALPHA,                // the view less the colour x its alpha
	GFX_ALPHA_INVERSE,            // colour x (1 - alpha) + the view x alpha
	GFX_NOTHING,                  // the view as it was: the depth and the stencil only
	GFX_DARKEN,                   // the view x (1 - alpha)
} GfxBlend;
void gfx_blend(GfxBlend b);
typedef enum { GFX_DEPTH_OFF, GFX_DEPTH_TEST, GFX_DEPTH_WRITE, GFX_DEPTH_TEST_EQUAL, GFX_DEPTH_WRITE_EQUAL } GfxDepth;
void gfx_depth(GfxDepth d);                    // nearer passes; _EQUAL: as near too
void gfx_alpha_test(bool on);                  // only alpha above 0
typedef enum { GFX_CULL_NONE, GFX_CULL_BACK, GFX_CULL_FRONT } GfxCull;
void gfx_cull(GfxCull c);
typedef enum { GFX_IF_ALWAYS, GFX_IF_EQUAL, GFX_IF_NOT, GFX_IF_ABOVE } GfxStencilIf;   // the count against ref
typedef enum { GFX_KEEP, GFX_ZERO, GFX_REPLACE, GFX_UP, GFX_DOWN } GfxStencilOp;
void gfx_stencil(GfxStencilIf test, int ref, GfxStencilOp hidden, GfxStencilOp drawn);   // hidden: behind the depth
void gfx_stencil_off(void);

// ---- 2D, in the interface's 400 x 240 layout, from the top left
void gfx_2d(void);                             // GFX_FLAT over everything: no depth, culling, lights or fog, GFX_ALPHA
// One rectangle; uv (its corners, NULL for the whole texture) and what gfx_material and gfx_blend say, set after gfx_2d
void gfx_rect(float x0, float y0, float x1, float y1, const float uv[4]);

// ---- the fog layer: its many large sprites go to a small surface, laid over the view at the end
void gfx_fog_layer_begin(void);
void gfx_fog_layer_end(void);
void gfx_fog_layer_div(int div);               // the view's size over 2 to 4
// At full size straight into the view, hidden by what stands in front as on the PC (Indoor Fog, Complex).
// The small surface has no depth: its sprites lie over everything (stand-in, port/STATUS.md)
void gfx_fog_layer_depth(bool on);

// ---- full-screen effects
// The stencil's shadows, every count above GFX_STENCIL_START, blurred: false when the setting is Hard
bool gfx_soft_shadow(float alpha);
void gfx_shadow_quality(int q);                // 0 hard, 1 soft lite, 2 soft
void gfx_motion_blur(int alpha);
void gfx_motion_blur_reset(void);
void gfx_soften(float alpha);
void gfx_blur2(float a, float b);
void gfx_view_zoom(float zoom);                // the picture larger round its middle, 1 as usual
// The item screen's still of the view
void gfx_still_take(void);                     // once until the reset
bool gfx_still_ready(void);
void gfx_still_reset(void);
void gfx_still_draw(float x0, float y0, float x1, float y1, const float uv[4], float r, float g, float b);

// ---- settings and test tools
// The Debug tab's Performance page (optmenu.c, the port's own): ways to spend less of the GPU, all 0 as the
// game is drawn otherwise. perf_compare switches between them and none.
typedef struct {
	u8 direct;                                 // 1: the world straight into the display's picture, no copy at the end
	u8 shadow;                                 // the soft shadows' blur: 1 two passes, 2 one, 3 none (hard)
	u8 shader;                                 // 1 the lamp on the maps in half floats, 2 with shorter sums too
	u8 cutout;                                 // 1 one texture read for the alpha test, 2 no alpha test
	u8 fog_size;                               // the fog's surface: 1 a fifth, 2 a sixth of the view each way
	u8 fog_sprites;                            // 1 three quarters of the sprites, 2 half (fog.c)
	u8 low_res;                                // 1: 720 x 416 whatever Resolution says
} GfxTune;
void gfx_tune(const GfxTune* t);               // from the next frame on
extern GfxTune gfx_tuned;
void gfx_world_frame(void);                    // before gfx_begin: a frame that clears the view, direct can take it
void gfx_low_res(bool on);                     // 736 x 416 stretched, from the next frame on
void gfx_warm(void);                           // builds one of the programs the game will want, if any is left
void gfx_screenshot(const char* path);         // the next frame shown, a 24-bit BMP
void gfx_burst(void);                          // three seconds from now, 16 frames to frames.raw
