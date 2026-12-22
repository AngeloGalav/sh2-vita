#pragma once
#include <stdbool.h>

// The start-up check for the game data (no PC counterpart). The VPK comes without the game: the player
// makes the pack from their own copy with the packer and copies it to the memory card, so a first start
// without it, or with it in the wrong folder or half copied, is common.
//
// True when pack_dir holds a finished pack. Otherwise shows what is wrong and how to make and copy the
// game data until START, and returns false: main() then exits. Call it after gfx_init.
bool nodata_check(const char* pack_dir);
