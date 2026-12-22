#include "room.h"
#include "t3xcap.h"
#include "stream.h"
#include "perf.h"
#include "sdio.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEXCACHE_MAX 512
// bytes of texture kept from rooms visited earlier: 12 MB
#define TEXCACHE_BUDGET (24u << 20)

typedef struct {
	u32 id;                 // 0: free slot
	u32 last_use;           // room load generation that last used it
	u32 bytes;
	Texture tex;
	bool ok;
	bool draft;             // from its 256 level (RoomTexBlob.draft), the rest still to read
} TexEntry;

static TexEntry s_cache[TEXCACHE_MAX];
static u32 s_cached;        // slots in use (free slots inside this range are reused)
static u32 s_generation;
static char s_cache_area[16];

void texcache_clear(void)
{
	for (u32 i = 0; i < s_cached; i++)
		if (s_cache[i].ok)
			tex_free(&s_cache[i].tex);
	s_cached = 0;
	s_cache_area[0] = 0;
}

u32 texcache_count(void)
{
	u32 n = 0;
	for (u32 i = 0; i < s_cached; i++)
		n += s_cache[i].id != 0;
	return n;
}

// Frees textures that only earlier rooms used, oldest first, until the cache fits the budget. The
// current room's textures are never touched, and slots are not moved, so its material pointers stay
// valid. The caller has synced the GPU before freeing the previous room.
static void texcache_trim(void)
{
	for (;;) {
		u32 total = 0, oldest = 0xFFFFFFFF;
		TexEntry* victim = NULL;
		for (u32 i = 0; i < s_cached; i++) {
			TexEntry* e = &s_cache[i];
			if (!e->id)
				continue;
			total += e->bytes;
			if (e->last_use < s_generation && e->last_use < oldest) {
				oldest = e->last_use;
				victim = e;
			}
		}
		if (total <= TEXCACHE_BUDGET || !victim)
			return;
		if (victim->ok)
			tex_free(&victim->tex);
		memset(victim, 0, sizeof *victim);
	}
}

// Marks every texture the given rooms use as in use, then trims the rest to the budget. Several rooms
// can be resident at once (neighbouring town tiles), so the caller lists all of them.
void texcache_keep(const Room* const* rooms, int n)
{
	s_generation++;
	for (int r = 0; r < n; r++)
		for (u32 i = 0; i < rooms[r]->n_materials; i++) {
			const Texture* t = rooms[r]->materials[i].tex;
			if (!t)
				continue;
			TexEntry* e = (TexEntry*)((u8*)t - offsetof(TexEntry, tex));
			if (e >= s_cache && e < s_cache + TEXCACHE_MAX)
				e->last_use = s_generation;
		}
	texcache_trim();
}

int texcache_ids(const char* area, u32* out, int max)
{
	int n = 0;
	if (strcmp(area, s_cache_area) != 0)
		return 0;
	for (u32 i = 0; i < s_cached && n < max; i++)
		if (s_cache[i].id)
			out[n++] = s_cache[i].id;
	return n;
}

static bool s_map_mips;
void room_set_map_mipmaps(bool on) { s_map_mips = on; }

// Sampling for a map texture just made (texcache_get, room_tex_refine)
static void tex_setup(TexEntry* e)
{
	e->bytes = e->tex.bytes * 4 / 3;      // level 0 plus the mipmap chain
	tex_blend_levels(&e->tex, true);
	// 0x459320 makes the map textures with one level (0x457460 passes the header's byte 0x15, 0 in
	// every map), so the PC never samples a smaller one. The pack's mipmaps of these atlases blend
	// each cell with its neighbours, which drew a line along every quad edge of the ground on a
	// console when the whole chain was sampled. The pack keeps the PC's 512 atlases, and they are
	// sampled down to the level whose larger side is 256 and no further: near walls and ground get
	// the PC's texels, far ones the 256 level that packs before had as their only one, so nothing
	// blends wider than it did then (debug.txt "mapmips 1" puts the whole chain back)
	if (!s_map_mips) {
		int top = e->tex.width > e->tex.height ? e->tex.width : e->tex.height, lv = 0;
		// The Vita, from a console test: at 960 x 544 the corridors' walls, seen far off and at a slant, are
		// drawn many texels to the pixel, and with 256 as the smallest level they shimmered all over as the
		// camera turned (the hospital, the labyrinth). Two more levels, down to 64; the port's own, with the
		// cells' blending that comes with them (the lines on the ground showed with the whole chain, to 8).
		const int smallest = 64;
		while (lv < e->tex.max_level && top >> (lv + 1) >= smallest)
			lv++;
		e->tex.max_level = lv;
	}
	// 0x5b4f10 sets D3DTSS_ADDRESSU and ADDRESSV to D3DTADDRESS_CLAMP on stage 0 for the whole map,
	// and the material setup (0x5b2f90) never changes them: a quad on a cell at the atlas' border
	// must not filter in the far side of the atlas, and the few UVs past 0..1 stop at the edge
	// (texture.c's way at the start)
}

