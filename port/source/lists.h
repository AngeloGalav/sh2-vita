#pragma once
#include "vita/sys.h"

// What the port lists or asks over the game screen where the PC has no list of its own, or its screen
// isn't ported yet (port/STATUS.md): the memos, a stage program's answers, the first run's choices,
// a memo's title and the stage programs' panels. The callers keep the choice and read the buttons.
enum { LIST_CHOICE, LIST_MEMOS, LIST_N };

// rows with *sel the chosen one; title NULL: none
void lists_show(int id, const char* title, const char* const* rows, int n, const int* sel);
void lists_close(int id);
// Two choices side by side, each a name with up to three lines under it; sel NULL closes them.
void lists_choices(const char* const* names, const char* const* lines, const int* sel);
void lists_box(const char* text);            // a line or two at the top; NULL: none
void lists_panel(const char* text);          // what a stage program prints; NULL or empty: none
void lists_draw(void);                       // before font_flush
