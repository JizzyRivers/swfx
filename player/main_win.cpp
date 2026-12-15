// SPDX-License-Identifier: GPL-3.0-only
// SwfX for Windows.
//   swfx.exe [movie.swf | folder] [--no-crt] [--mute] [--script file] [--wav file] [--log file]
// Without a movie the file explorer opens. Keys the player keeps for itself: F1 monitor frame, F2 explorer, F5 restart, F9 screenshot, F10 mute,
// F11 or Alt+Enter full screen. Everything else goes to the movie.
// --script runs unattended, one movie frame per picture, with the commands
//   run N | mouse X Y B | click X Y | key CODE 0|1 | shot name.png | var path | quit
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <mmsystem.h>
#include <d3d9.h>
#include <dbghelp.h>
#include <crtdbg.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <vector>

#include "base/tu_file.h"
#include "gameswf/gameswf.h"
#include "gameswf/gameswf_player.h"
#include "gameswf/gameswf_root.h"
#include "zlib.h"
#include "gfx.h"
#include "audio.h"
#include "browser.h"
#include "fonts.h"
#include "origin.h"

using namespace gameswf;

extern double swfx_clock_ms;	// gameswf_action.cpp: what getTimer() returns

// ---------------------------------------------------------------- log
static FILE* s_log;
static int s_script_errors;

