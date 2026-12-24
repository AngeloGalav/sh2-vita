#include "scenetest.h"
#include "events.h"
#include "font.h"
#include "optmenu.h"
#include "sfx.h"
#include <string.h>

#include "scenetest_data.h"

#define N_ROWS ((int)(sizeof ROWS / sizeof *ROWS))
#define SHOWN 10

static int s_sel, s_chosen = -1;     // s_sel stays for the next opening
static bool s_movies;

int scenetest_count(void) { return N_ROWS; }
const SceneTest* scenetest_row(int i) { return i >= 0 && i < N_ROWS ? &ROWS[i] : NULL; }

void scenetest_state(int row, void* ev_state)
{
	u8* b = ev_state;
	memset(b, 0, EV_STATE_SIZE);
	const u16* t = TOGGLES;
	const u8 (*it)[2] = ITEMS;
	for (int i = 0; i <= row && i < N_ROWS; i++) {
		for (int k = 0; k < ROWS[i].n_toggles; k++, t++)
			b[*t >> 3] ^= (u8)(1 << (*t & 7));
		for (int k = 0; k < ROWS[i].n_items; k++, it++)
			if (i == row)
				b[EV_MAX_FLAGS / 8 + (*it)[0]] = (*it)[1];
	}
}

static int chapter_first(int c)
{
	int i = 0;
	while (i < N_ROWS - 1 && ROWS[i].chapter != c)
		i++;
	return i;
}

int scenetest_update(u32 down)
{
	const int chapters = (int)(sizeof CHAPTERS / sizeof *CHAPTERS);
	if (down & (PAD_UP | PAD_DOWN)) {
		s_sel = (s_sel + (down & PAD_DOWN ? 1 : N_ROWS - 1)) % N_ROWS;
		sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
	} else if (down & (PAD_L | PAD_R | PAD_LEFT | PAD_RIGHT)) {
		int c = ROWS[s_sel].chapter + (down & (PAD_R | PAD_RIGHT) ? 1 : chapters - 1);
		s_sel = chapter_first(c % chapters);
		sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
	}
	if (down & (PAD_CROSS | PAD_SQUARE)) {
		s_movies = (down & PAD_CROSS) != 0;
		s_chosen = s_sel;
		sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
		return SCT_PLAY;
	}
	if (down & PAD_CIRCLE) {
		sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
		return SCT_BACK;
	}
	return SCT_NONE;
}

int scenetest_take(bool* movies)
{
	int i = s_chosen;
	s_chosen = -1;
	*movies = s_movies;
	return i;
}

void scenetest_draw(MapDrawFn draw)
{
	int c = ROWS[s_sel].chapter, first = chapter_first(c), n = 0;
	while (first + n < N_ROWS && ROWS[first + n].chapter == c)
		n++;
	optmenu_panel(draw, CHAPTERS[c]);
	int top = s_sel - first - SHOWN / 2;
	top = top > n - SHOWN ? n - SHOWN : top;
	top = top < 0 ? 0 : top;
	for (int i = top; i < n && i < top + SHOWN; i++) {
		bool on = first + i == s_sel;
		u32 k = on ? 0xfefefeffu : 0xa8a8a8ffu;
		int y = 84 + 32 * (i - top);
		if (on)
			font_text(FONT_BIG, 258, y + 2, ROWS[first + i].name, FONT_CENTER, 0x000000c0u, 0x000000c0u);
		font_text(FONT_BIG, 256, y, ROWS[first + i].name, FONT_CENTER, k, k);
	}
	font_text(FONT_SMALL, 256, 452, "Cross: play    Square: play without movies    L, R: chapter", FONT_CENTER,
	          0xfefefeffu, 0xfefefeffu);
}
