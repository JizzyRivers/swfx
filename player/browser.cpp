// SPDX-License-Identifier: GPL-3.0-only
// SwfX file explorer: Amiga-style desktop, C64-style disk directory, green-screen terminal.
// Everything is drawn as rectangles on a 640x370 canvas with its own 5x7 capitals.
#ifdef _XBOX
#include <xtl.h>
#else
#include <windows.h>
#endif
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <algorithm>

#include "zlib.h"
#include "gfx.h"
#include "browser.h"

// ---------------------------------------------------------------- what is in a movie
swf_info swfx_probe(const char* path)
{
	swf_info info;
	FILE* f = fopen(path, "rb");
	if (!f) return info;
	unsigned char head[8], packed[8192], body[8192];
	if (fread(head, 1, 8, f) != 8 || (head[1] != 'W' || head[2] != 'S')) { fclose(f); return info; }
	info.version = head[3];
	size_t n = fread(packed, 1, sizeof(packed), f);
	fclose(f);
	size_t have = 0;
	if (head[0] == 'F') { memcpy(body, packed, n); have = n; }
	else if (head[0] == 'C')
	{
		z_stream z;
		memset(&z, 0, sizeof(z));
		if (inflateInit(&z) != Z_OK) return info;
		z.next_in = packed; z.avail_in = (uInt) n;
		z.next_out = body; z.avail_out = sizeof(body);
		inflate(&z, Z_SYNC_FLUSH);
		have = sizeof(body) - z.avail_out;
		inflateEnd(&z);
	}
	else if (head[0] == 'Z') { info.ok = true; info.unsupported_compression = true; return info; }
	else return info;

	if (have < 6) return info;
	int bits = body[0] >> 3;
	size_t at = (5 + bits * 4 + 7) / 8;
	if (at + 4 > have) return info;
	int rect[4] = { 0, 0, 0, 0 }, pos = 5;
	for (int i = 0; i < 4; i++)
	{
		for (int b = 0; b < bits; b++, pos++) rect[i] = (rect[i] << 1) | ((body[pos >> 3] >> (7 - (pos & 7))) & 1);
		if (bits && (rect[i] >> (bits - 1))) rect[i] -= 1 << bits;
	}
	info.width = (rect[1] - rect[0]) / 20;
	info.height = (rect[3] - rect[2]) / 20;
	info.fps = body[at + 1] + body[at] / 256.0f;
	info.frames = body[at + 2] | (body[at + 3] << 8);
	at += 4;
	// FileAttributes, when present, is the first tag
	if (at + 6 <= have && ((body[at] | (body[at + 1] << 8)) >> 6) == 69) info.as3 = (body[at + 2] & 0x08) != 0;
	info.ok = true;
	return info;
}

// ---------------------------------------------------------------- drawing
namespace
{
	const int CW = 640, CH = 370;
	float s_x, s_y, s_kx, s_ky;

