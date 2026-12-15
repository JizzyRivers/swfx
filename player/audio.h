// SPDX-License-Identifier: GPL-3.0-only
// SwfX audio: a software mixer behind gameswf's sound_handler. Output is 44100 Hz 16-bit stereo;
// the host pulls it with mix() (from any thread) and calls dispatch() on the player's thread.
#pragma once
#include "gameswf/gameswf.h"

struct swfx_audio : public gameswf::sound_handler
{
	virtual void mix(short* out, int frames) = 0;
	virtual void dispatch() = 0;	// run onSoundComplete for voices that reached their end
	virtual void shutdown_listeners() = 0;
	virtual int voices_started() = 0;
	virtual int sounds_loaded() = 0;
};

swfx_audio* swfx_create_audio();
