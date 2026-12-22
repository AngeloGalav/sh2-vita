#include "lists.h"
#include "font.h"
#include "map.h"
#include <stdio.h>
#include <string.h>

#define MAX_ROWS 80
#define ROWS_SHOWN 11

typedef struct {
	bool on;
	char title[192];             // a stage program's question can be long
	char rows[MAX_ROWS][72];     // the other languages' rows run longer than the English ones
	int n;
	const int* sel;
} List;

static List s_lists[LIST_N];
static struct { char name[2][40], line[2][160]; const int* sel; } s_ch;
static char s_box[700], s_panel[512];

void lists_show(int id, const char* title, const char* const* rows, int n, const int* sel)
{
	List* l = &s_lists[id];
	l->on = true;
	snprintf(l->title, sizeof l->title, "%s", title ? title : "");
	l->n = n > MAX_ROWS ? MAX_ROWS : n;
	for (int i = 0; i < l->n; i++)
		snprintf(l->rows[i], sizeof l->rows[i], "%s", rows[i] ? rows[i] : "");
	l->sel = sel;
}

void lists_close(int id) { s_lists[id].on = false; }

void lists_choices(const char* const* names, const char* const* lines, const int* sel)
{
	s_ch.sel = sel;
	for (int i = 0; sel && i < 2; i++) {
		snprintf(s_ch.name[i], sizeof s_ch.name[i], "%s", names[i]);
		snprintf(s_ch.line[i], sizeof s_ch.line[i], "%s", lines[i]);
	}
}

void lists_box(const char* text)
{
	size_t n = text ? strcspn(text, "\f") : 0;     // a message's first page
	snprintf(s_box, sizeof s_box, "%.*s", (int)n, n ? text : "");
}

void lists_panel(const char* text) { snprintf(s_panel, sizeof s_panel, "%s", text ? text : ""); }

// ---------------------------------------------------------------- drawing
// With the game's text, in the PC menus' way of a chosen row at full alpha 2 up and 2 left (0x407310),
// with no words for the buttons, as on the PC.

static void txt(int f, float x, float y, const char* s, int align, u32 c)
{
	font_text(f, x + 2, y + 2, s, align, 0x000000c0u, 0x000000c0u);
	font_text(f, x, y, s, align, c, c);
}

// The stage programs' panels name their buttons by letter: the Vita's names take their place
static void draw_panel(const char* in_)
{
	// no lines of keys ("D-pad: floor  A: press  B: leave", "A: next"): the player knows the buttons
	static char body[sizeof s_panel];
	snprintf(body, sizeof body, "%s", in_);
	for (char* ln = body; ln && *ln; ) {
		char* e = strchr(ln, '\n');
		int n = e ? (int)(e - ln) : (int)strlen(ln);
		char one[96];
		snprintf(one, sizeof one, "%.*s", n < 95 ? n : 95, ln);
		if (strstr(one, "A: ") || strstr(one, "D-pad: ") || strstr(one, "Left/Right: ") || strstr(one, "Up/Down: ") ||
		    strstr(one, "Left stick")) {
			const char* rest = e ? e + 1 : ln + n;
			memmove(ln, rest, strlen(rest) + 1);
			continue;
		}
		ln = e ? e + 1 : NULL;
	}
	for (char* t = body + strlen(body); t > body && (t[-1] == '\n' || t[-1] == ' '); )
		*--t = 0;
	const char* in = body;
	if (!*in)
		return;
	static const struct { char from; const char* to; } B[4] = { { 'A', "Cross" }, { 'B', "Circle" }, { 'X', "Triangle" }, { 'Y', "Square" } };
	static char out[sizeof s_panel + 64];
	size_t n = 0;
	for (const char* p = in; *p && n + 10 < sizeof out; p++) {
		const char* to = NULL;
		bool start = p == in || p[-1] == ' ' || p[-1] == '\n' || p[-1] == '/';
		for (int i = 0; start && i < 4; i++)
			if (*p == B[i].from && (p[1] == ':' || p[1] == '/'))
				to = B[i].to;
		if (to)
			n += (size_t)snprintf(out + n, sizeof out - n, "%s", to);
		else
			out[n++] = *p;
	}
	out[n] = 0;
	// as the game's messages (draw_message_top): the big font, its block centred at the bottom, without the
	// old console's blank lines and indents
	static char msg[sizeof out];
	int m = 0, lines = 0;
	for (const char* ln = out; *ln;) {
		while (*ln == ' ')
			ln++;
		const char* e = strchr(ln, '\n');
		int len = e ? (int)(e - ln) : (int)strlen(ln);
		if (len) {
			m += snprintf(msg + m, sizeof msg - m, "%s%.*s", lines ? "\n" : "", len, ln);
			lines++;
		}
		ln = e ? e + 1 : ln + len;
	}
	if (!lines)
		return;
	int h = font_line_height(FONT_BIG);
	float y = 476.0f - (float)((lines + 4) * h / 2);
	if (lines > 3)
		y -= (float)((lines - 3) * h / 2);
	txt(FONT_BIG, 256.0f - (font_width(FONT_BIG, msg) + 2.0f) * 0.5f, y, msg, FONT_LEFT, 0xfefefeffu);
}

void lists_draw(void)
{
	if (!font_ready())
		return;
	const u32 full = 0xfefefeffu, soft = 0xfefefec0u, dark = 0x808080c0u;
	const List* l = s_lists[LIST_CHOICE].on ? &s_lists[LIST_CHOICE] : s_lists[LIST_MEMOS].on ? &s_lists[LIST_MEMOS] : NULL;
	if (s_ch.sel) {
		for (int i = 0; i < 2; i++) {
			bool on = *s_ch.sel == i;
			float x = i ? 0x170 : 0x90;
			txt(FONT_BIG, x - (on ? 2 : 0), 0x130 - (on ? 2 : 0), s_ch.name[i], FONT_CENTER, on ? full : soft);
			FontFit f;
			font_fit_px(s_ch.line[i], 140.0f, 3, false, &f);
			for (int k = 0; k < f.n && k < FONT_FIT_LINES; k++)
				txt(FONT_SMALL, x, 0x150 + 24 * k, f.line[k], FONT_CENTER, on ? 0xc8c8c8ffu : dark);
		}
	} else if (l) {
		int sel = l->sel ? *l->sel : 0, first = sel >= ROWS_SHOWN ? sel - ROWS_SHOWN + 1 : 0;
		if (l->title[0])
			txt(FONT_BIG, 256, 0x1e, l->title, FONT_CENTER, full);
		for (int i = first; i < l->n && i < first + ROWS_SHOWN; i++) {
			int d = i == sel ? 2 : 0;
			txt(FONT_BIG, 256 - d, 0x50 + 0x1c * (i - first) - d, l->rows[i], FONT_CENTER, d ? full : soft);
		}
	} else if (s_box[0]) {
		txt(FONT_BIG, 256, 0x1e, s_box, FONT_CENTER, full);
	} else if (s_panel[0] && !map_is_open()) {
		draw_panel(s_panel);
	}
}
