// SPDX-License-Identifier: GPL-3.0-only
// SwfX audio mixer. MP3 is decoded as it plays (minimp3), so compressed sounds stay compressed in memory.
// first: the console's headers have macros with names the decoder uses
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_ONLY_MP3
#define MINIMP3_NO_SIMD
#include "minimp3.h"

#ifdef _XBOX
#include <xtl.h>
#else
#include <windows.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <map>

#include "base/tu_file.h"
#include "gameswf/gameswf.h"
#include "gameswf/gameswf_log.h"
#include "gameswf/gameswf_object.h"
#include "gameswf/gameswf_function.h"
#include "audio.h"

using namespace gameswf;

namespace
{
	const int OUT_RATE = 44100;

	struct lock
	{
		CRITICAL_SECTION& cs;
		lock(CRITICAL_SECTION& c) : cs(c) { EnterCriticalSection(&cs); }
		~lock() { LeaveCriticalSection(&cs); }
	};

	struct clip
	{
		bool mp3, stream, adpcm;
		int rate, channels;
		int samples;	// per channel, from the SWF
		std::vector<unsigned char> bytes;	// MP3 frames
		std::vector<short> pcm;	// everything else, interleaved
		int volume, pan;	// percent: 0..100, -100..100
		bool paused;
		clip() : mp3(false), stream(false), adpcm(false), rate(44100), channels(1), samples(0), volume(100), pan(0), paused(false) {}
	};

	struct voice
	{
		int id, clip_id;
		clip* c;
		int loops_left;
		unsigned in_point, out_point;	// in 44100 Hz frames
		std::vector<sound_envelope_point> env;
		unsigned out_time;	// output frames since the voice started, for the envelope

		// reading position
		size_t pcm_pos;	// frames
		size_t byte_pos;
		mp3dec_t dec;
		short frame[MINIMP3_MAX_SAMPLES_PER_FRAME];
		int frame_len, frame_pos, frame_channels, src_rate;
		long skip;	// source frames still to throw away (decoder delay, in point)
		long played;	// source frames delivered in this loop

		short cur[2], next[2];
		float frac;
		bool primed, done;
	};

	// -------------------------------------------------------- ADPCM for streamed blocks
	struct bits
	{
		const unsigned char* p;
		size_t n, pos;
		bool left(int k) const { return pos + k <= n * 8; }
		int get(int k)
		{
			int v = 0;
			for (int i = 0; i < k; i++, pos++) v = (v << 1) | ((p[pos >> 3] >> (7 - (pos & 7))) & 1);
			return v;
		}
		int sget(int k) { int v = get(k); return v & (1 << (k - 1)) ? v - (1 << k) : v; }
	};

	const int STEP[89] = {
		7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88,
		97, 107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658,
		724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660,
		4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818,
		18500, 20350, 22385, 24623, 27086, 29794, 32767 };

	void adpcm_block(const unsigned char* data, size_t size, int channels, std::vector<short>& out)
	{
		static const int T2[] = { -1, 2 }, T3[] = { -1, -1, 2, 4 }, T4[] = { -1, -1, -1, -1, 2, 4, 6, 8 },
			T5[] = { -1, -1, -1, -1, -1, -1, -1, -1, 1, 2, 4, 6, 8, 10, 13, 16 };
		static const int* TABLES[4] = { T2, T3, T4, T5 };
		bits b = { data, size, 0 };
		if (!b.left(2)) return;
		int nbits = b.get(2) + 2, hi = 1 << (nbits - 1);
		while (b.left(22 * channels))
		{
			int sample[2], index[2];
			for (int c = 0; c < channels; c++) { sample[c] = b.sget(16); index[c] = b.get(6); out.push_back((short) sample[c]); }
			for (int i = 1; i < 4096 && b.left(nbits * channels); i++)
				for (int c = 0; c < channels; c++)
				{
					int code = b.get(nbits), mag = code & (hi - 1);
					int delta = (STEP[index[c]] * ((mag << 1) + 1)) >> (nbits - 1);
					sample[c] += (code & hi) ? -delta : delta;
					if (sample[c] > 32767) sample[c] = 32767;
					if (sample[c] < -32768) sample[c] = -32768;
					index[c] += TABLES[nbits - 2][mag];
					if (index[c] < 0) index[c] = 0;
					if (index[c] > 88) index[c] = 88;
					out.push_back((short) sample[c]);
				}
		}
	}

