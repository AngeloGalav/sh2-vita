#include "nodata.h"
#include "nodata_font.h"
#include "vita/gfx.h"
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

// Files every finished pack has, one or more from each of the packer's main steps
// (tools/sh2conv/pack.py). The first is the one the folders below are searched for.
static const char* const s_need[] = {
	"ui/font.bin",            // ui (ui.py), read before anything is drawn
	"ui/font.t3x",
	"ui/title.t3x",
	"bg/ap/rooms.txt",        // rooms
	"chr/jms/hll_jms.s3c",    // james
	"sound/se/se.bnk",        // sound
};
#define NEED (int)(sizeof s_need / sizeof s_need[0])

// Where the pack ends up when it is copied one folder off, or with a folder the packer made round it
static const char* const s_elsewhere[] = {
	"ux0:data/sh2-vita/sh2-vita",
	"ux0:data/sh2-vita/3ds/sh2-vita",
	"ux0:data/3ds/sh2-vita",
	"ux0:data/out/sh2-vita",
	"ux0:data/sh2-vita/out/sh2-vita",
	"ux0:data/pack",
	"ux0:data/sh2-vita/pack",
	"ux0:sh2-vita",
	"ur0:data/sh2-vita",
	"uma0:data/sh2-vita",
};
#define ELSEWHERE (int)(sizeof s_elsewhere / sizeof s_elsewhere[0])

#define GUIDE_URL "github.com/AngeloGalav/sh2-vita"

// 0xRRGGBB
#define C_TEXT 0xdadada
#define C_TEXT2 0xc4c4c4
#define C_HI 0xf2f2f2
#define C_DIM 0x9a9a9a
#define C_LABEL 0x8a8d90
#define C_RED_HI 0xe2363c

// In text, a change of style: back to the paragraph's own, or the addresses' (VT323, bright)
#define BASE "\x01"
#define MONO "\x02"

#define LIST_NAME "files.txt"       // every file of the pack, one per line, written last by the packer
#define W 480                       // half the display's size each way, shown at twice its own
#define H 272
#define SIDE 512
#define LEFT 40
#define ROW 18
#define LIST_TOP 58
#define ROWS 10
#define FADE_IN 60                  // frames from black
#define FADE_OUT 18

typedef struct {
	int style;
	u32 rgb;
} Ink;

enum { KIND_NONE, KIND_ELSEWHERE, KIND_INCOMPLETE };

static Texture s_page;
static char* s_list;             // LIST_NAME, read whole; the paths below point into it
static const char** s_missing;   // what the card lacks, folder by folder
static int s_nmissing;
static int s_listed;             // files in LIST_NAME, 0 without one (a pack from an older packer)

