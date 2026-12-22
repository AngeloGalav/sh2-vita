#pragma once
#include "vita/sys.h"
#include <stdio.h>

// The largest texture side kept: the PC's sizes, which the pack has (the Enhanced Edition's packs hold
// larger ones).
#define TEX_MAX_MAP 512
#define TEX_MAX_CHR 1024

// A .t3x with its whole mip chain is read from the level whose largest side is at most max_side,
// leaving the levels above it out, and the result is an ordinary .t3x for
// tex_load. Files it can't trim (several sub-textures, a compressed body) come back whole.

// The file from f's current position, malloc'ed, without the levels above max_side; those are
// skipped on the card, not read. dropped (may be NULL): how many. NULL on a read error.
u8* t3x_read_capped(FILE* f, int max_side, long* size, int* dropped);
