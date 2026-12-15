// SPDX-License-Identifier: GPL-3.0-only
// SwfX file explorer in three retro looks. Portable: the host feeds it input and gives it a rectangle to draw in.
#pragma once
#include <string>
#include <vector>
#include "net.h"

enum browser_key { BK_NONE, BK_UP, BK_DOWN, BK_PAGE_UP, BK_PAGE_DOWN, BK_HOME, BK_END, BK_OPEN, BK_PARENT, BK_THEME, BK_CANCEL, BK_FETCH_ALL };

struct swf_info
{
	bool ok, as3, unsupported_compression;
	int version, width, height, frames;
	float fps;
	swf_info() : ok(false), as3(false), unsupported_compression(false), version(0), width(0), height(0), frames(0), fps(0) {}
};

swf_info swfx_probe(const char* path);

class browser
{
public:
	browser();
	void set_folder(const std::string& folder);	// "" lists the drives
	const std::string& folder() const { return m_folder; }
	int theme() const { return m_theme; }
	void set_theme(int t);
	// a web folder of movies (nginx-style index) and where to keep the copies
	void set_library(const std::string& url, const std::string& cache);
	bool busy() const { return m_job != 0; }
	void poll();	// finishes network jobs; draw() calls it

	void key(browser_key k);
	void letter(char c);	// jump to the next name starting with c
	void wheel(int notches);
	// pointer position as a fraction of the drawing rectangle
	void pointer(float u, float v, bool clicked);

	std::string take_chosen();	// a movie the user picked, once
	bool take_cancel();
	void draw(int x, int y, int w, int h, double seconds);

private:
	struct entry
	{
		std::string name;
		std::string url;	// network entries only
		bool folder, drive, up, probed, net, cached;
		unsigned long long size;
		swf_info info;
	};

	struct job;
	static unsigned long __stdcall worker(void* p);
	void start(job* j);
	bool online() const;
	std::string local_path(const std::string& url) const;
	void list_network(const std::string& url, const std::string& page);
	void fetch_next();
	void draw_progress();
	void open(int index);
	void parent();
	void select(int index);
	void keep_visible();
	int rows() const;
	void row_box(int i, int& x, int& y, int& w, int& h) const;
	void draw_workbench(double t);
	void draw_c64(double t);
	void draw_terminal(double t);

	std::string m_folder, m_chosen;
	std::string m_library, m_cache, m_message;
	job* m_job;
	std::vector<std::pair<std::string, std::string> > m_queue;	// url, local path
	size_t m_queue_total;
	std::vector<entry> m_list;
	int m_sel, m_top, m_theme;
	bool m_cancel;
};
