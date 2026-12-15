// SPDX-License-Identifier: GPL-3.0-only
// The one thing the explorer needs from the network. Windows: net_win.cpp (WinHTTP).
#pragma once
#include <stdio.h>
#include <string>

struct http_progress
{
	volatile long received, total;	// bytes; total is 0 when the server does not say
	volatile long stop;	// set to abandon the transfer
};

// GETs url into file (if given) or body. False on any failure or a status other than 200.
bool swfx_http_get(const std::string& url, FILE* file, std::string* body, http_progress* progress);
