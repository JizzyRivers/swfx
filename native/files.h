// SPDX-License-Identifier: GPL-3.0-only
// The few things SwfX does with files, on Windows and the original Xbox. Paths are UTF-8 with forward slashes.
#pragma once
#ifdef _XBOX
#include <xtl.h>
#include <xboxkrnl/xboxkrnl.h>
#else
#include <windows.h>
#endif
#include <stdio.h>
#include <string>
#include <vector>

namespace swfx { namespace files {

#ifdef _XBOX
	// FATX takes backslashes, and names of no more than this
	const size_t kLongestName = 42;
	inline std::string native(std::string path)
	{
		for (char& c : path) if (c == '/') c = '\\';
		return path;
	}
	inline std::string appDir() { return "D:/"; }	// where default.xbe is
	inline DWORD attributes(const std::string& path) { return GetFileAttributesA(native(path).c_str()); }
	inline FILE* open(const std::string& path, const char* mode) { return fopen(native(path).c_str(), mode); }
	inline void makeDir(const std::string& path) { CreateDirectoryA(native(path).c_str(), NULL); }
	inline bool moveReplace(const std::string& from, const std::string& to)
	{
		DeleteFileA(native(to).c_str());
		return MoveFileA(native(from).c_str(), native(to).c_str()) != 0;
	}
	inline void remove(const std::string& path) { DeleteFileA(native(path).c_str()); }
#else
	const size_t kLongestName = 120;
	inline std::wstring wide(const std::string& s)
	{
		int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
		std::wstring out(n > 0 ? n - 1 : 0, L'\0');
		if (n > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &out[0], n);
		return out;
	}
	inline std::string narrow(const wchar_t* s)
	{
		int n = WideCharToMultiByte(CP_UTF8, 0, s, -1, NULL, 0, NULL, NULL);
		std::string out(n > 0 ? n - 1 : 0, '\0');
		if (n > 1) WideCharToMultiByte(CP_UTF8, 0, s, -1, &out[0], n, NULL, NULL);
		return out;
	}
	inline std::string appDir()
	{
		wchar_t exe[MAX_PATH];
		GetModuleFileNameW(NULL, exe, MAX_PATH);
		std::string p = narrow(exe);
		for (char& c : p) if (c == '\\') c = '/';
		return p.substr(0, p.find_last_of('/') + 1);
	}
	inline DWORD attributes(const std::string& path) { return GetFileAttributesW(wide(path).c_str()); }
	inline FILE* open(const std::string& path, const char* mode) { return _wfopen(wide(path).c_str(), wide(mode).c_str()); }
	inline void makeDir(const std::string& path) { CreateDirectoryW(wide(path).c_str(), NULL); }
	inline bool moveReplace(const std::string& from, const std::string& to)
	{
		return MoveFileExW(wide(from).c_str(), wide(to).c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
	}
	inline void remove(const std::string& path) { DeleteFileW(wide(path).c_str()); }
#endif

	// Where SwfX may write: beside itself, or the title's own space on a console that runs it from a disc.
	inline const std::string& writeDir()
	{
		static const std::string dir = [] {
#ifdef _XBOX
			FILE* f = open(appDir() + "swfx.tmp", "wb");
			if (!f) return std::string("T:/");
			fclose(f);
			remove(appDir() + "swfx.tmp");
#endif
			return appDir();
		}();
		return dir;
	}

	inline bool isFile(const std::string& path)
	{
		DWORD a = attributes(path);
		return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
	}

	// every folder on the way to a file
	inline void makeDirsFor(const std::string& file)
	{
		for (size_t slash = file.find('/', 3); slash != std::string::npos; slash = file.find('/', slash + 1))
			makeDir(file.substr(0, slash));
	}

	struct Found { std::string name; bool folder; };

	inline std::vector<Found> list(const std::string& folder)
	{
		std::vector<Found> out;
		std::string pattern = folder;
		if (pattern.empty() || pattern[pattern.size() - 1] != '/') pattern += '/';
		pattern += '*';
#ifdef _XBOX
		WIN32_FIND_DATAA d;
		HANDLE h = FindFirstFileA(native(pattern).c_str(), &d);
		if (h == INVALID_HANDLE_VALUE) return out;
		do out.push_back({ d.cFileName, (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 });
		while (FindNextFileA(h, &d));
#else
		WIN32_FIND_DATAW d;
		HANDLE h = FindFirstFileW(wide(pattern).c_str(), &d);
		if (h == INVALID_HANDLE_VALUE) return out;
		do out.push_back({ narrow(d.cFileName), (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 });
		while (FindNextFileW(h, &d));
#endif
		FindClose(h);
		return out;
	}

	// drive roots, "C:/"
	inline std::vector<std::string> drives()
	{
		std::vector<std::string> out;
#ifdef _XBOX
		// the hard disk's partitions have no letters until a title gives them some
		static const struct { const char* link; const char* device; } parts[] = {
			{ "\\??\\E:", "\\Device\\Harddisk0\\Partition1\\" },
			{ "\\??\\F:", "\\Device\\Harddisk0\\Partition6\\" },
			{ "\\??\\G:", "\\Device\\Harddisk0\\Partition7\\" } };
		for (const auto& p : parts)
		{
			OBJECT_STRING link, device;
			RtlInitAnsiString(reinterpret_cast<PANSI_STRING>(&link), p.link);
			RtlInitAnsiString(reinterpret_cast<PANSI_STRING>(&device), p.device);
			IoCreateSymbolicLink(&link, &device);
		}
		for (const char* d : { "D:/", "E:/", "F:/", "G:/" })
			if (attributes(d) != INVALID_FILE_ATTRIBUTES || !list(d).empty()) out.push_back(d);
#else
		DWORD bits = GetLogicalDrives();
		for (int i = 0; i < 26; i++)
			if (bits & (1u << i)) out.push_back(std::string(1, (char) ('A' + i)) + ":/");
#endif
		return out;
	}
} }
