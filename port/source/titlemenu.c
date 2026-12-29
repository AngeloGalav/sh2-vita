#include "titlemenu.h"
#include "optmenu.h"
#include "events.h"
#include "font.h"
#include "movie.h"
#include "sfx.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { SC_MENU, SC_SCENARIO, SC_LEVELS, SC_MOVIES, SC_BOOT };

// the menu's items by their place (0x496280 draws each at its own y, whether shown or not)
enum { IT_LOAD, IT_CONTINUE, IT_NEW_GAME, IT_OPTIONS, IT_MOVIES, IT_EXIT, IT_VIEWER, IT_N };

static Texture s_bg, s_glow, s_boot[2];
static bool s_bg_ok, s_glow_ok, s_boot_ok[2], s_saves;
static float s_glow_t;           // 0x88ead4: the logo's pulse, 15.5 s round
static int s_boot_pic;
// sh2-vita's own: after the PC's two start-up pictures, a page of the same timing that says who made the
// port and what it is built on (drawn in the game's font, boot_credits)
#define BOOT_CREDITS 2
static float s_boot_t, s_boot_b, s_boot_speed;   // time on the picture; its brightness; 0 fading in
static int s_screen, s_sel, s_step;      // s_step: levels 0 action, 1 riddle
static bool s_wish;
static int s_action_sel = 2, s_riddle_sel = 2;   // 1-based as the PC: action 1 hard .. 4 beginner
static float s_idle;
static int s_movie_n, s_movie_first;
static int s_movie_msg[24];

// Movie Menu: option_msg_e.mes 214..237 and the PC's files (the list at "d:\data\movie\...")
static const char* const MOVIE_FILE[24] = {
	"open_bgm", "open_voc", "toilet", "hakaba", "gero", "knife", "hei", "deai", "flash", "saikai", "rouya",
	"korosu_a", "korosu_b", "murder", "end_mria", "end_rbrt", "end_scde", "ending", "end_wish", "end_dog",
	"sh2e3", "sh3e3", "credits", "sh3tgs",
};

static const char* msg(int n, const char* fallback)
{
	const char* m = ev_option_message(n);
	return m && *m ? m : fallback;
}

static bool load(const char* pack_dir, const char* name, Texture* tex)
{
	char path[128];
	snprintf(path, sizeof path, "%s/ui/%s.t3x", pack_dir, name);
	return tex_load_path(tex, path);
}

// start01's menu words as pictures, in place of the Director's Cut's text. The Enhanced Edition has a sheet
// for each language (start01e, f, g, i and s, its MainMenu.cpp UpdateTitlePath), in the original's lettering;
// a language without one, or a pack from before them, keeps the text (pictures()):
// x0, y0, x1, y1 on the sheet, in thousandths of 2.048 (measured on the Enhanced Edition's; the
// original's stand in the same places). The oval lies behind the chosen one: only the English sheet has it,
// ui.py puts it into the others.
static Texture s_items;
static bool s_items_ok;
enum { CL_LOAD, CL_CONTINUE, CL_NEW_GAME, CL_OPTIONS, CL_MOVIES, CL_ACTION, CL_RIDDLE, CL_HARD, CL_NORMAL, CL_EASY, CL_BEGINNER,
       CL_MAIN, CL_SUB, CL_OVAL, CL_N };