	const unsigned char FONT[64][5] = {
		{0,0,0,0,0},{0,0,0x5F,0,0},{0,7,0,7,0},{0x14,0x7F,0x14,0x7F,0x14},{0x24,0x2A,0x7F,0x2A,0x12},{0x23,0x13,8,0x64,0x62},
		{0x36,0x49,0x55,0x22,0x50},{0,5,3,0,0},{0,0x1C,0x22,0x41,0},{0,0x41,0x22,0x1C,0},{0x14,8,0x3E,8,0x14},{8,8,0x3E,8,8},
		{0,0x50,0x30,0,0},{8,8,8,8,8},{0,0x60,0x60,0,0},{0x20,0x10,8,4,2},
		{0x3E,0x51,0x49,0x45,0x3E},{0,0x42,0x7F,0x40,0},{0x42,0x61,0x51,0x49,0x46},{0x21,0x41,0x45,0x4B,0x31},{0x18,0x14,0x12,0x7F,0x10},
		{0x27,0x45,0x45,0x45,0x39},{0x3C,0x4A,0x49,0x49,0x30},{1,0x71,9,5,3},{0x36,0x49,0x49,0x49,0x36},{6,0x49,0x49,0x29,0x1E},
		{0,0x36,0x36,0,0},{0,0x56,0x36,0,0},{8,0x14,0x22,0x41,0},{0x14,0x14,0x14,0x14,0x14},{0,0x41,0x22,0x14,8},{2,1,0x51,9,6},
		{0x32,0x49,0x79,0x41,0x3E},
		{0x7E,0x11,0x11,0x11,0x7E},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},{0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},
		{0x7F,9,9,9,1},{0x3E,0x41,0x49,0x49,0x7A},{0x7F,8,8,8,0x7F},{0,0x41,0x7F,0x41,0},{0x20,0x40,0x41,0x3F,1},{0x7F,8,0x14,0x22,0x41},
		{0x7F,0x40,0x40,0x40,0x40},{0x7F,2,0x0C,2,0x7F},{0x7F,4,8,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},{0x7F,9,9,9,6},{0x3E,0x41,0x51,0x21,0x5E},
		{0x7F,9,0x19,0x29,0x46},{0x46,0x49,0x49,0x49,0x31},{1,1,0x7F,1,1},{0x3F,0x40,0x40,0x40,0x3F},{0x1F,0x20,0x40,0x20,0x1F},
		{0x3F,0x40,0x38,0x40,0x3F},{0x63,0x14,8,0x14,0x63},{7,8,0x70,8,7},{0x61,0x51,0x49,0x45,0x43},
		{0,0x7F,0x41,0x41,0},{2,4,8,0x10,0x20},{0,0x41,0x41,0x7F,0},{4,2,1,2,4},{0x40,0x40,0x40,0x40,0x40} };

	void box(float x, float y, float w, float h, unsigned colour)
	{
		swfx_ui_rect(s_x + x * s_kx, s_y + y * s_ky, w * s_kx, h * s_ky, colour);
	}

	void frame(float x, float y, float w, float h, float t, unsigned colour)
	{
		box(x, y, w, t, colour); box(x, y + h - t, w, t, colour);
		box(x, y, t, h, colour); box(x + w - t, y, t, h, colour);
	}

	// each character cell is 6x8 font pixels of size px
	void text(float x, float y, const std::string& s, unsigned colour, float px = 2, size_t max = 200)
	{
		for (size_t i = 0; i < s.size() && i < max; i++)
		{
			int c = toupper((unsigned char) s[i]);
			if (c == '{') c = '(';
			if (c == '}') c = ')';
			if (c == '~') c = '-';
			if (c == '`') c = '\'';
			if (c < 32 || c > 95) c = '?';
			const unsigned char* g = FONT[c - 32];
			for (int col = 0; col < 5; col++)
				for (int row = 0; row < 7; )
				{
					if (!(g[col] & (1 << row))) { row++; continue; }
					int end = row;
					while (end < 7 && (g[col] & (1 << end))) end++;
					box(x + (i * 6 + col) * px, y + row * px, px, (end - row) * px, colour);
					row = end;
				}
		}
	}

	std::string clip(const std::string& s, size_t n)
	{
		return s.size() <= n ? s : s.substr(0, n - 2) + "..";
	}

	std::string tail(const std::string& s, size_t n)
	{
		return s.size() <= n ? s : ".." + s.substr(s.size() - n + 2);
	}

	std::string size_text(unsigned long long n)
	{
		char b[32];
		if (n >= 1024 * 1024) _snprintf(b, sizeof(b), "%.1f MB", n / 1048576.0);
		else _snprintf(b, sizeof(b), "%u KB", (unsigned) ((n + 1023) / 1024));
		return b;
	}

	std::string number(long long n)
	{
		char b[32];
		_snprintf(b, sizeof(b), "%lld", n);
		return b;
	}

	// a floppy disk, a drawer and a ball, 16x14 pixels of size 1
	void floppy(float x, float y, unsigned body, unsigned label, unsigned metal)
	{
		box(x, y, 16, 14, body);
		box(x + 3, y, 10, 5, metal);
		box(x + 9, y + 1, 2, 3, body);
		box(x + 2, y + 7, 12, 7, label);
		box(x + 4, y + 9, 8, 1, body);
		box(x + 4, y + 11, 8, 1, body);
	}

	void drawer(float x, float y, unsigned body, unsigned edge)
	{
		box(x, y + 2, 16, 12, edge);
		box(x + 1, y + 3, 14, 10, body);
		box(x + 1, y, 7, 3, edge);
		box(x + 5, y + 7, 6, 2, edge);
	}
}