static Texture* texcache_get(const char* pack, const char* area, u32 id, const RoomTexBlob* tex, int ntex)
{
	if (strcmp(area, s_cache_area) != 0) {
		texcache_clear();
		snprintf(s_cache_area, sizeof s_cache_area, "%s", area);
	}
	TexEntry* e = NULL;
	for (u32 i = 0; i < s_cached; i++) {
		if (s_cache[i].id == id) {
			s_cache[i].last_use = s_generation;
			return s_cache[i].ok ? &s_cache[i].tex : NULL;
		}
		if (!s_cache[i].id && !e)
			e = &s_cache[i];
	}
	if (!e) {
		if (s_cached >= TEXCACHE_MAX)
			return NULL;
		e = &s_cache[s_cached++];
	}
	memset(e, 0, sizeof *e);
	e->id = id;
	e->last_use = s_generation;
	bool loaded = false;
	for (int i = 0; i < ntex; i++)
		if (tex[i].id == id && tex[i].data) {
			loaded = tex_load(&e->tex, tex[i].data, tex[i].size);
			e->draft = tex[i].draft;
			break;
		}
	if (!loaded) {
		char path[256];
		snprintf(path, sizeof path, "%s/bg/%s/tex/%08lx.t3x", pack, area, (unsigned long)id);
		FILE* f = sys_open(path, "rb");
		if (!f)
			return NULL;
		long size = 0;
		u8* blob = t3x_read_capped(f, TEX_MAX_MAP, &size, NULL);
		fclose(f);
		loaded = blob && tex_load(&e->tex, blob, (size_t)size);
		free(blob);
	}
	if (!loaded)
		return NULL;
	tex_setup(e);
	e->ok = true;
	return &e->tex;
}

// ---------------------------------------------------------------- drafts (room.h room_tex_refine)

#define REFINE_ASKED 8               // whole files asked of the reader thread at once
static struct { u32 slot, id; char path[160]; } s_asked[REFINE_ASKED];
static int s_nasked;
static Texture s_retired[REFINE_ASKED];
static int s_nretired;
static u64 s_refine_t0;              // the first ask of a run (perf.txt "refine" line)
static int s_refined;

int room_tex_drafts(void)
{
	int n = 0;
	for (u32 i = 0; i < s_cached; i++)
		n += s_cache[i].id && s_cache[i].draft;
	return n;
}

void room_tex_reap(void)
{
	for (int i = 0; i < s_nretired; i++)
		tex_free(&s_retired[i]);
	s_nretired = 0;
}

// The whole file of an entry asked for earlier, in place of its draft; false while it is not read yet
static bool refine_take(int k)
{
	int st = stream_file_state(s_asked[k].path);
	if (st == 0)
		return false;
	if (st < 0)
		return true;                     // dropped (a full queue, a warp): asked again
	long n = 0;
	u8* d = stream_take_file(s_asked[k].path, &n);
	TexEntry* e = &s_cache[s_asked[k].slot];
	bool same = s_asked[k].slot < s_cached && e->id == s_asked[k].id && e->ok && e->draft;
	if (same)
		e->draft = false;                // read once, whatever came of it
	Texture t;
	bool ok = d && same && s_nretired < REFINE_ASKED && tex_load(&t, d, (size_t)n);
	free(d);
	if (ok) {
		s_retired[s_nretired++] = e->tex;    // the frame in flight may still sample it
		e->tex = t;
		tex_setup(e);
		s_refined++;
	}
	return true;
}

