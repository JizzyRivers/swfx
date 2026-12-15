// SPDX-License-Identifier: GPL-3.0-only
// Device fonts: text whose SWF carries no letter shapes ("_sans", "Arial", ...) is drawn with the Windows fonts.
// gameswf asks here first; embedded shapes are left to gameswf.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>

#include "gameswf/gameswf.h"
#include "gameswf/gameswf_render.h"
#include "fonts.h"

using namespace gameswf;

namespace
{
	const char* face_name(const char* name)
	{
		if (!strcmp(name, "_sans")) return "Arial";
		if (!strcmp(name, "_serif")) return "Times New Roman";
		if (!strcmp(name, "_typewriter")) return "Courier New";
		return name;	// GDI substitutes a similar font for one that is not installed
	}

	int power_of_two(int n) { int p = 1; while (p < n) p <<= 1; return p; }

	struct gdi_glyphs : public glyph_provider
	{
		HDC dc;
		std::map<std::string, HFONT> fonts;
		std::map<std::string, gc_ptr<glyph_entity> > glyphs;

		gdi_glyphs() { dc = CreateCompatibleDC(NULL); }

		~gdi_glyphs()
		{
			DeleteDC(dc);
			for (std::map<std::string, HFONT>::iterator i = fonts.begin(); i != fonts.end(); ++i) DeleteObject(i->second);
		}

		virtual bitmap_info* get_char_image(character_def* shape_glyph, Uint16 code, const tu_string& fontname,
			bool is_bold, bool is_italic, int fontsize, rect* bounds, float* advance)
		{
			if (shape_glyph || fontsize < 1 || fontsize > 500) return NULL;

			char key[160];
			_snprintf_s(key, sizeof(key), _TRUNCATE, "%s|%d%d|%d", fontname.c_str(), is_bold, is_italic, fontsize);
			std::string font_key = key;
			_snprintf_s(key, sizeof(key), _TRUNCATE, "|%u", code);
			std::string glyph_key = font_key + key;

			std::map<std::string, gc_ptr<glyph_entity> >::iterator found = glyphs.find(glyph_key);
			if (found == glyphs.end())
			{
				HFONT& font = fonts[font_key];
				if (!font)
					font = CreateFontA(-fontsize, 0, 0, 0, is_bold ? FW_BOLD : FW_NORMAL, is_italic, 0, 0, DEFAULT_CHARSET,
						OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, face_name(fontname.c_str()));
				SelectObject(dc, font);

				GLYPHMETRICS gm;
				MAT2 identity = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
				DWORD size = GetGlyphOutlineW(dc, code, GGO_GRAY8_BITMAP, &gm, 0, NULL, &identity);
				if (size == GDI_ERROR) return NULL;
				std::vector<BYTE> gray(size);
				if (size && GetGlyphOutlineW(dc, code, GGO_GRAY8_BITMAP, &gm, size, &gray[0], &identity) == GDI_ERROR) return NULL;

				// a space has no pixels: it still needs a (blank) image and an advance
				int w = size ? (int) gm.gmBlackBoxX : 0, h = size ? (int) gm.gmBlackBoxY : 0;
				int tw = power_of_two(w > 0 ? w : 1), th = power_of_two(h > 0 ? h : 1);
				std::vector<unsigned char> image(tw * th, 0);
				int pitch = (w + 3) & ~3;
				for (int y = 0; y < h; y++)
					for (int x = 0; x < w; x++) image[y * tw + x] = (unsigned char) (gray[y * pitch + x] * 255 / 64);

				glyph_entity* ge = new glyph_entity();
				ge->m_bi = render::create_bitmap_info_alpha(tw, th, &image[0]);
				ge->m_bounds.m_x_max = float(w) / tw;
				ge->m_bounds.m_y_max = float(h) / th;
				ge->m_bounds.m_x_min = -float(gm.gmptGlyphOrigin.x) / tw;
				ge->m_bounds.m_y_min = float(gm.gmptGlyphOrigin.y) / th;
				ge->m_advance = gm.gmCellIncX * 1024.0f / fontsize;	// in 1024ths of the font size
				found = glyphs.insert(std::make_pair(glyph_key, gc_ptr<glyph_entity>(ge))).first;
			}

			glyph_entity* ge = found->second.get_ptr();
			if (bounds) *bounds = ge->m_bounds;
			if (advance) *advance = ge->m_advance;
			return ge->m_bi.get_ptr();
		}
	};
}

gameswf::glyph_provider* swfx_create_glyph_provider() { return new gdi_glyphs(); }