void swfx_log(const char* fmt, ...)
{
	char line[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	if (s_log) { fprintf(s_log, "%s\n", line); fflush(s_log); }
	printf("%s\n", line);
}

static void gameswf_log(bool error, const char* message)
{
	// a running movie can repeat one complaint every frame
	if (error && ++s_script_errors > 500) return;
	if (!error && s_script_errors > 500) return;
	std::string m = message;
	while (!m.empty() && (m[m.size() - 1] == '\n' || m[m.size() - 1] == '\r')) m.resize(m.size() - 1);
	swfx_log("[swf] %s", m.c_str());
}

static tu_file* open_file(const char* path) { return new tu_file(path, "rb"); }

// ---------------------------------------------------------------- crashes
static void log_stack(const char* why, CONTEXT* c, HANDLE thread = GetCurrentThread())
{
	swfx_log("[crash] %s", why);
	HANDLE process = GetCurrentProcess();
	SymInitialize(process, NULL, TRUE);
	STACKFRAME64 f = {};
	f.AddrPC.Offset = c->Eip; f.AddrFrame.Offset = c->Ebp; f.AddrStack.Offset = c->Esp;
	f.AddrPC.Mode = f.AddrFrame.Mode = f.AddrStack.Mode = AddrModeFlat;
	for (int i = 0; i < 24 && StackWalk64(IMAGE_FILE_MACHINE_I386, process, thread, &f, c, NULL, SymFunctionTableAccess64, SymGetModuleBase64, NULL) && f.AddrPC.Offset; i++)
	{
		char buffer[sizeof(SYMBOL_INFO) + 256];
		SYMBOL_INFO* s = (SYMBOL_INFO*) buffer;
		s->SizeOfStruct = sizeof(SYMBOL_INFO);
		s->MaxNameLen = 255;
		DWORD64 off = 0;
		IMAGEHLP_LINE64 line = { sizeof(line) };
		DWORD col = 0;
		bool named = SymFromAddr(process, f.AddrPC.Offset, &off, s) != 0;
		if (SymGetLineFromAddr64(process, f.AddrPC.Offset, &col, &line))
			swfx_log("[crash]   %s  %s:%lu", named ? s->Name : "?", strrchr(line.FileName, '\\') ? strrchr(line.FileName, '\\') + 1 : line.FileName, line.LineNumber);
		else swfx_log("[crash]   %s %08x", named ? s->Name : "?", (unsigned) f.AddrPC.Offset);
	}
}

static LONG WINAPI on_crash(EXCEPTION_POINTERS* e)
{
	char why[64];
	snprintf(why, sizeof(why), "exception %08lx", e->ExceptionRecord->ExceptionCode);
	log_stack(why, e->ContextRecord);
	TerminateProcess(GetCurrentProcess(), 3);
	return EXCEPTION_EXECUTE_HANDLER;
}

static void on_abort(int)	// failed assert
{
	CONTEXT c;
	RtlCaptureContext(&c);
	log_stack("assertion failed", &c);
	TerminateProcess(GetCurrentProcess(), 3);
}

// Unattended runs only: if the main thread stops making frames, log where it is stuck and quit.
static volatile LONG s_heartbeat;
static HANDLE s_main_thread;

static DWORD WINAPI watchdog(LPVOID)
{
	LONG seen = -1;
	for (int stalled = 0; stalled < 20; stalled++)
	{
		Sleep(1000);
		if (s_heartbeat != seen) { seen = s_heartbeat; stalled = 0; }
	}
	SuspendThread(s_main_thread);
	CONTEXT c = {};
	c.ContextFlags = CONTEXT_FULL;
	GetThreadContext(s_main_thread, &c);
	log_stack("hung: no frame for 20 s", &c, s_main_thread);
	TerminateProcess(GetCurrentProcess(), 4);
	return 0;
}

// ---------------------------------------------------------------- state
struct options
{
	std::string movie, script, wav, log;
	bool crt, mute, hidden;
	options() : crt(true), mute(false), hidden(false) {}
};

static options s_opt;
static HWND s_window;
static IDirect3D9* s_d3d;
static IDirect3DDevice9* s_dev;
static D3DPRESENT_PARAMETERS s_pp;
static std::string s_exe_dir;
static swfx_audio* s_audio;
static bool s_has_overlay, s_quit, s_restart, s_shot_requested, s_fullscreen;
static std::string s_open_next;
static WINDOWPLACEMENT s_placement = { sizeof(WINDOWPLACEMENT) };
static int s_buttons, s_mouse_px, s_mouse_py;	// window pixels
static std::vector<std::pair<int, bool> > s_keys;
static int s_clicks, s_wheel;
static bool s_browsing, s_browser_requested;
static browser s_browser;

struct rect_i { int x, y, w, h; };
static rect_i s_frame, s_stage;	// the monitor picture and the movie, in back buffer pixels

static void layout(int mw, int mh)	// 0, 0 fills the screen area
{
	int W = s_pp.BackBufferWidth, H = s_pp.BackBufferHeight;
	rect_i area = { 0, 0, W, H };
	bool crt = s_opt.crt && s_has_overlay;
	if (crt)
	{
		// the 1280x720 monitor, as large as fits; the screen opening matches LAYOUT in xbox/crt.py
		float k = W / 1280.0f < H / 720.0f ? W / 1280.0f : H / 720.0f;
		s_frame.w = (int) (1280 * k + 0.5f);
		s_frame.h = (int) (720 * k + 0.5f);
		s_frame.x = (W - s_frame.w) / 2;
		s_frame.y = (H - s_frame.h) / 2;
		area.x = s_frame.x + (int) (128 * k);
		area.y = s_frame.y + (int) (40 * k);
		area.w = (int) (1024 * k);
		area.h = (int) (592 * k);
	}
	if (mw <= 0 || mh <= 0) { s_stage = area; return; }
	float k = (float) area.w / mw < (float) area.h / mh ? (float) area.w / mw : (float) area.h / mh;
	s_stage.w = (int) (mw * k + 0.5f);
	s_stage.h = (int) (mh * k + 0.5f);
	s_stage.x = area.x + (area.w - s_stage.w) / 2;
	s_stage.y = area.y + (area.h - s_stage.h) / 2;
}

// ---------------------------------------------------------------- video
static void set_present(int w, int h)
{
	ZeroMemory(&s_pp, sizeof(s_pp));
	s_pp.Windowed = TRUE;
	s_pp.hDeviceWindow = s_window;
	s_pp.BackBufferWidth = w;
	s_pp.BackBufferHeight = h;
	s_pp.BackBufferFormat = D3DFMT_X8R8G8B8;
	s_pp.EnableAutoDepthStencil = TRUE;
	s_pp.AutoDepthStencilFormat = D3DFMT_D24S8;	// the stencil carries Flash masks
	s_pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
	s_pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
	DWORD quality;
	D3DMULTISAMPLE_TYPE samples[] = { D3DMULTISAMPLE_8_SAMPLES, D3DMULTISAMPLE_4_SAMPLES, D3DMULTISAMPLE_2_SAMPLES };
	for (int i = 0; i < 3; i++)
		if (SUCCEEDED(s_d3d->CheckDeviceMultiSampleType(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, TRUE, samples[i], &quality))
			&& SUCCEEDED(s_d3d->CheckDeviceMultiSampleType(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, D3DFMT_D24S8, TRUE, samples[i], &quality)))
		{
			s_pp.MultiSampleType = samples[i];
			break;
		}
}

static bool video_init()
{
	s_d3d = Direct3DCreate9(D3D_SDK_VERSION);
	if (!s_d3d) return false;
	RECT r;
	GetClientRect(s_window, &r);
	set_present(r.right, r.bottom);
	DWORD flags = D3DCREATE_FPU_PRESERVE;
	return SUCCEEDED(s_d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, s_window, flags | D3DCREATE_HARDWARE_VERTEXPROCESSING, &s_pp, &s_dev))
		|| SUCCEEDED(s_d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, s_window, flags | D3DCREATE_SOFTWARE_VERTEXPROCESSING, &s_pp, &s_dev));
}