	// -------------------------------------------------------- mixer
	struct mixer : public swfx_audio
	{
		CRITICAL_SECTION cs;
		std::map<int, clip*> clips;
		std::vector<voice*> playing;
		std::vector<int> finished;	// voice ids that ran to their end
		std::map<int, gc_ptr<as_object> > listeners;	// by voice id; touched on the player's thread only
		int next_clip, next_voice, master, started;
		bool warned_nelly;

		mixer() : next_clip(1), next_voice(1), master(100), started(0), warned_nelly(false) { InitializeCriticalSection(&cs); }
		~mixer()
		{
			for (size_t i = 0; i < playing.size(); i++) delete playing[i];
			for (std::map<int, clip*>::iterator it = clips.begin(); it != clips.end(); ++it) delete it->second;
			DeleteCriticalSection(&cs);
		}

		clip* find(int id)
		{
			std::map<int, clip*>::iterator it = clips.find(id);
			return it == clips.end() ? 0 : it->second;
		}

		bool is_open() { return true; }

		void store(clip* c, const unsigned char* data, int size)
		{
			if (size <= 0) return;
			if (c->mp3) c->bytes.insert(c->bytes.end(), data, data + size);
			else if (c->adpcm) adpcm_block(data, size, c->channels, c->pcm);
			else
			{
				const short* s = (const short*) data;
				c->pcm.insert(c->pcm.end(), s, s + size / 2);
			}
		}

		int create_sound(void* data, int data_bytes, int sample_count, format_type format, int sample_rate, bool stereo)
		{
			if (format == FORMAT_NELLYMOSER)
			{
				if (!warned_nelly) log_error("Nellymoser audio is not supported\n");
				warned_nelly = true;
			}
			clip* c = new clip;
			c->rate = sample_rate;
			c->channels = stereo ? 2 : 1;
			c->samples = sample_count;
			c->mp3 = format == FORMAT_MP3;
			c->stream = data == NULL;
			c->adpcm = c->stream && format == FORMAT_ADPCM;	// gameswf expands defined sounds itself
			const unsigned char* d = (const unsigned char*) data;
			if (d && c->mp3)
			{
				// DefineSound MP3 starts with the number of samples of decoder delay
				if (data_bytes > 2) c->bytes.assign(d + 2, d + data_bytes);
			}
			else if (d && format == FORMAT_RAW && data_bytes < sample_count * c->channels * 2)
			{
				for (int i = 0; i < data_bytes; i++) c->pcm.push_back((short) ((d[i] - 128) << 8));
			}
			else if (d && format != FORMAT_NELLYMOSER) store(c, d, data_bytes);
			lock l(cs);
			int id = next_clip++;
			clips[id] = c;
			return id;
		}

		void append_sound(int handle, void* data, int data_bytes)
		{
			lock l(cs);
			clip* c = find(handle);
			if (c) store(c, (const unsigned char*) data, data_bytes);
		}

		// .wav files loaded from disk by Sound.loadSound (16 or 8 bit PCM), or MP3
		int load_sound(const char* url)
		{
			FILE* f = fopen(url, "rb");
			if (!f) return -1;
			std::vector<unsigned char> d;
			unsigned char buf[4096];
			size_t n;
			while ((n = fread(buf, 1, sizeof(buf), f)) > 0) d.insert(d.end(), buf, buf + n);
			fclose(f);
			clip* c = new clip;
			if (d.size() > 44 && memcmp(&d[0], "RIFF", 4) == 0)
			{
				c->channels = d[22] == 2 ? 2 : 1;
				c->rate = d[24] | (d[25] << 8) | (d[26] << 16);
				int width = d[34];
				for (size_t at = 12; at + 8 <= d.size(); )
				{
					size_t len = d[at + 4] | (d[at + 5] << 8) | (d[at + 6] << 16) | ((size_t) d[at + 7] << 24);
					if (memcmp(&d[at], "data", 4) == 0)
					{
						if (len > d.size() - at - 8) len = d.size() - at - 8;
						if (width == 8) for (size_t i = 0; i < len; i++) c->pcm.push_back((short) ((d[at + 8 + i] - 128) << 8));
						else store(c, &d[at + 8], (int) len);
						break;
					}
					at += 8 + len + (len & 1);
				}
				c->samples = (int) (c->pcm.size() / c->channels);
			}
			else
			{
				c->mp3 = true;
				c->bytes.swap(d);
			}
			lock l(cs);
			int id = next_clip++;
			clips[id] = c;
			return id;
		}

