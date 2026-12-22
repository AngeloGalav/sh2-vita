#include "savescreen.h"
#include "events.h"
#include "font.h"
#include "sfx.h"
#include "vita/gfx.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define PACK_DIR DATA_DIR
#define PER_PAGE 5               // 0x4537b0 draws rows from y 151 in steps of 40 up to 350

enum { ST_OFF, ST_LIST, ST_OVERWRITE, ST_DONE };

static SaveScreenHost s_host;
static int s_mode, s_state = ST_OFF, s_sel, s_chapter;
static SaveSlotInfo s_info[SAVE_SLOTS];
static bool s_ok;                // the last write worked
static Texture s_bg;
static bool s_bg_ok;
static float s_clock;            // seconds since the screen opened (the screen's motion)
static u64 s_clock_ms;

static const char* card(int n, const char* fallback)
{
	const char* m = ev_mcard_message(n);
	return m && *m ? m : fallback;
}

static void bg_load(bool on)
{
	if (s_bg_ok) {
		tex_free(&s_bg);
		s_bg_ok = false;
	}
	if (on)
		s_bg_ok = tex_load_path(&s_bg, s_chapter == 1 ? PACK_DIR "/ui/savebg2.t3x" : PACK_DIR "/ui/savebg.t3x");
}

static void refresh(void)
{
	for (int i = 0; i < SAVE_SLOTS; i++) {
		memset(&s_info[i], 0, sizeof s_info[i]);
		s_info[i].place = -1;
		s_info[i].used = s_host.info && s_host.info(i, &s_info[i]);
	}
}

// The file's place: the save point's name (m_card_x_msg_e.mes 0..), "Game Result" for clear data.
static const char* place(const SaveSlotInfo* in)
{
	static char buf[48];
	if (in->clear)
		return card(80, "Game Result");
	const char* m = in->place >= 0 ? ev_mcard_message(in->place) : NULL;
	if (m && *m)
		return m;
	snprintf(buf, sizeof buf, "%.7s", in->map);
	return buf;
}