// true when there is a device to draw on
static bool video_ready()
{
	RECT r;
	GetClientRect(s_window, &r);
	if (r.right < 16 || r.bottom < 16) return false;
	HRESULT state = s_dev->TestCooperativeLevel();
	if (state == D3DERR_DEVICELOST) return false;
	if (state == D3DERR_DEVICENOTRESET || (UINT) r.right != s_pp.BackBufferWidth || (UINT) r.bottom != s_pp.BackBufferHeight)
	{
		set_present(r.right, r.bottom);
		return SUCCEEDED(s_dev->Reset(&s_pp));
	}
	return true;
}

static void write_chunk(FILE* f, const char* type, const unsigned char* data, unsigned n)
{
	unsigned char be[4] = { (unsigned char) (n >> 24), (unsigned char) (n >> 16), (unsigned char) (n >> 8), (unsigned char) n };
	fwrite(be, 1, 4, f);
	fwrite(type, 1, 4, f);
	if (n) fwrite(data, 1, n, f);
	unsigned long c = crc32(0, (const Bytef*) type, 4);
	if (n) c = crc32(c, data, n);
	unsigned char cb[4] = { (unsigned char) (c >> 24), (unsigned char) (c >> 16), (unsigned char) (c >> 8), (unsigned char) c };
	fwrite(cb, 1, 4, f);
}

static void screenshot(const char* path)
{
	int w = s_pp.BackBufferWidth, h = s_pp.BackBufferHeight;
	IDirect3DSurface9 *back = 0, *plain = 0, *copy = 0;
	if (FAILED(s_dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back))) return;
	s_dev->CreateRenderTarget(w, h, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &plain, NULL);
	s_dev->CreateOffscreenPlainSurface(w, h, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &copy, NULL);
	D3DLOCKED_RECT lr;
	if (plain && copy && SUCCEEDED(s_dev->StretchRect(back, NULL, plain, NULL, D3DTEXF_NONE))
		&& SUCCEEDED(s_dev->GetRenderTargetData(plain, copy)) && SUCCEEDED(copy->LockRect(&lr, NULL, D3DLOCK_READONLY)))
	{
		std::vector<unsigned char> raw;
		raw.reserve((size_t) (w * 3 + 1) * h);
		for (int y = 0; y < h; y++)
		{
			raw.push_back(0);
			const unsigned char* p = (const unsigned char*) lr.pBits + y * lr.Pitch;
			for (int x = 0; x < w; x++) { raw.push_back(p[x * 4 + 2]); raw.push_back(p[x * 4 + 1]); raw.push_back(p[x * 4]); }
		}
		copy->UnlockRect();
		uLongf packed_size = (uLongf) (raw.size() + raw.size() / 1000 + 64);
		std::vector<unsigned char> packed(packed_size);
		if (compress(&packed[0], &packed_size, &raw[0], (uLong) raw.size()) == Z_OK)
		{
			FILE* f = fopen(path, "wb");
			if (f)
			{
				fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
				unsigned char ihdr[13] = { 0, 0, (unsigned char) (w >> 8), (unsigned char) w, 0, 0, (unsigned char) (h >> 8), (unsigned char) h, 8, 2, 0, 0, 0 };
				write_chunk(f, "IHDR", ihdr, 13);
				write_chunk(f, "IDAT", &packed[0], (unsigned) packed_size);
				write_chunk(f, "IEND", 0, 0);
				fclose(f);
				swfx_log("[shot] %s", path);
			}
		}
	}
	if (copy) copy->Release();
	if (plain) plain->Release();
	back->Release();
}

// ---------------------------------------------------------------- sound output
static HWAVEOUT s_wave;
static HANDLE s_wave_event, s_wave_thread;
static volatile bool s_wave_quit;
static const int WAVE_BUFFERS = 4, WAVE_FRAMES = 1024;

static DWORD WINAPI wave_thread(void*)
{
	static short data[WAVE_BUFFERS][WAVE_FRAMES * 2];
	WAVEHDR hdr[WAVE_BUFFERS];
	ZeroMemory(hdr, sizeof(hdr));
	for (int i = 0; i < WAVE_BUFFERS; i++)
	{
		hdr[i].lpData = (LPSTR) data[i];
		hdr[i].dwBufferLength = sizeof(data[i]);
		waveOutPrepareHeader(s_wave, &hdr[i], sizeof(WAVEHDR));
		hdr[i].dwFlags |= WHDR_DONE;
	}
	while (!s_wave_quit)
	{
		for (int i = 0; i < WAVE_BUFFERS; i++)
			if (hdr[i].dwFlags & WHDR_DONE)
			{
				if (s_browsing) memset(data[i], 0, sizeof(data[i]));	// the movie is paused
				else s_audio->mix(data[i], WAVE_FRAMES);
				if (s_opt.mute) memset(data[i], 0, sizeof(data[i]));
				hdr[i].dwFlags &= ~WHDR_DONE;
				waveOutWrite(s_wave, &hdr[i], sizeof(WAVEHDR));
			}
		WaitForSingleObject(s_wave_event, 50);
	}
	waveOutReset(s_wave);
	for (int i = 0; i < WAVE_BUFFERS; i++) waveOutUnprepareHeader(s_wave, &hdr[i], sizeof(WAVEHDR));
	return 0;
}