static const short s_cell[CL_N][4] = {
	{ 271, 412, 507, 483 }, { 167, 540, 606, 615 }, { 159, 668, 618, 744 }, { 188, 796, 583, 868 }, { 1630, 668, 1951, 744 },
	{ 884, 412, 1414, 483 }, { 894, 1055, 1408, 1125 }, { 1058, 540, 1256, 615 }, { 1007, 668, 1308, 744 }, { 1066, 796, 1249, 868 },
	{ 975, 922, 1322, 995 }, { 83, 1817, 1457, 1889 }, { 244, 1945, 1290, 2017 }, { 768, 1664, 1536, 1792 },
};
static const short s_cell_lang[4][CL_N][4] = {      // languages 2..5
	{ // French
		{ 177, 403, 599, 492 }, { 134, 531, 642, 624 }, { 12, 659, 760, 753 }, { 181, 787, 590, 877 },
		{ 1627, 659, 1953, 753 }, { 826, 403, 1472, 492 }, { 819, 1046, 1481, 1134 }, { 986, 531, 1327, 624 },
		{ 1000, 659, 1316, 753 }, { 1030, 787, 1282, 877 }, { 966, 913, 1333, 1004 }, { 122, 1808, 1411, 1898 },
		{ 126, 1936, 1407, 2026 }, { 768, 1664, 1536, 1792 },
	},
	{ // German
		{ 239, 403, 538, 492 }, { 222, 531, 553, 624 }, { 116, 659, 664, 753 }, { 149, 787, 618, 877 },
		{ 1659, 659, 1922, 753 }, { 875, 403, 1424, 492 }, { 884, 1046, 1418, 1134 }, { 1001, 531, 1312, 624 },
		{ 1000, 659, 1316, 753 }, { 1027, 787, 1289, 877 }, { 952, 913, 1341, 1004 }, { 121, 1808, 1413, 1898 },
		{ 93, 1936, 1441, 2026 }, { 768, 1664, 1536, 1792 },
	},
	{ // Italian
		{ 219, 403, 558, 492 }, { 158, 531, 619, 624 }, { 65, 659, 716, 753 }, { 190, 787, 577, 877 },
		{ 1684, 659, 1900, 753 }, { 843, 403, 1456, 492 }, { 850, 1046, 1447, 1134 }, { 986, 531, 1327, 624 },
		{ 980, 659, 1333, 753 }, { 1030, 787, 1282, 877 }, { 908, 913, 1389, 1004 }, { 61, 1808, 1474, 1898 },
		{ 86, 1936, 1449, 2026 }, { 768, 1664, 1536, 1792 },
	},
	{ // Spanish
		{ 206, 403, 569, 492 }, { 133, 531, 643, 624 }, { 60, 659, 720, 753 }, { 147, 787, 624, 877 },
		{ 1595, 659, 1989, 753 }, { 822, 403, 1476, 492 }, { 799, 1046, 1502, 1134 }, { 1026, 531, 1290, 624 },
		{ 1000, 659, 1316, 753 }, { 1051, 787, 1265, 877 }, { 908, 913, 1389, 1004 }, { 19, 1808, 1505, 1898 },
		{ 110, 1936, 1414, 2026 }, { 768, 1664, 1536, 1792 },
	},
};
static const char* const SHEET[6] = { NULL, "titleitems", "titleitems_f", "titleitems_g", "titleitems_i", "titleitems_s" };
static char s_pack[96];
static int s_items_lang = -1;        // the game's language when s_items was read
static int s_items_sheet;            // the language of the sheet itself: English when the other is missing

// The sheet of the game's language, read when that changes (the options are a screen of the title's).
static void items_language(void)
{
	int lang = ev_language();
	if (lang == s_items_lang)
		return;
	s_items_lang = lang;
	if (s_items_ok)
		tex_free(&s_items);
	s_items_sheet = lang >= 1 && lang <= 5 ? lang : 1;
	s_items_ok = load(s_pack, SHEET[s_items_sheet], &s_items);
	if (!s_items_ok && s_items_sheet != 1) {      // a pack without it: the English one, as before it was added
		s_items_sheet = 1;
		s_items_ok = load(s_pack, SHEET[1], &s_items);
	}
}

static const short* cell_at(int c)
{
	return s_items_sheet >= 2 ? s_cell_lang[s_items_sheet - 2][c] : s_cell[c];
}