// ---------------------------------------------------------------- list
browser::browser() : m_sel(0), m_top(0), m_theme(0), m_cancel(false), m_job(0), m_queue_total(0) {}

// ---------------------------------------------------------------- network library
struct browser::job
{
	std::string url, path, page;	// path empty: a folder listing
	bool play, ok;
	http_progress progress;
	volatile long finished;
	HANDLE thread;
};

static std::string url_decode(const std::string& s)
{
	std::string out;
	for (size_t i = 0; i < s.size(); i++)
		if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char) s[i + 1]) && isxdigit((unsigned char) s[i + 2]))
			out += (char) strtol(s.substr(i + 1, 2).c_str(), 0, 16), i += 2;
		else out += s[i];
	return out;
}

// a name that is safe to create on this machine, whatever the server sent
static std::string safe_name(const std::string& s)
{
	std::string out;
	for (size_t i = 0; i < s.size() && out.size() < 120; i++)
	{
		unsigned char ch = s[i];
		out += ch < 32 || ch > 126 || strchr("<>:\"/\\|?*", ch) ? '_' : (char) ch;
	}
	while (!out.empty() && (out[out.size() - 1] == '.' || out[out.size() - 1] == ' ')) out.resize(out.size() - 1);
	if (out.empty() || out == "..") out = "_";
	if (out.size() > 4 && _stricmp(s.c_str() + s.size() - 4, ".swf") == 0 && _stricmp(out.c_str() + out.size() - 4, ".swf") != 0) out += ".swf";
	return out;
}

static void make_folders(const std::string& path)
{
	for (size_t i = 3; i < path.size(); i++)
		if (path[i] == '\\') CreateDirectoryA(path.substr(0, i).c_str(), NULL);
}

void browser::set_library(const std::string& url, const std::string& cache)
{
	m_library = url;
	if (!m_library.empty() && m_library[m_library.size() - 1] != '/') m_library += '/';
	m_cache = cache;
	if (!m_cache.empty() && m_cache[m_cache.size() - 1] != '\\') m_cache += '\\';
}

bool browser::online() const { return m_folder.compare(0, 4, "http") == 0; }

std::string browser::local_path(const std::string& url) const
{
	std::string rest = url.substr(m_library.size()), out = m_cache;
	size_t at = 0, slash;
	while ((slash = rest.find('/', at)) != std::string::npos)
	{
		out += safe_name(url_decode(rest.substr(at, slash - at))) + "\\";
		at = slash + 1;
	}
	return out + safe_name(url_decode(rest.substr(at)));
}