static void sound_start()
{
	WAVEFORMATEX f = { WAVE_FORMAT_PCM, 2, 44100, 44100 * 4, 4, 16, 0 };
	s_wave_event = CreateEvent(NULL, FALSE, FALSE, NULL);
	if (waveOutOpen(&s_wave, WAVE_MAPPER, &f, (DWORD_PTR) s_wave_event, 0, CALLBACK_EVENT) != MMSYSERR_NOERROR)
	{
		swfx_log("[sound] no audio device");
		return;
	}
	s_wave_thread = CreateThread(NULL, 0, wave_thread, NULL, 0, NULL);
}

static void sound_stop()
{
	if (!s_wave_thread) return;
	s_wave_quit = true;
	SetEvent(s_wave_event);
	WaitForSingleObject(s_wave_thread, 2000);
	CloseHandle(s_wave_thread);
	waveOutClose(s_wave);
}

// ---------------------------------------------------------------- window
static void toggle_fullscreen()
{
	s_fullscreen = !s_fullscreen;
	if (s_fullscreen)
	{
		GetWindowPlacement(s_window, &s_placement);
		MONITORINFO mi = { sizeof(mi) };
		GetMonitorInfo(MonitorFromWindow(s_window, MONITOR_DEFAULTTONEAREST), &mi);
		SetWindowLongPtr(s_window, GWL_STYLE, WS_POPUP | WS_VISIBLE);
		SetWindowPos(s_window, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
			mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED);
	}
	else
	{
		SetWindowLongPtr(s_window, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
		SetWindowPlacement(s_window, &s_placement);
		SetWindowPos(s_window, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
	}
}

// Flash key codes are Windows virtual keys, apart from a few
static int flash_key(WPARAM vk)
{
	if (vk >= VK_F1 && vk <= VK_F15) return (int) vk;
	return vk < 256 ? (int) vk : 0;
}

static LRESULT CALLBACK window_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp)
{
	switch (msg)
	{
	case WM_DESTROY: s_quit = true; return 0;
	case WM_MOUSEMOVE: s_mouse_px = GET_X_LPARAM(lp); s_mouse_py = GET_Y_LPARAM(lp); return 0;
	case WM_MOUSEWHEEL: s_wheel += GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA; return 0;
	case WM_LBUTTONDOWN: s_clicks++; SetCapture(w); s_buttons = 1; s_mouse_px = GET_X_LPARAM(lp); s_mouse_py = GET_Y_LPARAM(lp); return 0;
	case WM_LBUTTONUP: ReleaseCapture(); s_buttons = 0; return 0;
	case WM_KILLFOCUS: s_buttons = 0; s_keys.push_back(std::make_pair(-1, false)); break;
	case WM_SYSKEYDOWN:
		if (wp == VK_RETURN) { toggle_fullscreen(); return 0; }
		if (wp == VK_F10) { s_opt.mute = !s_opt.mute; return 0; }
		break;
	case WM_KEYDOWN:
		if (wp == VK_F1) s_opt.crt = !s_opt.crt;
		else if (wp == VK_F2) s_browser_requested = true;
		else if (wp == VK_F5 && !s_browsing) s_restart = true;
		else if (wp == VK_F5) s_keys.push_back(std::make_pair((int) VK_F5, true));
		else if (wp == VK_F9) s_shot_requested = true;
		else if (wp == VK_F11) toggle_fullscreen();
		else if (flash_key(wp)) s_keys.push_back(std::make_pair(flash_key(wp), true));
		return 0;
	case WM_KEYUP:
		if (flash_key(wp) && wp != VK_F1 && wp != VK_F2 && wp != VK_F5 && wp != VK_F9 && wp != VK_F11) s_keys.push_back(std::make_pair(flash_key(wp), false));
		return 0;
	case WM_SETCURSOR:
		if (LOWORD(lp) == HTCLIENT && !s_browsing && swfx_cursor_hidden() && s_mouse_px >= s_stage.x && s_mouse_px < s_stage.x + s_stage.w
			&& s_mouse_py >= s_stage.y && s_mouse_py < s_stage.y + s_stage.h)
		{
			SetCursor(NULL);
			return TRUE;
		}
		break;
	case WM_DROPFILES:
	{
		char path[MAX_PATH];
		if (DragQueryFileA((HDROP) wp, 0, path, MAX_PATH)) s_open_next = path;
		DragFinish((HDROP) wp);
		return 0;
	}
	}
	return DefWindowProcA(w, msg, wp, lp);
}

static bool window_init(HINSTANCE instance)
{
	WNDCLASSA wc = {};
	wc.lpfnWndProc = window_proc;
	wc.hInstance = instance;
	wc.hCursor = LoadCursor(NULL, IDC_ARROW);
	wc.lpszClassName = "swfx";
	RegisterClassA(&wc);
	RECT r = { 0, 0, 1280, 720 };
	AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
	s_window = CreateWindowA("swfx", "SwfX", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, instance, NULL);
	if (!s_window) return false;
	DragAcceptFiles(s_window, TRUE);
	if (!s_opt.hidden) ShowWindow(s_window, SW_SHOW);
	return true;
}

static void on_fscommand(character*, const char* command, const char* arg)
{
	if (_stricmp(command, "quit") == 0) s_quit = true;
	else if (_stricmp(command, "fullscreen") == 0)
	{
		if ((_stricmp(arg, "true") == 0) != s_fullscreen) toggle_fullscreen();
	}
}

// ---------------------------------------------------------------- unattended script
struct script
{
	FILE* f;
	int wait, click, x, y, buttons;
	std::vector<std::string> shots;
	script() : f(0), wait(0), click(0), x(0), y(0), buttons(0) {}

	// sets the input for one movie frame; false when the script has ended
	bool step(player* pl, root* movie)
	{
		if (click > 0)
		{
			click--;
			buttons = (click >= 2 && click < 4) ? 1 : 0;
			return true;
		}
		while (wait == 0)
		{
			char line[512], name[400];
			int a, b, d;
			if (!fgets(line, sizeof(line), f)) return false;
			if (sscanf(line, "run %d", &a) == 1) wait = a;
			else if (sscanf(line, "mouse %d %d %d", &a, &b, &d) == 3) { x = a; y = b; buttons = d; }
			else if (sscanf(line, "click %d %d", &a, &b) == 2) { x = a; y = b; buttons = 0; click = 6; return true; }
			else if (sscanf(line, "key %d %d", &a, &b) == 2) pl->notify_key_event((key::code) a, b != 0);
			else if (sscanf(line, "shot %399s", name) == 1) shots.push_back(name);
			else if (strncmp(line, "quit", 4) == 0) return false;
		}
		wait--;
		return true;
	}
};

static double seconds()
{
	static LARGE_INTEGER freq;
	if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	return (double) now.QuadPart / (double) freq.QuadPart;
}

static std::string s_library;	// set library= in swfx.ini to add a network library

static void save_settings()
{
	if (!s_opt.script.empty()) return;
	FILE* f = fopen((s_exe_dir + "swfx.ini").c_str(), "w");
	if (!f) return;
	std::string folder = s_browser.folder();
	if (folder.compare(0, 4, "http") == 0) folder.clear();
	fprintf(f, "folder=%s\ntheme=%d\nlibrary=%s\n", folder.c_str(), s_browser.theme(), s_library.c_str());
	fclose(f);
}

static void load_settings()
{
	std::string folder = s_exe_dir + "data";
	int theme = 0;
	FILE* f = fopen((s_exe_dir + "swfx.ini").c_str(), "r");
	if (f)
	{
		char line[600];
		while (fgets(line, sizeof(line), f))
		{
			line[strcspn(line, "\r\n")] = 0;
			if (strncmp(line, "folder=", 7) == 0) folder = line + 7;
			else if (strncmp(line, "theme=", 6) == 0) theme = atoi(line + 6);
			else if (strncmp(line, "library=", 8) == 0) s_library = line + 8;
		}
		fclose(f);
	}
	if (!folder.empty() && GetFileAttributesA(folder.c_str()) == INVALID_FILE_ATTRIBUTES) folder = s_exe_dir;
	s_browser.set_library(s_library, s_exe_dir + "library");
	s_browser.set_folder(folder);
	s_browser.set_theme(theme);
}

// one picture of the explorer; the pointer is in back buffer pixels
static void browser_frame(int clicks, int mx, int my)
{
	layout(0, 0);
	if (s_wheel) { s_browser.wheel(s_wheel); s_wheel = 0; }
	if (clicks) s_browser.pointer((mx - s_stage.x) / (float) s_stage.w, (my - s_stage.y) / (float) s_stage.h, true);
	s_dev->Clear(0, NULL, D3DCLEAR_TARGET | D3DCLEAR_STENCIL | D3DCLEAR_ZBUFFER, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
	s_dev->BeginScene();
	s_browser.draw(s_stage.x, s_stage.y, s_stage.w, s_stage.h, seconds());
	if (s_opt.crt && s_has_overlay) swfx_draw_overlay(-1, -1, s_frame.x, s_frame.y, s_frame.w, s_frame.h);
	s_dev->EndScene();
}

static browser_key browser_key_for(int vk)
{
	switch (vk)
	{
	case VK_UP: return BK_UP;
	case VK_DOWN: return BK_DOWN;
	case VK_PRIOR: return BK_PAGE_UP;
	case VK_NEXT: return BK_PAGE_DOWN;
	case VK_HOME: return BK_HOME;
	case VK_END: return BK_END;
	case VK_RETURN: case VK_RIGHT: return BK_OPEN;
	case VK_BACK: case VK_LEFT: return BK_PARENT;
	case VK_TAB: return BK_THEME;
	case VK_ESCAPE: return BK_CANCEL;
	case VK_F5: return BK_FETCH_ALL;
	}
	return BK_NONE;
}

// runs the explorer until a movie is picked (returned) or it is dismissed ("")
static std::string browse()
{
	s_browsing = true;
	s_keys.clear();
	s_clicks = s_wheel = 0;
	s_browser_requested = false;
	SetWindowTextA(s_window, "SwfX");
	std::string chosen;
	while (!s_quit && chosen.empty() && s_open_next.empty())
	{
		MSG m;
		while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }
		for (size_t i = 0; i < s_keys.size(); i++)
		{
			int vk = s_keys[i].first;
			if (vk < 0 || !s_keys[i].second) continue;
			browser_key k = browser_key_for(vk);
			if (k != BK_NONE) s_browser.key(k);
			else if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) s_browser.letter((char) vk);
		}
		s_keys.clear();
		if (s_browser_requested) { s_browser_requested = false; break; }	// F2 again closes it
		if (!video_ready()) { Sleep(10); continue; }
		int clicks = s_clicks;
		s_clicks = 0;
		browser_frame(clicks, s_mouse_px, s_mouse_py);
		if (s_shot_requested)
		{
			char name[MAX_PATH];
			snprintf(name, sizeof(name), "%sswfx_%lu.png", s_exe_dir.c_str(), GetTickCount());
			screenshot(name);
			s_shot_requested = false;
		}
		s_dev->Present(NULL, NULL, NULL, NULL);
		chosen = s_browser.take_chosen();
		if (s_browser.take_cancel()) break;
		Sleep(15);
	}
	save_settings();
	s_browsing = false;
	s_buttons = 0;
	s_keys.clear();
	return chosen;
}

