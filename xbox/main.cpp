// SPDX-License-Identifier: GPL-3.0-only
// SwfX on the original Xbox: plays D:\data\game.swf inside a CRT monitor, with the controller standing in
// for the mouse and keyboard. D:\data\autoplay.txt (run/click/mouse lines) drives it unattended for testing.
#include <xtl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/tu_file.h"
#include "gameswf/gameswf.h"
#include "gameswf/gameswf_player.h"
#include "gameswf/gameswf_root.h"
#include "swfx_xbox.h"

using namespace gameswf;

extern double swfx_clock_ms;	// gameswf_action.cpp: what getTimer() returns

#define DATA "D:\\data\\"
#define TITLE_DIR "E:\\UDATA\\5452001E\\"

// ---------------------------------------------------------------- log
static HANDLE s_log = INVALID_HANDLE_VALUE;
static void log_init()
{
	ANSI_STRING drive, target;
	RtlInitAnsiString(&drive, "\\??\\E:");
	RtlInitAnsiString(&target, "\\Device\\Harddisk0\\Partition1\\");
	IoCreateSymbolicLink(&drive, &target);
	CreateDirectoryA("E:\\UDATA", NULL);
	CreateDirectoryA("E:\\UDATA\\5452001E", NULL);
	s_log = CreateFileA(TITLE_DIR "swfx.log", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

void swfx_log(const char* fmt, ...)
{
	char line[400];
	va_list ap;
	va_start(ap, fmt);
	int n = _vsnprintf(line, sizeof(line) - 2, fmt, ap);
	va_end(ap);
	if (n < 0) n = sizeof(line) - 2;
	line[n++] = '\n';
	line[n] = 0;
	OutputDebugStringA(line);
	DWORD written;
	if (s_log != INVALID_HANDLE_VALUE) { WriteFile(s_log, line, n, &written, NULL); FlushFileBuffers(s_log); }
}

static void log_memory(const char* when)
{
	MEMORYSTATUS m;
	GlobalMemoryStatus(&m);
	swfx_log("[mem] %s: %lu KB free of %lu KB", when, (unsigned long) (m.dwAvailPhys / 1024), (unsigned long) (m.dwTotalPhys / 1024));
}

static int s_script_errors;
static void gameswf_log(bool error, const char* message)
{
	// a running movie can repeat one complaint every frame: keep the first couple of hundred
	if (error && ++s_script_errors > 200) return;
	if (error || s_script_errors < 200) swfx_log("[swf] %s", message);
}
static tu_file* open_file(const char* path) { return new tu_file(path, "rb"); }

// ---------------------------------------------------------------- video
static IDirect3D8* s_d3d;
static IDirect3DDevice8* s_dev;

// The tube's opening; keep in step with LAYOUT in crt.py
struct layout { int w, h, sx, sy, sw, sh; };
static layout s_layout;

static bool video_init()
{
	bool hd = (XGetVideoFlags() & XC_VIDEO_FLAGS_HDTV_720p) != 0;
	Direct3D_SetPushBufferSize(2 * 1024 * 1024, 128 * 1024);
	s_d3d = Direct3DCreate8(D3D_SDK_VERSION);
	if (!s_d3d) return false;
	for (;;)
	{
		static const layout HD = { 1280, 720, 128, 40, 1024, 592 }, SD = { 640, 480, 40, 30, 560, 384 };
		s_layout = hd ? HD : SD;
		D3DPRESENT_PARAMETERS pp;
		memset(&pp, 0, sizeof(pp));
		pp.BackBufferWidth = s_layout.w;
		pp.BackBufferHeight = s_layout.h;
		pp.BackBufferFormat = D3DFMT_X8R8G8B8;
		pp.BackBufferCount = 1;
		pp.EnableAutoDepthStencil = TRUE;
		pp.AutoDepthStencilFormat = D3DFMT_D24S8;	// the stencil carries Flash masks
		pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
		if (hd) pp.Flags = D3DPRESENTFLAG_PROGRESSIVE | D3DPRESENTFLAG_WIDESCREEN;
		pp.FullScreen_RefreshRateInHz = 60;
		pp.FullScreen_PresentationInterval = D3DPRESENT_INTERVAL_ONE;
		if (SUCCEEDED(s_d3d->CreateDevice(0, D3DDEVTYPE_HAL, NULL, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &s_dev))) break;
		if (!hd) return false;
		hd = false;
	}
	swfx_log("[video] %dx%d", s_layout.w, s_layout.h);
	return true;
}

// ---------------------------------------------------------------- input
enum scheme { SCHEME_TWIN, SCHEME_CURSOR, SCHEME_KEYS, SCHEMES };
static const char* SCHEME_NAMES[SCHEMES] = { "twin", "cursor", "keys" };

struct controls
{
	scheme mode;
	float x, y;	// the virtual mouse, in movie pixels
	int buttons;
	bool held[256];
	HANDLE pad;
	WORD old_black;
};

static void set_key(player* pl, controls& c, int code, bool down)
{
	if (c.held[code] == down) return;
	c.held[code] = down;
	pl->notify_key_event((key::code) code, down);
}

static float axis(SHORT v)
{
	float f = v / 32767.0f;
	if (f > -0.22f && f < 0.22f) return 0;
	return f * (f < 0 ? -f : f);	// finer near the centre
}

static void read_pad(player* pl, controls& c, float dt, int movie_w, int movie_h)
{
	if (!c.pad) c.pad = XInputOpen(XDEVICE_TYPE_GAMEPAD, 0, XDEVICE_NO_SLOT, NULL);
	XINPUT_STATE st;
	if (!c.pad || XInputGetState(c.pad, &st) != ERROR_SUCCESS) return;
	const XINPUT_GAMEPAD& g = st.Gamepad;
	WORD w = g.wButtons;
	const BYTE* an = g.bAnalogButtons;
	bool a = an[XINPUT_GAMEPAD_A] > 48, b = an[XINPUT_GAMEPAD_B] > 48, x = an[XINPUT_GAMEPAD_X] > 48, y = an[XINPUT_GAMEPAD_Y] > 48;
	bool lt = an[XINPUT_GAMEPAD_LEFT_TRIGGER] > 48, rt = an[XINPUT_GAMEPAD_RIGHT_TRIGGER] > 48;
	bool left = (w & XINPUT_GAMEPAD_DPAD_LEFT) != 0, right = (w & XINPUT_GAMEPAD_DPAD_RIGHT) != 0;
	bool up = (w & XINPUT_GAMEPAD_DPAD_UP) != 0, down = (w & XINPUT_GAMEPAD_DPAD_DOWN) != 0;
	float lx = axis(g.sThumbLX), ly = axis(g.sThumbLY), rx = axis(g.sThumbRX), ry = axis(g.sThumbRY);

	// Black cycles the control scheme
	if (an[XINPUT_GAMEPAD_BLACK] > 48)
	{
		if (!c.old_black)
		{
			c.mode = (scheme) ((c.mode + 1) % SCHEMES);
			for (int k = 0; k < 256; k++) if (c.held[k]) set_key(pl, c, k, false);
			swfx_log("[pad] scheme %s", SCHEME_NAMES[c.mode]);
		}
		c.old_black = 1;
	}
	else c.old_black = 0;

	float mx = 0, my = 0, speed = 520;
	int buttons = 0;
	if (c.mode == SCHEME_TWIN)
	{
		set_key(pl, c, 'A', left || lx < -0.2f);
		set_key(pl, c, 'D', right || lx > 0.2f);
		set_key(pl, c, 'W', up || ly > 0.2f);
		set_key(pl, c, 'S', down || ly < -0.2f);
		mx = rx; my = -ry;
		buttons = (rt || a) ? 1 : 0;
		set_key(pl, c, 'R', x);
		set_key(pl, c, key::SPACE, y);
		set_key(pl, c, key::SHIFT, b || lt);
	}
	else if (c.mode == SCHEME_CURSOR)
	{
		mx = lx + rx; my = -(ly + ry);
		if (left) mx = -0.3f;
		if (right) mx = 0.3f;
		if (up) my = -0.3f;
		if (down) my = 0.3f;
		if (lt) speed *= 0.4f;
		if (rt) speed *= 1.8f;
		buttons = a ? 1 : 0;
		set_key(pl, c, key::ESCAPE, b);
		set_key(pl, c, key::SPACE, x);
		set_key(pl, c, key::ENTER, y);
	}
	else
	{
		set_key(pl, c, key::LEFT, left || lx < -0.2f);
		set_key(pl, c, key::RIGHT, right || lx > 0.2f);
		set_key(pl, c, key::UP, up || ly > 0.2f);
		set_key(pl, c, key::DOWN, down || ly < -0.2f);
		set_key(pl, c, key::SPACE, a);
		set_key(pl, c, 'Z', b);
		set_key(pl, c, 'X', x);
		set_key(pl, c, 'C', y);
		mx = rx; my = -ry;
		buttons = rt ? 1 : 0;
	}
	set_key(pl, c, key::ESCAPE, (w & XINPUT_GAMEPAD_START) != 0 || (c.mode == SCHEME_CURSOR && b));
	c.x += mx * speed * dt;
	c.y += my * speed * dt;
	if (c.x < 0) c.x = 0;
	if (c.y < 0) c.y = 0;
	if (c.x > movie_w - 1) c.x = (float) (movie_w - 1);
	if (c.y > movie_h - 1) c.y = (float) (movie_h - 1);
	c.buttons = buttons;
}

static scheme read_scheme()
{
	scheme s = SCHEME_TWIN;
	FILE* f = fopen(DATA "game.pad", "r");
	if (!f) return s;
	char line[64];
	while (fgets(line, sizeof(line), f))
		for (int i = 0; i < SCHEMES; i++)
			if (strncmp(line, "scheme=", 7) == 0 && strncmp(line + 7, SCHEME_NAMES[i], strlen(SCHEME_NAMES[i])) == 0) s = (scheme) i;
	fclose(f);
	return s;
}

// ---------------------------------------------------------------- unattended test script
struct autoplay
{
	FILE* f;
	int wait;
	int clicks;	// frames left in a click

	bool step(controls& c)
	{
		if (!f) return false;
		if (clicks > 0)
		{
			clicks--;
			c.buttons = (clicks >= 2 && clicks < 4) ? 1 : 0;
			return true;
		}
		while (wait == 0)
		{
			char line[128];
			int a, b, d;
			if (!fgets(line, sizeof(line), f)) { fclose(f); f = 0; swfx_log("[auto] script finished"); return false; }
			if (sscanf(line, "run %d", &a) == 1) wait = a;
			else if (sscanf(line, "mouse %d %d %d", &a, &b, &d) == 3) { c.x = (float) a; c.y = (float) b; c.buttons = d; }
			else if (sscanf(line, "click %d %d", &a, &b) == 2) { c.x = (float) a; c.y = (float) b; c.buttons = 0; clicks = 6; return true; }
		}
		wait--;
		return true;
	}
};

// ---------------------------------------------------------------- main
static void halt(const char* why)
{
	swfx_log("[boot] %s", why);
	for (;;) Sleep(1000);
}

int main()
{
	log_init();
	log_memory("boot");
	XInitDevices(0, NULL);
	if (!video_init()) halt("no video");

	register_log_callback(gameswf_log);
	register_file_opener_callback(open_file);
	set_render_handler(swfx_create_renderer(s_dev));
	set_curve_max_pixel_error(1.6f);	// fewer triangles from curves; the CPU transforms every one

	char path[64];
	_snprintf(path, sizeof(path), DATA "crt_%s.raw", s_layout.h == 720 ? "720" : "480");
	if (!swfx_load_overlay(s_dev, path, s_layout.w, s_layout.h)) halt("no monitor overlay");

	gc_ptr<player> pl = new player();
	gc_ptr<root> movie = pl->load_file(DATA "game.swf");
	if (movie == NULL) halt("cannot load D:\\data\\game.swf");
	int mw = movie->get_movie_width(), mh = movie->get_movie_height();
	float fps = movie->get_movie_fps();
	swfx_log("[swf] %dx%d @ %.0f fps", mw, mh, fps);
	log_memory("loaded");

	// the stage: as large as the tube allows, centred, the movie's own shape
	int vw = s_layout.sw, vh = vw * mh / mw;
	if (vh > s_layout.sh) { vh = s_layout.sh; vw = vh * mw / mh; }
	int vx = s_layout.sx + (s_layout.sw - vw) / 2, vy = s_layout.sy + (s_layout.sh - vh) / 2;

	static controls c;
	c.mode = read_scheme();
	c.x = mw * 0.5f;
	c.y = mh * 0.5f;
	static autoplay bot;
	bot.f = fopen(DATA "autoplay.txt", "r");
	swfx_log("[pad] scheme %s%s", SCHEME_NAMES[c.mode], bot.f ? " (autoplay)" : "");

	LARGE_INTEGER freq, last, now;
	QueryPerformanceFrequency(&freq);
	QueryPerformanceCounter(&last);
	double frame_s = 1.0 / fps, owed = 0, window = 0, t_advance = 0, t_display = 0;
	long frames = 0, shown = 0, stepped = 0;
	for (;;)
	{
		QueryPerformanceCounter(&now);
		double dt = (double) (now.QuadPart - last.QuadPart) / (double) freq.QuadPart;
		last = now;
		window += dt;
		if (dt > 0.25) dt = 0.25;
		owed += dt;

		if (!bot.f) read_pad(pl.get_ptr(), c, (float) dt, mw, mh);

		// One movie frame per picture at most: a slow scene runs slow rather than skipping drawing.
		// The test script gets exactly one every time, so its frame counts match the PC player's.
		if (bot.f || owed >= frame_s)
		{
			bot.step(c);
			owed -= frame_s;
			if (owed > frame_s) owed = frame_s;
			if (owed < 0) owed = 0;
			swfx_clock_ms = frames * frame_s * 1000.0;
			movie->set_display_viewport(vx, vy, vw, vh);
			movie->notify_mouse_state((int) c.x, (int) c.y, c.buttons);
			LARGE_INTEGER t0, t1;
			QueryPerformanceCounter(&t0);
			movie->advance((float) frame_s * 1.001f);
			QueryPerformanceCounter(&t1);
			t_advance += (double) (t1.QuadPart - t0.QuadPart) / (double) freq.QuadPart;
			frames++;
			stepped++;
		}

		s_dev->Clear(0, NULL, D3DCLEAR_TARGET | D3DCLEAR_STENCIL | D3DCLEAR_ZBUFFER, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
		s_dev->BeginScene();
		LARGE_INTEGER t0, t1;
		QueryPerformanceCounter(&t0);
		movie->display();
		QueryPerformanceCounter(&t1);
		t_display += (double) (t1.QuadPart - t0.QuadPart) / (double) freq.QuadPart;
		bool arrow = c.mode == SCHEME_CURSOR && !swfx_cursor_hidden();
		swfx_draw_overlay(arrow ? vx + c.x * vw / mw : -1.0f, arrow ? vy + c.y * vh / mh : -1.0f, 0, 0, s_layout.w, s_layout.h);
		s_dev->EndScene();
		s_dev->Present(NULL, NULL, NULL, NULL);
		shown++;

		if (window >= 5.0)
		{
			swfx_renderer_stats s = swfx_get_stats();
			swfx_log("[perf] movie frame %ld: %.1f pictures/s, %.1f movie frames/s, advance %.1f ms, draw %.1f ms, %d tris, %d draws, textures %d KB, %d script errors",
				frames, shown / window, stepped / window, stepped ? t_advance * 1000 / stepped : 0.0, t_display * 1000 / shown,
				s.triangles, s.draws, s.texture_kb, s_script_errors);
			log_memory("running");
			window = t_advance = t_display = 0;
			shown = stepped = 0;
		}
	}
}
