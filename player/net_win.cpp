// SPDX-License-Identifier: GPL-3.0-only
#include <windows.h>
#include <winhttp.h>
#include <stdlib.h>
#include <vector>
#include "net.h"

bool swfx_http_get(const std::string& url, FILE* file, std::string* body, http_progress* progress)
{
	std::wstring wide(url.begin(), url.end());	// library URLs are percent-encoded ASCII
	URL_COMPONENTS parts = {};
	parts.dwStructSize = sizeof(parts);
	wchar_t host[256], path[2048], extra[1024];
	parts.lpszHostName = host; parts.dwHostNameLength = 256;
	parts.lpszUrlPath = path; parts.dwUrlPathLength = 2048;
	parts.lpszExtraInfo = extra; parts.dwExtraInfoLength = 1024;
	if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts)) return false;

	HINTERNET session = WinHttpOpen(L"SwfX/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, 0, 0, 0);
	HINTERNET connect = session ? WinHttpConnect(session, host, parts.nPort, 0) : 0;
	HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", (std::wstring(path) + extra).c_str(), 0, 0, 0,
		parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : 0;
	bool ok = false;
	if (request && WinHttpSendRequest(request, 0, 0, 0, 0, 0, 0) && WinHttpReceiveResponse(request, 0))
	{
		DWORD status = 0, size = sizeof(status), length = 0, length_size = sizeof(length);
		WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, 0, &status, &size, 0);
		if (progress && WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, 0, &length, &length_size, 0))
			progress->total = (long) length;
		if (status == 200)
		{
			std::vector<char> block(65536);
			long long got = 0;
			ok = true;
			for (;;)
			{
				DWORD n = 0;
				if (!WinHttpReadData(request, &block[0], (DWORD) block.size(), &n)) { ok = false; break; }
				if (!n) break;
				got += n;
				// nothing in a library should be bigger than this
				if (got > 256 * 1024 * 1024 || (progress && progress->stop)) { ok = false; break; }
				if (file && fwrite(&block[0], 1, n, file) != n) { ok = false; break; }
				if (body) body->append(&block[0], n);
				if (progress) progress->received = (long) got;
			}
			if (length && got != length) ok = false;
		}
	}
	if (request) WinHttpCloseHandle(request);
	if (connect) WinHttpCloseHandle(connect);
	if (session) WinHttpCloseHandle(session);
	return ok;
}