void room_tex_refine(const char* pack)
{
	for (int k = 0; k < s_nasked; k++)
		if (refine_take(k)) {            // one swap a frame
			s_asked[k] = s_asked[--s_nasked];
			if (!s_nasked && s_refine_t0 && !room_tex_drafts()) {
				perf_event("refine", "%d textures whole after %.2f s", s_refined, perf_ms(sys_time() - s_refine_t0) / 1000.0f);
				s_refine_t0 = 0;
				s_refined = 0;
			}
			return;
		}
	for (u32 i = 0; i < s_cached && s_nasked < REFINE_ASKED; i++) {
		TexEntry* e = &s_cache[i];
		if (!e->id || !e->ok || !e->draft)
			continue;
		bool asked = false;
		for (int k = 0; k < s_nasked && !asked; k++)
			asked = s_asked[k].slot == i && s_asked[k].id == e->id;
		if (asked)
			continue;
		snprintf(s_asked[s_nasked].path, sizeof s_asked[0].path, "%s/bg/%s/tex/%08lx.t3x", pack, s_cache_area,
		         (unsigned long)e->id);
		if (stream_file_state(s_asked[s_nasked].path) == -2) {
			e->draft = false;            // no reader thread: the draft stays
			continue;
		}
		stream_want_file(s_asked[s_nasked].path);
		if (!s_refine_t0)
			s_refine_t0 = sys_time();
		s_asked[s_nasked].slot = i;
		s_asked[s_nasked].id = e->id;
		s_nasked++;
	}
}

typedef struct {
	char magic[4];
	u32 version;
	float bbox_min[3], bbox_max[3];
	u32 n_materials, n_batches, n_vertices, n_indices;
	u32 ofs_materials, ofs_batches, ofs_vertices, ofs_indices;
} S3MHeader;

bool room_load(Room* room, const char* pack, const char* area, const char* name, char* err, size_t errlen)
{
	memset(room, 0, sizeof *room);
	char path[256];
	snprintf(path, sizeof path, "%s/bg/%s/%s.s3m", pack, area, name);
	FILE* f = sys_open(path, "rb");
	if (!f) {
		snprintf(err, errlen, "cannot open %s", path);
		return false;
	}
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	u8* data = malloc(size);
	if (!data || sd_fread(data, size, f) != (size_t)size) {
		fclose(f);
		free(data);
		snprintf(err, errlen, "read failed (%ld bytes)", size);
		return false;
	}
	fclose(f);
	return room_load_mem(room, pack, area, name, data, size, NULL, 0, err, errlen);
}

#define S3M_REBASED 0x80000000u    // version bit set by room_prepare (in memory only)
#define S3M_BOXED 0x40000000u      // room_prepare appended the chunk boxes (in memory only)

// The chunks (room.h ROOM_CHUNK_TRIS) of all of an .s3m's batches.
static u32 chunk_total(const S3MHeader* h, const RoomBatchFile* fb)
{
	u32 n = 0;
	for (u32 i = 0; i < h->n_batches; i++)
		n += (fb[i].index_count / 3 + ROOM_CHUNK_TRIS - 1) / ROOM_CHUNK_TRIS;
	return n;
}

// The box around n boxes.
static RoomBox box_merge(const RoomBox* b, u32 n)
{
	float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
	for (u32 i = 0; i < n; i++)
		if (b[i].e[0] >= 0.0f)
			for (int k = 0; k < 3; k++) {
				lo[k] = b[i].c[k] - b[i].e[k] < lo[k] ? b[i].c[k] - b[i].e[k] : lo[k];
				hi[k] = b[i].c[k] + b[i].e[k] > hi[k] ? b[i].c[k] + b[i].e[k] : hi[k];
			}
	RoomBox x;
	for (int k = 0; k < 3; k++)
		x.c[k] = (lo[k] + hi[k]) * 0.5f, x.e[k] = (hi[k] - lo[k]) * 0.5f;
	return x;                            // nothing: e[0] comes out negative
}

