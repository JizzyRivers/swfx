// SPDX-License-Identifier: GPL-3.0-only
// Where a SWF came from. Many old games only run when their address is the site they were made for,
// so files from a web archive report that address; anything else reports its real file address.
#pragma once
#include <ctype.h>
#include <string>

inline bool swfx_looks_like_host(const std::string& s)
{
	// "www.site.com": dots, no spaces, and a common ending
	if (s.find_first_of(" ()") != std::string::npos) return false;
	const char* endings[] = { ".com", ".net", ".org", ".co.uk", ".de", ".jp" };
	for (int i = 0; i < 6; i++)
	{
		size_t n = strlen(endings[i]);
		if (s.size() > n && s.compare(s.size() - n, n, endings[i]) == 0) return true;
	}
	return false;
}

inline std::string swfx_origin_url(const std::string& path)
{
	std::string p = path;
	for (size_t i = 0; i < p.size(); i++) if (p[i] == '\\') p[i] = '/';
	size_t slash = p.find_last_of('/');
	std::string file = slash == std::string::npos ? p : p.substr(slash + 1);

	// "game(www.site.com).swf", as the archives name their files
	size_t open = file.rfind('('), close = file.rfind(')');
	if (open != std::string::npos && close != std::string::npos && close > open + 1)
	{
		std::string host = file.substr(open + 1, close - open - 1);
		if (swfx_looks_like_host(host)) return "http://" + host + "/" + file.substr(0, open) + file.substr(close + 1);
	}

	// a folder named after the site, or after a site we know by its short name
	for (size_t start = 0; start < p.size(); )
	{
		size_t end = p.find('/', start);
		if (end == std::string::npos) break;
		std::string part = p.substr(start, end - start);
		for (size_t i = 0; i < part.size(); i++) part[i] = (char) tolower((unsigned char) part[i]);
		if (part == "albinoblacksheep" || part == "miniclip") part = "www." + part + ".com";
		if (swfx_looks_like_host(part)) return "http://" + part + "/" + p.substr(end + 1);
		start = end + 1;
	}
	return "file:///" + p;
}
