// SPDX-License-Identifier: GPL-3.0-only
// A quick DXT1/DXT5 packer. The console has 64 MB, and a SWF's pictures take a quarter to an eighth of the room
// this way. Width and height must be multiples of 4; pixels are RGBA, top row first.
#pragma once
#include <string.h>
#include <vector>

namespace swfx
{
	namespace dxt
	{
		inline unsigned short pack565(const int* c)
		{
			return (unsigned short) ((((c[0] * 31 + 127) / 255) << 11) | (((c[1] * 63 + 127) / 255) << 5) | ((c[2] * 31 + 127) / 255));
		}

		// The two ends are the corners of the box around the block's colours; clear pixels are left out of it.
		inline void colour(const unsigned char p[16][4], unsigned char* out)
		{
			int lo[3] = { 255, 255, 255 }, hi[3] = { 0, 0, 0 };
			for (int i = 0; i < 16; i++)
			{
				if (p[i][3] == 0) continue;
				for (int k = 0; k < 3; k++)
				{
					if (p[i][k] < lo[k]) lo[k] = p[i][k];
					if (p[i][k] > hi[k]) hi[k] = p[i][k];
				}
			}
			if (lo[0] > hi[0]) lo[0] = lo[1] = lo[2] = hi[0] = hi[1] = hi[2] = 0;
			// the box has four diagonals: take the one the colours lie along, going by how red and blue move with green
			int mid[3] = { (lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2 }, red = 0, blue = 0;
			for (int i = 0; i < 16; i++)
			{
				if (p[i][3] == 0) continue;
				red += (p[i][0] - mid[0]) * (p[i][1] - mid[1]);
				blue += (p[i][2] - mid[2]) * (p[i][1] - mid[1]);
			}
			int a[3] = { red < 0 ? lo[0] : hi[0], hi[1], blue < 0 ? lo[2] : hi[2] };
			int b[3] = { red < 0 ? hi[0] : lo[0], lo[1], blue < 0 ? hi[2] : lo[2] };
			unsigned short c0 = pack565(a), c1 = pack565(b);
			if (c0 < c1)
			{
				unsigned short t = c0; c0 = c1; c1 = t;
				for (int k = 0; k < 3; k++) { int v = a[k]; a[k] = b[k]; b[k] = v; }
			}
			unsigned indices = 0;
			if (c0 != c1)
			{
				int d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
				int length = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
				for (int i = 0; i < 16; i++)
				{
					int dot = (p[i][0] - b[0]) * d[0] + (p[i][1] - b[1]) * d[1] + (p[i][2] - b[2]) * d[2];
					int step = length ? (dot * 3 + length / 2) / length : 0;	// 0 at c1, 3 at c0
					step = step < 0 ? 0 : step > 3 ? 3 : step;
					static const unsigned index[4] = { 1, 3, 2, 0 };
					indices |= index[step] << (i * 2);
				}
			}
			out[0] = (unsigned char) c0; out[1] = (unsigned char) (c0 >> 8);
			out[2] = (unsigned char) c1; out[3] = (unsigned char) (c1 >> 8);
			for (int k = 0; k < 4; k++) out[4 + k] = (unsigned char) (indices >> (k * 8));
		}

		inline void alpha(const unsigned char p[16][4], unsigned char* out)
		{
			int lo = 255, hi = 0;
			for (int i = 0; i < 16; i++)
			{
				if (p[i][3] < lo) lo = p[i][3];
				if (p[i][3] > hi) hi = p[i][3];
			}
			unsigned long long indices = 0;
			if (hi > lo)
				for (int i = 0; i < 16; i++)
				{
					int step = ((p[i][3] - lo) * 7 + (hi - lo) / 2) / (hi - lo);	// 0 at lo, 7 at hi
					unsigned long long index = step == 7 ? 0 : step == 0 ? 1 : 8 - step;
					indices |= index << (i * 3);
				}
			out[0] = (unsigned char) hi;
			out[1] = (unsigned char) lo;
			for (int k = 0; k < 6; k++) out[2 + k] = (unsigned char) (indices >> (k * 8));
		}

		// DXT1 when every pixel is solid (returns false), DXT5 otherwise (returns true).
		inline bool pack(const unsigned char* rgba, int width, int height, std::vector<unsigned char>& out)
		{
			bool clear = false;
			for (size_t i = 0; i < (size_t) width * height && !clear; i++) clear = rgba[i * 4 + 3] != 255;
			int block = clear ? 16 : 8;
			out.resize((size_t) (width / 4) * (height / 4) * block);
			unsigned char* at = out.data();
			for (int y = 0; y < height; y += 4)
				for (int x = 0; x < width; x += 4, at += block)
				{
					unsigned char p[16][4];
					for (int row = 0; row < 4; row++) memcpy(p[row * 4], rgba + ((size_t) (y + row) * width + x) * 4, 16);
					if (clear) alpha(p, at);
					colour(p, at + (clear ? 8 : 0));
				}
			return clear;
		}
	}
}