// The boxes of one batch's chunks (its indices rebased to the room's vertices), into out.
static void chunk_boxes(const u8* vtx, u32 nv, const u16* idx, u32 count, RoomBox* out)
{
	u32 tris = count / 3;
	for (u32 c = 0; c * ROOM_CHUNK_TRIS < tris; c++) {
		float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
		u32 i0 = c * ROOM_CHUNK_TRIS * 3, i1 = i0 + ROOM_CHUNK_TRIS * 3;
		if (i1 > tris * 3)
			i1 = tris * 3;
		for (u32 n = i0; n < i1; n++) {
			if (idx[n] >= nv)
				continue;
			float p[3];
			memcpy(p, vtx + idx[n] * ROOM_VERTEX_SIZE, sizeof p);
			for (int k = 0; k < 3; k++) {
				lo[k] = p[k] < lo[k] ? p[k] : lo[k];
				hi[k] = p[k] > hi[k] ? p[k] : hi[k];
			}
		}
		for (int k = 0; k < 3; k++)
			out[c].c[k] = (lo[k] + hi[k]) * 0.5f, out[c].e[k] = (hi[k] - lo[k]) * 0.5f;
	}
}

u8* room_prepare(u8* data, long* size)
{
	S3MHeader* h = (S3MHeader*)data;
	if (*size < (long)sizeof *h || memcmp(h->magic, "S3M1", 4) != 0 || h->version != 2)
		return data;
	if (h->ofs_batches + h->n_batches * sizeof(RoomBatchFile) > (u32)*size ||
	    h->ofs_indices + h->n_indices * sizeof(u16) > (u32)*size ||
	    h->ofs_vertices + h->n_vertices * ROOM_VERTEX_SIZE > (u32)*size)
		return data;
	if (h->n_vertices > 65536)
		return data;                     // past 16-bit indices: room_load_mem keeps them per batch
	const RoomBatchFile* fb = (const RoomBatchFile*)(data + h->ofs_batches);
	u16* idx = (u16*)(data + h->ofs_indices);
	for (u32 i = 0; i < h->n_batches; i++) {
		if (fb[i].first_index + fb[i].index_count > h->n_indices)
			return data;                 // left to room_load_mem, which does the same
	}
	for (u32 i = 0; i < h->n_batches; i++)
		for (u32 k = 0; k < fb[i].index_count; k++)
			idx[fb[i].first_index + k] = (u16)(idx[fb[i].first_index + k] + fb[i].first_vertex);
	h->version |= S3M_REBASED;
	// the chunk boxes too, appended (4-byte aligned) for room_load_mem to take
	u32 total = chunk_total(h, fb);
	long at = (*size + 3) & ~3L;
	u8* grown = realloc(data, at + total * sizeof(RoomBox));
	if (!grown)
		return data;
	data = grown;
	h = (S3MHeader*)data;
	fb = (const RoomBatchFile*)(data + h->ofs_batches);
	idx = (u16*)(data + h->ofs_indices);
	RoomBox* box = (RoomBox*)(data + at);
	for (u32 i = 0; i < h->n_batches; i++) {
		chunk_boxes(data + h->ofs_vertices, h->n_vertices, idx + fb[i].first_index, fb[i].index_count, box);
		box += (fb[i].index_count / 3 + ROOM_CHUNK_TRIS - 1) / ROOM_CHUNK_TRIS;
	}
	*size = at + total * sizeof(RoomBox);
	h->version |= S3M_BOXED;
	return data;
}

int room_texture_ids(const u8* data, long size, u32* out, int max)
{
	const S3MHeader* h = (const S3MHeader*)data;
	if (size < (long)sizeof *h || memcmp(h->magic, "S3M1", 4) != 0 ||
	    h->ofs_materials + (long)h->n_materials * 16 > size)
		return 0;
	const u32* m = (const u32*)(data + h->ofs_materials);
	int n = 0;
	for (u32 i = 0; i < h->n_materials && n < max; i++, m += 4) {
		bool seen = !m[0];
		for (int k = 0; k < n && !seen; k++)
			seen = out[k] == m[0];
		if (!seen)
			out[n++] = m[0];
	}
	return n;
}

// ---------------------------------------------------------------- map part switches

// The loaded maps' batches (Room structs are copied by value; their batch arrays stay put).
#define PART_MAPS 24
static struct {
	RoomBatch* batches;
	u32 n, map_id;
} s_parts_maps[PART_MAPS];
// The switches applied since the glb last changed, for maps that load after them.
#define PART_KEEP 48
static u32 s_keep_key[PART_KEEP], s_keep_mask[PART_KEEP], s_keep_glb;
static int s_nkeep;

static bool open_glb(int glb) { return glb == 0x11 || (glb >= 1 && glb <= 4); }   // 0x494d80

