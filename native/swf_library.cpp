// SPDX-License-Identifier: GPL-3.0-only
// The network library: a web folder of SWFs (an nginx-style index), with copies kept beside the program.
// Its address is the library= line of swfx.ini; without one there is no library.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "files.h"
#include <algorithm>
#include <atomic>
#include <ctype.h>
#include <deque>
#include <memory>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "net.h"
#include "swf_host.h"

namespace swfx
{
	namespace
	{
		struct Job
		{
			std::string url;
			std::string to;		// empty: a folder listing
			std::string page;
			http_progress progress = {};
			bool play = false, ok = false;
			std::atomic<bool> done{ false };
		};

		std::shared_ptr<Job> s_job;		// the thread holds it too, so an abandoned one can finish by itself
		std::deque<std::string> s_queue;	// urls still to fetch
		size_t s_queued, s_failed;
		std::string s_folder, s_result, s_error;
		std::vector<Entry> s_listing;
		int s_parts;

		std::string decode(const std::string& s)
		{
			std::string out;
			for (size_t i = 0; i < s.size(); i++)
				if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char) s[i + 1]) && isxdigit((unsigned char) s[i + 2]))
					out += (char) strtol(s.substr(i + 1, 2).c_str(), 0, 16), i += 2;
				else out += s[i];
			return out;
		}

		// a name that is safe to create on this machine, whatever the server sent
		std::string safeName(const std::string& s)
		{
			std::string out;
			for (size_t i = 0; i < s.size() && out.size() < files::kLongestName; i++)
			{
				unsigned char ch = s[i];
				out += ch < 32 || ch > 126 || strchr("<>:\"/\\|?*", ch) ? '_' : (char) ch;
			}
			while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
			if (out.empty()) out = "_";
			bool swf = s.size() > 4 && _stricmp(s.c_str() + s.size() - 4, ".swf") == 0;
			bool kept = out.size() > 4 && _stricmp(out.c_str() + out.size() - 4, ".swf") == 0;
			// a name cut short gets a few digits made from the whole of it, so two do not become one
			if (s.size() > files::kLongestName)
			{
				unsigned hash = 2166136261u;
				for (unsigned char c : s) hash = (hash ^ c) * 16777619u;
				char tail[16];
				snprintf(tail, sizeof(tail), "~%06x%s", hash & 0xffffff, swf ? ".swf" : "");
				out = out.substr(0, files::kLongestName - strlen(tail)) + tail;
			}
			else if (swf && !kept) out += ".swf";
			return out;
		}

		// where the copy of a library file goes
		std::string localPath(const std::string& url)
		{
			std::string out = files::writeDir() + "library";
			std::string rest = url.substr(library().size());
			for (size_t at = 0; at <= rest.size(); )
			{
				size_t slash = rest.find('/', at);
				if (slash == std::string::npos) slash = rest.size();
				if (slash > at) out += "/" + safeName(decode(rest.substr(at, slash - at)));
				at = slash + 1;
			}
			return out;
		}

		bool inLibrary(const std::string& url)
		{
			return !library().empty() && url.compare(0, library().size(), library()) == 0;
		}

		void run(std::shared_ptr<Job> j)
		{
			if (j->to.empty()) j->ok = swfx_http_get(j->url, 0, &j->page, &j->progress);
			else
			{
				files::makeDirsFor(j->to);
				char name[24];
				snprintf(name, sizeof(name), "_%d.part", s_parts++);
				std::string part = j->to.substr(0, j->to.rfind('/') + 1) + name;
				FILE* f = files::open(part, "wb");
				j->ok = f && swfx_http_get(j->url, f, 0, &j->progress);
				if (f) fclose(f);
				if (j->ok)
				{
					// only keep what really is a SWF
					char magic[3] = { 0 };
					f = files::open(part, "rb");
					j->ok = f && fread(magic, 1, 3, f) == 3 && magic[1] == 'W' && magic[2] == 'S';
					if (f) fclose(f);
				}
				if (j->ok) j->ok = files::moveReplace(part, j->to);
				if (!j->ok) files::remove(part);
			}
			j->done = true;
		}

		DWORD WINAPI worker(void* held)
		{
			std::shared_ptr<Job>* j = static_cast<std::shared_ptr<Job>*>(held);
			run(*j);
			delete j;
			return 0;
		}

		void startJob(const std::string& url, bool file, bool play)
		{
			if (s_job) s_job->progress.stop = 1;
			s_job = std::make_shared<Job>();
			s_job->url = url;
			s_job->play = play;
			if (file) s_job->to = localPath(url);
			s_error.clear();
			std::shared_ptr<Job>* held = new std::shared_ptr<Job>(s_job);
			HANDLE thread = CreateThread(NULL, 0, worker, held, 0, NULL);
			if (thread) CloseHandle(thread);
			else { delete held; s_job->done = true; }
		}

		// rows of an nginx index: <a href="x">x</a>   date time   size|-
		void parseListing(const std::string& url, const std::string& page)
		{
			std::vector<Entry> folders, files;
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
				bool folder = !href.empty() && href.back() == '/';
				std::string name = decode(folder ? href.substr(0, href.size() - 1) : href);
				if (name.empty() || name[0] == '.' || name.find_first_of("/\\") != std::string::npos ||
					href.find(':') != std::string::npos || href.find('?') != std::string::npos) continue;
				if (folder) folders.push_back({ name, url + href, true });
				else if (name.size() > 4 && _stricmp(name.c_str() + name.size() - 4, ".swf") == 0) files.push_back({ name, url + href, false });
			}
			s_listing = folders;
			s_listing.insert(s_listing.end(), files.begin(), files.end());
			s_folder = url;
		}
	}

	const std::string& library()
	{
		static const std::string address = [] {
			std::string found;
			FILE* f = files::open(files::appDir() + "swfx.ini", "r");
			if (!f) return found;
			char line[2048];
			while (fgets(line, sizeof(line), f))
			{
				const char* p = line;
				if (!strncmp(p, "\xEF\xBB\xBF", 3)) p += 3;
				if (strncmp(p, "library=", 8)) continue;
				found = p + 8;
				while (!found.empty() && (unsigned char) found.back() <= ' ') found.pop_back();
			}
			fclose(f);
			if (!found.empty() && found.back() != '/') found += '/';
			return found;
		}();
		return address;
	}

	std::string label(const std::string& path)
	{
		if (!library().empty() && path == library()) return "NETWORK LIBRARY";
		std::string p = path;
		while (!p.empty() && (p.back() == '/' || p.back() == '\\')) p.pop_back();
		size_t slash = p.find_last_of("/\\");
		if (slash != std::string::npos) p = p.substr(slash + 1);
		return inLibrary(path) ? decode(p) : p;
	}

	std::vector<Entry> netListing(const std::string& url) { return url == s_folder ? s_listing : std::vector<Entry>(); }

	std::string cached(const std::string& url)
	{
		if (!inLibrary(url)) return "";
		std::string p = localPath(url);
		return files::isFile(p) ? p : "";
	}

	void netOpen(const std::string& url)
	{
		if (!inLibrary(url)) return;
		netCancel();
		startJob(url, false, false);
	}

	void netGet(const std::string& url)
	{
		if (!inLibrary(url)) return;
		netCancel();
		startJob(url, true, true);
	}

	void netGetAll()
	{
		netCancel();
		for (const Entry& e : s_listing)
			if (!e.folder && cached(e.path).empty()) s_queue.push_back(e.path);
		s_queued = s_queue.size();
		s_failed = 0;
		if (s_queue.empty()) return;
		startJob(s_queue.front(), true, false);
		s_queue.pop_front();
	}

	void netCancel()
	{
		if (s_job) s_job->progress.stop = 1;
		s_job.reset();
		s_queue.clear();
		s_queued = 0;
		s_failed = 0;
		s_error.clear();
	}

	bool netBusy() { return s_job != nullptr; }

	NetEvent netPoll()
	{
		if (!s_job || !s_job->done) return NetNothing;
		std::shared_ptr<Job> j = s_job;
		s_job.reset();
		if (!j->ok)
		{
			s_failed++;
			s_error = "NETWORK ERROR";
			log("[net] failed " + j->url);
		}
		NetEvent event = NetNothing;
		if (j->ok && j->to.empty()) { parseListing(j->url, j->page); s_result = j->url; event = NetFolder; }
		else if (j->ok && j->play) { s_result = j->to; event = NetFile; }
		if (!s_queue.empty())
		{
			startJob(s_queue.front(), true, false);
			s_queue.pop_front();
		}
		else if (s_queued > 1 && s_failed) s_error = std::to_string(s_failed) + " OF " + std::to_string(s_queued) + " FAILED";
		return event;
	}

	std::string netResult() { return s_result; }

	std::string netStatus()
	{
		if (!s_job) return s_error;
		if (s_job->to.empty()) return "READING FOLDER";
		std::string what = s_queued > 1 ? "FETCHING " + std::to_string(s_queued - s_queue.size()) + " OF " + std::to_string(s_queued) : "LOADING";
		long got = s_job->progress.received, total = s_job->progress.total;
		char amount[48];
		if (total > 0) snprintf(amount, sizeof(amount), "  %d%%", (int) (100.0 * got / total));
		else snprintf(amount, sizeof(amount), "  %ld KB", got / 1024);
		return what + amount;
	}
}
