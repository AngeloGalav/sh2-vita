#pragma once
#include "vita/sys.h"
#include <stdbool.h>
#include <stdio.h>

// The drawing kit of the first run (setup.c), the port's own (port/UI.md): titles between fading rules,
// text in boxes that always fit (font_fit_px), button rings, and the animated drawings that show what a
// setting's values do. Everything is in the interface's 400 x 240, y down, and goes through font.c: the
// shapes at fig_end, the text at the frame's font_flush.

enum { FIG_NONE, FIG_CAMERA, FIG_MOVEMENT };
#define FIG_W 176.0f                 // a drawing's box
#define FIG_H 104.0f

#define FIGC_WHITE 0xf0ece6ffu
#define FIGC_GREY  0xb4aea6ffu
#define FIGC_LABEL 0x8a847cffu
#define FIGC_DIM   0x5e5954ffu
#define FIGC_RULE  0x4a4440ffu
#define FIGC_FAINT 0x2b2726ffu
#define FIGC_RED   0xc4161fffu
#define FIGC_BAND  0x741010ffu

// A frame's drawing: alpha fades all of it (the first run fades in); fig_end draws the shapes.
void fig_begin(float alpha);
void fig_end(void);

void fig_title(const char* s, float y);   // centred, spaced, between two rules that fade out
// s in a box at (x, y) w wide, at most max lines, big font when it fits (align FONT_LEFT or
// FONT_CENTER, x then the middle); the height it took.
float fig_text(const char* s, float x, float y, float w, int max, bool big, int align, u32 rgba);
void fig_rect(float x0, float y0, float x1, float y1, u32 rgba);
void fig_ring(float cx, float cy, const char* label, u32 rgba);   // a button: ring, or a tag for "ZL"
// A drawing in its FIG_W x FIG_H box at (x, y): value is the setting's value it shows, t the time
// in seconds since it came up, lit false for the value not chosen (drawn faint).
void fig_draw(int fig, int value, float x, float y, float t, bool lit);