unsigned long __stdcall browser::worker(void* p)
{
	job* j = (job*) p;
	if (j->path.empty()) j->ok = swfx_http_get(j->url, 0, &j->page, &j->progress);
	else
	{
		std::string part = j->path + ".part";
		make_folders(part);
		FILE* f = fopen(part.c_str(), "wb");
		j->ok = f && swfx_http_get(j->url, f, 0, &j->progress);
		if (f) fclose(f);
		if (j->ok)
		{
			// only keep what really is a movie
			char magic[3] = { 0 };
			f = fopen(part.c_str(), "rb");
			j->ok = f && fread(magic, 1, 3, f) == 3 && magic[1] == 'W' && magic[2] == 'S';
			if (f) fclose(f);
		}
		if (j->ok) j->ok = MoveFileExA(part.c_str(), j->path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
		if (!j->ok) DeleteFileA(part.c_str());
	}
	InterlockedExchange(&j->finished, 1);
	return 0;
}

void browser::start(job* j)
{
	j->ok = false;
	j->finished = 0;
	j->progress.received = j->progress.total = j->progress.stop = 0;
	m_message.clear();
	m_job = j;
	j->thread = CreateThread(NULL, 0, worker, j, 0, NULL);
}

void browser::fetch_next()
{
	if (m_queue.empty()) return;
	job* j = new job;
	j->url = m_queue.back().first;
	j->path = m_queue.back().second;
	j->play = false;
	m_queue.pop_back();
	start(j);
}

void browser::poll()
{
	if (!m_job || !m_job->finished) return;
	job* j = m_job;
	m_job = 0;
	WaitForSingleObject(j->thread, INFINITE);
	CloseHandle(j->thread);
	if (j->progress.stop) m_queue.clear();
	else if (!j->ok) m_message = "NETWORK ERROR";
	else if (j->path.empty()) list_network(j->url, j->page);
	else
	{
		for (size_t i = 0; i < m_list.size(); i++) if (m_list[i].url == j->url) { m_list[i].cached = true; m_list[i].probed = false; }
		if (j->play) m_chosen = j->path;
	}
	delete j;
	fetch_next();
}

// rows of an nginx index: <a href="x">x</a>   date time   size|-
void browser::list_network(const std::string& url, const std::string& page)
{
	m_folder = url;
	m_list.clear();
	m_sel = m_top = 0;
	std::vector<entry> folders, files;
	size_t at = 0;
	while ((at = page.find("<a href=\"", at)) != std::string::npos)
	{
		at += 9;
		size_t quote = page.find('"', at), close = page.find("</a>", at), end = page.find('\n', at);
		if (quote == std::string::npos || close == std::string::npos) break;
		std::string href = page.substr(at, quote - at);
		if (end == std::string::npos) end = page.size();
		char date[32], clock[16], size[32];
		if (close + 4 >= end || sscanf(page.substr(close + 4, end - close - 4).c_str(), "%31s %15s %31s", date, clock, size) != 3) continue;
		// only plain names directly inside this folder
		bool folder = !href.empty() && href[href.size() - 1] == '/';
		std::string name = url_decode(folder ? href.substr(0, href.size() - 1) : href);
		if (name.empty() || name[0] == '.' || name.find('/') != std::string::npos || href.find(':') != std::string::npos || href.find('?') != std::string::npos) continue;
		entry e;
		e.folder = folder;
		e.drive = e.up = e.probed = e.cached = false;
		e.net = true;
		e.name = name;
		e.url = url + href;
		e.size = folder ? 0 : _strtoui64(size, 0, 10);
		if (folder) folders.push_back(e);
		else if (name.size() > 4 && _stricmp(name.c_str() + name.size() - 4, ".swf") == 0)
		{
			e.cached = GetFileAttributesA(local_path(e.url).c_str()) != INVALID_FILE_ATTRIBUTES;
			files.push_back(e);
		}
	}
	entry up;
	up.name = "..";
	up.folder = up.up = up.net = true;
	up.drive = up.probed = up.cached = false;
	up.size = 0;
	m_list.push_back(up);
	m_list.insert(m_list.end(), folders.begin(), folders.end());
	m_list.insert(m_list.end(), files.begin(), files.end());
	if (m_list.size() > 1) m_sel = 1;
	keep_visible();
}

void browser::draw_progress()
{
	if (!m_job && m_message.empty()) return;
	const unsigned INK = 0xFF000022, PAPER = 0xFFFFFFFF, BAR = 0xFFFF8800;
	box(150, 140, 340, 90, INK);
	box(154, 144, 332, 82, PAPER);
	if (!m_job) { text(170, 162, m_message, INK); text(170, 196, "PRESS ENTER", INK); return; }
	std::string what = m_job->path.empty() ? std::string("READING FOLDER") : std::string("LOADING");
	if (m_queue_total > 1 && !m_job->path.empty()) what = "FETCHING " + number((long long) (m_queue_total - m_queue.size())) + " OF " + number((long long) m_queue_total);
	text(170, 154, what, INK);
	long got = m_job->progress.received, total = m_job->progress.total;
	box(170, 180, 300, 14, INK);
	box(172, 182, 296, 10, PAPER);
	if (total > 0) box(172, 182, 296.0f * got / total, 10, BAR);
	else box(172.0f + (got / 4096) % 260, 182, 36, 10, BAR);
	text(170, 202, size_text(got) + "   ESC: STOP", INK);
}

void browser::set_theme(int t) { m_theme = ((t % 3) + 3) % 3; keep_visible(); }

void browser::set_folder(const std::string& folder)
{
	m_folder = folder;
	if (!m_folder.empty() && m_folder[m_folder.size() - 1] != '\\') m_folder += '\\';
	m_list.clear();
	m_sel = m_top = 0;
	entry e;
	e.folder = e.drive = e.up = e.probed = e.net = e.cached = false;
	e.size = 0;
#ifndef _XBOX
	if (m_folder.empty())
	{
		DWORD mask = GetLogicalDrives();
		for (int i = 0; i < 26; i++)
			if (mask & (1u << i))
			{
				e.name = std::string(1, (char) ('A' + i)) + ":";
				e.folder = e.drive = true;
				m_list.push_back(e);
			}
		if (!m_library.empty())
		{
			e.name = "NETWORK LIBRARY";
			e.drive = false;
			e.net = true;
			e.url = m_library;
			m_list.insert(m_list.begin(), e);
		}
		return;
	}
#endif
	WIN32_FIND_DATAA d;
	HANDLE h = FindFirstFileA((m_folder + "*").c_str(), &d);
	std::vector<entry> folders, files;
	if (h != INVALID_HANDLE_VALUE)
	{
		do
		{
			if (d.cFileName[0] == '.' || (d.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
			e.name = d.cFileName;
			e.folder = (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
			e.size = ((unsigned long long) d.nFileSizeHigh << 32) | d.nFileSizeLow;
			if (e.folder) folders.push_back(e);
			else if (e.name.size() > 4 && _stricmp(e.name.c_str() + e.name.size() - 4, ".swf") == 0) files.push_back(e);
		} while (FindNextFileA(h, &d));
		FindClose(h);
	}
	struct by_name { static bool less(const entry& a, const entry& b) { return _stricmp(a.name.c_str(), b.name.c_str()) < 0; } };
	std::sort(folders.begin(), folders.end(), by_name::less);
	std::sort(files.begin(), files.end(), by_name::less);
	e.name = "..";
	e.folder = e.up = true;
	e.size = 0;
	m_list.push_back(e);
	// movies first: they are what the user came for
	m_list.insert(m_list.end(), files.begin(), files.end());
	m_list.insert(m_list.end(), folders.begin(), folders.end());
	if (!files.empty()) m_sel = 1;
}

void browser::parent()
{
	if (m_folder.empty()) return;
	if (online())
	{
		if (m_folder.size() <= m_library.size()) { set_folder(""); return; }
		job* j = new job;
		j->url = m_folder.substr(0, m_folder.find_last_of('/', m_folder.size() - 2) + 1);
		j->play = false;
		start(j);
		return;
	}
	std::string f = m_folder.substr(0, m_folder.size() - 1);
	size_t slash = f.find_last_of('\\');
	std::string from = slash == std::string::npos ? f : f.substr(slash + 1);
	set_folder(slash == std::string::npos ? std::string() : f.substr(0, slash + 1));
	for (size_t i = 0; i < m_list.size(); i++)
		if (_stricmp(m_list[i].name.c_str(), from.c_str()) == 0) select((int) i);
}

void browser::open(int index)
{
	if (index < 0 || index >= (int) m_list.size()) return;
	const entry e = m_list[index];
	if (e.up) parent();
	else if (e.net && e.folder)
	{
		job* j = new job;
		j->url = e.url;
		j->play = false;
		start(j);
	}
	else if (e.net)
	{
		std::string path = local_path(e.url);
		if (e.cached) m_chosen = path;
		else
		{
			job* j = new job;
			j->url = e.url;
			j->path = path;
			j->play = true;
			m_queue_total = 1;
			start(j);
		}
	}
	else if (e.folder) set_folder(m_folder + e.name);
	else
	{
		const swf_info& i = m_list[index].info;
		if (i.ok && i.unsupported_compression) return;
		m_chosen = m_folder + e.name;
	}
}

int browser::rows() const { return m_theme == 0 ? 11 : m_theme == 1 ? 13 : 12; }

void browser::keep_visible()
{
	int n = (int) m_list.size(), r = rows();
	if (m_sel >= n) m_sel = n - 1;
	if (m_sel < 0) m_sel = 0;
	if (m_sel < m_top) m_top = m_sel;
	if (m_sel >= m_top + r) m_top = m_sel - r + 1;
	if (m_top > n - r) m_top = n - r;
	if (m_top < 0) m_top = 0;
}

void browser::select(int index) { m_sel = index; keep_visible(); }

void browser::key(browser_key k)
{
	if (m_job)
	{
		if (k == BK_CANCEL) m_job->progress.stop = 1;
		return;
	}
	if (!m_message.empty())
	{
		m_message.clear();
		return;
	}
	if (k == BK_FETCH_ALL && online())
	{
		// everything in this folder that is not here yet
		for (size_t i = m_list.size(); i-- > 0; )
			if (m_list[i].net && !m_list[i].folder && !m_list[i].cached)
				m_queue.push_back(std::make_pair(m_list[i].url, local_path(m_list[i].url)));
		m_queue_total = m_queue.size();
		fetch_next();
		return;
	}
	if (k == BK_UP) select(m_sel - 1);
	else if (k == BK_DOWN) select(m_sel + 1);
	else if (k == BK_PAGE_UP) select(m_sel - rows());
	else if (k == BK_PAGE_DOWN) select(m_sel + rows());
	else if (k == BK_HOME) select(0);
	else if (k == BK_END) select((int) m_list.size() - 1);
	else if (k == BK_OPEN) open(m_sel);
	else if (k == BK_PARENT) parent();
	else if (k == BK_THEME) set_theme(m_theme + 1);
	else if (k == BK_CANCEL) m_cancel = true;
}

void browser::letter(char c)
{
	int n = (int) m_list.size();
	for (int i = 1; i <= n; i++)
	{
		int at = (m_sel + i) % n;
		if (toupper((unsigned char) m_list[at].name[0]) == toupper((unsigned char) c)) { select(at); return; }
	}
}

void browser::wheel(int notches)
{
	int n = (int) m_list.size(), r = rows();
	m_top -= notches * 3;
	if (m_top > n - r) m_top = n - r;
	if (m_top < 0) m_top = 0;
	if (m_sel < m_top) m_sel = m_top;
	if (m_sel >= m_top + r) m_sel = m_top + r - 1;
}

// where row i of the visible list sits, per look
void browser::row_box(int i, int& x, int& y, int& w, int& h) const
{
	if (m_theme == 0) { x = 26; y = 68 + i * 22; w = 388; h = 22; }
	else if (m_theme == 1) { x = 36; y = 100 + i * 16; w = 568; h = 16; }
	else { x = 16; y = 62 + i * 20; w = 608; h = 20; }
}

void browser::pointer(float u, float v, bool clicked)
{
	float px = u * CW, py = v * CH;
	if (!clicked || m_job) return;
	if (!m_message.empty()) { m_message.clear(); return; }
	for (int i = 0; i < rows() && m_top + i < (int) m_list.size(); i++)
	{
		int x, y, w, h;
		row_box(i, x, y, w, h);
		if (px < x || px >= x + w || py < y || py >= y + h) continue;
		// a click selects; a click on the selection opens it
		if (m_top + i == m_sel) open(m_sel);
		else select(m_top + i);
		return;
	}
	if (py < 28 && px > 560) m_theme = (m_theme + 1) % 3, keep_visible();	// the gadget in the top right corner
}

std::string browser::take_chosen() { std::string s; s.swap(m_chosen); return s; }
bool browser::take_cancel() { bool c = m_cancel; m_cancel = false; return c; }

// ---------------------------------------------------------------- looks
void browser::draw(int x, int y, int w, int h, double seconds)
{
	s_x = (float) x; s_y = (float) y;
	s_kx = w / (float) CW; s_ky = h / (float) CH;
	poll();
	// read the selected movie's header once
	if (m_sel >= 0 && m_sel < (int) m_list.size() && !m_list[m_sel].folder && !m_list[m_sel].probed && (!m_list[m_sel].net || m_list[m_sel].cached))
	{
		m_list[m_sel].info = swfx_probe((m_list[m_sel].net ? local_path(m_list[m_sel].url) : m_folder + m_list[m_sel].name).c_str());
		m_list[m_sel].probed = true;
	}
	swfx_ui_begin(x, y, w, h);
	if (m_theme == 0) draw_workbench(seconds);
	else if (m_theme == 1) draw_c64(seconds);
	else draw_terminal(seconds);
	draw_progress();
	swfx_ui_end();
}

void browser::draw_workbench(double)
{
	const unsigned BLUE = 0xFF0055AA, WHITE = 0xFFFFFFFF, BLACK = 0xFF000022, ORANGE = 0xFFFF8800;
	box(0, 0, CW, CH, BLUE);
	box(0, 0, CW, 24, WHITE);
	text(10, 5, "SWFX DESKTOP", BLUE);
	text(318, 5, "TAB: NEW LOOK", BLUE);
	frame(606, 4, 24, 16, 2, BLUE);
	box(612, 8, 12, 8, BLUE);

	// the drawer window
	box(14, 36, 420, 316, BLUE);
	frame(14, 36, 420, 316, 3, WHITE);
	box(17, 39, 414, 22, WHITE);
	frame(22, 43, 16, 14, 2, BLUE);
	box(28, 48, 4, 4, BLACK);
	for (int i = 0; i < 4; i++) box(44, 43.0f + i * 4, 382, 2, BLUE);
	std::string title = " " + (m_folder.empty() ? std::string("DRIVES") : tail(m_folder, 28)) + " ";
	box(52, 41, title.size() * 12.0f, 18, WHITE);
	text(52, 43, title, BLUE);

	for (int i = 0; i < rows() && m_top + i < (int) m_list.size(); i++)
	{
		const entry& e = m_list[m_top + i];
		int x, y, w, h;
		row_box(i, x, y, w, h);
		bool sel = m_top + i == m_sel;
		if (sel) box((float) x, (float) y, (float) w, (float) h, ORANGE);
		unsigned ink = sel ? BLACK : WHITE;
		if (e.folder) drawer(x + 4.0f, y + 4.0f, ORANGE, sel ? BLACK : WHITE);
		else floppy(x + 4.0f, y + 4.0f, BLACK, WHITE, 0xFF8899AA);
		text(x + 28.0f, y + 4.0f, e.up ? std::string("PARENT") : clip(e.name, 29), ink);
	}
	// scroll gadget
	int n = (int) m_list.size(), r = rows();
	box(418, 66, 12, 244, WHITE);
	float knob = n > r ? 240.0f * r / n : 240.0f, at = n > r ? (240 - knob) * m_top / (n - r) : 0;
	box(420, 68 + at, 8, knob, BLUE);
	text(26, 330, number(n ? n - (m_folder.empty() ? 0 : 1) : 0) + " ITEMS", WHITE);

	// info window
	box(446, 36, 180, 316, WHITE);
	frame(446, 36, 180, 316, 3, BLACK);
	text(458, 46, "INFO", BLUE);
	box(458, 64, 156, 2, ORANGE);
	if (m_sel >= (int) m_list.size()) return;
	const entry& e = m_list[m_sel];
	if (e.folder)
	{
		drawer(504, 100, ORANGE, BLACK);
		text(458, 150, e.drive ? "DRIVE" : "DRAWER", BLACK);
		text(458, 172, clip(e.up ? std::string("PARENT") : e.name, 13), BLACK);
		return;
	}
	// a big disk for the movie
	box(496, 80, 80, 74, BLACK);
	box(511, 80, 50, 26, 0xFF8899AA);
	box(539, 85, 10, 16, BLACK);
	box(506, 116, 60, 38, WHITE);
	text(518, 128, "SWF", ORANGE);
	text(458, 168, clip(e.name, 13), BLACK);
	text(458, 190, size_text(e.size), BLUE);
	if (e.info.ok && !e.info.unsupported_compression)
	{
		text(458, 208, "FLASH " + number(e.info.version), BLUE);
		text(458, 226, number(e.info.width) + " X " + number(e.info.height), BLUE);
		text(458, 244, number((int) (e.info.fps + 0.5f)) + " FPS", BLUE);
	}
	if (e.net && !e.cached) text(458, 280, "ON THE NET", ORANGE), text(458, 298, "ENTER: GET", ORANGE);
	else if (!e.info.ok) text(458, 280, "NOT A SWF?", ORANGE);
	else if (e.info.unsupported_compression) text(458, 280, "CAN'T OPEN", ORANGE), text(458, 298, "(LZMA)", ORANGE);
	else if (e.info.as3) text(458, 280, "USES AS3:", ORANGE), text(458, 298, "MAY NOT RUN", ORANGE);
	else text(458, 280, "READY TO RUN", BLUE);
}

void browser::draw_c64(double t)
{
	const unsigned BORDER = 0xFF9C90EC, BACK = 0xFF35287C;
	box(0, 0, CW, CH, BORDER);
	box(24, 16, 592, 338, BACK);
	text(128, 24, "**** SWFX 64 PLAYER ****", BORDER);
	text(68, 42, "64K FLASH SYSTEM  38911 FUN BYTES FREE", BORDER, 1.5f);
	text(36, 58, "READY.", BORDER);
	text(36, 76, "LOAD\"$\",8", BORDER);
	std::string disk = m_folder.empty() ? std::string("DRIVES") : tail(m_folder, 30);
	while (disk.size() < 30) disk += ' ';
	box(204, 76, 396, 16, BORDER);
	text(204, 77, "0 \"" + disk + "\"", BACK);

	for (int i = 0; i < rows() && m_top + i < (int) m_list.size(); i++)
	{
		const entry& e = m_list[m_top + i];
		int x, y, w, h;
		row_box(i, x, y, w, h);
		bool sel = m_top + i == m_sel;
		if (sel) box((float) x, (float) y, (float) w, (float) h, BORDER);
		unsigned ink = sel ? BACK : BORDER;
		// sizes in 254-byte disk blocks, as a 1541 would have shown them
		text((float) x, (float) y + 1, e.folder ? std::string("") : number((long long) ((e.size + 253) / 254)), ink);
		text(x + 84.0f, (float) y + 1, "\"" + clip(e.name, 30) + "\"", ink);
		text(x + 516.0f, (float) y + 1, e.folder ? "DIR" : "SWF", ink);
	}
	std::string status = "TAB: LOOK  ENTER: LOAD";
	if (m_sel < (int) m_list.size() && !m_list[m_sel].folder)
	{
		const swf_info& i = m_list[m_sel].info;
		if (m_list[m_sel].net && !m_list[m_sel].cached) status = "NOT ON DISK. ENTER: LOAD  F5: LOAD ALL";
		else if (!i.ok) status = "?FILE DATA ERROR";
		else if (i.unsupported_compression) status = "?DEVICE NOT PRESENT  ERROR (LZMA)";
		else status = "VERSION " + number(i.version) + "  " + number(i.width) + "X" + number(i.height) + "  " + number((int) (i.fps + 0.5f)) + " FPS" + (i.as3 ? "  ?AS3 ERROR" : "");
	}
	text(36, 316, status, BORDER);
	text(36, 336, "READY.", BORDER);
	if (((int) (t * 2)) & 1) box(108, 336, 12, 14, BORDER);
}

void browser::draw_terminal(double t)
{
	const unsigned BACK = 0xFF03160A, GREEN = 0xFF38E070, DIM = 0xFF1C7A40;
	box(0, 0, CW, CH, BACK);
	text(16, 8, "SWFX-DOS 1.0", GREEN);
	text(440, 8, "TAB: NEW LOOK", DIM);
	text(16, 28, "C:> DIR " + (m_folder.empty() ? std::string("/DRIVES") : tail(m_folder, 42)), GREEN);
	box(16, 50, 608, 2, DIM);

	for (int i = 0; i < rows() && m_top + i < (int) m_list.size(); i++)
	{
		const entry& e = m_list[m_top + i];
		int x, y, w, h;
		row_box(i, x, y, w, h);
		bool sel = m_top + i == m_sel;
		if (sel) box((float) x, (float) y, (float) w, (float) h, GREEN);
		unsigned ink = sel ? BACK : e.folder ? DIM : GREEN;
		text(x + 4.0f, y + 3.0f, clip(e.name, 34), ink);
		text(x + 440.0f, y + 3.0f, e.folder ? std::string("<DIR>") : size_text(e.size), ink);
	}
	box(16, 310, 608, 2, DIM);
	if (m_sel < (int) m_list.size() && !m_list[m_sel].folder)
	{
		const swf_info& i = m_list[m_sel].info;
		std::string s;
		if (m_list[m_sel].net && !m_list[m_sel].cached) s = "REMOTE FILE. ENTER: DOWNLOAD  F5: ALL";
		else if (!i.ok) s = "BAD COMMAND OR FILE NAME";
		else if (i.unsupported_compression) s = "ERROR: LZMA COMPRESSION NOT SUPPORTED";
		else s = "SWF " + number(i.version) + " / " + number(i.width) + "X" + number(i.height) + " / " + number((int) (i.fps + 0.5f)) + " FPS" + (i.as3 ? " / AS3: MAY NOT RUN" : "");
		text(16, 320, s, GREEN);
	}
	text(16, 344, "C:>", GREEN);
	if (((int) (t * 2)) & 1) box(56, 344, 10, 14, GREEN);
}
