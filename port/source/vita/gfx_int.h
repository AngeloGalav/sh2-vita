// What gfx.c, gfx_program.c and gfx_effects.c share
#pragma once
#include "gfx.h"
#include <vitaGL.h>

// A drawing surface of its own; depth too for the view
typedef struct { GLuint fbo, tex, depth; int w, h; } Surface;
bool surface_make(Surface* s, int w, int h, bool depth);
void surface_free(Surface* s);

extern Surface gfx_view;
void view_bind(void);                          // the view again, whole
void view_resize(int w, int h);
bool view_direct(void);                        // the view is the display this frame: it cannot be read. Asks for the next ones not to be

// ---- programs
// What shapes a fragment program, packed
typedef union {
	struct {
		u64 program : 3, rgb : 4, alpha : 3, twice : 1, cut : 1, cut_level0 : 1, fog : 2, nlights : 3,
		    lights : 5 * GFX_LIGHTS,                 // each: point 1, fall 2, spot 2
		    cheap : 2;                               // GfxTune shader, where it changes the program
	};
	u64 bits;
} Key;
typedef struct {
	Key key;
	GLuint prog;                                  // 0: could not be built
	u32 attribs;                                  // the vertex layout's inputs it reads, a bit each
	GLint P, M, W, B, colour, fog, fog_colour, ambient, L;
	u32 at_proj, at_view, at_world, at_bones, at_colour, at_fog, at_lights;   // the generation it has
} Program;
Program* program_for(Key k);
void program_forget(void);                    // another program was used meanwhile
GLuint effect_program(const char* fragment, const char* what);   // a full-screen pass's
void programs_init(void);

typedef struct { u8 offset, size; GLenum type; bool norm; } Input;
typedef struct { const Input* in; int n, stride; } Layout;
extern const Layout gfx_layouts[];

// ---- effects
void effects_init(void);
void effects_resize(void);                    // the view has another size
void effect_state(void);                      // the GL state of a full-screen pass
void effect_quad(const float pos[8], const float uv[8]);   // NULL: the whole surface
extern GLuint effect_copy;                    // the plain copy's program
void state_forget(void);                      // the GL state is not what the game set