// 0x5b49b0 on one map: the variants of group g on by mask
static void parts_switch(RoomBatch* b, u32 n, int g, u32 mask)
{
	for (u32 i = 0; i < n; i++) {
		int v = b[i].part & 0xff;
		if ((b[i].part >> 8) == g)
			b[i].hidden = !(v == 0 || (mask & 0xffff & (1u << ((v - 1) & 31))));
	}
}

// 0x47d5d0
static void parts_key(u32 key, u32 mask, int only)
{
	for (int k = 0; k < PART_MAPS; k++)
		if (s_parts_maps[k].batches && s_parts_maps[k].map_id == key) {
			if (only < 0 || only == k)
				parts_switch(s_parts_maps[k].batches, s_parts_maps[k].n, 0, mask);
			return;
		}
	if (open_glb((int)(key >> 16)))
		return;
	for (int k = 0; k < PART_MAPS; k++) {
		u32 id = s_parts_maps[k].map_id;
		if (s_parts_maps[k].batches && id && key >= id && key - id < 256 && (only < 0 || only == k))
			parts_switch(s_parts_maps[k].batches, s_parts_maps[k].n, (int)(key - id), mask);
	}
}

void room_parts_add(RoomPartList* l, int glb, int id, int bit)
{
	u32 key = (u32)glb << 16 | (u32)id;
	int i = 0;
	while (i < l->n && l->key[i] != key)
		i++;
	if (i == l->n) {
		if (l->n >= 16)
			return;
		l->key[l->n] = key, l->mask[l->n] = 0, l->n++;
	}
	if (bit >= 0)
		l->mask[i] |= 1u << (bit & 31);
}

void room_parts_apply(const RoomPartList* l, int glb)
{
	if ((u32)glb != s_keep_glb)
		s_nkeep = 0, s_keep_glb = (u32)glb;
	if (open_glb(glb))
		s_nkeep = 0;                    // each apply starts from variant 0 there
	if (open_glb(glb))
		for (int k = 0; k < PART_MAPS; k++)
			if (s_parts_maps[k].batches)
				parts_switch(s_parts_maps[k].batches, s_parts_maps[k].n, 0, 0);
	for (int i = 0; i < l->n; i++) {
		parts_key(l->key[i], l->mask[i], -1);
		int j = 0;
		while (j < s_nkeep && s_keep_key[j] != l->key[i])
			j++;
		if (j == s_nkeep && s_nkeep < PART_KEEP)
			s_keep_key[s_nkeep++] = l->key[i];
		if (j < PART_KEEP)
			s_keep_mask[j] = l->mask[i];
	}
}

static u32 map_id_of(const char* area, const char* name)
{
	static const char* const areas[] = { "ca", "cb", "cc", "cd", "ob", "er", "bw", "th", "ap", "hp", "ps", "rr",
	                                     "ru", "qp", "qt", "ma" };
	for (int i = 0; i < 16; i++)
		if (!strncmp(area, areas[i], 2) && !strncmp(name, areas[i], 2) && name[2] >= '0' && name[2] <= '9')
			return (u32)(i + 1) << 16 | (u32)atoi(name + 2);
	return 0;
}

static void parts_register(Room* room, const char* area, const char* name)
{
	room->map_id = map_id_of(area, name);
	for (int k = 0; k < PART_MAPS; k++)
		if (!s_parts_maps[k].batches) {
			s_parts_maps[k].batches = room->batches;
			s_parts_maps[k].n = room->n_batches;
			s_parts_maps[k].map_id = room->map_id;
			// the switches already applied in this glb reach a map that loads later
			if (room->map_id >> 16 == s_keep_glb)
				for (int i = 0; i < s_nkeep; i++)
					parts_key(s_keep_key[i], s_keep_mask[i], k);
			return;
		}
}

static void parts_unregister(const RoomBatch* batches)
{
	for (int k = 0; k < PART_MAPS; k++)
		if (batches && s_parts_maps[k].batches == batches)
			s_parts_maps[k].batches = NULL;
}