bool titlemenu_init(const char* pack_dir)
{
	s_bg_ok = load(pack_dir, "start00", &s_bg);
	s_glow_ok = load(pack_dir, "titleglow", &s_glow);
	snprintf(s_pack, sizeof s_pack, "%s", pack_dir);
	s_boot_ok[0] = load(pack_dir, "boot0", &s_boot[0]);
	s_boot_ok[1] = load(pack_dir, "boot1", &s_boot[1]);
	s_movie_n = 0;
	for (int i = 0; i < 24; i++)
		if (movie_exists(MOVIE_FILE[i]))
			s_movie_msg[s_movie_n++] = i;
	return s_bg_ok;
}

static bool shown(int it)
{
	if (it == IT_EXIT)
		return false;           // a console's game has no such row
	if (it == IT_LOAD || it == IT_CONTINUE)
		return s_saves;
	if (it == IT_MOVIES)
		return s_movie_n > 0;
	return it != IT_VIEWER;     // the room viewer is a touch-screen row only
}

// The room viewer's row, only with "viewer 1" in debug.txt.
static bool s_viewer;
void titlemenu_viewer(bool on) { s_viewer = on; }

static bool listed(int it) { return shown(it) || (it == IT_VIEWER && s_viewer); }

void titlemenu_boot(void)
{
	s_screen = SC_BOOT;
	s_boot_pic = s_boot_ok[0] ? 0 : s_boot_ok[1] ? 1 : BOOT_CREDITS;
	s_boot_t = s_boot_b = s_boot_speed = 0.0f;
}

void titlemenu_no_boot(void)
{
	if (s_screen == SC_BOOT) {
		s_screen = SC_MENU;
	}
}

bool titlemenu_booting(void) { return s_screen == SC_BOOT; }

// The picture in from black as the title first comes up (0x496dd0's fade): over a second
static u64 s_menu_tick;

void titlemenu_reset(bool saves)
{
	s_menu_tick = 0;
	s_saves = saves;
	if (s_screen != SC_BOOT)             // the start-up screens run on into the menu
		s_screen = SC_MENU;
	s_sel = saves ? IT_CONTINUE : IT_NEW_GAME;
	s_idle = 0.0f;
}

// ---------------------------------------------------------------- input

static void go(int screen, int sel)
{
	s_screen = screen;
	s_sel = sel;
	s_idle = 0.0f;
}

