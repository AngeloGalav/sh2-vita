#pragma once
#include "vita/gfx.h"

// The television Angela throws down on the Abstract Daddy (tvglass.c, 0x4efc90).

bool tvglass_init(const char* pack_dir);
void tvglass_clear(void);                   // 0x4ef2e0
void tvglass_break(void);
void tvglass_update(float dt);
void tvglass_draw(const Mat4* proj, const Mat4* view, const GfxFog* fog);