		void restart(voice* v)
		{
			v->pcm_pos = 0;
			v->byte_pos = 0;
			mp3dec_init(&v->dec);
			v->frame_len = v->frame_pos = 0;
			v->played = 0;
			v->primed = false;
			v->frac = 0;
			v->src_rate = v->c->rate;
			v->skip = (long) ((double) v->in_point * v->c->rate / OUT_RATE);
		}

		void play_sound_info(as_object* obj, int handle, const sound_play_info& info)
		{
			int id;
			{
				lock l(cs);
				clip* c = find(handle);
				if (!c) return;
				if (info.no_multiple)
					for (size_t i = 0; i < playing.size(); i++)
						if (playing[i]->clip_id == handle && !playing[i]->done) return;
				if (playing.size() >= 32) return;
				voice* v = new voice;
				v->id = id = next_voice++;
				v->clip_id = handle;
				v->c = c;
				v->loops_left = info.loops > 1 ? info.loops - 1 : 0;
				v->in_point = info.in_point + (unsigned) (info.offset_seconds * OUT_RATE);
				v->out_point = info.out_point;
				if (info.envelope_count > 0) v->env.assign(info.envelope, info.envelope + info.envelope_count);
				v->out_time = 0;
				v->done = false;
				restart(v);
				c->paused = false;
				playing.push_back(v);
				started++;
			}
			if (obj) listeners[id] = obj;
		}

		void play_sound(as_object* obj, int handle, int loop_count)
		{
			sound_play_info info;
			info.loops = loop_count;
			play_sound_info(obj, handle, info);
		}

		void drop(int clip_id)	// lock held
		{
			for (size_t i = 0; i < playing.size(); )
				if (clip_id < 0 || playing[i]->clip_id == clip_id) { delete playing[i]; playing.erase(playing.begin() + i); }
				else i++;
		}

		void stop_sound(int handle) { lock l(cs); if (handle >= 0) drop(handle); }
		void stop_all_sounds() { lock l(cs); drop(-1); }
		void delete_sound(int handle)
		{
			lock l(cs);
			clip* c = find(handle);
			if (!c) return;
			drop(handle);
			clips.erase(handle);
			delete c;
		}

		// a handle below zero is a Sound object with nothing attached: the movie's overall volume
		void set_volume(int handle, int volume)
		{
			lock l(cs);
			clip* c = find(handle);
			if (c) c->volume = volume;
			else if (handle < 0) master = volume;
		}
		int get_volume(int handle) { lock l(cs); clip* c = find(handle); return c ? c->volume : master; }
		void set_max_volume(int volume) { lock l(cs); master = volume; }
		void set_pan(int handle, int pan) { lock l(cs); clip* c = find(handle); if (c) c->pan = pan; }
		int get_pan(int handle) { lock l(cs); clip* c = find(handle); return c ? c->pan : 0; }
		void pause(int handle, bool paused) { lock l(cs); clip* c = find(handle); if (c) c->paused = paused; }

		int get_position(int handle)
		{
			lock l(cs);
			for (size_t i = 0; i < playing.size(); i++)
				if (playing[i]->clip_id == handle && playing[i]->src_rate)
					return (int) (playing[i]->played * 1000.0 / playing[i]->src_rate);
			return 0;
		}

		int get_duration(int handle)
		{
			lock l(cs);
			clip* c = find(handle);
			if (!c || !c->rate) return 0;
			long frames = c->samples ? c->samples : (long) (c->pcm.size() / c->channels);
			return (int) (frames * 1000.0 / c->rate);
		}

		// next frame at the clip's own rate
		bool read(voice* v, short* out)
		{
			clip* c = v->c;
			for (;;)
			{
				if (c->mp3)
				{
					while (v->frame_pos >= v->frame_len)
					{
						if (v->byte_pos >= c->bytes.size()) return false;
						mp3dec_frame_info_t info;
						int n = mp3dec_decode_frame(&v->dec, &c->bytes[v->byte_pos], (int) (c->bytes.size() - v->byte_pos), v->frame, &info);
						if (info.frame_bytes <= 0) return false;
						v->byte_pos += info.frame_bytes;
						v->frame_len = n;
						v->frame_pos = 0;
						v->frame_channels = info.channels;
						if (n) v->src_rate = info.hz;
					}
					const short* s = v->frame + v->frame_pos * v->frame_channels;
					out[0] = s[0];
					out[1] = v->frame_channels == 2 ? s[1] : s[0];
					v->frame_pos++;
				}
				else
				{
					if ((v->pcm_pos + 1) * c->channels > c->pcm.size()) return false;
					const short* s = &c->pcm[v->pcm_pos * c->channels];
					out[0] = s[0];
					out[1] = c->channels == 2 ? s[1] : s[0];
					v->pcm_pos++;
				}
				if (v->skip > 0) { v->skip--; continue; }
				if (v->out_point && v->played >= (long) ((double) (v->out_point - v->in_point) * v->src_rate / OUT_RATE)) return false;
				v->played++;
				return true;
			}
		}

