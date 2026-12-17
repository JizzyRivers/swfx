// SPDX-License-Identifier: GPL-3.0-only
// gameswf, driven for the Nexgen Redux engine: the renderer, the player and the file list.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifdef _XBOX
#include <xtl.h>
#else
#include <windows.h>
#include <dbghelp.h>
#include <signal.h>
#endif
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <vector>

#include "base/image.h"
#include "base/tu_file.h"
#include "gameswf/gameswf.h"
#include "gameswf/gameswf_player.h"
#include "gameswf/gameswf_root.h"
#include "gameswf/gameswf_types.h"
#include "zlib.h"
#include "audio.h"
#include "files.h"
#include "fonts.h"
#include "origin.h"
#include "swf_host.h"

namespace gameswf { extern bool g_keys_asked[256]; }
using namespace gameswf;
extern double swfx_clock_ms;	// gameswf_action.cpp: what getTimer() returns

namespace swfx
{
	static Sink* s_sink;
	static FILE* s_log;

	void log(const std::string& line)
	{
		if (s_log) { fprintf(s_log, "%s\n", line.c_str()); fflush(s_log); }
	}
}

#ifndef _XBOX
// A crash goes into swfx.log with the function names, when the .pdb is beside the program or where it was built.
static void log_stack(CONTEXT c)
{
	char line[512];
	HANDLE process = GetCurrentProcess();
	SymInitialize(process, NULL, TRUE);
	STACKFRAME64 f = {};
	f.AddrPC.Offset = c.Rip; f.AddrFrame.Offset = c.Rbp; f.AddrStack.Offset = c.Rsp;
	f.AddrPC.Mode = f.AddrFrame.Mode = f.AddrStack.Mode = AddrModeFlat;
	for (int i = 0; i < 24 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, GetCurrentThread(), &f, &c, NULL,
		SymFunctionTableAccess64, SymGetModuleBase64, NULL) && f.AddrPC.Offset; i++)
	{
		char buffer[sizeof(SYMBOL_INFO) + 256];
		SYMBOL_INFO* s = (SYMBOL_INFO*) buffer;
		s->SizeOfStruct = sizeof(SYMBOL_INFO);
		s->MaxNameLen = 255;
		DWORD64 off = 0;
		IMAGEHLP_LINE64 at = { sizeof(at) };
		DWORD column = 0;
		const char* name = SymFromAddr(process, f.AddrPC.Offset, &off, s) ? s->Name : "?";
		if (SymGetLineFromAddr64(process, f.AddrPC.Offset, &column, &at))
			snprintf(line, sizeof(line), "[crash]   %s  %s:%lu", name, strrchr(at.FileName, '\\') ? strrchr(at.FileName, '\\') + 1 : at.FileName, at.LineNumber);
		else snprintf(line, sizeof(line), "[crash]   %s %llx", name, (unsigned long long) f.AddrPC.Offset);
		swfx::log(line);
	}
}

static LONG WINAPI on_crash(EXCEPTION_POINTERS* e)
{
	char line[64];
	snprintf(line, sizeof(line), "[crash] exception %08lx", e->ExceptionRecord->ExceptionCode);
	swfx::log(line);
	log_stack(*e->ContextRecord);
	return EXCEPTION_CONTINUE_SEARCH;
}

// abort() ends the process without passing the exception filter.
static void on_abort(int)
{
	swfx::log("[crash] abort");
	CONTEXT c;
	RtlCaptureContext(&c);
	log_stack(c);
}

#endif

// audio.cpp and browser code report through this
void swfx_log(const char* format, ...)
{
	char line[1024];
	va_list args;
	va_start(args, format);
	vsnprintf(line, sizeof(line), format, args);
	va_end(args);
	swfx::log(line);
}


#ifndef _XBOX
// SWFX_PROFILE=1 samples where the program is every millisecond and writes the busiest functions to the log at exit.
#include <map>
#include <thread>
#include <atomic>
namespace
{
	std::vector<std::vector<DWORD64>> g_samples;
	std::atomic<bool> g_sampling(false);
	std::thread g_sampler;
	HANDLE g_main_thread;

