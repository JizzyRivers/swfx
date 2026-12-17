// SPDX-License-Identifier: GPL-3.0-only
// The seam between gameswf (swf_core.cpp) and the Nexgen Redux engine (swf_nexgen.cpp): neither side's headers
// reach the other.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>

namespace swfx
{
	struct Color { float r, g, b, a; };
	struct Point { float x, y, u, v; };
	typedef uint32_t Texture;	// 0 is none

	// What a SWF draws with. Positions are design units of the Nexgen canvas.
	struct Sink
	{
		virtual ~Sink() {}
		virtual Texture createTexture(const unsigned char* rgba, int width, int height) = 0;
		virtual void destroyTexture(Texture texture) = 0;
		virtual void triangles(Texture texture, bool repeat, const Point* points, int count, const Color& tint, int flashBlend) = 0;
		virtual void maskBegin() = 0;	// what is drawn now only marks the mask
		virtual void maskShow() = 0;	// draw inside it
		virtual void maskEnd() = 0;
		virtual void clip(float x, float y, float w, float h) = 0;	// nothing outside the stage is seen, as in Flash
	};

	struct Entry { std::string name, path; bool folder; };

	// One SWF at a time.
	void start(Sink* sink);
	bool open(const std::string& path);
	void close();
	bool isOpen();
	std::string title();
	std::string warning(const std::string& path);	// why a file will not work, or ""
	std::string controlsFile();	// controls.ini beside the program, or empty
	bool keyAsked(int code);	// whether the open SWF's scripts have asked about this key
	std::string notice();	// the same for the open one, with what only shows once it runs
	void advance(float seconds);
	void mouse(float designX, float designY, int buttons);
	void mouseInMovie(int x, int y, int buttons);
	void key(int flashKeyCode, bool down);
	void display(float x, float y, float width, float height);	// letterboxed inside this box
	void mix(short* stereo44100, int frames);
	void log(const std::string& line);

	std::vector<Entry> list(const std::string& folder);	// "" lists the drives and the network library
	std::string parent(const std::string& folder);
	std::string label(const std::string& path);	// its name, for reading

	// The network library (swf_library.cpp). Fetching happens on a thread: ask netPoll() once a frame.
	enum NetEvent { NetNothing, NetFolder, NetFile };	// a folder was listed, a file is ready to play
	const std::string& library();	// its address, ending with /, or ""
	std::vector<Entry> netListing(const std::string& url);
	std::string cached(const std::string& url);	// where its copy is, or ""
	void netOpen(const std::string& url);
	void netGet(const std::string& url);
	void netGetAll();	// every file of the last listing that has no copy yet
	void netCancel();
	bool netBusy();
	NetEvent netPoll();
	std::string netResult();	// the folder or file of the last event
	std::string netStatus();	// progress, or what went wrong
}
