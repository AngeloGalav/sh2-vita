#pragma once
#include "vita/sys.h"
#include <stdio.h>
#include "optmenu.h"

// The first run (port-only, port/UI.md "First run"): once, after the start-up logos and before the title menu,
// on the Options' panel: Camera (the PC's or the port's behind camera, tpcam.c), then the Control Type, which only
// the PC's camera uses outside scripted shots, so it is skipped after Behind, then the buttons as they are bound.
// The current values start chosen; every change applies at once, and the last step saves the options with
// "setup 1" and "ctlseen 1". only_controls: the Controls page alone.
void setup_open(Options* live, void (*apply)(const Options*), void (*save)(const Options*), bool only_controls);
bool setup_active(void);
void setup_update(u32 down);
// Inside a frame, before font_flush.
void setup_draw_top(MapDrawFn draw);