	void sample_loop()
	{
		HANDLE process = GetCurrentProcess();
		while (g_sampling)
		{
			Sleep(1);
			if (SuspendThread(g_main_thread) == (DWORD) -1) continue;
			CONTEXT c = {};
			c.ContextFlags = CONTEXT_FULL;
			std::vector<DWORD64> stack;
			if (GetThreadContext(g_main_thread, &c))
			{
				STACKFRAME64 f = {};
				f.AddrPC.Offset = c.Rip; f.AddrFrame.Offset = c.Rbp; f.AddrStack.Offset = c.Rsp;
				f.AddrPC.Mode = f.AddrFrame.Mode = f.AddrStack.Mode = AddrModeFlat;
				for (int i = 0; i < 14 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, g_main_thread, &f, &c, NULL, SymFunctionTableAccess64, SymGetModuleBase64, NULL) && f.AddrPC.Offset; i++)
					stack.push_back(f.AddrPC.Offset);
			}
			ResumeThread(g_main_thread);
			g_samples.push_back(stack);
		}
	}

	void profile_report()
	{
		if (!g_sampling) return;
		g_sampling = false;
		g_sampler.join();
		HANDLE process = GetCurrentProcess();
		std::map<DWORD64, std::string> names;
		auto name_of = [&](DWORD64 a) -> const std::string& {
			auto it = names.find(a);
			if (it != names.end()) return it->second;
			char buffer[sizeof(SYMBOL_INFO) + 256];
			SYMBOL_INFO* sym = (SYMBOL_INFO*) buffer;
			sym->SizeOfStruct = sizeof(SYMBOL_INFO);
			sym->MaxNameLen = 255;
			DWORD64 off = 0;
			std::string n = SymFromAddr(process, a, &off, sym) ? sym->Name : "?";
			return names[a] = n;
		};
		std::map<std::string, int> self, incl;
		for (auto& st : g_samples)
		{
			if (st.empty()) continue;
			self[name_of(st[0])]++;
			std::vector<std::string> seen;
			for (DWORD64 a : st)
			{
				const std::string& n = name_of(a);
				bool dup = false;
				for (auto& x : seen) if (x == n) dup = true;
				if (!dup) { seen.push_back(n); incl[n]++; }
			}
		}
		auto dump = [&](const char* title, std::map<std::string, int>& m) {
			std::vector<std::pair<int, std::string>> v;
			for (auto& kv : m) v.push_back({ kv.second, kv.first });
			std::sort(v.rbegin(), v.rend());
			swfx_log("[profile] %s of %d samples", title, (int) g_samples.size());
			for (size_t i = 0; i < v.size() && i < 45; i++) swfx_log("[profile] %5.1f%%  %s", v[i].first * 100.0 / g_samples.size(), v[i].second.c_str());
		};
		dump("self time", self);
		dump("with what it calls", incl);
	}

	void profile_start()
	{
		if (!getenv("SWFX_PROFILE") || g_sampling) return;
		DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_main_thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
		SymInitialize(GetCurrentProcess(), NULL, TRUE);
		g_sampling = true;
		g_sampler = std::thread(sample_loop);
		atexit(profile_report);
	}
}
#else
namespace { void profile_start() {} }
#endif

namespace
{
	using swfx::Color;
	using swfx::Point;
	using swfx::s_sink;

	struct nx_bitmap : public bitmap_info
	{
		swfx::Texture texture = 0;
		int w = 0, h = 0;
		~nx_bitmap() { if (texture && s_sink) s_sink->destroyTexture(texture); }
		int get_width() const { return w; }
		int get_height() const { return h; }
	};

	static int power_of_two(int v)
	{
		int p = 1;
		while (p < v && p < 2048) p <<= 1;
		return p;
	}