bool room_tex_warm(const char* pack, const char* area, const RoomTexBlob* tex, int ntex, u64 deadline)
{
	bool first = true;
	for (int i = 0; i < ntex; i++) {
		if (!tex[i].data)
			continue;
		bool have = false;
		if (!strcmp(area, s_cache_area))
			for (u32 k = 0; k < s_cached && !have; k++)
				have = s_cache[k].id == tex[i].id;
		if (have)
			continue;
		if (!first && sys_time() >= deadline)
			return false;
		first = false;
		texcache_get(pack, area, tex[i].id, tex, ntex);
	}
	return true;
}

bool room_load_mem(Room* room, const char* pack, const char* area, const char* name, u8* data, long size,
                   const RoomTexBlob* tex, int ntex, char* err, size_t errlen)
{
	memset(room, 0, sizeof *room);
	S3MHeader* h = (S3MHeader*)data;
	bool rebased = size >= (long)sizeof *h && (h->version & S3M_REBASED);
	bool boxed = rebased && (h->version & S3M_BOXED);
	if (size < (long)sizeof *h || memcmp(h->magic, "S3M1", 4) != 0 || (h->version & ~(S3M_REBASED | S3M_BOXED)) != 2) {
		char path[256];
		snprintf(path, sizeof path, "%s/bg/%s/%s.s3m", pack, area, name);
		free(data);
		snprintf(err, errlen, "%s: not S3M v2 (re-run the converter)", path);
		return false;
	}
	memcpy(room->bbox_min, h->bbox_min, sizeof room->bbox_min);
	memcpy(room->bbox_max, h->bbox_max, sizeof room->bbox_max);
	room->n_materials = h->n_materials;
	room->n_batches = h->n_batches;
	room->n_vertices = h->n_vertices;
	room->n_indices = h->n_indices;

	room->materials = calloc(h->n_materials ? h->n_materials : 1, sizeof(RoomMaterial));
	room->batches = calloc(h->n_batches ? h->n_batches : 1, sizeof(RoomBatch));
	// Past 65536 vertices (the Enhanced Edition's own maps: ob01, ma49, cc44, cc45, cd11) the
	// indices can't be room-global in 16 bits: each batch keeps its own, counted from its first
	// vertex, and has its vertices in a block of its own. One block for all, drawn from the batch's
	// place in it, left most of those maps out on a console: the GPU has 16 bits for that place
	bool big = h->n_vertices > 65536;
	room->split = big;
	if (!big)
		room->vertices = gfx_alloc(h->n_vertices * ROOM_VERTEX_SIZE);
	if (!room->materials || !room->batches || (!big && !room->vertices)) {
		unsigned long verts = h->n_vertices;
		free(data);
		room_free(room);
		snprintf(err, errlen, "out of memory (%lu verts)", verts);
		return false;
	}
	const u32* m = (const u32*)(data + h->ofs_materials);
	s_generation++;      // textures this room touches count as in use (see texcache_keep)
	for (u32 i = 0; i < h->n_materials; i++, m += 4) {
		RoomMaterial* rm = &room->materials[i];
		rm->texture_id = m[0];
		rm->mode = m[1];
		rm->color = m[2];
		rm->flags = m[3];
		if (rm->texture_id) {
			rm->tex = texcache_get(pack, area, rm->texture_id, tex, ntex);
			if (!rm->tex)
				room->missing_textures++;
		}
	}
	const RoomBatchFile* fb = (const RoomBatchFile*)(data + h->ofs_batches);
	const u16* fidx = (const u16*)(data + h->ofs_indices);
	for (u32 i = 0; i < h->n_batches; i++) {
		RoomBatch* b = &room->batches[i];
		b->group = fb[i].group & 0xff;
		b->part = (u16)(fb[i].group >> 8);       // the geometry id (0 in packs made before it was kept)
		b->hidden = (b->part & 0xff) != 0;       // 0x5b4690: only variant 0 shows until switched
		b->material = fb[i].material;
		b->first_vertex = fb[i].first_vertex;
		b->vertex_count = fb[i].vertex_count;
		b->index_count = fb[i].index_count;
		b->indices = gfx_alloc(b->index_count * sizeof(u16));
		if (!b->indices) {
			free(data);
			room_free(room);
			snprintf(err, errlen, "out of memory (indices)");
			return false;
		}
		// Rebase to room-global vertex indices: every batch then draws from one vertex buffer
		// binding, and no two batches share index values (a post-transform vertex cache keyed by
		// index would otherwise hand later batches stale vertices from earlier ones).
		if (rebased || big)
			memcpy(b->indices, fidx + fb[i].first_index, b->index_count * sizeof(u16));
		else
			for (u32 k = 0; k < b->index_count; k++)
				b->indices[k] = (u16)(fidx[fb[i].first_index + k] + b->first_vertex);
		b->vertices = room->vertices;
		if (big) {
			u32 n = b->first_vertex >= h->n_vertices ? 0 : h->n_vertices - b->first_vertex;
			n = b->vertex_count < n ? b->vertex_count : n;
			b->vertices = gfx_alloc(n * ROOM_VERTEX_SIZE);
			if (!b->vertices) {
				free(data);
				room_free(room);
				snprintf(err, errlen, "out of memory (vertices)");
				return false;
			}
			memcpy(b->vertices, data + h->ofs_vertices + b->first_vertex * ROOM_VERTEX_SIZE, n * ROOM_VERTEX_SIZE);
		}
	}
	if (big)
		room->vertices = room->batches[0].vertices;
	else
		memcpy(room->vertices, data + h->ofs_vertices, h->n_vertices * ROOM_VERTEX_SIZE);
	// the culling boxes of each chunk of each batch (room.h), from room_prepare on the reader thread
	// when it ran, else from the triangles here; then the group boxes and each batch's box
	u32 total = chunk_total(h, fb), groups = 0;
	for (u32 i = 0; i < h->n_batches; i++)
		groups += ((fb[i].index_count / 3 + ROOM_CHUNK_TRIS - 1) / ROOM_CHUNK_TRIS + ROOM_GROUP_CHUNKS - 1) /
		          ROOM_GROUP_CHUNKS;
	room->chunk_mem = total ? malloc((total + groups) * sizeof(RoomBox)) : NULL;
	if (room->chunk_mem) {
		if (boxed)
			memcpy(room->chunk_mem, data + size - total * sizeof(RoomBox), total * sizeof(RoomBox));
		RoomBox* box = room->chunk_mem;
		RoomBox* group = room->chunk_mem + total;
		for (u32 i = 0; i < h->n_batches; i++) {
			RoomBatch* b = &room->batches[i];
			b->n_chunks = (b->index_count / 3 + ROOM_CHUNK_TRIS - 1) / ROOM_CHUNK_TRIS;
			b->chunks = box;
			b->groups = group;
			if (!boxed)
				chunk_boxes(b->vertices,
				            big ? b->vertex_count : h->n_vertices, b->indices, b->index_count, box);
			for (u32 c = 0; c < b->n_chunks; c += ROOM_GROUP_CHUNKS)
				*group++ = box_merge(box + c, b->n_chunks - c < ROOM_GROUP_CHUNKS ? b->n_chunks - c : ROOM_GROUP_CHUNKS);
			box += b->n_chunks;
		}
	}
	for (u32 i = 0; i < h->n_batches; i++) {
		RoomBatch* b = &room->batches[i];
		// without chunk boxes (out of memory): an empty box with a negative size, drawn whole
		b->box = b->chunks ? box_merge(b->groups, (b->n_chunks + ROOM_GROUP_CHUNKS - 1) / ROOM_GROUP_CHUNKS)
		                   : (RoomBox){ { 0, 0, 0 }, { -1.0f, 0, 0 } };
	}
	free(data);
	parts_register(room, area, name);
	return true;
}

static u32 s_shift_map;
static float s_shift[3];

void room_shift_set(u32 map_id, float x, float y, float z)
{
	s_shift_map = x != 0.0f || y != 0.0f || z != 0.0f ? map_id : 0;
	s_shift[0] = x, s_shift[1] = y, s_shift[2] = z;
}

const float* room_shift(const Room* r) { return s_shift_map && r->map_id == s_shift_map ? s_shift : NULL; }

void room_free(Room* room)
{
	parts_unregister(room->batches);
	free(room->materials);
	if (room->batches)
		for (u32 i = 0; i < room->n_batches; i++) {
			if (room->batches[i].indices)
				gfx_free(room->batches[i].indices);
			if (room->split && room->batches[i].vertices)
				gfx_free(room->batches[i].vertices);
		}
	free(room->chunk_mem);
	free(room->batches);
	if (room->vertices && !room->split)
		gfx_free(room->vertices);
	memset(room, 0, sizeof *room);
}