int titlemenu_update(u32 down, float dt, int* action, int* riddle, const char** movie)
{
	s_idle = down ? 0.0f : s_idle + dt;
	s_glow_t += dt;
	if (s_glow_t >= 15.5f)
		s_glow_t -= 15.5f;
	if (s_screen == SC_BOOT) {
		// 0x405e90: in over a second, a second, out over a second; a key fades out in half a second
		s_boot_t += dt;
		if (s_boot_speed == 0.0f) {
			s_boot_b = s_boot_t < 1.0f ? s_boot_t : 1.0f;
			if (down & (PAD_CROSS | PAD_CIRCLE | PAD_START))
				s_boot_speed = 2.0f;
			else if (s_boot_t >= (s_boot_pic == BOOT_CREDITS ? 5.0f : 2.0f))   // the credits: 4 s to read
				s_boot_speed = 1.0f;
		} else {
			s_boot_b -= dt * s_boot_speed;
		}
		if (s_boot_speed > 0.0f && s_boot_b <= 0.0f) {
			s_boot_t = s_boot_b = s_boot_speed = 0.0f;
			if (++s_boot_pic == 1 && !s_boot_ok[1])
				s_boot_pic = BOOT_CREDITS;
			if (s_boot_pic > BOOT_CREDITS) {
				s_screen = SC_MENU;
				s_idle = 0.0f;
			}
		}
		return TM_NONE;
	}
	if (down & PAD_START)
		down |= PAD_CROSS;               // START chooses, as A does (it skips the logos above)
	int result = TM_NONE;
	bool up = down & PAD_UP, dn = down & PAD_DOWN;
	switch (s_screen) {
	case SC_MENU:
		if (up || dn) {
			int it = s_sel;
			do
				it = (it + (dn ? 1 : IT_N - 1)) % IT_N;
			while (!listed(it));
			s_sel = it;
			sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
		}
		if (down & PAD_CROSS) {
			switch (s_sel) {
			case IT_LOAD: result = TM_LOAD; break;
			case IT_CONTINUE: result = TM_CONTINUE; break;
			case IT_NEW_GAME:
				// 0x4976b0: NEW GAME goes to the scenarios, the last one played chosen
				sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
				go(SC_SCENARIO, s_wish ? 1 : 0);
				break;
			case IT_OPTIONS: result = TM_OPTIONS; break;
			case IT_MOVIES:
				sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
				s_movie_first = 0;
				go(SC_MOVIES, 0);
				break;
			case IT_EXIT: result = TM_EXIT; break;
			case IT_VIEWER: result = TM_VIEWER; break;
			}
		}
		// 0x4976b0: a minute without a key, then the opening movie (title event 8, menu event 0xc)
		if (s_idle > 60.0f && result == TM_NONE) {
			s_idle = 0.0f;
			result = TM_ATTRACT;
		}
		break;
	case SC_SCENARIO:
		if (up || dn) {
			s_sel ^= 1;
			sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
		}
		if (down & PAD_CROSS) {
			s_wish = s_sel == 1;
			s_step = 0;
			s_action_sel = 2;            // 0x496070: NORMAL
			sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
			go(SC_LEVELS, 0);
		} else if (down & PAD_CIRCLE) {
			sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
			go(SC_MENU, IT_NEW_GAME);
		}
		break;
	case SC_LEVELS: {
		int* sel = s_step == 0 ? &s_action_sel : &s_riddle_sel;
		int k = s_step == 0 ? 4 : 3;
		if (up || dn) {
			*sel = (*sel - 1 + (dn ? 1 : k - 1)) % k + 1;
			sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
		}
		if (down & PAD_CROSS) {
			if (s_step == 0 && !s_wish) {
				// 0x497bb0: on to the riddle level (Born From a Wish has none)
				s_step = 1;
				s_riddle_sel = 2;        // 0x495f60: NORMAL
				sfx_play(SFX_MENU_OK, 1.0f, 0.0f);
				s_idle = 0.0f;
			} else {
				*action = 4 - s_action_sel;
				*riddle = 3 - s_riddle_sel;
				result = s_wish ? TM_WISH : TM_NEW_GAME;    // the caller plays the game start sound
			}
		} else if (down & PAD_CIRCLE) {
			sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
			if (s_step == 1)
				s_step = 0;
			else
				go(SC_SCENARIO, s_wish ? 1 : 0);
		}
		// 60 seconds without a key: back to the menu (0x495fc0)
		if (s_idle > 60.0f) {
			sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
			go(SC_MENU, IT_NEW_GAME);
		}
		break;
	}
	case SC_MOVIES:
		if ((up || dn) && s_movie_n) {
			s_sel = (s_sel + (dn ? 1 : s_movie_n - 1)) % s_movie_n;
			sfx_play(SFX_MENU_MOVE, 1.0f, 0.0f);
		}
		if ((down & PAD_CROSS) && s_movie_n) {
			*movie = MOVIE_FILE[s_movie_msg[s_sel]];
			result = TM_MOVIE;
		} else if (down & PAD_CIRCLE) {
			sfx_play(SFX_MENU_CANCEL, 1.0f, 0.0f);
			go(SC_MENU, IT_MOVIES);
		}
		break;
	}
	if (s_screen == SC_MOVIES) {
		if (s_sel < s_movie_first)
			s_movie_first = s_sel;
		if (s_sel >= s_movie_first + 8)
			s_movie_first = s_sel - 7;
	}
	return result;
}