	static nx_bitmap* make_bitmap(const Uint8* data, int w, int h, int pitch, int bpp)
	{
		nx_bitmap* b = new nx_bitmap;
		b->w = w;
		b->h = h;
		if (w <= 0 || h <= 0 || !data) return b;
		int tw = power_of_two(w), th = power_of_two(h);
		std::vector<unsigned char> pixels((size_t) tw * th * 4);
		for (int y = 0; y < th; y++)
		{
			const Uint8* row = data + (int) (((y + 0.5f) * h) / th) * pitch;
			for (int x = 0; x < tw; x++)
			{
				const Uint8* s = row + (int) (((x + 0.5f) * w) / tw) * bpp;
				unsigned char* d = &pixels[((size_t) y * tw + x) * 4];
				if (bpp == 1) { d[0] = d[1] = d[2] = 255; d[3] = s[0]; }
				else { d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = bpp == 4 ? s[3] : 255; }
			}
		}
		b->texture = s_sink->createTexture(pixels.data(), tw, th);
		return b;
	}

	static float unit(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
	static Color color_of(const rgba& c) { return { c.m_r / 255.0f, c.m_g / 255.0f, c.m_b / 255.0f, c.m_a / 255.0f }; }

	// Triangles that cover less than this many pixels twice over (area times two, in canvas units) are left out: the pictures
	// in these games are made of many thousands of specks, and on the console that is most of the work. SWFX_MINAREA overrides.
#ifdef _XBOX
	static const float s_minarea = getenv("SWFX_MINAREA") ? (float) atof(getenv("SWFX_MINAREA")) * 2 : 0.3f;
#else
	static const float s_minarea = getenv("SWFX_MINAREA") ? (float) atof(getenv("SWFX_MINAREA")) * 2 : 0.0f;
#endif
	static const bool s_nocull = getenv("SWFX_NOCULL") != 0;
	static double s_mesh_ms;
	static long s_mesh_tris, s_mesh_calls, s_mesh_in, s_tiny;
	double now_ms()
	{
		LARGE_INTEGER f, c;
		QueryPerformanceFrequency(&f);
		QueryPerformanceCounter(&c);
		return c.QuadPart * 1000.0 / f.QuadPart;
	}

	struct nx_renderer : public gameswf::render_handler
	{
		matrix mat;
		cxform cx;
		float sx = 1, sy = 1, ox = 0, oy = 0;	// movie twips -> design units
		int mode = 0;	// fill: 0 none, 1 colour, 2 bitmap
		Color color = { 1, 1, 1, 1 };
		nx_bitmap* bitmap = nullptr;
		matrix fill_matrix;
		bool repeat = false;
		bool line_on = false;
		Color line_color = { 0, 0, 0, 1 };
		float line_width = 0;
		int blend = 0;
		int mask_depth = 0;
		bool submitting = false;
		std::vector<Point> points;
		float stage_x0 = 0, stage_y0 = 0, stage_x1 = 1e9f, stage_y1 = 1e9f;	// the box being drawn in

		bitmap_info* create_bitmap_info_empty() { return new nx_bitmap; }
		bitmap_info* create_bitmap_info_alpha(int w, int h, unsigned char* data) { return make_bitmap(data, w, h, w, 1); }
		bitmap_info* create_bitmap_info_rgb(image::rgb* im) { return make_bitmap(im->m_data, im->m_width, im->m_height, im->m_pitch, 3); }
		bitmap_info* create_bitmap_info_rgba(image::rgba* im) { return make_bitmap(im->m_data, im->m_width, im->m_height, im->m_pitch, 4); }
		video_handler* create_video_handler() { return 0; }

		void quad(float ax, float ay, float bx, float by, const Color& c)
		{
			Point q[6] = { { ax, ay, 0, 0 }, { bx, ay, 0, 0 }, { ax, by, 0, 0 }, { bx, ay, 0, 0 }, { bx, by, 0, 0 }, { ax, by, 0, 0 } };
			s_sink->triangles(0, false, q, 6, c, 0);
		}

		void begin_display(rgba bg, int vx, int vy, int vw, int vh, float x0, float x1, float y0, float y1)
		{
			sx = vw / (x1 - x0);
			sy = vh / (y1 - y0);
			ox = vx - x0 * sx;
			oy = vy - y0 * sy;
			stage_x0 = (float) vx; stage_y0 = (float) vy; stage_x1 = (float) (vx + vw); stage_y1 = (float) (vy + vh);
			mask_depth = 0;
			submitting = false;
			blend = 0;
			Color back = color_of(bg);
			back.a = 1;
			quad((float) vx, (float) vy, (float) (vx + vw), (float) (vy + vh), back);
		}
		void end_display()
		{
			if (mask_depth > 0) s_sink->maskEnd();
			mask_depth = 0;
		}
		void set_matrix(const matrix& m) { mat = m; }
		void set_cxform(const cxform& c) { cx = c; }
		void fill_style_disable(int side) { if (side == 0) mode = 0; }
		void fill_style_color(int side, const rgba& c)
		{
			if (side != 0) return;
			mode = 1;
			color = color_of(cx.transform(c));
		}
		void fill_style_bitmap(int side, bitmap_info* bi, const matrix& m, bitmap_wrap_mode wrap, bitmap_blend_mode)
		{
			if (side != 0) return;
			mode = 2;
			bitmap = static_cast<nx_bitmap*>(bi);
			fill_matrix = m;
			repeat = wrap != WRAP_CLAMP;
			// the colour transform's multiply; its add is not drawn on bitmaps
			color = { unit(cx.m_[0][0] + cx.m_[0][1] / 255), unit(cx.m_[1][0] + cx.m_[1][1] / 255),
				unit(cx.m_[2][0] + cx.m_[2][1] / 255), unit(cx.m_[3][0] + cx.m_[3][1] / 255) };
		}
		void line_style_disable() { line_on = false; }
		void line_style_color(rgba c) { line_on = true; line_color = color_of(cx.transform(c)); }
		void line_style_width(float w) { line_width = w; }
		void set_antialiased(bool) {}
		bool test_stencil_buffer(const rect&, Uint8) { return false; }
		void set_blend_mode(Uint8 m) { blend = m == 1 ? 0 : m; }

		// The canvas has one level of mask: shapes of masks inside a mask are left out.
		void begin_submit_mask()
		{
			submitting = true;
			if (mask_depth == 0) s_sink->maskBegin();
		}
		void end_submit_mask()
		{
			submitting = false;
			if (mask_depth++ == 0) s_sink->maskShow();
		}
		void disable_mask()
		{
			if (mask_depth > 0 && --mask_depth == 0) s_sink->maskEnd();
		}
		// the shape's place on the stage, in movie twips after its matrix: out of the box it is drawn in, there is nothing to do
		bool is_visible(const rect& r)
		{
			float x0 = r.m_x_min * sx + ox, x1 = r.m_x_max * sx + ox, y0 = r.m_y_min * sy + oy, y1 = r.m_y_max * sy + oy;
			if (x0 > x1) std::swap(x0, x1);
			if (y0 > y1) std::swap(y0, y1);
			static const bool off = getenv("SWFX_NOCULL") != 0;
			return off || !(x1 < stage_x0 || x0 > stage_x1 || y1 < stage_y0 || y0 > stage_y1);
		}
		void set_cursor(cursor_type) {}
		void open() {}

		bool skipping() const { return submitting && mask_depth > 0; }

		void mesh(const void* coords, int n, int step)
		{
			const Sint16* c = (const Sint16*) coords;
			if ((!mode && !submitting) || skipping()) return;
			if (mode == 2 && (!bitmap || !bitmap->texture)) return;
			bool textured = mode == 2;

			float a = mat.m_[0][0] * sx, b = mat.m_[0][1] * sx, tx = mat.m_[0][2] * sx + ox;
			float d = mat.m_[1][0] * sy, e = mat.m_[1][1] * sy, ty = mat.m_[1][2] * sy + oy;
			float ua = 0, ub = 0, uc = 0, va = 0, vb = 0, vc = 0;
			if (textured)
			{
				float iw = 1.0f / bitmap->w, ih = 1.0f / bitmap->h;
				ua = fill_matrix.m_[0][0] * iw; ub = fill_matrix.m_[0][1] * iw; uc = fill_matrix.m_[0][2] * iw;
				va = fill_matrix.m_[1][0] * ih; vb = fill_matrix.m_[1][1] * ih; vc = fill_matrix.m_[1][2] * ih;
			}
			// Small batches, so what is made is still in the processor's cache when the canvas takes it. Left out: empty
			// triangles, those outside the stage, and those too small to show.
			const double t0 = now_ms();
			const Sint16* end = c + (size_t) n * 2;
			Point out[3 * 96];
			Point* o = out;
			const int bitmap_texture = textured ? bitmap->texture : 0;
			const bool wrap = textured && repeat;
			for (int i = 0; i + 2 < n; i += step)
			{
				const Sint16* p = c + i * 2;
				// strips are stitched together with repeated points: skip the empty triangles
				if ((p[0] == p[2] && p[1] == p[3]) || (p[2] == p[4] && p[3] == p[5])) continue;
				float x0 = p[0], y0 = p[1], x1 = p[2], y1 = p[3], x2 = p[4], y2 = p[5];
				float X0 = a * x0 + b * y0 + tx, Y0 = d * x0 + e * y0 + ty;
				float X1 = a * x1 + b * y1 + tx, Y1 = d * x1 + e * y1 + ty;
				float X2 = a * x2 + b * y2 + tx, Y2 = d * x2 + e * y2 + ty;
				s_mesh_in++;
				if (!s_nocull)
				{
					if ((X0 < stage_x0 && X1 < stage_x0 && X2 < stage_x0) || (X0 > stage_x1 && X1 > stage_x1 && X2 > stage_x1) ||
						(Y0 < stage_y0 && Y1 < stage_y0 && Y2 < stage_y0) || (Y0 > stage_y1 && Y1 > stage_y1 && Y2 > stage_y1)) continue;
					float ar = (X1 - X0) * (Y2 - Y0) - (X2 - X0) * (Y1 - Y0);
					if (ar < 0) ar = -ar;
					if (ar < s_minarea) { s_tiny++; continue; }
				}
				o[0].x = X0; o[0].y = Y0; o[1].x = X1; o[1].y = Y1; o[2].x = X2; o[2].y = Y2;
				if (textured)
				{
					o[0].u = ua * x0 + ub * y0 + uc; o[0].v = va * x0 + vb * y0 + vc;
					o[1].u = ua * x1 + ub * y1 + uc; o[1].v = va * x1 + vb * y1 + vc;
					o[2].u = ua * x2 + ub * y2 + uc; o[2].v = va * x2 + vb * y2 + vc;
				}
				else o[0].u = o[0].v = o[1].u = o[1].v = o[2].u = o[2].v = 0;
				o += 3;
				if (o == out + 3 * 96)
				{
					s_sink->triangles(bitmap_texture, wrap, out, 3 * 96, color, blend);
					s_mesh_tris += 96;
					o = out;
				}
			}
			(void) end;
			if (o != out)
			{
				s_sink->triangles(bitmap_texture, wrap, out, (int) (o - out), color, blend);
				s_mesh_tris += (o - out) / 3;
			}
			s_mesh_ms += now_ms() - t0;
			s_mesh_calls++;
		}
		void draw_mesh_strip(const void* coords, int n) { mesh(coords, n, 1); }
		void draw_triangle_list(const void* coords, int n) { mesh(coords, n, 3); }

		void draw_line_strip(const void* coords, int n)
		{
			if (!line_on || skipping()) return;
			const Sint16* c = (const Sint16*) coords;
			float hw = line_width * sx * mat.get_max_scale() * 0.5f;
			if (hw < 0.5f) hw = 0.5f;
			points.clear();
			for (int i = 0; i + 1 < n; i++)
			{
				point p, a, b;
				p = point(c[i * 2], c[i * 2 + 1]); mat.transform(&a, p);
				p = point(c[i * 2 + 2], c[i * 2 + 3]); mat.transform(&b, p);
				a = point(a.m_x * sx + ox, a.m_y * sy + oy);
				b = point(b.m_x * sx + ox, b.m_y * sy + oy);
				float dx = b.m_x - a.m_x, dy = b.m_y - a.m_y, len = sqrtf(dx * dx + dy * dy);
				if (len == 0) continue;
				float nx = -dy / len * hw, ny = dx / len * hw;
				Point q[6] = { { a.m_x + nx, a.m_y + ny, 0, 0 }, { b.m_x + nx, b.m_y + ny, 0, 0 }, { a.m_x - nx, a.m_y - ny, 0, 0 },
					{ b.m_x + nx, b.m_y + ny, 0, 0 }, { b.m_x - nx, b.m_y - ny, 0, 0 }, { a.m_x - nx, a.m_y - ny, 0, 0 } };
				points.insert(points.end(), q, q + 6);
			}
			if (!points.empty()) s_sink->triangles(0, false, points.data(), (int) points.size(), line_color, blend);
		}

		void draw_bitmap(const matrix& m, bitmap_info* bi, const rect& r, const rect& uv, rgba tint)
		{
			nx_bitmap* bm = static_cast<nx_bitmap*>(bi);
			if (!bm->texture || skipping()) return;
			point in[4] = { point(r.m_x_min, r.m_y_min), point(r.m_x_max, r.m_y_min), point(r.m_x_min, r.m_y_max), point(r.m_x_max, r.m_y_max) };
			point t[4] = { point(uv.m_x_min, uv.m_y_min), point(uv.m_x_max, uv.m_y_min), point(uv.m_x_min, uv.m_y_max), point(uv.m_x_max, uv.m_y_max) };
			Point p[4];
			for (int k = 0; k < 4; k++)
			{
				point q;
				m.transform(&q, in[k]);
				p[k] = { q.m_x * sx + ox, q.m_y * sy + oy, t[k].m_x, t[k].m_y };
			}
			Point six[6] = { p[0], p[1], p[2], p[1], p[3], p[2] };
			s_sink->triangles(bm->texture, false, six, 6, color_of(tint), blend);
		}
	};

	// ---------------------------------------------------------------- player
	swfx_audio* s_audio;
	gc_ptr<player> s_player;
	gc_ptr<root> s_movie;
	std::string s_title, s_notice;
	float s_owed, s_frame = 1.0f / 30;
	long s_frames;
	int s_mouse_x, s_mouse_y, s_buttons;
	struct { float x, y, w, h; } s_stage = { 0, 0, 1, 1 };

	void gameswf_log(bool error, const char* message)
	{
		std::string m = message;
		while (!m.empty() && (m.back() == '\n' || m.back() == '\r')) m.pop_back();
		swfx::log((error ? "[swf] error: " : "[swf] ") + m);
		if (error && m.find("No available video render") != std::string::npos) s_notice = "THIS ONE HAS VIDEO, WHICH SWFX CANNOT PLAY";
	}

	// Paths from the engine are UTF-8; gameswf's own file opening is not. Names outside the system's code page
	// still open this way.
	static tu_file* open_file(const char* path)
	{
		FILE* f = swfx::files::open(path, "rb");
		return f ? new tu_file(f, true) : new tu_file(path, "rb");
	}

	void on_fscommand(character*, const char*, const char*) {}
}

namespace swfx
{
	void start(Sink* sink)
	{
		if (s_sink) { s_sink = sink; return; }
		s_sink = sink;
#ifdef _XBOX
		s_log = files::open(files::writeDir() + "swfx.log", "w");
#else
		const wchar_t* other = _wgetenv(L"SWFX_LOG");
		s_log = other ? _wfopen(other, L"w") : files::open(files::writeDir() + "swfx.log", "w");
		SetUnhandledExceptionFilter(on_crash);
		signal(SIGABRT, on_abort);
#endif
		// The engine frees its graphics device before statics such as the player are destroyed, so by then there
		// is no sink to give textures back to. Registered after the player's own exit handler, so it runs before it.
		atexit([] { s_sink = nullptr; });
		register_log_callback(gameswf_log);
		register_file_opener_callback(open_file);
		register_fscommand_callback(on_fscommand);
		set_render_handler(new nx_renderer);
		s_audio = swfx_create_audio();
		set_sound_handler(s_audio);
		set_curve_max_pixel_error(1.0f);
	}

