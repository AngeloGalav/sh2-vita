#pragma once
#include "vita/gfx.h"

// Full-motion video: the game's Bink movies re-encoded by tools/sh2conv/movies.py as MPEG-1 program
// streams (<pack>/movie/<file>.mpg, MPEG-1 video up to 400x240 plus MP2 audio). pl_mpeg decodes video
// and audio on two threads of their own, each frame is converted
// into an RGB565 texture, and the audio plays on sound channel MOVIE_CH (audio.c owns 0, sfx.c
// 8..23). Frames are shown by the audio clock, so picture and sound stay together. See port/MOVIES.md.

#define MOVIE_CH 2

// After gfx_init and audio_init.
bool movie_init(void);
void movie_exit(void);

// Names are the ones the PC game asks for ("toilet", "open_voc", "ending", "end_mria", ...): some map
// onto another file's audio track the way Movie_BinkPlay (0x43d770) does it. Plain file names work too.
// Returns false if the file is missing or unreadable.
bool movie_start(const char* name);
bool movie_exists(const char* name);    // the pack has the movie (the title's Movie Menu)
// Once per frame, outside gfx_begin and gfx_end (stopping waits for the GPU). down: pad_down().
// A or START skips. False once the movie is over (it has stopped itself then).
bool movie_update(u32 down);
// Draws the current frame to fill the screen, between gfx_begin and gfx_end.
void movie_draw(void);
void movie_stop(void);
bool movie_active(void);
u32 movie_plays(void);        // how many movies have started

// What the game adds to a movie (main.c sets them once). begin: a movie starts (name as movie_play got
// it); true when the game's music goes on under it, which is the PC's behaviour for every movie but
// gero.sfd inside the game. tick: once per frame while it does (stage music, SeBgmManager 0x516080).
// overlay: after the picture is drawn, with the number of the frame shown (the subtitles). end: the
// movie is over.
typedef struct {
	bool (*begin)(const char* name);
	void (*tick)(float dt);
	void (*overlay)(const char* name, u32 frame);
	void (*end)(const char* name);
} MovieHooks;
void movie_set_hooks(const MovieHooks* hooks);

// Plays a movie to the end (or until skipped) with its own frame loop, then returns.
// False if it could not start.
bool movie_play(const char* name);

// Debug: per-frame decode and conversion times to <pack>/movie_log.txt.
void movie_debug(bool log);
void movie_skip_all(bool on);        // the playtest driver: movie_play returns at once