// ---------------------------------------------------------------- the screen

// 0x496280 and the level screens: grey (0x7f, PS2 units, doubled) at alpha 0x70, the chosen one at
// full alpha a pixel up and left; the small font (0x47f350)
static void item(float x, float y, const char* s, bool chosen, float bright)
{
	u32 g = (u32)(254 * bright) & 0xff;
	u32 c = g << 24 | g << 16 | g << 8;
	font_text(FONT_SMALL, x, y, s, FONT_CENTER, c | 0xe0, c | 0xe0);
	if (chosen)
		font_text(FONT_SMALL, x - 1, y - 1, s, FONT_CENTER, c | 0xff, c | 0xff);
}

// A word from the sheet centred on x with its top at y, in the PC's 512 x 448 screen, a texel of the
// original 512 sheet a unit. The chosen one lies over the oval, the PC's cell for it whole (0x88e828 entry 11:
// 192..384 by 416..448, drawn 192 wide), its light fading out inside; wider only for the longer words.
static void cell(int c, float x, float y, float wide, u32 rgb, u32 a)
{
	const short* r = cell_at(c);
	float w = wide > 0.0f ? wide : (r[2] - r[0]) / 4.0f, h = (r[3] - r[1]) / 4.0f;
	float cy = y + 12.0f;
	float x0 = 200.0f + (x - w * 0.5f - 256.0f) * 0.625f, x1 = 200.0f + (x + w * 0.5f - 256.0f) * 0.625f;
	float y0 = 120.0f + (cy - h * 0.5f - 256.0f) * 0.46875f, y1 = 120.0f + (cy + h * 0.5f - 256.0f) * 0.46875f;
	u32 k = rgb | a;
	const u32 col[4] = { k, k, k, k };
	font_quad_px(&s_items, x0, y0, x1, y1, r[0] / 2048.0f, r[1] / 2048.0f, r[2] / 2048.0f, r[3] / 2048.0f, col);
}

// 0x4960d0: once a game has been finished (0x1dbeb85, the count of clears) NEW GAME's red and green are half
// as strong again, (192, 192, 128) for the others' (128, 128, 128) in 0x88e834. 0x49eb50 doubles that after the
// texture (D3DTOP_MODULATE2X), which turns the greys of the original's letters yellow. The Enhanced Edition's
// are all but white and would clip back to white, so here the blue goes down instead: the same 3 to 2.
static bool s_cleared;
void titlemenu_cleared(bool on) { s_cleared = on; }

static void pic_item(int c, float x, float y, bool chosen, float bright)
{
	u32 g = (u32)(255 * bright) & 0xff, a = (u32)(255 * bright) & 0xff;
	u32 white = g << 24 | g << 16 | g << 8;
	const short* r = cell_at(c);
	float w = (r[2] - r[0]) / 4.0f;
	if (chosen)
		cell(CL_OVAL, x, y, w * 1.83f > 192.0f ? w * 1.83f : 192.0f, white, a / 2);
	if (c == CL_NEW_GAME && s_cleared)
		white = g << 24 | g << 16 | (g * 2 / 3) << 8;
	cell(c, x, y, 0.0f, white, chosen ? a : a * 7 / 8);
}

// One screen: every row on the picture, as the PC draws them, the chosen one again at full alpha a
// pixel up and left (item). Coordinates in the PC's 512 x 448 screen.
static MapDrawFn s_panel_draw;

#ifndef SH2_VERSION
#define SH2_VERSION "dev"
#endif

// Whether the menu's words are the sheet's pictures; else the menus are option_msg_?.mes' text, as 0x496280,
// 0x4968c0, 0x496490 and 0x497fc0 draw them in every language.
#define TEXT_STEP 26                 // the PC's rows are 22 apart; the Vita's glyphs are taller (font.c GLYPH_TALL)
static bool pictures(void)
{
	items_language();
	return s_items_ok;
}