	void close()
	{
		if (!s_player.get_ptr()) return;
		s_audio->stop_all_sounds();
		s_audio->shutdown_listeners();
		s_movie = NULL;
		s_player = NULL;
	}

	bool isOpen() { return s_movie.get_ptr() != NULL; }
	std::string title() { return s_title; }
	bool keyAsked(int code) { return code >= 0 && code < 256 && gameswf::g_keys_asked[code]; }
	std::string controlsFile()
	{
		std::string text;
		FILE* f = files::open(files::appDir() + "controls.ini", "rb");
		if (!f) return text;
		char part[512];
		for (size_t n; (n = fread(part, 1, sizeof(part), f)) > 0 && text.size() < 16384; ) text.append(part, n);
		fclose(f);
		return text;
	}
	std::string notice() { return isOpen() ? s_notice : std::string(); }

	bool open(const std::string& path)
	{
		close();
		s_player = new player();
		if (get_glyph_provider() == NULL) set_glyph_provider(swfx_create_glyph_provider());
		size_t slash = path.find_last_of("\\/");
		s_title = slash == std::string::npos ? path : path.substr(slash + 1);
		s_player->set_workdir(slash == std::string::npos ? "" : path.substr(0, slash + 1).c_str());
		s_player->set_url(swfx_origin_url(path).c_str());
		log("[swf] open " + path);
		memset(gameswf::g_keys_asked, 0, sizeof(gameswf::g_keys_asked));
#ifdef _XBOX
		MEMORYSTATUS memory;
		GlobalMemoryStatus(&memory);
		swfx_log("[mem] %lu KB free", (unsigned long) (memory.dwAvailPhys / 1024));
#endif
		s_notice = warning(path);
		s_movie = s_player->load_file(path.c_str());
		if (s_movie.get_ptr() == NULL)
		{
			log("[swf] cannot load " + path);
			s_player = NULL;
			return false;
		}
		float fps = s_movie->get_movie_fps();
		s_frame = 1.0f / (fps > 0 ? fps : 30);
		s_owed = s_frame;
		s_frames = 0;
		profile_start();
		s_mouse_x = s_mouse_y = s_buttons = 0;
		return true;
	}