// --script against the explorer: key VK 1 | click X Y (window pixels) | shot name.png | quit
static std::string browse_script(FILE* f)
{
	char line[512], name[400];
	int a, b;
	s_browsing = true;
	std::string chosen;
	while (chosen.empty() && fgets(line, sizeof(line), f))
	{
		while (s_browser.busy()) { Sleep(20); s_browser.poll(); }
		chosen = s_browser.take_chosen();
		if (!chosen.empty()) break;
		MSG m;
		while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }
		if (!video_ready()) continue;
		if (sscanf(line, "key %d %d", &a, &b) == 2) { if (b) s_browser.key(browser_key_for(a)); }
		else if (sscanf(line, "click %d %d", &a, &b) == 2) { browser_frame(1, a, b); s_dev->Present(NULL, NULL, NULL, NULL); }
		else if (sscanf(line, "shot %399s", name) == 1) { browser_frame(0, 0, 0); screenshot(name); s_dev->Present(NULL, NULL, NULL, NULL); }
		else if (strncmp(line, "quit", 4) == 0) break;
		while (s_browser.busy()) { Sleep(20); s_browser.poll(); }
		chosen = s_browser.take_chosen();
	}
	s_browsing = false;
	return chosen;
}

// plays one movie until the user restarts, opens another or quits
static void play(const std::string& path)
{
	gc_ptr<player> pl = new player();
	// the last player to go deletes the provider, so each new one may need a fresh one
	if (get_glyph_provider() == NULL) set_glyph_provider(swfx_create_glyph_provider());
	size_t slash = path.find_last_of("\\/");
	std::string dir = slash == std::string::npos ? std::string() : path.substr(0, slash + 1);
	pl->set_workdir(dir.c_str());
	std::string url = swfx_origin_url(path);
	pl->set_url(url.c_str());
	swfx_log("[swf] address %s", url.c_str());
	gc_ptr<root> movie = pl->load_file(path.c_str());
	if (movie == NULL)
	{
		swfx_log("[swf] cannot load %s", path.c_str());
		if (s_opt.script.empty()) MessageBoxA(s_window, ("This file could not be played:\n" + path).c_str(), "SwfX", MB_ICONWARNING);
		s_opt.movie.clear();
		return;
	}
	int mw = movie->get_movie_width(), mh = movie->get_movie_height();
	float fps = movie->get_movie_fps();
	if (fps < 1) fps = 12;
	if (mw < 1 || mh < 1) { mw = 550; mh = 400; }
	swfx_log("[swf] %s: version %d, %dx%d @ %.0f fps, %d sounds", path.c_str(), movie->get_movie_version(), mw, mh, fps, s_audio->sounds_loaded());
	SetWindowTextA(s_window, ("SwfX - " + path.substr(slash == std::string::npos ? 0 : slash + 1)).c_str());

	script bot;
	if (!s_opt.script.empty() && !(bot.f = fopen(s_opt.script.c_str(), "r"))) { swfx_log("[script] cannot open %s", s_opt.script.c_str()); s_quit = true; return; }
	FILE* wav = s_opt.wav.empty() ? 0 : fopen(s_opt.wav.c_str(), "wb");
	long wav_frames = 0;
	double wav_owed = 0, peak = 0;
	if (wav) { char zero[44] = {0}; fwrite(zero, 1, 44, wav); }

	double frame_s = 1.0 / fps, last = seconds(), owed = frame_s, report = last;
	long frames = 0;
	int shown = 0;
	bool held[256] = { false };
	while (!s_quit && !s_restart && s_open_next.empty())
	{
		MSG m;
		while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }

		if (s_browser_requested && !bot.f)
		{
			std::string chosen = browse();
			last = seconds();
			owed = 0;
			if (!chosen.empty()) s_open_next = chosen;
			SetWindowTextA(s_window, ("SwfX - " + path.substr(slash == std::string::npos ? 0 : slash + 1)).c_str());
			continue;
		}

		double now = seconds();
		owed += now - last;
		last = now;
		if (owed > 0.25) owed = 0.25;
		if (!bot.f && owed < frame_s) { Sleep(1); continue; }
		if (!video_ready()) { Sleep(10); owed = 0; continue; }
		layout(mw, mh);

		for (size_t i = 0; i < s_keys.size(); i++)
		{
			if (s_keys[i].first >= 0) pl->notify_key_event((key::code) s_keys[i].first, s_keys[i].second);
			else for (int k = 0; k < 256; k++) if (held[k]) pl->notify_key_event((key::code) k, false);
			if (s_keys[i].first >= 0) held[s_keys[i].first & 255] = s_keys[i].second;
			else memset(held, 0, sizeof(held));
		}
		s_keys.clear();

		// advance, catching up one missed frame at most
		for (int step = 0; step < 2 && (bot.f ? step < 1 : owed >= frame_s); step++)
		{
			int x, y, buttons;
			if (bot.f)
			{
				if (!bot.step(pl.get_ptr(), movie.get_ptr())) { s_quit = true; break; }
				x = bot.x; y = bot.y; buttons = bot.buttons;
			}
			else
			{
				x = (s_mouse_px - s_stage.x) * mw / s_stage.w;
				y = (s_mouse_py - s_stage.y) * mh / s_stage.h;
				buttons = s_buttons;
			}
			owed -= frame_s;
			swfx_clock_ms = frames * frame_s * 1000.0;
			movie->set_display_viewport(s_stage.x, s_stage.y, s_stage.w, s_stage.h);
			movie->notify_mouse_state(x, y, buttons);
			movie->advance((float) frame_s * 1.001f);
			InterlockedIncrement(&s_heartbeat);
			s_audio->dispatch();
			frames++;
			if (wav)
			{
				// unattended recording: exactly one frame's worth of sound per movie frame
				wav_owed += 44100.0 / fps;
				while (wav_owed >= 1)
				{
					short block[2048 * 2];
					int n = wav_owed > 2048 ? 2048 : (int) wav_owed;
					s_audio->mix(block, n);
					fwrite(block, 4, n, wav);
					for (int i = 0; i < n * 2; i++) if (abs(block[i]) > peak) peak = abs(block[i]);
					wav_frames += n;
					wav_owed -= n;
				}
			}
		}
		if (owed < 0 || bot.f) owed = 0;
		if (s_quit) break;

		s_dev->Clear(0, NULL, D3DCLEAR_TARGET | D3DCLEAR_STENCIL | D3DCLEAR_ZBUFFER, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
		s_dev->BeginScene();
		movie->set_display_viewport(s_stage.x, s_stage.y, s_stage.w, s_stage.h);
		movie->display();
		if (s_opt.crt && s_has_overlay) swfx_draw_overlay(-1, -1, s_frame.x, s_frame.y, s_frame.w, s_frame.h);
		s_dev->EndScene();
		if (s_shot_requested)
		{
			char name[MAX_PATH];
			snprintf(name, sizeof(name), "%sswfx_%lu.png", s_exe_dir.c_str(), GetTickCount());
			screenshot(name);
			s_shot_requested = false;
		}
		for (size_t i = 0; i < bot.shots.size(); i++) screenshot(bot.shots[i].c_str());
		bot.shots.clear();
		s_dev->Present(NULL, NULL, NULL, NULL);
		shown++;

		if (now - report >= 5.0)
		{
			swfx_renderer_stats s = swfx_get_stats();
			swfx_log("[perf] frame %ld: %.1f fps, %d tris, %d draws, textures %d KB, %d sounds started", frames, shown / (now - report), s.triangles, s.draws, s.texture_kb, s_audio->voices_started());
			report = now;
			shown = 0;
		}
	}
	if (wav)
	{
		unsigned bytes = (unsigned) wav_frames * 4, riff = bytes + 36, rate = 44100, byte_rate = 44100 * 4, sixteen = 16;
		unsigned short pcm = 1, two = 2, four = 4, depth = 16;
		fseek(wav, 0, SEEK_SET);
		fwrite("RIFF", 1, 4, wav); fwrite(&riff, 4, 1, wav); fwrite("WAVEfmt ", 1, 8, wav); fwrite(&sixteen, 4, 1, wav);
		fwrite(&pcm, 2, 1, wav); fwrite(&two, 2, 1, wav); fwrite(&rate, 4, 1, wav); fwrite(&byte_rate, 4, 1, wav);
		fwrite(&four, 2, 1, wav); fwrite(&depth, 2, 1, wav); fwrite("data", 1, 4, wav); fwrite(&bytes, 4, 1, wav);
		fclose(wav);
		swfx_log("[sound] recorded %.1f s, peak %.0f, %d sounds started", wav_frames / 44100.0, peak, s_audio->voices_started());
	}
	if (bot.f) { swfx_log("[script] ran %ld frames, %d script errors", frames, s_script_errors); fclose(bot.f); }
	s_audio->stop_all_sounds();
	s_audio->shutdown_listeners();
	movie = NULL;
	pl = NULL;
}

