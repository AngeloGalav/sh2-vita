// The sound mixer: 24 channels mixed in software into one 48 kHz stereo port. Each channel plays its
// queue of 16-bit buffers at its own rate, with linear interpolation and a gain a side. audio.c has
// channels 0 and 1, sfx.c 8 and up, movie.c MOVIE_CH.
#pragma once
#include "sys.h"

#define SND_CHANNELS 24

enum { SND_FREE, SND_QUEUED, SND_PLAYING, SND_DONE };

typedef struct SndBuf {
	const s16* pcm;
	u32 frames;
	bool looping;
	volatile u8 status;           // SND_*: the mixer's thread moves it on
	u16 seq;                      // its number in its channel, set by snd_queue
	struct SndBuf* next;
} SndBuf;

bool snd_init(void);                          // again: nothing, true while it runs
void snd_exit(void);
void snd_mono(bool on);
void snd_guard(bool on);                      // the Debug tab's Sound Buffer Guard (snd_queue)

void snd_reset(int ch);                       // stops it: stereo, 48 kHz, full gain, not paused
void snd_format(int ch, float rate, bool stereo);
void snd_gain(int ch, float left, float right);
void snd_pause(int ch, bool on);
bool snd_paused(int ch);
void snd_queue(int ch, SndBuf* b);            // b and its samples are the mixer's until SND_DONE
void snd_clear(int ch);                       // drops the queue, its buffers SND_DONE
bool snd_playing(int ch);                     // something is queued
u32 snd_pos(int ch);                          // frames into the buffer playing
u16 snd_seq(int ch);                          // that buffer's number, 0 with none