	// Where the time goes: the log gets the average of each 120 frames, in milliseconds.
	double s_adv_ms, s_dsp_ms;
	int s_adv_n, s_dsp_n;

	void advance(float seconds)
	{
		if (!isOpen()) return;
		s_owed += seconds;
		if (s_owed > 0.25f) s_owed = 0.25f;
		for (int step = 0; step < 2 && s_owed >= s_frame && isOpen(); step++)
		{
			s_owed -= s_frame;
			swfx_clock_ms = s_frames++ * s_frame * 1000.0;
			s_movie->notify_mouse_state(s_mouse_x, s_mouse_y, s_buttons);
			double t0 = now_ms();
			s_movie->advance(s_frame * 1.001f);
			s_audio->dispatch();
			s_adv_ms += now_ms() - t0;
			s_adv_n++;
		}
	}

	void mouse(float x, float y, int buttons)
	{
		if (!isOpen()) return;
		s_mouse_x = (int) ((x - s_stage.x) * s_movie->get_movie_width() / s_stage.w);
		s_mouse_y = (int) ((y - s_stage.y) * s_movie->get_movie_height() / s_stage.h);
		s_buttons = buttons;
	}

	void mouseInMovie(int x, int y, int buttons)
	{
		s_mouse_x = x;
		s_mouse_y = y;
		s_buttons = buttons;
	}