static void draw_vita(float bright)
{
	if (s_screen == SC_MOVIES && s_panel_draw) {
		// the options' panel and rows (optmenu.c): the port's list, the PC's own screen not being ported
		optmenu_panel(s_panel_draw, msg(210, "Movie Menu"));
		int first = s_sel - 5 < 0 ? 0 : s_sel - 5;
		if (first + 11 > s_movie_n)
			first = s_movie_n - 11 < 0 ? 0 : s_movie_n - 11;
		for (int i = first; i < s_movie_n && i < first + 11; i++) {
			bool on = i == s_sel;
			u32 c = on ? 0xfefefeffu : 0xa8a8a8ffu;
			const char* m = msg(214 + s_movie_msg[i], MOVIE_FILE[s_movie_msg[i]]);
			int y = 79 + 31 * (i - first);
			if (on)
				font_text(FONT_BIG, 258, y + 2, m, FONT_CENTER, 0x000000c0u, 0x000000c0u);
			font_text(FONT_BIG, 256, y, m, FONT_CENTER, c, c);
		}
		return;
	}
	if (s_screen == SC_MENU) {
		// the port's own: the build's version in the screen's bottom left corner (VERSION, via the Makefile)
		u32 g = 0x80808000u | (u32)(0xa0 * (bright < 0.0f ? 0.0f : bright > 1.0f ? 1.0f : bright));
		// text space x -64 and y 512 are the screen's left and bottom edges (font.c: 400 x 240
		// layout pixels, the 4:3 picture 320 of them): about 4 of those pixels in from each
		font_text(FONT_SMALL, -58.0f, 474.0f, "v" SH2_VERSION, FONT_LEFT, g, g);
	}
	if (pictures()) {
		static const int MENU[5] = { CL_LOAD, CL_CONTINUE, CL_NEW_GAME, CL_OPTIONS, CL_MOVIES };
		static const int LV[4] = { CL_HARD, CL_NORMAL, CL_EASY, CL_BEGINNER };
		switch (s_screen) {
		case SC_MENU:
			for (int it = 0; it < IT_N; it++)
				if (listed(it) && it < 5)
					pic_item(MENU[it], 256, 332 + 24 * it, it == s_sel, bright);
				else if (listed(it))
					item(256, 332 + 24 * it, "Room viewer (debug)", it == s_sel, bright);
			return;
		case SC_SCENARIO:
			pic_item(CL_MAIN, 256, 324, s_sel == 0, bright);
			pic_item(CL_SUB, 256, 357, s_sel == 1, bright);
			return;
		case SC_LEVELS:
			if (s_wish) {
				pic_item(CL_ACTION, 256, 290, true, bright);
				for (int i = 0; i < 4; i++)
					pic_item(LV[i], 256, 322 + 22 * i, s_action_sel == i + 1, bright);
			} else {
				pic_item(CL_ACTION, 128, 290, s_step == 0, bright);
				pic_item(CL_RIDDLE, 384, 290, s_step == 1, bright);
				for (int i = 0; i < 4; i++)
					pic_item(LV[i], 128, 322 + 22 * i, s_step == 0 && s_action_sel == i + 1, bright);
				for (int i = 0; i < 3; i++)
					pic_item(LV[i], 384, 322 + 22 * i, s_step == 1 && s_riddle_sel == i + 1, bright);
			}
			return;
		default:
			break;
		}
	}
	switch (s_screen) {
	case SC_MENU:
		// 0x496280: LOAD 284, CONTINUE 306, NEW GAME 328, OPTIONS 350, MOVIES 372, EXIT 394, each
		// at its own place whether the ones above show or not, centred on x 256; the room viewer
		// (debug.txt) below them
		// Over the Enhanced Edition's title (s_glow a canvas of the whole picture) the rows stand where the
		// pictures do, clear of its lower logo.
		for (int it = 0; it < IT_N; it++)
			if (listed(it))
				item(256, s_glow_ok && s_glow.height >= 512 ? 328 + TEXT_STEP * it : 284 + 22 * it,
				     it == IT_VIEWER ? "Room viewer (debug)" : msg(238 + it, "?"), it == s_sel, bright);
		break;
	case SC_SCENARIO:
		// 0x4968c0: MAIN SCENARIO at (234, 324), SUB SCENARIO at (234, 350)
		item(234, 324, msg(252, "MAIN SCENARIO"), s_sel == 0, bright);
		item(234, 350, msg(253, "SUB SCENARIO"), s_sel == 1, bright);
		break;
	case SC_LEVELS:
		if (s_wish) {
			// 0x496490, Born From a Wish: ACTION LEVEL alone on x 256, its title lit
			item(256, 290, msg(246, "ACTION LEVEL"), true, bright);
			for (int i = 0; i < 4; i++)
				item(256, 322 + TEXT_STEP * i, msg(248 + i, "?"), s_action_sel == i + 1, bright);
		} else {
			// 0x496490 (step 0) / 0x497fc0 (step 1): ACTION LEVEL's four on x 128, RIDDLE LEVEL's
			// three on x 384, titles at y 290 and the levels from 322, 22 apart; the column being
			// chosen has its title and its level lit
			item(128, 290, msg(246, "ACTION LEVEL"), s_step == 0, bright);
			item(384, 290, msg(247, "RIDDLE LEVEL"), s_step == 1, bright);
			for (int i = 0; i < 4; i++)
				item(128, 322 + TEXT_STEP * i, msg(248 + i, "?"), s_step == 0 && s_action_sel == i + 1, bright);
			for (int i = 0; i < 3; i++)
				item(384, 322 + TEXT_STEP * i, msg(248 + i, "?"), s_step == 1 && s_riddle_sel == i + 1, bright);
		}
		break;
	case SC_MOVIES: {
		// The port's: the PC's own Movie Menu screen is not ported yet. Its title and up to nine
		// movies around the chosen one, in the menu's style.
		item(256, 230, msg(210, "Movie Menu"), false, bright);
		int first = s_sel - 4 < 0 ? 0 : s_sel - 4;
		if (first + 9 > s_movie_n)
			first = s_movie_n - 9 < 0 ? 0 : s_movie_n - 9;
		for (int i = first; i < s_movie_n && i < first + 9; i++)
			item(256, 262 + 22 * (i - first), msg(214 + s_movie_msg[i], MOVIE_FILE[s_movie_msg[i]]), i == s_sel,
			     bright);
		break;
	}
	}
}