		static void envelope_at(const voice* v, float& l, float& r)
		{
			size_t n = v->env.size(), i = 0;
			while (i < n && v->env[i].mark44 <= v->out_time) i++;
			const sound_envelope_point& a = v->env[i ? i - 1 : 0];
			const sound_envelope_point& b = v->env[i < n ? i : n - 1];
			float t = 0;
			if (b.mark44 > a.mark44 && v->out_time > a.mark44) t = (float) (v->out_time - a.mark44) / (b.mark44 - a.mark44);
			l *= (a.level0 + (b.level0 - (float) a.level0) * t) / 32768.0f;
			r *= (a.level1 + (b.level1 - (float) a.level1) * t) / 32768.0f;
		}

		void mix(short* out, int frames)
		{
			static int acc[4096 * 2];
			if (frames > 4096) frames = 4096;
			memset(acc, 0, frames * 2 * sizeof(int));
			lock l(cs);
			for (size_t k = 0; k < playing.size(); k++)
			{
				voice* v = playing[k];
				clip* c = v->c;
				if (c->paused || v->done) continue;
				float gl = c->volume / 100.0f * master / 100.0f, gr = gl;
				if (c->pan > 0) gl *= (100 - c->pan) / 100.0f;
				if (c->pan < 0) gr *= (100 + c->pan) / 100.0f;
				for (int i = 0; i < frames; i++)
				{
					if (!v->primed)
					{
						if (!read(v, v->cur)) { v->done = true; break; }
						if (!read(v, v->next)) { v->next[0] = v->cur[0]; v->next[1] = v->cur[1]; }
						v->primed = true;
					}
					float el = gl, er = gr;
					if (!v->env.empty()) envelope_at(v, el, er);
					acc[i * 2] += (int) ((v->cur[0] + (v->next[0] - v->cur[0]) * v->frac) * el);
					acc[i * 2 + 1] += (int) ((v->cur[1] + (v->next[1] - v->cur[1]) * v->frac) * er);
					v->out_time++;
					v->frac += (float) v->src_rate / OUT_RATE;
					bool ended = false;
					while (v->frac >= 1.0f && !ended)
					{
						v->frac -= 1.0f;
						v->cur[0] = v->next[0];
						v->cur[1] = v->next[1];
						ended = !read(v, v->next);
					}
					if (ended)
					{
						if (v->loops_left > 0) { v->loops_left--; restart(v); }
						else { v->done = true; break; }
					}
				}
			}
			for (size_t k = 0; k < playing.size(); )
				if (playing[k]->done) { finished.push_back(playing[k]->id); delete playing[k]; playing.erase(playing.begin() + k); }
				else k++;
			for (int i = 0; i < frames * 2; i++) out[i] = (short) (acc[i] > 32767 ? 32767 : acc[i] < -32768 ? -32768 : acc[i]);
		}

		void dispatch()
		{
			std::vector<int> done;
			{
				lock l(cs);
				done.swap(finished);
			}
			for (size_t i = 0; i < done.size(); i++)
			{
				std::map<int, gc_ptr<as_object> >::iterator it = listeners.find(done[i]);
				if (it == listeners.end()) continue;
				gc_ptr<as_object> obj = it->second;
				listeners.erase(it);
				as_value f;
				if (obj->get_member("onSoundComplete", &f) && f.is_function())
				{
					as_environment env(obj->get_player());
					call_method(f, &env, obj.get_ptr(), 0, env.get_top_index());
				}
			}
		}

		void shutdown_listeners() { listeners.clear(); }
		int voices_started() { return started; }
		int sounds_loaded() { lock l(cs); return (int) clips.size(); }
	};
}

swfx_audio* swfx_create_audio() { return new mixer; }