	void key(int code, bool down)
	{
		if (isOpen()) s_player->notify_key_event((gameswf::key::code) code, down);
	}

	void display(float x, float y, float w, float h)
	{
		if (!isOpen()) return;
		float mw = (float) s_movie->get_movie_width(), mh = (float) s_movie->get_movie_height();
		float k = w / mw < h / mh ? w / mw : h / mh;
		s_stage.w = mw * k;
		s_stage.h = mh * k;
		s_stage.x = x + (w - s_stage.w) / 2;
		s_stage.y = y + (h - s_stage.h) / 2;
		s_movie->set_display_viewport((int) s_stage.x, (int) s_stage.y, (int) s_stage.w, (int) s_stage.h);
		s_sink->clip(s_stage.x, s_stage.y, s_stage.w, s_stage.h);
		double t0 = now_ms();
		s_movie->display();
		s_dsp_ms += now_ms() - t0;
		if (++s_dsp_n == 120)
		{
			swfx_log("[perf] advance %.1f ms, display %.1f ms (building triangles %.1f; %ld drawn, %ld left out as too small, %ld seen; %ld meshes; %d frames)", s_adv_n ? s_adv_ms / s_adv_n : 0.0, s_dsp_ms / s_dsp_n, s_mesh_ms / s_dsp_n, s_mesh_tris / s_dsp_n, s_tiny / s_dsp_n, s_mesh_in / s_dsp_n, s_mesh_calls / s_dsp_n, s_adv_n);
			s_tiny = 0;
			s_mesh_ms = 0; s_mesh_tris = s_mesh_calls = s_mesh_in = 0;
			s_adv_ms = s_dsp_ms = 0; s_adv_n = s_dsp_n = 0;
		}
	}