static bool has_file(const char* dir, const char* file)
{
	char path[192];
	snprintf(path, sizeof path, "%s/%s", dir, file);
	struct stat st;
	return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

// The length of a path's folder part, 0 at the pack's root
static int dirlen(const char* p)
{
	const char* e = strrchr(p, '/');
	return e ? (int)(e - p) : 0;
}

// Folder by folder, then by name, so each folder is read once
static int cmp_path(const void* a, const void* b)
{
	const char *p = *(const char* const*)a, *q = *(const char* const*)b;
	int lp = dirlen(p), lq = dirlen(q);
	int c = strncmp(p, q, (size_t)(lp < lq ? lp : lq));
	if (!c)
		c = lp - lq;
	return c ? c : strcmp(p + lp, q + lq);
}

static int cmp_name(const void* a, const void* b)
{
	return strcasecmp(*(const char* const*)a, *(const char* const*)b);   // the card ignores case
}

// LIST_NAME against the card: each folder's names read once with readdir, which is far quicker on
// the card than a stat per file. False without the list.
static bool scan(const char* pack_dir)
{
	char path[256];
	snprintf(path, sizeof path, "%s/" LIST_NAME, pack_dir);
	FILE* f = sys_open(path, "rb");
	if (!f)
		return false;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	rewind(f);
	s_list = n > 0 ? malloc((size_t)n + 1) : NULL;
	if (!s_list || fread(s_list, 1, (size_t)n, f) != (size_t)n) {
		fclose(f);
		free(s_list);
		s_list = NULL;
		return false;
	}
	fclose(f);
	s_list[n] = 0;
	int cap = 1;
	for (long i = 0; i < n; i++)
		cap += s_list[i] == '\n';
	const char** all = malloc(cap * sizeof *all);
	s_missing = malloc(cap * sizeof *s_missing);
	if (!all || !s_missing) {
		free(all);
		return false;
	}
	int nall = 0;
	for (char* p = s_list; *p;) {
		char* e = strchr(p, '\n');
		if (e)
			*e = 0;
		size_t len = strlen(p);
		if (len && p[len - 1] == '\r')
			p[len - 1] = 0;
		if (*p && *p != '#')
			all[nall++] = p;
		if (!e)
			break;
		p = e + 1;
	}
	qsort(all, nall, sizeof *all, cmp_path);

	char** names = NULL;
	int nnames = 0, capnames = 0;
	const char* dir = NULL;
	for (int i = 0; i < nall; i++) {
		int dl = dirlen(all[i]);
		if (!dir || dirlen(dir) != dl || strncmp(dir, all[i], (size_t)dl)) {
			for (int k = 0; k < nnames; k++)
				free(names[k]);
			nnames = 0;
			dir = all[i];
			snprintf(path, sizeof path, dl ? "%s/%.*s" : "%s", pack_dir, dl, all[i]);
			DIR* d = opendir(path);
			struct dirent* e;
			while (d && (e = readdir(d))) {
				if (nnames == capnames) {
					char** more = realloc(names, (capnames = capnames * 2 + 64) * sizeof *names);
					if (!more)
						break;
					names = more;
				}
				if ((names[nnames] = strdup(e->d_name)))
					nnames++;
			}
			if (d)
				closedir(d);
			qsort(names, nnames, sizeof *names, cmp_name);
		}
		const char* base = all[i] + dl + (dl ? 1 : 0);
		if (!nnames || !bsearch(&base, names, nnames, sizeof *names, cmp_name))
			s_missing[s_nmissing++] = all[i];
	}
	for (int k = 0; k < nnames; k++)
		free(names[k]);
	free(names);
	free(all);
	s_listed = nall;
	return true;
}

// ---------------------------------------------------------------- drawing into the page

static void blend(int x, int y, u32 rgb, int a)
{
	if (a <= 0 || x < 0 || y < 0 || x >= W || y >= H)
		return;
	u8* p = s_page.pixels + (y * SIDE + x) * 4;
	for (int i = 0; i < 3; i++)
		p[i] = (u8)(((rgb >> (16 - 8 * i) & 255) * a + p[i] * (255 - a) + 127) / 255);
}

static void rect(int x, int y, int w, int h, u32 rgb, int a)
{
	for (int j = y; j < y + h; j++)
		for (int i = x; i < x + w; i++)
			blend(i, j, rgb, a);
}

static void page_clear(void)
{
	for (int i = 0; i < SIDE * SIDE; i++)
		memcpy(s_page.pixels + i * 4, (const u8[4]){ 0, 0, 0, 255 }, 4);
}

static const NdGlyph* glyph(int style, int c)
{
	if (c < ND_FIRST || c > ND_LAST)
		c = '?';
	return &nd_font[style].glyph[c - ND_FIRST];
}

static int kern(int style, int a, int b)
{
	const NdFont* f = &nd_font[style];
	for (int i = 0; i < f->nkern; i++)
		if (f->kern[i].a == a && f->kern[i].b == b)
			return f->kern[i].k;
	return 0;
}

// Sets t[0..n) from x8 (1/ND_SUB pixel) on baseline y, following the style changes in it (ink
// carries the style from run to run), track 1/ND_SUB pixels apart, and draws it if draw is set; the
// advance in 1/ND_SUB pixel either way.
static int run(bool draw, int x8, int y, const char* t, int n, Ink* ink, Ink base, int track)
{
	int pen = 0, prev = 0;
	for (int i = 0; i < n; i++) {
		int c = (u8)t[i];
		if (c == 1 || c == 2) {
			*ink = c == 1 ? base : (Ink){ ND_MONO, C_HI };
			prev = 0;
			continue;
		}
		if (prev)
			pen += kern(ink->style, prev, c);
		const NdGlyph* g = glyph(ink->style, c);
		int gx = (x8 + pen + ND_SUB / 2) / ND_SUB + g->x, gy = y + g->y;
		for (int k = 0; draw && k < g->w * g->h; k++)
			blend(gx + k % g->w, gy + k / g->w, ink->rgb, (nd_bits[g->off + k / 2] >> (k & 1) * 4 & 15) * 17);
		pen += g->adv + track;
		prev = c;
	}
	return pen;
}

static void text(int style, int x, int y, u32 rgb, const char* t, int track)
{
	Ink ink = { style, rgb };
	run(true, x * ND_SUB, y, t, (int)strlen(t), &ink, ink, track);
}

// A paragraph wrapped at maxw, its baselines lh apart from y; the baseline after its last line
static int para(int x, int y, int maxw, int lh, int style, u32 rgb, const char* t)
{
	Ink base = {style, rgb}, ink = base;
	int pen = 0;
	while (*t) {
		const char* w = t;
		while (*t && *t != ' ' && *t != '\n')
			t++;
		Ink probe = ink;
		int ww = run(false, 0, 0, w, (int)(t - w), &probe, base, 0);
		int space = pen ? glyph(ink.style, ' ')->adv + (ink.style == ND_MONO ? 0 : ND_SUB) : 0;   // airier
		if (pen && pen + space + ww > maxw * ND_SUB)
			y += lh, pen = space = 0;
		pen += space;
		pen += run(true, x * ND_SUB + pen, y, w, (int)(t - w), &ink, base, 0);
		if (*t == '\n')
			y += lh, pen = 0;
		if (*t)
			t++;
	}
	return y + lh;
}

static void heading(const char* title)
{
	for (int j = 0; j < 3; j++)              // a small grid of red squares
		for (int i = 0; i < 3; i++)
			rect(LEFT + i * 3, 25 + j * 3, 2, 2, C_RED_HI, (i + j) & 1 ? 150 : 255);
	text(ND_LABEL, LEFT + 18, 34, C_LABEL, "SILENT HILL 2", 4 * ND_SUB);
	if (title)
		text(ND_TITLE, LEFT - 1, 76, C_TEXT, title, ND_SUB);
}

static void page_main(const char* pack_dir, int kind, const char* found)
{
	const int x = LEFT, w = W - 2 * LEFT;
	char line[200];
	page_clear();
	if (kind == KIND_ELSEWHERE) {
		heading("WRONG FOLDER");
		para(x, 104, w, 19, ND_ITALIC, C_DIM, "The game data is on the memory card, but not in the folder the game reads.");
		text(ND_LABEL, x, 158, C_LABEL, "FOUND", 2 * ND_SUB);
		snprintf(line, sizeof line, "%s/", found);
		text(ND_MONO, x + 76, 158, C_HI, line, 0);
		text(ND_LABEL, x, 182, C_LABEL, "MOVE TO", 2 * ND_SUB);
		snprintf(line, sizeof line, "%s/", pack_dir);
		text(ND_MONO, x + 76, 182, C_HI, line, 0);
		para(x, 212, w, 18, ND_BODY, C_TEXT2, "Move it with VitaShell, and keep any save*.dat files already there.");
	} else if (kind == KIND_INCOMPLETE) {
		heading("INCOMPLETE");
		snprintf(line, sizeof line, "Some of it is missing from " MONO "%s/" BASE ". The copy or the packer stopped "
		         "before the end.", pack_dir);
		int y = para(x, 104, w, 19, ND_ITALIC, C_DIM, line) + 14;
		text(ND_LABEL, x, y, C_LABEL, "MISSING", 2 * ND_SUB);
		if (s_listed)
			snprintf(line, sizeof line, "%d of %d files", s_nmissing, s_listed);
		else
			snprintf(line, sizeof line, "%d key file%s", s_nmissing, s_nmissing == 1 ? "" : "s");
		text(ND_MONO, x + 76, y, C_HI, line, 0);
		para(x, y + 30, w, 18, ND_BODY, C_TEXT2, "Copy the whole pack to the folder again. Back up your save*.dat files first.");
		text(ND_MONO, x + 150, 256, C_DIM, "TRIANGLE Missing files", 0);
	} else {
		heading("NO GAME DATA");
		para(x, 104, w, 19, ND_ITALIC, C_DIM,
		     "The game itself comes from your own PC copy, converted once on a computer.");
		static const char* const steps[] = {
			"Follow the steps to convert it:\n" MONO GUIDE_URL,
			"Copy what is in the folder it makes to " MONO "ux0:data/sh2-vita/",
			"Start the game again",
		};
		int y = 154;
		for (int i = 0; i < 3; i++) {
			text(ND_MONO, x, y, C_RED_HI, (const char[2]){ (char)('1' + i), 0 }, 0);
			y = para(x + 20, y, w - 20, 20, ND_BODY, C_TEXT2, steps[i]) + 4;
		}
	}
	text(ND_MONO, x, 256, C_DIM, "START Close", 0);
	tex_changed(&s_page);
}

static void page_list(int from)
{
	char line[64];
	page_clear();
	heading(NULL);
	for (int i = from; i < s_nmissing && i < from + ROWS; i++) {
		size_t n = strlen(s_missing[i]);     // a long path keeps its end
		snprintf(line, sizeof line, "%s%s", n > 48 ? ".." : "", s_missing[i] + (n > 48 ? n - 48 : 0));
		text(ND_MONO, LEFT, LIST_TOP + ROW / 2 + (i - from) * ROW, C_TEXT2, line, 0);
	}
	snprintf(line, sizeof line, "%d-%d of %d", from + 1, from + ROWS < s_nmissing ? from + ROWS : s_nmissing, s_nmissing);
	text(ND_MONO, W - LEFT - 110, 34, C_DIM, line, 0);
	text(ND_MONO, LEFT, 256, C_DIM, "START Close   CIRCLE Back   UP, DOWN, L, R Scroll", 0);
	tex_changed(&s_page);
}

static void show(float bright)
{
	u32 b = (u32)(bright * 255.0f);
	gfx_begin();
	gfx_clear(0xff000000);
	gfx_2d();
	gfx_texture(&s_page);
	gfx_material(GFX_RGB_TEX_COLOUR, GFX_A_COLOUR, 0xff000000 | b << 16 | b << 8 | b);
	gfx_rect(0.0f, 0.0f, 400.0f, 240.0f, (const float[4]){ 0.0f, 0.0f, (float)W / SIDE, (float)H / SIDE });
	gfx_end();
}

bool nodata_check(const char* pack_dir)
{
	const char* key[NEED];
	int nkey = 0;
	for (int i = 0; i < NEED; i++)
		if (!has_file(pack_dir, s_need[i]))
			key[nkey++] = s_need[i];
	if (!nkey)
		return true;
	// something is missing: now the whole list, if the pack has one
	bool listed = scan(pack_dir);
	if (!listed || !s_nmissing) {
		free(s_missing);
		s_missing = malloc(sizeof key);
		s_nmissing = 0, s_listed = 0;
		for (int i = 0; s_missing && i < nkey; i++)
			s_missing[s_nmissing++] = key[i];
	}
	const char* found = NULL;
	if (nkey == NEED && !listed)
		for (int i = 0; i < ELSEWHERE && !found; i++)
			if (has_file(s_elsewhere[i], s_need[0]))
				found = s_elsewhere[i];
	int kind = found ? KIND_ELSEWHERE : nkey == NEED && !listed ? KIND_NONE : KIND_INCOMPLETE;
	sys_log("game data: %d of %d key files missing from %s%s%s", nkey, NEED, pack_dir, found ? ", found in " : "",
	        found ? found : "");
	if (!tex_new(&s_page, SIDE, SIDE, TEX_RGBA8))
		return false;
	page_main(pack_dir, kind, found);
	bool list = false;
	int from = 0, closing = 0;
	for (int t = 0; closing <= FADE_OUT; t++) {
		pad_read();
		u32 down = pad_down(), held = pad_held();
		if (closing || (down & PAD_START))
			closing++;
		if (!list && kind == KIND_INCOMPLETE && (down & PAD_TRIANGLE)) {
			list = true;
			page_list(from = 0);
		} else if (list && (down & PAD_CIRCLE)) {
			list = false;
			page_main(pack_dir, kind, found);
		} else if (list) {
			int to = from, last = s_nmissing > ROWS ? s_nmissing - ROWS : 0;
			if (t % 4 == 0)
				to += !!(held & (PAD_DOWN | PAD_LS_DOWN)) - !!(held & (PAD_UP | PAD_LS_UP));
			to += (down & PAD_R ? ROWS : 0) - (down & PAD_L ? ROWS : 0);
			to = to < 0 ? 0 : to > last ? last : to;
			if (to != from)
				page_list(from = to);
		}
		float in = t < FADE_IN ? (float)t / FADE_IN : 1.0f, out = (float)(FADE_OUT - closing) / FADE_OUT;
		show(in * (closing > FADE_OUT ? 0.0f : out));
	}
	tex_free(&s_page);
	free(s_missing), free(s_list);
	return false;
}