// The credits page (BOOT_CREDITS), on the PC's 512 x 448 screen, white at brightness c over black
static void boot_credits(u32 c)
{
	if (!font_ready())
		return;
	u32 w = c << 24 | c << 16 | c << 8 | 0xff;
	u32 g = (c * 160 / 255) << 24 | (c * 160 / 255) << 16 | (c * 160 / 255) << 8 | 0xff;
	font_text(FONT_BIG, 256, 100, "AI-assisted port by AngeloGalav", FONT_CENTER, w, w);
	font_text(FONT_SMALL, 256, 132, "github.com/AngeloGalav", FONT_CENTER, g, g);
	font_text(FONT_BIG, 256, 186, "Based on the work of:", FONT_CENTER, w, w);
	font_text(FONT_BIG, 256, 224, "ankushKun's SH2 3DS port", FONT_CENTER, w, w);
	font_text(FONT_SMALL, 256, 252, "github.com/ankushKun/sh23ds", FONT_CENTER, g, g);
	font_text(FONT_BIG, 256, 286, "Silent Hill 2: Enhanced Edition", FONT_CENTER, w, w);
	font_text(FONT_SMALL, 256, 314, "github.com/elishacloud/Silent-Hill-2-Enhancements", FONT_CENTER, g, g);
	font_text(FONT_BIG, 256, 348, "Rinnegatamante's vitaGL", FONT_CENTER, w, w);
	font_text(FONT_SMALL, 256, 376, "github.com/Rinnegatamante/vitaGL", FONT_CENTER, g, g);
}