	void mix(short* out, int frames)
	{
		if (s_audio) s_audio->mix(out, frames);
		else memset(out, 0, frames * 4);
	}

	std::string warning(const std::string& path)
	{
		unsigned char head[8192] = {};
		tu_file* f = open_file(path.c_str());
		int got = f->read_bytes(head, 8);
		if (got < 8 || (memcmp(head, "FWS", 3) && memcmp(head, "CWS", 3) && memcmp(head, "ZWS", 3)))
		{
			delete f;
			return "NOT A SWF FILE";
		}
		if (head[0] == 'Z') { delete f; return "LZMA PACKED: NOT SUPPORTED"; }
		// Flash 9 and later say in their FileAttributes tag, the first one, whether the scripts are ActionScript 3
		int version = head[3];
		std::vector<unsigned char> body(4096);
		int n = f->read_bytes(body.data(), (int) body.size());
		delete f;
		unsigned char out[64] = {};
		if (head[0] == 'C')
		{
			z_stream z = {};
			if (inflateInit(&z) != Z_OK) return "";
			z.next_in = body.data();
			z.avail_in = n;
			z.next_out = out;
			z.avail_out = sizeof(out);
			inflate(&z, Z_SYNC_FLUSH);
			inflateEnd(&z);
		}
		else memcpy(out, body.data(), n < (int) sizeof(out) ? n : sizeof(out));
		if (version < 9) return "";
		int rect_bytes = (5 + (out[0] >> 3) * 4 + 7) / 8;
		int at = rect_bytes + 4;	// frame rate and count
		int tag = (out[at] | out[at + 1] << 8) >> 6;
		return tag == 69 && (out[at + 2] & 0x08) ? "ACTIONSCRIPT 3: SCRIPTS WILL NOT RUN" : "";
	}

