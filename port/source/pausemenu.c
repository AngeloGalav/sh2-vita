#include "pausemenu.h"
#include "events.h"
#include "font.h"
#include "sfx.h"

// The PC's strings by language (0x407310 picks the table, English 0x7abd84): the title, the five
// rows, the quit question, Yes and No, from the pack's pause.msg; English when the pack has none.
#define PAUSE_ROWS 5             // the PC's five: Map and Memo are on the item screen
static const char* const ENGLISH[9] = { "PAUSED", "Resume", "Save Game", "Load Game", "Options", "Quit",
	"Exit to Main Menu?", "Yes", "No" };
enum { S_TITLE, S_ROW, S_ASK = 6, S_YES, S_NO };

static const char* str(int n)
{
	const char* m = ev_pause_message(n);
	return m && *m ? m : ENGLISH[n];
}

static bool s_on, s_can_save, s_ask;
static int s_sel, s_yes;          // 0x9352b4; gPauseMenuQuitIndex (0 Yes, 1 No)

void pausemenu_open(bool can_save)
{
	s_on = true;
	s_can_save = can_save;
	s_ask = false;
	s_sel = 0;
}

void pausemenu_close(void)
{
	s_on = false;
	s_ask = false;
}

int pausemenu_update(u32 down)
{
	if (!s_on)
		return PM_NONE;
	if (s_ask) {
		// "Exit to Main Menu?": the D-Pad moves, Cross takes it, Circle is No
		if (down & (PAD_LEFT | PAD_RIGHT | PAD_UP | PAD_DOWN)) {
			s_yes ^= 1;
			sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
		}
		int pick = down & PAD_CROSS ? s_yes : down & PAD_CIRCLE ? 1 : -1;
		if (pick == 0) {
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
			return PM_QUIT;
		}
		if (pick == 1) {
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
			s_ask = false;
		}
		return PM_NONE;
	}
	if (down & (PAD_START | PAD_SELECT | PAD_CIRCLE)) {
		sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
		return PM_RESUME;
	}
	if (down & (PAD_UP | PAD_DOWN)) {
		// 0x401fc0 event 0x10: the rows round, Save Game passed over where it cannot be used
		int d = down & PAD_DOWN ? 1 : -1, n = PAUSE_ROWS;
		s_sel = (s_sel + d + n) % n;
		if (s_sel == 1 && !s_can_save)
			s_sel = (s_sel + d + n) % n;
		sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
	}
	if (down & PAD_CROSS) {
		switch (s_sel) {
		case 0:
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
			return PM_RESUME;
		case 1:
			if (!s_can_save) {
				sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
				return PM_NONE;
			}
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
			return PM_SAVE;
		case 2:
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
			return PM_LOAD;
		case 3:
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
			return PM_OPTIONS;
		case 4:
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
			s_ask = true;
			s_yes = 1;               // thunk 0x4072b0(1): No first
			return PM_NONE;
		}
	}
	return PM_NONE;
}

// 0x47edb0's PS2 units doubled: 0x7f grey, alpha 0x60 -> 0xc0, greyed 0x55 -> 0xaa
static void text(float x, float y, const char* s, int align, u32 rgb, u32 a)
{
	font_text(FONT_BIG, x, y, s, align, rgb | a, rgb | a);
}

// The menu as the PC draws it. 0x407310: centred on x 256
// (0x47f2b0 sets the centring flag 0x100), PAUSED at y 164 at full alpha, the rows from y 230 in
// steps of 30 at alpha 0x60 (Save Game 0x55 grey where 0x44c7d0 says it can't be used), then the
// chosen row again at full alpha 2 up and 2 left. 0x407620 state 10: the
// question at (256, 232), then No left-aligned at (286, 266) and Yes right-aligned (flag 0x200,
// 0x47f2d0) at (226, 266), the chosen one again at full alpha 2 up and 2 left.
void pausemenu_draw_top(void)
{
	if (!s_on || !font_ready())
		return;
	const u32 grey = 0xfefefe00u, dark = 0xaaaaaa00u;
	if (s_ask) {
		text(256, 232, str(S_ASK), FONT_CENTER, grey, 0xff);
		text(286, 266, str(S_NO), FONT_LEFT, grey, 0xc0);
		text(226, 266, str(S_YES), FONT_RIGHT, grey, 0xc0);
		if (s_yes == 0)
			text(224, 264, str(S_YES), FONT_RIGHT, grey, 0xff);
		else
			text(284, 264, str(S_NO), FONT_LEFT, grey, 0xff);
		return;
	}
	text(256, 164, str(S_TITLE), FONT_CENTER, grey, 0xff);
	const char* rows[PAUSE_ROWS] = { str(S_ROW), str(S_ROW + 1), str(S_ROW + 2), str(S_ROW + 3), str(S_ROW + 4) };
	for (int i = 0; i < PAUSE_ROWS; i++)
		text(256, 230 + 30 * i, rows[i], FONT_CENTER, i == 1 && !s_can_save ? dark : grey, 0xc0);
	if (s_sel != 1 || s_can_save)
		text(254, 228 + 30 * s_sel, rows[s_sel], FONT_CENTER, grey, 0xff);
}
