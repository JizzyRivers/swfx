// SPDX-License-Identifier: GPL-3.0-only
// swfx_http_get over plain sockets, for the original Xbox: http only, to an address given as numbers.
#ifdef _XBOX
#include <xtl.h>
#include <winsockx.h>
#else
#include <winsock2.h>
#endif
#include <stdlib.h>
#include <string.h>
#include <vector>
#include "net.h"

namespace
{
	bool start()
	{
		static volatile long ready;
		if (ready) return true;
#ifdef _XBOX
		XNetStartupParams params;
		memset(&params, 0, sizeof(params));
		params.cfgSizeOfStruct = sizeof(params);
		params.cfgFlags = XNET_STARTUP_BYPASS_SECURITY;
		if (XNetStartup(&params) != 0) return false;
#endif
		WSADATA data;
		if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return false;
#ifdef _XBOX
		// the console may still be asking for its address
		XNADDR own;
		for (int i = 0; i < 100 && XNetGetTitleXnAddr(&own) == XNET_GET_XNADDR_PENDING; i++) Sleep(100);
#endif
		ready = 1;
		return true;
	}

	// waits in short steps, so that a stopped transfer is noticed
	bool waitFor(SOCKET s, bool writing, http_progress* progress)
	{
		for (int i = 0; i < 100; i++)
		{
			if (progress && progress->stop) return false;
			fd_set set;
			FD_ZERO(&set);
			FD_SET(s, &set);
			timeval step = { 0, 150000 };
			int n = select((int) s + 1, writing ? 0 : &set, writing ? &set : 0, 0, &step);
			if (n != 0) return n > 0;
		}
		return false;	// fifteen seconds of nothing
	}
}

bool swfx_http_get(const std::string& url, FILE* file, std::string* body, http_progress* progress)
{
	if (url.compare(0, 7, "http://") != 0 || !start()) return false;
	size_t slash = url.find('/', 7);
	std::string host = url.substr(7, slash == std::string::npos ? std::string::npos : slash - 7);
	std::string path = slash == std::string::npos ? "/" : url.substr(slash);
	std::string address = host;
	int port = 80;
	size_t colon = host.find(':');
	if (colon != std::string::npos) { port = atoi(host.c_str() + colon + 1); address = host.substr(0, colon); }

	sockaddr_in to = {};
	to.sin_family = AF_INET;
	to.sin_port = htons((u_short) port);
	to.sin_addr.s_addr = inet_addr(address.c_str());
	if (to.sin_addr.s_addr == INADDR_NONE) return false;
	SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == INVALID_SOCKET) return false;
	u_long yes = 1;
	ioctlsocket(s, FIONBIO, &yes);
	connect(s, (const sockaddr*) &to, sizeof(to));

	std::string request = "GET " + path + " HTTP/1.0\r\nHost: " + host + "\r\nUser-Agent: SwfX/1.0\r\nConnection: close\r\n\r\n";
	bool ok = waitFor(s, true, progress) && send(s, request.c_str(), (int) request.size(), 0) == (int) request.size();

	std::vector<char> block(16384);
	std::string head;
	long long got = 0, length = -1;
	bool inBody = false;
	while (ok)
	{
		if (!waitFor(s, false, progress)) { ok = false; break; }
		int n = recv(s, &block[0], (int) block.size(), 0);
		if (n < 0) { ok = false; break; }
		if (n == 0) break;
		const char* data = &block[0];
		if (!inBody)
		{
			head.append(data, n);
			size_t end = head.find("\r\n\r\n");
			if (end == std::string::npos) { if (head.size() > 32768) ok = false; continue; }
			if (head.size() < 12 || head.compare(9, 3, "200") != 0) { ok = false; break; }
			std::string lower = head.substr(0, end);
			for (char& c : lower) if (c >= 'A' && c <= 'Z') c += 32;
			size_t at = lower.find("content-length:");
			if (at != std::string::npos) length = atoi(lower.c_str() + at + 15);
			if (progress && length > 0) progress->total = (long) length;
			inBody = true;
			head.erase(0, end + 4);
			data = head.data();
			n = (int) head.size();
		}
		got += n;
		// a console has no room for anything bigger than this
		if (got > 64 * 1024 * 1024) ok = false;
		else if (file && n && fwrite(data, 1, n, file) != (size_t) n) ok = false;
		else if (body) body->append(data, n);
		if (progress) progress->received = (long) got;
	}
	closesocket(s);
	return ok && inBody && (length < 0 || got == length);
}