	std::vector<Entry> list(const std::string& folder)
	{
		std::vector<Entry> out;
		if (folder.compare(0, 4, "http") == 0) return netListing(folder);
		if (folder.empty())
		{
			if (!library().empty()) out.push_back({ "NETWORK LIBRARY", library(), true });
			for (const std::string& d : files::drives()) out.push_back({ d, d, true });
			return out;
		}
		std::string base = folder.back() == '/' ? folder : folder + "/";
		for (const files::Found& f : files::list(folder))
		{
			if (f.name.empty() || f.name[0] == '.' || f.name[0] == '$') continue;
			if (!f.folder && (f.name.size() < 4 || _stricmp(f.name.c_str() + f.name.size() - 4, ".swf") != 0)) continue;
			out.push_back({ f.name, base + f.name + (f.folder ? "/" : ""), f.folder });
		}
		std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) {
			return a.folder != b.folder ? a.folder : _stricmp(a.name.c_str(), b.name.c_str()) < 0;
		});
		return out;
	}

	std::string parent(const std::string& folder)
	{
		if (!library().empty() && folder == library()) return "";
		std::string f = folder;
		while (!f.empty() && (f.back() == '/' || f.back() == '\\')) f.pop_back();
		size_t slash = f.find_last_of("/\\");
		return slash == std::string::npos ? "" : f.substr(0, slash + 1);
	}
}