int main(int argc, char** argv)
{
	for (int i = 1; i < argc; i++)
	{
		std::string a = argv[i];
		if (a == "--no-crt") s_opt.crt = false;
		else if (a == "--mute") s_opt.mute = true;
		else if (a == "--hidden") s_opt.hidden = true;	// for unattended testing
		else if (a == "--script" && i + 1 < argc) s_opt.script = argv[++i];
		else if (a == "--wav" && i + 1 < argc) s_opt.wav = argv[++i];
		else if (a == "--log" && i + 1 < argc) s_opt.log = argv[++i];
		else s_opt.movie = a;
	}
	char exe[MAX_PATH];
	GetModuleFileNameA(NULL, exe, MAX_PATH);
	s_exe_dir = exe;
	s_exe_dir.resize(s_exe_dir.find_last_of('\\') + 1);
	s_log = fopen(s_opt.log.empty() ? (s_exe_dir + "swfx.log").c_str() : s_opt.log.c_str(), "w");

	SetProcessDPIAware();
	SetUnhandledExceptionFilter(on_crash);
	signal(SIGABRT, on_abort);
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
	if (s_opt.hidden) _set_error_mode(_OUT_TO_STDERR);
	if (s_opt.hidden)
	{
		DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &s_main_thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
		CloseHandle(CreateThread(NULL, 0, watchdog, NULL, 0, NULL));
	}
	if (!window_init(GetModuleHandle(NULL)) || !video_init()) { MessageBoxA(NULL, "Direct3D 9 could not be started.", "SwfX", MB_ICONERROR); return 1; }

	register_log_callback(gameswf_log);
	register_file_opener_callback(open_file);
	register_fscommand_callback(on_fscommand);
	set_render_handler(swfx_create_renderer(s_dev));
	s_audio = swfx_create_audio();
	set_sound_handler(s_audio);
	set_curve_max_pixel_error(1.0f);
	s_has_overlay = swfx_load_overlay(s_dev, (s_exe_dir + "data\\crt_720.raw").c_str(), 1280, 720)
		|| swfx_load_overlay(s_dev, (s_exe_dir + "..\\data\\crt_720.raw").c_str(), 1280, 720);
	timeBeginPeriod(1);	// Sleep(1) must really be about 1 ms for steady frame pacing
	if (s_opt.wav.empty()) sound_start();

	load_settings();
	DWORD kind = s_opt.movie.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesA(s_opt.movie.c_str());
	if (kind != INVALID_FILE_ATTRIBUTES && (kind & FILE_ATTRIBUTE_DIRECTORY))
	{
		char full[MAX_PATH];
		GetFullPathNameA(s_opt.movie.c_str(), MAX_PATH, full, NULL);
		s_browser.set_folder(full);
		s_opt.movie.clear();
	}
	if (s_opt.movie.empty() && !s_opt.script.empty())
	{
		FILE* f = fopen(s_opt.script.c_str(), "r");
		if (f) { std::string chosen = browse_script(f); fclose(f); if (!chosen.empty()) swfx_log("[browser] picked %s", chosen.c_str()); }
		s_quit = true;
	}
	while (!s_quit)
	{
		if (s_opt.movie.empty())
		{
			// Esc on the explorer with nothing playing closes the player
			s_opt.movie = browse();
			if (!s_open_next.empty()) { s_opt.movie = s_open_next; s_open_next.clear(); }
			if (s_opt.movie.empty()) break;
		}
		s_restart = false;
		play(s_opt.movie);
		if (!s_open_next.empty()) { s_opt.movie = s_open_next; s_open_next.clear(); }
		if (!s_opt.script.empty()) break;
	}
	sound_stop();
	timeEndPeriod(1);
	if (s_log) fclose(s_log);
	return 0;
}
