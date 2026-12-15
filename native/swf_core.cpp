// SPDX-License-Identifier: GPL-3.0-only
// gameswf, driven for the Nexgen Redux engine: the renderer, the player and the file list.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#include <signal.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <filesystem>

#include "base/image.h"
#include "base/tu_file.h"
#include "gameswf/gameswf.h"
#include "gameswf/gameswf_player.h"
#include "gameswf/gameswf_root.h"
#include "gameswf/gameswf_types.h"
#include "zlib.h"
#include "audio.h"
#include "fonts.h"
#include "origin.h"
#include "swf_host.h"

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
		bool is_visible(const rect&) { return true; }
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
			points.clear();
			for (int i = 0; i + 2 < n; i += step)
			{
				const Sint16* p = c + i * 2;
				// strips are stitched together with repeated points: skip the empty triangles
				if ((p[0] == p[2] && p[1] == p[3]) || (p[2] == p[4] && p[3] == p[5])) continue;
				for (int k = 0; k < 3; k++)
				{
					float x = p[k * 2], y = p[k * 2 + 1];
					points.push_back({ a * x + b * y + tx, d * x + e * y + ty, ua * x + ub * y + uc, va * x + vb * y + vc });
				}
			}
			if (!points.empty())
				s_sink->triangles(textured ? bitmap->texture : 0, textured && repeat, points.data(), (int) points.size(), color, blend);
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
	std::string s_title;
	float s_owed, s_frame = 1.0f / 30;
	long s_frames;
	int s_mouse_x, s_mouse_y, s_buttons;
	struct { float x, y, w, h; } s_stage = { 0, 0, 1, 1 };

	void gameswf_log(bool error, const char* message)
	{
		std::string m = message;
		while (!m.empty() && (m.back() == '\n' || m.back() == '\r')) m.pop_back();
		swfx::log((error ? "[swf] error: " : "[swf] ") + m);
	}

	// Paths from the engine are UTF-8; gameswf's own file opening is not. Names outside the system's code page
	// still open this way.
	static tu_file* open_file(const char* path)
	{
		std::error_code error;
		std::filesystem::path wide = std::filesystem::u8path(path);
		FILE* f = _wfopen(wide.c_str(), L"rb");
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
		wchar_t exe[MAX_PATH];
		GetModuleFileNameW(NULL, exe, MAX_PATH);
		std::filesystem::path beside = std::filesystem::path(exe).parent_path() / L"swfx.log";
		if (const wchar_t* other = _wgetenv(L"SWFX_LOG")) beside = other;
		s_log = _wfopen(beside.c_str(), L"w");
		SetUnhandledExceptionFilter(on_crash);
		signal(SIGABRT, on_abort);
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
		s_mouse_x = s_mouse_y = s_buttons = 0;
		return true;
	}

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
			s_movie->advance(s_frame * 1.001f);
			s_audio->dispatch();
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
		s_movie->display();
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
			DWORD drives = GetLogicalDrives();
			for (int i = 0; i < 26; i++)
				if (drives & (1u << i))
				{
					std::string d = std::string(1, (char) ('A' + i)) + ":/";
					out.push_back({ d, d, true });
				}
			return out;
		}
		std::error_code error;
		std::filesystem::directory_iterator it(std::filesystem::u8path(folder), std::filesystem::directory_options::skip_permission_denied, error), end;
		for (; !error && it != end; it.increment(error))
		{
			std::error_code bad;
			bool dir = it->is_directory(bad);
			std::string name = it->path().filename().u8string();
			if (name.empty() || name[0] == '.' || name[0] == '$') continue;
			std::string ext = it->path().extension().u8string();
			std::transform(ext.begin(), ext.end(), ext.begin(), [](char c) { return (char) tolower((unsigned char) c); });
			if (!dir && ext != ".swf") continue;
			out.push_back({ name, it->path().generic_u8string() + (dir ? "/" : ""), dir });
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