bool titlemenu_draw_top(MapDrawFn draw, float bright)
{
	if (s_screen == SC_BOOT) {
		float b = s_boot_b < 0.0f ? 0.0f : s_boot_b > 1.0f ? 1.0f : s_boot_b;
		u32 c = (u32)(b * 255.0f) & 0xff;
		if (s_boot_pic == BOOT_CREDITS) {
			boot_credits(c);
			return true;
		}
		if (!draw || !s_boot_ok[s_boot_pic])
			return true;
		MapVert v[6] = { { 40, 0, 0, 0 }, { 360, 0, 1, 0 }, { 360, 240, 1, 1 },
		                 { 40, 0, 0, 0 }, { 360, 240, 1, 1 }, { 40, 240, 0, 1 } };
		draw(&s_boot[s_boot_pic], v, 6, c << 24 | c << 16 | c << 8 | 0xff);
		return true;
	}
	if (s_bg_ok && draw) {
		// 0x496dd0: start00 over the whole 4:3 picture; the Vita's fills the screen (ui.py)
		if (!s_menu_tick)
			s_menu_tick = sys_time();
		float in = (float)(sys_time() - s_menu_tick) / (float)SYS_SECOND;
		bright *= in < 1.0f ? in : 1.0f;
		u32 b = (u32)(bright * 255.0f) & 0xff;
		bool wide = s_bg.width == 2 * s_bg.height;
		float bx0 = wide ? 0.0f : 40.0f, bx1 = wide ? 400.0f : 360.0f;
		MapVert v[6] = { { bx0, 0, 0, 0 }, { bx1, 0, 1, 0 }, { bx1, 240, 1, 1 },
		                 { bx0, 0, 0, 0 }, { bx1, 240, 1, 1 }, { bx0, 240, 0, 1 } };
		draw(&s_bg, v, 6, b << 24 | b << 16 | b << 8 | 0xff);
		if (s_glow_ok) {
			// 0x496dd0 / 0x496a10: start01's white logo at (-257, -103)-(255, -19) of the 512x448
			// screen, its colour from (255, 255, 255, 128) to (38, 38, 38, 8) and back over 15.5 s
			float f = sinf(s_glow_t / 15.5f * 3.14159265f);
			float c = 255.0f + (38.0f - 255.0f) * f, a = (128.0f + (8.0f - 128.0f) * f) * 2.0f;
			u32 cc = (u32)(c * bright) & 0xff, aa = (u32)(a > 255.0f ? 255.0f : a) & 0xff;
			float y0 = 120.0f - 103.0f * 240.0f / 448.0f, y1 = 120.0f - 19.0f * 240.0f / 448.0f;
			float x0 = 200.0f - 257.0f * 0.625f, x1 = 200.0f + 255.0f * 0.625f, t1 = 96.0f / 128.0f;
			if (s_glow.height >= 512)     // the Vita's: a canvas of the whole picture (ui.py)
				x0 = bx0, x1 = bx1, y0 = 0.0f, y1 = 240.0f, t1 = 1.0f;
			MapVert g[6] = { { x0, y0, 0, 0 }, { x1, y0, 1, 0 }, { x1, y1, 1, t1 },
			                 { x0, y0, 0, 0 }, { x1, y1, 1, t1 }, { x0, y1, 0, t1 } };
			draw(&s_glow, g, 6, cc << 24 | cc << 16 | cc << 8 | aa);
		}
	}
	if (!font_ready())
		return s_bg_ok;
	s_panel_draw = draw;
	draw_vita(bright);
	return s_bg_ok;
}