static void play_time(const SaveSlotInfo* in, char* out, int size)
{
	int t = (int)in->time;
	snprintf(out, size, "%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
}

static int s_answer;             // the overwrite question's: 0 Yes, 1 No

void savescreen_open(int mode, const SaveScreenHost* host, int chapter)
{
	s_host = *host;
	s_mode = mode;
	s_chapter = chapter;
	s_state = ST_LIST;
	refresh();
	// the newest file first, as the PC's list opens on the last one used
	s_sel = 0;
	float best = -1.0f;
	for (int i = 0; i < SAVE_SLOTS; i++)
		if (s_info[i].used && mode == SS_LOAD && s_info[i].time > best)
			best = s_info[i].time, s_sel = i;
	bg_load(true);
	s_clock = 0.0f;
	s_clock_ms = sys_time() / 1000;
}

bool savescreen_active(void) { return s_state != ST_OFF; }

static void close_screen(void)
{
	s_state = ST_OFF;
	bg_load(false);
}

bool savescreen_update(u32 down)
{
	if (s_state == ST_OFF)
		return false;
	u64 now = sys_time() / 1000;
	s_clock += (float)(now - s_clock_ms) / 1000.0f;
	s_clock_ms = now;
	if (s_state == ST_LIST) {
		if (down & (PAD_UP | PAD_DOWN)) {
			s_sel = (s_sel + (down & PAD_DOWN ? 1 : SAVE_SLOTS - 1)) % SAVE_SLOTS;
			sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
		}
		if (down & (PAD_L | PAD_R | PAD_LEFT | PAD_RIGHT)) {       // a page on, or back
			s_sel = (s_sel + (down & (PAD_R | PAD_RIGHT) ? PER_PAGE : SAVE_SLOTS - PER_PAGE)) % SAVE_SLOTS;
			sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
		}
		if (down & PAD_CIRCLE) {
			sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
			close_screen();
			return false;
		}
		if (down & PAD_CROSS) {
			const SaveSlotInfo* in = &s_info[s_sel];
			if (s_mode == SS_LOAD) {
				if (!in->used) {
					sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
				} else {
					sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
					int slot = s_sel;
					close_screen();
					if (s_host.load)
						s_host.load(slot);
					return false;
				}
			} else if (in->used) {
				sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
				s_state = ST_OVERWRITE;
				s_answer = 1;      // No first
			} else {
				s_ok = s_host.write && s_host.write(s_sel, s_mode);
				sfx_play(s_ok ? SFX_MENU_OK : SFX_MENU_CANCEL, 1.0f, 0.0f);
				refresh();
				s_state = ST_DONE;
			}
		}
	} else if (s_state == ST_OVERWRITE) {
		if (down & (PAD_UP | PAD_DOWN | PAD_LEFT | PAD_RIGHT)) {
			s_answer ^= 1;
			sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
		}
		if ((down & PAD_CROSS) && s_answer == 1)
			down = PAD_CIRCLE;            // No
		if (down & PAD_CROSS) {
			s_ok = s_host.write && s_host.write(s_sel, s_mode);
			sfx_play(s_ok ? SFX_MENU_OK : SFX_MENU_CANCEL, 1.0f, 0.0f);
			refresh();
			s_state = ST_DONE;
		} else if (down & PAD_CIRCLE) {
			sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
			s_state = ST_LIST;
		}
	} else if (s_state == ST_DONE) {
		if (down & (PAD_CROSS | PAD_CIRCLE)) {
			close_screen();
			return false;
		}
	}
	return true;
}

// The rows' words from the PC's other screens, in the game's language: Yes and No (the pause menu's, 0x407310),
// the results' "Saves" (result_msg_?.mes 13), and the sub scenario's name after its "SUB SCENARIO: "
// (option_msg_?.mes 253). English when the pack has none.
static const char* word(const char* m, const char* fallback) { return m && *m ? m : fallback; }
static const char* yes_no(int no) { return word(ev_pause_message(7 + no), no ? "No" : "Yes"); }
static const char* saves_word(void) { return word(ev_result_message(13), "Saves"); }
static const char* clears_word(void)
{
	return ev_language() == 1 ? "Clears" : word(ev_result_message(12), "Clears");
}
static const char* wish_name(void)
{
	const char* m = ev_language() == 1 ? NULL : ev_option_message(253);
	const char* c = m ? strstr(m, ": ") : NULL;
	return c && c[2] ? c + 2 : "Born From a Wish";
}

// The level a file was played on, in the title screen's words (option_msg_e.mes 248..: HARD,
// NORMAL, EASY, BEGINNER; action 0 beginner .. 3 hard, riddle 0 easy .. 2 hard).
static const char* level(int n)
{
	const char* m = ev_option_message(248 + n);
	return m && *m ? m : "?";
}

static u32 faded(u32 rgba, float a)
{
	a = a < 0.0f ? 0.0f : a > 1.0f ? 1.0f : a;
	return (rgba & 0xffffff00u) | (u32)((rgba & 0xff) * a);
}

static float ease(float t, float dur)        // 0..1, eased out
{
	float x = t / dur;
	x = x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
	return 1.0f - (1.0f - x) * (1.0f - x) * (1.0f - x);
}

void savescreen_draw_top(void)
{
	if (s_state == ST_OFF || !font_ready())
		return;
	float t = s_clock;
	float in = ease(t, 0.35f);                       // the screen fading in over the scene
	u32 white, yellow, grey_t, grey_b, dummy;
	font_pc_color(0, &white, &dummy);
	font_pc_color(4, &yellow, &dummy);
	font_pc_color(10, &grey_t, &grey_b);
	if (s_bg_ok) {
		// As the Enhanced Edition shows it on a wide screen (FullscreenImages Start00Scaling, 4096 * 2732 / 2048
		// either side): 853 by 512 over 853 by 480, so 1/32 of it past the top and the bottom (measured in sh2-nx
		// in widescreen). Its file is 4:3 but holds the picture squeezed, James' head 3/4 as wide as in the 2001 one.
		u32 still = faded(0xffffffff, in);
		const u32 k[4] = { still, still, still, still };
		font_quad_px(&s_bg, 0.0f, 0.0f, 400.0f, 240.0f, 0.0f, 1.0f / 32.0f, 1.0f, 31.0f / 32.0f, k);
	} else {
		const u32 black[4] = { faded(0x000000ff, in), faded(0x000000ff, in), faded(0x000000ff, in), faded(0x000000ff, in) };
		font_quad_px(NULL, 0.0f, 0.0f, 400.0f, 240.0f, 0, 0, 0, 0, black);
	}
	// 0x4537b0's file list: five rows from y 0x97 in steps of 0x28, a header at (0x24, 0x6e), over
	// the picture with a shade on its left. The rows' parts are the port's words for the PC's.
	const u32 sh[4] = { faded(0x000000ff, 0.75f * in), 0x00000000, faded(0x000000ff, 0.75f * in), 0x00000000 };
	font_quad_px(NULL, 0.0f, 0.0f, 300.0f, 240.0f, 0, 0, 0, 0, sh);
	font_text(FONT_BIG, 0x24, 0x38, card(154, "SILENT HILL 2 Save Files"), FONT_LEFT, faded(white, in), faded(white, in));
	int first = s_sel / PER_PAGE * PER_PAGE;
	char hd[24];
	snprintf(hd, sizeof hd, "%d - %d", first + 1, first + PER_PAGE);
	font_text(FONT_SMALL, 0x24, 0x6e, hd, FONT_LEFT, faded(grey_t, in), faded(grey_b, in));
	for (int i = first; i < first + PER_PAGE && i < SAVE_SLOTS; i++) {
		const SaveSlotInfo* f = &s_info[i];
		bool on = i == s_sel;
		// more room between the rows than the PC's 0x28, for the taller text (port's own)
		int d = on ? 2 : 0, y = 0x8c + 0x2e * (i - first);
		u32 c = on ? (f->used ? yellow : white) : 0xa0a0a0ffu;
		const char* title = !f->used ? (s_mode == SS_LOAD ? card(33, "No file data.") : card(36, "Save to new file.")) : place(f);
		char line[128];
		snprintf(line, sizeof line, "%d  %s", i + 1, title);
		font_text(FONT_BIG, 0x24 - d, y - d, line, FONT_LEFT, faded(c, in), faded(c, in));
		if (f->used && !f->clear) {
			char tm[16];
			play_time(f, tm, sizeof tm);
			if (f->chapter == 1)
				snprintf(line, sizeof line, "%s   %s %d   %s   %s", tm, saves_word(), f->saves, wish_name(),
				         level(3 - f->action));
			else
				snprintf(line, sizeof line, "%s   %s %d   %s / %s", tm, saves_word(), f->saves,
				         level(3 - f->action), level(2 - f->riddle));
			font_text(FONT_SMALL, 0x34, y + 25, line, FONT_LEFT, faded(0xc8c8c8ffu, in), faded(0xc8c8c8ffu, in));
		} else if (f->used) {
			snprintf(line, sizeof line, "%s %d", clears_word(), f->clears);
			font_text(FONT_SMALL, 0x34, y + 25, line, FONT_LEFT, faded(0xc8c8c8ffu, in), faded(0xc8c8c8ffu, in));
		}
	}
	// 0x4537b0's question at (0x100, 0xeb) is in the rows' way here: under them, with Yes and No
	const char* q = s_state == ST_OVERWRITE ? card(46, "Do you wish to overwrite?") :
	                s_state == ST_DONE ? (s_ok ? card(40, "Save completed.") : card(41, "Save error occurred.")) : NULL;
	if (q)
		font_text(FONT_BIG, 0x24, 0x17a, q, FONT_LEFT, yellow, yellow);
	if (s_state == ST_OVERWRITE) {
		// No to the right of Yes, further when Yes is a longer word
		float x = 0x24;
		for (int a = 0; a < 2; a++) {
			bool on = s_answer == a;
			u32 c = on ? white : 0xa0a0a0ffu;
			font_text(FONT_BIG, x - (on ? 2 : 0), 0x19c - (on ? 2 : 0), yes_no(a), FONT_LEFT, c, c);
			x += fmaxf(0x5c, font_width(FONT_BIG, yes_no(a)) + 32.0f);
		}
	}
}
